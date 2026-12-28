#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include "control_system.h"
#include <wlanapi.h>
#include <bluetoothapis.h>
#include <pdhmsg.h>
#include <dxgi1_2.h>
#include <physicalmonitorenumerationapi.h>
#include <highlevelmonitorconfigurationapi.h>
#include <commctrl.h>
#include <wrl/client.h>
#include <algorithm>
#include <cwctype>
#include <map>
#include <memory>
#include <thread>

namespace {
std::wstring Ssid(const DOT11_SSID& ssid) {
    const auto count=static_cast<int>(std::min<ULONG>(ssid.uSSIDLength,DOT11_SSID_MAX_LENGTH));
    wchar_t text[DOT11_SSID_MAX_LENGTH+1]{};
    const auto size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,reinterpret_cast<const char*>(ssid.ucSSID),count,text,ARRAYSIZE(text)-1);
    if(size) return std::wstring(text,size);
    std::wstring result;
    for(int i=0;i<count;++i) result+=ssid.ucSSID[i]>=32 && ssid.ucSSID[i]<127?static_cast<wchar_t>(ssid.ucSSID[i]):L'\ufffd';
    return result;
}

struct FreeWlan { void operator()(void* data) const {WlanFreeMemory(data);} };
struct CloseWlan { void operator()(void* handle) const {if(handle) WlanCloseHandle(handle,nullptr);} };

bool Valid(DWORD state) {return state==ERROR_SUCCESS || state==PDH_CSTATUS_NEW_DATA;}

std::wstring Lower(std::wstring text) {
    std::transform(text.begin(),text.end(),text.begin(),[](wchar_t c){return static_cast<wchar_t>(std::towlower(c));});
    return text;
}

double Value(PDH_HCOUNTER counter) {
    PDH_FMT_COUNTERVALUE value{};
    return counter && PdhGetFormattedCounterValue(counter,PDH_FMT_DOUBLE|PDH_FMT_NOCAP100,nullptr,&value)==ERROR_SUCCESS &&
        Valid(value.CStatus)?value.doubleValue:-1;
}

std::vector<std::pair<std::wstring,double>> Values(PDH_HCOUNTER counter) {
    std::vector<std::pair<std::wstring,double>> values;
    if(!counter) return values;
    DWORD bytes=0,count=0;
    if(PdhGetFormattedCounterArrayW(counter,PDH_FMT_DOUBLE|PDH_FMT_NOCAP100,&bytes,&count,nullptr)!=PDH_MORE_DATA ||
       bytes>2*1024*1024) return values;
    const auto data=std::make_unique<std::byte[]>(bytes);
    auto* rows=reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(data.get());
    if(PdhGetFormattedCounterArrayW(counter,PDH_FMT_DOUBLE|PDH_FMT_NOCAP100,&bytes,&count,rows)==ERROR_SUCCESS)
        for(DWORD i=0;i<count;++i) if(Valid(rows[i].FmtValue.CStatus)) values.emplace_back(rows[i].szName,rows[i].FmtValue.doubleValue);
    return values;
}

double Sum(PDH_HCOUNTER counter) {
    const auto values=Values(counter);
    double result=values.empty()?-1:0;
    for(const auto& [name,value]:values) result+=value;
    return result;
}

ULONGLONG Ticks(const FILETIME& value) {
    return (static_cast<ULONGLONG>(value.dwHighDateTime)<<32)|value.dwLowDateTime;
}

HRESULT CALLBACK DisplayConfirmation(HWND dialog,UINT message,WPARAM time,LPARAM,LONG_PTR) {
    if(message!=TDN_TIMER) return S_OK;
    if(time>=15000) SendMessageW(dialog,TDM_CLICK_BUTTON,IDCANCEL,0);
    else {
        wchar_t text[110]{};
        swprintf_s(text,L"Windows will restore the previous mode in %u seconds.",static_cast<unsigned>((15999-time)/1000));
        SendMessageW(dialog,TDM_SET_ELEMENT_TEXT,TDE_CONTENT,reinterpret_cast<LPARAM>(text));
    }
    return S_OK;
}
}

