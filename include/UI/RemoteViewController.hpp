#pragma once

#include "HMUI/ViewController.hpp"
#include "TMPro/TextMeshProUGUI.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/UI/Button.hpp"
#include "bsml/shared/BSML/Components/ScrollableContainer.hpp"
#include "bsml/shared/BSML/Components/Settings/ToggleSetting.hpp"
#include "custom-types/shared/macros.hpp"

#include <string>

// "QuestSaber Remote" in Mod Settings: pairing, status, recent activity and settings.
// Reads RemoteService snapshots twice a second while open (no IO on the main thread).
DECLARE_CLASS_CODEGEN(QuestSaber, RemoteViewController, HMUI::ViewController) {
    DECLARE_OVERRIDE_METHOD_MATCH(void, DidActivate, &HMUI::ViewController::DidActivate, bool firstActivation, bool addedToHierarchy, bool screenSystemEnabling);
    DECLARE_OVERRIDE_METHOD_MATCH(void, DidDeactivate, &HMUI::ViewController::DidDeactivate, bool removedFromHierarchy, bool screenSystemDisabling);
    DECLARE_INSTANCE_METHOD(void, Update);

    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, statusText);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, accountsText);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, explainText);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, codeText);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, codeHintText);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, restartText);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, activityText);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, activityHeading);
    DECLARE_INSTANCE_FIELD(UnityEngine::UI::Button*, codeButton);
    DECLARE_INSTANCE_FIELD(UnityEngine::UI::Button*, cancelButton);
    DECLARE_INSTANCE_FIELD(UnityEngine::UI::Button*, resetButton);
    DECLARE_INSTANCE_FIELD(BSML::ToggleSetting*, enabledToggle);
    DECLARE_INSTANCE_FIELD(BSML::ToggleSetting*, modsToggle);
    DECLARE_INSTANCE_FIELD(BSML::ToggleSetting*, notifyToggle);
    DECLARE_INSTANCE_FIELD(UnityEngine::Transform*, scrollContent);
    DECLARE_INSTANCE_FIELD(BSML::ScrollableContainer*, scrollView);

   public:
    void Refresh();

   private:
    float refreshTimer = 0;
    float confirmResetUntil = -1;
    std::string lastRender;
    bool layoutDirty = false;
};
