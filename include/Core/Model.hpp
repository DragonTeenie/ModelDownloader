#pragma once

// No Unity in Core/, so all of it is covered by tests/core_test.cpp.

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ModelDownloader {

    enum class ModelType : int { Saber = 0, Note = 1, Wall = 2 };

    inline constexpr ModelType AllModelTypes[] = {ModelType::Saber, ModelType::Note, ModelType::Wall};

    struct ModelTypeInfo {
        std::string_view displayName;
        std::string_view listEndpoint;
        std::string_view extension;
        std::string_view counterType;   // "saber" (download_model.php ?type=)
        std::string_view folder;        // "Sabers" (CustomModels sub folder)
        std::string_view sitePath;      // "sabers" (questsaber.com/<sitePath>/<id>/)
        std::string_view cacheKey;
    };

    ModelTypeInfo const& GetTypeInfo(ModelType type);

    struct Model {
        std::string id;
        std::string name;
        std::string creatorId;
        std::string creatorName;
        std::string creatorAvatar;
        std::string image;          // relative, e.g. "sabers/100476/original.webp"
        std::string thumb;
        bool animated = false;
        std::string fileName;
        std::string downloadPath;
        bool hasAlt = false;
        std::string altDownloadPath;
        std::vector<std::string> tags;
        int64_t downloads = 0;
        int64_t likes = 0;
        int64_t dislikes = 0;
        std::string date;  // "YYYY-MM-DD HH:MM:SS" (UTC), sorts lexicographically
    };

    std::optional<std::vector<Model>> ParseModelList(std::string_view json, std::string* error = nullptr);

    struct CreatorInfo {
        std::string name;    // global_name, else username; empty when unknown
        std::string avatar;
    };

    std::optional<CreatorInfo> ParseCreator(std::string_view json);

    std::string CreatorDisplayName(Model const& model, std::optional<CreatorInfo> const& resolved);

    inline constexpr std::string_view BaseUrl = "https://questsaber.com/";
    inline constexpr std::string_view UserApiUrl = "https://api.questsaber.com/v1/user/";

    std::string EncodeSegment(std::string_view segment);
    // Keeps the '/' separators and drops a leading '/'.
    std::string EncodePath(std::string_view relativePath);

    std::string ListUrl(ModelType type);
    std::string ThumbnailUrl(Model const& model, int width);  // width: 200, 400 or 800
    std::string OriginalImageUrl(Model const& model);
    std::string DownloadUrl(Model const& model, ModelType type);  // counted, 302 -> file
    std::string AltDownloadUrl(Model const& model);
    std::string SiteUrl(Model const& model, ModelType type);
    std::string CreatorUrl(std::string_view creatorId);

    std::string SanitizeFileName(std::string_view untrusted, std::string_view requiredExtension);

    std::string MainFileName(Model const& model, ModelType type);
    std::string AltFileName(Model const& model, ModelType type);

    enum class SortOrder : int { Newest = 0, MostDownloaded = 1, MostLiked = 2 };

    inline constexpr std::string_view SortOrderNames[] = {"Newest", "Most downloaded", "Most liked"};

    SortOrder SortOrderFromName(std::string_view name);

    bool MatchesQuery(Model const& model, std::string_view creatorName, std::string_view query);

    template <class CreatorNameFn>
    std::vector<size_t> FilterAndSort(std::vector<Model> const& models, std::string_view query, SortOrder order, CreatorNameFn&& creatorNameOf);

    std::vector<size_t> SortIndices(std::vector<Model> const& models, std::vector<size_t> indices, SortOrder order);

    std::string ToLower(std::string_view s);
    std::string JoinTags(std::vector<std::string> const& tags);
    std::string FormatCount(int64_t value);  // 4237 -> "4.2k"
    // QuestSaber double-encodes some names ("&amp;#039;").
    std::string DecodeHtmlEntities(std::string_view text);
    std::string PlainLine(std::string_view text);
    // Ids compare case-insensitively, ignoring '-', '_', ' ' and '.'.
    bool ModMatches(std::string_view id, std::string_view path, std::initializer_list<std::string_view> wanted);
    std::string NoParse(std::string_view text);
}

template <class CreatorNameFn>
std::vector<size_t> ModelDownloader::FilterAndSort(std::vector<Model> const& models, std::string_view query, SortOrder order, CreatorNameFn&& creatorNameOf) {
    std::vector<size_t> indices;
    indices.reserve(models.size());
    for (size_t i = 0; i < models.size(); i++) {
        if (MatchesQuery(models[i], creatorNameOf(i), query))
            indices.push_back(i);
    }
    return SortIndices(models, std::move(indices), order);
}
