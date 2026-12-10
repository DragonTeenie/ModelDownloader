#include "UI/RemoteViewController.hpp"

#include "CustomLogger.hpp"
#include "ModConfig.hpp"
#include "Core/Model.hpp"
#include "Remote/RemoteGlue.hpp"
#include "Remote/RemoteService.hpp"
#include "Remote/Safety.hpp"

#include "bsml/shared/BSML-Lite.hpp"

#include "HMUI/Touchable.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Time.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/RectOffset.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/UI/ContentSizeFitter.hpp"
#include "UnityEngine/UI/LayoutElement.hpp"
#include "UnityEngine/UI/LayoutRebuilder.hpp"
#include "bsml/shared/BSML/Components/ScrollViewContent.hpp"
#include "bsml/shared/BSML/Components/ScrollableContainer.hpp"
#include "UnityEngine/UI/VerticalLayoutGroup.hpp"
#include "UnityEngine/UI/HorizontalLayoutGroup.hpp"

#include <ctime>

DEFINE_TYPE(QuestSaber, RemoteViewController);

using namespace QuestSaber;
using namespace QuestSaber::Remote;

namespace {
    constexpr char const* Explanation =
        "Link this headset to your QuestSaber account to send sabers, notes, walls, songs, playlists and mods to it from questsaber.com.";
    constexpr char const* Arrival =
        "Installs arrive while Beat Saber is running. Queued items are installed the next time you start the game.";

    void Show(UnityEngine::Component* c, bool visible) {
        if (c && c->get_gameObject()->get_activeSelf() != visible)
            c->get_gameObject()->SetActive(visible);
    }

    void SetText(TMPro::TextMeshProUGUI* text, std::string const& value) {
        if (text && static_cast<std::string>(text->get_text()) != value)
            text->set_text(value);
    }

    constexpr float Width = 90;  // the width of BSML's settings rows

    void SetSize(UnityEngine::Component* c, float width, float height) {
        auto element = c->GetComponent<UnityEngine::UI::LayoutElement*>();
        if (!element)
            element = c->get_gameObject()->AddComponent<UnityEngine::UI::LayoutElement*>();
        if (width > 0)
            element->set_preferredWidth(width);
        if (height > 0) {
            element->set_preferredHeight(height);
            element->set_minHeight(height);
        }
    }

    /// Text in a fixed-size box, so TMP never resizes the layout.
    TMPro::TextMeshProUGUI* Text(UnityEngine::Transform* parent, float size, float height, bool center = true) {
        auto text = BSML::Lite::CreateText(parent, "", TMPro::FontStyles::Normal, size);
        text->set_enableWordWrapping(true);
        text->set_richText(true);
        // not Ellipsis: that hides a line that's slightly too tall
        text->set_overflowMode(TMPro::TextOverflowModes::Overflow);
        text->set_alignment(center ? TMPro::TextAlignmentOptions::Center : TMPro::TextAlignmentOptions::Left);
        SetSize(text, Width, height);
        return text;
    }

    TMPro::TextMeshProUGUI* Heading(UnityEngine::Transform* parent, std::string const& title) {
        auto text = Text(parent, 3.6f, 6, false);
        text->set_text("<b>" + title + "</b>");
        text->set_color({0.62f, 0.78f, 1.0f, 1.0f});
        return text;
    }

    void Spacer(UnityEngine::Transform* parent, float height) {
        auto go = UnityEngine::GameObject::New_ctor("Spacer");
        go->get_transform()->SetParent(parent, false);
        auto element = go->AddComponent<UnityEngine::UI::LayoutElement*>();
        element->set_preferredHeight(height);
        element->set_minHeight(height);
    }

    UnityEngine::UI::VerticalLayoutGroup* Column(UnityEngine::Transform* parent, float spacing) {
        auto column = BSML::Lite::CreateVerticalLayoutGroup(parent);
        column->set_spacing(spacing);
        column->set_childAlignment(UnityEngine::TextAnchor::UpperCenter);
        column->set_childControlHeight(true);
        column->set_childForceExpandHeight(false);
        column->set_childControlWidth(true);
        column->set_childForceExpandWidth(false);
        return column;
    }

