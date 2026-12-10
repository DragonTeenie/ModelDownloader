#pragma once

// Server contract (https://questsaber.com/assets/php/api/) and the command
// whitelist. Field names are parsed loosely since most success responses
// aren't documented. No Unity, tested on the host.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace QuestSaber::Remote {

    // ---- Responses ----------------------------------------------------------------

    struct PairingCode {
        std::string code;
        int64_t expiresAt = 0;  // unix seconds, 0 = unknown
    };
    /// pairing_register.php: {"success":true,"code":"6VJSAH","expires_at":"2026-12-08T19:50:48+00:00"}
    /// Also accepts pairing_code / expires_in / data:{...}.
    std::optional<PairingCode> ParsePairingRegister(std::string_view body, int64_t now);

    struct PairingStatus {
        bool connected = false;
        bool claimed = false;
        bool expired = false;
        std::vector<std::string> accounts;
    };
    /// pairing_status.php: {"connected":false,"code_claimed":false} plus account
    /// names under accounts/users/linked_accounts/... when connected.
    std::optional<PairingStatus> ParsePairingStatus(std::string_view body);

    struct Task {
        int64_t id = 0;
        std::string command;
        std::string payload;  // raw JSON object text, a plain string, or ""
        int priority = 0;
        std::string createdAt;
    };
    /// tasks_pending.php: {"tasks":[...]}, {"data":[...]} or a top-level array.
    /// Entries without a usable id or command are skipped.
    std::optional<std::vector<Task>> ParseTasks(std::string_view body);

    /// The "error"/"message" text of a JSON error body, or "".
    std::string ServerError(std::string_view body);

    /// ISO 8601 ("2026-12-08T19:50:48+00:00", "...Z", "2026-12-08 19:50:48") -> unix seconds.
    std::optional<int64_t> ParseIsoTime(std::string_view text);

    /// https://api.beatsaver.com/maps/id/<key>
    struct BeatSaverMap {
        std::string key;
        std::string name;
        std::string songName;
        std::string mapper;  // metadata.levelAuthorName
        std::string downloadUrl;  // versions[0].downloadURL
    };
    std::optional<BeatSaverMap> ParseBeatSaverMap(std::string_view body);

    /// SongCore folder name "<key> (<songName> - <mapper>)", made safe, max 120 bytes.
    std::string SongFolderName(BeatSaverMap const& map);

    /// A .bplist playlist: title and its songs (BeatSaver key and/or hash).
    struct PlaylistInfo {
        std::string title;
        struct Song {
            std::string key;
            std::string hash;
        };
        std::vector<Song> songs;
    };
    std::optional<PlaylistInfo> ParsePlaylist(std::string_view body);

    // ---- Requests -------------------------------------------------------------------

    std::string CompletionJson(std::string_view deviceUid, int64_t taskId, bool success, std::string_view errorMessage);

    /// Escapes a string for a JSON literal (with quotes).
    std::string JsonString(std::string_view text);

    /// File name from a Content-Disposition header value (filename*=UTF-8''... or
    /// filename="..."), percent-decoded, not yet sanitised. "" when absent.
    std::string ParseContentDisposition(std::string_view header);

    /// application/x-www-form-urlencoded value encoding.
    std::string FormEncode(std::string_view text);

    // ---- Commands -------------------------------------------------------------------

    enum class CommandKind { InstallModel, InstallSong, InstallPlaylist, InstallQmod, UninstallQmod, DeleteFile, DeleteModel };

    /// QuestSaber download types ("box" is used for walls).
    enum class ModelKind { Saber, Cyoob, Box };

    struct Payload {
        std::string targetName;  // target_name
        std::string name;
        std::string title;
        std::string modId;       // mod_id
        std::string url;
        std::string type;        // e.g. model type for "delete model"
        bool downloadMissing = true;  // download_missing / download_songs (playlists); default on
    };

    struct Command {
        CommandKind kind{};
        ModelKind model = ModelKind::Saber;
        std::string argument;  // id, key, url, mod id or path
        Payload payload;

        /// Short description for the activity list ("Saber 123", "Song 1a2b").
        std::string Describe() const;
    };

    /// Validates `command` against the whitelist. Returns the command or a
    /// user facing reason it was refused.
    std::variant<Command, std::string> ParseCommand(std::string_view command, std::string_view payload);

    Payload ParsePayload(std::string_view payload);

    /// "saber" / "cyoob" / "box" as used by download_model.php.
    std::string_view ModelKindName(ModelKind kind);
}
