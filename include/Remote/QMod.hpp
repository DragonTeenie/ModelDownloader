#pragma once

// Installs and removes qmods the same way ModsBeforeFriday does (mbf-agent mod_man). See docs/REMOTE.md.

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace QuestSaber::Remote::QMod {

    struct FileCopy {
        std::string name;
        std::string destination;
    };

    struct Dependency {
        std::string id;
        std::string versionRange;
        std::string downloadIfMissing;
        bool required = true;
    };

    struct Manifest {
        std::string id;
        std::string name;
        std::string author;
        std::string version;
        std::string packageVersion;  // game version the mod was built for
        bool isLibrary = false;
        std::vector<std::string> modFiles;
        std::vector<std::string> lateModFiles;
        std::vector<std::string> libraryFiles;
        std::vector<FileCopy> fileCopies;
        std::vector<Dependency> dependencies;
    };

    std::optional<Manifest> ParseManifest(std::string_view json, std::string* error);

    struct Mod {
        Manifest manifest;
        std::string folder;
        bool installed = false;
    };

    struct Result {
        bool ok = false;
        std::string error;      // user facing
        bool changed = false;   // files changed: a restart is needed
        std::string modId;
        std::string modName;
    };

    using Downloader = std::function<std::string(std::string const& url, std::string const& destPath)>;

    class Manager {
       public:
        Manager(std::string gameVersion, std::string selfId);

        void Load();

        Mod const* Find(std::string_view id) const;
        std::map<std::string, Mod> const& Mods() const { return mods; }

        bool IsDependencyOfInstalled(std::string_view id) const;

        // `tmpDir` is used for dependency downloads.
        Result InstallFile(std::string const& qmodPath, Downloader const& download, std::string const& tmpDir);

        // Keeps the package so MBF can enable it again.
        Result Uninstall(std::string_view id);

        static bool IsCoreMod(std::string_view id);

       private:
        Result InstallFileInternal(std::string const& qmodPath, Downloader const& download, std::string const& tmpDir, int depth);
        Result EnsureDependency(Dependency const& dep, Downloader const& download, std::string const& tmpDir, int depth);
        bool FilesExist(Manifest const& m) const;
        std::string CopyModFiles(Mod const& mod) const;
        void RemoveModFiles(Mod const& mod) const;
        std::vector<std::string> RetainedLibs(std::string_view excludingId) const;
        std::string PackagesDir() const;

        std::string gameVersion;
        std::string selfId;
        std::map<std::string, Mod> mods;
    };

    // Same format as MBF's installedMods list.
    std::string ModStateJson(Manager const& manager, std::map<std::string, std::pair<std::string, int64_t>> const& records);
}
