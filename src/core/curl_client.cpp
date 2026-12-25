#include "core/curl_client.hpp"
#include <curl/curl.h>
#include "core/platform/platform.hpp"
#include "core/version.hpp"

namespace beatdown {

namespace {

constexpr int kAttempts = 3;
constexpr int kMaxRedirects = 5;
constexpr auto kRetryWait = chrono::milliseconds(500);

struct Body {
    string bytes;
    size_t limit;
    bool too_long = false;
};

size_t on_data(char* data, size_t /*item_size, always 1*/, size_t size, void* user) {
    auto& body = *static_cast<Body*>(user);
    if (size > body.limit - body.bytes.size()) { body.too_long = true; return CURL_WRITEFUNC_ERROR; }
    body.bytes.append(data, size);
    return size;
}

int on_progress(void* user, curl_off_t /*dltotal*/, curl_off_t /*dlnow*/, curl_off_t /*ultotal*/, curl_off_t /*ulnow*/) {
    return static_cast<const atomic<bool>*>(user)->load() ? 1 : 0;
}

bool worth_retrying(const HttpResponse& response) {
    return response.status == 0 || response.status == 500 || response.status == 502 || response.status == 503 || response.status == 504;
}

}  // namespace

CurlClient::CurlClient(const atomic<bool>& cancel, UrlRule allowed) : cancel_(cancel), allowed_(allowed) {
    static const CURLcode started = curl_global_init(CURL_GLOBAL_DEFAULT);   // once per process, and thread-safe this way
    if (started == CURLE_OK) curl_ = curl_easy_init();
}

CurlClient::~CurlClient() { curl_easy_cleanup(curl_); }

HttpResponse CurlClient::get(const string& url, size_t max_bytes) {
    HttpResponse response;
    for (int attempt = 1;; ++attempt) {
        string at = url;
        for (int hop = 0;; ++hop) {
            if (!allowed_(at)) return {0, "", "", hop == 0 ? "beatdown won't open that address" : "it redirected to another site"};
            response = get_once(at, max_bytes);
            if (response.status < 300 || response.status > 399) break;
            char* next = nullptr;
            curl_easy_getinfo(curl_, CURLINFO_REDIRECT_URL, &next);
            if (!next) break;
            if (hop == kMaxRedirects) return {0, "", "", "too many redirects"};
            at = next;
        }
        if (cancel_ || attempt == kAttempts || !worth_retrying(response)) return response;
        for (auto waited = chrono::milliseconds(0); waited < kRetryWait * attempt && !cancel_; waited += chrono::milliseconds(50))
            sleep_for(chrono::milliseconds(50));
    }
}

HttpResponse CurlClient::get_once(const string& url, size_t max_bytes) {
    if (!curl_) return {0, "", "", "the network library didn't start"};
    curl_easy_reset(curl_);   // keeps the open connections
    Body body{"", max_bytes};
    curl_easy_setopt(curl_, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl_, CURLOPT_PROTOCOLS_STR, "http,https");   // never file://; allowed_ decides about http
    curl_easy_setopt(curl_, CURLOPT_FOLLOWLOCATION, 0L);            // get() follows them, one checked hop at a time
    curl_easy_setopt(curl_, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl_, CURLOPT_USERAGENT, (string("Mozilla/5.0 (compatible; beatdown/") + version() + ")").c_str());
    curl_easy_setopt(curl_, CURLOPT_ACCEPT_ENCODING, "");           // whatever this build can unpack
    curl_easy_setopt(curl_, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl_, CURLOPT_LOW_SPEED_LIMIT, 1L);           // gives up after 30 s of silence
    curl_easy_setopt(curl_, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(curl_, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(curl_, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl_, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl_, CURLOPT_XFERINFOFUNCTION, on_progress);
    curl_easy_setopt(curl_, CURLOPT_XFERINFODATA, const_cast<atomic<bool>*>(&cancel_));
    // Certificates are checked against the system's own store: macOS's through NATIVE_CA, Windows'
    // by default, Linux's through the file it keeps them in. REVOKE_BEST_EFFORT is for Windows,
    // which otherwise refuses to connect when it can't reach the revocation server.
    curl_easy_setopt(curl_, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_NATIVE_CA | CURLSSLOPT_REVOKE_BEST_EFFORT));
    if (auto file = platform::ca_file()) curl_easy_setopt(curl_, CURLOPT_CAINFO, file->c_str());

    const CURLcode result = curl_easy_perform(curl_);
    HttpResponse response;
    if (result != CURLE_OK) {
        response.error = cancel_ ? "cancelled" : body.too_long ? "the reply is far too long" : curl_easy_strerror(result);
        return response;
    }
    long status = 0;
    curl_easy_getinfo(curl_, CURLINFO_RESPONSE_CODE, &status);
    response.status = static_cast<int>(status);
    response.body = std::move(body.bytes);
    response.final_url = url;
    return response;
}

}  // namespace beatdown
