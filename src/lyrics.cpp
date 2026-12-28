#include "lyrics.h"

#include <shobjidl.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <fstream>
#include <iomanip>
#include <optional>
#include <regex>
#include <sstream>

#pragma comment(lib, "Normaliz.lib")

namespace {
using Microsoft::WRL::ComPtr;
constexpr size_t MaxFile = 2 * 1024 * 1024, MaxEntries = 256, MaxCues = 12000;

std::wstring_view Trim(std::wstring_view text) {
    const auto first = text.find_first_not_of(L" \t\r\n");
    if (first == std::wstring_view::npos) return {};
    return text.substr(first, text.find_last_not_of(L" \t\r\n") - first + 1);
}

std::wstring_view Pop(std::wstring_view& text, wchar_t delimiter) {
    const auto split = text.find(delimiter);
    const auto value = text.substr(0, split);
    text = split == std::wstring_view::npos ? std::wstring_view{} : text.substr(split + 1);
    return value;
}

std::optional<int64_t> Integer(std::wstring_view text, size_t maximumDigits = 6) {
    if (text.empty() || text.size() > maximumDigits) return {};
    int64_t value = 0;
    for (const auto c : text) {
        if (c < L'0' || c > L'9') return {};
        value = value * 10 + c - L'0';
    }
    return value;
}

std::optional<int64_t> Timestamp(std::wstring_view value, bool lrc = true) {
    const auto major = Integer(Pop(value, L':'));
    if (!major || value.empty()) return {};
    int64_t minutes = *major;
    if (!lrc && value.find(L':') != std::wstring_view::npos) {
        const auto middle = Integer(Pop(value, L':'), 2);
        if (!middle || *middle >= 60) return {};
        minutes = *major * 60 + *middle;
    }
    const auto split = value.find_first_of(lrc ? L".:" : L".,");
    const auto seconds = Integer(value.substr(0, split), 2);
    if (!seconds || *seconds >= 60) return {};
    int64_t fraction = 0;
    if (split != std::wstring_view::npos) {
        const auto digits = value.substr(split + 1);
        const auto parsed = Integer(digits, 3);
        if (!parsed) return {};
        fraction = *parsed * (digits.size() == 1 ? 100 : digits.size() == 2 ? 10 : 1);
    }
    return (minutes * 60 + *seconds) * 1000 + fraction;
}

LyricCue StampedCue(std::wstring_view value, int64_t start, bool enhanced, bool lrc = true) {
    LyricCue cue;
    cue.start = start;
    std::optional<int64_t> wordTime;
    while (!value.empty() && cue.text.size() < 4096) {
        if (value.front() == L'<') {
            const auto end = value.find(L'>');
            if (end != std::wstring_view::npos && end < 20) {
                if (const auto stamp = Timestamp(value.substr(1, end - 1), lrc)) {
                    if (!cue.words.empty() && *stamp > cue.words.back().time) cue.words.back().end = *stamp;
                    wordTime = enhanced && *stamp >= start && (cue.words.empty() || *stamp >= cue.words.back().time) ? stamp : std::nullopt;
                    value.remove_prefix(end + 1);
                    continue;
                }
            }
        }
        const auto stop = value.find(L'<', 1);
        const auto run = value.substr(0, std::min(stop, 4096 - cue.text.size()));
        const auto words = Trim(run);
        if (wordTime && !words.empty()) {
            cue.words.push_back({*wordTime, static_cast<uint32_t>(cue.text.size() + (words.data() - run.data())),
                                 static_cast<uint32_t>(words.size())});
        }
        cue.text.append(run);
        value.remove_prefix(run.size());
    }
    return cue;
}

void EstimateWords(LyricCue& cue) {
    if (!cue.words.empty() || cue.text.empty()) return;
    // Port of standalone render.py reveal_times and word_state. The player position indexes this line-relative schedule.
    size_t remaining = 0;
    for (size_t at = 0; at < cue.text.size();) {
        while (at < cue.text.size() && iswspace(cue.text[at])) ++at;
        if (at == cue.text.size()) break;
        const auto start = at;
        size_t length = 0;
        while (at < cue.text.size() && !iswspace(cue.text[at])) {
            if (!IS_LOW_SURROGATE(cue.text[at])) ++length;
            ++at;
        }
        cue.estimatedWords.push_back({static_cast<int64_t>(remaining), static_cast<uint32_t>(start), static_cast<uint32_t>(at - start)});
        remaining += length + 2;
    }
    if (!remaining) return;
    const auto length = cue.end == INT64_MAX ? 6000 : cue.end - cue.start;
    const auto span = std::max(600.0, std::min(0.8 * static_cast<double>(length), 420.0 * static_cast<double>(cue.estimatedWords.size()) + 400.0));
    for (auto& word : cue.estimatedWords) word.time = cue.start + static_cast<int64_t>(std::llround(span * static_cast<double>(word.time) / static_cast<double>(remaining)));
    for (size_t index = 1; index < cue.estimatedWords.size(); ++index) cue.estimatedWords[index - 1].end = cue.estimatedWords[index].time;
    cue.estimatedWords.back().end = cue.estimatedWords.back().time + 500;
}

std::wstring UTF16(std::string_view bytes) {
    if (bytes.starts_with("\xef\xbb\xbf")) bytes.remove_prefix(3);
    const auto len = static_cast<int>(bytes.size());
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), len, nullptr, 0);
    std::wstring value(static_cast<size_t>(size), L'\0');
    if (size) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), len, value.data(), size);
    return value;
}

