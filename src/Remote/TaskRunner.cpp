#include "Remote/TaskRunner.hpp"

#include "Core/Model.hpp"
#include "CustomLogger.hpp"
#include "Remote/Safety.hpp"
#include "Remote/Zip.hpp"
#include "Services/Services.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <filesystem>

namespace fs = std::filesystem;

namespace QuestSaber::Remote {

    namespace {
        ModelDownloader::ModelType ToModelType(ModelKind kind) {
            switch (kind) {
                case ModelKind::Saber: return ModelDownloader::ModelType::Saber;
                case ModelKind::Cyoob: return ModelDownloader::ModelType::Note;
                case ModelKind::Box: return ModelDownloader::ModelType::Wall;
            }
            return ModelDownloader::ModelType::Saber;
        }

        TaskResult Fail(std::string error, bool retryable = false) {
            TaskResult r;
            r.error = CleanMessage(error);
            r.retryable = retryable;
            return r;
        }

        TaskResult Ok(std::string detail = {}) {
            TaskResult r;
            r.ok = true;
            r.detail = std::move(detail);
            return r;
        }

        std::string LowerAscii(std::string s) {
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
            return s;
        }

        /// A SongCore folder for this BeatSaver key that holds an Info.dat.
        std::optional<std::string> FindSongFolder(std::string const& key) {
            std::error_code ec;
            fs::directory_iterator it(Paths::SongsDir(), ec);
            if (ec)
                return std::nullopt;
            auto prefix = LowerAscii(key) + " (";
            for (auto const& entry : it) {
                auto name = LowerAscii(entry.path().filename().string());
                if (name != LowerAscii(key) && !name.starts_with(prefix))
                    continue;
                std::error_code e;
                if (fs::exists(entry.path() / "Info.dat", e) || fs::exists(entry.path() / "info.dat", e))
                    return entry.path().string();
            }
            return std::nullopt;
        }

        int64_t Now() { return static_cast<int64_t>(std::time(nullptr)); }

        std::string ApiError(Http::Response const& r, std::string const& service) {
            if (r.hostRefused || r.curlCode != 0)
                return r.error;
            return service + " is not available right now (HTTP " + std::to_string(r.status) + ").";
        }
    }

    TaskRunner::TaskRunner(TaskEnvironment environment) : env(std::move(environment)), mods(env.gameVersion, env.selfId) {}

    void TaskRunner::CleanTmp(std::string const& gameVersion) {
        std::error_code ec;
        fs::directory_iterator it(Paths::TmpDir(), ec);
        if (ec)
            return;
        for (auto const& entry : it) {
            std::error_code e;
            fs::remove_all(entry.path(), e);
        }
        // half-extracted qmod packages from an interrupted install
        fs::directory_iterator packages(Paths::PackagesDir(gameVersion), ec);
        if (ec)
            return;
        for (auto const& entry : packages) {
            if (entry.path().filename().string().starts_with(".tmp-")) {
                std::error_code e;
                fs::remove_all(entry.path(), e);
            }
        }
    }

    Http::DownloadOptions TaskRunner::Options(uint64_t maxBytes) const {
        Http::DownloadOptions options;
        options.maxBytes = maxBytes;
        options.cancelled = cancelled;
        options.deadline = deadline;
        return options;
    }

    TaskResult TaskRunner::Run(Command const& command, RemoteState& state, std::string const& taskKey, std::function<bool()> cancel, int64_t taskDeadline,
                               bool small) {
        key = SafeFileName(taskKey, 60);
        smallOnly = small;
        cancelled = std::move(cancel);
        deadline = taskDeadline;
        std::error_code ec;
        fs::create_directories(Paths::TmpDir(), ec);
        try {
            switch (command.kind) {
                case CommandKind::InstallModel: return InstallModel(command, state);
                case CommandKind::DeleteModel: return DeleteModel(command, state);
                case CommandKind::DeleteFile: return DeleteFile(command, state);
                case CommandKind::InstallSong: return InstallSong(command.argument);
                case CommandKind::InstallPlaylist: return InstallPlaylist(command);
                case CommandKind::InstallQmod: return InstallQmod(command, state);
                case CommandKind::UninstallQmod: return UninstallQmod(command, state);
            }
        } catch (std::exception const& e) {
            LOG_ERROR("Task failed with an exception: {}", e.what());
            return Fail("Unexpected error while running the task.");
        }
        return Fail("Unsupported command.");
    }

    // ---- Models -----------------------------------------------------------------

