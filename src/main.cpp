#include "atmosphere.h"
#include "graphics.h"
#include "island.h"
#include "lyrics_overlay.h"
#include "modules.h"
#include "settings.h"
#include "shell.h"
#include "taskbar_effect.h"
#include "widgets.h"
#include "widget_weather.h"

#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <ole2.h>
#include <roapi.h>
#include <wtsapi32.h>
#include <wincodec.h>
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <future>
#include <span>
#include <string>
#include <thread>
#include <wrl/client.h>

namespace {
constexpr wchar_t WindowClass[] = L"Eclipse.DesktopSettings";
constexpr UINT TrayMessage = WM_APP + 1;
constexpr UINT_PTR AnimationTimer = 5;
constexpr UINT_PTR LyricsCardTimer = 6;
constexpr UINT LyricsCardHover = WM_APP + 35;
constexpr float RailWidth = 190;
constexpr float MinimumWidth = 786;
constexpr float MinimumHeight = 566;

enum class Page { Overview, Modules, Appearance, Performance, Island, Lyrics, Atmosphere, Shell, ControlCentre, Widgets };
enum ButtonId {
    Overview = 100, ModulePage, Appearance, Performance, Exit,
    OpenModules, Refresh, ToggleClock, Pause, Copper, Glacier, Moss, Motion, CloseToTray,
    IslandPage, IslandToggle, IslandPlacement, IslandStyle, IslandBehavior, IslandDefaults,
    IslandPreview, IslandRowStart, IslandLast = IslandRowStart + 11,
    AmethystTheme, LastExtraTheme = AmethystTheme + 5,
    LibraryPage, PopupPage, LibraryAdd, LibraryFiles, LibraryImport, LibraryClear, Startup, TaskbarSettings,
    FirstLibraryRow, LastLibraryRow = FirstLibraryRow + 11,
    NotificationPage, NotificationAccessButton, WindowsPrivacy, EditExclusions,
    LyricsPage, LyricsToggle, LyricsPlacement, LyricsType, LyricsEffects, LyricsSync, LyricsFiles,
    LyricsDefaults, LyricsImport, LyricsPrev, LyricsNext, LyricsEdit, LyricsRemove, LyricsReload,
    LyricsRowStart, LyricsRowLast = LyricsRowStart + 11, LyricsFolder, LyricsClearFolder, LyricsImportLook, LyricsLooks, LyricsFrame,
    LyricsLookOptions, LyricsCardUp, LyricsCardDown, LyricsStyleFirst, LyricsStyleLast = LyricsStyleFirst + 15,
    LyricsDesktopPreview, LyricsColors, LyricsFineType, LyricsBorder, LyricsBackground, LyricsDisplay,
    AtmospherePage, AtmosphereFile, AtmospherePreview, AtmosphereToggle, AtmospherePause, AtmosphereScale, AtmosphereRate,
    AtmosphereMonitor, AtmosphereMode, AtmosphereRelease, AtmosphereClear, AtmospherePolicy, AtmospherePresets, AtmosphereTuning,
    AtmosphereGallery, ShellPage, ShellTab, ShellTabEnd = ShellTab+5, ShellFieldButton, ShellFieldEnd = ShellFieldButton+5,
    ShellEnable, ShellTest, ShellDefaults, ShellExtra, ShellNativeAutoHide, ShellNativeVisible, ShellNativeDefault,
    ShellTaskbarTransparency, ShellMaterial, ShellPickColor, ShellOpacity, ShellAccent, ShellSurfaceExtra,
    ShellGeometry, ShellGradientOptions, ShellPreset, ShellDisplayProfile, ShellHeightIcons, ShellCompanion,
    CentrePage, CentreQuick, CentreNotification, CentreEnable, CentreDefaults, CentreMaterial, CentreOpacity,
    CentreTint, CentreAccent, CentreGeometry, CentrePresets, CentreRestoreAll, LyricsSources,
    WidgetsPage,WidgetEnable,WidgetLibrary,WidgetEditDesktop,WidgetMode,WidgetSelector,WidgetStyle,WidgetPlacement,
    WidgetAddElement,WidgetElementSelector,WidgetProperties,WidgetFiles,WidgetGallery,
    WidgetSkin1,WidgetSkin2,WidgetSkin3,WidgetSkin4,WidgetSkin5,WidgetImportIni,WidgetManager,CentreSearch,LastButton=CentreSearch,
};
enum class ButtonStyle { Navigation, Quiet, Primary, Choice, LyricCard };

constexpr wchar_t const* PageNames[] = {L"Overview", L"Modules", L"Appearance", L"Performance", L"Island", L"Lyrics", L"Atmosphere", L"Shell", L"Windows Panels", L"Widgets"};
constexpr wchar_t const* PageIcons[] = {L"\uE80F", L"\uECAA", L"\uE790", L"\uE945", L"\uE8A7", L"\uE8D6", L"\uE91B"};
constexpr int ThemeButton(int index) { return index < 3 ? Copper + index : AmethystTheme + index - 3; }

struct IslandRow {
    const wchar_t* label;
    size_t option;
    int step;
    const wchar_t* unit;
    bool cycle;
};

constexpr IslandRow PlacementRows[] = {
    {L"Monitor", 1, 1, L"", true}, {L"Horizontal position", 2, 5, L"%", false},
    {L"Top offset", 3, 8, L" dip", false}, {L"Compact width", 4, 8, L" dip", false},
    {L"Expanded width", 5, 16, L" dip", false}, {L"Expanded height", 6, 8, L" dip", false},
};
constexpr IslandRow StyleRows[] = {
    {L"Corner radius", 7, 2, L" dip", false}, {L"Opacity", 8, 5, L"%", false},
    {L"Accent color", 9, 1, L"", true}, {L"Glass tint", 10, 1, L"", true},
};
constexpr IslandRow BehaviorRows[] = {
    {L"Animation duration", 11, 50, L" ms", false}, {L"Expansion", 12, 1, L"", true},
    {L"Always on top", 13, 1, L"", true}, {L"Fullscreen applications", 14, 1, L"", true},
    {L"Peek on track change", 15, 1, L"", true},
    {L"Gaming mode", 22, 1, L"", true},
};
constexpr IslandRow PopupRows[] = {
    {L"Volume changes", 16, 1, L"", true}, {L"Battery and charging", 17, 1, L"", true},
    {L"Microphone changes", 18, 1, L"", true},
};

constexpr IslandRow NotificationRows[] = {
    {L"Time on screen", 20, 1, L" sec", false}, {L"Show notification", 21, 1, L"", true},
    {L"Animation duration", 11, 50, L" ms", false},
};

std::span<const IslandRow> Rows(int group) {
    if (group == 0) return PlacementRows;
    if (group == 1) return StyleRows;
    if (group == 4) return PopupRows;
    if (group == 5) return NotificationRows;
    return BehaviorRows;
}

INT_PTR CALLBACK ExclusionsDialog(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrW(dialog, DWLP_USER, lParam);
        SendDlgItemMessageW(dialog, 401, EM_SETLIMITTEXT, 2048, 0);
        SetDlgItemTextW(dialog, 401, reinterpret_cast<const std::wstring*>(lParam)->c_str());
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    if (LOWORD(wParam) == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
    if (LOWORD(wParam) != IDOK) return FALSE;
    wchar_t value[2049]{};
    GetDlgItemTextW(dialog, 401, value, ARRAYSIZE(value));
    *reinterpret_cast<std::wstring*>(GetWindowLongPtrW(dialog, DWLP_USER)) = value;
    EndDialog(dialog, IDOK);
    return TRUE;
}

struct Theme {
    Color background = 0x14151a;
    Color rail = 0x191a20;
    Color panel = 0x1c1e25;
    Color raised = 0x252730;
    Color border = 0x343641;
    Color text = 0xf3f0ed;
    Color muted = 0xb3b3bf;
    Color positive = 0xbbdca6;
    Color accent = 0xf1ae83;
    Color onAccent = 0x221712;
    bool highContrast = false;
    bool light = false;
};

struct ThemePreset { const wchar_t* name; Theme paint; };

constexpr ThemePreset Themes[] = {
    {L"Copper", {}},
    {L"Glacier", {0x121820, 0x18212b, 0x1b2733, 0x263645, 0x34495a, 0xe9f5fa, 0xacc3d2, 0xafd9c8, 0x9bcee9, 0x132633}},
    {L"Moss", {0x141a14, 0x1b231a, 0x222d20, 0x2b3728, 0x414f38, 0xf2f5eb, 0xb9c6aa, 0xaed6a3, 0xc5d998, 0x243017}},
    {L"Amethyst", {0x181421, 0x20182c, 0x2a2039, 0x352648, 0x503b63, 0xf6effb, 0xc7b5d2, 0xb0d7be, 0xd3aff8, 0x2c1840}},
    {L"Ember", {0x1c1414, 0x281919, 0x322020, 0x432929, 0x5d3c3a, 0xffefea, 0xd0b5ae, 0xb9d2a7, 0xff947c, 0x361914}},
    {L"Midnight", {0x0f1324, 0x141b30, 0x1b243e, 0x273456, 0x3e4d73, 0xecf0ff, 0xacbcde, 0xafdccf, 0xaebcff, 0x1b244a}},
    {L"Lagoon", {0x0e1b1c, 0x152728, 0x1c3435, 0x274344, 0x3c5858, 0xe8f6f5, 0xa7c9c8, 0xb8dba2, 0x84ddcf, 0x102f2a}},
    {L"Rosewood", {0x1d151a, 0x291d24, 0x33242d, 0x432b39, 0x634556, 0xfff1f7, 0xd2b7c7, 0xc7d5af, 0xf1afd0, 0x361e2e}},
    {L"Pearl", {0xf4f1ed, 0xeae5df, 0xfffcf7, 0xece5de, 0xcfc2b6, 0x292121, 0x5e5354, 0x416938, 0x93442c, 0xffffff, false, true}},
};
static_assert(std::size(Themes) == static_cast<size_t>(Palette::Count));

Color FromSystem(int index) {
    const COLORREF color = GetSysColor(index);
    return (static_cast<Color>(GetRValue(color)) << 16) |
           (static_cast<Color>(GetGValue(color)) << 8) | GetBValue(color);
}

COLORREF ToGdi(Color color) { return RGB(color >> 16, color >> 8, color); }

constexpr wchar_t RunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

std::wstring StartupCommand() {
    wchar_t path[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    return length && length < ARRAYSIZE(path) ? L"\"" + std::wstring(path, length) + L"\" --tray" : L"";
}

bool StartsWithWindows() {
    wchar_t command[32768]{};
    DWORD size = sizeof(command);
    return RegGetValueW(HKEY_CURRENT_USER, RunKey, L"Eclipse", RRF_RT_REG_SZ, nullptr, command, &size) == ERROR_SUCCESS &&
           _wcsicmp(command, StartupCommand().c_str()) == 0;
}

bool SetWindowsStartup(bool enabled) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, RunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    LSTATUS result = ERROR_INVALID_DATA;
    if (enabled) {
        const auto command = StartupCommand();
        if (!command.empty()) result = RegSetValueExW(key, L"Eclipse", 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                                                      static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    } else result = RegDeleteValueW(key, L"Eclipse");
    RegCloseKey(key);
    return result == ERROR_SUCCESS || (!enabled && result == ERROR_FILE_NOT_FOUND);
}

Theme ReadTheme(Palette palette) {
    HIGHCONTRASTW setting{sizeof(setting)};
    Theme theme = Themes[static_cast<size_t>(palette)].paint;
    theme.highContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(setting), &setting, 0) &&
                         (setting.dwFlags & HCF_HIGHCONTRASTON) != 0;
    if (theme.highContrast) {
        theme.background = theme.rail = theme.panel = theme.raised = FromSystem(COLOR_WINDOW);
        theme.text = theme.muted = theme.positive = theme.border = FromSystem(COLOR_WINDOWTEXT);
        theme.accent = FromSystem(COLOR_HIGHLIGHT);
        theme.onAccent = FromSystem(COLOR_HIGHLIGHTTEXT);
    }
    return theme;
}

struct Button {
    HWND window = nullptr;
    ButtonStyle style = ButtonStyle::Quiet;
    const wchar_t* icon = nullptr;
    bool shown = false;
    bool selected = false;
    bool hover = false;
    Color swatch = 0;
};

LRESULT CALLBACK TrackButton(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                             UINT_PTR, DWORD_PTR reference) {
    auto& button = *reinterpret_cast<Button*>(reference);
    if (message == WM_MOUSEMOVE && !button.hover) {
        TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, window, 0};
        if (TrackMouseEvent(&tracking)) {
            button.hover = true;
            if (button.style == ButtonStyle::LyricCard) PostMessageW(GetParent(window), LyricsCardHover, GetDlgCtrlID(window), 0);
        }
        InvalidateRect(window, nullptr, FALSE);
    } else if (message == WM_MOUSELEAVE) {
        button.hover = false;
        if (button.style == ButtonStyle::LyricCard) PostMessageW(GetParent(window), LyricsCardHover, GetDlgCtrlID(window), 1);
        InvalidateRect(window, nullptr, FALSE);
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

class Dashboard {
public:
    Dashboard(HINSTANCE instance, const std::filesystem::path& directory)
        : instance_(instance), surface_(graphics_), cardSurface_(graphics_), modules_(graphics_), library_(directory),
          island_(graphics_,library_,media_),
          lyricsLibrary_(directory), lyrics_(graphics_, lyricsLibrary_), widgets_(graphics_,media_,directory), store_(directory) {}
    ~Dashboard() { DeleteFonts(); }
    int Run(int show, bool safeMode, bool startInTray, UINT reopen, const TaskbarEffectOptions& effects);

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    bool CreateButtons();
    bool AddButton(int id, const wchar_t* label, ButtonStyle style, const wchar_t* icon = nullptr);
    void Place(int id, Rect box, const wchar_t* label = nullptr, bool selected = false);
    void Layout();
    void Draw(HDC fallback);
    void DrawButton(const DRAWITEMSTRUCT& item);
    void DrawOverview(float x, float right, float progress);
    void DrawModules(float x, float right);
    void DrawAppearance(float x, float right);
    void DrawPerformance(float x, float right);
    void DrawIsland(float x, float right);
    void LayoutIsland(float x, float right);
    void IslandCommand(int id);
    void LayoutLibrary(float x, float right);
    void DrawLibrary(float x, float right);
    void LibraryCommand(int id);
    std::wstring IslandValue(const IslandRow& row) const;
    bool SyncIsland();
    void UpdateIslandLyric();
    bool CreateLyricsButtons();
    void LayoutLyrics(float x, float right);
    void DrawLyrics(float x, float right);
    void LyricsCommand(int id);
    bool CreateAtmosphereButtons();
    bool CreateShellButtons();
    void LayoutShell(float x,float right);
    void DrawShell(float x,float right);
    void ShellCommand(int id);
    void ApplyShell();
    void RefreshShellAppearance();
    bool CreateCentreButtons();
    void LayoutCentre(float x,float right);
    void DrawCentre(float x,float right);
    void CentreCommand(int id);
    void ApplyCentre();
    void HandlePanelAction();
    void StopFlyouts();
    bool CreateWidgetButtons();
    void LayoutWidgets(float x,float right);
    void DrawWidgets(float x,float right);
    Rect WidgetCanvas() const;
    Rect WidgetPreviewRect(const WidgetItem& item) const;
    Rect WidgetGalleryCard(size_t index,float x,float right) const;
    bool WidgetPointer(UINT message,LPARAM lp);
    void WidgetCommand(int id);
    void CommitWidgets();
    void LayoutAtmosphere(float x, float right);
    void DrawAtmosphere(float x, float right);
    void AtmosphereCommand(int id);
    void ScheduleAtmosphereRotation();
    void RotateAtmosphere();
    RECT AtmospherePreviewBounds() const;
    const AtmosphereDisplay* SelectedAtmosphereDisplay();
    bool AtmosphereSuspended() const { return paused_ || sessionLocked_; }
    void DrawLyricsCard(const DRAWITEMSTRUCT& item);
    void StopCardPreview();
    void UpdateCardPreview();
    void Panel(Rect box);
    void DrawOrbit(Rect bounds, float progress);
    void Status(std::wstring_view label, float x, float y, Color dot);
    void ChangePage(Page page);
    void Command(int id);
    void ApplyTheme();
    void SetModulePaused(bool paused);
    bool SyncModules();
    void Persist();
    void RefreshSystem();
    void CreateFonts();
    void DeleteFonts();
    bool MotionAllowed() const;
    void StopAnimation();
    void AddTray();
    void RemoveTray();
    void TrayMenu(POINT point, bool clockMenu = false);
    void Open();

    HINSTANCE instance_;
    HWND window_ = nullptr;
    HICON icon_ = nullptr;
    Graphics graphics_;
    Surface surface_;
    Surface cardSurface_;
    Modules modules_;
    IslandLibrary library_;
    MediaService media_;
    ::Island island_;
    LyricsLibrary lyricsLibrary_;
    LyricsOverlay lyrics_;
    Atmosphere atmosphere_;
    WidgetEngine widgets_;
    size_t widgetItem_=0,widgetElement_=0;
    bool widgetAdvanced_=false,widgetDragging_=false,widgetResize_=false;
    Point widgetPointer_{};
    std::vector<WidgetElement> widgetBefore_;
    bool widgetGallery_=false;
    bool shellReady_ = false, shellRefreshPending_ = false;
    int shellTab_ = 0;
    std::wstring taskbarLayoutDisplay_;
    std::wstring atmosphereDisplay_;
    NotificationFeed notifications_;
    SettingsStore store_;
    Settings settings_;
    ShellModule shell_;
    TaskbarEffect taskbarEffect_;
    TaskbarEffect startEffect_;
    std::array<TaskbarEffect,3> flyouts_;
    size_t flyoutTab_=0;
    TaskbarEffectOptions taskbarEffectOptions_;
    bool taskbarDashboardOptIn_ = false, startDashboardOptIn_ = false;
    Theme theme_;
    Transition transition_;
    std::array<Button, static_cast<size_t>(LastButton - Overview + 1)> buttons_{};
    HFONT buttonFont_ = nullptr;
    HFONT iconFont_ = nullptr;
    Page page_ = Page::Overview;
    UINT dpi_ = 96;
    UINT reopen_ = 0;
    UINT taskbarCreated_ = 0;
    HPOWERNOTIFY batteryNotification_ = nullptr;
    HPOWERNOTIFY powerNotification_ = nullptr;
    HPOWERNOTIFY energySaverNotification_ = nullptr;
    HPOWERNOTIFY legacySaverNotification_ = nullptr;
    bool sessionNotifications_ = false;
    bool sessionLocked_ = false;
    float width_ = 1060;
    float height_ = 665;
    bool tray_ = false;
    bool paused_ = false;
    bool modulesReady_ = false;
    bool islandReady_ = false;
    bool lyricsReady_ = false, mediaRunning_ = false;
    int lyricsGroup_ = 0;
    int lyricCardRow_ = 0, lyricCardHover_ = 0, lyricCardPlaying_ = 0, lyricCardRowsVisible_ = 1;
    ULONGLONG lyricCardStart_ = 0;
    bool lyricsDemo_ = false;
    size_t lyricsSelection_ = 0;
    int islandGroup_ = 0;
    bool islandPreviewExpanded_ = false;
    bool animating_ = false;
    std::wstring notice_;
    std::wstring battery_ = L"Unavailable";
    std::wstring displays_ = L"Unavailable";
    std::wstring memory_ = L"Unavailable";
};

#include "lyrics_dashboard.inl"
#include "atmosphere_dashboard.inl"
#include "shell_dashboard.inl"
#include "flyout_dashboard.inl"
#include "widgets_dashboard.inl"

bool Dashboard::AddButton(int id, const wchar_t* label, ButtonStyle style, const wchar_t* icon) {
    auto& button = buttons_[static_cast<size_t>(id - Overview)];
    button.style = style;
    button.icon = icon;
    button.window = CreateWindowExW(0, WC_BUTTONW, label, WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                    0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
    return button.window && SetWindowSubclass(button.window, TrackButton, 1, reinterpret_cast<DWORD_PTR>(&button));
}

bool Dashboard::CreateButtons() {
    for (int index = 0; index < 4; ++index) {
        if (!AddButton(Overview + index, PageNames[index], ButtonStyle::Navigation, PageIcons[index])) return false;
    }
    for (int index = 0; index < static_cast<int>(Palette::Count); ++index) {
        if (!AddButton(ThemeButton(index), Themes[index].name, ButtonStyle::Choice)) return false;
        buttons_[static_cast<size_t>(ThemeButton(index) - Overview)].swatch = Themes[index].paint.accent;
    }
    for (int index = IslandRowStart; index <= IslandLast; ++index) {
        if (!AddButton(index, L"Change", ButtonStyle::Quiet)) return false;
    }
    for (int index = FirstLibraryRow; index <= LastLibraryRow; ++index) {
        if (!AddButton(index, (index - FirstLibraryRow) % 2 == 0 ? L"Edit" : L"Remove", ButtonStyle::Quiet)) return false;
    }
    return CreateLyricsButtons() && CreateAtmosphereButtons() && CreateShellButtons() && CreateCentreButtons() && CreateWidgetButtons() && AddButton(Exit, L"Exit Eclipse", ButtonStyle::Navigation, L"\uE8AC") &&
           AddButton(OpenModules, L"Manage modules", ButtonStyle::Primary) &&
           AddButton(Refresh, L"Refresh", ButtonStyle::Quiet) &&
           AddButton(ToggleClock, L"Enable clock", ButtonStyle::Primary) &&
           AddButton(Pause, L"Pause modules", ButtonStyle::Quiet) &&
           AddButton(Motion, L"Turn motion off", ButtonStyle::Quiet) &&
           AddButton(CloseToTray, L"Turn off", ButtonStyle::Quiet) &&
           AddButton(IslandPage, L"Island", ButtonStyle::Navigation, PageIcons[4]) &&
           AddButton(IslandToggle, L"Enable Island", ButtonStyle::Primary) &&
           AddButton(IslandPlacement, L"Placement", ButtonStyle::Choice) &&
           AddButton(IslandStyle, L"Appearance", ButtonStyle::Choice) &&
           AddButton(IslandBehavior, L"Behavior", ButtonStyle::Choice) &&
           AddButton(IslandDefaults, L"Restore defaults", ButtonStyle::Quiet) &&
           AddButton(IslandPreview, L"Expand preview", ButtonStyle::Quiet) &&
           AddButton(LibraryPage, L"Library", ButtonStyle::Choice) &&
           AddButton(PopupPage, L"Popups", ButtonStyle::Choice) &&
           AddButton(NotificationPage, L"Notifications", ButtonStyle::Choice) &&
           AddButton(NotificationAccessButton, L"Allow notifications", ButtonStyle::Primary) &&
           AddButton(WindowsPrivacy, L"Windows privacy", ButtonStyle::Quiet) &&
           AddButton(EditExclusions, L"Edit exclusions", ButtonStyle::Quiet) &&
           AddButton(LibraryAdd, L"Add website", ButtonStyle::Primary) &&
           AddButton(LibraryFiles, L"Add files", ButtonStyle::Quiet) &&
           AddButton(LibraryImport, L"Import Brim", ButtonStyle::Quiet) &&
           AddButton(LibraryClear, L"Clear shelf links", ButtonStyle::Quiet) &&
           AddButton(Startup, L"Start with Windows", ButtonStyle::Quiet) &&
           AddButton(TaskbarSettings, L"Windows taskbar settings", ButtonStyle::Quiet);
}

void Dashboard::Place(int id, Rect box, const wchar_t* label, bool selected) {
    auto& button = buttons_[static_cast<size_t>(id - Overview)];
    if (!button.window) return;
    button.shown = true;
    button.selected = selected;
    if (label) {
        wchar_t current[80]{};
        GetWindowTextW(button.window, current, ARRAYSIZE(current));
        if (std::wstring_view(current) != label) SetWindowTextW(button.window, label);
    }
    const auto pixel = [this](float value) { return static_cast<int>(std::lround(value * dpi_ / 96.0f)); };
    const int left = pixel(box.left);
    const int top = pixel(box.top);
    SetWindowPos(button.window, nullptr, left, top, pixel(box.right) - left, pixel(box.bottom) - top,
                 SWP_NOACTIVATE | SWP_NOZORDER | SWP_SHOWWINDOW);
    InvalidateRect(button.window, nullptr, FALSE);
}

void Dashboard::Layout() {
    RECT area{};
    GetClientRect(window_, &area);
    width_ = static_cast<float>(area.right) * 96 / static_cast<float>(dpi_);
    height_ = static_cast<float>(area.bottom) * 96 / static_cast<float>(dpi_);
    if (width_ < 1 || height_ < 1) return;
    const float x = RailWidth + 32;
    const float right = width_ - 32;
    const HWND focus = GetFocus();
    for (auto& button : buttons_) button.shown = false;
    const float railStep=std::clamp((height_-155)/10,39.f,48.f);
    const auto rail=[railStep](int row){return Box(14,110+railStep*row,RailWidth-28,railStep-6);};
    for (int index = 0; index < 4; ++index) {
        const int row = index < 2 ? index : index + 2;
        Place(Overview + index, rail(row), nullptr,
              static_cast<int>(page_) == index);
    }
    Place(IslandPage, rail(2), nullptr, page_ == Page::Island);
    Place(LyricsPage, rail(3), nullptr, page_ == Page::Lyrics);
    Place(AtmospherePage,rail(6),nullptr,page_==Page::Atmosphere);
    Place(ShellPage,rail(7),nullptr,page_==Page::Shell);
    Place(CentrePage,rail(8),nullptr,page_==Page::ControlCentre);
    Place(WidgetsPage,rail(9),nullptr,page_==Page::Widgets);
    Place(Exit, Box(14,std::max(110+10*railStep,height_-67),RailWidth-28,36));

    switch (page_) {
    case Page::Overview:
        Place(OpenModules, Box(x + 25, 227, 150, 40));
        Place(Refresh, Box(right - 101, 337, 83, 33));
        break;
    case Page::Modules:
        if (modulesReady_ && !paused_) {
            Place(ToggleClock, Box(right - 160, 141, 141, 38),
                  modules_.ClockEnabled() ? L"Disable clock" : L"Enable clock");
        }
        Place(Pause, Box(right - 160, 499, 141, 36), paused_ ? L"Resume modules" : L"Pause modules");
        Place(LyricsToggle, Box(right - 160, 238, 141, 36), settings_.lyrics.enabled ? L"Disable lyrics" : L"Enable lyrics");
        break;
    case Page::Appearance: {
        const float optionWidth = (right - x - 62) / 3;
        for (int index = 0; index < static_cast<int>(Palette::Count); ++index) {
            Place(ThemeButton(index), Box(x + 19 + (optionWidth + 12) * (index % 3), 169 + 47.0f * (index / 3), optionWidth, 38),
                  nullptr, static_cast<int>(settings_.palette) == index);
        }
        break;
    }
    case Page::Performance:
        Place(Motion, Box(right - 177, 157, 157, 38),
              settings_.motion ? L"Turn motion off" : L"Turn motion on");
        Place(CloseToTray, Box(right - 177, 263, 157, 38),
              settings_.closeToTray ? L"Disable tray closing" : L"Enable tray closing");
        Place(Startup, Box(x + 15, 495, 175, 34), StartsWithWindows() ? L"Disable startup" : L"Start with Windows");
        Place(TaskbarSettings, Box(x + 202, 495, 189, 34));
        break;
    case Page::Island: LayoutIsland(x, right); break;
    case Page::Lyrics: LayoutLyrics(x, right); break;
    case Page::Atmosphere: LayoutAtmosphere(x, right); break;
    case Page::Shell: LayoutShell(x, right); break;
    case Page::ControlCentre: LayoutCentre(x,right);break;
    case Page::Widgets: LayoutWidgets(x,right);break;
    }
    UpdateCardPreview();
    for (auto& button : buttons_) {
        if (button.shown || !(GetWindowLongPtrW(button.window, GWL_STYLE) & WS_VISIBLE)) continue;
        if (focus == button.window) {
            const auto id = page_ == Page::Lyrics ? LyricsPage : page_ == Page::Island ? IslandPage :
                            page_ == Page::Atmosphere ? AtmospherePage : page_ == Page::Shell ? ShellPage :
                            page_ == Page::ControlCentre ? CentrePage : page_==Page::Widgets?WidgetsPage:Overview + static_cast<int>(page_);
            SetFocus(buttons_[static_cast<size_t>(id - Overview)].window);
        }
        button.hover = false;
        ShowWindow(button.window, SW_HIDE);
    }
    InvalidateRect(window_, nullptr, FALSE);
}

void Dashboard::LayoutIsland(float x, float right) {
    Place(IslandToggle, Box(right - 147, 117, 129, 34), settings_.island.enabled ? L"Disable Island" : L"Enable Island");
    Place(IslandPreview, Box(right - 147, 158, 129, 34), islandPreviewExpanded_ ? L"Collapse preview" : L"Expand preview");
    constexpr int pages[]{IslandPlacement, IslandStyle, IslandBehavior, LibraryPage, PopupPage, NotificationPage};
    const float tabWidth = std::min(112.0f, (right - x - 30) / 6);
    for (int index = 0; index < static_cast<int>(std::size(pages)); ++index) {
        Place(pages[index], Box(x + (tabWidth + 6) * index, 218, tabWidth, 32), nullptr, index == islandGroup_);
    }
    if (islandGroup_ == 3) { LayoutLibrary(x, right); return; }
    const auto rows = Rows(islandGroup_);
    for (size_t index = 0; index < rows.size(); ++index) {
        const auto y = 270.0f + 41.0f * static_cast<float>(index);
        const auto id = IslandRowStart + static_cast<int>(index) * 2;
        if (rows[index].cycle) Place(id, Box(right - 121, y, 105, 29), rows[index].option == 1 ? L"Next display" : L"Change");
        else {
            Place(id, Box(right - 130, y, 54, 29), L"Less");
            Place(id + 1, Box(right - 70, y, 54, 29), L"More");
        }
    }
    if (islandGroup_ == 5) {
        const auto access = notifications_.Access();
        if (settings_.island.appNotifications || (access != NotificationAccess::Unpackaged && island_.Running())) {
            Place(NotificationAccessButton, Box(x + 15, 474, 171, 32),
                  access == NotificationAccess::Ask ? L"Request permission" : settings_.island.appNotifications ? L"Turn off mirroring" : L"Allow notifications");
        }
        Place(WindowsPrivacy, Box(x + 194, 474, 137, 32));
        Place(EditExclusions, Box(right - 145, 474, 129, 32));
    }
    Place(IslandDefaults, Box(right - 145, 526, 129, 30));
}

void Dashboard::LayoutLibrary(float x, float right) {
    if (library_.Web().size() < WebSlots) Place(LibraryAdd, Box(right - 115, 264, 102, 26));
    for (size_t index = 0; index < library_.Web().size(); ++index) {
        const float y = 296 + 25.0f * static_cast<float>(index);
        const int id = FirstLibraryRow + static_cast<int>(index) * 2;
        Place(id, Box(right - 123, y, 44, 23));
        Place(id + 1, Box(right - 73, y, 60, 23));
    }
    Place(LibraryFiles, Box(x + 14, 492, 94, 29));
    if (!library_.Shelf().empty()) Place(LibraryClear, Box(x + 116, 492, 124, 29));
    Place(LibraryImport, Box(right - 121, 492, 108, 29));
}

void Dashboard::DrawLibrary(float x, float right) {
    const float width = right - x;
    Panel(Box(x, 258, width, 196));
    surface_.Text(L"Web shortcuts", Box(x + 15, 263, 220, 29), Font::Section, theme_.text);
    const auto& shortcuts = library_.Web();
    if (shortcuts.empty()) surface_.Text(L"Add a website to put it in Island’s Web tab.", Box(x + 15, 310, width - 30, 30),
                                        Font::Body, theme_.muted);
    for (size_t index = 0; index < shortcuts.size(); ++index) {
        const float y = 296 + 25.0f * static_cast<float>(index);
        surface_.Text(shortcuts[index].name, Box(x + 15, y, 132, 22), Font::Small, theme_.text);
        surface_.Text(WebHost(shortcuts[index].url), {x + 152, y, right - 130, y + 22}, Font::Small, theme_.muted);
    }
    Panel(Box(x, 460, width, 69));
    surface_.Text(L"Shelf · " + std::to_wstring(library_.Shelf().size()) + L" of 10 links", Box(x + 14, 463, width - 30, 26),
                  Font::Label, theme_.text);
}

void Dashboard::LibraryCommand(int id) {
    bool saved = false;
    if (id == LibraryAdd) {
        if (library_.Web().size() >= WebSlots) return;
        WebShortcut item;
        if (!EditShortcut(instance_, window_, item, false)) return;
        saved = library_.SetWeb(library_.Web().size(), std::move(item));
    } else if (id == LibraryFiles) {
        const auto paths = PickShelfFiles(window_);
        if (paths.empty()) return;
        saved = library_.AddFiles(paths);
    } else if (id == LibraryClear) saved = library_.ClearFiles();
    else if (id == LibraryImport) {
        saved = library_.ImportBrim();
        if (!saved) {
            const auto source = PickBrimConfig(window_);
            if (source.empty()) return;
            saved = library_.ImportBrim(source);
        }
        notice_ = saved ? L"Imported Brim’s web shortcuts and shelf links." : L"Eclipse could not read Brim’s saved library.";
        if (saved) island_.LibraryChanged();
        Layout();
        return;
    } else {
        const auto index = static_cast<size_t>((id - FirstLibraryRow) / 2);
        if (index >= library_.Web().size()) return;
        if ((id - FirstLibraryRow) % 2) saved = library_.RemoveWeb(index);
        else {
            auto item = library_.Web()[index];
            if (!EditShortcut(instance_, window_, item, true)) return;
            saved = library_.SetWeb(index, std::move(item));
        }
    }
    notice_ = saved ? L"" : L"Eclipse could not save the Island library.";
    if (saved) island_.LibraryChanged();
    Layout();
}

std::wstring Dashboard::IslandValue(const IslandRow& row) const {
    const auto value = settings_.island.*IslandOptions[row.option].field;
    switch (row.option) {
    case 1:
        if (value < 0) return L"Follow active display";
        if (value == 0) return L"Primary display";
        for (const auto& display : IslandDisplays()) if (display.id == value) return display.label;
        return L"Disconnected · using primary";
    case 9: {
        constexpr wchar_t const* labels[]{L"Album artwork", L"Copper", L"Glacier", L"Moss", L"Dashboard"};
        return labels[value];
    }
    case 10:
    case 13:
    case 15:
    case 16:
    case 17:
    case 18: return value ? L"On" : L"Off";
    case 21: {
        constexpr const wchar_t* labels[]{L"App, title and message", L"App and title", L"App name only"};
        return labels[value];
    }
    case 22: return value ? L"Quiet popups and hide in fullscreen" : L"Off";
    case 12: {
        constexpr wchar_t const* labels[]{L"Expand on hover", L"Expand on click", L"Always expanded"};
        return labels[value];
    }
    case 14:
        if (value && island_.Running() && !island_.FullscreenEventsAvailable()) return L"Fullscreen events unavailable";
        return value ? L"Hide on selected display" : L"Keep visible";
    default: return std::to_wstring(value) + row.unit;
    }
}

void Dashboard::DrawIsland(float x, float right) {
    const auto span = right - x;
    Panel(Box(x, 106, span, 95));
    const auto option = settings_.island;
    const auto accent = IslandAccent(option, theme_.accent);
    const float areaWidth = span - 173;
    const float previewWidth = static_cast<float>(islandPreviewExpanded_ ? option.width : option.compactWidth) * 0.54f;
    const float previewHeight = islandPreviewExpanded_ ? 53.0f + static_cast<float>(option.height - 196) * 0.11f : 32.0f;
    surface_.Fill(Box(x + 13, 116, areaWidth, 75), theme_.rail, 9);
    if (!theme_.highContrast) {
        surface_.Clip(Box(x + 13, 116, areaWidth, 75));
        surface_.Glow({x + areaWidth * 0.65f, 156}, 102, accent, 0.36f);
        surface_.Unclip();
    }
    const auto preview = Box(x + 13 + (areaWidth - previewWidth) / 2, 116 + (75 - previewHeight) / 2,
                             previewWidth, previewHeight);
    DrawIslandShell(surface_, preview, std::min(previewHeight / 2, static_cast<float>(option.radius) * 0.70f),
                    option, accent, theme_.highContrast, true);
    surface_.Ring({preview.left + 18, preview.top + 16}, 6, theme_.highContrast ? theme_.text : accent, 1, 1.4f);
    surface_.Text(L"Eclipse Island", {preview.left + 31, preview.top + 3, preview.right - 10, preview.top + 29},
                  Font::Label, theme_.highContrast ? theme_.text : 0xf6f3f1);
    if (islandPreviewExpanded_) {
        surface_.Text(L"Media and quick actions", {preview.left + 17, preview.top + 28, preview.right - 10, preview.bottom - 3},
                      Font::Small, theme_.highContrast ? theme_.muted : 0xd0cdd4);
    }
    if (islandGroup_ == 3) { DrawLibrary(x, right); return; }
    const auto rows = Rows(islandGroup_);
    const float panelHeight = 41.0f * static_cast<float>(rows.size()) + 12;
    Panel(Box(x, 261, span, panelHeight));
    for (size_t index = 0; index < rows.size(); ++index) {
        const auto y = 269.0f + 41.0f * static_cast<float>(index);
        surface_.Text(rows[index].label, Box(x + 16, y, 168, 30), Font::Label, theme_.text);
        surface_.Text(IslandValue(rows[index]), {x + 188, y, right - 135, y + 30}, Font::Body, theme_.muted);
        if (index + 1 < rows.size()) surface_.Line({x + 16, y + 35}, {right - 16, y + 35}, theme_.border);
    }
    if (islandGroup_ == 5) {
        Panel(Box(x, 402, span, 118));
        surface_.Text(NotificationAccessLabel(notifications_.Access()), Box(x + 15, 413, span - 30, 28), Font::Label, theme_.text);
        surface_.Text(L"Mirrors new Windows notifications locally while Island is running.",
                      Box(x + 15, 442, span - 30, 22), Font::Small, theme_.muted);
    }
    if (paused_) surface_.Text(L"Desktop modules are paused. Resume them from Modules or the tray.",
                                Box(x + 1, 520, span - 149, 27), Font::Small, theme_.muted);
}

void Dashboard::CreateFonts() {
    DeleteFonts();
    const auto size = [this](int value) { return -MulDiv(value, static_cast<int>(dpi_), 96); };
    buttonFont_ = CreateFontW(size(14), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    iconFont_ = CreateFontW(size(16), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe Fluent Icons");
}

void Dashboard::DeleteFonts() {
    if (buttonFont_) DeleteObject(buttonFont_);
    if (iconFont_) DeleteObject(iconFont_);
    buttonFont_ = iconFont_ = nullptr;
}

void Dashboard::DrawButton(const DRAWITEMSTRUCT& item) {
    const auto& button = buttons_[item.CtlID - Overview];
    if (button.style == ButtonStyle::LyricCard) { DrawLyricsCard(item); return; }
    const auto hdc = item.hDC;
    const int state = SaveDC(hdc);
    if (!state) return;
    const auto scale = [this](int value) { return MulDiv(value, static_cast<int>(dpi_), 96); };
    const bool nav = button.style == ButtonStyle::Navigation;
    const bool primary = button.style == ButtonStyle::Primary;
    const bool active = primary || (theme_.highContrast && button.selected);
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const Color ground = nav ? theme_.rail : theme_.panel;
    auto fill = CreateSolidBrush(ToGdi(ground));
    FillRect(hdc, &item.rcItem, fill);
    DeleteObject(fill);

    const Color face = active ? theme_.accent : (button.hover || pressed || button.selected ? theme_.raised : ground);
    const Color edge = active || button.selected ? theme_.accent : theme_.border;
    auto border = CreatePen(PS_SOLID, 1, ToGdi(nav && !button.selected ? face : edge));
    auto brush = CreateSolidBrush(ToGdi(face));
    SelectObject(hdc, brush);
    SelectObject(hdc, border);
    const RECT& bounds = item.rcItem;
    RoundRect(hdc, bounds.left, bounds.top, bounds.right, bounds.bottom, scale(15), scale(15));

    RECT textBox = bounds;
    if (nav || button.swatch) {
        textBox.left += scale(nav ? 40 : 36);
        textBox.right -= scale(7);
    }
    SetBkMode(hdc, TRANSPARENT);
    const Color ink = active ? theme_.onAccent : (button.selected ? theme_.text : theme_.muted);
    SetTextColor(hdc, ToGdi(ink));
    if (button.icon) {
        if (iconFont_) SelectObject(hdc, iconFont_);
        auto glyph = bounds;
        glyph.left += scale(14);
        DrawTextW(hdc, button.icon, -1, &glyph, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    }
    HBRUSH swatch = nullptr;
    if (button.swatch) {
        swatch = CreateSolidBrush(ToGdi(theme_.highContrast ? ink : button.swatch));
        SelectObject(hdc, swatch);
        SelectObject(hdc, GetStockObject(NULL_PEN));
        const int middle = (bounds.top + bounds.bottom) / 2;
        Ellipse(hdc, scale(14), middle - scale(5), scale(24), middle + scale(5));
    }
    if (buttonFont_) SelectObject(hdc, buttonFont_);
    wchar_t label[80]{};
    GetWindowTextW(item.hwndItem, label, ARRAYSIZE(label));
    DrawTextW(hdc, label, -1, &textBox, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX |
              ((nav || button.swatch) ? DT_LEFT : DT_CENTER));
    if (item.itemState & ODS_FOCUS) {
        RECT focus = bounds;
        InflateRect(&focus, -scale(4), -scale(4));
        DrawFocusRect(hdc, &focus);
    }
    RestoreDC(hdc, state);
    DeleteObject(brush);
    DeleteObject(border);
    if (swatch) DeleteObject(swatch);
}

void Dashboard::Panel(Rect box) {
    surface_.Fill(box, theme_.panel, 15);
    surface_.Outline(box, theme_.border, 15);
}

void Dashboard::Status(std::wstring_view label, float x, float y, Color dot) {
    surface_.Circle({x + 4, y + 11}, 3, dot);
    surface_.Text(label, Box(x + 15, y, 164, 22), Font::Small, theme_.muted);
}

void Dashboard::DrawOrbit(Rect area, float progress) {
    surface_.Clip(area);
    const float x = (area.left + area.right) * 0.5f + 10;
    const float y = (area.top + area.bottom) * 0.5f;
    if (!theme_.highContrast) {
        surface_.Glow({x + 26, y - 4}, 118, theme_.accent, 0.29f);
        for (float radius : {72.0f, 88.0f, 106.0f}) surface_.Ring({x, y}, radius, theme_.accent, 0.21f);
    }
    surface_.Line({area.left + 12, y}, {area.right - 11, y}, theme_.border, 0.85f);
    surface_.Line({x, area.top + 5}, {x, area.bottom - 5}, theme_.border, 0.85f);
    if (!theme_.highContrast) surface_.Glow({x + 8, y - 6}, 64, theme_.accent, 0.68f);
    surface_.Circle({x, y}, 51, theme_.background);
    surface_.Ring({x + 1, y - 1}, 52, theme_.accent, 0.74f, 1.35f);
    const float phase = -0.35f - 0.60f * progress;
    surface_.Circle({x + std::cos(phase) * 88, y + std::sin(phase) * 88}, 3, theme_.accent);
    surface_.Circle({x - 88, y}, 1.7f, theme_.muted);
    surface_.Unclip();
}

void Dashboard::DrawOverview(float x, float right, float progress) {
    const float span = right - x;
    Panel(Box(x, 112, span, 178));
    DrawOrbit(Box(x + span * 0.52f, 115, span * 0.48f - 5, 171), progress);
    surface_.Text(L"ENGINE", Box(x + 25, 132, 150, 20), Font::Small, theme_.accent);
    surface_.Text(L"Eclipse Core", Box(x + 24, 152, span * 0.53f, 51), Font::Display, theme_.text);
    surface_.Text(L"Native desktop customization", Box(x + 27, 199, 240, 22), Font::Body, theme_.muted);

    const float leftWidth = (span - 15) * 0.46f;
    const float systemX = x + leftWidth + 15;
    Panel(Box(x, 320, leftWidth, 170));
    surface_.Text(L"Desktop modules", Box(x + 19, 336, leftWidth - 36, 31), Font::Section, theme_.text);
    const bool running = modules_.ClockEnabled() || island_.Running();
    const wchar_t* state = paused_ ? L"Modules paused" : island_.Running() && modules_.ClockEnabled() ? L"Island and clock active" :
        island_.Running() ? L"Island active" : modules_.ClockEnabled() ? L"Clock active" : L"Modules off";
    Status(state, x + 20, 385, running ? theme_.positive : theme_.muted);
    surface_.Text(L"Manage optional desktop features.", Box(x + 20, 414, leftWidth - 34, 23), Font::Small, theme_.muted);
    surface_.Text(tray_ ? L"Available in the system tray" : L"System tray unavailable",
                  Box(x + 20, 443, leftWidth - 34, 23), Font::Small, theme_.muted);

    Panel(Box(systemX, 320, right - systemX, 170));
    surface_.Text(L"System snapshot", Box(systemX + 19, 336, right - systemX - 111, 31), Font::Section, theme_.text);
    constexpr wchar_t const* labels[] = {L"Power", L"Displays", L"RAM used"};
    const std::wstring* values[] = {&battery_, &displays_, &memory_};
    for (int index = 0; index < 3; ++index) {
        const float y = 380.0f + 29.0f * index;
        surface_.Text(labels[index], Box(systemX + 20, y, 84, 23), Font::Small, theme_.muted);
        surface_.Text(*values[index], Box(systemX + 104, y, right - systemX - 120, 23), Font::Label, theme_.text);
    }
}

void Dashboard::DrawModules(float x, float right) {
    const float span = right - x;
    Panel(Box(x, 112, span, 96));
    surface_.Text(L"\uE916", Box(x + 19, 128, 27, 29), Font::Symbol, theme_.accent);
    surface_.Text(L"Desktop clock", Box(x + 50, 125, span - 224, 32), Font::Section, theme_.text);
    surface_.Text(modulesReady_ ? L"Drag to move it between displays." : L"The clock could not initialize.",
                  Box(x + 51, 163, span - 225, 20), Font::Small, theme_.muted);
    if (paused_) Status(L"Paused", right - 146, 150, theme_.accent);
    Panel(Box(x, 219, span, 68));
    surface_.Text(L"\uE8D6", Box(x + 19, 230, 27, 29), Font::Symbol, theme_.accent);
    surface_.Text(L"Desktop lyrics", Box(x + 50, 226, span - 224, 31), Font::Section, theme_.text);
    surface_.Text(L"Local lyrics synchronized to Windows media.", Box(x + 51, 256, span - 225, 20), Font::Small, theme_.muted);
    surface_.Text(L"Planned modules", Box(x, 294, span, 30), Font::Section, theme_.text);

    struct Planned { const wchar_t* title; const wchar_t* description; const wchar_t* icon; };
    constexpr Planned planned[] = {
        {L"Atmosphere", L"Video and procedural wallpapers", L"\uEB9F"},
        {L"Taskbar", L"Supported appearance controls", L"\uE737"},
        {L"Windows Panels", L"Quick Settings and Notification Centre", L"\uE713"},
        {L"Widgets", L"More desktop instruments", L"\uECAA"},
    };
    const float tileWidth = (span - 14) / 2;
    for (size_t index = 0; index < std::size(planned); ++index) {
        const float left = x + (tileWidth + 14) * static_cast<float>(index % 2);
        const float top = 329.0f + 74.0f * static_cast<float>(index / 2);
        Panel(Box(left, top, tileWidth, 63));
        surface_.Text(planned[index].icon, Box(left + 15, top + 10, 23, 27), Font::Symbol, theme_.muted);
        surface_.Text(planned[index].title, Box(left + 42, top + 7, tileWidth - 53, 24), Font::Label, theme_.text);
        surface_.Text(planned[index].description, Box(left + 42, top + 32, tileWidth - 52, 19), Font::Small, theme_.muted);
    }
    surface_.Text(L"Pause closes all Eclipse desktop modules.", Box(x, 501, span - 161, 30), Font::Small, theme_.muted);
}

void Dashboard::DrawAppearance(float x, float right) {
    const float span = right - x;
    Panel(Box(x, 112, span, 203));
    surface_.Text(L"Eclipse themes", Box(x + 19, 126, span - 38, 34), Font::Section, theme_.text);
    surface_.Text(L"Live preview", Box(x, 322, span, 36), Font::Section, theme_.text);
    Panel(Box(x, 365, span, 170));
    DrawOrbit(Box(x + span * 0.51f, 368, span * 0.49f - 5, 164), 1);
    surface_.Text(Themes[static_cast<size_t>(settings_.palette)].name, Box(x + 22, 395, span * 0.45f, 53), Font::Title, theme_.text);
    Status(L"Applied to Eclipse", x + 24, 459, theme_.accent);
    if (theme_.highContrast) {
        surface_.Text(L"Windows contrast colors take priority.", Box(x, 536, span, 24), Font::Small, theme_.muted);
    }
}

void Dashboard::DrawPerformance(float x, float right) {
    const float span = right - x;
    Panel(Box(x, 112, span, 104));
    surface_.Text(L"Interface motion", Box(x + 20, 127, span - 220, 35), Font::Section, theme_.text);
    const auto motionLabel = !settings_.motion ? L"Off" : MotionAllowed() ? L"On" : L"Reduced by Windows";
    Status(motionLabel, x + 21, 173, MotionAllowed() ? theme_.positive : theme_.muted);
    Panel(Box(x, 230, span, 104));
    surface_.Text(L"Close to system tray", Box(x + 20, 244, span - 220, 35), Font::Section, theme_.text);
    Status(!tray_ ? L"Tray unavailable" : settings_.closeToTray ? L"On" : L"Off", x + 21, 288,
           tray_ && settings_.closeToTray ? theme_.positive : theme_.muted);
    Panel(Box(x, 348, span, 126));
    surface_.Text(L"Rendering", Box(x + 20, 360, span - 40, 36), Font::Section, theme_.text);
    surface_.Text(L"The dashboard draws on demand and stops transitions when hidden.",
                  Box(x + 21, 407, span - 42, 25), Font::Body, theme_.muted);
    surface_.Text(L"Island and the desktop clock draw only when needed.",
                  Box(x + 21, 435, span - 42, 22), Font::Small, theme_.muted);
}

void Dashboard::Draw(HDC fallback) {
    if (!surface_.Begin(window_, dpi_, theme_.background)) {
        RECT bounds{};
        GetClientRect(window_, &bounds);
        FillRect(fallback, &bounds, GetSysColorBrush(COLOR_WINDOW));
        DrawTextW(fallback, L"Eclipse could not draw the dashboard. Resize the window to retry.", -1,
                  &bounds, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    surface_.Fill(Box(0, 0, RailWidth, height_), theme_.rail);
    surface_.Line({RailWidth, 0}, {RailWidth, height_}, theme_.border);
    surface_.Fill(Box(18, 21, 39, 39), theme_.raised, 11);
    surface_.Ring({37, 40}, 11.0f, theme_.accent, 1, 1.5f);
    surface_.Circle({43, 33}, 2.2f, theme_.accent);
    surface_.Text(L"Eclipse", Box(68, 19, 104, 30), Font::Section, theme_.text);
    surface_.Text(L"DESKTOP STUDIO", Box(69, 49, 103, 16), Font::Small, theme_.muted);
    surface_.Line({18, 87}, {RailWidth - 18, 87}, theme_.border);
    surface_.Line({18, height_ - 79}, {RailWidth - 18, height_ - 79}, theme_.border);
    surface_.Text(L"Eclipse 0.10.5", Box(24, height_ - 23, 145, 17), Font::Small, theme_.muted);

    const float x = RailWidth + 32;
    const float right = width_ - 32;
    constexpr wchar_t const* descriptions[] = {
        L"Desktop controls and a snapshot of this PC.", L"Manage the features that run on your desktop.",
        L"Customize the Eclipse dashboard and clock.", L"Control motion and background behavior.",
        L"Configure the floating media and system hub.",
        L"Sync local timed lyrics to your active Windows media player.",
        L"Play local videos behind the desktop icons on your displays.",
        L"Manage native Windows taskbar and Start appearance.",
        L"Style native Windows Quick Settings and Notification Centre.",
        L"Compose, position and share native desktop widgets.",
    };
    const size_t index = static_cast<size_t>(page_);
    surface_.Text(PageNames[index], Box(x, 20, right - x - 124, 45), Font::Title, theme_.text);
    surface_.Text(descriptions[index], Box(x + 1, 69, right - x, 23), Font::Body, theme_.muted);
    Status(paused_ ? L"Modules paused" : L"Core online", right - 106, 27, paused_ ? theme_.accent : theme_.positive);
    switch (page_) {
    case Page::Overview: DrawOverview(x, right, animating_ ? transition_.Value() : 1); break;
    case Page::Modules: DrawModules(x, right); break;
    case Page::Appearance: DrawAppearance(x, right); break;
    case Page::Performance: DrawPerformance(x, right); break;
    case Page::Island: DrawIsland(x, right); break;
    case Page::Lyrics: DrawLyrics(x, right); break;
    case Page::Atmosphere: DrawAtmosphere(x, right); break;
    case Page::Shell: DrawShell(x, right); break;
    case Page::ControlCentre: DrawCentre(x,right);break;
    case Page::Widgets: DrawWidgets(x,right);break;
    }
    if (!notice_.empty()) {
        const float y = height_ - 24;
        surface_.Fill(Box(x - 4, y, right - x + 4, 24), theme_.background);
        surface_.Text(notice_, Box(x, y, right - x, 22), Font::Small, theme_.accent);
    }
    surface_.End();
}

void Dashboard::ApplyTheme() {
    theme_ = ReadTheme(settings_.palette);
    const BOOL dark = !theme_.highContrast && !theme_.light;
    DwmSetWindowAttribute(window_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    const COLORREF caption = theme_.highContrast ? DWMWA_COLOR_DEFAULT : ToGdi(theme_.rail);
    const COLORREF title = theme_.highContrast ? DWMWA_COLOR_DEFAULT : ToGdi(theme_.muted);
    DwmSetWindowAttribute(window_, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
    DwmSetWindowAttribute(window_, DWMWA_TEXT_COLOR, &title, sizeof(title));
    modules_.UpdateTheme(theme_.accent, theme_.panel, theme_.text, theme_.border, theme_.highContrast);
    ApplyShell();
    ApplyCentre();
    widgets_.Apply(AtmosphereSuspended(),theme_.accent,MotionAllowed());
}

void Dashboard::RefreshSystem() {
    SYSTEM_POWER_STATUS power{};
    battery_ = L"Unavailable";
    if (GetSystemPowerStatus(&power)) {
        if (power.BatteryFlag != 255 && (power.BatteryFlag & 128)) battery_ = L"No battery";
        else if (power.BatteryLifePercent <= 100) {
            battery_ = std::to_wstring(power.BatteryLifePercent) + L"%";
            if (power.ACLineStatus == 1) battery_ += L" · Plugged in";
        } else if (power.ACLineStatus == 1) battery_ = L"Plugged in";
        else if (power.ACLineStatus == 0) battery_ = L"On battery";
    }
    const int count = GetSystemMetrics(SM_CMONITORS);
    displays_ = count > 0 ? std::to_wstring(count) + L" connected" : L"Unavailable";
    MEMORYSTATUSEX memory{sizeof(memory)};
    memory_ = GlobalMemoryStatusEx(&memory) ? std::to_wstring(memory.dwMemoryLoad) + L"%" : L"Unavailable";
    if (page_ == Page::Overview) InvalidateRect(window_, nullptr, FALSE);
}

void Dashboard::Persist() {
    if (!store_.Save(settings_)) notice_ = L"Eclipse could not save settings. Changes apply for this session.";
    else notice_.clear();
    if(settings_.quickSettings.enabled || settings_.notificationCentre.enabled || settings_.windowsSearch.enabled) ApplyCentre();
}

bool Dashboard::SyncModules() {
    if (AtmosphereSuspended()) atmosphere_.StopPreview();
    atmosphere_.Apply(settings_.atmosphere, AtmosphereSuspended());
    const bool enabled = settings_.clock && !paused_;
    const bool clockOk = modulesReady_ ? modules_.SetClockEnabled(enabled, settings_, theme_.accent) : !enabled;
    if (!clockOk) notice_ = L"The desktop clock could not start.";
    ApplyShell();
    ApplyCentre();
    widgets_.Apply(AtmosphereSuspended(),theme_.accent,MotionAllowed());
    return SyncIsland() && clockOk;
}

bool Dashboard::SyncIsland() {
    const bool enabled = settings_.island.enabled && !paused_;
    const bool showLyrics = settings_.lyrics.enabled && !paused_;
    if ((paused_ || sessionLocked_ || settings_.island.gaming) && lyricsDemo_) {
        lyricsDemo_ = false;
        lyrics_.EndPreview();
    }
    const bool shareLyrics = enabled && settings_.lyrics.islandLine;
    const bool widgetLyrics=widgets_.NeedsLyrics();
    const bool needMedia=enabled || showLyrics || widgets_.NeedsMedia();
    if (needMedia && !mediaRunning_) mediaRunning_ = media_.Start(window_);
    else if (!needMedia && mediaRunning_) { media_.Stop(); mediaRunning_ = false; }
    media_.SetMusicPolicy({(showLyrics || shareLyrics || widgetLyrics || widgets_.NeedsMusicMedia()) && !sessionLocked_ && !settings_.island.gaming,
                          settings_.lyrics.hideBrowsers!=0,settings_.lyrics.musicAllow,settings_.lyrics.musicBlock});
    const bool ready = islandReady_ ? island_.Apply(settings_.island, enabled, theme_.accent,
                                                  MotionAllowed(), theme_.highContrast) : !enabled;
    if (!ready) notice_ = L"Island could not start on this display.";
    const bool lyricsOk = lyricsReady_ ? lyrics_.Apply(settings_.lyrics, showLyrics || lyricsDemo_, shareLyrics || widgetLyrics, MotionAllowed(), sessionLocked_,
                                                       settings_.island.gaming != 0, theme_.highContrast, theme_.accent) : !showLyrics;
    if (!lyricsOk) notice_ = L"The lyrics overlay could not start.";
    auto snapshot = media_.Snapshot();
    if ((enabled || showLyrics) && !mediaRunning_) {
        snapshot.connecting = false;
        snapshot.notice = L"Windows media access is unavailable";
        island_.MediaUpdated(snapshot);
    }
    lyrics_.MediaUpdated(media_.MusicSnapshot());
    UpdateIslandLyric();
    widgets_.LyricsChanged(lyrics_.CurrentLine());
    widgets_.MediaChanged();
    notifications_.Configure(window_, ready && enabled && settings_.island.appNotifications && !sessionLocked_);
    return ready && lyricsOk;
}

void Dashboard::UpdateIslandLyric() {
    const auto current=media_.Snapshot(),music=media_.MusicSnapshot();
    const bool shown=current.available && music.available && current.sourceId==music.sourceId &&
                     current.title==music.title && current.artist==music.artist;
    island_.SetLyricLine(shown && settings_.lyrics.islandLine?lyrics_.CurrentLine():std::wstring_view{});
}

void Dashboard::SetModulePaused(bool paused) {
    paused_ = paused;
    if (SyncModules() && (notice_ == L"The desktop clock could not start." || notice_ == L"Island could not start on this display.")) {
        notice_.clear();
    }
    Layout();
}

bool Dashboard::MotionAllowed() const {
    BOOL windowsMotion = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &windowsMotion, 0);
    return settings_.motion && windowsMotion && !theme_.highContrast;
}

void Dashboard::StopAnimation() {
    if (animating_) KillTimer(window_, AnimationTimer);
    animating_ = false;
}

void Dashboard::ChangePage(Page page) {
    if (page_ == page) return;
    if (page_ == Page::Atmosphere) atmosphere_.StopPreview();
    StopCardPreview();
    StopAnimation();
    page_ = page;
    if (page_ == Page::Overview) {
        RefreshSystem();
        if (MotionAllowed() && IsWindowVisible(window_)) {
            transition_.Start();
            animating_ = SetTimer(window_, AnimationTimer, 16, nullptr) != 0;
        }
    }
    Layout();
}

void Dashboard::Command(int id) {
    if(id==WidgetsPage){ChangePage(Page::Widgets);return;}
    if(id==CentreSearch){CentreCommand(id);return;}
    if(id>WidgetsPage && id<=WidgetManager){WidgetCommand(id);return;}
    if (id == IslandPage) { ChangePage(Page::Island); return; }
    if (id == LyricsPage) { ChangePage(Page::Lyrics); return; }
    if (id > LyricsPage && id <= LyricsDisplay) { LyricsCommand(id); return; }
    if (id == AtmospherePage) { ChangePage(Page::Atmosphere); return; }
    if (id > AtmospherePage && id <= AtmosphereGallery) { AtmosphereCommand(id);return; }
    if (id == ShellPage) { ChangePage(Page::Shell); return; }
    if (id > ShellPage && id <= ShellCompanion) { ShellCommand(id);return; }
    if(id==CentrePage) {ChangePage(Page::ControlCentre);return;}
    if(id>CentrePage && id<=CentreRestoreAll) {CentreCommand(id);return;}
    if(id==LyricsSources) {LyricsCommand(id);return;}
    if (id == Startup) {
        const bool enabled = !StartsWithWindows();
        notice_ = SetWindowsStartup(enabled) ? L"" : L"Windows could not change Eclipse startup.";
        Layout();
        return;
    }
    if (id == TaskbarSettings) {
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(window_, L"open", L"ms-settings:taskbar", nullptr, nullptr, SW_SHOWNORMAL)) <= 32) {
            notice_ = L"Windows taskbar settings are unavailable.";
            Layout();
        }
        return;
    }
    if (id == LibraryPage || id == PopupPage || id == NotificationPage) {
        islandGroup_ = id == LibraryPage ? 3 : id == PopupPage ? 4 : 5;
        if (id == NotificationPage) notifications_.Refresh();
        Layout();
        return;
    }
    if (id == NotificationAccessButton) {
        const auto access = notifications_.Access();
        if (settings_.island.appNotifications && access != NotificationAccess::Ask) settings_.island.appNotifications = 0;
        else if (access != NotificationAccess::Unpackaged && island_.Running()) settings_.island.appNotifications = 1;
        if (SyncIsland() && settings_.island.appNotifications) notifications_.Request();
        Persist(); Layout(); return;
    }
    if (id == WindowsPrivacy) {
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(window_, L"open", L"ms-settings:privacy-notifications", nullptr, nullptr, SW_SHOWNORMAL)) <= 32) {
            notice_ = L"Windows notification privacy settings are unavailable.";
        }
        Layout(); return;
    }
    if (id == EditExclusions) {
        if (DialogBoxParamW(instance_, MAKEINTRESOURCEW(103), window_, ExclusionsDialog,
                            reinterpret_cast<LPARAM>(&settings_.island.notificationExclusions)) == IDOK) {
            SyncIsland(); Persist(); Layout();
        }
        return;
    }
    if ((id >= LibraryAdd && id <= LibraryClear) || (id >= FirstLibraryRow && id <= LastLibraryRow)) {
        LibraryCommand(id);
        return;
    }
    if (id >= IslandToggle && id <= IslandLast) { IslandCommand(id); return; }
    if (id >= Overview && id <= Performance) {
        ChangePage(static_cast<Page>(id - Overview));
        return;
    }
    if ((id >= Copper && id <= Moss) || (id >= AmethystTheme && id <= LastExtraTheme)) {
        settings_.palette = static_cast<Palette>(id <= Moss ? id - Copper : id - AmethystTheme + 3);
        ApplyTheme();
        Persist();
        SyncIsland();
        Layout();
        return;
    }
    switch (id) {
    case Exit: DestroyWindow(window_); return;
    case OpenModules: ChangePage(Page::Modules); return;
    case Refresh: RefreshSystem(); return;
    case Pause: SetModulePaused(!paused_); return;
    case ToggleClock: {
        if (paused_ || !modulesReady_) return;
        const bool previous = settings_.clock;
        settings_.clock = !modules_.ClockEnabled();
        if (!modules_.SetClockEnabled(settings_.clock, settings_, theme_.accent)) {
            settings_.clock = previous;
            notice_ = L"The desktop clock could not start.";
            Layout();
            return;
        }
        break;
    }
    case Motion:
        settings_.motion = !settings_.motion;
        if (!settings_.motion) StopAnimation();
        break;
    case CloseToTray: settings_.closeToTray = !settings_.closeToTray; break;
    default: return;
    }
    Persist();
    if (id == Motion) {ApplyShell();ApplyCentre();SyncIsland();}
    Layout();
}

void Dashboard::IslandCommand(int id) {
    if (id >= IslandPlacement && id <= IslandBehavior) {
        islandGroup_ = id - IslandPlacement;
        Layout();
        return;
    }
    if (id == IslandPreview) { islandPreviewExpanded_ = !islandPreviewExpanded_; Layout(); return; }

    const auto previous = settings_.island;
    if (id == IslandToggle) settings_.island.enabled = !settings_.island.enabled;
    else if (id == IslandDefaults) {
        settings_.island = {};
        settings_.island.enabled = previous.enabled;
    } else {
        const auto rows = Rows(islandGroup_);
        const auto index = static_cast<size_t>((id - IslandRowStart) / 2);
        if (index >= rows.size()) return;
        const auto& row = rows[index];
        const auto& option = IslandOptions[row.option];
        auto& value = settings_.island.*option.field;
        if (row.option == 1) {
            if (value < 0) value = 0;
            else {
                const auto displays = IslandDisplays();
                const auto next = std::find_if(displays.begin(), displays.end(), [value](const auto& display) { return display.id > value; });
                value = next == displays.end() ? -1 : next->id;
            }
        } else if (row.cycle) value = value < option.maximum ? value + 1 : option.minimum;
        else value = std::clamp(value + ((id - IslandRowStart) % 2 ? row.step : -row.step), option.minimum, option.maximum);
    }
    if (SyncIsland()) Persist();
    else {
        settings_.island = previous;
        SyncIsland();
    }
    if (settings_.island.gaming != previous.gaming) ApplyShell();
    Layout();
}

void Dashboard::AddTray() {
    NOTIFYICONDATAW data{sizeof(data)};
    data.hWnd = window_;
    data.uID = 1;
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    data.uCallbackMessage = TrayMessage;
    data.hIcon = icon_;
    wcscpy_s(data.szTip, L"Eclipse");
    tray_ = Shell_NotifyIconW(NIM_ADD, &data) != FALSE;
    if (tray_) {
        data.uVersion = NOTIFYICON_VERSION_4;
        if (!Shell_NotifyIconW(NIM_SETVERSION, &data)) RemoveTray();
    }
}

void Dashboard::RemoveTray() {
    if (!tray_) return;
    NOTIFYICONDATAW data{sizeof(data)};
    data.hWnd = window_;
    data.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &data);
    tray_ = false;
}

void Dashboard::Open() {
    ShowWindow(window_, IsIconic(window_) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(window_);
    RefreshSystem();
    UpdateCardPreview();
}

void Dashboard::TrayMenu(POINT point, bool clockMenu) {
    if (point.x == -1 && point.y == -1) {
        NOTIFYICONIDENTIFIER identifier{sizeof(identifier)};
        identifier.hWnd = window_;
        identifier.uID = 1;
        RECT icon{};
        if (!clockMenu && SUCCEEDED(Shell_NotifyIconGetRect(&identifier, &icon))) point = {icon.left, icon.top};
        else GetCursorPos(&point);
    }
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    constexpr UINT open = 1;
    AppendMenuW(menu, MF_STRING, open, L"Open Eclipse");
    SetMenuDefaultItem(menu, open, FALSE);
    if (clockMenu) AppendMenuW(menu, MF_STRING, ToggleClock, L"Disable clock");
    else AppendMenuW(menu, MF_STRING, Pause, paused_ ? L"Resume desktop modules" : L"Pause desktop modules");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, Exit, L"Exit Eclipse");
    SetForegroundWindow(window_);
    const auto command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                        point.x, point.y, 0, window_, nullptr);
    DestroyMenu(menu);
    PostMessageW(window_, WM_NULL, 0, 0);
    if (command == open) Open();
    else if (command) Command(static_cast<int>(command));
    else if (!clockMenu && tray_) {
        NOTIFYICONDATAW data{sizeof(data)};
        data.hWnd = window_;
        data.uID = 1;
        Shell_NotifyIconW(NIM_SETFOCUS, &data);
    }
}

LRESULT CALLBACK Dashboard::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<Dashboard*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<Dashboard*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        app->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    return app ? app->Handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Dashboard::Handle(UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == reopen_) {
        if (wParam == 1) SetModulePaused(true);
        Open();
        return 0;
    }
    if (message == taskbarCreated_) {
        tray_ = false;
        AddTray();
        atmosphere_.RefreshDesktop(settings_.atmosphere, AtmosphereSuspended());
        widgets_.Rebuild();
        shell_.MonitorsChanged();
        taskbarEffect_.ExplorerChanged();
        startEffect_.ExplorerChanged();
        if (!tray_ && !IsWindowVisible(window_)) Open();
        Layout();
        return 0;
    }
    switch (message) {
    case WM_CREATE:
        dpi_ = GetDpiForWindow(window_);
        CreateFonts();
        if (!CreateButtons()) return -1;
        modulesReady_ = modules_.Initialize(instance_, window_);
        islandReady_ = island_.Initialize(instance_, window_);
        lyricsReady_ = lyrics_.Initialize(instance_, window_);
        atmosphere_.Initialize(instance_, window_);
        widgets_.Initialize(instance_,window_);
        shellReady_ = shell_.Initialize(instance_,window_,graphics_,media_,settings_.shell,[this]{
            if(store_.Save(settings_)) return true;
            notice_=L"Eclipse could not save Shell settings.";
            return false;
        });
        ApplyTheme();
        SyncModules();
        ScheduleAtmosphereRotation();
        AddTray();
        batteryNotification_ = RegisterPowerSettingNotification(window_, &GUID_BATTERY_PERCENTAGE_REMAINING, DEVICE_NOTIFY_WINDOW_HANDLE);
        powerNotification_ = RegisterPowerSettingNotification(window_, &GUID_ACDC_POWER_SOURCE, DEVICE_NOTIFY_WINDOW_HANDLE);
        energySaverNotification_ = RegisterPowerSettingNotification(window_, &GUID_ENERGY_SAVER_STATUS, DEVICE_NOTIFY_WINDOW_HANDLE);
        legacySaverNotification_ = RegisterPowerSettingNotification(window_, &GUID_POWER_SAVING_STATUS, DEVICE_NOTIFY_WINDOW_HANDLE);
        sessionNotifications_ = WTSRegisterSessionNotification(window_, NOTIFY_FOR_THIS_SESSION) != FALSE;
        RefreshSystem();
        Layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto& limits = *reinterpret_cast<MINMAXINFO*>(lParam);
        const UINT dpi = GetDpiForWindow(window_);
        if (!dpi) break;
        RECT frame{0, 0, MulDiv(static_cast<int>(MinimumWidth), static_cast<int>(dpi), 96),
                   MulDiv(static_cast<int>(MinimumHeight), static_cast<int>(dpi), 96)};
        AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_CONTROLPARENT, dpi);
        limits.ptMinTrackSize = {frame.right - frame.left, frame.bottom - frame.top};
        return 0;
    }
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) {
            atmosphere_.StopPreview();
            StopCardPreview();
            StopAnimation();
            surface_.Reset();
        }
        else {
            surface_.Resize(window_, dpi_);
            Layout();
        }
        return 0;
    case WM_DPICHANGED: {
        dpi_ = HIWORD(wParam);
        const auto& box = *reinterpret_cast<RECT*>(lParam);
        CreateFonts();
        SetWindowPos(window_, nullptr, box.left, box.top, box.right - box.left, box.bottom - box.top,
                     SWP_NOACTIVATE | SWP_NOZORDER);
        surface_.Resize(window_, dpi_);
        Layout();
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(window_, &paint);
        Draw(paint.hdc);
        EndPaint(window_, &paint);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (item.CtlID >= Overview && item.CtlID <= LastButton && buttons_[item.CtlID - Overview].window) {
            DrawButton(item);
            return TRUE;
        }
        break;
    }
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED) Command(LOWORD(wParam));
        return 0;
    case WM_TIMER:
        if(wParam==WidgetTimer){
            if(widgets_.Tick() && page_==Page::Widgets && IsWindowVisible(window_) && !IsIconic(window_)) InvalidateRect(window_,nullptr,FALSE);
            return 0;
        }
        if(wParam==TaskbarGeometryTimer) {KillTimer(window_,TaskbarGeometryTimer);taskbarEffect_.Reflow();return 0;}
        if (wParam == 11) { RotateAtmosphere(); return 0; }
        if (wParam == 14) { KillTimer(window_,14);shellRefreshPending_=false;shell_.Refresh();return 0; }
        if (wParam == AtmosphereForegroundTimer) { atmosphere_.CheckForeground(); return 0; }
        if (wParam == AtmosphereVisibilityTimer || wParam == AtmosphereReleaseTimer) {
            atmosphere_.CheckVisibility();
            if (page_ == Page::Atmosphere) InvalidateRect(window_, nullptr, FALSE);
            return 0;
        }
        if (wParam == LyricsCardTimer) {
            if (!lyricCardStart_ || page_ != Page::Lyrics || !IsWindowVisible(window_) || IsIconic(window_)) StopCardPreview();
            else if (lyricCardPlaying_) InvalidateRect(buttons_[static_cast<size_t>(lyricCardPlaying_ - Overview)].window, nullptr, FALSE);
            else {
                const auto scale = [this](int value) { return MulDiv(value, static_cast<int>(dpi_), 96); };
                const RECT preview{scale(static_cast<int>(RailWidth)), scale(104), scale(static_cast<int>(width_)), scale(198)};
                InvalidateRect(window_, &preview, FALSE);
            }
            return 0;
        }
        if (wParam != AnimationTimer) break;
        if (transition_.Value() >= 1) StopAnimation();
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
    case LyricsCardHover: {
        const auto id = static_cast<int>(wParam);
        if (id < LyricsStyleFirst || id > LyricsStyleLast || page_ != Page::Lyrics || lyricsGroup_ != 5) return 0;
        if (lParam) {
            if (lyricCardHover_ == id) lyricCardHover_ = 0;
        } else if (MotionAllowed()) {
            lyricCardHover_ = id;
        }
        UpdateCardPreview();
        return 0;
    }
    case WM_MOUSEWHEEL:
        if (page_ == Page::Lyrics && lyricsGroup_ == 5) {
            LyricsCommand(GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? LyricsCardUp : LyricsCardDown);
            return 0;
        }
        break;
    case WM_DISPLAYCHANGE:
        widgets_.Rebuild();
        modules_.Reposition();
        island_.DisplaysChanged();
        lyrics_.DisplaysChanged();
        atmosphere_.RefreshDesktop(settings_.atmosphere, AtmosphereSuspended());
        shell_.MonitorsChanged();
        RefreshShellAppearance();
        RefreshSystem();
        return 0;
    case ShellRefresh:
        if(wParam==1) SyncIsland();
        else if(!shellRefreshPending_) shellRefreshPending_=SetTimer(window_,14,90,nullptr)!=0;
        return 0;
    case TaskbarEffectChanged:
        HandlePanelAction();
        taskbarEffect_.Update();
        startEffect_.Update();
        for(auto& effect:flyouts_) effect.Update();
        if(page_==Page::Shell || page_==Page::ControlCentre) InvalidateRect(window_,nullptr,FALSE);
        return 0;
    case WM_POWERBROADCAST:
        if (wParam == PBT_POWERSETTINGCHANGE && lParam) {
            const auto& change = *reinterpret_cast<const POWERBROADCAST_SETTING*>(lParam);
            if ((change.PowerSetting == GUID_ENERGY_SAVER_STATUS || change.PowerSetting == GUID_POWER_SAVING_STATUS) &&
                change.DataLength >= sizeof(DWORD)) {
                DWORD status = 0;
                memcpy(&status, change.Data, sizeof(status));
                atmosphere_.EnergySaverChanged(status != 0);
            }
        }
        if (wParam == PBT_APMPOWERSTATUSCHANGE || wParam == PBT_POWERSETTINGCHANGE) atmosphere_.CheckVisibility();
        if (wParam == PBT_APMSUSPEND) {atmosphere_.Stop();shell_.Stop();taskbarEffect_.SetEnabled(false);startEffect_.SetEnabled(false);StopFlyouts();}
        if (wParam == PBT_APMRESUMEAUTOMATIC) {atmosphere_.Apply(settings_.atmosphere, AtmosphereSuspended());ApplyShell();ApplyCentre();}
        if (wParam == PBT_POWERSETTINGCHANGE || wParam == PBT_APMPOWERSTATUSCHANGE || wParam == PBT_APMRESUMEAUTOMATIC) {
            RefreshSystem();
            island_.PowerChanged();
            taskbarEffect_.Update();
            startEffect_.Update();
        }
        return TRUE;
    case WM_ACTIVATE:
        if (LOWORD(wParam) != WA_INACTIVE) notifications_.Refresh();
        break;
    case WM_WTSSESSION_CHANGE:
        if (wParam == WTS_SESSION_LOCK || wParam == WTS_SESSION_UNLOCK) {
            sessionLocked_ = wParam == WTS_SESSION_LOCK;
            widgets_.Apply(AtmosphereSuspended(),theme_.accent,MotionAllowed());
            ApplyCentre();
            island_.SessionLocked(sessionLocked_);
            SyncIsland();
            if (sessionLocked_) atmosphere_.StopPreview();
            ApplyShell();
            atmosphere_.Apply(settings_.atmosphere, AtmosphereSuspended());
        }
        return 0;
    case IslandNotificationsChanged:
        notifications_.Refresh();
        if (notifications_.Access() != NotificationAccess::Allowed) island_.ClearNotification();
        else if (auto card = notifications_.TakeLatest()) island_.PresentNotification(std::move(*card));
        if (page_ == Page::Island && islandGroup_ == 5) Layout();
        return 0;
    case MediaChanged: {
        if (!mediaRunning_) return 0;
        const auto snapshot = media_.Snapshot();
        island_.MediaUpdated(snapshot);
        lyrics_.MediaUpdated(media_.MusicSnapshot());
        UpdateIslandLyric();
        widgets_.MediaChanged();
        widgets_.LyricsChanged(lyrics_.CurrentLine());
        if ((page_ == Page::Lyrics || page_==Page::Widgets) && IsWindowVisible(window_)) InvalidateRect(window_, nullptr, FALSE);
        return 0;
    }
    case LyricsLineChanged:
        UpdateIslandLyric();
        widgets_.LyricsChanged(lyrics_.CurrentLine());
        if ((page_ == Page::Lyrics || page_==Page::Widgets) && IsWindowVisible(window_)) InvalidateRect(window_, nullptr, FALSE);
        return 0;
    case LyricsPreviewFinished:
        lyricsDemo_ = false;
        SyncIsland();
        if (page_ == Page::Lyrics) Layout();
        return 0;
    case AtmosphereChanged:
        atmosphere_.CheckVisibility();
        if (page_ == Page::Atmosphere) Layout();
        return 0;
    case LyricsPositionChanged:
        settings_.lyrics.horizontal = static_cast<int>(wParam);
        settings_.lyrics.vertical = static_cast<int>(lParam);
        Persist();
        if (page_ == Page::Lyrics) Layout();
        return 0;
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
        ApplyTheme();
        SyncIsland();
        if (!MotionAllowed()) StopAnimation();
        Layout();
        return 0;
    case ClockMoved:
        settings_.clockPlaced = true;
        settings_.clockX = static_cast<int>(wParam);
        settings_.clockY = static_cast<int>(lParam);
        Persist();
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
    case ClockMenu:
        if (modules_.ClockEnabled()) TrayMenu({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}, true);
        return 0;
    case OpenIslandSettings:
        if (wParam) islandGroup_ = 3;
        ChangePage(Page::Island);
        Open();
        Layout();
        if (wParam == 2) LibraryCommand(LibraryFiles);
        return 0;
    case IslandLibraryChanged:
        if (page_ == Page::Island && islandGroup_ == 3) Layout();
        return 0;
    case TrayMessage:
        if (LOWORD(lParam) == NIN_SELECT || LOWORD(lParam) == NIN_KEYSELECT) Open();
        else if (LOWORD(lParam) == WM_CONTEXTMENU) TrayMenu({GET_X_LPARAM(wParam), GET_Y_LPARAM(wParam)});
        return 0;
    case WM_CLOSE:
        atmosphere_.StopPreview();
        StopCardPreview();
        if (settings_.closeToTray && tray_) {
            StopAnimation();
            ShowWindow(window_, SW_HIDE);
            surface_.Reset();
        } else DestroyWindow(window_);
        return 0;
    case WM_DESTROY:
        widgets_.Stop();
        StopFlyouts();
        StopAnimation();
        StopCardPreview();
        modules_.Stop();
        island_.Stop();
        lyrics_.Stop();
        atmosphere_.Stop();
        shell_.Stop();
        taskbarEffect_.SetEnabled(false);
        startEffect_.SetEnabled(false);
        media_.Stop();
        mediaRunning_ = false;
        notifications_.Configure(window_, false);
        if (sessionNotifications_) WTSUnRegisterSessionNotification(window_);
        RemoveTray();
        if (batteryNotification_) UnregisterPowerSettingNotification(batteryNotification_);
        if (powerNotification_) UnregisterPowerSettingNotification(powerNotification_);
        if (energySaverNotification_) UnregisterPowerSettingNotification(energySaverNotification_);
        if (legacySaverNotification_) UnregisterPowerSettingNotification(legacySaverNotification_);
        surface_.Reset();
        PostQuitMessage(0);
        return 0;
    case WidgetEnvironmentChanged: widgets_.EnvironmentChanged();return 0;
    case WidgetLayoutChanged: if(page_==Page::Widgets) Layout();return 0;
    case WM_LBUTTONDOWN:case WM_LBUTTONUP:case WM_MOUSEMOVE:case WM_CAPTURECHANGED:
        if(page_==Page::Widgets && WidgetPointer(message,lParam)) return 0;
        break;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

int Dashboard::Run(int show, bool safeMode, bool startInTray, UINT reopen, const TaskbarEffectOptions& effects) {
    if (!graphics_.Initialize()) return 1;
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES};
    if (!InitCommonControlsEx(&controls)) return 1;
    reopen_ = reopen;
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    paused_ = safeMode;
    taskbarEffectOptions_=effects;
    if (!store_.Load(settings_)) notice_ = L"Eclipse could not read settings. Defaults are in use.";
    if(effects.requested && !safeMode) settings_.shell.enabled=1;
    if (!library_.Load()) notice_ = L"Eclipse could not read the Island library.";
    if (!lyricsLibrary_.Load()) notice_ = L"Eclipse could not read the lyrics library.";

