#pragma once

#include <windows.h>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct AtmosphereSettings;
struct AtmosphereVideo;
constexpr UINT AtmosphereChanged = WM_APP + 42;
constexpr UINT_PTR AtmosphereVisibilityTimer = 9;
constexpr UINT_PTR AtmosphereReleaseTimer = 10;
constexpr UINT_PTR AtmosphereForegroundTimer = 12;
inline constexpr const wchar_t* AtmosphereExtensions[]{L".mp4", L".gif", L".png", L".jpg", L".jpeg", L".bmp"};
bool AtmosphereMediaAvailable(const std::wstring& path);
HBITMAP AtmosphereVideoThumbnail(const std::wstring& path);

struct AtmosphereDisplay {
    HMONITOR monitor;
    RECT bounds;
    std::wstring key, label;
    bool primary;
};

class Atmosphere {
public:
    Atmosphere();
    ~Atmosphere();
    void Initialize(HINSTANCE instance, HWND dashboard);
    void Apply(const AtmosphereSettings& settings, bool suspended);
    void Preview(const AtmosphereVideo& video, const RECT& bounds);
    void UpdatePreview(const AtmosphereVideo& video);
    void StopPreview();
    void RefreshDesktop(const AtmosphereSettings& settings, bool suspended);
    void Stop();
    void ResizePreview(const RECT& bounds);
    bool Previewing() const;
    const std::vector<AtmosphereDisplay>& Displays() const { return displays_; }
    std::wstring_view Status(std::wstring_view display) const;
    void CheckVisibility();
    void EnergySaverChanged(bool active);
    void CheckForeground();

private:
    class Playback;
    struct Wallpaper;
    static void CALLBACK WindowEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD);
    void CollectDisplays();
    void WatchDesktop(bool enabled);
    void ScheduleRelease(ULONGLONG now);
    HINSTANCE instance_ = nullptr;
    HWND dashboard_ = nullptr;
    HWND lastForeground_ = nullptr;
    HMONITOR lastForegroundDisplay_ = nullptr;
    std::vector<AtmosphereDisplay> displays_;
    std::vector<std::unique_ptr<Wallpaper>> wallpapers_;
    std::unique_ptr<Playback> preview_;
    HWINEVENTHOOK foreground_ = nullptr, location_ = nullptr, visibility_ = nullptr;
    HWINEVENTHOOK minimize_ = nullptr;
    unsigned releaseSeconds_ = 30;
    bool visibilityPending_ = false;
    bool batteryPause_ = false;
    std::optional<bool> energySaver_;
    bool spanning_ = false;
    std::wstring_view status_;
};
