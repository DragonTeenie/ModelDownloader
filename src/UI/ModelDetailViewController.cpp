#include "UI/ModelDetailViewController.hpp"

#include "CustomLogger.hpp"
#include "UI/Browser.hpp"

#include "bsml/shared/BSML-Lite.hpp"
#include "bsml/shared/BSML/Components/Backgroundable.hpp"
#include "bsml/shared/Helpers/utilities.hpp"

#include "HMUI/Touchable.hpp"
#include "UnityEngine/GUIUtility.hpp"
#include "UnityEngine/RectOffset.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/TextAnchor.hpp"
#include "UnityEngine/UI/ContentSizeFitter.hpp"
#include "UnityEngine/UI/HorizontalLayoutGroup.hpp"
#include "UnityEngine/UI/LayoutElement.hpp"
#include "UnityEngine/UI/VerticalLayoutGroup.hpp"

DEFINE_TYPE(ModelDownloader, ModelDetailViewController);

using namespace ModelDownloader;
using namespace ModelDownloader::UI;
using namespace UnityEngine;
using namespace UnityEngine::UI;

namespace {
    void SetPreferredSize(Component* component, float width, float height) {
        auto element = component->GetComponent<LayoutElement*>();
        if (!element)
            element = component->get_gameObject()->AddComponent<LayoutElement*>();
        if (width > 0)
            element->set_preferredWidth(width);
        if (height > 0)
            element->set_preferredHeight(height);
    }

    TMPro::TextMeshProUGUI* Text(Transform* parent, float size, float width, float height) {
        auto text = BSML::Lite::CreateText(parent, "", size);
        text->set_alignment(TMPro::TextAlignmentOptions::Center);
        text->set_enableWordWrapping(true);
        // Overflow, not Ellipsis: Ellipsis hides a line that's slightly too tall
        text->set_overflowMode(TMPro::TextOverflowModes::Overflow);
        SetPreferredSize(text, width, height);
        return text;
    }
}

