#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include "core/decoder.hpp"
#include "core/soundcloud.hpp"
#include "fixtures.hpp"

using namespace beatdown;
using Catch::Matchers::ContainsSubstring;

static const string kOldId(32, 'a'), kNewId(32, 'b');
static const string kApi = "https://api-v2.soundcloud.com/", kCdn = "https://x.soundcloud.cloud/";
static const string kLink = "https://soundcloud.com/dj/edit";

static const atomic<bool> kGo{false};

// SoundCloud with one track on it, as canned responses. A test changes what it needs to.
struct FakeSoundcloud : HttpClient {
    map<string, HttpResponse> pages;
    string valid_id = kNewId;
    vector<string> requests;
    function<void()> on_get = [] {};

    void serve(const string& url, const string& body) { pages[url] = {200, body, url, ""}; }

    HttpResponse get(const string& url, size_t) override {
        requests.push_back(url);
        on_get();
        const size_t id = url.find("client_id=");
        if (url.starts_with(kApi) && (id == string::npos || url.substr(id + 10) != valid_id)) return {401, "", url, ""};
        auto found = pages.find(url.substr(0, url.starts_with(kApi) ? id - 1 : string::npos));
        return found == pages.end() ? HttpResponse{404, "{}", url, ""} : found->second;
    }

    explicit FakeSoundcloud(const vector<string>& pieces, double seconds = 3.0) {
        serve("https://soundcloud.com/", R"({"hydratable":"apiClient","data":{"id":")" + kNewId + "\"}}");
        serve(kApi + "resolve?url=" + url_encode(kLink), R"({"kind":"track","id":77,"title":"Edit","duration":)" + to_string(int(seconds * 1000)) +
              R"(,"user":{"username":"DJ"},"track_authorization":"t.k","media":{"transcodings":[{"url":")" + kApi +
              R"(media/1","preset":"aac_160k","snipped":false,"format":{"protocol":"hls"}}]}})");
        serve(kApi + "media/1?track_authorization=t.k", R"({"url":")" + kCdn + "list.m3u8\"}");
        string list = "#EXTM3U\n#EXT-X-MAP:URI=\"" + kCdn + "0\"\n";
        for (size_t index = 0; index < pieces.size(); ++index) {
            serve(kCdn + to_string(index), pieces[index]);
            if (index > 0) list += "#EXTINF:" + to_string(seconds / double(pieces.size() - 1)) + ",\n" + kCdn + to_string(index) + "\n";
        }
        serve(kCdn + "list.m3u8", list + "#EXT-X-ENDLIST\n");
    }
};

static const vector<string> kStubPieces{string("\0\0\0\x08""ftyp\0\0\0\x08moov", 16), string("\0\0\0\x08moof\0\0\0\x09mdat1", 17), string("\0\0\0\x08moof\0\0\0\x09mdat2", 17)};

TEST_CASE("a SoundCloud stream is saved as a file that decodes to the served audio, untouched") {
    TempDir dir;
    const FixtureSpec spec{.rate = 44100, .seconds = 3.0};
    const fs::path original = make_m4a(dir.path / "original.m4a", M4aCodec::Aac, spec);
    const vector<string> pieces = split_fragments(original);
    REQUIRE(pieces.size() > 2);
    FakeSoundcloud http(pieces);
    SoundcloudFetcher fetcher(http);
    string error;
    auto track = fetcher.resolve(kLink + "?si=1", Site::SoundCloud, kGo, error);
    INFO(error);
    REQUIRE(track);
    REQUIRE(track->tags.title == "Edit");
    REQUIRE(track->kbps == 160);

    REQUIRE(track->id == "77");

    REQUIRE(fetcher.fetch(*track, dir.path, "saved", kGo, error) == dir.path / "saved.m4a");
    const fs::path saved = dir.path / "saved.m4a";
    string joined;
    for (const string& piece : pieces) joined += piece;
    REQUIRE(read_file(saved) == joined);

    auto decoder = Decoder::open(saved, error);
    INFO(error);
    REQUIRE(decoder);
    vector<float> block(4096 * 2);
    int64_t frames = 0;
    double energy = 0;
    for (int64_t got; (got = decoder->read_float(block.data(), 4096)) > 0; frames += got)
        for (int64_t index = 0; index < got * 2; ++index) energy += double(block[index]) * block[index];
    REQUIRE(decoder->read_error().empty());
    REQUIRE(std::llabs(frames - 3 * 44100) <= 2048);
    REQUIRE(sqrt(energy / double(frames * 2)) > 0.3);   // a half-scale sine is 0.354
}

