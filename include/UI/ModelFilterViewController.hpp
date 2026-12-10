#pragma once

#include "HMUI/TextSegmentedControl.hpp"
#include "HMUI/ViewController.hpp"
#include "bsml/shared/BSML/Components/Settings/DropdownListSetting.hpp"
#include "custom-types/shared/macros.hpp"

// Left panel: type and sort order.
DECLARE_CLASS_CODEGEN(ModelDownloader, ModelFilterViewController, HMUI::ViewController) {
    DECLARE_OVERRIDE_METHOD_MATCH(void, DidActivate, &HMUI::ViewController::DidActivate, bool firstActivation, bool addedToHierarchy, bool screenSystemEnabling);

    DECLARE_INSTANCE_FIELD(HMUI::TextSegmentedControl*, typeControl);
    DECLARE_INSTANCE_FIELD(BSML::DropdownListSetting*, sortDropdown);
};
