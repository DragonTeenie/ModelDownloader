#include "UI/ModelTableSource.hpp"

DEFINE_TYPE(ModelDownloader, ModelTableSource);

using namespace ModelDownloader;

void ModelTableSource::ctor() {
    INVOKE_CTOR();
    inner = nullptr;
    rowHeight = 9.75f;
}

float ModelTableSource::CellSize() { return rowHeight; }

int ModelTableSource::NumberOfCells() { return inner ? inner->data.size() : 0; }

HMUI::TableCell* ModelTableSource::CellForIdx(HMUI::TableView* tableView, int idx) {
    auto cell = inner->CellForIdx(tableView, idx);
    if (cell && decorate)
        decorate(cell, idx);
    return cell;
}
