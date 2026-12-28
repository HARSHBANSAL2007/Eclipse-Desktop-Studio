namespace {
constexpr const wchar_t* ShellTabs[]{L"Taskbar",L"Start Menu",L"Displays"};
constexpr const wchar_t* ShellMaterials[]{L"Windows default",L"Transparent",L"Color / tint",L"Acrylic",L"Gradient"};
constexpr const wchar_t* ShellStates[]{L"Desktop",L"Normal window",L"Maximized",L"Fullscreen",L"Start open",L"Light theme",L"Dark theme"};
constexpr const wchar_t* GradientDirections[]{L"Left to right",L"Top to bottom",L"Down-right",L"Down-left"};
constexpr bool NativeStartAppearanceVerified=true;
constexpr int ShellSettings::* StateFields[]{
    &ShellSettings::taskbarDesktop,&ShellSettings::taskbarWindow,&ShellSettings::taskbarMaximized,
    &ShellSettings::taskbarFullscreen,&ShellSettings::taskbarStart,&ShellSettings::taskbarLight,&ShellSettings::taskbarDark
};
constexpr taskbar::State ProfileStates[]{taskbar::State::Desktop,taskbar::State::Window,taskbar::State::Maximized,
    taskbar::State::Fullscreen,taskbar::State::Start,taskbar::State::Light,taskbar::State::Dark};
struct ShellSlider {
    int value,maximum;
    const wchar_t* title;
    std::function<void(int)> preview;
    int minimum=0;
};
bool PickShellColor(HWND owner,int& value) {
    static COLORREF swatches[16]{};
    CHOOSECOLORW choice{sizeof(choice)};
    choice.hwndOwner=owner;
    choice.lpCustColors=swatches;
    choice.rgbResult=RGB(value>>16,value>>8,value);
    choice.Flags=CC_RGBINIT|CC_FULLOPEN;
    if(!ChooseColorW(&choice)) return false;
    value=(GetRValue(choice.rgbResult)<<16)|(GetGValue(choice.rgbResult)<<8)|GetBValue(choice.rgbResult);
    return true;
}
UINT ShellPopup(HWND owner,HMENU menu) {
    if(!menu) return 0;
    POINT cursor{};
    GetCursorPos(&cursor);
    const auto selected=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,cursor.x,cursor.y,0,owner,nullptr);
    DestroyMenu(menu);
    return static_cast<UINT>(selected);
}
INT_PTR CALLBACK ShellSliderDialog(HWND dialog,UINT message,WPARAM wp,LPARAM lp) {
    if(message==WM_INITDIALOG) {
        auto& edit=*reinterpret_cast<ShellSlider*>(lp);
        SetWindowLongPtrW(dialog,DWLP_USER,lp);
        SetWindowTextW(dialog,edit.title);
        SendDlgItemMessageW(dialog,421,TBM_SETRANGE,TRUE,MAKELONG(edit.minimum,edit.maximum));
        SendDlgItemMessageW(dialog,421,TBM_SETPOS,TRUE,edit.value);
        SetDlgItemInt(dialog,422,static_cast<UINT>(edit.value),FALSE);
        return TRUE;
    }
    const auto edit=reinterpret_cast<ShellSlider*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if(!edit) return FALSE;
    if(message==WM_HSCROLL && reinterpret_cast<HWND>(lp)==GetDlgItem(dialog,421)) {
        edit->value=static_cast<int>(SendDlgItemMessageW(dialog,421,TBM_GETPOS,0,0));
        SetDlgItemInt(dialog,422,static_cast<UINT>(edit->value),FALSE);
        edit->preview(edit->value);
        return TRUE;
    }
    if(message==WM_COMMAND && (LOWORD(wp)==IDOK || LOWORD(wp)==IDCANCEL)) {
        EndDialog(dialog,LOWORD(wp));return TRUE;
    }
    return FALSE;
}
}

bool Dashboard::CreateShellButtons() {
    if(!AddButton(ShellPage,L"Shell",ButtonStyle::Navigation,L"\uE737")) return false;
    for(int i=0;i<3;++i) if(!AddButton(ShellTab+i,ShellTabs[i],ButtonStyle::Choice)) return false;
    return AddButton(ShellEnable,L"Enable Shell",ButtonStyle::Primary) &&
        AddButton(ShellDefaults,L"Restore defaults",ButtonStyle::Quiet) &&
        AddButton(ShellNativeAutoHide,L"Auto-hide",ButtonStyle::Choice) &&
        AddButton(ShellNativeVisible,L"Keep visible",ButtonStyle::Choice) &&
        AddButton(ShellNativeDefault,L"Use Windows preference",ButtonStyle::Choice) &&
        AddButton(ShellTaskbarTransparency,L"Enable appearance",ButtonStyle::Primary) &&
        AddButton(ShellMaterial,L"Background",ButtonStyle::Choice) &&
        AddButton(ShellPickColor,L"Choose color",ButtonStyle::Choice) &&
        AddButton(ShellOpacity,L"Opacity",ButtonStyle::Choice) &&
        AddButton(ShellAccent,L"Use Windows accent",ButtonStyle::Choice) &&
        AddButton(ShellSurfaceExtra,L"Window states",ButtonStyle::Choice) &&
        AddButton(ShellGeometry,L"Geometry",ButtonStyle::Choice) &&
        AddButton(ShellGradientOptions,L"Gradient options",ButtonStyle::Choice) &&
        AddButton(ShellPreset,L"Presets",ButtonStyle::Choice) &&
        AddButton(ShellDisplayProfile,L"Configure display",ButtonStyle::Choice) &&
        AddButton(ShellHeightIcons,L"Height & Icons",ButtonStyle::Choice) &&
        AddButton(ShellCompanion,L"Phone Link panel",ButtonStyle::Choice);
}

