#pragma once

// QMOD install/uninstall that mirrors ModsBeforeFriday (mbf-agent/src/mod_man):
//  * a qmod is extracted to <root>/Packages/<gameVersion>/<id>_v<version>/
//  * modFiles -> Modloader/early_mods, lateModFiles -> Modloader/mods,
//    libraryFiles -> Modloader/libs (file name only), fileCopies -> destination
//  * a mod counts as installed when all those files exist
//  * dependencies are installed first, downloading `downloadIfMissing` when the
//    dependency is missing or outside the required version range
//  * on uninstall, library files still used by another installed mod are kept
// Extra rules for the remote: packageVersion must match the game, a same or
// newer installed version is a no-op success, core mods / this mod / mods
// that others depend on are never uninstalled, fileCopies must stay inside
// the game data folder. Pure file IO (downloads are injected), host tested.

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
        std::vector<std::string> modFiles;      // early mods
        std::vector<std::string> lateModFiles;  // mods
        std::vector<std::string> libraryFiles;  // libs
        std::vector<FileCopy> fileCopies;
        std::vector<Dependency> dependencies;
    };

    std::optional<Manifest> ParseManifest(std::string_view json, std::string* error);

    struct Mod {
        Manifest manifest;
        std::string folder;  // extract folder (Packages/<gv>/<id>_v<ver>)
        bool installed = false;
    };

    struct Result {
        bool ok = false;
        std::string error;      // user facing
        bool changed = false;   // files changed: a restart is needed
        std::string modId;
        std::string modName;
    };

    /// Downloads `url` to `destPath`. Returns "" on success, else a user facing error.
    using Downloader = std::function<std::string(std::string const& url, std::string const& destPath)>;

    class Manager {
       public:
        /// `gameVersion` like "1.40.8_7379"; `selfId` is this mod's id (never uninstalled).
        Manager(std::string gameVersion, std::string selfId);

        /// (Re)reads every extracted qmod in the Packages folder.
        void Load();

        Mod const* Find(std::string_view id) const;
        std::map<std::string, Mod> const& Mods() const { return mods; }

        /// True if an installed mod has a required dependency on `id`.
        bool IsDependencyOfInstalled(std::string_view id) const;

        /// Installs the .qmod at `qmodPath` (downloaded to the tmp folder).
        /// `tmpDir` is used for dependency downloads.
        Result InstallFile(std::string const& qmodPath, Downloader const& download, std::string const& tmpDir);

        /// Uninstalls `id` as MBF does (files removed, package kept so MBF can re-enable it).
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

    /// {"installedMods":[{id,name,version,author,isDependency,installedBy,installedTimestamp,modFiles,libraryFiles,extractPath}]}
    /// `records` maps mod id -> (installedBy, installedTimestamp) for mods the remote installed.
    std::string ModStateJson(Manager const& manager, std::map<std::string, std::pair<std::string, int64_t>> const& records);
}
