#include "media.h"

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include "music_source.h"

namespace {
using namespace winrt;
using namespace Windows::Media::Control;
using namespace Windows::Storage::Streams;
using Status = GlobalSystemMediaTransportControlsSessionPlaybackStatus;
using Session = GlobalSystemMediaTransportControlsSession;
using Manager = GlobalSystemMediaTransportControlsSessionManager;
using Details = GlobalSystemMediaTransportControlsSessionMediaProperties;

constexpr unsigned PlaybackDirty = 1, MetadataDirty = 2, SessionsDirty = 4, TimelineDirty = 8;
constexpr DWORD MaxArtwork = 4 * 1024 * 1024;
struct Request { MediaAction action; std::uint64_t revision; std::int64_t position; bool musicSession; };

template<class Operation>
auto Await(const Operation& operation, HANDLE stop) {
    auto ready = std::make_shared<winrt::handle>(winrt::check_pointer(CreateEventW(nullptr, TRUE, FALSE, nullptr)));
    operation.Completed([ready](auto const&, auto) noexcept { SetEvent(ready->get()); });
    const HANDLE events[] = {stop, ready->get()};
    if (WaitForMultipleObjects(ARRAYSIZE(events), events, FALSE, 3000) != WAIT_OBJECT_0 + 1) {
        operation.Cancel();
        throw winrt::hresult_canceled();
    }
    return operation.GetResults();
}

bool Playing(const Session& session) {
    const auto info = session.GetPlaybackInfo();
    return info && info.PlaybackStatus() == Status::Playing;
}

std::wstring PlayerName(std::wstring source) {
    if (source.find(L"Spotify") != std::wstring::npos) return L"Spotify";
    if (source.find(L"MSEdge") != std::wstring::npos || source.find(L"msedge") != std::wstring::npos) return L"Microsoft Edge";
    if (source.find(L"Chrome") != std::wstring::npos) return L"Google Chrome";
    if (source.find(L"Firefox") != std::wstring::npos) return L"Firefox";
    if (source.find(L"ZuneMusic") != std::wstring::npos) return L"Media Player";
    const auto separator = source.find_last_of(L"\\/");
    if (separator != std::wstring::npos) source.erase(0, separator + 1);
    return source;
}

struct PlaybackWatch {
    Session session{nullptr};
    event_token token{}, metadata{};
    std::shared_ptr<std::atomic_bool> dirty=std::make_shared<std::atomic_bool>(true);
    Details details{nullptr};
    std::wstring sourceId, name;
    ~PlaybackWatch() {
        if (token.value) session.PlaybackInfoChanged(token);
        if (metadata.value) session.MediaPropertiesChanged(metadata);
    }
};

struct SelectionWatch {
    Session session{nullptr};
    event_token timeline{};
    ~SelectionWatch() { Reset(); }
    void Reset() {
        if (timeline.value) session.TimelinePropertiesChanged(timeline);
        timeline = {};
        session = nullptr;
    }
};

bool Sample(const Session& choice,MediaSnapshot& snapshot,std::int64_t& reportedPosition,std::int64_t& reportedStamp) {
    bool clockChanged=false;
    const auto playback = choice.GetPlaybackInfo();
    const auto timeline = choice.GetTimelineProperties();
    const bool wasPlaying = snapshot.playing;
    const auto previousRate = snapshot.rate;
    const auto now = MediaSnapshot::Clock::now();
    const auto oldPosition = snapshot.Position(now);
    if (playback) {
        snapshot.playing = playback.PlaybackStatus() == Status::Playing;
        const auto controls = playback.Controls();
        snapshot.canPlay = controls && controls.IsPlayEnabled();
        snapshot.canPause = controls && controls.IsPauseEnabled();
        snapshot.canToggle = controls && controls.IsPlayPauseToggleEnabled();
        snapshot.canPrevious = controls && controls.IsPreviousEnabled();
        snapshot.canNext = controls && controls.IsNextEnabled();
        snapshot.canSeek = controls && controls.IsPlaybackPositionEnabled();
        const auto rate = playback.PlaybackRate();
        snapshot.rate = rate && std::isfinite(rate.Value()) ? std::clamp(rate.Value(), 0.0, 8.0) : 1;
    }
    if (timeline) {
        const auto lastUpdated = timeline.LastUpdatedTime();
        const auto stamp = lastUpdated.time_since_epoch().count();
        const auto position = timeline.Position().count();
        const bool revised = !snapshot.HasPosition() || position != reportedPosition || stamp != reportedStamp;
        clockChanged = revised || wasPlaying != snapshot.playing || previousRate != snapshot.rate ||
                       snapshot.start != timeline.StartTime().count() || snapshot.end != timeline.EndTime().count();
        snapshot.start = timeline.StartTime().count();
        snapshot.end = timeline.EndTime().count();
        if (clockChanged) {
            // The same sample spans a pause or resume on some players. Keep the last live position
            // until a fresh report arrives, so resumed playback cannot include the paused time.
            snapshot.position = revised ? position : oldPosition;
            const auto age = winrt::clock::now() - lastUpdated;
            if (revised && snapshot.playing && stamp > 0 && age.count() > 0 && age < std::chrono::hours(1)) {
                snapshot.position += static_cast<std::int64_t>(static_cast<double>(age.count()) * snapshot.rate);
            }
            snapshot.observed = now;
        }
        reportedPosition = position;
        reportedStamp = stamp;
        snapshot.seekStart = std::max(snapshot.start, timeline.MinSeekTime().count());
        const auto maximum = timeline.MaxSeekTime().count();
        snapshot.seekEnd = maximum > snapshot.seekStart ? std::min(snapshot.end, maximum) : snapshot.end;
        snapshot.canSeek = snapshot.canSeek && snapshot.seekEnd > snapshot.seekStart;
    } else snapshot.canSeek = false;
    return clockChanged;
}

void ReadMetadata(MediaSnapshot& snapshot,const PlaybackWatch& watch,HANDLE stop) {
    snapshot.source=watch.name;
    snapshot.sourceId=watch.sourceId;
    snapshot.title=watch.details?std::wstring(watch.details.Title()):L"";
    snapshot.artist=watch.details?std::wstring(watch.details.Artist()):L"";
    snapshot.artwork.reset();
    if(!watch.details) return;
    const auto& details=watch.details;
    const auto thumbnail = details.Thumbnail();
    if (thumbnail) {
        try {
            const auto art = Await(thumbnail.OpenReadAsync(), stop);
            if (art && art.Size() && art.Size() <= MaxArtwork) {
                const auto length = static_cast<std::uint32_t>(art.Size());
                DataReader reader(art.GetInputStreamAt(0));
                if (Await(reader.LoadAsync(length), stop) == length) {
                    auto bytes = std::make_shared<std::vector<std::uint8_t>>(length);
                    reader.ReadBytes(*bytes);
                    snapshot.artwork = std::move(bytes);
                }
            }
        } catch (const winrt::hresult_error&) { /* Artwork is optional. */ }
    }
}

struct ManagerWatch {
    Manager manager{nullptr};
    event_token sessions{}, current{};
    ~ManagerWatch() {
        if (sessions.value) manager.SessionsChanged(sessions);
        if (current.value) manager.CurrentSessionChanged(current);
    }
};
}

