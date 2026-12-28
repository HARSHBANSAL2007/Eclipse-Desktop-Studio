#include "island.h"
#include "brim_layout.h"

#include <dwmapi.h>
#include <shellscalingapi.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cwchar>

namespace {
constexpr wchar_t WindowClass[] = L"Eclipse.Island";
constexpr UINT_PTR Animation = 1, Progress = 3, Clock = 4, Notice = 5, Bars = 6, Peek = 7, AppNotice = 8, PulseTimer = 9;
thread_local HWND islandWindow = nullptr;

int DisplayId(std::wstring_view device) {
    const auto start = device.find_first_of(L"0123456789");
    if (start == std::wstring_view::npos) return 0;
    int id = 0;
    for (size_t index = start; index < device.size() && device[index] >= L'0' && device[index] <= L'9'; ++index) {
        id = id * 10 + (device[index] - L'0');
        if (id > 9999) return 0;
    }
    return id;
}

BOOL CALLBACK CollectDisplay(HMONITOR monitor, HDC, LPRECT, LPARAM pointer) {
    auto& displays = *reinterpret_cast<std::vector<IslandDisplay>*>(pointer);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return TRUE;
    const int id = DisplayId(info.szDevice);
    std::wstring label = L"Display " + std::to_wstring(id);
    if (info.dwFlags & MONITORINFOF_PRIMARY) label += L" (primary)";
    displays.push_back({id, monitor, info.rcMonitor, info.rcWork, std::move(label)});
    return TRUE;
}

Color SystemColor(int index) {
    const auto c = GetSysColor(index);
    return (static_cast<Color>(GetRValue(c)) << 16) | (static_cast<Color>(GetGValue(c)) << 8) | GetBValue(c);
}

bool Contains(Rect bounds, Point point) {
    return point.x >= bounds.left && point.x < bounds.right && point.y >= bounds.top && point.y < bounds.bottom;
}

bool RoundedContains(Rect bounds, float radius, Point point) {
    if (!Contains(bounds, point)) return false;
    const float dx = point.x - std::clamp(point.x, bounds.left + radius, bounds.right - radius);
    const float dy = point.y - std::clamp(point.y, bounds.top + radius, bounds.bottom - radius);
    return dx * dx + dy * dy <= radius * radius;
}

std::wstring LocalTime() {
    wchar_t text[48]{};
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, nullptr, nullptr, text, ARRAYSIZE(text));
    return text;
}

}

std::vector<IslandDisplay> IslandDisplays() {
    std::vector<IslandDisplay> displays;
    EnumDisplayMonitors(nullptr, nullptr, CollectDisplay, reinterpret_cast<LPARAM>(&displays));
    std::sort(displays.begin(), displays.end(), [](const auto& first, const auto& second) { return first.id < second.id; });
    return displays;
}

Color IslandAccent(const IslandSettings& settings, Color dashboardAccent) {
    constexpr Color choices[] = {0xf1ae83, 0x9bcee9, 0xc5d998};
    if (settings.color == 0) return 0x7ae0ff;
    if (settings.color == 4) return dashboardAccent;
    return choices[static_cast<size_t>(settings.color - 1)];
}

void DrawIslandShell(Surface& surface, Rect body, float radius, const IslandSettings& settings, Color accent,
                     bool highContrast, bool shadow) {
    if (shadow && !highContrast) {
        surface.Fill({body.left - 2, body.top, body.right + 2, body.bottom + 4}, 0x000000, radius + 2, 0.13f);
    }
    const float opacity = highContrast ? 1.0f : static_cast<float>(settings.opacity) / 100;
    surface.Fill(body, highContrast ? SystemColor(COLOR_WINDOW) : settings.glass ? 0x161920 : 0x090b10,
                 radius, settings.glass && !highContrast ? opacity * 0.86f : opacity);
    if (settings.glass && !highContrast) {
        surface.Outline({body.left + 1.5f, body.top + 1.5f, body.right - 1.5f, body.bottom - 1.5f},
                        0xffffff, std::max(radius - 1, 0.0f), 0.12f);
    }
    surface.Outline(body, highContrast ? SystemColor(COLOR_WINDOWTEXT) : 0xffffff, radius, highContrast ? 1.0f : 0.09f);
    if (settings.color && !highContrast) surface.Outline(body, accent, radius, 0.28f);
}

bool Island::Initialize(HINSTANCE instance, HWND dashboard) {
    instance_ = instance;
    dashboard_ = dashboard;
    WNDCLASSEXW type{sizeof(type)};
    type.hInstance = instance_;
    type.lpfnWndProc = Procedure;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = WindowClass;
    return RegisterClassExW(&type) != 0;
}