TEST_CASE("a refused client id is looked up again, then reported") {
    FakeSoundcloud http(kStubPieces);
    http.serve("https://soundcloud.com/", R"(<script src="https://a-v2.sndcdn.com/1.js"></script><script src="https://a-v2.sndcdn.com/2.js"></script>)");
    http.serve("https://a-v2.sndcdn.com/2.js", "nothing here");
    http.serve("https://a-v2.sndcdn.com/1.js", "client_id:\"" + kOldId + "\"");
    SoundcloudFetcher fetcher(http);
    string error;

    http.on_get = [&] { if (http.requests.size() > 3) http.serve("https://a-v2.sndcdn.com/1.js", "client_id:\"" + kNewId + "\""); };
    REQUIRE(fetcher.resolve(kLink, Site::SoundCloud, kGo, error));

    http.valid_id = "none";
    http.requests.clear();
    REQUIRE_FALSE(fetcher.resolve(kLink, Site::SoundCloud, kGo, error));
    REQUIRE_THAT(error, ContainsSubstring("401"));
    REQUIRE(std::count_if(http.requests.begin(), http.requests.end(), [](const string& url) { return url.starts_with(kApi); }) == 1);   // no second try with the id just refused
}

TEST_CASE("a client id from the page that is refused gives way to one from a script") {
    FakeSoundcloud http(kStubPieces);
    http.serve("https://soundcloud.com/", R"({"hydratable":"apiClient","data":{"id":")" + kOldId + R"("}}<script src="https://a-v2.sndcdn.com/1.js"></script>)");
    http.serve("https://a-v2.sndcdn.com/1.js", "client_id:\"" + kNewId + "\"");
    string error;
    REQUIRE(SoundcloudFetcher(http).resolve(kLink, Site::SoundCloud, kGo, error));
}

TEST_CASE("a short share link is followed, but only to a SoundCloud track") {
    FakeSoundcloud http(kStubPieces);
    SoundcloudFetcher fetcher(http);
    string error;
    http.pages["https://on.soundcloud.com/AbC"] = {200, "", kLink + "?utm_source=mobi", ""};
    REQUIRE(fetcher.resolve("on.soundcloud.com/AbC", Site::SoundCloud, kGo, error));
    http.pages["https://on.soundcloud.com/AbC"].final_url = "https://evil.com/dj/edit";
    REQUIRE_FALSE(fetcher.resolve("https://on.soundcloud.com/AbC", Site::SoundCloud, kGo, error));
}

TEST_CASE("resolve explains a missing track, a network failure and a changed site") {
    FakeSoundcloud http(kStubPieces);
    SoundcloudFetcher fetcher(http);
    string error;
    REQUIRE_FALSE(fetcher.resolve("https://soundcloud.com/dj/gone", Site::SoundCloud, kGo, error));
    REQUIRE_THAT(error, ContainsSubstring("no track at that link"));

    http.serve("https://soundcloud.com/", "<html></html>");
    REQUIRE_FALSE(SoundcloudFetcher(http).resolve(kLink, Site::SoundCloud, kGo, error));
    REQUIRE_THAT(error, ContainsSubstring("needs an update"));

    http.pages["https://soundcloud.com/"] = {0, "", "", "no connection"};
    REQUIRE_FALSE(SoundcloudFetcher(http).resolve(kLink, Site::SoundCloud, kGo, error));
    REQUIRE_THAT(error, ContainsSubstring("no connection"));
}

TEST_CASE("a failed or cancelled SoundCloud download leaves no file behind") {
    TempDir dir;
    const fs::path out = dir.path / "out.m4a";
    FakeSoundcloud http(kStubPieces);
    SoundcloudFetcher fetcher(http);
    string error;
    atomic<bool> cancel{false};
    auto track = fetcher.resolve(kLink, Site::SoundCloud, kGo, error);
    REQUIRE(track);

    SECTION("a piece is missing") { http.pages.erase(kCdn + "2"); }
    SECTION("a piece is cut short") { http.serve(kCdn + "2", kStubPieces[2].substr(0, 12)); }
    SECTION("an error page arrives in place of a piece") { http.serve(kCdn + "2", "<html>sorry</html>"); }
    SECTION("the playlist is shorter than the track") {
        string& list = http.pages[kCdn + "list.m3u8"].body;
        list.erase(list.find("#EXTINF"), list.find("#EXTINF", list.find("#EXTINF") + 1) - list.find("#EXTINF"));
    }
    SECTION("a piece redirects to another site") { http.pages[kCdn + "2"].final_url = "https://evil.com/2"; }
    SECTION("the network code throws") {
        http.on_get = [&] { if (http.requests.back() == kCdn + "2") throw runtime_error("boom"); };
        REQUIRE_THROWS(fetcher.fetch(*track, dir.path, out.stem().string(), cancel, error));
        REQUIRE(fs::is_empty(dir.path));
        http.on_get = [&] { cancel = true; };
    }
    SECTION("cancelled partway") { http.on_get = [&] { if (http.requests.back() == kCdn + "1") cancel = true; }; }
    REQUIRE_FALSE(fetcher.fetch(*track, dir.path, out.stem().string(), cancel, error));
    REQUIRE_FALSE(error.empty());
    REQUIRE(fs::is_empty(dir.path));
}

TEST_CASE("a SoundCloud download never replaces an existing file") {
    TempDir dir;
    const fs::path out = dir.path / "mine.m4a";
    write_bytes(out, "mine");
    FakeSoundcloud http(kStubPieces);
    SoundcloudFetcher fetcher(http);
    string error;
    atomic<bool> cancel{false};
    auto track = fetcher.resolve(kLink, Site::SoundCloud, kGo, error);
    REQUIRE(track);
    REQUIRE_FALSE(fetcher.fetch(*track, dir.path, out.stem().string(), cancel, error));
    REQUIRE(read_file(out) == "mine");
}

TEST_CASE("the artist's original is mentioned when signing in would get it") {
    FakeSoundcloud http(kStubPieces);
    string error;
    REQUIRE(SoundcloudFetcher(http).resolve(kLink, Site::SoundCloud, kGo, error)->hint.empty());
    string& reply = http.pages[kApi + "resolve?url=" + url_encode(kLink)].body;
    reply.insert(1, R"("downloadable":true,"has_downloads_left":true,)");
    REQUIRE_THAT(SoundcloudFetcher(http).resolve(kLink, Site::SoundCloud, kGo, error)->hint, ContainsSubstring("--cookies-from-browser"));
}
