#pragma once

// The semver subset qmods use (MBF parses them with Rust's semver crate). A bare version means ^version.

#include <optional>
#include <string>
#include <string_view>

namespace QuestSaber::Remote::Semver {

    struct Version {
        int major = 0;
        int minor = 0;
        int patch = 0;
        std::string pre;

        std::string ToString() const;
    };

    std::optional<Version> Parse(std::string_view text);

    int Compare(Version const& a, Version const& b);

    bool Satisfies(Version const& version, std::string_view range);
    bool Satisfies(std::string_view version, std::string_view range);
}
