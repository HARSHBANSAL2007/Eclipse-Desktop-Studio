#include "shell.h"
#include "island.h"
#include "shell_search.h"
#include <appmodel.h>
#include <algorithm>
#include <array>
#include <fstream>
#include <future>
#include <thread>
#include <commctrl.h>
#include <dwmapi.h>
#include <powrprof.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <windowsx.h>
#include <wrl/client.h>

namespace {
using Microsoft::WRL::ComPtr;
using Entry = ShellSettings::Entry;
constexpr wchar_t DockClass[] = L"Eclipse.Dock";
constexpr wchar_t MenuClass[] = L"Eclipse.Launcher";
constexpr wchar_t PreviewClass[] = L"Eclipse.WindowPreview";
constexpr UINT_PTR DockClock = 1, HoverDelay = 2, RevealWatch = 3;
constexpr UINT_PTR IndexDelay = 4;
constexpr Color White = 0xF2EDF3, Muted = 0xABA2B0, Panel = 0x201B23;
constexpr wchar_t AppPrefix[] = L"app:";
constexpr wchar_t FilePrefix[] = L"file:";
// The dock implementation is retained for a future optional release.
constexpr bool DockAvailable = false;

int TaskbarAutoHide() {
    if (!FindWindowW(L"Shell_TrayWnd",nullptr)) return -1;
    APPBARDATA bar{sizeof(bar)};
    return (SHAppBarMessage(ABM_GETSTATE,&bar)&ABS_AUTOHIDE)?1:0;
}

bool SetTaskbarAutoHide(int value) {
    APPBARDATA bar{sizeof(bar)};
    bar.hWnd=FindWindowW(L"Shell_TrayWnd",nullptr);
    if(!bar.hWnd) return false;
    if(TaskbarAutoHide()==value) return true;
    bar.lParam=ABS_ALWAYSONTOP|(value?ABS_AUTOHIDE:0);
    SHAppBarMessage(ABM_SETSTATE,&bar);
    return TaskbarAutoHide()==value;
}
struct Display { HMONITOR handle; RECT bounds, work; std::wstring key; bool primary; };
struct Window {
    HWND handle; std::wstring id, title; HMONITOR monitor;
    bool operator==(const Window&) const = default;
};

std::wstring Fold(std::wstring value) {
    CharLowerBuffW(value.data(), static_cast<DWORD>(value.size()));
    return value;
}
bool Same(std::wstring_view a, std::wstring_view b) {
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}
std::wstring Caption(HWND window) {
    wchar_t title[256]{};
    GetWindowTextW(window, title, ARRAYSIZE(title));
    return title;
}
bool Listable(HWND window) {
    const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (!IsWindowVisible(window) || (style & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) || GetWindow(window, GW_OWNER)) return false;
    DWORD cloaked = 0, pid = 0;
    GetWindowThreadProcessId(window, &pid);
    return pid != GetCurrentProcessId() && (!SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) || !cloaked)
        && GetWindowTextLengthW(window) > 0 && window != GetShellWindow();
}

bool DisplayCovered(const Display& output) {
    const IslandDisplay display{0,output.handle,output.bounds,{},{}};
    if(CoversDisplay(GetForegroundWindow(),display)) return true;
    struct Test { const IslandDisplay& output; bool covered = false; } test{display};
    EnumWindows([](HWND window,LPARAM parameter)->BOOL {
        auto& check=*reinterpret_cast<Test*>(parameter);
        const auto style=GetWindowLongPtrW(window,GWL_EXSTYLE);
        check.covered=IsWindowVisible(window) && (style&WS_EX_TOPMOST) && !(style&WS_EX_NOACTIVATE) &&
            CoversDisplay(window,check.output);
        return !check.covered;
    },reinterpret_cast<LPARAM>(&test));
    return test.covered;
}

std::wstring DesktopImage() {
    ComPtr<IDesktopWallpaper> desktop;
    PWSTR path=nullptr;
    if(FAILED(CoCreateInstance(__uuidof(DesktopWallpaper),nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(desktop.GetAddressOf()))) ||
        FAILED(desktop->GetWallpaper(nullptr,&path))) return {};
    std::wstring result=path?path:L"";CoTaskMemFree(path);return result;
}

std::wstring WindowId(HWND window) {
    ComPtr<IPropertyStore> store;
    PROPVARIANT id{};
    const PROPERTYKEY appId{{0x9F4C2855,0x9F79,0x4B39,{0xA8,0xD0,0xE1,0xD4,0x2D,0xE1,0xD5,0xF3}},5};
    if (SUCCEEDED(SHGetPropertyStoreForWindow(window,IID_PPV_ARGS(store.GetAddressOf()))) &&
        SUCCEEDED(store->GetValue(appId,&id))) {
        std::wstring value = id.vt == VT_LPWSTR && id.pwszVal ? std::wstring(AppPrefix) + id.pwszVal : L"";
        PropVariantClear(&id);
        if (!value.empty()) return value;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    wchar_t text[32768]{};
    UINT32 appSize = ARRAYSIZE(text);
    std::wstring result;
    if (GetApplicationUserModelId(process, &appSize, text) == ERROR_SUCCESS) result = std::wstring(AppPrefix) + text;
    else {
        DWORD size = ARRAYSIZE(text);
        if (QueryFullProcessImageNameW(process, 0, text, &size)) result = std::wstring(FilePrefix) + text;
    }
    CloseHandle(process);
    return result;
}

std::vector<Entry> InstalledApps() {
    ComPtr<IShellFolder> folder;
    if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(folder.GetAddressOf())))) {
        ComPtr<IShellItem> item;
        if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(item.GetAddressOf()))) ||
            FAILED(item->BindToHandler(nullptr, BHID_SFObject, IID_PPV_ARGS(folder.GetAddressOf())))) return {};
    }
    ComPtr<IEnumIDList> items;
    if (FAILED(folder->EnumObjects(nullptr, SHCONTF_NONFOLDERS | SHCONTF_FOLDERS, items.GetAddressOf())) || !items) return {};
    std::vector<Entry> result;
    PITEMID_CHILD child = nullptr;
    while (items->Next(1, &child, nullptr) == S_OK) {
        ComPtr<IShellItem> item;
        PWSTR name = nullptr, id = nullptr;
        if (SUCCEEDED(SHCreateItemWithParent(nullptr, folder.Get(), child, IID_PPV_ARGS(item.GetAddressOf()))) &&
            SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name))) {
            STRRET parsing{};
            if (SUCCEEDED(folder->GetDisplayNameOf(child, SHGDN_FORPARSING | SHGDN_INFOLDER, &parsing)) &&
                SUCCEEDED(StrRetToStrW(&parsing, child, &id)) && id && *id && name && *name) {
                std::wstring identity = id;
                const auto slash = identity.find_last_of(L'\\');
                if (identity.starts_with(L"shell:AppsFolder\\") && slash != identity.npos) identity.erase(0, slash + 1);
                result.push_back({std::wstring(AppPrefix) + identity, name, {}});
            }
        }
        CoTaskMemFree(name); CoTaskMemFree(id); CoTaskMemFree(child);
    }
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        return CompareStringOrdinal(a.name.c_str(), -1, b.name.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    });
    return result;
}

