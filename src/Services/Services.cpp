#include "Services/Services.hpp"

#include "CustomLogger.hpp"
#include "Remote/Http.hpp"
#include "Remote/Safety.hpp"
#include "Remote/Zip.hpp"
#include "Utils/WebUtils.hpp"

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <span>
#include <thread>
#include <unordered_map>

namespace fs = std::filesystem;

namespace ModelDownloader::Services {

    namespace {
        std::mutex pathsMutex;
        std::string customModelsRoot = "/sdcard/ModData/com.beatgames.beatsaber/Mods/CustomModels/";
        std::string cacheDir;

        constexpr std::string_view NoInternet = "No internet connection. Check your Wi-Fi and try again.";

        std::optional<std::string> ReadFile(fs::path const& path) {
            std::ifstream in(path, std::ios::binary);
            if (!in)
                return std::nullopt;
            return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        }

        bool WriteFileAtomic(fs::path const& path, std::string_view content) {
            std::error_code ec;
            fs::create_directories(path.parent_path(), ec);
            auto tmp = path;
            tmp += ".tmp";
            {
                std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
                if (!out)
                    return false;
                out.write(content.data(), static_cast<std::streamsize>(content.size()));
                if (!out)
                    return false;
            }
            fs::rename(tmp, path, ec);
            if (ec) {
                fs::remove(tmp, ec);
                return false;
            }
            return true;
        }

        std::string HttpErrorMessage(long httpCode) {
            return "QuestSaber is not available right now (HTTP " + std::to_string(httpCode) + "). Try again later.";
        }
    }

    std::string CustomModelsRoot() {
        std::lock_guard lock(pathsMutex);
        return customModelsRoot;
    }

    void SetCustomModelsRoot(std::string root) {
        std::lock_guard lock(pathsMutex);
        if (!root.empty() && root.back() != '/')
            root += '/';
        customModelsRoot = std::move(root);
    }

    std::string ModelFolder(ModelType type) {
        return CustomModelsRoot() + std::string(GetTypeInfo(type).folder) + "/";
    }

    void SetCacheDir(std::string dir) {
        std::lock_guard lock(pathsMutex);
        cacheDir = std::move(dir);
    }

    std::string CacheDir() {
        std::lock_guard lock(pathsMutex);
        return cacheDir;
    }

    // ---- Lists ----------------------------------------------------------------

    ListResult FetchList(ModelType type) {
        ListResult result;
        auto key = std::string(GetTypeInfo(type).cacheKey);
        fs::path dir = CacheDir();
        fs::path bodyPath = dir / (key + ".json");
        fs::path etagPath = dir / (key + ".etag");

        std::optional<std::string> cachedBody;
        std::optional<std::string> cachedEtag;
        if (!dir.empty()) {
            cachedBody = ReadFile(bodyPath);
            cachedEtag = ReadFile(etagPath);
        }

        auto parseCached = [&](std::string note) {
            if (!cachedBody)
                return false;
            auto models = ParseModelList(*cachedBody);
            if (!models)
                return false;
            result.ok = true;
            result.models = std::move(*models);
            result.error = std::move(note);
            return true;
        };

        std::vector<std::string> headers;
        if (cachedBody && cachedEtag && !cachedEtag->empty() && cachedEtag->find('\n') == std::string::npos)
            headers.push_back("If-None-Match: " + *cachedEtag);

        auto response = WebUtils::Get(ListUrl(type), headers);

        if (response.curlCode == 0 && response.httpCode == 304) {
            if (parseCached({})) {
                result.notModified = true;
                return result;
            }
            // cache vanished or is corrupt: fetch again without the ETag
            response = WebUtils::Get(ListUrl(type));
        }

        if (response.Ok()) {
            std::string parseError;
            auto models = ParseModelList(response.body, &parseError);
            if (models) {
                result.ok = true;
                result.models = std::move(*models);
                if (!dir.empty()) {
                    WriteFileAtomic(bodyPath, response.body);
                    if (!response.etag.empty())
                        WriteFileAtomic(etagPath, response.etag);
                    else {
                        std::error_code ec;
                        fs::remove(etagPath, ec);
                    }
                }
                return result;
            }
            LOG_ERROR("Could not parse {} list: {}", key, parseError);
            if (parseCached("QuestSaber sent an unexpected response, showing the saved list."))
                result.fromCache = true;
            else
                result.error = "QuestSaber sent an unexpected response. Try again later.";
            return result;
        }

        bool offline = response.curlCode != 0 && WebUtils::IsConnectionError(response.curlCode);
        std::string message = offline ? std::string(NoInternet)
                              : response.curlCode != 0 ? "Could not load the list (network error " + std::to_string(response.curlCode) + ")."
                                                        : HttpErrorMessage(response.httpCode);
        if (parseCached(offline ? "Offline: showing the saved list." : message + " Showing the saved list.")) {
            result.fromCache = true;
            return result;
        }
        result.error = std::move(message);
        return result;
    }

