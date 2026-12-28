#include "lyrics_styles.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cwctype>
#include <fstream>
#include <random>
#include <shlobj.h>
#include <shobjidl.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

namespace {
struct LegacyPalette { const wchar_t* name; Color text, active, inactive, accent, glow, borderA, borderB, bgA, bgB; };
#include "lyrics_palettes.inl"
using winrt::Windows::Data::Json::JsonObject;
using winrt::Windows::Data::Json::JsonValueType;
using Microsoft::WRL::ComPtr;
constexpr float Pi = 3.14159265f;

float Unit(int value) { return static_cast<float>(value) / 100; }
float Clamp(float value) { return std::clamp(value, 0.0f, 1.0f); }

Color Mix(Color a, Color b, float amount) {
    Color result = 0;
    for (unsigned shift : {0u, 8u, 16u}) {
        const auto first = static_cast<float>((a >> shift) & 255u);
        const auto second = static_cast<float>((b >> shift) & 255u);
        result |= static_cast<Color>(std::lerp(first, second, Clamp(amount))) << shift;
    }
    return result;
}

DWRITE_FONT_WEIGHT Weight(const Settings::Lyrics& options) {
    return options.weight == 2 ? DWRITE_FONT_WEIGHT_BOLD : options.weight == 1 ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
}

std::wstring DisplayText(std::wstring_view text, bool caps) {
    if (!caps || text.empty()) return std::wstring(text);
    const int size = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, text.data(), static_cast<int>(text.size()),
                                   nullptr, 0, nullptr, nullptr, 0);
    if (size <= 0) return std::wstring(text);
    std::wstring result(static_cast<size_t>(size), L'\0');
    LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, text.data(), static_cast<int>(text.size()),
                  result.data(), size, nullptr, nullptr, 0);
    return result;
}

