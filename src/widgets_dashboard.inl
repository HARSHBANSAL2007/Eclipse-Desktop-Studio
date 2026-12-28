namespace {
struct WidgetTextEdit {const wchar_t* prompt;std::wstring value;int max=2048;};
struct WidgetManagerState {
    const WidgetDocument& document;
    std::function<void(size_t,bool)> toggle;
    bool updating=true;
};

INT_PTR CALLBACK WidgetManagerDialog(HWND dialog,UINT message,WPARAM wp,LPARAM lp) {
    if(message==WM_INITDIALOG) {
        auto& state=*reinterpret_cast<WidgetManagerState*>(lp);
        SetWindowLongPtrW(dialog,DWLP_USER,lp);
        const auto list=GetDlgItem(dialog,403);
        ListView_SetExtendedListViewStyle(list,LVS_EX_CHECKBOXES|LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
        RECT bounds{};
        GetClientRect(list,&bounds);
        LVCOLUMNW column{};column.mask=LVCF_WIDTH;column.cx=bounds.right-GetSystemMetrics(SM_CXVSCROLL)-6;
        ListView_InsertColumn(list,0,&column);
        const auto& items=state.document.items;
        for(size_t i=0;i<items.size();++i) {
            auto label=items[i].title;
            const auto matching=std::count_if(items.begin(),items.begin()+static_cast<std::ptrdiff_t>(i),
                [&](const auto& item){return item.title==label;});
            if(matching) label+=L" ("+std::to_wstring(matching+1)+L")";
            LVITEMW row{};row.mask=LVIF_TEXT;row.iItem=static_cast<int>(i);row.pszText=label.data();
            if(ListView_InsertItem(list,&row)>=0) ListView_SetCheckState(list,row.iItem,!items[i].hidden);
        }
        SetDlgItemTextW(dialog,404,items.empty()?L"No widgets loaded. Add one from the library or Skin gallery.":
            state.document.enabled?L"Check a widget to show it on the desktop.":L"Widgets are paused globally. Your selections will apply when enabled.");
        EnableWindow(GetDlgItem(dialog,405),FALSE);
        state.updating=false;
        return TRUE;
    }
    auto* state=reinterpret_cast<WidgetManagerState*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if(message==WM_NOTIFY && state && !state->updating) {
        const auto& change=*reinterpret_cast<NMLISTVIEW*>(lp);
        if(change.hdr.idFrom==403 && change.hdr.code==LVN_ITEMCHANGED && change.iItem>=0 && (change.uChanged&LVIF_STATE)) {
            const auto previous=(change.uOldState&LVIS_STATEIMAGEMASK)>>12;
            const auto next=(change.uNewState&LVIS_STATEIMAGEMASK)>>12;
            if(previous!=next && (next==1 || next==2)) state->toggle(static_cast<size_t>(change.iItem),next==2);
            EnableWindow(GetDlgItem(dialog,405),ListView_GetNextItem(change.hdr.hwndFrom,-1,LVNI_SELECTED)>=0);
            return TRUE;
        }
    }
    if(message==WM_COMMAND) {
        if(LOWORD(wp)==IDOK || LOWORD(wp)==IDCANCEL){EndDialog(dialog,0);return TRUE;}
        if(LOWORD(wp)==405) {
            const int index=ListView_GetNextItem(GetDlgItem(dialog,403),-1,LVNI_SELECTED);
            if(index>=0) EndDialog(dialog,index+1);
            return TRUE;
        }
    }
    return FALSE;
}

INT_PTR CALLBACK WidgetTextDialog(HWND dialog,UINT msg,WPARAM wp,LPARAM lp) {
    if(msg==WM_INITDIALOG) {
        auto* edit=reinterpret_cast<WidgetTextEdit*>(lp);
        SetWindowLongPtrW(dialog,DWLP_USER,lp);
        SendDlgItemMessageW(dialog,401,EM_SETLIMITTEXT,static_cast<WPARAM>(edit->max),0);
        SetDlgItemTextW(dialog,401,edit->value.c_str());
        SetDlgItemTextW(dialog,402,edit->prompt);
        return TRUE;
    }
    if(msg!=WM_COMMAND) return FALSE;
    if(LOWORD(wp)==IDCANCEL){EndDialog(dialog,IDCANCEL);return TRUE;}
    if(LOWORD(wp)!=IDOK) return FALSE;
    auto* edit=reinterpret_cast<WidgetTextEdit*>(GetWindowLongPtrW(dialog,DWLP_USER));
    wchar_t buffer[2049]{};
    GetDlgItemTextW(dialog,401,buffer,ARRAYSIZE(buffer));edit->value=buffer;
    EndDialog(dialog,IDOK);
    return TRUE;
}

INT_PTR CALLBACK WidgetCatalogDialog(HWND dialog,UINT msg,WPARAM wp,LPARAM) {
    const auto fill=[&]{
        wchar_t search[128]{};
        const int size=GetDlgItemTextW(dialog,401,search,ARRAYSIZE(search));
        CharLowerBuffW(search,static_cast<DWORD>(size));
        const HWND list=GetDlgItem(dialog,402);
        SendMessageW(list,LB_RESETCONTENT,0,0);
        for(size_t i=0;i<WidgetCatalogSize;++i) {
            const auto& entry=WidgetCatalog[i];
            auto label=std::wstring(entry.name)+L"  ·  "+entry.category;
            auto lower=label;
            CharLowerBuffW(lower.data(),static_cast<DWORD>(lower.size()));
            if(lower.find(search)==lower.npos) continue;
            const auto at=SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
            if(at>=0) SendMessageW(list,LB_SETITEMDATA,static_cast<WPARAM>(at),static_cast<LPARAM>(entry.kind));
        }
        SendMessageW(list,LB_SETCURSEL,0,0);
    };
    if(msg==WM_INITDIALOG){SendDlgItemMessageW(dialog,401,EM_SETLIMITTEXT,127,0);fill();return TRUE;}
    if(msg!=WM_COMMAND) return FALSE;
    if(LOWORD(wp)==401 && HIWORD(wp)==EN_CHANGE){fill();return TRUE;}
    if(LOWORD(wp)==IDCANCEL){EndDialog(dialog,0);return TRUE;}
    if(LOWORD(wp)==IDOK || (LOWORD(wp)==402 && HIWORD(wp)==LBN_DBLCLK)){
        const auto index=SendDlgItemMessageW(dialog,402,LB_GETCURSEL,0,0);
        if(index!=LB_ERR) EndDialog(dialog,SendDlgItemMessageW(dialog,402,LB_GETITEMDATA,static_cast<WPARAM>(index),0)+1);
        return TRUE;
    }
    return FALSE;
}

std::filesystem::path WidgetFileDialog(HWND owner,bool saving,int type=0) {
    using Microsoft::WRL::ComPtr;
    constexpr COMDLG_FILTERSPEC types[]{{L"Eclipse widget layout",L"*.eclwidget"},
        {L"Rainmeter skin",L"*.ini"},{L"Eclipse skin package",L"*.eclskin"}};
    constexpr const wchar_t* extensions[]{L"eclwidget",L"ini",L"eclskin"};
    ComPtr<IFileDialog> dialog;
    ComPtr<IShellItem> item;
    if(FAILED(CoCreateInstance(saving?CLSID_FileSaveDialog:CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,
                               IID_PPV_ARGS(dialog.GetAddressOf())))) return {};
    dialog->SetOptions(FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|(saving?FOS_OVERWRITEPROMPT:FOS_FILEMUSTEXIST));
    dialog->SetFileTypes(1,&types[type]);
    dialog->SetDefaultExtension(extensions[type]);
    dialog->SetTitle(saving?L"Export Eclipse widgets":type==1?L"Import a Rainmeter skin":L"Import Eclipse widgets");
    if(FAILED(dialog->Show(owner)) || FAILED(dialog->GetResult(item.GetAddressOf()))) return {};
    PWSTR path=nullptr;
    if(FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))) return {};
    std::filesystem::path source(path);
    CoTaskMemFree(path);
    return source;
}

