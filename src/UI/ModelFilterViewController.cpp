#include "UI/ModelFilterViewController.hpp"

#include "Core/Model.hpp"
#include "ModConfig.hpp"
#include "UI/ModelFlowCoordinator.hpp"

#include "bsml/shared/BSML-Lite.hpp"
#include "bsml/shared/BSML/Components/Backgroundable.hpp"

#include "HMUI/Touchable.hpp"
#include "UnityEngine/RectOffset.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/TextAnchor.hpp"
#include "UnityEngine/UI/ContentSizeFitter.hpp"
#include "UnityEngine/UI/LayoutElement.hpp"
#include "UnityEngine/UI/VerticalLayoutGroup.hpp"

#include <algorithm>

DEFINE_TYPE(ModelDownloader, ModelFilterViewController);

using namespace ModelDownloader;
using namespace UnityEngine;
using namespace UnityEngine::UI;

namespace {
    constexpr float Width = 50;

    void SetSize(Component* c, float width, float height) {
        auto element = c->GetComponent<LayoutElement*>();
        if (!element)
            element = c->get_gameObject()->AddComponent<LayoutElement*>();
        element->set_preferredWidth(width);
        element->set_minWidth(width);
        element->set_preferredHeight(height);
        element->set_minHeight(height);
    }

    void Heading(Transform* parent, std::string const& title) {
        auto text = BSML::Lite::CreateText(parent, "<b>" + title + "</b>", TMPro::FontStyles::Normal, 3.6f);
        text->set_alignment(TMPro::TextAlignmentOptions::Left);
        text->set_color({0.62f, 0.78f, 1.0f, 1.0f});
        SetSize(text, Width, 5);
    }

    void Spacer(Transform* parent, float height) {
        auto go = GameObject::New_ctor("Spacer");
        go->get_transform()->SetParent(parent, false);
        auto element = go->AddComponent<LayoutElement*>();
        element->set_preferredHeight(height);
        element->set_minHeight(height);
    }
}

void ModelFilterViewController::DidActivate(bool firstActivation, bool, bool) {
    if (!firstActivation)
        return;
    get_gameObject()->AddComponent<HMUI::Touchable*>();

    auto panel = BSML::Lite::CreateVerticalLayoutGroup(get_transform());
    panel->get_gameObject()->AddComponent<BSML::Backgroundable*>()->ApplyBackground("round-rect-panel");
    panel->set_padding(RectOffset::New_ctor(3, 3, 2, 3));
    panel->set_spacing(1);
    panel->set_childAlignment(TextAnchor::UpperCenter);
    panel->set_childControlHeight(true);
    panel->set_childForceExpandHeight(false);
    panel->set_childControlWidth(true);
    panel->set_childForceExpandWidth(false);
    auto fitter = panel->GetComponent<ContentSizeFitter*>();
    if (!fitter)
        fitter = panel->get_gameObject()->AddComponent<ContentSizeFitter*>();
    fitter->set_verticalFit(ContentSizeFitter::FitMode::PreferredSize);
    fitter->set_horizontalFit(ContentSizeFitter::FitMode::PreferredSize);
    // anchored at the top so new sections grow downwards
    auto rect = panel->GetComponent<RectTransform*>();
    rect->set_anchorMin({0.5f, 1});
    rect->set_anchorMax({0.5f, 1});
    rect->set_pivot({0.5f, 1});
    rect->set_anchoredPosition({0, -2});
    auto parent = panel->get_transform();

    // ---- type ----
    Heading(parent, "Type");
    std::vector<std::string_view> typeNames;
    for (auto type : AllModelTypes)
        typeNames.push_back(GetTypeInfo(type).displayName);
    typeControl = BSML::Lite::CreateTextSegmentedControl(parent, {0, 0}, {Width, 6}, typeNames, [](int idx) {
        if (auto list = GetListView())
            list->SelectType(static_cast<ModelType>(std::clamp(idx, 0, 2)));
    });
    SetSize(typeControl, Width, 6);
    typeControl->SelectCellWithNumber(std::clamp(getModConfig().ModelType.GetValue(), 0, 2));

    Spacer(parent, 2);

    // ---- sort ----
    Heading(parent, "Sort by");
    std::vector<std::string_view> sortNames(std::begin(SortOrderNames), std::end(SortOrderNames));
    auto current = SortOrderFromName(getModConfig().SortOrder.GetValue());
    sortDropdown = BSML::Lite::CreateDropdown(parent, "", SortOrderNames[static_cast<int>(current)], sortNames, [](StringW value) {
        if (auto list = GetListView())
            list->SetSortOrder(SortOrderFromName(static_cast<std::string>(value)));
    });
    if (auto holder = sortDropdown->get_transform()->get_parent(); holder && holder != parent)
        SetSize(holder, Width, 8);
    else
        SetSize(sortDropdown, Width, 8);
}