struct Word {
    std::wstring label;
    int64_t hit, end;
    bool spaceBefore;
    float width = 0, x = 0, y = 0;
};
std::vector<Word> Words(Surface& surface, const LyricVisual& frame, const Settings::Lyrics& settings,
                        Rect box, const wchar_t* font, float size) {
    std::vector<Word> words;
    const auto& cue = frame.cue;
    const auto timings = cue.PlaybackWords();
    const bool timed = !timings.empty();
    size_t begin = 0;
    const float gap = size * 0.35f;
    while (begin < cue.text.size() && words.size() < 40) {
        while (begin < cue.text.size() && iswspace(cue.text[begin])) ++begin;
        if (begin == cue.text.size()) break;
        auto next = begin;
        while (next < cue.text.size() && !iswspace(cue.text[next])) ++next;
        const auto stamp = std::find_if(timings.begin(), timings.end(), [begin](const auto& item) {
            return begin >= item.begin && begin < static_cast<size_t>(item.begin) + item.length;
        });
        if (stamp != timings.end()) next = std::min(next, static_cast<size_t>(stamp->begin) + stamp->length);
        else {
            const auto upcoming = std::find_if(timings.begin(), timings.end(), [begin](const auto& item) { return item.begin > begin; });
            if (upcoming != timings.end()) next = std::min(next, static_cast<size_t>(upcoming->begin));
        }
        auto label = DisplayText(std::wstring_view(cue.text).substr(begin, next - begin), settings.uppercase != 0);
        const auto hit = stamp != timings.end() ? stamp->time : timed ? INT64_MAX : cue.start;
        const auto width = surface.MeasureLine(label, font, size, Weight(settings), static_cast<float>(settings.letterSpacing));
        const bool spaceBefore = begin > 0 && iswspace(cue.text[begin - 1]);
        words.push_back({std::move(label), hit, stamp == timings.end() ? INT64_MAX : stamp->end, spaceBefore, width});
        begin = next;
    }
    const float available = box.right - box.left;
    if (settings.style == 1 || settings.style == 3) {
        const auto seed = static_cast<uint32_t>(std::hash<std::wstring>{}(cue.text) + static_cast<size_t>(cue.start));
        std::mt19937 random(seed);
        const auto draw = [&](float low, float high) {
            return std::uniform_real_distribution<float>(low, std::max(low, high))(random);
        };
        if (settings.style == 3) {
            std::vector<Rect> positions;
            for (auto& word : words) {
                const float ww = std::min(available * 0.84f, word.width * 1.8f), hh = size * 2.55f;
                Rect placed{};
                for (int attempt = 0; attempt < 40; ++attempt) {
                    word.x = draw(box.left + available * 0.08f + ww / 2, box.right - available * 0.08f - ww / 2);
                    word.y = draw(box.top + hh / 2, box.bottom - hh / 2);
                    placed = Box(word.x - ww / 2, word.y - hh / 2, ww, hh);
                    const bool overlaps = std::any_of(positions.begin(), positions.end(), [&](Rect before) {
                        return placed.left < before.right && placed.right > before.left && placed.top < before.bottom && placed.bottom > before.top;
                    });
                    if (!overlaps) break;
                }
                positions.push_back(placed);
            }
        } else {
            const float rowHeight = size * 3.1f;
            float x = 0, y = 0, left = available, right = 0, top = box.bottom, bottom = 0;
            for (auto& word : words) {
                if (x > 0 && x + word.width > available * 0.92f) { x = draw(0, 80); y += rowHeight; }
                word.x = x + word.width / 2;
                word.y = y + draw(-rowHeight * 0.35f, rowHeight * 0.35f);
                left = std::min(left, x);
                right = std::max(right, x + word.width);
                top = std::min(top, word.y);
                bottom = std::max(bottom, word.y);
                x += word.width + draw(34, 90);
            }
            const float dx = (box.left + box.right - left - right) / 2 + draw(-0.04f, 0.04f) * available;
            const float dy = (box.top + box.bottom - top - bottom) / 2 + draw(-0.05f, 0.05f) * (box.bottom - box.top);
            for (auto& word : words) { word.x += dx; word.y += dy; }
        }
        return words;
    }
    const bool dispersed = settings.style == 14;
    const float rowStep = size * (dispersed ? 1.62f : 1.22f) * Unit(settings.lineSpacing);
    float rowWidth = 0;
    size_t first = 0;
    int rows = 0;
    const float spacing = gap * (dispersed ? 1.8f : 1.0f);
    for (size_t index = 0; index <= words.size(); ++index) {
        if (index == words.size() || (index > first && rowWidth + words[index].width + (words[index].spaceBefore ? spacing : 0) > available)) {
            const auto remaining = available - rowWidth;
            float x = box.left + (settings.alignment == 0 ? 0 : settings.alignment == 2 ? remaining : remaining * 0.5f);
            for (size_t j = first; j < index; ++j) {
                if (j > first && words[j].spaceBefore) x += spacing;
                words[j].x = x + words[j].width / 2;
                words[j].y = static_cast<float>(rows) * rowStep;
                x += words[j].width;
            }
            ++rows;
            first = index;
            rowWidth = 0;
            if (rows == 3) { words.resize(index); break; }
        }
        if (index < words.size()) rowWidth += words[index].width + (index > first && words[index].spaceBefore ? spacing : 0);
    }
    const float base = (box.top + box.bottom) / 2 - static_cast<float>(std::max(0, rows - 1)) * rowStep / 2;
    for (size_t index = 0; index < words.size(); ++index) {
        auto& word = words[index];
        word.y += base;
        if (settings.style == 14) word.y += std::cos(static_cast<float>(index) * 2.15f) * size * 0.46f;
    }
    return words;
}

void Star(Surface& surface, Point at, float radius, Color color, float opacity) {
    surface.Glow(at, radius * 3, color, opacity * 0.48f);
    surface.Circle(at, radius * 0.45f, 0xffffff, opacity);
    surface.Line({at.x - radius, at.y}, {at.x + radius, at.y}, color, opacity);
    surface.Line({at.x, at.y - radius}, {at.x, at.y + radius}, color, opacity);
}

const wchar_t* StyleKey(int index) {
    constexpr const wchar_t* keys[]{L"", L"constellation", L"karaoke", L"floating", L"wave", L"scroll", L"subtitle", L"minimal",
                                    L"glass", L"glow", L"typewriter", L"spectrum", L"cinematic", L"retro", L"dynamic", L"horizon", L"focus"};
    return keys[index];
}

int IndexOf(const wchar_t* const* first, size_t count, std::wstring_view value, int fallback) {
    for (size_t i = 0; i < count; ++i) if (value == first[i]) return static_cast<int>(i);
    return fallback;
}

Color ReadColor(std::wstring_view value, Color fallback) {
    if (value.size() != 7 || value.front() != L'#') return fallback;
    Color color = 0;
    for (const auto c : value.substr(1)) {
        const auto lower = towlower(c);
        if (c >= L'0' && c <= L'9') color = color * 16 + static_cast<unsigned>(c - L'0');
        else if (lower >= L'a' && lower <= L'f') color = color * 16 + static_cast<unsigned>(lower - L'a' + 10);
        else return fallback;
    }
    return color;
}
}

const wchar_t* LyricFont(const Settings::Lyrics& settings) {
    return settings.customFont.empty() ? LyricsFonts[settings.family] : settings.customFont.c_str();
}

