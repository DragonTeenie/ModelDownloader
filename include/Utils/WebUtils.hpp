#pragma once

#include <functional>
#include <string>
#include <vector>

namespace WebUtils {

    struct Response {
        long httpCode = 0;
        int curlCode = 0;
        std::string body;
        std::string etag;
        bool Ok() const { return curlCode == 0 && httpCode >= 200 && httpCode < 300; }
    };

    Response Get(std::string const& url, std::vector<std::string> const& extraHeaders = {}, long timeoutSeconds = 20);

    struct FileResult {
        long httpCode = 0;
        int curlCode = 0;
        bool writeFailed = false;
        bool Ok() const { return curlCode == 0 && !writeFailed && httpCode >= 200 && httpCode < 300; }
    };

    FileResult DownloadToFile(std::string const& url, std::string const& path, std::function<void(float)> const& progress,
                              long timeoutSeconds = 300);

    bool IsConnectionError(int curlCode);

    void RunAsync(std::function<void()> task);

    std::string const& UserAgent();
}
