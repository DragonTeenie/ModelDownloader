#pragma once

// Checks for every path and URL the remote touches.

#include <optional>
#include <string>
#include <string_view>

namespace QuestSaber::Remote {

    namespace Paths {
        // "/sdcard/ModData/com.beatgames.beatsaber/" (always ends with '/').
        std::string const& GameRoot();
        void SetGameRootForTests(std::string root);

        std::string QuestSaberDir();
        std::string TmpDir();
        std::string StateFile();      // <root>Configs/questsaber-remote.json
        std::string SongsDir();
        std::string PlaylistsDir();
        std::string CustomModelsDir();
        std::string ModloaderDir();
        std::string EarlyModsDir();
        std::string LateModsDir();
        std::string LibsDir();
        std::string PackagesDir(std::string_view gameVersion);
    }

    // nullopt for relative paths and any ".."
    std::optional<std::string> NormalizeAbsolute(std::string_view path);

    bool IsInside(std::string_view path, std::string_view root);

    // Refuses protected folders and parents that symlink outside the root.
    std::optional<std::string> ResolveDeletePath(std::string_view input, std::string* error);

    std::string SafeFileName(std::string_view untrusted, size_t maxLength = 120);

    std::string NumberedName(std::string_view fileName, int n);

    std::optional<std::string> HttpsHost(std::string_view url);

    // questsaber.com, *.beatsaver.com, GitHub and beatmods.com only
    bool IsHostAllowed(std::string_view host);
    bool IsUrlAllowed(std::string_view url);
    // curl refuses Location headers with raw spaces, so encode those bytes.
    std::string EscapeUrl(std::string_view url);
    std::string ResolveRedirect(std::string_view base, std::string_view location);

    std::string CleanMessage(std::string_view message, size_t maxLength = 300);

    // "ABCDEF" -> "****EF"
    std::string MaskCode(std::string_view code);

    std::string Utf8Truncate(std::string_view text, size_t maxBytes);
}
