#include "notifications.h"

#include <appmodel.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.UI.Notifications.Management.h>
#include <algorithm>
#include <mutex>

using namespace winrt::Windows::UI::Notifications;
using namespace winrt::Windows::UI::Notifications::Management;
using namespace winrt::Windows::Storage::Streams;

namespace {
bool HasPackageIdentity() {
    UINT32 count = 0;
    return GetCurrentPackageFullName(&count, nullptr) == ERROR_INSUFFICIENT_BUFFER;
}

NotificationAccess FromAccess(UserNotificationListenerAccessStatus status) {
    switch (status) {
    case UserNotificationListenerAccessStatus::Allowed: return NotificationAccess::Allowed;
    case UserNotificationListenerAccessStatus::Denied: return NotificationAccess::Denied;
    default: return NotificationAccess::Ask;
    }
}

std::wstring Bounded(const winrt::hstring& text, size_t length) {
    std::wstring result(text.c_str(), std::min<size_t>(text.size(), length));
    for (auto& character : result) if (character < L' ') character = L' ';
    return result;
}
}

struct NotificationFeed::State {
    explicit State(HWND target) : owner(target) {}

    void Notify() const {
        if (owner) PostMessageW(owner, IslandNotificationsChanged, 0, 0);
    }

    void SetAccess(NotificationAccess access) {
        const std::lock_guard lock(mutex);
        if (status == access) return;
        status = access;
        if (status != NotificationAccess::Allowed) latest.reset();
        Notify();
    }

    static winrt::fire_and_forget Read(std::weak_ptr<State> weak, UserNotificationListener listener, uint32_t id) {
        try {
            const auto access = FromAccess(listener.GetAccessStatus());
            auto state = weak.lock();
            if (!state) co_return;
            if (access != NotificationAccess::Allowed) {
                state->SetAccess(access);
                co_return;
            }
            uint64_t order = 0;
            {
                const std::lock_guard lock(state->mutex);
                if (!state->owner || state->status != NotificationAccess::Allowed) co_return;
                order = ++state->sequence;
            }
            state.reset();
            const auto notification = listener.GetNotification(id);
            if (!notification) co_return;
            const auto app = notification.AppInfo();
            if (!app) co_return;
            const auto display = app.DisplayInfo();
            if (!display) co_return;
            IslandNotification card;
            card.appId = Bounded(app.AppUserModelId(), 240);
            card.app = Bounded(display.DisplayName(), 120);
            if (card.app.empty()) card.app = card.appId;
            if (card.app.empty()) co_return;

            const auto visual = notification.Notification().Visual();
            if (visual) {
                auto binding = visual.GetBinding(KnownNotificationBindings::ToastGeneric());
                if (!binding && visual.Bindings().Size()) binding = visual.Bindings().GetAt(0);
                if (binding) {
                    for (const auto& item : binding.GetTextElements()) {
                        const auto text = Bounded(item.Text(), 340);
                        if (text.empty()) continue;
                        if (card.title.empty()) card.title = text.substr(0, 160);
                        else {
                            if (!card.message.empty()) card.message += L" ";
                            card.message += text.substr(0, 400 - card.message.size());
                            if (card.message.size() >= 399) break;
                        }
                    }
                }
            }

            try {
                if (const auto logo = display.GetLogo({40, 40})) {
                    const auto image = co_await logo.OpenReadAsync();
                    if (image && image.Size() && image.Size() <= 256 * 1024) {
                        const auto count = static_cast<uint32_t>(image.Size());
                        const DataReader reader(image.GetInputStreamAt(0));
                        if (co_await reader.LoadAsync(count) == count) {
                            auto bytes = std::make_shared<std::vector<std::uint8_t>>(count);
                            reader.ReadBytes(*bytes);
                            card.icon = std::move(bytes);
                        }
                    }
                }
            } catch (const winrt::hresult_error&) {}

            if (const auto receiver = weak.lock()) {
                if (FromAccess(listener.GetAccessStatus()) != NotificationAccess::Allowed) {
                    receiver->SetAccess(NotificationAccess::Denied);
                    co_return;
                }
                const std::lock_guard lock(receiver->mutex);
                if (!receiver->owner || receiver->status != NotificationAccess::Allowed || order <= receiver->published) co_return;
                receiver->published = order;
                receiver->latest = std::move(card);
                receiver->Notify();
            }
        } catch (const winrt::hresult_error&) {
            // Windows can remove a toast between the change event and GetNotification.
        } catch (const std::bad_alloc&) {}
    }

