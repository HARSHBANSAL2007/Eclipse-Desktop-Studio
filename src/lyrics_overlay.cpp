#include "lyrics_overlay.h"

#include <shellscalingapi.h>
#include <roapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
constexpr wchar_t WindowClass[] = L"Eclipse.Lyrics";
constexpr wchar_t BackdropClass[] = L"Eclipse.LyricsBackdrop";
constexpr UINT VisibilityChanged = WM_APP + 32;
constexpr UINT FolderLyricsReady = WM_APP + 33;
constexpr UINT_PTR Frame = 1;
constexpr UINT_PTR CacheRetry = 2;
constexpr UINT_PTR VisibilityDeadline = 3;
constexpr UINT CacheRetryInterval = 10000;
constexpr ULONGLONG PreviewLength = 24000;
constexpr ULONGLONG SongCardLength = 2500;
thread_local HWND lyricsWindow = nullptr;

float Unit(int percentage) { return static_cast<float>(percentage) / 100; }

bool IsBrowserSource(std::wstring source) {
    CharLowerBuffW(source.data(), static_cast<DWORD>(source.size()));
    constexpr std::wstring_view browsers[]{L"chrome", L"microsoft edge", L"msedge", L"firefox", L"brave", L"opera", L"vivaldi", L"arc.exe"};
    return std::any_of(std::begin(browsers), std::end(browsers), [&](auto name) { return source.find(name) != source.npos; });
}

void DrawLine(Surface& surface, Rect box, const Settings::Lyrics& config, std::wstring_view line,
              Color ink, Color accent, float alpha, float size, DWRITE_TEXT_RANGE highlight = {}) {
    constexpr DWRITE_FONT_WEIGHT weights[]{DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_WEIGHT_BOLD};
    constexpr DWRITE_TEXT_ALIGNMENT alignments[]{DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_TRAILING};
    surface.StyledLine(line, box, LyricFont(config), size, weights[config.weight], alignments[config.alignment],
                       ink, accent, alpha * Unit(config.opacity), Unit(config.glow), highlight,
                       static_cast<float>(config.letterSpacing), Unit(config.shadow));
}

DWRITE_TEXT_RANGE Highlight(const LyricCue& cue, int64_t time, bool karaoke) {
    const auto words = cue.PlaybackWords();
    if (!karaoke || words.empty()) return {0, static_cast<uint32_t>(cue.text.size())};
    const auto begin = words.front().begin;
    auto end = begin;
    for (const auto& word : words) {
        if (word.time <= time) end = std::max(end, word.begin + word.length);
    }
    return {begin, end - begin};
}

int ActiveWord(const LyricCue& cue, int64_t time) {
    const auto words = cue.PlaybackWords();
    const auto at = std::upper_bound(words.begin(), words.end(), time,
                                     [](auto position, const auto& word) { return position < word.time; });
    if (at == words.begin() || (!cue.words.empty() && time >= std::prev(at)->end)) return -1;
    return static_cast<int>(at - words.begin() - 1);
}
}

