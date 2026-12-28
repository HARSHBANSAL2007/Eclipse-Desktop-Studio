#include "island.h"
#include "brim_layout.h"

#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl/implements.h>
#include <algorithm>

using namespace Microsoft::WRL;

namespace {
const FORMATETC DropFiles{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};

std::vector<std::wstring> PathsFromDrop(IDataObject* object) {
    std::vector<std::wstring> files;
    auto format = DropFiles;
    STGMEDIUM medium{};
    if (!object || FAILED(object->GetData(&format, &medium))) return files;
    struct MediumRelease {
        STGMEDIUM& medium;
        ~MediumRelease() { ReleaseStgMedium(&medium); }
    } release{medium};
    const auto drop = reinterpret_cast<HDROP>(medium.hGlobal);
    const UINT count = medium.tymed == TYMED_HGLOBAL && drop ? DragQueryFileW(drop, 0xffffffff, nullptr, 0) : 0;
    for (UINT index = 0; index < count && files.size() < ShelfSlots; ++index) {
        const UINT length = DragQueryFileW(drop, index, nullptr, 0);
        if (!length || length > 4096) continue;
        std::wstring name(static_cast<size_t>(length) + 1, L'\0');
        if (DragQueryFileW(drop, index, name.data(), length + 1) == length) {
            name.resize(length);
            files.push_back(std::move(name));
        }
    }
    return files;
}

DWORD ReferenceEffect(DWORD allowed) {
    if (allowed & DROPEFFECT_LINK) return DROPEFFECT_LINK;
    return allowed & DROPEFFECT_COPY;
}

class ShelfDragSource : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IDropSource> {
public:
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) override {
        if (escape || (keys & MK_RBUTTON)) return DRAGDROP_S_CANCEL;
        return keys & MK_LBUTTON ? S_OK : DRAGDROP_S_DROP;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }
};

Color ThemeText(bool highContrast) {
    if (!highContrast) return 0xffffff;
    const auto value = GetSysColor(COLOR_WINDOWTEXT);
    return (static_cast<Color>(GetRValue(value)) << 16) | (static_cast<Color>(GetGValue(value)) << 8) | GetBValue(value);
}

Color SiteColor(std::wstring_view host) {
    if (host.find(L"youtube.com") != std::wstring_view::npos) return 0xd73037;
    if (host.find(L"spotify.com") != std::wstring_view::npos) return 0x1b914e;
    if (host.find(L"netflix.com") != std::wstring_view::npos) return 0xc62332;
    if (host.find(L"twitch.tv") != std::wstring_view::npos) return 0x8251cc;
    constexpr Color colors[] = {0x3d6ba8, 0x794ba6, 0x3e8179, 0x9b6045, 0x6a5d9c};
    unsigned value = 0;
    for (const auto character : host) value = value * 31u + static_cast<unsigned>(character);
    return colors[value % std::size(colors)];
}
}

class ShelfDropTarget : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IDropTarget> {
public:
    explicit ShelfDropTarget(Island& island) : island_(island) {}

    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* object, DWORD, POINTL, DWORD* effect) override {
        auto format = DropFiles;
        valid_ = !island_.draggingOut_ && !island_.hidden_ && object && SUCCEEDED(object->QueryGetData(&format));
        *effect = valid_ ? ReferenceEffect(*effect) : DROPEFFECT_NONE;
        if (*effect) island_.ShelfDropHover(true);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override {
        *effect = valid_ && !island_.hidden_ ? ReferenceEffect(*effect) : DROPEFFECT_NONE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        if (valid_) island_.ShelfDropHover(false);
        valid_ = false;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* object, DWORD, POINTL, DWORD* effect) override {
        const DWORD allowed = valid_ && !island_.hidden_ ? ReferenceEffect(*effect) : DROPEFFECT_NONE;
        *effect = DROPEFFECT_NONE;
        if (allowed) {
            try {
                const auto files = PathsFromDrop(object);
                if (island_.ShelfDropped(files)) *effect = allowed;
            } catch (const std::bad_alloc&) {
                island_.ShelfDropHover(false);
                valid_ = false;
                return E_OUTOFMEMORY;
            }
        }
        if (valid_) island_.ShelfDropHover(false);
        valid_ = false;
        return S_OK;
    }

private:
    Island& island_;
    bool valid_ = false;
};

