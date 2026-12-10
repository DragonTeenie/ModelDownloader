#include "Remote/RemoteGlue.hpp"

#include "CustomLogger.hpp"
#include "ModConfig.hpp"
#include "UI/RemoteViewController.hpp"

#include "beatsaber-hook/shared/utils/hooking.hpp"
#include "beatsaber-hook/shared/utils/il2cpp-utils.hpp"
#include "bsml/shared/BSML-Lite.hpp"
#include "bsml/shared/BSML.hpp"
#include "bsml/shared/BSML/FloatingScreen/FloatingScreen.hpp"
#include "bsml/shared/BSML/MainThreadScheduler.hpp"
#include "custom-types/shared/delegate.hpp"
#include "Utils/LoadedMods.hpp"

#include "GlobalNamespace/GamePause.hpp"
#include "System/Action_1.hpp"
#include "UnityEngine/Application.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Object.hpp"
#include "UnityEngine/SceneManagement/Scene.hpp"
#include "UnityEngine/SceneManagement/SceneManager.hpp"
#include "UnityEngine/Vector2.hpp"
#include "UnityEngine/Vector3.hpp"

#include <dlfcn.h>

#include <atomic>
#include <deque>
#include <future>

namespace QuestSaber::Remote::Glue {

    namespace {
        constexpr char const* FallbackGameVersion = "1.40.8_7379";

        GameState gameState = GameState::Loading;  // main thread
        bool optionalModsChecked = false;
        bool focusSubscribed = false;
        std::atomic<bool> songCoreLoaded{false};
        std::atomic<bool> playlistsLoaded{false};
        void* songCoreHandle = nullptr;

        // ---- optional mods ------------------------------------------------------------

        /// Run at late_load and again at the first menu (all mods are loaded by then).
        void CheckOptionalMods(bool menu) {
            if (menu && optionalModsChecked)
                return;
            optionalModsChecked = menu;
            LoadedMods::LogLoadedOnce();
            void* handle = nullptr;
            if (LoadedMods::Find({"songcore"}, &handle)) {
                songCoreLoaded = true;
                songCoreHandle = handle;
            }
            if (LoadedMods::Find({"playlistcore", "playlistmanager"}))
                playlistsLoaded = true;
            LOG_INFO("Optional mods: SongCore {}, PlaylistManager {}", songCoreLoaded.load(), playlistsLoaded.load());
        }

        /// SongCore::API::Loading::RefreshSongs(bool), looked up at runtime so SongCore stays optional.
        bool refreshPending = false;

        void RefreshSongs() {
            if (!songCoreHandle)
                return;
            if (gameState != GameState::Menu) {
                refreshPending = true;  // done when the menu is back
                return;
            }
            refreshPending = false;
            using RefreshFn = std::shared_future<void> (*)(bool);
            static auto refresh = reinterpret_cast<RefreshFn>(dlsym(songCoreHandle, "_ZN8SongCore3API7Loading12RefreshSongsEb"));
            if (!refresh) {
                LOG_ERROR("SongCore refresh function not found; new songs appear after a restart");
                return;
            }
            LOG_INFO("Refreshing SongCore");
            refresh(false);  // asynchronous inside SongCore
        }

        // ---- toasts ----------------------------------------------------------------------

        std::deque<std::string> pendingToasts;
        bool toastVisible = false;

        void ShowNextToast() {
            if (toastVisible || pendingToasts.empty() || gameState != GameState::Menu)
                return;
            auto text = std::move(pendingToasts.front());
            pendingToasts.pop_front();
            toastVisible = true;
            auto screen = BSML::Lite::CreateFloatingScreen({100, 10}, {0, 3.35f, 3.9f}, {-12, 0, 0}, 0.0f, true, false);
            auto label = BSML::Lite::CreateText(screen->get_transform(), text, TMPro::FontStyles::Normal, 4.0f, {0, 0}, {96, 8});
            label->set_alignment(TMPro::TextAlignmentOptions::Center);
            UnityW<UnityEngine::GameObject> go = screen->get_gameObject();
            BSML::MainThreadScheduler::ScheduleAfterTime(5.0f, [go]() mutable {
                if (go)
                    UnityEngine::Object::Destroy(go.ptr());
                toastVisible = false;
                ShowNextToast();
            });
        }