void DrawLyricsPreview(Surface& surface, Rect box, const Settings::Lyrics& options, Color accent,
                       std::wstring_view line, int64_t previewTime) {
    const auto paint = options.automaticAccent ? accent : static_cast<Color>(options.accent);
    if (options.style) {
        auto look = options;
        look.size = std::min(20, options.size);
        look.letterSpacing = std::clamp(look.letterSpacing, -2, 6);
        const bool alternate = previewTime >= 4000;
        const auto& cue = PreviewCue(alternate);
        const auto localTime = previewTime - (alternate ? 4000 : 0);
        surface.Clip(box);
        const auto phase = static_cast<float>(previewTime) / 1000;
        DrawStandaloneBackdrop(surface, box, look, phase);
        DrawStandaloneStyle(surface, box, look, {cue, localTime, 1, phase, paint,
                             PreviewCue(!alternate).text, PreviewCue(!alternate).text, L"Preview", previewTime, 6900});
        surface.Unclip();
        return;
    }
    const float height = box.bottom - box.top;
    if (options.glass) {
        surface.Fill(box, 0x141924, 16, 0.76f);
        surface.Outline(box, paint, 16, 0.28f);
    }
    auto caption = line.empty() ? L"Lyrics appearance preview" : line;
    if (options.mode == 1) {
        surface.Text(L"Previous line", Box(box.left + 14, box.top + 4, box.right - box.left - 28, 20),
                     Font::Small, paint, 0.50f, DWRITE_TEXT_ALIGNMENT_CENTER);
        surface.Text(L"Next line", Box(box.left + 14, box.bottom - 25, box.right - box.left - 28, 20),
                     Font::Small, paint, 0.50f, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    DrawLine(surface, Box(box.left + 14, box.top + height * 0.22f, box.right - box.left - 28, height * 0.56f),
             options, caption, static_cast<Color>(options.color), paint, 1,
             std::min(49.0f, static_cast<float>(options.size)),
             {0, options.mode == 2 ? static_cast<uint32_t>(caption.find(L' ') == std::wstring_view::npos ? caption.size() : caption.find(L' ')) : 0});
}

bool LyricsOverlay::Initialize(HINSTANCE instance, HWND owner) {
    instance_ = instance;
    owner_ = owner;
    WNDCLASSEXW type{sizeof(type)};
    type.hInstance = instance_;
    type.lpfnWndProc = Procedure;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = WindowClass;
    if (!RegisterClassExW(&type)) return false;
    type.lpszClassName = BackdropClass;
    type.lpfnWndProc = DefWindowProcW;
    return RegisterClassExW(&type) != 0;
}

bool LyricsOverlay::Apply(const Settings::Lyrics& options, bool overlay, bool island, bool motion,
                          bool locked, bool gaming, bool highContrast, Color theme) {
    options_ = options;
    overlay_ = overlay;
    share_ = island;
    motion_ = motion;
    locked_ = locked;
    gaming_ = gaming;
    highContrast_ = highContrast;
    theme_ = theme;
    if (!overlay && !island) { Stop(); return true; }
    backdropDirty_ = true;
    const bool needsBackdrop = overlay && options.style && (options.background || options.border) && !highContrast;
    if (!needsBackdrop && backdropWindow_) { DestroyWindow(backdropWindow_); backdropWindow_ = nullptr; backdrop_.Reset(); }
    if (!window_) {
        const DWORD style = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE;
        if (!CreateWindowExW(style, WindowClass, L"Eclipse Lyrics", WS_POPUP, 0, 0, 1, 1,
                             nullptr, nullptr, instance_, this)) return false;
        lyricsWindow = window_;
        foreground_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, WindowEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
        location_ = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, WindowEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
    }
    if (needsBackdrop && !backdropWindow_) {
        backdropWindow_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                                          BackdropClass, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance_, nullptr);
    }
    const auto style = GetWindowLongPtrW(window_, GWL_EXSTYLE);
    const auto updated = options_.clickThrough ? style | WS_EX_TRANSPARENT : style & ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
    if (updated != style) SetWindowLongPtrW(window_, GWL_EXSTYLE, updated);
    if (!motion_ || options_.animation == 0) transition_ = 0;
    if (!motion_ || options_.animation == 0) departing_ = 0;
    Reposition();
    Tick(true);
    return true;
}

void LyricsOverlay::Stop() {
    if (!window_) return;
    lookupCancel_.request_stop();
    lookup_.request_stop();
    if (lookup_.joinable()) lookup_.join();
    queuedLookup_.reset();
    ++lookupSerial_;
    searching_ = false;
    found_.reset();
    foundSerial_ = retrySerial_ = 0;
    lyricsWindow = nullptr;
    if (foreground_) UnhookWinEvent(foreground_);
    if (location_) UnhookWinEvent(location_);
    foreground_ = location_ = nullptr;
    DestroyWindow(window_);
    window_ = nullptr;
    if (backdropWindow_) DestroyWindow(backdropWindow_);
    backdropWindow_ = nullptr;
    backdrop_.Reset();
    visible_ = visibilityQueued_ = dragging_ = false;
    current_ = previous_ = activeWord_ = -1;
    transition_ = 0;
    departing_ = 0;
    previewStarted_ = 0;
    songCardUntil_ = pausedAt_ = 0;
    lookupDuration_ = 0;
    lyrics_.reset();
    track_ = {};
    layer_.Reset();
    library_.ClearCache();
}

bool LyricsOverlay::StartPreview() {
    if (!window_ || !display_.monitor) return false;
    previewStarted_ = GetTickCount64();
    if (Blocked()) { EndPreview(); return false; }
    Tick(true);
    return previewStarted_ != 0;
}

void LyricsOverlay::EndPreview() {
    previewStarted_ = 0;
}

bool LyricsOverlay::Blocked() const {
    if (locked_ || gaming_) return true;
    const auto foreground = GetForegroundWindow();
    if (options_.fullscreen == 1) return CoversDisplay(foreground, display_);
    if (options_.fullscreen != 2 || previewStarted_ || !foreground || foreground == GetShellWindow()) return false;
    wchar_t windowClass[32]{};
    GetClassNameW(foreground, windowClass, static_cast<int>(std::size(windowClass)));
    return wcscmp(windowClass, L"Progman") != 0 && wcscmp(windowClass, L"WorkerW") != 0;
}

void LyricsOverlay::Reposition() {
    const auto displays = IslandDisplays();
    const auto match = std::find_if(displays.begin(), displays.end(), [&](const auto& display) {
        return options_.monitor == 0 ? display.monitor == MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY) : display.id == options_.monitor;
    });
    const auto chosen = match == displays.end() ? std::find_if(displays.begin(), displays.end(), [](const auto& display) {
        return display.monitor == MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    }) : match;
    if (chosen == displays.end()) { display_ = {}; return; }
    display_ = *chosen;
    UINT x = 96, y = 96;
    dpi_ = SUCCEEDED(GetDpiForMonitor(display_.monitor, MDT_EFFECTIVE_DPI, &x, &y)) ? x : GetDpiForSystem();
    const auto& work = display_.work;
    const int width = options_.style ? MulDiv(work.right - work.left, options_.zoneWidth, 100) :
                      std::min<LONG>(MulDiv(860, static_cast<int>(dpi_), 96), (work.right - work.left) * 9 / 10);
    const int height = options_.style ? (work.bottom - work.top) / 2 :
                       std::min<LONG>(MulDiv(options_.mode == 1 ? 212 : 132, static_cast<int>(dpi_), 96), work.bottom - work.top);
    const LONG left = work.left + MulDiv(work.right - work.left - width, options_.horizontal, 100);
    const LONG top = work.top + MulDiv(work.bottom - work.top - height, options_.vertical, 100);
    lyricRect_ = {left, top, left + width, top + height};
    surfaceRect_ = lyricRect_;
}

