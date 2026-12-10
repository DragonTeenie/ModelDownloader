#pragma once

#include "Core/Model.hpp"

#include "HMUI/ImageView.hpp"
#include "HMUI/ViewController.hpp"
#include "TMPro/TextMeshProUGUI.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/UI/Button.hpp"
#include "custom-types/shared/macros.hpp"

#include <optional>

DECLARE_CLASS_CODEGEN(ModelDownloader, ModelDetailViewController, HMUI::ViewController) {
    DECLARE_OVERRIDE_METHOD_MATCH(void, DidActivate, &HMUI::ViewController::DidActivate, bool firstActivation, bool addedToHierarchy, bool screenSystemEnabling);

    DECLARE_INSTANCE_FIELD(UnityEngine::GameObject*, content);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, warningText);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, placeholderText);
    DECLARE_INSTANCE_FIELD(HMUI::ImageView*, previewImage);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, nameText);
    DECLARE_INSTANCE_FIELD(HMUI::ImageView*, avatarImage);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, creatorText);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, tagsText);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, statsText);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, statusText);
    DECLARE_INSTANCE_FIELD(UnityEngine::UI::Button*, installButton);
    DECLARE_INSTANCE_FIELD(UnityEngine::UI::Button*, altButton);
    DECLARE_INSTANCE_FIELD(UnityEngine::UI::Button*, siteButton);

   public:
    void ShowModel(ModelType type, Model const& model);
    void Clear();
    void RefreshState();
    void RefreshCreator();

    std::optional<Model> model;
    ModelType type = ModelType::Saber;
    std::string statusOverride;  // e.g. "Link copied"
    int imageGeneration = 0;
};