void ModelDetailViewController::DidActivate(bool firstActivation, bool addedToHierarchy, bool screenSystemEnabling) {
    if (!firstActivation) {
        RefreshState();
        return;
    }
    get_gameObject()->AddComponent<HMUI::Touchable*>();

    auto layout = BSML::Lite::CreateVerticalLayoutGroup(get_transform());
    content = layout->get_gameObject();
    layout->get_gameObject()->AddComponent<BSML::Backgroundable*>()->ApplyBackground("round-rect-panel");
    layout->set_padding(RectOffset::New_ctor(3, 3, 2, 2));
    layout->set_spacing(0.8f);
    layout->set_childAlignment(TextAnchor::UpperCenter);
    layout->set_childControlHeight(true);
    layout->set_childForceExpandHeight(false);
    layout->set_childControlWidth(true);
    layout->set_childForceExpandWidth(false);
    auto fitter = content->GetComponent<ContentSizeFitter*>();
    if (!fitter)
        fitter = content->AddComponent<ContentSizeFitter*>();
    fitter->set_verticalFit(ContentSizeFitter::FitMode::PreferredSize);
    fitter->set_horizontalFit(ContentSizeFitter::FitMode::PreferredSize);
    auto rect = content->GetComponent<RectTransform*>();
    rect->set_anchorMin({0.5f, 0.5f});
    rect->set_anchorMax({0.5f, 0.5f});
    rect->set_pivot({0.5f, 0.5f});
    rect->set_anchoredPosition({0, 0});

    auto parent = content->get_transform();
    warningText = Text(parent, 3.0f, 56, 4);
    warningText->set_color({1.0f, 0.42f, 0.42f, 1.0f});
    warningText->set_text("Custom Models is required to use these models.");

    // keep it under ~75 units so it always fits the panel
    previewImage = BSML::Lite::CreateImage(parent, BSML::Utilities::ImageResources::GetBlankSprite(), {0, 0}, {26, 26});
    previewImage->set_preserveAspect(true);
    SetPreferredSize(previewImage, 26, 26);

    nameText = Text(parent, 4.4f, 56, 6.5f);
    nameText->set_fontStyle(TMPro::FontStyles::Bold);
    nameText->set_enableWordWrapping(false);
    nameText->set_overflowMode(TMPro::TextOverflowModes::Ellipsis);

    auto creatorRow = BSML::Lite::CreateHorizontalLayoutGroup(parent);
    creatorRow->set_spacing(1.5f);
    creatorRow->set_childAlignment(TextAnchor::MiddleCenter);
    creatorRow->set_childForceExpandWidth(false);
    creatorRow->set_childControlWidth(true);
    SetPreferredSize(creatorRow, 56, 5);
    avatarImage = BSML::Lite::CreateImage(creatorRow->get_transform(), BSML::Utilities::ImageResources::GetBlankSprite(), {0, 0}, {4.5f, 4.5f});
    avatarImage->set_preserveAspect(true);
    SetPreferredSize(avatarImage, 4.5f, 4.5f);
    creatorText = BSML::Lite::CreateText(creatorRow->get_transform(), "", 3.4f);
    creatorText->set_overflowMode(TMPro::TextOverflowModes::Ellipsis);
    SetPreferredSize(creatorText, 46, 5);

    tagsText = Text(parent, 2.8f, 56, 6);
    tagsText->set_color({0.75f, 0.75f, 0.75f, 1});
    statsText = Text(parent, 3.0f, 56, 4);
    statusText = Text(parent, 2.9f, 56, 7.5f);

    UnityW<ModelDetailViewController> self(this);
    installButton = BSML::Lite::CreateUIButton(parent, "Install", "PlayButton", [self]() mutable {
        if (!self || !self->model)
            return;
        self->statusOverride.clear();
        Browser::Get().StartInstall(*self->model, self->type, false);
    });
    SetPreferredSize(installButton, 46, 8);
    // the two secondary actions side by side
    auto secondary = BSML::Lite::CreateHorizontalLayoutGroup(parent);
    secondary->set_spacing(2);
    secondary->set_childAlignment(TextAnchor::MiddleCenter);
    secondary->set_childForceExpandWidth(false);
    secondary->set_childControlWidth(true);
    SetPreferredSize(secondary, 56, 6.5f);
    altButton = BSML::Lite::CreateUIButton(secondary->get_transform(), "Alternative", [self]() mutable {
        if (!self || !self->model)
            return;
        self->statusOverride.clear();
        Browser::Get().StartInstall(*self->model, self->type, true);
    });
    SetPreferredSize(altButton, 27, 6.5f);
    siteButton = BSML::Lite::CreateUIButton(secondary->get_transform(), "Copy link", [self]() mutable {
        if (!self || !self->model)
            return;
        // opening a browser in VR is a pain, so copy the link instead
        auto url = SiteUrl(*self->model, self->type);
        GUIUtility::set_systemCopyBuffer(url);
        self->statusOverride = "Link copied to the clipboard:\n<size=80%>" + NoParse(url) + "</size>";
        self->RefreshState();
    });
    SetPreferredSize(siteButton, 27, 6.5f);

    placeholderText = BSML::Lite::CreateText(get_transform(), "Select a model to see its details.", 3.6f, {0, 0}, {50, 10});
    placeholderText->set_alignment(TMPro::TextAlignmentOptions::Center);

    Browser::Get().onInstallChanged = [self](std::string const&) mutable {
        if (self)
            self->RefreshState();
    };

    if (model)
        ShowModel(type, *model);
    else
        Clear();
}

void ModelDetailViewController::Clear() {
    model.reset();
    if (!content)
        return;
    content->SetActive(false);
    placeholderText->get_gameObject()->SetActive(true);
}

