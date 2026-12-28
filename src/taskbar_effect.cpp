#include "taskbar_effect.h"
#include "island.h"
#include <appmodel.h>
#include <bcrypt.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <algorithm>
#include <filesystem>
#include <thread>
#include <cwchar>
#include <TlHelp32.h>
#include <xamlom.h>
#include <winrt/Windows.UI.ViewManagement.h>

namespace {
using namespace taskbar;
using Microsoft::WRL::ComPtr;
struct CloseHandleDeleter {void operator()(void* value) const {if(value) CloseHandle(value);} };
using Handle=std::unique_ptr<void,CloseHandleDeleter>;
struct Unmap {void operator()(Channel* value) const {if(value) UnmapViewOfFile(value);} };

std::optional<unsigned> ParseNumber(std::wstring_view digits,unsigned base) {
    if(digits.empty() || digits.size()>6) return {};
    unsigned result=0;
    for(const auto c:digits) {
        const auto digit=c>=L'0'&&c<=L'9'?static_cast<unsigned>(c-L'0'):
                         c>=L'a'&&c<=L'f'?static_cast<unsigned>(c-L'a'+10):
                         c>=L'A'&&c<=L'F'?static_cast<unsigned>(c-L'A'+10):base;
        if(digit>=base) return {};
        result=result*base+digit;
    }
    return result;
}
std::optional<Paint> ParsePaint(std::wstring_view text) {
    if(text==L"clear") return Paint{Material::Clear,0,0};
    if(text==L"system") return Paint{};
    const auto colon=text.find(L':');
    if(colon==text.npos) return {};
    const auto style=text.substr(0,colon);
    const auto material=style==L"solid"?Material::Solid:style==L"acrylic"?Material::Acrylic:Material::System;
    if(material==Material::System) return {};
    text.remove_prefix(colon+1);
    if(text.starts_with(L"#")) text.remove_prefix(1);
    const auto split=text.find(L':');
    const auto color=text.substr(0,split);
    if(color.size()!=6) return {};
    const auto rgb=ParseNumber(color,16);
    const auto alpha=split==text.npos?std::optional{100u}:ParseNumber(text.substr(split+1),10);
    if(!rgb || !alpha || *alpha>100) return {};
    return Paint{material,*rgb,*alpha};
}

DWORD ExplorerOwner(HWND tray) {
    DWORD pid=0;
    GetWindowThreadProcessId(tray,&pid);
    return pid;
}
std::filesystem::path RegisteredPanelHelper() {
    constexpr wchar_t family[]=L"Eclipse.Desktop_sdf8hgn168h46";
    UINT32 count=0,characters=0;
    if(GetPackagesByPackageFamily(family,&count,nullptr,&characters,nullptr)!=ERROR_INSUFFICIENT_BUFFER ||
       !count || count>16 || characters>32768) return {};
    std::vector<PWSTR> names(count);
    std::vector<wchar_t> storage(characters);
    if(GetPackagesByPackageFamily(family,&count,names.data(),&characters,storage.data())!=ERROR_SUCCESS) return {};
    for(UINT32 i=0;i<count;++i) {
        wchar_t directory[32768]{};
        UINT32 length=ARRAYSIZE(directory);
        if(GetPackagePathByFullName(names[i],&length,directory)!=ERROR_SUCCESS) continue;
        const auto candidate=std::filesystem::path(directory)/DllName;
        std::error_code error;
        if(std::filesystem::is_regular_file(candidate,error)) return candidate;
    }
    return {};
}

std::filesystem::path Helper(taskbar::Surface surface) {
    UINT32 identity=0;
    if(PackagedPanel(surface) && GetCurrentPackageFullName(&identity,nullptr)==APPMODEL_ERROR_NO_PACKAGE) {
        const auto packaged=RegisteredPanelHelper();
        if(!packaged.empty()) return packaged;
    }
    wchar_t exe[32768]{};
    const DWORD length=GetModuleFileNameW(nullptr,exe,ARRAYSIZE(exe));
    if(!length || length>=ARRAYSIZE(exe)) return {};
    return std::filesystem::path(exe).parent_path()/DllName;
}

bool IsXamlTaskbar(HWND tray) {
    return FindWindowExW(tray,nullptr,L"Windows.UI.Composition.DesktopWindowContentBridge",nullptr)!=nullptr;
}
bool ConflictingCustomizer(DWORD pid) {
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,pid);
    if(snapshot==INVALID_HANDLE_VALUE) return false;
    const Handle handle(snapshot);
    MODULEENTRY32W module{sizeof(module)};
    for(BOOL found=Module32FirstW(handle.get(),&module);found;found=Module32NextW(handle.get(),&module)) {
        if(!_wcsicmp(module.szModule,L"ExplorerTAP.dll") || !_wcsicmp(module.szModule,L"windhawk.dll"))
            return true;
    }
    return false;
}

