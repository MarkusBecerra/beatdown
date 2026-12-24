#pragma once
#include <cstddef>
#include "core/std_names.hpp"

namespace beatdown {

struct HttpResponse {
    int status = 0;      // 0 when no response arrived at all; `error` then says why
    string body;
    string final_url;    // where the request ended up after redirects
    string error;        // never holds the URL: SoundCloud's carry signatures and access tokens
    bool ok() const { return error.empty() && status == 200; }
};

// The one thing the SoundCloud code needs from the network. An interface so that code can be
// tested against canned responses, with no network at all.
class HttpClient {
public:
    virtual ~HttpClient() = default;
    // Follows redirects, but only to hosts is_soundcloud_url() accepts (soundcloud_parse.hpp). A body longer than `max_bytes` is an error, not a truncated success.
    virtual HttpResponse get(const string& url, size_t max_bytes) = 0;
};

}  // namespace beatdown
