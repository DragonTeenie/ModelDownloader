#pragma once

// Hooks the Unity-free RemoteService up to the game. Main thread only.

#include "Remote/RemoteService.hpp"

#include <string>

namespace QuestSaber::Remote::Glue {
    void Install(std::string const& selfId, std::string const& version);

    Settings ConfigSettings();
    void ApplySettings();

    GameState CurrentGameState();
}
