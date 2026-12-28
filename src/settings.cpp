#include "settings.h"

#include <windows.h>
#include <shlobj.h>
#include <charconv>
#include <algorithm>
#include <fstream>
#include <string>
#include <string_view>
#include <sstream>

std::filesystem::path DefaultProfileDirectory() {
    PWSTR folder = nullptr;
    std::filesystem::path directory;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &folder))) {
        directory = std::filesystem::path(folder) / L"Eclipse";
    }
    CoTaskMemFree(folder);
    return directory;
}

SettingsStore::SettingsStore(const std::filesystem::path& directory) {
    if (!directory.empty()) path_ = directory / L"settings.ini";
}

AtmosphereVideo AtmosphereSettings::Individual(std::wstring_view key, bool primary) const {
    const auto found = std::find_if(monitors.begin(), monitors.end(), [key](const auto& item) { return item.key == key; });
    if (found != monitors.end()) return found->video;
    return primary ? static_cast<const AtmosphereVideo&>(*this) : AtmosphereVideo{};
}

AtmosphereVideo& AtmosphereSettings::Edit(std::wstring_view key, bool primary) {
    const auto found = std::find_if(monitors.begin(), monitors.end(), [key](const auto& item) { return item.key == key; });
    if (found != monitors.end()) return found->video;
    monitors.push_back({std::wstring(key), primary ? static_cast<const AtmosphereVideo&>(*this) : AtmosphereVideo{}});
    return monitors.back().video;
}

bool AtmosphereSettings::RememberWallpaper(std::wstring_view path,bool recent) {
    if(path.empty() || path.size()>2048 || path.find_first_of(L"\r\n\t")!=path.npos || path.find(L'\0')!=path.npos) return false;
    const std::wstring entryPath(path);
    const auto existing=std::find_if(library.begin(),library.end(),[&](const auto& entry){return !_wcsicmp(entryPath.c_str(),entry.path.c_str());});
    if(existing!=library.end()) {
        if(recent && existing!=library.begin()) std::rotate(library.begin(),existing,std::next(existing));
        return true;
    }
    if(library.size()>=64) {
        if(!recent) return false;
        const auto oldest=std::find_if(library.rbegin(),library.rend(),[](const auto& entry){return !entry.favourite;});
        if(oldest==library.rend()) return false;
        library.erase(std::prev(oldest.base()));
    }
    library.insert(recent?library.begin():library.end(),{entryPath,false});
    return true;
}

namespace {
bool WriteAtmosphereText(std::ostream& file, const char* key, std::wstring_view text) {
    const auto units = static_cast<int>(text.size());
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), units, nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return false;
    std::string utf8(static_cast<size_t>(bytes), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), units, utf8.data(), bytes, nullptr, nullptr) != bytes) return false;
    file << key << '=' << utf8 << '\n';
    return static_cast<bool>(file);
}

void ReadAtmosphereMonitor(AtmosphereSettings& settings, std::wstring_view record) {
    const auto tab = record.find(L'\t');
    if (tab == record.npos || !tab || tab > 512 || record.size() < tab + 5 || record[tab + 4] != L'\t' ||
        record.substr(tab + 1, 3).find_first_not_of(L"01") != record.npos || settings.monitors.size() >= 32) return;
    auto path = record.substr(tab + 5);
    const auto extras = path.find(L'\t');
    const auto fields = extras == path.npos ? std::wstring_view{} : path.substr(extras + 1);
    path = path.substr(0, extras);
    if (path.size() > 2048 || path.find_first_of(L"\r\n\t") != path.npos) return;
    AtmosphereVideo video{record[tab + 1] == L'1', record[tab + 2] == L'1', record[tab + 3] == L'1', std::wstring(path)};
    std::wistringstream input{std::wstring(fields)};
    input >> video.policy >> video.scale >> video.fps >> video.preset >> video.hue >> video.speed >> video.density >> video.glow >>
             video.intensity >> video.mouse >> video.parallax >> video.sensitivity >> video.smoothing >> video.response >> video.crop;
    video.policy = std::clamp(video.policy, 0, 4);
    video.scale = std::clamp(video.scale, 0, 5);
    video.fps = std::clamp(video.fps, 0, 3);
    video.preset = std::clamp(video.preset, 0, 13);
    for (auto item : {&AtmosphereVideo::density, &AtmosphereVideo::glow, &AtmosphereVideo::intensity, &AtmosphereVideo::parallax,
                      &AtmosphereVideo::smoothing, &AtmosphereVideo::response, &AtmosphereVideo::crop}) video.*item = std::clamp(video.*item, 0, 100);
    video.hue = std::clamp(video.hue, 0, 359);
    video.speed = std::clamp(video.speed, 0, 200);
    video.sensitivity = std::clamp(video.sensitivity, 0, 300);
    settings.Edit(record.substr(0, tab), false) = std::move(video);
}
}

