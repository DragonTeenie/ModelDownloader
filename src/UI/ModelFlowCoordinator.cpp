#include "UI/ModelFlowCoordinator.hpp"

#include "bsml/shared/Helpers/creation.hpp"

DEFINE_TYPE(ModelDownloader, ModelFlowCoordinator);

using namespace ModelDownloader;

namespace {
    UnityW<ModelFlowCoordinator> instance;
}

ModelDetailViewController* ModelDownloader::GetDetailView() {
    if (!instance || !instance->detailViewController)
        return nullptr;
    UnityW<ModelDetailViewController> detail(instance->detailViewController);
    return detail ? detail.ptr() : nullptr;
}

ModelListViewController* ModelDownloader::GetListView() {
    if (!instance || !instance->listViewController)
        return nullptr;
    UnityW<ModelListViewController> list(instance->listViewController);
    return list ? list.ptr() : nullptr;
}

void ModelFlowCoordinator::Awake() {
    instance = this;
    if (!listViewController)
        listViewController = BSML::Helpers::CreateViewController<ModelListViewController*>();
    if (!filterViewController)
        filterViewController = BSML::Helpers::CreateViewController<ModelFilterViewController*>();
    if (!detailViewController)
        detailViewController = BSML::Helpers::CreateViewController<ModelDetailViewController*>();
}

void ModelFlowCoordinator::DidActivate(bool firstActivation, bool addedToHierarchy, bool screenSystemEnabling) {
    if (firstActivation) {
        SetTitle("QuestSaber Models", HMUI::ViewController::AnimationType::In);
        showBackButton = true;
        ProvideInitialViewControllers(listViewController, filterViewController, detailViewController, nullptr, nullptr);
    }
}

void ModelFlowCoordinator::BackButtonWasPressed(HMUI::ViewController* topViewController) {
    _parentFlowCoordinator->DismissFlowCoordinator(this, HMUI::ViewController::AnimationDirection::Horizontal, nullptr, false);
}
