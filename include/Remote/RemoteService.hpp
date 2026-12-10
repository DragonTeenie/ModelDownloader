#pragma once

// The remote: one background thread that pairs the headset, polls for tasks and runs them. No Unity here; RemoteGlue feeds it the game state.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace QuestSaber::Remote {

    enum class GameState { Loading, Menu, Level };
    enum class Connection { Disabled, NotLinked, Connecting, Online, Offline, Error };

    struct ActivityItem {
        int64_t id = 0;
        std::string title;
        bool ok = false;
        bool running = false;
        std::string error;
        int64_t time = 0;  // unix seconds
    };

    struct Snapshot {
        bool enabled = true;
        bool linked = false;
        Connection connection = Connection::Disabled;
        std::string statusText;
        int64_t lastContact = 0;  // unix seconds, 0 = never
        std::vector<std::string> accounts;

        bool pairingActive = false;
        bool pairingRequesting = false;
        std::string pairingCode;
        int64_t pairingExpiresAt = 0;
        std::string pairingError;

        std::vector<ActivityItem> activity;
        std::string currentTask;
        float currentProgress = -1;
        int pendingModChanges = 0;  // mod changes since start: restart needed
        bool certificatesVerified = true;
    };

    struct Settings {
        bool enabled = true;
        bool allowRemoteMods = true;
        bool showNotifications = true;
    };

    struct Callbacks {
        std::function<void()> changed;
        std::function<void(std::string const&)> notify;
        std::function<void()> refreshSongs;
        // called on the worker thread
        std::function<bool()> songCoreLoaded;
        std::function<bool()> playlistsSupported;
    };

    class RemoteService {
       public:
        static RemoteService& Get();

        void Start(std::string gameVersion, std::string selfId, std::string appVersion, Settings settings, Callbacks callbacks);
        void Stop();

        void SetGameState(GameState state);
        void SetFocused(bool focused);
        void SetPaused(bool paused);
        void SetSettings(Settings settings);
        void SetRemoteScreenOpen(bool open);
        void RequestPairingCode();
        void CancelPairing();
        void Reset();
        void PollNow();

        Snapshot GetSnapshot() const;

        struct Impl;

       private:
        RemoteService() = default;
        Impl* impl = nullptr;
    };

    char const* ConnectionName(Connection c);
}