std::string UTF8(std::wstring_view value) {
    const auto len = static_cast<int>(value.size());
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), len, nullptr, 0, nullptr, nullptr);
    std::string bytes(static_cast<size_t>(size), '\0');
    if (size) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), len, bytes.data(), size, nullptr, nullptr);
    return bytes;
}

std::wstring DecodeFile(std::string_view bytes) {
    const bool little = bytes.starts_with("\xff\xfe"), big = bytes.starts_with("\xfe\xff");
    if (!little && !big) return UTF16(bytes);
    bytes.remove_prefix(2);
    if (bytes.size() % 2) return {};
    std::wstring text;
    text.reserve(bytes.size() / 2);
    for (size_t index = 0; index < bytes.size(); index += 2) {
        const auto lo = static_cast<unsigned char>(bytes[index + (big ? 1 : 0)]);
        const auto hi = static_cast<unsigned char>(bytes[index + (little ? 1 : 0)]);
        text.push_back(static_cast<wchar_t>((hi << 8) | lo));
    }
    return text;
}

std::wstring Key(std::wstring_view text) {
    text = Trim(text);
    std::wstring value(text);
    if (!text.empty()) LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, text.data(), static_cast<int>(text.size()),
                                     value.data(), static_cast<int>(value.size()), nullptr, nullptr, 0);
    for (auto& c : value) if (c == L'\t' || c == L' ') c = L' ';
    value.erase(std::unique(value.begin(), value.end(), [](auto a, auto b) { return a == L' ' && b == L' '; }), value.end());
    for (const auto* suffix : {L" (official music video)", L" (official video)", L" (official audio)", L" (lyrics)", L" - topic"}) {
        if (value.ends_with(suffix)) { value.resize(value.size() - std::wstring_view(suffix).size()); break; }
    }
    return value;
}

bool Field(std::wstring_view value) { return value.size() <= 180 && value.find_first_of(L"\r\n\t") == std::wstring_view::npos; }

INT_PTR CALLBACK EntryDialog(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        const auto* entry = reinterpret_cast<const LyricsLibrary::Entry*>(lParam);
        SetWindowLongPtrW(dialog, DWLP_USER, lParam);
        SendDlgItemMessageW(dialog, 401, EM_SETLIMITTEXT, 180, 0);
        SendDlgItemMessageW(dialog, 402, EM_SETLIMITTEXT, 180, 0);
        SetDlgItemTextW(dialog, 401, entry->title.c_str());
        SetDlgItemTextW(dialog, 402, entry->artist.c_str());
        SetDlgItemTextW(dialog, 403, entry->file.filename().c_str());
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    if (LOWORD(wParam) == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
    if (LOWORD(wParam) != IDOK) return FALSE;
    wchar_t title[181]{}, artist[181]{};
    GetDlgItemTextW(dialog, 401, title, ARRAYSIZE(title));
    GetDlgItemTextW(dialog, 402, artist, ARRAYSIZE(artist));
    if (Trim(title).empty()) return TRUE;
    auto& entry = *reinterpret_cast<LyricsLibrary::Entry*>(GetWindowLongPtrW(dialog, DWLP_USER));
    entry.title = Trim(title);
    entry.artist = Trim(artist);
    EndDialog(dialog, IDOK);
    return TRUE;
}
}