void LyricsOverlay::DisplaysChanged() {
    if (!window_) return;
    Reposition();
    backdropDirty_ = true;
    Tick(true);
}

void LyricsOverlay::MediaUpdated(const MediaSnapshot& snapshot, bool reload) {
    if (!window_) return;
    const auto revision = library_.Revision();
    const auto duration = (snapshot.end - snapshot.start) / 10000;
    const bool newTrack = snapshot.title != track_.title || snapshot.artist != track_.artist || snapshot.revision != track_.revision ||
                          snapshot.sourceId != track_.sourceId || snapshot.available != track_.available;
    const bool newLookup = newTrack ||
                           revision != libraryRevision_ || reload;
    // The source app allows two rechecks when new track metadata arrives before the new duration.
    const bool durationReady = !newLookup && !lyrics_ && !snapshot.title.empty() && duration > 0 && durationRechecks_ < 2 &&
                               (lookupDuration_ <= 0 || std::abs(lookupDuration_ - duration) > 3000);
    const bool changed = newLookup || durationReady;
    const bool resumed = snapshot.playing && !track_.playing;
    const auto now = MediaSnapshot::Clock::now();
    const auto delta = std::abs(snapshot.Position(now) - track_.Position(now));
    const bool sought = changed || delta >= 1200000;
    const bool draw = sought || snapshot.playing != track_.playing || snapshot.artwork != track_.artwork ||
                      snapshot.connecting != track_.connecting || snapshot.HasPosition() != track_.HasPosition();
    const auto ticks=GetTickCount64();
    if(newTrack || snapshot.playing || !snapshot.available) pausedAt_=0;
    else if(track_.playing) pausedAt_=ticks;
    if(newTrack) songCardUntil_=snapshot.playing && snapshot.available && !snapshot.title.empty()?ticks+SongCardLength:0;
    else if(!snapshot.playing) songCardUntil_=0;
    track_ = snapshot;
    if (sought) { departing_ = 0; previous_ = -1; current_ = -1; transition_ = 0; }
    if (changed) {
        KillTimer(window_, CacheRetry);
        retrySerial_ = 0;
        cacheRetries_ = 0;
        durationRechecks_ = newLookup ? 0 : durationRechecks_ + 1;
        libraryRevision_ = revision;
        lookupDuration_ = duration;
        lyrics_ = track_.available && !track_.title.empty() ? library_.Match(track_.title, track_.artist) : nullptr;
        SearchFolder();
        current_ = previous_ = -1;
        transition_ = 0;
        PostMessageW(owner_, LyricsLineChanged, 0, 0);
    } else if (resumed) ScheduleCacheRetry();
    Tick(draw, sought);
}

void LyricsOverlay::SearchFolder() {
    const auto folder = library_.Folder();
    searching_ = !lyrics_ && !folder.empty() && !track_.title.empty();
    {
        const std::lock_guard lock(lookupMutex_);
        lookupCancel_.request_stop();
        queuedLookup_.reset();
        found_.reset();
        foundSerial_ = 0;
        ++lookupSerial_;
        if (searching_) {
            lookupCancel_ = std::stop_source{};
            queuedLookup_.emplace(Lookup{folder, track_.title, track_.artist, lookupDuration_, lookupSerial_, lookupCancel_.get_token()});
        }
    }
    if (!searching_) return;
    if (!lookup_.joinable()) {
        try {
            lookup_ = std::jthread([this, window = window_](std::stop_token stop) { LookupFolder(stop, window); });
        } catch (const std::system_error&) {
            searching_ = false;
            ScheduleCacheRetry();
            return;
        }
    }
    lookupWake_.notify_one();
}