void Dashboard::LayoutShell(float x,float right) {
    const float section=(right-x-8)/3;
    for(int i=0;i<3;++i) Place(ShellTab+i,Box(x+section*i,105,section-4,33),nullptr,shellTab_==i);
    const auto& o=settings_.shell;
    Place(ShellEnable,Box(x+14,155,126,32),o.enabled?L"Disable Shell":L"Enable Shell");
    Place(ShellDefaults,Box(right-136,155,125,32));
    if(AtmosphereSuspended() || theme_.highContrast) return;
    if(shellTab_==2) {
        Place(ShellDisplayProfile,Box(x+13,356,190,34));
        return;
    }
    const bool start=shellTab_==1;
    if(start && !NativeStartAppearanceVerified) return;
    const bool active=start?startEffect_.Requested():taskbarEffect_.Requested();
    const auto material=start?o.startMaterial:o.taskbarMaterial;
    const auto opacity=start?o.startOpacity:o.taskbarOpacity;
    if(!start && o.enabled) {
        Place(ShellNativeDefault,Box(x+13,256,170,31),nullptr,o.nativeTaskbar==0);
        Place(ShellNativeAutoHide,Box(x+190,256,110,31),nullptr,o.nativeTaskbar==1);
        Place(ShellNativeVisible,Box(x+307,256,127,31),nullptr,o.nativeTaskbar==2);
    }
    Place(ShellTaskbarTransparency,Box(x+13,302,234,34),active?L"Restore Windows appearance":
          start?L"Enable Start appearance":material==1?L"Make taskbar transparent":L"Enable taskbar appearance");
    if(!start) {
        Place(ShellPreset,Box(x+255,302,109,34));
        Place(ShellSurfaceExtra,Box(x+371,302,120,34),L"Window states");
    }
    const auto style=std::wstring(L"Background · ")+ShellMaterials[material];
    Place(ShellMaterial,Box(x+13,351,224,34),style.c_str());
    const auto alpha=L"Opacity · "+std::to_wstring(opacity)+L"%";
    if(material!=1) {
        Place(ShellOpacity,Box(x+244,351,120,34),alpha.c_str());
        Place(ShellPickColor,Box(x+13,394,110,34));
        Place(ShellAccent,Box(x+130,394,180,34),nullptr,start?o.startAccent!=0:o.taskbarAccent!=0);
    }
    if(!start) {
        Place(ShellGeometry,Box(x+371,351,108,34));
        if(material==4) Place(ShellGradientOptions,Box(x+317,394,154,34));
        Place(ShellHeightIcons,Box(x+13,509,146,30));
    }
    if(start) {
        Place(ShellPreset,Box(x+255,302,109,34));
        Place(ShellGeometry,Box(x+371,351,108,34));
        if(material==4) Place(ShellGradientOptions,Box(x+317,394,154,34));
        Place(ShellCompanion,Box(x+13,509,151,30));
    }
}

