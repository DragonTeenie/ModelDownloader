#include "Utils/WebUtils.hpp"

#include "CustomLogger.hpp"

#include "libcurl/shared/curl.h"
#include "libcurl/shared/easy.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <thread>

#ifndef GAME_VERSION
#define GAME_VERSION "1.40.8"
#endif

namespace WebUtils {

    std::string const& UserAgent() {
        static const std::string agent = "ModelDownloader/" VERSION " (Beat Saber " GAME_VERSION ")";
        return agent;
    }

    namespace {
        size_t WriteString(void* contents, size_t size, size_t nmemb, std::string* out) {
            size_t length = size * nmemb;
            try {
                out->append(static_cast<char*>(contents), length);
            } catch (std::bad_alloc const&) {
                LOG_CRITICAL("Failed to allocate string of size: {}", length);
                return 0;
            }
            return length;
        }

        size_t ReadHeader(char* buffer, size_t size, size_t nitems, std::string* etag) {
            size_t length = size * nitems;
            std::string_view line(buffer, length);
            constexpr std::string_view name = "etag:";
            if (line.size() > name.size()) {
                bool match = true;
                for (size_t i = 0; i < name.size() && match; i++)
                    match = std::tolower(static_cast<unsigned char>(line[i])) == name[i];
                if (match) {
                    auto value = line.substr(name.size());
                    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())))
                        value.remove_prefix(1);
                    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())))
                        value.remove_suffix(1);
                    *etag = std::string(value);
                }
            }
            return length;
        }

        struct FileSink {
            FILE* file;
            bool failed = false;
        };

        size_t WriteFile(void* contents, size_t size, size_t nmemb, FileSink* sink) {
            size_t length = size * nmemb;
            if (std::fwrite(contents, 1, length, sink->file) != length) {
                sink->failed = true;
                return 0;  // aborts the transfer with CURLE_WRITE_ERROR
            }
            return length;
        }

        struct ProgressData {
            std::function<void(float)> const* callback;
            int lastReported = -1;
        };

        int OnProgress(void* clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) {
            auto* data = static_cast<ProgressData*>(clientp);
            if (!data->callback || !*data->callback || dltotal <= 0)
                return 0;
            float percentage = static_cast<float>(dlnow) / static_cast<float>(dltotal) * 100.0f;
            if (!std::isfinite(percentage))
                return 0;
            int rounded = static_cast<int>(percentage);
            if (rounded != data->lastReported) {
                data->lastReported = rounded;
                (*data->callback)(percentage);
            }
            return 0;
        }

        void CommonOptions(CURL* curl, std::string const& url, long timeoutSeconds) {
            curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
            curl_easy_setopt(curl, CURLOPT_USERAGENT, UserAgent().c_str());
            curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
            curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeoutSeconds);
            curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
            // Quest's libcurl has no CA bundle (same fix as SongDownloader)
            curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        }
    }

    Response Get(std::string const& url, std::vector<std::string> const& extraHeaders, long timeoutSeconds) {
        Response response;
        CURL* curl = curl_easy_init();
        if (!curl) {
            response.curlCode = CURLE_FAILED_INIT;
            return response;
        }
        curl_slist* headers = curl_slist_append(nullptr, "Accept: application/json, */*");
        for (auto const& header : extraHeaders)
            headers = curl_slist_append(headers, header.c_str());
        CommonOptions(curl, url, timeoutSeconds);
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteString);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response.body);
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, ReadHeader);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, &response.etag);

        auto res = curl_easy_perform(curl);
        response.curlCode = res;
        if (res != CURLE_OK)
            LOG_ERROR("GET {} failed: {} ({})", url, curl_easy_strerror(res), static_cast<int>(res));
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response.httpCode);
        curl_slist_free_all(headers);
        curl_easy_cleanup(curl);
        return response;
    }

    FileResult DownloadToFile(std::string const& url, std::string const& path, std::function<void(float)> const& progress,
                              long timeoutSeconds) {
        FileResult result;
        FILE* file = std::fopen(path.c_str(), "wb");
        if (!file) {
            LOG_ERROR("Could not open {} for writing", path);
            result.writeFailed = true;
            return result;
        }
        CURL* curl = curl_easy_init();
        if (!curl) {
            std::fclose(file);
            result.curlCode = CURLE_FAILED_INIT;
            return result;
        }
        FileSink sink{file};
        ProgressData progressData{&progress};
        CommonOptions(curl, url, timeoutSeconds);
        curl_easy_setopt(curl, CURLOPT_FAILONERROR, 0L);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteFile);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, OnProgress);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &progressData);

        auto res = curl_easy_perform(curl);
        result.curlCode = res;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &result.httpCode);
        curl_easy_cleanup(curl);
        if (std::fclose(file) != 0)
            sink.failed = true;
        result.writeFailed = sink.failed;
        if (res != CURLE_OK)
            LOG_ERROR("Download {} failed: {} ({})", url, curl_easy_strerror(res), static_cast<int>(res));
        return result;
    }

    bool IsConnectionError(int code) {
        switch (code) {
            case CURLE_COULDNT_RESOLVE_PROXY:
            case CURLE_COULDNT_RESOLVE_HOST:
            case CURLE_COULDNT_CONNECT:
            case CURLE_OPERATION_TIMEDOUT:
            case CURLE_SSL_CONNECT_ERROR:
            case CURLE_SEND_ERROR:
            case CURLE_RECV_ERROR:
            case CURLE_GOT_NOTHING:
            case CURLE_PARTIAL_FILE:
                return true;
            default:
                return false;
        }
    }

    void RunAsync(std::function<void()> task) {
        std::thread([task = std::move(task)] {
            try {
                task();
            } catch (std::exception const& e) {
                LOG_ERROR("Background task failed: {}", e.what());
            } catch (...) {
                LOG_ERROR("Background task failed with an unknown error");
            }
        }).detach();
    }
}
