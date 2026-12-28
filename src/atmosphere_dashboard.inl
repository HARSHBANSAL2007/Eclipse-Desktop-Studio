namespace {
constexpr const wchar_t* Policies[]{L"Always play",L"Pause in fullscreen",L"Pause when maximized",L"Desktop only",L"Manual pause"};
constexpr const wchar_t* Presets[]{L"Local media",L"Cosmic Particles",L"Aurora",L"Fluid Waves",L"Eclipse Horizon",L"Neon Matrix",L"Nebula",
    L"Geometric Flow",L"Minimal Ambient",L"Spectrum Bars",L"Circular Visualizer",L"Bass Particles",L"Audio Waves",L"Ambient Pulses"};
constexpr const wchar_t* Scales[]{L"Fit",L"Fill",L"Stretch",L"Centre",L"Crop"};
constexpr int Rates[]{15,30,60};
AtmosphereVideo SelectedWallpaper(const AtmosphereSettings& settings, std::wstring_view key, bool primary) {
    auto video = settings.Individual(key, primary);
    if (settings.duplicate) {
        video.file = settings.duplicateFile;
        video.preset = settings.duplicatePreset;
    }
    return video;
}
struct DeleteThumbnail { void operator()(HBITMAP image) const { if (image) DeleteObject(image); } };
using Thumbnail = std::unique_ptr<std::remove_pointer_t<HBITMAP>, DeleteThumbnail>;
using WallpaperPreviews=std::vector<std::pair<std::wstring,Thumbnail>>;
struct WallpaperGallery {
    std::vector<AtmosphereSettings::LibraryItem>& items;
    std::wstring current, selected;
    std::future<WallpaperPreviews> thumbnail;
    std::map<std::wstring,int> indices;
    HIMAGELIST images=nullptr;
};

Thumbnail DecodeWallpaperThumbnail(const std::wstring& path, const RECT& bounds) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> converter;
    UINT width = 0, height = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf()))) ||
        FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf())) ||
        FAILED(decoder->GetFrame(0, frame.GetAddressOf())) || FAILED(frame->GetSize(&width, &height)) || !width || !height ||
        FAILED(factory->CreateBitmapScaler(scaler.GetAddressOf())) || FAILED(factory->CreateFormatConverter(converter.GetAddressOf()))) return {};
    const double factor = std::min(static_cast<double>(bounds.right) / width, static_cast<double>(bounds.bottom) / height);
    width = std::max(1u, static_cast<UINT>(width * factor));
    height = std::max(1u, static_cast<UINT>(height * factor));
    if (FAILED(scaler->Initialize(frame.Get(), width, height, WICBitmapInterpolationModeFant)) ||
        FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
        return {};
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = static_cast<LONG>(width);
    info.bmiHeader.biHeight = -static_cast<LONG>(height);
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* pixels = nullptr;
    Thumbnail image(CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels, nullptr, 0));
    if (!image || FAILED(converter->CopyPixels(nullptr, width * 4, width * height * 4, static_cast<BYTE*>(pixels)))) return {};
    return image;
}

Thumbnail LoadWallpaperThumbnail(const std::wstring& path, const RECT& bounds) {
    const auto extension = std::filesystem::path(path).extension();
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return {};
    Thumbnail thumbnail;
    if (_wcsicmp(extension.c_str(), L".mp4")) {
        thumbnail = DecodeWallpaperThumbnail(path, bounds);
    } else {
        HBITMAP bitmap = nullptr;
        Microsoft::WRL::ComPtr<IShellItemImageFactory> factory;
        if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(factory.GetAddressOf()))))
            factory->GetImage({bounds.right, bounds.bottom}, SIIGBF_THUMBNAILONLY, &bitmap);
        if(!bitmap) bitmap=AtmosphereVideoThumbnail(path);
        thumbnail.reset(bitmap);
    }
    CoUninitialize();
    return thumbnail;
}

