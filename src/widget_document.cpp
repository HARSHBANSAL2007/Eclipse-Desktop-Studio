#include "widgets.h"
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <sstream>

const WidgetCatalogEntry WidgetCatalog[]{
    {L"Digital clock",WidgetPart::Clock,L"Time"}, {L"Analog clock",WidgetPart::Analog,L"Time"},
    {L"Date",WidgetPart::Date,L"Time"}, {L"Calendar",WidgetPart::Calendar,L"Time"},
    {L"Countdown",WidgetPart::Countdown,L"Time"}, {L"Stopwatch",WidgetPart::Stopwatch,L"Time"},
    {L"CPU",WidgetPart::Cpu,L"Hardware"}, {L"GPU and VRAM",WidgetPart::Gpu,L"Hardware"},
    {L"Memory",WidgetPart::Memory,L"Hardware"}, {L"Disk",WidgetPart::Disk,L"Hardware"},
    {L"Network",WidgetPart::Network,L"Hardware"}, {L"Battery",WidgetPart::Battery,L"Hardware"},
    {L"Uptime",WidgetPart::Uptime,L"Hardware"}, {L"Now playing",WidgetPart::Media,L"Media"},
    {L"Synced lyrics",WidgetPart::Lyrics,L"Media"}, {L"Audio visualizer",WidgetPart::Spectrum,L"Media"},
    {L"Sticky note",WidgetPart::Text,L"Personal"}, {L"Image",WidgetPart::Image,L"Personal"},
    {L"Shape",WidgetPart::Shape,L"Design"}, {L"Shortcut",WidgetPart::Shortcut,L"Personal"},
    {L"Quick controls",WidgetPart::System,L"System"}, {L"Weather",WidgetPart::Weather,L"Personal"},
};
const size_t WidgetCatalogSize=std::size(WidgetCatalog);
const wchar_t* WidgetKindName(WidgetPart kind) {
    for(const auto& item:WidgetCatalog) if(item.kind==kind) return item.name;
    return L"Widget";
}

const wchar_t* WidgetSkinName(WidgetSkin skin) {
    constexpr const wchar_t* names[]{L"Minimal",L"Glass",L"Cyberpunk",L"Monochrome",L"Neon",L"Futuristic",L"Automotive",L"Custom"};
    return names[static_cast<size_t>(skin)];
}

void SetWidgetSkin(WidgetItem& item,WidgetSkin skin) {
    struct Swatch {Color accent,background,end,text;WidgetPlate plate;int opacity,radius,glow;};
    constexpr Swatch choices[]{
        {0xd9d2ec,0x191820,0x191820,0xf9f6ff,WidgetPlate::Transparent,100,0,0},
        {0xbab0ff,0x181b2d,0x353050,0xf6f4ff,WidgetPlate::Glass,92,22,0},
        {0xffcf38,0x171520,0x3f1839,0xfff1c0,WidgetPlate::Gradient,99,3,11},
        {0xe9e9ec,0x131316,0x2d2d31,0xf5f5f7,WidgetPlate::Solid,100,13,0},
        {0x4cfedb,0x101c2b,0x231331,0xc9fff5,WidgetPlate::Gradient,93,16,35},
        {0x7bcaff,0x101a2f,0x152f3e,0xdbefff,WidgetPlate::Gradient,97,10,10},
        {0xff945d,0x181a20,0x34303a,0xffebe0,WidgetPlate::Gradient,100,17,0},
    };
    item.skin=skin;
    if(skin==WidgetSkin::Custom) return;
    const auto& color=choices[static_cast<size_t>(skin)];
    item.accent=color.accent;item.background=color.background;item.end=color.end;
    item.plate=color.plate;item.opacity=color.opacity;item.radius=color.radius;
    for(auto& element:item.elements){element.color=color.text;element.glow=color.glow;}
}