void LyricsOverlay::LookupFolder(std::stop_token stop, HWND receiver) {
    const auto com = RoInitialize(RO_INIT_MULTITHREADED);
    while (!stop.stop_requested()) {
        std::unique_lock lock(lookupMutex_);
        if (!lookupWake_.wait(lock, stop, [&] { return queuedLookup_.has_value(); }) || stop.stop_requested()) break;
        auto request = std::move(*queuedLookup_);
        queuedLookup_.reset();
        lock.unlock();
        std::shared_ptr<const TimedLyrics> result;
        if (SUCCEEDED(com)) {
            try {
                result = FindFolderLyrics(request.folder, request.title, request.artist, request.duration, request.stop);
            } catch (...) {
                // A file can be inaccessible or mid-write when the standalone publishes its cache.
            }
        }
        lock.lock();
        if (!request.stop.stop_requested() && !stop.stop_requested()) {
            found_ = std::move(result);
            foundSerial_ = request.serial;
            PostMessageW(receiver, FolderLyricsReady, request.serial, 0);
        }
    }
    if (SUCCEEDED(com)) RoUninitialize();
}

void LyricsOverlay::ScheduleCacheRetry() {
    if (retrySerial_ || lyrics_ || searching_ || !track_.playing || track_.title.empty() || library_.Folder().empty()) return;
    if (cacheRetries_ >= (IsBrowserSource(track_.source) ? 1u : 6u)) return;
    // Use the standalone's bounded 10-second retry schedule against the linked local source.
    if (SetTimer(window_, CacheRetry, CacheRetryInterval, nullptr)) {
        retrySerial_ = lookupSerial_;
        retryAt_ = GetTickCount64() + CacheRetryInterval;
    }
}

int64_t LyricsOverlay::Time() const {
    return (track_.Position() - track_.start) / 10000 + options_.offset + (lyrics_ ? lyrics_->offset : 0);
}

std::wstring_view LyricsOverlay::Line(int index) const {
    return lyrics_ && index >= 0 && static_cast<size_t>(index) < lyrics_->cues.size()
        ? std::wstring_view(lyrics_->cues[static_cast<size_t>(index)].text) : std::wstring_view{};
}

std::wstring_view LyricsOverlay::CurrentLine() const { return share_ && track_.playing && !Blocked() ? Line(current_) : std::wstring_view{}; }

std::wstring_view LyricsOverlay::PreviewLine() const { return Line(current_); }

std::wstring_view LyricsOverlay::Status() const {
    if (track_.connecting) return L"Waiting for Windows media";
    if (track_.title.empty()) return L"Waiting for an eligible music session";
    if (searching_) return L"Checking your lyrics folder";
    if (!lyrics_) return L"No matching local timed lyrics";
    if (!track_.HasPosition()) return L"Waiting for the player timeline";
    if (lyrics_->wordTimed) return L"Word-timed lyrics linked";
    return L"Line-timed lyrics · estimated word highlighting";
}