void Dashboard::DrawShell(float x,float right) {
    const auto& o=settings_.shell;
    Panel(Box(x,201,right-x,345));
    const auto row=[&](float y){return Box(x+14,y,right-x-28,22);};
    const auto native=ReadExplorerTaskbar();
    const auto detail=L"Windows build "+(native.build.empty()?std::wstring(L"unavailable"):native.build)+
        L"  ·  "+std::to_wstring(native.displays)+(native.displays==1?L" taskbar display":L" taskbar displays");
    if(shellTab_==2) {
        surface_.Text(L"Windows taskbar displays",row(218),Font::Section,theme_.text);
        surface_.Text(detail,row(258),Font::Body,theme_.muted);
        surface_.Text(L"Displays use the shared background unless you assign a profile.",row(292),Font::Body,theme_.muted);
        surface_.Text(L"Display appearance and native layout profiles can vary independently.",row(324),Font::Small,theme_.muted);
        return;
    }
    const bool start=shellTab_==1;
    surface_.Text(start?L"Windows Start menu":L"Windows taskbar",row(216),Font::Section,theme_.text);
    if(start && !NativeStartAppearanceVerified) {
        surface_.Text(L"Native Start appearance is unavailable in this build.",row(259),Font::Body,theme_.muted);
        surface_.Text(L"The Windows Start menu keeps its current appearance and behavior.",row(291),Font::Small,theme_.muted);
        return;
    }
    const auto& effect=start?startEffect_:taskbarEffect_;
    if(start || !o.enabled)
        surface_.Text(start?L"Styles the original Windows Start menu.":L"Enable Shell to change Windows auto-hide.",row(252),Font::Small,theme_.muted);
    auto color=static_cast<Color>(start?o.startColor:o.taskbarColor);
    DWORD windowsColor=0;BOOL opaque=FALSE;
    if((start?o.startAccent:o.taskbarAccent) && SUCCEEDED(DwmGetColorizationColor(&windowsColor,&opaque))) color=windowsColor&0xffffff;
    const int material=start?o.startMaterial:o.taskbarMaterial;
    const float alpha=material==1?0.f:static_cast<float>(start?o.startOpacity:o.taskbarOpacity)/100;
    const auto preview=Box(x+14,438,right-x-28,43);
    surface_.Fill(preview,theme_.rail,8);
    if(material==4) {
        constexpr float angle[]{0,90,45,135};
        const auto second=start?static_cast<Color>(o.startGradientColor):
            o.taskbarGradientCustom?static_cast<Color>(o.taskbarGradientColor):(color/3&0xffffff);
        surface_.ColorGradient(preview,8,color,second,alpha,true,angle[start?o.startGradientDirection:o.taskbarGradientDirection]);
    }
    else surface_.Fill(preview,color,8,alpha);
    surface_.Outline(preview,theme_.border,8);
    surface_.Text(L"Appearance preview",Box(x+23,448,right-x-52,23),Font::Small,theme_.text);
    const auto status=AtmosphereSuspended()?L"Experimental appearance paused":theme_.highContrast?L"Experimental appearance unavailable in high contrast":
        effect.Status().empty()?std::wstring_view(detail):effect.Status();
    surface_.Text(status,row(485),Font::Small,theme_.muted);
    if(start) {
        const auto support=effect.CompanionSupport();
        const auto mode=o.companionHidden?L"Hidden":o.companionMode==0?L"Matches Start":o.companionMode==1?L"Custom appearance":L"Windows appearance";
        const auto label=effect.Requested() && !(support&(o.companionHidden?4:1))
            ?L"Open Start to detect the Phone Link panel.":mode;
        surface_.Text(label,Box(x+173,513,right-x-187,22),Font::Small,theme_.muted);
    }
    else {
        const auto support=effect.IconSupport();
        const auto text=effect.Requested() && ((o.taskbarIconSize && !(support&1)) || (o.taskbarIconSpacing && !(support&2)))
            ?L"Waiting for compatible native app buttons."
            :effect.LayoutSupport()&1?L"Adaptive width applied inside the native taskbar."
            :L"Height fits within the Windows work area.";
        surface_.Text(text,Box(x+169,513,right-x-183,22),Font::Small,theme_.muted);
    }
}