Thumbnail WallpaperTile(HBITMAP image,int width,int height) {
    const auto screen=GetDC(nullptr);
    if(!screen) return {};
    const auto destination=CreateCompatibleDC(screen);
    Thumbnail result(CreateCompatibleBitmap(screen,width,height));
    ReleaseDC(nullptr,screen);
    if(!destination || !result) {if(destination) DeleteDC(destination);return {};}
    const auto previous=SelectObject(destination,result.get());
    const RECT tile{0,0,width,height};
    FillRect(destination,&tile,GetSysColorBrush(COLOR_3DFACE));
    BITMAP size{};
    if(image && GetObjectW(image,sizeof(size),&size) && size.bmWidth>0 && size.bmHeight>0) {
        if(const auto source=CreateCompatibleDC(destination)) {
            const auto old=SelectObject(source,image);
            const auto factor=std::min(static_cast<double>(width)/size.bmWidth,static_cast<double>(height)/size.bmHeight);
            const int w=std::max(1,static_cast<int>(size.bmWidth*factor)),h=std::max(1,static_cast<int>(size.bmHeight*factor));
            SetStretchBltMode(destination,HALFTONE);
            StretchBlt(destination,(width-w)/2,(height-h)/2,w,h,source,0,0,size.bmWidth,size.bmHeight,SRCCOPY);
            SelectObject(source,old);DeleteDC(source);
        }
    } else {
        auto label=tile;
        SetBkMode(destination,TRANSPARENT);
        SetTextColor(destination,GetSysColor(COLOR_GRAYTEXT));
        DrawTextW(destination,L"Wallpaper",-1,&label,DT_SINGLELINE|DT_CENTER|DT_VCENTER);
    }
    SelectObject(destination,previous);DeleteDC(destination);
    return result;
}