DWORD NativeProcess(taskbar::Surface surface,DWORD candidate=0) {
    wchar_t base[MAX_PATH]{};
    DWORD ownSession=0;
    if(!GetSystemWindowsDirectoryW(base,ARRAYSIZE(base)) || !ProcessIdToSessionId(GetCurrentProcessId(),&ownSession)) return 0;
    const auto expected=std::filesystem::path(base)/L"SystemApps";
    const auto modern=std::filesystem::path(base)/L"System32";
    const wchar_t* executable=surface==taskbar::Surface::FlyoutsModern?L"ShellHost.exe":
        surface==taskbar::Surface::FlyoutsLegacy?L"ShellExperienceHost.exe":surface==taskbar::Surface::Search?L"SearchHost.exe":L"StartMenuExperienceHost.exe";
    const auto matches=[&](DWORD pid) {
        DWORD session=0;
        if(!ProcessIdToSessionId(pid,&session) || session!=ownSession) return false;
        const Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
        wchar_t image[1024]{};
        DWORD length=ARRAYSIZE(image);
        if(!process || !QueryFullProcessImageNameW(process.get(),0,image,&length)) return false;
        const auto path=std::filesystem::path(image);
        const bool host=surface==taskbar::Surface::FlyoutsModern?!_wcsicmp(path.parent_path().c_str(),modern.c_str()):
            !_wcsicmp(path.parent_path().parent_path().c_str(),expected.c_str());
        return host && !_wcsicmp(path.filename().c_str(),executable);
    };
    if(candidate) return matches(candidate)?candidate:0;
    const Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));
    if(snapshot.get()==INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W entry{sizeof(entry)};
    if(!Process32FirstW(snapshot.get(),&entry)) return 0;
    do {
        if(!_wcsicmp(entry.szExeFile,executable) && matches(entry.th32ProcessID)) return entry.th32ProcessID;
    } while(Process32NextW(snapshot.get(),&entry));
    return 0;
}