    // ---- Installed files ---------------------------------------------------------

    std::set<std::string> ScanInstalled(ModelType type) {
        std::set<std::string> names;
        std::error_code ec;
        fs::directory_iterator it(ModelFolder(type), ec);
        if (ec)
            return names;
        for (auto const& entry : it) {
            std::error_code fileEc;
            if (entry.is_regular_file(fileEc))
                names.insert(entry.path().filename().string());
        }
        return names;
    }

    // ---- Install ----------------------------------------------------------------

    std::optional<std::string> TargetPath(ModelType type, std::string const& fileName) {
        if (fileName.empty() || fileName != SanitizeFileName(fileName, GetTypeInfo(type).extension))
            return std::nullopt;
        fs::path folder = fs::path(ModelFolder(type)).lexically_normal();
        fs::path target = (folder / fileName).lexically_normal();
        // the parent of the target must be exactly the model folder
        auto parent = target.parent_path();
        auto folderNoSlash = folder;
        if (!folderNoSlash.has_filename())
            folderNoSlash = folderNoSlash.parent_path();
        if (parent != folderNoSlash)
            return std::nullopt;
        return target.string();
    }

    namespace {
        std::mutex installMutex;
        std::set<std::string> installsInProgress;

        bool SameContent(fs::path const& a, fs::path const& b) {
            std::error_code ec;
            auto sizeA = fs::file_size(a, ec);
            if (ec)
                return false;
            auto sizeB = fs::file_size(b, ec);
            if (ec || sizeA != sizeB)
                return false;
            std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
            char bufA[16384], bufB[16384];
            while (fa && fb) {
                fa.read(bufA, sizeof(bufA));
                fb.read(bufB, sizeof(bufB));
                if (fa.gcount() != fb.gcount() || std::memcmp(bufA, bufB, static_cast<size_t>(fa.gcount())) != 0)
                    return false;
            }
            return fa.eof() && fb.eof();
        }

        std::string ModelFileError(QuestSaber::Remote::Http::DownloadResult const& d) {
            if (d.hostRefused || d.tooLarge || d.timedOut || d.writeFailed)
                return d.error;
            if (d.curlCode != 0)
                return d.retryable && d.error.rfind("No internet", 0) == 0 ? std::string(NoInternet) : d.error;
            if (d.status == 404 || d.status == 410)
                return "This model is no longer available.";
            if (d.status != 200 && d.status != 0)
                return HttpErrorMessage(d.status);
            return d.error;
        }
    }

    ModelFileResult InstallModelFile(ModelFileRequest const& request) {
        namespace Remote = QuestSaber::Remote;
        ModelFileResult result;
        auto ext = std::string(GetTypeInfo(request.type).extension);
        std::string key = request.tmpKey.empty() ? "install" : Remote::SafeFileName(request.tmpKey, 80);
        {
            std::lock_guard lock(installMutex);
            if (!installsInProgress.insert(key).second) {
                result.message = "This model is already being installed.";
                return result;
            }
        }
        struct Release {
            std::string key;
            ~Release() {
                std::lock_guard lock(installMutex);
                installsInProgress.erase(key);
            }
        } release{key};

        std::error_code ec;
        fs::create_directories(Remote::Paths::TmpDir(), ec);
        fs::create_directories(ModelFolder(request.type), ec);
        if (ec) {
            LOG_ERROR("Could not create the model folder: {}", ec.message());
            result.message = "Could not create the Custom Models folder.";
            return result;
        }
        std::string partPath = Remote::Paths::TmpDir() + key + ".part";
        fs::remove(partPath, ec);
        struct Cleanup {
            std::string path;
            ~Cleanup() {
                std::error_code e;
                fs::remove(path, e);
            }
        } cleanup{partPath};

        Remote::Http::DownloadOptions options;
        options.maxBytes = request.maxBytes > 0 ? request.maxBytes : MaxModelBytes;
        options.progress = request.progress;
        options.cancelled = request.cancelled;
        options.deadline = request.deadline;
        auto download = Remote::Http::Download(request.url, partPath, options);
        result.httpStatus = download.status;
        if (!download.ok) {
            result.retryable = download.retryable;
            result.tooLarge = download.tooLarge;
            result.message = ModelFileError(download);
            return result;
        }
        // .whacker / .cyoob / .box files are zip containers
        auto entries = Remote::Zip::List(partPath);
        if (!entries || entries->empty()) {
            result.message = "The downloaded file is not a valid model.";
            return result;
        }

        std::string name = request.fileName;
        if (name.empty())
            name = SanitizeFileName(Remote::SafeFileName(download.fileName), ext);
        if (name.empty())
            name = SanitizeFileName(request.fallbackName, ext);
        if (name.empty() || !TargetPath(request.type, name)) {
            result.message = "Invalid file name.";
            return result;
        }

        // Pick the target: same content = already installed; otherwise "name (2).ext".
        std::string target;
        for (int n = 1; n <= 50; n++) {
            auto candidateName = n == 1 ? name : SanitizeFileName(Remote::NumberedName(name, n), ext);
            auto candidate = TargetPath(request.type, candidateName);
            if (!candidate)
                break;
            if (!fs::exists(*candidate, ec) || (n == 1 && request.replaceExisting)) {
                target = *candidate;
                name = candidateName;
                break;
            }
            if (SameContent(*candidate, partPath)) {
                result.ok = true;
                result.fileName = candidateName;
                result.path = *candidate;
                result.message = "Already installed.";
                return result;
            }
        }
        if (target.empty()) {
            result.message = "Too many files with the same name.";
            return result;
        }
        fs::rename(partPath, target, ec);
        if (ec) {
            LOG_ERROR("Could not move the model into place: {}", ec.message());
            result.message = "Could not write the file. Is the storage full?";
            return result;
        }
        LOG_INFO("Installed model file {}", name);
        result.ok = true;
        result.fileName = name;
        result.path = target;
        result.message = "Installed. Open the Custom Models tab to select it.";
        return result;
    }

