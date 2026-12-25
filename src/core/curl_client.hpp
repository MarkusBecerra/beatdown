#pragma once
#include "core/http.hpp"
#include "core/std_names.hpp"

namespace beatdown {

// HttpClient over libcurl. One object keeps its connections open between requests, and is for one
// thread at a time. `cancel` stops a request that's under way.
class CurlClient : public HttpClient {
public:
    // Says whether a URL may be requested. Every redirect is put to it before it is followed.
    using UrlRule = bool (*)(string_view url);
    CurlClient(const atomic<bool>& cancel, UrlRule allowed);
    ~CurlClient() override;
    CurlClient(const CurlClient&) = delete;
    CurlClient& operator=(const CurlClient&) = delete;

    HttpResponse get(const string& url, size_t max_bytes) override;

private:
    HttpResponse get_once(const string& url, size_t max_bytes);

    const atomic<bool>& cancel_;
    UrlRule allowed_;
    void* curl_ = nullptr;   // CURL*, without making everyone include curl.h
};

}  // namespace beatdown