const wchar_t* LyricPaletteName(int palette) {
    return palette > 0 && palette <= static_cast<int>(std::size(Palettes)) ? Palettes[palette - 1].name : L"Custom";
}

void ApplyLyricPalette(Settings::Lyrics& settings, int palette) {
    if (palette <= 0 || palette > static_cast<int>(std::size(Palettes))) return;
    const auto& p = Palettes[palette - 1];
    settings.scheme = palette;
    settings.color = static_cast<int>(p.text);
    settings.accent = static_cast<int>(p.accent);
    settings.active = static_cast<int>(p.active ? p.active : Mix(p.text, p.accent, 0.35f));
    settings.inactive = static_cast<int>(p.inactive ? p.inactive : p.text);
    settings.halo = static_cast<int>(p.glow ? p.glow : p.accent);
    settings.borderA = static_cast<int>(p.borderA);
    settings.borderB = static_cast<int>(p.borderB);
    settings.backgroundA = static_cast<int>(p.bgA);
    settings.backgroundB = static_cast<int>(p.bgB);
    settings.automaticAccent = 0;
}

bool ImportLyricAppearance(HWND owner, Settings::Lyrics& settings) {
    ComPtr<IFileOpenDialog> dialog;
    ComPtr<IShellItem> item;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.GetAddressOf())))) return false;
    constexpr COMDLG_FILTERSPEC filter[]{ {L"Lyric Overlay settings", L"*.json"} };
    dialog->SetFileTypes(ARRAYSIZE(filter), filter);
    dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
    dialog->SetTitle(L"Import your Lyric Overlay appearance");
    PWSTR roaming = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming))) {
        const auto initial = std::filesystem::path(roaming) / L"LyricOverlay";
        CoTaskMemFree(roaming);
        if (SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_PPV_ARGS(item.GetAddressOf())))) {
            dialog->SetFolder(item.Get());
            dialog->SetFileName(L"config.json");
            item.Reset();
        }
    }
    if (FAILED(dialog->Show(owner)) || FAILED(dialog->GetResult(item.GetAddressOf()))) return false;
    PWSTR name = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &name))) return false;
    const std::filesystem::path file(name);
    CoTaskMemFree(name);
    try {
        std::error_code error;
        const auto length = std::filesystem::file_size(file, error);
        if (error || !length || length > 256 * 1024) return false;
        std::ifstream input(file, std::ios::binary);
        std::string raw(static_cast<size_t>(length), '\0');
        if (!input.read(raw.data(), static_cast<std::streamsize>(raw.size()))) return false;
        if (raw.starts_with("\xef\xbb\xbf")) raw.erase(0, 3);
        const auto parsed = JsonObject::Parse(winrt::to_hstring(raw));
        auto look = settings;
        const auto style = parsed.GetNamedString(L"style", L"");
        int chosen = 0;
        for (int index = 1; index <= 16; ++index) if (style == StyleKey(index)) chosen = index;
        if (!chosen) return false;
        look.style = chosen;
        const auto scheme = parsed.GetNamedString(L"scheme", L"Neon Purple");
        for (int i = 1; i <= static_cast<int>(std::size(Palettes)); ++i) if (scheme == LyricPaletteName(i)) ApplyLyricPalette(look, i);
        look.automaticAccent = 0;
        auto font = std::wstring(parsed.GetNamedString(L"font", L"Segoe UI"));
        if (!font.empty() && font.size() < 64 && font.find_first_of(L"\r\n\t") == std::wstring::npos) look.customFont = std::move(font);
        const auto number = [&](const wchar_t* key, double fallback, double factor, double lo, double hi) {
            return static_cast<int>(std::lround(std::clamp(parsed.GetNamedNumber(key, fallback) * factor, lo, hi)));
        };
        const auto flag = [&](const wchar_t* key, bool fallback) { return parsed.GetNamedBoolean(key, fallback) ? 1 : 0; };
        look.size = number(L"font_size", 26, 1, 18, 64);
        look.weight = flag(L"bold", false) ? 2 : 0;
        look.uppercase = flag(L"uppercase", false);
        look.links = flag(L"show_links", true);
        look.sparkles = flag(L"show_sparkles", true);
        look.songCard = flag(L"show_song_card", true);
        look.hidePaused = flag(L"hide_when_paused", false);
        look.zoneWidth = number(L"zone_width", 0.64, 100, 30, 95);
        look.opacity = number(L"text_opacity", 1, 100, 20, 100);
        look.glow = number(L"glow_intensity", 1, 80, 0, 100);
        look.panelOpacity = number(L"panel_opacity", 0.5, 100, 0, 100);
        look.speed = static_cast<int>(std::lround(std::clamp(350.0 / std::clamp(parsed.GetNamedNumber(L"anim_speed", 1), 0.3, 5.0), 100.0, 800.0)));
        look.frames = number(L"fps", 30, 1, 15, 60);
        look.offset = number(L"offset", 0, 1000, -10000, 10000);
        look.backgroundOpacity = number(L"bg_opacity", 0.6, 100, 0, 100);
        look.borderWidth = number(L"border_thickness", 1, 100, 20, 400);
        look.borderLevel = number(L"border_intensity", 1, 100, 0, 250);
        look.shadow = number(L"text_shadow", 0, 100, 0, 100);
        look.lineSpacing = number(L"line_spacing", 1, 100, 70, 180);
        look.letterSpacing = number(L"letter_spacing", 0, 1, -2, 14);
        look.borderOpacity = number(L"border_opacity", 1, 100, 0, 100);
        look.borderRadius = number(L"border_radius", 14, 1, 0, 80);
        look.gradientAngle = number(L"bg_angle", 34, 1, 0, 360);
        look.gradientMix = number(L"bg_gradient_mix", 1, 100, 0, 100);
        look.hideBrowsers = flag(L"ignore_browsers", false);
        const auto visibility = parsed.GetNamedString(L"visibility", L"");
        if (!visibility.empty()) look.fullscreen = visibility == L"desktop" ? 2 : visibility == L"no_fullscreen" ? 1 : 0;
        const auto position = parsed.GetNamedString(L"position", L"center");
        look.vertical = position == L"upper" ? 23 : position == L"lower" ? 77 : 50;
        constexpr const wchar_t* backgrounds[]{L"none", L"dim", L"solid", L"gradient", L"animated"};
        constexpr const wchar_t* borders[]{L"none", L"neon", L"pulse", L"rainbow", L"corners", L"line", L"double"};
        constexpr const wchar_t* transitions[]{L"", L"fade", L"slide", L"zoom", L"drop"};
        look.background = IndexOf(backgrounds, std::size(backgrounds), parsed.GetNamedString(L"background", L"none"), 0);
        look.border = IndexOf(borders, std::size(borders), parsed.GetNamedString(L"border", L"none"), 0);
        look.animation = IndexOf(transitions, std::size(transitions), parsed.GetNamedString(L"transition", L"slide"), 2);
        const auto read = [&](const wchar_t* key, int fallback) { return static_cast<int>(ReadColor(parsed.GetNamedString(key, L""), static_cast<Color>(fallback))); };
        look.color = read(L"text_color", look.color);
        look.active = read(L"active_color", look.active);
        look.inactive = read(L"inactive_color", look.inactive);
        look.accent = read(L"accent_color", look.accent);
        look.halo = read(L"glow_color", look.halo);
        look.backgroundA = read(L"bg_color", look.backgroundA);
        look.backgroundB = read(L"bg_color2", look.backgroundB);
        if (parsed.HasKey(L"border_colors") && parsed.GetNamedValue(L"border_colors").ValueType() == JsonValueType::Array) {
            const auto colors = parsed.GetNamedArray(L"border_colors");
            if (colors.Size() >= 2) {
                look.borderA = static_cast<int>(ReadColor(colors.GetStringAt(0), static_cast<Color>(look.borderA)));
                look.borderB = static_cast<int>(ReadColor(colors.GetStringAt(1), static_cast<Color>(look.borderB)));
            }
        }
        settings = std::move(look);
        return true;
    } catch (const winrt::hresult_error&) { return false; }
}