    InstallResult Install(Model const& model, ModelType type, bool alt, std::function<void(float)> const& progress) {
        InstallResult result;
        result.fileName = alt ? AltFileName(model, type) : MainFileName(model, type);
        std::string url = alt ? AltDownloadUrl(model) : DownloadUrl(model, type);
        if (result.fileName.empty() || url.empty()) {
            result.message = "This model has no alternative version.";
            return result;
        }
        ModelFileRequest request;
        request.type = type;
        request.url = url;
        request.fileName = result.fileName;
        request.replaceExisting = true;  // reinstalling from the browser updates the file
        request.tmpKey = std::string("game-") + std::string(GetTypeInfo(type).counterType) + "-" + model.id + (alt ? "-alt" : "");
        request.progress = progress;
        auto file = InstallModelFile(request);
        result.ok = file.ok;
        result.message = file.ok ? "Installed. Open the Custom Models tab to select it." : file.message;
        if (file.ok)
            result.fileName = file.fileName;
        return result;
    }

    // ---- Creators ----------------------------------------------------------------

    namespace {
        enum class CreatorState { Pending, Resolved, Failed };
        struct CreatorEntry {
            CreatorState state = CreatorState::Pending;
            CreatorInfo info;
        };
        std::mutex creatorMutex;
        std::unordered_map<std::string, CreatorEntry> creators;
        std::deque<std::pair<std::vector<std::string>, std::function<void()>>> creatorQueue;
        bool creatorWorkerRunning = false;

        void CreatorWorker() {
            while (true) {
                std::pair<std::vector<std::string>, std::function<void()>> job;
                {
                    std::lock_guard lock(creatorMutex);
                    if (creatorQueue.empty()) {
                        creatorWorkerRunning = false;
                        return;
                    }
                    job = std::move(creatorQueue.front());
                    creatorQueue.pop_front();
                }
                bool any = false;
                for (auto const& id : job.first) {
                    auto response = WebUtils::Get(CreatorUrl(id), {}, 10);
                    std::optional<CreatorInfo> info;
                    if (response.Ok())
                        info = ParseCreator(response.body);
                    std::lock_guard lock(creatorMutex);
                    auto& entry = creators[id];
                    if (info) {
                        entry.state = CreatorState::Resolved;
                        entry.info = std::move(*info);
                        any = true;
                    } else {
                        // fall back to "Unknown creator" for this session
                        entry.state = CreatorState::Failed;
                    }
                }
                if (any && job.second)
                    job.second();
            }
        }
    }

    std::optional<CreatorInfo> CachedCreator(std::string const& id) {
        std::lock_guard lock(creatorMutex);
        auto it = creators.find(id);
        if (it == creators.end() || it->second.state != CreatorState::Resolved)
            return std::nullopt;
        return it->second.info;
    }

    void ResolveCreators(std::vector<std::string> ids, std::function<void()> onResolved) {
        std::vector<std::string> todo;
        bool startWorker = false;
        {
            std::lock_guard lock(creatorMutex);
            for (auto& id : ids) {
                if (id.empty() || creators.contains(id))
                    continue;
                // Discord ids are numeric; anything else is not worth a request
                if (!std::all_of(id.begin(), id.end(), [](char c) { return c >= '0' && c <= '9'; }))
                    continue;
                creators[id];  // Pending
                todo.push_back(std::move(id));
            }
            if (todo.empty())
                return;
            creatorQueue.emplace_back(std::move(todo), std::move(onResolved));
            if (!creatorWorkerRunning) {
                creatorWorkerRunning = true;
                startWorker = true;
            }
        }
        if (startWorker)
            WebUtils::RunAsync(CreatorWorker);
    }

