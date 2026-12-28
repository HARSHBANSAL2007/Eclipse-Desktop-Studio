#include "modules.h"

#include <dwmapi.h>
#include <windowsx.h>
#include <algorithm>

namespace {
constexpr wchar_t ClockClass[] = L"Eclipse.DesktopClock";
constexpr int ClockWidth = 234;
constexpr int ClockHeight = 118;
constexpr UINT_PTR ClockTimer = 1;

Color SystemColor(int index) {
    const auto color = GetSysColor(index);
    return (static_cast<Color>(GetRValue(color)) << 16) |
           (static_cast<Color>(GetGValue(color)) << 8) | GetBValue(color);
}
}

Modules::~Modules() { Stop(); }

bool Modules::Initialize(HINSTANCE instance, HWND dashboard) {
    instance_ = instance;
    dashboard_ = dashboard;
    WNDCLASSEXW type{sizeof(type)};
    type.hInstance = instance;
    type.lpfnWndProc = ClockProcedure;
    type.hCursor = LoadCursorW(nullptr, IDC_SIZEALL);
    type.lpszClassName = ClockClass;
    return RegisterClassExW(&type) != 0;
}

bool Modules::SetClockEnabled(bool enabled, const Settings& settings, Color accent) {
    if (!enabled) {
        Stop();
        return true;
    }
    if (clock_) return true;
    accent_ = accent;

    MONITORINFO monitor{sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromWindow(dashboard_, MONITOR_DEFAULTTONEAREST), &monitor)) return false;
    const LONG margin = MulDiv(30, static_cast<int>(GetDpiForWindow(dashboard_)), 96);
    const LONG width = MulDiv(ClockWidth, static_cast<int>(GetDpiForWindow(dashboard_)), 96);
    const POINT origin = settings.clockPlaced
        ? POINT{settings.clockX, settings.clockY}
        : POINT{monitor.rcWork.right - width - margin, monitor.rcWork.top + margin};
    CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, ClockClass, L"Eclipse Clock", WS_POPUP,
                    origin.x, origin.y, ClockWidth, ClockHeight, nullptr, nullptr, instance_, this);
    if (!clock_) return false;
    const DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(clock_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    PositionClock(origin);
    SetMinuteTimer();
    if (!SetWindowPos(clock_, HWND_TOP, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW)) {
        Stop();
        return false;
    }
    return true;
}

void Modules::UpdateTheme(Color accent, Color background, Color text, Color border, bool highContrast) {
    accent_ = accent;
    background_ = background;
    text_ = text;
    border_ = border;
    highContrast_ = highContrast;
    if (clock_) InvalidateRect(clock_, nullptr, FALSE);
}

void Modules::Stop() {
    if (clock_) DestroyWindow(clock_);
}

void Modules::SetMinuteTimer() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    SetTimer(clock_, ClockTimer, 60000 - (now.wSecond * 1000u + now.wMilliseconds), nullptr);
}

void Modules::PositionClock(POINT origin) {
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(MonitorFromPoint(origin, MONITOR_DEFAULTTONEAREST), &info)) return;
    const int dpi = static_cast<int>(GetDpiForWindow(clock_));
    const int width = MulDiv(ClockWidth, dpi, 96);
    const int height = MulDiv(ClockHeight, dpi, 96);
    const auto& work = info.rcWork;
    const LONG x = std::clamp(origin.x, work.left, std::max(work.left, work.right - width));
    const LONG y = std::clamp(origin.y, work.top, std::max(work.top, work.bottom - height));
    SetWindowPos(clock_, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

void Modules::Reposition() {
    RECT box{};
    if (clock_ && GetWindowRect(clock_, &box)) PositionClock({box.left, box.top});
}

void Modules::DrawClock(HDC fallback) {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t time[40]{};
    wchar_t date[128]{};
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &now, nullptr, time, ARRAYSIZE(time));
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &now, L"dddd, MMMM d", date, ARRAYSIZE(date), nullptr);
    const Color background = highContrast_ ? SystemColor(COLOR_WINDOW) : background_;
    const Color primary = highContrast_ ? SystemColor(COLOR_WINDOWTEXT) : text_;
    if (!clockSurface_.Begin(clock_, GetDpiForWindow(clock_), background)) {
        RECT client{};
        GetClientRect(clock_, &client);
        FillRect(fallback, &client, GetSysColorBrush(COLOR_WINDOW));
        DrawTextW(fallback, time, -1, &client, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    clockSurface_.Outline(Box(1, 1, ClockWidth - 2, ClockHeight - 2), highContrast_ ? primary : border_, 8);
    if (!highContrast_) clockSurface_.Glow({214, 19}, 94, accent_, 0.22f);
    clockSurface_.Text(time, Box(16, 18, 207, 54), Font::Clock, primary);
    clockSurface_.Text(date, Box(18, 76, 201, 23), Font::Body, highContrast_ ? primary : accent_);
    clockSurface_.End();
}

LRESULT CALLBACK Modules::ClockProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* module = reinterpret_cast<Modules*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        module = static_cast<Modules*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        module->clock_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(module));
    }
    return module ? module->HandleClock(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Modules::HandleClock(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(clock_, &paint);
        DrawClock(paint.hdc);
        EndPaint(clock_, &paint);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_SIZE:
        clockSurface_.Resize(clock_, GetDpiForWindow(clock_));
        InvalidateRect(clock_, nullptr, FALSE);
        return 0;
    case WM_DPICHANGED: {
        const RECT& suggested = *reinterpret_cast<RECT*>(lParam);
        PositionClock({suggested.left, suggested.top});
        return 0;
    }
    case WM_TIMER:
        if (wParam != ClockTimer) break;
        [[fallthrough]];
    case WM_TIMECHANGE:
        SetMinuteTimer();
        InvalidateRect(clock_, nullptr, FALSE);
        return 0;
    case WM_POWERBROADCAST:
        if (wParam == PBT_APMRESUMEAUTOMATIC) {
            SetMinuteTimer();
            InvalidateRect(clock_, nullptr, FALSE);
        }
        return TRUE;
    case WM_LBUTTONDOWN:
        dragOffset_ = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        dragging_ = true;
        SetCapture(clock_);
        return 0;
    case WM_MOUSEMOVE:
        if (dragging_) {
            POINT point{};
            if (GetCursorPos(&point)) {
                SetWindowPos(clock_, nullptr, point.x - dragOffset_.x, point.y - dragOffset_.y,
                             0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (dragging_) ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        if (dragging_) {
            dragging_ = false;
            Reposition();
            RECT box{};
            if (GetWindowRect(clock_, &box)) PostMessageW(dashboard_, ClockMoved, box.left, box.top);
        }
        return 0;
    case WM_CONTEXTMENU:
        PostMessageW(dashboard_, ClockMenu, wParam, lParam);
        return 0;
    case WM_DESTROY:
        dragging_ = false;
        KillTimer(clock_, ClockTimer);
        clockSurface_.Reset();
        return 0;
    case WM_NCDESTROY: {
        const HWND old = clock_;
        clock_ = nullptr;
        return DefWindowProcW(old, message, wParam, lParam);
    }
    }
    return DefWindowProcW(clock_, message, wParam, lParam);
}
