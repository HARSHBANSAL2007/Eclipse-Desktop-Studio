#include "widgets.h"
#include "island.h"
#include "control_system.h"
#include "atmosphere_art.h"
#include "widget_weather.h"

#include <shellapi.h>
#include <shellscalingapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace {
constexpr wchar_t WidgetClass[]=L"Eclipse.DesktopWidget";
constexpr double Pi=std::numbers::pi;

}

std::wstring WidgetDisplayKey(HMONITOR monitor) {
    MONITORINFOEXW info{};
    info.cbSize=sizeof(info);
    if(!GetMonitorInfoW(monitor,&info)) return {};
    DISPLAY_DEVICEW device{};
    device.cb=sizeof(device);
    if(EnumDisplayDevicesW(info.szDevice,0,&device,EDD_GET_DEVICE_INTERFACE_NAME) && device.DeviceID[0]) return device.DeviceID;
    return info.szDevice;
}

bool MatchRainmeterPlacement(const std::filesystem::path& file,WidgetItem& skin) {
    std::error_code error;
    const auto path=std::filesystem::canonical(file,error);
    if(error) return false;
    const auto original=FindWindowW(L"RainmeterMeterWindow",path.c_str());
    RECT bounds{};
    if(!original || !GetWindowRect(original,&bounds)) return false;
    MONITORINFO screen{sizeof(screen)};
    const auto monitor=MonitorFromWindow(original,MONITOR_DEFAULTTONULL);
    if(!monitor || !GetMonitorInfoW(monitor,&screen)) return false;
    UINT dpi=96,vertical=96;
    if(FAILED(GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&dpi,&vertical))) dpi=96;
    skin.monitor=WidgetDisplayKey(monitor);
    skin.x=std::max(0,MulDiv(bounds.left-screen.rcWork.left,96,static_cast<int>(dpi)));
    skin.y=std::max(0,MulDiv(bounds.top-screen.rcWork.top,96,static_cast<int>(dpi)));
    return true;
}