    TaskResult TaskRunner::InstallModel(Command const& c, RemoteState& state) {
        auto type = ToModelType(c.model);
        auto ext = std::string(ModelDownloader::GetTypeInfo(type).extension);
        ModelDownloader::Services::ModelFileRequest request;
        request.type = type;
        request.url = std::string(Http::ApiBase) + "download_model.php?saber_id=" + c.argument + "&type=" + std::string(ModelKindName(c.model));
        if (!c.payload.targetName.empty())
            request.fileName = ModelDownloader::SanitizeFileName(SafeFileName(c.payload.targetName), ext);
        std::string label = !c.payload.name.empty() ? c.payload.name : c.payload.title;
        request.fallbackName = SafeFileName(label.empty() ? std::string(ModelKindName(c.model)) + "-" + c.argument : label) + ext;
        request.replaceExisting = false;
        request.tmpKey = key;
        request.cancelled = cancelled;
        request.deadline = deadline;
        if (smallOnly)
            request.maxBytes = SmallDownloadBytes;
        auto result = ModelDownloader::Services::InstallModelFile(request);
        if (!result.ok && smallOnly && result.tooLarge) {
            TaskResult deferred;
            deferred.deferred = true;
            return deferred;
        }
        if (!result.ok) {
            if (result.httpStatus == 404 || result.httpStatus == 410)
                return Fail("Model " + c.argument + " was not found on QuestSaber.");
            return Fail(result.message, result.retryable);
        }
        state.modelIndex[ModelIndexKey(ModelKindName(c.model), c.argument)] = result.path;
        auto r = Ok(result.message);
        r.modelsChanged = true;
        return r;
    }

    TaskResult TaskRunner::DeleteModel(Command const& c, RemoteState& state) {
        std::vector<std::string> keys;
        auto type = LowerAscii(c.payload.type);
        if (type == "saber" || type == "cyoob" || type == "box")
            keys.push_back(ModelIndexKey(type, c.argument));
        else if (type == "note")
            keys.push_back(ModelIndexKey("cyoob", c.argument));
        else if (type == "wall")
            keys.push_back(ModelIndexKey("box", c.argument));
        else
            keys = {ModelIndexKey("saber", c.argument), ModelIndexKey("cyoob", c.argument), ModelIndexKey("box", c.argument)};
        std::string root = Paths::CustomModelsDir();
        root.pop_back();
        bool found = false;
        for (auto const& k : keys) {
            auto it = state.modelIndex.find(k);
            if (it == state.modelIndex.end())
                continue;
            found = true;
            auto path = NormalizeAbsolute(it->second);
            if (!path || !IsInside(*path, root))
                return Fail("The stored path of this model is not in the Custom Models folder.");
            std::error_code ec;
            fs::remove(*path, ec);  // a missing file is fine: the goal is that it is gone
            if (ec)
                return Fail("Could not delete the model file.");
            state.modelIndex.erase(it);
        }
        if (!found)
            return Fail("Model " + c.argument + " was not installed by the remote, so its file is unknown.");
        auto r = Ok();
        r.modelsChanged = true;
        return r;
    }

    TaskResult TaskRunner::DeleteFile(Command const& c, RemoteState& state) {
        std::string error;
        auto path = ResolveDeletePath(c.argument, &error);
        if (!path)
            return Fail(error);
        std::error_code ec;
        auto status = fs::symlink_status(*path, ec);
        if (ec || !fs::exists(status))
            return Ok("Already deleted.");
        TaskResult result = Ok();
        if (fs::is_directory(status)) {
            // whole folders only for songs, models and playlists (e.g. a song folder)
            bool allowed = false;
            for (auto dir : {Paths::SongsDir(), Paths::CustomModelsDir(), Paths::PlaylistsDir()}) {
                dir.pop_back();
                if (IsInside(*path, dir) && *path != dir)
                    allowed = true;
            }
            if (!allowed)
                return Fail("Only song, model and playlist folders can be deleted as a whole.");
            fs::remove_all(*path, ec);
        } else {
            fs::remove(*path, ec);
        }
        if (ec)
            return Fail("Could not delete " + SafeFileName(fs::path(*path).filename().string(), 80) + ".");
        std::string songs = Paths::SongsDir();
        songs.pop_back();
        result.songsChanged = IsInside(*path, songs);
        std::erase_if(state.modelIndex, [&](auto const& entry) { return IsInside(entry.second, *path); });
        return result;
    }

