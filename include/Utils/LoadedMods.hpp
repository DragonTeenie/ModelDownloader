#pragma once

#include <initializer_list>
#include <string_view>

namespace LoadedMods {
    // Matches the scotland2 id or "lib<id>.so".
    bool Find(std::initializer_list<std::string_view> ids, void** handle = nullptr);
    void LogLoadedOnce();
}
