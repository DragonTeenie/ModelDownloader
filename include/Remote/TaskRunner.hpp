#pragma once

// Runs one whitelisted remote command. Worker thread only.

#include "Remote/Http.hpp"
#include "Remote/Protocol.hpp"
#include "Remote/QMod.hpp"
#include "Remote/State.hpp"

#include <functional>
#include <string>

namespace QuestSaber::Remote {

    struct TaskResult {
        bool ok = false;
        bool retryable = false;  // transient network trouble: try again
        std::string error;
        bool modsChanged = false;    // a restart is needed
        bool songsChanged = false;   // SongCore should refresh (menu only)
        bool modelsChanged = false;
        bool deferred = false;   // not run now (too large while playing): try again later
        std::string detail;
    };

    struct TaskEnvironment {
        std::string gameVersion;
        std::string selfId;
        std::function<bool()> songCoreLoaded;
        std::function<bool()> playlistsSupported;
        std::function<bool()> allowRemoteMods;
    };

    class TaskRunner {
       public:
        explicit TaskRunner(TaskEnvironment env);

        // smallOnly (during a level): bigger downloads come back as `deferred`.
        TaskResult Run(Command const& command, RemoteState& state, std::string const& key, std::function<bool()> cancelled, int64_t deadline,
                       bool smallOnly = false);

        static void CleanTmp(std::string const& gameVersion);

        static constexpr uint64_t MaxSongBytes = 500ull * 1024 * 1024;
        static constexpr uint64_t MaxModBytes = 100ull * 1024 * 1024;
        static constexpr uint64_t MaxPlaylistBytes = 5ull * 1024 * 1024;
        static constexpr uint64_t SmallDownloadBytes = 5ull * 1024 * 1024;

       private:
        TaskResult InstallModel(Command const& c, RemoteState& state);
        TaskResult DeleteModel(Command const& c, RemoteState& state);
        TaskResult DeleteFile(Command const& c, RemoteState& state);
        TaskResult InstallSong(std::string const& key);
        TaskResult InstallSongFromMap(BeatSaverMap const& map, std::string const& tmpKey);
        TaskResult InstallPlaylist(Command const& c);
        TaskResult InstallQmod(Command const& c, RemoteState& state);
        TaskResult UninstallQmod(Command const& c, RemoteState& state);

        Http::DownloadOptions Options(uint64_t maxBytes) const;

        TaskEnvironment env;
        Http::Client api;
        QMod::Manager mods;
        std::string key;
        std::function<bool()> cancelled;
        int64_t deadline = 0;
        bool smallOnly = false;
    };
}
