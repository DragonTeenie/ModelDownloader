#include "Remote/State.hpp"

#include "CustomLogger.hpp"
#include "Remote/Protocol.hpp"

#include "rapidjson/document.h"
#include "rapidjson/stringbuffer.h"
#include "rapidjson/writer.h"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>

namespace fs = std::filesystem;

namespace QuestSaber::Remote {

    DoneTask const* RemoteState::FindDone(int64_t id) const {
        for (auto it = done.rbegin(); it != done.rend(); ++it) {
            if (it->id == id)
                return &*it;
        }
        return nullptr;
    }

    void RemoteState::RecordDone(DoneTask task) {
        std::erase_if(done, [&](DoneTask const& d) { return d.id == task.id; });
        RemoveFromOutbox(task.id);
        outbox.push_back({task.id, task.ok, task.error});
        std::erase_if(inbox, [&](InboxTask const& t) { return t.id == task.id; });
        done.push_back(std::move(task));
        while (done.size() > MaxDone)
            done.pop_front();
    }

    void RemoteState::RemoveFromOutbox(int64_t id) {
        std::erase_if(outbox, [&](PendingCompletion const& c) { return c.id == id; });
    }

    bool RemoteState::AddToInbox(std::vector<InboxTask> const& tasks) {
        bool added = false;
        for (auto const& task : tasks) {
            if (task.id <= 0 || FindDone(task.id))
                continue;
            if (std::any_of(inbox.begin(), inbox.end(), [&](InboxTask const& t) { return t.id == task.id; }))
                continue;
            if (inbox.size() >= MaxInbox)
                break;
            inbox.push_back(task);
            added = true;
        }
        std::stable_sort(inbox.begin(), inbox.end(), [](InboxTask const& a, InboxTask const& b) {
            return a.priority != b.priority ? a.priority < b.priority : a.id < b.id;
        });
        return added;
    }

    namespace {
        using Writer = rapidjson::Writer<rapidjson::StringBuffer>;

        void Str(Writer& w, std::string const& s) { w.String(s.c_str(), static_cast<rapidjson::SizeType>(s.size())); }
        void Key(Writer& w, char const* k) { w.Key(k); }

        std::string GetStr(rapidjson::Value const& v, char const* key) {
            auto it = v.FindMember(key);
            if (it == v.MemberEnd() || !it->value.IsString())
                return {};
            return std::string(it->value.GetString(), it->value.GetStringLength());
        }
        int64_t GetI64(rapidjson::Value const& v, char const* key) {
            auto it = v.FindMember(key);
            return it != v.MemberEnd() && it->value.IsInt64() ? it->value.GetInt64() : 0;
        }
        bool GetB(rapidjson::Value const& v, char const* key) {
            auto it = v.FindMember(key);
            return it != v.MemberEnd() && it->value.IsBool() && it->value.GetBool();
        }
        rapidjson::Value const* GetArr(rapidjson::Value const& v, char const* key) {
            auto it = v.FindMember(key);
            return it != v.MemberEnd() && it->value.IsArray() ? &it->value : nullptr;
        }
        rapidjson::Value const* GetObj(rapidjson::Value const& v, char const* key) {
            auto it = v.FindMember(key);
            return it != v.MemberEnd() && it->value.IsObject() ? &it->value : nullptr;
        }

        bool IsHexUid(std::string const& s) {
            return s.size() == 32 && std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
        }
    }