void Island::RegisterShelfDrop() {
    const auto target = Make<ShelfDropTarget>(*this);
    dropRegistered_ = target && SUCCEEDED(RegisterDragDrop(window_, target.Get()));
}

void Island::UnregisterShelfDrop() {
    if (dropRegistered_) RevokeDragDrop(window_);
    dropRegistered_ = false;
}

void Island::ShelfDropHover(bool active) {
    if (!window_ || dropping_ == active) return;
    dropping_ = active;
    if (active) {
        panel_ = PanelMode::Shelf;
        libraryNotice_.clear();
        KillTimer(window_, Leave);
        SetExpanded(true);
    } else if (!hovered_ && settings_.behavior == 0 && !hidden_) {
        SetTimer(window_, Leave, 90, nullptr);
    }
    if (!hidden_) Render();
}

bool Island::ShelfDropped(std::span<const std::wstring> paths) {
    if (paths.empty() || !library_.AddFiles(paths)) {
        libraryNotice_ = L"Could not save these shelf links";
        return false;
    }
    PublishLibraryChange();
    return true;
}

void Island::DragShelfItem(size_t index) {
    if (index >= library_.Shelf().size() || draggingOut_) return;
    const auto path = library_.Shelf()[index];
    PIDLIST_ABSOLUTE item = nullptr;
    ComPtr<IDataObject> data;
    if (SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &item, 0, nullptr))) {
        const auto folder = ILCloneFull(item);
        if (folder && ILRemoveLastID(folder)) {
            PCUITEMID_CHILD child = ILFindLastID(item);
            SHCreateDataObject(folder, 1, &child, nullptr, IID_PPV_ARGS(data.GetAddressOf()));
        }
        ILFree(folder);
        CoTaskMemFree(item);
    }
    const auto source = Make<ShelfDragSource>();
    if (!data || !source) {
        libraryNotice_ = L"This file is unavailable to drag";
        Render();
        return;
    }
    draggingOut_ = true;
    if (GetCapture() == window_) ReleaseCapture();
    DWORD effect = DROPEFFECT_NONE;
    DoDragDrop(data.Get(), source.Get(), DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &effect);
    draggingOut_ = false;
    if (window_ && !hovered_ && settings_.behavior == 0) SetTimer(window_, Leave, 90, nullptr);
    if (library_.PruneMissing()) PublishLibraryChange();
    else {
        libraryNotice_ = L"Could not update the shelf";
        if (window_ && !hidden_) Render();
    }
}

bool Island::RemoveShelfItem(size_t index) {
    if (!library_.RemoveFile(index)) {
        libraryNotice_ = L"Could not remove this shelf link";
        Render();
        return false;
    }
    PublishLibraryChange();
    return true;
}

void Island::PublishLibraryChange() {
    LibraryChanged();
    if (dashboard_) PostMessageW(dashboard_, IslandLibraryChanged, 0, 0);
}

void Island::LibraryChanged() {
    libraryNotice_.clear();
    if (window_ && !hidden_ && expanded_) Render();
}

void Island::SelectPanel(PanelMode panel) {
    panel_ = panel;
    libraryNotice_.clear();
    if (panel == PanelMode::Agents) agentSessions_ = ClaudeSessions();
    if (panel == PanelMode::System && window_) controls_.Refresh(window_);
    if (panel == PanelMode::Shelf && !library_.PruneMissing()) libraryNotice_ = L"Could not update the shelf";
    UpdateTimers();
    if (window_ && !hidden_) Render();
}

