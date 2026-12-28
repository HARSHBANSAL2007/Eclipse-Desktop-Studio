#include "../src/lyrics.h"
#include <fstream>
#include <iostream>

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 1;
    const auto lrc = ParseTimedLyrics(L"[ti:Fixture]\n[ar:Tester]\n[offset:+75]\n[00:01.00][00:06.00]<00:01.10>Amber <00:01.75>marker\n[00:03.500]\n[00:09.10]Final cue");
    if (lrc.title != L"Fixture" || lrc.artist != L"Tester" || lrc.offset != 75 || lrc.cues.size() != 4) return 2;
    if (lrc.cues.front().words.size() != 2 || lrc.cues.front().words[1].time != 1750 ||
        lrc.cues.front().words[1].begin != 6 || lrc.cues[2].words.size() || lrc.LineAt(999) != -1 ||
        lrc.LineAt(1000) != 0 || lrc.LineAt(3500) != 1 || !lrc.cues[1].text.empty()) return 3;
    const auto srt = ParseTimedLyrics(L"1\r\n00:00:04,012 --> 00:00:07,100\r\nFirst caption\r\nsecond line\r\n\r\n2\r\n00:00:08,011 --> 00:00:09,000\r\nLast caption\r\n");
    if (srt.cues.size() != 2 || srt.cues[0].text != L"First caption second line" || srt.LineAt(7100) != -1) return 4;
    const auto vtt = ParseTimedLyrics(L"WEBVTT\n\n00:05.555 --> 00:07.000 align:start\nNative caption\n");
    if (vtt.cues.size() != 1 || vtt.cues[0].start != 5555 || vtt.cues[0].end != 7000 || !vtt.cues[0].words.empty()) return 5;
    if (!ParseTimedLyrics(L"No source timing\n[00:69.0]Malformed").cues.empty()) return 6;
    const auto root = std::filesystem::path(argv[1]);
    std::filesystem::create_directories(root);
    const auto file = root / L"test.lrc";
    std::ofstream(file) << "[00:00.0]Start marker\n[00:02.0]Second marker\n";
    LyricsLibrary lib(root);
    if (!lib.Load() || !lib.SaveEntry(0, {L"Fixture", L"Tester", file, {}, {}})) return 7;
    LyricsLibrary reopened(root);
    if (!reopened.Load() || reopened.Entries().size() != 1) return 8;
    const auto first = reopened.Match(L"Fixture (Official Audio)", L"Tester");
    const auto second = reopened.Match(L"Fixture", L"Tester");
    if (!first || first != second || reopened.Match(L"Fixture (Live)", L"Tester") || reopened.Match(L"Fixture", L"Different artist")) return 9;
    if (!reopened.Remove(0) || !std::filesystem::exists(file)) return 10;
    std::cout << "PASS LRC, enhanced LRC, SRT, WebVTT, exact timestamps, untimed rejection, matching, caching, persistence, and link removal\n";
}
