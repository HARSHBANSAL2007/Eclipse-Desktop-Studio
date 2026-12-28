enum class LyricsControl { Cycle, Step, Color, Select, Font };
struct LyricsRow { const wchar_t* label; size_t option; int step; const wchar_t* unit; LyricsControl control; };
using LC = LyricsControl;
constexpr LyricsRow LyricsPlacementRows[]{
    {L"Monitor", 1, 1, L"", LC::Cycle}, {L"Horizontal position", 2, 5, L"%", LC::Step},
    {L"Vertical position", 3, 5, L"%", LC::Step}, {L"Mouse input", 18, 1, L"", LC::Cycle},
    {L"When to show", 19, 1, L"", LC::Cycle}, {L"Hide while paused", 41, 1, L"", LC::Cycle},
};
constexpr LyricsRow LyricsDisplayRows[]{
    {L"Lyrics width", 40, 1, L"%", LC::Step}, {L"Frame rate", 42, 1, L" fps", LC::Cycle},
};
constexpr LyricsRow LyricsTypeRows[]{
    {L"Eclipse layout", 4, 1, L"", LC::Cycle}, {L"Font family", 5, 1, L"", LC::Font},
    {L"Font size", 6, 2, L" dip", LC::Step}, {L"Weight", 7, 1, L"", LC::Cycle},
    {L"Alignment", 8, 1, L"", LC::Cycle}, {L"Capital letters", 23, 1, L"", LC::Cycle},
};
constexpr LyricsRow LyricsEffectsRows[]{
    {L"Colour scheme", 22, 1, L"", LC::Select}, {L"Accent source", 11, 1, L"", LC::Cycle},
    {L"Lines between words", 24, 1, L"", LC::Cycle}, {L"Sparkles", 25, 1, L"", LC::Cycle},
    {L"Song card", 26, 1, L"", LC::Cycle}, {L"Album artwork blur", 14, 1, L"", LC::Cycle},
};
constexpr LyricsRow LyricsColorRows[]{
    {L"Sung words", 9, 1, L"", LC::Color}, {L"Current word", 27, 1, L"", LC::Color},
    {L"Upcoming words", 28, 1, L"", LC::Color}, {L"Accent", 10, 1, L"", LC::Color},
    {L"Glow colour", 29, 1, L"", LC::Color},
};
constexpr LyricsRow LyricsFineRows[]{
    {L"Text opacity", 12, 5, L"%", LC::Step}, {L"Glow intensity", 13, 5, L"%", LC::Step},
    {L"Text shadow", 43, 5, L"%", LC::Step}, {L"Line spacing", 44, 5, L"%", LC::Step},
    {L"Letter spacing", 45, 1, L" px", LC::Step}, {L"Plate opacity", 39, 5, L"%", LC::Step},
};
constexpr LyricsRow LyricsSyncRows[]{
    {L"Line transition", 15, 1, L"", LC::Cycle}, {L"Animation duration", 16, 40, L" ms", LC::Step},
    {L"Timing correction", 17, 10, L" ms", LC::Step}, {L"Current line in Island", 20, 1, L"", LC::Cycle},
    {L"Ignore browsers", 50, 1, L"", LC::Cycle},
    {L"Hide after pausing", 51, 500, L" ms", LC::Step},
};

