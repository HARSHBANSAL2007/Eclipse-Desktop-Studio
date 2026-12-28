#pragma once

#include "audio.h"
#include "graphics.h"
#include "library.h"
#include "media.h"
#include "notifications.h"
#include "quick_controls.h"
#include "settings.h"

constexpr UINT OpenIslandSettings = WM_APP + 5;
constexpr UINT IslandLibraryChanged = WM_APP + 6;
constexpr UINT IslandVisibilityChanged = WM_APP + 24;

struct IslandDisplay {
    int id;
    HMONITOR monitor;
    RECT bounds;
    RECT work;
    std::wstring label;
};

std::vector<IslandDisplay> IslandDisplays();
bool CoversDisplay(HWND foreground, const IslandDisplay& display);
Color IslandAccent(const IslandSettings& settings, Color dashboardAccent);
void DrawIslandShell(Surface& surface, Rect body, float radius, const IslandSettings& settings, Color accent,
                     bool highContrast, bool shadow);

class Island {
public:
    Island(Graphics& graphics, IslandLibrary& library, MediaService& media) : layer_(graphics), library_(library), media_(media) {}
    ~Island() { Stop(); }
    bool Initialize(HINSTANCE instance, HWND dashboard);
    bool Apply(const IslandSettings& settings, bool enabled, Color accent, bool motion, bool highContrast);
    void Stop();
    void DisplaysChanged();
    void PowerChanged();
    void LibraryChanged();
    void PresentNotification(IslandNotification card);
    void ClearNotification();
    void SessionLocked(bool locked);
    void MediaUpdated(const MediaSnapshot& snapshot);
    void SetLyricLine(std::wstring_view line);
    bool Running() const { return window_ != nullptr; }
    bool FullscreenEventsAvailable() const { return foregroundHook_ && locationHook_; }

private:
    friend class ShelfDropTarget;
    enum class Hit { None, Header, Media, Web, Agents, Notes, Shelf, View, Settings, Session, Previous, Play, Next, Seek,
                     Volume, Microphone, Display, Wifi, Bluetooth, NightLight, Power, Sound, AddShelf, RefreshAgents,
                     PowerBattery, PowerBalanced, PowerPerformance, DismissNotice,
                     WebFirst = 50, AgentFirst = 56, ShelfFirst = 60, LibraryEnd = 70 };
    enum class PanelMode { Media, Web, Agents, Notes, Shelf, System };
    static constexpr UINT_PTR Leave = 2;
    struct Activity { std::wstring text; std::wstring time; const wchar_t* icon = L"\uEA8F"; };
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static void CALLBACK WindowEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void SetExpanded(bool expanded);
    void Reposition();
    HMONITOR ActiveDisplay() const;
    void CheckVisibility();
    void UpdateTimers();
    void ScheduleClock();
    bool Render();
    void DrawExpanded(Surface& surface, Rect bounds, float alpha);
    void DrawCompact(Surface& surface, Rect bounds, float alpha);
    void DrawStatus(Surface& surface, Rect bounds, bool centered, float alpha);
    void DrawCover(Surface& surface, Rect bounds, float radius);
    void DrawLibrary(Surface& surface, Rect bounds, float alpha);
    void DrawNotification(Surface& surface, Rect bounds, float alpha);
    void Pulse();
    float PulseProgress() const;
    Rect Geometry(Hit hit, Rect body) const;
    Hit HitTest(Point point) const;
    Point Local(LPARAM position) const;
    void Activate(Hit hit, Point point);
    void Toast(std::wstring message, bool render = true, const wchar_t* icon = L"\uEA8F", float level = -1, bool popup = true);
    void DragTo(Point point);
    void OpenSystem(const wchar_t* uri);
    void SelectPanel(PanelMode panel);
    bool ActivateLibrary(Hit hit);
    void RegisterShelfDrop();
    void UnregisterShelfDrop();
    void ShelfDropHover(bool active);
    bool ShelfDropped(std::span<const std::wstring> paths);
    void DragShelfItem(size_t index);
    bool RemoveShelfItem(size_t index);
    void PublishLibraryChange();

    HINSTANCE instance_ = nullptr;
    HWND dashboard_ = nullptr, window_ = nullptr;
    HWINEVENTHOOK foregroundHook_ = nullptr, locationHook_ = nullptr;
    LayeredSurface layer_;
    std::optional<IslandNotification> notification_;
    IslandLibrary& library_;
    MediaService& media_;
    IslandAudio audio_;
    QuickControls controls_;
    MediaSnapshot track_;
    AudioState sound_;
    QuickState quick_;
    SYSTEM_POWER_STATUS power_{};
    IslandSettings settings_;
    IslandDisplay display_{};
    Color accent_ = 0xf1ae83;
    UINT dpi_ = 96;
    float layoutWidth_ = 440, layoutHeight_ = 228;
    bool motion_ = true, highContrast_ = false, havePower_ = false;
    bool hidden_ = false, hovered_ = false, expanded_ = false, animating_ = false;
    bool locked_ = false, restoreExpansion_ = false, closingNotification_ = false;
    bool progressTimer_ = false;
    bool visibilityQueued_ = false;
    bool barsTimer_ = false;
    bool dropRegistered_ = false, dropping_ = false, draggingOut_ = false;
    float progress_ = 0;
    ULONGLONG animationFrame_ = 0, peekUntil_ = 0;
    ULONGLONG pulseStart_ = 0;
    Rect body_{};
    float radius_ = 22;
    Hit hot_ = Hit::None;
    Hit drag_ = Hit::None;
    Hit shelfPress_ = Hit::None;
    Point shelfStart_{};
    PanelMode panel_ = PanelMode::Media;
    float dragFraction_ = 0;
    std::wstring toast_;
    const wchar_t* toastIcon_ = L"\uEA8F";
    float toastLevel_ = -1;
    float toastFrom_ = -1;
    std::array<Activity, 3> activities_;
    std::vector<DWORD> agentSessions_;
    std::wstring libraryNotice_;
    std::wstring lyricLine_;
};
