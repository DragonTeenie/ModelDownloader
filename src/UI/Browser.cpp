#include "UI/Browser.hpp"

#include "CustomLogger.hpp"
#include "Utils/WebUtils.hpp"

#include "bsml/shared/BSML-Lite/Creation/Image.hpp"
#include "bsml/shared/BSML/MainThreadScheduler.hpp"
#include "Utils/LoadedMods.hpp"

#include "UnityEngine/Object.hpp"
#include "UnityEngine/Rect.hpp"
#include "UnityEngine/Texture2D.hpp"
#include "UnityEngine/TextureFormat.hpp"
#include "UnityEngine/TextureWrapMode.hpp"
#include "UnityEngine/Vector2.hpp"

#include <algorithm>
#include <cstring>

namespace ModelDownloader::UI {

    namespace {
        constexpr size_t MaxSprites = 120;

        void OnMain(std::function<void()> fn) {
            BSML::MainThreadScheduler::Schedule(std::move(fn));
        }

        /// Creates a sprite from decoded/encoded image data. Main thread only.
        UnityEngine::Sprite* MakeSprite(Services::ImageData const& image, bool& ownsTexture) {
            ownsTexture = false;
            if (image.decoded) {
                auto const& d = *image.decoded;
                auto texture = UnityEngine::Texture2D::New_ctor(d.width, d.height, UnityEngine::TextureFormat::RGBA32, false);
                ArrayW<uint8_t> pixels(il2cpp_array_size_t(d.rgba.size()));
                std::memcpy(pixels.begin(), d.rgba.data(), d.rgba.size());
                texture->LoadRawTextureData(pixels);
                texture->set_wrapMode(UnityEngine::TextureWrapMode::Clamp);
                // upload to the GPU and drop the CPU copy
                texture->Apply(false, true);
                ownsTexture = true;
                return UnityEngine::Sprite::Create(texture, UnityEngine::Rect(0, 0, d.width, d.height), UnityEngine::Vector2(0.5f, 0.5f), 100.0f);
            }
            if (!image.encoded.empty()) {
                ArrayW<uint8_t> bytes(il2cpp_array_size_t(image.encoded.size()));
                std::memcpy(bytes.begin(), image.encoded.data(), image.encoded.size());
                ownsTexture = true;
                return BSML::Lite::ArrayToSprite(bytes);
            }
            return nullptr;
        }
    }

    Browser& Browser::Get() {
        // leaked on purpose, lives as long as the game
        static auto* instance = new Browser();
        return *instance;
    }

    void Browser::LoadList(ModelType type, bool force) {
        auto idx = static_cast<int>(type);
        auto& d = data[idx];
        if (d.status == ListStatus::Loading)
            return;
        if (!force && d.status == ListStatus::Loaded)
            return;
        d.status = ListStatus::Loading;
        d.message.clear();
        int generation = ++loadGeneration[idx];
        if (onListChanged)
            onListChanged(type);

        WebUtils::RunAsync([type, idx, generation] {
            auto result = Services::FetchList(type);
            auto installed = Services::ScanInstalled(type);
            OnMain([type, idx, generation, result = std::move(result), installed = std::move(installed)]() mutable {
                auto& self = Browser::Get();
                if (self.loadGeneration[idx] != generation)
                    return;
                auto& d = self.data[idx];
                d.installed = std::move(installed);
                if (result.ok) {
                    d.status = ListStatus::Loaded;
                    d.models = std::move(result.models);
                    d.message = std::move(result.error);
                    LOG_INFO("Loaded {} {} (cached: {}, not modified: {})", d.models.size(), GetTypeInfo(type).displayName, result.fromCache,
                             result.notModified);
                } else {
                    d.status = ListStatus::Failed;
                    d.message = std::move(result.error);
                    LOG_ERROR("Loading {} failed: {}", GetTypeInfo(type).displayName, d.message);
                }
                if (self.onListChanged)
                    self.onListChanged(type);
                if (result.ok)
                    self.ResolveCreatorsFor(type);
            });
        });
    }

    void Browser::RefreshInstalled(ModelType type) {
        WebUtils::RunAsync([type] {
            auto installed = Services::ScanInstalled(type);
            OnMain([type, installed = std::move(installed)]() mutable {
                auto& self = Browser::Get();
                auto& d = self.data[static_cast<int>(type)];
                if (d.installed == installed)
                    return;
                d.installed = std::move(installed);
                if (self.onListChanged)
                    self.onListChanged(type);
            });
        });
    }

    void Browser::ResolveCreatorsFor(ModelType type) {
        std::vector<std::string> ids;
        std::set<std::string> seen;
        for (auto const& model : data[static_cast<int>(type)].models) {
            if (model.creatorName.empty() && seen.insert(model.creatorId).second)
                ids.push_back(model.creatorId);
        }
        Services::ResolveCreators(std::move(ids), [] {
            OnMain([] {
                auto& self = Browser::Get();
                if (self.onCreatorsResolved)
                    self.onCreatorsResolved();
            });
        });
    }

    std::string Browser::CreatorName(Model const& model) const {
        return CreatorDisplayName(model, model.creatorName.empty() ? Services::CachedCreator(model.creatorId) : std::nullopt);
    }

    std::string Browser::CreatorAvatar(Model const& model) const {
        if (!model.creatorAvatar.empty())
            return model.creatorAvatar;
        auto creator = Services::CachedCreator(model.creatorId);
        if (!creator || creator->avatar.empty())
            return {};
        // Discord avatars without an extension are PNGs; keep them small
        auto url = creator->avatar;
        url += url.find('?') == std::string::npos ? "?size=64" : "&size=64";
        return url;
    }

