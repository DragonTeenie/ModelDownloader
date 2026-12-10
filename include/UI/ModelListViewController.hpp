#pragma once

#include "Core/Model.hpp"
#include "UI/ModelTableSource.hpp"

#include "GlobalNamespace/LoadingControl.hpp"
#include "HMUI/InputFieldView.hpp"
#include "UnityEngine/GameObject.hpp"
#include "HMUI/ViewController.hpp"
#include "TMPro/TextMeshProUGUI.hpp"
#include "UnityEngine/UI/Button.hpp"
#include "bsml/shared/BSML/Components/CustomListTableData.hpp"
#include "bsml/shared/BSML/Components/Settings/DropdownListSetting.hpp"
#include "custom-types/shared/macros.hpp"

#include <vector>

DECLARE_CLASS_CODEGEN(ModelDownloader, ModelListViewController, HMUI::ViewController) {
    DECLARE_OVERRIDE_METHOD_MATCH(void, DidActivate, &HMUI::ViewController::DidActivate, bool firstActivation, bool addedToHierarchy, bool screenSystemEnabling);

    DECLARE_INSTANCE_FIELD(HMUI::InputFieldView*, searchField);
    DECLARE_INSTANCE_FIELD(BSML::CustomListTableData*, list);
    DECLARE_INSTANCE_FIELD(UnityEngine::UI::Button*, prevButton);
    DECLARE_INSTANCE_FIELD(UnityEngine::UI::Button*, nextButton);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, pageText);
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, noticeText);
    DECLARE_INSTANCE_FIELD(GlobalNamespace::LoadingControl*, loadingControl);
    DECLARE_INSTANCE_FIELD(ModelDownloader::ModelTableSource*, tableSource);

   public:
    static constexpr int PageSize = 20;

    void SelectType(ModelType type);
    void Refilter(bool keepPage);
    void SetSortOrder(SortOrder order);
    void ShowPage();
    void RefreshPageTexts();
    void FillPageTexts();
    void RefreshCells();
    void OnCellSelected(int idx);
    void DecorateCell(HMUI::TableCell* cell, int idx);
    void OnInstallClicked(int idx);
    bool AddGameScrollBar(UnityEngine::Transform* listRoot, std::vector<UnityEngine::GameObject*> const& pageArrows);

    ModelType currentType = ModelType::Saber;
    SortOrder sortOrder = SortOrder::Newest;
    std::string query;
    int page = 0;
    std::vector<size_t> filtered;     // indices into Browser data models
    std::vector<size_t> pageEntries;  // indices shown on the current page
    std::string selectedId;
    int pageGeneration = 0;
    bool layoutLogged = false;
    bool keepScrollOnce = false;
};
