#pragma once

#include "control_settings.h"
#include "flyout_settings.h"
#include "taskbar_layout_options.h"

#include <filesystem>
#include <array>
#include <string>
#include <string_view>
#include <vector>

enum class Palette { Copper, Glacier, Moss, Amethyst, Ember, Midnight, Lagoon, Rosewood, Pearl, Count };

struct IslandSettings {
    int enabled = 0;
    int monitor = 0;
    int horizontal = 50;
    int vertical = 8;
    int compactWidth = 260;
    int width = 440;
    int height = 228;
    int radius = 26;
    int opacity = 95;
    int color = 0;
    int glass = 0;
    int speed = 250;
    int behavior = 0;
    int topmost = 1;
    int fullscreen = 1;
    int peek = 1;
    int volumePopup = 1;
    int powerPopup = 1;
    int micPopup = 1;
    int appNotifications = 0;
    int notificationSeconds = 5;
    int notificationPrivacy = 0;
    int gaming = 0;
    std::wstring notificationExclusions;
};

struct IslandOption {
    const char* key;
    int IslandSettings::*field;
    int minimum;
    int maximum;
};

inline constexpr std::array IslandOptions{
    IslandOption{"islandEnabled", &IslandSettings::enabled, 0, 1},
    IslandOption{"islandMonitor", &IslandSettings::monitor, -1, 9999},
    IslandOption{"islandHorizontal", &IslandSettings::horizontal, 0, 100},
    IslandOption{"islandVertical", &IslandSettings::vertical, 0, 600},
    IslandOption{"islandCompactWidth", &IslandSettings::compactWidth, 184, 336},
    IslandOption{"islandWidth", &IslandSettings::width, 360, 576},
    IslandOption{"islandHeight", &IslandSettings::height, 216, 312},
    IslandOption{"islandRadius", &IslandSettings::radius, 8, 36},
    IslandOption{"islandOpacity", &IslandSettings::opacity, 55, 100},
    IslandOption{"islandColor", &IslandSettings::color, 0, 4},
    IslandOption{"islandGlass", &IslandSettings::glass, 0, 1},
    IslandOption{"islandSpeed", &IslandSettings::speed, 100, 600},
    IslandOption{"islandBehavior", &IslandSettings::behavior, 0, 2},
    IslandOption{"islandTopmost", &IslandSettings::topmost, 0, 1},
    IslandOption{"islandFullscreen", &IslandSettings::fullscreen, 0, 1},
    IslandOption{"islandPeek", &IslandSettings::peek, 0, 1},
    IslandOption{"islandVolumePopup", &IslandSettings::volumePopup, 0, 1},
    IslandOption{"islandPowerPopup", &IslandSettings::powerPopup, 0, 1},
    IslandOption{"islandMicPopup", &IslandSettings::micPopup, 0, 1},
    IslandOption{"islandAppNotifications", &IslandSettings::appNotifications, 0, 1},
    IslandOption{"islandNotificationSeconds", &IslandSettings::notificationSeconds, 2, 15},
    IslandOption{"islandNotificationPrivacy", &IslandSettings::notificationPrivacy, 0, 2},
    IslandOption{"islandGaming", &IslandSettings::gaming, 0, 1},
};

struct AtmosphereVideo {
    bool paused = false;
    bool fill = true;
    bool highFrameRate = false;
    std::wstring file;
    int policy = 1, scale = 0, fps = 0, preset = 0;
    int hue = 210, speed = 100, density = 50, glow = 50, intensity = 70, mouse = 0, parallax = 30;
    int sensitivity = 100, smoothing = 65, response = 50, crop = 0;
};

struct AtmosphereMonitorSettings {
    std::wstring key;
    AtmosphereVideo video;
};