namespace {

HWND DesktopIconsHost() {
    HWND host=nullptr;
    EnumWindows([](HWND window,LPARAM out)->BOOL {
        if(IsWindowVisible(window) && FindWindowExW(window,nullptr,L"SHELLDLL_DefView",nullptr)) {
            *reinterpret_cast<HWND*>(out)=window;return FALSE;
        }
        return TRUE;
    },reinterpret_cast<LPARAM>(&host));
    return host?host:GetShellWindow();
}

bool OwnsPlayback(WidgetPart part) {
    return part==WidgetPart::Media || part==WidgetPart::Spectrum;
}

bool Hardware(WidgetPart part) {
    return part>=WidgetPart::Cpu && part<=WidgetPart::Uptime;
}

std::wstring Value(double value,std::wstring_view suffix,int places=0) {
    if(!std::isfinite(value) || value<0) return L"Unavailable";
    wchar_t text[64]{};
    swprintf_s(text,L"%.*f",places,value);
    return std::wstring(text)+std::wstring(suffix);
}

std::wstring Elapsed(std::uint64_t seconds) {
    wchar_t text[48]{};
    swprintf_s(text,L"%02llu:%02llu:%02llu",seconds/3600,(seconds/60)%60,seconds%60);
    return text;
}

int Seconds(std::wstring_view input) {
    int seconds=0;
    for(wchar_t digit:input) {
        if(digit<L'0'||digit>L'9'||seconds>=86400) return 300;
        seconds=seconds*10+(digit-L'0');
    }
    return std::clamp(seconds,1,86400);
}

SYSTEMTIME LocalTime(std::wstring_view zone) {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    if(zone.empty() || zone==L"Local") return now;
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    if(zone==L"UTC") return utc;
    DYNAMIC_TIME_ZONE_INFORMATION tz{};
    for(DWORD i=0;i<1024 && EnumDynamicTimeZoneInformation(i,&tz)==ERROR_SUCCESS;++i)
        if(zone==tz.TimeZoneKeyName && SystemTimeToTzSpecificLocalTimeEx(&tz,&utc,&now)) return now;
    return now;
}

struct TimerState {
    ULONGLONG running=0,elapsed=0;
    ULONGLONG Milliseconds() const {return elapsed+(running?GetTickCount64()-running:0);}
    void Toggle() {
        const auto now=GetTickCount64();
        if(running){elapsed+=now-running;running=0;}
        else running=now;
    }
};

D2D1::Matrix3x2F WidgetRotation(const WidgetItem& model) {
    const auto radians=model.angle*Pi/180;
    const auto cosine=std::abs(static_cast<float>(std::cos(radians))),sine=std::abs(static_cast<float>(std::sin(radians)));
    const auto fit=std::min(model.w/(cosine*model.w+sine*model.h),model.h/(sine*model.w+cosine*model.h));
    const Point center{model.w/2.f,model.h/2.f};
    return D2D1::Matrix3x2F::Scale(fit,fit,center)*D2D1::Matrix3x2F::Rotation(static_cast<float>(model.angle),center);
}

struct Reading {std::wstring main,sub;float fraction=-1;};

Reading ReadMetric(WidgetPart kind,const ControlStats& stats,std::wstring_view content) {
    switch(kind) {
    case WidgetPart::Cpu:return {Value(stats.cpu,L"%"),Value(stats.frequency,L" MHz"),stats.cpu>=0?static_cast<float>(stats.cpu/100):-1.f};
    case WidgetPart::Gpu:
        if(!stats.gpus.empty()){const auto& gpu=stats.gpus.front();return {Value(gpu.use,L"%"),Value(gpu.dedicated<0?-1:gpu.dedicated/1048576,L" MiB VRAM"),gpu.use>=0?static_cast<float>(gpu.use/100):-1.f};}
        return {L"Unavailable",L""};
    case WidgetPart::Memory:return {Value(stats.ram,L"%"),Value(stats.ramAvailable,L" GiB available",1),stats.ram>=0?static_cast<float>(stats.ram/100):-1.f};
    case WidgetPart::Disk:{
        wchar_t volume[MAX_PATH]{};
        auto path=std::wstring(content);
        if(!WidgetLocalPath(path)) {GetWindowsDirectoryW(volume,ARRAYSIZE(volume));path=volume;}
        ULARGE_INTEGER free{},total{};
        if(!GetDiskFreeSpaceExW(path.c_str(),&free,&total,nullptr) || !total.QuadPart) return {L"Unavailable",L""};
        const auto fraction=1.0-static_cast<double>(free.QuadPart)/static_cast<double>(total.QuadPart);
        return {Value(fraction*100,L"%"),Value(stats.diskRead<0?-1:stats.diskRead/1048576,L" MiB/s read",1)+L" · "+Value(stats.diskWrite<0?-1:stats.diskWrite/1048576,L" write",1),static_cast<float>(fraction)};
    }
    case WidgetPart::Network:return {Value(stats.download<0?-1:stats.download/1024,L" KiB/s ↓",1),Value(stats.upload<0?-1:stats.upload/1024,L" KiB/s ↑",1)};
    case WidgetPart::Battery:{
        SYSTEM_POWER_STATUS power{};
        if(GetSystemPowerStatus(&power) && power.BatteryLifePercent<=100)
            return {std::to_wstring(power.BatteryLifePercent)+L"%",power.ACLineStatus==1?L"Plugged in":L"On battery",power.BatteryLifePercent/100.f};
        return {L"No battery",L""};
    }
    case WidgetPart::Uptime:return {Elapsed(GetTickCount64()/1000),L"Since Windows started"};
    default:return {};
    }
}

void DrawWidget(Surface& s,Rect area,const WidgetItem& model,const ControlMonitor* monitor,const MediaSnapshot& media,
                const MediaSnapshot& music,
                std::wstring_view lyrics,const std::array<float,16>& levels,const std::array<float,64>& wave,bool sound,const std::vector<TimerState>* timers,
                const std::function<void(const WidgetElement&,Rect)>& image,const WidgetWeather* weather,std::wstring_view location) {
    const float zoom=std::min((area.right-area.left)/model.w,(area.bottom-area.top)/model.h);
    if(zoom<=0) return;
    const float left=(area.left+area.right-model.w*zoom)/2,top=(area.top+area.bottom-model.h*zoom)/2;
    const auto box=[&](float x,float y,float width,float height){return Box(left+x*zoom,top+y*zoom,width*zoom,height*zoom);};
    const auto body=box(0,0,static_cast<float>(model.w),static_cast<float>(model.h));
    const float opacity=model.opacity/100.f, radius=model.radius*zoom;
    const auto accent=model.accent;
    if(model.plate==WidgetPlate::Solid) s.Fill(body,model.background,radius,opacity);
    else if(model.plate==WidgetPlate::Gradient || model.plate==WidgetPlate::Glass) {
        s.ColorGradient(body,radius,model.background,model.end,opacity,true,35);
        if(model.plate==WidgetPlate::Glass) s.Gradient(body,radius,accent,.10f);
    }
    if(model.plate!=WidgetPlate::Transparent) {
        s.Outline(body,accent,radius,.37f);
        s.Text(model.title,box(12,4,static_cast<float>(model.w-24),23),Font::Small,accent,.93f);
    }
    static const ControlStats emptyStats;
    s.Clip(body);
    for(size_t i=0;i<model.elements.size();++i) {
        const auto& e=model.elements[i];
        if(e.hidden) continue;
        const auto rect=box(static_cast<float>(e.x),static_cast<float>(e.y),static_cast<float>(e.w),static_cast<float>(e.h));
        const auto h=rect.bottom-rect.top,w=rect.right-rect.left;
        const float alpha=e.opacity/100.f;
        const auto text=[&](std::wstring_view label,Rect bounds,float size) {
            if(label.empty()) return;
            if(!e.fontFile.empty() || e.textCase || e.letterSpacing || e.digitSpacing || e.digitColor<=0xffffff) {
                std::wstring formatted(label);
                if(e.textCase==1) CharUpperBuffW(formatted.data(),static_cast<DWORD>(formatted.size()));
                else if(e.textCase==2) CharLowerBuffW(formatted.data(),static_cast<DWORD>(formatted.size()));
                s.SkinLine(formatted,bounds,e.font,e.fontFile,std::max(8.f,size),e.weight,e.alignment,e.color,e.digitColor,
                           alpha,e.letterSpacing*zoom,e.digitSpacing*zoom);
                return;
            }
            s.StyledLine(label,bounds,e.font.c_str(),std::max(8.f,size),static_cast<DWRITE_FONT_WEIGHT>(e.weight),
                         static_cast<DWRITE_TEXT_ALIGNMENT>(e.alignment==1?2:e.alignment==2?1:0),e.color,accent,
                         alpha,e.glow/100.f,{},0,.12f);
        };
        const auto kind=e.kind;
        if(kind==WidgetPart::Image) {
            if(!e.content.empty() && WidgetImagePath(e.content)) s.LocalImage(e.content,rect,alpha);
            else if(!image) s.Text(L"Image",rect,Font::Small,accent,alpha,DWRITE_TEXT_ALIGNMENT_CENTER);
        } else if(kind==WidgetPart::Shape) s.Fill(rect,e.color,8*zoom,alpha);
        else if(kind==WidgetPart::Clock || kind==WidgetPart::Date) {
            const auto now=LocalTime(e.content);
            wchar_t buf[128]{};
            const auto format=e.format.empty()?nullptr:e.format.c_str();
            if(kind==WidgetPart::Clock) GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT,format?0:TIME_NOSECONDS,&now,format,buf,ARRAYSIZE(buf));
            else GetDateFormatEx(LOCALE_NAME_USER_DEFAULT,format?0:DATE_LONGDATE,&now,format,buf,ARRAYSIZE(buf),nullptr);
            text(buf,rect,static_cast<float>(e.size)*zoom);
        } else if(kind==WidgetPart::Analog) {
            const auto now=LocalTime(e.content);
            const Point center{(rect.left+rect.right)/2,(rect.top+rect.bottom)/2};
            const float radius2=std::min(w,h)/2-8*zoom;
            if(radius2<=4) continue;
            s.Ring(center,radius2,accent,.65f,zoom);
            const auto point=[&](double turns,float length){const auto a=(turns-.25)*2*Pi;return Point{center.x+static_cast<float>(std::cos(a))*length,center.y+static_cast<float>(std::sin(a))*length};};
            for(int j=0;j<12;++j) s.Line(point(j/12.0,radius2*.82f),point(j/12.0,radius2*.94f),e.color,.65f);
            s.Line(center,point((now.wHour%12+now.wMinute/60.0)/12,radius2*.52f),e.color,alpha);
            s.Line(center,point(now.wMinute/60.0,radius2*.78f),e.color,alpha);
            s.Line(center,point(now.wSecond/60.0,radius2*.89f),accent,alpha);
            s.Circle(center,3*zoom,accent);
        } else if(kind==WidgetPart::Calendar) {
            const auto now=LocalTime(e.content);
            wchar_t month[64]{};
            GetDateFormatEx(LOCALE_NAME_USER_DEFAULT,0,&now,L"MMMM yyyy",month,ARRAYSIZE(month),nullptr);
            text(month,Box(rect.left,rect.top,w,23*zoom),16*zoom);
            constexpr int days[]{31,28,31,30,31,30,31,31,30,31,30,31};
            constexpr const wchar_t* week[]{L"Su",L"Mo",L"Tu",L"We",L"Th",L"Fr",L"Sa"};
            const bool leap=now.wYear%4==0 && (now.wYear%100!=0||now.wYear%400==0);
            const int offset=(now.wDayOfWeek+36-now.wDay)%7;
            const float step=w/7,row=(h-24*zoom)/7;
            if(row<3) continue;
            for(int j=0;j<7;++j) s.Text(week[j],Box(rect.left+j*step,rect.top+24*zoom,step,row),Font::Small,accent,.8f,DWRITE_TEXT_ALIGNMENT_CENTER);
            for(int day=1;day<=days[now.wMonth-1]+(now.wMonth==2 && leap);++day) {
                const int index=day-1+offset;
                const auto cell=Box(rect.left+(index%7)*step,rect.top+24*zoom+(1+index/7)*row,step,row);
                if(day==now.wDay) s.Fill(cell,accent,7*zoom,.3f);
                s.Text(std::to_wstring(day),cell,Font::Small,e.color,alpha,DWRITE_TEXT_ALIGNMENT_CENTER);
            }
        } else if(Hardware(kind)) {
            auto reading=ReadMetric(kind,monitor?monitor->Read():emptyStats,e.content);
            if(e.format==L"free" && reading.fraction>=0) {
                reading.fraction=1-reading.fraction;
                reading.main=Value(reading.fraction*100,L"%");
            }
            if(e.readout==WidgetReadout::Value){text(reading.main==L"Unavailable"?L"\u2014":reading.main,rect,e.size*zoom);continue;}
            if(e.readout==WidgetReadout::Bar) {
                s.Fill(rect,e.color,2*zoom,alpha*.2f);
                if(reading.fraction>0) s.Fill(Box(rect.left,rect.top,w*std::clamp(reading.fraction,0.f,1.f),h),e.color,2*zoom,alpha);
                continue;
            }
            text(reading.main,Box(rect.left,rect.top,w,h*.52f),e.size*zoom);
            s.Text(reading.sub,Box(rect.left,rect.top+h*.52f,w,h*.23f),Font::Small,e.color,.66f*alpha);
            if(reading.fraction>=0 && e.chart==WidgetChart::Bar) {
                s.Fill(Box(rect.left,rect.bottom-6*zoom,w,4*zoom),accent,2*zoom,.20f);
                s.Fill(Box(rect.left,rect.bottom-6*zoom,w*reading.fraction,4*zoom),accent,2*zoom,alpha);
            } else if(reading.fraction>=0 && e.chart==WidgetChart::Gauge) {
                const float rr=std::min(w*.12f,h*.21f);
                const Point center{rect.right-rr-3*zoom,rect.top+rr+4*zoom};
                s.Ring(center,rr,accent,.24f,2*zoom);
                for(int j=1;j<=static_cast<int>(std::clamp(reading.fraction,0.f,1.f)*40);++j) {
                    const auto pt=[&](int k){const double a=(k/40.0-.25)*2*Pi;return Point{center.x+rr*static_cast<float>(std::cos(a)),center.y+rr*static_cast<float>(std::sin(a))};};
                    s.Line(pt(j-1),pt(j),accent,alpha);
                }
            } else if(e.chart==WidgetChart::History && monitor && kind==WidgetPart::Cpu) {
                const auto& trace=monitor->History();
                for(size_t j=1;j<trace.size();++j) {
                    const auto a=trace[(monitor->HistoryIndex()+j-1)%trace.size()],b=trace[(monitor->HistoryIndex()+j)%trace.size()];
                    if(a<0 || b<0) continue;
                    s.Line({rect.left+w*static_cast<float>(j-1)/59,rect.bottom-h*.26f*a/100},
                           {rect.left+w*static_cast<float>(j)/59,rect.bottom-h*.26f*b/100},accent,alpha);
                }
            }
        } else if(kind==WidgetPart::Media) {
            if(e.format==L"rainmeter-player") {
                const float unit=h/78.f;
                const float barLeft=rect.left+54*unit,barRight=rect.right-54*unit;
                const float center=(rect.left+rect.right)/2,barY=rect.top+17*unit;
                const auto elapsed=music.available?std::max<std::int64_t>(0,music.Position()-music.start):0;
                const auto duration=music.available?std::max<std::int64_t>(0,music.end-music.start):0;
                const float played=duration?std::clamp(static_cast<float>(elapsed)/static_cast<float>(duration),0.f,1.f):0;
                const auto time=[](std::int64_t ticks){
                    wchar_t label[32]{};
                    const auto seconds=ticks/10000000;
                    swprintf_s(label,L"%02lld:%02lld",seconds/60,seconds%60);
                    return std::wstring(label);
                };
                const auto progress=e.digitColor<=0xffffff?e.digitColor:0x2878dc;
                s.SkinLine(time(elapsed),Box(rect.left,rect.top+9*unit,49*unit,18*unit),e.font,L"",13*unit,e.weight,2,progress,0x1000000,alpha,unit,0);
                s.SkinLine(time(duration),Box(barRight+6*unit,rect.top+9*unit,48*unit,18*unit),e.font,L"",13*unit,e.weight,0,progress,0x1000000,alpha,unit,0);
                s.Fill(Box(barLeft,barY,barRight-barLeft,unit),model.background,0,.45f*alpha);
                const auto cursor=barLeft+(barRight-barLeft)*played;
                if(played>0) s.Fill(Box(barLeft,barY-2*unit,cursor-barLeft,5*unit),model.background,2*unit,alpha);
                s.Circle({cursor,barY},10*unit,accent,.2f*alpha);
                s.Circle({cursor,barY},4*unit,model.end,.6f*alpha);
                if(music.available) {
                    auto track=music.artist.empty()?music.title:music.artist+e.content+music.title;
                    if(e.textCase==1) CharUpperBuffW(track.data(),static_cast<DWORD>(track.size()));
                    s.SkinLine(track,Box(barLeft,rect.top+30*unit,barRight-barLeft,27*unit),e.font,L"",e.size*zoom,e.weight,1,e.color,0x1000000,alpha,0,0,true);
                }
                const auto glyph=[&](float x,bool forward,int count,float opacity){
                    const auto sign=forward?1.f:-1.f;
                    for(int i=0;i<count;++i) {
                        const auto point=x+(static_cast<float>(i)-(count-1.f)/2)*8*unit*sign;
                        s.Triangle({point-4*unit*sign,rect.top+57*unit},{point-4*unit*sign,rect.top+73*unit},
                                   {point+6*unit*sign,rect.top+65*unit},accent,alpha*opacity);
                    }
                };
                const auto spacing=29*unit;
                glyph(center-spacing,false,2,music.canPrevious?1.f:.64f);
                glyph(center+spacing,true,2,music.canNext?1.f:.64f);
                if(music.playing){
                    s.Fill(Box(center-6*unit,rect.top+57*unit,4*unit,16*unit),accent,unit,alpha);
                    s.Fill(Box(center+2*unit,rect.top+57*unit,4*unit,16*unit),accent,unit,alpha);
                } else glyph(center,true,1,1);
                continue;
            }
            const float artwork=std::min(w*.24f,h*.65f);
            if(image && media.artwork) image(e,Box(rect.left,rect.top,artwork,artwork));
            const float titleLeft=rect.left+(media.artwork?artwork+8*zoom:0);
            text(media.available?media.title:L"No media playing",Box(titleLeft,rect.top,rect.right-titleLeft,h*.29f),std::min(e.size*zoom,20.f*zoom));
            const float switchWidth=media.sessions>1?w*.27f:0;
            if(rect.right-titleLeft>switchWidth)
                s.Text(media.artist,Box(titleLeft,rect.top+h*.30f,rect.right-titleLeft-switchWidth,h*.22f),Font::Small,e.color,.75f);
            if(media.available) {
                if(switchWidth>0)
                    s.Text(L"Switch player",Box(rect.right-switchWidth,rect.top+h*.30f,switchWidth,h*.22f),Font::Small,accent,alpha,DWRITE_TEXT_ALIGNMENT_TRAILING);
                const float buttons=rect.top+h*.55f,buttonHeight=h*.26f;
                const auto action=[&](std::wstring_view label,float left,float width,bool available) {
                    s.Text(label,Box(rect.left+w*left,buttons,w*width,buttonHeight),Font::Body,accent,
                           alpha*(available?1.f:.35f),DWRITE_TEXT_ALIGNMENT_CENTER);
                };
                action(L"‹",0,.36f,media.canPrevious);
                action(media.playing?L"Pause":L"Play",.36f,.38f,media.canToggle || (media.playing?media.canPause:media.canPlay));
                action(L"›",.74f,.26f,media.canNext);
                const float progress=media.end>media.start?static_cast<float>(media.Position()-media.start)/static_cast<float>(media.end-media.start):0;
                s.Fill(Box(rect.left,rect.bottom-8*zoom,w,5*zoom),accent,3*zoom,.3f);
                s.Fill(Box(rect.left,rect.bottom-8*zoom,w*std::clamp(progress,0.f,1.f),5*zoom),accent,3*zoom,alpha);
            }
        } else if(kind==WidgetPart::Spectrum) {
            if(!sound) {s.Text(w<140?L"Idle":L"Audio output idle",rect,Font::Small,e.color,.65f,DWRITE_TEXT_ALIGNMENT_CENTER);continue;}
            if(e.chart==WidgetChart::History) {
                const float center=(rect.top+rect.bottom)/2, step=w/static_cast<float>(wave.size()-1);
                for(size_t j=1;j<wave.size();++j)
                    s.Line({rect.left+step*(j-1),center-h*.47f*std::clamp(wave[j-1],-1.f,1.f)},
                           {rect.left+step*j,center-h*.47f*std::clamp(wave[j],-1.f,1.f)},accent,alpha);
                continue;
            }
            for(size_t band=0;band<levels.size();++band) {
                const auto value=std::clamp(levels[band],0.f,1.f);
                const float step=w/static_cast<float>(levels.size());
                if(e.chart==WidgetChart::Gauge) {
                    const auto a=band*2*Pi/levels.size();
                    const auto radius3=std::min(w,h)*.25f;
                    const Point center{(rect.left+rect.right)/2,(rect.top+rect.bottom)/2};
                    const auto point=[&](float r){return Point{center.x+static_cast<float>(std::cos(a))*r,center.y+static_cast<float>(std::sin(a))*r};};
                    s.Line(point(radius3),point(radius3*(1.12f+.7f*value)),accent,alpha);
                } else {
                    const float amount=std::max(2.f,h*value);
                    s.Fill(Box(rect.left+step*band,rect.bottom-amount,std::max(1.f,step-3*zoom),amount),accent,3*zoom,alpha);
                }
            }
        } else if(kind==WidgetPart::Countdown || kind==WidgetPart::Stopwatch) {
            const auto elapsed=timers && i<timers->size()?(*timers)[i].Milliseconds()/1000:0;
            const auto limit=static_cast<std::uint64_t>(Seconds(e.content));
            text(Elapsed(kind==WidgetPart::Stopwatch?elapsed:limit-std::min(limit,elapsed)),Box(rect.left,rect.top,w,h*.7f),e.size*zoom);
            const bool running=timers && i<timers->size() && (*timers)[i].running;
            s.Text(running?L"Pause     ·     Reset":L"Start     ·     Reset",Box(rect.left,rect.top+h*.68f,w,h*.32f),Font::Small,accent,alpha);
        } else if(kind==WidgetPart::Lyrics) text(lyrics,rect,e.size*zoom);
        else if(kind==WidgetPart::Weather) {
            const bool ready=weather && e.content==location && weather->ready.load();
            const auto headline=ready && !weather->temperature.empty()?std::wstring_view(weather->temperature):
                !WidgetWeather::ValidLocation(e.content)?L"Set coordinates":ready?L"Weather unavailable":
                e.content==location?L"Updating weather":L"Uses the first configured location";
            text(headline,Box(rect.left,rect.top,w,h*.58f),e.size*zoom);
            if(ready) s.Text(weather->description,Box(rect.left,rect.top+h*.60f,w,h*.24f),Font::Small,e.color,alpha);
        }
        else if(kind==WidgetPart::Shortcut) text(e.content.empty()?L"Set a target in the editor":L"Open  ↗",rect,e.size*zoom);
        else if(kind==WidgetPart::System) text(L"Mute  ·  Sound  ·  Settings",rect,std::min(e.size,18)*zoom);
        else if(e.readout==WidgetReadout::Value || model.plate==WidgetPlate::Transparent) text(e.content,rect,e.size*zoom);
        else s.Paragraph(e.content,rect,e.size>=19?Font::Label:Font::Body,e.color,alpha);
    }
    s.Unclip();
}
}

