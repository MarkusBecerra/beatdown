#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include "core/platform/platform.hpp"
#include "core/unicode.hpp"
#include "core/ytdlp_fetcher.hpp"
#include "fixtures.hpp"
#include "set_env.hpp"

using namespace beatdown;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::EndsWith;

namespace {

const string kUrl = "https://soundcloud.com/artist/track/s-SECRET";

// A fetcher on fake_yt_dlp, which answers with `info` and "downloads" a small .opus file.
struct Setup {
    TempDir temp_dir;
    fs::path args_log = temp_dir.path / "args.txt";
    fs::path work_dir = temp_dir.path / "work";
    fs::path music = temp_dir.path / path_from_utf8("100% $HOME m\xC3\xBCsic");
    ScopedEnv args_env{"FAKE_YT_DLP_ARGS", args_log};
    ScopedEnv info_env{"FAKE_YT_DLP_INFO", temp_dir.path / "info.txt"};
    ScopedEnv audio_env{"FAKE_YT_DLP_AUDIO", temp_dir.path / "audio.opus"};
    atomic<bool> cancel{false};
    string error;
    unique_ptr<Fetcher> fetcher;

    explicit Setup(string_view info = "", const string& cookies = "", bool aac_only = false) {
        fs::create_directories(work_dir);
        fs::create_directories(music);
        write_bytes(temp_dir.path / "info.txt", info);
        write_bytes(temp_dir.path / "audio.opus", "audio bytes");
        fetcher = make_ytdlp_fetcher(path_from_utf8(FAKE_YT_DLP), cookies, work_dir, aac_only);
    }
    optional<RemoteTrack> resolve(Site site = Site::SoundCloud) { return fetcher->resolve(kUrl, site, cancel, error); }
    optional<fs::path> fetch(const string& stem) {
        RemoteTrack track;
        track.url = kUrl;
        track.site = Site::SoundCloud;
        return fetcher->fetch(track, music, stem, cancel, error);
    }
};

Tags resolve_tags(string_view info) {
    Setup setup(info);
    auto track = setup.resolve();
    INFO(setup.error);
    REQUIRE(track);
    return track->tags;
}

}  // namespace

TEST_CASE("yt-dlp: resolve reads every field") {
    Setup setup("id=123\ntitle=x\ntrack=Song\nartist=Artist\nalbum=Album\ngenre=House\nrelease_date=20240131\n"
                "duration=61.5\nacodec=opus\nabr=127.6\nformat_id=251\nlive_status=not_live\n");
    auto track = setup.resolve(Site::YouTube);
    REQUIRE(track);
    REQUIRE(track->url == kUrl);
    REQUIRE(track->site == Site::YouTube);
    REQUIRE(track->id == "123");
    REQUIRE(track->tags.artist == "Artist");
    REQUIRE(track->tags.title == "Song");
    REQUIRE(track->tags.album == "Album");
    REQUIRE(track->tags.genre == "House");
    REQUIRE(track->tags.date == "2024-01-31");
    REQUIRE_FALSE(track->tags.comment);
    REQUIRE(track->seconds == 61.5);
    REQUIRE(track->codec == "opus");
    REQUIRE(track->kbps == 128);
    REQUIRE_FALSE(track->original);
    REQUIRE(fs::is_empty(setup.work_dir));
}

TEST_CASE("yt-dlp: resolve copes with missing and nonsensical fields") {
    Setup setup("id=123\nduration=nan\nabr=-5\nacodec=none\nrelease_year=soon\nformat_id=download\n");
    auto track = setup.resolve();
    REQUIRE(track);
    REQUIRE(track->tags.title == "123");
    REQUIRE_FALSE(track->tags.artist);
    REQUIRE_FALSE(track->tags.date);
    REQUIRE(track->seconds == 0.0);
    REQUIRE(track->kbps == 0);
    REQUIRE(track->codec.empty());
    REQUIRE(track->original);
}

TEST_CASE("yt-dlp: tags come from the title or uploader when there is no artist") {
    // SoundCloud repeats the title as the track name.
    Tags split = resolve_tags("title=DJ - Song\ntrack=DJ - Song\nuploader=Label\n");
    REQUIRE(split.artist == "DJ");
    REQUIRE(split.title == "Song");
    Tags uploader = resolve_tags("title=Song\ntrack=Song\nuploader=DJ - Topic\n");
    REQUIRE(uploader.artist == "DJ");
    REQUIRE(uploader.title == "Song");
    REQUIRE(resolve_tags("title=Song\nchannel=DJ\n").artist == "DJ");
    REQUIRE(resolve_tags("title=DJ - Song\ntrack=DJ - Song\nartist=DJ\n").title == "Song");
    Tags blank_artist = resolve_tags("title= - Song\nuploader=DJ\n");
    REQUIRE(blank_artist.artist == "DJ");
    REQUIRE(blank_artist.title == "- Song");
}