void Dashboard::RefreshShellAppearance() {
    const auto& o=settings_.shell;
    DWORD windowsColor=0;BOOL opaque=FALSE;
    const bool hasAccent=SUCCEEDED(DwmGetColorizationColor(&windowsColor,&opaque));
    const auto rgb=[&](int own,int accent) {return accent&&hasAccent?windowsColor&0xffffffu:static_cast<unsigned>(own);};
    if(taskbarDashboardOptIn_) {
        TaskbarEffectOptions options;
        options.requested=true;
        options.normal={static_cast<taskbar::Material>(o.taskbarMaterial),rgb(o.taskbarColor,o.taskbarAccent),static_cast<unsigned>(o.taskbarOpacity)};
        options.normal.radius=static_cast<unsigned>(o.taskbarRadius);
        options.normal.horizontal=static_cast<unsigned>(o.taskbarHorizontal);
        options.normal.vertical=static_cast<unsigned>(o.taskbarVertical);
        options.normal.border=static_cast<unsigned>(o.taskbarBorder);
        options.normal.borderColor=static_cast<unsigned>(o.taskbarBorderColor);
        options.normal.gradientColor=static_cast<unsigned>(o.taskbarGradientColor);
        options.normal.customGradient=o.taskbarGradientCustom!=0;
        options.normal.direction=static_cast<unsigned>(o.taskbarGradientDirection);
        options.iconSize=static_cast<unsigned>(o.taskbarIconSize);
        options.iconSpacing=static_cast<unsigned>(o.taskbarIconSpacing);
        options.layout=o.taskbarLayout;
        for(const auto& display:atmosphere_.Displays()) {
            const auto monitor=taskbar::MonitorKey(display.monitor);
            if(!monitor) continue;
            const auto layout=std::find_if(o.taskbarLayoutDisplays.begin(),o.taskbarLayoutDisplays.end(),
                [&](const auto& entry){return !_wcsicmp(entry.key.c_str(),display.key.c_str());});
            if(layout!=o.taskbarLayoutDisplays.end()) options.layouts.emplace_back(monitor,EncodeNativeTaskbarLayout(layout->layout));
            const auto profile=std::find_if(o.taskbarDisplays.begin(),o.taskbarDisplays.end(),
                [&](const auto& entry){return !_wcsicmp(entry.key.c_str(),display.key.c_str());});
            if(profile==o.taskbarDisplays.end()) continue;
            options.profiles.emplace_back(monitor,taskbar::Encode({static_cast<taskbar::Material>(profile->material),
                static_cast<unsigned>(profile->color),static_cast<unsigned>(profile->opacity)}));
        }
        for(size_t i=0;i<std::size(StateFields);++i) {
            const auto value=o.*StateFields[i];
            if(value>=0) {
                auto appearance=options.normal;
                appearance.material=static_cast<taskbar::Material>(value);
                options.states[static_cast<size_t>(ProfileStates[i])]=appearance;
            }
        }
        taskbarEffect_.SetOptions(options);
    }
    if(startDashboardOptIn_) {
        TaskbarEffectOptions options;
        options.requested=true;
        options.normal={static_cast<taskbar::Material>(o.startMaterial),rgb(o.startColor,o.startAccent),
                        static_cast<unsigned>(o.startOpacity),static_cast<unsigned>(o.startRadius)};
        options.normal.border=static_cast<unsigned>(o.startBorder);
        options.normal.borderColor=static_cast<unsigned>(o.startBorderColor);
        options.normal.customGradient=true;
        options.normal.gradientColor=static_cast<unsigned>(o.startGradientColor);
        options.normal.direction=static_cast<unsigned>(o.startGradientDirection);
        if(o.companionMode==0) options.companion=options.normal;
        if(o.companionMode==1) {
            options.companion={static_cast<taskbar::Material>(o.companionMaterial),static_cast<unsigned>(o.companionColor),
                static_cast<unsigned>(o.companionOpacity),static_cast<unsigned>(o.companionRadius)};
            options.companion.border=static_cast<unsigned>(o.companionBorder);
            options.companion.borderColor=static_cast<unsigned>(o.companionBorderColor);
            options.companion.customGradient=true;
            options.companion.gradientColor=static_cast<unsigned>(o.companionGradientColor);
            options.companion.direction=static_cast<unsigned>(o.companionGradientDirection);
        }
        options.hideCompanion=o.companionHidden!=0;
        startEffect_.SetOptions(options);
    }
}

void Dashboard::ApplyShell() {
    const bool available=settings_.shell.enabled && !AtmosphereSuspended();
    RefreshShellAppearance();
    taskbarEffect_.SetEnabled(available && !theme_.highContrast);
    startEffect_.SetEnabled(NativeStartAppearanceVerified && available && !theme_.highContrast);
    shell_.Apply(shellReady_ && available,settings_.island.gaming!=0,MotionAllowed(),theme_.accent,theme_.highContrast);
}