INT_PTR CALLBACK LyricsSourcesDialog(HWND dialog,UINT message,WPARAM wp,LPARAM lp) {
    if(message==WM_INITDIALOG) {
        SetWindowLongPtrW(dialog,DWLP_USER,lp);
        const auto& settings=*reinterpret_cast<const Settings::Lyrics*>(lp);
        SendDlgItemMessageW(dialog,401,EM_SETLIMITTEXT,2048,0);
        SendDlgItemMessageW(dialog,402,EM_SETLIMITTEXT,2048,0);
        SetDlgItemTextW(dialog,401,settings.musicAllow.c_str());
        SetDlgItemTextW(dialog,402,settings.musicBlock.c_str());
        return TRUE;
    }
    if(message!=WM_COMMAND) return FALSE;
    if(LOWORD(wp)==IDCANCEL) {EndDialog(dialog,IDCANCEL);return TRUE;}
    if(LOWORD(wp)!=IDOK) return FALSE;
    auto& settings=*reinterpret_cast<Settings::Lyrics*>(GetWindowLongPtrW(dialog,DWLP_USER));
    wchar_t text[2049]{};
    GetDlgItemTextW(dialog,401,text,ARRAYSIZE(text));settings.musicAllow=text;
    GetDlgItemTextW(dialog,402,text,ARRAYSIZE(text));settings.musicBlock=text;
    EndDialog(dialog,IDOK);
    return TRUE;
}
constexpr LyricsRow LyricsLookRows[]{
    {L"Lyric Overlay style", 21, 1, L"", LC::Select}, {L"Colour scheme", 22, 1, L"", LC::Select},
    {L"Uppercase", 23, 1, L"", LC::Cycle}, {L"Constellation links", 24, 1, L"", LC::Cycle},
    {L"Sparkles", 25, 1, L"", LC::Cycle}, {L"Song card", 26, 1, L"", LC::Cycle},
};
constexpr LyricsRow LyricsFrameRows[]{
    {L"Screen border", 36, 1, L"", LC::Cycle}, {L"Thickness", 37, 10, L"%", LC::Step},
    {L"Brightness", 38, 5, L"%", LC::Step}, {L"Opacity", 46, 5, L"%", LC::Step},
    {L"Corner radius", 47, 2, L" px", LC::Step},
};
constexpr LyricsRow LyricsBorderRows[]{
    {L"Border colour 1", 32, 1, L"", LC::Color}, {L"Border colour 2", 33, 1, L"", LC::Color},
};
constexpr LyricsRow LyricsBackgroundRows[]{
    {L"Background", 34, 1, L"", LC::Cycle}, {L"Colour 1", 30, 1, L"", LC::Color},
    {L"Colour 2", 31, 1, L"", LC::Color}, {L"Strength", 35, 5, L"%", LC::Step},
    {L"Gradient direction", 48, 5, L"°", LC::Step}, {L"Gradient intensity", 49, 5, L"%", LC::Step},
};
constexpr int LyricsPageControls[]{LyricsPlacement, LyricsType, LyricsEffects, LyricsSync, LyricsFiles, LyricsLooks, LyricsFrame};
constexpr const wchar_t* StyleCardDescriptions[]{
    L"Words become stars joined by lines", L"Colour sweeps through each word, a ball hops along",
    L"Words pop up around the screen and drift", L"The line rides a ribbon of light", L"A rolling list, like a lyrics app",
    L"Caption bar, typed out word by word", L"Light type, one hairline, nothing else", L"Lyrics on a pane of frosted glass",
    L"Neon tubes that flicker on as they're sung", L"Typed letter by letter behind a caret", L"Equaliser bars kick with every word",
    L"Wide, slow, widescreen title type", L"The display of an old hi-fi deck", L"Words punch in at different sizes",
    L"Lines glide sideways along a horizon", L"One word in the spotlight, the rest recede",
};
static_assert(std::size(StyleCardDescriptions) == LyricsStyleLast - LyricsStyleFirst + 1);

std::span<const LyricsRow> LyricsRows(int group) {
    switch (group) {
    case 0: return LyricsPlacementRows;
    case 1: return LyricsTypeRows;
    case 2: return LyricsEffectsRows;
    case 3: return LyricsSyncRows;
    case 7: return LyricsLookRows;
    case 6: return LyricsFrameRows;
    case 8: return LyricsColorRows;
    case 9: return LyricsFineRows;
    case 10: return LyricsBorderRows;
    case 11: return LyricsBackgroundRows;
    case 12: return LyricsDisplayRows;
    default: return {};
    }
}

std::wstring LyricsValue(const Settings::Lyrics& settings, const LyricsRow& row) {
    const auto value = settings.*LyricsOptions[row.option].field;
    constexpr const wchar_t* modes[]{L"Cinematic", L"Three-line scroll", L"Karaoke"};
    constexpr const wchar_t* weights[]{L"Regular", L"Semibold", L"Bold"};
    constexpr const wchar_t* alignments[]{L"Left", L"Center", L"Right"};
    switch (row.option) {
    case 1:
        if (!value) return L"Primary display";
        for (const auto& display : IslandDisplays()) if (display.id == value) return display.label;
        return L"Disconnected · using primary";
    case 4: return modes[value];
    case 5: return LyricFont(settings);
    case 7: return weights[value];
    case 8: return alignments[value];
    case 9: case 10: case 27: case 28: case 29: case 30: case 31: case 32: case 33: {
        wchar_t rgb[8]{};
        swprintf_s(rgb, L"#%06X", static_cast<unsigned>(value));
        return rgb;
    }
    case 11: return value ? L"Album art or theme" : L"Custom color";
    case 14: return value ? L"Blurred album art" : L"Transparent";
    case 15: return LyricTransitionNames[value];
    case 18: return value ? L"Click-through" : L"Drag to position";
    case 19: return value == 2 ? L"Only on desktop" : value == 1 ? L"Hide in fullscreen" : L"Always on top";
    case 20: return value ? L"Show in expanded media" : L"Off";
    case 21: return LyricStyleNames[value];
    case 22: return LyricPaletteName(value);
    case 23: case 24: case 25: case 26: case 41: case 50: return value ? L"On" : L"Off";
    case 34: return LyricBackgroundNames[value];
    case 36: return LyricBorderNames[value];
    default: return std::to_wstring(value) + row.unit;
    }
}