WidgetItem MakeWidget(WidgetPart part) {
    WidgetItem w;
    w.title=WidgetKindName(part);
    if(part==WidgetPart::Calendar) {w.w=282;w.h=250;}
    else if(part==WidgetPart::Analog) {w.w=196;w.h=208;}
    else if(part==WidgetPart::Media) {w.w=322;w.h=150;}
    else if(part==WidgetPart::Spectrum) {w.w=280;w.h=152;}
    else if(part==WidgetPart::System) {w.w=262;w.h=128;}
    WidgetElement element;
    element.kind=part;element.w=w.w-24;element.h=w.h-38;
    element.y=29;
    if(part==WidgetPart::Text) element.content=L"Write a note";
    else if(part==WidgetPart::Countdown) element.content=L"300";
    w.elements.push_back(std::move(element));
    SetWidgetSkin(w,WidgetSkin::Glass);
    return w;
}

bool WidgetLocalPath(std::wstring_view path) {
    if(path.size()<4 || path.size()>2048 || path[1]!=L':' || (path[2]!=L'\\' && path[2]!=L'/')) return false;
    const wchar_t root[]{path[0],L':',L'\\',0};
    const auto type=GetDriveTypeW(root);
    return (type==DRIVE_FIXED || type==DRIVE_REMOVABLE || type==DRIVE_CDROM) && path.find(L':',2)==path.npos;
}

bool WidgetWebsite(std::wstring_view url) {
    const size_t prefix=url.starts_with(L"https://")?8:url.starts_with(L"http://")?7:0;
    return prefix && url.size()>prefix && url.size()<2049 && url[prefix]!=L'/' &&
        url.find_first_of(L" \t\r\n\\") == url.npos;
}

bool WidgetImagePath(std::wstring_view path) {
    if(!WidgetLocalPath(path)) return false;
    auto ext=std::filesystem::path(path).extension().wstring();
    CharLowerBuffW(ext.data(),static_cast<DWORD>(ext.size()));
    return ext==L".png" || ext==L".jpg" || ext==L".jpeg" || ext==L".bmp";
}