void Dashboard::ShellCommand(int id) {
    auto& o=settings_.shell;
    if(id>=ShellTab && id<ShellTab+3) {shellTab_=id-ShellTab;Layout();return;}
    const bool start=shellTab_==1;
    if(id==ShellEnable) {
        o.enabled=!o.enabled;
        if(!o.enabled) {
            taskbarDashboardOptIn_=startDashboardOptIn_=false;
            taskbarEffect_.Configure(window_,{});
            startEffect_.Configure(window_,{},taskbar::Surface::Start);
        }
    }
    else if(id==ShellDefaults) {
        taskbarDashboardOptIn_=startDashboardOptIn_=false;
        taskbarEffect_.Configure(window_,{});
        startEffect_.Configure(window_,{},taskbar::Surface::Start);
        shell_.Stop();
        const int recovery=o.nativeTaskbarOriginal;
        o=ShellSettings{};
        o.nativeTaskbarOriginal=recovery;
    } else if(id==ShellNativeDefault || id==ShellNativeAutoHide || id==ShellNativeVisible) {
        if(shellTab_!=0 || !o.enabled || AtmosphereSuspended()) return;
        o.nativeTaskbar=id==ShellNativeDefault?0:id==ShellNativeAutoHide?1:2;
    } else if(id==ShellDisplayProfile) {
        if(shellTab_!=2 || AtmosphereSuspended() || theme_.highContrast) return;
        const auto displays=atmosphere_.Displays();
        const auto menu=CreatePopupMenu();
        if(!menu) return;
        for(size_t i=0;i<displays.size();++i) {
            const auto group=CreatePopupMenu();
            if(!group) continue;
            const auto it=std::find_if(o.taskbarDisplays.begin(),o.taskbarDisplays.end(),
                [&](const auto& entry){return !_wcsicmp(entry.key.c_str(),displays[i].key.c_str());});
            AppendMenuW(group,MF_STRING|(it==o.taskbarDisplays.end()?MF_CHECKED:0),100+i*10,L"Shared appearance");
            for(UINT style=0;style<=4;++style)
                AppendMenuW(group,MF_STRING|(it!=o.taskbarDisplays.end() && it->material==static_cast<int>(style)?MF_CHECKED:0),
                            101+i*10+style,ShellMaterials[style]);
            AppendMenuW(group,MF_STRING,106+i*10,L"Choose display tint");
            AppendMenuW(group,MF_STRING,107+i*10,L"Display opacity");
            if(!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(group),displays[i].label.c_str())) DestroyMenu(group);
        }
        const auto choice=ShellPopup(window_,menu);
        if(choice<100 || (choice-100)/10>=displays.size()) return;
        const auto& display=displays[(choice-100)/10];
        auto it=std::find_if(o.taskbarDisplays.begin(),o.taskbarDisplays.end(),
            [&](const auto& entry){return !_wcsicmp(entry.key.c_str(),display.key.c_str());});
        const auto action=(choice-100)%10;
        if(!action) {
            if(it!=o.taskbarDisplays.end()) o.taskbarDisplays.erase(it);
        } else {
            auto profile=it==o.taskbarDisplays.end()?ShellSettings::TaskbarDisplay{display.key,o.taskbarMaterial,o.taskbarColor,o.taskbarOpacity}:*it;
            if(action<=5) profile.material=static_cast<int>(action)-1;
            else if(action==6) {
                if(!PickShellColor(window_,profile.color)) return;
                if(profile.material<=1) profile.material=2;
            } else {
                ShellSlider control{profile.opacity,100,L"Display background opacity",[](int){}};
                if(DialogBoxParamW(instance_,MAKEINTRESOURCEW(107),window_,ShellSliderDialog,
                                   reinterpret_cast<LPARAM>(&control))!=IDOK) return;
                profile.opacity=control.value;
                if(profile.material<=1) profile.material=2;
            }
            if(it!=o.taskbarDisplays.end()) *it=std::move(profile);
            else if(o.taskbarDisplays.size()<taskbar::MaxProfiles) o.taskbarDisplays.push_back(std::move(profile));
        }
    } else {
        if(shellTab_==2 || (start && !NativeStartAppearanceVerified) || AtmosphereSuspended() || theme_.highContrast) return;
        if(id==ShellTaskbarTransparency) {
            auto& effect=start?startEffect_:taskbarEffect_;
            auto& optIn=start?startDashboardOptIn_:taskbarDashboardOptIn_;
            optIn=!effect.Requested();
            effect.Configure(window_,{},start?taskbar::Surface::Start:taskbar::Surface::Taskbar);
            if(optIn) o.enabled=1;
            ApplyShell();Persist();Layout();return;
        }
        const auto slider=[&](int& value,int maximum,const wchar_t* title,int minimum=0,int initial=0) {
            const int previous=value;
            ShellSlider control{std::max(value,initial),maximum,title,[&](int changed) {
                value=changed;RefreshShellAppearance();InvalidateRect(window_,nullptr,FALSE);
            },minimum};
            if(DialogBoxParamW(instance_,MAKEINTRESOURCEW(107),window_,ShellSliderDialog,reinterpret_cast<LPARAM>(&control))!=IDOK)
                value=previous;
            else value=control.value;
        };
        if(id==ShellMaterial) {
            auto& material=start?o.startMaterial:o.taskbarMaterial;
            const auto menu=CreatePopupMenu();
            if(!menu) return;
            for(UINT i=1;i<=4;++i)
                AppendMenuW(menu,MF_STRING|(i==static_cast<UINT>(material)?MF_CHECKED:0),i,ShellMaterials[i]);
            POINT cursor{};GetCursorPos(&cursor);
            const auto selection=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,cursor.x,cursor.y,0,window_,nullptr);
            DestroyMenu(menu);
            if(!selection) return;
            material=static_cast<int>(selection);
        } else if(id==ShellPickColor) {
            auto& value=start?o.startColor:o.taskbarColor;
            if(!PickShellColor(window_,value)) return;
            (start?o.startAccent:o.taskbarAccent)=0;
        } else if(id==ShellAccent) {
            auto& accent=start?o.startAccent:o.taskbarAccent;
            accent=!accent;
        } else if(id==ShellOpacity) {
            slider(start?o.startOpacity:o.taskbarOpacity,100,L"Background opacity");
        } else if(id==ShellCompanion && start) {
            const auto menu=CreatePopupMenu();
            if(!menu) return;
            constexpr const wchar_t* modes[]{L"Match Start appearance",L"Custom appearance",L"Use Windows appearance"};
            for(UINT i=0;i<std::size(modes);++i)
                AppendMenuW(menu,MF_STRING|(o.companionMode==static_cast<int>(i)?MF_CHECKED:0),i+1,modes[i]);
            AppendMenuW(menu,MF_STRING|(o.companionHidden?MF_CHECKED:0),4,L"Hide Phone Link panel");
            if(o.companionMode==1) {
                const auto materials=CreatePopupMenu();
                if(materials) {
                    for(UINT i=1;i<std::size(ShellMaterials);++i)
                        AppendMenuW(materials,MF_STRING|(o.companionMaterial==static_cast<int>(i)?MF_CHECKED:0),10+i,ShellMaterials[i]);
                    if(!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(materials),L"Background material")) DestroyMenu(materials);
                }
                AppendMenuW(menu,MF_STRING,20,L"Choose tint");
                AppendMenuW(menu,MF_STRING,21,L"Background opacity");
                AppendMenuW(menu,MF_STRING,22,L"Corner radius");
                AppendMenuW(menu,MF_STRING,23,L"Border thickness");
                AppendMenuW(menu,MF_STRING,24,L"Border color");
                if(o.companionMaterial==4) {
                    AppendMenuW(menu,MF_STRING,25,L"Choose gradient end color");
                    const auto directions=CreatePopupMenu();
                    if(directions) {
                        for(UINT i=0;i<std::size(GradientDirections);++i)
                            AppendMenuW(directions,MF_STRING|(o.companionGradientDirection==static_cast<int>(i)?MF_CHECKED:0),30+i,GradientDirections[i]);
                        if(!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(directions),L"Gradient direction")) DestroyMenu(directions);
                    }
                }
            }
            const auto choice=ShellPopup(window_,menu);
            if(choice>=1 && choice<=3) o.companionMode=static_cast<int>(choice)-1;
            else if(choice==4) o.companionHidden=!o.companionHidden;
            else if(choice>=11 && choice<=14) o.companionMaterial=static_cast<int>(choice)-10;
            else if(choice==20) {if(!PickShellColor(window_,o.companionColor)) return;}
            else if(choice==21) slider(o.companionOpacity,100,L"Phone Link background opacity");
            else if(choice==22) slider(o.companionRadius,36,L"Phone Link corner radius · 0 uses Windows");
            else if(choice==23) slider(o.companionBorder,8,L"Phone Link border thickness · 0 uses Windows");
            else if(choice==24) {if(!PickShellColor(window_,o.companionBorderColor)) return;}
            else if(choice==25) {if(!PickShellColor(window_,o.companionGradientColor)) return;}
            else if(choice>=30 && choice<=33) o.companionGradientDirection=static_cast<int>(choice)-30;
            else return;
        } else if(id==ShellGeometry && start) {
            const auto menu=CreatePopupMenu();
            if(!menu) return;
            AppendMenuW(menu,MF_STRING,1,L"Corner radius");
            AppendMenuW(menu,MF_STRING,2,L"Border thickness");
            AppendMenuW(menu,MF_STRING,3,L"Border color");
            AppendMenuW(menu,MF_STRING,4,L"Reset Start geometry");
            const auto choice=ShellPopup(window_,menu);
            if(choice==1) slider(o.startRadius,36,L"Start menu radius · 0 uses Windows");
            else if(choice==2) slider(o.startBorder,8,L"Start menu border thickness · 0 uses Windows");
            else if(choice==3) {if(!PickShellColor(window_,o.startBorderColor)) return;}
            else if(choice==4) {o.startRadius=0;o.startBorder=0;o.startBorderColor=0xffffff;}
            else return;
        } else if(id==ShellHeightIcons && !start) {
            const auto menu=CreatePopupMenu();
            if(!menu) return;
            const auto size=L"App icon size · "+(o.taskbarIconSize?std::to_wstring(o.taskbarIconSize)+L" DIP":std::wstring(L"Windows default"));
            const auto spacing=L"App button spacing · +"+std::to_wstring(o.taskbarIconSpacing)+L" DIP";
            AppendMenuW(menu,MF_STRING,1,size.c_str());
            AppendMenuW(menu,MF_STRING,2,spacing.c_str());
            AppendMenuW(menu,MF_STRING,3,L"Reset icons and spacing");
            AppendMenuW(menu,MF_STRING,4,L"Native height and widths…");
            const auto choice=ShellPopup(window_,menu);
            if(choice==1) slider(o.taskbarIconSize,36,L"Native app icon size (DIP)",16,o.taskbarIconSize?0:24);
            else if(choice==2) slider(o.taskbarIconSpacing,8,L"Extra space between app buttons (DIP)");
            else if(choice==3) o.taskbarIconSize=o.taskbarIconSpacing=0;
            else if(choice==4) {ShellCommand(ShellGeometry);return;}
            else return;
        } else if(id==ShellGeometry && !start) {
            const auto menu=CreatePopupMenu();
            if(!menu) return;
            const auto displays=atmosphere_.Displays();
            const auto selected=std::find_if(displays.begin(),displays.end(),[&](const auto& d){return d.key==taskbarLayoutDisplay_;});
            if(selected==displays.end()) taskbarLayoutDisplay_.clear();
            const auto local=std::find_if(o.taskbarLayoutDisplays.begin(),o.taskbarLayoutDisplays.end(),[&](const auto& item){return item.key==taskbarLayoutDisplay_;});
            const auto displayed=local==o.taskbarLayoutDisplays.end()?o.taskbarLayout:local->layout;
            if(const auto scope=CreatePopupMenu()) {
                AppendMenuW(scope,MF_STRING|(taskbarLayoutDisplay_.empty()?MF_CHECKED:0),100,L"Shared layout");
                for(size_t i=0;i<displays.size();++i) AppendMenuW(scope,MF_STRING|(displays[i].key==taskbarLayoutDisplay_?MF_CHECKED:0),101+i,displays[i].label.c_str());
                const auto label=taskbarLayoutDisplay_.empty()?std::wstring(L"Editing shared layout"):std::wstring(L"Editing ")+selected->label;
                if(!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(scope),label.c_str())) DestroyMenu(scope);
            }
            constexpr const wchar_t* modes[]{L"Full width",L"Fixed width",L"Dynamic auto-fit (experimental)"};
            for(UINT i=0;i<3;++i) AppendMenuW(menu,MF_STRING|(displayed.mode==static_cast<int>(i)?MF_CHECKED:0),10+i,modes[i]);
            constexpr const wchar_t* align[]{L"Left aligned",L"Centred",L"Right aligned"};
            for(UINT i=0;i<3;++i) AppendMenuW(menu,MF_STRING|(displayed.alignment==static_cast<int>(i)?MF_CHECKED:0),20+i,align[i]);
            constexpr const wchar_t* labels[]{L"Fixed width",L"Visible native height",L"App button width",L"Tray icon size",
                L"Tray icon spacing",L"Horizontal content padding",L"Bottom floating gap"};
            constexpr int NativeTaskbarLayout::* dimensions[]{&NativeTaskbarLayout::width,&NativeTaskbarLayout::height,
                &NativeTaskbarLayout::appWidth,&NativeTaskbarLayout::traySize,&NativeTaskbarLayout::traySpacing,&NativeTaskbarLayout::padding,&NativeTaskbarLayout::gap};
            constexpr int maximum[]{4096,80,92,32,16,128,16};
            constexpr int minimum[]{160,0,0,0,0,0,0};
            for(UINT i=0;i<std::size(labels);++i) {
                const auto value=!displayed.customInsets && i>=5?(i==5?o.taskbarHorizontal:o.taskbarVertical):displayed.*dimensions[i];
                const auto label=std::wstring(labels[i])+L" · "+std::to_wstring(value)+L" DIP";
                AppendMenuW(menu,MF_STRING,30+i,label.c_str());
            }
            AppendMenuW(menu,MF_STRING,1,L"Corner radius");
            AppendMenuW(menu,MF_STRING,4,L"Border thickness");
            AppendMenuW(menu,MF_STRING,5,L"Choose border color");
            AppendMenuW(menu,MF_STRING,6,taskbarLayoutDisplay_.empty()?L"Restore shared layout defaults":L"Use shared layout on this display");
            const auto choice=ShellPopup(window_,menu);
            if(!choice) return;
            if(choice>=100 && choice-100<=displays.size()) {
                taskbarLayoutDisplay_=choice==100?L"":displays[choice-101].key;
                ShellCommand(ShellGeometry);return;
            }
            if(choice==1) slider(o.taskbarRadius,32,L"Corner radius");
            else if(choice==4) slider(o.taskbarBorder,8,L"Border thickness");
            else if(choice==5) {if(!PickShellColor(window_,o.taskbarBorderColor)) return;}
            else if(choice==6) {
                if(taskbarLayoutDisplay_.empty()) {o.taskbarLayout={};o.taskbarHorizontal=o.taskbarVertical=0;}
                else if(local!=o.taskbarLayoutDisplays.end()) o.taskbarLayoutDisplays.erase(local);
            } else {
                if(!taskbarLayoutDisplay_.empty() && local==o.taskbarLayoutDisplays.end() && o.taskbarLayoutDisplays.size()>=taskbar::MaxProfiles) return;
                auto& layout=taskbarLayoutDisplay_.empty()?o.taskbarLayout:local!=o.taskbarLayoutDisplays.end()?local->layout:
                    o.taskbarLayoutDisplays.emplace_back(ShellSettings::TaskbarLayoutDisplay{taskbarLayoutDisplay_,displayed}).layout;
                if(choice>=10 && choice<=12) layout.mode=static_cast<int>(choice)-10;
                else if(choice>=20 && choice<=22) layout.alignment=static_cast<int>(choice)-20;
                else if(choice>=30 && choice<30+std::size(labels)) {
                    const auto i=choice-30;
                    if(i>=5 && !layout.customInsets) {layout.padding=o.taskbarHorizontal;layout.gap=o.taskbarVertical;layout.customInsets=1;}
                    slider(layout.*dimensions[i],maximum[i],labels[i],minimum[i]);
                }
            }
        } else if(id==ShellGradientOptions) {
            auto& direction=start?o.startGradientDirection:o.taskbarGradientDirection;
            const auto menu=CreatePopupMenu();
            if(!menu) return;
            for(UINT i=0;i<4;++i) AppendMenuW(menu,MF_STRING|(static_cast<int>(i)==direction?MF_CHECKED:0),
                                               i+1,GradientDirections[i]);
            AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
            AppendMenuW(menu,MF_STRING,5,L"Choose end color");
            if(!start) AppendMenuW(menu,MF_STRING|(!o.taskbarGradientCustom?MF_CHECKED:0),6,L"Derive end color from tint");
            const auto choice=ShellPopup(window_,menu);
            if(!choice) return;
            if(choice<=4) direction=static_cast<int>(choice)-1;
            else if(choice==5) {
                if(!PickShellColor(window_,start?o.startGradientColor:o.taskbarGradientColor)) return;
                if(!start) o.taskbarGradientCustom=1;
            }
            else o.taskbarGradientCustom=0;
        } else if(id==ShellPreset && start) {
            const auto menu=CreatePopupMenu();
            if(!menu) return;
            constexpr const wchar_t* labels[]{L"Native Windows",L"Minimal Glass",L"Dark Acrylic",L"Frosted Glass"};
            for(UINT i=0;i<std::size(labels);++i) AppendMenuW(menu,MF_STRING,i+1,labels[i]);
            const auto choice=ShellPopup(window_,menu);
            if(!choice) return;
            if(choice==1) {
                startDashboardOptIn_=false;
                startEffect_.Configure(window_,{},taskbar::Surface::Start);
            } else {
                o.startAccent=0;o.startBorder=0;o.startRadius=0;
                o.startMaterial=choice==2?1:3;
                o.startColor=choice==4?0x66778a:0x171925;
                o.startOpacity=choice==4?44:76;
            }
        } else if(id==ShellPreset && !start) {
            const auto menu=CreatePopupMenu();
            if(!menu) return;
            constexpr const wchar_t* labels[]{L"Restore Windows appearance",L"Minimal transparent",L"Dark acrylic",
                                               L"Floating background",L"Two-color gradient"};
            for(UINT i=0;i<std::size(labels);++i) AppendMenuW(menu,MF_STRING,i+1,labels[i]);
            const auto choice=ShellPopup(window_,menu);
            if(!choice) return;
            if(choice==1) {
                taskbarDashboardOptIn_=false;
                taskbarEffect_.Configure(window_,{});
            } else {
                o.taskbarRadius=0;o.taskbarHorizontal=0;o.taskbarVertical=0;o.taskbarBorder=0;
                o.taskbarAccent=0;
                if(choice==2) o.taskbarMaterial=1;
                else if(choice==3) {o.taskbarMaterial=3;o.taskbarColor=0x171925;o.taskbarOpacity=65;}
                else if(choice==4) {o.taskbarMaterial=2;o.taskbarColor=0x25253b;o.taskbarOpacity=94;
                    o.taskbarRadius=16;o.taskbarHorizontal=32;o.taskbarVertical=4;}
                else {o.taskbarMaterial=4;o.taskbarColor=0x482867;o.taskbarOpacity=94;
                    o.taskbarGradientCustom=1;o.taskbarGradientColor=0x163b67;o.taskbarGradientDirection=0;}
            }
        } else if(id==ShellSurfaceExtra && !start) {
            const auto menu=CreatePopupMenu();
            if(!menu) return;
            for(size_t i=0;i<std::size(StateFields);++i) {
                const auto child=CreatePopupMenu();
                if(!child) continue;
                const int current=o.*StateFields[i];
                for(UINT mode=0;mode<=5;++mode)
                    AppendMenuW(child,MF_STRING|(static_cast<int>(mode)-1==current?MF_CHECKED:0),100+i*10+mode,
                                mode?ShellMaterials[mode-1]:L"Use selected background");
                if(!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(child),ShellStates[i])) DestroyMenu(child);
            }
            POINT cursor{};GetCursorPos(&cursor);
            const auto selection=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,cursor.x,cursor.y,0,window_,nullptr);
            DestroyMenu(menu);
            if(selection<100 || (selection-100)/10>=std::size(StateFields)) return;
            o.*StateFields[(selection-100)/10]=static_cast<int>((selection-100)%10)-1;
        } else return;
    }
    ApplyShell();Persist();Layout();
}