bool OpenEntry(HWND owner, const Entry& item) {
    if (item.id.starts_with(AppPrefix)) {
        ComPtr<IShellItem> app;
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (FAILED(SHCreateItemInKnownFolder(FOLDERID_AppsFolder, 0, item.id.c_str()+4, IID_PPV_ARGS(app.GetAddressOf()))) ||
            FAILED(SHGetIDListFromObject(app.Get(), &pidl))) return false;
        SHELLEXECUTEINFOW request{sizeof(request)};
        request.fMask = SEE_MASK_IDLIST; request.hwnd = owner; request.lpIDList = pidl; request.nShow = SW_SHOWNORMAL;
        const bool opened = ShellExecuteExW(&request) != FALSE;
        CoTaskMemFree(pidl);
        return opened;
    }
    if (!item.id.starts_with(FilePrefix)) return false;
    const std::filesystem::path path(item.id.substr(5));
    if (!path.is_absolute() || path.native().starts_with(L"\\\\")) return false;
    return reinterpret_cast<INT_PTR>(ShellExecuteW(owner,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL)) > 32;
}

std::wstring IndexUri(std::wstring_view input) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), nullptr, 0, nullptr, nullptr);
    std::string utf(static_cast<size_t>(size), '\0');
    if (size) WideCharToMultiByte(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), utf.data(), size, nullptr, nullptr);
    std::wstring url = L"search-ms:query=";
    constexpr wchar_t Hex[] = L"0123456789ABCDEF";
    for (unsigned char c : utf) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) url += c;
        else { url += L'%'; url += Hex[c >> 4]; url += Hex[c & 15]; }
    }
    return url;
}

bool EnableShutdownPrivilege() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &token)) return false;
    TOKEN_PRIVILEGES privilege{};
    privilege.PrivilegeCount = 1;
    privilege.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    bool ok = LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &privilege.Privileges[0].Luid) &&
              AdjustTokenPrivileges(token, FALSE, &privilege, sizeof(privilege), nullptr, nullptr) &&
              GetLastError() == ERROR_SUCCESS;
    CloseHandle(token);
    return ok;
}
}

ExplorerTaskbarStatus ReadExplorerTaskbar() {
    ExplorerTaskbarStatus status;
    status.autoHide=TaskbarAutoHide();
    wchar_t build[32]{};
    DWORD size=sizeof(build);
    if(RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
                    L"CurrentBuildNumber",RRF_RT_REG_SZ, nullptr,build,&size)==ERROR_SUCCESS) status.build=build;
    std::vector<HMONITOR> monitors;
    EnumWindows([](HWND window,LPARAM context)->BOOL {
        wchar_t name[48]{};
        if(!GetClassNameW(window,name,ARRAYSIZE(name)) ||
            (wcscmp(name,L"Shell_TrayWnd") && wcscmp(name,L"Shell_SecondaryTrayWnd"))) return TRUE;
        auto& found=*reinterpret_cast<std::vector<HMONITOR>*>(context);
        const auto monitor=MonitorFromWindow(window,MONITOR_DEFAULTTONULL);
        if(monitor && std::find(found.begin(),found.end(),monitor)==found.end()) found.push_back(monitor);
        return TRUE;
    },reinterpret_cast<LPARAM>(&monitors));
    status.displays=static_cast<unsigned>(monitors.size());
    return status;
}

struct ShellModule::State {
    struct Dock {
        State& state;
        Display display;
        LayeredSurface surface;
        HWND window = nullptr;
        std::vector<Entry> entries;
        std::vector<Rect> cells;
        POINT origin{};
        int width = 0, height = 0, hover = -1, pressed = -1;
        bool revealed = false, hidden = false;
        Dock(State& owner, const Display& output) : state(owner), display(output), surface(*owner.graphics) {}
        ~Dock() { if (window) DestroyWindow(window); }
    };

    HINSTANCE instance{};
    HWND owner{}, menu{}, preview{}, previous{};
    HTHUMBNAIL thumbnail{};
    Graphics* graphics{};
    MediaService* media{};
    ShellSettings* options{};
    std::function<bool()> save;
    std::unique_ptr<LayeredSurface> launcher;
    std::vector<Display> displays;
    std::vector<std::unique_ptr<Dock>> docks;
    std::vector<Entry> apps;
    std::vector<Window> windows;
    std::vector<Entry> results;
    std::vector<Rect> rows;
    std::vector<HWINEVENTHOOK> hooks;
    Color accent = 0xED9B77;
    HMONITOR menuDisplay{};
    std::wstring wallpaperPath, indexedQuery;
    std::shared_ptr<std::vector<std::uint8_t>> wallpaper;
    std::future<ShellFileResults> indexed;
    bool enabled = false, gaming = false, motion = true, contrast = false, hotkey = false, discovered = false;
    bool nativeTaskbarAvailable = true, ownsTaskbar = false;
    int selected = 0, scroll = 0, filter = 0, columns = 1, capacity = 1;
    std::wstring query, status;
    UINT key = 0, modifiers = 0;
    int popups = 0;
    bool launcherFocused = false;
    static inline State* observed = nullptr;

    static LRESULT CALLBACK DockProc(HWND window, UINT message, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK MenuProc(HWND window, UINT message, WPARAM wp, LPARAM lp);
    static void CALLBACK WindowEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD);
    void Rebuild();
    void Watch(bool active);
    bool CollectWindows();
    void UpdateVisibility(Dock& dock, bool repaint = true);
    void PaintDock(Dock& dock);
    int DockHit(const Dock& dock, LPARAM point) const;
    HWND Running(const Entry& entry, HMONITOR display) const;
    void ClickDock(Dock& dock, int hit);
    void DockContext(Dock& dock, int hit);
    void ShowPreview(Dock& dock);
    void ClosePreview();
    void Show(HMONITOR display);
    void Close(bool restore = false);
    void Filter();
    void PollIndex();
    void PaintMenu();
    void MenuClick(LPARAM point, bool context);
    void MenuContext(const Entry& entry, POINT point);
    void Launch(Entry entry);
    void Power(POINT point);
    void Pin(const Entry& entry);
    void Changed();
    void ApplyNativeTaskbar();
    void RestoreNativeTaskbar();
    void Stop();
};

void ShellModule::State::WindowEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (!observed || !window || (event >= EVENT_OBJECT_CREATE && (object != OBJID_WINDOW || child != CHILDID_SELF))) return;
    if(event==EVENT_OBJECT_LOCATIONCHANGE && window!=GetForegroundWindow()) return;
    PostMessageW(observed->owner, ShellRefresh, 0, 0);
}

void ShellModule::State::Watch(bool active) {
    if (active && hooks.empty()) {
        observed = this;
        for (const auto& range : {std::pair<DWORD,DWORD>{EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND},
                {EVENT_SYSTEM_MINIMIZESTART,EVENT_SYSTEM_MINIMIZEEND}, {EVENT_OBJECT_SHOW,EVENT_OBJECT_HIDE},
                {EVENT_OBJECT_DESTROY,EVENT_OBJECT_DESTROY}, {EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_LOCATIONCHANGE}}) {
            if (auto hook = SetWinEventHook(range.first, range.second, nullptr, WindowEvent, 0, 0,
                                            WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS)) hooks.push_back(hook);
        }
    } else if (!active) {
        for (const auto hook : hooks) UnhookWinEvent(hook);
        hooks.clear();
        if (observed == this) observed = nullptr;
    }
}