namespace {
std::string Encode(std::wstring_view text) {
    std::wstring clean(text);
    std::replace(clean.begin(),clean.end(),L'\r',L' ');
    std::replace(clean.begin(),clean.end(),L'\n',L' ');
    const int count=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,clean.data(),static_cast<int>(clean.size()),nullptr,0,nullptr,nullptr);
    if(count<=0) return {};
    std::string result(static_cast<size_t>(count),0);
    WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,clean.data(),static_cast<int>(clean.size()),result.data(),count,nullptr,nullptr);
    return result;
}
bool Decode(const std::string& text,std::wstring& value,size_t max) {
    if(text.empty()){value.clear();return true;}
    if(text.find('\0')!=text.npos || text.find('\r')!=text.npos || text.find('\n')!=text.npos) return false;
    const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0);
    if(count<=0 || static_cast<size_t>(count)>max) return false;
    value.resize(static_cast<size_t>(count));
    return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),value.data(),count)==count;
}
bool End(std::istringstream& row){row>>std::ws;return row.eof();}
template<class Enum> bool ValidEnum(int value){return value>=0 && value<static_cast<int>(Enum::Count);}
bool ParseElement(std::istringstream& row, WidgetElement& e) {
    int kind=0,chart=0,hidden=0;
    std::string text,font;
    if(!(row>>kind>>e.x>>e.y>>e.w>>e.h>>e.size>>e.opacity>>e.alignment>>e.glow>>e.group>>hidden>>chart>>e.color>>
         std::quoted(text)>>std::quoted(font)) || !ValidEnum<WidgetPart>(kind) ||
       !ValidEnum<WidgetChart>(chart) || e.color>0xffffff || e.w<12 || e.w>720 || e.h<12 || e.h>640 ||
       e.x<0 || e.x>720 || e.y<0 || e.y>640 || !Decode(text,e.content,2048) || !Decode(font,e.font,60)) return false;
    e.kind=static_cast<WidgetPart>(kind);e.chart=static_cast<WidgetChart>(chart);e.hidden=hidden!=0;
    e.size=std::clamp(e.size,8,100);e.opacity=std::clamp(e.opacity,10,100);e.alignment=std::clamp(e.alignment,0,2);
    e.glow=std::clamp(e.glow,0,100);e.group=std::clamp(e.group,0,8);
    if(!End(row)) {
        int readout=0;
        std::string format;
        if(!(row>>e.weight>>readout>>std::quoted(format)) || readout<0 || readout>2 ||
           !Decode(format,e.format,80)) return false;
        e.weight=std::clamp(e.weight,100,900);
        e.readout=static_cast<WidgetReadout>(readout);
        if(!End(row)) {
            std::string path;
            if(!(row>>e.textCase>>e.letterSpacing>>e.digitSpacing>>e.digitColor>>std::quoted(path)) || !End(row) ||
               e.digitColor>0x1000000 || !Decode(path,e.fontFile,2048)) return false;
            if(!e.fontFile.empty() && !WidgetLocalPath(e.fontFile)) return false;
            e.textCase=std::clamp(e.textCase,0,2);
            e.letterSpacing=std::clamp(e.letterSpacing,-20,32);
            e.digitSpacing=std::clamp(e.digitSpacing,-20,32);
        }
    }
    if(e.font.empty()) e.font=L"Segoe UI";
    if(e.kind==WidgetPart::Image && !e.content.empty() && !WidgetLocalPath(e.content)) return false;
    if(e.kind==WidgetPart::Shortcut && !e.content.empty() && !WidgetLocalPath(e.content) && !WidgetWebsite(e.content)) return false;
    return true;
}
void WriteWidgetDocument(std::ostream& file,const WidgetDocument& doc) {
        file<<"ECLIPSE-WIDGETS 1\nL "<<doc.enabled<<' '<<doc.grid<<' '<<doc.sampleSeconds<<'\n';
        for(const auto& w:doc.items) {
            file<<"W "<<std::quoted(Encode(w.title))<<' '<<std::quoted(Encode(w.monitor))<<' '<<w.x<<' '<<w.y<<' '<<w.w<<' '<<w.h<<' '<<w.angle
                <<' '<<static_cast<int>(w.skin)<<' '<<static_cast<int>(w.plate)<<' '<<w.accent<<' '<<w.background<<' '<<w.end<<' '<<w.opacity<<' '<<w.radius
                <<' '<<w.hidden<<" 0 "<<w.through<<' '<<w.fullscreen<<'\n';
            for(const auto& e:w.elements) {
                file<<"E "<<static_cast<int>(e.kind)<<' '<<e.x<<' '<<e.y<<' '<<e.w<<' '<<e.h<<' '
                    <<e.size<<' '<<e.opacity<<' '<<e.alignment<<' '<<e.glow<<' '<<e.group<<' '<<e.hidden<<' '<<static_cast<int>(e.chart)
                    <<' '<<e.color<<' '<<std::quoted(Encode(e.content))<<' '<<std::quoted(Encode(e.font));
                const bool typography=e.textCase || e.letterSpacing || e.digitSpacing || e.digitColor<=0xffffff || !e.fontFile.empty();
                if(e.weight!=600 || e.readout!=WidgetReadout::Standard || !e.format.empty() || typography)
                    file<<' '<<e.weight<<' '<<static_cast<int>(e.readout)<<' '<<std::quoted(Encode(e.format));
                if(typography) file<<' '<<e.textCase<<' '<<e.letterSpacing<<' '<<e.digitSpacing<<' '<<e.digitColor<<' '<<std::quoted(Encode(e.fontFile));
                file<<'\n';
            }
        }
}

