#pragma once

// HTTPS client for the remote and for all model/song/mod downloads.
//  * https only; every host, including each redirect hop, must pass the allowlist
//  * certificates are verified against the headset's system CA store
//  * JSON calls: connect timeout 10 s, total 30 s, gzip, keep-alive per Client
//  * downloads: no total timeout, but abort when stalled for 30 s, on a size
//    cap, on cancel or on a deadline
// Blocking: call from background threads only.

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace QuestSaber::Remote::Http {

    constexpr std::string_view ApiBase = "https://questsaber.com/assets/php/api/";

    /// "ModelDownloader/<version> (Quest; BS 1.40.8)"
    std::string const& UserAgent();

    struct Response {
        long status = 0;
        int curlCode = 0;
        std::string body;
        std::string etag;
        std::string error;  // user facing, set when the request failed before a status
        bool hostRefused = false;

        bool Ok() const { return curlCode == 0 && !hostRefused && status >= 200 && status < 300; }
        /// Worth retrying: no connection, timeout, 5xx, 429.
        bool Retryable() const;
    };

    /// One connection-reusing client. Not thread safe: one per thread.
    class Client {
       public:
        Client();
        ~Client();
        Client(Client const&) = delete;
        Client& operator=(Client const&) = delete;

        Response Get(std::string const& url, std::vector<std::string> const& headers = {});
        Response PostForm(std::string const& url, std::vector<std::pair<std::string, std::string>> const& fields);
        Response PostJson(std::string const& url, std::string const& json);

       private:
        Response Perform(std::string const& url, std::string const* body, char const* contentType, std::vector<std::string> const& headers);
        void* curl = nullptr;
    };

    struct DownloadOptions {
        uint64_t maxBytes = 50ull * 1024 * 1024;
        std::function<void(float)> progress;  // 0..100
        std::function<bool()> cancelled;      // polled during the transfer
        int64_t deadline = 0;                 // steady-clock seconds (SteadyNow()), 0 = none
    };

    struct DownloadResult {
        bool ok = false;
        long status = 0;
        int curlCode = 0;
        bool retryable = false;
        bool hostRefused = false;
        bool tooLarge = false;
        bool timedOut = false;
        bool writeFailed = false;
        uint64_t bytes = 0;
        std::string fileName;  // from Content-Disposition, unsanitised
        std::string error;     // user facing when !ok
    };

    /// Downloads `url` into `path` (truncated first). The file is complete
    /// when ok; on failure the caller removes it.
    DownloadResult Download(std::string const& url, std::string const& path, DownloadOptions const& options = {});

    /// Seconds on a monotonic clock.
    int64_t SteadyNow();

    /// Whether certificates are being verified (false when no CA store was found).
    bool VerifyingCertificates();
}
