#pragma once

#include "graphics.h"
#include "settings.h"

constexpr UINT ClockMoved = WM_APP + 3;
constexpr UINT ClockMenu = WM_APP + 4;

class Modules {
public:
    explicit Modules(const Graphics& graphics) : clockSurface_(graphics) {}
    ~Modules();
    bool Initialize(HINSTANCE instance, HWND dashboard);
    bool SetClockEnabled(bool enabled, const Settings& settings, Color accent);
    bool ClockEnabled() const { return clock_ != nullptr; }
    void UpdateTheme(Color accent, Color background, Color text, Color border, bool highContrast);
    void Reposition();
    void Stop();

private:
    static LRESULT CALLBACK ClockProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleClock(UINT message, WPARAM wParam, LPARAM lParam);
    void SetMinuteTimer();
    void PositionClock(POINT origin);
    void DrawClock(HDC fallback);

    HINSTANCE instance_ = nullptr;
    HWND dashboard_ = nullptr;
    HWND clock_ = nullptr;
    Surface clockSurface_;
    Color accent_ = 0xe8a777;
    Color background_ = 0x17181d, text_ = 0xf3f0ed, border_ = 0x474047;
    bool highContrast_ = false;
    bool dragging_ = false;
    POINT dragOffset_{};
};
