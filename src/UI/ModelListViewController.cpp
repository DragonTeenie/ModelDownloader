#include "UI/ModelListViewController.hpp"

#include "CustomLogger.hpp"
#include "ModConfig.hpp"
#include "UI/Browser.hpp"
#include "UI/ModelFlowCoordinator.hpp"
#include "UI/ModelTableSource.hpp"

#include "GlobalNamespace/LevelCollectionTableView.hpp"
#include "GlobalNamespace/LevelListTableCell.hpp"
#include "HMUI/ScrollView.hpp"
#include "bsml/shared/BSML/Components/ClickableImage.hpp"
#include "HMUI/VerticalScrollIndicator.hpp"
#include "UnityEngine/Events/UnityAction.hpp"
#include "UnityEngine/UI/Button.hpp"
#include "UnityEngine/UI/Image.hpp"
#include "HMUI/TableCell.hpp"
#include "UnityEngine/UI/Button.hpp"

#include "bsml/shared/BSML-Lite.hpp"
#include "custom-types/shared/delegate.hpp"

#include "GlobalNamespace/LoadingControl.hpp"
#include "HMUI/TableView.hpp"
#include "HMUI/Touchable.hpp"
#include "System/Action.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/RectOffset.hpp"
#include "UnityEngine/Resources.hpp"
#include "UnityEngine/TextAnchor.hpp"
#include "UnityEngine/UI/ContentSizeFitter.hpp"
#include "UnityEngine/UI/HorizontalLayoutGroup.hpp"
#include "UnityEngine/UI/LayoutElement.hpp"
#include "UnityEngine/UI/RectMask2D.hpp"
#include "UnityEngine/UI/VerticalLayoutGroup.hpp"

#include <algorithm>

DEFINE_TYPE(ModelDownloader, ModelListViewController);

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

    void PlaceRect(Component* component, Vector2 anchorMin, Vector2 anchorMax, Vector2 pivot, Vector2 anchoredPosition, Vector2 sizeDelta) {
        auto rect = component->GetComponent<RectTransform*>();
        rect->set_anchorMin(anchorMin);
        rect->set_anchorMax(anchorMax);
        rect->set_pivot(pivot);
        rect->set_anchoredPosition(anchoredPosition);
        rect->set_sizeDelta(sizeDelta);
        if (auto fitter = component->GetComponent<ContentSizeFitter*>()) {
            fitter->set_verticalFit(ContentSizeFitter::FitMode::Unconstrained);
            fitter->set_horizontalFit(ContentSizeFitter::FitMode::Unconstrained);
        }
    }

    /// UnityW::ptr() throws on null; this returns nullptr.
    template <class T>
    T* Raw(UnityW<T> w) {
        return w ? w.ptr() : nullptr;
    }

    constexpr float ContentWidth = 120;
    constexpr float CellHeight = 11.0f;  // cover plus a small gap
    constexpr float CoverSize = 9.5f;

    std::string_view TypeNoun(ModelType type) {
        switch (type) {
            case ModelType::Saber: return "sabers";
            case ModelType::Note: return "notes";
            case ModelType::Wall: return "walls";
        }
        return "models";
    }
}