void AttachNativeHost(HWND owner,DWORD pid,const std::filesystem::path& path,const std::wstring& name) noexcept {
    const Handle mapping(OpenFileMappingW(FILE_MAP_WRITE,FALSE,name.c_str()));
    const std::unique_ptr<Channel,Unmap> channel(mapping?static_cast<Channel*>(MapViewOfFile(mapping.get(),FILE_MAP_WRITE,0,0,sizeof(Channel))):nullptr);
    if(!channel || channel->protocol!=Protocol || channel->surface==taskbar::Surface::Taskbar) return;
    HRESULT result=E_FAIL;
    try {
        struct SharedHandles {
            Handle process;
            std::array<HANDLE,3> values{};
            ~SharedHandles() {
                for(const auto value:values) if(value)
                    DuplicateHandle(process.get(),value,nullptr,nullptr,0,FALSE,DUPLICATE_CLOSE_SOURCE);
            }
        } shared;
        std::wstring parameters=name;
        bool shareReady=true;
        if(PackagedPanel(channel->surface)) {
            // The notification host is an AppContainer with a separate named-object namespace.
            const Handle signal(OpenEventW(SYNCHRONIZE,FALSE,(name+L"-change").c_str()));
            shared.process.reset(OpenProcess(PROCESS_DUP_HANDLE,FALSE,pid));
            const HANDLE local[]{mapping.get(),signal.get(),GetCurrentProcess()};
            constexpr DWORD rights[]{FILE_MAP_WRITE,SYNCHRONIZE,SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION};
            for(size_t i=0;i<shared.values.size();++i) {
                if(!shared.process || !local[i] ||
                   !DuplicateHandle(GetCurrentProcess(),local[i],shared.process.get(),&shared.values[i],rights[i],FALSE,0)) {
                    result=HRESULT_FROM_WIN32(GetLastError());
                    shareReady=false;
                    break;
                }
                parameters+=L":"+std::to_wstring(reinterpret_cast<UINT_PTR>(shared.values[i]));
            }
        }
        const auto module=LoadLibraryExW(L"Windows.UI.Xaml.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        const auto proc=module?GetProcAddress(module,"InitializeXamlDiagnosticsEx"):nullptr;
        decltype(&InitializeXamlDiagnosticsEx) initialize=nullptr;
        memcpy(&initialize,&proc,sizeof(initialize));
        if(initialize && shareReady) {
            for(unsigned i=1;i<=18 && !InterlockedCompareExchange(&channel->stop,0,0);++i) {
                const auto endpoint=L"VisualDiagConnection"+std::to_wstring(i);
                result=initialize(endpoint.c_str(),pid,L"",path.c_str(),TapClass,parameters.c_str());
                if(result!=HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) break;
            }
        }
        if(module) FreeLibrary(module);
        if(SUCCEEDED(result)) {
            for(unsigned i=0;i<(DeferredPanel(channel->surface)?100u:36u) && !InterlockedCompareExchange(&channel->attached,0,0) &&
                !InterlockedCompareExchange(&channel->stop,0,0);++i) Sleep(50);
        }
    } catch(...) {}
    if(!InterlockedCompareExchange(&channel->attached,0,0)) {
        InterlockedExchange(&channel->result,SUCCEEDED(result)?HRESULT_FROM_WIN32(ERROR_TIMEOUT):result);
        InterlockedExchange(&channel->finished,1);
    }
    PostMessageW(owner,TaskbarEffectChanged,0,0);
}
}

bool ParseTaskbarEffectArgument(std::wstring_view argument, TaskbarEffectOptions& options) {
    constexpr auto prefix=std::wstring_view(L"--experimental-taskbar");
    if(argument==prefix) {options.requested=true;options.normal={Material::Clear,0,0};return true;}
    if(argument.starts_with(L"--experimental-taskbar=")) {
        const auto paint=ParsePaint(argument.substr(prefix.size()+1));
        if(!paint) return false;
        options.requested=true;options.normal=*paint;return true;
    }
    constexpr auto statePrefix=std::wstring_view(L"--taskbar-state-");
    if(!argument.starts_with(statePrefix)) return false;
    const auto equals=argument.find(L'=');
    if(equals==argument.npos || equals<=statePrefix.size()) return false;
    constexpr std::wstring_view labels[]{L"desktop",L"window",L"maximized",L"fullscreen",L"start",L"battery",L"light",L"dark"};
    const auto name=argument.substr(statePrefix.size(),equals-statePrefix.size());
    const auto state=std::find(std::begin(labels),std::end(labels),name);
    const auto paint=ParsePaint(argument.substr(equals+1));
    if(state==std::end(labels) || !paint) return false;
    options.states[static_cast<size_t>(state-std::begin(labels))]=paint;
    return true;
}