TimedLyrics ParseTimedLyrics(std::wstring_view content) {
    TimedLyrics result;
    while (!content.empty() && result.cues.size() < MaxCues) {
        auto line = Trim(Pop(content, L'\n'));
        if (line.starts_with(L"[ti:") && line.ends_with(L']')) result.title = Trim(line.substr(4, line.size() - 5));
        if (line.starts_with(L"[ar:") && line.ends_with(L']')) result.artist = Trim(line.substr(4, line.size() - 5));
        if (line.starts_with(L"[offset:") && line.ends_with(L']')) {
            auto value = Trim(line.substr(8, line.size() - 9));
            const bool negative = value.starts_with(L'-');
            if (negative || value.starts_with(L'+')) value.remove_prefix(1);
            if (const auto offset = Integer(value)) result.offset = negative ? -*offset : *offset;
        }
        std::vector<int64_t> stamps;
        while (line.starts_with(L'[') && stamps.size() < 128) {
            const auto close = line.find(L']');
            if (close == std::wstring_view::npos || close > 20) break;
            const auto time = Timestamp(line.substr(1, close - 1));
            if (!time) break;
            stamps.push_back(*time);
            line.remove_prefix(close + 1);
        }
        if (!stamps.empty()) {
            for (size_t index = 0; index < stamps.size() && result.cues.size() < MaxCues; ++index) {
                result.cues.push_back(StampedCue(Trim(line), stamps[index], index == 0));
            }
            continue;
        }
        const auto arrow = line.find(L" --> ");
        if (arrow == std::wstring_view::npos) continue;
        const auto start = Timestamp(Trim(line.substr(0, arrow)), false);
        auto closing = Trim(line.substr(arrow + 5));
        const auto end = Timestamp(Pop(closing, L' '), false);
        if (!start || !end || *end <= *start) continue;
        std::wstring text;
        while (!content.empty()) {
            const auto part = Trim(Pop(content, L'\n'));
            if (part.empty()) break;
            if (text.size() + part.size() + 1 > 4096) continue;
            if (!text.empty()) text += L' ';
            text += part;
        }
        if (!text.empty()) {
            auto cue = StampedCue(text, *start, true, false);
            cue.end = *end;
            result.cues.push_back(std::move(cue));
        }
    }
    std::stable_sort(result.cues.begin(), result.cues.end(), [](const auto& a, const auto& b) { return a.start < b.start; });
    for (size_t index = 1; index < result.cues.size(); ++index) {
        auto& prior = result.cues[index - 1];
        prior.end = std::min(prior.end, result.cues[index].start);
    }
    for (auto& cue : result.cues) {
        std::erase_if(cue.words, [&](const auto& word) { return word.time >= cue.end; });
        result.wordTimed |= !cue.words.empty();
        EstimateWords(cue);
    }
    return result;
}

int TimedLyrics::LineAt(int64_t milliseconds) const {
    const auto at = std::upper_bound(cues.begin(), cues.end(), milliseconds,
                                     [](auto time, const auto& cue) { return time < cue.start; });
    if (at == cues.begin() || milliseconds >= std::prev(at)->end) return -1;
    return static_cast<int>(at - cues.begin() - 1);
}

std::shared_ptr<const TimedLyrics> ReadTimedLyrics(const std::filesystem::path& file) {
    std::error_code error;
    const auto size = std::filesystem::file_size(file, error);
    if (error || !size || size > MaxFile) return {};
    std::ifstream source(file, std::ios::binary);
    std::string bytes(static_cast<size_t>(size), '\0');
    if (!source.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) return {};
    auto lyrics = ParseTimedLyrics(DecodeFile(bytes));
    if (std::none_of(lyrics.cues.begin(), lyrics.cues.end(), [](const auto& cue) { return !cue.text.empty(); })) return {};
    return std::make_shared<TimedLyrics>(std::move(lyrics));
}

namespace {
std::wstring Lowercase(std::wstring_view text) {
    if (text.empty()) return {};
    const auto units = static_cast<int>(text.size());
    const int count = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, text.data(), units, nullptr, 0, nullptr, nullptr, 0);
    if (count <= 0) return std::wstring(text);
    std::wstring lower(static_cast<size_t>(count), L'\0');
    return LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, text.data(), units, lower.data(), count, nullptr, nullptr, 0) ?
        lower : std::wstring(text);
}

bool StandaloneWordCharacter(std::wstring_view character) {
    WORD type[2]{}, detail[2]{};
    GetStringTypeW(CT_CTYPE1, character.data(), static_cast<int>(character.size()), type);
    GetStringTypeW(CT_CTYPE3, character.data(), static_cast<int>(character.size()), detail);
    const auto syntheticAlpha = (detail[0] & (C3_NONSPACING | C3_VOWELMARK)) != 0;
    return (type[0] & C1_DIGIT) || ((type[0] & C1_ALPHA) && !syntheticAlpha);
}

std::wstring Squash(std::wstring_view input) {
    if (input.empty()) return {};
    const auto count = static_cast<int>(input.size());
    const int capacity = NormalizeString(NormalizationKD, input.data(), count, nullptr, 0);
    std::wstring decomposed;
    if (capacity > 0) {
        decomposed.resize(static_cast<size_t>(capacity));
        const int units = NormalizeString(NormalizationKD, input.data(), count, decomposed.data(), capacity);
        if (units > 0) { decomposed.resize(static_cast<size_t>(units)); input = decomposed; }
    }
    const auto lower = Lowercase(input);
    std::wstring result;
    for (size_t index = 0; index < lower.size();) {
        const size_t units = IS_HIGH_SURROGATE(lower[index]) && index + 1 < lower.size() && IS_LOW_SURROGATE(lower[index + 1]) ? 2 : 1;
        const auto letter = std::wstring_view(lower).substr(index, units);
        if (StandaloneWordCharacter(letter)) result += letter;
        index += units;
    }
    return result;
}