bool Dashboard::CreateLyricsButtons() {
    constexpr const wchar_t* labels[]{L"Display", L"Type", L"Appearance", L"Sync", L"Library", L"Styles", L"Frame"};
    for (size_t index = 0; index < std::size(labels); ++index) {
        if (!AddButton(LyricsPageControls[index], labels[index], ButtonStyle::Choice)) return false;
    }
    for (int id = LyricsRowStart; id <= LyricsRowLast; ++id) if (!AddButton(id, L"Change", ButtonStyle::Quiet)) return false;
    for (int id = LyricsStyleFirst; id <= LyricsStyleLast; ++id) {
        if (!AddButton(id, LyricStyleNames[id - LyricsStyleFirst + 1], ButtonStyle::LyricCard)) return false;
    }
    return AddButton(LyricsPage, L"Lyrics", ButtonStyle::Navigation, PageIcons[5]) &&
        AddButton(LyricsToggle, L"Enable lyrics", ButtonStyle::Primary) &&
        AddButton(LyricsDefaults, L"Restore defaults", ButtonStyle::Quiet) &&
        AddButton(LyricsImport, L"Import timed lyrics", ButtonStyle::Primary) &&
        AddButton(LyricsPrev, L"Previous", ButtonStyle::Quiet) &&
        AddButton(LyricsNext, L"Next", ButtonStyle::Quiet) &&
        AddButton(LyricsEdit, L"Edit match", ButtonStyle::Quiet) &&
        AddButton(LyricsRemove, L"Remove link", ButtonStyle::Quiet) &&
        AddButton(LyricsReload, L"Reload current track", ButtonStyle::Quiet) &&
        AddButton(LyricsFolder, L"Choose lyrics folder", ButtonStyle::Primary) &&
        AddButton(LyricsClearFolder, L"Disconnect folder", ButtonStyle::Quiet) &&
        AddButton(LyricsImportLook, L"Import Lyric Overlay look", ButtonStyle::Quiet) &&
        AddButton(LyricsLookOptions, L"Style options", ButtonStyle::Quiet) &&
        AddButton(LyricsCardUp, L"Previous row", ButtonStyle::Quiet) && AddButton(LyricsCardDown, L"Next row", ButtonStyle::Quiet) &&
        AddButton(LyricsDesktopPreview, L"Preview on screen", ButtonStyle::Primary) &&
        AddButton(LyricsColors, L"Word colours", ButtonStyle::Choice) && AddButton(LyricsFineType, L"Fine tuning", ButtonStyle::Choice) &&
        AddButton(LyricsBorder, L"Border colours", ButtonStyle::Choice) && AddButton(LyricsBackground, L"Background", ButtonStyle::Choice) &&
        AddButton(LyricsDisplay, L"Width and frame rate", ButtonStyle::Choice) &&
        AddButton(LyricsSources,L"Music sources",ButtonStyle::Choice);
}