void LyricsOverlay::Tick(bool force, bool settle) {
    if (!window_) return;
    if (previewStarted_) {
        const auto elapsed = GetTickCount64() - previewStarted_;
        if (Blocked() || elapsed >= PreviewLength) {
            EndPreview();
            KillTimer(window_, Frame);
            ShowWindow(window_, SW_HIDE);
            if (backdropWindow_) ShowWindow(backdropWindow_, SW_HIDE);
            visible_ = false;
            backdropDirty_ = true;
            PostMessageW(owner_, LyricsPreviewFinished, 0, 0);
        } else {
            if (backdropWindow_ && (backdropDirty_ || (motion_ && options_.background == 4))) PaintBackdrop();
            if (RenderPreview(static_cast<int64_t>(elapsed)) && !visible_) {
                ShowWindow(window_, SW_SHOWNOACTIVATE);
                visible_ = true;
            }
            SetTimer(window_, Frame, static_cast<UINT>(motion_ ? 1000 / options_.frames : 100), nullptr);
        }
        return;
    }
    KillTimer(window_,VisibilityDeadline);
    const auto now=GetTickCount64();
    const auto pauseLimit=pausedAt_ && !options_.hidePaused?pausedAt_+static_cast<ULONGLONG>(options_.pauseDelay):0;
    const bool eligible=track_.available && !track_.title.empty() && !Blocked();
    const bool grace=eligible && !track_.playing && pauseLimit>now;
    const bool playable=eligible && (track_.playing || grace);
    const auto time = Time();
    const int timedLine = lyrics_ && track_.HasPosition() && playable ? lyrics_->LineAt(time) : -1;
    const int line=Line(timedLine).empty()?-1:timedLine;
    if(line>=0) songCardUntil_=0;
    const bool announce=playable && track_.playing && options_.songCard && songCardUntil_>now && line<0;
    const auto deadline=announce?songCardUntil_:grace?pauseLimit:0;
    if(deadline>now) SetTimer(window_,VisibilityDeadline,static_cast<UINT>(deadline-now),nullptr);
    const bool show=overlay_ && display_.monitor && playable && (line>=0 || announce);
    const auto* cue = line >= 0 ? &lyrics_->cues[static_cast<size_t>(line)] : nullptr;
    const auto word = cue ? Highlight(*cue, time, options_.style || options_.mode == 2).length : 0;
    const auto active = cue && options_.style ? ActiveWord(*cue, time) : -1;
    const bool lineChanged = line != current_, wordChanged = word != lit_ || active != activeWord_;
    lit_ = word;
    activeWord_ = active;
    if (lineChanged) {
        previous_ = current_;
        current_ = line;
        transition_ = !settle && track_.playing && motion_ && options_.animation && show ? GetTickCount64() : 0;
        departing_ = options_.style && previous_ >= 0 && transition_ ? transition_ : 0;
        departingTime_ = time;
        PostMessageW(owner_, LyricsLineChanged, 0, 0);
    }
    if (!track_.playing || !show) { transition_ = 0; departing_ = 0; }
    if (!show && visible_) {
        ShowWindow(window_, SW_HIDE);
        layer_.Reset();
        visible_ = false;
        if (backdropWindow_) ShowWindow(backdropWindow_, SW_HIDE);
        backdrop_.Reset();
        backdropDirty_ = true;
    }
    const float progress = transition_ ? std::min(1.0f, static_cast<float>(GetTickCount64() - transition_) / static_cast<float>(options_.speed)) : 1;
    const bool finishing = transition_ && progress >= 1;
    if (finishing) transition_ = 0;
    const auto fadeOutMs = static_cast<ULONGLONG>(options_.speed) * 3;
    const bool departureEnded = departing_ && GetTickCount64() - departing_ >= fadeOutMs;
    if (departureEnded) departing_ = 0;
    const bool backdropMotion = show && backdropWindow_ && motion_ && track_.playing &&
        (options_.background == 4 || options_.border == 2 || options_.border == 3);
    if (show && backdropWindow_ && (backdropDirty_ || backdropMotion)) PaintBackdrop();
    const bool visualMotion = show && motion_ && track_.playing && options_.style && cue &&
                              LyricStyleAnimates(options_.style);
    if (show && (force || lineChanged || wordChanged || !visible_ || transition_ || departing_ || finishing || departureEnded || visualMotion)) {
        if (Render(time, 1 - (1 - progress) * (1 - progress)) && !visible_) {
            ShowWindow(window_, SW_SHOWNOACTIVATE);
            visible_ = true;
        }
    }
    Schedule(time, transition_ != 0 || departing_ != 0 || visualMotion || backdropMotion);
}

bool LyricsOverlay::RenderPreview(int64_t milliseconds) {
    const auto width = static_cast<UINT>(surfaceRect_.right - surfaceRect_.left);
    const auto height = static_cast<UINT>(surfaceRect_.bottom - surfaceRect_.top);
    auto* surface = layer_.Begin(width, height, dpi_);
    if (!surface) return false;
    const float scale = 96.0f / static_cast<float>(dpi_);
    const float w = static_cast<float>(width) * scale, h = static_cast<float>(height) * scale;
    auto look = options_;
    if (look.style == 0) look.style = look.mode == 1 ? 5 : look.mode == 2 ? 2 : 12;
    if (highContrast_) {
        look.style = 7;
        look.color = look.active = look.inactive = look.accent = 0xffffff;
        look.glow = 0;
    }
    const auto accent = look.automaticAccent && !highContrast_ ? theme_ : static_cast<Color>(look.accent);
    const auto loop = milliseconds % 6900;
    const bool alternate = loop >= 4000;
    const auto localTime = alternate ? loop - 4000 : loop;
    const auto& current = PreviewCue(alternate);
    const auto& previous = PreviewCue(!alternate);
    const float phase = static_cast<float>(milliseconds) / 1000;
    const bool animate = motion_ && look.animation != 0;
    const auto progress = animate ? std::min(1.0f, static_cast<float>(localTime) / static_cast<float>(look.speed)) : 1;
    const auto arrival = 1 - (1 - progress) * (1 - progress);
    const auto duration = static_cast<float>(look.speed) * 3;
    const auto departure = animate && milliseconds >= 4000 ? std::max(0.0f, 1 - static_cast<float>(localTime) / duration) : 0;
    const auto zone = Box(20, 0, std::max(40.0f, w - 40), h);
    if (look.glass || highContrast_) {
        surface->Fill(Box(3, 3, w - 6, h - 6), 0x171a23, 18, 0.88f);
        surface->Outline(Box(3, 3, w - 6, h - 6), accent, 18, 0.24f);
    }
    if (departure > 0 && look.style != 5 && look.style != 15 && look.style != 16) {
        auto outgoing = zone;
        const float y = look.animation == 2 ? -22 * (1 - departure) : look.animation == 4 ? 24 * (1 - departure) : 0;
        outgoing.top += y;
        outgoing.bottom += y;
        DrawStandaloneStyle(*surface, outgoing, look, {previous, previous.end, departure * departure, phase, accent, {}, {},
                            L"Eclipse preview", milliseconds, static_cast<int64_t>(PreviewLength), true});
    }
    auto incoming = zone;
    if (look.animation == 2) { incoming.top += (1 - arrival) * 12; incoming.bottom += (1 - arrival) * 12; }
    if (look.animation == 4) { incoming.top -= (1 - arrival) * 26; incoming.bottom -= (1 - arrival) * 26; }
    if (look.animation == 3) look.size = std::max(18, static_cast<int>(static_cast<float>(look.size) * (0.90f + 0.10f * arrival)));
    DrawStandaloneStyle(*surface, incoming, look, {current, localTime, arrival, phase, accent, previous.text, previous.text,
                        L"Eclipse preview", milliseconds, static_cast<int64_t>(PreviewLength), !motion_});
    return layer_.Present(window_, {surfaceRect_.left, surfaceRect_.top});
}