void ModelListViewController::DidActivate(bool firstActivation, bool addedToHierarchy, bool screenSystemEnabling) {
    auto& browser = Browser::Get();
    if (firstActivation) {
        get_gameObject()->AddComponent<HMUI::Touchable*>();
        currentType = static_cast<ModelType>(std::clamp(getModConfig().ModelType.GetValue(), 0, 2));
        sortOrder = SortOrderFromName(getModConfig().SortOrder.GetValue());
        query = getModConfig().SearchQuery.GetValue();

        // One column: search, notice, list, paging. Fixed row heights so
        // nothing overlaps.
        auto root = BSML::Lite::CreateVerticalLayoutGroup(get_transform());
        PlaceRect(root, {0, 0}, {1, 1}, {0.5f, 0.5f}, {0, 0}, {0, 0});
        root->set_padding(RectOffset::New_ctor(4, 4, 2, 2));
        root->set_spacing(1.5f);
        root->set_childAlignment(TextAnchor::UpperCenter);
        root->set_childControlHeight(true);
        root->set_childForceExpandHeight(false);
        root->set_childControlWidth(true);
        root->set_childForceExpandWidth(false);

        // ---- search (type and sort are in the left panel) ----
        auto searchBox = BSML::Lite::CreateHorizontalLayoutGroup(root->get_transform());
        searchBox->set_childControlWidth(true);
        searchBox->set_childForceExpandWidth(true);
        searchBox->set_childControlHeight(true);
        searchBox->set_childForceExpandHeight(true);
        SetPreferredSize(searchBox, ContentWidth, 8);
        searchField = BSML::Lite::CreateStringSetting(searchBox->get_transform(), "Search", "", {0, 0}, {0, -38, 0}, [this](StringW value) {
            query = static_cast<std::string>(value);
            getModConfig().SearchQuery.SetValue(query);
            Refilter(false);
        });
        if (!query.empty())
            searchField->SetText(query);
        if (auto element = searchField->GetComponent<LayoutElement*>()) {
            element->set_minWidth(0);
            element->set_preferredWidth(ContentWidth);
        }

        // ---- notice (hidden when empty) ----
        noticeText = BSML::Lite::CreateText(root->get_transform(), "", TMPro::FontStyles::Normal, 3.0f);
        noticeText->set_alignment(TMPro::TextAlignmentOptions::Center);
        noticeText->set_enableWordWrapping(false);
        noticeText->set_overflowMode(TMPro::TextOverflowModes::Ellipsis);
        SetPreferredSize(noticeText, ContentWidth, 5);
        noticeText->get_gameObject()->SetActive(false);

        // ---- list (takes the remaining height) ----
        int childrenBefore = root->get_transform()->get_childCount();
        list = BSML::Lite::CreateScrollableList(root->get_transform(), {ContentWidth, 46}, [this](int idx) { OnCellSelected(idx); });
        Transform* listRoot = list->get_transform();
        while (listRoot->get_parent() && listRoot->get_parent() != root->get_transform())
            listRoot = listRoot->get_parent();
        // BSML puts its own "^" / "v" buttons in rows around the list
        std::vector<GameObject*> pageArrows;
        for (int i = childrenBefore; i < root->get_transform()->get_childCount(); i++) {
            Transform* child = root->get_transform()->GetChild(i).ptr();
            if (child != listRoot)
                pageArrows.push_back(child->get_gameObject());
        }
        SetPreferredSize(listRoot, ContentWidth, 46);
        // let the list grow with the layout; stretching the viewport by hand
        // pushes the cells off screen
        for (Transform* t = list->get_transform().ptr(); t; t = t->get_parent().ptr()) {
            auto element = t->GetComponent<LayoutElement*>();
            if (element) {
                element->set_flexibleHeight(1);
                element->set_minHeight(20);
            }
            if (t == listRoot)
                break;
            if (auto group = t->get_parent()->GetComponent<VerticalLayoutGroup*>()) {
                group->set_childControlHeight(true);
                group->set_childForceExpandHeight(true);
            }
        }
        // taller cells with an Install button on the right
        tableSource = list->get_gameObject()->AddComponent<ModelTableSource*>();
        tableSource->inner = list;
        tableSource->rowHeight = CellHeight;
        tableSource->decorate = [this](HMUI::TableCell* cell, int idx) { DecorateCell(cell, idx); };
        list->tableView->SetDataSource(tableSource->i_IDataSource(), false);
        // cosmetic only, never worth a crash
        try {
            AddGameScrollBar(listRoot, pageArrows);
        } catch (std::exception const& e) {
            LOG_ERROR("Could not add the scroll bar: {}", e.what());
        } catch (...) {
            LOG_ERROR("Could not add the scroll bar");
        }
        if (auto element = listRoot->GetComponent<LayoutElement*>()) {
            element->set_minHeight(24);
            element->set_flexibleHeight(1);
        }

        // ---- paging ----
        auto bottom = BSML::Lite::CreateHorizontalLayoutGroup(root->get_transform());
        bottom->set_spacing(2);
        bottom->set_childAlignment(TextAnchor::MiddleCenter);
        bottom->set_childForceExpandWidth(false);
        bottom->set_childControlWidth(true);
        SetPreferredSize(bottom, ContentWidth, 7);
        prevButton = BSML::Lite::CreateUIButton(bottom->get_transform(), "<", [this] {
            if (page > 0) {
                page--;
                ShowPage();
            }
        });
        SetPreferredSize(prevButton, 12, 7);
        pageText = BSML::Lite::CreateText(bottom->get_transform(), "", TMPro::FontStyles::Normal, 3.2f);
        pageText->set_alignment(TMPro::TextAlignmentOptions::Center);
        SetPreferredSize(pageText, 56, 7);
        nextButton = BSML::Lite::CreateUIButton(bottom->get_transform(), ">", [this] {
            if ((page + 1) * PageSize < static_cast<int>(filtered.size())) {
                page++;
                ShowPage();
            }
        });
        SetPreferredSize(nextButton, 12, 7);

        // loading / empty / error text, centred over the list
        auto controls = Resources::FindObjectsOfTypeAll<GlobalNamespace::LoadingControl*>();
        if (controls.size() > 0) {
            auto copy = Object::Instantiate(controls[0]->get_gameObject(), listRoot);
            copy->get_transform()->set_localPosition(Vector3(0, 0, 0));
            loadingControl = copy->GetComponent<GlobalNamespace::LoadingControl*>();
            loadingControl->add_didPressRefreshButtonEvent(custom_types::MakeDelegate<System::Action*>(
                std::function<void()>([this] { Browser::Get().LoadList(currentType, true); })));
            loadingControl->set_enabled(true);
        }

        // ---- browser callbacks ----
        UnityW<ModelListViewController> self(this);
        browser.onListChanged = [self](ModelType type) mutable {
            if (!self)
                return;
            if (type == self->currentType)
                self->Refilter(true);
            if (auto detail = GetDetailView())
                detail->RefreshState();
        };
        browser.onInstallChangedList = [self](std::string const&) mutable {
            if (self)
                self->RefreshCells();
        };
        browser.onCreatorsResolved = [self]() mutable {
            if (!self)
                return;
            if (!self->query.empty())
                self->Refilter(true);
            else
                self->RefreshPageTexts();
            if (auto detail = GetDetailView())
                detail->RefreshCreator();
        };

        SelectType(currentType);
        return;
    }
    // pick up files added or removed while we were away
    browser.RefreshInstalled(currentType);
    browser.LoadList(currentType, false);
    Refilter(true);
}