struct TaskbarEffect::Impl {
    static inline Impl* observed=nullptr;
    static inline Impl* startWaiting=nullptr;
    static inline std::array<Impl*,3> flyoutWaiting{};
    HWND dashboard=nullptr;
    DWORD explorer=0;
    HWND tray=nullptr;
    HWINEVENTHOOK foreground=nullptr, minimize=nullptr, location=nullptr;
    HWINEVENTHOOK windows=nullptr;
    HWINEVENTHOOK startShow=nullptr, flyoutUncloak=nullptr;
    HMODULE helper=nullptr;
    Handle mapping, changed, host;
    HANDLE hostWait=nullptr;
    std::unique_ptr<Channel,Unmap> channel;
    TaskbarEffectOptions options;
    taskbar::Surface surface=taskbar::Surface::Taskbar;
    ComPtr<IAppVisibility> visibility;
    winrt::Windows::UI::ViewManagement::UISettings ui{nullptr};
    std::wstring status;
    bool enabled=false, failed=false;
    DWORD flyoutProbeHost=0;
    ULONGLONG probeAfter=0, lastHostExit=0;
    LONG64 paint=-1, details=-1, colors=-1;
    LONG icons=-1;
    std::array<LONG64,4> companion{};
    std::vector<std::pair<LONG64,LONG64>> profiles;
    NativeTaskbarLayout layout;
    std::vector<std::pair<LONG64,LONG64>> layouts;