struct WidgetEngine::State {
    struct Window {
        Window(State& state,size_t item):engine(state),index(item),surface(state.graphics) {}
        ~Window(){if(hwnd) DestroyWindow(hwnd);}
        State& engine;
        size_t index;
        LayeredSurface surface;
        HWND hwnd=nullptr;
        IslandDisplay display{};
        std::wstring displayId;
        UINT dpi=96;
        RECT bounds{};
        RECT dragBounds{};
        bool shown=false, drag=false,resize=false, holding=false;
        POINT anchor{};
        WidgetItem before;
        std::vector<TimerState> timers;
    };

    State(Graphics& graphics,MediaService& media,std::filesystem::path profile)
        :graphics(graphics),media(media),path(std::move(profile)/L"widgets.eclwidget") {}
    Graphics& graphics;
    MediaService& media;
    std::filesystem::path path;
    WidgetDocument document;
    std::vector<std::unique_ptr<Window>> windows;
    HINSTANCE instance=nullptr;
    HWND owner=nullptr;
    HWINEVENTHOOK foreground=nullptr,location=nullptr;
    static inline thread_local State* watched=nullptr;
    std::unique_ptr<ControlMonitor> monitor;
    std::unique_ptr<AtmosphereAudioMeter> meter;
    std::unique_ptr<IslandAudio> audio;
    MediaSnapshot snapshot,music;
    std::wstring lyric;
    std::array<float,16> levels{};
    std::array<float,64> wave{};
    std::wstring weatherLocation;
    std::shared_ptr<WidgetWeather> weather;
    ULONGLONG nextWeather=0;
    bool weatherPainted=false;
    ULONGLONG nextHardware=0,nextSecond=0,nextMinute=0,nextMedia=0,nextAudio=0,nextCoverage=0;
    bool edit=false,suspended=false,motion=true,queued=false,sound=false;
    Color themeAccent=0xbfb3ff;