TEST_CASE("yt-dlp: control characters never reach the tags") {
    Tags tags = resolve_tags("title=a\x1b]0;x\x07 b\xC2\x9B" "c\x7F\nuploader=DJ\n");
    REQUIRE(tags.title == "a ]0;x b c");
}

TEST_CASE("yt-dlp: resolve refuses live streams, playlists and answers it can't read") {
    for (string_view status : {"is_live", "is_upcoming", "post_live"}) {
        Setup setup("title=x\nlive_status=" + string(status) + "\n");
        REQUIRE_FALSE(setup.resolve());
        REQUIRE_THAT(setup.error, ContainsSubstring("live stream"));
    }
    Setup set("title=x\nplaylist_index=1\nplaylist_count=7\n");
    REQUIRE_FALSE(set.resolve());
    REQUIRE_THAT(set.error, ContainsSubstring("playlist"));
    Setup single("title=x\nplaylist_index=1\nplaylist_count=1\n");
    REQUIRE(single.resolve());
    Setup shifted("title=x\\ny\n");
    REQUIRE_FALSE(shifted.resolve());
    REQUIRE_THAT(shifted.error, ContainsSubstring("couldn't be read"));
}

TEST_CASE("yt-dlp: resolve and fetch ask for the same audio and pass the link last") {
    Setup setup("title=x\n", "chrome:Profile 1");
    REQUIRE(setup.resolve());
    REQUIRE(setup.fetch("x"));
    string args = read_file(setup.args_log);
    string common = args.substr(0, args.find("--replace-in-metadata"));
    REQUIRE_THAT(common, ContainsSubstring("--ignore-config\n"));
    REQUIRE_THAT(common, ContainsSubstring("[format_id!*=preview]"));
    REQUIRE_THAT(common, EndsWith("--cookies-from-browser\nchrome:Profile 1\n"));
    REQUIRE_THAT(args, ContainsSubstring("\n--\n" + kUrl + "\n\n" + common + "--output\n"));
    REQUIRE_THAT(args, EndsWith("\n--\n" + kUrl + "\n\n"));
}

TEST_CASE("yt-dlp: fetch puts the untouched file under the given name") {
    Setup setup;
    string stem = "100%(id)s \xC3\xA9 'x' & $HOME";
    auto file = setup.fetch(stem);
    INFO(setup.error);
    REQUIRE(file);
    REQUIRE(*file == setup.music / path_from_utf8(stem + ".opus"));
    REQUIRE(read_file(*file) == "audio bytes");
    REQUIRE(std::distance(fs::directory_iterator(setup.music), {}) == 1);
}

TEST_CASE("yt-dlp: fetch reports a run that downloaded nothing") {
    Setup setup;
    ScopedEnv no_audio("FAKE_YT_DLP_AUDIO", "");
    REQUIRE_FALSE(setup.fetch("x"));
    REQUIRE_THAT(setup.error, ContainsSubstring("didn't download"));
}

TEST_CASE("yt-dlp: errors are passed on without the boilerplate") {
    Setup setup;
    auto error_for = [&](const string& message) {
        ScopedEnv failing("FAKE_YT_DLP_ERROR", path_from_utf8(message));
        REQUIRE_FALSE(setup.resolve());
        string resolve_error = setup.error;
        REQUIRE_FALSE(setup.fetch("x"));
        REQUIRE(setup.error == resolve_error);
        REQUIRE(fs::is_empty(setup.music));
        return resolve_error;
    };
    const string update = string(" (updating yt-dlp may fix this: ") + platform::yt_dlp_install_command() + ")";
    REQUIRE(error_for("[youtube] abc: Private video") == "[youtube] abc: Private video");
    REQUIRE(error_for("[soundcloud] 1: Broken (caused by <HTTPError 404>); please report this issue on  https://github.com/yt-dlp/yt-dlp/issues?q= , filling out") ==
            "[soundcloud] 1: Broken" + update);
    REQUIRE(error_for("unable to download video data: HTTP Error 403: Forbidden") ==
            "unable to download video data: HTTP Error 403: Forbidden" + update);
    REQUIRE_THAT(error_for("[soundcloud] 1: Requested format is not available. Use --list-formats"), ContainsSubstring("subscription"));
    REQUIRE(error_for("x" + string(400, 'y')).size() == 300);
    REQUIRE(error_for(" ") == "yt-dlp exited with code 1");
}

