#pragma once

// Parsing of the QuestSaber API answers and the command whitelist. Field names are matched loosely because most answers aren't documented.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace QuestSaber::Remote {

    struct PairingCode {
        std::string code;
        int64_t expiresAt = 0;  // unix seconds, 0 = unknown
    };
    // {"success":true,"code":"6VJSAH","expires_at":"..."}, also pairing_code / expires_in
    std::optional<PairingCode> ParsePairingRegister(std::string_view body, int64_t now);

    struct PairingStatus {
        bool connected = false;
        bool claimed = false;
        bool expired = false;
        std::vector<std::string> accounts;
    };
    // {"connected":false,"code_claimed":false}, plus account names once linked
    std::optional<PairingStatus> ParsePairingStatus(std::string_view body);

    struct Task {
        int64_t id = 0;
        std::string command;
        std::string payload;  // raw JSON object text, a plain string, or ""
        int priority = 0;
        std::string createdAt;
    };
    // {"tasks":[...]}, {"data":[...]} or a plain array
    std::optional<std::vector<Task>> ParseTasks(std::string_view body);

    std::string ServerError(std::string_view body);

    // ISO 8601 ("2026-12-08T19:50:48+00:00", "...Z", "2026-12-08 19:50:48") -> unix seconds.
    std::optional<int64_t> ParseIsoTime(std::string_view text);

    struct BeatSaverMap {
        std::string key;
        std::string name;
        std::string songName;
        std::string mapper;
        std::string downloadUrl;
    };
    std::optional<BeatSaverMap> ParseBeatSaverMap(std::string_view body);

    std::string SongFolderName(BeatSaverMap const& map);

    struct PlaylistInfo {
        std::string title;
        struct Song {
            std::string key;
            std::string hash;
        };
        std::vector<Song> songs;
    };
    std::optional<PlaylistInfo> ParsePlaylist(std::string_view body);

    std::string CompletionJson(std::string_view deviceUid, int64_t taskId, bool success, std::string_view errorMessage);

    std::string JsonString(std::string_view text);

    // Handles filename*=UTF-8''... and filename="...". Not sanitised.
    std::string ParseContentDisposition(std::string_view header);

    std::string FormEncode(std::string_view text);

    enum class CommandKind { InstallModel, InstallSong, InstallPlaylist, InstallQmod, UninstallQmod, DeleteFile, DeleteModel };

    enum class ModelKind { Saber, Cyoob, Box };

    struct Payload {
        std::string targetName;
        std::string name;
        std::string title;
        std::string modId;
        std::string url;
        std::string type;
        bool downloadMissing = true;  // download_missing / download_songs (playlists); default on
    };

    struct Command {
        CommandKind kind{};
        ModelKind model = ModelKind::Saber;
        std::string argument;
        Payload payload;

        std::string Describe() const;
    };

    // Returns the parsed command, or why it was refused.
    std::variant<Command, std::string> ParseCommand(std::string_view command, std::string_view payload);

    Payload ParsePayload(std::string_view payload);

    std::string_view ModelKindName(ModelKind kind);
}
