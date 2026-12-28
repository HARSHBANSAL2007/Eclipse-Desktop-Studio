#include "widgets.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>

const DesktopSkin DesktopSkins[]{
    {L"Horizon",L"Frameless clock and date"},
    {L"Telemetry",L"CPU, memory and GPU meters"},
    {L"After Hours",L"Media and circular visualizer"},
    {L"Desk Note",L"A frameless note for reminders"},
    {L"Blank skin",L"Start with an empty canvas"}
};
const size_t DesktopSkinCount=std::size(DesktopSkins);

WidgetItem MakeDesktopSkin(size_t index) {
    WidgetItem item;
    item.title=DesktopSkins[std::min(index,DesktopSkinCount-1)].name;
    SetWidgetSkin(item,WidgetSkin::Minimal);
    const auto add=[&](WidgetPart kind,int x,int y,int w,int h,int size,Color color) -> WidgetElement& {
        auto& element=item.elements.emplace_back();
        element.kind=kind;element.x=x;element.y=y;element.w=w;element.h=h;element.size=size;element.color=color;
        return element;
    };
    if(index==0) {
        item.w=395;item.h=158;item.through=true;
        auto& clock=add(WidgetPart::Clock,0,0,395,106,98,0xffffff);
        clock.font=L"Segoe UI Variable Display";clock.weight=300;clock.format=L"HH:mm";
        auto& date=add(WidgetPart::Date,6,112,350,40,22,0xe7eefc);
        date.format=L"dddd, d MMMM";date.weight=400;
    } else if(index==1) {
        item.w=366;item.h=95;item.through=true;
        constexpr WidgetPart metrics[]{WidgetPart::Cpu,WidgetPart::Memory,WidgetPart::Gpu};
        constexpr const wchar_t* labels[]{L"CPU",L"MEMORY",L"GPU"};
        constexpr Color colors[]{0xa6edff,0xb9ffcf,0xe4c9ff};
        for(int i=0;i<3;++i) {
            const int x=i*124;
            add(WidgetPart::Text,x,0,118,22,13,colors[i]).content=labels[i];
            add(metrics[i],x,21,118,40,31,0xf6f9ff).readout=WidgetReadout::Value;
            add(metrics[i],x,64,108,12,12,colors[i]).readout=WidgetReadout::Bar;
        }
    } else if(index==2) {
        item.w=460;item.h=160;item.accent=0xf5b0b6;
        add(WidgetPart::Media,0,6,330,146,23,0xfff2f2);
        add(WidgetPart::Spectrum,340,28,115,105,14,0xfff2f2).chart=WidgetChart::Gauge;
    } else if(index==3) {
        item.w=320;item.h=116;
        add(WidgetPart::Text,0,4,320,25,15,0xfac5a2).content=L"DESK NOTE";
        auto& note=add(WidgetPart::Text,0,35,320,67,23,0xfff2e5);
        note.content=L"Write your note here";note.weight=400;
    }
    return item;
}

