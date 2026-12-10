#pragma once

// Minimal semver, compatible with what qmod manifests use (MBF reads them
// with Rust's `semver` crate): versions "1.2.3[-pre][+build]" and ranges with
// ^ ~ = > >= < <= and x/* wildcards, comparators joined by ',' or spaces, and
// alternatives with "||". A bare version means ^version, as in the semver crate.

#include <optional>
#include <string>
#include <string_view>

namespace QuestSaber::Remote::Semver {

    struct Version {
        int major = 0;
        int minor = 0;
        int patch = 0;
        std::string pre;  // pre-release, without '-'

        std::string ToString() const;
    };

    std::optional<Version> Parse(std::string_view text);

    /// <0, 0, >0 like strcmp. Pre-release sorts before the release.
    int Compare(Version const& a, Version const& b);

    /// True if `version` satisfies `range`. An unparsable range never matches;
    /// an empty range or "*" matches everything.
    bool Satisfies(Version const& version, std::string_view range);
    bool Satisfies(std::string_view version, std::string_view range);
}