    std::string RemoteState::Serialize() const {
        rapidjson::StringBuffer buffer;
        Writer w(buffer);
        w.StartObject();
        Key(w, "version");
        w.Int(1);
        Key(w, "device_uid");
        Str(w, deviceUid);
        Key(w, "linked");
        w.Bool(linked);
        Key(w, "unknown_device");
        w.Bool(unknownDevice);
        Key(w, "accounts");
        w.StartArray();
        for (auto const& a : accounts)
            Str(w, a);
        w.EndArray();
        Key(w, "done");
        w.StartArray();
        for (auto const& d : done) {
            w.StartObject();
            Key(w, "id");
            w.Int64(d.id);
            Key(w, "ok");
            w.Bool(d.ok);
            Key(w, "error");
            Str(w, d.error);
            Key(w, "title");
            Str(w, d.title);
            Key(w, "time");
            w.Int64(d.time);
            w.EndObject();
        }
        w.EndArray();
        Key(w, "outbox");
        w.StartArray();
        for (auto const& c : outbox) {
            w.StartObject();
            Key(w, "id");
            w.Int64(c.id);
            Key(w, "ok");
            w.Bool(c.ok);
            Key(w, "error");
            Str(w, c.error);
            w.EndObject();
        }
        w.EndArray();
        Key(w, "inbox");
        w.StartArray();
        for (auto const& t : inbox) {
            w.StartObject();
            Key(w, "id");
            w.Int64(t.id);
            Key(w, "command");
            Str(w, t.command);
            Key(w, "payload");
            Str(w, t.payload);
            Key(w, "priority");
            w.Int(t.priority);
            w.EndObject();
        }
        w.EndArray();
        Key(w, "model_index");
        w.StartObject();
        for (auto const& [k, v] : modelIndex) {
            Key(w, k.c_str());
            Str(w, v);
        }
        w.EndObject();
        Key(w, "mods");
        w.StartObject();
        for (auto const& [id, record] : mods) {
            Key(w, id.c_str());
            w.StartObject();
            Key(w, "installed_by");
            Str(w, record.installedBy);
            Key(w, "installed_timestamp");
            w.Int64(record.installedTimestamp);
            w.EndObject();
        }
        w.EndObject();
        Key(w, "last_mod_sync_hash");
        Str(w, lastModSyncHash);
        Key(w, "last_mod_sync_time");
        w.Int64(lastModSyncTime);
        w.EndObject();
        return std::string(buffer.GetString(), buffer.GetSize());
    }

    std::optional<RemoteState> RemoteState::Parse(std::string_view json) {
        rapidjson::Document doc;
        doc.Parse(json.data(), json.size());
        if (doc.HasParseError() || !doc.IsObject())
            return std::nullopt;
        RemoteState state;
        state.deviceUid = GetStr(doc, "device_uid");
        if (!IsHexUid(state.deviceUid))
            return std::nullopt;
        state.linked = GetB(doc, "linked");
        state.unknownDevice = GetB(doc, "unknown_device");
        if (auto a = GetArr(doc, "accounts")) {
            for (auto const& v : a->GetArray()) {
                if (v.IsString())
                    state.accounts.emplace_back(v.GetString(), v.GetStringLength());
            }
        }
        if (auto a = GetArr(doc, "done")) {
            for (auto const& v : a->GetArray()) {
                if (!v.IsObject())
                    continue;
                DoneTask d{GetI64(v, "id"), GetB(v, "ok"), GetStr(v, "error"), GetStr(v, "title"), GetI64(v, "time")};
                if (d.id > 0)
                    state.done.push_back(std::move(d));
            }
            while (state.done.size() > MaxDone)
                state.done.pop_front();
        }
        if (auto a = GetArr(doc, "outbox")) {
            for (auto const& v : a->GetArray()) {
                if (!v.IsObject())
                    continue;
                PendingCompletion c{GetI64(v, "id"), GetB(v, "ok"), GetStr(v, "error")};
                if (c.id > 0)
                    state.outbox.push_back(std::move(c));
            }
        }
        if (auto a = GetArr(doc, "inbox")) {
            for (auto const& v : a->GetArray()) {
                if (!v.IsObject())
                    continue;
                InboxTask t{GetI64(v, "id"), GetStr(v, "command"), GetStr(v, "payload"), static_cast<int>(GetI64(v, "priority"))};
                if (t.id > 0 && !t.command.empty() && state.inbox.size() < MaxInbox)
                    state.inbox.push_back(std::move(t));
            }
        }
        if (auto o = GetObj(doc, "model_index")) {
            for (auto const& m : o->GetObject()) {
                if (m.value.IsString())
                    state.modelIndex[std::string(m.name.GetString(), m.name.GetStringLength())] =
                        std::string(m.value.GetString(), m.value.GetStringLength());
            }
        }
        if (auto o = GetObj(doc, "mods")) {
            for (auto const& m : o->GetObject()) {
                if (m.value.IsObject())
                    state.mods[std::string(m.name.GetString(), m.name.GetStringLength())] = {GetStr(m.value, "installed_by"),
                                                                                             GetI64(m.value, "installed_timestamp")};
            }
        }
        state.lastModSyncHash = GetStr(doc, "last_mod_sync_hash");
        state.lastModSyncTime = GetI64(doc, "last_mod_sync_time");
        return state;
    }