void RefreshWallpaperGrid(HWND window, WallpaperGallery& gallery) {
    const HWND grid=GetDlgItem(window,403);
    const auto selected=ListView_GetNextItem(grid,-1,LVNI_SELECTED);
    std::wstring preserve=gallery.current;
    if(selected>=0) {
        LVITEMW row{};row.mask=LVIF_PARAM;row.iItem=selected;
        if(ListView_GetItem(grid,&row) && static_cast<size_t>(row.lParam)<gallery.items.size())
            preserve=gallery.items[static_cast<size_t>(row.lParam)].path;
    }
    wchar_t query[121]{};
    GetDlgItemTextW(window,401,query,ARRAYSIZE(query));
    CharLowerBuffW(query,static_cast<DWORD>(wcslen(query)));
    const bool favourites=IsDlgButtonChecked(window,402)==BST_CHECKED;
    const auto category=SendDlgItemMessageW(window,405,CB_GETCURSEL,0,0);
    SendMessageW(grid,WM_SETREDRAW,FALSE,0);
    ListView_DeleteAllItems(grid);
    int focus=-1;
    for(size_t i=0;i<gallery.items.size();++i) {
        const auto& entry=gallery.items[i];
        if(favourites && !entry.favourite) continue;
        const auto path=std::filesystem::path(entry.path);
        const auto ext=path.extension().wstring();
        const bool video=!_wcsicmp(ext.c_str(),L".mp4"),gif=!_wcsicmp(ext.c_str(),L".gif");
        if((category==1 && !video) || (category==2 && !gif) || (category==3 && (video || gif))) continue;
        auto label=path.stem().wstring();
        auto lower=label;
        CharLowerBuffW(lower.data(),static_cast<DWORD>(lower.size()));
        if(lower.find(query)==lower.npos) continue;
        if(entry.favourite) label=L"\u2605 "+label;
        const auto thumbnail=gallery.indices.find(entry.path);
        LVITEMW row{};
        row.mask=LVIF_TEXT|LVIF_PARAM|LVIF_IMAGE;
        row.iItem=ListView_GetItemCount(grid);row.pszText=label.data();row.lParam=static_cast<LPARAM>(i);
        row.iImage=thumbnail==gallery.indices.end()?0:thumbnail->second;
        const auto inserted=ListView_InsertItem(grid,&row);
        if(!_wcsicmp(preserve.c_str(),entry.path.c_str())) focus=inserted;
    }
    SendMessageW(grid,WM_SETREDRAW,TRUE,0);
    if(focus<0 && ListView_GetItemCount(grid)) focus=0;
    if(focus>=0) {
        ListView_SetItemState(grid,focus,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
        ListView_EnsureVisible(grid,focus,FALSE);
    }
    InvalidateRect(grid,nullptr,TRUE);
}

int GallerySelection(HWND dialog,const WallpaperGallery& gallery) {
    const auto grid=GetDlgItem(dialog,403);
    LVITEMW row{};
    row.mask=LVIF_PARAM;
    row.iItem=ListView_GetNextItem(grid,-1,LVNI_SELECTED);
    if(row.iItem<0 || !ListView_GetItem(grid,&row) || static_cast<size_t>(row.lParam)>=gallery.items.size()) return -1;
    return static_cast<int>(row.lParam);
}

void UpdateGalleryActions(HWND window,const WallpaperGallery& gallery) {
    const auto index=GallerySelection(window,gallery);
    bool available=false;
    std::wstring description=gallery.items.empty()?L"Import local media in Atmosphere to start your library.":L"Select a wallpaper.";
    if(index>=0) {
        const auto& item=gallery.items[static_cast<size_t>(index)];
        available=AtmosphereMediaAvailable(item.path);
        const bool current=!_wcsicmp(item.path.c_str(),gallery.current.c_str());
        const auto name=std::filesystem::path(item.path).filename().wstring();
        description=name+(!available?L"  ·  File missing or unavailable":current?L"  ·  Assigned to this display":L"");
        SetDlgItemTextW(window,404,item.favourite?L"Remove favourite":L"Add favourite");
    }
    SetDlgItemTextW(window,406,description.c_str());
    EnableWindow(GetDlgItem(window,IDOK),available);
    EnableWindow(GetDlgItem(window,404),index>=0);
    EnableWindow(GetDlgItem(window,407),index>=0);
}

void BeginWallpaperThumbnails(HWND window,WallpaperGallery& gallery) {
    const auto scale=GetDpiForWindow(window);
    const int width=MulDiv(145,static_cast<int>(scale),96),height=MulDiv(82,static_cast<int>(scale),96);
    gallery.images=ImageList_Create(width,height,ILC_COLOR24,1,8);
    if(!gallery.images) return;
    const auto grid=GetDlgItem(window,403);
    ListView_SetImageList(grid,gallery.images,LVSIL_NORMAL);
    ListView_SetIconSpacing(grid,width+MulDiv(18,static_cast<int>(scale),96),height+MulDiv(42,static_cast<int>(scale),96));
    if(const auto placeholder=WallpaperTile(nullptr,width,height)) ImageList_Add(gallery.images,placeholder.get(),nullptr);
    if(gallery.items.empty()) return;
    std::vector<std::wstring> paths;
    paths.reserve(gallery.items.size());
    for(const auto& item:gallery.items) paths.push_back(item.path);
    std::packaged_task<WallpaperPreviews()> task([paths=std::move(paths),width,height] {
        WallpaperPreviews previews;
        for(const auto& path:paths) {
            if(!AtmosphereMediaAvailable(path)) continue;
            auto image=LoadWallpaperThumbnail(path,{0,0,width,height});
            if(image) if(auto tile=WallpaperTile(image.get(),width,height)) previews.emplace_back(path,std::move(tile));
        }
        return previews;
    });
    try {
        auto result=task.get_future();
        std::thread(std::move(task)).detach();
        gallery.thumbnail=std::move(result);
        SetTimer(window,1,120,nullptr);
    } catch(const std::system_error&) {}
}

INT_PTR CALLBACK AtmosphereGalleryDialog(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    if(message==WM_INITDIALOG) {
        SetWindowLongPtrW(window,DWLP_USER,lp);
        auto& gallery=*reinterpret_cast<WallpaperGallery*>(lp);
        SendDlgItemMessageW(window,401,EM_SETLIMITTEXT,120,0);
        for(const auto label:{L"All media",L"Video",L"Animated GIF",L"Image"})
            SendDlgItemMessageW(window,405,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label));
        SendDlgItemMessageW(window,405,CB_SETCURSEL,0,0);
        ListView_SetExtendedListViewStyle(GetDlgItem(window,403),LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
        BeginWallpaperThumbnails(window,gallery);
        RefreshWallpaperGrid(window,gallery);
        UpdateGalleryActions(window,gallery);
        return TRUE;
    }
    const auto gallery=reinterpret_cast<WallpaperGallery*>(GetWindowLongPtrW(window,DWLP_USER));
    if(!gallery) return FALSE;
    if(message==WM_DESTROY) {
        KillTimer(window,1);
        if(gallery->images) {
            ListView_SetImageList(GetDlgItem(window,403),nullptr,LVSIL_NORMAL);
            ImageList_Destroy(gallery->images);
            gallery->images=nullptr;
        }
        return FALSE;
    }
    if(message==WM_TIMER && wp==1) {
        if(gallery->thumbnail.valid() && gallery->thumbnail.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            KillTimer(window,1);
            try {
                for(auto& [path,image]:gallery->thumbnail.get()) {
                    const int index=ImageList_Add(gallery->images,image.get(),nullptr);
                    if(index>=0) gallery->indices.emplace(path,index);
                }
                RefreshWallpaperGrid(window,*gallery);
                UpdateGalleryActions(window,*gallery);
            } catch(const std::exception&) {}
        }
        return TRUE;
    }
    bool apply=false;
    if(message==WM_NOTIFY) {
        const auto& notice=*reinterpret_cast<NMHDR*>(lp);
        if(notice.idFrom!=403) return FALSE;
        if(notice.code==LVN_ITEMCHANGED) {UpdateGalleryActions(window,*gallery);return TRUE;}
        apply=notice.code==NM_DBLCLK;
    } else if(message==WM_COMMAND) {
        const auto id=LOWORD(wp);
        if(id==IDCANCEL) {EndDialog(window,IDCANCEL);return TRUE;}
        apply=id==IDOK;
        if(id==401 || id==402 || id==405) {
            RefreshWallpaperGrid(window,*gallery);
            UpdateGalleryActions(window,*gallery);
            return TRUE;
        }
        if(id==404 || id==407) {
            const int selected=GallerySelection(window,*gallery);
            if(selected<0) return TRUE;
            auto& item=gallery->items[static_cast<size_t>(selected)];
            if(id==404) item.favourite=!item.favourite;
            else {
                ListView_DeleteAllItems(GetDlgItem(window,403));
                gallery->items.erase(gallery->items.begin()+selected);
            }
            RefreshWallpaperGrid(window,*gallery);
            UpdateGalleryActions(window,*gallery);
            return TRUE;
        }
    }
    if(apply) {
        const int selected=GallerySelection(window,*gallery);
        if(selected<0) return TRUE;
        const auto& entry=gallery->items[static_cast<size_t>(selected)];
        if(AtmosphereMediaAvailable(entry.path)) {gallery->selected=entry.path;EndDialog(window,IDOK);}
        else UpdateGalleryActions(window,*gallery);
        return TRUE;
    }
    return FALSE;
}
}