bool ShellModule::State::CollectWindows() {
    std::vector<Window> next;
    struct Data { const std::vector<Window>& previous; std::vector<Window>& next; } data{windows,next};
    EnumWindows([](HWND window, LPARAM context) -> BOOL {
        auto& list = *reinterpret_cast<Data*>(context);
        if (list.next.size() >= 96) return FALSE;
        if (!Listable(window)) return TRUE;
        const auto old = std::find_if(list.previous.begin(), list.previous.end(), [window](const auto& t) { return t.handle == window; });
        auto id = old == list.previous.end() ? WindowId(window) : old->id;
        if (!id.empty()) list.next.push_back({window, std::move(id), Caption(window), MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST)});
        return TRUE;
    }, reinterpret_cast<LPARAM>(&data));
    if(windows==next) return false;
    windows.swap(next);
    return true;
}

void ShellModule::State::Rebuild() {
    ClosePreview();
    docks.clear();
    displays.clear();
    if constexpr (!DockAvailable) return;
    if (!enabled) return;
    EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR monitor,HDC,LPRECT,LPARAM lp)->BOOL {
        MONITORINFOEXW info{}; info.cbSize=sizeof(info);
        if (!GetMonitorInfoW(monitor,&info)) return TRUE;
        DISPLAY_DEVICEW identity{sizeof(identity)};
        std::wstring key=info.szDevice;
        if (EnumDisplayDevicesW(info.szDevice,0,&identity,EDD_GET_DEVICE_INTERFACE_NAME) && identity.DeviceID[0]) key=identity.DeviceID;
        reinterpret_cast<std::vector<Display>*>(lp)->push_back({monitor, info.rcMonitor,info.rcWork,std::move(key),
                                                              (info.dwFlags & MONITORINFOF_PRIMARY)!=0});
        return TRUE;
    },reinterpret_cast<LPARAM>(&displays));
    if (!options->dock) return;
    CollectWindows();
    for (const auto& display : displays) {
        const auto custom = std::find_if(options->displays.begin(),options->displays.end(),[&](const auto& d){return Same(d.key,display.key);});
        if (custom != options->displays.end() ? !custom->enabled : !options->allDisplays && !display.primary) continue;
        auto item=std::make_unique<Dock>(*this,display);
        item->window=CreateWindowExW(WS_EX_LAYERED|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,DockClass,L"Eclipse Dock",
                                     WS_POPUP,display.work.left,display.work.top,1,1,nullptr,nullptr,instance,item.get());
        if (!item->window) continue;
        if (options->autoHide) SetTimer(item->window,RevealWatch,220,nullptr);
        docks.push_back(std::move(item));
        UpdateVisibility(*docks.back());
    }
}

void ShellModule::State::UpdateVisibility(Dock& dock, bool repaint) {
    const auto& d=dock.display;
    const bool full=(options->fullscreen || gaming) && DisplayCovered(d);
    const bool hide=full || (options->autoHide && !dock.revealed && (!menu || menuDisplay!=d.handle));
    if (hide) {
        if (!dock.hidden) {
            ShowWindow(dock.window,SW_HIDE);KillTimer(dock.window,DockClock);
            dock.surface.Reset();ClosePreview();
        }
        dock.hidden=true;
    } else {
        if(!dock.hidden && !repaint) return;
        if(options->clock && (dock.hidden || !dock.width))
            SetTimer(dock.window,DockClock,options->timeFormat.find(L's')==std::wstring::npos?15000:1000,nullptr);
        dock.hidden=false;
        PaintDock(dock);
        SetWindowPos(dock.window,HWND_TOPMOST,0,0,0,0,SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);
    }
}

HWND ShellModule::State::Running(const Entry& entry, HMONITOR display) const {
    const auto match=[&](const auto& w){
        return IsWindow(w.handle) && (Same(w.id,entry.id) || (entry.id.starts_with(AppPrefix) && w.id.starts_with(FilePrefix) &&
            Same(std::filesystem::path(w.id.substr(5)).stem().native(),entry.name)));
    };
    const auto local=std::find_if(windows.begin(),windows.end(),[&](const auto& w){return w.monitor==display && match(w);});
    if (local!=windows.end()) return local->handle;
    const auto global=std::find_if(windows.begin(),windows.end(),match);
    return global==windows.end()?nullptr:global->handle;
}

void ShellModule::State::PaintDock(Dock& dock) {
    const auto& o=*options;
    const auto& d=dock.display;
    const UINT dpi=GetDpiForWindow(dock.window);
    const auto px=[dpi](int value){return MulDiv(value,static_cast<int>(dpi),96);};
    const auto dip=[dpi](int value){return 96.0f*static_cast<float>(value)/static_cast<float>(dpi);};
    int alignment=o.alignment, edge=0;
    const auto custom=std::find_if(o.displays.begin(),o.displays.end(),[&](const auto& item){return Same(item.key,d.key);});
    if (custom!=o.displays.end()) {alignment=custom->alignment;edge=custom->edge;}
    const int height=o.layout==2?std::min(o.height,46):o.height;
    const int size=height-2*std::min(o.padding,height/4);
    const int stride=size+o.spacing;
    const int maxWidth=std::max(160,static_cast<int>(dip(d.work.right-d.work.left))-20);
    const int clockWidth=o.clock?111:0;
    const auto limit=static_cast<size_t>(std::clamp((maxWidth-clockWidth-2*o.padding)/stride-1,0,21));
    dock.entries.clear();
    for(const auto& item:o.pins) {if(dock.entries.size()>=limit) break;dock.entries.push_back(item);}
    for(const auto& item:windows) {
        if (dock.entries.size()>=limit) break;
        if (item.monitor!=d.handle || std::any_of(dock.entries.begin(),dock.entries.end(),[&](const auto& entry){
            return Same(entry.id,item.id) || Running(entry,d.handle)==item.handle;})) continue;
        std::wstring title=item.id.starts_with(FilePrefix)?std::filesystem::path(item.id.substr(5)).stem().native():item.title;
        dock.entries.push_back({item.id,std::move(title),{}});
    }
    const int content=2*o.padding+stride*static_cast<int>(dock.entries.size()+1)+clockWidth;
    const int width=o.layout==3?maxWidth:std::min(maxWidth,content);
    dock.width=px(width);dock.height=px(height);dock.cells.clear();
    const int off=o.layout==3?((width-content)*alignment)/2:0;
    const int base=d.work.left+px(10);
    const int free=std::max(0,static_cast<int>(d.work.right-d.work.left)-dock.width-px(20));
    dock.origin={base+free*alignment/2,edge?d.work.top+px(8):d.work.bottom-dock.height-px(8)};
    auto* canvas=dock.surface.Begin(static_cast<UINT>(dock.width),static_cast<UINT>(dock.height),dpi);
    if (!canvas) return;
    const float radius=static_cast<float>(o.radius), alpha=contrast?1:static_cast<float>(o.opacity)/100;
    const auto panel=Box(0,0,static_cast<float>(width),static_cast<float>(height));
    if (wallpaper && (o.wallpaperAccent || (o.appearance==3 && o.blur))) dock.surface.LoadImage(wallpaper);
    const auto ink=o.wallpaperAccent && dock.surface.ImageAccent()?dock.surface.ImageAccent():accent;
    if (o.appearance==2) canvas->ColorGradient(panel,radius,Panel,ink,alpha,true);
    if (o.appearance==3 && o.blur && wallpaper) dock.surface.Image(panel,radius,alpha,true);
    if (o.appearance==1 || o.appearance==3) canvas->Fill(panel,Panel,o.radius?radius:0,alpha*(o.appearance==3?(o.blur?.62f:.87f):1.0f));
    if (o.appearance==3) canvas->Gradient(panel,radius,ink,.15f);
    if (o.border) canvas->Outline(Box(1,1,static_cast<float>(width-2),static_cast<float>(height-2)),ink,radius,.55f);
    for (size_t index=0; index<=dock.entries.size(); ++index) {
        const float x=static_cast<float>(off+o.padding+stride*static_cast<int>(index));
        const float y=static_cast<float>((height-size)/2);
        const float icon=static_cast<float>(size)*.63f;
        const auto cell=Box(x,y,static_cast<float>(size),static_cast<float>(size));
        dock.cells.push_back(cell);
        const bool hover=static_cast<int>(index)==dock.hover;
        if (hover || o.layout==1 || index==0 || o.appearance==0) canvas->Fill(cell,Panel,10,hover?.96f:.82f);
        if (!index) {
            canvas->Ring({x+size*.5f,y+size*.5f},icon*.36f,ink,1,1.9f);
            canvas->Circle({x+size*.66f,y+size*.31f},icon*.095f,ink);
        } else {
            const auto& entry=dock.entries[index-1];
            const float lift=hover && motion && o.animations?2.f:0.f;
            const auto box=Box(x+(size-icon)/2,y+(size-icon)/2-lift,icon,icon);
            const bool shown=entry.id.starts_with(AppPrefix)?dock.surface.AppIcon(entry.id.substr(4),box,1):
                entry.id.starts_with(FilePrefix)&&dock.surface.FileIcon(entry.id.substr(5),box,1);
            if (!shown) canvas->Text(entry.name.substr(0,1),cell,Font::Label,White,1,DWRITE_TEXT_ALIGNMENT_CENTER);
            if (Running(entry,d.handle)) canvas->Circle({x+size*.5f,y+size-3},2,accent);
        }
    }
    if (o.clock) {
        SYSTEMTIME now{};GetLocalTime(&now);
        wchar_t time[96]{},date[96]{};
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT,o.timeFormat.empty()?TIME_NOSECONDS:0,&now,
                        o.timeFormat.empty()?nullptr:o.timeFormat.c_str(),time,ARRAYSIZE(time));
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT,o.dateFormat.empty()?DATE_SHORTDATE:0,&now,
                        o.dateFormat.empty()?nullptr:o.dateFormat.c_str(),date,ARRAYSIZE(date),nullptr);
        const float x=static_cast<float>(off+content-clockWidth);
        canvas->Text(time,Box(x,o.clock==2?6.f:static_cast<float>((height-24)/2),106,24),Font::Label,White,1,DWRITE_TEXT_ALIGNMENT_CENTER);
        if (o.clock==2) canvas->Text(date,Box(x,static_cast<float>(height-23),106,18),Font::Small,Muted,1,DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    dock.surface.Present(dock.window,dock.origin);
}

