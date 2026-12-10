#include "_config.h"

#include "beatsaber-hook/shared/config/config-utils.hpp"
#include "beatsaber-hook/shared/utils/il2cpp-utils.hpp"
#include "bsml/shared/BSML.hpp"
#include "custom-types/shared/register.hpp"

#include "CustomLogger.hpp"
#include "ModConfig.hpp"
#include "Remote/RemoteGlue.hpp"
#include "Services/Services.hpp"
#include "UI/ModelFlowCoordinator.hpp"

modloader::ModInfo modInfo{MOD_ID, VERSION, VERSION_LONG};

MODELDOWNLOADER_EXPORT_FUNC void setup(CModInfo* info) {
    *info = modInfo.to_c();
    getModConfig().Init(modInfo);
    // the mod's own data folder holds the list cache (ETag + JSON)
    ModelDownloader::Services::SetCacheDir(getDataDir(modInfo) + "cache");
    LOG_INFO("Model Downloader {} set up", VERSION);
}

MODELDOWNLOADER_EXPORT_FUNC void late_load() {
    il2cpp_functions::Init();
    BSML::Init();
    custom_types::Register::AutoRegister();
    BSML::Register::RegisterMainMenu<ModelDownloader::ModelFlowCoordinator*>("QuestSaber Models", "Browse and install sabers, notes and walls from QuestSaber.com");
    QuestSaber::Remote::Glue::Install(MOD_ID, VERSION);
    LOG_INFO("Model Downloader loaded");
}
