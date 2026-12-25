#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include "core/soundcloud_parse.hpp"

using namespace beatdown;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

static string stream(const string& preset, const string& protocol = "hls", const string& snipped = "false") {
    return R"({"url":"https://api-v2.soundcloud.com/media/)" + preset + R"(","preset":")" + preset + R"(","snipped":)" + snipped +
           R"(,"format":{"protocol":")" + protocol + R"("}})";
}

static string track_json(const string& streams, const string& extra = "") {
    return R"json({"kind":"track","title":"Song (Edit)","duration":193089,"user":{"username":"DJ"},"track_authorization":"auth",)json" + extra +
           R"("media":{"transcodings":[)" + streams + "]}}";
}

TEST_CASE("canonical_track_link accepts the ways people paste a track link") {
    const string expected = "https://soundcloud.com/some-artist/some_track-1";
    for (const char* link : {"https://soundcloud.com/some-artist/some_track-1", "http://soundcloud.com/some-artist/some_track-1/",
                             "soundcloud.com/some-artist/some_track-1", "https://WWW.SoundCloud.com/some-artist/some_track-1",
                             "https://m.soundcloud.com/some-artist/some_track-1?si=abc&utm_source=clipboard",
                             "https://soundcloud.com/some-artist/some_track-1?in=x/sets/y#t=1:00"}) {
        CAPTURE(link);
        REQUIRE(canonical_track_link(link) == expected);
    }
    REQUIRE(canonical_track_link("https://soundcloud.com/a/b/s-AbC123?si=x") == "https://soundcloud.com/a/b/s-AbC123");
}

TEST_CASE("canonical_track_link refuses links that aren't one SoundCloud track") {
    for (const char* link : {"", "soundcloud.com", "https://soundcloud.com/artist", "https://soundcloud.com/artist/sets/an-ep",
                             "https://soundcloud.com/artist/likes", "https://soundcloud.com/charts/top", "https://soundcloud.com/a/b/c",
                             "https://youtube.com/a/b", "https://soundcloud.com.evil.com/a/b", "https://evil.com/soundcloud.com/a/b",
                             "https://soundcloud.com@evil.com/a/b", "https://soundcloud.com:99/a/b", "https://soundcloud.com/a/b c",
                             "https://soundcloud.com/a/..", "ftp://soundcloud.com/a/b"}) {
        CAPTURE(link);
        REQUIRE_FALSE(canonical_track_link(link));
    }
}

TEST_CASE("canonical_short_link accepts the phone app's share links and nothing else") {
    for (const char* link : {"on.soundcloud.com/AbC1", "https://on.soundcloud.com/AbC1", "on.soundcloud.com/AbC1/", "on.soundcloud.com/AbC1?u=https://evil.com/x"})
        REQUIRE(canonical_short_link(link) == "https://on.soundcloud.com/AbC1");
    for (const char* link : {"on.soundcloud.com", "on.soundcloud.com/a/b", "https://evil.com/on.soundcloud.com/a", "https://soundcloud.com/a"}) {
        CAPTURE(link);
        REQUIRE_FALSE(canonical_short_link(link));
    }
}

TEST_CASE("is_soundcloud_url only trusts https on SoundCloud's own hosts") {
    REQUIRE(is_soundcloud_url("https://playback.media-streaming.soundcloud.cloud/x/init.mp4?Policy=a_b~"));
    REQUIRE(is_soundcloud_url("https://a-v2.sndcdn.com/assets/1.js"));
    for (const char* url : {"http://api-v2.soundcloud.com/x", "https://notsoundcloud.com/x", "https://soundcloud.com.evil.com/x",
                            "https://evil.com/?soundcloud.com", "https://evil.com\\.soundcloud.com/", "https://u:p@soundcloud.com/x",
                            "file:///etc/passwd", "init.mp4", ""}) {
        CAPTURE(url);
        REQUIRE_FALSE(is_soundcloud_url(url));
    }
}

TEST_CASE("the client id is found in the page data or in a script") {
    const string id = "0123456789abcdefABCDEF0123456789";
    REQUIRE(client_id_from_page(R"([{"hydratable":"apiClient","data":{"id":")" + id + R"(","isExpiring":true}}])") == id);
    REQUIRE_FALSE(client_id_from_page(R"({"hydratable":"apiClient","data":{"id":"short"}})"));
    REQUIRE_FALSE(client_id_from_page("<html></html>"));
    REQUIRE(client_id_from_script("client_id:\"no\",x({client_application_id:1,client_id:\"" + id + "\"})") == id);
    REQUIRE_FALSE(client_id_from_script("client_id:\"0123"));
}