bool SettingsStore::Load(Settings& settings) const {
    if (path_.empty()) return false;
    std::error_code error;
    if (!std::filesystem::exists(path_, error)) return !error;
    const auto size = std::filesystem::file_size(path_, error);
    if (error || size > 262144) return false;
    std::ifstream file(path_);
    std::string line;
    if (!std::getline(file, line) || line != "version=1") return false;

    Settings loaded;
    bool migratedWallpaperLibrary=false;
    while (std::getline(file, line)) {
        const auto separator = line.find('=');
        if (separator == std::string::npos) return false;
        const std::string_view key(line.data(), separator);
        const char* start = line.data() + separator + 1;
        const char* end = line.data() + line.size();
        if (key == "shellPin" || key == "shellRecent" || key == "shellShortcutItem" || key == "shellDisplay" ||
            key == "shellTimeFormat" || key == "shellDateFormat" || key == "shellTaskbarDisplay") {
            const int bytes = static_cast<int>(end - start);
            const int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, start, bytes, nullptr, 0);
            if (units <= 0 || units > 4096) continue;
            std::wstring record(static_cast<size_t>(units), L'\0');
            if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, start, bytes, record.data(), units)) continue;
            auto& shell = loaded.shell;
            if(key=="shellTaskbarDisplay") {
                const auto split=record.find(L'\t');
                if(split!=record.npos && split>0 && shell.taskbarDisplays.size()<16) {
                    ShellSettings::TaskbarDisplay item{record.substr(0,split)};
                    std::wistringstream fields(record.substr(split+1));
                    if(fields>>item.material>>item.color>>item.opacity) {
                        item.material=std::clamp(item.material,0,4);
                        item.color=std::clamp(item.color,0,0xffffff);
                        item.opacity=std::clamp(item.opacity,0,100);
                        shell.taskbarDisplays.push_back(std::move(item));
                    }
                }
                continue;
            }
            if (key == "shellTimeFormat" || key == "shellDateFormat") {
                if (record.size() <= 48) (key == "shellTimeFormat" ? shell.timeFormat : shell.dateFormat) = record;
                continue;
            }
            if (key == "shellDisplay") {
                const auto split = record.find(L'\t');
                if (split != record.npos && shell.displays.size() < 32) {
                    ShellSettings::Display display{record.substr(0, split)};
                    std::wistringstream values(record.substr(split + 1));
                    if (values >> display.enabled >> display.alignment >> display.edge) {
                        display.enabled = display.enabled != 0;
                        display.alignment = std::clamp(display.alignment, 0, 2);
                        display.edge = display.edge != 0;
                        shell.displays.push_back(std::move(display));
                    }
                }
                continue;
            }
            auto& entries = key == "shellPin" ? shell.pins : key == "shellRecent" ? shell.recent : shell.shortcuts;
            ShellSettings::Entry entry;
            std::wistringstream values(record);
            if (entries.size() < 64 && std::getline(values, entry.id, L'\t') && !entry.id.empty() &&
                std::getline(values, entry.name, L'\t') && std::getline(values, entry.category, L'\t') &&
                (values >> entry.launches)) entries.push_back(std::move(entry));
            continue;
        }
        if (key == "atmosphereMonitor" || key == "atmosphereDuplicateFile" || key == "atmosphereLibrary") {
            const auto sizeInBytes = static_cast<int>(end - start);
            const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, start, sizeInBytes, nullptr, 0);
            if (count <= 0 || count > 2565) continue;
            std::wstring value(static_cast<size_t>(count), L'\0');
            if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, start, sizeInBytes, value.data(), count) != count) continue;
            if (key == "atmosphereMonitor") ReadAtmosphereMonitor(loaded.atmosphere, value);
            else if (key == "atmosphereLibrary") {
                if (value.size() > 2 && value.size() <= 2050 && value[1] == L'\t' && loaded.atmosphere.library.size() < 64 &&
                    value.find_first_of(L"\r\n\t", 2) == value.npos) {
                    const auto entries=loaded.atmosphere.library.size();
                    if(loaded.atmosphere.RememberWallpaper(std::wstring_view(value).substr(2),false) && loaded.atmosphere.library.size()!=entries)
                        loaded.atmosphere.library.back().favourite=value[0]==L'1';
                }
            }
            else if (value.size() <= 2048 && value.find_first_of(L"\r\n\t") == value.npos) loaded.atmosphere.duplicateFile = std::move(value);
            continue;
        }
        if (key == "nativeTaskbarLayout" || key == "nativeTaskbarDisplayLayout") {
            if(key=="nativeTaskbarLayout") {
                std::int64_t encoded=0;
                const auto result=std::from_chars(start,end,encoded);
                if(result.ec==std::errc{} && result.ptr==end && encoded>=0)
                    loaded.shell.taskbarLayout=DecodeNativeTaskbarLayout(encoded);
            } else if(loaded.shell.taskbarLayoutDisplays.size()<16) {
                const std::string_view value(start,static_cast<size_t>(end-start));
                const auto tab=value.find('\t');
                if(tab!=value.npos && tab>0 && tab<=2052) {
                    std::int64_t encoded=0;
                    const auto result=std::from_chars(start+tab+1,end,encoded);
                    const int units=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,start,static_cast<int>(tab),nullptr,0);
                    if(units>0 && result.ec==std::errc{} && result.ptr==end && encoded>=0) {
                        std::wstring monitor(static_cast<size_t>(units),L'\0');
                        if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,start,static_cast<int>(tab),monitor.data(),units)==units)
                            loaded.shell.taskbarLayoutDisplays.push_back({std::move(monitor),DecodeNativeTaskbarLayout(encoded)});
                    }
                }
            }
            continue;
        }
        if (key == "islandNotificationExclusions" || key == "lyricsCustomFont" || key == "atmosphereFile" ||
            key == "lyricsMusicAllow" || key == "lyricsMusicBlock") {
            const auto length = static_cast<int>(end - start);
            if (length == 0) continue;
            const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, start, length, nullptr, 0);
            if (count <= 0 || count > 2048) return false;
            if (key == "lyricsCustomFont" && count >= 64) return false;
            auto& value = key == "atmosphereFile" ? loaded.atmosphere.file :
                key == "lyricsCustomFont" ? loaded.lyrics.customFont : key == "lyricsMusicAllow" ? loaded.lyrics.musicAllow :
                key == "lyricsMusicBlock" ? loaded.lyrics.musicBlock : loaded.island.notificationExclusions;
            value.resize(count);
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, start, length, value.data(), count);
            continue;
        }
        int value = 0;
        const auto result = std::from_chars(start, end, value);
        if (result.ec != std::errc{} || result.ptr != end) return false;
        if (key == "palette" && value >= 0 && value < static_cast<int>(Palette::Count)) {
            loaded.palette = static_cast<Palette>(value);
        } else if (key == "motion") loaded.motion = value == 1;
        else if (key == "closeToTray") loaded.closeToTray = value == 1;
        else if (key == "clock") loaded.clock = value == 1;
        else if (key == "clockPlaced") loaded.clockPlaced = value == 1;
        else if (key == "clockX") loaded.clockX = value;
        else if (key == "clockY") loaded.clockY = value;
        else if (key == "atmosphereEnabled") loaded.atmosphere.enabled = value == 1;
        else if (key == "atmospherePaused") loaded.atmosphere.paused = value == 1;
        else if (key == "atmosphereFill") loaded.atmosphere.fill = value == 1;
        else if (key == "atmosphere60Fps") loaded.atmosphere.highFrameRate = value == 1;
        else if (key == "atmosphereDuplicate") loaded.atmosphere.duplicate = value == 1;
        else if (key == "atmosphereSpanning") loaded.atmosphere.spanning = value == 1;
        else if (key == "atmosphereDuplicatePreset") loaded.atmosphere.duplicatePreset = std::clamp(value,0,13);
        else if (key == "atmosphereBatteryPause") loaded.atmosphere.batteryPause = value == 1;
        else if (key == "atmosphereRotationMinutes") loaded.atmosphere.rotationMinutes = static_cast<unsigned>(std::clamp(value,0,120));
        else if (key == "atmosphereHistory") migratedWallpaperLibrary=value==1;
        else if (key == "atmosphereReleaseSeconds") loaded.atmosphere.releaseAfterSeconds = static_cast<unsigned>(std::clamp(value, 0, 600));
        else {
            for (const auto& option : IslandOptions) {
                if (key == option.key) loaded.island.*option.field = std::clamp(value, option.minimum, option.maximum);
            }
            for (const auto& option : LyricsOptions) {
                if (key == option.key) loaded.lyrics.*option.field = std::clamp(value, option.minimum, option.maximum);
            }
            for (const auto& option : ShellOptions) {
                if (key == option.key) loaded.shell.*option.field = std::clamp(value, option.minimum, option.maximum);
            }
            for (const auto& option : ControlOptions) {
                if (key == option.key) loaded.centre.*option.field = std::clamp(value, option.min, option.max);
            }
            for(const auto& option:FlyoutOptions) {
                if(key==option.quickKey) loaded.quickSettings.*option.member=std::clamp(value,option.low,option.high);
                if(key==option.notificationKey) loaded.notificationCentre.*option.member=std::clamp(value,option.low,option.high);
                if(key==option.searchKey) loaded.windowsSearch.*option.member=std::clamp(value,option.low,option.high);
            }
        }
    }
    if (!file.eof()) return false;
    if(!migratedWallpaperLibrary) {
        auto& wallpaper=loaded.atmosphere;
        wallpaper.RememberWallpaper(wallpaper.file,false);
        wallpaper.RememberWallpaper(wallpaper.duplicateFile,false);
        for(const auto& display:wallpaper.monitors) wallpaper.RememberWallpaper(display.video.file,false);
    }
    settings = loaded;
    return true;
}