std::pair<std::wstring, std::wstring> StandaloneCacheTrack(std::wstring title, std::wstring artist) {
    // Transliteration of clean_track and version_tags in the standalone overlay/lyrics.py.
    static const std::wregex noise(LR"(\s*[\(\[][^)\]]*\b(official|video|audio|lyrics?|visuali[sz]er|remaster\w*|hd|hq|4k|mv|explicit|full song|from)\b[^)\]]*[\)\]])");
    static const std::wregex bar(LR"(\s*[|｜].*$)"), dash(LR"(\s+[-–—]\s+)"),
        features(LR"(\s*[\(\[]?\s*\b(?:feat|ft|featuring)\b\.?\s+([^\)\]]*)[\)\]]?.*$)"),
        artistSuffix(LR"(\s*-\s*topic$|vevo$|\s*official$)"),
        qualifierEnd(LR"(\b(remix|rmx|mix|edit|slowed|sped ?up|speed ?up|reverb|nightcore|acoustic|instrumental|karaoke|demo|unplugged|lo-?fi|extended|bootleg|mashup|cover|8d|tv size|remaster\w*|version|mono|stereo|title track)(\s+(version|audio|\d{4}))?\s*$)"),
        qualifierStart(LR"(^(live(\s+(at|in|on|from)\b|\s*$|\s*/)|from\b|\d{4}\s+remaster))"),
        neutral(LR"(\b(official|video|audio|lyrics?|lyrical|visuali[sz]er|remaster\w*|hd|hq|4k|mv|explicit|clean|full (song|video|audio|version)|from|with|deluxe|bonus|mono|stereo|version|original mix|title track|soundtrack|ost|prod)\b)"),
        version(LR"(\b(slowed|sped ?up|speed ?up|nightcore|reverb|remix|rmx|mix|flip|bootleg|mashup|edit|extended|live|unplugged|concert|acoustic|stripped|instrumental|karaoke|off vocal|backing track|cover|tribute|originally performed|demo|lo-?fi|8d|tv size|tv ver)\b)");
    title = std::regex_replace(std::regex_replace(title, noise, L""), bar, L"");
    const auto isQualifier = [&](const auto& value) { return std::regex_search(value, qualifierEnd) || std::regex_search(value, qualifierStart); };
    const std::wsregex_token_iterator end;
    std::vector<std::wstring> kept;
    for (auto part = std::wsregex_token_iterator(title.begin(), title.end(), dash, -1); part != end; ++part) {
        auto value = part->str();
        if (!kept.empty() && isQualifier(value) && !std::regex_search(std::regex_replace(value, neutral, L" "), version)) continue;
        kept.push_back(std::move(value));
    }
    const auto trimmedArtist = std::regex_replace(artist, artistSuffix, L"");
    artist = Trim(trimmedArtist);
    size_t first = 0;
    if (kept.size() > 1 && !isQualifier(kept[1])) {
        const auto left = Squash(kept.front()), known = Squash(artist);
        if (artist.empty() || (!known.empty() && !left.empty() && (known.find(left) != known.npos || left.find(known) != left.npos))) {
            artist = Trim(kept.front());
            first = 1;
        }
    }
    std::wstring joined;
    for (size_t i = first; i < kept.size(); ++i) {
        if (i != first) joined += L" - ";
        joined += kept[i];
    }
    joined = std::regex_replace(joined, features, L"");
    const auto start = joined.find_first_not_of(L" -\"'");
    if (start == joined.npos) joined.clear();
    else joined = joined.substr(start, joined.find_last_not_of(L" -\"'") - start + 1);
    return {std::move(joined), std::move(artist)};
}

std::wstring CachePart(std::wstring_view input, bool legacy = false) {
    const auto value = Lowercase(input);
    std::wstring result;
    bool separator = false;
    for (size_t index = 0; index < value.size();) {
        const auto character = value[index];
        const size_t units = IS_HIGH_SURROGATE(character) && index + 1 < value.size() && IS_LOW_SURROGATE(value[index + 1]) ? 2 : 1;
        const auto letter = std::wstring_view(value).substr(index, units);
        WORD type[2]{};
        if (legacy) GetStringTypeW(CT_CTYPE1, letter.data(), static_cast<int>(letter.size()), type);
        if (character == L'_' || (legacy ? (type[0] & (C1_ALPHA | C1_DIGIT)) != 0 : StandaloneWordCharacter(letter))) {
            result += letter;
            separator = false;
        } else if (!separator) {
            result.push_back(L'_');
            separator = true;
        }
        index += units;
    }
    return result;
}

