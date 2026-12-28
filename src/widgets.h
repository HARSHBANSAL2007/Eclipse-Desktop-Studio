#pragma once
#include "graphics.h"
#include "media.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

constexpr UINT_PTR WidgetTimer = 27;
constexpr UINT WidgetEnvironmentChanged = WM_APP + 56;
constexpr UINT WidgetLayoutChanged = WM_APP + 57;

enum class WidgetPart { Text, Image, Shape, Clock, Analog, Date, Calendar, Countdown, Stopwatch,
    Cpu, Gpu, Memory, Disk, Network, Battery, Uptime, Media, Lyrics, Spectrum, Shortcut, System, Weather, Count };
enum class WidgetSkin { Minimal, Glass, Cyberpunk, Monochrome, Neon, Future, Automotive, Custom, Count };
enum class WidgetPlate { Transparent, Solid, Gradient, Glass, Count };
enum class WidgetChart { Number, Bar, Gauge, History, Count };
enum class WidgetReadout { Standard, Value, Bar };

struct WidgetElement {
    WidgetPart kind=WidgetPart::Text;
    int x=12,y=12,w=216,h=68;
    int size=22,opacity=100,alignment=0,glow=0,group=0;
    bool hidden=false;
    WidgetChart chart=WidgetChart::Bar;
    Color color=0xf5f1fa;
    std::wstring content, font=L"Segoe UI", format, fontFile;
    int weight=600;
    int textCase=0, letterSpacing=0, digitSpacing=0;
    Color digitColor=0x1000000;
    WidgetReadout readout=WidgetReadout::Standard;
};

struct WidgetItem {
    std::wstring title=L"Widget",monitor;
    int x=40,y=40,w=250,h=128,angle=0;
    WidgetSkin skin=WidgetSkin::Glass;
    WidgetPlate plate=WidgetPlate::Gradient;
    Color accent=0xa9b1ff, background=0x161624, end=0x292346;
    int opacity=90,radius=20;
    bool hidden=false,through=false,fullscreen=true;
    std::vector<WidgetElement> elements;
};

struct WidgetDocument {
    bool enabled=false, grid=true;
    int sampleSeconds=2;
    std::vector<WidgetItem> items;
};

struct WidgetCatalogEntry { const wchar_t* name; WidgetPart kind; const wchar_t* category; };
extern const WidgetCatalogEntry WidgetCatalog[];
extern const size_t WidgetCatalogSize;
const wchar_t* WidgetKindName(WidgetPart kind);
const wchar_t* WidgetSkinName(WidgetSkin skin);
struct DesktopSkin { const wchar_t* name; const wchar_t* description; };
extern const DesktopSkin DesktopSkins[];
extern const size_t DesktopSkinCount;
WidgetItem MakeDesktopSkin(size_t selection);
struct RainmeterImport { WidgetItem skin; unsigned skipped=0; bool ignoredOptions=false; };
bool ImportRainmeterSkin(const std::filesystem::path& file,RainmeterImport& result);
bool ExportDesktopSkin(const std::filesystem::path& path,const WidgetItem& skin);
bool ImportDesktopSkin(const std::filesystem::path& path,const std::filesystem::path& assets,WidgetItem& skin);
WidgetItem MakeWidget(WidgetPart part);
void SetWidgetSkin(WidgetItem& item,WidgetSkin skin);
bool SaveWidgetFile(const std::filesystem::path& path,const WidgetDocument& doc);
bool LoadWidgetFile(const std::filesystem::path& path,WidgetDocument& doc);
bool WidgetLocalPath(std::wstring_view path);
bool WidgetWebsite(std::wstring_view link);
bool WidgetImagePath(std::wstring_view path);
std::wstring WidgetDisplayKey(HMONITOR monitor);
bool MatchRainmeterPlacement(const std::filesystem::path& file,WidgetItem& skin);

class WidgetEngine {
public:
    WidgetEngine(Graphics& graphics,MediaService& media,std::filesystem::path directory);
    ~WidgetEngine();
    bool Initialize(HINSTANCE instance,HWND owner);
    WidgetDocument& Document();
    const WidgetDocument& Document() const;
    bool Save() const;
    std::filesystem::path SkinAssetDirectory() const;
    void Apply(bool suspended,Color accent,bool motion);
    void Rebuild();
    void SetItemEnabled(size_t index,bool enabled);
    void Stop();
    bool Tick();
    void EnvironmentChanged();
    void MediaChanged();
    void LyricsChanged(std::wstring_view line);
    void SetEdit(bool active);
    bool Editing() const;
    bool NeedsMedia() const;
    bool NeedsLyrics() const;
    bool NeedsMusicMedia() const;
    void Preview(Surface& surface,Rect rect,const WidgetItem& item) const;
private:
    struct State;
    std::unique_ptr<State> state_;
};
