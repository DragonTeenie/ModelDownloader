#pragma once

#include <functional>
#include <string>
#include <vector>

namespace WebUtils {

    struct Response {
        long httpCode = 0;
        int curlCode = 0;  // CURLcode, 0 = OK
        std::string body;
        std::string etag;
        bool Ok() const { return curlCode == 0 && httpCode >= 200 && httpCode < 300; }
    };

    /// Blocking GET. Call from a background thread only.
    Response Get(std::string const& url, std::vector<std::string> const& extraHeaders = {}, long timeoutSeconds = 20);

    struct FileResult {
        long httpCode = 0;
        int curlCode = 0;
        bool writeFailed = false;
        bool Ok() const { return curlCode == 0 && !writeFailed && httpCode >= 200 && httpCode < 300; }
    };

    /// Blocking download straight to `path` (follows redirects). Progress is 0..100.
    /// Call from a background thread only.
    FileResult DownloadToFile(std::string const& url, std::string const& path, std::function<void(float)> const& progress,
                              long timeoutSeconds = 300);

    /// True for curl errors that mean "could not reach the server".
    bool IsConnectionError(int curlCode);

    /// Runs `task` on a detached background thread, catching exceptions.
    void RunAsync(std::function<void()> task);

    std::string const& UserAgent();
}