bool Island::Apply(const IslandSettings& settings, bool enabled, Color accent, bool motion, bool highContrast) {
    const bool first = !window_;
    const int priorBehavior = settings_.behavior;
    const bool zChanged = first || settings_.topmost != settings.topmost;
    const bool resetNotice = settings.notificationPrivacy != settings_.notificationPrivacy ||
                             settings.notificationExclusions != settings_.notificationExclusions ||
                             !settings.appNotifications || settings.gaming;
    settings_ = settings;
    accent_ = IslandAccent(settings_, accent);
    motion_ = motion;
    highContrast_ = highContrast;
    if (!enabled) { Stop(); return true; }
    if (!first && resetNotice) ClearNotification();
    if (!first && settings_.gaming) { toast_.clear(); KillTimer(window_, Notice); }

    if (first) {
        if (!CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, WindowClass, L"Eclipse Island", WS_POPUP,
                             0, 0, 1, 1, nullptr, nullptr, instance_, this)) return false;
        islandWindow = window_;
        RegisterShelfDrop();
        foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, WindowEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
        locationHook_ = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, WindowEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
        track_ = media_.Snapshot();
        audio_.Start(window_);
        sound_ = audio_.Read();
        havePower_ = GetSystemPowerStatus(&power_) != FALSE;
        expanded_ = settings_.behavior == 2;
        progress_ = expanded_ ? 1.0f : 0.0f;
        ScheduleClock();
    } else if (priorBehavior != settings_.behavior) SetExpanded(settings_.behavior == 2 || (settings_.behavior == 0 && hovered_));

    if (!motion_ && animating_) {
        KillTimer(window_, Animation);
        progress_ = expanded_ ? 1.0f : 0.0f;
        animating_ = false;
    }
    if (!motion_) { KillTimer(window_, PulseTimer); pulseStart_ = 0; }
    if (!animating_ && closingNotification_) { notification_.reset(); closingNotification_ = false; }
    if (zChanged) {
        SetWindowPos(window_, settings_.topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    Reposition();
    CheckVisibility();
    if (!hidden_ && !Render()) { Stop(); return false; }
    if (!hidden_) ShowWindow(window_, SW_SHOWNOACTIVATE);
    UpdateTimers();
    return true;
}

void Island::Stop() {
    if (!window_) return;
    if (foregroundHook_) UnhookWinEvent(foregroundHook_);
    if (locationHook_) UnhookWinEvent(locationHook_);
    foregroundHook_ = locationHook_ = nullptr;
    islandWindow = nullptr;
    UnregisterShelfDrop();
    audio_.Stop();
    controls_.Stop();
    DestroyWindow(window_);
    layer_.Reset();
    track_ = {};
    quick_ = {};
    display_ = {};
    hot_ = Hit::None;
    toast_.clear();
    notification_.reset();
    restoreExpansion_ = closingNotification_ = false;
    pulseStart_ = 0;
    hidden_ = hovered_ = expanded_ = animating_ = progressTimer_ = barsTimer_ = false;
    visibilityQueued_ = false;
    progress_ = 0;
    peekUntil_ = 0;
    panel_ = PanelMode::Media;
    drag_ = Hit::None;
    shelfPress_ = Hit::None;
    dropping_ = false;
    libraryNotice_.clear();
    agentSessions_.clear();
    activities_ = {};
}

HMONITOR Island::ActiveDisplay() const {
    const HWND foreground = GetForegroundWindow();
    DWORD process = 0;
    if (foreground) GetWindowThreadProcessId(foreground, &process);
    if (process && process != GetCurrentProcessId() && foreground != GetShellWindow() && !IsIconic(foreground)) {
        return MonitorFromWindow(foreground, MONITOR_DEFAULTTONEAREST);
    }
    return display_.monitor;
}

void Island::Reposition() {
    const auto displays = IslandDisplays();
    if (displays.empty()) { display_ = {}; return; }
    const auto active = settings_.monitor < 0 ? ActiveDisplay() : nullptr;
    auto selected = std::find_if(displays.begin(), displays.end(), [this, active](const auto& item) {
        return active ? item.monitor == active : item.id == settings_.monitor;
    });
    if (selected == displays.end()) {
        const HMONITOR primary = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
        selected = std::find_if(displays.begin(), displays.end(), [primary](const auto& item) { return item.monitor == primary; });
    }
    display_ = selected == displays.end() ? displays.front() : *selected;
    UINT x = 96, y = 96;
    dpi_ = SUCCEEDED(GetDpiForMonitor(display_.monitor, MDT_EFFECTIVE_DPI, &x, &y)) ? x : GetDpiForSystem();
    const auto scale = 96.0f / static_cast<float>(dpi_);
    const float maximumWidth = static_cast<float>(display_.work.right - display_.work.left) * scale - 2 * brim::Side;
    const float maximumHeight = static_cast<float>(display_.work.bottom - display_.work.top) * scale - brim::Top - brim::Tail;
    layoutWidth_ = std::clamp(maximumWidth, 280.0f, static_cast<float>(settings_.width));
    layoutHeight_ = std::clamp(maximumHeight, 216.0f, static_cast<float>(settings_.height));
}

void Island::DisplaysChanged() {
    if (!window_) return;
    Reposition();
    CheckVisibility();
    if (!hidden_) Render();
}

bool CoversDisplay(HWND foreground, const IslandDisplay& display) {
    if (!display.monitor || !foreground || foreground == GetShellWindow() || IsIconic(foreground)) return false;
    DWORD process = 0;
    GetWindowThreadProcessId(foreground, &process);
    if (process == GetCurrentProcessId()) return false;
    if (IsZoomed(foreground) && (GetWindowLongPtrW(foreground, GWL_STYLE) & WS_CAPTION) == WS_CAPTION) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(foreground, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
    RECT box{};
    if (FAILED(DwmGetWindowAttribute(foreground, DWMWA_EXTENDED_FRAME_BOUNDS, &box, sizeof(box))) &&
        !GetWindowRect(foreground, &box)) return false;
    const auto& area = display.bounds;
    return box.left <= area.left + 2 && box.top <= area.top + 2 && box.right >= area.right - 2 && box.bottom >= area.bottom - 2;
}

void Island::CheckVisibility() {
    const bool hide = locked_ || ((settings_.fullscreen || settings_.gaming) && CoversDisplay(GetForegroundWindow(), display_));
    if (hide == hidden_) return;
    hidden_ = hide;
    if (hidden_) {
        ShowWindow(window_, SW_HIDE);
        hovered_ = false;
        hot_ = Hit::None;
        KillTimer(window_, Animation);
        KillTimer(window_, Leave);
        KillTimer(window_, Clock);
        KillTimer(window_, Peek);
        KillTimer(window_, PulseTimer);
        KillTimer(window_, Notice);
        pulseStart_ = 0;
        toast_.clear();
        ClearNotification();
        peekUntil_ = 0;
        if (GetCapture() == window_) ReleaseCapture();
        if (settings_.behavior == 0) expanded_ = false;
        animating_ = false;
        progress_ = expanded_ ? 1.0f : 0.0f;
        layer_.Reset();
    } else {
        if (Render()) ShowWindow(window_, SW_SHOWNOACTIVATE);
        ScheduleClock();
    }
    UpdateTimers();
}

void Island::SessionLocked(bool locked) {
    locked_ = locked;
    if (window_) CheckVisibility();
}

void Island::PresentNotification(IslandNotification card) {
    if (!window_ || hidden_ || settings_.gaming || !settings_.appNotifications || dropping_ || draggingOut_ ||
        drag_ != Hit::None || shelfPress_ != Hit::None) return;
    std::wstring_view list = settings_.notificationExclusions;
    while (!list.empty()) {
        const auto split = list.find(L'|');
        auto entry = list.substr(0, split);
        const auto first = entry.find_first_not_of(L" \t");
        if (first != std::wstring_view::npos) {
            entry = entry.substr(first, entry.find_last_not_of(L" \t") - first + 1);
            for (const auto* match : {&card.app, &card.appId}) {
                if (CompareStringOrdinal(entry.data(), static_cast<int>(entry.size()), match->data(),
                                         static_cast<int>(match->size()), TRUE) == CSTR_EQUAL) return;
            }
        }
        if (split == std::wstring_view::npos) break;
        list.remove_prefix(split + 1);
    }
    if (settings_.notificationPrivacy) card.message.clear();
    if (settings_.notificationPrivacy == 2) card.title.clear();
    if (!notification_) restoreExpansion_ = expanded_ && !peekUntil_;
    KillTimer(window_, Peek);
    KillTimer(window_, Leave);
    KillTimer(window_, Notice);
    peekUntil_ = 0;
    toast_.clear();
    closingNotification_ = false;
    notification_ = std::move(card);
    if (!SetTimer(window_, AppNotice, static_cast<UINT>(settings_.notificationSeconds * 1000), nullptr)) {
        notification_.reset();
        return;
    }
    Pulse();
    SetExpanded(true);
    Render();
}

void Island::ClearNotification() {
    if (!notification_ || !window_) return;
    KillTimer(window_, AppNotice);
    const bool restore = settings_.behavior == 2 || (settings_.behavior == 1 ? restoreExpansion_ : hovered_);
    notification_.reset();
    closingNotification_ = false;
    SetExpanded(restore);
    if (!hidden_) Render();
}

void Island::Pulse() {
    if (motion_ && !hidden_ && SetTimer(window_, PulseTimer, 16, nullptr)) pulseStart_ = GetTickCount64();
}

float Island::PulseProgress() const {
    if (!pulseStart_ || !motion_) return 1;
    const auto t = std::min(1.0f, static_cast<float>(GetTickCount64() - pulseStart_) / static_cast<float>(settings_.speed));
    return 1 - (1 - t) * (1 - t) * (1 - t);
}

void Island::MediaUpdated(const MediaSnapshot& track) {
    if (!window_) return;
    const bool compactChanged = track.title != track_.title || track.available != track_.available || track.playing != track_.playing;
    const bool expandedChanged = compactChanged || track.artist != track_.artist || track.source != track_.source ||
        track.notice != track_.notice || track.connecting != track_.connecting || track.artwork != track_.artwork ||
        track.sessions != track_.sessions || track.canPlay != track_.canPlay || track.canPause != track_.canPause ||
        track.canToggle != track_.canToggle || track.canNext != track_.canNext || track.canPrevious != track_.canPrevious ||
        track.canSeek != track_.canSeek || track.end != track_.end || (!track.playing && track.position != track_.position);
    const bool newTrack = !track.title.empty() && track.title != track_.title;
    if (track.title != track_.title || track.source != track_.source) {
        const std::wstring name = track.title.empty() ? L"Eclipse Island" : L"Eclipse Island · " + track.title.substr(0, 200);
        SetWindowTextW(window_, name.c_str());
    }
    track_ = track;
    if (newTrack && !hidden_ && !notification_ && !settings_.gaming) Pulse();
    if (newTrack && !hidden_ && !notification_ && !settings_.gaming && settings_.peek && settings_.behavior == 0 && !hovered_ && !dropping_ && !draggingOut_ && toast_.empty()) {
        peekUntil_ = GetTickCount64() + 3000;
        panel_ = PanelMode::Media;
        SetTimer(window_, Peek, 3000, nullptr);
        SetExpanded(true);
    }
    UpdateTimers();
    if (!hidden_ && (progress_ > 0.45f ? panel_ == PanelMode::Media && expandedChanged : compactChanged || expandedChanged)) Render();
}

void Island::SetLyricLine(std::wstring_view line) {
    if (lyricLine_ == line) return;
    lyricLine_ = line;
    if (window_ && !hidden_ && expanded_ && panel_ == PanelMode::Media) Render();
}

void Island::PowerChanged() {
    if (!window_) return;
    SYSTEM_POWER_STATUS value{};
    const bool valid = GetSystemPowerStatus(&value) != FALSE;
    if (valid && havePower_ && value.ACLineStatus != power_.ACLineStatus && value.ACLineStatus < 2) {
        Toast(value.ACLineStatus ? L"Plugged in" : L"On battery", false, L"\uE83E",
              value.BatteryLifePercent <= 100 ? static_cast<float>(value.BatteryLifePercent) / 100 : -1, settings_.powerPopup != 0);
    }
    if (valid && havePower_ && power_.BatteryLifePercent > 15 && value.BatteryLifePercent <= 15) {
        Toast(L"Battery low", false, L"\uE850", static_cast<float>(value.BatteryLifePercent) / 100, settings_.powerPopup != 0);
    }
    if (valid == havePower_ && value.ACLineStatus == power_.ACLineStatus && value.BatteryLifePercent == power_.BatteryLifePercent) return;
    power_ = value;
    havePower_ = valid;
    if (panel_ == PanelMode::System && expanded_) controls_.Refresh(window_);
    if (!hidden_) Render();
}

void Island::ScheduleClock() {
    if (hidden_) return;
    SYSTEMTIME now{};
    GetLocalTime(&now);
    SetTimer(window_, Clock, 60000 - (now.wSecond * 1000u + now.wMilliseconds), nullptr);
}

void Island::UpdateTimers() {
    const bool run = !hidden_ && expanded_ && panel_ == PanelMode::Media && track_.playing && track_.end > track_.start;
    if (progressTimer_ != run) {
        if (run) progressTimer_ = SetTimer(window_, Progress, 500, nullptr) != 0;
        else { KillTimer(window_, Progress); progressTimer_ = false; }
    }
    const bool bars = !hidden_ && !expanded_ && !settings_.gaming && !notification_ && motion_ && track_.playing && !track_.title.empty() && toast_.empty();
    if (barsTimer_ != bars) {
        if (bars) barsTimer_ = SetTimer(window_, Bars, 66, nullptr) != 0;
        else { KillTimer(window_, Bars); barsTimer_ = false; }
    }
}

void Island::SetExpanded(bool expanded) {
    if (expanded == expanded_) return;
    expanded_ = expanded;
    animationFrame_ = GetTickCount64();
    animating_ = motion_ && !hidden_ && SetTimer(window_, Animation, 16, nullptr) != 0;
    if (!animating_) {
        KillTimer(window_, Animation);
        progress_ = expanded_ ? 1.0f : 0.0f;
    }
    UpdateTimers();
    if (!hidden_) Render();
}

bool Island::Render() {
    if (!window_ || !display_.monitor || hidden_) return hidden_;
    const float scale = static_cast<float>(dpi_) / 96;
    const float compact = std::min(layoutWidth_, static_cast<float>(settings_.compactWidth));
    const float width = std::lerp(compact, layoutWidth_, progress_);
    const float height = std::lerp(brim::CompactHeight, layoutHeight_, progress_);
    const auto pixelWidth = static_cast<UINT>(std::ceil((layoutWidth_ + 2 * brim::Side) * scale));
    const auto pixelHeight = static_cast<UINT>(std::ceil((layoutHeight_ + brim::Top + brim::Tail) * scale));
    const auto& work = display_.work;
    const LONG travel = std::max(0L, work.right - work.left - static_cast<LONG>(pixelWidth));
    const LONG yLimit = std::max(0L, work.bottom - work.top - static_cast<LONG>(pixelHeight));
    const POINT origin{work.left + MulDiv(travel, settings_.horizontal, 100),
                       work.top + std::min(yLimit, static_cast<LONG>(std::lround((static_cast<float>(settings_.vertical) - brim::Top) * scale)))};
    auto* surface = layer_.Begin(pixelWidth, pixelHeight, dpi_);
    if (!surface) return false;
    body_ = Box(brim::Side + (layoutWidth_ - width) * 0.5f, brim::Top, width, height);
    radius_ = std::lerp(std::min(static_cast<float>(settings_.radius), brim::CompactHeight / 2),
                        static_cast<float>(settings_.radius), progress_);
    layer_.LoadImage(notification_ ? notification_->icon : track_.artwork);
    DrawIslandShell(*surface, body_, radius_, settings_, accent_, highContrast_, true);
    if (!notification_ && settings_.glass && !highContrast_) layer_.Image(body_, radius_, 0.18f, true);
    const auto settled = Box(brim::Side, brim::Top, layoutWidth_, layoutHeight_);
    const auto compactBody = Box(brim::Side + (layoutWidth_ - compact) * 0.5f, brim::Top, compact, brim::CompactHeight);
    const auto color = settings_.color == 0 && layer_.ImageAccent() ? layer_.ImageAccent() : accent_;
    const bool popup = (!toast_.empty() || notification_) && progress_ < 0.40f;
    if (!notification_ && !track_.title.empty() && !popup && (panel_ == PanelMode::Media || progress_ < 0.5f)) {
        if (progress_ < 1 && !highContrast_) surface->Gradient(body_, radius_, color, 0.43f * (1 - progress_));
        DrawCover(*surface, brim::Mix(brim::SmallCover(compactBody), brim::Panel(settled).Cover(), progress_),
                  std::lerp(7.0f, 16.0f, progress_));
    }
    const auto compactAlpha = std::max(0.0f, 1 - progress_ * 2.5f);
    if (compactAlpha > 0) DrawCompact(*surface, body_, compactAlpha);
    const auto panelAlpha = std::max(0.0f, progress_ * 2.5f - 1.5f);
    if (panelAlpha > 0) {
        surface->Clip(body_);
        if (notification_) DrawNotification(*surface, settled, panelAlpha * (closingNotification_ ? 1 : 0.70f + 0.30f * PulseProgress()));
        else DrawExpanded(*surface, settled, panelAlpha);
        surface->Unclip();
    }
    return layer_.Present(window_, origin);
}

Point Island::Local(LPARAM position) const {
    const float scale = 96.0f / static_cast<float>(dpi_);
    return {static_cast<float>(GET_X_LPARAM(position)) * scale, static_cast<float>(GET_Y_LPARAM(position)) * scale};
}

void Island::Toast(std::wstring message, bool render, const wchar_t* icon, float level, bool popup) {
    activities_[2] = std::move(activities_[1]);
    activities_[1] = std::move(activities_[0]);
    activities_[0] = {message, LocalTime(), icon};
    if (!popup || hidden_ || settings_.gaming || notification_) {
        if (render && !hidden_ && panel_ == PanelMode::Notes) Render();
        return;
    }
    toast_ = std::move(message);
    toastIcon_ = icon;
    toastFrom_ = toastLevel_ >= 0 && PulseProgress() < 1 ? std::lerp(toastFrom_, toastLevel_, PulseProgress()) :
                 toastLevel_ >= 0 ? toastLevel_ : 0;
    toastLevel_ = level;
    Pulse();
    SetTimer(window_, Notice, 2000, nullptr);
    if (settings_.behavior == 0 && !hovered_ && drag_ == Hit::None) SetExpanded(false);
    UpdateTimers();
    if (render && !hidden_) Render();
}

void Island::OpenSystem(const wchar_t* uri) {
    const auto result = ShellExecuteW(window_, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) <= 32) Toast(L"Windows Settings unavailable");
}

void Island::DragTo(Point point) {
    const auto rect = Geometry(drag_, Box(brim::Side, brim::Top, layoutWidth_, layoutHeight_));
    if (drag_ == Hit::Seek) {
        dragFraction_ = std::clamp((point.x - rect.left) / (rect.right - rect.left), 0.0f, 1.0f);
    } else if (drag_ == Hit::Volume || drag_ == Hit::Display) {
        const float level = std::clamp((rect.bottom - point.y) / (rect.bottom - rect.top), 0.0f, 1.0f);
        if (std::abs(level - dragFraction_) >= 0.015f) {
            dragFraction_ = level;
            if (drag_ == Hit::Display) controls_.SetBrightness(static_cast<int>(std::lround(level * 100.0f)));
            else if (audio_.SetVolume(level)) sound_ = audio_.Read();
        }
    }
    if (!hidden_) Render();
}

void Island::Activate(Hit hit, Point point) {
    if (notification_) {
        if (hit == Hit::DismissNotice) ClearNotification();
        return;
    }
    if (ActivateLibrary(hit)) return;
    switch (hit) {
    case Hit::Header:
        if (settings_.behavior != 2) { peekUntil_ = 0; KillTimer(window_, Peek); SetExpanded(!expanded_); }
        break;
    case Hit::Media: SelectPanel(PanelMode::Media); break;
    case Hit::Web: SelectPanel(PanelMode::Web); break;
    case Hit::Agents: SelectPanel(PanelMode::Agents); break;
    case Hit::Notes: SelectPanel(PanelMode::Notes); break;
    case Hit::Shelf: SelectPanel(PanelMode::Shelf); break;
    case Hit::View: SelectPanel(PanelMode::System); break;
    case Hit::Settings: PostMessageW(dashboard_, OpenIslandSettings, 0, 0); break;
    case Hit::Session: if (track_.sessions > 1) media_.Request(MediaAction::SwitchSession, track_.revision); break;
    case Hit::Previous: if (track_.canPrevious) media_.Request(MediaAction::Previous, track_.revision); break;
    case Hit::Next: if (track_.canNext) media_.Request(MediaAction::Next, track_.revision); break;
    case Hit::Play:
        if (track_.canToggle || (track_.playing ? track_.canPause : track_.canPlay)) {
            media_.Request(track_.playing ? MediaAction::Pause : MediaAction::Play, track_.revision);
        }
        break;
    case Hit::Seek:
        if (track_.canSeek) {
            const auto bar = Geometry(hit, body_);
            const auto fraction = std::clamp((point.x - bar.left) / (bar.right - bar.left), 0.0f, 1.0f);
            const auto target = track_.start + static_cast<std::int64_t>(static_cast<double>(track_.end - track_.start) * fraction);
            media_.Request(MediaAction::Seek, track_.revision, target);
        }
        break;
    case Hit::Volume: {
        if (sound_.volume < 0) break;
        const auto rect = Geometry(hit, body_);
        const bool ok = point.y > rect.bottom - 30 ? audio_.ToggleOutputMute() :
            audio_.SetVolume(std::clamp((rect.bottom - point.y) / (rect.bottom - rect.top), 0.0f, 1.0f));
        if (ok) {
            sound_ = audio_.Read();
            Toast(sound_.muted ? L"Muted" : L"Volume " + std::to_wstring(sound_.volume), true,
                  sound_.muted ? L"\uE74F" : L"\uE767", sound_.muted ? 0 : static_cast<float>(sound_.volume) / 100,
                  settings_.volumePopup != 0);
        } else Toast(L"Windows could not change volume");
        break;
    }
    case Hit::Microphone:
        if (sound_.microphoneAvailable) {
            if (audio_.ToggleMicrophone()) {
                sound_ = audio_.Read();
                Toast(sound_.microphoneMuted ? L"Microphone muted" : L"Microphone unmuted", true, L"\uE720", -1, settings_.micPopup != 0);
            } else Toast(L"Windows could not change microphone mute");
        }
        break;
    case Hit::Display:
        if (quick_.brightness < 0) OpenSystem(L"ms-settings:display");
        else {
            const auto rect = Geometry(hit, body_);
            const auto level = std::clamp((rect.bottom - point.y) / (rect.bottom - rect.top), 0.0f, 1.0f);
            controls_.SetBrightness(static_cast<int>(std::lround(level * 100.0f)));
        }
        break;
    case Hit::Wifi:
        if (quick_.wifi < 0) OpenSystem(L"ms-settings:network-wifi");
        else controls_.ToggleRadio(true);
        break;
    case Hit::Bluetooth:
        if (quick_.bluetooth < 0) OpenSystem(L"ms-settings:bluetooth");
        else controls_.ToggleRadio(false);
        break;
    case Hit::NightLight: OpenSystem(L"ms-settings:nightlight"); break;
    case Hit::Power: OpenSystem(L"ms-settings:batterysaver"); break;
    case Hit::PowerBattery:
    case Hit::PowerBalanced:
    case Hit::PowerPerformance:
        if (quick_.power < 0) OpenSystem(L"ms-settings:powersleep");
        else controls_.SetPower(static_cast<int>(hit) - static_cast<int>(Hit::PowerBattery));
        break;
    case Hit::Sound: OpenSystem(L"ms-settings:sound"); break;
    default: break;
    }
}

void CALLBACK Island::WindowEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (islandWindow && window && (event == EVENT_SYSTEM_FOREGROUND ||
        (object == OBJID_WINDOW && child == CHILDID_SELF && window == GetForegroundWindow()))) {
        auto* island = reinterpret_cast<Island*>(GetWindowLongPtrW(islandWindow, GWLP_USERDATA));
        if (island && !island->visibilityQueued_) {
            island->visibilityQueued_ = PostMessageW(islandWindow, IslandVisibilityChanged, 0, 0) != FALSE;
        }
    }
}