    bool Browser::IsInstalled(Model const& model, ModelType type, bool alt) const {
        auto name = alt ? AltFileName(model, type) : MainFileName(model, type);
        return !name.empty() && Data(type).installed.contains(name);
    }

    std::string Browser::InstallKey(Model const& model, ModelType type, bool alt) {
        return std::to_string(static_cast<int>(type)) + ":" + model.id + (alt ? ":alt" : ":main");
    }

    InstallState const* Browser::GetInstallState(std::string const& key) const {
        auto it = installs.find(key);
        return it == installs.end() ? nullptr : &it->second;
    }

    void Browser::NotifyInstall(std::string const& key) {
        if (onInstallChanged)
            onInstallChanged(key);
        if (onInstallChangedList)
            onInstallChangedList(key);
    }

    void Browser::StartInstall(Model const& model, ModelType type, bool alt) {
        auto key = InstallKey(model, type, alt);
        auto& state = installs[key];
        if (state.running)
            return;
        state = InstallState{.running = true, .progress = 0.0f, .message = "Downloading..."};
        NotifyInstall(key);

        WebUtils::RunAsync([model, type, alt, key] {
            auto lastReported = std::make_shared<int>(-1);
            auto result = Services::Install(model, type, alt, [key, lastReported](float progress) {
                int rounded = static_cast<int>(progress);
                // throttle main-thread hops to whole-percent steps
                if (rounded == *lastReported)
                    return;
                *lastReported = rounded;
                OnMain([key, progress] {
                    auto& self = Browser::Get();
                    auto it = self.installs.find(key);
                    if (it == self.installs.end() || !it->second.running)
                        return;
                    it->second.progress = progress;
                    self.NotifyInstall(key);
                });
            });
            OnMain([key, type, alt, id = model.id, result = std::move(result)] {
                auto& self = Browser::Get();
                auto& state = self.installs[key];
                state.running = false;
                state.failed = !result.ok;
                state.progress = result.ok ? 100.0f : 0.0f;
                state.message = result.message;
                if (result.ok) {
                    if (!IsCustomModelsLoaded())
                        state.message = "Installed. Custom Models is required to use it.";
                    auto& typeData = self.data[static_cast<int>(type)];
                    typeData.installed.insert(result.fileName);
                    // the server counted it, but the list is cached for a while,
                    // so bump the count locally
                    if (!alt) {
                        for (auto& m : typeData.models) {
                            if (m.id == id) {
                                m.downloads++;
                                break;
                            }
                        }
                    }
                    if (self.onListChanged)
                        self.onListChanged(type);
                }
                self.NotifyInstall(key);
            });
        });
    }

    void Browser::TouchSprite(std::string const& key) {
        spriteOrder.remove(key);
        spriteOrder.push_back(key);
    }

    void Browser::Pin(int group, std::vector<std::string> urls) {
        pinned[group] = std::move(urls);
    }

    void Browser::EvictSprites() {
        if (sprites.size() <= MaxSprites)
            return;
        std::set<std::string> keep;
        for (auto const& [_, urls] : pinned)
            keep.insert(urls.begin(), urls.end());
        for (auto it = spriteOrder.begin(); it != spriteOrder.end() && sprites.size() > MaxSprites;) {
            if (keep.contains(*it)) {
                ++it;
                continue;
            }
            auto found = sprites.find(*it);
            if (found != sprites.end()) {
                if (auto sprite = found->second.sprite.ptr(); sprite && found->second.sprite.isAlive()) {
                    if (found->second.ownsTexture)
                        UnityEngine::Object::Destroy(sprite->get_texture());
                    UnityEngine::Object::Destroy(sprite);
                }
                sprites.erase(found);
            }
            it = spriteOrder.erase(it);
        }
    }

    void Browser::GetSprite(std::vector<std::string> urls, std::function<void(UnityEngine::Sprite*)> done) {
        urls.erase(std::remove(urls.begin(), urls.end(), std::string()), urls.end());
        if (urls.empty()) {
            done(nullptr);
            return;
        }
        auto key = urls.front();
        if (auto it = sprites.find(key); it != sprites.end()) {
            if (it->second.sprite.isAlive()) {
                TouchSprite(key);
                done(it->second.sprite.ptr());
                return;
            }
            sprites.erase(it);
        }
        auto& waiting = pendingSprites[key];
        waiting.push_back(std::move(done));
        if (waiting.size() > 1)
            return;  // already loading
        Services::LoadImageWithFallback(std::move(urls), [key](std::shared_ptr<Services::ImageData const> image) {
            OnMain([key, image] {
                auto& self = Browser::Get();
                UnityEngine::Sprite* sprite = nullptr;
                if (image) {
                    bool ownsTexture = false;
                    sprite = MakeSprite(*image, ownsTexture);
                    if (sprite) {
                        self.sprites.erase(key);
                        self.sprites.emplace(key, CachedSprite{SafePtrUnity<UnityEngine::Sprite>(sprite), ownsTexture});
                        self.TouchSprite(key);
                    }
                }
                auto callbacks = std::move(self.pendingSprites[key]);
                self.pendingSprites.erase(key);
                for (auto& callback : callbacks)
                    callback(sprite);
                self.EvictSprites();
            });
        });
    }

    bool Browser::IsCustomModelsLoaded() {
        static std::optional<bool> loaded;
        if (!loaded) {
            LoadedMods::LogLoadedOnce();
            loaded = LoadedMods::Find({"custommodels"});
            LOG_INFO("Custom Models loaded: {}", *loaded);
        }
        return *loaded;
    }
}
