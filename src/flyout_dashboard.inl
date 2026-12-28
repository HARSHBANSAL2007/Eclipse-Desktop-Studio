namespace {
constexpr taskbar::Surface FlyoutHosts[]{taskbar::Surface::FlyoutsModern,taskbar::Surface::FlyoutsLegacy,taskbar::Surface::Search};
constexpr const wchar_t* PanelNames[]{L"Quick Settings",L"Notification Centre",L"Windows Search"};

FlyoutSettings& PanelSettings(Settings& settings,size_t tab) {
    return tab==0?settings.quickSettings:tab==1?settings.notificationCentre:settings.windowsSearch;
}
bool AnyPanelEnabled(const Settings& settings) {
    return settings.quickSettings.enabled || settings.notificationCentre.enabled || settings.windowsSearch.enabled;
}

taskbar::Paint FlyoutPaint(const FlyoutSettings& settings,Color accent,bool active) {
    if(!active) return {};
    taskbar::Paint paint{static_cast<taskbar::Material>(settings.material),
        settings.accent?accent:static_cast<unsigned>(settings.color),static_cast<unsigned>(settings.opacity),
        static_cast<unsigned>(settings.radius)};
    paint.border=static_cast<unsigned>(settings.border);
    paint.borderColor=static_cast<unsigned>(settings.borderColor);
    paint.horizontal=paint.vertical=static_cast<unsigned>(settings.padding);
    paint.customGradient=true;
    paint.gradientColor=static_cast<unsigned>(settings.gradientColor);
    paint.direction=static_cast<unsigned>(settings.direction);
    paint.accent=accent;
    return paint;
}
}

bool Dashboard::CreateCentreButtons() {
    return AddButton(CentrePage,L"Windows Panels",ButtonStyle::Navigation,L"\uE9E9") &&
        AddButton(CentreQuick,L"Quick Settings",ButtonStyle::Choice) && AddButton(CentreNotification,L"Notification Centre",ButtonStyle::Choice) &&
        AddButton(CentreSearch,L"Windows Search",ButtonStyle::Choice) &&
        AddButton(CentreEnable,L"Apply Quick Settings style",ButtonStyle::Primary) && AddButton(CentreDefaults,L"Reset this panel",ButtonStyle::Quiet) &&
        AddButton(CentreMaterial,L"Material",ButtonStyle::Choice) && AddButton(CentreOpacity,L"Opacity",ButtonStyle::Choice) &&
        AddButton(CentreTint,L"Choose tint",ButtonStyle::Choice) && AddButton(CentreAccent,L"Use Eclipse accent",ButtonStyle::Choice) &&
        AddButton(CentreGeometry,L"Geometry",ButtonStyle::Choice) && AddButton(CentrePresets,L"Presets",ButtonStyle::Choice) &&
        AddButton(CentreRestoreAll,L"Restore all Windows panels",ButtonStyle::Quiet);
}

void Dashboard::LayoutCentre(float x,float right) {
    const auto& o=PanelSettings(settings_,flyoutTab_);
    const bool active=o.enabled!=0;
    const float tabWidth=(right-x-44)/3,controlRight=x+(right-x)*0.48f;
    const float control=(controlRight-x-36)/2;
    constexpr int buttons[]{CentreQuick,CentreNotification,CentreSearch};
    for(size_t i=0;i<std::size(buttons);++i)
        Place(buttons[i],Box(x+14+static_cast<float>(i)*(tabWidth+8),107,tabWidth,35),nullptr,flyoutTab_==i);
    if(!AtmosphereSuspended() && !theme_.highContrast) {
        const auto apply=L"Apply "+std::wstring(PanelNames[flyoutTab_])+L" style";
        Place(CentreEnable,Box(x+14,218,controlRight-x-24,36),active?L"Restore Windows appearance":apply.c_str());
    }
    Place(CentreMaterial,Box(x+14,270,controlRight-x-24,34),(L"Material · "+std::wstring(ShellMaterials[o.material])).c_str());
    if(o.material!=1) {
        Place(CentreOpacity,Box(x+14,313,control,34),(L"Opacity · "+std::to_wstring(o.opacity)+L"%").c_str());
        Place(CentreTint,Box(x+22+control,313,control,34));
        Place(CentreAccent,Box(x+14,356,controlRight-x-24,34),nullptr,o.accent!=0);
    }
    Place(CentreGeometry,Box(x+14,399,control,34));
    Place(CentrePresets,Box(x+22+control,399,control,34));
    Place(CentreDefaults,Box(x+14,461,control,33));
    if(AnyPanelEnabled(settings_)) Place(CentreRestoreAll,Box(x+14,501,controlRight-x-24,32));
}