TEST_CASE("script_urls lists SoundCloud's scripts and nobody else's") {
    const vector<string> urls = script_urls(R"(<script src="https://cdn.cookielaw.org/a.js"></script><script>inline</script>)"
        R"(<script crossorigin src="https://a-v2.sndcdn.com/assets/1.js"></script><script src="https://a-v2.sndcdn.com/assets/2.js"></script><script src=")");
    REQUIRE(urls == vector<string>{"https://a-v2.sndcdn.com/assets/1.js", "https://a-v2.sndcdn.com/assets/2.js"});
}

TEST_CASE("parse_soundcloud_track picks the highest AAC bitrate, whatever the order") {
    string error;
    for (const string& streams : {stream("aac_96k") + "," + stream("aac_256k") + "," + stream("aac_160k") + "," + stream("abr_sq"),
                                  stream("abr_sq") + "," + stream("aac_256k") + "," + stream("aac_96k")}) {
        auto track = parse_soundcloud_track(track_json(streams), error);
        REQUIRE(track);
        REQUIRE(track->kbps == 256);
        REQUIRE(track->stream_url == "https://api-v2.soundcloud.com/media/aac_256k");
        REQUIRE_THAT(track->seconds, WithinAbs(193.089, 1e-9));
        REQUIRE(track->authorization == "auth");
    }
    REQUIRE(parse_soundcloud_track(track_json(stream("aac_96k")), error)->kbps == 96);
}

TEST_CASE("parse_soundcloud_track prefers the credited artist and falls back to the uploader") {
    string error;
    auto track = parse_soundcloud_track(track_json(stream("aac_160k"), R"("genre":"","publisher_metadata":{"artist":" A\nB "},)"), error);
    REQUIRE(track);
    REQUIRE(track->tags.title == "Song (Edit)");
    REQUIRE(track->tags.artist == "A B");
    REQUIRE_FALSE(track->tags.genre);
    REQUIRE(parse_soundcloud_track(track_json(stream("aac_160k"), R"("publisher_metadata":null,)"), error)->tags.artist == "DJ");
}

TEST_CASE("parse_soundcloud_track reads the artist out of an Artist - Title title") {
    string error;
    auto tags = [&](string title, const string& artist) {
        string json = track_json(stream("aac_160k"), R"("publisher_metadata":{"artist":")" + artist + "\"},");
        json.replace(json.find("Song (Edit)"), 11, title);
        return parse_soundcloud_track(json, error)->tags;
    };
    REQUIRE(tags("Drake - Hotline (DJ Edit)", "").artist == "Drake");
    REQUIRE(tags("Drake - Hotline (DJ Edit)", "").title == "Hotline (DJ Edit)");
    REQUIRE(tags("Drake - Hotline", "Drake").title == "Hotline");
    REQUIRE(tags("Drake - Hotline", "Drake x DJ").title == "Drake - Hotline");
    REQUIRE(tags(" - Hotline", "").artist == "DJ");
    REQUIRE(tags("a\\u001b]0;x\\u0007\\u009bb", "").title->find_first_of("\x1b\x07\x9b") == string::npos);
}

TEST_CASE("parse_soundcloud_track says why a track can't be saved") {
    auto reason = [](const string& json) {
        string error;
        REQUIRE_FALSE(parse_soundcloud_track(json, error));
        return error;
    };
    REQUIRE_THAT(reason(track_json(stream("aac_160k", "ctr-encrypted-hls") + "," + stream("aac_160k", "cbc-encrypted-hls"))), ContainsSubstring("copy-protected"));
    REQUIRE_THAT(reason(track_json(stream("aac_160k", "hls", "true") + "," + stream("mp3_1_0", "progressive", "true"))), ContainsSubstring("preview"));
    REQUIRE_THAT(reason(track_json("", R"("policy":"BLOCK",)")), ContainsSubstring("country"));
    REQUIRE_THAT(reason(track_json(stream("abr_sq"))), ContainsSubstring("no stream"));
    REQUIRE_THAT(reason(R"({"kind":"playlist"})"), ContainsSubstring("playlist"));
}