bool Island::ActivateLibrary(Hit hit) {
    if (hit == Hit::AddShelf) {
        PostMessageW(dashboard_, OpenIslandSettings, 2, 0);
        return true;
    }
    if (hit == Hit::RefreshAgents) {
        SelectPanel(PanelMode::Agents);
        return true;
    }
    const auto number = static_cast<int>(hit);
    if (hit >= Hit::WebFirst && hit < Hit::AgentFirst) {
        const auto index = static_cast<size_t>(number - static_cast<int>(Hit::WebFirst));
        if (index == library_.Web().size()) PostMessageW(dashboard_, OpenIslandSettings, 1, 0);
        else if (index < library_.Web().size() && !OpenWebApp(window_, library_.Web()[index].url)) {
            libraryNotice_ = L"Windows could not open this website";
            Render();
        }
        return true;
    }
    if (hit >= Hit::AgentFirst && hit < Hit::ShelfFirst) {
        if (!OpenAgent(window_, static_cast<size_t>(number - static_cast<int>(Hit::AgentFirst)))) {
            libraryNotice_ = L"Windows could not open this agent";
            Render();
        }
        return true;
    }
    if (hit >= Hit::ShelfFirst && hit < Hit::LibraryEnd) {
        const auto index = static_cast<size_t>(number - static_cast<int>(Hit::ShelfFirst));
        if (index < library_.Shelf().size() && !OpenShelfItem(window_, library_.Shelf()[index])) {
            libraryNotice_ = L"This file is unavailable";
            Render();
        }
        return true;
    }
    return false;
}

