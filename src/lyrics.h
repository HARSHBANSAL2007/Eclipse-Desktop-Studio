#pragma once

#include <windows.h>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <stop_token>
#include <vector>

struct LyricWord {
    int64_t time;
    uint32_t begin, length;
    int64_t end = INT64_MAX;
};

struct LyricCue {
    int64_t start = 0, end = INT64_MAX;
    std::wstring text;
    std::vector<LyricWord> words;
    std::vector<LyricWord> estimatedWords;
    std::span<const LyricWord> PlaybackWords() const { return words.empty() ? std::span(estimatedWords) : std::span(words); }
};

struct TimedLyrics {
    std::wstring title, artist;
    int64_t offset = 0;
    std::vector<LyricCue> cues;
    bool wordTimed = false;
    int LineAt(int64_t milliseconds) const;
};

TimedLyrics ParseTimedLyrics(std::wstring_view content);
std::shared_ptr<const TimedLyrics> ReadTimedLyrics(const std::filesystem::path& file);

class LyricsLibrary {
public:
    struct Entry {
        std::wstring title, artist;
        std::filesystem::path file;
        std::filesystem::file_time_type modified{};
        std::shared_ptr<const TimedLyrics> cache;
    };

    explicit LyricsLibrary(const std::filesystem::path& profile);
    bool Load();
    bool SaveEntry(size_t index, Entry entry);
    bool Remove(size_t index);
    const std::vector<Entry>& Entries() const { return entries_; }
    std::shared_ptr<const TimedLyrics> Match(std::wstring_view title, std::wstring_view artist);
    void ClearCache();
    uint64_t Revision() const { return revision_; }
    const std::filesystem::path& Folder() const { return folder_; }
    bool SetFolder(const std::filesystem::path& folder);

private:
    bool Commit(std::vector<Entry> entries);
    std::filesystem::path path_;
    std::filesystem::path folder_;
    std::vector<Entry> entries_;
    uint64_t revision_ = 0;
};

std::filesystem::path PickLyrics(HWND owner);
std::filesystem::path PickLyricsFolder(HWND owner, const std::filesystem::path& initial);
std::shared_ptr<const TimedLyrics> FindFolderLyrics(const std::filesystem::path& folder, std::wstring_view title,
                                                    std::wstring_view artist, int64_t duration, std::stop_token stop = {});
bool EditLyricsEntry(HINSTANCE instance, HWND owner, LyricsLibrary::Entry& entry);
