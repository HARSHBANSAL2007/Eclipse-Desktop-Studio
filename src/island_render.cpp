#include "island.h"
#include "brim_layout.h"

#include <algorithm>
#include <cmath>

namespace {
Color SystemColor(int index) {
    const auto color = GetSysColor(index);
    return (static_cast<Color>(GetRValue(color)) << 16) | (static_cast<Color>(GetGValue(color)) << 8) | GetBValue(color);
}

std::wstring ClockText(bool includeDate) {
    wchar_t time[48]{};
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, nullptr, nullptr, time, ARRAYSIZE(time));
    std::wstring text(time);
    if (includeDate) {
        wchar_t date[64]{};
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, nullptr, nullptr, date, ARRAYSIZE(date), nullptr);
        text += L"   " + std::wstring(date);
    }
    return text;
}

std::wstring PlaybackTime(std::int64_t ticks) {
    const auto seconds = std::max<std::int64_t>(ticks / 10000000, 0);
    return std::to_wstring(seconds / 60) + L":" + (seconds % 60 < 10 ? L"0" : L"") + std::to_wstring(seconds % 60);
}

bool Contains(Rect rect, Point point) {
    return point.x >= rect.left && point.x < rect.right && point.y >= rect.top && point.y < rect.bottom;
}

void Transport(Surface& surface, Rect rect, int direction, bool pause, Color color, float alpha) {
    const auto x = (rect.left + rect.right) / 2;
    const auto y = (rect.top + rect.bottom) / 2;
    const auto size = (rect.bottom - rect.top) * 0.28f;
    if (pause) {
        surface.Fill(Box(x - size * 0.9f, y - size, size * 0.6f, size * 2), color, 1.5f, alpha);
        surface.Fill(Box(x + size * 0.3f, y - size, size * 0.6f, size * 2), color, 1.5f, alpha);
        return;
    }
    const float sign = direction < 0 ? -1.0f : 1.0f;
    const float center = x + (direction ? -size * 0.35f * sign : size * 0.15f);
    surface.Triangle({center - size * sign, y - size}, {center + size * sign, y},
                     {center - size * sign, y + size}, color, alpha);
    if (direction) surface.Fill(Box(x + size * (direction > 0 ? 0.50f : -0.75f), y - size, size * 0.25f,
                                    size * 2), color, 0, alpha);
}
}

Rect Island::Geometry(Hit hit, Rect body) const {
    const brim::Panel panel(body);
    if (hit >= Hit::WebFirst && hit < Hit::AgentFirst) return panel.Web(static_cast<size_t>(hit) - static_cast<size_t>(Hit::WebFirst));
    if (hit >= Hit::AgentFirst && hit < Hit::ShelfFirst) return panel.Agent(static_cast<size_t>(hit) - static_cast<size_t>(Hit::AgentFirst));
    if (hit >= Hit::ShelfFirst && hit < Hit::LibraryEnd) return panel.Shelf(static_cast<size_t>(hit) - static_cast<size_t>(Hit::ShelfFirst));
    switch (hit) {
    case Hit::Header: return {body.left + 8, body.top, body.right - 8, body.top + 42};
    case Hit::DismissNotice: return Box(body.right - 50, body.top + 12, 32, 30);
    case Hit::Media: return panel.Tab(0);
    case Hit::Web: return panel.Tab(1);
    case Hit::Agents: return panel.Tab(2);
    case Hit::Session: return panel.Tab(7);
    case Hit::Notes: return panel.Tab(3);
    case Hit::Shelf: return panel.Tab(4);
    case Hit::View: return panel.Tab(5);
    case Hit::Settings: return panel.Tab(6);
    case Hit::Previous: return panel.Previous();
    case Hit::Play: return panel.Play();
    case Hit::Next: return panel.Next();
    case Hit::Seek: { const auto rail = panel.Timeline(); return {rail.left, rail.top - 8, rail.right, rail.bottom + 8}; }
    case Hit::Display: return panel.Display();
    case Hit::Volume: return panel.Volume();
    case Hit::Wifi: return panel.Tile(0);
    case Hit::Bluetooth: return panel.Tile(1);
    case Hit::NightLight: return panel.Tile(2);
    case Hit::Power: return panel.Tile(3);
    case Hit::Microphone: return panel.Tile(4);
    case Hit::Sound: return panel.Tile(5);
    case Hit::PowerBattery:
    case Hit::PowerBalanced:
    case Hit::PowerPerformance: {
        const auto bar = panel.Power();
        if (quick_.power < 0) return bar;
        const float width = (bar.right - bar.left) / 3;
        return Box(bar.left + width * (static_cast<int>(hit) - static_cast<int>(Hit::PowerBattery)), bar.top, width, 28);
    }
    case Hit::AddShelf: {
        const auto content = panel.ContentBox();
        return library_.Shelf().empty() ? content : Box(content.right - 70, content.bottom - 16, 70, 16);
    }
    case Hit::RefreshAgents: {
        const auto content = panel.ContentBox();
        return Box(content.right - 65, content.bottom - 16, 65, 16);
    }
    default: return {};
    }
}