INT_PTR CALLBACK RainmeterImportDialog(HWND dialog,UINT message,WPARAM wp,LPARAM lp) {
    if(message==WM_INITDIALOG) {
        SetWindowLongPtrW(dialog,DWLP_USER,lp);
        SendDlgItemMessageW(dialog,406,EM_SETLIMITTEXT,2048,0);
        return TRUE;
    }
    if(message!=WM_COMMAND) return FALSE;
    if(LOWORD(wp)==IDCANCEL){EndDialog(dialog,IDCANCEL);return TRUE;}
    if(LOWORD(wp)==407) {
        const auto source=WidgetFileDialog(dialog,false,1);
        if(!source.empty()) SetDlgItemTextW(dialog,406,source.c_str());
        return TRUE;
    }
    if(LOWORD(wp)==IDOK) {
        wchar_t input[2049]{};
        GetDlgItemTextW(dialog,406,input,ARRAYSIZE(input));
        std::wstring_view path(input);
        const auto first=path.find_first_not_of(L" \t\"");
        if(first==path.npos) {SetFocus(GetDlgItem(dialog,406));return TRUE;}
        path=path.substr(first,path.find_last_not_of(L" \t\"")-first+1);
        *reinterpret_cast<std::filesystem::path*>(GetWindowLongPtrW(dialog,DWLP_USER))=path;
        EndDialog(dialog,IDOK);return TRUE;
    }
    return FALSE;
}
}