bool Dashboard::CreateAtmosphereButtons() {
    return AddButton(AtmospherePage, L"Atmosphere", ButtonStyle::Navigation, PageIcons[6]) &&
        AddButton(AtmosphereFile, L"Import media", ButtonStyle::Primary) &&
        AddButton(AtmospherePreview, L"Play preview", ButtonStyle::Quiet) &&
        AddButton(AtmosphereToggle, L"Enable wallpaper", ButtonStyle::Primary) &&
        AddButton(AtmospherePause, L"Pause wallpaper", ButtonStyle::Quiet) &&
        AddButton(AtmosphereScale, L"Fill screen", ButtonStyle::Choice) &&
        AddButton(AtmosphereRate, L"30 FPS", ButtonStyle::Choice) &&
        AddButton(AtmosphereMonitor, L"Display", ButtonStyle::Choice) &&
        AddButton(AtmosphereMode, L"Individual", ButtonStyle::Choice) &&
        AddButton(AtmosphereRelease, L"Release after 30 s", ButtonStyle::Choice) &&
        AddButton(AtmosphereClear, L"Clear wallpaper", ButtonStyle::Quiet) &&
        AddButton(AtmospherePolicy, L"Playback policy", ButtonStyle::Choice) &&
        AddButton(AtmospherePresets, L"Presets", ButtonStyle::Choice) &&
        AddButton(AtmosphereTuning, L"Tune", ButtonStyle::Quiet) && AddButton(AtmosphereGallery,L"Library",ButtonStyle::Choice);
}

