#pragma once

#include "island.h"
#include "lyrics.h"
#include "lyrics_styles.h"
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

constexpr UINT LyricsPositionChanged = WM_APP + 30;
constexpr UINT LyricsLineChanged = WM_APP + 31;
constexpr UINT LyricsPreviewFinished = WM_APP + 36;

void DrawLyricsPreview(Surface& surface, Rect box, const Settings::Lyrics& options, Color accent,
                       std::wstring_view line, int64_t previewTime);

class LyricsOverlay {
public:
    LyricsOverlay(Graphics& graphics, LyricsLibrary& library) : layer_(graphics), backdrop_(graphics), library_(library) {}
    ~LyricsOverlay() { Stop(); }
    bool Initialize(HINSTANCE instance, HWND owner);
    bool Apply(const Settings::Lyrics& options, bool overlay, bool island, bool motion,
               bool locked, bool gaming, bool highContrast, Color theme);
    void Stop();
    void MediaUpdated(const MediaSnapshot& snapshot, bool reload = false);
    void DisplaysChanged();
    bool StartPreview();
    void EndPreview();
    std::wstring_view CurrentLine() const;
    std::wstring_view PreviewLine() const;
    std::wstring_view Status() const;

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wp, LPARAM lp);
    static void CALLBACK WindowEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD);
    LRESULT Handle(UINT message, WPARAM wp, LPARAM lp);
    void Tick(bool force = false, bool settle = false);
    void Reposition();
    bool Render(int64_t time, float transition);
    bool RenderPreview(int64_t milliseconds);
    void PaintBackdrop();
    void Schedule(int64_t time, bool transition);
    bool Blocked() const;
    int64_t Time() const;
    void SearchFolder();
    void LookupFolder(std::stop_token stop, HWND receiver);
    void ScheduleCacheRetry();
    std::wstring_view Line(int index) const;

    HINSTANCE instance_ = nullptr;
    HWND owner_ = nullptr, window_ = nullptr, backdropWindow_ = nullptr;
    HWINEVENTHOOK foreground_ = nullptr, location_ = nullptr;
    LayeredSurface layer_;
    LayeredSurface backdrop_;
    LyricsLibrary& library_;
    Settings::Lyrics options_;
    MediaSnapshot track_;
    std::shared_ptr<const TimedLyrics> lyrics_;
    IslandDisplay display_{};
    RECT surfaceRect_{};
    RECT lyricRect_{};
    UINT dpi_ = 96;
    Color theme_ = 0x9bcee9;
    bool overlay_ = false, share_ = false, motion_ = true, locked_ = false, gaming_ = false, highContrast_ = false;
    bool visible_ = false, visibilityQueued_ = false, dragging_ = false;
    bool backdropDirty_ = true;
    POINT dragStart_{};
    int dragX_ = 0, dragY_ = 0;
    int current_ = -1, previous_ = -1, activeWord_ = -1;
    uint32_t lit_ = 0;
    ULONGLONG transition_ = 0;
    ULONGLONG departing_ = 0;
    ULONGLONG previewStarted_ = 0;
    ULONGLONG songCardUntil_ = 0, pausedAt_ = 0;
    int64_t departingTime_ = 0;
    int64_t lookupDuration_ = 0;
    uint64_t libraryRevision_ = 0;
    struct Lookup {
        std::filesystem::path folder;
        std::wstring title, artist;
        int64_t duration;
        UINT_PTR serial;
        std::stop_token stop;
    };
    std::mutex lookupMutex_;
    std::condition_variable_any lookupWake_;
    std::optional<Lookup> queuedLookup_;
    std::stop_source lookupCancel_;
    std::shared_ptr<const TimedLyrics> found_;
    std::jthread lookup_;
    UINT_PTR lookupSerial_ = 0, foundSerial_ = 0, retrySerial_ = 0;
    ULONGLONG retryAt_ = 0;
    unsigned cacheRetries_ = 0, durationRechecks_ = 0;
    bool searching_ = false;
};