void Dashboard::LayoutLyrics(float x, float right) {
    Place(LyricsToggle, Box(right - 165, 113, 149, 32), settings_.lyrics.enabled ? L"Disable lyrics" : L"Enable lyrics");
    Place(LyricsDesktopPreview, Box(right - 165, 151, 149, 32), lyricsDemo_ ? L"Stop preview" : L"Preview on screen");
    Place(LyricsDefaults, Box(right - 153, 524, 137, 32));
    const auto tabWidth = std::min(112.0f, (right - x - 36) / 7);
    const int parent = lyricsGroup_ == 7 ? 5 : lyricsGroup_ == 8 || lyricsGroup_ == 9 ? 2 :
                       lyricsGroup_ == 10 || lyricsGroup_ == 11 ? 6 : lyricsGroup_ == 12 ? 0 : lyricsGroup_;
    for (size_t index = 0; index < std::size(LyricsPageControls); ++index) {
        Place(LyricsPageControls[index], Box(x + static_cast<float>(index) * (tabWidth + 6), 211, tabWidth, 32),
              nullptr, index == static_cast<size_t>(parent));
    }
    if (lyricsGroup_ == 5) {
        const float gridTop = 261, cardHeight = 156, pitch = 170;
        lyricCardRowsVisible_ = std::clamp(static_cast<int>((height_ - gridTop - 46 + 14) / pitch), 1, 4);
        lyricCardRow_ = std::clamp(lyricCardRow_, 0, 4 - lyricCardRowsVisible_);
        const float width = (right - x - 36) / 4;
        for (int row = 0; row < lyricCardRowsVisible_; ++row) {
            for (int col = 0; col < 4; ++col) {
                const int index = (row + lyricCardRow_) * 4 + col;
                Place(LyricsStyleFirst + index, Box(x + static_cast<float>(col) * (width + 12), gridTop + static_cast<float>(row) * pitch,
                                                    width, cardHeight), nullptr, settings_.lyrics.style == index + 1);
            }
        }
        const float bottom = height_ - 41;
        Place(LyricsImportLook, Box(x, bottom, 167, 30));
        Place(LyricsLookOptions, Box(x + 175, bottom, 104, 30));
        if (lyricCardRow_ > 0) Place(LyricsCardUp, Box(right - 196, bottom, 111, 30));
        if (lyricCardRow_ + lyricCardRowsVisible_ < 4) Place(LyricsCardDown, Box(right - 77, bottom, 77, 30));
        ShowWindow(buttons_[static_cast<size_t>(LyricsDefaults - Overview)].window, SW_HIDE);
        buttons_[static_cast<size_t>(LyricsDefaults - Overview)].shown = false;
        return;
    }
    if (lyricsGroup_ == 4) {
        Place(LyricsImport, Box(x + 15, 271, 162, 31));
        Place(LyricsReload, Box(x + 185, 271, 167, 31));
        Place(LyricsFolder, Box(x + 15, 471, 161, 31));
        if (!lyricsLibrary_.Folder().empty()) Place(LyricsClearFolder, Box(x + 184, 471, 148, 31));
        const size_t count = lyricsLibrary_.Entries().size();
        if (!count) return;
        if (lyricsSelection_ > 0) Place(LyricsPrev, Box(x + 15, 418, 83, 30));
        if (lyricsSelection_ + 1 < count) Place(LyricsNext, Box(x + 104, 418, 70, 30));
        Place(LyricsEdit, Box(right - 223, 418, 95, 30));
        Place(LyricsRemove, Box(right - 121, 418, 105, 30));
        return;
    }
    const auto rows = LyricsRows(lyricsGroup_);
    for (size_t index = 0; index < rows.size(); ++index) {
        const auto y = 264.0f + static_cast<float>(index) * 41;
        const int id = LyricsRowStart + static_cast<int>(index) * 2;
        if (rows[index].control == LC::Step) {
            Place(id, Box(right - 131, y, 54, 29), L"Less");
            Place(id + 1, Box(right - 71, y, 54, 29), L"More");
        } else Place(id, Box(right - 134, y, 117, 29), rows[index].control == LC::Color ? L"Choose color" :
                     rows[index].control == LC::Select || rows[index].control == LC::Font ? L"Choose" : L"Change");
    }
    if (lyricsGroup_ == 7) Place(LyricsImportLook, Box(x + 14, 523, 200, 32));
    if (lyricsGroup_ == 3) Place(LyricsSources,Box(x+14,524,150,32));
    if (parent == 0) Place(LyricsDisplay, Box(x + 14, 524, 159, 32), nullptr, lyricsGroup_ == 12);
    if (parent == 2) {
        Place(LyricsColors, Box(x + 14, 524, 117, 32), nullptr, lyricsGroup_ == 8);
        Place(LyricsFineType, Box(x + 139, 524, 107, 32), nullptr, lyricsGroup_ == 9);
    }
    if (parent == 6) {
        Place(LyricsBorder, Box(x + 14, 524, 126, 32), nullptr, lyricsGroup_ == 10);
        Place(LyricsBackground, Box(x + 148, 524, 115, 32), nullptr, lyricsGroup_ == 11);
    }
}

void Dashboard::StopCardPreview() {
    KillTimer(window_, LyricsCardTimer);
    if (lyricCardPlaying_) InvalidateRect(buttons_[static_cast<size_t>(lyricCardPlaying_ - Overview)].window, nullptr, FALSE);
    lyricCardHover_ = lyricCardPlaying_ = 0;
    lyricCardStart_ = 0;
}