        void QueueToast(std::string text) {
            if (pendingToasts.size() >= 5)
                pendingToasts.pop_front();
            pendingToasts.push_back(std::move(text));
            ShowNextToast();
        }

        // ---- game state ------------------------------------------------------------------

        void SetGameState(GameState state) {
            if (state == gameState)
                return;
            gameState = state;
            RemoteService::Get().SetGameState(state);
            if (state == GameState::Menu) {
                if (refreshPending)
                    RefreshSongs();
                ShowNextToast();
            }
        }

        void SubscribeFocus() {
            if (focusSubscribed)
                return;
            focusSubscribed = true;
            std::function<void(bool)> onFocus = [](bool focused) { RemoteService::Get().SetFocused(focused); };
            UnityEngine::Application::add_focusChanged(custom_types::MakeDelegate<System::Action_1<bool>*>(onFocus));
        }
    }

    MAKE_HOOK_MATCH(Remote_ActiveSceneChanged, &UnityEngine::SceneManagement::SceneManager::Internal_ActiveSceneChanged, void,
                    UnityEngine::SceneManagement::Scene previous, UnityEngine::SceneManagement::Scene next) {
        Remote_ActiveSceneChanged(previous, next);
        if (!next.IsValid())
            return;
        StringW nameW = next.get_name();
        if (!nameW)
            return;
        std::string name(nameW);
        if (name == "GameCore") {
            SetGameState(GameState::Level);
        } else if (name == "MainMenu") {
            CheckOptionalMods(true);
            SubscribeFocus();
            SetGameState(GameState::Menu);
        }
    }

    MAKE_HOOK_MATCH(Remote_GamePause_Pause, &GlobalNamespace::GamePause::Pause, void, GlobalNamespace::GamePause* self) {
        Remote_GamePause_Pause(self);
        RemoteService::Get().SetPaused(true);
    }

    MAKE_HOOK_MATCH(Remote_GamePause_Resume, &GlobalNamespace::GamePause::Resume, void, GlobalNamespace::GamePause* self) {
        Remote_GamePause_Resume(self);
        RemoteService::Get().SetPaused(false);
    }

    Settings ConfigSettings() {
        Settings settings;
        settings.enabled = getModConfig().RemoteEnabled.GetValue();
        settings.allowRemoteMods = getModConfig().AllowRemoteMods.GetValue();
        settings.showNotifications = getModConfig().ShowNotifications.GetValue();
        return settings;
    }

    void ApplySettings() { RemoteService::Get().SetSettings(ConfigSettings()); }

    GameState CurrentGameState() { return gameState; }

    void Install(std::string const& selfId, std::string const& version) {
        auto logger = Paper::ConstLoggerContext("ModelDownloader");
        INSTALL_HOOK(logger, Remote_ActiveSceneChanged);
        INSTALL_HOOK(logger, Remote_GamePause_Pause);
        INSTALL_HOOK(logger, Remote_GamePause_Resume);

        BSML::Register::RegisterSettingsMenu<QuestSaber::RemoteViewController*>("QuestSaber Remote");
        CheckOptionalMods(false);

        std::string gameVersion = FallbackGameVersion;
        if (StringW appVersion = UnityEngine::Application::get_version(); appVersion && appVersion->get_Length() > 0)
            gameVersion = static_cast<std::string>(appVersion);

        Callbacks callbacks;
        // worker thread -> main thread
        callbacks.notify = [](std::string const& text) {
            BSML::MainThreadScheduler::Schedule([text] { QueueToast(text); });
        };
        callbacks.refreshSongs = [] { BSML::MainThreadScheduler::Schedule([] { RefreshSongs(); }); };
        callbacks.songCoreLoaded = [] { return songCoreLoaded.load(); };
        callbacks.playlistsSupported = [] { return playlistsLoaded.load(); };
        RemoteService::Get().Start(gameVersion, selfId, version, ConfigSettings(), std::move(callbacks));
        LOG_INFO("Remote installed for Beat Saber {}", gameVersion);
    }
}
