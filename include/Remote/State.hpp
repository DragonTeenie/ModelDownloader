#pragma once

// Persistent remote state, written atomically (.tmp + fsync + rename) to
// /sdcard/ModData/com.beatgames.beatsaber/Configs/questsaber-remote.json.
// Owned by the RemoteService worker thread; the UI only sees copies.

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace QuestSaber::Remote {

    struct DoneTask {
        int64_t id = 0;
        bool ok = false;
        std::string error;
        std::string title;
        int64_t time = 0;  // unix seconds
    };

    struct PendingCompletion {
        int64_t id = 0;
        bool ok = false;
        std::string error;
    };

    /// A task fetched from the server but not finished yet. tasks_pending marks
    /// tasks as processing and never returns them again, so we keep our own copy.
    struct InboxTask {
        int64_t id = 0;
        std::string command;
        std::string payload;
        int priority = 0;
    };

    struct ModRecord {
        std::string installedBy;
        int64_t installedTimestamp = 0;
    };

    struct RemoteState {
        static constexpr size_t MaxDone = 500;
        static constexpr size_t MaxInbox = 200;

        std::string deviceUid;
        bool linked = false;     // pairing_status reported connected at least once
        bool unknownDevice = false;  // tasks_pending answered 404: stop polling
        std::vector<std::string> accounts;
        std::deque<DoneTask> done;              // newest at the back
        std::vector<PendingCompletion> outbox;  // executed but not yet acknowledged by the server
        std::vector<InboxTask> inbox;           // fetched but not run yet, in run order
        std::map<std::string, std::string> modelIndex;  // "saber:123" -> absolute file path
        std::map<std::string, ModRecord> mods;          // qmods installed through the remote
        std::string lastModSyncHash;
        int64_t lastModSyncTime = 0;

        DoneTask const* FindDone(int64_t id) const;
        /// Records the result and queues the completion, replacing older entries for the same id.
        void RecordDone(DoneTask task);
        void RemoveFromOutbox(int64_t id);
        /// Adds fetched tasks that aren't known yet and keeps the inbox in run order
        /// (priority, then id). Returns true if anything was added.
        bool AddToInbox(std::vector<InboxTask> const& tasks);

        std::string Serialize() const;
        static std::optional<RemoteState> Parse(std::string_view json);
    };

    /// Random 128-bit id as 32 lower-case hex characters.
    std::string NewDeviceUid();

    /// Writes `content` to `path` via "<path>.tmp", fsync and rename. Creates parent folders.
    bool WriteFileAtomic(std::string const& path, std::string_view content);
    std::optional<std::string> ReadWholeFile(std::string const& path, size_t maxBytes = 16 * 1024 * 1024);

    /// Loads the state file, or a fresh state with a new device uid. A
    /// corrupt file is kept as "<path>.bad" so the uid is never silently lost.
    RemoteState LoadState(std::string const& path);
    bool SaveState(std::string const& path, RemoteState const& state);

    /// Key for the model index.
    std::string ModelIndexKey(std::string_view kind, std::string_view id);
}