struct MediaService::State {
    explicit State(HWND receiver) : window(receiver), stop(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    void Dirty(unsigned mask) {
        { std::lock_guard lock(mutex); dirty |= mask; }
        wake.notify_one();
    }
    void Publish(MediaSnapshot fresh,MediaSnapshot music,unsigned policyRevision) {
        {
            std::lock_guard lock(mutex);
            snapshot = std::move(fresh);
            if(musicRevision==policyRevision) musicSnapshot=std::move(music);
        }
        if (WaitForSingleObject(stop.get(), 0) == WAIT_TIMEOUT) PostMessageW(window, MediaChanged, 0, 0);
    }
    HWND window;
    winrt::handle stop;
    std::mutex mutex;
    std::condition_variable wake;
    MediaSnapshot snapshot,musicSnapshot;
    MusicPolicy musicPolicy;
    unsigned musicRevision=0;
    unsigned dirty = SessionsDirty | PlaybackDirty | MetadataDirty;
    bool stopping = false;
    std::deque<::Request> requests;
};

std::int64_t MediaSnapshot::Position(Clock::time_point now) const {
    const auto elapsed = playing && HasPosition() ? std::max(Clock::duration::zero(), now - observed) : Clock::duration::zero();
    const auto advance = static_cast<std::int64_t>(std::chrono::duration<double, std::ratio<1, 10000000>>(elapsed).count() * rate);
    return end > start ? std::clamp(position + advance, start, end) : std::max(position + advance, start);
}

MediaService::~MediaService() { Stop(); }

bool MediaService::Start(HWND receiver) {
    Stop();
    try {
        state_ = std::make_shared<State>(receiver);
        if (!state_->stop) { state_.reset(); return false; }
        thread_ = std::jthread([state = state_] { Run(state); });
        return true;
    } catch (...) {
        state_.reset();
        return false;
    }
}

void MediaService::Stop() {
    if (!state_) return;
    SetEvent(state_->stop.get());
    { std::lock_guard lock(state_->mutex); state_->stopping = true; }
    state_->wake.notify_one();
    if (thread_.joinable()) thread_.join();
    state_.reset();
}

MediaSnapshot MediaService::Snapshot() const {
    if (!state_) return {};
    std::lock_guard lock(state_->mutex);
    return state_->snapshot;
}

MediaSnapshot MediaService::MusicSnapshot() const {
    if (!state_) return {};
    std::lock_guard lock(state_->mutex);
    return state_->musicSnapshot;
}

void MediaService::SetMusicPolicy(MusicPolicy policy) {
    if (!state_) return;
    {
        std::lock_guard lock(state_->mutex);
        if (state_->musicPolicy == policy) return;
        state_->musicPolicy = std::move(policy);
        ++state_->musicRevision;
        state_->musicSnapshot = {};
        state_->dirty |= PlaybackDirty | MetadataDirty;
    }
    state_->wake.notify_one();
}

void MediaService::Request(MediaAction action,std::uint64_t revision,std::int64_t position) {
    Request(action,revision,position,false);
}

void MediaService::Request(MediaAction action, std::uint64_t revision, std::int64_t position, bool musicSession) {
    if (!state_) return;
    {
        std::lock_guard lock(state_->mutex);
        if (state_->requests.size() >= 12) return;
        state_->requests.push_back({action, revision, position, musicSession});
    }
    state_->wake.notify_one();
}

void MediaService::Run(const std::shared_ptr<State>& state) {
    MediaSnapshot snapshot,music;
    snapshot.connecting=music.connecting=false;
    unsigned policyRevision=0;
    bool apartment = false;
    const auto stop = state->stop.get();
    try {
        winrt::init_apartment();
        apartment = true;
        ManagerWatch manager;
        manager.manager = Await(Manager::RequestAsync(), stop);
        const std::weak_ptr<State> weak = state;
        const auto signal = [weak](unsigned mask) {
            if (const auto alive = weak.lock()) alive->Dirty(mask);
        };
        manager.sessions = manager.manager.SessionsChanged([signal](auto const&, auto const&) { signal(SessionsDirty); });
        manager.current = manager.manager.CurrentSessionChanged([signal](auto const&, auto const&) { signal(PlaybackDirty); });
        std::vector<std::unique_ptr<PlaybackWatch>> watched;
        SelectionWatch selected,musicSelected;
        MusicPolicy policy;
        std::wstring pinnedSource;
        MediaSnapshot::Clock::time_point reconnectUntil{}, timelineCheck{};
        std::uint64_t revision=0,musicTrackRevision=0;
        std::int64_t reportedPosition=0,reportedStamp=0,musicPosition=0,musicStamp=0;

        while (true) {
            unsigned changed = 0;
            std::deque<::Request> requests;
            {
                std::unique_lock lock(state->mutex);
                const auto ready = [&] { return state->stopping || state->dirty || !state->requests.empty(); };
                const auto deadline = reconnectUntil == MediaSnapshot::Clock::time_point{} ? timelineCheck :
                    timelineCheck == MediaSnapshot::Clock::time_point{} ? reconnectUntil : std::min(reconnectUntil, timelineCheck);
                if (deadline == MediaSnapshot::Clock::time_point{}) state->wake.wait(lock, ready);
                else if (!state->wake.wait_until(lock, deadline, ready)) {
                    if (deadline == reconnectUntil) state->dirty |= SessionsDirty;
                    if (deadline == timelineCheck) state->dirty |= TimelineDirty;
                }
                if (state->stopping) break;
                changed = std::exchange(state->dirty, 0);
                requests.swap(state->requests);
                if(policyRevision!=state->musicRevision) {
                    policy=state->musicPolicy;
                    policy.allow=music_source::Lower(policy.allow);
                    policy.block=music_source::Lower(policy.block);
                    policyRevision=state->musicRevision;
                }
            }
            try {
                if (changed & SessionsDirty) {
                    std::vector<std::unique_ptr<PlaybackWatch>> next;
                    for (const auto& session : manager.manager.GetSessions()) {
                        const auto previous=std::find_if(watched.begin(),watched.end(),[&](const auto& item){return item && item->session==session;});
                        if(previous!=watched.end()) {next.push_back(std::move(*previous));continue;}
                        auto watch=std::make_unique<PlaybackWatch>();
                        watch->session=session;
                        watch->sourceId=session.SourceAppUserModelId();
                        watch->name=PlayerName(watch->sourceId);
                        watch->token=session.PlaybackInfoChanged([signal](auto const&,auto const&){signal(PlaybackDirty);});
                        watch->metadata=session.MediaPropertiesChanged([signal,dirty=watch->dirty](auto const&,auto const&){
                            *dirty=true;
                            signal(MetadataDirty);
                        });
                        next.push_back(std::move(watch));
                    }
                    watched.swap(next);
                }

                const auto find = [&](const Session& session) {
                    return std::find_if(watched.begin(), watched.end(), [&](const auto& item) { return item->session == session; });
                };
                Session choice = selected.session;
                if (changed & (SessionsDirty | PlaybackDirty)) {
                    if (find(choice) == watched.end()) choice = nullptr;
                    if (!pinnedSource.empty()) {
                        if (!choice) {
                            const auto matching = std::find_if(watched.begin(), watched.end(), [&](const auto& item) {
                                return item->session.SourceAppUserModelId() == pinnedSource;
                            });
                            if (matching != watched.end()) choice = (*matching)->session;
                        }
                        const auto now = std::chrono::steady_clock::now();
                        if (choice) reconnectUntil = {};
                        else if (!reconnectUntil.time_since_epoch().count()) reconnectUntil = now + std::chrono::seconds(2);
                        else if (now >= reconnectUntil) { pinnedSource.clear(); reconnectUntil = {}; }
                    }
                    if (pinnedSource.empty()) {
                        const auto current = manager.manager.GetCurrentSession();
                        if (current && find(current) != watched.end() && Playing(current)) choice = current;
                        if (!choice || !Playing(choice)) {
                            const auto playing = std::find_if(watched.begin(), watched.end(), [](const auto& item) { return Playing(item->session); });
                            if (playing != watched.end()) choice = (*playing)->session;
                            else if (!choice && current && find(current) != watched.end()) choice = current;
                            else if (!choice && !watched.empty()) choice = watched.front()->session;
                        }
                    }
                }
                for (const auto& request : requests) {
                    auto& target= request.musicSession?music:snapshot;
                    const auto player=request.musicSession?musicSelected.session:choice;
                    if (!player || request.revision!=(request.musicSession?music.revision:revision) ||
                        (request.musicSession?(!policy.enabled || find(player)==watched.end()):choice!=selected.session)) continue;
                    bool accepted = false;
                    switch (request.action) {
                    case MediaAction::SwitchSession: {
                        if(request.musicSession) continue;
                        const auto current = find(choice);
                        if (current != watched.end() && watched.size() > 1) {
                            const auto next = std::next(current);
                            choice = (next == watched.end() ? watched.front() : *next)->session;
                            pinnedSource = choice.SourceAppUserModelId();
                            reconnectUntil = {};
                        }
                        accepted = true;
                        break;
                    }
                    case MediaAction::Play:
                        if (target.canPlay) accepted = Await(player.TryPlayAsync(), stop);
                        else if (target.canToggle && !target.playing) accepted = Await(player.TryTogglePlayPauseAsync(), stop);
                        break;
                    case MediaAction::Pause:
                        if (target.canPause) accepted = Await(player.TryPauseAsync(), stop);
                        else if (target.canToggle && target.playing) accepted = Await(player.TryTogglePlayPauseAsync(), stop);
                        break;
                    case MediaAction::Previous: if (target.canPrevious) accepted = Await(player.TrySkipPreviousAsync(), stop); break;
                    case MediaAction::Next: if (target.canNext) accepted = Await(player.TrySkipNextAsync(), stop); break;
                    case MediaAction::Seek:
                        if (target.canSeek) accepted = Await(player.TryChangePlaybackPositionAsync(
                            std::clamp(request.position, target.seekStart, target.seekEnd)), stop);
                        break;
                    }
                    target.notice = accepted ? L"" : L"Player did not accept that action";
                }
                if (choice != selected.session) {
                    selected.Reset();
                    selected.session = choice;
                    snapshot = {};
                    snapshot.connecting = false;
                    reportedPosition = reportedStamp = 0;
                    timelineCheck = {};
                    ++revision;
                    changed |= MetadataDirty | PlaybackDirty;
                    if (choice) {
                        selected.timeline = choice.TimelinePropertiesChanged([signal](auto const&, auto const&) { signal(TimelineDirty); });
                    }
                }
                snapshot.sessions = watched.size();
                snapshot.revision = revision;
                snapshot.available = static_cast<bool>(choice);
                bool clockChanged=false, musicChanged=false;
                PlaybackWatch* winner=nullptr;
                auto* primary=choice?find(choice)->get():nullptr;
                bool primaryMetadata=false, musicMetadata=false;
                int best=0;
                if(changed!=TimelineDirty) {
                    for(const auto& watchedItem:watched) {
                        auto& watch=*watchedItem;
                        const bool playing=policy.enabled && Playing(watch.session);
                        const bool candidate=policy.enabled && (playing || watch.session==musicSelected.session) &&
                            !music_source::Social(music_source::Lower(watch.sourceId));
                        if((candidate || &watch==primary) && watch.dirty->exchange(false)) {
                            watch.details=nullptr;
                            try {watch.details=Await(watch.session.TryGetMediaPropertiesAsync(),stop);}
                            catch(const winrt::hresult_error&) {}
                            if(&watch==primary) primaryMetadata=true;
                            if(watch.session==musicSelected.session) musicMetadata=true;
                        }
                        if(!candidate || !watch.details) continue;
                        const auto reported=watch.details.PlaybackType();
                        const int kind=reported?static_cast<int>(reported.Value()):0;
                        const auto rank=music_source::Rank(policy,watch.sourceId,watch.name,watch.details.Title(),
                            watch.details.Artist(),watch.details.AlbumTitle(),kind);
                        if(!rank) continue;
                        const int priority=rank+(playing?10:0);
                        if(priority>best || (priority==best && watch.session==musicSelected.session)) {
                            winner=&watch;
                            best=priority;
                        }
                    }
                    const auto musicChoice=winner?winner->session:Session{nullptr};
                    if(musicChoice!=musicSelected.session) {
                        musicSelected.Reset();
                        musicSelected.session=musicChoice;
                        music={};
                        music.connecting=false;
                        music.revision=++musicTrackRevision;
                        musicPosition=musicStamp=0;
                        musicMetadata=true;
                    }
                    if(musicChoice && musicChoice!=choice && !musicSelected.timeline.value)
                        musicSelected.timeline=musicChoice.TimelinePropertiesChanged([signal](auto const&,auto const&){signal(TimelineDirty);});
                }
                if(primary) {
                    clockChanged=Sample(choice,snapshot,reportedPosition,reportedStamp);
                    if(primaryMetadata || snapshot.sourceId.empty()) ReadMetadata(snapshot,*primary,stop);
                }
                music.available=static_cast<bool>(musicSelected.session);
                if(musicSelected.session && musicSelected.session==choice) {
                    const auto ownRevision=music.revision;
                    music=snapshot;
                    music.revision=ownRevision;
                    musicPosition=reportedPosition;
                    musicStamp=reportedStamp;
                } else if(musicSelected.session) {
                    musicChanged=Sample(musicSelected.session,music,musicPosition,musicStamp);
                    if(musicMetadata && winner) ReadMetadata(music,*winner,stop);
                }
                // Both views share the existing timeline reconciliation deadline.
                timelineCheck=snapshot.playing || music.playing?MediaSnapshot::Clock::now()+std::chrono::milliseconds(400):
                    MediaSnapshot::Clock::time_point{};
                if(changed!=TimelineDirty || clockChanged || musicChanged || !requests.empty())
                    state->Publish(snapshot,music,policyRevision);
            } catch (const winrt::hresult_error&) {
                if (WaitForSingleObject(stop, 0) != WAIT_TIMEOUT) break;
                snapshot.notice = L"Windows media session could not be read";
                state->Publish(snapshot,{},policyRevision);
            }
        }
    } catch (...) {
        snapshot.notice = L"Windows media access is unavailable";
        state->Publish(snapshot,{},policyRevision);
    }
    if (apartment) winrt::uninit_apartment();
}
