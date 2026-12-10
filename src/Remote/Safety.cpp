#include "Remote/Safety.hpp"

#include <array>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <mutex>
#include <vector>

namespace QuestSaber::Remote {

    namespace Paths {
        namespace {
            std::string& RootStorage() {
                static std::string root = "/sdcard/ModData/com.beatgames.beatsaber/";
                return root;
            }
        }

        std::string const& GameRoot() { return RootStorage(); }

        void SetGameRootForTests(std::string root) {
            if (root.empty() || root.back() != '/')
                root += '/';
            RootStorage() = std::move(root);
        }

        std::string QuestSaberDir() { return GameRoot() + "Mods/QuestSaber/"; }
        std::string TmpDir() { return QuestSaberDir() + "tmp/"; }
        std::string StateFile() { return GameRoot() + "Configs/questsaber-remote.json"; }
        std::string SongsDir() { return GameRoot() + "Mods/SongCore/CustomLevels/"; }
        std::string PlaylistsDir() { return GameRoot() + "Mods/PlaylistManager/Playlists/"; }
        std::string CustomModelsDir() { return GameRoot() + "Mods/CustomModels/"; }
        std::string ModloaderDir() { return GameRoot() + "Modloader/"; }
        std::string EarlyModsDir() { return ModloaderDir() + "early_mods/"; }
        std::string LateModsDir() { return ModloaderDir() + "mods/"; }
        std::string LibsDir() { return ModloaderDir() + "libs/"; }
        std::string PackagesDir(std::string_view gameVersion) { return GameRoot() + "Packages/" + std::string(gameVersion) + "/"; }
    }

    std::optional<std::string> NormalizeAbsolute(std::string_view path) {
        if (path.empty() || path.front() != '/')
            return std::nullopt;
        std::vector<std::string_view> parts;
        size_t pos = 0;
        while (pos <= path.size()) {
            size_t next = path.find('/', pos);
            if (next == std::string_view::npos)
                next = path.size();
            auto part = path.substr(pos, next - pos);
            if (part == "..")
                return std::nullopt;
            if (!part.empty() && part != ".")
                parts.push_back(part);
            pos = next + 1;
        }
        std::string result;
        for (auto part : parts) {
            result += '/';
            result += part;
        }
        if (result.empty())
            result = "/";
        return result;
    }

    bool IsInside(std::string_view path, std::string_view root) {
        while (root.size() > 1 && root.back() == '/')
            root.remove_suffix(1);
        if (path.size() < root.size() || path.substr(0, root.size()) != root)
            return false;
        return path.size() == root.size() || path[root.size()] == '/';
    }

    namespace {
        std::string NoSlash(std::string s) {
            while (s.size() > 1 && s.back() == '/')
                s.pop_back();
            return s;
        }

        std::optional<std::string> RealPath(std::string const& path) {
            char buffer[PATH_MAX];
            if (!::realpath(path.c_str(), buffer))
                return std::nullopt;
            return std::string(buffer);
        }

        std::string ParentOf(std::string const& path) {
            auto slash = path.rfind('/');
            return slash == 0 ? "/" : path.substr(0, slash);
        }
    }