    // ---- Songs ------------------------------------------------------------------

    TaskResult TaskRunner::InstallSong(std::string const& songKey) {
        if (env.songCoreLoaded && !env.songCoreLoaded())
            return Fail("SongCore is not installed, so songs cannot be added. Install SongCore with your mod manager.");
        if (auto existing = FindSongFolder(songKey))
            return Ok("Already installed.");
        auto response = api.Get("https://api.beatsaver.com/maps/id/" + songKey);
        if (response.status == 404)
            return Fail("Song " + songKey + " was not found on BeatSaver.");
        if (!response.Ok())
            return Fail(ApiError(response, "BeatSaver"), response.Retryable());
        auto map = ParseBeatSaverMap(response.body);
        if (!map)
            return Fail("BeatSaver returned no download for song " + songKey + ".");
        map->key = songKey;
        return InstallSongFromMap(*map, key);
    }

    TaskResult TaskRunner::InstallSongFromMap(BeatSaverMap const& map, std::string const& tmpKey) {
        if (auto existing = FindSongFolder(map.key))
            return Ok("Already installed.");
        std::string zipPath = Paths::TmpDir() + tmpKey + ".zip";
        std::string staging = Paths::TmpDir() + tmpKey + ".dir";
        std::error_code ec;
        struct Cleanup {
            std::string a, b;
            ~Cleanup() {
                std::error_code e;
                fs::remove(a, e);
                fs::remove_all(b, e);
            }
        } cleanup{zipPath, staging};
        fs::remove_all(staging, ec);

        auto download = Http::Download(map.downloadUrl, zipPath, Options(MaxSongBytes));
        if (!download.ok)
            return Fail(download.status == 404 ? "The song file is no longer available on BeatSaver." : download.error, download.retryable);
        auto entries = Zip::List(zipPath);
        if (!entries)
            return Fail("The song download is not a valid zip archive.");
        // Info.dat at the root, or inside one top folder
        bool infoAtRoot = std::any_of(entries->begin(), entries->end(), [](Zip::Entry const& e) { return LowerAscii(e.name) == "info.dat"; });
        std::string strip = infoAtRoot ? "" : Zip::CommonTopFolder(*entries);
        fs::create_directories(staging, ec);
        auto extract = Zip::ExtractAll(zipPath, staging, {MaxSongBytes, 500}, strip);
        if (!extract.ok)
            return Fail(extract.error);
        if (!fs::exists(fs::path(staging) / "Info.dat", ec) && !fs::exists(fs::path(staging) / "info.dat", ec))
            return Fail("The song download has no Info.dat.");

        fs::create_directories(Paths::SongsDir(), ec);
        fs::path target = fs::path(Paths::SongsDir()) / SongFolderName(map);
        if (fs::exists(target, ec))
            return Ok("Already installed.");
        fs::rename(staging, target, ec);
        if (ec)
            return Fail("Could not write the song. Is the storage full?");
        LOG_INFO("Installed song {}", map.key);
        auto r = Ok();
        r.songsChanged = true;
        return r;
    }

    // ---- Playlists ----------------------------------------------------------------

