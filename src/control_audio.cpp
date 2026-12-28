#include "control_audio.h"

#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>

using Microsoft::WRL::ComPtr;

namespace {
struct FreeText { void operator()(wchar_t* text) const {CoTaskMemFree(text);} };

std::wstring Id(IMMDevice* device) {
    wchar_t* text=nullptr;
    if(!device || FAILED(device->GetId(&text))) return {};
    const std::unique_ptr<wchar_t,FreeText> owned(text);
    return owned?owned.get():L"";
}

std::wstring DeviceName(IMMDevice& device) {
    ComPtr<IPropertyStore> properties;
    if(FAILED(device.OpenPropertyStore(STGM_READ,&properties))) return L"Audio device";
    PROPVARIANT entry{};
    const auto result=properties->GetValue(PKEY_Device_FriendlyName,&entry);
    std::wstring name=SUCCEEDED(result) && entry.vt==VT_LPWSTR && entry.pwszVal?entry.pwszVal:L"Audio device";
    PropVariantClear(&entry);
    return name;
}

std::wstring Image(DWORD pid) {
    if(!pid) return {};
    const auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!process) return {};
    wchar_t text[32768]{};
    DWORD size=ARRAYSIZE(text);
    const bool success=QueryFullProcessImageNameW(process,0,text,&size)!=FALSE;
    CloseHandle(process);
    return success?std::wstring(text,size):L"";
}

template<typename Volume>
ControlAudio::Level Read(Volume* control,HRESULT (STDMETHODCALLTYPE Volume::*getter)(float*)) {
    ControlAudio::Level state;
    if(!control) return state;
    float level=0;
    BOOL mute=FALSE;
    if(SUCCEEDED((control->*getter)(&level))) state.volume=static_cast<int>(std::lround(level*100));
    if(SUCCEEDED(control->GetMute(&mute))) state.muted=mute!=FALSE;
    return state;
}
}

void ControlAudio::Refresh(bool apps,bool meters) {
    if(!enumerator_ && FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,
                                               IID_PPV_ARGS(enumerator_.ReleaseAndGetAddressOf())))) return;
    RefreshEndpoint(output_,eRender,meters);
    RefreshEndpoint(input_,eCapture,meters);
    if(apps) RefreshApps(); else apps_.clear();
}

void ControlAudio::RefreshMeters() {
    for(auto* endpoint:{&output_,&input_}) {
        endpoint->level.peak=-1;
        if(endpoint->meter) endpoint->meter->GetPeakValue(&endpoint->level.peak);
    }
}

void ControlAudio::RefreshEndpoint(Endpoint& endpoint,EDataFlow flow,bool meters) {
    ComPtr<IMMDevice> defaultDevice;
    enumerator_->GetDefaultAudioEndpoint(flow,eMultimedia,&defaultDevice);
    const auto defaultId=Id(defaultDevice.Get());
    ComPtr<IMMDeviceCollection> devices;
    endpoint.devices.clear();
    if(SUCCEEDED(enumerator_->EnumAudioEndpoints(flow,DEVICE_STATE_ACTIVE,&devices))) {
        UINT count=0;
        devices->GetCount(&count);
        for(UINT i=0;i<count;++i) {
            ComPtr<IMMDevice> device;
            if(FAILED(devices->Item(i,&device))) continue;
            const auto id=Id(device.Get());
            if(!id.empty()) endpoint.devices.push_back({id,DeviceName(*device.Get()),id==defaultId});
        }
    }
    const auto selected=std::find_if(endpoint.devices.begin(),endpoint.devices.end(),[&](const auto& item){return item.id==endpoint.requested;});
    if(selected==endpoint.devices.end()) endpoint.requested.clear();
    const auto& next=endpoint.requested.empty()?defaultId:endpoint.requested;
    if(endpoint.bound!=next || (!next.empty() && !endpoint.volume)) {
        endpoint.device.Reset();endpoint.meter.Reset();endpoint.volume.Reset();endpoint.bound=next;
        if(!next.empty() && SUCCEEDED(enumerator_->GetDevice(next.c_str(),&endpoint.device)))
            endpoint.device->Activate(__uuidof(IAudioEndpointVolume),CLSCTX_INPROC_SERVER,nullptr,
                                      reinterpret_cast<void**>(endpoint.volume.GetAddressOf()));
    }
    endpoint.level=Read(endpoint.volume.Get(),&IAudioEndpointVolume::GetMasterVolumeLevelScalar);
    if(meters && endpoint.device) {
        if(!endpoint.meter) endpoint.device->Activate(__uuidof(IAudioMeterInformation),CLSCTX_INPROC_SERVER,nullptr,
                                                    reinterpret_cast<void**>(endpoint.meter.GetAddressOf()));
        if(endpoint.meter) endpoint.meter->GetPeakValue(&endpoint.level.peak);
    } else endpoint.meter.Reset();
}

