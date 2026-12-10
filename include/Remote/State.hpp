#pragma once

// Remote state, saved to Configs/questsaber-remote.json. Only the worker thread touches it.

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
        int64_t time = 0;
    };

    struct PendingCompletion {
        int64_t id = 0;
        bool ok = false;
        std::string error;
    };

    // tasks_pending never returns a task twice, so we keep our own copy until it has run.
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
        std::deque<DoneTask> done;
        std::vector<PendingCompletion> outbox;  // executed but not yet acknowledged by the server
        std::vector<InboxTask> inbox;           // fetched but not run yet, in run order
        std::map<std::string, std::string> modelIndex;  // "saber:123" -> absolute file path
        std::map<std::string, ModRecord> mods;
        std::string lastModSyncHash;
        int64_t lastModSyncTime = 0;

        DoneTask const* FindDone(int64_t id) const;
        void RecordDone(DoneTask task);
        void RemoveFromOutbox(int64_t id);
        bool AddToInbox(std::vector<InboxTask> const& tasks);

        std::string Serialize() const;
        static std::optional<RemoteState> Parse(std::string_view json);
    };

    std::string NewDeviceUid();

    bool WriteFileAtomic(std::string const& path, std::string_view content);
    std::optional<std::string> ReadWholeFile(std::string const& path, size_t maxBytes = 16 * 1024 * 1024);

    // A corrupt file is kept as <path>.bad, and the device uid is recovered from it.
    RemoteState LoadState(std::string const& path);
    bool SaveState(std::string const& path, RemoteState const& state);

    std::string ModelIndexKey(std::string_view kind, std::string_view id);
}
