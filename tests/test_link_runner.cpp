#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include "core/link_runner.hpp"
#include "fixtures.hpp"

using namespace beatdown;
using Catch::Matchers::ContainsSubstring;

namespace {

// Answers every link with `track` and "downloads" a copy of `audio`.
struct FakeFetcher : Fetcher {
    optional<RemoteTrack> track;
    fs::path audio;
    bool cancel_on_fetch = false;
    int fetches = 0;
    fs::path fetched;

    optional<RemoteTrack> resolve(const string&, Site, const atomic<bool>&, string& error) override {
        if (!track) error = "private video";
        return track;
    }
    optional<fs::path> fetch(const RemoteTrack&, const fs::path& dir, const string& stem, const atomic<bool>& cancel, string& error) override {
        ++fetches;
        if (cancel_on_fetch) const_cast<atomic<bool>&>(cancel) = true;
        if (cancel || audio.empty()) { error = "network down"; return nullopt; }
        fetched = dir / (stem + audio.extension().string());
        fs::copy_file(audio, fetched);
        return fetched;
    }
};

struct Setup {
    TempDir temp_dir;
    FakeFetcher fetcher;
    std::ostringstream output;
    ConsoleReporter reporter{output, true, false};   // --quiet, which must not hide the warning
    atomic<bool> cancel{false};
    Options options;

    explicit Setup(double seconds = 1.0) {
        fetcher.audio = make_webm(temp_dir.path / "site/audio.webm", WebmCodec::Opus, {.seconds = 1.0});
        RemoteTrack track;
        track.id = "x1";
        track.tags.artist = "Artist";
        track.tags.title = "Edit";
        track.seconds = seconds;
        track.codec = "opus";
        track.kbps = 128;
        fetcher.track = track;
        options.destination = temp_dir.path / "out";
        options.jobs = 1;
    }
    int run() {
        string error;
        auto scratch = ScratchFolder::create(error);
        REQUIRE(scratch);
        return run_link(options, "https://youtu.be/x1", Site::YouTube, fetcher, *scratch, reporter, cancel);
    }
    fs::path out(const string& name) const { return options.destination / name; }
};

}  // namespace

TEST_CASE("link: converts to a tagged file, warns even under --quiet and leaves no download behind") {
    Setup setup;
    int code = setup.run();
    INFO(setup.output.str());
    REQUIRE(code == 0);
    string error;
    auto decoder = Decoder::open(setup.out("Artist - Edit.mp3"), error);
    REQUIRE(decoder);
    REQUIRE(decoder->tags().artist == "Artist");
    REQUIRE(decoder->tags().title == "Edit");
    REQUIRE_THAT(setup.output.str(), ContainsSubstring("this is lossy audio from YouTube (Opus, about 128 kbps)"));
    REQUIRE_THAT(setup.output.str(), ContainsSubstring("--format flac or m4a doesn't"));
    REQUIRE_FALSE(fs::exists(setup.fetcher.fetched));
}

TEST_CASE("link: a second run skips without downloading; --overwrite downloads again") {
    Setup setup;
    REQUIRE(setup.run() == 0);
    REQUIRE(setup.run() == 0);
    REQUIRE(setup.fetcher.fetches == 1);
    REQUIRE_THAT(setup.output.str(), ContainsSubstring("Converted 0, skipped 1"));
    setup.options.overwrite = true;
    REQUIRE(setup.run() == 0);
    REQUIRE(setup.fetcher.fetches == 2);
}

TEST_CASE("link: a dry run looks the track up but downloads and writes nothing") {
    Setup setup;
    setup.options.dry_run = true;
    REQUIRE(setup.run() == 0);
    REQUIRE(setup.fetcher.fetches == 0);
    REQUIRE_THAT(setup.output.str(), ContainsSubstring("would convert 1"));
    REQUIRE_FALSE(fs::exists(setup.options.destination));
}