    std::optional<std::string> ResolveDeletePath(std::string_view input, std::string* error) {
        auto fail = [&](char const* message) -> std::optional<std::string> {
            if (error)
                *error = message;
            return std::nullopt;
        };
        std::string text(input);
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
            text.pop_back();
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
            text.erase(text.begin());
        for (unsigned char c : text) {
            if (c < 0x20 || c == 0x7F || c == '\\')
                return fail("The path contains characters that are not allowed.");
        }
        if (text.empty())
            return fail("No path was given.");
        std::string root = NoSlash(Paths::GameRoot());
        // Some senders use /storage/emulated/0 for /sdcard.
        constexpr std::string_view emulated = "/storage/emulated/0/";
        if (text.starts_with(emulated))
            text = "/sdcard/" + text.substr(emulated.size());
        if (text.front() != '/')
            text = root + "/" + text;
        auto normalized = NormalizeAbsolute(text);
        if (!normalized)
            return fail("The path may not contain \"..\".");
        if (!IsInside(*normalized, root) || *normalized == root)
            return fail("Only files inside the Beat Saber mod data folder can be deleted.");

        // Folders that must never be removed as a whole, plus the remote's own state.
        std::array<std::string, 14> protectedPaths = {
            root + "/Mods",
            root + "/Configs",
            root + "/Modloader",
            NoSlash(Paths::ModloaderDir()),
            NoSlash(Paths::EarlyModsDir()),
            NoSlash(Paths::LateModsDir()),
            NoSlash(Paths::LibsDir()),
            root + "/Packages",
            NoSlash(Paths::SongsDir()),
            root + "/Mods/SongCore",
            NoSlash(Paths::CustomModelsDir()),
            NoSlash(Paths::PlaylistsDir()),
            NoSlash(Paths::QuestSaberDir()),
            NoSlash(Paths::StateFile()),
        };
        for (auto const& p : protectedPaths) {
            if (*normalized == p)
                return fail("This folder is protected and cannot be deleted.");
        }
        if (IsInside(*normalized, NoSlash(Paths::ModloaderDir())))
            return fail("Mod files are removed with \"uninstall qmod\", not \"delete file\".");
        if (IsInside(*normalized, root + "/Packages"))
            return fail("Mod packages are removed with \"uninstall qmod\", not \"delete file\".");
        if (IsInside(*normalized, NoSlash(Paths::QuestSaberDir())))
            return fail("This folder is protected and cannot be deleted.");

        // The parent has to really be inside the root (no symlinked folder).
        // The target itself may be a symlink: unlink only removes the link.
        auto realRoot = RealPath(root);
        auto realParent = RealPath(ParentOf(*normalized));
        if (realRoot && realParent && !IsInside(*realParent, *realRoot))
            return fail("The path leads outside the Beat Saber mod data folder.");
        return normalized;
    }

    std::string Utf8Truncate(std::string_view text, size_t maxBytes) {
        if (text.size() <= maxBytes)
            return std::string(text);
        size_t cut = maxBytes;
        // step back over continuation bytes so a character is never split
        while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
            cut--;
        return std::string(text.substr(0, cut));
    }

    std::string SafeFileName(std::string_view untrusted, size_t maxLength) {
        std::string name;
        name.reserve(untrusted.size());
        for (unsigned char c : untrusted) {
            if (c < 0x20 || c == 0x7F || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
                c == '>' || c == '|')
                continue;
            name += static_cast<char>(c);
        }
        size_t pos;
        while ((pos = name.find("..")) != std::string::npos)
            name.erase(pos, 1);
        auto trim = [](std::string& s) {
            while (!s.empty() && (s.back() == '.' || s.back() == ' '))
                s.pop_back();
            while (!s.empty() && (s.front() == '.' || s.front() == ' '))
                s.erase(s.begin());
        };
        trim(name);
        if (name.size() > maxLength) {
            // keep the extension when cutting
            auto dot = name.rfind('.');
            std::string ext = (dot != std::string::npos && name.size() - dot <= 10) ? name.substr(dot) : "";
            name = Utf8Truncate(name, maxLength - ext.size()) + ext;
            trim(name);
        }
        return name;
    }

    std::string NumberedName(std::string_view fileName, int n) {
        auto dot = fileName.rfind('.');
        if (dot == std::string_view::npos || dot == 0)
            return std::string(fileName) + " (" + std::to_string(n) + ")";
        return std::string(fileName.substr(0, dot)) + " (" + std::to_string(n) + ")" + std::string(fileName.substr(dot));
    }

