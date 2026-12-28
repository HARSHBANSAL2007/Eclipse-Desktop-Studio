#pragma once

#include <windows.h>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

constexpr UINT MediaChanged = WM_APP + 21;

enum class MediaAction { Play, Pause, Previous, Next, Seek, SwitchSession };

struct MediaSnapshot {
    using Clock = std::chrono::steady_clock;
    bool connecting = true;
    bool available = false;
    bool playing = false;
    bool canPlay = false, canPause = false, canToggle = false, canPrevious = false, canNext = false, canSeek = false;
    std::wstring title, artist, source, sourceId, notice;
    std::shared_ptr<std::vector<std::uint8_t>> artwork;
    std::int64_t start = 0, end = 0, position = 0, seekStart = 0, seekEnd = 0;
    double rate = 1;
    Clock::time_point observed{};
    std::uint64_t revision = 0;
    size_t sessions = 0;

    bool HasPosition() const { return observed != Clock::time_point{}; }
    std::int64_t Position(Clock::time_point now = Clock::now()) const;
};

struct MusicPolicy {
    bool enabled = false, hideBrowsers = false;
    std::wstring allow, block;
    bool operator==(const MusicPolicy&) const = default;
};

class MediaService {
public:
    ~MediaService();
    bool Start(HWND receiver);
    void Stop();
    MediaSnapshot Snapshot() const;
    MediaSnapshot MusicSnapshot() const;
    void SetMusicPolicy(MusicPolicy policy);
    void Request(MediaAction action, std::uint64_t revision, std::int64_t position = 0);
    void Request(MediaAction action, std::uint64_t revision, std::int64_t position, bool musicSession);

private:
    struct State;
    static void Run(const std::shared_ptr<State>& state);
    std::shared_ptr<State> state_;
    std::jthread thread_;
};