    std::string Ago(int64_t when) {
        if (when <= 0)
            return "never";
        auto seconds = static_cast<int64_t>(std::time(nullptr)) - when;
        if (seconds < 5)
            return "just now";
        if (seconds < 60)
            return std::to_string(seconds) + " s ago";
        if (seconds < 3600)
            return std::to_string(seconds / 60) + " min ago";
        if (seconds < 86400)
            return std::to_string(seconds / 3600) + " h ago";
        return std::to_string(seconds / 86400) + " d ago";
    }

    /// One line per activity item.
    std::string Short(std::string const& s) {
        constexpr size_t Max = 40;
        if (s.size() <= Max)
            return s;
        return Utf8Truncate(s, Max - 3) + "...";
    }

    std::string Escape(std::string const& s) {
        // server text is shown as-is, no rich text
        return ModelDownloader::NoParse(s);
    }

    char const* StatusColor(Connection c) {
        switch (c) {
            case Connection::Online: return "#7CFC8A";
            case Connection::Offline:
            case Connection::Error: return "#FF8080";
            case Connection::Connecting: return "#FFE080";
            default: return "#C0C0C0";
        }
    }
}

void RemoteViewController::DidActivate(bool firstActivation, bool, bool) {
    if (firstActivation) {
        get_gameObject()->AddComponent<HMUI::Touchable*>();
        // One scrollable column with fixed-height rows, like other mods' settings.
        auto container = BSML::Lite::CreateScrollableSettingsContainer(get_transform());
        scrollContent = container->get_transform();
        // The scroll view has to match the screen size, or it never scrolls.
        scrollView = container->GetComponentInParent<BSML::ScrollableContainer*>(true);
        // only stretch the outer object, BSML's inner layout stays
        UnityEngine::Transform* top = scrollContent;
        while (top->get_parent() && top->get_parent() != get_transform())
            top = top->get_parent();
        if (auto rect = top->GetComponent<UnityEngine::RectTransform*>(); rect && top->get_parent() == get_transform()) {
            rect->set_anchorMin({0, 0});
            rect->set_anchorMax({1, 1});
            rect->set_pivot({0.5f, 0.5f});
            rect->set_anchoredPosition({0, 0});
            rect->set_sizeDelta({0, 0});
            if (auto element = top->GetComponent<UnityEngine::UI::LayoutElement*>())
                element->set_ignoreLayout(true);
        }
        auto page = Column(scrollContent, 1.0f);
        page->set_padding(UnityEngine::RectOffset::New_ctor(0, 0, 1, 4));
        auto parent = page->get_transform();

        // ---- connection ----
        Heading(parent, "Connection");
        statusText = Text(parent, 3.8f, 9, false);
        accountsText = Text(parent, 3.0f, 4.5f, false);
        accountsText->set_color({0.8f, 0.8f, 0.8f, 1.0f});

        explainText = Text(parent, 3.0f, 11, false);
        explainText->set_color({0.85f, 0.85f, 0.85f, 1.0f});
        codeText = Text(parent, 9.0f, 14);
        codeText->set_enableWordWrapping(false);
        codeText->set_characterSpacing(8);
        codeText->set_fontStyle(TMPro::FontStyles::Bold);
        codeText->set_color({0.55f, 0.8f, 1.0f, 1.0f});
        codeHintText = Text(parent, 3.0f, 11.5f);

        auto buttons = BSML::Lite::CreateHorizontalLayoutGroup(parent);
        buttons->set_spacing(2);
        buttons->set_childForceExpandWidth(false);
        buttons->set_childControlWidth(true);
        buttons->set_childAlignment(UnityEngine::TextAnchor::MiddleLeft);
        SetSize(buttons, Width, 8);
        codeButton = BSML::Lite::CreateUIButton(buttons->get_transform(), "Get link code", "PlayButton", [] {
            RemoteService::Get().RequestPairingCode();
        });
        SetSize(codeButton, 48, 8);
        cancelButton = BSML::Lite::CreateUIButton(buttons->get_transform(), "Cancel", [] { RemoteService::Get().CancelPairing(); });
        SetSize(cancelButton, 26, 8);
        resetButton = BSML::Lite::CreateUIButton(buttons->get_transform(), "Unlink", [this] {
            float now = UnityEngine::Time::get_time();
            if (now < confirmResetUntil) {
                confirmResetUntil = -1;
                RemoteService::Get().Reset();
            } else {
                confirmResetUntil = now + 5;  // second press within 5 s confirms
            }
            Refresh();
        });
        SetSize(resetButton, 30, 8);

        restartText = Text(parent, 3.2f, 5, false);
        restartText->set_color({1.0f, 0.85f, 0.4f, 1.0f});

        // ---- settings ----
        Spacer(parent, 2);
        Heading(parent, "Settings");
        auto settings = Glue::ConfigSettings();
        enabledToggle = BSML::Lite::CreateToggle(parent, "Remote on", settings.enabled, [](bool value) {
            getModConfig().RemoteEnabled.SetValue(value);
            Glue::ApplySettings();
        });
        modsToggle = BSML::Lite::CreateToggle(parent, "Allow remote mod installs", settings.allowRemoteMods, [](bool value) {
            getModConfig().AllowRemoteMods.SetValue(value);
            Glue::ApplySettings();
        });
        notifyToggle = BSML::Lite::CreateToggle(parent, "Show notifications", settings.showNotifications, [](bool value) {
            getModConfig().ShowNotifications.SetValue(value);
            Glue::ApplySettings();
        });
        for (UnityEngine::Component* toggle : {static_cast<UnityEngine::Component*>(enabledToggle), static_cast<UnityEngine::Component*>(modsToggle),
                                               static_cast<UnityEngine::Component*>(notifyToggle)})
            SetSize(toggle, Width, 8);

        // ---- recent activity ----
        Spacer(parent, 2);
        activityHeading = Heading(parent, "Recent activity");
        activityText = Text(parent, 3.0f, 4, false);
        activityText->set_enableWordWrapping(false);

        Spacer(parent, 2);
        auto arrival = Text(parent, 2.7f, 7, false);
        arrival->set_text(Arrival);
        arrival->set_color({0.6f, 0.6f, 0.6f, 1.0f});
    }
    RemoteService::Get().SetRemoteScreenOpen(true);
    lastRender.clear();
    Refresh();
}

