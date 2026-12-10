#pragma once
#include "config-utils/shared/config-utils.hpp"

DECLARE_CONFIG(ModConfig) {
    CONFIG_VALUE(ModelType, int, "Model Type", 0, "Last opened tab: 0 = Sabers, 1 = Notes, 2 = Walls");
    CONFIG_VALUE(SortOrder, std::string, "Sort Order", "Newest", "How models are sorted");
    CONFIG_VALUE(SearchQuery, std::string, "Search Query", "", "Last search in the model browser");
    CONFIG_VALUE(RemoteEnabled, bool, "Remote Enabled", true, "Receive installs sent from questsaber.com");
    CONFIG_VALUE(AllowRemoteMods, bool, "Allow Remote Mod Installs", true, "Allow the remote to install and remove mods (.qmod)");
    CONFIG_VALUE(ShowNotifications, bool, "Show Remote Notifications", true, "Show a short message in the menu after remote installs");
};