void Dashboard::DrawCentre(float x,float right) {
    Panel(Box(x,155,right-x,392));
    const auto& o=PanelSettings(settings_,flyoutTab_);
    const bool active=o.enabled!=0;
    constexpr const wchar_t* instructions[]{L"Open the native Wi-Fi, volume and battery panel with Win+A.",
        L"Open the native notifications and calendar with Win+N.",L"Open Windows Search with Win+S. This style applies to its outer frame."};
    surface_.Text(instructions[flyoutTab_],Box(x+14,170,right-x-28,26),Font::Body,theme_.muted);
    const float left=x+(right-x)*0.48f+14;
    const float w=right-left-14;
    const auto rect=Box(left,222,w,310);
    const auto paint=FlyoutPaint(o,theme_.accent,true);
    const float radius=o.radius?static_cast<float>(o.radius)*0.72f:22.f;
    surface_.Fill(rect,theme_.rail,radius);
    surface_.Gradient(rect,radius,theme_.accent,0.085f);
    if(o.material==4) {
        constexpr float angle[]{0,90,45,135};
        surface_.ColorGradient(rect,radius,paint.rgb,paint.gradientColor,static_cast<float>(o.opacity)/100,true,angle[o.direction]);
    } else if(o.material!=1) surface_.Fill(rect,paint.rgb,radius,static_cast<float>(o.opacity)/100);
    if(o.border) {
        for(int i=0;i<o.border;++i) {
            const float inset=static_cast<float>(i)*0.75f+0.5f;
            surface_.Outline(Box(left+inset,222+inset,w-2*inset,310-2*inset),static_cast<Color>(o.borderColor),std::max(0.f,radius-inset));
        }
    } else surface_.Outline(rect,theme_.border,radius);
    const auto ink=theme_.highContrast?theme_.text:0xf6f1eeu;
    const float inset=14.f+static_cast<float>(o.padding)*0.45f;
    const float body=left+inset,inner=w-2*inset;
    surface_.Fill(Box(body,240,4,26),theme_.accent,2);
    surface_.Text(flyoutTab_?PanelNames[flyoutTab_]:L"Control Centre",Box(body+13,232,inner-13,42),Font::Section,ink);
    if(flyoutTab_==0) {
        const auto tile=[&](std::wstring_view label,float tx,float ty,float tw,float h,bool selected=false) {
            surface_.Fill(Box(tx,ty,tw,h),selected?theme_.accent:ink,10,selected?0.26f:0.085f);
            surface_.Text(label,Box(tx+3,ty,tw-6,h),Font::Small,ink,1,DWRITE_TEXT_ALIGNMENT_CENTER);
        };
        constexpr const wchar_t* tabs[]{L"System",L"Audio",L"Performance",L"Eclipse"};
        const float tabWidth=(inner-15)/4;
        for(int i=0;i<4;++i) tile(tabs[i],body+i*(tabWidth+5),274,tabWidth,29,i==0);
        surface_.Fill(Box(body,314,inner,43),ink,10,0.085f);
        surface_.Text(L"Battery and charging",Box(body+9,314,inner-91,43),Font::Small,ink);
        tile(L"Power",body+inner-74,320,65,30);
        const auto level=[&](std::wstring_view name,std::wstring_view action,float y,float part) {
            surface_.Text(name,Box(body,y,inner-78,18),Font::Small,ink,0.8f);
            constexpr float gap=8.f;
            const float track=inner-74-gap;
            surface_.Fill(Box(body,y+24,track,4),ink,2,0.2f);
            surface_.Fill(Box(body,y+24,track*part,4),theme_.accent,2);
            surface_.Circle({body+track*part,y+26},4,theme_.accent);
            tile(action,body+inner-74,y+9,74,28);
        };
        level(L"Output",L"Mute",365,0.38f);
        const float tileWidth=(inner-6)/2;
        tile(L"Wi-Fi",body,410,tileWidth,29,true);
        tile(L"Bluetooth",body+tileWidth+6,410,tileWidth,29,true);
        level(L"Built-in display brightness",L"Display",447,0.7f);
        tile(L"Network settings",body,491,tileWidth,26);
        tile(L"Power mode",body+tileWidth+6,491,tileWidth,26);
    } else if(flyoutTab_==1) {
        surface_.Fill(Box(body,280,inner,47),ink,10,0.09f);
        surface_.Text(L"Notifications",Box(body+11,280,inner-22,47),Font::Body,ink);
        surface_.Fill(Box(body,338,inner,174),ink,12,0.09f);
        SYSTEMTIME today{};GetLocalTime(&today);
        wchar_t month[64]{};
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT,0,&today,L"MMMM yyyy",month,ARRAYSIZE(month),nullptr);
        surface_.Text(month,Box(body+11,343,inner-22,29),Font::Body,ink);
        const float cell=(inner-18)/7;
        constexpr const wchar_t* days[]{L"S",L"M",L"T",L"W",L"T",L"F",L"S"};
        for(int i=0;i<7;++i) surface_.Text(days[i],Box(body+9+i*cell,375,cell,20),Font::Small,ink,0.72f,DWRITE_TEXT_ALIGNMENT_CENTER);
        constexpr int monthLengths[]{31,28,31,30,31,30,31,31,30,31,30,31};
        const bool leap=today.wYear%4==0 && (today.wYear%100!=0 || today.wYear%400==0);
        const int count=monthLengths[today.wMonth-1]+(today.wMonth==2 && leap?1:0);
        const int offset=(today.wDayOfWeek+35-today.wDay+1)%7;
        for(int i=1;i<=count;++i) {
            const int slot=i-1+offset;
            const float cx=body+9+(slot%7)*cell,cy=393.f+(slot/7)*19.f;
            if(i==today.wDay) surface_.Fill(Box(cx,cy,cell,18),theme_.accent,8,0.42f);
            surface_.Text(std::to_wstring(i),Box(cx,cy,cell,18),Font::Small,ink,1,DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    } else {
        surface_.Fill(Box(body,280,inner,34),theme_.rail,12,.65f);
        surface_.Text(L"Search apps, files and settings",Box(body+11,280,inner-22,34),Font::Small,ink);
        surface_.Text(L"Windows renders the search results",Box(body+11,338,inner-22,33),Font::Small,ink,.75f);
    }
    surface_.Text(L"Appearance preview",Box(left,193,w,22),Font::Small,theme_.muted);
    const auto support=flyouts_[0].FlyoutSupport()|flyouts_[1].FlyoutSupport()|flyouts_[2].FlyoutSupport();
    constexpr LONG masks[]{taskbar::QuickRegion,taskbar::NotificationRegion|taskbar::CalendarRegion,taskbar::SearchFrame};
    const bool detected=(support&masks[flyoutTab_])!=0;
    const auto hostStatus=flyouts_[flyoutTab_].Status();
    const std::wstring_view status=AtmosphereSuspended()?L"Paused with desktop modules":theme_.highContrast?L"Unavailable in high contrast":
        !active?L"Windows appearance active":detected?L"Eclipse appearance active in Windows":
        hostStatus.empty()?L"Open the panel to verify compatibility.":hostStatus;
    surface_.Text(status,Box(x+14,436,left-x-21,23),Font::Small,theme_.muted);
}

void Dashboard::StopFlyouts() {
    for(size_t i=0;i<flyouts_.size();++i) flyouts_[i].Configure(window_,{},FlyoutHosts[i]);
}

void Dashboard::ApplyCentre() {
    if(!AnyPanelEnabled(settings_) || AtmosphereSuspended() || theme_.highContrast) {
        for(auto& effect:flyouts_) if(effect.Requested()) effect.SetEnabled(false);
        return;
    }
    TaskbarEffectOptions options;
    options.requested=true;
    options.normal=FlyoutPaint(settings_.quickSettings,theme_.accent,settings_.quickSettings.enabled!=0);
    options.companion=FlyoutPaint(settings_.notificationCentre,theme_.accent,settings_.notificationCentre.enabled!=0);
    options.panelModules=(settings_.island.enabled?1:0)|(settings_.lyrics.enabled?2:0)|(settings_.clock?4:0)|
        (settings_.atmosphere.enabled?8:0);
    for(size_t i=0;i<flyouts_.size();++i) {
        auto& effect=flyouts_[i];
        const bool search=i==2;
        if(search?!settings_.windowsSearch.enabled:!settings_.quickSettings.enabled && !settings_.notificationCentre.enabled) {
            if(effect.Requested()) effect.Configure(window_,{},FlyoutHosts[i]);
            continue;
        }
        auto panel=options;
        if(search) panel.normal=FlyoutPaint(settings_.windowsSearch,theme_.accent,true);
        if(!effect.Requested()) effect.Configure(window_,panel,FlyoutHosts[i]);
        else effect.SetOptions(panel);
        effect.SetEnabled(true);
    }
}

void Dashboard::HandlePanelAction() {
    const auto action=flyouts_[0].TakePanelAction();
    if(AtmosphereSuspended() || !settings_.quickSettings.enabled) return;
    switch(action) {
    case taskbar::PanelAction::Island: IslandCommand(IslandToggle);break;
    case taskbar::PanelAction::Lyrics: LyricsCommand(LyricsToggle);break;
    case taskbar::PanelAction::Clock: Command(ToggleClock);break;
    case taskbar::PanelAction::Atmosphere: AtmosphereCommand(AtmosphereToggle);break;
    case taskbar::PanelAction::Settings: ChangePage(Page::ControlCentre);Open();break;
    default: return;
    }
    ApplyCentre();
}

void Dashboard::CentreCommand(int id) {
    if(id==CentreQuick || id==CentreNotification || id==CentreSearch) {flyoutTab_=id==CentreQuick?0:id==CentreNotification?1:2;Layout();return;}
    auto& o=PanelSettings(settings_,flyoutTab_);
    const auto slider=[&](int& value,int maximum,const wchar_t* title) {
        const auto previous=value;
        ShellSlider editor{value,maximum,title,[&](int changed){value=changed;ApplyCentre();InvalidateRect(window_,nullptr,FALSE);}};
        if(DialogBoxParamW(instance_,MAKEINTRESOURCEW(107),window_,ShellSliderDialog,reinterpret_cast<LPARAM>(&editor))!=IDOK) value=previous;
    };
    if(id==CentreEnable) {
        if(AtmosphereSuspended() || theme_.highContrast) return;
        o.enabled=!o.enabled;
        if(!AnyPanelEnabled(settings_)) StopFlyouts();
    } else if(id==CentreRestoreAll) {
        settings_.quickSettings.enabled=settings_.notificationCentre.enabled=settings_.windowsSearch.enabled=0;StopFlyouts();
    } else if(id==CentreDefaults) {
        o={};
        if(!AnyPanelEnabled(settings_)) StopFlyouts();
    } else if(id==CentreTint) {
        if(!PickShellColor(window_,o.color)) return;
        o.accent=0;
    } else if(id==CentreOpacity) slider(o.opacity,100,L"Windows panel background opacity");
    else if(id==CentreAccent) o.accent=!o.accent;
    else if(id==CentreMaterial || id==CentreGeometry || id==CentrePresets) {
        const auto menu=CreatePopupMenu();
        if(!menu) return;
        if(id==CentreMaterial) {
            for(UINT i=1;i<=4;++i) AppendMenuW(menu,MF_STRING|(o.material==static_cast<int>(i)?MF_CHECKED:0),i,ShellMaterials[i]);
        } else if(id==CentreGeometry) {
            AppendMenuW(menu,MF_STRING,1,L"Corner radius");AppendMenuW(menu,MF_STRING,2,L"Border thickness");
            AppendMenuW(menu,MF_STRING,3,L"Border color");
            if(flyoutTab_!=2) AppendMenuW(menu,MF_STRING,4,L"Panel padding");
            if(o.material==4) {
                AppendMenuW(menu,MF_STRING,5,L"Gradient end color");
                if(const auto directions=CreatePopupMenu()) {
                    for(UINT i=0;i<std::size(GradientDirections);++i)
                        AppendMenuW(directions,MF_STRING|(o.direction==static_cast<int>(i)?MF_CHECKED:0),10+i,GradientDirections[i]);
                    if(!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(directions),L"Gradient direction")) DestroyMenu(directions);
                }
            }
        } else {
            constexpr const wchar_t* names[]{L"Windows default",L"Clear",L"Frosted acrylic",L"Eclipse accent",L"Dusk gradient"};
            for(UINT i=0;i<std::size(names);++i) AppendMenuW(menu,MF_STRING,i+1,names[i]);
        }
        const auto choice=ShellPopup(window_,menu);
        if(!choice) return;
        if(id==CentreMaterial) o.material=static_cast<int>(choice);
        else if(id==CentreGeometry) {
            if(choice==1) slider(o.radius,36,L"Corner radius · 0 uses Windows");
            else if(choice==2) slider(o.border,6,L"Border thickness · 0 uses Windows");
            else if(choice==3) {if(!PickShellColor(window_,o.borderColor)) return;}
            else if(choice==4) slider(o.padding,12,L"Panel padding · 0 uses Windows");
            else if(choice==5) {if(!PickShellColor(window_,o.gradientColor)) return;}
            else if(choice>=10 && choice<=13) o.direction=static_cast<int>(choice)-10;
        } else {
            if(choice==1) {o.enabled=0;if(!AnyPanelEnabled(settings_)) StopFlyouts();}
            else {
                const auto enabled=o.enabled;
                o={};o.enabled=enabled;o.material=choice==2?1:choice==3?3:choice==4?2:4;
                o.accent=choice==4;o.opacity=choice==4?90:choice==5?92:65;
            }
        }
    } else return;
    ApplyCentre();Persist();Layout();
}