namespace {
using Options=std::map<std::wstring,std::wstring,std::less<>>;
struct Section { std::wstring name; Options values; };

std::wstring_view Trim(std::wstring_view text) {
    const auto first=text.find_first_not_of(L" \t\r\n");
    return first==text.npos?std::wstring_view{}:text.substr(first,text.find_last_not_of(L" \t\r\n")-first+1);
}

std::wstring Lower(std::wstring_view text) {
    std::wstring result(text);
    if(!result.empty()) CharLowerBuffW(result.data(),static_cast<DWORD>(result.size()));
    return result;
}

std::wstring_view Option(const Options& options,std::wstring_view key) {
    const auto value=options.find(key);
    return value==options.end()?std::wstring_view{}:value->second;
}

std::wstring ReadIni(const std::filesystem::path& path) {
    std::error_code error;
    const auto length=std::filesystem::file_size(path,error);
    if(error || !length || length>512*1024) return {};
    std::ifstream file(path,std::ios::binary);
    std::string bytes(static_cast<size_t>(length),0);
    if(!file.read(bytes.data(),static_cast<std::streamsize>(length))) return {};
    std::wstring text;
    if(bytes.starts_with("\xff\xfe") || bytes.starts_with("\xfe\xff")) {
        if(bytes.size()%2) return {};
        const bool little=static_cast<unsigned char>(bytes[0])==0xff;
        for(size_t i=2;i<bytes.size();i+=2) {
            const auto lo=static_cast<unsigned char>(bytes[i+(little?0:1)]);
            const auto hi=static_cast<unsigned char>(bytes[i+(little?1:0)]);
            text.push_back(static_cast<wchar_t>(lo|(hi<<8)));
        }
    } else {
        const bool bom=bytes.starts_with("\xef\xbb\xbf");
        const auto input=std::string_view(bytes).substr(bom?3:0);
        const auto size=static_cast<int>(input.size());
        UINT code=CP_UTF8;
        DWORD flags=MB_ERR_INVALID_CHARS;
        int count=MultiByteToWideChar(code,flags,input.data(),size,nullptr,0);
        if(!count && !bom) {code=CP_ACP;flags=0;count=MultiByteToWideChar(code,flags,input.data(),size,nullptr,0);}
        if(!count) return {};
        text.resize(static_cast<size_t>(count));
        if(!MultiByteToWideChar(code,flags,input.data(),size,text.data(),count)) return {};
    }
    return text.find(L'\0')==text.npos?std::move(text):std::wstring{};
}

std::optional<std::wstring> Expand(std::wstring_view value,const Options& variables) {
    std::wstring result(value);
    for(int depth=0;depth<8;++depth) {
        const auto begin=result.find(L'#',result.starts_with(L"#@#")?3:0);
        if(begin==result.npos) return result;
        const auto end=result.find(L'#',begin+1);
        if(end==result.npos) return result;
        const auto name=Lower(std::wstring_view(result).substr(begin+1,end-begin-1));
        const auto match=variables.find(name);
        if(match==variables.end() || result.size()+match->second.size()>4096) return {};
        result.replace(begin,end-begin+1,match->second);
    }
    return result.find(L'#')==result.npos?std::optional{std::move(result)}:std::nullopt;
}

std::filesystem::path Resources(const std::filesystem::path& folder) {
    std::error_code error;
    auto current=folder;
    for(int depth=0;depth<8 && !current.empty();++depth) {
        if(std::filesystem::is_directory(current/L"@Resources",error)) return current/L"@Resources";
        if(current==current.parent_path()) break;
        current=current.parent_path();
    }
    return {};
}

struct SkinIni {
    std::vector<Section> sections;
    std::filesystem::path resources,root;
    std::vector<std::filesystem::path> stack;
    size_t budget=1024*1024;
    bool ignored=false;

    size_t Find(std::wstring_view name) const {
        const auto entry=std::find_if(sections.begin(),sections.end(),[&](const auto& section){return section.name==name;});
        return static_cast<size_t>(entry-sections.begin());
    }

    std::filesystem::path Include(const std::filesystem::path& current,std::wstring_view source) const {
        const auto vars=Find(L"variables");
        const Options empty;
        const auto expanded=Expand(source,vars<sections.size()?sections[vars].values:empty);
        if(!expanded || expanded->empty()) return {};
        auto name=std::wstring_view(*expanded);
        auto base=current;
        if(name.starts_with(L"#@#")) {
            if(resources.empty()) return {};
            base=resources;name.remove_prefix(3);
            while(name.starts_with(L'\\') || name.starts_with(L'/')) name.remove_prefix(1);
        }
        if(name.size()>1 && name.front()==L'"' && name.back()==L'"') name=name.substr(1,name.size()-2);
        const std::filesystem::path relative(name);
        if(relative.has_root_path() || name.find_first_of(L"#:")!=name.npos || Lower(relative.extension().wstring())!=L".inc") return {};
        std::error_code error;
        const auto file=std::filesystem::canonical(base/relative,error);
        if(error) return {};
        const auto within=file.lexically_relative(root);
        return within.empty() || *within.begin()==L".."?std::filesystem::path{}:file;
    }

