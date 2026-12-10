#pragma once

#include "HMUI/TableCell.hpp"
#include "HMUI/TableView.hpp"
#include "UnityEngine/MonoBehaviour.hpp"
#include "bsml/shared/BSML/Components/CustomListTableData.hpp"
#include "custom-types/shared/macros.hpp"

#include <functional>

// Wraps BSML's list data source: same cells, a bit taller, and the view gets
// to decorate each one (Install button), recycled cells included.
DECLARE_CLASS_CODEGEN_INTERFACES(ModelDownloader, ModelTableSource, UnityEngine::MonoBehaviour, HMUI::TableView::IDataSource*) {
    DECLARE_INSTANCE_FIELD(BSML::CustomListTableData*, inner);
    DECLARE_INSTANCE_FIELD(float, rowHeight);

    DECLARE_OVERRIDE_METHOD_MATCH(float, CellSize, &HMUI::TableView::IDataSource::CellSize);
    DECLARE_OVERRIDE_METHOD_MATCH(int, NumberOfCells, &HMUI::TableView::IDataSource::NumberOfCells);
    DECLARE_OVERRIDE_METHOD_MATCH(HMUI::TableCell*, CellForIdx, &HMUI::TableView::IDataSource::CellForIdx, HMUI::TableView* tableView, int idx);

    DECLARE_CTOR(ctor);

   public:
    std::function<void(HMUI::TableCell*, int)> decorate;
    HMUI::TableView::IDataSource* i_IDataSource() { return reinterpret_cast<HMUI::TableView::IDataSource*>(this); }
};