bool SettingsStore::Save(const Settings& settings) const {
    if (path_.empty()) return false;
    std::error_code error;
    std::filesystem::create_directories(path_.parent_path(), error);
    if (error) return false;
    auto temporary = path_;
    temporary += L".tmp";
    {
        std::ofstream file(temporary, std::ios::trunc);
        file << "version=1\npalette=" << static_cast<int>(settings.palette)
             << "\nmotion=" << settings.motion << "\ncloseToTray=" << settings.closeToTray
             << "\nclock=" << settings.clock << "\nclockPlaced=" << settings.clockPlaced
             << "\nclockX=" << settings.clockX << "\nclockY=" << settings.clockY << '\n';
        for (const auto& option : IslandOptions) file << option.key << '=' << settings.island.*option.field << '\n';
        for (const auto& option : LyricsOptions) file << option.key << '=' << settings.lyrics.*option.field << '\n';
        for (const auto& option : ShellOptions) file << option.key << '=' << settings.shell.*option.field << '\n';
        for (const auto& option : ControlOptions) file << option.key << '=' << settings.centre.*option.field << '\n';
        for(const auto& option:FlyoutOptions) {
            file<<option.quickKey<<'='<<settings.quickSettings.*option.member<<'\n'
                <<option.notificationKey<<'='<<settings.notificationCentre.*option.member<<'\n'
                <<option.searchKey<<'='<<settings.windowsSearch.*option.member<<'\n';
        }
        const auto writeEntries = [&](const char* key, const std::vector<ShellSettings::Entry>& entries) {
            for (const auto& entry : entries)
                if (!WriteAtmosphereText(file, key, entry.id + L'\t' + entry.name + L'\t' + entry.category + L'\t' + std::to_wstring(entry.launches))) return false;
            return true;
        };
        if (!writeEntries("shellPin", settings.shell.pins) || !writeEntries("shellRecent", settings.shell.recent) ||
            !writeEntries("shellShortcutItem", settings.shell.shortcuts)) return false;
        for (const auto& display : settings.shell.displays)
            if (!WriteAtmosphereText(file, "shellDisplay", display.key + L'\t' + std::to_wstring(display.enabled) + L' ' +
                                     std::to_wstring(display.alignment) + L' ' + std::to_wstring(display.edge))) return false;
        for(const auto& display:settings.shell.taskbarDisplays)
            if(!WriteAtmosphereText(file,"shellTaskbarDisplay",display.key+L'\t'+std::to_wstring(display.material)+L' '+
                                    std::to_wstring(display.color)+L' '+std::to_wstring(display.opacity))) return false;
        file<<"nativeTaskbarLayout="<<EncodeNativeTaskbarLayout(settings.shell.taskbarLayout)<<'\n';
        for(const auto& display:settings.shell.taskbarLayoutDisplays)
            if(!WriteAtmosphereText(file,"nativeTaskbarDisplayLayout",display.key+L'\t'+
                                   std::to_wstring(EncodeNativeTaskbarLayout(display.layout)))) return false;
        if (!settings.shell.timeFormat.empty() && !WriteAtmosphereText(file, "shellTimeFormat", settings.shell.timeFormat)) return false;
        if (!settings.shell.dateFormat.empty() && !WriteAtmosphereText(file, "shellDateFormat", settings.shell.dateFormat)) return false;
        if (!settings.lyrics.musicAllow.empty() && !WriteAtmosphereText(file,"lyricsMusicAllow",settings.lyrics.musicAllow)) return false;
        if (!settings.lyrics.musicBlock.empty() && !WriteAtmosphereText(file,"lyricsMusicBlock",settings.lyrics.musicBlock)) return false;
        const auto& atmosphere = settings.atmosphere;
        file << "atmosphereEnabled=" << atmosphere.enabled << "\natmospherePaused=" << atmosphere.paused
             << "\natmosphereFill=" << atmosphere.fill << "\natmosphere60Fps=" << atmosphere.highFrameRate
             << "\natmosphereDuplicate=" << atmosphere.duplicate << "\natmosphereSpanning=" << atmosphere.spanning << "\natmosphereReleaseSeconds=" << atmosphere.releaseAfterSeconds
             << "\natmosphereDuplicatePreset=" << atmosphere.duplicatePreset
             << "\natmosphereBatteryPause=" << atmosphere.batteryPause << "\natmosphereRotationMinutes=" << atmosphere.rotationMinutes
             << "\natmosphereHistory=1\n";
        for (const auto& item : atmosphere.library) {
            if (!WriteAtmosphereText(file,"atmosphereLibrary",std::wstring(item.favourite ? L"1\t" : L"0\t")+item.path)) return false;
        }
        if (!atmosphere.file.empty() && !WriteAtmosphereText(file, "atmosphereFile", atmosphere.file)) return false;
        if (!atmosphere.duplicateFile.empty() && !WriteAtmosphereText(file, "atmosphereDuplicateFile", atmosphere.duplicateFile)) return false;
        for (const auto& monitor : atmosphere.monitors) {
            auto record = monitor.key;
            record += L'\t';
            record += monitor.video.paused ? L'1' : L'0';
            record += monitor.video.fill ? L'1' : L'0';
            record += monitor.video.highFrameRate ? L'1' : L'0';
            record += L'\t';
            record += monitor.video.file;
            record += L'\t';
            const auto& v = monitor.video;
            for (const auto number : {v.policy, v.scale, v.fps, v.preset, v.hue, v.speed, v.density, v.glow,
                                      v.intensity, v.mouse, v.parallax, v.sensitivity, v.smoothing, v.response, v.crop}) {
                record += std::to_wstring(number) + L' ';
            }
            if (!WriteAtmosphereText(file, "atmosphereMonitor", record)) return false;
        }
        const auto& exclusions = settings.island.notificationExclusions;
        if (!exclusions.empty()) {
            const int length = static_cast<int>(exclusions.size());
            const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, exclusions.data(), length, nullptr, 0, nullptr, nullptr);
            if (bytes <= 0) return false;
            std::string converted(bytes, '\0');
            WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, exclusions.data(), length, converted.data(), bytes, nullptr, nullptr);
            file << "islandNotificationExclusions=" << converted << '\n';
        }
        if (!settings.lyrics.customFont.empty()) {
            const auto& font = settings.lyrics.customFont;
            const auto length = static_cast<int>(font.size());
            const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, font.data(), length, nullptr, 0, nullptr, nullptr);
            if (bytes <= 0) return false;
            std::string converted(bytes, '\0');
            WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, font.data(), length, converted.data(), bytes, nullptr, nullptr);
            file << "lyricsCustomFont=" << converted << '\n';
        }
        file.close();
        if (!file) return false;
    }
    if (MoveFileExW(temporary.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    DeleteFileW(temporary.c_str());
    return false;
}
