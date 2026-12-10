#include "Utils/LoadedMods.hpp"

#include "Core/Model.hpp"
#include "CustomLogger.hpp"

#include "scotland2/shared/modloader.h"

#include <atomic>
#include <string>

namespace LoadedMods {
    // Use the C API: its layout is stable across scotland2 versions,
    // modloader::ModData isn't.
    bool Find(std::initializer_list<std::string_view> ids, void** handle) {
        auto results = modloader_get_loaded();
        bool found = false;
        for (size_t i = 0; i < results.size && !found; i++) {
            auto const& mod = results.array[i];
            std::string_view id = mod.info.id ? mod.info.id : "";
            std::string_view path = mod.path ? mod.path : "";
            if (ModelDownloader::ModMatches(id, path, ids)) {
                found = true;
                if (handle)
                    *handle = mod.handle;
            }
        }
        modloader_free_results(&results);
        return found;
    }

    void LogLoadedOnce() {
        static std::atomic<bool> logged{false};
        if (logged.exchange(true))
            return;
        auto results = modloader_get_loaded();
        std::string ids;
        for (size_t i = 0; i < results.size; i++) {
            auto const& mod = results.array[i];
            if (!ids.empty())
                ids += ", ";
            ids += mod.info.id ? mod.info.id : "?";
        }
        modloader_free_results(&results);
        LOG_INFO("Loaded mods: {}", ids);
    }
}
