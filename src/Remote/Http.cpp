#include "Remote/Http.hpp"

#include "CustomLogger.hpp"
#include "Remote/Protocol.hpp"
#include "Remote/Safety.hpp"

#include "libcurl/shared/curl.h"
#include "libcurl/shared/easy.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>

#ifndef GAME_VERSION
#define GAME_VERSION "1.40.8"
#endif

namespace fs = std::filesystem;

namespace QuestSaber::Remote::Http {

    std::string const& UserAgent() {
        static const std::string agent = "ModelDownloader/" VERSION " (Quest; BS " GAME_VERSION ")";
        return agent;
    }

    int64_t SteadyNow() {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    bool Response::Retryable() const {
        if (hostRefused)
            return false;
        if (curlCode != 0)
            return true;
        return status >= 500 || status == 429 || status == 408 || status == 0;
    }

    namespace {
        constexpr int MaxRedirects = 5;

        // ---- CA store ------------------------------------------------------------
        // Quest's libcurl has no CA bundle, so load Android's PEM roots
        // into one blob for curl.
        std::once_flag caOnce;
        std::string caBlob;

        void LoadCaStore() {
            for (auto dir : {"/apex/com.android.conscrypt/cacerts", "/system/etc/security/cacerts"}) {
                std::error_code ec;
                fs::directory_iterator it(dir, ec);
                if (ec)
                    continue;
                size_t count = 0;
                for (auto const& entry : it) {
                    std::ifstream in(entry.path(), std::ios::binary);
                    if (!in)
                        continue;
                    std::string pem((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                    if (pem.find("-----BEGIN CERTIFICATE-----") == std::string::npos)
                        continue;
                    caBlob += pem;
                    caBlob += '\n';
                    count++;
                }
                if (count > 0) {
                    LOG_INFO("Loaded {} trusted certificates", count);
                    return;
                }
            }
            LOG_ERROR("No system CA store found: HTTPS certificates cannot be verified");
        }

        void ApplyTls(CURL* curl) {
            std::call_once(caOnce, LoadCaStore);
            bool verify = false;
            if (!caBlob.empty()) {
                curl_blob blob{caBlob.data(), caBlob.size(), CURL_BLOB_NOCOPY};
                verify = curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob) == CURLE_OK;
            }
            curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, verify ? 1L : 0L);
            curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, verify ? 2L : 0L);
        }

        void BaseOptions(CURL* curl) {
            curl_easy_setopt(curl, CURLOPT_USERAGENT, UserAgent().c_str());
            curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);  // redirects are followed by hand, host by host
            curl_easy_setopt(curl, CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
            curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
            curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
            ApplyTls(curl);
        }

        size_t AppendString(void* data, size_t size, size_t n, std::string* out) {
            size_t length = size * n;
            if (out->size() + length > 8 * 1024 * 1024)
                return 0;  // no API answer is this large
            out->append(static_cast<char*>(data), length);
            return length;
        }

        struct HeaderSink {
            std::string etag;
            std::string disposition;
            std::string location;
            void Reset() {
                etag.clear();
                disposition.clear();
                location.clear();
            }
        };

        std::string_view TrimView(std::string_view v) {
            while (!v.empty() && (v.front() == ' ' || v.front() == '\t'))
                v.remove_prefix(1);
            while (!v.empty() && (v.back() == ' ' || v.back() == '\r' || v.back() == '\n'))
                v.remove_suffix(1);
            return v;
        }

        bool HeaderIs(std::string_view line, std::string_view name) {
            if (line.size() <= name.size() || line[name.size()] != ':')
                return false;
            for (size_t i = 0; i < name.size(); i++) {
                if (std::tolower(static_cast<unsigned char>(line[i])) != name[i])
                    return false;
            }
            return true;
        }

        size_t ReadHeader(char* buffer, size_t size, size_t n, HeaderSink* sink) {
            size_t length = size * n;
            std::string_view line(buffer, length);
            if (line.starts_with("HTTP/"))
                sink->Reset();  // a new response (after a 100 Continue)
            else if (HeaderIs(line, "etag"))
                sink->etag = std::string(TrimView(line.substr(5)));
            else if (HeaderIs(line, "content-disposition"))
                sink->disposition = std::string(TrimView(line.substr(20)));
            else if (HeaderIs(line, "location"))
                sink->location = std::string(TrimView(line.substr(9)));
            return length;
        }

        std::string HostOf(std::string const& url) { return HttpsHost(url).value_or("?"); }

        std::string CurlError(int code, std::string const& url) {
            switch (code) {
                case CURLE_COULDNT_RESOLVE_HOST:
                case CURLE_COULDNT_RESOLVE_PROXY:
                case CURLE_COULDNT_CONNECT:
                    return "No internet connection (could not reach " + HostOf(url) + ").";
                case CURLE_OPERATION_TIMEDOUT:
                    return "The connection to " + HostOf(url) + " timed out.";
                case CURLE_PEER_FAILED_VERIFICATION:
                case CURLE_SSL_CACERT_BADFILE:
                    return "The secure connection to " + HostOf(url) + " could not be verified.";
                case CURLE_SSL_CONNECT_ERROR:
                    return "Could not open a secure connection to " + HostOf(url) + ".";
                case CURLE_UNSUPPORTED_PROTOCOL:
                    return "Only https:// links are allowed.";
                default:
                    return "Network error (" + std::string(curl_easy_strerror(static_cast<CURLcode>(code))) + ").";
            }
        }

        std::optional<std::string> NextHop(CURL* curl, long status, HeaderSink const& sink, std::string const& current) {
            if (status < 300 || status >= 400)
                return std::nullopt;
            // download_model.php sends Locations with raw spaces, which curl refuses
            char* location = nullptr;
            curl_easy_getinfo(curl, CURLINFO_REDIRECT_URL, &location);
            if (location && *location)
                return EscapeUrl(location);
            if (!sink.location.empty())
                return ResolveRedirect(current, EscapeUrl(sink.location));
            return std::nullopt;
        }
    }