bool ReadWidgetDocument(std::istream& file,WidgetDocument& doc) {
    std::string line;
    if(!std::getline(file,line)) return false;
    if(line.ends_with('\r')) line.pop_back();
    if(line!="ECLIPSE-WIDGETS 1") return false;
    WidgetDocument loaded;
    bool options=false;
    while(std::getline(file,line)) {
        if(line.ends_with('\r')) line.pop_back();
        if(line.empty()) continue;
        if(line.size()>12000) return false;
        std::istringstream row(line);
        char type=0;
        row>>type;
        if(type=='L'){
            int enabled=0,grid=0;
            if(options || !loaded.items.empty() || !(row>>enabled>>grid>>loaded.sampleSeconds) || !End(row)) return false;
            loaded.enabled=enabled!=0;loaded.grid=grid!=0;options=true;
            loaded.sampleSeconds=std::clamp(loaded.sampleSeconds,1,30);
        } else if(type=='W') {
            WidgetItem w;
            int skin=0,plate=0,hidden=0,top=0,through=0,fullscreen=0;
            std::string title,monitor;
            if(!options || loaded.items.size()>=24 ||
                !(row>>std::quoted(title)>>std::quoted(monitor)>>w.x>>w.y>>w.w>>w.h>>w.angle>>skin>>plate>>
                  w.accent>>w.background>>w.end>>w.opacity>>w.radius>>hidden>>top>>through>>fullscreen) || !End(row) ||
                !ValidEnum<WidgetSkin>(skin) || !ValidEnum<WidgetPlate>(plate) || w.w<80 || w.w>720 || w.h<56 || w.h>640 ||
                w.accent>0xffffff || w.background>0xffffff || w.end>0xffffff || !Decode(title,w.title,80) || !Decode(monitor,w.monitor,256)) return false;
            w.x=std::clamp(w.x,0,16384);w.y=std::clamp(w.y,0,16384);w.angle=std::clamp(w.angle,-180,180);
            w.opacity=std::clamp(w.opacity,15,100);w.radius=std::clamp(w.radius,0,80);
            w.skin=static_cast<WidgetSkin>(skin);w.plate=static_cast<WidgetPlate>(plate);
            w.hidden=hidden!=0;w.through=through!=0;w.fullscreen=fullscreen!=0;
            loaded.items.push_back(std::move(w));
        } else if(type=='E') {
            if(loaded.items.empty() || loaded.items.back().elements.size()>=16) return false;
            WidgetElement e;
            if(!ParseElement(row,e)) return false;
            loaded.items.back().elements.push_back(std::move(e));
        } else return false;
    }
    if(!options || !file.eof()) return false;
    doc=std::move(loaded);
    return true;
}
}