bool Dashboard::CreateWidgetButtons() {
    return AddButton(WidgetsPage,L"Widgets",ButtonStyle::Navigation,L"\uECAA") &&
        AddButton(WidgetEnable,L"Enable widgets",ButtonStyle::Primary) &&
        AddButton(WidgetLibrary,L"Add widget",ButtonStyle::Choice) &&
        AddButton(WidgetEditDesktop,L"Arrange desktop",ButtonStyle::Quiet) &&
        AddButton(WidgetMode,L"Advanced",ButtonStyle::Choice) &&
        AddButton(WidgetSelector,L"Select widget",ButtonStyle::Choice) &&
        AddButton(WidgetStyle,L"Style",ButtonStyle::Choice) &&
        AddButton(WidgetPlacement,L"Placement",ButtonStyle::Choice) &&
        AddButton(WidgetAddElement,L"Add element",ButtonStyle::Choice) &&
        AddButton(WidgetElementSelector,L"Select element",ButtonStyle::Choice) &&
        AddButton(WidgetProperties,L"Properties",ButtonStyle::Choice) &&
        AddButton(WidgetFiles,L"Import / export",ButtonStyle::Choice) &&
        AddButton(WidgetGallery,L"Skin gallery",ButtonStyle::Choice) &&
        AddButton(WidgetSkin1,DesktopSkins[0].name,ButtonStyle::Choice) &&
        AddButton(WidgetSkin2,DesktopSkins[1].name,ButtonStyle::Choice) &&
        AddButton(WidgetSkin3,DesktopSkins[2].name,ButtonStyle::Choice) &&
        AddButton(WidgetSkin4,DesktopSkins[3].name,ButtonStyle::Choice) &&
        AddButton(WidgetSkin5,DesktopSkins[4].name,ButtonStyle::Choice) &&
        AddButton(WidgetImportIni,L"Import Rainmeter skin",ButtonStyle::Choice) &&
        AddButton(WidgetManager,L"Loaded widgets",ButtonStyle::Choice);
}

Rect Dashboard::WidgetGalleryCard(size_t index,float x,float right) const {
    const float width=(right-x-24)/3;
    return Box(x+static_cast<float>(index%3)*(width+12),158+static_cast<float>(index/3)*166,width,152);
}

void Dashboard::LayoutWidgets(float x,float right) {
    auto& doc=widgets_.Document();
    const bool model=widgetItem_<doc.items.size();
    Place(WidgetEnable,Box(x,108,111,34),doc.enabled?L"Disable widgets":L"Enable widgets");
    Place(WidgetLibrary,Box(x+117,108,90,34));
    Place(WidgetGallery,Box(x+213,108,101,34),widgetGallery_?L"Back to editor":L"Skin gallery",widgetGallery_);
    Place(WidgetManager,Box(x+320,108,105,34));
    Place(WidgetFiles,Box(right-101,108,101,34));
    if(widgetGallery_) {
        for(size_t i=0;i<DesktopSkinCount;++i){
            const auto card=WidgetGalleryCard(i,x,right);
            Place(WidgetSkin1+static_cast<int>(i),Box(card.left+9,card.bottom-35,card.right-card.left-18,27));
        }
        const auto import=WidgetGalleryCard(DesktopSkinCount,x,right);
        Place(WidgetImportIni,Box(import.left+9,import.bottom-35,import.right-import.left-18,27));
        return;
    }
    if(!model) return;
    const auto split=std::min(204.f,(right-x)*.34f);
    const auto& item=doc.items[widgetItem_];
    const float field=split-22;
    Place(WidgetSelector,Box(x+11,191,field,34),item.title.c_str());
    Place(WidgetStyle,Box(x+11,236,field,33),(std::wstring(L"Style · ")+WidgetSkinName(item.skin)).c_str());
    Place(WidgetPlacement,Box(x+11,280,field,33));
    Place(WidgetEditDesktop,Box(x+11,324,field,33),widgets_.Editing()?L"Lock desktop":L"Arrange desktop");
    Place(WidgetMode,Box(x+11,368,field,33),widgetAdvanced_?L"Simple editor":L"Advanced editor",widgetAdvanced_);
    if(widgetAdvanced_) {
        Place(WidgetAddElement,Box(x+11,412,field,32));
        const bool element=widgetElement_<item.elements.size();
        if(element) {
            const auto label=std::wstring(L"Layers · ")+std::to_wstring(item.elements.size());
            Place(WidgetElementSelector,Box(x+11,452,field,32),label.c_str());
            Place(WidgetProperties,Box(x+11,492,field,32));
        }
    } else if(widgetElement_<item.elements.size()) Place(WidgetProperties,Box(x+11,412,field,33),L"Widget content");
}

Rect Dashboard::WidgetCanvas() const {
    const float x=RailWidth+32,right=width_-32;
    return Box(x+std::min(204.f,(right-x)*.34f)+27,191,right-x-std::min(204.f,(right-x)*.34f)-43,
               std::max(200.f,std::min(338.f,height_-248)));
}

Rect Dashboard::WidgetPreviewRect(const WidgetItem& item) const {
    const auto viewport=WidgetCanvas();
    const auto factor=std::min((viewport.right-viewport.left-35)/item.w,(viewport.bottom-viewport.top-40)/item.h);
    const float w=item.w*factor,h=item.h*factor;
    return Box((viewport.left+viewport.right-w)/2,(viewport.top+viewport.bottom-h)/2,w,h);
}