LRESULT CALLBACK Island::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* island = reinterpret_cast<Island*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        island = static_cast<Island*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        island->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(island));
    }
    return island ? island->Handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Island::Handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: ValidateRect(window_, nullptr); return 0;
    case WM_NCHITTEST: {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(window_, &point);
        const auto scale = 96.0f / static_cast<float>(dpi_);
        return RoundedContains(body_, radius_, {static_cast<float>(point.x) * scale, static_cast<float>(point.y) * scale}) ? HTCLIENT : HTTRANSPARENT;
    }
    case WM_MOUSEMOVE: {
        const auto point = Local(lParam);
        if (shelfPress_ != Hit::None && (wParam & MK_LBUTTON) &&
            (std::abs(point.x - shelfStart_.x) >= 6 || std::abs(point.y - shelfStart_.y) >= 6)) {
            const auto index = static_cast<size_t>(static_cast<int>(shelfPress_) - static_cast<int>(Hit::ShelfFirst));
            shelfPress_ = Hit::None;
            DragShelfItem(index);
            return 0;
        }
        if (!hovered_) {
            TRACKMOUSEEVENT request{sizeof(request), TME_LEAVE, window_, 0};
            hovered_ = TrackMouseEvent(&request) != FALSE;
            KillTimer(window_, Leave);
            if (settings_.behavior == 0) SetExpanded(true);
        }
        if (drag_ != Hit::None) { DragTo(point); return 0; }
        const auto hit = HitTest(point);
        if (hit != hot_) { hot_ = hit; if (!hidden_) Render(); }
        return 0;
    }
    case WM_MOUSELEAVE:
        hovered_ = false;
        hot_ = Hit::None;
        if (settings_.behavior == 0 && drag_ == Hit::None && !dropping_ && !draggingOut_) SetTimer(window_, Leave, 90, nullptr);
        if (!hidden_) Render();
        return 0;
    case WM_LBUTTONDOWN: {
        const auto point = Local(lParam);
        const auto hit = HitTest(point);
        if (hit >= Hit::ShelfFirst && hit < Hit::LibraryEnd) {
            shelfPress_ = hit;
            shelfStart_ = point;
            SetCapture(window_);
            return 0;
        }
        if ((hit == Hit::Seek && track_.canSeek) || (hit == Hit::Display && quick_.brightness >= 0) || (hit == Hit::Volume && sound_.volume >= 0 &&
            point.y <= Geometry(hit, body_).bottom - 30)) {
            drag_ = hit;
            dragFraction_ = -1;
            SetCapture(window_);
            DragTo(point);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        const auto point = Local(lParam);
        if (shelfPress_ != Hit::None) {
            const auto pressed = shelfPress_;
            shelfPress_ = Hit::None;
            if (GetCapture() == window_) ReleaseCapture();
            if (pressed == HitTest(point)) Activate(pressed, point);
            return 0;
        }
        if (drag_ == Hit::None) Activate(HitTest(point), point);
        else {
            const auto action = drag_;
            DragTo(point);
            drag_ = Hit::None;
            ReleaseCapture();
            if (action == Hit::Seek) Activate(action, point);
            if (!hovered_ && settings_.behavior == 0) SetTimer(window_, Leave, 90, nullptr);
            Render();
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        drag_ = Hit::None;
        shelfPress_ = Hit::None;
        if (!hovered_ && settings_.behavior == 0 && !dropping_ && !draggingOut_) SetTimer(window_, Leave, 90, nullptr);
        return 0;
    case WM_RBUTTONUP: {
        const auto hit = HitTest(Local(lParam));
        if (hit >= Hit::ShelfFirst && hit < Hit::LibraryEnd) {
            RemoveShelfItem(static_cast<size_t>(static_cast<int>(hit) - static_cast<int>(Hit::ShelfFirst)));
        } else PostMessageW(dashboard_, OpenIslandSettings, 0, 0);
        return 0;
    }
    case IslandEndpointChanged:
        audio_.Rebind();
        sound_ = audio_.Read();
        if (!hidden_) Render();
        return 0;
    case IslandQuickChanged:
        quick_ = controls_.Read();
        if (!quick_.notice.empty()) Toast(quick_.notice, false);
        if (!hidden_ && panel_ == PanelMode::System) Render();
        return 0;
    case IslandAudioChanged: {
        const auto sound = audio_.Read();
        if (drag_ != Hit::Volume && (sound.volume != sound_.volume || sound.muted != sound_.muted)) {
            Toast(sound.volume < 0 ? L"Output unavailable" : sound.muted ? L"Output muted" :
                  L"Volume " + std::to_wstring(sound.volume), false, sound.muted ? L"\uE74F" : L"\uE767",
                  sound.muted ? 0 : static_cast<float>(sound.volume) / 100, settings_.volumePopup != 0);
        } else if (sound.microphoneMuted != sound_.microphoneMuted) {
            Toast(sound.microphoneMuted ? L"Microphone muted" : L"Microphone unmuted", false, L"\uE720", -1, settings_.micPopup != 0);
        }
        sound_ = sound;
        if (!hidden_) Render();
        return 0;
    }
    case IslandVisibilityChanged: {
        visibilityQueued_ = false;
        const bool moved = settings_.monitor < 0 && !dropping_ && !draggingOut_ && GetCapture() != window_ &&
                           ActiveDisplay() != display_.monitor;
        if (moved) Reposition();
        const bool wasVisible = !hidden_;
        CheckVisibility();
        if (moved && wasVisible && !hidden_) Render();
        return 0;
    }
    case WM_TIMECHANGE: ScheduleClock(); if (!hidden_) Render(); return 0;
    case WM_TIMER:
        switch (wParam) {
        case Animation: {
            const auto now = GetTickCount64();
            const auto elapsed = std::clamp<ULONGLONG>(now - animationFrame_, 1, 100);
            animationFrame_ = now;
            const float target = expanded_ ? 1.0f : 0.0f;
            progress_ = brim::Ease(progress_, target, static_cast<float>(elapsed), static_cast<float>(settings_.speed));
            if (std::abs(target - progress_) < 0.003f) {
                progress_ = target;
                KillTimer(window_, Animation);
                animating_ = false;
                if (closingNotification_) { notification_.reset(); closingNotification_ = false; }
            }
            break;
        }
        case Leave:
            KillTimer(window_, Leave);
            if (!notification_ && !hovered_ && settings_.behavior == 0 && drag_ == Hit::None && !dropping_ && !draggingOut_ &&
                GetTickCount64() >= peekUntil_) SetExpanded(false);
            return 0;
        case Clock: ScheduleClock(); break;
        case Notice: KillTimer(window_, Notice); toast_.clear(); UpdateTimers(); break;
        case AppNotice:
            KillTimer(window_, AppNotice);
            if (motion_ && settings_.behavior != 2 && !(settings_.behavior == 1 ? restoreExpansion_ : hovered_)) {
                closingNotification_ = true;
                SetExpanded(false);
                if (!animating_) ClearNotification();
            } else ClearNotification();
            return 0;
        case PulseTimer: if (PulseProgress() >= 1) { KillTimer(window_, PulseTimer); pulseStart_ = 0; } break;
        case Progress: break;
        case Bars: break;
        case Peek: KillTimer(window_, Peek); peekUntil_ = 0; if (!notification_ && !hovered_ && settings_.behavior == 0) SetExpanded(false); return 0;
        default: return 0;
        }
        if (!hidden_) Render();
        return 0;
    case WM_CLOSE: return 0;
    case WM_NCDESTROY: {
        const auto old = window_;
        window_ = nullptr;
        return DefWindowProcW(old, message, wParam, lParam);
    }
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