int ShellModule::State::DockHit(const Dock& dock, LPARAM point) const {
    const float scale=96.f/static_cast<float>(GetDpiForWindow(dock.window));
    const float x=GET_X_LPARAM(point)*scale,y=GET_Y_LPARAM(point)*scale;
    const auto found=std::find_if(dock.cells.begin(),dock.cells.end(),[=](const auto& r){return x>=r.left&&x<r.right&&y>=r.top&&y<r.bottom;});
    return found==dock.cells.end()?-1:static_cast<int>(found-dock.cells.begin());
}

void ShellModule::State::ClickDock(Dock& dock, int hit) {
    if (hit<0 || hit>static_cast<int>(dock.entries.size())) return;
    if (!hit) { if(menu) Close(true); else Show(dock.display.handle); return; }
    const auto entry=dock.entries[hit-1];
    ClosePreview();
    if(const auto active=Running(entry,dock.display.handle)) {
        if(active==GetForegroundWindow() && !IsIconic(active)) ShowWindowAsync(active,SW_MINIMIZE);
        else { ShowWindowAsync(active,IsIconic(active)?SW_RESTORE:SW_SHOW); SetForegroundWindow(active); }
    } else Launch(entry);
}

void ShellModule::State::DockContext(Dock& dock, int hit) {
    if (hit<0 || hit>static_cast<int>(dock.entries.size())) return;
    POINT point{};GetCursorPos(&point);
    if(hit) {MenuContext(dock.entries[hit-1],point);return;}
    const auto popup=CreatePopupMenu();
    if (!popup) return;
    AppendMenuW(popup,MF_STRING,1,L"Open Eclipse Launcher");
    AppendMenuW(popup,MF_STRING,2,L"Windows taskbar settings");
    const auto choice=TrackPopupMenu(popup,TPM_RETURNCMD|TPM_NONOTIFY,point.x,point.y,0,owner,nullptr);
    DestroyMenu(popup);
    if(choice==1) Show(dock.display.handle);
    if(choice==2) ShellExecuteW(owner,L"open",L"ms-settings:taskbar",nullptr,nullptr,SW_SHOWNORMAL);
}

void ShellModule::State::ClosePreview() {
    if(thumbnail) DwmUnregisterThumbnail(thumbnail);
    thumbnail=nullptr;
    if(preview) DestroyWindow(preview);
    preview=nullptr;
}

void ShellModule::State::ShowPreview(Dock& dock) {
    ClosePreview();
    if(dock.hover<=0 || dock.hover>static_cast<int>(dock.entries.size()) || menu) return;
    const auto source=Running(dock.entries[dock.hover-1],dock.display.handle);
    if(!source || IsIconic(source)) return;
    const auto& cell=dock.cells[dock.hover];
    const UINT dpi=GetDpiForWindow(dock.window);
    const int w=MulDiv(252,static_cast<int>(dpi),96), h=MulDiv(148,static_cast<int>(dpi),96);
    const int cellLeft=dock.origin.x+MulDiv(static_cast<int>(cell.left),static_cast<int>(dpi),96);
    const int x=std::clamp(cellLeft-w/2,static_cast<int>(dock.display.work.left),std::max(static_cast<int>(dock.display.work.left),static_cast<int>(dock.display.work.right)-w));
    const int y=dock.origin.y-h-5<dock.display.work.top?dock.origin.y+dock.height+5:dock.origin.y-h-5;
    preview=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TOPMOST,PreviewClass,L"Window preview",WS_POPUP,
                            x,y,w,h,nullptr,nullptr,instance,nullptr);
    if (!preview || FAILED(DwmRegisterThumbnail(preview,source,&thumbnail))) { ClosePreview();return; }
    SIZE size{};
    if(FAILED(DwmQueryThumbnailSourceSize(thumbnail,&size)) || size.cx<=0 || size.cy<=0) {ClosePreview();return;}
    const double scale=std::min(static_cast<double>(w-8)/size.cx,static_cast<double>(h-8)/size.cy);
    const int sw=static_cast<int>(size.cx*scale),sh=static_cast<int>(size.cy*scale);
    DWM_THUMBNAIL_PROPERTIES props{};
    props.dwFlags=DWM_TNP_RECTDESTINATION|DWM_TNP_VISIBLE|DWM_TNP_OPACITY;
    props.rcDestination={(w-sw)/2,(h-sh)/2,(w+sw)/2,(h+sh)/2};
    props.opacity=255;props.fVisible=TRUE;
    DwmUpdateThumbnailProperties(thumbnail,&props);
    ShowWindow(preview,SW_SHOWNOACTIVATE);
}