void Dashboard::DrawWidgets(float x,float right) {
    const auto& doc=widgets_.Document();
    if(widgetGallery_) {
        for(size_t i=0;i<DesktopSkinCount;++i) {
            const auto card=WidgetGalleryCard(i,x,right);
            Panel(card);
            const auto scene=Box(card.left+9,card.top+9,card.right-card.left-18,83);
            surface_.ColorGradient(scene,9,0x181f32,0x37415b,1,true,35);
            if(i+1<DesktopSkinCount) widgets_.Preview(surface_,Box(scene.left+7,scene.top+5,scene.right-scene.left-14,73),MakeDesktopSkin(i));
            else surface_.Text(L"+",scene,Font::Section,theme_.muted,.7f,DWRITE_TEXT_ALIGNMENT_CENTER);
            surface_.Text(DesktopSkins[i].description,Box(card.left+9,card.top+96,card.right-card.left-18,18),Font::Small,theme_.muted);
        }
        const auto import=WidgetGalleryCard(DesktopSkinCount,x,right);
        Panel(import);
        const auto scene=Box(import.left+9,import.top+9,import.right-import.left-18,83);
        surface_.ColorGradient(scene,9,0x181f32,0x37415b,1,true,35);
        surface_.Text(L".ini",scene,Font::Section,theme_.text,1,DWRITE_TEXT_ALIGNMENT_CENTER);
        surface_.Text(L"Convert a local Rainmeter skin",Box(import.left+9,import.top+96,import.right-import.left-18,18),Font::Small,theme_.muted);
        return;
    }
    if(doc.items.empty()) {
        Panel(Box(x,157,right-x,310));
        surface_.Text(L"Build your desktop layout",Box(x+23,181,right-x-46,46),Font::Section,theme_.text);
        surface_.Text(L"Choose a ready-made skin, add individual widgets or import a Rainmeter skin.",Box(x+23,231,right-x-46,32),Font::Body,theme_.muted);
        return;
    }
    Panel(Box(x,156,right-x,std::max(381.f,std::min(428.f,height_-176))));
    if(widgetItem_>=doc.items.size()) return;
    const auto& item=doc.items[widgetItem_];
    const auto canvas=WidgetCanvas(),target=WidgetPreviewRect(item);
    surface_.Text(L"Visual canvas",Box(canvas.left,161,240,27),Font::Label,theme_.text);
    surface_.Fill(canvas,theme_.rail,13);
    surface_.Outline(canvas,theme_.border,13);
    for(float column=canvas.left+14;column<canvas.right-8;column+=17) {
        for(float row=canvas.top+14;row<canvas.bottom-8;row+=17)
            surface_.Circle({column,row},.7f,theme_.muted,.34f);
    }
    widgets_.Preview(surface_,target,item);
    if(widgetAdvanced_ && widgetElement_<item.elements.size()) {
        const auto& element=item.elements[widgetElement_];
        const auto z=(target.right-target.left)/item.w;
        const auto selection=Box(target.left+element.x*z,target.top+element.y*z,element.w*z,element.h*z);
        surface_.Outline(selection,theme_.accent,3,.95f);
        surface_.Fill(Box(selection.right-5,selection.bottom-5,9,9),theme_.accent,2);
        if(widgetDragging_) {
            surface_.Line({target.left,selection.top},{target.right,selection.top},theme_.accent,.42f);
            surface_.Line({selection.left,target.top},{selection.left,target.bottom},theme_.accent,.42f);
        }
    }
    surface_.Text(widgetAdvanced_?L"Drag an element or its lower-right handle.":L"Switch to Advanced to move and resize elements.",
                  Box(canvas.left,canvas.bottom+8,canvas.right-canvas.left,26),Font::Small,theme_.muted);
}

