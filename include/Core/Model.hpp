#pragma once

// Unity-independent core: data types, JSON parsing, URL building, filename
// sanitising and list filtering. Everything in Core/ compiles on a desktop
// compiler too, so it is covered by tests/core_test.cpp.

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
        std::string_view displayName;  // "Sabers"
        std::string_view listEndpoint;  // "getsabers.php"
        std::string_view extension;     // ".whacker"
        std::string_view counterType;   // "saber" (download_model.php ?type=)
        std::string_view folder;        // "Sabers" (CustomModels sub folder)
        std::string_view sitePath;      // "sabers" (questsaber.com/<sitePath>/<id>/)
        std::string_view cacheKey;      // "sabers"
    };

    ModelTypeInfo const& GetTypeInfo(ModelType type);

    struct Model {
        std::string id;
        std::string name;
        std::string creatorId;
        std::string creatorName;    // may be empty; resolved via the creator API
        std::string creatorAvatar;  // may be empty
        std::string image;          // relative, e.g. "sabers/100476/original.webp"
        std::string thumb;          // relative, w400 variant
        bool animated = false;
        std::string fileName;
        std::string downloadPath;   // relative
        bool hasAlt = false;
        std::string altDownloadPath;  // relative, empty when !hasAlt
        std::vector<std::string> tags;
        int64_t downloads = 0;
        int64_t likes = 0;
        int64_t dislikes = 0;
        std::string date;  // "YYYY-MM-DD HH:MM:SS" (UTC), sorts lexicographically
    };

    /// Parses a QuestSaber list response (JSON array). Entries without a usable
    /// id or file name are skipped. Returns nullopt (and sets error) when the
    /// document is not a JSON array.
    std::optional<std::vector<Model>> ParseModelList(std::string_view json, std::string* error = nullptr);

    struct CreatorInfo {
        std::string name;    // global_name, else username; empty when unknown
        std::string avatar;  // avatar.link, may be empty
    };

    /// Parses a https://api.questsaber.com/v1/user/<id> response.
    std::optional<CreatorInfo> ParseCreator(std::string_view json);

    /// "global_name" -> "username" -> "Unknown creator"
    std::string CreatorDisplayName(Model const& model, std::optional<CreatorInfo> const& resolved);

    // ---- URLs ---------------------------------------------------------------

    inline constexpr std::string_view BaseUrl = "https://questsaber.com/";
    inline constexpr std::string_view UserApiUrl = "https://api.questsaber.com/v1/user/";

    /// Percent-encodes one URL path segment (RFC 3986 unreserved chars kept).
    std::string EncodeSegment(std::string_view segment);
    /// Percent-encodes every segment of a relative path, keeping the '/' separators.
    /// A leading '/' is dropped so the result can be appended to BaseUrl.
    std::string EncodePath(std::string_view relativePath);

    std::string ListUrl(ModelType type);
    std::string ThumbnailUrl(Model const& model, int width);  // width: 200, 400 or 800
    std::string OriginalImageUrl(Model const& model);
    std::string DownloadUrl(Model const& model, ModelType type);  // counted, 302 -> file
    std::string AltDownloadUrl(Model const& model);               // empty if no alt
    std::string SiteUrl(Model const& model, ModelType type);
    std::string CreatorUrl(std::string_view creatorId);

    // ---- Files --------------------------------------------------------------

    /// Turns an untrusted file name (or path) into a safe base name:
    /// only the last path component is kept, '/', '\\' and ".." are removed,
    /// control characters are dropped and the expected extension is enforced.
    /// Returns an empty string if nothing usable is left.
    std::string SanitizeFileName(std::string_view untrusted, std::string_view requiredExtension);

    /// File name for the main download, falling back to "<id><ext>".
    std::string MainFileName(Model const& model, ModelType type);
    /// File name for the alternative download (basename of alt_download); empty if none.
    std::string AltFileName(Model const& model, ModelType type);

    // ---- Filtering / sorting ------------------------------------------------

    enum class SortOrder : int { Newest = 0, MostDownloaded = 1, MostLiked = 2 };

    inline constexpr std::string_view SortOrderNames[] = {"Newest", "Most downloaded", "Most liked"};

    SortOrder SortOrderFromName(std::string_view name);

    /// Case-insensitive match of every whitespace separated word of `query`
    /// against name, tags and creator name.
    bool MatchesQuery(Model const& model, std::string_view creatorName, std::string_view query);

    /// Returns indices into `models`, filtered by `query` and sorted by `order`.
    /// creatorNameOf(i) supplies the (possibly resolved) creator name for models[i].
    template <class CreatorNameFn>
    std::vector<size_t> FilterAndSort(std::vector<Model> const& models, std::string_view query, SortOrder order, CreatorNameFn&& creatorNameOf);

    std::vector<size_t> SortIndices(std::vector<Model> const& models, std::vector<size_t> indices, SortOrder order);

    std::string ToLower(std::string_view s);
    std::string JoinTags(std::vector<std::string> const& tags);
    std::string FormatCount(int64_t value);  // 4237 -> "4.2k"
    /// Decodes HTML entities (&amp; &#039; &#x41; ...) as QuestSaber returns them in
    /// names. Double-encoded text ("&amp;#039;") is decoded too. Unknown entities stay.
    std::string DecodeHtmlEntities(std::string_view text);
    /// One display line: control characters and line breaks become spaces,
    /// runs of spaces collapse, the ends are trimmed.
    std::string PlainLine(std::string_view text);
    /// True when a loaded mod (scotland2 id and/or library path) is one of `wanted`.
    /// Ids are compared case-insensitively with '-', '_', ' ' and '.' ignored;
    /// the library name "lib<id>.so" counts as well.
    bool ModMatches(std::string_view id, std::string_view path, std::initializer_list<std::string_view> wanted);
    /// Wraps untrusted text so TextMeshPro shows it literally.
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