void LyricsOverlay::PaintBackdrop() {
    const auto& bounds = display_.bounds;
    auto* surface = backdrop_.Begin(static_cast<UINT>(bounds.right - bounds.left), static_cast<UINT>(bounds.bottom - bounds.top), dpi_);
    if (!surface) return;
    const float scale = 96.0f / static_cast<float>(dpi_);
    const auto phase = previewStarted_ ? static_cast<float>(GetTickCount64() - previewStarted_) / 1000 :
                       static_cast<float>((track_.Position() - track_.start) % 36000000000LL) / 10000000.0f;
    DrawStandaloneBackdrop(*surface, Box(0, 0, static_cast<float>(bounds.right - bounds.left) * scale,
                           static_cast<float>(bounds.bottom - bounds.top) * scale), options_, phase);
    if (backdrop_.Present(backdropWindow_, {bounds.left, bounds.top})) {
        if (backdropDirty_) {
            ShowWindow(backdropWindow_, SW_SHOWNOACTIVATE);
            SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
        }
        backdropDirty_ = false;
    }
}

void LyricsOverlay::Schedule(int64_t time, bool transition) {
    KillTimer(window_, Frame);
    if (Blocked() || !track_.HasPosition() || !track_.playing || track_.rate <= 0 ||
        (track_.end > track_.start && track_.Position() >= track_.end)) return;
    if (!lyrics_ && !transition) return;
    int64_t next = INT64_MAX;
    if (lyrics_) {
        const auto cue = std::upper_bound(lyrics_->cues.begin(), lyrics_->cues.end(), time,
                                          [](auto at, const auto& line) { return at < line.start; });
        if (cue != lyrics_->cues.end()) next = cue->start;
    }
    if (current_ >= 0) {
        const auto& active = lyrics_->cues[static_cast<size_t>(current_)];
        next = std::min(next, active.end);
        if (overlay_ && (options_.style || options_.mode == 2)) {
            for (const auto& word : active.PlaybackWords()) {
                if (word.time > time) next = std::min(next, word.time);
                if (word.end > time) next = std::min(next, word.end);
            }
        }
    }
    const auto cadence = transition ? static_cast<UINT>(options_.style ? 1000 / options_.frames : 16) : 60000u;
    if (next != INT64_MAX || transition) {
        const auto wait = next == INT64_MAX ? cadence :
            static_cast<UINT>(std::clamp(std::ceil(static_cast<double>(next - Time()) / track_.rate), 1.0, static_cast<double>(cadence)));
        SetTimer(window_, Frame, wait, nullptr);
    }
}