void Dashboard::ScheduleAtmosphereRotation() {
    KillTimer(window_,11);
    const auto& options=settings_.atmosphere;
    if(options.enabled && options.rotationMinutes && std::count_if(options.library.begin(),options.library.end(),[](const auto& item){return item.favourite;})>1)
        SetTimer(window_,11,options.rotationMinutes*60000,nullptr);
}

void Dashboard::RotateAtmosphere() {
    auto& options=settings_.atmosphere;
    if (!options.enabled || AtmosphereSuspended()) return;
    std::vector<std::wstring_view> favourites;
    for(const auto& item:options.library) if(item.favourite && AtmosphereMediaAvailable(item.path)) favourites.push_back(item.path);
    if(favourites.size()<2) return;
    const auto next=[&](std::wstring& path){
        const auto found=std::find(favourites.begin(),favourites.end(),path);
        if(found!=favourites.end()) path=std::next(found)==favourites.end()?favourites.front():*std::next(found);
    };
    if(options.duplicate) next(options.duplicateFile);
    else for(const auto& screen:atmosphere_.Displays()) {
        auto& video=options.Edit(screen.key,screen.primary);
        if(!video.preset) next(video.file);
    }
    atmosphere_.Apply(options,false);
    Persist();if(page_==Page::Atmosphere) Layout();
}

const AtmosphereDisplay* Dashboard::SelectedAtmosphereDisplay() {
    const auto& displays = atmosphere_.Displays();
    if (settings_.atmosphere.spanning && !displays.empty()) return &displays.front();
    const auto found = std::find_if(displays.begin(), displays.end(), [&](const auto& item) { return item.key == atmosphereDisplay_; });
    if (found != displays.end()) return &*found;
    if (displays.empty()) { atmosphereDisplay_.clear(); return nullptr; }
    atmosphereDisplay_ = displays.front().key;
    return &displays.front();
}

RECT Dashboard::AtmospherePreviewBounds() const {
    const auto pixel = [this](float value) { return static_cast<LONG>(std::lround(value * dpi_ / 96.0f)); };
    return {pixel(RailWidth + 46), pixel(221), pixel(width_ - 46), pixel(408)};
}

void Dashboard::LayoutAtmosphere(float x, float right) {
    const auto& options = settings_.atmosphere;
    const auto* display = SelectedAtmosphereDisplay();
    if (!display) return;
    const auto video = SelectedWallpaper(options, display->key, display->primary);
    const auto& file = video.file;
    Place(AtmosphereMonitor, Box(x + 14, 120, 182, 32), display->label.c_str());
    Place(AtmosphereMode, Box(x + 205, 120, 144, 32), options.spanning ? L"Spanning" : options.duplicate ? L"Duplicated" : L"Individual");
    Place(AtmospherePolicy, Box(x + 358, 120, 165, 32), Policies[video.policy]);
    Place(AtmosphereFile, Box(x + 14, 172, 121, 33));
    Place(AtmospherePresets, Box(x + 143, 172, 147, 33), video.preset ? Presets[video.preset] : L"Choose preset");
    Place(AtmosphereGallery, Box(x + 298, 172, 83, 33));
    if (video.preset || !file.empty()) Place(AtmospherePreview, Box(right - 137, 172, 122, 33),
                                    atmosphere_.Previewing() ? L"Stop preview" : L"Play preview");
    const bool assigned = std::any_of(atmosphere_.Displays().begin(), atmosphere_.Displays().end(), [&](const auto& screen) {
        const auto entry = SelectedWallpaper(options, screen.key, screen.primary);
        return entry.preset || !entry.file.empty();
    });
    if (assigned || options.enabled) {
        Place(AtmosphereToggle, Box(x + 14, 458, 148, 33), options.enabled ? L"Disable wallpaper" : L"Enable wallpaper");
    }
    if (options.enabled && (video.preset || !file.empty())) Place(AtmospherePause, Box(x + 170, 458, 145, 33),
                                                video.paused ? L"Resume display" : L"Pause display");
    if (video.preset || !file.empty()) Place(AtmosphereClear, Box(x + 323, 458, 123, 33));
    const auto scale=std::wstring(L"Scale · ")+Scales[(video.scale?video.scale:video.fill?2:1)-1];
    const auto rate=std::to_wstring(video.fps?Rates[video.fps-1]:video.highFrameRate?60:30)+L" FPS";
    Place(AtmosphereScale, Box(x + 14, 502, 110, 32), scale.c_str());
    Place(AtmosphereRate, Box(x + 132, 502, 85, 32), rate.c_str());
    const auto timeout = options.releaseAfterSeconds ? L"Release after " + std::to_wstring(options.releaseAfterSeconds) + L" s" : L"Keep frames paused";
    Place(AtmosphereRelease, Box(x + 225, 502, 153, 32), timeout.c_str());
    Place(AtmosphereTuning, Box(x + 386, 502, 125, 32), L"Tune wallpaper");
    atmosphere_.ResizePreview(AtmospherePreviewBounds());
}