TEST_CASE("link: a full destination is refused before the download, in a dry run too") {
    Setup setup;
    setup.options.space_override_available = 1000;
    REQUIRE(setup.run() == 1);
    setup.options.dry_run = true;
    REQUIRE(setup.run() == 1);
    REQUIRE(setup.fetcher.fetches == 0);
}

TEST_CASE("link: an incomplete download fails and leaves no output") {
    Setup setup(60.0);
    REQUIRE(setup.run() == 1);
    REQUIRE_THAT(setup.output.str(), ContainsSubstring("the download is incomplete"));
    REQUIRE(fs::is_empty(setup.options.destination));
}

TEST_CASE("link: failures exit 1 with the reason, and Ctrl-C exits 130") {
    Setup setup;
    setup.fetcher.audio.clear();
    REQUIRE(setup.run() == 1);
    REQUIRE_THAT(setup.output.str(), ContainsSubstring("network down"));
    setup.fetcher.cancel_on_fetch = true;
    REQUIRE(setup.run() == 130);
    setup.cancel = false;
    setup.fetcher.track = nullopt;
    REQUIRE(setup.run() == 1);
    REQUIRE_THAT(setup.output.str(), ContainsSubstring("private video"));
}

TEST_CASE("link: a destination without a parent is refused before the download") {
    Setup setup;
    setup.options.destination = setup.temp_dir.path / "missing/out";
    REQUIRE(setup.run() == 2);
    REQUIRE(setup.fetcher.fetches == 0);
}

TEST_CASE("link: the artist's own upload isn't called lossy") {
    Setup setup;
    setup.fetcher.track->original = true;
    setup.fetcher.audio = make_audio(setup.temp_dir.path / "site/audio.wav", {.seconds = 1.0});
    setup.options.encode.format = Format::Flac;
    REQUIRE(setup.run() == 0);
    REQUIRE(fs::exists(setup.out("Artist - Edit.flac")));
    REQUIRE_THAT(setup.output.str(), ContainsSubstring("the file the artist uploaded"));
    REQUIRE_THAT(setup.output.str(), !ContainsSubstring("this is lossy audio"));
}

TEST_CASE("link: --format m4a keeps the site's AAC, tagged, at its own size") {
    Setup setup;
    setup.fetcher.audio = make_fragmented_m4a(setup.temp_dir.path / "site/audio.m4a", {.seconds = 1.0});
    setup.fetcher.track->codec = "mp4a.40.2";
    setup.options.encode.format = Format::M4a;
    int code = setup.run();
    INFO(setup.output.str());
    REQUIRE(code == 0);
    string error;
    auto decoder = Decoder::open(setup.out("Artist - Edit.m4a"), error);
    REQUIRE(decoder);
    REQUIRE(decoder->info().ffmpeg_decoder == "aac");
    REQUIRE(decoder->tags().artist == "Artist");
    REQUIRE_THAT(setup.output.str(), ContainsSubstring("keeps it exactly as the site sent it"));
    REQUIRE_THAT(setup.output.str(), !ContainsSubstring("compresses it a second time"));
}

TEST_CASE("link: --format m4a fails, leaving nothing, when the download isn't AAC") {
    Setup setup;
    setup.options.encode.format = Format::M4a;
    REQUIRE(setup.run() == 1);
    REQUIRE_THAT(setup.output.str(), ContainsSubstring("isn't AAC audio"));
    REQUIRE(fs::is_empty(setup.options.destination));
}

TEST_CASE("link: an M4A that fits isn't refused after the download") {
    Setup setup;
    setup.fetcher.audio = make_fragmented_m4a(setup.temp_dir.path / "site/audio.m4a", {.channels = 1, .seconds = 4.0});
    setup.fetcher.track->seconds = 4.0;
    setup.fetcher.track->kbps = 128;
    setup.options.encode.format = Format::M4a;
    setup.options.space_override_available = 90000;   // 4 s take 64 kB at 128 kbps, 128 kB at 256
    int code = setup.run();
    INFO(setup.output.str());
    REQUIRE(code == 0);
}