void Island::DrawLibrary(Surface& surface, Rect bounds, float alpha) {
    const brim::Panel grid(bounds);
    const auto content = grid.ContentBox();
    const auto ink = ThemeText(highContrast_);
    const auto muted = highContrast_ ? ink : 0xa0a0aa;
    const auto card = [&](Rect rect, Hit hit) {
        const bool hot = hot_ == hit;
        surface.Fill(rect, ink, 13, alpha * (hot ? 0.17f : 0.085f));
        if (highContrast_) surface.Outline(rect, ink, 13, alpha);
    };
    const auto badge = [&](Rect rect, Color fill, std::wstring_view label, Font font) {
        surface.Fill(rect, highContrast_ ? 0x424242 : fill, 9, alpha);
        surface.Text(label, rect, font, 0xffffff, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
    };
    const auto footer = Box(content.left, content.bottom - 16, content.right - content.left, 16);

    if (panel_ == PanelMode::Web) {
        for (size_t index = 0; index < library_.Web().size(); ++index) {
            const auto& item = library_.Web()[index];
            const auto rect = grid.Web(index);
            card(rect, static_cast<Hit>(static_cast<int>(Hit::WebFirst) + static_cast<int>(index)));
            const auto host = WebHost(item.url);
            badge(Box(rect.left + 9, rect.top + 12, 31, 31), SiteColor(host), std::wstring_view(item.name).substr(0, 1), Font::BrimTitle);
            surface.Text(item.name, {rect.left + 47, rect.top + 9, rect.right - 4, rect.top + 29}, Font::Small, ink, alpha);
            surface.Text(host, {rect.left + 47, rect.top + 28, rect.right - 4, rect.top + 46}, Font::BrimTime, muted, alpha);
        }
        if (library_.Web().size() < WebSlots) {
            const auto rect = grid.Web(library_.Web().size());
            card(rect, static_cast<Hit>(static_cast<size_t>(Hit::WebFirst) + library_.Web().size()));
            surface.Text(L"\uE710", Box(rect.left + 12, rect.top, 20, 56), Font::Symbol, ink, alpha);
            surface.Text(L"Add a site", {rect.left + 36, rect.top, rect.right - 6, rect.bottom}, Font::Small, ink, alpha);
        }
        surface.Text(libraryNotice_.empty() ? L"Websites open in their own browser window" : libraryNotice_, footer, Font::BrimTime, muted, alpha);
        return;
    }

    if (panel_ == PanelMode::Agents) {
        for (size_t index = 0; index < std::size(AgentShortcuts); ++index) {
            const auto& entry = AgentShortcuts[index];
            const auto rect = grid.Agent(index);
            card(rect, static_cast<Hit>(static_cast<size_t>(Hit::AgentFirst) + index));
            badge(Box((rect.left + rect.right - 31) / 2, rect.top + 8, 31, 31), entry.color,
                  entry.url ? std::wstring_view(entry.name).substr(0, 1) : L"\uE756", entry.url ? Font::BrimTitle : Font::Symbol);
            surface.Text(entry.name, {rect.left + 4, rect.top + 44, rect.right - 4, rect.bottom - 4}, Font::Small, ink, alpha,
                         DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        if (agentSessions_.empty()) {
            surface.Text(L"No running Claude Code sessions", Box(content.left, content.top + 82, content.right - content.left, 25),
                         Font::BrimSmall, muted, alpha);
        }
        for (size_t index = 0; index < agentSessions_.size(); ++index) {
            const auto rect = Box(content.left, content.top + 76 + static_cast<float>(index) * 20, content.right - content.left, 19);
            surface.Circle({rect.left + 6, rect.top + 10}, 3, 0x43d38a, alpha);
            surface.Text(L"Claude Code · Process " + std::to_wstring(agentSessions_[index]),
                         {rect.left + 16, rect.top, rect.right, rect.bottom}, Font::BrimTime, ink, alpha);
        }
        surface.Text(libraryNotice_, footer, Font::BrimTime, muted, alpha);
        const auto refresh = Geometry(Hit::RefreshAgents, bounds);
        surface.Text(L"Refresh", refresh, Font::BrimTime, ink, alpha, DWRITE_TEXT_ALIGNMENT_TRAILING);
        return;
    }

    if (dropping_ || library_.Shelf().empty()) {
        surface.Fill(content, ink, 15, alpha * (dropping_ ? 0.15f : 0.04f));
        surface.Outline(content, dropping_ ? accent_ : muted, 15, alpha * 0.62f);
        surface.Text(L"\uE896", {content.left, content.top + 24, content.right, content.top + 53}, Font::Symbol, ink, alpha,
                     DWRITE_TEXT_ALIGNMENT_CENTER);
        surface.Text(dropping_ ? L"Drop to keep it here" : dropRegistered_ ? L"Drop files here" : L"Add files to the shelf",
                     {content.left, content.top + 54, content.right, content.top + 84}, Font::BrimTitle, ink, alpha,
                     DWRITE_TEXT_ALIGNMENT_CENTER);
        surface.Text(libraryNotice_.empty() ? L"Click to browse · File locations stay the same" : libraryNotice_,
                     {content.left, content.top + 86, content.right, content.top + 106}, Font::BrimTime, muted, alpha,
                     DWRITE_TEXT_ALIGNMENT_CENTER);
        return;
    }
    for (size_t index = 0; index < library_.Shelf().size(); ++index) {
        const auto rect = grid.Shelf(index);
        card(rect, static_cast<Hit>(static_cast<size_t>(Hit::ShelfFirst) + index));
        const auto& path = library_.Shelf()[index];
        const auto icon = Box((rect.left + rect.right - 30) / 2, rect.top + 8, 30, 30);
        if (!layer_.FileIcon(path, icon, alpha)) surface.Text(L"\uE8B7", icon, Font::Symbol, ink, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
        auto name = std::filesystem::path(path).filename().wstring();
        surface.Text(name.empty() ? path : name, {rect.left + 4, rect.top + 43, rect.right - 4, rect.bottom - 5}, Font::BrimTime, ink, alpha,
                     DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    surface.Text(libraryNotice_.empty() ? L"Drag out · Right-click removes a link" : libraryNotice_, footer, Font::BrimTime, muted, alpha);
    surface.Text(L"Add files", Geometry(Hit::AddShelf, bounds), Font::BrimTime, ink, alpha, DWRITE_TEXT_ALIGNMENT_TRAILING);
}