    icon_ = LoadIconW(instance_, MAKEINTRESOURCEW(101));
    if (!icon_) icon_ = LoadIconW(nullptr, IDI_APPLICATION);
    WNDCLASSEXW type{sizeof(type)};
    type.lpfnWndProc = Procedure;
    type.hInstance = instance_;
    type.hIcon = icon_;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = WindowClass;
    if (!RegisterClassExW(&type)) return 1;

    const UINT dpi = GetDpiForSystem();
    RECT outer{0, 0, MulDiv(1060, static_cast<int>(dpi), 96), MulDiv(638, static_cast<int>(dpi), 96)};
    AdjustWindowRectExForDpi(&outer, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_CONTROLPARENT, dpi);
    RECT work{};
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        const int width = std::min(outer.right - outer.left, work.right - work.left);
        const int height = std::min(outer.bottom - outer.top, work.bottom - work.top);
        outer.left = work.left + (work.right - work.left - width) / 2;
        outer.top = work.top + (work.bottom - work.top - height) / 2;
        outer.right = outer.left + width;
        outer.bottom = outer.top + height;
    }
    if (!CreateWindowExW(WS_EX_CONTROLPARENT, WindowClass, L"Eclipse Settings",
                         WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, outer.left, outer.top,
                         outer.right - outer.left, outer.bottom - outer.top, nullptr, nullptr, instance_, this)) return 1;
    taskbarEffect_.Configure(window_,taskbarEffectOptions_);
    startEffect_.Configure(window_,{},taskbar::Surface::Start);
    ApplyCentre();
    if(effects.requested && !safeMode) taskbarEffect_.SetEnabled(shellReady_ && settings_.shell.enabled);
    if (!startInTray || !tray_ || safeMode) {
        ShowWindow(window_, show);
        UpdateWindow(window_);
    }

    MSG message{};
    BOOL received = 0;
    while ((received = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN && IsChild(window_, message.hwnd)) {
            SendMessageW(message.hwnd, BM_CLICK, 0, 0);
        } else if (!IsDialogMessageW(window_, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return received < 0 ? 1 : static_cast<int>(message.wParam);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    int count = 0;
    wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    bool safeMode = false;
    bool startInTray = false;
    TaskbarEffectOptions taskbarEffects;
    std::filesystem::path profile;
    for (int index = 1; arguments && index < count; ++index) {
        if (std::wstring_view(arguments[index]) == L"--safe-mode") safeMode = true;
        if (std::wstring_view(arguments[index]) == L"--tray") startInTray = true;
        if (std::wstring_view(arguments[index]) == L"--profile-dir" && index + 1 < count) profile = arguments[++index];
        else ParseTaskbarEffectArgument(arguments[index],taskbarEffects);
    }
    LocalFree(arguments);

    const UINT reopen = RegisterWindowMessageW(L"Eclipse.OpenSettings.1");
    const HANDLE singleInstance = CreateMutexW(nullptr, FALSE, L"Local\\Eclipse.Desktop.1");
    if (!singleInstance || !reopen) {
        if (singleInstance) CloseHandle(singleInstance);
        MessageBoxW(nullptr, L"Eclipse could not initialize its Windows session.", L"Eclipse", MB_OK | MB_ICONERROR);
        return 1;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (const HWND running = FindWindowW(WindowClass, nullptr)) {
            DWORD process = 0;
            GetWindowThreadProcessId(running, &process);
            AllowSetForegroundWindow(process);
            if (!startInTray || safeMode) PostMessageW(running, reopen, safeMode ? 1 : 0, 0);
        }
        CloseHandle(singleInstance);
        return 0;
    }

    int status = 0;
    const auto com = OleInitialize(nullptr);
    const auto winrt = RoInitialize(RO_INIT_SINGLETHREADED);
    {
        Dashboard dashboard(instance, profile.empty() ? DefaultProfileDirectory() : profile);
        status = dashboard.Run(show, safeMode, startInTray, reopen, taskbarEffects);
    }
    if (SUCCEEDED(winrt)) RoUninitialize();
    if (SUCCEEDED(com)) OleUninitialize();
    CloseHandle(singleInstance);
    if (status) MessageBoxW(nullptr, L"Eclipse could not start its Windows settings dashboard.",
                            L"Eclipse", MB_OK | MB_ICONERROR);
    return status;
}