    std::optional<std::string> HttpsHost(std::string_view url) {
        constexpr std::string_view scheme = "https://";
        if (url.size() <= scheme.size())
            return std::nullopt;
        for (size_t i = 0; i < scheme.size(); i++) {
            if (std::tolower(static_cast<unsigned char>(url[i])) != scheme[i])
                return std::nullopt;
        }
        auto rest = url.substr(scheme.size());
        auto end = rest.find_first_of("/?#");
        auto authority = rest.substr(0, end);
        if (auto at = authority.rfind('@'); at != std::string_view::npos)
            authority = authority.substr(at + 1);
        if (auto colon = authority.find(':'); colon != std::string_view::npos)
            authority = authority.substr(0, colon);
        if (authority.empty())
            return std::nullopt;
        std::string host;
        for (unsigned char c : authority) {
            if (!(std::isalnum(c) || c == '-' || c == '.'))
                return std::nullopt;
            host += static_cast<char>(std::tolower(c));
        }
        while (!host.empty() && host.back() == '.')
            host.pop_back();
        if (host.empty())
            return std::nullopt;
        return host;
    }

    bool IsHostAllowed(std::string_view host) {
        static constexpr std::array<std::string_view, 9> exact = {
            "questsaber.com",
            "www.questsaber.com",
            "api.questsaber.com",
            "beatsaver.com",
            "github.com",
            "objects.githubusercontent.com",
            "raw.githubusercontent.com",
            // GitHub release downloads redirect here now
            "release-assets.githubusercontent.com",
            "beatmods.com",
        };
        for (auto h : exact) {
            if (host == h)
                return true;
        }
        constexpr std::string_view beatsaver = ".beatsaver.com";  // includes cdn.beatsaver.com
        return host.size() > beatsaver.size() && host.ends_with(beatsaver);
    }

    bool IsUrlAllowed(std::string_view url) {
        auto host = HttpsHost(url);
        return host && IsHostAllowed(*host);
    }

    std::string CleanMessage(std::string_view message, size_t maxLength) {
        std::string clean;
        clean.reserve(message.size());
        bool lastSpace = false;
        for (unsigned char c : message) {
            bool space = c < 0x20 || c == 0x7F || c == ' ';
            if (space) {
                if (!lastSpace && !clean.empty())
                    clean += ' ';
                lastSpace = true;
                continue;
            }
            clean += static_cast<char>(c);
            lastSpace = false;
        }
        while (!clean.empty() && clean.back() == ' ')
            clean.pop_back();
        if (clean.size() > maxLength)
            clean = Utf8Truncate(clean, maxLength - 3) + "...";
        return clean;
    }

    std::string MaskCode(std::string_view code) {
        if (code.size() <= 2)
            return "**";
        return std::string(code.size() - 2, '*') + std::string(code.substr(code.size() - 2));
    }

    std::string EscapeUrl(std::string_view url) {
        static constexpr char hex[] = "0123456789ABCDEF";
        std::string out;
        out.reserve(url.size());
        for (char c : url) {
            auto u = static_cast<unsigned char>(c);
            bool bad = u <= 0x20 || u >= 0x7F || c == '"' || c == '<' || c == '>' || c == '\\' || c == '^' || c == '`' || c == '{' ||
                       c == '|' || c == '}';
            if (bad) {
                out += '%';
                out += hex[u >> 4];
                out += hex[u & 0xF];
            } else {
                out += c;
            }
        }
        return out;
    }

    std::string ResolveRedirect(std::string_view base, std::string_view location) {
        auto schemeEnd = base.find("://");
        if (location.find("://") != std::string_view::npos)
            return std::string(location);
        if (schemeEnd == std::string_view::npos || location.empty())
            return {};
        if (location.starts_with("//"))
            return std::string(base.substr(0, schemeEnd + 1)) + std::string(location);
        auto pathStart = base.find('/', schemeEnd + 3);
        std::string origin(base.substr(0, pathStart == std::string_view::npos ? base.size() : pathStart));
        if (location.front() == '/')
            return origin + std::string(location);
        std::string_view path = pathStart == std::string_view::npos ? std::string_view("/") : base.substr(pathStart);
        path = path.substr(0, path.find_first_of("?#"));
        return origin + std::string(path.substr(0, path.rfind('/') + 1)) + std::string(location);
    }
}