void Dashboard::DrawAtmosphere(float x, float right) {
    const auto& options = settings_.atmosphere;
    const auto* display = SelectedAtmosphereDisplay();
    if (!display) {
        surface_.Text(L"No active displays were detected", Box(x + 14, 122, right - x - 28, 27), Font::Body, theme_.muted);
        return;
    }
    const auto video = SelectedWallpaper(options, display->key, display->primary);
    const auto& file = video.file;
    Panel(Box(x, 161, right - x, 268));
    const auto name = video.preset ? std::wstring(Presets[video.preset]) : file.empty() ? std::wstring(L"No wallpaper selected") : std::filesystem::path(file).filename().wstring();
    surface_.Text(name, Box(x + 14, 205, right - x - 28, 17), Font::Small, theme_.muted);
    surface_.Fill(Box(x + 14, 221, right - x - 28, 187), theme_.rail, 8);
    if (!atmosphere_.Previewing()) {
        const auto hint = file.empty() && !video.preset ? L"Import local media or choose a preset" : L"Wallpaper preview";
        surface_.Text(hint, Box(x + 29, 296, right - x - 58, 34), Font::Body, theme_.muted, 1, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    surface_.Text(atmosphere_.Status(display->key), Box(x + 15, 429, right - x - 28, 24), Font::Small, theme_.muted);
}

void Dashboard::AtmosphereCommand(int id) {
    auto& options = settings_.atmosphere;
    const auto* display = SelectedAtmosphereDisplay();
    if (!display) return;
    // Dialogs dispatch display changes. Keep the selected key independently of the display list.
    const auto key = display->key;
    const bool primary = display->primary;
    const auto video = SelectedWallpaper(options, key, primary);
    if (id == AtmospherePolicy || id == AtmospherePresets || id == AtmosphereTuning) {
        HMENU menu=CreatePopupMenu();
        if (!menu) return;
        if (id == AtmospherePolicy) for (size_t i=0;i<std::size(Policies);++i) AppendMenuW(menu,MF_STRING,i+1,Policies[i]);
        if (id == AtmospherePresets) {
            AppendMenuW(menu, MF_STRING, 1, Presets[0]);
            for (const bool audio : {false, true}) {
                HMENU group = CreatePopupMenu();
                if (!group) continue;
                for (size_t i = audio ? 9 : 1; i < (audio ? std::size(Presets) : 9); ++i)
                    AppendMenuW(group, MF_STRING | (video.preset == static_cast<int>(i) ? MF_CHECKED : 0), i + 1, Presets[i]);
                if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(group), audio ? L"Audio-reactive" : L"Procedural"))
                    DestroyMenu(group);
            }
        }
        struct Setting { const wchar_t* label; int AtmosphereVideo::*field; int step, max; };
        constexpr Setting tuning[]{ {L"Hue",&AtmosphereVideo::hue,30,359}, {L"Speed",&AtmosphereVideo::speed,25,200},
            {L"Density",&AtmosphereVideo::density,15,100},{L"Glow",&AtmosphereVideo::glow,15,100},
            {L"Intensity",&AtmosphereVideo::intensity,15,100},{L"Mouse interaction",&AtmosphereVideo::mouse,1,1},
            {L"Parallax",&AtmosphereVideo::parallax,15,100},{L"Sensitivity",&AtmosphereVideo::sensitivity,25,300},
            {L"Smoothing",&AtmosphereVideo::smoothing,15,100},{L"Frequency response",&AtmosphereVideo::response,15,100},
            {L"Crop zoom",&AtmosphereVideo::crop,10,100} };
        if (id == AtmosphereTuning) {
            for (size_t i=0;i<std::size(tuning);++i) {
                const auto text=std::wstring(tuning[i].label)+L" · "+std::to_wstring(video.*tuning[i].field);
                HMENU values=CreatePopupMenu();
                if (!values) continue;
                AppendMenuW(values,MF_STRING,20+2*i,L"Increase or toggle");
                AppendMenuW(values,MF_STRING,21+2*i,L"Decrease");
                AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(values),text.c_str());
            }
            AppendMenuW(menu,MF_STRING | (options.batteryPause?MF_CHECKED:0),80,L"Pause in Windows energy saver");
            constexpr unsigned intervals[]{0,1,5,15};
            for (size_t i=0;i<std::size(intervals);++i) {
                const auto label=intervals[i] ? L"Rotate favourites every "+std::to_wstring(intervals[i])+L" min" : L"Rotation off";
                AppendMenuW(menu,MF_STRING | (options.rotationMinutes==intervals[i]?MF_CHECKED:0),81+i,label.c_str());
            }
        }
        RECT p{};GetWindowRect(buttons_[static_cast<size_t>(id-Overview)].window,&p);
        const auto choice=TrackPopupMenu(menu,TPM_RETURNCMD,p.left,p.bottom,0,window_,nullptr);
        DestroyMenu(menu);
        if (!choice) return;
        auto& edit=options.Edit(key,primary);
        if (id==AtmospherePolicy) { edit.policy=static_cast<int>(choice)-1; edit.paused=edit.policy==4; }
        else if (id==AtmospherePresets) {
            (options.duplicate ? options.duplicatePreset : edit.preset) = static_cast<int>(choice) - 1;
            atmosphere_.StopPreview();
        }
        else if(choice==80) options.batteryPause=!options.batteryPause;
        else if(choice>=81 && choice<=84) {
            constexpr unsigned intervals[]{0,1,5,15};options.rotationMinutes=intervals[choice-81];ScheduleAtmosphereRotation();
        }
        else {
            const auto& item=tuning[(choice-20)/2]; auto& value=edit.*item.field;
            value=choice%2?std::max(0,value-item.step):value==item.max?0:std::min(item.max,value+item.step);
        }
        atmosphere_.Apply(options,AtmosphereSuspended());
        atmosphere_.UpdatePreview(SelectedWallpaper(options, key, primary));
        Persist(); Layout(); return;
    }
    if (id == AtmosphereMonitor || id == AtmosphereRelease) {
        HMENU menu = CreatePopupMenu();
        if (!menu) return;
        const auto displays = atmosphere_.Displays();
        constexpr unsigned release[]{0, 5, 15, 30, 60, 120};
        if (id == AtmosphereMonitor) {
            for (size_t i = 0; i < displays.size(); ++i) AppendMenuW(menu, MF_STRING | (displays[i].key == key ? MF_CHECKED : 0),
                                                                      i + 1, displays[i].label.c_str());
        } else for (size_t i = 0; i < std::size(release); ++i) {
            const auto name = release[i] ? std::to_wstring(release[i]) + L" seconds" : L"Never release while paused";
            AppendMenuW(menu, MF_STRING | (release[i] == options.releaseAfterSeconds ? MF_CHECKED : 0), i + 1, name.c_str());
        }
        RECT position{};
        GetWindowRect(buttons_[static_cast<size_t>(id - Overview)].window, &position);
        const auto choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN, position.left, position.bottom, 0, window_, nullptr);
        DestroyMenu(menu);
        if (!choice) return;
        if (id == AtmosphereMonitor) {
            atmosphereDisplay_ = displays[static_cast<size_t>(choice - 1)].key;
            atmosphere_.StopPreview();
            Layout();
            return;
        }
        options.releaseAfterSeconds = release[static_cast<size_t>(choice - 1)];
    }
    if(id==AtmosphereGallery) {
        WallpaperGallery gallery{options.library,video.file,{}, {}, {}};
        if(DialogBoxParamW(instance_,MAKEINTRESOURCEW(105),window_,AtmosphereGalleryDialog,reinterpret_cast<LPARAM>(&gallery))==IDOK) {
            if(options.duplicate) options.duplicateFile=gallery.selected;
            else options.Edit(key,primary).file=gallery.selected;
            (options.duplicate ? options.duplicatePreset : options.Edit(key,primary).preset) = 0;
            options.RememberWallpaper(gallery.selected,true);
            options.enabled=true;
            atmosphere_.StopPreview();
        } else {
            ScheduleAtmosphereRotation();Persist();Layout();return;
        }
    } else if (id == AtmosphereFile) {
        wchar_t file[2049]{};
        OPENFILENAMEW picker{sizeof(picker)};
        picker.hwndOwner = window_;
        picker.lpstrTitle = L"Choose local wallpaper media";
        picker.lpstrFilter = L"Wallpaper media\0*.mp4;*.gif;*.png;*.jpg;*.jpeg;*.bmp\0";
        picker.lpstrFile = file;
        picker.nMaxFile = ARRAYSIZE(file);
        picker.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&picker)) return;
        if (!AtmosphereMediaAvailable(file)) {
            notice_ = L"Choose an accessible local MP4, GIF, PNG, JPEG or BMP file.";
            Layout(); return;
        }
        if (options.duplicate) options.duplicateFile = file;
        else options.Edit(key, primary).file = file;
        (options.duplicate ? options.duplicatePreset : options.Edit(key,primary).preset) = 0;
        options.RememberWallpaper(file,true);
        atmosphere_.StopPreview();
    } else if (id == AtmospherePreview) {
        if (atmosphere_.Previewing()) atmosphere_.StopPreview();
        else {
            if ((!video.file.empty() || video.preset) && !AtmosphereSuspended()) atmosphere_.Preview(video, AtmospherePreviewBounds());
            else notice_ = L"Resume Eclipse modules to play a preview.";
        }
        Layout(); return;
    } else if (id == AtmosphereToggle) {
        options.enabled = !options.enabled;
        if (!options.enabled) atmosphere_.StopPreview();
    } else if (id == AtmosphereMode) {
        if (options.spanning) options.spanning=false;
        else if (options.duplicate) {options.duplicate=false;options.spanning=true;}
        else {
            if (options.duplicateFile.empty() && !options.duplicatePreset) {
                options.duplicateFile = video.file;
                options.duplicatePreset = video.preset;
            }
            options.duplicate=true;
        }
        atmosphere_.StopPreview();
    } else if (id == AtmosphereClear) {
        if (options.duplicate) options.duplicateFile.clear();
        else options.Edit(key, primary).file.clear();
        (options.duplicate ? options.duplicatePreset : options.Edit(key,primary).preset) = 0;
        atmosphere_.StopPreview();
    } else if (id == AtmospherePause) {
        auto& edit=options.Edit(key,primary); edit.paused=!video.paused;if (!edit.paused && edit.policy==4) edit.policy=1;
    } else if (id == AtmosphereScale) options.Edit(key, primary).scale = (video.scale ? video.scale : video.fill ? 2 : 1)%5+1;
    else if (id == AtmosphereRate) options.Edit(key, primary).fps = (video.fps ? video.fps : video.highFrameRate ? 3 : 2)%3+1;
    atmosphere_.Apply(options, AtmosphereSuspended());
    ScheduleAtmosphereRotation();
    if (id == AtmosphereScale || id == AtmosphereRate) atmosphere_.UpdatePreview(SelectedWallpaper(options, key, primary));
    Persist();
    Layout();
}