void ModelListViewController::SelectType(ModelType type) {
    bool changed = type != currentType;
    currentType = type;
    getModConfig().ModelType.SetValue(static_cast<int>(type));
    if (changed) {
        page = 0;
        selectedId.clear();
    }
    Browser::Get().LoadList(type, false);
    Refilter(!changed);
}

void ModelListViewController::SetSortOrder(SortOrder order) {
    if (order == sortOrder)
        return;
    sortOrder = order;
    getModConfig().SortOrder.SetValue(std::string(SortOrderNames[static_cast<int>(order)]));
    Refilter(false);
}

void ModelListViewController::Refilter(bool keepPage) {
    // refreshing the same page keeps the scroll position;
    // a new filter, sort or type starts at the top
    keepScrollOnce = keepPage;
    auto& browser = Browser::Get();
    auto const& d = browser.Data(currentType);
    filtered = FilterAndSort(d.models, query, sortOrder, [&](size_t i) { return browser.CreatorName(d.models[i]); });
    if (!keepPage)
        page = 0;
    int pages = std::max(1, static_cast<int>((filtered.size() + PageSize - 1) / PageSize));
    page = std::clamp(page, 0, pages - 1);
    ShowPage();
}

void ModelListViewController::ShowPage() {
    if (!list)
        return;
    auto& browser = Browser::Get();
    auto const& d = browser.Data(currentType);
    int generation = ++pageGeneration;

    pageEntries.clear();
    for (int i = page * PageSize; i < std::min<int>(filtered.size(), (page + 1) * PageSize); i++)
        pageEntries.push_back(filtered[i]);

    // notice line
    std::string notice;
    if (!Browser::IsCustomModelsLoaded())
        notice = "<color=#FF8A8A>Custom Models is not installed: downloaded models will not show up in game.</color>";
    else if (d.status == ListStatus::Loaded && !d.message.empty())
        notice = "<color=#FFD27F>" + NoParse(d.message) + "</color>";
    noticeText->set_text(notice);
    if (noticeText->get_gameObject()->get_activeSelf() != !notice.empty())
        noticeText->get_gameObject()->SetActive(!notice.empty());

    // loading / empty states
    if (loadingControl) {
        auto noun = std::string(TypeNoun(currentType));
        switch (d.status) {
            case ListStatus::NotLoaded:
            case ListStatus::Loading:
                loadingControl->ShowLoading("Loading " + noun + "...");
                break;
            case ListStatus::Failed:
                loadingControl->ShowText(d.message.empty() ? "Could not load the list." : d.message, true);
                break;
            case ListStatus::Loaded:
                if (d.models.empty())
                    loadingControl->ShowText("There are no " + noun + " on QuestSaber yet.", true);
                else if (filtered.empty())
                    loadingControl->ShowText("No " + noun + " match your search.", false);
                else
                    loadingControl->Hide();
                break;
        }
    }

    // fill the data before reloading: refreshing old cells against new
    // (maybe empty) data crashes
    list->data->Clear();
    std::vector<std::string> pins;
    for (auto idx : pageEntries) {
        list->data->Add(BSML::CustomCellInfo::construct("", "", nullptr));
        pins.push_back(ThumbnailUrl(d.models[idx], 200));
    }
    FillPageTexts();
    bool keepScroll = std::exchange(keepScrollOnce, false);
    auto scroll = list->tableView ? Raw(list->tableView->_scrollView) : nullptr;
    float position = scroll ? scroll->get_position() : 0;
    list->tableView->ReloadData();
    list->tableView->ClearSelection();
    if (keepScroll && scroll)
        scroll->ScrollTo(position, false);
    else if (!pageEntries.empty())
        list->tableView->ScrollToCellWithIdx(0, HMUI::TableView::ScrollPositionType::Beginning, false);
    for (int i = 0; i < static_cast<int>(pageEntries.size()); i++) {
        if (d.models[pageEntries[i]].id == selectedId)
            list->tableView->SelectCellWithIdx(i, false);
    }
    browser.Pin(0, pins);

    if (!layoutLogged && !pageEntries.empty()) {
        layoutLogged = true;
        auto view = list->tableView ? Raw(list->tableView->_scrollView) : nullptr;
        auto log = [](char const* what, RectTransform* rect) {
            if (!rect)
                return;
            auto r = rect->get_rect();
            auto p = rect->get_anchoredPosition();
            LOG_INFO("List on screen {}: {}x{} at ({},{}) active {}", what, r.get_width(), r.get_height(), p.x, p.y,
                     rect->get_gameObject()->get_activeInHierarchy());
        };
        log("list", list->get_transform()->GetComponent<RectTransform*>());
        if (view) {
            log("viewport", Raw(view->_viewport));
            log("content", Raw(view->_contentRectTransform));
        }
        LOG_INFO("List on screen: {} cells for {} entries, row height {}", (list->tableView->_visibleCells ? list->tableView->_visibleCells->get_Count() : -1),
                 pageEntries.size(), tableSource ? tableSource->rowHeight : 0.0f);
    }

    // thumbnails for this page only
    UnityW<ModelListViewController> self(this);
    for (int i = 0; i < static_cast<int>(pageEntries.size()); i++) {
        auto const& model = d.models[pageEntries[i]];
        std::vector<std::string> urls = {ThumbnailUrl(model, 200)};
        if (!model.animated)
            urls.push_back(OriginalImageUrl(model));  // in case there's no thumbnail
        browser.GetSprite(urls, [self, generation, i](Sprite* sprite) mutable {
            if (!self || self->pageGeneration != generation || !sprite || i >= self->list->data.size())
                return;
            self->list->data[i]->icon = sprite;
            self->RefreshCells();
        });
    }

    int pages = std::max(1, static_cast<int>((filtered.size() + PageSize - 1) / PageSize));
    if (filtered.empty())
        pageText->set_text("");
    else
        pageText->set_text(fmt::format("Page {} of {}   <color=#9A9A9A>{} {}</color>", page + 1, pages, filtered.size(), TypeNoun(currentType)));
    prevButton->set_interactable(page > 0);
    nextButton->set_interactable(page + 1 < pages);
}