    void Close() {
        if(hostWait) UnregisterWaitEx(hostWait,INVALID_HANDLE_VALUE);
        hostWait=nullptr;
        host.reset();
        if(foreground) UnhookWinEvent(foreground);
        if(minimize) UnhookWinEvent(minimize);
        if(location) UnhookWinEvent(location);
        if(windows) UnhookWinEvent(windows);
        if(startShow) UnhookWinEvent(startShow);
        if(flyoutUncloak) UnhookWinEvent(flyoutUncloak);
        startShow=nullptr;
        flyoutUncloak=nullptr;
        foreground=minimize=location=nullptr;
        windows=nullptr;
        if(surface==taskbar::Surface::Taskbar && dashboard) KillTimer(dashboard,TaskbarGeometryTimer);
        if(observed==this) observed=nullptr;
        if(startWaiting==this) startWaiting=nullptr;
        for(auto& waiting:flyoutWaiting) if(waiting==this) waiting=nullptr;
        flyoutProbeHost=0;
        visibility.Reset();
        ui=nullptr;
        if(channel) {
            InterlockedExchange(&channel->stop,1);
            SetEvent(changed.get());
            if(InterlockedCompareExchange(&channel->attached,0,0)) {
                const auto limit=GetTickCount64()+1100;
                while(!InterlockedCompareExchange(&channel->finished,0,0) && GetTickCount64()<limit) Sleep(15);
            }
        }
        channel.reset();
        mapping.reset();
        changed.reset();
        if(helper) FreeLibrary(helper);
        helper=nullptr;
        explorer=0;tray=nullptr;paint=details=colors=-1;
        icons=-1;
        companion={};
        profiles.clear();
        layout={};
        layouts.clear();
    }
    static void CALLBACK HostExited(void* state,BOOLEAN) {
        const auto& self=*static_cast<Impl*>(state);
        PostMessageW(self.dashboard,TaskbarEffectChanged,0,0);
    }
    static void CALLBACK StartVisible(HWINEVENTHOOK,DWORD event,HWND window,LONG object,LONG child,DWORD,DWORD) {
        if(startWaiting && window && (event==EVENT_SYSTEM_FOREGROUND || (object==OBJID_WINDOW && child==CHILDID_SELF)))
            PostMessageW(startWaiting->dashboard,TaskbarEffectChanged,0,0);
    }
    static void CALLBACK FlyoutVisible(HWINEVENTHOOK hook,DWORD event,HWND window,LONG object,LONG child,DWORD,DWORD) {
        if(!window || (event!=EVENT_SYSTEM_FOREGROUND && (object!=OBJID_WINDOW || child!=CHILDID_SELF))) return;
        DWORD pid=0;
        GetWindowThreadProcessId(window,&pid);
        if(!pid) return;
        const auto now=GetTickCount64();
        for(auto* waiting:flyoutWaiting) {
            if(!waiting || (waiting->foreground!=hook && waiting->startShow!=hook && waiting->flyoutUncloak!=hook) ||
               waiting->flyoutProbeHost || now<waiting->probeAfter || !NativeProcess(waiting->surface,pid)) continue;
            waiting->probeAfter=now+1000;
            if(PostMessageW(waiting->dashboard,TaskbarEffectChanged,0,0)) waiting->flyoutProbeHost=pid;
        }
    }
    void WaitForFlyout(bool missingEndpoint=false) {
        status=missingEndpoint?L"Windows styling endpoint unavailable. Reopen the panel to retry.":
            L"Open the Windows panel to apply your saved appearance.";
        auto& slot=flyoutWaiting[surface==taskbar::Surface::FlyoutsModern?0:surface==taskbar::Surface::FlyoutsLegacy?1:2];
        slot=this;
        foreground=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,FlyoutVisible,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        startShow=SetWinEventHook(EVENT_OBJECT_SHOW,EVENT_OBJECT_SHOW,nullptr,FlyoutVisible,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        flyoutUncloak=SetWinEventHook(EVENT_OBJECT_UNCLOAKED,EVENT_OBJECT_UNCLOAKED,nullptr,FlyoutVisible,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
    }
    static void CALLBACK Observe(HWINEVENTHOOK,DWORD event,HWND window,LONG object,LONG child,DWORD,DWORD) {
        if(event==EVENT_OBJECT_LOCATIONCHANGE &&
           (window!=GetForegroundWindow() || object!=OBJID_WINDOW || child!=CHILDID_SELF)) return;
        if(observed) PostMessageW(observed->dashboard,TaskbarEffectChanged,0,0);
    }
    static void CALLBACK ObserveGeometry(HWINEVENTHOOK,DWORD event,HWND window,LONG object,LONG child,DWORD,DWORD) {
        if(!observed || !window || object!=OBJID_WINDOW || child!=CHILDID_SELF ||
           (event!=EVENT_OBJECT_SHOW && event!=EVENT_OBJECT_HIDE && event!=EVENT_OBJECT_DESTROY)) return;
        if(IsWindow(window) && (GetAncestor(window,GA_ROOT)!=window || (GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOOLWINDOW))) return;
        if(observed->layout.mode==2 || std::any_of(observed->layouts.begin(),observed->layouts.end(),[](const auto& entry){
            return DecodeNativeTaskbarLayout(entry.second).mode==2;
        })) SetTimer(observed->dashboard,TaskbarGeometryTimer,160,nullptr);
    }
    State Current() {
        SYSTEM_POWER_STATUS power{};
        if(options.states[static_cast<size_t>(State::Battery)] && GetSystemPowerStatus(&power) && power.SystemStatusFlag)
            return State::Battery;
        BOOL launcher=FALSE;
        if(visibility && SUCCEEDED(visibility->IsLauncherVisible(&launcher)) && launcher) return State::Start;
        const HWND window=GetForegroundWindow();
        if(!window || window==dashboard || window==GetShellWindow() || window==tray || IsIconic(window)) return State::Desktop;
        wchar_t windowClass[48]{};
        GetClassNameW(window,windowClass,ARRAYSIZE(windowClass));
        for(const auto* name:{L"Progman",L"WorkerW",L"Shell_TrayWnd",L"Shell_SecondaryTrayWnd"})
            if(wcscmp(windowClass,name)==0) return State::Desktop;
        const auto monitor=MonitorFromWindow(window,MONITOR_DEFAULTTONULL);
        MONITORINFO info{sizeof(info)};
        if(monitor && GetMonitorInfoW(monitor,&info) && CoversDisplay(window,{0,monitor,info.rcMonitor,{},{}}))
            return State::Fullscreen;
        if(IsZoomed(window)) return State::Maximized;
        return State::Window;
    }
    void Publish() {
        if(!channel) return;
        auto appearance=options.states[static_cast<size_t>(Current())];
        if(!appearance && (options.states[static_cast<size_t>(State::Light)] || options.states[static_cast<size_t>(State::Dark)])) {
            try {
                using namespace winrt::Windows::UI::ViewManagement;
                if(!ui) ui=UISettings{};
                const auto background=ui.GetColorValue(UIColorType::Background);
                const bool light=299*background.R+587*background.G+114*background.B>128000;
                appearance=options.states[static_cast<size_t>(light?State::Light:State::Dark)];
            } catch(...) {}
        }
        const auto effective=appearance.value_or(options.normal);
        const auto next=Encode(effective), geometry=EncodeDetails(effective), palette=EncodeColors(effective);
        const auto nextIcons=static_cast<LONG>(options.iconSize|(options.iconSpacing<<8));
        const std::array<LONG64,4> nextCompanion{Encode(options.companion),EncodeDetails(options.companion),
            EncodeColors(options.companion),options.hideCompanion};
        if(FlyoutSurface(surface) && InterlockedExchange(&channel->panelModules,options.panelModules)!=options.panelModules)
            SetEvent(changed.get());
        if(next==paint && geometry==details && palette==colors && profiles==options.profiles &&
           icons==nextIcons && companion==nextCompanion && layout==options.layout && layouts==options.layouts) return;
        paint=next;details=geometry;colors=palette;
        icons=nextIcons;
        InterlockedIncrement(&channel->revision);
        InterlockedExchange64(&channel->paint,paint);
        InterlockedExchange64(&channel->details,details);
        InterlockedExchange64(&channel->colors,colors);
        InterlockedExchange(&channel->icons,icons);
        if(surface!=taskbar::Surface::Taskbar) {
            companion=nextCompanion;
            InterlockedExchange64(&channel->companionPaint,companion[0]);
            InterlockedExchange64(&channel->companionDetails,companion[1]);
            InterlockedExchange64(&channel->companionColors,companion[2]);
            InterlockedExchange(&channel->companionHidden,static_cast<LONG>(companion[3]));
        } else companion=nextCompanion;
        profiles=options.profiles;
        layout=options.layout;
        layouts=options.layouts;
        InterlockedExchange64(&channel->layout,EncodeNativeTaskbarLayout(layout));
        for(size_t i=0;i<MaxProfiles;++i) {
            const auto profile=i<profiles.size()?profiles[i]:std::pair<LONG64,LONG64>{};
            InterlockedExchange64(&channel->profiles[i].monitor,profile.first);
            InterlockedExchange64(&channel->profiles[i].paint,profile.second);
            const auto local=i<layouts.size()?layouts[i]:std::pair<LONG64,LONG64>{};
            InterlockedExchange64(&channel->layouts[i].monitor,local.first);
            InterlockedExchange64(&channel->layouts[i].paint,local.second);
        }
        InterlockedIncrement(&channel->revision);
        SetEvent(changed.get());
    }
    bool Start(DWORD preferredHost=0) {
        const bool start=surface==taskbar::Surface::Start;
        const bool separate=surface!=taskbar::Surface::Taskbar;
        tray=separate?nullptr:FindWindowW(L"Shell_TrayWnd",nullptr);
        explorer=separate?NativeProcess(surface,preferredHost):ExplorerOwner(tray);
        if(!explorer || (!separate && !IsXamlTaskbar(tray))) {
            status=start?L"Native Start host not found. Open Windows Start, then retry.":separate?
                L"Windows flyout host unavailable. Open the native panel, then retry.":L"Compatible Explorer taskbar XAML host unavailable.";
            return false;
        }
        if(ConflictingCustomizer(explorer)) {
            status=L"Another shell customizer is loaded. Appearance left untouched.";
            return false;
        }
        host.reset(OpenProcess(SYNCHRONIZE,FALSE,explorer));
        if(!host || !RegisterWaitForSingleObject(&hostWait,host.get(),HostExited,this,INFINITE,WT_EXECUTEONLYONCE))
            return false;
        const auto path=Helper(surface);
        if(path.empty()) return false;
        helper=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!helper) {status=L"Experimental taskbar: native helper unavailable.";return false;}
        ULONGLONG nonce=0;
        if(BCryptGenRandom(nullptr,reinterpret_cast<PUCHAR>(&nonce),sizeof(nonce),BCRYPT_USE_SYSTEM_PREFERRED_RNG)!=0 || !nonce) return false;
        const DWORD pid=GetCurrentProcessId();
        const auto name=ChannelName(pid,nonce);
        mapping.reset(CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Channel),name.c_str()));
        if(!mapping || GetLastError()==ERROR_ALREADY_EXISTS) return false;
        changed.reset(CreateEventW(nullptr,FALSE,FALSE,(name+L"-change").c_str()));
        channel.reset(static_cast<Channel*>(MapViewOfFile(mapping.get(),FILE_MAP_WRITE,0,0,sizeof(Channel))));
        if(!changed || !channel) return false;
        *channel=Channel{};channel->owner=pid;channel->surface=surface;
        if(!separate)
            CoCreateInstance(__uuidof(AppVisibility),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(visibility.GetAddressOf()));
        Publish();
        if(separate) {
            status=start?L"Waiting for native Start background elements.":L"Waiting for a verified Windows panel background.";
            try {std::thread(AttachNativeHost,dashboard,explorer,path,name).detach();} catch(...) {return false;}
            return true;
        }
        const auto symbol=GetProcAddress(helper,"EclipseTaskbarAttach");
        HOOKPROC callback=nullptr;
        memcpy(&callback,&symbol,sizeof(callback));
        const DWORD thread=GetWindowThreadProcessId(tray,nullptr);
        const auto hook=callback&&thread?SetWindowsHookExW(WH_CALLWNDPROC,callback,helper,thread):nullptr;
        if(!hook) return false;
        const auto message=RegisterWindowMessageW(HookName);
        DWORD_PTR reply=0;
        const bool accepted=message && SendMessageTimeoutW(tray,message,pid,static_cast<LPARAM>(nonce),
                                                           SMTO_ABORTIFHUNG|SMTO_BLOCK,800,&reply);
        UnhookWindowsHookEx(hook);
        if(!accepted) return false;
        if(!start) {
            observed=this;
            foreground=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,Observe,0,0,
                                       WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
            minimize=SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART,EVENT_SYSTEM_MINIMIZEEND,nullptr,Observe,0,0,WINEVENT_OUTOFCONTEXT);
            location=SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_LOCATIONCHANGE,nullptr,Observe,0,0,
                                         WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
            windows=SetWinEventHook(EVENT_OBJECT_DESTROY,EVENT_OBJECT_HIDE,nullptr,ObserveGeometry,0,0,WINEVENT_OUTOFCONTEXT);
        }
        status=start?L"Waiting for native Start background elements.":L"Waiting for native taskbar background elements.";
        return true;
    }
};

