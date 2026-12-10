#pragma once

// Zip handling with zip-slip protection and size/file-count caps
// (kuba--/zip, miniz). Pure file IO, host tested.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace QuestSaber::Remote::Zip {

    struct Limits {
        uint64_t maxTotalBytes = 500ull * 1024 * 1024;
        size_t maxFiles = 2000;
    };

    struct Entry {
        std::string name;  // as stored, '/' separated
        bool isDir = false;
        uint64_t size = 0;  // uncompressed
    };

    /// Lists the entries, or nullopt when the file is not a readable zip.
    std::optional<std::vector<Entry>> List(std::string const& zipPath);

    /// A relative, normalised entry path ("a/b.txt"), or nullopt for absolute
    /// paths, "..", drive letters and empty names.
    std::optional<std::string> SafeEntryPath(std::string_view name);

    /// Reads one entry into memory (nullopt when missing or larger than maxBytes).
    std::optional<std::string> ReadEntry(std::string const& zipPath, std::string_view entryName, uint64_t maxBytes = 4 * 1024 * 1024);

    struct ExtractResult {
        bool ok = false;
        std::string error;  // user facing
        std::vector<std::string> files;  // relative paths written
    };

    /// Extracts every entry below `stripPrefix` (e.g. "Song/" for zips with a
    /// single top folder; "" for all) into `destDir`, which must exist and
    /// should be empty. Refuses the whole archive if any entry is unsafe or
    /// the limits are exceeded; nothing is written in that case.
    ExtractResult ExtractAll(std::string const& zipPath, std::string const& destDir, Limits const& limits, std::string_view stripPrefix = {});

    /// The single top-level folder all entries share ("Folder/"), or "".
    std::string CommonTopFolder(std::vector<Entry> const& entries);
}