void RemoteViewController::DidDeactivate(bool, bool) {
    // leaving the screen closes an open pairing code (pairing_close)
    RemoteService::Get().SetRemoteScreenOpen(false);
}

void RemoteViewController::Update() {
    refreshTimer -= UnityEngine::Time::get_deltaTime();
    if (refreshTimer > 0)
        return;
    refreshTimer = 0.5f;
    Refresh();
}

void RemoteViewController::Refresh() {
    if (!statusText)
        return;
    auto s = RemoteService::Get().GetSnapshot();
    float now = UnityEngine::Time::get_time();
    bool confirming = now < confirmResetUntil;

    // status line
    std::string status = std::string("<color=") + StatusColor(s.connection) + ">" + Escape(s.statusText) + "</color>";
    if (!s.certificatesVerified)
        status += "\n<size=75%><color=#FFB060>Secure connections cannot be verified.</color></size>";
    else if (s.linked && s.enabled)
        status += "\n<size=75%><color=#8A8A8A>Last contact " + Ago(s.lastContact) + "</color></size>";

    std::string accounts;
    if (s.linked) {
        if (s.accounts.empty()) {
            accounts = "Linked to your QuestSaber account";
        } else {
            accounts = "Linked to ";
            for (size_t i = 0; i < s.accounts.size(); i++)
                accounts += (i ? ", " : "") + Escape(s.accounts[i]);
        }
    }

    std::string explain;
    if (!s.enabled)
        explain = "The remote is off. Turn on <b>Remote on</b> under Settings to receive installs.";
    else if (!s.linked && !s.pairingActive && !s.pairingRequesting)
        explain = Explanation;

    std::string code, hint;
    if (s.pairingActive) {
        code = Escape(s.pairingCode);
        auto left = std::max<int64_t>(0, s.pairingExpiresAt - static_cast<int64_t>(std::time(nullptr)));
        char countdown[16];
        std::snprintf(countdown, sizeof(countdown), "%lld:%02lld", static_cast<long long>(left / 60), static_cast<long long>(left % 60));
        hint = std::string("On questsaber.com, click the headset icon (top right), enter this code and press Pair.\n<color=#8A8A8A>Expires in ") + countdown +
               "</color>";
    } else if (s.pairingRequesting) {
        hint = "Getting a code...";
    }
    if (!s.pairingError.empty())
        hint += (hint.empty() ? "" : "\n") + std::string("<color=#FF8080>") + Escape(s.pairingError) + "</color>";

    std::string restart = s.pendingModChanges > 0 ? "Restart Beat Saber to apply " + std::to_string(s.pendingModChanges) +
                                                        (s.pendingModChanges == 1 ? " mod change." : " mod changes.")
                                                  : "";

    // a few lines, newest first
    constexpr size_t MaxActivity = 3;
    std::string activity;
    size_t activityLines = 0;
    for (auto const& item : s.activity) {
        if (activityLines == MaxActivity)
            break;
        if (activityLines++)
            activity += "\n";
        if (item.running)
            activity += "<color=#FFE080>Running</color>  " + Escape(Short(item.title));
        else if (item.ok)
            activity += "<color=#7CFC8A>Done</color>  " + Escape(Short(item.title)) + "  <color=#8A8A8A>" + Ago(item.time) + "</color>";
        else
            activity += "<color=#FF8080>Failed</color>  " + Escape(Short(item.title)) + "  <color=#8A8A8A>" + Ago(item.time) + "</color>";
    }

    std::string render = status + accounts + explain + code + hint + restart + activity + (confirming ? "1" : "0") +
                         std::to_string(s.linked) + std::to_string(s.enabled) + std::to_string(s.pairingActive) + std::to_string(s.pairingRequesting);
    if (render == lastRender)
        return;
    lastRender = render;
    layoutDirty = true;

    SetText(statusText, status);
    SetText(accountsText, accounts);
    Show(accountsText, !accounts.empty());
    SetText(explainText, explain);
    Show(explainText, !explain.empty());
    SetText(codeText, code);
    Show(codeText, !code.empty());
    SetText(codeHintText, hint);
    Show(codeHintText, !hint.empty());
    SetText(restartText, restart);
    Show(restartText, !restart.empty());
    SetText(activityText, activity);
    SetSize(activityText, Width, 3.8f * static_cast<float>(std::max<size_t>(activityLines, 1)));
    Show(activityText, !activity.empty());
    Show(activityHeading, !activity.empty());

    bool canPair = s.enabled && !s.pairingActive && !s.pairingRequesting;
    BSML::Lite::SetButtonText(codeButton, s.linked ? "Link another account" : "Get link code");
    Show(codeButton, canPair);
    Show(cancelButton, s.pairingActive);
    Show(resetButton, s.enabled && s.linked && !s.pairingActive);
    BSML::Lite::SetButtonText(resetButton, confirming ? "Press again" : "Unlink");

    // rows were shown or hidden: rebuild and update the scroll height
    if (layoutDirty && scrollContent) {
        layoutDirty = false;
        if (auto rect = il2cpp_utils::try_cast<UnityEngine::RectTransform>(scrollContent).value_or(nullptr))
            UnityEngine::UI::LayoutRebuilder::ForceRebuildLayoutImmediate(rect);
        if (auto content = scrollContent->GetComponentInParent<BSML::ScrollViewContent*>())
            content->dirty = true;
        if (scrollView)
            scrollView->ContentSizeUpdated();
        static bool logged = false;
        if (!logged && scrollView) {
            logged = true;
            auto viewRect = get_transform()->GetComponent<UnityEngine::RectTransform*>()->get_rect();
            auto scrollRect = scrollView->get_transform()->GetComponent<UnityEngine::RectTransform*>()->get_rect();
            auto contentRect = scrollContent->GetComponent<UnityEngine::RectTransform*>()->get_rect();
            LOG_DEBUG("Remote screen layout: view {}x{}, scroll {}x{}, content {}x{}", viewRect.get_width(), viewRect.get_height(),
                      scrollRect.get_width(), scrollRect.get_height(), contentRect.get_width(), contentRect.get_height());
        }
    }
}
