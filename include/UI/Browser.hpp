#pragma once

// Main-thread state shared by the list and detail views: loaded lists,
// installed files, running installs and the sprite cache. Every public
// method must be called on the Unity main thread; background work reports
// back through BSML::MainThreadScheduler.

#include "Core/Model.hpp"
#include "Services/Services.hpp"

#include "UnityEngine/Sprite.hpp"
#include "beatsaber-hook/shared/utils/typedefs.h"

#include <array>
#include <functional>
#include <list>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace ModelDownloader::UI {

    enum class ListStatus { NotLoaded, Loading, Loaded, Failed };

    struct TypeData {
        ListStatus status = ListStatus::NotLoaded;
        std::vector<Model> models;
        std::string message;  // error, or "showing saved list" note
        std::set<std::string> installed;
    };

    struct InstallState {
        bool running = false;
        bool failed = false;
        float progress = 0.0f;
        std::string message;
    };

    class Browser {
       public:
        static Browser& Get();

        TypeData const& Data(ModelType type) const { return data[static_cast<int>(type)]; }
        /// Loads the list (from network/ETag cache) if not loaded or `force`.
        void LoadList(ModelType type, bool force);
        /// Re-scans the model folder in the background.
        void RefreshInstalled(ModelType type);

        std::string CreatorName(Model const& model) const;
        std::string CreatorAvatar(Model const& model) const;

        bool IsInstalled(Model const& model, ModelType type, bool alt) const;
        static std::string InstallKey(Model const& model, ModelType type, bool alt);
        InstallState const* GetInstallState(std::string const& key) const;
        void StartInstall(Model const& model, ModelType type, bool alt);

        /// Calls `done` on the main thread with a cached or newly loaded sprite
        /// (nullptr if no url could be decoded). `pinGroup` keeps the sprite
        /// from being evicted while it is shown (see Pin).
        void GetSprite(std::vector<std::string> urls, std::function<void(UnityEngine::Sprite*)> done);
        /// Marks the urls a view currently shows; other sprites may be evicted.
        void Pin(int group, std::vector<std::string> urls);

        static bool IsCustomModelsLoaded();

        // listeners (set by the views, cleared on destroy)
        std::function<void(ModelType)> onListChanged;      // list or installed state changed
        std::function<void()> onCreatorsResolved;
        std::function<void(std::string const&)> onInstallChanged;      // install key (detail view)
        std::function<void(std::string const&)> onInstallChangedList;  // install key (list view)
        void NotifyInstall(std::string const& key);

       private:
        Browser() = default;
        std::array<TypeData, 3> data;
        std::array<int, 3> loadGeneration{};
        std::unordered_map<std::string, InstallState> installs;

        struct CachedSprite {
            SafePtrUnity<UnityEngine::Sprite> sprite;
            bool ownsTexture = false;
        };
        std::unordered_map<std::string, CachedSprite> sprites;
        std::list<std::string> spriteOrder;  // least recently used first
        std::unordered_map<std::string, std::vector<std::function<void(UnityEngine::Sprite*)>>> pendingSprites;
        std::map<int, std::vector<std::string>> pinned;

        void TouchSprite(std::string const& key);
        void EvictSprites();
        void ResolveCreatorsFor(ModelType type);
    };
}
