#pragma once

// Network / file system services. No Unity types in here: every function
// runs its work on a background thread and reports back on that same
// background thread; the UI layer hops to the main thread itself.

#include "Core/ImageDecode.hpp"
#include "Core/Model.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ModelDownloader::Services {

    // ---- Paths ----------------------------------------------------------------

    /// "/sdcard/ModData/com.beatgames.beatsaber/Mods/CustomModels/"
    std::string CustomModelsRoot();
    /// Override for tests.
    void SetCustomModelsRoot(std::string root);
    /// "<root>/Sabers/" etc.
    std::string ModelFolder(ModelType type);

    /// Directory for the list cache (set once at startup).
    void SetCacheDir(std::string dir);
    std::string CacheDir();

    // ---- Lists ----------------------------------------------------------------

    struct ListResult {
        bool ok = false;
        bool fromCache = false;   // network failed, showing the copy from disk
        bool notModified = false; // HTTP 304
        std::vector<Model> models;
        std::string error;        // user facing message when !ok, or a note when fromCache
    };

    /// Fetches a list with If-None-Match / ETag caching. Blocking.
    ListResult FetchList(ModelType type);

    // ---- Installed files ---------------------------------------------------------

    /// Names of the files currently in the model folder. Blocking (directory scan).
    std::set<std::string> ScanInstalled(ModelType type);

    // ---- Install ----------------------------------------------------------------

    struct InstallResult {
        bool ok = false;
        std::string fileName;
        std::string message;  // user facing
    };

    /// Downloads the main (alt = false) or alternative file into the model
    /// folder through InstallModelFile. Blocking. `progress` receives 0..100.
    InstallResult Install(Model const& model, ModelType type, bool alt, std::function<void(float)> const& progress);

    /// The one install path for model files, shared by the in-game buttons and
    /// the remote: download to Mods/QuestSaber/tmp/<tmpKey>.part, verify (HTTP
    /// 200, non-empty, complete, opens as a zip), then rename into the model
    /// folder. An existing file with identical content counts as installed.
    constexpr uint64_t MaxModelBytes = 50ull * 1024 * 1024;

    struct ModelFileRequest {
        ModelType type = ModelType::Saber;
        std::string url;
        /// Preferred file name; "" = use Content-Disposition, then `fallbackName`.
        std::string fileName;
        std::string fallbackName;
        /// true: replace a different file with the same name (in-game reinstall);
        /// false: keep it and use "name (2).ext" (remote).
        bool replaceExisting = false;
        std::string tmpKey;
        std::function<void(float)> progress;
        std::function<bool()> cancelled;
        int64_t deadline = 0;  // Remote::Http::SteadyNow() seconds, 0 = none
        uint64_t maxBytes = 0;  // 0 = MaxModelBytes
    };
    struct ModelFileResult {
        bool ok = false;
        bool retryable = false;  // network trouble / 5xx: worth another try
        bool tooLarge = false;   // over request.maxBytes
        long httpStatus = 0;
        std::string fileName;
        std::string path;
        std::string message;  // user facing
    };
    ModelFileResult InstallModelFile(ModelFileRequest const& request);

    /// Validates that the target path stays inside the model folder.
    std::optional<std::string> TargetPath(ModelType type, std::string const& fileName);

    // ---- Creators ----------------------------------------------------------------

    /// Cached creator lookup; nullopt while unknown/pending/failed.
    std::optional<CreatorInfo> CachedCreator(std::string const& id);
    /// Resolves ids that are not cached yet, one request at a time on a single
    /// background thread. `onResolved` is called (on that thread) once per batch
    /// that resolved at least one name.
    void ResolveCreators(std::vector<std::string> ids, std::function<void()> onResolved);

    // ---- Images ----------------------------------------------------------------

    struct ImageData {
        // Either decoded pixels (WebP) or encoded PNG/JPG bytes for Unity's LoadImage.
        std::optional<DecodedImage> decoded;
        std::vector<uint8_t> encoded;
    };

    /// Downloads and decodes an image on a small worker pool (4 threads).
    /// `done` gets nullptr when the image could not be loaded/decoded.
    /// Newer requests are served first so the visible page wins.
    void LoadImage(std::string url, std::function<void(std::shared_ptr<ImageData const>)> done);

    /// Tries each url in order until one decodes (e.g. thumbnail, then original).
    void LoadImageWithFallback(std::vector<std::string> urls, std::function<void(std::shared_ptr<ImageData const>)> done);
}