std::wstring CacheKey(std::wstring_view title, std::wstring_view artist, bool legacy = false) {
    auto key = CachePart(std::wstring(artist) + L"_" + std::wstring(title), legacy);
    size_t points = 0;
    for (size_t index = 0; index < key.size(); ++index) {
        if (!IS_LOW_SURROGATE(key[index]) && points++ == 120) { key.resize(index); break; }
    }
    return key;
}

std::vector<std::wstring> ArtistNames(const std::wstring& artist) {
    // Keep the standalone's credit separators and the complete credit as an exact name.
    static const std::wregex separators(LR"(,|&|/| x | feat\.? | ft\.? | and )");
    std::vector<std::wstring> names;
    const std::wsregex_token_iterator end;
    for (auto part = std::wsregex_token_iterator(artist.begin(), artist.end(), separators, -1); part != end; ++part) {
        const auto token = part->str();
        const auto trimmed = Trim(token);
        if (!trimmed.empty() && std::find(names.begin(), names.end(), trimmed) == names.end()) names.emplace_back(trimmed);
    }
    if (!artist.empty() && std::find(names.begin(), names.end(), artist) == names.end()) names.emplace_back(artist);
    return names;
}

int CacheArtistScore(std::wstring_view fileArtist, std::span<const std::wstring> artists) {
    const auto words = L"_" + std::wstring(fileArtist) + L"_";
    int count = 0;
    for (const auto& name : artists) {
        const auto key = CachePart(name);
        if (!key.empty() && (key == fileArtist || (Squash(name).size() >= 4 && words.find(L"_" + key + L"_") != words.npos))) ++count;
    }
    return count;
}

std::wstring CatalogueTitle(const std::wstring& title) {
    // The standalone's analyse() strips these only after checking version qualifiers.
    static const std::wregex trailing(LR"((\s+(official|music|full|lyrics?|lyrical))*\s+(lyrics?|lyrical|video|audio|visuali[sz]er|hd|hq|4k)(\s+song)?\s*$)");
    static const std::wregex hashes(LR"(#\w+)");
    return std::wstring(Trim(std::regex_replace(std::regex_replace(title, hashes, L" "), trailing, L"")));
}

bool RegularLocalFile(const std::filesystem::path& path) {
    const auto flags = GetFileAttributesW(path.c_str());
    return flags != INVALID_FILE_ATTRIBUTES && !(flags & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

bool Fits(const TimedLyrics& lyrics, int64_t duration) {
    if (lyrics.cues.empty()) return false;
    const auto last = std::find_if(lyrics.cues.rbegin(), lyrics.cues.rend(), [](const auto& cue) { return !cue.text.empty(); });
    return last != lyrics.cues.rend() && (duration <= 0 || last->start <= duration + 3000);
}

std::shared_ptr<const TimedLyrics> ReadCache(const std::filesystem::path& path, int64_t duration, std::stop_token stop) {
    if (!RegularLocalFile(path)) return {};
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || !size || size > MaxFile) return {};
    std::ifstream source(path, std::ios::binary);
    std::string raw(static_cast<size_t>(size), '\0');
    if (!source.read(raw.data(), static_cast<std::streamsize>(raw.size()))) return {};
    using namespace winrt::Windows::Data::Json;
    JsonArray rows;
    if (!JsonArray::TryParse(UTF16(raw), rows) || rows.Size() > MaxCues) return {};
    TimedLyrics lyrics;
    size_t textLines = 0;
    for (const auto& entry : rows) {
        if (stop.stop_requested()) return {};
        if (entry.ValueType() != JsonValueType::Array) return {};
        const auto row = entry.GetArray();
        if (row.Size() != 2 || row.GetAt(0).ValueType() != JsonValueType::Number ||
            row.GetAt(1).ValueType() != JsonValueType::String) return {};
        const auto seconds = row.GetNumberAt(0);
        const auto text = row.GetStringAt(1);
        if (!std::isfinite(seconds) || seconds < 0 || seconds > 86400 || text.size() > 4096) return {};
        const auto timestamp = static_cast<int64_t>(std::llround(seconds * 1000));
        if (!lyrics.cues.empty() && timestamp < lyrics.cues.back().start) return {};
        if (!lyrics.cues.empty()) lyrics.cues.back().end = timestamp;
        lyrics.cues.push_back({timestamp, INT64_MAX, std::wstring(text), {}});
        if (!Trim(text).empty()) ++textLines;
    }
    if (textLines < 4 || !Fits(lyrics, duration)) return {};
    for (auto& cue : lyrics.cues) EstimateWords(cue);
    return std::make_shared<TimedLyrics>(std::move(lyrics));
}

int FolderScore(const std::filesystem::path& file, std::wstring_view title, std::wstring_view artist,
                std::wstring_view cleanedTitle, std::span<const std::wstring> artists) {
    const auto stem = Key(file.stem().wstring());
    const auto pair = std::wstring(artist) + L" - " + std::wstring(title);
    const auto reverse = std::wstring(title) + L" - " + std::wstring(artist);
    const int nameScore = stem == pair || stem == reverse ? 2 : stem == title &&
        (Key(file.parent_path().filename().wstring()) == artist || Key(file.parent_path().parent_path().filename().wstring()) == artist) ? 1 : 0;
    // Metadata beats filenames. Limit header reads when checking a folder with unrelated files.
    std::ifstream stream(file, std::ios::binary);
    char bytes[4096];
    stream.read(bytes, sizeof(bytes));
    const auto head = DecodeFile({bytes, static_cast<size_t>(stream.gcount())});
    std::wstring_view rest = head;
    std::wstring taggedTitle, taggedArtist;
    while (!rest.empty()) {
        const auto line = Trim(Pop(rest, L'\n'));
        if (line.starts_with(L"[ti:") && line.ends_with(L']')) taggedTitle = Key(line.substr(4, line.size() - 5));
        if (line.starts_with(L"[ar:") && line.ends_with(L']')) taggedArtist = Key(line.substr(4, line.size() - 5));
    }
    if (taggedTitle.empty() && taggedArtist.empty()) return nameScore;
    const bool exactTitle = taggedTitle == title;
    const auto [tagTitle, tagArtist] = StandaloneCacheTrack(taggedTitle, taggedArtist);
    if (!taggedTitle.empty() && !exactTitle && (tagTitle.empty() || CatalogueTitle(tagTitle) != cleanedTitle)) return 0;
    const bool exactArtist = taggedArtist == artist;
    int overlap = 0;
    for (const auto& found : ArtistNames(tagArtist)) {
        if (CacheArtistScore(CachePart(found), artists)) ++overlap;
    }
    if (!taggedArtist.empty() && !exactArtist && !overlap) return 0;
    if (exactTitle && exactArtist && !taggedArtist.empty()) return 3;
    return !taggedTitle.empty() && (exactArtist || overlap) && !taggedArtist.empty() ? std::max(1, nameScore) : nameScore;
}
}

