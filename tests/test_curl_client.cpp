#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include "core/curl_client.hpp"
#include "core/soundcloud_parse.hpp"
#include "http_server.hpp"

using namespace beatdown;
using Catch::Matchers::ContainsSubstring;

static bool local_only(string_view url) { return url.starts_with("http://127.0.0.1:") && url.find("forbidden") == string_view::npos; }

static string reply(const string& status, const string& body, const string& header = "") {
    return "HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: " + to_string(body.size()) + "\r\n" + header + "\r\n" + body;
}

struct Setup {
    vector<string> paths;   // written by the server's thread, read once get() has returned
    atomic<bool> cancel{false};
    function<string(const string&)> answer;
    HttpServer server{[this](const string& path) { paths.push_back(path); return answer(path); }};
    CurlClient http{cancel, local_only};
};

TEST_CASE("CurlClient returns the body and status of a plain reply") {
    Setup setup;
    const string binary("a\0b", 3);
    setup.answer = [&](const string& path) { return path == "/x?a=1" ? reply("200 OK", binary) : reply("404 Not Found", "{}"); };
    HttpResponse found = setup.http.get(setup.server.url("/x?a=1"), 100);
    INFO(found.error);
    REQUIRE(found.ok());
    REQUIRE(found.body == binary);
    REQUIRE(found.final_url == setup.server.url("/x?a=1"));
    HttpResponse missing = setup.http.get(setup.server.url("/y"), 100);
    REQUIRE(missing.status == 404);
    REQUIRE(missing.error.empty());
    REQUIRE(setup.paths.size() == 2);
}

TEST_CASE("CurlClient follows allowed redirects and never requests a refused one") {
    Setup setup;
    setup.answer = [&](const string& path) {
        if (path == "/start") return reply("302 Found", "", "Location: /end\r\n");
        if (path == "/bad") return reply("302 Found", "", "Location: /forbidden\r\n");
        if (path == "/file") return reply("302 Found", "", "Location: file:///etc/hosts\r\n");
        if (path == "/loop") return reply("302 Found", "", "Location: /loop\r\n");
        return reply("200 OK", "end");
    };
    HttpResponse end = setup.http.get(setup.server.url("/start"), 100);
    REQUIRE(end.body == "end");
    REQUIRE(end.final_url == setup.server.url("/end"));

    setup.paths.clear();
    for (const char* path : {"/bad", "/file"}) {
        HttpResponse refused = setup.http.get(setup.server.url(path), 100);
        REQUIRE_FALSE(refused.ok());
        REQUIRE_THAT(refused.error, ContainsSubstring("another site"));
    }
    REQUIRE(setup.paths == vector<string>{"/bad", "/file"});
    REQUIRE_THAT(setup.http.get(setup.server.url("/loop"), 100).error, ContainsSubstring("too many redirects"));
}

TEST_CASE("CurlClient refuses a body over the limit and one that is cut short") {
    Setup setup;
    setup.answer = [&](const string& path) {
        return path == "/big" ? reply("200 OK", string(101, 'x')) : string("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 50\r\n\r\nshort");
    };
    HttpResponse big = setup.http.get(setup.server.url("/big"), 100);
    REQUIRE_FALSE(big.ok());
    REQUIRE_THAT(big.error, ContainsSubstring("too long"));
    HttpResponse cut = setup.http.get(setup.server.url("/cut"), 100);
    REQUIRE_FALSE(cut.ok());
    REQUIRE_FALSE(cut.error.empty());
}

TEST_CASE("CurlClient tries again after a hiccup, but not after a refusal") {
    Setup setup;
    setup.answer = [&](const string& path) {
        if (path == "/refused") return reply("403 Forbidden", "");
        return setup.paths.size() == 1 ? string() : setup.paths.size() == 2 ? reply("503 Service Unavailable", "") : reply("200 OK", "fine");
    };
    REQUIRE(setup.http.get(setup.server.url("/x"), 100).body == "fine");
    REQUIRE(setup.paths.size() == 3);
    REQUIRE(setup.http.get(setup.server.url("/refused"), 100).status == 403);
    REQUIRE(setup.paths.size() == 4);
}

TEST_CASE("CurlClient stops when cancelled") {
    Setup setup;
    setup.answer = [&](const string&) {
        setup.cancel = true;
        for (int waited = 0; waited < 20; ++waited) sleep_for(chrono::milliseconds(100));
        return string();
    };
    const auto start = chrono::steady_clock::now();
    HttpResponse response = setup.http.get(setup.server.url("/slow"), 100);
    REQUIRE(response.error == "cancelled");
    REQUIRE(setup.paths.size() == 1);
    REQUIRE(chrono::steady_clock::now() - start < chrono::milliseconds(1900));
}

TEST_CASE("CurlClient opens nothing the rule refuses") {
    atomic<bool> cancel{false};
    CurlClient http(cancel, is_soundcloud_url);
    REQUIRE_FALSE(http.get("https://example.com/", 100).ok());
    REQUIRE_FALSE(http.get("http://soundcloud.com/", 100).ok());
}