void Dashboard::UpdateCardPreview() {
    const auto candidate = lyricCardHover_ ? lyricCardHover_ : LyricsStyleFirst + std::max(0, settings_.lyrics.style - 1);
    const bool show = page_ == Page::Lyrics && MotionAllowed() && IsWindowVisible(window_) && !IsIconic(window_);
    if (!show) { StopCardPreview(); return; }
    if (lyricsGroup_ != 5) {
        if (lyricsGroup_ == 4 || !settings_.lyrics.style) { StopCardPreview(); return; }
        if (!lyricCardStart_ || lyricCardPlaying_) {
            StopCardPreview();
            if (SetTimer(window_, LyricsCardTimer, 66, nullptr)) lyricCardStart_ = GetTickCount64();
        }
        return;
    }
    if (!buttons_[static_cast<size_t>(candidate - Overview)].shown) { StopCardPreview(); return; }
    if (lyricCardPlaying_ == candidate) return;
    if (lyricCardPlaying_) InvalidateRect(buttons_[static_cast<size_t>(lyricCardPlaying_ - Overview)].window, nullptr, FALSE);
    lyricCardPlaying_ = candidate;
    lyricCardStart_ = GetTickCount64();
    if (!SetTimer(window_, LyricsCardTimer, 33, nullptr)) lyricCardPlaying_ = 0;
}