std::shared_ptr<const TimedLyrics> FindFolderLyrics(const std::filesystem::path& folder, std::wstring_view rawTitle,
                                                    std::wstring_view rawArtist, int64_t duration, std::stop_token stop) {
    auto title = Key(rawTitle), artist = Key(rawArtist);
    const auto dash = title.find(L" - ");
    if (dash != std::wstring::npos && (artist.empty() || title.substr(0, dash) == artist)) {
        artist = title.substr(0, dash);
        title.erase(0, dash + 3);
    }
    const auto drive = folder.is_absolute() ? GetDriveTypeW(folder.root_path().c_str()) : DRIVE_UNKNOWN;
    if (title.empty() || (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE && drive != DRIVE_RAMDISK && drive != DRIVE_CDROM)) return {};
    const auto [cacheTitle, cacheArtist] = StandaloneCacheTrack(Lowercase(Trim(rawTitle)), Lowercase(Trim(rawArtist)));
    const auto cleanTitle = CatalogueTitle(cacheTitle.empty() ? title : cacheTitle);
    const auto artists = ArtistNames(cacheArtist.empty() ? artist : cacheArtist);
    const std::wstring keys[]{CacheKey(cacheTitle.empty() ? title : cacheTitle, cacheArtist), CacheKey(title, artist),
                              CacheKey(cacheTitle.empty() ? title : cacheTitle, cacheArtist, true), CacheKey(title, artist, true)};
    std::shared_ptr<const TimedLyrics> cache;
    for (const auto& key : keys) {
        if (stop.stop_requested()) return {};
        try {
            // Like the standalone, trust a direct cache key. Its JSON stores no recording duration.
            cache = ReadCache(folder / (key + L".json"), 0, stop);
            if (cache) break;
        } catch (const winrt::hresult_error&) { /* Continue to the next local candidate. */ }
    }
    std::error_code error;
    std::filesystem::recursive_directory_iterator entry(folder, std::filesystem::directory_options::skip_permission_denied, error), end;
    std::shared_ptr<const TimedLyrics> best;
    int score = 0;
    bool ambiguous = false;
    std::shared_ptr<const TimedLyrics> alternate;
    int alternateScore = 0;
    bool ambiguousAlternate = false;
    const auto cacheSuffix = L"_" + CachePart(cleanTitle);
    for (size_t examined = 0; !error && entry != end && examined < 4000 && !stop.stop_requested(); ++examined, entry.increment(error)) {
        const auto& path = entry->path();
        const auto extension = Key(path.extension().wstring());
        if (extension == L".json" && entry.depth() == 0) {
            if (!cache && !artists.empty()) {
                const auto stem = Lowercase(path.stem().wstring());
                if (cacheSuffix.size() > 1 && stem.size() > cacheSuffix.size() && stem.ends_with(cacheSuffix)) {
                    const auto rank = CacheArtistScore(std::wstring_view(stem).substr(0, stem.size() - cacheSuffix.size()), artists);
                    if (rank > 0 && rank >= alternateScore) {
                        try {
                            if (auto matched = ReadCache(path, duration, stop)) {
                                if (rank == alternateScore) ambiguousAlternate = true;
                                else { alternate = std::move(matched); alternateScore = rank; ambiguousAlternate = false; }
                            }
                        } catch (const winrt::hresult_error&) { /* Ignore a corrupt alternative. */ }
                    }
                }
            }
            entry.disable_recursion_pending();
            continue;
        }
        const auto flags = GetFileAttributesW(path.c_str());
        if (entry.depth() >= 5 || flags == INVALID_FILE_ATTRIBUTES || (flags & FILE_ATTRIBUTE_REPARSE_POINT)) entry.disable_recursion_pending();
        if (flags == INVALID_FILE_ATTRIBUTES || (flags & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) continue;
        if (extension != L".lrc" && extension != L".elrc" && extension != L".txt" && extension != L".srt" && extension != L".vtt") continue;
        const int rank = FolderScore(path, title, artist, cleanTitle, artists);
        if (rank == 0 || rank < score - 3) continue;
        const auto found = ReadTimedLyrics(path);
        if (!found || !Fits(*found, duration)) continue;
        if (cache && !found->wordTimed) continue;
        const int priority = rank + (found->wordTimed ? 3 : 0);
        if (priority < score) continue;
        if (priority == score) { ambiguous = true; continue; }
        best = found;
        score = priority;
        ambiguous = false;
    }
    if (stop.stop_requested()) return {};
    if (best && !ambiguous) return best;
    return cache ? cache : !ambiguousAlternate ? alternate : nullptr;
}

LyricsLibrary::LyricsLibrary(const std::filesystem::path& profile) {
    if (!profile.empty()) path_ = profile / L"lyrics-library.txt";
}

bool LyricsLibrary::Load() {
    if (path_.empty()) return false;
    std::error_code error;
    const auto folderFile = path_.parent_path() / L"lyrics-folder.txt";
    if (const auto bytes = std::filesystem::file_size(folderFile, error); !error && bytes <= 16000) {
        std::ifstream saved(folderFile);
        std::string folder;
        if (std::getline(saved, folder)) folder_ = UTF16(folder);
    }
    error.clear();
    if (!std::filesystem::exists(path_, error)) return !error;
    if (std::filesystem::file_size(path_, error) > MaxFile || error) return false;
    std::ifstream source(path_);
    std::string line;
    if (!std::getline(source, line) || line != "version=1") return false;
    std::vector<Entry> loaded;
    while (std::getline(source, line)) {
        std::istringstream row(line);
        std::string title, artist, file;
        if (!(row >> std::quoted(title) >> std::quoted(artist) >> std::quoted(file)) || loaded.size() >= MaxEntries) return false;
        auto entry = Entry{UTF16(title), UTF16(artist), UTF16(file), {}, {}};
        if (entry.title.empty() || !Field(entry.title) || !Field(entry.artist) || !entry.file.is_absolute()) return false;
        loaded.push_back(std::move(entry));
    }
    if (!source.eof()) return false;
    entries_ = std::move(loaded);
    ++revision_;
    return true;
}

bool LyricsLibrary::SetFolder(const std::filesystem::path& folder) {
    if (path_.empty()) return false;
    if (!folder.empty()) {
        if (!folder.is_absolute()) return false;
        const auto drive = GetDriveTypeW(folder.root_path().c_str());
        if (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE && drive != DRIVE_RAMDISK && drive != DRIVE_CDROM) return false;
        std::error_code error;
        if (!std::filesystem::is_directory(folder, error)) return false;
    }
    std::error_code error;
    std::filesystem::create_directories(path_.parent_path(), error);
    if (error) return false;
    const auto file = path_.parent_path() / L"lyrics-folder.txt";
    auto temp = file;
    temp += L".tmp";
    std::ofstream output(temp, std::ios::trunc);
    output << UTF8(folder.wstring()) << '\n';
    output.close();
    if (!output || !MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp.c_str());
        return false;
    }
    folder_ = folder;
    ++revision_;
    return true;
}

