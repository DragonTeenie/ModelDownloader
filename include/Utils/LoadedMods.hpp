#pragma once

#include <initializer_list>
#include <string_view>

namespace LoadedMods {
    /// True when one of `ids` is loaded (matched on scotland2 id or "lib<id>.so",
    /// see ModelDownloader::ModMatches). `handle` receives the dlopen handle.
    bool Find(std::initializer_list<std::string_view> ids, void** handle = nullptr);
    /// Logs the loaded mod ids once (debug aid for detection problems).
    void LogLoadedOnce();
}