    HWND owner;
    mutable std::mutex mutex;
    NotificationAccess status = NotificationAccess::Ask;
    std::optional<IslandNotification> latest;
    UserNotificationListener listener{nullptr};
    winrt::event_token changed{};
    uint64_t sequence = 0;
    uint64_t published = 0;
};

NotificationFeed::~NotificationFeed() { Stop(); }

void NotificationFeed::Stop() {
    if (!state_) return;
    {
        const std::lock_guard lock(state_->mutex);
        state_->owner = nullptr;
        state_->latest.reset();
    }
    if (state_->listener && state_->changed.value) state_->listener.NotificationChanged(state_->changed);
    state_.reset();
}

void NotificationFeed::Configure(HWND owner, bool enabled) {
    if (!enabled || !HasPackageIdentity()) {
        Stop();
        return;
    }
    if (!state_) {
        state_ = std::make_shared<State>(owner);
        try { state_->listener = UserNotificationListener::Current(); }
        catch (const winrt::hresult_error&) { state_->SetAccess(NotificationAccess::Unavailable); }
    }
    Refresh();
}

void NotificationFeed::Refresh() {
    if (!state_ || !state_->listener || Access() == NotificationAccess::Requesting) return;
    try {
        const auto access = FromAccess(state_->listener.GetAccessStatus());
        if (access == NotificationAccess::Allowed && !state_->changed.value) {
            const std::weak_ptr<State> weak = state_;
            state_->changed = state_->listener.NotificationChanged([weak](const auto& listener, const auto& event) {
                try {
                    if (event.ChangeKind() == UserNotificationChangedKind::Added) State::Read(weak, listener, event.UserNotificationId());
                    else if (const auto state = weak.lock()) {
                        const auto status = FromAccess(listener.GetAccessStatus());
                        if (status != NotificationAccess::Allowed) state->SetAccess(status);
                    }
                } catch (const winrt::hresult_error&) {}
            });
        } else if (access != NotificationAccess::Allowed && state_->changed.value) {
            state_->listener.NotificationChanged(state_->changed);
            state_->changed = {};
        }
        state_->SetAccess(access);
    } catch (const winrt::hresult_error&) { state_->SetAccess(NotificationAccess::Unavailable); }
}

void NotificationFeed::Request() {
    if (!state_ || !state_->listener || Access() == NotificationAccess::Requesting) return;
    try {
        state_->SetAccess(NotificationAccess::Requesting);
        const std::weak_ptr<State> weak = state_;
        // Call from the dashboard's UI thread in response to its permission button.
        state_->listener.RequestAccessAsync().Completed([weak](const auto& request, auto) {
            if (const auto state = weak.lock()) {
                try { state->SetAccess(FromAccess(request.GetResults())); }
                catch (const winrt::hresult_error&) { state->SetAccess(NotificationAccess::Unavailable); }
            }
        });
    } catch (const winrt::hresult_error&) { state_->SetAccess(NotificationAccess::Unavailable); }
}

NotificationAccess NotificationFeed::Access() const {
    if (!state_) return HasPackageIdentity() ? NotificationAccess::Off : NotificationAccess::Unpackaged;
    const std::lock_guard lock(state_->mutex);
    return state_->status;
}

std::optional<IslandNotification> NotificationFeed::TakeLatest() {
    if (!state_) return {};
    const std::lock_guard lock(state_->mutex);
    return std::exchange(state_->latest, std::nullopt);
}

const wchar_t* NotificationAccessLabel(NotificationAccess access) {
    switch (access) {
    case NotificationAccess::Unpackaged: return L"Windows app notifications require the Eclipse MSIX package.";
    case NotificationAccess::Off: return L"Windows app notifications are off.";
    case NotificationAccess::Ask: return L"Waiting for Windows notification access.";
    case NotificationAccess::Requesting: return L"Respond to the Windows permission prompt.";
    case NotificationAccess::Allowed: return L"Windows notification access granted.";
    case NotificationAccess::Denied: return L"Windows denied notification access. Change it in Privacy settings.";
    case NotificationAccess::Unavailable: return L"Windows notification access is unavailable for this installation.";
    }
    return L"";
}