    bool Load(const std::filesystem::path& file,size_t active=0) {
        if(stack.size()>=8 || std::find(stack.begin(),stack.end(),file)!=stack.end()) return false;
        const auto text=ReadIni(file);
        if(text.empty() || text.size()>budget) return false;
        budget-=text.size();stack.push_back(file);
        std::wistringstream input(text);
        std::wstring line;
        while(std::getline(input,line)) {
            const auto value=Trim(line);
            if(value.empty() || value.front()==L';') continue;
            if(value.front()==L'[' && value.back()==L']') {
                auto name=Lower(Trim(value.substr(1,value.size()-2)));
                active=Find(name);
                if(active==sections.size()) {
                    if(sections.size()>=512){ignored=true;continue;}
                    sections.push_back({std::move(name),{}});
                }
                continue;
            }
            const auto split=value.find(L'=');
            if(split==value.npos || active>=sections.size()) continue;
            const auto key=Lower(Trim(value.substr(0,split)));
            const auto data=Trim(value.substr(split+1));
            if(key.starts_with(L"@include")) {
                const auto nested=Include(file.parent_path(),data);
                if(nested.empty() || !Load(nested,active)) ignored=true;
                continue;
            }
            if(key.ends_with(L"action")) ignored=true;
            auto& values=sections[active].values;
            if(values.size()>=4096){ignored=true;continue;}
            values[key]=data;
        }
        stack.pop_back();
        return true;
    }
};

// Skin sizes accept arithmetic over numeric constants. Variables are expanded separately.
class SkinNumber {
public:
    explicit SkinNumber(std::wstring_view text):text_(text) {}
    std::optional<double> Read() {
        if(text_.size()>140) return {};
        const auto value=Sum(0);
        Skip();
        if(!valid_ || at_!=text_.size() || !std::isfinite(value) || std::abs(value)>10000) return {};
        return value;
    }
private:
    void Skip(){while(at_<text_.size() && (text_[at_]==L' ' || text_[at_]==L'\t')) ++at_;}
    wchar_t Peek(){Skip();return at_<text_.size()?text_[at_]:0;}
    double Sum(unsigned depth) {
        auto value=Product(depth);
        for(auto op=Peek();op==L'+' || op==L'-';op=Peek()) {
            ++at_;const auto right=Product(depth);
            value=op==L'+'?value+right:value-right;
        }
        return value;
    }
    double Product(unsigned depth) {
        auto value=Term(depth);
        for(auto op=Peek();op==L'*' || op==L'/';op=Peek()) {
            ++at_;const auto right=Term(depth);
            if(op==L'/' && right==0){valid_=false;return 0;}
            value=op==L'*'?value*right:value/right;
        }
        return value;
    }
    double Term(unsigned depth) {
        if(depth>=16){valid_=false;return 0;}
        const auto token=Peek();
        if(token==L'+' || token==L'-') {++at_;return (token==L'-'?-1:1)*Term(depth+1);}
        if(token==L'(') {
            ++at_;const auto value=Sum(depth+1);
            if(Peek()==L')') ++at_;else valid_=false;
            return value;
        }
        const auto start=at_;
        while(at_<text_.size() && (text_[at_]==L'.' || (text_[at_]>=L'0' && text_[at_]<=L'9'))) ++at_;
        if(start==at_){valid_=false;return 0;}
        std::wistringstream input(std::wstring(text_.substr(start,at_-start)));
        input.imbue(std::locale::classic());
        double value=0;
        if(!(input>>value) || !input.eof()) valid_=false;
        return value;
    }
    std::wstring_view text_;
    size_t at_=0;
    bool valid_=true;
};

std::optional<int> Number(std::wstring_view value) {
    const auto number=SkinNumber(value).Read();
    return number?std::optional{static_cast<int>(std::lround(*number))}:std::nullopt;
}

int Position(std::wstring_view value,int previous,int size,bool& ignored) {
    if(value.empty()) return 0;
    int base=0;
    if(value.ends_with(L'r') || value.ends_with(L'R')) {
        base=previous+(value.back()==L'R'?size:0);
        value.remove_suffix(1);
        if(value.empty()) return base;
    }
    const auto position=Number(value);
    if(!position) ignored=true;
    return base+position.value_or(0);
}

void ReadColor(std::wstring_view value,Color& color,int& opacity) {
    if(value.empty()) return;
    if(value.find(L',')==value.npos) {
        if(value.starts_with(L"0x")) value.remove_prefix(2);
        if((value.size()!=6 && value.size()!=8) || value.find_first_not_of(L"0123456789abcdefABCDEF")!=value.npos) return;
        const auto rgb=wcstoul(std::wstring(value).c_str(),nullptr,16);
        color=rgb&0xffffff;
        if(value.size()==8){color=rgb>>8;opacity=static_cast<int>((rgb&255)*100/255);}
        return;
    }
    int parts[]{255,255,255,255};
    size_t count=0;
    while(!value.empty() && count<4) {
        const auto comma=value.find(L',');
        const auto component=Number(Trim(value.substr(0,comma)));
        if(!component || *component<0 || *component>255) return;
        parts[count++]=*component;
        if(comma==value.npos){value={};break;}
        value.remove_prefix(comma+1);
    }
    if(count<3 || (!value.empty() && value!=L"255")) return;
    color=static_cast<Color>(parts[0]<<16|parts[1]<<8|parts[2]);opacity=parts[3]*100/255;
}

std::wstring NativeTimeFormat(std::wstring_view format,bool& date) {
    std::wstring result;
    for(size_t i=0;i<format.size();++i) {
        const auto ch=format[i];
        if(ch!=L'%') {if(std::iswalnum(ch) || ch==L'\'') return {};result.push_back(ch);continue;}
        if(++i==format.size()) return {};
        switch(format[i]) {
        case L'H':result+=L"HH";break;
        case L'I':result+=L"hh";break;
        case L'M':result+=L"mm";break;
        case L'S':result+=L"ss";break;
        case L'p':result+=L"tt";break;
        case L'a':result+=L"ddd";date=true;break;
        case L'A':result+=L"dddd";date=true;break;
        case L'b':result+=L"MMM";date=true;break;
        case L'B':result+=L"MMMM";date=true;break;
        case L'd':result+=L"dd";date=true;break;
        case L'm':result+=L"MM";date=true;break;
        case L'y':result+=L"yy";date=true;break;
        case L'Y':result+=L"yyyy";date=true;break;
        default:return {};
        }
    }
    if(date && format.find_first_of(L"%")!=format.npos &&
       (format.find(L"%H")!=format.npos || format.find(L"%I")!=format.npos || format.find(L"%M")!=format.npos ||
        format.find(L"%S")!=format.npos || format.find(L"%p")!=format.npos)) return {};
    return result;
}

std::wstring SkinFont(const std::filesystem::path& resources,std::wstring_view family) {
    if(resources.empty() || family.empty() || family.find_first_of(L"\\/:*")!=family.npos) return {};
    const auto name=std::wstring(family);
    std::error_code error;
    const auto fonts=std::filesystem::canonical(resources/L"Fonts",error);
    if(error) return {};
    for(const auto* ext:{L".ttf",L".otf"}) {
        const auto file=std::filesystem::canonical(fonts/(name+ext),error);
        if(!error && file.parent_path()==fonts && std::filesystem::is_regular_file(file,error) &&
           std::filesystem::file_size(file,error)<=4*1024*1024 && !error) return file.wstring();
    }
    return {};
}

std::filesystem::path RainmeterImage(std::wstring_view value,const std::filesystem::path& ini) {
    if(value.empty()) return {};
    if(value.size()>=2 && value.front()==L'"' && value.back()==L'"') value=value.substr(1,value.size()-2);
    auto root=ini.parent_path();
    std::error_code error;
    if(value.starts_with(L"#@#")) {
        value.remove_prefix(3);
        for(int depth=0;depth<8;++depth) {
            if(std::filesystem::is_directory(root/L"@Resources",error)) {root/=L"@Resources";break;}
            if(root==root.parent_path() || root.empty() || depth==7) return {};
            root=root.parent_path();
        }
    }
    const std::filesystem::path relative(value);
    if(relative.has_root_name() || relative.has_root_directory() || value.find_first_of(L"#:")!=value.npos) return {};
    const auto base=std::filesystem::canonical(root,error);
    if(error) return {};
    const auto path=std::filesystem::canonical(base/relative,error);
    if(error || !WidgetImagePath(path.wstring()) || !std::filesystem::is_regular_file(path,error)) return {};
    const auto within=path.lexically_relative(base);
    if(within.empty() || *within.begin()==L".." || std::filesystem::file_size(path,error)>4*1024*1024 || error) return {};
    return path;
}
}