    // ---- Client -------------------------------------------------------------------

    Client::Client() { curl = curl_easy_init(); }

    Client::~Client() {
        if (curl)
            curl_easy_cleanup(static_cast<CURL*>(curl));
    }

    Response Client::Perform(std::string const& firstUrl, std::string const* body, char const* contentType, std::vector<std::string> const& headers) {
        Response response;
        CURL* handle = static_cast<CURL*>(curl);
        if (!handle) {
            response.curlCode = CURLE_FAILED_INIT;
            response.error = "Could not start a network request.";
            return response;
        }
        std::string url = firstUrl;
        for (int hop = 0; hop <= MaxRedirects; hop++) {
            if (!IsUrlAllowed(url)) {
                response.hostRefused = true;
                response.error = "host not allowed (" + HostOf(url) + ")";
                return response;
            }
            curl_easy_reset(handle);  // keeps the connection cache: keep-alive survives
            BaseOptions(handle);
            curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
            curl_easy_setopt(handle, CURLOPT_TIMEOUT, 30L);
            curl_slist* list = curl_slist_append(nullptr, "Accept: application/json");
            if (body && hop == 0) {
                list = curl_slist_append(list, (std::string("Content-Type: ") + contentType).c_str());
                curl_easy_setopt(handle, CURLOPT_POST, 1L);
                curl_easy_setopt(handle, CURLOPT_POSTFIELDS, body->c_str());
                curl_easy_setopt(handle, CURLOPT_POSTFIELDSIZE, static_cast<long>(body->size()));
            }
            for (auto const& h : headers)
                list = curl_slist_append(list, h.c_str());
            curl_easy_setopt(handle, CURLOPT_HTTPHEADER, list);
            response.body.clear();
            HeaderSink sink;
            curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, AppendString);
            curl_easy_setopt(handle, CURLOPT_WRITEDATA, &response.body);
            curl_easy_setopt(handle, CURLOPT_HEADERFUNCTION, ReadHeader);
            curl_easy_setopt(handle, CURLOPT_HEADERDATA, &sink);

            auto res = curl_easy_perform(handle);
            curl_slist_free_all(list);
            response.curlCode = res;
            response.status = 0;
            curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &response.status);
            response.etag = sink.etag;
            if (res != CURLE_OK) {
                response.error = CurlError(res, url);
                return response;
            }
            auto next = NextHop(handle, response.status, sink, url);
            if (!next)
                return response;
            url = *next;
            body = nullptr;  // like browsers: a redirected POST becomes a GET
        }
        response.error = "Too many redirects.";
        response.status = 0;
        response.curlCode = CURLE_TOO_MANY_REDIRECTS;
        return response;
    }

    Response Client::Get(std::string const& url, std::vector<std::string> const& headers) { return Perform(url, nullptr, nullptr, headers); }

    Response Client::PostForm(std::string const& url, std::vector<std::pair<std::string, std::string>> const& fields) {
        std::string body;
        for (auto const& [k, v] : fields) {
            if (!body.empty())
                body += '&';
            body += FormEncode(k) + "=" + FormEncode(v);
        }
        return Perform(url, &body, "application/x-www-form-urlencoded", {});
    }

    Response Client::PostJson(std::string const& url, std::string const& json) { return Perform(url, &json, "application/json", {}); }

    // ---- Downloads ------------------------------------------------------------------

    namespace {
        struct DownloadState {
            FILE* file = nullptr;
            uint64_t written = 0;
            uint64_t maxBytes = 0;
            bool tooLarge = false;
            bool writeFailed = false;
            bool timedOut = false;
            DownloadOptions const* options = nullptr;
            int lastProgress = -1;
        };

        size_t WriteToFile(void* data, size_t size, size_t n, DownloadState* state) {
            size_t length = size * n;
            if (state->written + length > state->maxBytes) {
                state->tooLarge = true;
                return 0;
            }
            if (std::fwrite(data, 1, length, state->file) != length) {
                state->writeFailed = true;
                return 0;
            }
            state->written += length;
            return length;
        }

        int OnProgress(void* p, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t) {
            auto* state = static_cast<DownloadState*>(p);
            auto const& options = *state->options;
            if (options.cancelled && options.cancelled())
                return 1;
            if (options.deadline > 0 && SteadyNow() > options.deadline) {
                state->timedOut = true;
                return 1;
            }
            if (total > 0 && static_cast<uint64_t>(total) > state->maxBytes) {
                state->tooLarge = true;  // Content-Length already says it is too big
                return 1;
            }
            if (options.progress && total > 0) {
                float percentage = static_cast<float>(now) / static_cast<float>(total) * 100.0f;
                int rounded = static_cast<int>(percentage);
                if (std::isfinite(percentage) && rounded != state->lastProgress) {
                    state->lastProgress = rounded;
                    options.progress(percentage);
                }
            }
            return 0;
        }
    }

    DownloadResult Download(std::string const& firstUrl, std::string const& path, DownloadOptions const& options) {
        DownloadResult result;
        CURL* curl = curl_easy_init();
        if (!curl) {
            result.error = "Could not start a network request.";
            return result;
        }
        std::string url = firstUrl;
        int hop = 0;
        for (;; hop++) {
            if (hop > MaxRedirects) {
                result.error = "Too many redirects.";
                break;
            }
            if (!IsUrlAllowed(url)) {
                result.hostRefused = true;
                result.error = "host not allowed (" + HostOf(url) + ")";
                break;
            }
            FILE* file = std::fopen(path.c_str(), "wb");
            if (!file) {
                result.writeFailed = true;
                result.error = "Could not write the file. Is the storage full?";
                break;
            }
            DownloadState state;
            state.file = file;
            state.maxBytes = options.maxBytes;
            state.options = &options;
            HeaderSink sink;

            curl_easy_reset(curl);
            BaseOptions(curl);
            curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
            curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, nullptr);  // raw bytes, so Content-Length can be checked
            // no total timeout for big files, but give up when stalled
            curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
            curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteToFile);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &state);
            curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, ReadHeader);
            curl_easy_setopt(curl, CURLOPT_HEADERDATA, &sink);
            curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, OnProgress);
            curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &state);

            auto res = curl_easy_perform(curl);
            bool closeFailed = std::fclose(file) != 0;
            result.curlCode = res;
            result.status = 0;
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &result.status);
            result.bytes = state.written;
            result.tooLarge = state.tooLarge;
            result.timedOut = state.timedOut;
            result.writeFailed = state.writeFailed || closeFailed;

            if (res == CURLE_OK && !result.writeFailed) {
                if (auto next = NextHop(curl, result.status, sink, url)) {
                    url = *next;
                    continue;
                }
            }
            if (result.tooLarge) {
                result.error = "The file is too large (over " + std::to_string(options.maxBytes / (1024 * 1024)) + " MB).";
            } else if (result.timedOut) {
                result.error = "The download took too long and was stopped.";
            } else if (result.writeFailed) {
                result.error = "Could not write the file. Is the storage full?";
            } else if (res == CURLE_ABORTED_BY_CALLBACK) {
                result.error = "The download was cancelled.";
            } else if (res != CURLE_OK) {
                result.error = CurlError(res, url);
                result.retryable = true;
            } else if (result.status != 200) {
                result.error = "The server answered HTTP " + std::to_string(result.status) + ".";
                result.retryable = result.status >= 500 || result.status == 429 || result.status == 408;
            } else if (state.written == 0) {
                result.error = "The download was empty.";
                result.retryable = true;
            } else {
                curl_off_t length = -1;
                curl_easy_getinfo(curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &length);
                // downloads aren't gzipped, so the sizes should match
                if (length > 0 && static_cast<uint64_t>(length) != state.written) {
                    result.error = "The download was incomplete.";
                    result.retryable = true;
                } else {
                    result.ok = true;
                    result.fileName = ParseContentDisposition(sink.disposition);
                }
            }
            if (!result.ok)
                LOG_ERROR("Download from {} failed: {}", HostOf(url), result.error);
            break;
        }
        curl_easy_cleanup(curl);
        return result;
    }

    bool VerifyingCertificates() {
        std::call_once(caOnce, LoadCaStore);
        return !caBlob.empty();
    }
}