void ModelListViewController::FillPageTexts() {
    if (!list)
        return;
    auto& browser = Browser::Get();
    auto const& d = browser.Data(currentType);
    // list cells don't render rich text, so plain text only
    for (int i = 0; i < static_cast<int>(pageEntries.size()) && i < list->data.size(); i++) {
        if (pageEntries[i] >= d.models.size())
            continue;
        auto const& model = d.models[pageEntries[i]];
        auto sub = PlainLine(browser.CreatorName(model)) + "  ·  " + FormatCount(model.downloads) + " downloads";
        list->data[i]->text = model.name;
        list->data[i]->subText = sub;
    }
}

void ModelListViewController::RefreshCells() {
    // only when the table shows exactly the current data
    if (!list || !list->tableView || list->data.size() != static_cast<int>(pageEntries.size()))
        return;
    list->tableView->RefreshCellsContent();
}

void ModelListViewController::RefreshPageTexts() {
    FillPageTexts();
    RefreshCells();
}

bool ModelListViewController::AddGameScrollBar(Transform* listRoot, std::vector<GameObject*> const& pageArrows) {
    // same scroll bar as the game's song list
    auto ours = list->tableView ? Raw(list->tableView->_scrollView) : nullptr;
    if (!ours)
        return false;
    HMUI::ScrollView* source = nullptr;
    for (auto levels : Resources::FindObjectsOfTypeAll<GlobalNamespace::LevelCollectionTableView*>()) {
        auto table = Raw(levels->_tableView);
        auto view = table ? Raw(table->_scrollView) : nullptr;
        if (view && Raw(view->_verticalScrollIndicator) && Raw(view->_pageUpButton) && Raw(view->_pageDownButton)) {
            source = view;
            break;
        }
    }
    if (!source) {
        LOG_INFO("No scroll bar template found, keeping the list's own page buttons");
        return false;
    }
    auto bar = source->_verticalScrollIndicator->get_transform()->get_parent();
    if (!source->_pageUpButton->get_transform()->IsChildOf(bar) || !source->_pageDownButton->get_transform()->IsChildOf(bar))
        return false;
    float width = bar->GetComponent<RectTransform*>()->get_rect().get_width();
    if (width <= 0 || width > 12)
        width = 7;

    Transform* listTransform = list->get_transform().ptr();
    auto host = listTransform->get_parent();
    auto clone = Object::Instantiate(bar->get_gameObject(), host, false);
    clone->set_name("QSScrollBar");
    auto element = clone->GetComponent<LayoutElement*>();
    if (!element)
        element = clone->AddComponent<LayoutElement*>();
    element->set_ignoreLayout(true);
    // just outside the cards, on the right
    PlaceRect(clone->get_transform(), {1, 0}, {1, 1}, {0, 0.5f}, {1.5f, 0}, {width, 0});

    auto upName = static_cast<std::string>(source->_pageUpButton->get_gameObject()->get_name());
    auto downName = static_cast<std::string>(source->_pageDownButton->get_gameObject()->get_name());
    Button* up = nullptr;
    Button* down = nullptr;
    for (auto button : clone->GetComponentsInChildren<Button*>(true)) {
        auto name = static_cast<std::string>(button->get_gameObject()->get_name());
        if (name == upName)
            up = button;
        else if (name == downName)
            down = button;
    }
    auto indicator = clone->GetComponentInChildren<HMUI::VerticalScrollIndicator*>(true);
    if (!up || !down || !indicator) {
        Object::Destroy(clone);
        return false;
    }

    // hide BSML's "^" / "v" rows
    for (auto arrow : pageArrows) {
        if (!list->tableView->get_transform()->IsChildOf(arrow->get_transform()))
            arrow->SetActive(false);
    }
    for (auto button : listRoot->GetComponentsInChildren<Button*>(true)) {
        auto t = button->get_transform();
        if (!t->IsChildOf(list->tableView->get_transform()) && !t->IsChildOf(clone->get_transform()) &&
            !list->tableView->get_transform()->IsChildOf(t))
            button->get_gameObject()->SetActive(false);
    }

    // some of BSML's arrows sit inside the table: hide every button that
    // isn't an Install button or part of our scroll bar
    for (auto old : {Raw(ours->_pageUpButton), Raw(ours->_pageDownButton)}) {
        if (old)
            old->get_gameObject()->SetActive(false);
    }
    // never hide a parent of the table
    Transform* tableTransform = list->tableView->get_transform().ptr();
    auto hideIfStray = [&](Component* c) {
        Transform* t = c->get_transform().ptr();
        if (tableTransform->IsChildOf(t) || t->IsChildOf(clone->get_transform()) || c->GetComponentInParent<HMUI::TableCell*>())
            return;
        LOG_INFO("Hiding list arrow object {}", static_cast<std::string>(c->get_gameObject()->get_name()));
        c->get_gameObject()->SetActive(false);
    };
    for (auto button : listRoot->GetComponentsInChildren<Button*>(true))
        hideIfStray(button);
    // the arrows are ClickableImages, not buttons
    for (auto image : listRoot->GetComponentsInChildren<BSML::ClickableImage*>(true))
        hideIfStray(image);
    // log the list's geometry, handy for layout work
    auto describe = [](char const* what, Transform* t) {
        auto rect = t ? t->GetComponent<RectTransform*>() : nullptr;
        if (!rect)
            return;
        auto r = rect->get_rect();
        LOG_INFO("List layout {} '{}': {}x{} anchors ({},{})-({},{}) offsets ({},{})/({},{})", what,
                 static_cast<std::string>(t->get_gameObject()->get_name()), r.get_width(), r.get_height(), rect->get_anchorMin().x,
                 rect->get_anchorMin().y, rect->get_anchorMax().x, rect->get_anchorMax().y, rect->get_offsetMin().x, rect->get_offsetMin().y,
                 rect->get_offsetMax().x, rect->get_offsetMax().y);
    };
    describe("root", listRoot);
    describe("list", listTransform);
    describe("table", tableTransform);
    if (auto viewport = Raw(ours->_viewport))
        describe("viewport", viewport);
    if (auto content = Raw(ours->_contentRectTransform))
        describe("content", content);

    ours->_pageUpButton = up;
    ours->_pageDownButton = down;
    ours->_verticalScrollIndicator = indicator;
    UnityW<HMUI::ScrollView> weak(ours);
    up->get_onClick()->AddListener(custom_types::MakeDelegate<Events::UnityAction*>(std::function<void()>([weak]() mutable {
        if (weak)
            weak->PageUpButtonPressed();
    })));
    down->get_onClick()->AddListener(custom_types::MakeDelegate<Events::UnityAction*>(std::function<void()>([weak]() mutable {
        if (weak)
            weak->PageDownButtonPressed();
    })));
    ours->RefreshButtons();
    return true;
}