bool LyricStyleAnimates(int style) {
    return style == 1 || style == 2 || style == 3 || style == 4 || style == 6 || style == 7 || style == 9 ||
           style == 10 || style == 11 || style == 12 || style == 13 || style == 14 || style == 15;
}

const LyricCue& PreviewCue(bool alternate) {
    static const LyricCue first{0, 4000, L"every word lights up right on time", {{0,0,5},{640,6,4},{1280,11,6},{1920,18,2},{2560,21,5},{3400,27,2},{3730,30,4}}};
    static const LyricCue second{0, 2900, L"pick a style and pick a colour", {{0,0,4},{410,5,1},{820,7,5},{1230,13,3},{1640,17,4},{2050,22,1},{2460,24,6}}};
    return alternate ? second : first;
}

void DrawStandaloneBackdrop(Surface& surface, Rect bounds, const Settings::Lyrics& settings, float phase) {
    const auto a = static_cast<Color>(settings.backgroundA);
    const auto b = Mix(a, static_cast<Color>(settings.backgroundB), Unit(settings.gradientMix));
    if (settings.background == 1) surface.Fill(bounds, 0, 0, Unit(settings.backgroundOpacity));
    else if (settings.background == 2) surface.Fill(bounds, a, 0, Unit(settings.backgroundOpacity));
    else if (settings.background >= 3) {
        const auto shift = settings.background == 4 ? 0.5f + 0.45f * std::sin(phase * 0.6f) : 0.0f;
        surface.ColorGradient(bounds, 0, Mix(a, b, shift), Mix(b, a, shift), Unit(settings.backgroundOpacity), true,
                              static_cast<float>(settings.gradientAngle));
    }
    if (!settings.border) return;
    const auto first = static_cast<Color>(settings.borderA), second = static_cast<Color>(settings.borderB);
    const auto strength = Unit(settings.borderLevel) * Unit(settings.borderOpacity);
    const auto radius = static_cast<float>(settings.borderRadius);
    const auto thickness = std::max(1.0f, 3.0f * Unit(settings.borderWidth));
    if (settings.border == 4) {
        const Point corners[]{{bounds.left, bounds.top}, {bounds.right, bounds.top}, {bounds.left, bounds.bottom}, {bounds.right, bounds.bottom}};
        const auto reach = std::min(92.0f, std::min(bounds.right - bounds.left, bounds.bottom - bounds.top) * 0.33f);
        for (size_t i = 0; i < std::size(corners); ++i) {
            const Point p = corners[i];
            const auto color = i % 2 ? second : first;
            surface.Fill(Box(i % 2 ? p.x - reach : p.x, i >= 2 ? p.y - thickness : p.y, reach, thickness), color, 0, Clamp(strength));
            surface.Fill(Box(i % 2 ? p.x - thickness : p.x, i >= 2 ? p.y - reach : p.y, thickness, reach), color, 0, Clamp(strength));
        }
        return;
    }
    const auto glow = settings.border <= 3;
    const auto pulse = settings.border == 2 ? 0.60f + 0.40f * std::sin(phase * 3) : 1.0f;
    for (int i = 0; i < (glow ? 16 : 2); ++i) {
        const auto offset = static_cast<float>(i) + 1;
        const auto opacity = strength * pulse * (glow ? std::exp(-offset / (5 * thickness)) : 0.8f);
        const auto color = settings.border == 3 ? Mix(first, second, 0.5f + 0.5f * std::sin(phase + offset * 0.17f)) : Mix(first, second, offset / 17);
        surface.Outline({bounds.left + offset, bounds.top + offset, bounds.right - offset, bounds.bottom - offset},
                        color, std::max(0.0f, radius - offset), Clamp(opacity));
    }
    if (settings.border == 6) surface.Outline({bounds.left + 7, bounds.top + 7, bounds.right - 7, bounds.bottom - 7},
                                               second, std::max(0.0f, radius - 7), Clamp(strength));
}

