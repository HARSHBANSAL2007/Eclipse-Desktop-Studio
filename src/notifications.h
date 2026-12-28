#pragma once

#include <windows.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

constexpr UINT IslandNotificationsChanged = WM_APP + 29;

struct IslandNotification {
    std::wstring appId;
    std::wstring app;
    std::wstring title;
    std::wstring message;
    std::shared_ptr<std::vector<std::uint8_t>> icon;
};

enum class NotificationAccess { Unpackaged, Off, Ask, Requesting, Allowed, Denied, Unavailable };

class NotificationFeed {
public:
    NotificationFeed() = default;
    ~NotificationFeed();
    NotificationFeed(const NotificationFeed&) = delete;
    NotificationFeed& operator=(const NotificationFeed&) = delete;

    void Configure(HWND owner, bool enabled);
    void Request();
    void Refresh();
    NotificationAccess Access() const;
    std::optional<IslandNotification> TakeLatest();

private:
    struct State;
    std::shared_ptr<State> state_;
    void Stop();
};

const wchar_t* NotificationAccessLabel(NotificationAccess access);