bool LyricsOverlay::Render(int64_t time, float transition) {
    const auto width = static_cast<UINT>(surfaceRect_.right - surfaceRect_.left);
    const auto height = static_cast<UINT>(surfaceRect_.bottom - surfaceRect_.top);
    if (!width || !height) return false;
    auto* surface = layer_.Begin(width, height, dpi_);
    if (!surface) return false;
    const auto scale = 96.0f / static_cast<float>(dpi_);
    const float w = static_cast<float>(width) * scale, h = static_cast<float>(height) * scale;
    if (options_.automaticAccent || options_.glass) layer_.LoadImage(track_.artwork);
    else layer_.ReleaseImage();
    const auto tint = highContrast_ ? 0xffffffu : options_.automaticAccent ? (layer_.ImageAccent() ? layer_.ImageAccent() : theme_) :
                      static_cast<Color>(options_.accent);
    const auto ink = highContrast_ ? 0xffffffu : static_cast<Color>(options_.color);
    const auto box = Box(3, 3, w - 6, h - 6);
    const bool announcement=options_.songCard && songCardUntil_>GetTickCount64() && track_.playing && current_<0;
    if (options_.style && !highContrast_) {
        const auto phase = static_cast<float>((track_.Position() - track_.start) % 36000000000LL) / 10000000.0f;
        const auto zone = Box(static_cast<float>(lyricRect_.left - surfaceRect_.left) * scale,
                              static_cast<float>(lyricRect_.top - surfaceRect_.top) * scale,
                              static_cast<float>(lyricRect_.right - lyricRect_.left) * scale,
                              static_cast<float>(lyricRect_.bottom - lyricRect_.top) * scale);
        auto layout = zone;
        if (options_.animation == 2) { layout.top += (1 - transition) * 12; layout.bottom += (1 - transition) * 12; }
        if (options_.animation == 4) { layout.top -= (1 - transition) * 26; layout.bottom -= (1 - transition) * 26; }
        auto look = options_;
        if (look.animation == 3) look.size = std::max(18, static_cast<int>(static_cast<float>(look.size) * (0.90f + 0.10f * transition)));
        const bool context = look.style == 5 || look.style == 15 || look.style == 16;
        if (departing_ && previous_ >= 0 && !context && !Line(previous_).empty()) {
            const auto elapsed = static_cast<float>(GetTickCount64() - departing_);
            const auto fraction = std::clamp(elapsed / (3.0f * static_cast<float>(options_.speed)), 0.0f, 1.0f);
            const auto rest = (1 - fraction) * (1 - fraction);
            const float shift = look.animation == 2 ? -28 * (1 - rest) : look.animation == 4 ? 30 * (1 - rest) : 0.0f;
            const Rect outgoing{zone.left, zone.top + shift, zone.right, zone.bottom + shift};
            DrawStandaloneStyle(*surface, outgoing, options_, {lyrics_->cues[static_cast<size_t>(previous_)], departingTime_, rest,
                                phase, tint, {}, {}, {}, (track_.Position() - track_.start) / 10000,
                                (track_.end - track_.start) / 10000, true});
        }
        if (current_ >= 0 && !Line(current_).empty()) {
            DrawStandaloneStyle(*surface, layout, look, {lyrics_->cues[static_cast<size_t>(current_)], time, transition, phase, tint,
                                                       Line(current_ - 1), Line(current_ + 1), {},
                                                       (track_.Position() - track_.start) / 10000, (track_.end - track_.start) / 10000,
                                                       !motion_, true});
        } else if (announcement && !departing_) {
            const float center = (layout.top + layout.bottom) / 2;
            DrawLine(*surface, {layout.left, center - 34, layout.right, center + 10}, look,
                     track_.title, ink, tint, 1, std::min(34.0f, static_cast<float>(look.size)));
        }
        return layer_.Present(window_, {surfaceRect_.left, surfaceRect_.top});
    }
    if (options_.glass || !options_.clickThrough || highContrast_) {
        surface->Fill(box, 0x0b1019, 21, highContrast_ ? 0.96f : options_.glass ? 0.76f : 0.39f);
        if (options_.glass && !highContrast_) layer_.Image(box, 21, 0.26f, true);
        surface->Outline(box, tint, 21, highContrast_ ? 0.8f : 0.22f);
    }
    if (announcement) {
        DrawLine(*surface, Box(26, h / 2 - 35, w - 52, 48), options_, track_.title, ink, tint, 0.9f,
                 std::min(33.0f, static_cast<float>(options_.size)));
    } else if(lyrics_) {
        const auto size = static_cast<float>(options_.size);
        const float slide = options_.animation == 2 ? (1 - transition) * 16 : 0;
        const auto active = Line(current_);
        const auto row = [&](float center) { return Box(26, center - 43, w - 52, 86); };
        float activeCenter = h / 2 + slide, activeSize = size;
        if (options_.mode == 1 && current_ >= 0) {
            const float contextSize = std::max(16.0f, size * 0.57f);
            const float top = h * 0.23f, center = h / 2, bottom = h * 0.77f;
            if (previous_ >= 0 && current_ == previous_ + 1 && transition < 1) {
                const auto previousInk = transition < 0.4f ? tint : ink;
                DrawLine(*surface, row(std::lerp(center, top, transition)), options_, Line(previous_),
                         previousInk, tint, std::lerp(1.0f, 0.45f, transition), std::lerp(size, contextSize, transition));
                activeCenter = std::lerp(bottom, center, transition);
                activeSize = std::lerp(contextSize, size, transition);
            } else DrawLine(*surface, row(top), options_, Line(current_ - 1), ink, tint, 0.45f, contextSize);
            DrawLine(*surface, row(bottom), options_, Line(current_ + 1), ink, tint, 0.45f * transition, contextSize);
        } else if (transition < 1 && !Line(previous_).empty()) {
            DrawLine(*surface, row(h / 2 - (options_.animation == 2 ? transition * 14 : 0)), options_,
                     Line(previous_), ink, tint, (1 - transition) * 0.7f, size);
        }
        if (!active.empty()) {
            const auto highlighted = options_.mode == 2
                ? Highlight(lyrics_->cues[static_cast<size_t>(current_)], time, true) : DWRITE_TEXT_RANGE{};
            DrawLine(*surface, row(activeCenter), options_, active, options_.mode == 2 ? ink : tint, tint,
                     1, activeSize, highlighted);
        }
    }
    return layer_.Present(window_, {surfaceRect_.left, surfaceRect_.top});
}