void Dashboard::DrawLyricsCard(const DRAWITEMSTRUCT& item) {
    const int id = static_cast<int>(item.CtlID);
    const auto& button = buttons_[item.CtlID - Overview];
    const auto index = static_cast<size_t>(id - LyricsStyleFirst);
    const float scale = 96.0f / static_cast<float>(dpi_);
    const float w = static_cast<float>(item.rcItem.right - item.rcItem.left) * scale;
    const float h = static_cast<float>(item.rcItem.bottom - item.rcItem.top) * scale;
    const auto preferred = theme_.highContrast ? theme_.text : 0xa78bfa;
    if (!cardSurface_.Begin(item.hDC, item.rcItem, dpi_, theme_.background)) return;
    const auto box = Box(1, 1, w - 2, h - 2);
    const auto panel = theme_.highContrast ? theme_.panel : button.selected ? 0x231d36 : 0x17171b;
    cardSurface_.Fill(box, panel, 12);
    const Rect picture{2, 2, w - 2, h - 51};
    cardSurface_.ColorGradient(picture, 11, 0x161e2e, 0x272238, 1, true);
    const int64_t time = lyricCardPlaying_ == id ? static_cast<int64_t>((GetTickCount64() - lyricCardStart_) % 6900) : 3250;
    const auto& cue = time < 4000 ? PreviewCue(false) : PreviewCue(true);
    const auto localTime = time < 4000 ? time : time - 4000;
    auto visual = settings_.lyrics;
    visual.style = static_cast<int>(index) + 1;
    visual.size = std::clamp(static_cast<int>(static_cast<float>(visual.size) * (w - 10) / 680.0f), 12, 18);
    const auto accent = visual.automaticAccent ? theme_.accent : static_cast<Color>(visual.accent);
    cardSurface_.Clip(picture);
    const float arrive = lyricCardPlaying_ == id ? std::min(1.0f, static_cast<float>(localTime) / 350) : 1;
    DrawStandaloneStyle(cardSurface_, {picture.left + 7, picture.top + 3, picture.right - 7, picture.bottom - 4}, visual,
                        {cue, localTime, arrive, static_cast<float>(time) / 1000, accent,
                         L"your music painted right across the screen", L"pick a style and pick a colour", L"Preview", time, 6900});
    cardSurface_.Unclip();
    const auto text = theme_.highContrast ? theme_.text : 0xf0eff4;
    const auto muted = theme_.highContrast ? theme_.text : 0xa09fad;
    cardSurface_.Text(LyricStyleNames[index + 1], {13, h - 45, w - 11, h - 26}, Font::Label, text);
    cardSurface_.Text(StyleCardDescriptions[index], {13, h - 26, w - 11, h - 7}, Font::BrimTime, muted);
    cardSurface_.Outline(box, button.selected ? preferred : button.hover ? 0x383842 : 0x26262d, 12);
    if (button.selected) {
        cardSurface_.Outline({2, 2, w - 2, h - 2}, preferred, 11, 0.87f);
        cardSurface_.Circle({w - 15, 16}, 9, preferred);
        cardSurface_.Text(L"\uE73E", Box(w - 23, 8, 16, 16), Font::Symbol, 0x231d36, 1, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    if (item.itemState & ODS_FOCUS) cardSurface_.Outline({4, 4, w - 4, h - 4}, text, 9, 0.75f);
    cardSurface_.End();
}

void Dashboard::DrawLyrics(float x, float right) {
    const auto width = right - x;
    Panel(Box(x, 106, width, 91));
    surface_.Fill(Box(x + 13, 114, width - 182, 74), 0x171b25, 10);
    const int64_t time = lyricCardStart_ && lyricsGroup_ != 5 ? static_cast<int64_t>((GetTickCount64() - lyricCardStart_) % 6900) : 3999;
    DrawLyricsPreview(surface_, Box(x + 13, 114, width - 182, 54), settings_.lyrics, theme_.accent, lyrics_.PreviewLine(), time);
    surface_.Text(lyricsDemo_ ? L"Playing a silent timed preview" : paused_ ? L"Desktop modules paused" :
                  !settings_.lyrics.enabled ? L"Overlay disabled" : lyrics_.Status(),
                  Box(x + 23, 166, width - 200, 22), Font::Small, 0xb6bfd1);
    if (lyricsGroup_ == 5) return;
    if (lyricsGroup_ == 4) {
        Panel(Box(x, 256, width, 208));
        const auto& entries = lyricsLibrary_.Entries();
        if (entries.empty()) {
            surface_.Text(L"No local files linked", Box(x + 15, 325, width - 30, 31), Font::Section, theme_.text);
            surface_.Text(L"Import LRC, enhanced LRC, SRT, WebVTT, or timestamped text.", Box(x + 15, 365, width - 30, 29),
                          Font::Body, theme_.muted);
        } else {
            const auto& link = entries[lyricsSelection_];
            surface_.Text(link.title, Box(x + 15, 313, width - 30, 35), Font::Section, theme_.text);
            surface_.Text(link.artist.empty() ? L"Match any artist" : link.artist, Box(x + 15, 350, width - 30, 24), Font::Label, theme_.muted);
            surface_.Text(link.file.filename().wstring(), Box(x + 15, 377, width - 134, 24), Font::Small, theme_.muted);
            const auto index = std::to_wstring(lyricsSelection_ + 1) + L" / " + std::to_wstring(entries.size());
            surface_.Text(index, Box(right - 113, 377, 96, 24), Font::Small, theme_.muted, 1, DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
        const auto& folder = lyricsLibrary_.Folder();
        const auto caption = folder.empty() ? L"Connect a folder for automatic matching" : folder.wstring();
        surface_.Text(caption, Box(x + 16, 505, width - 177, 25), Font::Small, theme_.muted);
        return;
    }
    const auto rows = LyricsRows(lyricsGroup_);
    Panel(Box(x, 256, width, 12 + static_cast<float>(rows.size()) * 41));
    for (size_t index = 0; index < rows.size(); ++index) {
        const auto& row = rows[index];
        const auto y = 264.0f + static_cast<float>(index) * 41;
        surface_.Text(row.label, Box(x + 15, y, 162, 29), Font::Label, theme_.text);
        if (row.control == LC::Color) {
            const auto paint = static_cast<Color>(settings_.lyrics.*LyricsOptions[row.option].field);
            surface_.Fill(Box(x + 178, y + 6, 17, 17), paint, 4);
        }
        const auto start = x + (row.control == LC::Color ? 204 : 178);
        surface_.Text(LyricsValue(settings_.lyrics, row), {start, y, right - 143, y + 29}, Font::Body, theme_.muted);
        if (index + 1 < rows.size()) surface_.Line({x + 15, y + 35}, {right - 15, y + 35}, theme_.border);
    }
    if (lyricsGroup_ == 3) {
        surface_.Text(L"Positive correction makes lyrics appear earlier.", Box(x + 14, 473, width - 27, 27), Font::Small, theme_.muted);
    }
}

void Dashboard::LyricsCommand(int id) {
    if (id >= LyricsColors && id <= LyricsDisplay) {
        lyricsGroup_ = 8 + id - LyricsColors;
        Layout(); return;
    }
    if (id == LyricsDesktopPreview) {
        if (lyricsDemo_) {
            lyricsDemo_ = false;
            lyrics_.EndPreview();
            SyncIsland();
        } else if (paused_ || sessionLocked_ || settings_.island.gaming) {
            notice_ = L"Resume desktop modules or exit Gaming Mode to preview lyrics.";
        } else {
            lyricsDemo_ = true;
            if (SyncIsland() && lyrics_.StartPreview()) notice_.clear();
            else {
                lyricsDemo_ = false;
                SyncIsland();
                notice_ = L"Lyrics preview is hidden by the current fullscreen setting.";
            }
        }
        Layout(); return;
    }
    if (id == LyricsCardUp || id == LyricsCardDown) {
        StopCardPreview();
        lyricCardRow_ = std::clamp(lyricCardRow_ + (id == LyricsCardUp ? -1 : 1), 0, 4 - lyricCardRowsVisible_);
        Layout(); return;
    }
    if (id >= LyricsStyleFirst && id <= LyricsStyleLast) {
        auto& look = settings_.lyrics;
        const auto previous = look;
        look.style = id - LyricsStyleFirst + 1;
        if (!look.scheme && look.automaticAccent) ApplyLyricPalette(look, 1);
        if (SyncIsland()) Persist(); else { look = previous; SyncIsland(); }
        Layout(); return;
    }
    if (id >= LyricsPlacement && id <= LyricsFiles) {
        StopCardPreview();
        lyricsGroup_ = id - LyricsPlacement;
        Layout();
        return;
    }
    if (id == LyricsLooks || id == LyricsFrame || id == LyricsLookOptions) {
        StopCardPreview();
        lyricsGroup_ = id == LyricsLooks ? 5 : id == LyricsFrame ? 6 : 7;
        if (id == LyricsLooks && settings_.lyrics.style > 0) lyricCardRow_ = (settings_.lyrics.style - 1) / 4;
        Layout(); return;
    }
    if (id == LyricsFolder || id == LyricsClearFolder) {
        const auto folder = id == LyricsFolder ? PickLyricsFolder(window_, lyricsLibrary_.Folder()) : std::filesystem::path{};
        if (id == LyricsFolder && folder.empty()) return;
        if (lyricsLibrary_.SetFolder(folder)) {
            lyrics_.MediaUpdated(media_.MusicSnapshot(), true);
            notice_ = folder.empty() ? L"Automatic lyrics folder disconnected." : L"Automatic matching is on for this folder.";
        } else notice_ = L"Choose an accessible folder on a local drive.";
        Layout();
        return;
    }
    if (id == LyricsImportLook) {
        if (ImportLyricAppearance(window_, settings_.lyrics)) { SyncIsland(); Persist(); notice_ = L"Lyric Overlay appearance applied."; }
        Layout();
        return;
    }
    if (id >= LyricsImport && id <= LyricsReload) {
        const auto& links = lyricsLibrary_.Entries();
        if (id == LyricsNext || id == LyricsPrev) {
            if (id == LyricsNext && lyricsSelection_ + 1 < links.size()) ++lyricsSelection_;
            else if (id == LyricsPrev && lyricsSelection_) --lyricsSelection_;
        } else if (id == LyricsImport) {
            LyricsLibrary::Entry entry;
            entry.file = PickLyrics(window_);
            if (entry.file.empty()) return;
            entry.cache = ReadTimedLyrics(entry.file);
            if (!entry.cache) { notice_ = L"No supported timestamps were found in that local file."; Layout(); return; }
            std::error_code error;
            entry.modified = std::filesystem::last_write_time(entry.file, error);
            auto stem = entry.file.stem().wstring();
            const auto split = stem.find(L" - ");
            const auto track = media_.MusicSnapshot();
            entry.title = !entry.cache->title.empty() ? entry.cache->title :
                          !track.title.empty() ? track.title : split == std::wstring::npos ? stem : stem.substr(split + 3);
            entry.artist = !entry.cache->artist.empty() ? entry.cache->artist :
                           !track.artist.empty() ? track.artist : split == std::wstring::npos ? L"" : stem.substr(0, split);
            if (!EditLyricsEntry(instance_, window_, entry)) return;
            const auto path = entry.file;
            const auto title = entry.title;
            const auto artist = entry.artist;
            if (lyricsLibrary_.SaveEntry(links.size(), std::move(entry))) {
                const auto match = std::find_if(links.begin(), links.end(), [&](const auto& item) {
                    return item.file == path && item.title == title && item.artist == artist;
                });
                if (match != links.end()) lyricsSelection_ = static_cast<size_t>(match - links.begin());
                notice_ = L"Local lyrics linked.";
            } else notice_ = L"Eclipse could not save this lyrics link.";
        } else if (id == LyricsEdit && lyricsSelection_ < links.size()) {
            auto entry = links[lyricsSelection_];
            if (!EditLyricsEntry(instance_, window_, entry)) return;
            notice_ = lyricsLibrary_.SaveEntry(lyricsSelection_, std::move(entry)) ? L"Lyrics match updated." : L"Could not save this match.";
        } else if (id == LyricsRemove && lyricsSelection_ < links.size()) {
            if (lyricsLibrary_.Remove(lyricsSelection_)) {
                lyricsSelection_ = links.empty() ? 0 : std::min(lyricsSelection_, links.size() - 1);
                notice_ = L"Lyrics link removed.";
            } else notice_ = L"Could not remove this lyrics link.";
        }
        lyrics_.MediaUpdated(media_.MusicSnapshot(), id != LyricsPrev && id != LyricsNext);
        Layout();
        return;
    }
    auto& settings = settings_.lyrics;
    if(id==LyricsSources) {
        if(DialogBoxParamW(instance_,MAKEINTRESOURCEW(108),window_,LyricsSourcesDialog,reinterpret_cast<LPARAM>(&settings))==IDOK) {
            SyncIsland();Persist();Layout();
        }
        return;
    }
    const auto previous = settings;
    if (id == LyricsToggle) settings.enabled = !settings.enabled;
    else if (id == LyricsDefaults) { settings = {}; settings.enabled = previous.enabled; }
    else {
        const auto rows = LyricsRows(lyricsGroup_);
        const size_t index = static_cast<size_t>((id - LyricsRowStart) / 2);
        if (id < LyricsRowStart || index >= rows.size()) return;
        const auto& row = rows[index];
        const auto& option = LyricsOptions[row.option];
        auto& value = settings.*option.field;
        if (row.option == 1) {
            const auto displays = IslandDisplays();
            const auto next = std::find_if(displays.begin(), displays.end(), [&](const auto& display) { return display.id > value; });
            value = next == displays.end() ? 0 : next->id;
        } else if (row.control == LC::Font) {
            LOGFONTW font{};
            font.lfHeight = -MulDiv(settings.size, static_cast<int>(dpi_), 96);
            font.lfWeight = settings.weight == 2 ? FW_BOLD : settings.weight == 1 ? FW_SEMIBOLD : FW_NORMAL;
            wcsncpy_s(font.lfFaceName, LyricFont(settings), _TRUNCATE);
            CHOOSEFONTW picker{sizeof(picker)};
            picker.hwndOwner = window_; picker.lpLogFont = &font;
            picker.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT | CF_NOSCRIPTSEL;
            if (!ChooseFontW(&picker)) return;
            settings.customFont = font.lfFaceName;
            settings.size = std::clamp(MulDiv(picker.iPointSize, 96, 720), 18, 64);
            settings.weight = font.lfWeight >= FW_BOLD ? 2 : font.lfWeight >= FW_SEMIBOLD ? 1 : 0;
        } else if (row.control == LC::Select) {
            std::vector<const wchar_t*> choices;
            if (row.option == 21) choices.assign(std::begin(LyricStyleNames), std::end(LyricStyleNames));
            else for (int i = 0; i <= 27; ++i) choices.push_back(LyricPaletteName(i));
            HMENU menu = CreatePopupMenu();
            if (!menu) return;
            for (size_t i = 0; i < choices.size(); ++i) {
                AppendMenuW(menu, MF_STRING | (static_cast<int>(i) == value ? MF_CHECKED : MF_UNCHECKED), i + 1, choices[i]);
            }
            RECT anchor{};
            GetWindowRect(buttons_[static_cast<size_t>(id - Overview)].window, &anchor);
            const auto choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTALIGN, anchor.right, anchor.bottom, 0, window_, nullptr);
            DestroyMenu(menu);
            if (!choice) return;
            value = static_cast<int>(choice) - 1;
            if (row.option == 22) ApplyLyricPalette(settings, value);
            else if (settings.style && !settings.scheme && settings.automaticAccent) ApplyLyricPalette(settings, 1);
        } else if (row.control == LC::Color) {
            COLORREF history[16]{};
            CHOOSECOLORW picker{sizeof(picker)};
            picker.hwndOwner = window_;
            picker.rgbResult = ToGdi(static_cast<Color>(value));
            picker.lpCustColors = history;
            picker.Flags = CC_RGBINIT | CC_FULLOPEN | CC_ANYCOLOR;
            if (!ChooseColorW(&picker)) return;
            value = (GetRValue(picker.rgbResult) << 16) | (GetGValue(picker.rgbResult) << 8) | GetBValue(picker.rgbResult);
            settings.scheme = 0;
            if (row.option == 10) settings.automaticAccent = 0;
        } else if (row.option == 42) {
            value = value == 30 ? 60 : 30;
        } else if (row.control == LC::Cycle) value = value < option.maximum ? value + 1 : option.minimum;
        else value = std::clamp(value + ((id - LyricsRowStart) % 2 ? row.step : -row.step), option.minimum, option.maximum);
    }
    if (SyncIsland()) Persist();
    else { settings = previous; SyncIsland(); }
    Layout();
}
