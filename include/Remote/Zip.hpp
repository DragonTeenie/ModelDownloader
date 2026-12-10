#pragma once

// Zip reading with zip-slip protection and size/file-count limits.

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
        std::string name;
        bool isDir = false;
        uint64_t size = 0;  // uncompressed
    };

    std::optional<std::vector<Entry>> List(std::string const& zipPath);

    // nullopt for absolute paths, "..", drive letters and empty names

    std::optional<std::string> SafeEntryPath(std::string_view name);

    std::optional<std::string> ReadEntry(std::string const& zipPath, std::string_view entryName, uint64_t maxBytes = 4 * 1024 * 1024);

    struct ExtractResult {
        bool ok = false;
        std::string error;
        std::vector<std::string> files;
    };

    // All or nothing: if any entry is unsafe or a limit is hit, nothing is written.
    ExtractResult ExtractAll(std::string const& zipPath, std::string const& destDir, Limits const& limits, std::string_view stripPrefix = {});

    std::string CommonTopFolder(std::vector<Entry> const& entries);
}