    static void CALLBACK Observe(HWINEVENTHOOK,DWORD event,HWND window,LONG object,LONG child,DWORD,DWORD) {
        if(!watched || watched->queued || !window || (event==EVENT_OBJECT_LOCATIONCHANGE &&
            (object!=OBJID_WINDOW || child!=CHILDID_SELF || window!=GetForegroundWindow()))) return;
        watched->queued=PostMessageW(watched->owner,WidgetEnvironmentChanged,0,0)!=FALSE;
    }

    void Watch(bool enabled) {
        if(!enabled) {
            if(foreground) UnhookWinEvent(foreground);
            if(location) UnhookWinEvent(location);
            foreground=location=nullptr;
            if(watched==this) watched=nullptr;
            return;
        }
        watched=this;
        if(!foreground) foreground=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,Observe,0,0,WINEVENT_OUTOFCONTEXT);
        if(!location) location=SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_LOCATIONCHANGE,nullptr,Observe,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
    }

    static LRESULT CALLBACK Procedure(HWND hwnd,UINT message,WPARAM wp,LPARAM lp) {
        auto* w=reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(message==WM_NCCREATE) {
            w=static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(w));
            w->hwnd=hwnd;
        }
        if(!w) return DefWindowProcW(hwnd,message,wp,lp);
        return w->engine.Message(*w,message,wp,lp);
    }

    static bool Has(const WidgetItem& model,const std::function<bool(WidgetPart)>& test) {
        return std::any_of(model.elements.begin(),model.elements.end(),[&](const auto& e){return !e.hidden && test(e.kind);});
    }
    bool Uses(const std::function<bool(WidgetPart)>& test) const {
        if(!document.enabled || suspended) return false;
        return std::any_of(document.items.begin(),document.items.end(),[&](const auto& item){return !item.hidden && Has(item,test);});
    }

    void Dispose() {
        KillTimer(owner,WidgetTimer);
        Watch(false);
        windows.clear();
        monitor.reset();
        meter.reset();
        audio.reset();
        weather.reset();weatherLocation.clear();nextWeather=0;
    }

    float Scale(const Window& w) const {return w.dpi/96.f;}
    void Position(Window& w,bool write=false) {
        const auto& model=document.items[w.index];
        const auto scale=Scale(w);
        const int wide=static_cast<int>(std::ceil(model.w*scale)),high=static_cast<int>(std::ceil(model.h*scale));
        const auto x=std::clamp(w.display.work.left+static_cast<LONG>(std::lround(model.x*scale)),w.display.work.left,std::max(w.display.work.left,w.display.work.right-wide));
        const auto y=std::clamp(w.display.work.top+static_cast<LONG>(std::lround(model.y*scale)),w.display.work.top,std::max(w.display.work.top,w.display.work.bottom-high));
        w.bounds={x,y,x+wide,y+high};
        if(write) {
            auto& changed=document.items[w.index];
            changed.x=static_cast<int>(std::lround((x-w.display.work.left)/scale));
            changed.y=static_cast<int>(std::lround((y-w.display.work.top)/scale));
        }
    }
    void ChooseDisplay(Window& w,const std::vector<IslandDisplay>& available,const std::wstring& wanted,HMONITOR alternate=nullptr) {
        if(available.empty()) return;
        const auto found=std::find_if(available.begin(),available.end(),[&](const auto& d){
            return alternate?d.monitor==alternate:!wanted.empty() && WidgetDisplayKey(d.monitor)==wanted;
        });
        auto primary=std::find_if(available.begin(),available.end(),[](const auto& d){return d.monitor==MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY);});
        if(primary==available.end()) primary=available.begin();
        w.display=found==available.end()?*primary:*found;
        w.displayId=WidgetDisplayKey(w.display.monitor);
        UINT x=96,y=96;
        w.dpi=SUCCEEDED(GetDpiForMonitor(w.display.monitor,MDT_EFFECTIVE_DPI,&x,&y))?x:96;
    }

    void Draw(Window& w) {
        if(!w.shown || !w.hwnd) return;
        const auto& model=document.items[w.index];
        auto* canvas=w.surface.Begin(static_cast<UINT>(w.bounds.right-w.bounds.left),static_cast<UINT>(w.bounds.bottom-w.bounds.top),w.dpi);
        if(!canvas) return;
        const auto area=Box(0,0,static_cast<float>(model.w),static_cast<float>(model.h));
        canvas->Transform(WidgetRotation(model));
        DrawWidget(*canvas,area,model,monitor.get(),snapshot,music,lyric,levels,wave,sound,&w.timers,[&](const auto& e,Rect rect){
            w.surface.LoadImage(snapshot.artwork);
            w.surface.Image(rect,5,e.opacity/100.f);
        },weather.get(),weatherLocation);
        canvas->Transform(D2D1::Matrix3x2F::Identity());
        if(edit) {
            canvas->Outline(Box(1,1,model.w-2.f,model.h-2.f),themeAccent,6,.9f);
            canvas->Fill(Box(model.w-12.f,model.h-12.f,10,10),themeAccent,2);
            if(w.drag && document.grid) {
                canvas->Line({model.w/2.f,0},{model.w/2.f,static_cast<float>(model.h)},themeAccent,.45f);
                canvas->Line({0,model.h/2.f},{static_cast<float>(model.w),model.h/2.f},themeAccent,.45f);
            }
        }
        w.surface.Present(w.hwnd,{w.bounds.left,w.bounds.top});
    }

    void Layer(Window& w,HWND desktop) {
        const auto& model=document.items[w.index];
        const bool pass=!edit && model.through;
        const auto style=GetWindowLongPtrW(w.hwnd,GWL_EXSTYLE);
        const auto next=pass?style|WS_EX_TRANSPARENT:style&~static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
        if(style!=next) SetWindowLongPtrW(w.hwnd,GWL_EXSTYLE,next);
        constexpr UINT flags=SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE;
        if(style&WS_EX_TOPMOST) SetWindowPos(w.hwnd,HWND_NOTOPMOST,0,0,0,0,flags);
        HWND order=HWND_BOTTOM;
        if(desktop) {
            const auto before=GetWindow(desktop,GW_HWNDPREV);
            if(before==w.hwnd) return;
            order=before && !(GetWindowLongPtrW(before,GWL_EXSTYLE)&WS_EX_TOPMOST)?before:HWND_NOTOPMOST;
        }
        SetWindowPos(w.hwnd,order,0,0,0,0,flags);
    }

    void RefreshVisibility(bool draw) {
        queued=false;
        nextCoverage=GetTickCount64()+1000;
        HWND front=GetForegroundWindow(),desktop=DesktopIconsHost();
        for(auto& w:windows) {
            const auto& model=document.items[w->index];
            const bool visible=!model.hidden && (edit || !model.fullscreen || !CoversDisplay(front,w->display));
            if(!visible && w->shown) {
                ShowWindow(w->hwnd,SW_HIDE);
                w->surface.Reset();
            }
            const bool became=visible && !w->shown;
            w->shown=visible;
            if(visible) {
                if(became || draw) Draw(*w);
                if(became) SetWindowPos(w->hwnd,nullptr,0,0,0,0,SWP_SHOWWINDOW|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE);
                Layer(*w,desktop);
            }
        }
        Schedule();
    }

    void CreateWidgetWindow(size_t index,const std::vector<IslandDisplay>& displays) {
        if(displays.empty() || document.items[index].hidden) return;
        auto w=std::make_unique<Window>(*this,index);
        ChooseDisplay(*w,displays,document.items[index].monitor);
        Position(*w);
        w->timers.resize(document.items[index].elements.size());
        if(CreateWindowExW(WS_EX_LAYERED|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,WidgetClass,document.items[index].title.c_str(),
                           WS_POPUP,w->bounds.left,w->bounds.top,w->bounds.right-w->bounds.left,w->bounds.bottom-w->bounds.top,
                           nullptr,nullptr,instance,w.get())) windows.push_back(std::move(w));
    }

    void Rebuild() {
        Dispose();
        if(!instance || suspended || !document.enabled || document.items.empty()) return;
        const auto displays=IslandDisplays();
        if(displays.empty()) return;
        snapshot=media.Snapshot();music=media.MusicSnapshot();
        for(size_t i=0;i<document.items.size();++i) CreateWidgetWindow(i,displays);
        Watch(!windows.empty());
        RefreshVisibility(true);
    }

    void Schedule() {
        KillTimer(owner,WidgetTimer);
        if(suspended || windows.empty()) return;
        const auto now=GetTickCount64();
        bool hardware=false,seconds=false,minute=false,playing=false,reactive=false;
        std::wstring coordinates;
        for(const auto& w:windows) if(w->shown) {
            const auto& item=document.items[w->index];
            hardware |= Has(item,Hardware);
            seconds |= std::any_of(item.elements.begin(),item.elements.end(),[](const auto& e){
                return !e.hidden && (e.kind==WidgetPart::Analog || (e.kind==WidgetPart::Clock && e.format.find(L's')!=e.format.npos));
            });
            seconds |= std::any_of(w->timers.begin(),w->timers.end(),[](const auto& t){return t.running!=0;});
            minute |= Has(item,[](auto type){return type==WidgetPart::Clock || type==WidgetPart::Date || type==WidgetPart::Calendar;});
            playing |= std::any_of(item.elements.begin(),item.elements.end(),[&](const auto& e){
                return !e.hidden && e.kind==WidgetPart::Media && (e.format==L"rainmeter-player"?music.playing:snapshot.playing);
            });
            reactive |= snapshot.playing && motion && Has(item,[](auto type){return type==WidgetPart::Spectrum;});
            if(coordinates.empty()) for(const auto& e:item.elements) {
                if(!e.hidden && e.kind==WidgetPart::Weather && WidgetWeather::ValidLocation(e.content)){coordinates=e.content;break;}
            }
        }
        if(hardware && !monitor) {monitor=std::make_unique<ControlMonitor>();monitor->Start();nextHardware=now+1100;}
        if(!hardware) monitor.reset();
        if(reactive && !meter) {meter=std::make_unique<AtmosphereAudioMeter>();nextAudio=now;}
        if(!reactive){meter.reset();sound=false;}
        if(coordinates!=weatherLocation){weather.reset();nextWeather=0;weatherLocation=std::move(coordinates);}
        if(!weatherLocation.empty() && nextWeather<=now && (!weather || weather->ready.load())) {
            weather=WidgetWeather::Fetch(weatherLocation);weatherPainted=false;
            nextWeather=now+(weather?900000:300000);
        }
        ULONGLONG wake=0;
        const auto plan=[&](bool active,ULONGLONG when){if(active && (!wake || when<wake)) wake=when;};
        // Virtual desktops can omit WinEvent notifications. Reconcile coverage on the same timer.
        const bool needsCoverage=!edit && std::any_of(windows.begin(),windows.end(),[&](const auto& w){return document.items[w->index].fullscreen;});
        plan(needsCoverage,nextCoverage);
        if(minute && !nextMinute) {
            SYSTEMTIME t{};GetLocalTime(&t);nextMinute=now+60000-t.wSecond*1000u-t.wMilliseconds;
        }
        if(seconds && !nextSecond) nextSecond=now+1000;
        if(playing && !nextMedia) nextMedia=now+1000;
        plan(hardware,nextHardware);plan(reactive,nextAudio);plan(minute,nextMinute);
        plan(seconds,nextSecond);plan(playing,nextMedia);
        plan(!weatherLocation.empty(),weather && !weather->ready.load()?now+500:nextWeather);
        if(wake) SetTimer(owner,WidgetTimer,static_cast<UINT>(wake>now?std::min<ULONGLONG>(wake-now,60000):1),nullptr);
    }

    bool Tick() {
        const auto now=GetTickCount64();
        if(nextCoverage<=now) {
            nextCoverage=now+1000;
            if(!edit) {
                const auto front=GetForegroundWindow();
                std::vector<std::pair<HMONITOR,bool>> coverage;
                for(const auto& w:windows) if(document.items[w->index].fullscreen) {
                    const auto known=std::find_if(coverage.begin(),coverage.end(),[&](const auto& pair){return pair.first==w->display.monitor;});
                    const bool covered=known==coverage.end()?CoversDisplay(front,w->display):known->second;
                    if(known==coverage.end()) coverage.emplace_back(w->display.monitor,covered);
                    if(w->shown==covered) {RefreshVisibility(false);break;}
                }
            }
        }
        const bool stats=monitor && nextHardware<=now;
        if(stats){monitor->Sample();nextHardware=now+static_cast<ULONGLONG>(document.sampleSeconds)*1000;}
        const bool sampled=meter && nextAudio<=now;
        if(sampled){sound=meter->Read(levels,wave);nextAudio=now+50;}
        const bool minute=nextMinute && nextMinute<=now,seconds=nextSecond && nextSecond<=now,progress=nextMedia && nextMedia<=now;
        const bool weatherChanged=weather && weather->ready.load() && !weatherPainted;
        if(weatherChanged) weatherPainted=true;
        if(minute) nextMinute=0;
        if(seconds) nextSecond=0;
        if(progress) nextMedia=0;
        for(auto& w:windows) if(w->shown) {
            auto& model=document.items[w->index];
            bool draw=false;
            for(size_t i=0;i<model.elements.size();++i) {
                const auto& e=model.elements[i];
                if(e.hidden) continue;
                draw |= (stats && Hardware(e.kind)) || (sampled && e.kind==WidgetPart::Spectrum) ||
                    (minute && (e.kind==WidgetPart::Clock || e.kind==WidgetPart::Date || e.kind==WidgetPart::Calendar)) ||
                    (progress && e.kind==WidgetPart::Media) || (seconds && (e.kind==WidgetPart::Analog || w->timers[i].running ||
                    (e.kind==WidgetPart::Clock && e.format.find(L's')!=e.format.npos)));
                if(e.kind==WidgetPart::Countdown && w->timers[i].running &&
                    w->timers[i].Milliseconds()/1000>=static_cast<std::uint64_t>(Seconds(e.content))) w->timers[i].Toggle();
            }
            if(draw || (weatherChanged && Has(model,[](auto part){return part==WidgetPart::Weather;}))) Draw(*w);
        }
        Schedule();
        return stats || sampled || minute || seconds || progress || weatherChanged;
    }

    void Activate(Window& w,POINT position) {
        const auto& model=document.items[w.index];
        auto m=WidgetRotation(model);
        if(!m.Invert()) return;
        const float dx=(position.x-w.bounds.left)/Scale(w),dy=(position.y-w.bounds.top)/Scale(w);
        const float x=dx*m._11+dy*m._21+m._31,y=dx*m._12+dy*m._22+m._32;
        for(size_t i=model.elements.size();i>0;--i) {
            const auto& e=model.elements[i-1];
            if(e.hidden || x<e.x || x>e.x+e.w || y<e.y || y>e.y+e.h) continue;
            const float tx=(x-e.x)/e.w,ty=(y-e.y)/e.h;
            if(e.kind==WidgetPart::Media) {
                if(e.format==L"rainmeter-player") {
                    if(!music.available) break;
                    const float unit=e.h/78.f;
                    const float localX=x-e.x,localY=y-e.y;
                    if(localY>=6*unit && localY<=27*unit && localX>=44*unit && localX<=e.w-44*unit && music.canSeek) {
                        const auto fraction=std::clamp((localX-54*unit)/(e.w-108*unit),0.f,1.f);
                        const auto seekTarget=music.start+static_cast<std::int64_t>((music.end-music.start)*static_cast<double>(fraction));
                        media.Request(MediaAction::Seek,music.revision,seekTarget,true);
                    } else if(localY>=53*unit && localY<=81*unit) {
                        const float button=localX-e.w/2.f;
                        if(button<-14*unit && button>-45*unit && music.canPrevious) media.Request(MediaAction::Previous,music.revision,0,true);
                        else if(button>14*unit && button<45*unit && music.canNext) media.Request(MediaAction::Next,music.revision,0,true);
                        else if(std::abs(button)<=14*unit && (music.canToggle || (music.playing?music.canPause:music.canPlay)))
                            media.Request(music.playing?MediaAction::Pause:MediaAction::Play,music.revision,0,true);
                    }
                    break;
                }
                if(!snapshot.available) break;
                if(ty>.83f && snapshot.canSeek) {
                    const auto time=snapshot.start+static_cast<std::int64_t>((snapshot.end-snapshot.start)*static_cast<double>(tx));
                    media.Request(MediaAction::Seek,snapshot.revision,time);
                } else if(ty>=.27f && ty<.54f && tx>.73f && snapshot.sessions>1) {
                    media.Request(MediaAction::SwitchSession,snapshot.revision);
                } else if(ty>=.54f && ty<=.83f) {
                    if(tx<.36f && snapshot.canPrevious) media.Request(MediaAction::Previous,snapshot.revision);
                    else if(tx>.74f && snapshot.canNext) media.Request(MediaAction::Next,snapshot.revision);
                    else if(tx>=.36f && tx<=.74f && (snapshot.canToggle || (snapshot.playing?snapshot.canPause:snapshot.canPlay)))
                        media.Request(snapshot.playing?MediaAction::Pause:MediaAction::Play,snapshot.revision);
                }
            } else if(e.kind==WidgetPart::Stopwatch || e.kind==WidgetPart::Countdown) {
                auto& timer=w.timers[i-1];
                if(tx>.61f) timer={};else timer.Toggle();
                Draw(w);Schedule();
            } else if(e.kind==WidgetPart::Shortcut && !e.content.empty()) {
                if(WidgetWebsite(e.content)) ShellExecuteW(owner,L"open",e.content.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
                else if(WidgetLocalPath(e.content)) {
                    const auto attributes=GetFileAttributesW(e.content.c_str());
                    auto extension=std::filesystem::path(e.content).extension().wstring();
                    CharLowerBuffW(extension.data(),static_cast<DWORD>(extension.size()));
                    if(attributes!=INVALID_FILE_ATTRIBUTES && ((attributes&FILE_ATTRIBUTE_DIRECTORY) ||
                       ((extension==L".exe" || extension==L".lnk") &&
                       MessageBoxW(owner,e.content.c_str(),L"Open this widget shortcut?",MB_OKCANCEL|MB_ICONQUESTION)==IDOK)))
                        ShellExecuteW(owner,L"open",e.content.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
                }
            } else if(e.kind==WidgetPart::System) {
                if(tx<.30f) {
                    if(!audio){audio=std::make_unique<IslandAudio>();audio->Start(owner);}
                    audio->ToggleOutputMute();
                } else ShellExecuteW(owner,L"open",tx<.63f?L"ms-settings:sound":L"ms-settings:",nullptr,nullptr,SW_SHOWNORMAL);
            }
            break;
        }
    }

    LRESULT Message(Window& w,UINT message,WPARAM wp,LPARAM lp) {
        if(message==WM_NCDESTROY) {
            const auto hwnd=w.hwnd;
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
            w.hwnd=nullptr;
            return DefWindowProcW(hwnd,message,wp,lp);
        }
        if(w.index>=document.items.size()) return DefWindowProcW(w.hwnd,message,wp,lp);
        auto& model=document.items[w.index];
        switch(message) {
        case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
        case WM_ERASEBKGND:return 1;
        case WM_LBUTTONDOWN:{
            if(!GetCursorPos(&w.anchor)) return 0;
            w.holding=true;
            if(edit) {
                w.before=model;
                w.dragBounds=w.bounds;
                w.resize=w.anchor.x>w.bounds.right-20 && w.anchor.y>w.bounds.bottom-20;
                w.drag=!w.resize;
            }
            SetCapture(w.hwnd);
            return 0;
        }
        case WM_MOUSEMOVE:
            if(edit && w.holding && (w.drag || w.resize)) {
                POINT point{};
                if(!GetCursorPos(&point)) return 0;
                if(w.resize) {
                    const auto snap=[&](int value){return document.grid?(value+4)/8*8:value;};
                    model.w=std::clamp(snap(w.before.w+static_cast<int>((point.x-w.anchor.x)/Scale(w))),80,720);
                    model.h=std::clamp(snap(w.before.h+static_cast<int>((point.y-w.anchor.y)/Scale(w))),56,640);
                    for(size_t i=0;i<model.elements.size();++i) {
                        auto& element=model.elements[i];
                        const auto& original=w.before.elements[i];
                        element.x=MulDiv(original.x,model.w,w.before.w);element.y=MulDiv(original.y,model.h,w.before.h);
                        element.w=std::max(12,MulDiv(original.w,model.w,w.before.w));element.h=std::max(12,MulDiv(original.h,model.h,w.before.h));
                    }
                } else {
                    const auto bounds=w.dragBounds;
                    const auto dx=point.x-w.anchor.x,dy=point.y-w.anchor.y;
                    const auto nextMonitor=MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST);
                    if(nextMonitor!=w.display.monitor) ChooseDisplay(w,IslandDisplays(),{},nextMonitor);
                    const auto snap=[&](int value){return document.grid?(value+4)/8*8:value;};
                    model.x=std::max(0,snap(static_cast<int>((bounds.left+dx-w.display.work.left)/Scale(w))));
                    model.y=std::max(0,snap(static_cast<int>((bounds.top+dy-w.display.work.top)/Scale(w))));
                    model.monitor=w.displayId;
                }
                Position(w,true);Draw(w);
            }
            return 0;
        case WM_LBUTTONUP:
            if(w.holding) {
                if(edit){Position(w,true);SaveWidgetFile(path,document);PostMessageW(owner,WidgetLayoutChanged,0,0);}
                else {POINT cursor{};if(GetCursorPos(&cursor)) Activate(w,cursor);}
                ReleaseCapture();
            }
            return 0;
        case WM_CAPTURECHANGED:
            w.holding=w.drag=w.resize=false;
            Draw(w);
            return 0;
        case WM_MOUSEWHEEL:
            if(edit){
                model.angle=(model.angle+(GET_WHEEL_DELTA_WPARAM(wp)>0?5:-5)+540)%360-180;
                Draw(w);SaveWidgetFile(path,document);PostMessageW(owner,WidgetLayoutChanged,0,0);
            }
            return 0;
        }
        return DefWindowProcW(w.hwnd,message,wp,lp);
    }
};

