#pragma once

// State shared by the list and detail views. Main thread only.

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
        void LoadList(ModelType type, bool force);
        void RefreshInstalled(ModelType type);

        std::string CreatorName(Model const& model) const;
        std::string CreatorAvatar(Model const& model) const;

        bool IsInstalled(Model const& model, ModelType type, bool alt) const;
        static std::string InstallKey(Model const& model, ModelType type, bool alt);
        InstallState const* GetInstallState(std::string const& key) const;
        void StartInstall(Model const& model, ModelType type, bool alt);

        // `pinGroup` keeps the sprite cached while a view shows it.
        void GetSprite(std::vector<std::string> urls, std::function<void(UnityEngine::Sprite*)> done);
        void Pin(int group, std::vector<std::string> urls);

        static bool IsCustomModelsLoaded();

        std::function<void(ModelType)> onListChanged;
        std::function<void()> onCreatorsResolved;
        std::function<void(std::string const&)> onInstallChanged;
        std::function<void(std::string const&)> onInstallChangedList;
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