bool LyricsLibrary::Commit(std::vector<Entry> entries) {
    if (path_.empty()) return false;
    std::error_code error;
    std::filesystem::create_directories(path_.parent_path(), error);
    if (error) return false;
    auto temporary = path_;
    temporary += L".tmp";
    std::ofstream file(temporary, std::ios::trunc);
    file << "version=1\n";
    for (const auto& item : entries) {
        file << std::quoted(UTF8(item.title)) << ' ' << std::quoted(UTF8(item.artist)) << ' '
             << std::quoted(UTF8(item.file.wstring())) << '\n';
    }
    file.close();
    if (!file || !MoveFileExW(temporary.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temporary.c_str());
        return false;
    }
    entries_ = std::move(entries);
    ++revision_;
    return true;
}

bool LyricsLibrary::SaveEntry(size_t index, Entry entry) {
    if (!Field(entry.title) || !Field(entry.artist) || Key(entry.title).empty() ||
        !entry.file.is_absolute() || index > entries_.size()) return false;
    auto updated = entries_;
    const auto title = Key(entry.title), artist = Key(entry.artist);
    if (index == entries_.size()) {
        const auto existing = std::find_if(updated.begin(), updated.end(), [&](const auto& item) {
            return Key(item.title) == title && Key(item.artist) == artist;
        });
        if (existing != updated.end()) index = static_cast<size_t>(existing - updated.begin());
    }
    for (size_t i = 0; i < updated.size(); ++i) {
        if (i != index && Key(updated[i].title) == title && Key(updated[i].artist) == artist) return false;
    }
    if (index == updated.size()) {
        if (updated.size() >= MaxEntries) return false;
        updated.push_back(std::move(entry));
    } else updated[index] = std::move(entry);
    return Commit(std::move(updated));
}