struct AtmosphereSettings : AtmosphereVideo {
    bool enabled = false;
    bool duplicate = false;
    bool spanning = false;
    unsigned releaseAfterSeconds = 30;
    std::wstring duplicateFile;
    int duplicatePreset = 0;
    bool batteryPause = false;
    unsigned rotationMinutes = 0;
    struct LibraryItem { std::wstring path; bool favourite = false; };
    std::vector<LibraryItem> library;
    std::vector<AtmosphereMonitorSettings> monitors;

    AtmosphereVideo Individual(std::wstring_view key, bool primary) const;
    AtmosphereVideo& Edit(std::wstring_view key, bool primary);
    bool RememberWallpaper(std::wstring_view path,bool recent);
};

struct ShellSettings {
    struct Entry { std::wstring id, name, category; unsigned launches = 0; };
    struct Display { std::wstring key; int enabled = 1, alignment = 1, edge = 0; };
    struct TaskbarDisplay { std::wstring key; int material=2, color=0x242033, opacity=100; };
    struct TaskbarLayoutDisplay { std::wstring key; NativeTaskbarLayout layout; };
    int enabled = 0, dock = 0, layout = 0, appearance = 3, opacity = 94, blur = 0, border = 1, radius = 20;
    int height = 58, padding = 8, spacing = 5, alignment = 1, allDisplays = 1, autoHide = 0, fullscreen = 1;
    int launcher = 0, width = 580, menuHeight = 430, position = 1, animations = 1, widgets = 0;
    int clock = 1, hotkey = 1, modifier = 0, shortcut = 'E', wallpaperAccent = 0;
    int nativeTaskbar = 0, nativeTaskbarOriginal = -1;
    int taskbarMaterial = 1, taskbarColor = 0x242033, taskbarOpacity = 65, taskbarAccent = 0;
    int taskbarRadius = 0, taskbarHorizontal = 0, taskbarVertical = 0, taskbarBorder = 0, taskbarBorderColor = 0xffffff;
    int taskbarGradientColor = 0x503964, taskbarGradientCustom = 0, taskbarGradientDirection = 0;
    int taskbarIconSize = 0, taskbarIconSpacing = 0;
    int startMaterial = 2, startColor = 0x242033, startOpacity = 92, startRadius = 0, startAccent = 0;
    int startBorder=0, startBorderColor=0xffffff, startGradientColor=0x523a68, startGradientDirection=0;
    int companionMode=0, companionHidden=0, companionMaterial=3, companionColor=0x242033, companionOpacity=76;
    int companionRadius=0, companionBorder=0, companionBorderColor=0xffffff;
    int companionGradientColor=0x523a68, companionGradientDirection=0;
    int taskbarDesktop = -1, taskbarWindow = -1, taskbarMaximized = -1, taskbarFullscreen = -1, taskbarStart = -1;
    int taskbarLight = -1, taskbarDark = -1;
    std::wstring timeFormat, dateFormat;
    std::vector<Entry> pins, recent, shortcuts;
    std::vector<Display> displays;
    std::vector<TaskbarDisplay> taskbarDisplays;
    NativeTaskbarLayout taskbarLayout;
    std::vector<TaskbarLayoutDisplay> taskbarLayoutDisplays;
};
struct ShellOption { const char* key; int ShellSettings::*field; int minimum, maximum; };
inline constexpr ShellOption ShellOptions[]{
    {"shellEnabled",&ShellSettings::enabled,0,1}, {"shellDock",&ShellSettings::dock,0,1},
    {"shellLayout",&ShellSettings::layout,0,3}, {"shellAppearance",&ShellSettings::appearance,0,3},
    {"shellOpacity",&ShellSettings::opacity,15,100}, {"shellBlur",&ShellSettings::blur,0,1},
    {"shellBorder",&ShellSettings::border,0,1}, {"shellRadius",&ShellSettings::radius,0,36},
    {"shellHeight",&ShellSettings::height,40,90}, {"shellPadding",&ShellSettings::padding,3,24},
    {"shellSpacing",&ShellSettings::spacing,0,16}, {"shellAlignment",&ShellSettings::alignment,0,2},
    {"shellAllDisplays",&ShellSettings::allDisplays,0,1}, {"shellAutoHide",&ShellSettings::autoHide,0,1},
    {"shellFullscreen",&ShellSettings::fullscreen,0,1}, {"shellLauncher",&ShellSettings::launcher,0,3},
    {"shellWidth",&ShellSettings::width,340,1040}, {"shellMenuHeight",&ShellSettings::menuHeight,280,800},
    {"shellPosition",&ShellSettings::position,0,2}, {"shellAnimations",&ShellSettings::animations,0,1},
    {"shellWidgets",&ShellSettings::widgets,0,1}, {"shellClock",&ShellSettings::clock,0,2},
    {"shellHotkey",&ShellSettings::hotkey,0,1}, {"shellModifier",&ShellSettings::modifier,0,2},
    {"shellShortcut",&ShellSettings::shortcut,'A','Z'}, {"shellWallpaperAccent",&ShellSettings::wallpaperAccent,0,1},
    {"shellNativeTaskbar",&ShellSettings::nativeTaskbar,0,2},
    {"shellNativeTaskbarOriginal",&ShellSettings::nativeTaskbarOriginal,-1,1},
    {"shellTaskbarMaterial",&ShellSettings::taskbarMaterial,1,4},
    {"shellTaskbarColor",&ShellSettings::taskbarColor,0,0xffffff},
    {"shellTaskbarOpacity",&ShellSettings::taskbarOpacity,0,100},
    {"shellTaskbarAccent",&ShellSettings::taskbarAccent,0,1},
    {"shellTaskbarRadius",&ShellSettings::taskbarRadius,0,32},
    {"shellTaskbarHorizontal",&ShellSettings::taskbarHorizontal,0,128},
    {"shellTaskbarVertical",&ShellSettings::taskbarVertical,0,16},
    {"shellTaskbarBorder",&ShellSettings::taskbarBorder,0,8},
    {"shellTaskbarBorderColor",&ShellSettings::taskbarBorderColor,0,0xffffff},
    {"shellTaskbarGradientColor",&ShellSettings::taskbarGradientColor,0,0xffffff},
    {"shellTaskbarGradientCustom",&ShellSettings::taskbarGradientCustom,0,1},
    {"shellTaskbarIconSize",&ShellSettings::taskbarIconSize,0,36},
    {"shellTaskbarIconSpacing",&ShellSettings::taskbarIconSpacing,0,8},
    {"shellStartBorder",&ShellSettings::startBorder,0,8},
    {"shellStartBorderColor",&ShellSettings::startBorderColor,0,0xffffff},
    {"shellStartGradientColor",&ShellSettings::startGradientColor,0,0xffffff},
    {"shellStartGradientDirection",&ShellSettings::startGradientDirection,0,3},
    {"shellCompanionMode",&ShellSettings::companionMode,0,2},
    {"shellCompanionHidden",&ShellSettings::companionHidden,0,1},
    {"shellCompanionMaterial",&ShellSettings::companionMaterial,1,4},
    {"shellCompanionColor",&ShellSettings::companionColor,0,0xffffff},
    {"shellCompanionOpacity",&ShellSettings::companionOpacity,0,100},
    {"shellCompanionRadius",&ShellSettings::companionRadius,0,36},
    {"shellCompanionBorder",&ShellSettings::companionBorder,0,8},
    {"shellCompanionBorderColor",&ShellSettings::companionBorderColor,0,0xffffff},
    {"shellCompanionGradientColor",&ShellSettings::companionGradientColor,0,0xffffff},
    {"shellCompanionGradientDirection",&ShellSettings::companionGradientDirection,0,3},
    {"shellTaskbarGradientDirection",&ShellSettings::taskbarGradientDirection,0,3},
    {"shellStartMaterial",&ShellSettings::startMaterial,1,4},
    {"shellStartColor",&ShellSettings::startColor,0,0xffffff},
    {"shellStartOpacity",&ShellSettings::startOpacity,0,100},
    {"shellStartRadius",&ShellSettings::startRadius,0,36},
    {"shellStartAccent",&ShellSettings::startAccent,0,1},
    {"shellTaskbarDesktop",&ShellSettings::taskbarDesktop,-1,4},
    {"shellTaskbarWindow",&ShellSettings::taskbarWindow,-1,4},
    {"shellTaskbarMaximized",&ShellSettings::taskbarMaximized,-1,4},
    {"shellTaskbarFullscreen",&ShellSettings::taskbarFullscreen,-1,4},
    {"shellTaskbarStart",&ShellSettings::taskbarStart,-1,4},
    {"shellTaskbarLight",&ShellSettings::taskbarLight,-1,4},
    {"shellTaskbarDark",&ShellSettings::taskbarDark,-1,4}
};

