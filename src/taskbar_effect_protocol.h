#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include "taskbar_layout_options.h"

namespace taskbar {
constexpr wchar_t DllName[]=L"EclipseTaskbarTapV22.dll";
constexpr wchar_t HookName[]=L"Eclipse.Taskbar.Experimental.Attach.22";
inline constexpr GUID TapClass{0x82de32ab,0x72ec,0x46f0,{0xae,0x8a,0x68,0x66,0x71,0x06,0x0a,0xb1}};
constexpr LONG Protocol=0x45434C43;
constexpr size_t MaxProfiles=16;
enum class Material : unsigned { System, Clear, Solid, Acrylic, Gradient };
enum class Surface : unsigned { Taskbar, Start, FlyoutsModern, FlyoutsLegacy, Search };
constexpr bool FlyoutSurface(Surface surface) {return surface==Surface::FlyoutsModern || surface==Surface::FlyoutsLegacy;}
constexpr bool DeferredPanel(Surface surface) {return FlyoutSurface(surface) || surface==Surface::Search;}
constexpr bool PackagedPanel(Surface surface) {return surface==Surface::FlyoutsLegacy || surface==Surface::Search;}
constexpr LONG SearchFrame=4096;
enum FlyoutPart : LONG {
    QuickRegion=1, NotificationRegion=2, CalendarRegion=4, QuickMediaRegion=8,
    QuickBody=16, QuickTile=32, QuickTrack=64, QuickFooter=128,
    NotificationCard=256, NotificationHeader=512, CalendarHeader=1024, CalendarDay=2048
};
enum class PanelAction : LONG { None, Settings, Island, Lyrics, Clock, Atmosphere };
enum class State : unsigned { Desktop, Window, Maximized, Fullscreen, Start, Battery, Light, Dark, Count };
struct Paint {
    Material material = Material::System;
    unsigned rgb = 0;
    unsigned opacity = 100;
    unsigned radius = 0;
    unsigned horizontal = 0, vertical = 0, border = 0, borderColor = 0xffffff;
    unsigned gradientColor = 0, direction = 0;
    bool customGradient = false;
    unsigned accent = 0;
};
struct Channel {
    LONG protocol = Protocol;
    DWORD owner = 0;
    Surface surface = Surface::Taskbar;
    alignas(8) volatile LONG64 paint = 0;
    alignas(8) volatile LONG64 details = 0, colors = 0;
    volatile LONG revision = 0;
    volatile LONG attached = 0, applied = 0, finished = 0, stop = 0;
    volatile LONG result = 0, events = 0;
    struct Profile { alignas(8) volatile LONG64 monitor=0, paint=0; };
    Profile profiles[MaxProfiles]{};
    alignas(4) volatile LONG icons=0;
    volatile LONG iconSupport=0;
    alignas(8) volatile LONG64 companionPaint=0, companionDetails=0, companionColors=0;
    volatile LONG companionHidden=0, companionSupport=0;
    volatile LONG flyoutSupport=0;
    volatile LONG panelAction=0, panelModules=0;
    alignas(8) volatile LONG64 layout=0;
    Profile layouts[MaxProfiles]{};
    volatile LONG layoutSupport=0;
};
inline LONG64 MonitorKey(HMONITOR monitor) {
    MONITORINFOEXW info{};
    info.cbSize=sizeof(info);
    if(!monitor || !GetMonitorInfoW(monitor,&info)) return 0;
    std::uint64_t key=14695981039346656037ull;
    for(const auto c:info.szDevice) {
        if(!c) break;
        key^=c;key*=1099511628211ull;
    }
    return static_cast<LONG64>(key);
}
inline LONG64 Encode(Paint value) {
    return (static_cast<LONG64>(value.radius)<<40) | (static_cast<LONG64>(value.material)<<32) |
        (static_cast<LONG64>(value.opacity)<<24) | value.rgb;
}
inline Paint Decode(LONG64 value) {
    return {static_cast<Material>((value>>32)&0xff),static_cast<unsigned>(value&0xffffff),
        static_cast<unsigned>((value>>24)&0xff),static_cast<unsigned>((value>>40)&0xff)};
}
inline LONG64 EncodeDetails(const Paint& paint) {
    return static_cast<LONG64>(paint.horizontal) | (static_cast<LONG64>(paint.vertical)<<8) |
        (static_cast<LONG64>(paint.border)<<16) | (static_cast<LONG64>(paint.direction)<<24) |
        (static_cast<LONG64>(paint.customGradient)<<32) | (static_cast<LONG64>(paint.accent&0xffffff)<<40);
}
inline LONG64 EncodeColors(const Paint& paint) {
    return paint.borderColor | (static_cast<LONG64>(paint.gradientColor)<<24);
}
inline Paint ReadPaint(Channel& channel,LONG64 monitor=0) {
    for(unsigned i=0;i<4;++i) {
        const auto revision=InterlockedCompareExchange(&channel.revision,0,0);
        if(revision&1) continue;
        auto paint=Decode(InterlockedCompareExchange64(&channel.paint,0,0));
        if(monitor) {
            for(auto& profile:channel.profiles) {
                if(InterlockedCompareExchange64(&profile.monitor,0,0)!=monitor) continue;
                const auto custom=Decode(InterlockedCompareExchange64(&profile.paint,0,0));
                paint.material=custom.material;
                paint.rgb=custom.rgb;
                paint.opacity=custom.opacity;
                break;
            }
        }
        const auto details=InterlockedCompareExchange64(&channel.details,0,0);
        const auto colors=InterlockedCompareExchange64(&channel.colors,0,0);
        if(revision!=InterlockedCompareExchange(&channel.revision,0,0)) continue;
        paint.horizontal=static_cast<unsigned>(details&0xff);
        paint.vertical=static_cast<unsigned>((details>>8)&0xff);
        paint.border=static_cast<unsigned>((details>>16)&0xff);
        paint.direction=static_cast<unsigned>((details>>24)&0xff);
        paint.customGradient=((details>>32)&1)!=0;
        paint.accent=static_cast<unsigned>((details>>40)&0xffffff);
        paint.borderColor=static_cast<unsigned>(colors&0xffffff);
        paint.gradientColor=static_cast<unsigned>((colors>>24)&0xffffff);
        return paint;
    }
    return Decode(InterlockedCompareExchange64(&channel.paint,0,0));
}
inline std::wstring ChannelName(DWORD owner, ULONGLONG token) {
    return L"Local\\EclipseTaskbarAppearance-"+std::to_wstring(owner)+L"-"+std::to_wstring(token);
}
inline NativeTaskbarLayout ReadLayout(Channel& channel,LONG64 monitor) {
    for(unsigned i=0;i<4;++i) {
        const auto revision=InterlockedCompareExchange(&channel.revision,0,0);
        if(revision&1) continue;
        auto field=InterlockedCompareExchange64(&channel.layout,0,0);
        if(monitor) for(auto& entry:channel.layouts) {
            if(InterlockedCompareExchange64(&entry.monitor,0,0)!=monitor) continue;
            field=InterlockedCompareExchange64(&entry.paint,0,0);
            break;
        }
        if(revision==InterlockedCompareExchange(&channel.revision,0,0)) return DecodeNativeTaskbarLayout(field);
    }
    return {};
}
}
