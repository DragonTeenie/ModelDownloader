#pragma once

// The QuestSaber remote: one background worker thread that pairs the headset,
// polls for tasks (adaptive interval), executes them in order and reports the
// results. It never touches Unity: the game glue (RemoteGlue.cpp) feeds it the
// game state and receives callbacks, which it moves to the main thread itself.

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
        std::string statusText;  // short, for the UI
        int64_t lastContact = 0;  // unix seconds, 0 = never
        std::vector<std::string> accounts;

        bool pairingActive = false;
        bool pairingRequesting = false;
        std::string pairingCode;
        int64_t pairingExpiresAt = 0;
        std::string pairingError;

        std::vector<ActivityItem> activity;  // newest first, max 10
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
        /// Snapshot changed (worker thread).
        std::function<void()> changed;
        /// One short message to show in the menu (worker thread; only sent while in the menu).
        std::function<void(std::string const&)> notify;
        /// Songs/playlists changed: refresh SongCore (worker thread; only sent while in the menu).
        std::function<void()> refreshSongs;
        /// Optional mods present (called on the worker thread; must be thread safe).
        std::function<bool()> songCoreLoaded;
        std::function<bool()> playlistsSupported;
    };

    class RemoteService {
       public:
        static RemoteService& Get();

        /// Starts the worker. `gameVersion` like "1.40.8_7379", `appVersion` the mod version.
        void Start(std::string gameVersion, std::string selfId, std::string appVersion, Settings settings, Callbacks callbacks);
        /// Stops the worker and waits for it (a running download is cancelled).
        void Stop();

        // ---- From the main thread (cheap, never block) ----
        void SetGameState(GameState state);
        void SetFocused(bool focused);
        /// Level paused (pause menu): no polling until resumed.
        void SetPaused(bool paused);
        void SetSettings(Settings settings);
        void SetRemoteScreenOpen(bool open);
        void RequestPairingCode();
        void CancelPairing();
        void Reset();
        void PollNow();

        Snapshot GetSnapshot() const;

        struct Impl;  // implementation detail (RemoteService.cpp)

       private:
        RemoteService() = default;
        Impl* impl = nullptr;
    };

    /// "Online", "Offline", ... for the UI.
    char const* ConnectionName(Connection c);
}