    std::string NewDeviceUid() {
        unsigned char bytes[16] = {};
        bool filled = false;
        int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            filled = ::read(fd, bytes, sizeof(bytes)) == static_cast<ssize_t>(sizeof(bytes));
            ::close(fd);
        }
        if (!filled) {
            std::random_device rd;
            for (auto& b : bytes)
                b = static_cast<unsigned char>(rd());
        }
        static constexpr char hex[] = "0123456789abcdef";
        std::string uid;
        for (auto b : bytes) {
            uid += hex[b >> 4];
            uid += hex[b & 15];
        }
        return uid;
    }

    bool WriteFileAtomic(std::string const& path, std::string_view content) {
        std::error_code ec;
        fs::path target(path);
        fs::create_directories(target.parent_path(), ec);
        std::string tmp = path + ".tmp";
        int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd < 0) {
            LOG_ERROR("Could not open {} for writing ({})", tmp, errno);
            return false;
        }
        size_t written = 0;
        while (written < content.size()) {
            auto n = ::write(fd, content.data() + written, content.size() - written);
            if (n < 0) {
                if (errno == EINTR)
                    continue;
                break;
            }
            written += static_cast<size_t>(n);
        }
        bool ok = written == content.size() && ::fsync(fd) == 0;
        ok = ::close(fd) == 0 && ok;
        if (!ok || ::rename(tmp.c_str(), path.c_str()) != 0) {
            LOG_ERROR("Could not write {} ({})", path, errno);
            ::unlink(tmp.c_str());
            return false;
        }
        // make the rename itself durable
        int dir = ::open(target.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (dir >= 0) {
            ::fsync(dir);
            ::close(dir);
        }
        return true;
    }

    std::optional<std::string> ReadWholeFile(std::string const& path, size_t maxBytes) {
        std::ifstream in(path, std::ios::binary);
        if (!in)
            return std::nullopt;
        std::string data;
        char buffer[16384];
        while (in.read(buffer, sizeof(buffer)) || in.gcount() > 0) {
            data.append(buffer, static_cast<size_t>(in.gcount()));
            if (data.size() > maxBytes)
                return std::nullopt;
        }
        return data;
    }

    RemoteState LoadState(std::string const& path) {
        std::string salvagedUid;
        if (auto content = ReadWholeFile(path)) {
            if (auto state = RemoteState::Parse(*content))
                return *state;
            LOG_ERROR("Remote state file is corrupt, keeping a copy as .bad");
            // keep the device uid if it can still be read: it identifies this headset
            constexpr std::string_view key = "\"device_uid\":\"";
            if (auto pos = content->find(key); pos != std::string::npos) {
                auto candidate = content->substr(pos + key.size(), 32);
                if (IsHexUid(candidate))
                    salvagedUid = candidate;
            }
            std::error_code ec;
            fs::rename(path, path + ".bad", ec);
        } else {
            // a crash between write and rename leaves only the .tmp copy
            if (auto tmp = ReadWholeFile(path + ".tmp")) {
                if (auto state = RemoteState::Parse(*tmp))
                    return *state;
            }
        }
        RemoteState fresh;
        fresh.deviceUid = salvagedUid.empty() ? NewDeviceUid() : salvagedUid;
        fresh.linked = !salvagedUid.empty();
        SaveState(path, fresh);
        return fresh;
    }

    bool SaveState(std::string const& path, RemoteState const& state) { return WriteFileAtomic(path, state.Serialize()); }

    std::string ModelIndexKey(std::string_view kind, std::string_view id) { return std::string(kind) + ":" + std::string(id); }
}