struct Settings {
    ControlSettings centre;
    FlyoutSettings quickSettings,notificationCentre,windowsSearch;
    Palette palette = Palette::Copper;
    bool motion = true;
    bool closeToTray = true;
    bool clock = false;
    bool clockPlaced = false;
    int clockX = 0;
    int clockY = 0;
    IslandSettings island;
    AtmosphereSettings atmosphere;
    ShellSettings shell;
    struct Lyrics {
        int enabled = 0, monitor = 0, horizontal = 50, vertical = 82;
        int mode = 0, family = 0, size = 36, weight = 1, alignment = 1;
        int color = 0xf4f5fa, accent = 0x9bcee9, automaticAccent = 1, opacity = 100, glow = 45, glass = 0;
        int animation = 1, speed = 260, offset = 0, clickThrough = 1, fullscreen = 1, islandLine = 0;
        int style = 0, scheme = 0, uppercase = 0, links = 1, sparkles = 1, songCard = 1;
        int active = 0xffe3f6, inactive = 0xffe3f6, halo = 0xff7ae0, backgroundA = 0x0b0814, backgroundB = 0x3a0f5c;
        int borderA = 0x7b2cff, borderB = 0xff3fd1, background = 0, backgroundOpacity = 60, border = 0;
        int borderWidth = 100, borderLevel = 100, panelOpacity = 50, zoneWidth = 64, hidePaused = 0, frames = 30;
        int shadow = 0, lineSpacing = 100, letterSpacing = 0, borderOpacity = 100, borderRadius = 14;
        int gradientAngle = 34, gradientMix = 100, hideBrowsers = 0;
        int pauseDelay = 0;
        std::wstring customFont;
        std::wstring musicAllow, musicBlock;
    } lyrics;
};