WidgetEngine::WidgetEngine(Graphics& graphics,MediaService& media,std::filesystem::path path)
    :state_(std::make_unique<State>(graphics,media,std::move(path))) {}
WidgetEngine::~WidgetEngine(){Stop();}
bool WidgetEngine::Initialize(HINSTANCE instance,HWND owner) {
    auto& s=*state_;
    s.instance=instance;s.owner=owner;
    WNDCLASSEXW cls{sizeof(cls)};
    cls.lpfnWndProc=State::Procedure;cls.hInstance=instance;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.lpszClassName=WidgetClass;
    std::error_code error;
    if(std::filesystem::exists(s.path,error) && !LoadWidgetFile(s.path,s.document)) s.document={};
    return RegisterClassExW(&cls)!=0;
}
WidgetDocument& WidgetEngine::Document(){return state_->document;}
const WidgetDocument& WidgetEngine::Document() const{return state_->document;}
bool WidgetEngine::Save() const{return SaveWidgetFile(state_->path,state_->document);}
std::filesystem::path WidgetEngine::SkinAssetDirectory() const{return state_->path.parent_path()/L"widget-skin-assets";}
void WidgetEngine::Apply(bool suspended,Color accent,bool motion) {
    auto& s=*state_;
    const bool changed=s.suspended!=suspended || (s.document.enabled && s.windows.empty());
    s.suspended=suspended;s.themeAccent=accent;s.motion=motion;
    if(!s.document.enabled){s.Dispose();return;}
    if(changed) s.Rebuild();
    else s.RefreshVisibility(true);
}
void WidgetEngine::Rebuild(){state_->Rebuild();}
void WidgetEngine::SetItemEnabled(size_t index,bool enabled) {
    auto& state=*state_;
    if(index>=state.document.items.size() || state.document.items[index].hidden==!enabled) return;
    state.document.items[index].hidden=!enabled;
    if(enabled && state.instance && !state.suspended && state.document.enabled) {
        state.snapshot=state.media.Snapshot();
        state.CreateWidgetWindow(index,IslandDisplays());
    } else if(!enabled) std::erase_if(state.windows,[&](const auto& entry){return entry->index==index;});
    state.Watch(!state.windows.empty());
    state.RefreshVisibility(false);
}
void WidgetEngine::Stop(){state_->Dispose();}
bool WidgetEngine::Tick(){return state_->Tick();}
void WidgetEngine::EnvironmentChanged(){state_->RefreshVisibility(false);}
void WidgetEngine::MediaChanged(){
    auto& s=*state_;
    if(!NeedsMedia()) return;
    s.snapshot=s.media.Snapshot();
    s.music=s.media.MusicSnapshot();
    for(auto& w:s.windows) if(w->shown && State::Has(s.document.items[w->index],OwnsPlayback)) s.Draw(*w);
    s.Schedule();
}
void WidgetEngine::LyricsChanged(std::wstring_view line){
    auto& s=*state_;
    if(s.lyric==line) return;
    s.lyric=line;
    for(auto& w:s.windows) if(w->shown && State::Has(s.document.items[w->index],[](auto kind){return kind==WidgetPart::Lyrics;})) s.Draw(*w);
}
void WidgetEngine::SetEdit(bool active){state_->edit=active;state_->RefreshVisibility(true);}
bool WidgetEngine::Editing() const{return state_->edit;}
bool WidgetEngine::NeedsMedia() const{return state_->Uses([](auto part){return OwnsPlayback(part)||part==WidgetPart::Lyrics;});}
bool WidgetEngine::NeedsLyrics() const{return state_->Uses([](auto part){return part==WidgetPart::Lyrics;});}
bool WidgetEngine::NeedsMusicMedia() const {
    const auto& s=*state_;
    return s.document.enabled && !s.suspended && std::any_of(s.document.items.begin(),s.document.items.end(),[](const auto& item){
        return !item.hidden && std::any_of(item.elements.begin(),item.elements.end(),[](const auto& e){
            return !e.hidden && e.kind==WidgetPart::Media && e.format==L"rainmeter-player";
        });
    });
}
void WidgetEngine::Preview(Surface& surface,Rect rect,const WidgetItem& item) const {
    const auto& s=*state_;
    DrawWidget(surface,rect,item,s.monitor.get(),s.snapshot,s.music,s.lyric,s.levels,s.wave,s.sound,nullptr,{},s.weather.get(),s.weatherLocation);
}
