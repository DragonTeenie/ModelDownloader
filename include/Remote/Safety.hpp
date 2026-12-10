#pragma once

// Pure helpers that guard every file system and network action the remote
// can trigger. No Unity, no curl: unit tested on the host (tests/remote_test.cpp).

#include <optional>
#include <string>
#include <string_view>

namespace QuestSaber::Remote {

    // ---- Paths ------------------------------------------------------------------

    namespace Paths {
        /// "/sdcard/ModData/com.beatgames.beatsaber/" (always ends with '/').
        std::string const& GameRoot();
        /// Tests only: point every path below at a scratch folder.
        void SetGameRootForTests(std::string root);

        std::string QuestSaberDir();  // <root>Mods/QuestSaber/
        std::string TmpDir();         // <root>Mods/QuestSaber/tmp/
        std::string StateFile();      // <root>Configs/questsaber-remote.json
        std::string SongsDir();       // <root>Mods/SongCore/CustomLevels/
        std::string PlaylistsDir();   // <root>Mods/PlaylistManager/Playlists/
        std::string CustomModelsDir();// <root>Mods/CustomModels/
        std::string ModloaderDir();   // <root>Modloader/
        std::string EarlyModsDir();   // <root>Modloader/early_mods/
        std::string LateModsDir();    // <root>Modloader/mods/
        std::string LibsDir();        // <root>Modloader/libs/
        /// MBF's extracted-qmod folder: <root>Packages/<gameVersion>/
        std::string PackagesDir(std::string_view gameVersion);
    }

    /// Lexically normalises an absolute path ("/a/./b//c" -> "/a/b/c").
    /// Returns nullopt for relative paths and for any ".." component.
    std::optional<std::string> NormalizeAbsolute(std::string_view path);

    /// True if `path` (normalised) is `root` itself or below it. Both without trailing '/'.
    bool IsInside(std::string_view path, std::string_view root);

    /// Resolves the target of a "delete file <path>" command.
    /// Accepts an absolute path or one relative to the game data root; the
    /// result is inside the root, is not a protected folder, and its parent
    /// folder does not resolve (through symlinks) outside the root.
    /// On failure returns nullopt and a user facing reason in `error`.
    std::optional<std::string> ResolveDeletePath(std::string_view input, std::string* error);

    /// File name from an untrusted source: drops '/', '\\', control and
    /// FAT-invalid characters and "..", trims dots/spaces, max `maxLength` bytes
    /// (UTF-8 safe). May return "".
    std::string SafeFileName(std::string_view untrusted, size_t maxLength = 120);

    /// "name.ext" -> "name (2).ext" (n >= 2).
    std::string NumberedName(std::string_view fileName, int n);

    /// Host part of an https URL, lower case, without port/userinfo.
    /// nullopt when the URL is not https or has no host.
    std::optional<std::string> HttpsHost(std::string_view url);

    /// Download host allowlist: questsaber.com (+www/api), *.beatsaver.com,
    /// github.com, objects/raw/release-assets.githubusercontent.com, beatmods.com.
    bool IsHostAllowed(std::string_view host);
    /// HttpsHost + IsHostAllowed.
    bool IsUrlAllowed(std::string_view url);
    /// Percent-encodes bytes that are never valid in a URL (spaces, control and
    /// non-ASCII bytes, "<>\\^`{|}) and keeps everything else, '%' included.
    /// Servers send such Location headers; curl refuses them as-is.
    std::string EscapeUrl(std::string_view url);
    /// Resolves a Location header against the URL that returned it
    /// (absolute, "//host/x", "/x" and "x" forms). Returns "" if it cannot.
    std::string ResolveRedirect(std::string_view base, std::string_view location);

    /// Makes a message safe for error_message: single line, printable, max 300 bytes.
    std::string CleanMessage(std::string_view message, size_t maxLength = 300);

    /// "ABCDEF" -> "****EF" (only the last two characters are ever logged).
    std::string MaskCode(std::string_view code);

    /// Cuts a UTF-8 string at most `maxBytes` long without splitting a character.
    std::string Utf8Truncate(std::string_view text, size_t maxBytes);
}