Island::Hit Island::HitTest(Point point) const {
    if (!Contains(body_, point)) return Hit::None;
    if (notification_) {
        const auto box = Box(brim::Side, brim::Top, layoutWidth_, layoutHeight_);
        return progress_ < 0.90f || Contains(Geometry(Hit::DismissNotice, box), point) ? Hit::DismissNotice : Hit::None;
    }
    if (progress_ < 0.90f) return Hit::Header;
    const auto box = Box(brim::Side, brim::Top, layoutWidth_, layoutHeight_);
    for (const auto id : {Hit::Media, Hit::Web, Hit::Agents, Hit::Notes, Hit::Shelf, Hit::View, Hit::Settings, Hit::Session}) {
        if (id == Hit::Session && (track_.sessions < 2 || panel_ != PanelMode::Media)) continue;
        if (Contains(Geometry(id, box), point)) return id;
    }
    if (panel_ == PanelMode::Web) {
        for (size_t index = 0; index < std::min(WebSlots, library_.Web().size() + 1); ++index) {
            const auto hit = static_cast<Hit>(static_cast<size_t>(Hit::WebFirst) + index);
            if (Contains(Geometry(hit, box), point)) return hit;
        }
    } else if (panel_ == PanelMode::Agents) {
        for (size_t index = 0; index < std::size(AgentShortcuts); ++index) {
            const auto hit = static_cast<Hit>(static_cast<size_t>(Hit::AgentFirst) + index);
            if (Contains(Geometry(hit, box), point)) return hit;
        }
        if (Contains(Geometry(Hit::RefreshAgents, box), point)) return Hit::RefreshAgents;
    } else if (panel_ == PanelMode::Shelf) {
        if (Contains(Geometry(Hit::AddShelf, box), point)) return Hit::AddShelf;
        for (size_t index = 0; index < library_.Shelf().size(); ++index) {
            const auto hit = static_cast<Hit>(static_cast<size_t>(Hit::ShelfFirst) + index);
            if (Contains(Geometry(hit, box), point)) return hit;
        }
    }
    if (panel_ == PanelMode::System) {
        for (const auto id : {Hit::Display, Hit::Volume, Hit::Wifi, Hit::Bluetooth, Hit::NightLight, Hit::Power,
                              Hit::Microphone, Hit::Sound, Hit::PowerBattery, Hit::PowerBalanced, Hit::PowerPerformance}) {
            if (Contains(Geometry(id, box), point)) return id;
        }
    } else if (panel_ == PanelMode::Media) {
        for (const auto id : {Hit::Previous, Hit::Play, Hit::Next, Hit::Seek}) {
            if (Contains(Geometry(id, box), point)) return id;
        }
    }
    return Contains(Geometry(Hit::Header, box), point) ? Hit::Header : Hit::None;
}

