#include "Core/Model.hpp"

#include "rapidjson/document.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace ModelDownloader {

    namespace {
        constexpr ModelTypeInfo typeInfos[] = {
            {"Sabers", "getsabers.php", ".whacker", "saber", "Sabers", "sabers", "sabers"},
            {"Notes", "getcyoobs.php", ".cyoob", "cyoob", "Notes", "cyoobs", "notes"},
            {"Walls", "getboxes.php", ".box", "box", "Walls", "boxes", "walls"},
        };

        std::string GetString(rapidjson::Value const& obj, char const* key) {
            auto it = obj.FindMember(key);
            if (it == obj.MemberEnd())
                return {};
            auto const& v = it->value;
            if (v.IsString())
                return std::string(v.GetString(), v.GetStringLength());
            // ids have been seen as strings, but accept numbers too
            if (v.IsInt64())
                return std::to_string(v.GetInt64());
            if (v.IsUint64())
                return std::to_string(v.GetUint64());
            return {};
        }

        int64_t GetInt(rapidjson::Value const& obj, char const* key) {
            auto it = obj.FindMember(key);
            if (it == obj.MemberEnd())
                return 0;
            auto const& v = it->value;
            if (v.IsInt64())
                return v.GetInt64();
            if (v.IsUint64())
                return static_cast<int64_t>(std::min<uint64_t>(v.GetUint64(), INT64_MAX));
            if (v.IsDouble())
                return static_cast<int64_t>(v.GetDouble());
            if (v.IsString())
                return std::strtoll(v.GetString(), nullptr, 10);
            return 0;
        }

        bool GetBool(rapidjson::Value const& obj, char const* key) {
            auto it = obj.FindMember(key);
            if (it == obj.MemberEnd())
                return false;
            auto const& v = it->value;
            if (v.IsBool())
                return v.GetBool();
            if (v.IsInt64())
                return v.GetInt64() != 0;
            if (v.IsString()) {
                std::string_view s(v.GetString(), v.GetStringLength());
                return s == "1" || s == "true";
            }
            return false;
        }

        std::string Trim(std::string_view s) {
            size_t b = 0, e = s.size();
            while (b < e && std::isspace(static_cast<unsigned char>(s[b])))
                b++;
            while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1])))
                e--;
            return std::string(s.substr(b, e - b));
        }

        std::vector<std::string> SplitTags(std::string_view tags) {
            std::vector<std::string> result;
            size_t start = 0;
            while (start <= tags.size()) {
                size_t end = tags.find(',', start);
                if (end == std::string_view::npos)
                    end = tags.size();
                auto tag = Trim(tags.substr(start, end - start));
                if (!tag.empty())
                    result.push_back(std::move(tag));
                start = end + 1;
            }
            return result;
        }

        bool EndsWithIgnoreCase(std::string_view s, std::string_view suffix) {
            if (s.size() < suffix.size())
                return false;
            return ToLower(s.substr(s.size() - suffix.size())) == ToLower(suffix);
        }

        std::string_view BaseName(std::string_view path) {
            auto pos = path.find_last_of("/\\");
            return pos == std::string_view::npos ? path : path.substr(pos + 1);
        }
    }

    ModelTypeInfo const& GetTypeInfo(ModelType type) {
        auto idx = static_cast<int>(type);
        if (idx < 0 || idx > 2)
            idx = 0;
        return typeInfos[idx];
    }

    std::optional<std::vector<Model>> ParseModelList(std::string_view json, std::string* error) {
        rapidjson::Document doc;
        doc.Parse(json.data(), json.size());
        if (doc.HasParseError() || !doc.IsArray()) {
            if (error)
                *error = doc.HasParseError() ? "Invalid response from QuestSaber" : "Unexpected response from QuestSaber";
            return std::nullopt;
        }
        std::vector<Model> models;
        models.reserve(doc.Size());
        for (auto const& entry : doc.GetArray()) {
            if (!entry.IsObject())
                continue;
            Model m;
            m.id = GetString(entry, "saber_id");
            m.name = PlainLine(DecodeHtmlEntities(GetString(entry, "saber_name")));
            m.creatorId = GetString(entry, "saber_creator");
            m.creatorName = PlainLine(DecodeHtmlEntities(GetString(entry, "creator_name")));
            m.creatorAvatar = GetString(entry, "creator_avatar");
            m.image = GetString(entry, "saber_image");
            m.thumb = GetString(entry, "thumb");
            m.animated = GetBool(entry, "anim");
            m.fileName = GetString(entry, "saber_filename");
            m.downloadPath = GetString(entry, "download_url");
            m.altDownloadPath = GetString(entry, "alt_download");
            m.hasAlt = GetBool(entry, "has_alt") && !m.altDownloadPath.empty();
            if (!m.hasAlt)
                m.altDownloadPath.clear();
            m.tags = SplitTags(DecodeHtmlEntities(GetString(entry, "tags")));
            for (auto& tag : m.tags)
                tag = PlainLine(tag);
            m.downloads = GetInt(entry, "downloads");
            m.likes = GetInt(entry, "likes");
            m.dislikes = GetInt(entry, "dislikes");
            m.date = GetString(entry, "date");
            // the id must be a plain number, it ends up in URLs and file names
            if (m.id.empty() || !std::all_of(m.id.begin(), m.id.end(), [](char c) { return c >= '0' && c <= '9'; }))
                continue;
            if (m.name.empty())
                m.name = m.fileName.empty() ? "Model " + m.id : m.fileName;
            models.push_back(std::move(m));
        }
        return models;
    }

    std::optional<CreatorInfo> ParseCreator(std::string_view json) {
        rapidjson::Document doc;
        doc.Parse(json.data(), json.size());
        if (doc.HasParseError() || !doc.IsObject())
            return std::nullopt;
        CreatorInfo info;
        info.name = PlainLine(DecodeHtmlEntities(GetString(doc, "global_name")));
        if (info.name.empty())
            info.name = PlainLine(DecodeHtmlEntities(GetString(doc, "username")));
        auto avatar = doc.FindMember("avatar");
        if (avatar != doc.MemberEnd() && avatar->value.IsObject())
            info.avatar = GetString(avatar->value, "link");
        if (info.name.empty() && info.avatar.empty())
            return std::nullopt;
        return info;
    }

    std::string CreatorDisplayName(Model const& model, std::optional<CreatorInfo> const& resolved) {
        if (!model.creatorName.empty())
            return model.creatorName;
        if (resolved && !resolved->name.empty())
            return resolved->name;
        return "Unknown creator";
    }

    std::string EncodeSegment(std::string_view segment) {
        static constexpr char hex[] = "0123456789ABCDEF";
        std::string out;
        out.reserve(segment.size() * 3);
        for (unsigned char c : segment) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
                out += static_cast<char>(c);
            } else {
                out += '%';
                out += hex[c >> 4];
                out += hex[c & 15];
            }
        }
        return out;
    }

    std::string EncodePath(std::string_view path) {
        while (!path.empty() && path.front() == '/')
            path.remove_prefix(1);
        std::string out;
        size_t start = 0;
        while (true) {
            size_t end = path.find('/', start);
            auto segment = path.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
            out += EncodeSegment(segment);
            if (end == std::string_view::npos)
                break;
            out += '/';
            start = end + 1;
        }
        return out;
    }

    std::string ListUrl(ModelType type) {
        return std::string(BaseUrl) + std::string(GetTypeInfo(type).listEndpoint);
    }

    std::string ThumbnailUrl(Model const& model, int width) {
        if (model.image.empty())
            return {};
        if (width != 200 && width != 400 && width != 800)
            width = 400;
        auto image = std::string_view(model.image);
        while (!image.empty() && image.front() == '/')
            image.remove_prefix(1);
        return std::string(BaseUrl) + "thumbs/w" + std::to_string(width) + "/" + EncodePath(image) + ".webp";
    }

    std::string OriginalImageUrl(Model const& model) {
        if (model.image.empty())
            return {};
        return std::string(BaseUrl) + EncodePath(model.image);
    }

    std::string DownloadUrl(Model const& model, ModelType type) {
        return std::string(BaseUrl) + "assets/php/api/download_model.php?saber_id=" + EncodeSegment(model.id) + "&type=" +
               std::string(GetTypeInfo(type).counterType);
    }

    std::string AltDownloadUrl(Model const& model) {
        if (!model.hasAlt || model.altDownloadPath.empty())
            return {};
        return std::string(BaseUrl) + EncodePath(model.altDownloadPath);
    }

    std::string SiteUrl(Model const& model, ModelType type) {
        return std::string(BaseUrl) + std::string(GetTypeInfo(type).sitePath) + "/" + EncodeSegment(model.id) + "/";
    }

    std::string CreatorUrl(std::string_view creatorId) {
        return std::string(UserApiUrl) + EncodeSegment(creatorId);
    }

    std::string SanitizeFileName(std::string_view untrusted, std::string_view requiredExtension) {
        auto base = BaseName(untrusted);
        std::string name;
        name.reserve(base.size());
        for (unsigned char c : base) {
            // control characters and characters that are invalid on FAT/exFAT style storage
            if (c < 0x20 || c == 0x7F || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
                continue;
            name += static_cast<char>(c);
        }
        // remove every ".." so the name can never point at a parent directory
        for (size_t pos; (pos = name.find("..")) != std::string::npos;)
            name.erase(pos, 2);
        name = Trim(name);
        // no hidden files / leading dots
        while (!name.empty() && name.front() == '.')
            name.erase(0, 1);
        if (!requiredExtension.empty() && !EndsWithIgnoreCase(name, requiredExtension)) {
            // strip a trailing dot before appending, e.g. "name." -> "name.whacker"
            while (!name.empty() && name.back() == '.')
                name.pop_back();
            if (!name.empty())
                name += requiredExtension;
        }
        if (name.size() <= requiredExtension.size())
            return {};
        // keep well under the usual 255 byte limit, preserving the extension
        constexpr size_t maxLen = 200;
        if (name.size() > maxLen)
            name = name.substr(0, maxLen - requiredExtension.size()) + std::string(requiredExtension);
        return name;
    }

    std::string MainFileName(Model const& model, ModelType type) {
        auto ext = GetTypeInfo(type).extension;
        auto name = SanitizeFileName(model.fileName, ext);
        if (name.empty())
            name = SanitizeFileName(BaseName(model.downloadPath), ext);
        if (name.empty())
            name = model.id + std::string(ext);
        return name;
    }

    std::string AltFileName(Model const& model, ModelType type) {
        if (!model.hasAlt)
            return {};
        auto ext = GetTypeInfo(type).extension;
        auto name = SanitizeFileName(BaseName(model.altDownloadPath), ext);
        if (name.empty())
            name = model.id + "_alt" + std::string(ext);
        // never let the alternative overwrite the main file
        if (name == MainFileName(model, type)) {
            auto stem = name.substr(0, name.size() - ext.size());
            name = stem + " (alt)" + std::string(ext);
        }
        return name;
    }

    SortOrder SortOrderFromName(std::string_view name) {
        for (int i = 0; i < 3; i++) {
            if (SortOrderNames[i] == name)
                return static_cast<SortOrder>(i);
        }
        return SortOrder::Newest;
    }

    std::string ToLower(std::string_view s) {
        std::string out(s);
        std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    }

    bool MatchesQuery(Model const& model, std::string_view creatorName, std::string_view query) {
        auto haystack = ToLower(model.name);
        for (auto const& tag : model.tags) {
            haystack += '\n';
            haystack += ToLower(tag);
        }
        haystack += '\n';
        haystack += ToLower(creatorName);
        auto q = ToLower(query);
        size_t start = 0;
        while (start < q.size()) {
            while (start < q.size() && std::isspace(static_cast<unsigned char>(q[start])))
                start++;
            size_t end = start;
            while (end < q.size() && !std::isspace(static_cast<unsigned char>(q[end])))
                end++;
            if (end > start && haystack.find(q.substr(start, end - start)) == std::string::npos)
                return false;
            start = end;
        }
        return true;
    }

    std::vector<size_t> SortIndices(std::vector<Model> const& models, std::vector<size_t> indices, SortOrder order) {
        auto idNumber = [&](size_t i) { return std::strtoll(models[i].id.c_str(), nullptr, 10); };
        std::stable_sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
            auto const& ma = models[a];
            auto const& mb = models[b];
            switch (order) {
                case SortOrder::MostDownloaded:
                    if (ma.downloads != mb.downloads)
                        return ma.downloads > mb.downloads;
                    break;
                case SortOrder::MostLiked:
                    if (ma.likes != mb.likes)
                        return ma.likes > mb.likes;
                    if (ma.downloads != mb.downloads)
                        return ma.downloads > mb.downloads;
                    break;
                case SortOrder::Newest:
                    break;
            }
            if (ma.date != mb.date)
                return ma.date > mb.date;
            return idNumber(a) > idNumber(b);
        });
        return indices;
    }

    std::string JoinTags(std::vector<std::string> const& tags) {
        std::string out;
        for (auto const& tag : tags) {
            if (!out.empty())
                out += ", ";
            out += tag;
        }
        return out;
    }

    std::string FormatCount(int64_t value) {
        char buf[32];
        if (value >= 1000000)
            std::snprintf(buf, sizeof(buf), "%.1fM", value / 1000000.0);
        else if (value >= 10000)
            std::snprintf(buf, sizeof(buf), "%lldk", static_cast<long long>(value / 1000));
        else if (value >= 1000)
            std::snprintf(buf, sizeof(buf), "%.1fk", value / 1000.0);
        else
            std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(value));
        return buf;
    }

    std::string NoParse(std::string_view text) {
        std::string clean(text);
        // a closing tag inside the text would end the literal block early
        for (size_t pos; (pos = ToLower(clean).find("</noparse>")) != std::string::npos;)
            clean.erase(pos, 10);
        return "<noparse>" + clean + "</noparse>";
    }

    namespace {
        void AppendUtf8(std::string& out, uint32_t cp) {
            if (cp < 0x80) {
                out += static_cast<char>(cp);
            } else if (cp < 0x800) {
                out += static_cast<char>(0xC0 | (cp >> 6));
                out += static_cast<char>(0x80 | (cp & 0x3F));
            } else if (cp < 0x10000) {
                out += static_cast<char>(0xE0 | (cp >> 12));
                out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (cp & 0x3F));
            } else {
                out += static_cast<char>(0xF0 | (cp >> 18));
                out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
                out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (cp & 0x3F));
            }
        }

        /// Decodes the entity starting at text[pos] ('&'); returns its length or 0.
        size_t DecodeEntity(std::string_view text, size_t pos, std::string& out) {
            auto end = text.find(';', pos);
            if (end == std::string_view::npos || end - pos > 10)
                return 0;
            auto body = text.substr(pos + 1, end - pos - 1);
            if (body.size() >= 2 && body[0] == '#') {
                bool hex = body[1] == 'x' || body[1] == 'X';
                auto digits = body.substr(hex ? 2 : 1);
                if (digits.empty())
                    return 0;
                uint32_t cp = 0;
                for (char c : digits) {
                    int v;
                    if (c >= '0' && c <= '9')
                        v = c - '0';
                    else if (hex && c >= 'a' && c <= 'f')
                        v = c - 'a' + 10;
                    else if (hex && c >= 'A' && c <= 'F')
                        v = c - 'A' + 10;
                    else
                        return 0;
                    cp = cp * (hex ? 16 : 10) + v;
                    if (cp > 0x10FFFF)
                        return 0;
                }
                if (cp == 0 || (cp >= 0xD800 && cp <= 0xDFFF))
                    return 0;
                AppendUtf8(out, cp);
                return end - pos + 1;
            }
            static constexpr std::pair<std::string_view, std::string_view> named[] = {
                {"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", " "},
            };
            for (auto const& [name, value] : named) {
                if (body == name) {
                    out += value;
                    return end - pos + 1;
                }
            }
            return 0;
        }

        std::string DecodeOnce(std::string_view text) {
            std::string out;
            out.reserve(text.size());
            for (size_t i = 0; i < text.size();) {
                if (text[i] == '&') {
                    if (auto len = DecodeEntity(text, i, out)) {
                        i += len;
                        continue;
                    }
                }
                out += text[i++];
            }
            return out;
        }

        std::string NormalizeModId(std::string_view id) {
            std::string out;
            for (char c : id) {
                if (c == '-' || c == '_' || c == ' ' || c == '.')
                    continue;
                out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            return out;
        }
    }

    std::string DecodeHtmlEntities(std::string_view text) {
        if (text.find('&') == std::string_view::npos)
            return std::string(text);
        auto once = DecodeOnce(text);
        // PHP sites often encode twice ("&amp;#039;"); one more pass handles that
        if (once.find('&') != std::string::npos && text.find("&amp;") != std::string_view::npos)
            return DecodeOnce(once);
        return once;
    }

    std::string PlainLine(std::string_view text) {
        std::string out;
        out.reserve(text.size());
        bool space = false;
        for (char c : text) {
            auto u = static_cast<unsigned char>(c);
            if (u < 0x20 || u == 0x7F || c == ' ') {
                space = true;
                continue;
            }
            if (space && !out.empty())
                out += ' ';
            space = false;
            out += c;
        }
        return out;
    }

    bool ModMatches(std::string_view id, std::string_view path, std::initializer_list<std::string_view> wanted) {
        auto normalizedId = NormalizeModId(id);
        std::string libName;
        auto base = BaseName(path);
        if (base.size() > 6 && base.substr(0, 3) == "lib" && base.substr(base.size() - 3) == ".so")
            libName = NormalizeModId(base.substr(3, base.size() - 6));
        for (auto want : wanted) {
            auto w = NormalizeModId(want);
            if (w.empty())
                continue;
            if (w == normalizedId || w == libName)
                return true;
        }
        return false;
    }
}