void DrawStandaloneStyle(Surface& surface, Rect zone, const Settings::Lyrics& settings, const LyricVisual& frame) {
    const int style = settings.style;
    const auto accent = frame.accent, halo = static_cast<Color>(settings.halo), ink = static_cast<Color>(settings.color);
    const auto active = static_cast<Color>(settings.active), inactive = static_cast<Color>(settings.inactive);
    const float opacity = Unit(settings.opacity) * (frame.live ? 1 : frame.transition);
    const auto glow = Unit(settings.glow);
    const float phase = frame.phase;
    const float w = zone.right - zone.left, h = zone.bottom - zone.top;
    const float cx = (zone.left + zone.right) / 2, cy = (zone.top + zone.bottom) / 2;
    const float base = static_cast<float>(settings.size);
    const float size = std::clamp(base * (style == 12 ? 1.48f : style == 14 ? 1.25f : 1.0f), 12.0f, h * 0.50f);
    const auto family = style == 10 || style == 13 ? L"Consolas" : LyricFont(settings);
    const auto weight = style == 7 ? DWRITE_FONT_WEIGHT_LIGHT : Weight(settings);
    const auto center = DWRITE_TEXT_ALIGNMENT_CENTER;
    const auto text = [&](std::wstring_view value, Rect box, float pixels, Color color, float alpha, float light) {
        surface.StyledLine(value, box, family, pixels, weight, center, color, halo, opacity * alpha, light * glow,
                           {}, static_cast<float>(settings.letterSpacing), Unit(settings.shadow));
    };
    const auto say = [&](std::wstring_view value, float x, float y, float width, float pixels, Color color, float alpha, float light) {
        text(value, Box(x - width / 2, y - pixels, width, pixels * 2), pixels, color, alpha, light);
    };
    const auto subtitle = [&](std::wstring_view value, float x, float y, float width, float amount) {
        say(DisplayText(value, settings.uppercase != 0), x, y, width, size * 0.58f, inactive, amount, 0);
    };
    if (frame.cue.text.empty() || opacity <= 0) return;
    auto words = Words(surface, frame, settings, zone, family, size);
    if (words.empty()) return;
    float left = zone.right, right = zone.left, top = zone.bottom, bottom = zone.top;
    int current = -1;
    int64_t nextWord = frame.cue.end;
    for (size_t index = 0; index < words.size(); ++index) {
        const auto& word = words[index];
        left = std::min(left, word.x - word.width / 2);
        right = std::max(right, word.x + word.width / 2);
        top = std::min(top, word.y - size / 2);
        bottom = std::max(bottom, word.y + size / 2);
        if (!frame.cue.PlaybackWords().empty() && word.hit <= frame.time && (frame.cue.words.empty() || frame.time < word.end)) current = static_cast<int>(index);
        if (word.hit > frame.time) nextWord = std::min(nextWord, word.hit);
    }
    const auto lineWidth = right - left;
    const auto currentWord = current >= 0 ? &words[static_cast<size_t>(current)] : nullptr;
    const auto activeEnd = currentWord ? std::min(nextWord, currentWord->end) : INT64_MAX;
    const float progress = !frame.frozen && currentWord && activeEnd != INT64_MAX && activeEnd > currentWord->hit ?
        Clamp(static_cast<float>(frame.time - currentWord->hit) / static_cast<float>(activeEnd - currentWord->hit)) : 1.0f;
    const float lineProgress = frame.cue.end != INT64_MAX && frame.cue.end > frame.cue.start ?
        Clamp(static_cast<float>(frame.time - frame.cue.start) / static_cast<float>(frame.cue.end - frame.cue.start)) : 0;
    const auto panel = [&](float paddingX, float paddingY, float tail) {
        return Rect{std::max(zone.left, left - paddingX), std::max(zone.top, top - paddingY),
                    std::min(zone.right, right + paddingX), std::min(zone.bottom, bottom + paddingY + tail)};
    };
    if (style == 5 || style == 15 || style == 16) {
        const float arrive = frame.transition, row = size * 1.4f * Unit(settings.lineSpacing);
        if (style == 16) surface.Glow({cx, cy}, std::min(160.0f, w * 0.25f), 0x030305, opacity * Unit(settings.panelOpacity));
        if (style == 15) {
            surface.Line({zone.left + w * 0.12f, cy + row * 0.55f}, {zone.right - w * 0.12f, cy + row * 0.55f}, accent, opacity * 0.62f);
            subtitle(frame.previous, cx - w * (0.36f + 0.10f * arrive), cy, w * 0.31f, 0.40f);
            subtitle(frame.next, cx + w * (0.36f + 0.10f * arrive), cy, w * 0.31f, 0.40f);
            Star(surface, {left + lineWidth * lineProgress, cy + row * 0.55f}, 4, accent, opacity);
        } else {
            subtitle(frame.previous, cx, cy - row * (0.65f + 0.35f * arrive), w * 0.87f, style == 5 ? 0.57f : 0.27f);
            subtitle(frame.next, cx, cy + row * (1.35f - 0.35f * arrive), w * 0.87f, style == 5 ? 0.48f : 0.23f);
        }
    }
    if (style == 6) {
        const auto box = panel(28, 12, 5);
        surface.Fill(box, 0, (box.bottom - box.top) / 2, opacity * Unit(settings.panelOpacity));
        surface.Line({box.left + 21, box.bottom - 4}, {std::lerp(box.left + 21, box.right - 21, lineProgress), box.bottom - 4}, accent, opacity * 0.85f);
    } else if (style == 7) {
        const float width = std::min(lineWidth, size * 7), y = bottom + size * 0.28f;
        surface.Line({cx - width / 2, y}, {cx + width / 2, y}, inactive, opacity * 0.30f);
        surface.Line({cx - width / 2, y}, {cx - width / 2 + width * lineProgress, y}, active, opacity);
    } else if (style == 8) {
        const auto box = panel(44, 26, frame.next.empty() ? 0.0f : size);
        surface.Fill(box, static_cast<Color>(settings.backgroundA), 22, opacity * Unit(settings.panelOpacity) * 0.83f);
        surface.ColorGradient(box, 22, 0x727783, 0x222631, opacity * 0.28f, false);
        surface.Outline(box, Mix(0xffffff, accent, 0.3f), 22, opacity * 0.51f);
        subtitle(frame.next, cx, box.bottom - size * 0.56f, box.right - box.left - 36, 0.49f);
    } else if (style == 12) {
        const auto half = (lineWidth / 2 + 30) * frame.transition;
        for (const auto y : {top - size * 0.33f, bottom + size * 0.33f}) {
            surface.Line({cx - half, y}, {cx + half, y}, accent, opacity * 0.55f);
        }
    } else if (style == 13) {
        const auto box = panel(std::max(45.0f, (360.0f - lineWidth) / 2), 30, 20);
        surface.Fill(box, Mix(0x08080a, accent, 0.1f), 8, opacity * Unit(settings.panelOpacity));
        surface.Outline(box, accent, 8, opacity * 0.9f);
        surface.Outline({box.left + 5, box.top + 5, box.right - 5, box.bottom - 5}, accent, 4, opacity * 0.3f);
        if(!frame.track.empty()) {
            surface.Text(DisplayText(frame.track, true), {box.left + 26, box.top + 8, box.right - 65, box.top + 30}, Font::Small, ink, opacity);
            wchar_t clock[20]{};
            const auto seconds = std::max<int64_t>(0, frame.position / 1000);
            swprintf_s(clock, L"%02lld:%02lld", seconds / 60, seconds % 60);
            surface.Text(clock, {box.right - 65, box.top + 8, box.right - 13, box.top + 30}, Font::Small, ink, opacity,
                         DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
        surface.Triangle({box.left+13, box.top+14}, {box.left+13, box.top+22}, {box.left+20, box.top+18}, accent, opacity);
        const auto step = (box.right - box.left - 28) / 28;
        const auto songProgress = frame.duration > 0 ? Clamp(static_cast<float>(frame.position) / static_cast<float>(frame.duration)) : 0;
        for (int i = 0; i < 28; ++i) {
            surface.Fill(Box(box.left + 14 + static_cast<float>(i) * step, box.bottom - 19, step - 2, 5),
                         accent, 0, opacity * (static_cast<float>(i) < songProgress * 28 ? 0.95f : 0.22f));
        }
        for (float y = box.top + 4; y < box.bottom - 3; y += 3) {
            surface.Line({box.left + 4, y}, {box.right - 4, y}, 0, opacity * 0.20f);
        }
    } else if (style == 4) {
        const float start = std::max(zone.left, left - 45), end = std::min(zone.right, right + 45);
        const auto wave = [&](float x) { return bottom + size * 0.55f + std::sin(phase * 2.2f - x / 90) * 12; };
        for (float x = start; x + 13 < end; x += 13) {
            const float part = (x - start) / std::max(1.0f, end - start);
            const auto color = Mix(accent, halo, part);
            const auto envelope = std::sin(Pi * part);
            surface.Glow({x, wave(x)}, 12, color, opacity * envelope * 0.23f);
            surface.Line({x, wave(x)}, {x + 13, wave(x + 13)}, color, opacity * envelope * 0.86f);
        }
    } else if (style == 11) {
        const float start = std::max(zone.left, left - 26), end = std::min(zone.right, right + 26);
        const int count = std::max(12, static_cast<int>((end - start) / 12));
        const float step = (end - start) / static_cast<float>(count);
        const auto kick = currentWord ? 0.32f + 0.68f * std::exp(-static_cast<float>(frame.time - currentWord->hit) / 230) : 0.32f;
        for (int i = 0; i < count; ++i) {
            const auto n = static_cast<float>(i);
            const auto edge = std::pow(std::sin(Pi * (n + 0.5f) / static_cast<float>(count)), 0.6f);
            const auto wobble = 0.55f + 0.45f * std::sin(phase * 7.3f + n * 1.31f);
            const auto height = 4 + size * 2.3f * kick * edge * wobble;
            const auto x = start + n * step + step * 0.18f;
            const auto color = Mix(accent, halo, n / static_cast<float>(count));
            surface.Fill(Box(x, bottom + 7, step * 0.65f, height), color, 0, opacity * 0.80f);
            surface.Fill(Box(x, top - 9 - height * 0.45f, step * 0.65f, height * 0.45f), color, 0, opacity * 0.23f);
        }
    }
    for (size_t index = 0; index < words.size(); ++index) {
        const auto& word = words[index];
        const float n = static_cast<float>(index);
        const bool lit = frame.time >= word.hit;
        const bool now = &word == currentWord;
        const bool reveal = style == 1 || style == 3 || style == 6 || style == 10 || style == 12 || style == 14;
        if (!lit && reveal) continue;
        float x = word.x, y = word.y, pixels = size;
        float alpha = lit ? 1.0f : 0.46f, light = lit ? 0.75f : 0;
        Color color = now ? active : lit ? ink : inactive;
        if (style == 1 || style == 3) {
            x += std::sin(phase * 0.90f + n * 1.7f) * (style == 1 ? 3 : 6);
            y += std::cos(phase * 0.70f + n) * 3 - (style == 3 ? std::min(15.0f, phase * 2) : 0);
            if (style == 1) {
                const Point star{x, y - size * 0.76f};
                Star(surface, star, now ? 12 : 5 + std::sin(phase * 3.1f + n * 2.3f), accent, opacity * 0.80f);
                if (settings.links && index && frame.time >= words[index - 1].hit && words[index - 1].x < x &&
                    std::abs(words[index - 1].y - y) < size * 2.4f) {
                    const auto& before = words[index - 1];
                    surface.Line({before.x, before.y - size * 0.76f}, star, accent, opacity * 0.36f);
                }
            } else if (now) surface.Glow({x, y}, size * 1.9f, accent, opacity * 0.45f);
            pixels *= now ? 1.14f : 1.0f;
        }
        if (style == 4) y += std::sin(phase * 2.2f - x / 90) * 14;
        if (style == 7) light = 0;
        if (style == 9) {
            light = lit ? (now ? 1.7f : 1.0f) : 0.15f;
            alpha *= now ? 0.86f + std::sin(phase * 9) * 0.14f : 1.0f;
        }
        if (style == 14) pixels *= (now ? 1.28f : 0.84f + 0.11f * std::sin(n * 2.1f));
        if (style == 16 && !now) alpha *= frame.cue.PlaybackWords().empty() ? 1.0f : 0.46f;
        const auto width = word.width + std::max(18.0f, word.width * (pixels / size - 1) + 14);
        const bool wipe = now && (style == 2 || style == 10 || style == 15);
        if (wipe) {
            if (style != 10) say(word.label, x, y, width, pixels, color, 0.88f * alpha, 0.3f);
            const auto wordLeft = x - word.width / 2;
            float revealWidth = word.width * progress;
            if (style == 10) {
                // Start with a visible glyph at the authored onset. Any typing motion is inside this timed span.
                const size_t first = IS_HIGH_SURROGATE(word.label.front()) ? 2 : 1;
                const auto firstGlyph = surface.MeasureLine(std::wstring_view(word.label).substr(0, first), family, pixels, weight,
                                                            static_cast<float>(settings.letterSpacing));
                revealWidth = std::min(word.width, std::max(firstGlyph, word.width * Clamp(progress * 1.6f)));
            }
            surface.Clip({wordLeft - 4, y - pixels, wordLeft + revealWidth + 4, y + pixels});
            say(word.label, x, y, width, pixels, style == 2 ? accent : color, alpha, light);
            surface.Unclip();
            if (style == 2) Star(surface, {wordLeft + word.width * progress, y - size * (0.55f + 0.43f * std::sin(Pi * progress))},
                                 5, accent, opacity);
            if (style == 10) surface.Fill(Box(wordLeft + revealWidth + 3, y - pixels * 0.4f, pixels * 0.35f, pixels * 0.82f),
                                          active, 1, opacity * (progress < 0.75f || std::sin(phase * 6.5f) > 0 ? 0.88f : 0.30f));
        } else say(word.label, x, y, width, pixels, color, alpha, light);
        if (style == 14 && now) {
            const auto x0 = x - word.width * 0.45f;
            surface.Line({x0, y + pixels * 0.54f}, {x0 + word.width * 0.90f * progress, y + pixels * 0.54f}, accent, opacity);
        }
    }
    if ((style == 1 || style == 3) && settings.sparkles) {
        for (int i = 0; i < 24; ++i) {
            const float n = static_cast<float>(i);
            const auto x = cx + std::sin(n * 9.373f) * std::min(w * 0.45f, lineWidth * 0.70f + 60);
            const auto y = cy + std::cos(n * 7.193f) * std::min(h * 0.40f, size * 2.6f);
            surface.Circle({x, y}, 0.6f + 0.9f * std::abs(std::sin(n)), 0xffffff, opacity * (0.16f + 0.15f * std::sin(phase * 2 + n)));
        }
    }
    if (style == 2) subtitle(frame.next, cx, std::min(zone.bottom - size * 0.30f, bottom + size * 0.78f), w * 0.80f, 0.42f);
}