void ModelListViewController::DecorateCell(HMUI::TableCell* cell, int idx) {
    auto transform = cell->get_transform();
    Button* button = nullptr;
    if (auto existing = transform->Find("QSInstallButton"))
        button = existing->GetComponent<Button*>();
    if (!button) {
        UnityW<HMUI::TableCell> weakCell(cell);
        UnityW<ModelListViewController> self(this);
        button = BSML::Lite::CreateUIButton(transform, "Install", "PlayButton", [self, weakCell]() mutable {
            if (self && weakCell)
                self->OnInstallClicked(weakCell->get_idx());
        });
        button->get_gameObject()->set_name("QSInstallButton");
        if (auto element = button->GetComponent<LayoutElement*>())
            element->set_ignoreLayout(true);
        PlaceRect(button, {1, 0.5f}, {1, 0.5f}, {1, 0.5f}, {-1, 0}, {22, 9.0f});
        // bigger cover; shift the texts right and keep them clear of the button
        if (auto level = il2cpp_utils::try_cast<GlobalNamespace::LevelListTableCell>(cell).value_or(nullptr)) {
            float grow = 0;
            if (auto cover = Raw(level->_coverImage)) {
                auto rect = cover->get_rectTransform();
                float old = rect->get_rect().get_width();
                if (old > 0 && old < CoverSize) {
                    grow = CoverSize - old;
                    auto pos = rect->get_anchoredPosition();
                    auto pivot = rect->get_pivot();
                    rect->set_sizeDelta({rect->get_sizeDelta().x + grow, rect->get_sizeDelta().y + grow});
                    rect->set_anchoredPosition({pos.x + pivot.x * grow, pos.y});
                }
            }
            for (TMPro::TextMeshProUGUI* text : {Raw(level->_songNameText), Raw(level->_songAuthorText)}) {
                if (!text)
                    continue;
                auto rect = text->get_rectTransform();
                auto offset = rect->get_offsetMin();
                rect->set_offsetMin({offset.x + grow + 1, offset.y});
            }
            for (TMPro::TextMeshProUGUI* text : {Raw(level->_songNameText), Raw(level->_songAuthorText)}) {
                if (!text)
                    continue;
                auto rect = text->get_rectTransform();
                auto offset = rect->get_offsetMax();
                rect->set_offsetMax({offset.x - 25, offset.y});
                text->set_overflowMode(TMPro::TextOverflowModes::Ellipsis);
            }
        }
    }

    auto& browser = Browser::Get();
    auto const& d = browser.Data(currentType);
    if (idx < 0 || idx >= static_cast<int>(pageEntries.size()) || pageEntries[idx] >= d.models.size()) {
        button->get_gameObject()->SetActive(false);
        return;
    }
    button->get_gameObject()->SetActive(true);
    auto const& model = d.models[pageEntries[idx]];
    auto state = browser.GetInstallState(Browser::InstallKey(model, currentType, false));
    std::string label = "Install";
    bool interactable = true;
    if (state && state->running) {
        label = fmt::format("{}%", static_cast<int>(state->progress));
        interactable = false;
    } else if (browser.IsInstalled(model, currentType, false) || browser.IsInstalled(model, currentType, true)) {
        label = "Installed";
        interactable = false;
    } else if (state && state->failed) {
        label = "Retry";
    }
    BSML::Lite::SetButtonText(button, label);
    button->set_interactable(interactable);
}

void ModelListViewController::OnInstallClicked(int idx) {
    auto& browser = Browser::Get();
    auto const& d = browser.Data(currentType);
    if (idx < 0 || idx >= static_cast<int>(pageEntries.size()) || pageEntries[idx] >= d.models.size())
        return;
    browser.StartInstall(d.models[pageEntries[idx]], currentType, false);
    RefreshCells();
}

void ModelListViewController::OnCellSelected(int idx) {
    if (idx < 0 || idx >= static_cast<int>(pageEntries.size()))
        return;
    auto const& d = Browser::Get().Data(currentType);
    auto const& model = d.models[pageEntries[idx]];
    selectedId = model.id;
    if (auto detail = GetDetailView())
        detail->ShowModel(currentType, model);
}