void CALLBACK LyricsOverlay::WindowEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (!lyricsWindow || !window || (event != EVENT_SYSTEM_FOREGROUND &&
        (object != OBJID_WINDOW || child != CHILDID_SELF || window != GetForegroundWindow()))) return;
    auto* overlay = reinterpret_cast<LyricsOverlay*>(GetWindowLongPtrW(lyricsWindow, GWLP_USERDATA));
    if (overlay && !overlay->visibilityQueued_) {
        overlay->visibilityQueued_ = PostMessageW(lyricsWindow, VisibilityChanged, 0, 0) != FALSE;
    }
}

LRESULT CALLBACK LyricsOverlay::Procedure(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    auto* overlay = reinterpret_cast<LyricsOverlay*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        overlay = static_cast<LyricsOverlay*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        overlay->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(overlay));
    }
    return overlay ? overlay->Handle(message, wp, lp) : DefWindowProcW(window, message, wp, lp);
}

LRESULT LyricsOverlay::Handle(UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_NCHITTEST: {
        const POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        return options_.clickThrough || !PtInRect(&lyricRect_, point) ? HTTRANSPARENT : HTCLIENT;
    }
    case WM_LBUTTONDOWN:
        if (!options_.clickThrough && GetCursorPos(&dragStart_)) {
            dragging_ = true;
            dragX_ = lyricRect_.left;
            dragY_ = lyricRect_.top;
            SetCapture(window_);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (dragging_ && display_.monitor) {
            POINT cursor{};
            GetCursorPos(&cursor);
            const int xTravel = std::max(1L, display_.work.right - display_.work.left - (lyricRect_.right - lyricRect_.left));
            const int yTravel = std::max(1L, display_.work.bottom - display_.work.top - (lyricRect_.bottom - lyricRect_.top));
            options_.horizontal = std::clamp(MulDiv(dragX_ + cursor.x - dragStart_.x - display_.work.left, 100, xTravel), 0, 100);
            options_.vertical = std::clamp(MulDiv(dragY_ + cursor.y - dragStart_.y - display_.work.top, 100, yTravel), 0, 100);
            Reposition();
            Tick(true);
        }
        return 0;
    case WM_LBUTTONUP: if (dragging_) ReleaseCapture(); return 0;
    case WM_CAPTURECHANGED:
        if (dragging_) PostMessageW(owner_, LyricsPositionChanged, static_cast<WPARAM>(options_.horizontal), options_.vertical);
        dragging_ = false;
        return 0;
    case WM_TIMER:
        if (wp == Frame || wp == VisibilityDeadline) Tick();
        if (wp == CacheRetry && retrySerial_ == lookupSerial_ && retrySerial_ && GetTickCount64() >= retryAt_) {
            KillTimer(window_, CacheRetry);
            retrySerial_ = 0;
            if (!lyrics_ && !searching_ && track_.playing) { ++cacheRetries_; SearchFolder(); }
        }
        return 0;
    case VisibilityChanged: visibilityQueued_ = false; Tick(); return 0;
    case FolderLyricsReady:
        if (wp == lookupSerial_) {
            {
                const std::lock_guard lock(lookupMutex_);
                if (foundSerial_ != wp) return 0;
                foundSerial_ = 0;
                lyrics_ = std::move(found_);
            }
            searching_ = false;
            ScheduleCacheRetry();
            current_ = previous_ = -1;
            Tick(true, true);
            PostMessageW(owner_, LyricsLineChanged, 0, 0);
        }
        return 0;
    case WM_CLOSE: return 0;
    }
    return DefWindowProcW(window_, message, wp, lp);
}