bool ControlDisplayMode(HWND owner,const wchar_t* device,const DEVMODEW& before,DEVMODEW requested) {
    if(ChangeDisplaySettingsExW(device,&requested,nullptr,CDS_TEST,nullptr)!=DISP_CHANGE_SUCCESSFUL) return false;
    if(MessageBoxW(owner,L"Try this display mode? The screen may go blank. The previous mode returns unless you confirm it.",
                   L"Eclipse Control Centre",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES) return true;
    if(ChangeDisplaySettingsExW(device,&requested,nullptr,0,nullptr)!=DISP_CHANGE_SUCCESSFUL) return false;
    const TASKDIALOG_BUTTON buttons[]{{IDYES,L"Keep display mode"},{IDCANCEL,L"Restore previous mode"}};
    TASKDIALOGCONFIG dialog{};
    dialog.cbSize=sizeof(dialog);dialog.hwndParent=owner;dialog.dwFlags=TDF_CALLBACK_TIMER|TDF_ALLOW_DIALOG_CANCELLATION;
    dialog.pszWindowTitle=L"Eclipse Control Centre";dialog.pszMainInstruction=L"Keep this display mode?";
    dialog.pszContent=L"Windows will restore the previous mode in 15 seconds.";
    dialog.cButtons=ARRAYSIZE(buttons);dialog.pButtons=buttons;dialog.nDefaultButton=IDCANCEL;dialog.pfCallback=DisplayConfirmation;
    int choice=IDCANCEL;
    if(SUCCEEDED(TaskDialogIndirect(&dialog,&choice,nullptr,nullptr)) && choice==IDYES &&
       ChangeDisplaySettingsExW(device,&requested,nullptr,CDS_UPDATEREGISTRY,nullptr)==DISP_CHANGE_SUCCESSFUL) return true;
    auto restore=before;
    if(ChangeDisplaySettingsExW(device,&restore,nullptr,0,nullptr)==DISP_CHANGE_SUCCESSFUL) return choice!=IDYES;
    ChangeDisplaySettingsExW(device,nullptr,nullptr,0,nullptr);
    return false;
}

std::shared_ptr<ControlBrightness> ControlBrightness::Start(HMONITOR monitor,int requested) {
    auto command=std::make_shared<ControlBrightness>();
    try {
        std::thread([command,monitor,requested] {
            int result=-1;
            DWORD count=0;
            if(GetNumberOfPhysicalMonitorsFromHMONITOR(monitor,&count) && count==1) {
                PHYSICAL_MONITOR physical{};
                if(GetPhysicalMonitorsFromHMONITOR(monitor,1,&physical)) {
                    DWORD capabilities=0,temperature=0,minimum=0,current=0,maximum=0;
                    if(GetMonitorCapabilities(physical.hPhysicalMonitor,&capabilities,&temperature) && (capabilities&MC_CAPS_BRIGHTNESS) &&
                       GetMonitorBrightness(physical.hPhysicalMonitor,&minimum,&current,&maximum) && maximum>minimum) {
                        if(requested<0 || (SetMonitorBrightness(physical.hPhysicalMonitor,minimum+static_cast<DWORD>(
                               static_cast<unsigned long long>(maximum-minimum)*static_cast<unsigned>(requested)/100)) &&
                               GetMonitorBrightness(physical.hPhysicalMonitor,&minimum,&current,&maximum) && maximum>minimum))
                            result=static_cast<int>(std::clamp((static_cast<double>(current)-minimum)*100/(maximum-minimum),0.0,100.0));
                    }
                    DestroyPhysicalMonitor(physical.hPhysicalMonitor);
                }
            }
            command->result.store(result);
        }).detach();
    } catch(...) {command->result.store(-1);}
    return command;
}

ControlNetwork ControlNetwork::Read() {
    ControlNetwork result{L"Wi-Fi unavailable",L"Network list unavailable",L"Ethernet disconnected",L"No connected classic devices"};
    HANDLE raw=nullptr;
    DWORD version=0;
    if(WlanOpenHandle(2,nullptr,&version,&raw)==ERROR_SUCCESS) {
        const std::unique_ptr<void,CloseWlan> client(raw);
        WLAN_INTERFACE_INFO_LIST* interfaces=nullptr;
        if(WlanEnumInterfaces(raw,nullptr,&interfaces)==ERROR_SUCCESS) {
            const std::unique_ptr<WLAN_INTERFACE_INFO_LIST,FreeWlan> owned(interfaces);
            if(interfaces->dwNumberOfItems) result.connection=L"Wi-Fi disconnected";
            for(DWORD i=0;i<interfaces->dwNumberOfItems;++i) {
                const auto& adapter=interfaces->InterfaceInfo[i];
                if(adapter.isState!=wlan_interface_state_connected) continue;
                result.connection=L"Wi-Fi connected";
                PVOID data=nullptr;
                DWORD bytes=0;
                const auto status=WlanQueryInterface(raw,&adapter.InterfaceGuid,wlan_intf_opcode_current_connection,nullptr,&bytes,&data,nullptr);
                const std::unique_ptr<void,FreeWlan> connection(data);
                if(status==ERROR_SUCCESS && bytes>=sizeof(WLAN_CONNECTION_ATTRIBUTES)) {
                    const auto& info=*static_cast<WLAN_CONNECTION_ATTRIBUTES*>(data);
                    result.connection=Ssid(info.wlanAssociationAttributes.dot11Ssid)+L" · "+
                        std::to_wstring(info.wlanAssociationAttributes.wlanSignalQuality)+L"% signal";
                }
                break;
            }
            if(interfaces->dwNumberOfItems) {
                WLAN_AVAILABLE_NETWORK_LIST* available=nullptr;
                const auto status=WlanGetAvailableNetworkList(raw,&interfaces->InterfaceInfo[0].InterfaceGuid,0,nullptr,&available);
                const std::unique_ptr<WLAN_AVAILABLE_NETWORK_LIST,FreeWlan> ownedList(available);
                if(status==ERROR_SUCCESS) {
                    result.networks.clear();
                    for(DWORD i=0;i<available->dwNumberOfItems && i<5;++i) {
                        const auto name=Ssid(available->Network[i].dot11Ssid);
                        if(name.empty()) continue;
                        if(!result.networks.empty()) result.networks+=L" · ";
                        result.networks+=name;
                    }
                    if(result.networks.empty()) result.networks=L"No visible networks";
                } else if(status==ERROR_ACCESS_DENIED) result.networks=L"Windows denied access to nearby networks";
            }
        }
    }
    PMIB_IF_TABLE2 table=nullptr;
    if(GetIfTable2(&table)==NO_ERROR) {
        for(ULONG i=0;i<table->NumEntries;++i) {
            const auto& entry=table->Table[i];
            if(entry.Type==IF_TYPE_ETHERNET_CSMACD && entry.InterfaceAndOperStatusFlags.HardwareInterface && entry.OperStatus==IfOperStatusUp) {
                result.ethernet=std::wstring(entry.Alias)+L" · "+std::to_wstring(entry.ReceiveLinkSpeed/1'000'000)+L" Mbps";
                break;
            }
        }
        FreeMibTable(table);
    }
    BLUETOOTH_DEVICE_SEARCH_PARAMS search{};
    search.dwSize=sizeof(search);search.fReturnConnected=TRUE;
    BLUETOOTH_DEVICE_INFO device{sizeof(device)};
    if(const auto found=BluetoothFindFirstDevice(&search,&device)) {
        result.bluetooth.clear();
        for(unsigned i=0;i<5;++i) {
            if(device.fConnected && *device.szName) {
                if(!result.bluetooth.empty()) result.bluetooth+=L" · ";
                result.bluetooth+=device.szName;
            }
            if(!BluetoothFindNextDevice(found,&device)) break;
        }
        BluetoothFindDeviceClose(found);
        if(result.bluetooth.empty()) result.bluetooth=L"No named classic devices";
    }
    return result;
}

std::shared_ptr<ControlNetworkJob> ControlNetworkJob::Start() {
    auto job=std::make_shared<ControlNetworkJob>();
    try {
        std::thread([job] {
            try {job->result=ControlNetwork::Read();} catch(...) {job->result.connection=L"Network status unavailable";}
            job->ready.store(true);
        }).detach();
    } catch(...) {job->ready.store(true);}
    return job;
}

void ControlMonitor::Start() {
    if(query_) return;
    history_.fill(-1);
    if(PdhOpenQueryW(nullptr,0,&query_)==ERROR_SUCCESS) {
        constexpr const wchar_t* paths[]{L"\\Processor Information(*)\\% Processor Time",L"\\Processor Information(_Total)\\Processor Frequency",
            L"\\PhysicalDisk(_Total)\\Disk Read Bytes/sec",L"\\PhysicalDisk(_Total)\\Disk Write Bytes/sec",
            L"\\Network Interface(*)\\Bytes Received/sec",L"\\Network Interface(*)\\Bytes Sent/sec",
            L"\\GPU Engine(*)\\Utilization Percentage",L"\\GPU Adapter Memory(*)\\Dedicated Usage",L"\\GPU Adapter Memory(*)\\Shared Usage"};
        static_assert(std::size(paths)==Count);
        for(size_t i=0;i<Count;++i) PdhAddEnglishCounterW(query_,paths[i],0,&counters_[i]);
    }
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())))) {
        for(UINT i=0;;++i) {
            Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
            if(FAILED(factory->EnumAdapters1(i,&adapter))) break;
            DXGI_ADAPTER_DESC1 info{};
            if(FAILED(adapter->GetDesc1(&info)) || (info.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
            wchar_t id[64]{};
            swprintf_s(id,L"luid_0x%08x_0x%08x",static_cast<unsigned>(info.AdapterLuid.HighPart),static_cast<unsigned>(info.AdapterLuid.LowPart));
            adapters_.emplace_back(id,info.Description);
        }
    }
    Sample();
}

void ControlMonitor::Stop() {
    if(query_) PdhCloseQuery(query_);
    query_=nullptr;counters_.fill(nullptr);adapters_.clear();stats_={};idle_=total_=0;
    history_.fill(-1);historyIndex_=0;
}

void ControlMonitor::Sample() {
    FILETIME idle{},kernel{},user{};
    if(GetSystemTimes(&idle,&kernel,&user)) {
        const auto current=Ticks(idle),sum=Ticks(kernel)+Ticks(user);
        if(total_ && sum>total_ && current>=idle_) {
            stats_.cpu=std::clamp(100.0*(1.0-static_cast<double>(current-idle_)/static_cast<double>(sum-total_)),0.0,100.0);
            history_[historyIndex_++%history_.size()]=static_cast<float>(stats_.cpu);
        }
        total_=sum;idle_=current;
    }
    MEMORYSTATUSEX memory{sizeof(memory)};
    if(GlobalMemoryStatusEx(&memory)) {stats_.ram=memory.dwMemoryLoad;stats_.ramAvailable=static_cast<double>(memory.ullAvailPhys)/(1024.0*1024*1024);}
    stats_.uptime=GetTickCount64()/1000;
    if(!query_ || PdhCollectQueryData(query_)!=ERROR_SUCCESS) return;
    stats_.cores=Values(counters_[0]);
    std::erase_if(stats_.cores,[](const auto& entry){return entry.first.find(L"_Total")!=std::wstring::npos;});
    stats_.frequency=Value(counters_[1]);stats_.diskRead=Value(counters_[2]);stats_.diskWrite=Value(counters_[3]);
    stats_.download=Sum(counters_[4]);stats_.upload=Sum(counters_[5]);
    const auto engines=Values(counters_[6]),dedicated=Values(counters_[7]),shared=Values(counters_[8]);
    stats_.gpus.clear();
    for(const auto& [id,name]:adapters_) {
        ControlStats::Gpu gpu;gpu.name=name;
        std::map<std::wstring,double> used;
        for(const auto& [instance,value]:engines) {
            if(Lower(instance).find(id)==std::wstring::npos) continue;
            const auto start=instance.find(L"_eng_");
            if(start!=std::wstring::npos) used[instance.substr(start+5)]+=value;
        }
        double best=-1;
        for(const auto& [engine,use]:used) if(use>best) {
            best=use;
            gpu.use=std::clamp(use,0.0,100.0);
            const auto type=engine.find(L"engtype_");
            gpu.engine=type==std::wstring::npos?L"GPU engine":engine.substr(type+8);
        }
        for(const auto& [instance,value]:dedicated) if(Lower(instance).find(id)!=std::wstring::npos) gpu.dedicated=value;
        for(const auto& [instance,value]:shared) if(Lower(instance).find(id)!=std::wstring::npos) gpu.shared=value;
        stats_.gpus.push_back(std::move(gpu));
    }
}