void Island::DrawStatus(Surface& surface, Rect bounds, bool centered, float alpha) {
    const Color ink = highContrast_ ? SystemColor(COLOR_WINDOWTEXT) : 0xd8d8de;
    auto text = ClockText(centered);
    if (havePower_ && power_.BatteryLifePercent <= 100) {
        text += power_.ACLineStatus == 1 ? L"   ⚡ " : L"   ";
        text += std::to_wstring(power_.BatteryLifePercent) + L"%";
    }
    if (sound_.microphoneMuted) text += L"   Mic muted";
    surface.Text(text, bounds, centered ? Font::BrimSmall : Font::BrimTime, ink, alpha,
                 centered ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_TRAILING);
}

void Island::DrawCover(Surface& surface, Rect bounds, float radius) {
    const auto ink = highContrast_ ? SystemColor(COLOR_WINDOWTEXT) : 0xd8d8de;
    surface.Fill(bounds, highContrast_ ? SystemColor(COLOR_WINDOW) : 0x282830, radius);
    surface.Text(L"\uE8D6", bounds, Font::Symbol, ink, 0.82f, DWRITE_TEXT_ALIGNMENT_CENTER);
    layer_.Image(bounds, radius, 1);
}

void Island::DrawCompact(Surface& surface, Rect pill, float alpha) {
    const auto ink = highContrast_ ? SystemColor(COLOR_WINDOWTEXT) : 0xffffff;
    const Color accent = highContrast_ ? ink : settings_.color == 0 && layer_.ImageAccent() ? layer_.ImageAccent() : accent_;
    if (notification_) {
        surface.Text(L"\uEA8F", brim::SmallCover(pill), Font::Symbol, ink, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
        surface.Text(notification_->app, brim::SmallTitle(pill), Font::Label, ink, alpha);
        return;
    }
    if (!toast_.empty()) {
        const float center = (pill.top + pill.bottom) / 2;
        surface.Text(toastIcon_, brim::SmallCover(pill), Font::Symbol, ink, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
        const auto rail = Box(pill.right - 86, center - 2, 68, 4);
        const float end = toastLevel_ < 0 ? pill.right - 12 : rail.left - 10;
        surface.Text(toast_, {pill.left + 42, pill.top, end, pill.bottom}, Font::BrimSmall, ink, alpha);
        if (toastLevel_ >= 0) {
            surface.Fill(rail, ink, 2, alpha * 0.18f);
            const auto level = std::lerp(std::max(0.0f, toastFrom_), toastLevel_, PulseProgress());
            surface.Fill({rail.left, rail.top, std::lerp(rail.left, rail.right, level), rail.bottom}, accent, 2, alpha);
        }
        if (!highContrast_) surface.Outline(pill, accent, (pill.bottom - pill.top) / 2, alpha * (1 - PulseProgress()) * 0.65f);
        return;
    }
    if (track_.title.empty()) {
        DrawStatus(surface, {pill.left + 12, pill.top, pill.right - 12, pill.bottom}, true, alpha);
        return;
    }
    surface.Text(track_.title, brim::SmallTitle(pill), Font::BrimSmall, ink, alpha * (0.55f + 0.45f * PulseProgress()));
    const auto bars = brim::Bars(pill);
    const double seconds = static_cast<double>(GetTickCount64() % 3600000) / 1000;
    for (int index = 0; index < 4; ++index) {
        const auto factor = motion_ && !settings_.gaming && track_.playing ? 0.35 + 0.65 * std::abs(std::sin(seconds * (5 + index * 1.7) + index)) : 0.2;
        const float height = (bars.bottom - bars.top) * static_cast<float>(factor);
        surface.Fill(Box(bars.left + static_cast<float>(index * 5 + 1), bars.bottom - height, 3, height), accent, 1.5f, alpha);
    }
}

void Island::DrawNotification(Surface& surface, Rect box, float alpha) {
    const auto ink = highContrast_ ? SystemColor(COLOR_WINDOWTEXT) : 0xf7f7fa;
    const auto muted = highContrast_ ? ink : 0xb5bfce;
    const auto tint = highContrast_ ? ink : accent_;
    const auto x = box.left + 20;
    const auto y = box.top;
    const auto right = box.right - 20;
    const auto icon = Box(x, y + 15, 34, 34);
    surface.Fill(icon, tint, 9, alpha * 0.16f);
    if (notification_->icon) layer_.Image(icon, 9, alpha);
    else if (!layer_.AppIcon(notification_->appId, icon, alpha)) {
        surface.Text(L"\uEA8F", icon, Font::Symbol, ink, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    surface.Text(notification_->app, {x + 46, y + 15, right - 36, y + 49}, Font::Label, muted, alpha);
    const auto close = Geometry(Hit::DismissNotice, box);
    if (hot_ == Hit::DismissNotice) surface.Fill(close, ink, 7, alpha * 0.15f);
    surface.Text(L"\uE711", close, Font::Symbol, muted, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
    surface.Line({x, y + 61}, {right, y + 61}, highContrast_ ? ink : 0x373e4a, alpha);
    const auto title = notification_->title.empty() ? (settings_.notificationPrivacy == 2 ? L"Notification content hidden" : L"New notification") : notification_->title;
    surface.Text(title, {x, y + 72, right, y + 108}, Font::Section, ink, alpha);
    if (!notification_->message.empty()) {
        surface.Paragraph(notification_->message, {x, y + 110, right, box.bottom - 17}, Font::Body, muted, alpha);
    } else if (settings_.notificationPrivacy == 1) {
        surface.Text(L"Message hidden by your privacy setting", {x, y + 111, right, y + 139}, Font::Small, muted, alpha);
    }
}

void Island::DrawExpanded(Surface& surface, Rect box, float alpha) {
    const brim::Panel grid(box);
    const Color text = highContrast_ ? SystemColor(COLOR_WINDOWTEXT) : 0xffffff;
    const Color muted = highContrast_ ? text : 0xa0a0a8;
    const Color mark = highContrast_ ? text : settings_.color == 0 && layer_.ImageAccent() ? layer_.ImageAccent() : accent_;
    const auto x = box.left;
    struct Tab { Hit hit; const wchar_t* glyph; bool selected; };
    const Tab tabs[] = {
        {Hit::Media, L"\uE8D6", panel_ == PanelMode::Media}, {Hit::Web, L"\uE774", panel_ == PanelMode::Web},
        {Hit::Agents, L"\uEA6A", panel_ == PanelMode::Agents}, {Hit::Notes, L"\uEA8F", panel_ == PanelMode::Notes},
        {Hit::Shelf, L"\uE8B7", panel_ == PanelMode::Shelf}, {Hit::View, L"\uE80A", panel_ == PanelMode::System},
        {Hit::Settings, L"\uE713", false}, {Hit::Session, L"\uE8AB", false},
    };
    for (const auto& tab : tabs) {
        if (tab.hit == Hit::Session && (track_.sessions < 2 || panel_ != PanelMode::Media)) continue;
        const auto rect = Geometry(tab.hit, box);
        if (tab.selected || hot_ == tab.hit) surface.Fill(rect, text, 9, alpha * (tab.selected ? 0.135f : 0.08f));
        surface.Text(tab.glyph, rect, Font::Symbol, tab.selected ? text : muted, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    DrawStatus(surface, grid.Status(), false, alpha);

    if (panel_ == PanelMode::Web || panel_ == PanelMode::Agents || panel_ == PanelMode::Shelf) {
        DrawLibrary(surface, box, alpha);
        return;
    }

    if (panel_ == PanelMode::Notes) {
        if (activities_[0].text.empty()) {
            surface.Text(L"No recent Island activity", Box(x + 20, grid.Content() + 30, grid.Width() - 40, 34),
                         Font::BrimTitle, muted, alpha);
        }
        for (size_t index = 0; index < activities_.size(); ++index) {
            const auto& entry = activities_[index];
            if (entry.text.empty()) break;
            const auto row = Box(x + 20, grid.Content() + static_cast<float>(index) * 54, grid.Width() - 40, 47);
            surface.Fill(row, text, 12, alpha * 0.08f);
            surface.Text(entry.icon, Box(row.left + 9, row.top, 29, 47), Font::Symbol, mark, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
            surface.Text(entry.text, Box(row.left + 48, row.top + 5, grid.Width() - 103, 24), Font::BrimSmall, text, alpha);
            surface.Text(entry.time, Box(row.left + 48, row.top + 27, grid.Width() - 103, 16), Font::BrimTime, muted, alpha);
        }
        return;
    }

    if (panel_ == PanelMode::System) {
        const auto display = grid.Display();
        const auto volume = grid.Volume();
        surface.Fill(display, text, 16, alpha * (hot_ == Hit::Display ? 0.15f : 0.085f));
        if (quick_.brightness > 0) {
            const float top = std::lerp(display.bottom, display.top, static_cast<float>(quick_.brightness) / 100);
            surface.Fill({display.left, top, display.right, display.bottom}, muted, 16, alpha * 0.42f);
        }
        surface.Text(quick_.brightness < 0 ? L"Display" : std::to_wstring(quick_.brightness) + L"%",
                     Box(display.left, display.top + 11, 56, 26), Font::BrimTime, text, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
        surface.Text(L"\uE706", Box(display.left, display.bottom - 34, 56, 30), Font::Symbol, text, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
        surface.Fill(volume, text, 16, alpha * 0.085f);
        const float level = sound_.volume < 0 || sound_.muted ? 0 : static_cast<float>(sound_.volume) / 100;
        if (level > 0) surface.Fill({volume.left, std::lerp(volume.bottom, volume.top, level), volume.right, volume.bottom},
                                   muted, 16, alpha * 0.42f);
        const auto levelText = sound_.volume < 0 ? L"N/A" : sound_.muted ? L"Muted" : std::to_wstring(sound_.volume) + L"%";
        surface.Text(levelText, Box(volume.left, volume.top + 11, 56, 26), Font::BrimTime, text, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
        surface.Text(sound_.muted ? L"\uE74F" : L"\uE767", Box(volume.left, volume.bottom - 34, 56, 30),
                     Font::Symbol, text, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
        struct Tile { Hit hit; const wchar_t* icon; const wchar_t* title; const wchar_t* state; };
        const Tile tiles[] = {
            {Hit::Wifi, L"\uE701", L"Wi-Fi", quick_.wifi < 0 ? L"Settings" : quick_.wifi ? L"On" : L"Off"},
            {Hit::Bluetooth, L"\uE702", L"Bluetooth", quick_.bluetooth < 0 ? L"Settings" : quick_.bluetooth ? L"On" : L"Off"},
            {Hit::NightLight, L"\uE708", L"Night light", L"Settings"},
            {Hit::Power, L"\uE7E8", L"Saver", havePower_ && power_.SystemStatusFlag ? L"On" : L"Settings"},
            {Hit::Microphone, L"\uE720", L"Mic", !sound_.microphoneAvailable ? L"Unavailable" : sound_.microphoneMuted ? L"Muted" : L"Unmuted"},
            {Hit::Sound, L"\uE767", L"Sound", L"Settings"},
        };
        for (const auto& tile : tiles) {
            const auto rect = Geometry(tile.hit, box);
            const bool mute = tile.hit == Hit::Microphone && sound_.microphoneMuted;
            const bool active = (tile.hit == Hit::Wifi && quick_.wifi > 0) || (tile.hit == Hit::Bluetooth && quick_.bluetooth > 0);
            surface.Fill(rect, highContrast_ ? text : mute ? 0xc42b32 : active ? 0x2f6fde : text, 14,
                         alpha * (mute || active ? 0.70f : hot_ == tile.hit ? 0.17f : 0.085f));
            surface.Text(tile.icon, Box(rect.left + 11, rect.top + 6, 20, 23), Font::Symbol, text, alpha);
            surface.Text(tile.title, {rect.left + 11, rect.top + 28, rect.right - 4, rect.top + 46}, Font::Small, text, alpha);
            surface.Text(tile.state, {rect.left + 11, rect.top + 43, rect.right - 4, rect.top + 56}, Font::BrimTime, muted, alpha);
        }
        const auto bar = grid.Power();
        surface.Fill(bar, text, 13, alpha * 0.085f);
        if (!toast_.empty()) surface.Text(toast_, bar, Font::BrimTime, muted, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
        else if (quick_.power < 0) surface.Text(L"Power settings", bar, Font::BrimTime, text, alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
        else {
            constexpr const wchar_t* labels[]{L"Battery", L"Balanced", L"Performance"};
            for (int index = 0; index < 3; ++index) {
                const auto rect = Geometry(static_cast<Hit>(static_cast<int>(Hit::PowerBattery) + index), box);
                const bool selected = quick_.power == index;
                if (selected) surface.Fill({rect.left + 3, rect.top + 3, rect.right - 3, rect.bottom - 3}, text, 10, alpha * 0.90f);
                surface.Text(labels[index], rect, Font::BrimTime, selected && !highContrast_ ? 0x161619 : muted,
                             alpha, DWRITE_TEXT_ALIGNMENT_CENTER);
            }
        }
        return;
    }

    const auto title = track_.title.empty() ? track_.connecting ? L"Connecting to Windows media" : L"Nothing playing" : track_.title;
    if (track_.title.empty()) {
        surface.Text(title, Box(x + 20, grid.Content() + 28, grid.Width() - 40, 32), Font::BrimTitle, muted, alpha);
        if (!track_.notice.empty()) surface.Text(track_.notice, Box(x + 20, grid.Content() + 65, grid.Width() - 40, 25),
                                                Font::BrimTime, muted, alpha);
        return;
    }
    const auto metadataAlpha = alpha * (toast_.empty() ? 0.65f + 0.35f * PulseProgress() : 1.0f);
    surface.Text(title, grid.Title(), Font::BrimTitle, text, metadataAlpha);
    surface.Text(!lyricLine_.empty() ? lyricLine_ : track_.artist.empty() ? track_.source : track_.artist,
                 grid.Artist(), Font::Body, !lyricLine_.empty() ? mark : muted, metadataAlpha);
    const auto rail = grid.Timeline();
    const auto length = track_.end - track_.start;
    const auto elapsed = track_.Position() - track_.start;
    const float fraction = drag_ == Hit::Seek ? dragFraction_ : length > 0 ?
        std::clamp(static_cast<float>(elapsed) / static_cast<float>(length), 0.0f, 1.0f) : 0;
    const auto progress = std::lerp(rail.left, rail.right, fraction);
    surface.Fill(rail, text, 2, alpha * 0.18f);
    if (fraction > 0) surface.Fill({rail.left, rail.top, progress, rail.bottom}, mark, 2, alpha);
    if (drag_ == Hit::Seek) surface.Circle({progress, rail.top + 2}, 5, text, alpha);
    const auto below = Box(rail.left, rail.bottom + 3, rail.right - rail.left, 15);
    surface.Text(PlaybackTime(drag_ == Hit::Seek ? static_cast<std::int64_t>(static_cast<double>(length) * fraction) : elapsed),
                  below, Font::BrimTime, muted, alpha);
    surface.Text(PlaybackTime(length), below, Font::BrimTime, muted, alpha, DWRITE_TEXT_ALIGNMENT_TRAILING);
    Transport(surface, grid.Previous(), -1, false, text, alpha * (track_.canPrevious ? 1.0f : 0.37f));
    const bool canPlay = track_.canToggle || (track_.playing ? track_.canPause : track_.canPlay);
    Transport(surface, grid.Play(), 0, track_.playing, text, alpha * (canPlay ? 1.0f : 0.37f));
    Transport(surface, grid.Next(), 1, false, text, alpha * (track_.canNext ? 1.0f : 0.37f));
    if (!track_.notice.empty()) surface.Text(track_.notice, Box(x + 21, grid.Content() + 130, 138, 22), Font::BrimTime, muted, alpha);
}