LRESULT CALLBACK ShellModule::State::DockProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message==WM_NCCREATE) SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* dock=reinterpret_cast<Dock*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if (!dock) return DefWindowProcW(window,message,wp,lp);
    auto& state=dock->state;
    switch(message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,window,0};TrackMouseEvent(&track);
        const int hit=state.DockHit(*dock,lp);
        if(hit!=dock->hover) {
            dock->hover=hit;state.ClosePreview();KillTimer(window,HoverDelay);
            if(hit>0) SetTimer(window,HoverDelay,490,nullptr);
            state.PaintDock(*dock);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        KillTimer(window,HoverDelay);dock->hover=-1;state.ClosePreview();
        if(!dock->hidden) state.PaintDock(*dock);
        return 0;
    case WM_LBUTTONDOWN:
        dock->pressed=state.DockHit(*dock,lp);SetCapture(window);return 0;
    case WM_CAPTURECHANGED: dock->pressed=-1;return 0;
    case WM_LBUTTONUP: {
        const int from=dock->pressed,to=state.DockHit(*dock,lp);
        ReleaseCapture();
        if(from==to && from>=0) state.ClickDock(*dock,to);
        else if(from>0 && to>0 && static_cast<size_t>(std::max(from,to))<=state.options->pins.size()) {
            auto& pins=state.options->pins;
            if (from<to) std::rotate(pins.begin()+from-1,pins.begin()+from,pins.begin()+to);
            else std::rotate(pins.begin()+to-1,pins.begin()+from-1,pins.begin()+from);
            state.Changed();
        }
        return 0;
    }
    case WM_RBUTTONUP: state.DockContext(*dock,state.DockHit(*dock,lp));return 0;
    case WM_TIMER:
        if(wp==DockClock && !dock->hidden) state.PaintDock(*dock);
        if(wp==HoverDelay) {KillTimer(window,HoverDelay);state.ShowPreview(*dock);}
        if(wp==RevealWatch) {
            POINT p{};GetCursorPos(&p);
            RECT area{dock->origin.x-8,dock->origin.y-8,dock->origin.x+dock->width+8,dock->origin.y+dock->height+8};
            const auto& work=dock->display.work;
            const bool atEdge=MonitorFromPoint(p,MONITOR_DEFAULTTONULL)==dock->display.handle &&
                (abs(p.y-work.top)<=3 || abs(p.y-work.bottom)<=3 || abs(p.y-dock->display.bounds.bottom)<=3);
            const bool show=atEdge || (!dock->hidden && PtInRect(&area,p)) || GetCapture()==window;
            if (show!=dock->revealed) {dock->revealed=show;state.UpdateVisibility(*dock);}
        }
        return 0;
    case WM_DPICHANGED: state.PaintDock(*dock);return 0;
    default: return DefWindowProcW(window,message,wp,lp);
    }
}

void ShellModule::State::Filter() {
    results.clear();scroll=0;selected=0;
    const auto term=Fold(query);
    const auto append=[&](const Entry& app) {
        if (results.size()>=512 || (!term.empty() && Fold(app.name).find(term)==term.npos && Fold(app.category).find(term)==term.npos)) return;
        if(std::none_of(results.begin(),results.end(),[&](const auto& item){return Same(item.id,app.id);})) results.push_back(app);
    };
    if(filter!=5) status.clear();
    if(filter==5) {
        status=query.empty()?L"Type to search indexed files":L"Searching Windows index…";
        if(!query.empty()) SetTimer(menu,IndexDelay,180,nullptr);
    } else if(filter==1) for(const auto& item:options->pins) append(item);
    else if (filter==2) for (const auto& item:options->recent) append(item);
    else if (filter==3) {
        auto frequent=options->recent;
        std::stable_sort(frequent.begin(),frequent.end(),[](const auto& a,const auto& b){return a.launches>b.launches;});
        for(const auto& item:frequent) append(item);
    } else if(filter==4) for(const auto& item:options->shortcuts) append(item);
    else {
        if(term.empty()) {
            for(const auto& item:options->pins) append(item);
            for(const auto& item:options->shortcuts) append(item);
        }
        for(const auto& item:apps) append(item);
        if(!term.empty()) for(const auto& item:options->shortcuts) append(item);
        if(!term.empty()) std::stable_sort(results.begin(),results.end(),[&](const auto& a,const auto& b){
            return Fold(a.name).starts_with(term)>Fold(b.name).starts_with(term);
        });
    }
    PaintMenu();
}

void ShellModule::State::PollIndex() {
    if (indexed.valid() && indexed.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        try {
            auto found=indexed.get();
            if(filter==5 && indexedQuery==query) {
                results=std::move(found.entries);
                status=found.available?L"":L"Windows index unavailable. Open Windows Search below.";
                selected=scroll=0;PaintMenu();
                KillTimer(menu,IndexDelay);return;
            }
        } catch (...) {status=L"Windows index unavailable.";PaintMenu();}
    }
    if(indexed.valid()) return;
    if(filter!=5 || query.empty()) {KillTimer(menu,IndexDelay);return;}
    try {
        std::packaged_task<ShellFileResults()> work([term=query]{return SearchIndexedFiles(term);});
        auto result=work.get_future();
        std::thread(std::move(work)).detach();
        indexedQuery=query;indexed=std::move(result);
    } catch(const std::system_error&) {
        status=L"Windows index unavailable.";PaintMenu();KillTimer(menu,IndexDelay);
    }
}

void ShellModule::State::Show(HMONITOR display) {
    if(!enabled || menu) return;
    MONITORINFO info{sizeof(info)};
    if(!GetMonitorInfoW(display,&info)) return;
    if ((options->fullscreen || gaming) && DisplayCovered({display,info.rcMonitor,info.rcWork,{},false})) return;
    if(!discovered) {apps=InstalledApps();discovered=true;}
    ClosePreview();
    previous=GetForegroundWindow();
    menuDisplay=display;
    launcherFocused=false;
    menu=CreateWindowExW(WS_EX_LAYERED|WS_EX_TOOLWINDOW|WS_EX_TOPMOST,MenuClass,L"Eclipse Launcher",WS_POPUP,
                         info.rcWork.left,info.rcWork.top,1,1,owner,nullptr,instance,this);
    if(!menu) return;
    launcher=std::make_unique<LayeredSurface>(*graphics);
    query.clear();status.clear();filter=0;Filter();
    if(motion && options->animations) AnimateWindow(menu,115,AW_BLEND);
    ShowWindow(menu,SW_SHOW);
    SetForegroundWindow(menu);SetFocus(menu);
    if(options->widgets) PostMessageW(owner,ShellRefresh,1,0);
}

void ShellModule::State::Close(bool restore) {
    if(!menu) return;
    const auto window=menu;
    menu=nullptr;
    launcherFocused=false;
    if(restore && options->animations && motion && IsWindowVisible(window)) AnimateWindow(window,90,AW_HIDE|AW_BLEND);
    DestroyWindow(window);
    launcher.reset();results.clear();rows.clear();menuDisplay=nullptr;
    if(restore && IsWindow(previous)) SetForegroundWindow(previous);
    if (options->widgets) PostMessageW(owner,ShellRefresh,1,0);
}