bool SaveWidgetFile(const std::filesystem::path& path,const WidgetDocument& doc) {
    if(path.empty()) return false;
    std::error_code error;
    if(!path.parent_path().empty()) std::filesystem::create_directories(path.parent_path(),error);
    if(error) return false;
    auto temp=path;temp+=L".tmp";
    std::ofstream file(temp,std::ios::binary|std::ios::trunc);
    WriteWidgetDocument(file,doc);
    file.close();
    if(file && MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
    std::filesystem::remove(temp,error);
    return false;
}

bool LoadWidgetFile(const std::filesystem::path& path,WidgetDocument& doc) {
    std::error_code error;
    if(std::filesystem::file_size(path,error)>1024*1024 || error) return false;
    std::ifstream file(path,std::ios::binary);
    return ReadWidgetDocument(file,doc);
}

namespace {
constexpr size_t SkinAssetLimit=4*1024*1024, SkinPackageLimit=16*1024*1024;
struct SkinImage { size_t layer; char type; std::string bytes; };

char ImageType(std::string_view image) {
    if(image.starts_with("\x89PNG\r\n\x1a\n")) return 'P';
    if(image.starts_with("\xff\xd8\xff")) return 'J';
    if(image.starts_with("BM")) return 'B';
    return 0;
}

const wchar_t* SkinImageExtension(char type) {
    return type=='P'?L".png":type=='J'?L".jpg":L".bmp";
}
}

bool ExportDesktopSkin(const std::filesystem::path& path,const WidgetItem& skin) {
    auto bundle=skin;
    bundle.monitor.clear();bundle.x=40;bundle.y=40;bundle.hidden=false;
    std::vector<SkinImage> images;
    size_t total=0;
    std::error_code error;
    for(size_t i=0;i<bundle.elements.size();++i) {
        auto& element=bundle.elements[i];
        element.fontFile.clear();
        if(element.kind==WidgetPart::Weather || (element.kind==WidgetPart::Shortcut && !WidgetWebsite(element.content)))
            element.content.clear();
        if(element.kind!=WidgetPart::Image || element.content.empty()) continue;
        if(!WidgetImagePath(element.content)) return false;
        const auto size=std::filesystem::file_size(element.content,error);
        if(error || !size || size>SkinAssetLimit || size+total>SkinPackageLimit-1024*1024) return false;
        std::ifstream file(element.content,std::ios::binary);
        std::string bytes(static_cast<size_t>(size),0);
        if(!file.read(bytes.data(),static_cast<std::streamsize>(bytes.size()))) return false;
        const auto type=ImageType(bytes);
        if(!type) return false;
        total+=bytes.size();images.push_back({i,type,std::move(bytes)});
        element.content.clear();
    }
    std::ostringstream layout;
    WriteWidgetDocument(layout,WidgetDocument{false,true,2,{std::move(bundle)}});
    const auto text=layout.str();
    auto temp=path;temp+=L".tmp";
    std::ofstream file(temp,std::ios::binary|std::ios::trunc);
    file<<"ECLIPSE-SKIN 1\n"<<text.size()<<' '<<images.size()<<'\n'<<text;
    for(const auto& image:images) file<<image.layer<<' '<<image.type<<' '<<image.bytes.size()<<'\n'<<image.bytes;
    file.close();
    if(file && MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
    std::filesystem::remove(temp,error);
    return false;
}

bool ImportDesktopSkin(const std::filesystem::path& path,const std::filesystem::path& assets,WidgetItem& skin) {
    std::error_code error;
    if(std::filesystem::file_size(path,error)>SkinPackageLimit || error) return false;
    std::ifstream file(path,std::ios::binary);
    std::string header;
    size_t length=0,count=0;
    if(!std::getline(file,header) || header!="ECLIPSE-SKIN 1" || !(file>>length>>count) ||
       file.get()!='\n' || !length || length>1024*1024 || count>16) return false;
    std::string text(length,0);
    if(!file.read(text.data(),static_cast<std::streamsize>(length))) return false;
    std::istringstream layout(text);
    WidgetDocument document;
    if(!ReadWidgetDocument(layout,document) || document.items.size()!=1 || document.items.front().elements.empty()) return false;
    auto& item=document.items.front();
    item.monitor.clear();item.x=40;item.y=40;item.hidden=false;
    for(auto& element:item.elements) {
        element.fontFile.clear();
        if(element.kind==WidgetPart::Image || element.kind==WidgetPart::Weather ||
           (element.kind==WidgetPart::Shortcut && !WidgetWebsite(element.content))) element.content.clear();
    }
    std::vector<SkinImage> images;
    for(size_t i=0;i<count;++i) {
        SkinImage image{};
        if(!(file>>image.layer>>image.type>>length) || file.get()!='\n' || !length || length>SkinAssetLimit ||
           image.layer>=item.elements.size() || item.elements[image.layer].kind!=WidgetPart::Image ||
           std::any_of(images.begin(),images.end(),[&](const auto& known){return known.layer==image.layer;})) return false;
        image.bytes.resize(length);
        if(!file.read(image.bytes.data(),static_cast<std::streamsize>(length)) || !ImageType(image.bytes) ||
           image.type!=ImageType(image.bytes)) return false;
        images.push_back(std::move(image));
    }
    if(file.peek()!=std::char_traits<char>::eof()) return false;
    if(!images.empty()) {
        GUID key{};
        wchar_t name[40]{};
        if(assets.empty() || FAILED(CoCreateGuid(&key)) || !StringFromGUID2(key,name,ARRAYSIZE(name))) return false;
        const auto folder=assets/name;
        std::filesystem::create_directories(assets,error);
        if(error || !std::filesystem::create_directory(folder,error)) return false;
        std::vector<std::filesystem::path> written;
        for(const auto& image:images) {
            const auto destination=folder/(std::to_wstring(image.layer)+SkinImageExtension(image.type));
            written.push_back(destination);
            std::ofstream output(destination,std::ios::binary|std::ios::trunc);
            output.write(image.bytes.data(),static_cast<std::streamsize>(image.bytes.size()));
            output.close();
            if(!output) {
                for(const auto& source:written) std::filesystem::remove(source,error);
                std::filesystem::remove(folder,error);
                return false;
            }
            item.elements[image.layer].content=destination.wstring();
        }
    }
    skin=std::move(item);
    return true;
}