TEST_CASE("parse_soundcloud_track survives replies of the wrong shape") {
    string error;
    for (const char* json : {"", "{", "[]", "null", "{\"kind\":7}", R"({"kind":"track"})", R"({"kind":"track","media":[]})",
                             R"({"kind":"track","media":{"transcodings":[null,1,{"format":"x","preset":[],"url":{}}]}})",
                             R"({"kind":"track","media":{"transcodings":[{"format":{"protocol":"hls"},"preset":"aac_99999999999999k","url":"https://soundcloud.com/x"}]}})",
                             R"({"kind":"track","duration":1000,"media":{"transcodings":[{"format":{"protocol":"hls"},"preset":"aac_160k","url":"https://evil.com/x"}]}})",
                             R"({"kind":"track","duration":"long","media":{"transcodings":[{"format":{"protocol":"hls"},"preset":"aac_160k","url":"https://soundcloud.com/x"}]}})"}) {
        CAPTURE(json);
        error.clear();
        REQUIRE_FALSE(parse_soundcloud_track(json, error));
        REQUIRE_FALSE(error.empty());
    }
}

static const string kInit = "#EXTM3U\r\n#EXT-X-MAP:URI=\"https://x.soundcloud.cloud/init.mp4?a=1\"\r\n";

TEST_CASE("parse_hls_playlist reads the header, the pieces and the length") {
    string error;
    auto playlist = parse_hls_playlist(kInit + "#EXT-X-KEY:METHOD=NONE\n#EXTINF:10.007800,\nhttps://x.soundcloud.cloud/0.m4s\n#EXTINF:3.5,\nhttps://x.soundcloud.cloud/1.m4s\n#EXT-X-ENDLIST", error);
    REQUIRE(playlist);
    REQUIRE(playlist->init_url == "https://x.soundcloud.cloud/init.mp4?a=1");
    REQUIRE(playlist->segment_urls == vector<string>{"https://x.soundcloud.cloud/0.m4s", "https://x.soundcloud.cloud/1.m4s"});
    REQUIRE_THAT(playlist->seconds, WithinAbs(13.5078, 1e-9));
}

TEST_CASE("parse_hls_playlist refuses encrypted, unfinished and foreign playlists") {
    string error;
    const string piece = "#EXTINF:10,\nhttps://x.soundcloud.cloud/0.m4s\n", end = "#EXT-X-ENDLIST\n";
    REQUIRE(parse_hls_playlist(kInit + piece + end, error));
    REQUIRE_FALSE(parse_hls_playlist(kInit + "#EXT-X-KEY:METHOD=SAMPLE-AES,URI=\"skd://x\"\n" + piece + end, error));
    REQUIRE_THAT(error, ContainsSubstring("copy-protected"));
    for (const string& text : {string(), string("<html>"), kInit + piece, kInit + end, "#EXTM3U\n" + piece + end,
                               kInit + "#EXTINF:10,\nhttps://evil.com/0.m4s\n" + end, kInit + "#EXTINF:10,\n/0.m4s\n" + end,
                               kInit + "#EXT-X-BYTERANGE:100@0\n" + piece + end,
                               "#EXTM3U\n#EXT-X-MAP:URI=\"https://x.soundcloud.cloud/init.mp4\",BYTERANGE=\"100@0\"\n" + piece + end}) {
        CAPTURE(text);
        REQUIRE_FALSE(parse_hls_playlist(text, error));
    }
}

TEST_CASE("has_mp4_boxes needs whole boxes of every required type") {
    const string moof("\0\0\0\x0cmoofabcd", 12), mdat("\0\0\0\x09mdatz", 9);
    REQUIRE(has_mp4_boxes(moof + mdat, {"moof", "mdat"}));
    REQUIRE_FALSE(has_mp4_boxes(moof, {"moof", "mdat"}));
    REQUIRE_FALSE(has_mp4_boxes(moof + mdat.substr(0, 8), {"moof"}));
    REQUIRE_FALSE(has_mp4_boxes(moof + string(2, '\0'), {"moof"}));
    REQUIRE_FALSE(has_mp4_boxes(string("\0\0\0\0moof", 8), {"moof"}));
    REQUIRE_FALSE(has_mp4_boxes("", {"moof"}));
}

TEST_CASE("url_encode escapes everything with a meaning in a URL") {
    REQUIRE(url_encode("https://a.b/c-d_e~f?g=h&i") == "https%3A%2F%2Fa.b%2Fc-d_e~f%3Fg%3Dh%26i");
    REQUIRE(url_encode("\xC3\xA9") == "%C3%A9");
}

TEST_CASE("parse_soundcloud_track keeps terminal escapes out of its error") {
    string error;
    REQUIRE_FALSE(parse_soundcloud_track(R"({"kind":"\u001b[2Jplaylist"})", error));
    REQUIRE(error.find('\x1b') == string::npos);
}
