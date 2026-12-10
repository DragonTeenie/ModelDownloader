#pragma once

// Connects the Unity-free RemoteService to the game: scene/pause/focus hooks,
// the Remote settings menu, SongCore refresh and menu toasts. Main thread only.

#include "Remote/RemoteService.hpp"

#include <string>

namespace QuestSaber::Remote::Glue {
    /// Called from late_load: installs hooks, registers the settings menu and starts the service.
    void Install(std::string const& selfId, std::string const& version);

    /// Current settings from the mod config.
    Settings ConfigSettings();
    /// Writes changed settings back to the service.
    void ApplySettings();

    /// Game state as seen on the main thread.
    GameState CurrentGameState();
}
