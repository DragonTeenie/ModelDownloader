#include "Remote/QMod.hpp"

#include "CustomLogger.hpp"
#include "Remote/Protocol.hpp"
#include "Remote/Safety.hpp"
#include "Remote/Semver.hpp"
#include "Remote/State.hpp"
#include "Remote/Zip.hpp"

#include "rapidjson/document.h"
#include "rapidjson/stringbuffer.h"
#include "rapidjson/writer.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <set>

namespace fs = std::filesystem;

namespace QuestSaber::Remote::QMod {

    namespace {
        std::string GetStr(rapidjson::Value const& v, char const* key) {
            auto it = v.FindMember(key);
            if (it == v.MemberEnd() || !it->value.IsString())
                return {};
            return std::string(it->value.GetString(), it->value.GetStringLength());
        }

        std::vector<std::string> GetStrings(rapidjson::Value const& v, char const* key) {
            std::vector<std::string> out;
            auto it = v.FindMember(key);
            if (it == v.MemberEnd() || !it->value.IsArray())
                return out;
            for (auto const& e : it->value.GetArray()) {
                if (e.IsString())
                    out.emplace_back(e.GetString(), e.GetStringLength());
            }
            return out;
        }

        /// MBF only uses the last path component of mod/lib file entries.
        std::string FileNameOf(std::string const& path) {
            auto name = fs::path(path).filename().string();
            if (name.empty() || name == "." || name == "..")
                return {};
            return name;
        }

        std::string ModName(Manifest const& m) { return m.name.empty() ? m.id : m.name; }

        constexpr std::array<std::string_view, 6> CoreMods = {"scotland2", "beatsaber-hook", "bsml", "custom-types", "songcore", "paper2_scotland2"};

        /// Copies `from` to `to` through "<to>.tmp" + rename.
        bool CopyAtomic(fs::path const& from, fs::path const& to) {
            std::error_code ec;
            fs::create_directories(to.parent_path(), ec);
            auto tmp = to;
            tmp += ".tmp";
            fs::copy_file(from, tmp, fs::copy_options::overwrite_existing, ec);
            if (ec)
                return false;
            fs::rename(tmp, to, ec);
            if (ec) {
                fs::remove(tmp, ec);
                return false;
            }
            return true;
        }

        std::optional<std::string> CopyDestination(std::string const& destination) {
            auto normalized = NormalizeAbsolute(destination);
            std::string root = Paths::GameRoot();
            root.pop_back();
            if (!normalized || !IsInside(*normalized, root) || *normalized == root)
                return std::nullopt;
            return normalized;
        }
    }

