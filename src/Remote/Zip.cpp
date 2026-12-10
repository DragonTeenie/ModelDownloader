#include "Remote/Zip.hpp"

#include "CustomLogger.hpp"

#include "zip/src/zip.h"

#include <filesystem>
#include <memory>

namespace fs = std::filesystem;

namespace QuestSaber::Remote::Zip {

    namespace {
        struct ZipCloser {
            void operator()(zip_t* z) const { zip_close(z); }
        };
        using ZipPtr = std::unique_ptr<zip_t, ZipCloser>;

        ZipPtr Open(std::string const& path) { return ZipPtr(zip_open(path.c_str(), 0, 'r')); }
    }

    std::optional<std::string> SafeEntryPath(std::string_view name) {
        std::string normalized;
        std::string part;
        auto flush = [&]() -> bool {
            if (part.empty() || part == ".") {
                part.clear();
                return true;
            }
            if (part == "..")
                return false;
            for (unsigned char c : part) {
                if (c < 0x20 || c == 0x7F || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
                    return false;
            }
            if (!normalized.empty())
                normalized += '/';
            normalized += part;
            part.clear();
            return true;
        };
        if (name.empty() || name.front() == '/' || name.front() == '\\')
            return std::nullopt;
        for (char c : name) {
            if (c == '/' || c == '\\') {
                if (!flush())
                    return std::nullopt;
            } else {
                part += c;
            }
        }
        if (!flush() || normalized.empty())
            return std::nullopt;
        return normalized;
    }

    std::optional<std::vector<Entry>> List(std::string const& zipPath) {
        auto zip = Open(zipPath);
        if (!zip)
            return std::nullopt;
        auto total = zip_entries_total(zip.get());
        if (total < 0)
            return std::nullopt;
        std::vector<Entry> entries;
        entries.reserve(static_cast<size_t>(total));
        for (ssize_t i = 0; i < total; i++) {
            if (zip_entry_openbyindex(zip.get(), static_cast<size_t>(i)) != 0)
                return std::nullopt;
            Entry entry;
            if (auto n = zip_entry_name(zip.get()))
                entry.name = n;
            entry.isDir = zip_entry_isdir(zip.get()) == 1;
            entry.size = zip_entry_uncomp_size(zip.get());
            zip_entry_close(zip.get());
            entries.push_back(std::move(entry));
        }
        return entries;
    }

    std::optional<std::string> ReadEntry(std::string const& zipPath, std::string_view entryName, uint64_t maxBytes) {
        auto zip = Open(zipPath);
        if (!zip)
            return std::nullopt;
        std::string name(entryName);
        if (zip_entry_open(zip.get(), name.c_str()) != 0)
            return std::nullopt;
        std::optional<std::string> result;
        auto size = zip_entry_uncomp_size(zip.get());
        if (size <= maxBytes) {
            std::string data(static_cast<size_t>(size), '\0');
            if (size == 0 || zip_entry_noallocread(zip.get(), data.data(), data.size()) == static_cast<ssize_t>(size))
                result = std::move(data);
        }
        zip_entry_close(zip.get());
        return result;
    }

    std::string CommonTopFolder(std::vector<Entry> const& entries) {
        std::string top;
        for (auto const& e : entries) {
            auto safe = SafeEntryPath(e.name);
            if (!safe)
                return {};
            auto slash = safe->find('/');
            if (slash == std::string::npos) {
                if (!e.isDir)
                    return {};  // a file at the root: no common folder
                if (top.empty())
                    top = *safe;
                else if (top != *safe)
                    return {};
                continue;
            }
            auto first = safe->substr(0, slash);
            if (top.empty())
                top = first;
            else if (top != first)
                return {};
        }
        return top.empty() ? std::string() : top + "/";
    }

    ExtractResult ExtractAll(std::string const& zipPath, std::string const& destDir, Limits const& limits, std::string_view stripPrefix) {
        ExtractResult result;
        auto entries = List(zipPath);
        if (!entries) {
            result.error = "The download is not a valid zip archive.";
            return result;
        }
        // Validate everything first, so an unsafe archive writes nothing.
        struct Planned {
            size_t index;
            std::string relative;
            bool isDir;
        };
        std::vector<Planned> planned;
        uint64_t totalBytes = 0;
        size_t files = 0;
        for (size_t i = 0; i < entries->size(); i++) {
            auto const& e = (*entries)[i];
            auto safe = SafeEntryPath(e.name);
            if (!safe) {
                LOG_ERROR("Unsafe zip entry refused");
                result.error = "The archive contains an unsafe file path.";
                return result;
            }
            std::string relative = *safe;
            if (!stripPrefix.empty()) {
                if ((relative + "/") == stripPrefix)
                    continue;  // the stripped folder itself
                if (!relative.starts_with(stripPrefix))
                    continue;
                relative = relative.substr(stripPrefix.size());
            }
            if (relative.empty())
                continue;
            if (!e.isDir) {
                files++;
                totalBytes += e.size;
            }
            if (files > limits.maxFiles) {
                result.error = "The archive contains too many files.";
                return result;
            }
            if (totalBytes > limits.maxTotalBytes) {
                result.error = "The archive is too large (over " + std::to_string(limits.maxTotalBytes / (1024 * 1024)) + " MB).";
                return result;
            }
            planned.push_back({i, std::move(relative), e.isDir});
        }

        auto zip = Open(zipPath);
        if (!zip) {
            result.error = "The download is not a valid zip archive.";
            return result;
        }
        fs::path dest(destDir);
        for (auto const& p : planned) {
            fs::path target = dest / p.relative;
            std::error_code ec;
            if (p.isDir) {
                fs::create_directories(target, ec);
                if (ec) {
                    result.error = "Could not write the files. Is the storage full?";
                    return result;
                }
                continue;
            }
            fs::create_directories(target.parent_path(), ec);
            if (ec || zip_entry_openbyindex(zip.get(), p.index) != 0) {
                result.error = "Could not write the files. Is the storage full?";
                return result;
            }
            int rc = zip_entry_fread(zip.get(), target.c_str());
            zip_entry_close(zip.get());
            if (rc != 0) {
                LOG_ERROR("Extracting a zip entry failed ({})", rc);
                result.error = "The archive is damaged or the storage is full.";
                return result;
            }
            result.files.push_back(p.relative);
        }
        result.ok = true;
        return result;
    }
}