struct LyricsOption { const char* key; int Settings::Lyrics::*field; int minimum, maximum; };
inline constexpr LyricsOption LyricsOptions[]{
    {"lyricsEnabled", &Settings::Lyrics::enabled, 0, 1}, {"lyricsMonitor", &Settings::Lyrics::monitor, 0, 9999},
    {"lyricsHorizontal", &Settings::Lyrics::horizontal, 0, 100}, {"lyricsVertical", &Settings::Lyrics::vertical, 0, 100},
    {"lyricsMode", &Settings::Lyrics::mode, 0, 2}, {"lyricsFont", &Settings::Lyrics::family, 0, 5},
    {"lyricsSize", &Settings::Lyrics::size, 18, 64}, {"lyricsWeight", &Settings::Lyrics::weight, 0, 2},
    {"lyricsAlignment", &Settings::Lyrics::alignment, 0, 2}, {"lyricsTextColor", &Settings::Lyrics::color, 0, 0xffffff},
    {"lyricsAccentColor", &Settings::Lyrics::accent, 0, 0xffffff}, {"lyricsAlbumAccent", &Settings::Lyrics::automaticAccent, 0, 1},
    {"lyricsOpacity", &Settings::Lyrics::opacity, 20, 100}, {"lyricsGlow", &Settings::Lyrics::glow, 0, 100},
    {"lyricsGlass", &Settings::Lyrics::glass, 0, 1}, {"lyricsAnimation", &Settings::Lyrics::animation, 0, 4},
    {"lyricsSpeed", &Settings::Lyrics::speed, 100, 800}, {"lyricsOffset", &Settings::Lyrics::offset, -10000, 10000},
    {"lyricsClickThrough", &Settings::Lyrics::clickThrough, 0, 1}, {"lyricsFullscreen", &Settings::Lyrics::fullscreen, 0, 2},
    {"lyricsIslandLine", &Settings::Lyrics::islandLine, 0, 1},
    {"lyricsStyle", &Settings::Lyrics::style, 0, 16}, {"lyricsScheme", &Settings::Lyrics::scheme, 0, 27},
    {"lyricsUppercase", &Settings::Lyrics::uppercase, 0, 1}, {"lyricsStarLinks", &Settings::Lyrics::links, 0, 1},
    {"lyricsSparkles", &Settings::Lyrics::sparkles, 0, 1}, {"lyricsSongCard", &Settings::Lyrics::songCard, 0, 1},
    {"lyricsActiveColor", &Settings::Lyrics::active, 0, 0xffffff}, {"lyricsInactiveColor", &Settings::Lyrics::inactive, 0, 0xffffff},
    {"lyricsHaloColor", &Settings::Lyrics::halo, 0, 0xffffff}, {"lyricsBackgroundA", &Settings::Lyrics::backgroundA, 0, 0xffffff},
    {"lyricsBackgroundB", &Settings::Lyrics::backgroundB, 0, 0xffffff}, {"lyricsBorderA", &Settings::Lyrics::borderA, 0, 0xffffff},
    {"lyricsBorderB", &Settings::Lyrics::borderB, 0, 0xffffff}, {"lyricsBackground", &Settings::Lyrics::background, 0, 4},
    {"lyricsBackgroundOpacity", &Settings::Lyrics::backgroundOpacity, 0, 100}, {"lyricsBorder", &Settings::Lyrics::border, 0, 6},
    {"lyricsBorderWidth", &Settings::Lyrics::borderWidth, 20, 400}, {"lyricsBorderLevel", &Settings::Lyrics::borderLevel, 0, 250},
    {"lyricsPanelOpacity", &Settings::Lyrics::panelOpacity, 0, 100}, {"lyricsZoneWidth", &Settings::Lyrics::zoneWidth, 30, 95},
    {"lyricsHidePaused", &Settings::Lyrics::hidePaused, 0, 1}, {"lyricsFrames", &Settings::Lyrics::frames, 15, 60},
    {"lyricsShadow", &Settings::Lyrics::shadow, 0, 100}, {"lyricsLineSpacing", &Settings::Lyrics::lineSpacing, 70, 180},
    {"lyricsLetterSpacing", &Settings::Lyrics::letterSpacing, -2, 14}, {"lyricsBorderOpacity", &Settings::Lyrics::borderOpacity, 0, 100},
    {"lyricsBorderRadius", &Settings::Lyrics::borderRadius, 0, 80}, {"lyricsGradientAngle", &Settings::Lyrics::gradientAngle, 0, 360},
    {"lyricsGradientMix", &Settings::Lyrics::gradientMix, 0, 100}, {"lyricsHideBrowsers", &Settings::Lyrics::hideBrowsers, 0, 1},
    {"lyricsPauseDelay", &Settings::Lyrics::pauseDelay, 0, 5000},
};

class SettingsStore {
public:
    explicit SettingsStore(const std::filesystem::path& directory);
    [[nodiscard]] bool Load(Settings& settings) const;
    [[nodiscard]] bool Save(const Settings& settings) const;

private:
    std::filesystem::path path_;
};

std::filesystem::path DefaultProfileDirectory();