    std::optional<Manifest> ParseManifest(std::string_view json, std::string* error) {
        auto fail = [&](char const* message) -> std::optional<Manifest> {
            if (error)
                *error = message;
            return std::nullopt;
        };
        rapidjson::Document doc;
        doc.Parse(json.data(), json.size());
        if (doc.HasParseError() || !doc.IsObject())
            return fail("The mod's mod.json is not valid JSON.");
        Manifest m;
        m.id = GetStr(doc, "id");
        m.name = GetStr(doc, "name");
        m.author = GetStr(doc, "author");
        m.version = GetStr(doc, "version");
        m.packageVersion = GetStr(doc, "packageVersion");
        if (auto it = doc.FindMember("isLibrary"); it != doc.MemberEnd() && it->value.IsBool())
            m.isLibrary = it->value.GetBool();
        if (m.id.empty() || m.id.size() > 100 ||
            !std::all_of(m.id.begin(), m.id.end(), [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-' || c == '.'; }))
            return fail("The mod has no valid id.");
        if (!Semver::Parse(m.version))
            return fail("The mod has no valid version.");
        m.modFiles = GetStrings(doc, "modFiles");
        m.lateModFiles = GetStrings(doc, "lateModFiles");
        m.libraryFiles = GetStrings(doc, "libraryFiles");
        if (auto it = doc.FindMember("fileCopies"); it != doc.MemberEnd() && it->value.IsArray()) {
            for (auto const& e : it->value.GetArray()) {
                if (e.IsObject())
                    m.fileCopies.push_back({GetStr(e, "name"), GetStr(e, "destination")});
            }
        }
        if (auto it = doc.FindMember("dependencies"); it != doc.MemberEnd() && it->value.IsArray()) {
            for (auto const& e : it->value.GetArray()) {
                if (!e.IsObject())
                    continue;
                Dependency d;
                d.id = GetStr(e, "id");
                d.versionRange = GetStr(e, "version");
                d.downloadIfMissing = GetStr(e, "downloadIfMissing");
                if (auto r = e.FindMember("required"); r != e.MemberEnd() && r->value.IsBool())
                    d.required = r->value.GetBool();
                if (!d.id.empty())
                    m.dependencies.push_back(std::move(d));
            }
        }
        for (auto const& list : {&m.modFiles, &m.lateModFiles, &m.libraryFiles}) {
            for (auto const& f : *list) {
                if (FileNameOf(f).empty() || !f.ends_with(".so"))
                    return fail("The mod lists an invalid binary file.");
            }
        }
        return m;
    }

    Manager::Manager(std::string gameVersion, std::string selfId) : gameVersion(std::move(gameVersion)), selfId(std::move(selfId)) {}

    bool Manager::IsCoreMod(std::string_view id) { return std::find(CoreMods.begin(), CoreMods.end(), id) != CoreMods.end(); }

    std::string Manager::PackagesDir() const { return Paths::PackagesDir(gameVersion); }

    bool Manager::FilesExist(Manifest const& m) const {
        std::error_code ec;
        auto inDir = [&](std::vector<std::string> const& files, std::string const& dir) {
            return std::all_of(files.begin(), files.end(), [&](std::string const& f) { return fs::exists(fs::path(dir) / FileNameOf(f), ec); });
        };
        if (!inDir(m.modFiles, Paths::EarlyModsDir()) || !inDir(m.lateModFiles, Paths::LateModsDir()) ||
            !inDir(m.libraryFiles, Paths::LibsDir()))
            return false;
        return std::all_of(m.fileCopies.begin(), m.fileCopies.end(), [&](FileCopy const& c) { return fs::exists(c.destination, ec); });
    }

    void Manager::Load() {
        mods.clear();
        std::error_code ec;
        fs::directory_iterator it(PackagesDir(), ec);
        if (ec)
            return;
        for (auto const& entry : it) {
            std::error_code entryEc;
            if (!entry.is_directory(entryEc) || entry.path().filename().string().starts_with("."))
                continue;
            auto json = ReadWholeFile((entry.path() / "mod.json").string(), 1024 * 1024);
            if (!json)
                continue;
            auto manifest = ParseManifest(*json, nullptr);
            if (!manifest)
                continue;
            Mod mod{*manifest, entry.path().string(), FilesExist(*manifest)};
            auto existing = mods.find(manifest->id);
            // MBF keeps the first folder per id; prefer the installed one
            if (existing == mods.end() || (!existing->second.installed && mod.installed))
                mods[manifest->id] = std::move(mod);
        }
        // A mod only counts as installed when its required dependencies are installed and in range.
        bool changed = true;
        while (changed) {
            changed = false;
            for (auto& [id, mod] : mods) {
                if (!mod.installed)
                    continue;
                for (auto const& dep : mod.manifest.dependencies) {
                    auto d = mods.find(dep.id);
                    bool ok = d != mods.end() && d->second.installed ? Semver::Satisfies(d->second.manifest.version, dep.versionRange)
                                                                     : !dep.required;
                    if (!ok) {
                        mod.installed = false;
                        changed = true;
                        break;
                    }
                }
            }
        }
    }

    Mod const* Manager::Find(std::string_view id) const {
        auto it = mods.find(std::string(id));
        return it == mods.end() ? nullptr : &it->second;
    }

    bool Manager::IsDependencyOfInstalled(std::string_view id) const {
        for (auto const& [otherId, mod] : mods) {
            if (otherId == id || !mod.installed)
                continue;
            for (auto const& dep : mod.manifest.dependencies) {
                if (dep.id == id && dep.required)
                    return true;
            }
        }
        return false;
    }

    std::vector<std::string> Manager::RetainedLibs(std::string_view excludingId) const {
        std::vector<std::string> libs;
        for (auto const& [id, mod] : mods) {
            if (id == excludingId || !mod.installed)
                continue;
            for (auto const& lib : mod.manifest.libraryFiles)
                libs.push_back(FileNameOf(lib));
        }
        return libs;
    }

    std::string Manager::CopyModFiles(Mod const& mod) const {
        auto copyList = [&](std::vector<std::string> const& files, std::string const& dir) -> std::string {
            for (auto const& file : files) {
                fs::path from = fs::path(mod.folder) / file;
                std::error_code ec;
                if (!fs::exists(from, ec)) {
                    LOG_ERROR("Mod file missing from the qmod, skipped (as MBF does)");
                    continue;
                }
                if (!CopyAtomic(from, fs::path(dir) / FileNameOf(file)))
                    return "Could not copy the mod files. Is the storage full?";
            }
            return {};
        };
        if (auto e = copyList(mod.manifest.modFiles, Paths::EarlyModsDir()); !e.empty())
            return e;
        if (auto e = copyList(mod.manifest.libraryFiles, Paths::LibsDir()); !e.empty())
            return e;
        if (auto e = copyList(mod.manifest.lateModFiles, Paths::LateModsDir()); !e.empty())
            return e;
        for (auto const& copy : mod.manifest.fileCopies) {
            auto safeName = Zip::SafeEntryPath(copy.name);
            auto dest = CopyDestination(copy.destination);
            if (!safeName || !dest)
                return "The mod wants to copy a file outside the Beat Saber mod data folder.";
            fs::path from = fs::path(mod.folder) / *safeName;
            std::error_code ec;
            if (!fs::exists(from, ec))
                continue;
            if (!CopyAtomic(from, *dest))
                return "Could not copy the mod files. Is the storage full?";
        }
        return {};
    }

    void Manager::RemoveModFiles(Mod const& mod) const {
        auto retained = RetainedLibs(mod.manifest.id);
        std::error_code ec;
        for (auto const& f : mod.manifest.modFiles)
            fs::remove(fs::path(Paths::EarlyModsDir()) / FileNameOf(f), ec);
        for (auto const& f : mod.manifest.lateModFiles)
            fs::remove(fs::path(Paths::LateModsDir()) / FileNameOf(f), ec);
        for (auto const& f : mod.manifest.libraryFiles) {
            auto name = FileNameOf(f);
            if (std::find(retained.begin(), retained.end(), name) == retained.end())
                fs::remove(fs::path(Paths::LibsDir()) / name, ec);
        }
        for (auto const& copy : mod.manifest.fileCopies) {
            if (auto dest = CopyDestination(copy.destination))
                fs::remove(*dest, ec);
        }
    }

    Result Manager::InstallFile(std::string const& qmodPath, Downloader const& download, std::string const& tmpDir) {
        return InstallFileInternal(qmodPath, download, tmpDir, 0);
    }

    Result Manager::EnsureDependency(Dependency const& dep, Downloader const& download, std::string const& tmpDir, int depth) {
        Result result;
        result.modId = dep.id;
        auto existing = mods.find(dep.id);
        bool present = existing != mods.end();
        bool inRange = present && Semver::Satisfies(existing->second.manifest.version, dep.versionRange);
        if (present && inRange && existing->second.installed) {
            result.ok = true;
            return result;
        }
        if (!present && !dep.required) {
            result.ok = true;  // optional and absent: fine
            return result;
        }
        if (present && inRange && !existing->second.installed) {
            // extracted but disabled: enable it (its own dependencies first)
            for (auto const& sub : existing->second.manifest.dependencies) {
                if (!sub.required)
                    continue;
                auto r = EnsureDependency(sub, download, tmpDir, depth + 1);
                if (!r.ok)
                    return r;
            }
            if (auto e = CopyModFiles(existing->second); !e.empty()) {
                result.error = e;
                return result;
            }
            existing->second.installed = true;
            result.ok = result.changed = true;
            return result;
        }
        if (dep.downloadIfMissing.empty()) {
            result.error = "Missing dependency " + dep.id + " " + dep.versionRange + " (no download link).";
            return result;
        }
        if (!IsUrlAllowed(dep.downloadIfMissing)) {
            result.error = "Dependency " + dep.id + ": host not allowed.";
            return result;
        }
        std::string path = tmpDir + "dep-" + SafeFileName(dep.id, 60) + ".qmod";
        std::error_code ec;
        fs::remove(path, ec);
        auto error = download(dep.downloadIfMissing, path);
        if (!error.empty()) {
            fs::remove(path, ec);
            result.error = "Dependency " + dep.id + ": " + error;
            return result;
        }
        result = InstallFileInternal(path, download, tmpDir, depth + 1);
        fs::remove(path, ec);
        if (!result.ok)
            return result;
        auto installed = Find(dep.id);
        if (!installed || !Semver::Satisfies(installed->manifest.version, dep.versionRange)) {
            result.ok = false;
            result.error = "Dependency " + dep.id + " was downloaded but is not version " + dep.versionRange + ".";
        }
        return result;
    }

    Result Manager::InstallFileInternal(std::string const& qmodPath, Downloader const& download, std::string const& tmpDir, int depth) {
        Result result;
        if (depth > 8) {
            result.error = "The mod's dependency chain is too deep.";
            return result;
        }
        auto json = Zip::ReadEntry(qmodPath, "mod.json", 1024 * 1024);
        if (!json) {
            result.error = Zip::List(qmodPath) ? "The file is not a mod (no mod.json)." : "The download is not a valid .qmod file.";
            return result;
        }
        std::string parseError;
        auto manifest = ParseManifest(*json, &parseError);
        if (!manifest) {
            result.error = parseError;
            return result;
        }
        result.modId = manifest->id;
        result.modName = ModName(*manifest);
        if (!manifest->packageVersion.empty() && manifest->packageVersion != gameVersion) {
            result.error = result.modName + " is made for Beat Saber " + manifest->packageVersion + ", not " + gameVersion + ".";
            return result;
        }
        auto newVersion = *Semver::Parse(manifest->version);
        if (auto existing = Find(manifest->id); existing && existing->installed) {
            if (Semver::Compare(*Semver::Parse(existing->manifest.version), newVersion) >= 0) {
                result.ok = true;  // same or newer already installed: nothing to do
                return result;
            }
        }
        for (auto const& copy : manifest->fileCopies) {
            if (!CopyDestination(copy.destination) || !Zip::SafeEntryPath(copy.name)) {
                result.error = "The mod wants to copy a file outside the Beat Saber mod data folder.";
                return result;
            }
        }
        // Upgrading must not break mods that depend on this one (MBF check_dependency_compatibility).
        for (auto const& [otherId, other] : mods) {
            if (otherId == manifest->id || !other.installed)
                continue;
            for (auto const& dep : other.manifest.dependencies) {
                if (dep.id == manifest->id && !Semver::Satisfies(newVersion, dep.versionRange)) {
                    result.error = "Cannot update " + result.modName + ": " + ModName(other.manifest) + " needs version " + dep.versionRange + ".";
                    return result;
                }
            }
        }
        // Dependencies first, like MBF.
        for (auto const& dep : manifest->dependencies) {
            auto r = EnsureDependency(dep, download, tmpDir, depth);
            if (!r.ok) {
                result.error = r.error;
                return result;
            }
            result.changed = result.changed || r.changed;
        }

        // Extract to a hidden folder, then rename: no half package is ever visible.
        std::error_code ec;
        fs::path packages(PackagesDir());
        fs::create_directories(packages, ec);
        fs::path staging = packages / (".tmp-" + manifest->id);
        fs::remove_all(staging, ec);
        fs::create_directories(staging, ec);
        auto extract = Zip::ExtractAll(qmodPath, staging.string(), {200ull * 1024 * 1024, 1000});
        if (!extract.ok) {
            fs::remove_all(staging, ec);
            result.error = extract.error;
            return result;
        }

        // Replace the old version (keeping libraries other mods still use).
        if (auto existing = mods.find(manifest->id); existing != mods.end()) {
            RemoveModFiles(existing->second);
            fs::remove_all(existing->second.folder, ec);
            mods.erase(existing);
        }
        fs::path target;
        for (int i = 1;; i++) {
            auto folderName = manifest->id + "_v" + manifest->version + (i > 1 ? "_" + std::to_string(i) : "");
            target = packages / folderName;
            if (!fs::exists(target, ec))
                break;
        }
        fs::rename(staging, target, ec);
        if (ec) {
            fs::remove_all(staging, ec);
            result.error = "Could not write the mod files. Is the storage full?";
            return result;
        }
        Mod mod{*manifest, target.string(), false};
        if (auto e = CopyModFiles(mod); !e.empty()) {
            RemoveModFiles(mod);
            result.error = e;
            mods[manifest->id] = std::move(mod);
            return result;
        }
        mod.installed = true;
        mods[manifest->id] = std::move(mod);
        result.ok = true;
        result.changed = true;
        return result;
    }

    Result Manager::Uninstall(std::string_view id) {
        Result result;
        result.modId = std::string(id);
        if (id == selfId) {
            result.error = "Model Downloader cannot remove itself.";
            return result;
        }
        if (IsCoreMod(id)) {
            result.error = std::string(id) + " is a core mod and cannot be removed.";
            return result;
        }
        auto it = mods.find(std::string(id));
        if (it == mods.end()) {
            result.error = "Mod " + std::string(id) + " is not installed (or was not installed with a mod manager).";
            return result;
        }
        result.modName = ModName(it->second.manifest);
        if (!it->second.installed) {
            result.ok = true;  // already uninstalled
            return result;
        }
        for (auto const& [otherId, other] : mods) {
            if (otherId == id || !other.installed)
                continue;
            for (auto const& dep : other.manifest.dependencies) {
                if (dep.id == id && dep.required) {
                    result.error = result.modName + " is needed by " + ModName(other.manifest) + "; remove that mod first.";
                    return result;
                }
            }
        }
        RemoveModFiles(it->second);
        it->second.installed = false;
        result.ok = true;
        result.changed = true;
        return result;
    }

    std::string ModStateJson(Manager const& manager, std::map<std::string, std::pair<std::string, int64_t>> const& records) {
        rapidjson::StringBuffer buffer;
        rapidjson::Writer<rapidjson::StringBuffer> w(buffer);
        auto str = [&](std::string const& s) { w.String(s.c_str(), static_cast<rapidjson::SizeType>(s.size())); };
        w.StartObject();
        w.Key("installedMods");
        w.StartArray();
        for (auto const& [id, mod] : manager.Mods()) {
            if (!mod.installed)
                continue;
            auto record = records.find(id);
            w.StartObject();
            w.Key("id");
            str(id);
            w.Key("name");
            str(ModName(mod.manifest));
            w.Key("version");
            str(mod.manifest.version);
            w.Key("author");
            str(mod.manifest.author);
            w.Key("isDependency");
            w.Bool(manager.IsDependencyOfInstalled(id) || mod.manifest.isLibrary);
            w.Key("installedBy");
            str(record != records.end() ? record->second.first : std::string("external"));
            w.Key("installedTimestamp");
            if (record != records.end())
                w.Int64(record->second.second);
            else
                w.Null();
            w.Key("modFiles");
            w.StartArray();
            for (auto const& f : mod.manifest.modFiles)
                str(f);
            for (auto const& f : mod.manifest.lateModFiles)
                str(f);
            w.EndArray();
            w.Key("libraryFiles");
            w.StartArray();
            for (auto const& f : mod.manifest.libraryFiles)
                str(f);
            w.EndArray();
            w.Key("extractPath");
            str(mod.folder);
            w.EndObject();
        }
        w.EndArray();
        w.EndObject();
        return std::string(buffer.GetString(), buffer.GetSize());
    }
}
