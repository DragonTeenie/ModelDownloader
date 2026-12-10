#include "Remote/Protocol.hpp"

#include "Remote/Safety.hpp"

#include "rapidjson/document.h"
#include "rapidjson/stringbuffer.h"
#include "rapidjson/writer.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace QuestSaber::Remote {

    namespace {
        using Value = rapidjson::Value;

        bool ParseJson(rapidjson::Document& doc, std::string_view body) {
            doc.Parse(body.data(), body.size());
            return !doc.HasParseError();
        }

        Value const* Member(Value const& obj, char const* key) {
            if (!obj.IsObject())
                return nullptr;
            auto it = obj.FindMember(key);
            return it == obj.MemberEnd() ? nullptr : &it->value;
        }

        // String value of the first present key; numbers are converted.
        std::string GetString(Value const& obj, std::initializer_list<char const*> keys) {
            for (auto key : keys) {
                auto v = Member(obj, key);
                if (!v)
                    continue;
                if (v->IsString())
                    return std::string(v->GetString(), v->GetStringLength());
                if (v->IsInt64())
                    return std::to_string(v->GetInt64());
                if (v->IsUint64())
                    return std::to_string(v->GetUint64());
            }
            return {};
        }

        std::optional<int64_t> GetInt(Value const& obj, std::initializer_list<char const*> keys) {
            for (auto key : keys) {
                auto v = Member(obj, key);
                if (!v)
                    continue;
                if (v->IsInt64())
                    return v->GetInt64();
                if (v->IsDouble())
                    return static_cast<int64_t>(v->GetDouble());
                if (v->IsString()) {
                    std::string s(v->GetString(), v->GetStringLength());
                    if (s.empty() || s.size() > 18 || !std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); }))
                        continue;
                    return std::strtoll(s.c_str(), nullptr, 10);
                }
            }
            return std::nullopt;
        }

        std::optional<bool> GetBool(Value const& obj, std::initializer_list<char const*> keys) {
            for (auto key : keys) {
                auto v = Member(obj, key);
                if (!v)
                    continue;
                if (v->IsBool())
                    return v->GetBool();
                if (v->IsInt64())
                    return v->GetInt64() != 0;
                if (v->IsString()) {
                    std::string s(v->GetString(), v->GetStringLength());
                    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
                    if (s == "true" || s == "1" || s == "yes")
                        return true;
                    if (s == "false" || s == "0" || s == "no" || s.empty())
                        return false;
                }
            }
            return std::nullopt;
        }

        // Unwraps {"data": {...}} / {"result": {...}} envelopes.
        Value const& Unwrap(Value const& root) {
            for (auto key : {"data", "result"}) {
                if (auto v = Member(root, key); v && v->IsObject())
                    return *v;
            }
            return root;
        }

        std::string Compact(Value const& v) {
            rapidjson::StringBuffer buffer;
            rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
            v.Accept(writer);
            return std::string(buffer.GetString(), buffer.GetSize());
        }

        std::string AccountName(Value const& v) {
            if (v.IsString())
                return std::string(v.GetString(), v.GetStringLength());
            if (v.IsObject())
                return GetString(v, {"username", "user_name", "display_name", "displayName", "name", "nickname", "account_name"});
            return {};
        }

        void AddAccount(std::vector<std::string>& accounts, std::string name) {
            name = CleanMessage(name, 64);
            if (!name.empty() && std::find(accounts.begin(), accounts.end(), name) == accounts.end())
                accounts.push_back(std::move(name));
        }

        std::string Lower(std::string_view s) {
            std::string out(s);
            std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return std::tolower(c); });
            return out;
        }
    }

    std::optional<int64_t> ParseIsoTime(std::string_view text) {
        int y, mo, d, h = 0, mi = 0, s = 0;
        std::string str(text);
        int consumed = 0;
        if (std::sscanf(str.c_str(), "%4d-%2d-%2d%n", &y, &mo, &d, &consumed) != 3)
            return std::nullopt;
        size_t pos = consumed;
        if (pos < str.size() && (str[pos] == 'T' || str[pos] == ' ')) {
            int used = 0;
            if (std::sscanf(str.c_str() + pos + 1, "%2d:%2d:%2d%n", &h, &mi, &s, &used) != 3)
                return std::nullopt;
            pos += 1 + used;
            // fractional seconds
            if (pos < str.size() && str[pos] == '.') {
                pos++;
                while (pos < str.size() && std::isdigit(static_cast<unsigned char>(str[pos])))
                    pos++;
            }
        }
        int64_t offset = 0;
        if (pos < str.size() && (str[pos] == '+' || str[pos] == '-')) {
            int oh = 0, om = 0;
            if (std::sscanf(str.c_str() + pos + 1, "%2d:%2d", &oh, &om) < 1)
                return std::nullopt;
            offset = (oh * 3600 + om * 60) * (str[pos] == '+' ? 1 : -1);
        }
        std::tm tm{};
        tm.tm_year = y - 1900;
        tm.tm_mon = mo - 1;
        tm.tm_mday = d;
        tm.tm_hour = h;
        tm.tm_min = mi;
        tm.tm_sec = s;
        return static_cast<int64_t>(timegm(&tm)) - offset;
    }

    std::optional<PairingCode> ParsePairingRegister(std::string_view body, int64_t now) {
        rapidjson::Document doc;
        if (!ParseJson(doc, body) || !doc.IsObject())
            return std::nullopt;
        auto const& obj = Unwrap(doc);
        PairingCode result;
        result.code = GetString(obj, {"code", "pairing_code", "pairingCode"});
        if (result.code.empty())
            result.code = GetString(doc, {"code", "pairing_code", "pairingCode"});
        // codes are short and alphanumeric, don't show anything else
        if (result.code.empty() || result.code.size() > 16 ||
            !std::all_of(result.code.begin(), result.code.end(), [](unsigned char c) { return std::isalnum(c) || c == '-'; }))
            return std::nullopt;
        auto expires = GetString(obj, {"expires_at", "expiresAt", "expires"});
        if (auto t = ParseIsoTime(expires))
            result.expiresAt = *t;
        else if (auto in = GetInt(obj, {"expires_in", "expiresIn", "ttl"}))
            result.expiresAt = now + *in;
        else if (auto at = GetInt(obj, {"expires_at", "expiresAt"}); at && *at > 1000000000)
            result.expiresAt = *at;
        return result;
    }

    std::optional<PairingStatus> ParsePairingStatus(std::string_view body) {
        rapidjson::Document doc;
        if (!ParseJson(doc, body) || !doc.IsObject())
            return std::nullopt;
        auto const& obj = Unwrap(doc);
        PairingStatus status;
        status.connected = GetBool(obj, {"connected", "paired", "linked", "is_connected"}).value_or(false);
        status.claimed = GetBool(obj, {"code_claimed", "claimed", "codeClaimed"}).value_or(false);
        status.expired = GetBool(obj, {"code_expired", "expired"}).value_or(false);
        auto state = Lower(GetString(obj, {"status", "state"}));
        if (state == "expired")
            status.expired = true;
        if (state == "claimed" || state == "connected" || state == "paired")
            status.claimed = true;

        for (auto key : {"accounts", "users", "linked_accounts", "linked_users", "usernames", "owners"}) {
            if (auto v = Member(obj, key); v && v->IsArray()) {
                for (auto const& entry : v->GetArray())
                    AddAccount(status.accounts, AccountName(entry));
            }
        }
        for (auto key : {"username", "user_name", "account", "user", "owner", "account_name", "display_name"}) {
            if (auto v = Member(obj, key))
                AddAccount(status.accounts, AccountName(*v));
        }
        return status;
    }

    std::optional<std::vector<Task>> ParseTasks(std::string_view body) {
        rapidjson::Document doc;
        if (!ParseJson(doc, body))
            return std::nullopt;
        Value const* list = nullptr;
        if (doc.IsArray()) {
            list = &doc;
        } else if (doc.IsObject()) {
            for (auto key : {"tasks", "data", "pending", "items", "result"}) {
                auto v = Member(doc, key);
                if (v && v->IsArray()) {
                    list = v;
                    break;
                }
                if (v && v->IsObject()) {
                    if (auto inner = Member(*v, "tasks"); inner && inner->IsArray()) {
                        list = inner;
                        break;
                    }
                }
            }
            if (!list) {
                // {"success":true} / {"tasks":null} / {"message":"No pending tasks"} = nothing to do
                if (ServerError(body).empty() || GetBool(doc, {"success"}).value_or(false))
                    return std::vector<Task>{};
                return std::nullopt;
            }
        } else {
            return std::nullopt;
        }
        std::vector<Task> tasks;
        for (auto const& entry : list->GetArray()) {
            if (!entry.IsObject())
                continue;
            auto id = GetInt(entry, {"id", "task_id", "taskId"});
            Task task;
            task.command = GetString(entry, {"command", "cmd", "action"});
            if (!id || *id <= 0 || task.command.empty())
                continue;
            task.id = *id;
            if (auto p = Member(entry, "payload")) {
                if (p->IsString()) {
                    task.payload = std::string(p->GetString(), p->GetStringLength());
                } else if (p->IsObject()) {
                    task.payload = Compact(*p);
                }
            }
            task.priority = static_cast<int>(GetInt(entry, {"priority", "prio"}).value_or(5));
            task.createdAt = GetString(entry, {"created_at", "createdAt", "created"});
            tasks.push_back(std::move(task));
        }
        // Same order as the server: lowest priority number first, then oldest.
        std::stable_sort(tasks.begin(), tasks.end(), [](Task const& a, Task const& b) {
            if (a.priority != b.priority)
                return a.priority < b.priority;
            if (a.createdAt != b.createdAt && !a.createdAt.empty() && !b.createdAt.empty())
                return a.createdAt < b.createdAt;
            return a.id < b.id;
        });
        return tasks;
    }

    std::string ServerError(std::string_view body) {
        rapidjson::Document doc;
        if (!ParseJson(doc, body) || !doc.IsObject())
            return {};
        auto error = GetString(doc, {"error", "message", "error_message"});
        if (error.empty()) {
            if (auto v = Member(doc, "error"); v && v->IsObject())
                error = GetString(*v, {"message", "error"});
        }
        return CleanMessage(error, 200);
    }

    std::optional<BeatSaverMap> ParseBeatSaverMap(std::string_view body) {
        rapidjson::Document doc;
        if (!ParseJson(doc, body) || !doc.IsObject())
            return std::nullopt;
        BeatSaverMap map;
        map.key = GetString(doc, {"id", "key"});
        map.name = GetString(doc, {"name"});
        if (auto meta = Member(doc, "metadata"); meta && meta->IsObject()) {
            map.songName = GetString(*meta, {"songName"});
            map.mapper = GetString(*meta, {"levelAuthorName"});
        }
        if (map.mapper.empty()) {
            if (auto uploader = Member(doc, "uploader"); uploader && uploader->IsObject())
                map.mapper = GetString(*uploader, {"name"});
        }
        if (auto versions = Member(doc, "versions"); versions && versions->IsArray() && !versions->Empty()) {
            // versions[0] is the latest published version
            map.downloadUrl = GetString((*versions)[0], {"downloadURL", "downloadUrl"});
        }
        if (map.key.empty() || map.downloadUrl.empty())
            return std::nullopt;
        if (map.songName.empty())
            map.songName = map.name;
        return map;
    }

    std::string SongFolderName(BeatSaverMap const& map) {
        auto key = SafeFileName(map.key, 16);
        auto detail = SafeFileName(map.songName + " - " + map.mapper, 100);
        auto name = detail.empty() ? key : key + " (" + detail + ")";
        return SafeFileName(name, 120);
    }

    std::optional<PlaylistInfo> ParsePlaylist(std::string_view body) {
        rapidjson::Document doc;
        if (!ParseJson(doc, body) || !doc.IsObject())
            return std::nullopt;
        PlaylistInfo info;
        info.title = GetString(doc, {"playlistTitle", "title", "name"});
        auto songs = Member(doc, "songs");
        if (!songs || !songs->IsArray())
            return std::nullopt;
        for (auto const& entry : songs->GetArray()) {
            if (!entry.IsObject())
                continue;
            PlaylistInfo::Song song{Lower(GetString(entry, {"key"})), Lower(GetString(entry, {"hash"}))};
            auto hexOnly = [](std::string const& s) { return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isxdigit(c); }); };
            if (!hexOnly(song.key) || song.key.size() > 10)
                song.key.clear();
            if (!hexOnly(song.hash) || song.hash.size() != 40)
                song.hash.clear();
            if (!song.key.empty() || !song.hash.empty())
                info.songs.push_back(std::move(song));
        }
        return info;
    }

    std::string JsonString(std::string_view text) {
        rapidjson::StringBuffer buffer;
        rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
        writer.String(text.data(), static_cast<rapidjson::SizeType>(text.size()));
        return std::string(buffer.GetString(), buffer.GetSize());
    }

    std::string CompletionJson(std::string_view deviceUid, int64_t taskId, bool success, std::string_view errorMessage) {
        std::string json = "{\"device_uid\":" + JsonString(deviceUid) + ",\"task_id\":" + std::to_string(taskId) +
                           ",\"success\":" + (success ? "true" : "false") + ",\"error_message\":";
        json += success ? "null" : JsonString(CleanMessage(errorMessage));
        json += "}";
        return json;
    }

    std::string ParseContentDisposition(std::string_view header) {
        auto lower = Lower(header);
        auto percentDecode = [](std::string_view v) {
            std::string out;
            for (size_t i = 0; i < v.size(); i++) {
                if (v[i] == '%' && i + 2 < v.size() && std::isxdigit(static_cast<unsigned char>(v[i + 1])) &&
                    std::isxdigit(static_cast<unsigned char>(v[i + 2]))) {
                    out += static_cast<char>(std::stoi(std::string(v.substr(i + 1, 2)), nullptr, 16));
                    i += 2;
                } else {
                    out += v[i];
                }
            }
            return out;
        };
        auto valueAt = [&](size_t pos) {
            std::string_view rest = header.substr(pos);
            while (!rest.empty() && rest.front() == ' ')
                rest.remove_prefix(1);
            if (!rest.empty() && rest.front() == '"') {
                rest.remove_prefix(1);
                auto end = rest.find('"');
                return std::string(rest.substr(0, end));
            }
            auto end = rest.find(';');
            auto value = rest.substr(0, end);
            while (!value.empty() && (value.back() == ' ' || value.back() == '\r' || value.back() == '\n'))
                value.remove_suffix(1);
            return std::string(value);
        };
        if (auto pos = lower.find("filename*="); pos != std::string::npos) {
            auto value = valueAt(pos + 10);
            if (auto quote = value.find("''"); quote != std::string::npos)
                value = value.substr(quote + 2);
            return percentDecode(value);
        }
        if (auto pos = lower.find("filename="); pos != std::string::npos)
            return valueAt(pos + 9);
        return {};
    }

    std::string FormEncode(std::string_view text) {
        static constexpr char hex[] = "0123456789ABCDEF";
        std::string out;
        for (unsigned char c : text) {
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
                out += static_cast<char>(c);
            } else if (c == ' ') {
                out += '+';
            } else {
                out += '%';
                out += hex[c >> 4];
                out += hex[c & 15];
            }
        }
        return out;
    }

    // ---- Commands -------------------------------------------------------------------

    std::string_view ModelKindName(ModelKind kind) {
        switch (kind) {
            case ModelKind::Saber: return "saber";
            case ModelKind::Cyoob: return "cyoob";
            case ModelKind::Box: return "box";
        }
        return "saber";
    }

    Payload ParsePayload(std::string_view payload) {
        Payload result;
        auto trimmed = payload;
        while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front())))
            trimmed.remove_prefix(1);
        if (trimmed.empty())
            return result;
        if (trimmed.front() != '{') {
            // A bare string payload: a URL or a display name.
            std::string text = CleanMessage(trimmed, 2000);
            if (text.starts_with("https://") || text.starts_with("http://"))
                result.url = text;
            else
                result.name = text;
            return result;
        }
        rapidjson::Document doc;
        if (!ParseJson(doc, trimmed) || !doc.IsObject())
            return result;
        result.targetName = GetString(doc, {"target_name", "targetName", "filename", "file_name"});
        result.name = GetString(doc, {"name"});
        result.title = GetString(doc, {"title"});
        result.modId = GetString(doc, {"mod_id", "modId"});
        result.url = GetString(doc, {"url", "download_url", "downloadUrl"});
        result.type = GetString(doc, {"type", "model_type"});
        // on by default: a playlist without its songs is useless
        result.downloadMissing = GetBool(doc, {"download_missing", "download_songs", "downloadMissing", "download_missing_songs"}).value_or(true);
        return result;
    }

    std::string Command::Describe() const {
        std::string label = !payload.title.empty() ? payload.title : !payload.name.empty() ? payload.name : "";
        auto with = [&](std::string const& kind) { return label.empty() ? kind + " " + argument : kind + " \"" + label + "\""; };
        switch (kind) {
            case CommandKind::InstallModel:
                return with(model == ModelKind::Saber ? "Saber" : model == ModelKind::Cyoob ? "Note" : "Wall");
            case CommandKind::InstallSong: return with("Song");
            case CommandKind::InstallPlaylist: return label.empty() ? std::string("Playlist") : "Playlist \"" + label + "\"";
            case CommandKind::InstallQmod: return label.empty() ? std::string("Mod install") : "Mod \"" + label + "\"";
            case CommandKind::UninstallQmod: return "Remove mod " + argument;
            case CommandKind::DeleteFile: return "Delete " + SafeFileName(argument.substr(argument.rfind('/') + 1), 60);
            case CommandKind::DeleteModel: return "Delete model " + argument;
        }
        return argument;
    }

    namespace {
        bool IsIdToken(std::string_view s, size_t maxLength) {
            return !s.empty() && s.size() <= maxLength &&
                   std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; });
        }

        bool IsModId(std::string_view s) {
            return !s.empty() && s.size() <= 100 &&
                   std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-' || c == '.'; });
        }
    }

    std::variant<Command, std::string> ParseCommand(std::string_view text, std::string_view payloadText) {
        // tokenise: verb, object, rest (the rest keeps its spaces, for paths)
        std::string command = CleanMessage(text, 4096);
        auto nextToken = [&](size_t& pos) {
            while (pos < command.size() && command[pos] == ' ')
                pos++;
            size_t start = pos;
            while (pos < command.size() && command[pos] != ' ')
                pos++;
            return command.substr(start, pos - start);
        };
        size_t pos = 0;
        auto verb = Lower(nextToken(pos));
        auto object = Lower(nextToken(pos));
        while (pos < command.size() && command[pos] == ' ')
            pos++;
        std::string argument = command.substr(pos);
        while (!argument.empty() && argument.back() == ' ')
            argument.pop_back();

        Command result;
        result.payload = ParsePayload(payloadText);
        result.argument = argument;
        auto unsupported = std::string("Unsupported command: ") + CleanMessage(text, 60);

        if (verb == "install") {
            if (object == "saber" || object == "cyoob" || object == "note" || object == "box" || object == "wall") {
                if (!IsIdToken(argument, 64))
                    return std::string("Invalid model id.");
                result.kind = CommandKind::InstallModel;
                result.model = object == "saber" ? ModelKind::Saber : (object == "cyoob" || object == "note") ? ModelKind::Cyoob : ModelKind::Box;
                return result;
            }
            if (object == "song") {
                if (argument.empty() || argument.size() > 10 ||
                    !std::all_of(argument.begin(), argument.end(), [](unsigned char c) { return std::isxdigit(c); }))
                    return std::string("Invalid BeatSaver key.");
                result.kind = CommandKind::InstallSong;
                result.argument = Lower(argument);
                return result;
            }
            if (object == "playlist") {
                if (argument.empty() && !result.payload.url.empty())
                    result.argument = argument = result.payload.url;
                bool url = argument.starts_with("https://");
                if (!url && !IsIdToken(argument, 64))
                    return std::string("Invalid playlist id or URL.");
                result.kind = CommandKind::InstallPlaylist;
                return result;
            }
            if (object == "qmod" || object == "mod") {
                if (argument.empty() && !result.payload.url.empty())
                    result.argument = argument = result.payload.url;
                if (!argument.starts_with("https://"))
                    return std::string("Mods can only be installed from an https:// link.");
                result.kind = CommandKind::InstallQmod;
                return result;
            }
            return unsupported;
        }
        if (verb == "uninstall" && (object == "qmod" || object == "mod")) {
            if (argument.empty())
                result.argument = argument = result.payload.modId;
            if (!IsModId(argument))
                return std::string("Invalid mod id.");
            result.kind = CommandKind::UninstallQmod;
            return result;
        }
        if (verb == "delete" && object == "file") {
            if (argument.empty())
                return std::string("No path was given.");
            result.kind = CommandKind::DeleteFile;
            return result;
        }
        if (verb == "delete" && object == "model") {
            if (!IsIdToken(argument, 64))
                return std::string("Invalid model id.");
            result.kind = CommandKind::DeleteModel;
            return result;
        }
        return unsupported;
    }
}