TEST_CASE("yt-dlp: a warning that better audio exists becomes a hint") {
    Setup setup("id=1\ntitle=x\n");
    REQUIRE(setup.resolve()->hint.empty());
    ScopedEnv warning("FAKE_YT_DLP_WARNING", "[soundcloud] 1: Original download format is only available for registered users. Use --cookies");
    REQUIRE_THAT(setup.resolve()->hint, ContainsSubstring("--cookies-from-browser"));
}

TEST_CASE("yt-dlp: a missing Deno or an outdated yt-dlp is reported with the command that fixes it") {
    // Lookups succeed in this state, but YouTube then refuses about half of the downloads.
    const string command = platform::yt_dlp_install_command();
    auto check = [&](const char* warning_text, const string& expected) {
        Setup setup("id=1\ntitle=x\n");
        ScopedEnv warning("FAKE_YT_DLP_WARNING", warning_text);
        auto track = setup.resolve(Site::YouTube);
        REQUIRE(track);
        REQUIRE_THAT(track->hint, ContainsSubstring(expected));
        REQUIRE_THAT(track->hint, ContainsSubstring(command));
        REQUIRE_THAT(track->hint, ContainsSubstring(FAKE_YT_DLP));   // which copy, as there may be several
        for (const char* message : {"[youtube] abc: Sign in to confirm you're not a bot", "[youtube] abc: Requested format is not available", " "}) {
            ScopedEnv failing("FAKE_YT_DLP_ERROR", message);
            REQUIRE_FALSE(setup.resolve(Site::YouTube));
            INFO(setup.error);
            REQUIRE_THAT(setup.error, ContainsSubstring(track->hint));
        }
    };
    check("[youtube] No supported JavaScript runtime could be found. Only deno is enabled by default", "couldn't find Deno");
    check("[youtube] abc: n challenge solving failed: Some formats may be missing.", "looks out of date");
    check("Your yt-dlp version (2026.08.19) is older than 90 days!", "looks out of date");
}

TEST_CASE("yt-dlp: a program that can't be started is an error") {
    Setup setup;
    setup.fetcher = make_ytdlp_fetcher(setup.temp_dir.path / "missing", "", setup.work_dir);
    REQUIRE_FALSE(setup.resolve());
    REQUIRE_THAT(setup.error, ContainsSubstring("couldn't start"));
}

TEST_CASE("yt-dlp: cancelling a download stops it and leaves nothing behind") {
    Setup setup;
    ScopedEnv slow("FAKE_YT_DLP_SLEEP", "60");
    thread canceller([&] {
        sleep_for(chrono::milliseconds(300));
        setup.cancel = true;
    });
    auto start = chrono::steady_clock::now();
    auto file = setup.fetch("x");
    canceller.join();
    REQUIRE_FALSE(file);
    REQUIRE(setup.error == "cancelled");
    REQUIRE(chrono::steady_clock::now() - start < chrono::seconds(20));
    REQUIRE(fs::is_empty(setup.music));
    REQUIRE(fs::is_empty(setup.work_dir));
}

TEST_CASE("yt-dlp: gets the link as https and without its fragment") {
    Setup setup("id=1\ntitle=x\n");
    REQUIRE(setup.fetcher->resolve("HTTP://soundcloud.com/a/b?x=1#__youtubedl_smuggle=y", Site::SoundCloud, setup.cancel, setup.error));
    REQUIRE_THAT(read_file(setup.args_log), EndsWith("\n--\nhttps://soundcloud.com/a/b?x=1\n\n"));
}

TEST_CASE("yt-dlp: only asks for AAC when told to, and says so when there is none") {
    for (Site site : {Site::YouTube, Site::SoundCloud}) {
        Setup any("title=x\n"), aac("title=x\n", "", true);
        REQUIRE(any.resolve(site));
        REQUIRE_THAT(read_file(any.args_log), !ContainsSubstring("mp4a"));
        REQUIRE(aac.resolve(site));
        REQUIRE_THAT(read_file(aac.args_log), ContainsSubstring("bestaudio[acodec^=mp4a]["));
        ScopedEnv failure("FAKE_YT_DLP_ERROR", "Requested format is not available. Use --list-formats");
        REQUIRE_FALSE(aac.resolve(site));
        REQUIRE_THAT(aac.error, ContainsSubstring("no full-length AAC audio"));
    }
}