void ControlAudio::RefreshApps() {
    auto old=std::move(apps_);
    apps_.clear();
    ComPtr<IAudioSessionManager2> manager;
    ComPtr<IAudioSessionEnumerator> sessions;
    if(!output_.device || FAILED(output_.device->Activate(__uuidof(IAudioSessionManager2),CLSCTX_INPROC_SERVER,nullptr,
                    reinterpret_cast<void**>(manager.GetAddressOf()))) || FAILED(manager->GetSessionEnumerator(&sessions))) return;
    int count=0;
    sessions->GetCount(&count);
    for(int i=0;i<count;++i) {
        ComPtr<IAudioSessionControl> control;
        ComPtr<IAudioSessionControl2> session;
        AudioSessionState state{};
        if(FAILED(sessions->GetSession(i,&control)) || FAILED(control->GetState(&state)) || state==AudioSessionStateExpired ||
           FAILED(control.As(&session))) continue;
        App app;
        if(FAILED(control.As(&app.control))) continue;
        wchar_t* identity=nullptr;
        if(FAILED(session->GetSessionInstanceIdentifier(&identity)) || !identity) continue;
        const std::unique_ptr<wchar_t,FreeText> id(identity);
        app.id=id.get();
        const auto cached=std::find_if(old.begin(),old.end(),[&](const auto& item){return item.id==app.id;});
        if(cached!=old.end()) {app.name=std::move(cached->name);app.path=std::move(cached->path);}
        else {
            DWORD pid=0;
            session->GetProcessId(&pid);
            app.path=Image(pid);
            wchar_t* title=nullptr;
            control->GetDisplayName(&title);
            const std::unique_ptr<wchar_t,FreeText> label(title);
            if(session->IsSystemSoundsSession()==S_OK) app.name=L"System sounds";
            else if(label && *label && *label!=L'@') app.name=label.get();
            else if(!app.path.empty()) app.name=std::filesystem::path(app.path).stem().wstring();
            else app.name=pid?L"Application · PID "+std::to_wstring(pid):L"Audio session";
        }
        app.level=Read(app.control.Get(),&ISimpleAudioVolume::GetMasterVolume);
        if(state==AudioSessionStateActive) apps_.insert(apps_.begin(),std::move(app));
        else apps_.push_back(std::move(app));
    }
}

void ControlAudio::Choose(bool microphone,const std::wstring& id) {
    (microphone?input_:output_).requested=id;
}

bool ControlAudio::Set(bool microphone,int volume,bool mute) {
    auto& endpoint=microphone?input_:output_;
    if(!endpoint.volume) return false;
    const auto result=volume<0?endpoint.volume->SetMute(mute,nullptr):
        endpoint.volume->SetMasterVolumeLevelScalar(static_cast<float>(std::clamp(volume,0,100))/100,nullptr);
    if(SUCCEEDED(result)) endpoint.level=Read(endpoint.volume.Get(),&IAudioEndpointVolume::GetMasterVolumeLevelScalar);
    return SUCCEEDED(result);
}

bool ControlAudio::SetApp(const std::wstring& id,int volume,bool mute) {
    const auto app=std::find_if(apps_.begin(),apps_.end(),[&](const auto& entry){return entry.id==id;});
    if(app==apps_.end()) return false;
    const auto result=volume<0?app->control->SetMute(mute,nullptr):
        app->control->SetMasterVolume(static_cast<float>(std::clamp(volume,0,100))/100,nullptr);
    if(SUCCEEDED(result)) app->level=Read(app->control.Get(),&ISimpleAudioVolume::GetMasterVolume);
    return SUCCEEDED(result);
}