void ShellModule::State::PaintMenu() {
    if (!menu || !launcher) return;
    MONITORINFO info{sizeof(info)};
    if(!GetMonitorInfoW(menuDisplay,&info)) return;
    const UINT dpi=GetDpiForWindow(menu);
    const auto dip=[dpi](int n){return MulDiv(n,96,static_cast<int>(dpi));};
    const auto px=[dpi](int n){return MulDiv(n,static_cast<int>(dpi),96);};
    const bool full=options->launcher==3, grid=options->launcher==1 || full;
    const int availableWidth=dip(info.rcWork.right-info.rcWork.left),availableHeight=dip(info.rcWork.bottom-info.rcWork.top);
    const int width=full?availableWidth:std::min(availableWidth-24,options->launcher==2?std::min(660,options->width):options->width);
    const int height=full?availableHeight:std::min(availableHeight-24,options->launcher==2?std::min(360,options->menuHeight):options->menuHeight);
    const int anchor=options->position;
    const int x=full?info.rcWork.left:info.rcWork.left+px(12+(availableWidth-width-24)*anchor/2);
    const int y=full?info.rcWork.top:options->launcher==2?info.rcWork.top+px((availableHeight-height)/3):info.rcWork.bottom-px(height+83);
    const auto safeY=std::max(y,static_cast<int>(info.rcWork.top)+(!full?8:0));
    auto* canvas=launcher->Begin(static_cast<UINT>(px(width)),static_cast<UINT>(px(height)),dpi);
    if(!canvas) return;
    const float w=static_cast<float>(width),h=static_cast<float>(height),radius=full?0.f:static_cast<float>(options->radius);
    const float alpha=contrast?1.f:std::max(.78f,options->opacity*.01f);
    if(wallpaper && options->appearance==3 && options->blur) {
        launcher->LoadImage(wallpaper);
        launcher->Image(Box(0,0,w,h),radius,alpha,true);
    }
    canvas->Fill(Box(0,0,w,h),0x141118,radius,alpha*(wallpaper && options->appearance==3 && options->blur?.76f:1.f));
    canvas->Gradient(Box(0,0,w,h),radius,accent,.17f);
    canvas->Outline(Box(1,1,w-2,h-2),accent,radius,.55f);
    canvas->Ring({29,28},9,accent,1,1.7f);canvas->Circle({33,24},2,accent);
    canvas->Text(L"Eclipse Launcher",Box(51,10,w-110,35),Font::Section,White);
    canvas->Text(L"×",Box(w-45,12,29,30),Font::Section,Muted,1,DWRITE_TEXT_ALIGNMENT_CENTER);
    canvas->Fill(Box(18,52,w-36,39),0x2E2631,9);
    canvas->Outline(Box(18,52,w-36,39),accent,9,.55f);
    auto typed=query.empty()?L"Type to find apps":query;
    if(typed.size()>100) typed=typed.substr(typed.size()-100);
    canvas->Text(typed,Box(30,57,w-60,28),Font::Label,query.empty()?Muted:White);
    constexpr const wchar_t* tabs[]{L"All apps",L"Pinned",L"Recent",L"Frequent",L"Shortcuts",L"Files"};
    const float tab=(w-36)/6;
    for(int i=0;i<6;++i) {
        const auto box=Box(18+tab*i,99,tab-4,25);
        if(filter==i) canvas->Fill(box,accent,6,.23f);
        canvas->Text(tabs[i],box,Font::Small,filter==i?White:Muted,1,DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    columns=grid?std::clamp((width-36)/133,2,8):1;
    const float cell=(w-36)/columns, stride=grid?65.f:39.f;
    const float reserved=options->widgets?82.f:45.f;
    capacity=std::max(1,static_cast<int>((h-134-reserved)/stride))*columns;
    if(selected<scroll) scroll=(selected/columns)*columns;
    if(selected>=scroll+capacity) scroll=((selected-capacity)/columns+1)*columns;
    rows.clear();
    for(int i=0;i<capacity && i+scroll<static_cast<int>(results.size());++i) {
        const auto& app=results[static_cast<size_t>(i+scroll)];
        const float left=18+(i%columns)*cell,top=132+(i/columns)*stride;
        const auto box=Box(left,top,cell-5,stride-4);
        rows.push_back(box);
        if(i+scroll==selected) {
            canvas->Fill(box,0x362832,8);
            canvas->Outline(box,accent,8,.72f);
        }
        const auto icon=Box(left+9,top+5,25,25);
        const bool ok=app.id.starts_with(AppPrefix)?launcher->AppIcon(app.id.substr(4),icon,1):
            app.id.starts_with(FilePrefix)&&launcher->FileIcon(app.id.substr(5),icon,1);
        if(!ok) canvas->Text(app.name.substr(0,1),icon,Font::Label,accent,1,DWRITE_TEXT_ALIGNMENT_CENTER);
        canvas->Text(app.name,Box(left+(grid?8:43),top+(grid?32:4),cell-(grid?16:51),26),Font::Body,White);
        if(!grid && !app.category.empty()) canvas->Text(app.category,Box(w-130,top+5,104,25),Font::Small,Muted);
    }
    if(results.empty()) canvas->Text(filter==5?(status.empty()?L"No indexed files matched":status):
        query.empty()?L"No applications in this view":L"No matching applications",
        Box(23,140,w-46,35),Font::Body,Muted);
    if(options->widgets) {
        const auto mediaState=media->Snapshot();
        SYSTEM_POWER_STATUS power{};GetSystemPowerStatus(&power);
        const auto widget=mediaState.available?(mediaState.playing?L"Ⅱ  ":L"▶  ")+mediaState.title:
            power.BatteryLifePercent<=100?L"Battery "+std::to_wstring(power.BatteryLifePercent)+L"%":L"No active media";
        canvas->Fill(Box(18,h-78,w-36,34),Panel,7);
        canvas->Text(widget,Box(27,h-74,w-54,26),Font::Body,White);
    }
    canvas->Text(status.empty()?L"Search files in Windows":status,Box(20,h-37,w-186,27),Font::Small,Muted);
    canvas->Text(L"Power   ⏻",Box(w-124,h-38,103,26),Font::Label,White,1,DWRITE_TEXT_ALIGNMENT_TRAILING);
    launcher->Present(menu,{x,safeY});
}
void ShellModule::State::Changed() {
    save();
    if(menu) Filter();
    for(auto& dock:docks) if(!dock->hidden) PaintDock(*dock);
}

void ShellModule::State::Pin(const Entry& entry) {
    auto& pins=options->pins;
    const auto it=std::find_if(pins.begin(),pins.end(),[&](const auto& pin){return Same(pin.id,entry.id);});
    if(it!=pins.end()) pins.erase(it);
    else if(pins.size()<64) pins.push_back(entry);
    Changed();
}

void ShellModule::State::Launch(Entry entry) {
    if (!OpenEntry(owner,entry)) {
        status=L"Windows could not open "+entry.name;
        PaintMenu();
        return;
    }
    auto& recent=options->recent;
    const auto existing=std::find_if(recent.begin(),recent.end(),[&](const auto& item){return Same(item.id,entry.id);});
    if(existing!=recent.end()) {
        entry.launches=std::min(existing->launches,999999u)+1;
        recent.erase(existing);
    } else entry.launches=1;
    recent.insert(recent.begin(),std::move(entry));
    if(recent.size()>64) recent.pop_back();
    save();
    Close();
}

void ShellModule::State::MenuContext(const Entry& entry, POINT point) {
    const auto popup=CreatePopupMenu();
    if(!popup) return;
    const bool pinned=std::any_of(options->pins.begin(),options->pins.end(),[&](const auto& pin){return Same(pin.id,entry.id);});
    AppendMenuW(popup,MF_STRING,1,pinned?L"Unpin":L"Pin to Eclipse");
    if(Running(entry,menuDisplay)) {
        AppendMenuW(popup,MF_STRING,2,L"Activate window");
        AppendMenuW(popup,MF_STRING,3,L"Minimize window");
    }
    AppendMenuW(popup,MF_STRING,4,L"Launch new instance");
    const auto custom=std::find_if(options->shortcuts.begin(),options->shortcuts.end(),
        [&](const auto& shortcut){return Same(shortcut.id,entry.id);});
    if(custom!=options->shortcuts.end()) AppendMenuW(popup,MF_STRING,5,L"Remove shortcut");
    ++popups;
    const auto choice=TrackPopupMenu(popup,TPM_RETURNCMD|TPM_NONOTIFY,point.x,point.y,0,menu?menu:owner,nullptr);
    --popups;
    DestroyMenu(popup);
    if(choice==1) Pin(entry);
    if(choice==2 || choice==3) {
        if(const auto running=Running(entry,menuDisplay)) {
            Close();
            ShowWindowAsync(running,choice==3?SW_MINIMIZE:IsIconic(running)?SW_RESTORE:SW_SHOW);
            if(choice==2) SetForegroundWindow(running);
        }
    }
    if(choice==4) Launch(entry);
    if(choice==5) {
        std::erase_if(options->shortcuts,[&](const auto& item){return Same(item.id,entry.id);});
        std::erase_if(options->pins,[&](const auto& item){return Same(item.id,entry.id);});
        Changed();
    }
}

void ShellModule::State::Power(POINT point) {
    const auto popup=CreatePopupMenu();
    if(!popup) return;
    AppendMenuW(popup,MF_STRING,1,L"Lock");
    AppendMenuW(popup,MF_STRING,2,L"Sleep");
    AppendMenuW(popup,MF_STRING,3,L"Restart");
    AppendMenuW(popup,MF_STRING,4,L"Shut down");
    ++popups;
    const auto choice=TrackPopupMenu(popup,TPM_RETURNCMD|TPM_NONOTIFY,point.x,point.y,0,menu?menu:owner,nullptr);
    --popups;
    DestroyMenu(popup);
    if(!choice) return;
    const wchar_t* labels[]{L"",L"Lock this session?",L"Put this PC to sleep?",L"Restart this PC?",L"Shut down this PC?"};
    if(choice>1) {
        ++popups;
        const auto confirmed=MessageBoxW(menu?menu:owner,labels[choice],L"Eclipse power",MB_OKCANCEL|MB_ICONQUESTION|MB_DEFBUTTON2);
        --popups;
        if(confirmed!=IDOK) return;
    }
    bool ok=choice==1 && LockWorkStation();
    if(choice>1 && EnableShutdownPrivilege()) {
        if(choice==2) ok=SetSuspendState(FALSE,FALSE,FALSE)!=FALSE;
        else ok=ExitWindowsEx(choice==3?EWX_REBOOT:EWX_POWEROFF,SHTDN_REASON_MAJOR_APPLICATION|SHTDN_REASON_FLAG_PLANNED)!=FALSE;
    }
    if(ok) Close();else {status=L"Windows did not accept the power action.";PaintMenu();}
}

void ShellModule::State::MenuClick(LPARAM point, bool context) {
    RECT bounds{};GetClientRect(menu,&bounds);
    const float scale=96.f/static_cast<float>(GetDpiForWindow(menu));
    const float x=GET_X_LPARAM(point)*scale,y=GET_Y_LPARAM(point)*scale;
    const float w=bounds.right*scale,h=bounds.bottom*scale;
    POINT cursor{};GetCursorPos(&cursor);
    if(!context && y<47 && x>w-47){Close(true);return;}
    if(!context && y>=99 && y<126 && x>=18 && x<w-18) {filter=std::min(5,static_cast<int>((x-18)/((w-36)/6)));status.clear();Filter();return;}
    if(!context && y>=h-40) {
        if(x>w-140) {Power(cursor);return;}
        const auto url=IndexUri(query);
        if(reinterpret_cast<INT_PTR>(ShellExecuteW(menu,L"open",url.c_str(),nullptr,nullptr,SW_SHOWNORMAL))>32) Close();
        else {status=L"Windows Search is unavailable.";PaintMenu();}
        return;
    }
    if(!context && options->widgets && y>=h-78 && y<h-44) {
        const auto snapshot=media->Snapshot();
        if(snapshot.available && (snapshot.playing?snapshot.canPause:snapshot.canPlay))
            media->Request(snapshot.playing?MediaAction::Pause:MediaAction::Play,snapshot.revision);
        return;
    }
    for(size_t i=0;i<rows.size();++i) {
        const auto& box=rows[i];
        if(x<box.left || x>=box.right || y<box.top || y>=box.bottom) continue;
        const auto entry=results[static_cast<size_t>(scroll)+i];
        if(context) MenuContext(entry,cursor);else Launch(entry);
        break;
    }
}

LRESULT CALLBACK ShellModule::State::MenuProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if(message==WM_NCCREATE) SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* state=reinterpret_cast<State*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(!state || state->menu!=window) return DefWindowProcW(window,message,wp,lp);
    switch(message) {
    case WM_ACTIVATE:
        if(LOWORD(wp)!=WA_INACTIVE) state->launcherFocused=true;
        else if(state->launcherFocused && !state->popups) PostMessageW(window,WM_CLOSE,1,0);
        return 0;
    case WM_GETDLGCODE: return DLGC_WANTALLKEYS;
    case WM_KEYDOWN:
        if(wp==VK_ESCAPE){state->Close(true);return 0;}
        if(wp==VK_RETURN) {
            if(!state->results.empty()) state->Launch(state->results[state->selected]);
            else if(!state->query.empty()) {
                const auto uri=IndexUri(state->query);
                if(reinterpret_cast<INT_PTR>(ShellExecuteW(window,L"open",uri.c_str(),nullptr,nullptr,SW_SHOWNORMAL))>32) state->Close();
            }
            return 0;
        }
        if(wp==VK_TAB) {state->filter=(state->filter+((GetKeyState(VK_SHIFT)&0x8000)?5:1))%6;state->status.clear();state->Filter();return 0;}
        if(wp==VK_F2 && !state->results.empty()){state->Pin(state->results[state->selected]);return 0;}
        if(wp=='R' && (GetKeyState(VK_CONTROL)&0x8000)) {
            state->apps=InstalledApps();state->Filter();return 0;
        }
        if(wp==VK_DOWN || wp==VK_UP || wp==VK_LEFT || wp==VK_RIGHT || wp==VK_PRIOR || wp==VK_NEXT) {
            const int step=wp==VK_DOWN?state->columns:wp==VK_UP?-state->columns:wp==VK_LEFT?-1:wp==VK_RIGHT?1:
                wp==VK_PRIOR?-state->capacity:state->capacity;
            state->selected=std::clamp(state->selected+step,0,std::max(0,static_cast<int>(state->results.size())-1));
            state->PaintMenu();return 0;
        }
        if(wp=='V' && (GetKeyState(VK_CONTROL)&0x8000) && OpenClipboard(window)) {
            if(const auto memory=GetClipboardData(CF_UNICODETEXT)) {
                if(const auto* text=static_cast<const wchar_t*>(GlobalLock(memory))) {
                    for(size_t i=0;text[i] && text[i]>=32 && state->query.size()<128;++i) state->query+=text[i];
                    GlobalUnlock(memory);
                }
            }
            CloseClipboard();state->Filter();return 0;
        }
        break;
    case WM_CHAR:
        if(wp==VK_BACK && !state->query.empty()) {
            const auto last=state->query.back();state->query.pop_back();
            if(last>=0xDC00 && last<=0xDFFF && !state->query.empty() && state->query.back()>=0xD800 && state->query.back()<=0xDBFF) state->query.pop_back();
        } else if(wp>=32 && wp!=127 && state->query.size()<128) state->query+=static_cast<wchar_t>(wp);
        else return 0;
        state->Filter();return 0;
    case WM_MOUSEWHEEL:
        state->selected=std::clamp(state->selected+(GET_WHEEL_DELTA_WPARAM(wp)>0?-3:3)*state->columns,0,
                                   std::max(0,static_cast<int>(state->results.size())-1));
        state->PaintMenu();return 0;
    case WM_TIMER: if(wp==IndexDelay) {state->PollIndex();return 0;} break;
    case WM_LBUTTONUP: state->MenuClick(lp,false);return 0;
    case WM_RBUTTONUP: state->MenuClick(lp,true);return 0;
    case WM_DPICHANGED: state->PaintMenu();return 0;
    case WM_CLOSE: state->Close(wp==0);return 0;
    default: break;
    }
    return DefWindowProcW(window,message,wp,lp);
}

void ShellModule::State::Stop() {
    RestoreNativeTaskbar();
    enabled=false;
    if(hotkey) UnregisterHotKey(owner,ShellHotKey);
    hotkey=false;key=0;modifiers=0;
    Watch(false);ClosePreview();Close();
    docks.clear();displays.clear();windows.clear();apps.clear();wallpaper.reset();wallpaperPath.clear();discovered=false;
}

void ShellModule::State::RestoreNativeTaskbar() {
    if(!options || !ownsTaskbar) return;
    if(options->nativeTaskbarOriginal>=0 && !SetTaskbarAutoHide(options->nativeTaskbarOriginal)) {
        nativeTaskbarAvailable=false;
        return;
    }
    options->nativeTaskbarOriginal=-1;
    ownsTaskbar=false;
    save();
}

void ShellModule::State::ApplyNativeTaskbar() {
    nativeTaskbarAvailable=true;
    if(!enabled || options->nativeTaskbar==0) {RestoreNativeTaskbar();return;}
    const int before=TaskbarAutoHide();
    if(before<0) {nativeTaskbarAvailable=false;return;}
    const int desired=options->nativeTaskbar==1?1:0;
    if(before==desired) return;
    if(!ownsTaskbar) {
        options->nativeTaskbarOriginal=before;
        if(!save()) {
            options->nativeTaskbarOriginal=-1;
            nativeTaskbarAvailable=false;
            return;
        }
        ownsTaskbar=true;
    }
    nativeTaskbarAvailable=SetTaskbarAutoHide(desired);
}

ShellModule::ShellModule():state_(std::make_unique<State>()) {}
ShellModule::~ShellModule(){state_->save=[] {return true;};Stop();}
bool ShellModule::Initialize(HINSTANCE instance, HWND owner, Graphics& graphics, MediaService& media, ShellSettings& settings,std::function<bool()> save) {
    auto& s=*state_;
    s.instance=instance;s.owner=owner;s.graphics=&graphics;s.media=&media;s.options=&settings;s.save=std::move(save);
    WNDCLASSEXW type{sizeof(type)};
    type.hInstance=instance;type.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if constexpr (DockAvailable) {
        type.lpszClassName=DockClass;type.lpfnWndProc=State::DockProc;
        if(!RegisterClassExW(&type)) return false;
    }
    type.lpszClassName=MenuClass;type.lpfnWndProc=State::MenuProc;
    if(!RegisterClassExW(&type)) return false;
    if constexpr (DockAvailable) {
        type.lpszClassName=PreviewClass;type.lpfnWndProc=DefWindowProcW;
        type.hbrBackground=static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        if(!RegisterClassExW(&type)) return false;
    }
    // A previous process may have exited before restoring the taskbar.
    s.ownsTaskbar=settings.nativeTaskbarOriginal>=0;
    s.RestoreNativeTaskbar();
    return true;
}

void ShellModule::Apply(bool enabled, bool gaming, bool motion, Color accent, bool contrast, std::wstring image) {
    auto& s=*state_;
    if(!s.options) return;
    if(!enabled) {s.Stop();return;}
    const bool open=s.menu!=nullptr;
    const auto monitor=s.menuDisplay;
    if(open) s.Close();
    s.enabled=true;s.gaming=gaming;s.motion=motion;s.accent=accent;s.contrast=contrast;
    s.ApplyNativeTaskbar();
    if(s.options->wallpaperAccent || (s.options->appearance==3 && s.options->blur)) {
        if(image.empty() || _wcsicmp(std::filesystem::path(image).extension().c_str(),L".mp4")==0) image=DesktopImage();
        if(image!=s.wallpaperPath) {
            s.wallpaper.reset();s.wallpaperPath=image;
            const auto path=std::filesystem::path(image);
            if(path.is_absolute() && !image.starts_with(L"\\\\")) {
                std::ifstream file(path,std::ios::binary|std::ios::ate);
                const auto size=file.tellg();
                if(size>0 && size<=8*1024*1024) {
                    auto bytes=std::make_shared<std::vector<std::uint8_t>>(static_cast<size_t>(size));
                    file.seekg(0);
                    if(file.read(reinterpret_cast<char*>(bytes->data()),size)) s.wallpaper=std::move(bytes);
                }
            }
        }
    } else {s.wallpaper.reset();s.wallpaperPath.clear();}
    s.Watch(DockAvailable && s.options->dock);
    constexpr UINT bindings[]{MOD_CONTROL|MOD_ALT,MOD_CONTROL|MOD_SHIFT,MOD_ALT|MOD_SHIFT};
    const UINT mods=bindings[s.options->modifier], key=static_cast<UINT>(s.options->shortcut);
    if(s.hotkey && (!s.options->hotkey || s.key!=key || s.modifiers!=mods)) {
        UnregisterHotKey(s.owner,ShellHotKey);s.hotkey=false;
    }
    s.key=key;s.modifiers=mods;
    s.Rebuild();
    if(open) s.Show(monitor);
}

void ShellModule::MonitorsChanged() { auto& s=*state_;if(s.enabled){s.ApplyNativeTaskbar();s.Close();s.Rebuild();} }
void ShellModule::Refresh() {
    auto& s=*state_;
    if(!s.enabled || s.docks.empty()) return;
    const bool changed=s.CollectWindows();
    for(auto& dock:s.docks) s.UpdateVisibility(*dock,changed);
}
void ShellModule::Toggle() {
    auto& s=*state_;if(!s.enabled)return;
    if(s.menu){s.Close(true);return;}
    POINT cursor{};GetCursorPos(&cursor);s.Show(MonitorFromPoint(cursor,MONITOR_DEFAULTTONEAREST));
}
void ShellModule::MediaChanged() {if(state_->menu && state_->options->widgets)state_->PaintMenu();}
void ShellModule::Stop(){state_->Stop();}
bool ShellModule::ShortcutAvailable() const{return state_->hotkey;}
bool ShellModule::NativeTaskbarAvailable() const{return state_->nativeTaskbarAvailable;}
bool ShellModule::IsOpen() const{return state_->menu!=nullptr;}
