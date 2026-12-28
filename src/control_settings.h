#pragma once

#include <array>

struct ControlSettings {
    int enabled=0, monitor=0, corner=3, compact=0, pinned=0, floating=0;
    int material=0, opacity=94, radius=24, border=1, tint=0x181920, accent=-1, theme=0, motion=1;
    int hotkey=1, modifiers=3, key='J', meters=0, graphs=1, actions=15, actionOrder=228, tileSize=0;
    int layoutOne=-1,layoutTwo=-1;
};

inline std::array<int,4> ControlActionOrder(int stored) {
    std::array<int,4> result{};
    int seen=0;
    for(auto& entry:result) {
        entry=stored&3;
        if(seen&(1<<entry)) return {0,1,2,3};
        seen|=1<<entry;
        stored>>=2;
    }
    return result;
}

inline int EncodeControlOrder(const std::array<int,4>& order) {
    return order[0]|(order[1]<<2)|(order[2]<<4)|(order[3]<<6);
}

struct ControlOption { const char* key; int ControlSettings::*field; int min,max; };

inline constexpr ControlOption ControlOptions[]{
    {"centreEnabled",&ControlSettings::enabled,0,1}, {"centreMonitor",&ControlSettings::monitor,-1,9999},
    {"centreCorner",&ControlSettings::corner,0,3}, {"centreCompact",&ControlSettings::compact,0,1},
    {"centrePinned",&ControlSettings::pinned,0,1}, {"centreFloating",&ControlSettings::floating,0,1},
    {"centreMaterial",&ControlSettings::material,0,3}, {"centreOpacity",&ControlSettings::opacity,60,100},
    {"centreRadius",&ControlSettings::radius,0,36}, {"centreBorder",&ControlSettings::border,0,1},
    {"centreTint",&ControlSettings::tint,0,0xffffff}, {"centreAccent",&ControlSettings::accent,-1,0xffffff},
    {"centreTheme",&ControlSettings::theme,0,2}, {"centreMotion",&ControlSettings::motion,0,1},
    {"centreHotkey",&ControlSettings::hotkey,0,1}, {"centreModifiers",&ControlSettings::modifiers,1,3},
    {"centreKey",&ControlSettings::key,'A','Z'}, {"centreMeters",&ControlSettings::meters,0,1},
    {"centreGraphs",&ControlSettings::graphs,0,1}, {"centreActions",&ControlSettings::actions,0,15},
    {"centreActionOrder",&ControlSettings::actionOrder,0,255}, {"centreTileSize",&ControlSettings::tileSize,0,1},
    {"centreLayoutOne",&ControlSettings::layoutOne,-1,16383}, {"centreLayoutTwo",&ControlSettings::layoutTwo,-1,16383},
};