    TaskResult TaskRunner::InstallPlaylist(Command const& c) {
        if (env.playlistsSupported && !env.playlistsSupported())
            return Fail("PlaylistManager is not installed, so playlists cannot be added. Install it with your mod manager.");
        std::string url = c.argument.starts_with("https://") ? c.argument : "https://api.beatsaver.com/playlists/id/" + c.argument + "/download";
        if (!IsUrlAllowed(url))
            return Fail("host not allowed (" + HttpsHost(url).value_or("?") + ")");
        std::string part = Paths::TmpDir() + key + ".bplist";
        struct Cleanup {
            std::string a;
            ~Cleanup() {
                std::error_code e;
                fs::remove(a, e);
            }
        } cleanup{part};
        auto download = Http::Download(url, part, Options(MaxPlaylistBytes));
        if (!download.ok)
            return Fail(download.status == 404 ? "The playlist was not found." : download.error, download.retryable);
        auto content = ReadWholeFile(part, MaxPlaylistBytes);
        auto playlist = content ? ParsePlaylist(*content) : std::nullopt;
        if (!playlist)
            return Fail("The download is not a valid playlist.");

        std::string name = SafeFileName(c.payload.targetName);
        if (name.empty())
            name = SafeFileName(download.fileName);
        if (name.empty())
            name = SafeFileName(!c.payload.title.empty() ? c.payload.title : !playlist->title.empty() ? playlist->title : "playlist-" + c.argument.substr(c.argument.rfind('/') + 1));
        auto lower = LowerAscii(name);
        if (!lower.ends_with(".bplist") && !lower.ends_with(".json"))
            name = SafeFileName(name, 112) + ".bplist";
        if (name.empty() || name.front() == '.')
            name = "playlist.bplist";

        std::error_code ec;
        fs::create_directories(Paths::PlaylistsDir(), ec);
        std::string target;
        for (int n = 1; n <= 50 && target.empty(); n++) {
            auto candidate = Paths::PlaylistsDir() + (n == 1 ? name : NumberedName(name, n));
            if (!fs::exists(candidate, ec)) {
                target = candidate;
                break;
            }
            auto existing = ReadWholeFile(candidate, MaxPlaylistBytes);
            if (existing && *existing == *content) {
                target = candidate;  // identical: nothing to write
                break;
            }
        }
        if (target.empty())
            return Fail("Too many playlists with the same name.");
        if (!fs::exists(target, ec)) {
            fs::rename(part, target, ec);
            if (ec)
                return Fail("Could not write the playlist. Is the storage full?");
        }
        auto r = Ok();
        r.songsChanged = true;  // SongCore's refresh also reloads playlists

        if (c.payload.downloadMissing && !playlist->songs.empty()) {
            if (env.songCoreLoaded && !env.songCoreLoaded())
                return Fail("Playlist saved, but SongCore is not installed so its songs cannot be downloaded.");
            int failed = 0;
            int index = 0;
            for (auto const& song : playlist->songs) {
                if (cancelled && cancelled())
                    return Fail("Playlist saved, but downloading its songs was interrupted.", true);
                if (!song.key.empty() && FindSongFolder(song.key))
                    continue;
                auto response = api.Get(song.key.empty() ? "https://api.beatsaver.com/maps/hash/" + song.hash
                                                         : "https://api.beatsaver.com/maps/id/" + song.key);
                auto map = response.Ok() ? ParseBeatSaverMap(response.body) : std::nullopt;
                if (!map) {
                    failed++;
                    continue;
                }
                if (!InstallSongFromMap(*map, key + "-song" + std::to_string(index++)).ok)
                    failed++;
            }
            if (failed > 0)
                return Fail("Playlist saved, but " + std::to_string(failed) + " of its songs could not be downloaded.", false);
        }
        return r;
    }

    // ---- Mods -------------------------------------------------------------------------

    TaskResult TaskRunner::InstallQmod(Command const& c, RemoteState& state) {
        if (env.allowRemoteMods && !env.allowRemoteMods())
            return Fail("Remote mod installs are turned off in the QuestSaber settings on this headset.");
        if (!IsUrlAllowed(c.argument))
            return Fail("host not allowed (" + HttpsHost(c.argument).value_or("?") + ")");
        std::string path = Paths::TmpDir() + key + ".qmod";
        struct Cleanup {
            std::string a;
            ~Cleanup() {
                std::error_code e;
                fs::remove(a, e);
            }
        } cleanup{path};
        auto download = Http::Download(c.argument, path, Options(MaxModBytes));
        if (!download.ok)
            return Fail(download.status == 404 ? "The mod file was not found (404)." : download.error, download.retryable);

        mods.Load();
        bool retryable = false;
        QMod::Downloader fetch = [&](std::string const& url, std::string const& dest) -> std::string {
            auto d = Http::Download(url, dest, Options(MaxModBytes));
            retryable = retryable || d.retryable;
            return d.ok ? std::string() : d.error;
        };
        auto result = mods.InstallFile(path, fetch, Paths::TmpDir());
        if (!result.ok)
            return Fail(result.error, retryable);
        auto r = Ok(result.changed ? "" : "Already installed.");
        if (result.changed) {
            state.mods[result.modId] = {"QuestSaber", Now()};
            r.modsChanged = true;
        }
        return r;
    }

    TaskResult TaskRunner::UninstallQmod(Command const& c, RemoteState& state) {
        if (env.allowRemoteMods && !env.allowRemoteMods())
            return Fail("Remote mod changes are turned off in the QuestSaber settings on this headset.");
        mods.Load();
        auto result = mods.Uninstall(c.argument);
        if (!result.ok)
            return Fail(result.error);
        state.mods.erase(c.argument);
        auto r = Ok(result.changed ? "" : "Already removed.");
        r.modsChanged = result.changed;
        return r;
    }
}
