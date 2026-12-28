#pragma once

#include "graphics.h"
#include "lyrics.h"
#include "settings.h"

inline constexpr const wchar_t* LyricsFonts[]{L"Segoe UI Variable Display", L"Georgia", L"Bahnschrift",
                                             L"Segoe UI", L"Consolas", L"Cambria"};
inline constexpr const wchar_t* LyricStyleNames[]{L"Eclipse", L"Constellation", L"Karaoke", L"Floating", L"Wave",
    L"Scroll", L"Subtitle", L"Minimal", L"Glass", L"Glow", L"Typewriter", L"Spectrum", L"Cinematic", L"Retro",
    L"Dynamic", L"Horizon", L"Focus"};
inline constexpr const wchar_t* LyricBackgroundNames[]{L"Transparent", L"Dim the screen", L"Solid colour", L"Gradient", L"Animated gradient"};
inline constexpr const wchar_t* LyricBorderNames[]{L"None", L"Neon glow", L"Pulse", L"Rainbow", L"Corners only", L"Thin line", L"Double line"};
inline constexpr const wchar_t* LyricTransitionNames[]{L"Instant", L"Fade", L"Slide", L"Zoom", L"Drop"};

const wchar_t* LyricPaletteName(int palette);
void ApplyLyricPalette(Settings::Lyrics& settings, int palette);
bool ImportLyricAppearance(HWND owner, Settings::Lyrics& settings);
const wchar_t* LyricFont(const Settings::Lyrics& settings);
bool LyricStyleAnimates(int style);
const LyricCue& PreviewCue(bool alternate);

struct LyricVisual {
    const LyricCue& cue;
    int64_t time;
    float transition;
    float phase;
    Color accent;
    std::wstring_view previous, next, track;
    int64_t position = 0, duration = 0;
    bool frozen = false;
    bool live = false;
};

void DrawStandaloneStyle(Surface& surface, Rect zone, const Settings::Lyrics& settings, const LyricVisual& frame);
void DrawStandaloneBackdrop(Surface& surface, Rect bounds, const Settings::Lyrics& settings, float phase);