void ModelDetailViewController::ShowModel(ModelType newType, Model const& newModel) {
    bool sameModel = model && model->id == newModel.id && type == newType;
    model = newModel;
    type = newType;
    if (!content)
        return;  // not activated yet; DidActivate shows it
    if (!sameModel)
        statusOverride.clear();
    content->SetActive(true);
    placeholderText->get_gameObject()->SetActive(false);

    nameText->set_text(NoParse(newModel.name));
    tagsText->set_text(newModel.tags.empty() ? "<i>No tags</i>" : NoParse(JoinTags(newModel.tags)));
    statsText->set_text(fmt::format("{} downloads  ·  {} likes", newModel.downloads, newModel.likes));
    altButton->get_gameObject()->SetActive(newModel.hasAlt);
    RefreshCreator();
    RefreshState();

    if (sameModel)
        return;
    // big preview: w400 thumbnail, else the original
    int generation = ++imageGeneration;
    previewImage->set_sprite(BSML::Utilities::ImageResources::GetBlankSprite());
    std::vector<std::string> urls = {ThumbnailUrl(newModel, 400)};
    if (!newModel.animated)
        urls.push_back(OriginalImageUrl(newModel));
    auto& browser = Browser::Get();
    browser.Pin(1, {urls.front()});
    UnityW<ModelDetailViewController> self(this);
    browser.GetSprite(urls, [self, generation](Sprite* sprite) mutable {
        if (!self || self->imageGeneration != generation)
            return;
        self->previewImage->set_sprite(sprite ? sprite : BSML::Utilities::ImageResources::GetBlankSprite());
    });
}

void ModelDetailViewController::RefreshCreator() {
    if (!model || !content)
        return;
    auto& browser = Browser::Get();
    creatorText->set_text("by " + NoParse(browser.CreatorName(*model)));
    auto avatar = browser.CreatorAvatar(*model);
    avatarImage->get_gameObject()->SetActive(!avatar.empty());
    if (avatar.empty())
        return;
    browser.Pin(2, {avatar});
    UnityW<ModelDetailViewController> self(this);
    auto id = model->id;
    browser.GetSprite({avatar}, [self, id](Sprite* sprite) mutable {
        if (!self || !self->model || self->model->id != id)
            return;
        if (sprite)
            self->avatarImage->set_sprite(sprite);
        else
            self->avatarImage->get_gameObject()->SetActive(false);
    });
}

void ModelDetailViewController::RefreshState() {
    if (!content)
        return;
    warningText->get_gameObject()->SetActive(!Browser::IsCustomModelsLoaded());
    if (!model)
        return;
    auto& browser = Browser::Get();

    auto stateFor = [&](bool alt) { return browser.GetInstallState(Browser::InstallKey(*model, type, alt)); };
    auto main = stateFor(false);
    auto alt = stateFor(true);
    bool mainInstalled = browser.IsInstalled(*model, type, false);
    bool altInstalled = browser.IsInstalled(*model, type, true);

    auto label = [](InstallState const* state, bool installed, std::string_view install, std::string_view reinstall) -> std::string {
        if (state && state->running)
            return fmt::format("{}%", static_cast<int>(state->progress));
        return std::string(installed ? reinstall : install);
    };
    BSML::Lite::SetButtonText(installButton, label(main, mainInstalled, "Install", "Reinstall"));
    installButton->set_interactable(!(main && main->running));
    BSML::Lite::SetButtonText(altButton, label(alt, altInstalled, "Alternative", "Reinstall alt."));
    altButton->set_interactable(!(alt && alt->running));

    // status: download progress, last result, or installed
    std::string status;
    InstallState const* latest = (alt && alt->running) ? alt : (main && main->running) ? main : nullptr;
    if (latest)
        status = fmt::format("Downloading... {}%", static_cast<int>(latest->progress));
    else if (!statusOverride.empty())
        status = statusOverride;
    else {
        for (auto state : {main, alt}) {
            if (state && !state->message.empty())
                status = state->failed ? "<color=#FF6B6B>" + NoParse(state->message) + "</color>" : "<color=#7CFF7C>" + NoParse(state->message) + "</color>";
        }
        if (status.empty() && (mainInstalled || altInstalled))
            status = "<color=#7CFF7C>Installed.</color> Open the Custom Models tab to select it.";
    }
    statusText->set_text(status);
    statusText->get_gameObject()->SetActive(!status.empty());  // no empty row
}