bool LyricsLibrary::Remove(size_t index) {
    if (index >= entries_.size()) return false;
    auto updated = entries_;
    updated.erase(updated.begin() + static_cast<ptrdiff_t>(index));
    return Commit(std::move(updated));
}

std::shared_ptr<const TimedLyrics> LyricsLibrary::Match(std::wstring_view titleText, std::wstring_view artistText) {
    auto title = Key(titleText), artist = Key(artistText);
    const auto split = title.find(L" - ");
    if (split != std::wstring::npos && (artist.empty() || title.substr(0, split) == artist)) {
        artist = title.substr(0, split);
        title.erase(0, split + 3);
    }
    Entry* match = nullptr;
    int score = 0;
    bool ambiguous = false;
    for (auto& link : entries_) {
        const auto linkedArtist = Key(link.artist);
        if (Key(link.title) != title || (!artist.empty() && !linkedArtist.empty() && linkedArtist != artist)) continue;
        const int candidate = !artist.empty() && linkedArtist == artist ? 3 : linkedArtist.empty() ? 2 : 1;
        if (candidate < score) continue;
        if (candidate == score) { ambiguous = true; continue; }
        match = &link;
        score = candidate;
        ambiguous = false;
    }
    if (!match || ambiguous) return {};
    for (auto& item : entries_) if (&item != match) item.cache.reset();
    std::error_code error;
    const auto modified = std::filesystem::last_write_time(match->file, error);
    if (error) { match->cache.reset(); return {}; }
    if (match->modified != modified || !match->cache) {
        match->cache = ReadTimedLyrics(match->file);
        match->modified = modified;
    }
    return match->cache;
}

void LyricsLibrary::ClearCache() {
    for (auto& item : entries_) item.cache.reset();
}

std::filesystem::path PickLyrics(HWND owner) {
    ComPtr<IFileOpenDialog> dialog;
    ComPtr<IShellItem> item;
    constexpr COMDLG_FILTERSPEC types[]{{L"Timed lyrics", L"*.lrc;*.elrc;*.txt;*.srt;*.vtt"}};
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.GetAddressOf())))) return {};
    dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
    dialog->SetFileTypes(ARRAYSIZE(types), types);
    dialog->SetTitle(L"Import a local timed lyrics file");
    if (FAILED(dialog->Show(owner)) || FAILED(dialog->GetResult(item.GetAddressOf()))) return {};
    PWSTR name = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &name))) return {};
    std::filesystem::path path(name);
    CoTaskMemFree(name);
    return path;
}

std::filesystem::path PickLyricsFolder(HWND owner, const std::filesystem::path& initial) {
    ComPtr<IFileOpenDialog> dialog;
    ComPtr<IShellItem> result;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.GetAddressOf())))) return {};
    dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST);
    dialog->SetTitle(L"Choose a local synced lyrics folder");
    if (!initial.empty() && SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_PPV_ARGS(result.GetAddressOf())))) {
        dialog->SetFolder(result.Get());
        result.Reset();
    }
    if (FAILED(dialog->Show(owner)) || FAILED(dialog->GetResult(result.GetAddressOf()))) return {};
    PWSTR path = nullptr;
    if (FAILED(result->GetDisplayName(SIGDN_FILESYSPATH, &path))) return {};
    const std::filesystem::path folder(path);
    CoTaskMemFree(path);
    return folder;
}

bool EditLyricsEntry(HINSTANCE instance, HWND owner, LyricsLibrary::Entry& entry) {
    return DialogBoxParamW(instance, MAKEINTRESOURCEW(104), owner, EntryDialog, reinterpret_cast<LPARAM>(&entry)) == IDOK;
}