bool Dashboard::WidgetPointer(UINT message,LPARAM lp) {
    if(widgetGallery_) return false;
    const auto scale=96.f/static_cast<float>(dpi_);
    const Point point{GET_X_LPARAM(lp)*scale,GET_Y_LPARAM(lp)*scale};
    auto& doc=widgets_.Document();
    if(widgetItem_>=doc.items.size()) return false;
    auto& item=doc.items[widgetItem_];
    if(message==WM_LBUTTONDOWN && widgetAdvanced_) {
        const auto target=WidgetPreviewRect(item);
        const auto z=(target.right-target.left)/item.w;
        auto hit=[&](const auto& e) {
            return !e.hidden && point.x>=target.left+e.x*z-4 && point.x<=target.left+(e.x+e.w)*z+4 &&
                point.y>=target.top+e.y*z-4 && point.y<=target.top+(e.y+e.h)*z+4;
        };
        for(size_t i=item.elements.size();i>0;--i) if(hit(item.elements[i-1])) {
            widgetElement_=i-1;
            const auto& e=item.elements[widgetElement_];
            widgetResize_=std::abs(point.x-(target.left+(e.x+e.w)*z))<=9 && std::abs(point.y-(target.top+(e.y+e.h)*z))<=9;
            widgetDragging_=true;widgetPointer_=point;widgetBefore_=item.elements;
            SetCapture(window_);Layout();return true;
        }
    } else if(message==WM_MOUSEMOVE && widgetDragging_ && widgetElement_<item.elements.size()) {
        const auto target=WidgetPreviewRect(item);
        const auto z=(target.right-target.left)/item.w;
        const auto snap=[&](float p){const int step=doc.grid?4:1;return static_cast<int>(std::lround(p/step))*step;};
        const auto dx=snap((point.x-widgetPointer_.x)/z),dy=snap((point.y-widgetPointer_.y)/z);
        const auto& selected=widgetBefore_[widgetElement_];
        for(size_t i=0;i<item.elements.size();++i) {
            if(i!=widgetElement_ && (!selected.group || widgetBefore_[i].group!=selected.group || widgetResize_)) continue;
            auto& e=item.elements[i];const auto& before=widgetBefore_[i];
            if(widgetResize_) {
                e.w=std::clamp(before.w+dx,12,std::max(12,item.w-e.x));
                e.h=std::clamp(before.h+dy,12,std::max(12,item.h-e.y));
            } else {
                e.x=std::clamp(before.x+dx,0,std::max(0,item.w-e.w));
                e.y=std::clamp(before.y+dy,0,std::max(0,item.h-e.h));
            }
        }
        InvalidateRect(window_,nullptr,FALSE);
        return true;
    } else if((message==WM_LBUTTONUP || message==WM_CAPTURECHANGED) && widgetDragging_) {
        widgetDragging_=false;
        if(message==WM_LBUTTONUP) ReleaseCapture();
        CommitWidgets();
        return true;
    }
    return false;
}

void Dashboard::CommitWidgets() {
    surface_.ReleaseLocalImages();
    widgets_.Rebuild();
    SyncIsland();
    if(!widgets_.Save()) notice_=L"Could not save widgets to your Eclipse profile.";
    Layout();
}

