#pragma once

#include "HMUI/FlowCoordinator.hpp"
#include "HMUI/ViewController.hpp"
#include "UI/ModelDetailViewController.hpp"
#include "UI/ModelFilterViewController.hpp"
#include "UI/ModelListViewController.hpp"
#include "custom-types/shared/macros.hpp"

DECLARE_CLASS_CODEGEN(ModelDownloader, ModelFlowCoordinator, HMUI::FlowCoordinator) {
    DECLARE_INSTANCE_FIELD(ModelDownloader::ModelListViewController*, listViewController);
    DECLARE_INSTANCE_FIELD(ModelDownloader::ModelDetailViewController*, detailViewController);
    DECLARE_INSTANCE_FIELD(ModelDownloader::ModelFilterViewController*, filterViewController);

    DECLARE_INSTANCE_METHOD(void, Awake);
    DECLARE_OVERRIDE_METHOD_MATCH(void, DidActivate, &HMUI::FlowCoordinator::DidActivate, bool firstActivation, bool addedToHierarchy, bool screenSystemEnabling);
    DECLARE_OVERRIDE_METHOD_MATCH(void, BackButtonWasPressed, &HMUI::FlowCoordinator::BackButtonWasPressed, HMUI::ViewController* topViewController);
};

namespace ModelDownloader {
    /// The detail view of the open flow coordinator (null when closed).
    ModelDetailViewController* GetDetailView();
    /// The list view of the open flow coordinator (null when closed).
    ModelListViewController* GetListView();
}
