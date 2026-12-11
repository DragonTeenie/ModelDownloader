#pragma once

// HTTPS client for all remote downloads. Every redirect hop is checked against the host allowlist.
// Blocking: background threads only.

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace QuestSaber::Remote::Http {

    constexpr std::string_view ApiBase = "https://questsaber.com/assets/php/api/";

    std::string const& UserAgent();

    struct Response {
        long status = 0;
        int curlCode = 0;
        std::string body;
        std::string etag;
        std::string error;  // user facing, set when the request failed before a status
        bool hostRefused = false;

        bool Ok() const { return curlCode == 0 && !hostRefused && status >= 200 && status < 300; }
        bool Retryable() const;
    };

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
        std::function<void(float)> progress;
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
        std::string fileName;
        std::string error;     // user facing when !ok
    };

    DownloadResult Download(std::string const& url, std::string const& path, DownloadOptions const& options = {});

    int64_t SteadyNow();

    // Loads Android's CA and turns verification on.
    void ApplyTls(void* curl);

    bool VerifyingCertificates();
}