void Dashboard::WidgetCommand(int id) {
    auto& doc=widgets_.Document();
    const auto append=[&](WidgetItem item,bool hasPlacement=false){
        if(!hasPlacement) {
            item.x+=static_cast<int>(doc.items.size()%4)*28;
            item.y+=static_cast<int>(doc.items.size()%5)*30;
        }
        widgetItem_=doc.items.size();widgetElement_=0;widgetGallery_=false;
        doc.items.push_back(std::move(item));doc.enabled=true;
    };
    const auto importRainmeter=[&]{
        if(doc.items.size()>=24){notice_=L"A desktop layout can hold 24 widgets.";Layout();return;}
        std::filesystem::path path;
        if(DialogBoxParamW(instance_,MAKEINTRESOURCEW(112),window_,RainmeterImportDialog,reinterpret_cast<LPARAM>(&path))!=IDOK) return;
        RainmeterImport imported;
        if(!ImportRainmeterSkin(path,imported)){notice_=L"This Rainmeter file has no supported layers.";Layout();return;}
        const auto message=std::to_wstring(imported.skin.elements.size())+L" layers imported. "+
            std::to_wstring(imported.skipped)+L" skipped."+(imported.ignoredOptions?L" Some options were ignored.":L"");
        const auto hasPlacement=MatchRainmeterPlacement(path,imported.skin);
        append(std::move(imported.skin),hasPlacement);notice_=message;
        widgetAdvanced_=true;CommitWidgets();
    };
    const auto text=[&](std::wstring& value,const wchar_t* prompt,int limit=2048) {
        WidgetTextEdit edit{prompt,value,limit};
        if(DialogBoxParamW(instance_,MAKEINTRESOURCEW(110),window_,WidgetTextDialog,reinterpret_cast<LPARAM>(&edit))!=IDOK) return false;
        value=std::move(edit.value);return true;
    };
    const auto number=[&](int& value,int low,int high,const wchar_t* prompt) {
        auto valueText=std::to_wstring(value);
        if(!text(valueText,prompt,12)) return;
        wchar_t* end=nullptr;const auto result=wcstol(valueText.c_str(),&end,10);
        if(end!=valueText.c_str() && !*end) value=static_cast<int>(std::clamp<long>(result,low,high));
    };
    if(id==WidgetEnable) {doc.enabled=!doc.enabled;CommitWidgets();return;}
    if(id==WidgetManager) {
        WidgetManagerState state{doc,[&](size_t index,bool enabled){
            widgets_.SetItemEnabled(index,enabled);
            SyncIsland();
            if(!widgets_.Save()) notice_=L"Could not save widgets to your Eclipse profile.";
        }};
        const auto selected=DialogBoxParamW(instance_,MAKEINTRESOURCEW(111),window_,WidgetManagerDialog,reinterpret_cast<LPARAM>(&state));
        if(selected>0 && static_cast<size_t>(selected)<=doc.items.size()) {
            widgetItem_=static_cast<size_t>(selected-1);widgetElement_=0;widgetGallery_=false;
        }
        Layout();return;
    }
    if(id==WidgetGallery) {widgetGallery_=!widgetGallery_;Layout();return;}
    if(id==WidgetImportIni) {importRainmeter();return;}
    if(id>=WidgetSkin1 && id<=WidgetSkin5) {
        if(doc.items.size()>=24){notice_=L"A desktop layout can hold 24 widgets.";Layout();return;}
        append(MakeDesktopSkin(static_cast<size_t>(id-WidgetSkin1)));
        widgetAdvanced_=true;CommitWidgets();return;
    }
    if(id==WidgetMode) {widgetAdvanced_=!widgetAdvanced_;Layout();return;}
    if(id==WidgetEditDesktop) {
        if(!doc.enabled) {doc.enabled=true;CommitWidgets();}
        widgets_.SetEdit(!widgets_.Editing());Layout();return;
    }
    if(id==WidgetLibrary || id==WidgetAddElement) {
        const auto chosen=DialogBoxParamW(instance_,MAKEINTRESOURCEW(109),window_,WidgetCatalogDialog,0);
        if(chosen<=0 || chosen>static_cast<INT_PTR>(WidgetPart::Count)) return;
        auto model=MakeWidget(static_cast<WidgetPart>(chosen-1));
        if(id==WidgetLibrary) {
            if(doc.items.size()>=24){notice_=L"A desktop layout can hold 24 widgets.";Layout();return;}
            append(std::move(model));
        } else if(widgetItem_<doc.items.size()) {
            auto& existing=doc.items[widgetItem_];
            if(existing.elements.size()>=16){notice_=L"A widget can hold 16 elements.";Layout();return;}
            auto& element=model.elements.front();
            element.w=std::min(element.w,existing.w-24);element.h=std::min(element.h,existing.h-29);
            widgetElement_=existing.elements.size();existing.elements.push_back(std::move(element));
        }
        CommitWidgets();return;
    }
    const auto menu=CreatePopupMenu();
    if(!menu) return;
    const auto add=[&](UINT key,const wchar_t* label,bool selected=false){AppendMenuW(menu,MF_STRING|(selected?MF_CHECKED:0),key,label);};
    if(id==WidgetFiles) {
        add(1,L"Import desktop layout");add(2,L"Export desktop layout");
        if(widgetItem_<doc.items.size()) add(3,L"Export selected widget as template");
        add(4,L"Add widget template");add(5,L"Widget Safe Mode");add(6,L"Reset desktop layout");add(7,L"Hardware refresh interval");
        add(8,L"Snap to grid",doc.grid);
        add(9,L"Import Rainmeter skin (.ini)");add(10,L"Add Eclipse skin package (.eclskin)");
        if(widgetItem_<doc.items.size()) add(11,L"Export skin package with images");
        const auto choice=ShellPopup(window_,menu);
        if(choice==5){doc.enabled=false;widgets_.SetEdit(false);CommitWidgets();return;}
        if(choice==6) {
            if(MessageBoxW(window_,L"Remove all widgets from this desktop layout?",L"Reset Widgets",MB_OKCANCEL|MB_ICONQUESTION)!=IDOK) return;
            doc={};widgetItem_=widgetElement_=0;widgets_.SetEdit(false);CommitWidgets();return;
        }
        if(choice==7){number(doc.sampleSeconds,1,30,L"Refresh interval in seconds, from 1 to 30");CommitWidgets();return;}
        if(choice==8){doc.grid=!doc.grid;CommitWidgets();return;}
        if(choice==9){importRainmeter();return;}
        if(choice==10 || choice==11) {
            if(choice!=11 && doc.items.size()>=24){notice_=L"A desktop layout can hold 24 widgets.";Layout();return;}
            const auto path=WidgetFileDialog(window_,choice==11,2);
            if(path.empty()) return;
            if(choice==11) {
                notice_=ExportDesktopSkin(path,doc.items[widgetItem_])?L"Skin package exported.":L"Could not export the skin or its images.";
                Layout();return;
            }
            WidgetItem skin;
            if(!ImportDesktopSkin(path,widgets_.SkinAssetDirectory(),skin)){notice_=L"This skin package or its images are invalid.";Layout();return;}
            append(std::move(skin));notice_=L"Skin package imported.";
            widgetAdvanced_=true;CommitWidgets();return;
        }
        if(choice<1 || choice>4) return;
        const auto path=WidgetFileDialog(window_,choice==2 || choice==3);
        if(path.empty()) return;
        if(choice==2 || choice==3) {
            const auto saved=choice==3?WidgetDocument{false,doc.grid,doc.sampleSeconds,{doc.items[widgetItem_]}}:doc;
            notice_=SaveWidgetFile(path,saved)?L"Widget file exported.":L"Could not export the widget file.";Layout();return;
        }
        WidgetDocument file;
        if(!LoadWidgetFile(path,file) || (choice==4 && file.items.size()+doc.items.size()>24)){
            notice_=L"The file is invalid or exceeds the widget limit.";Layout();return;
        }
        for(auto& imported:file.items) for(auto& element:imported.elements)
            if(element.kind==WidgetPart::Weather) element.content.clear();
        if(choice==1) {
            if(!doc.items.empty() && MessageBoxW(window_,L"Replace the current widgets with this layout?",L"Import Widgets",MB_OKCANCEL|MB_ICONQUESTION)!=IDOK) return;
            file.enabled=doc.enabled;
            doc=std::move(file);widgetItem_=0;
        } else {
            widgetItem_=doc.items.size();
            doc.items.insert(doc.items.end(),std::make_move_iterator(file.items.begin()),std::make_move_iterator(file.items.end()));
        }
        widgetElement_=0;CommitWidgets();return;
    }
    if(widgetItem_>=doc.items.size()){DestroyMenu(menu);return;}
    auto& item=doc.items[widgetItem_];
    if(id==WidgetSelector) {
        for(size_t i=0;i<doc.items.size();++i) add(static_cast<UINT>(100+i),doc.items[i].title.c_str(),i==widgetItem_);
        add(1,L"Rename widget");add(2,L"Duplicate widget");add(3,L"Remove widget");
        const auto choice=ShellPopup(window_,menu);
        if(choice>=100 && choice-100<doc.items.size()){widgetItem_=choice-100;widgetElement_=0;Layout();return;}
        if(choice==1) text(item.title,L"Widget name",80);
        else if(choice==2 && doc.items.size()<24){auto copy=item;copy.x+=20;copy.y+=20;widgetItem_=doc.items.size();doc.items.push_back(std::move(copy));}
        else if(choice==3 && MessageBoxW(window_,L"Remove this widget?",L"Remove Widget",MB_OKCANCEL|MB_ICONQUESTION)==IDOK) {
            doc.items.erase(doc.items.begin()+static_cast<std::ptrdiff_t>(widgetItem_));
            widgetItem_=0;widgetElement_=0;
        } else return;
    } else if(id==WidgetStyle) {
        for(int i=0;i<static_cast<int>(WidgetSkin::Count);++i) add(100+i,WidgetSkinName(static_cast<WidgetSkin>(i)),i==static_cast<int>(item.skin));
        if(widgetAdvanced_) {
            add(1,L"Transparent");add(2,L"Solid");add(3,L"Gradient");add(4,L"Glass");
            add(5,L"Background color");add(6,L"Gradient end color");add(7,L"Accent and border color");add(8,L"Opacity");add(9,L"Corner radius");
        }
        const auto choice=ShellPopup(window_,menu);
        if(choice>=100 && choice<100+static_cast<UINT>(WidgetSkin::Count)) SetWidgetSkin(item,static_cast<WidgetSkin>(choice-100));
        else if(choice>=1 && choice<=4) item.plate=static_cast<WidgetPlate>(choice-1);
        else if(choice>=5 && choice<=7) {
            Color* colors[]{&item.background,&item.end,&item.accent};
            int color=static_cast<int>(*colors[choice-5]);if(!PickShellColor(window_,color)) return;*colors[choice-5]=static_cast<Color>(color);
        } else if(choice==8) number(item.opacity,15,100,L"Background opacity, from 15 to 100");
        else if(choice==9) number(item.radius,0,80,L"Corner radius in DIP");
        else return;
    } else if(id==WidgetPlacement) {
        const auto& displays=atmosphere_.Displays();
        add(100,L"Primary display");
        for(size_t i=0;i<displays.size();++i) add(static_cast<UINT>(101+i),displays[i].label.c_str(),item.monitor==WidgetDisplayKey(displays[i].monitor));
        add(2,L"Allow click-through",item.through);
        add(3,L"Pause rendering during fullscreen",item.fullscreen);add(5,L"Rotation");
        add(6,L"Width");add(7,L"Height");add(8,L"Horizontal offset");add(9,L"Vertical offset");
        const auto choice=ShellPopup(window_,menu);
        if(choice>=100 && choice<=100+displays.size()) item.monitor=choice==100?L"":WidgetDisplayKey(displays[choice-101].monitor);
        else if(choice==2) item.through=!item.through;
        else if(choice==3) item.fullscreen=!item.fullscreen;
        else if(choice==5) number(item.angle,-180,180,L"Rotation in degrees");
        else if(choice==6) number(item.w,80,720,L"Widget width in DIP");
        else if(choice==7) number(item.h,56,640,L"Widget height in DIP");
        else if(choice==8) number(item.x,0,16384,L"Horizontal offset in DIP");
        else if(choice==9) number(item.y,0,16384,L"Vertical offset in DIP");
        else return;
    } else if(id==WidgetElementSelector) {
        for(size_t count=item.elements.size();count>0;--count) {
            const auto i=count-1;
            const auto& layer=item.elements[i];
            auto label=std::wstring(WidgetKindName(layer.kind));
            if(layer.kind==WidgetPart::Text && !layer.content.empty()) label+=L" · "+layer.content.substr(0,30);
            if(layer.hidden) label+=L" (hidden)";
            add(static_cast<UINT>(100+i),label.c_str(),i==widgetElement_);
        }
        const auto choice=ShellPopup(window_,menu);
        if(choice>=100 && choice-100<item.elements.size()) widgetElement_=choice-100;
        Layout();return;
    } else if(id==WidgetProperties && widgetElement_<item.elements.size()) {
        auto& e=item.elements[widgetElement_];
        add(1,L"Content or source");add(2,L"Text size");add(3,L"Text color");
        if(widgetAdvanced_) {
            add(4,L"Font family");add(5,L"Element opacity");add(6,L"Text glow");add(7,L"Cycle alignment");
            add(8,L"Cycle reading display");add(9,L"Assign element group");add(10,L"Hide element",e.hidden);
            add(11,L"Duplicate element");add(12,L"Bring forward");add(13,L"Send backward");add(14,L"Remove element");
            add(15,L"Font weight");
            if(e.kind==WidgetPart::Clock || e.kind==WidgetPart::Date) add(16,L"Time or date format");
            if(e.kind>=WidgetPart::Cpu && e.kind<=WidgetPart::Uptime) add(17,L"Cycle compact reading");
        }
        const auto choice=ShellPopup(window_,menu);
        if(choice==1) {
            const wchar_t* prompt=L"Enter the text to display.";
            if(e.kind==WidgetPart::Image) prompt=L"Enter the full path to a local PNG, JPEG or BMP image.";
            else if(e.kind==WidgetPart::Shortcut) prompt=L"Enter a local application or folder path, or an HTTP or HTTPS URL.";
            else if(e.kind==WidgetPart::Clock || e.kind==WidgetPart::Analog || e.kind==WidgetPart::Date || e.kind==WidgetPart::Calendar)
                prompt=L"Enter Local, UTC or a Windows time-zone key such as India Standard Time.";
            else if(e.kind==WidgetPart::Countdown) prompt=L"Enter the countdown length in seconds.";
            else if(e.kind==WidgetPart::Disk) prompt=L"Enter a local drive path. Leave blank for the Windows drive.";
            else if(e.kind==WidgetPart::Weather) prompt=L"Enter latitude, longitude. Eclipse sends these coordinates to Open-Meteo.";
            auto content=e.content;
            if(!text(content,prompt)) return;
            if(!content.empty() && ((e.kind==WidgetPart::Image && !WidgetImagePath(content)) ||
                (e.kind==WidgetPart::Shortcut && !WidgetLocalPath(content) && !WidgetWebsite(content)) ||
                (e.kind==WidgetPart::Weather && !WidgetWeather::ValidLocation(content)))) {
                notice_=L"Choose a supported local path or website.";Layout();return;
            }
            e.content=std::move(content);
        } else if(choice==2) number(e.size,8,100,L"Text size in DIP");
        else if(choice==3){int color=static_cast<int>(e.color);if(!PickShellColor(window_,color)) return;e.color=static_cast<Color>(color);}
        else if(choice==4) {if(text(e.font,L"Installed font family name",60)) e.fontFile.clear();}
        else if(choice==5) number(e.opacity,10,100,L"Element opacity, from 10 to 100");
        else if(choice==6) number(e.glow,0,100,L"Glow intensity, from 0 to 100");
        else if(choice==7) e.alignment=(e.alignment+1)%3;
        else if(choice==8) e.chart=static_cast<WidgetChart>((static_cast<int>(e.chart)+1)%static_cast<int>(WidgetChart::Count));
        else if(choice==9) number(e.group,0,8,L"Elements with the same group move together. Enter 0 to ungroup.");
        else if(choice==10) e.hidden=!e.hidden;
        else if(choice==11 && item.elements.size()<16){auto copy=e;copy.x+=8;copy.y+=8;widgetElement_=item.elements.size();item.elements.push_back(std::move(copy));}
        else if(choice==12 && widgetElement_+1<item.elements.size()) {std::swap(e,item.elements[widgetElement_+1]);++widgetElement_;}
        else if(choice==13 && widgetElement_>0) {std::swap(e,item.elements[widgetElement_-1]);--widgetElement_;}
        else if(choice==14) {item.elements.erase(item.elements.begin()+static_cast<std::ptrdiff_t>(widgetElement_));widgetElement_=0;}
        else if(choice==15) number(e.weight,100,900,L"Font weight from 100 to 900. Use 400 for regular and 700 for bold.");
        else if(choice==16) text(e.format,L"Windows format, such as HH:mm or dddd, d MMMM. Leave blank for default.",80);
        else if(choice==17) e.readout=static_cast<WidgetReadout>((static_cast<int>(e.readout)+1)%3);
        else return;
    } else {DestroyMenu(menu);return;}
    CommitWidgets();
}