TaskbarEffect::TaskbarEffect():impl_(std::make_unique<Impl>()) {}
TaskbarEffect::~TaskbarEffect(){impl_->Close();}
void TaskbarEffect::Configure(HWND owner,const TaskbarEffectOptions& options,taskbar::Surface surface) {
    auto& s=*impl_;
    s.Close();
    s.dashboard=owner;
    s.options=options;
    s.surface=surface;
    s.enabled=s.failed=false;
    s.probeAfter=s.lastHostExit=0;
    s.status.clear();
}
void TaskbarEffect::SetOptions(const TaskbarEffectOptions& options) {
    impl_->options=options;
    impl_->Publish();
}
bool TaskbarEffect::Requested() const{return impl_->options.requested;}
long TaskbarEffect::IconSupport() const {
    return impl_->channel?InterlockedCompareExchange(&impl_->channel->iconSupport,0,0):0;
}
long TaskbarEffect::CompanionSupport() const {
    return impl_->channel?InterlockedCompareExchange(&impl_->channel->companionSupport,0,0):0;
}
long TaskbarEffect::FlyoutSupport() const {
    return impl_->channel?InterlockedCompareExchange(&impl_->channel->flyoutSupport,0,0):0;
}
long TaskbarEffect::LayoutSupport() const {
    return impl_->channel?InterlockedCompareExchange(&impl_->channel->layoutSupport,0,0):0;
}
taskbar::PanelAction TaskbarEffect::TakePanelAction() {
    auto& s=*impl_;
    if(!s.channel || s.surface!=taskbar::Surface::FlyoutsModern) return taskbar::PanelAction::None;
    return static_cast<taskbar::PanelAction>(InterlockedExchange(&s.channel->panelAction,0));
}
void TaskbarEffect::SetEnabled(bool enabled) {
    auto& s=*impl_;
    if(!s.options.requested) return;
    if(!enabled) {s.Close();s.enabled=false;s.status={};return;}
    if(s.enabled || s.failed) return;
    s.enabled=true;
    if(DeferredPanel(s.surface) && !NativeProcess(s.surface)) {s.WaitForFlyout();return;}
    if(s.surface==taskbar::Surface::Start && !NativeProcess(s.surface)) {
        s.status=L"Open the Windows Start menu to apply the selected appearance.";
        Impl::startWaiting=&s;
        s.foreground=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,Impl::StartVisible,0,0,WINEVENT_OUTOFCONTEXT);
        s.startShow=SetWinEventHook(EVENT_OBJECT_SHOW,EVENT_OBJECT_SHOW,nullptr,Impl::StartVisible,0,0,WINEVENT_OUTOFCONTEXT);
        return;
    }
    if(!s.Start()) {
        if(s.status.empty()) s.status=L"Experimental taskbar: Explorer attachment failed.";
        s.failed=true;s.Close();
    }
}
void TaskbarEffect::Update() {
    auto& s=*impl_;
    if(s.host && WaitForSingleObject(s.host.get(),0)==WAIT_OBJECT_0) {
        if(DeferredPanel(s.surface)) {
            const auto now=GetTickCount64();
            if(!s.lastHostExit || now-s.lastHostExit>60000) {
                s.lastHostExit=now;
                s.Close();
                s.probeAfter=0;
                s.WaitForFlyout();return;
            }
        }
        s.status=L"Appearance suspended after the Windows shell host exited.";
        s.failed=true;s.Close();return;
    }
    if(Impl::startWaiting==&s && NativeProcess(s.surface)) {
        s.Close();
        s.enabled=false;
        SetEnabled(true);
    }
    if(s.flyoutProbeHost) {
        const auto pid=s.flyoutProbeHost;
        s.Close();
        if(!NativeProcess(s.surface,pid)) {s.WaitForFlyout();return;}
        if(!s.Start(pid)) {
            s.Close();
            if(s.status.empty()) s.status=L"Windows panel attachment failed.";
            s.failed=true;
            return;
        }
    }
    if(!s.channel) return;
    if(InterlockedCompareExchange(&s.channel->finished,0,0)) {
        const auto events=InterlockedCompareExchange(&s.channel->events,0,0);
        const auto result=InterlockedCompareExchange(&s.channel->result,0,0);
        if(DeferredPanel(s.surface) && (result==HRESULT_FROM_WIN32(ERROR_NOT_FOUND) || result==HRESULT_FROM_WIN32(ERROR_TIMEOUT))) {
            s.Close();s.WaitForFlyout(true);return;
        }
        wchar_t message[128]{};
        if(!result && !events) wcscpy_s(message,L"The native panel closed before its appearance could be applied.");
        else swprintf_s(message,L"Native shell appearance unavailable (0x%08X, %ld XAML events).",static_cast<unsigned>(result),events);
        s.status=message;
        s.failed=true;s.Close();return;
    }
    if(InterlockedCompareExchange(&s.channel->applied,0,0))
        s.status=s.surface==taskbar::Surface::Start?L"Applied to Windows Start.":DeferredPanel(s.surface)?
            L"Native Windows flyout detected.":L"Applied to the Windows taskbar.";
    s.Publish();
}
void TaskbarEffect::ExplorerChanged() {
    auto& s=*impl_;
    if(s.surface!=taskbar::Surface::Taskbar) {Update();return;}
    if(s.channel && ExplorerOwner(FindWindowW(L"Shell_TrayWnd",nullptr))!=s.explorer) {
        s.status=L"Experimental appearance suspended after Explorer restarted.";
        s.failed=true;s.Close();
    }
}
void TaskbarEffect::Reflow() {
    auto& s=*impl_;
    if(s.channel && s.changed && s.surface==taskbar::Surface::Taskbar) SetEvent(s.changed.get());
}
std::wstring_view TaskbarEffect::Status() const{return impl_->status;}