    // ---- Images ----------------------------------------------------------------

    namespace {
        constexpr int ImageWorkers = 4;
        constexpr size_t MaxQueuedImages = 64;
        constexpr size_t MaxCachedImages = 48;  // decoded data, the UI keeps its own sprite cache

        struct ImageJob {
            std::string url;
            std::function<void(std::shared_ptr<ImageData const>)> done;
        };

        // Leaked on purpose: the workers wait on the condition variable forever,
        // and destroying it at exit would hang.
        struct ImagePool {
            std::mutex mutex;
            std::condition_variable cv;
            std::deque<ImageJob> queue;
            bool workersStarted = false;
            std::deque<std::pair<std::string, std::shared_ptr<ImageData const>>> cache;
        };
        ImagePool& Pool() {
            static auto* pool = new ImagePool();
            return *pool;
        }

        std::shared_ptr<ImageData const> FindCachedImage(std::string const& url) {
            for (auto const& [cachedUrl, data] : Pool().cache) {
                if (cachedUrl == url)
                    return data;
            }
            return nullptr;
        }

        std::shared_ptr<ImageData const> FetchImage(std::string const& url) {
            auto response = WebUtils::Get(url, {}, 20);
            if (!response.Ok() || response.body.empty())
                return nullptr;
            std::span<uint8_t const> bytes(reinterpret_cast<uint8_t const*>(response.body.data()), response.body.size());
            auto data = std::make_shared<ImageData>();
            if (IsWebP(bytes)) {
                data->decoded = DecodeWebP(bytes);
                if (!data->decoded)
                    return nullptr;
            } else if (IsPngOrJpeg(bytes)) {
                data->encoded.assign(bytes.begin(), bytes.end());
            } else {
                // GIF and anything else: no decoder, the UI shows a placeholder
                return nullptr;
            }
            return data;
        }

        void ImageWorker() {
            while (true) {
                ImageJob job;
                {
                    auto& pool = Pool();
                    std::unique_lock lock(pool.mutex);
                    pool.cv.wait(lock, [&pool] { return !pool.queue.empty(); });
                    job = std::move(pool.queue.front());
                    pool.queue.pop_front();
                    if (auto cached = FindCachedImage(job.url)) {
                        lock.unlock();
                        job.done(cached);
                        continue;
                    }
                }
                std::shared_ptr<ImageData const> data;
                try {
                    data = FetchImage(job.url);
                } catch (std::exception const& e) {
                    LOG_ERROR("Image {} failed: {}", job.url, e.what());
                }
                if (data) {
                    auto& pool = Pool();
                    std::lock_guard lock(pool.mutex);
                    pool.cache.emplace_back(job.url, data);
                    while (pool.cache.size() > MaxCachedImages)
                        pool.cache.pop_front();
                }
                try {
                    job.done(data);
                } catch (std::exception const& e) {
                    LOG_ERROR("Image callback failed: {}", e.what());
                }
            }
        }
    }

    void LoadImage(std::string url, std::function<void(std::shared_ptr<ImageData const>)> done) {
        if (url.empty()) {
            done(nullptr);
            return;
        }
        std::vector<ImageJob> dropped;
        auto& pool = Pool();
        {
            std::lock_guard lock(pool.mutex);
            if (!pool.workersStarted) {
                pool.workersStarted = true;
                for (int i = 0; i < ImageWorkers; i++)
                    std::thread(ImageWorker).detach();
            }
            // newest first: what's on screen now matters most
            pool.queue.push_front({std::move(url), std::move(done)});
            while (pool.queue.size() > MaxQueuedImages) {
                dropped.push_back(std::move(pool.queue.back()));
                pool.queue.pop_back();
            }
        }
        pool.cv.notify_one();
        for (auto& job : dropped)
            job.done(nullptr);
    }

    void LoadImageWithFallback(std::vector<std::string> urls, std::function<void(std::shared_ptr<ImageData const>)> done) {
        if (urls.empty()) {
            done(nullptr);
            return;
        }
        auto first = urls.front();
        urls.erase(urls.begin());
        LoadImage(first, [urls = std::move(urls), done = std::move(done)](std::shared_ptr<ImageData const> data) mutable {
            if (data || urls.empty())
                done(data);
            else
                LoadImageWithFallback(std::move(urls), std::move(done));
        });
    }
}
