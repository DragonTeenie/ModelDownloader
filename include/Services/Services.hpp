#pragma once

// Blocking network and file work. Callbacks run on the calling thread.

#include "Core/ImageDecode.hpp"
#include "Core/Model.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ModelDownloader::Services {

    std::string CustomModelsRoot();
    void SetCustomModelsRoot(std::string root);
    std::string ModelFolder(ModelType type);

    void SetCacheDir(std::string dir);
    std::string CacheDir();

    struct ListResult {
        bool ok = false;
        bool fromCache = false;   // network failed, showing the copy from disk
        bool notModified = false;
        std::vector<Model> models;
        std::string error;        // user facing message when !ok, or a note when fromCache
    };

    ListResult FetchList(ModelType type);

    std::set<std::string> ScanInstalled(ModelType type);

    struct InstallResult {
        bool ok = false;
        std::string fileName;
        std::string message;
    };

    InstallResult Install(Model const& model, ModelType type, bool alt, std::function<void(float)> const& progress);

    constexpr uint64_t MaxModelBytes = 50ull * 1024 * 1024;

    struct ModelFileRequest {
        ModelType type = ModelType::Saber;
        std::string url;
        // empty: use Content-Disposition, then fallbackName
        std::string fileName;
        std::string fallbackName;
        // true replaces a different file with the same name, false saves as "name (2).ext"
        bool replaceExisting = false;
        std::string tmpKey;
        std::function<void(float)> progress;
        std::function<bool()> cancelled;
        int64_t deadline = 0;  // Http::SteadyNow() seconds, 0 = none
        uint64_t maxBytes = 0;
    };
    struct ModelFileResult {
        bool ok = false;
        bool retryable = false;
        bool tooLarge = false;
        long httpStatus = 0;
        std::string fileName;
        std::string path;
        std::string message;
    };
    // Shared by the in-game buttons and the remote: download to a .part file, check it, rename it into place.
    ModelFileResult InstallModelFile(ModelFileRequest const& request);

    std::optional<std::string> TargetPath(ModelType type, std::string const& fileName);

    std::optional<CreatorInfo> CachedCreator(std::string const& id);
    void ResolveCreators(std::vector<std::string> ids, std::function<void()> onResolved);

    struct ImageData {
        // Either decoded pixels (WebP) or encoded PNG/JPG bytes for Unity's LoadImage.
        std::optional<DecodedImage> decoded;
        std::vector<uint8_t> encoded;
    };

    // Newest requests first, so the visible page loads before the rest.
    void LoadImage(std::string url, std::function<void(std::shared_ptr<ImageData const>)> done);

    void LoadImageWithFallback(std::vector<std::string> urls, std::function<void(std::shared_ptr<ImageData const>)> done);
}
