#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include "core/link.hpp"
#include "core/unicode.hpp"

using namespace beatdown;
using Catch::Matchers::ContainsSubstring;

static string link_error(string_view url) {
    string error;
    INFO(url);
    REQUIRE_FALSE(parse_link(url, error));
    return error;
}

TEST_CASE("is_url recognises http and https in any case and nothing else") {
    REQUIRE(is_url("https://example.com/x"));
    REQUIRE(is_url("HTTP://example.com"));
    REQUIRE_FALSE(is_url("C:\\music"));
    REQUIRE_FALSE(is_url("httpstuff"));
    REQUIRE_FALSE(is_url("https:/one-slash"));
    REQUIRE_FALSE(is_url("ftp://example.com"));
    REQUIRE_FALSE(is_url(""));
}

TEST_CASE("parse_link accepts links to one YouTube track") {
    for (string_view url : {"https://www.youtube.com/watch?v=dQw4w9WgXcQ", "http://youtube.com/watch?v=dQw4w9WgXcQ",
                            "HTTPS://M.YouTube.com/watch?app=desktop&v=dQw4w9WgXcQ#t=10",
                            "https://music.youtube.com/watch?v=dQw4w9WgXcQ&list=RDAMVM", "https://youtu.be/dQw4w9WgXcQ?si=abc",
                            "https://www.youtube.com/shorts/dQw4w9WgXcQ/", "https://www.youtube.com/live/dQw4w9WgXcQ",
                            "https://www.youtube.com/embed/dQw4w9WgXcQ"}) {
        INFO(url);
        string error;
        REQUIRE(parse_link(url, error) == Site::YouTube);
    }
}

TEST_CASE("parse_link accepts links to one SoundCloud track") {
    for (string_view url : {"https://soundcloud.com/some-artist/some_track", "https://m.soundcloud.com/a/b?in=a/sets/c",
                            "https://www.soundcloud.com/artist/track/s-AbC123", "https://on.soundcloud.com/AbC123",
                            "https://soundcloud.com/artist/track#t=1:20"}) {
        INFO(url);
        string error;
        REQUIRE(parse_link(url, error) == Site::SoundCloud);
    }
}

TEST_CASE("parse_link says that playlists and profiles aren't supported yet") {
    for (string_view url : {"https://www.youtube.com/playlist?list=PL1", "https://www.youtube.com/watch?list=PL1",
                            "https://www.youtube.com/embed/videoseries?list=PL1", "https://soundcloud.com/artist/sets/album",
                            "https://soundcloud.com/artist/sets"})
        REQUIRE_THAT(link_error(url), ContainsSubstring("playlists and sets"));
    for (string_view url : {"https://www.youtube.com/@artist", "https://www.youtube.com/channel/UC1", "https://www.youtube.com/c/x/videos",
                            "https://soundcloud.com/artist", "https://soundcloud.com/artist/tracks", "https://soundcloud.com/artist/popular-tracks",
                            "https://soundcloud.com/artist/likes/"})
        REQUIRE_THAT(link_error(url), ContainsSubstring("channels and profiles"));
}

TEST_CASE("parse_link refuses pages that aren't tracks") {
    for (string_view url : {"https://www.youtube.com", "https://www.youtube.com/watch", "https://www.youtube.com/watch?v=",
                            "https://www.youtube.com/feed/trending", "https://youtu.be/", "https://soundcloud.com/", "https://soundcloud.com/discover/x",
                            "https://soundcloud.com/search/sounds", "https://soundcloud.com/you/library", "https://soundcloud.com/stations/x",
                            "https://soundcloud.com/charts/top", "https://soundcloud.com/artist/track/recommended", "https://on.soundcloud.com/a/b"})
        REQUIRE_THAT(link_error(url), ContainsSubstring("paste a link to one track"));
}

TEST_CASE("parse_link refuses other sites, including ones dressed up as a supported one") {
    for (string_view url : {"https://vimeo.com/1", "https://youtube.com.evil.com/watch?v=a", "https://evilyoutube.com/watch?v=a",
                            "https://youtube.com@evil.com/watch?v=a", "https://user:pass@youtube.com/watch?v=a", "https://youtube.com:8080/watch?v=a",
                            "https://evil.com/https://youtube.com/watch?v=a", "https://evil.com?youtube.com/watch?v=a", "https:///watch?v=a"})
        REQUIRE_THAT(link_error(url), ContainsSubstring("only YouTube and SoundCloud"));
}

TEST_CASE("parse_link refuses malformed links") {
    for (string_view url : {"https://evil.com\\@youtube.com/watch?v=a", "https://youtube.com/watch?v=a b", "https://youtube.com\t/watch?v=a",
                            "https://youtube.com/watch?v=a\n", "ftp://youtube.com/watch?v=a", "youtube.com/watch?v=a"})
        REQUIRE_THAT(link_error(url), ContainsSubstring("valid link"));
}

TEST_CASE("link_file_stem joins artist and title without repeating the artist") {
    REQUIRE(link_file_stem("Artist", "Song", "id") == "Artist - Song");
    REQUIRE(link_file_stem("Artist", "ARTIST - Song", "id") == "ARTIST - Song");
    REQUIRE(link_file_stem("Art", "Artist - Song", "id") == "Art - Artist - Song");
    REQUIRE(link_file_stem(nullopt, "Song", "id") == "Song");
    REQUIRE(link_file_stem("  ", "Song", "id") == "Song");
}

TEST_CASE("link_file_stem gives names that are valid on every OS") {
    REQUIRE(link_file_stem("AC/DC", "a\\b:c*d?e\"f<g>h|i", "id") == "AC_DC - a_b_c_d_e_f_g_h_i");
    REQUIRE(link_file_stem(nullopt, "a\r\n\t b\x1b[0m \xC2\x85 c", "id") == "a b [0m c");
    REQUIRE(link_file_stem(nullopt, " ..hidden.. ", "id") == "hidden");
    REQUIRE(link_file_stem(nullopt, "100% & 'more' $HOME", "id") == "100% & 'more' $HOME");
    REQUIRE(link_file_stem(nullopt, "CON", "id") == "_CON");
    REQUIRE(link_file_stem(nullopt, "nul.the end", "id") == "_nul.the end");
    REQUIRE(link_file_stem(nullopt, "Lpt9 .x", "id") == "_Lpt9 .x");
    REQUIRE(link_file_stem(nullopt, "Console", "id") == "Console");
    REQUIRE(link_file_stem(nullopt, "...", "id") == "id");
    REQUIRE(link_file_stem("Artist", "\n", "id") == "id");
    REQUIRE(link_file_stem(nullopt, "", "") == "track");
}

TEST_CASE("link_file_stem cuts long names between characters") {
    string e_acute = "\xC3\xA9";
    string title = "x";
    for (int count = 0; count < 200; ++count) title += e_acute;
    string stem = link_file_stem(nullopt, title, "id");
    REQUIRE(stem.size() == 179);   // the 180th byte is the first half of a character
    REQUIRE(sanitize_utf8(stem) == stem);
    REQUIRE(link_file_stem(nullopt, string(179, 'x') + " y", "id") == string(179, 'x'));
}