bool ImportRainmeterSkin(const std::filesystem::path& file,RainmeterImport& result) {
    if(!WidgetLocalPath(file.wstring()) || Lower(file.extension().wstring())!=L".ini") return false;
    RainmeterImport loaded;
    SkinIni ini;
    std::error_code error;
    const auto selected=std::filesystem::canonical(file,error);
    if(error) return false;
    ini.resources=Resources(selected.parent_path());
    ini.root=ini.resources.empty()?selected.parent_path():ini.resources.parent_path();
    if(!ini.Load(selected) || ini.sections.empty()) return false;
    const auto& sections=ini.sections;
    loaded.ignoredOptions=ini.ignored;
    const auto section=[&](std::wstring_view name) -> const Options* {
        const auto match=std::find_if(sections.begin(),sections.end(),[&](const auto& part){return part.name==name;});
        return match==sections.end()?nullptr:&match->values;
    };
    const Options empty;
    const auto* vars=section(L"variables");
    const auto& variables=vars?*vars:empty;
    const auto expanded=[&](const Options& values,std::wstring_view key) {
        const auto value=Expand(Option(values,key),variables);
        if(!value) loaded.ignoredOptions=true;
        return value.value_or(L"");
    };
    auto& skin=loaded.skin;
    skin.title=file.stem().wstring().substr(0,80);
    skin.skin=WidgetSkin::Custom;skin.plate=WidgetPlate::Transparent;skin.radius=0;skin.through=true;
    skin.w=80;skin.h=56;
    const auto* player=section(L"measureprogress");
    const auto* playerBar=section(L"meterbar");
    const auto* playerToggle=section(L"meterplaypause");
    const auto* playerInfo=section(L"meterinfo");
    if(player && playerBar && playerToggle && playerInfo && Lower(expanded(*player,L"playertype"))==L"progress" &&
       Lower(expanded(*playerBar,L"meter"))==L"shape" &&
       Lower(Option(*playerToggle,L"leftmouseupaction")).find(L"\"playpause\"")!=std::wstring::npos) {
        const auto source=Lower(expanded(*player,L"measure")),plugin=Lower(expanded(*player,L"plugin"));
        if(source==L"nowplaying" || (source==L"plugin" && plugin==L"webnowplaying")) {
            const auto scale=std::clamp(SkinNumber(Option(variables,L"scale")).Read().value_or(1),.3,3.0);
            skin.w=std::clamp(static_cast<int>(Number(Option(variables,L"playermaxwidth")).value_or(500)*scale),250,720);
            skin.h=std::clamp(static_cast<int>(78*scale),56,234);
            skin.through=false;skin.accent=0xef1a2d;skin.background=0x1c3765;skin.end=0xffd200;
            WidgetElement controls;
            controls.kind=WidgetPart::Media;controls.format=L"rainmeter-player";
            controls.x=0;controls.y=0;controls.w=skin.w;controls.h=skin.h;
            controls.size=std::clamp(static_cast<int>(19*scale),8,60);controls.color=0xf5f1fa;controls.digitColor=0x2878dc;
            controls.textCase=Lower(Option(variables,L"stringcase"))==L"upper"?1:0;
            controls.content=expanded(variables,L"artisttitleseparator");
            if(controls.content.size()>=2 && controls.content.front()==L'"' && controls.content.back()==L'"')
                controls.content=controls.content.substr(1,controls.content.size()-2);
            int opacity=100;
            ReadColor(expanded(variables,L"playermaincolor"),controls.color,opacity);
            ReadColor(expanded(variables,L"progresslinecolor"),controls.digitColor,opacity);
            ReadColor(expanded(variables,L"playeraccentcolor"),skin.accent,opacity);
            ReadColor(expanded(variables,L"progresslinebackgroundcolor"),skin.background,opacity);
            ReadColor(expanded(variables,L"progressdotcolor"),skin.end,opacity);
            skin.elements.push_back(std::move(controls));
            loaded.ignoredOptions=true;
            result=std::move(loaded);
            return true;
        }
    }
    WidgetElement previous;
    previous.w=previous.h=0;
    std::vector<size_t> centered;
    for(const auto& part:sections) {
        if(part.name==L"variables" || part.name==L"rainmeter" || part.name==L"metadata") continue;
        Options values;
        const auto styles=Lower(expanded(part.values,L"meterstyle"));
        std::wistringstream list(styles);
        std::wstring style;
        while(std::getline(list,style,L'|')) {
            if(const auto* inherited=section(Trim(style))) {
                for(const auto& entry:*inherited) values.insert_or_assign(entry.first,entry.second);
            } else loaded.ignoredOptions=true;
        }
        for(const auto& entry:part.values) values.insert_or_assign(entry.first,entry.second);
        const auto meter=Lower(expanded(values,L"meter"));
        if(meter.empty()) continue;
        const auto get=[&](std::wstring_view key){return expanded(values,key);};
        auto& skipped=loaded.skipped;
        if(skin.elements.size()>=16){++skipped;continue;}
        WidgetElement element;
        element.weight=400;
        const auto x=get(L"x");
        const bool centerAnchor=Lower(x).find(L"max([")==1 && x.find(L":W]")!=x.npos && x.ends_with(L"/ 2)");
        const auto px=centerAnchor?0:Position(x,previous.x,previous.w,loaded.ignoredOptions);
        const auto py=Position(get(L"y"),previous.y,previous.h,loaded.ignoredOptions);
        const auto fontSize=Number(get(L"fontsize")).value_or(12);
        element.size=std::clamp(static_cast<int>(std::lround(fontSize*4.0/3.0)),8,100);
        const auto font=get(L"fontface");
        if(!font.empty()) element.font=font.substr(0,60);
        element.fontFile=SkinFont(ini.resources,element.font);
        const auto textCase=Lower(get(L"stringcase"));
        element.textCase=textCase==L"upper"?1:textCase==L"lower"?2:0;
        if(Lower(get(L"stringstyle")).find(L"bold")!=std::wstring::npos) element.weight=700;
        if(const auto weight=Number(get(L"fontweight"))) element.weight=std::clamp(*weight,100,900);
        const auto alignment=Lower(get(L"stringalign"));
        element.alignment=alignment.starts_with(L"center")?1:alignment.starts_with(L"right")?2:0;
        element.hidden=get(L"hidden")==L"1";
        const auto* measure=section(Lower(get(L"measurename")));
        const auto source=measure?Lower(expanded(*measure,L"measure")):L"";
        const bool dynamic=get(L"measurename").size()>0;
        auto caption=get(L"text");
        if(caption.size()>=2 && caption.front()==L'"' && caption.back()==L'"') caption=caption.substr(1,caption.size()-2);
        if(meter==L"string" && !dynamic) {
            if(caption.empty()){++skipped;continue;}
            element.kind=WidgetPart::Text;element.content=caption.substr(0,2048);
        } else if(meter==L"string" && source==L"time") {
            bool date=false;
            const auto format=expanded(*measure,L"format");
            element.format=NativeTimeFormat(format,date);
            element.kind=date?WidgetPart::Date:WidgetPart::Clock;
            if((element.format.empty() && !format.empty()) || (!caption.empty() && caption!=L"%1")) loaded.ignoredOptions=true;
        } else if(meter==L"image" && !dynamic) {
            const auto asset=RainmeterImage(get(L"imagename"),file);
            if(asset.empty()){++skipped;continue;}
            element.kind=WidgetPart::Image;element.content=asset.wstring();
        } else if((meter==L"string" || meter==L"bar") && (source==L"cpu" || source==L"physicalmemory" || source==L"freediskspace")) {
            if(source==L"cpu" && Number(expanded(*measure,L"processor")).value_or(0)!=0){++skipped;continue;}
            element.kind=source==L"cpu"?WidgetPart::Cpu:source==L"physicalmemory"?WidgetPart::Memory:WidgetPart::Disk;
            element.readout=meter==L"bar"?WidgetReadout::Bar:WidgetReadout::Value;
            if(source==L"freediskspace") {
                auto drive=expanded(*measure,L"drive");
                if(drive.size()==2 && drive.back()==L':') drive+=L"\\";
                if(drive.size()==3) drive+=L".";
                if(WidgetLocalPath(drive)) element.content=std::move(drive);
                if(expanded(*measure,L"invertmeasure")!=L"1") element.format=L"free";
            } else if(source==L"physicalmemory" && expanded(*measure,L"invertmeasure")==L"1") element.format=L"free";
            if(!caption.empty() && caption!=L"%1" && caption!=L"%1%") loaded.ignoredOptions=true;
            if(meter==L"bar" && Lower(get(L"barorientation"))!=L"horizontal") {++skipped;continue;}
        } else {++skipped;continue;}
        ReadColor(get(meter==L"bar"?L"barcolor":L"fontcolor"),element.color,element.opacity);
        for(const auto* key:{L"inlinesetting",L"inlinesetting2"}) {
            const auto option=get(key);
            const auto split=option.find(L'|');
            if(split==option.npos) continue;
            const auto setting=Lower(Trim(std::wstring_view(option).substr(0,split)));
            auto remainder=Trim(std::wstring_view(option).substr(split+1));
            if(setting==L"color" && get(L"inlinepattern")==L"\\d") {
                int opacity=100;
                ReadColor(remainder,element.digitColor,opacity);
            } else if(setting==L"characterspacing") {
                int total=0;
                for(int i=0;i<2 && !remainder.empty();++i) {
                    const auto end=remainder.find(L'|');
                    total+=Number(Trim(remainder.substr(0,end))).value_or(0);
                    remainder=end==remainder.npos?std::wstring_view{}:Trim(remainder.substr(end+1));
                }
                auto& spacing=get(L"inlinepattern")==L"\\d"?element.digitSpacing:element.letterSpacing;
                spacing=std::clamp(total,-20,32);
            }
        }
        if(element.opacity==0) element.hidden=true;
        element.opacity=std::max(10,element.opacity);
        const int naturalWidth=centerAnchor?std::clamp(element.size*6+element.letterSpacing*8,120,720):meter==L"image"?128:meter==L"bar"?160:
            std::clamp(static_cast<int>(std::min<size_t>(caption.size(),100))*element.size/2+16,element.size*4,720);
        element.w=std::clamp(Number(get(L"w")).value_or(naturalWidth),12,720);
        element.h=std::clamp(Number(get(L"h")).value_or(meter==L"image"?128:meter==L"bar"?12:(element.size*9+4)/8+4),12,640);
        element.x=centerAnchor?0:px-(element.alignment==1?element.w/2:element.alignment==2?element.w:0);
        element.y=py-(alignment.ends_with(L"center") && alignment!=L"center"?element.h/2:alignment.ends_with(L"bottom")?element.h:0);
        previous=element;
        if(element.x>=720 || element.y>=640 || element.x+element.w<=0 || element.y+element.h<=0){++skipped;continue;}
        element.x=std::max(0,element.x);element.y=std::max(0,element.y);
        element.w=std::min(element.w,std::max(12,720-element.x));element.h=std::min(element.h,std::max(12,640-element.y));
        skin.w=std::max(skin.w,std::min(720,element.x+element.w));skin.h=std::max(skin.h,std::min(640,element.y+element.h));
        if(centerAnchor) centered.push_back(skin.elements.size());
        skin.elements.push_back(std::move(element));
    }
    if(skin.elements.empty()) return false;
    for(const auto index:centered) skin.elements[index].w=skin.w;
    if(const auto* rainmeter=section(L"rainmeter"); rainmeter && expanded(*rainmeter,L"backgroundmode")==L"2") {
        const auto solid=expanded(*rainmeter,L"solidcolor");
        if(!solid.empty() && skin.elements.size()<16) {
            WidgetElement background;
            background.kind=WidgetPart::Shape;background.w=skin.w;background.h=skin.h;
            background.x=background.y=0;
            ReadColor(solid,background.color,background.opacity);
            if(background.opacity>=10) skin.elements.insert(skin.elements.begin(),std::move(background));
        }
    }
    result=std::move(loaded);
    return true;
}
