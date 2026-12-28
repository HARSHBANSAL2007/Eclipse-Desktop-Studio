#pragma once

struct FlyoutSettings {
    int enabled=0;
    int material=3,color=0x2b283b,opacity=72,accent=0,radius=0,border=0,borderColor=0xffffff;
    int gradientColor=0x213c56,direction=0,padding=0;
};

struct FlyoutOption {
    const char* quickKey;
    const char* notificationKey;
    const char* searchKey;
    int FlyoutSettings::*member;
    int low,high;
};

inline constexpr FlyoutOption FlyoutOptions[]{
    {"flyoutQuickEnabled","flyoutNotificationEnabled","flyoutSearchEnabled",&FlyoutSettings::enabled,0,1},
    {"flyoutQuickMaterial","flyoutNotificationMaterial","flyoutSearchMaterial",&FlyoutSettings::material,1,4},
    {"flyoutQuickColor","flyoutNotificationColor","flyoutSearchColor",&FlyoutSettings::color,0,0xffffff},
    {"flyoutQuickOpacity","flyoutNotificationOpacity","flyoutSearchOpacity",&FlyoutSettings::opacity,0,100},
    {"flyoutQuickAccent","flyoutNotificationAccent","flyoutSearchAccent",&FlyoutSettings::accent,0,1},
    {"flyoutQuickRadius","flyoutNotificationRadius","flyoutSearchRadius",&FlyoutSettings::radius,0,36},
    {"flyoutQuickBorder","flyoutNotificationBorder","flyoutSearchBorder",&FlyoutSettings::border,0,6},
    {"flyoutQuickBorderColor","flyoutNotificationBorderColor","flyoutSearchBorderColor",&FlyoutSettings::borderColor,0,0xffffff},
    {"flyoutQuickEnd","flyoutNotificationEnd","flyoutSearchEnd",&FlyoutSettings::gradientColor,0,0xffffff},
    {"flyoutQuickDirection","flyoutNotificationDirection","flyoutSearchDirection",&FlyoutSettings::direction,0,3},
    {"flyoutQuickPadding","flyoutNotificationPadding","flyoutSearchPadding",&FlyoutSettings::padding,0,12},
};
