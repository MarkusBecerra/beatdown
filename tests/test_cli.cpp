#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <cstdlib>
#include <string>
#include <vector>
#include "fixtures.hpp"
#include "set_env.hpp"

#ifndef _WIN32
#include <sys/wait.h>
#endif

// Global scope, like fixtures.hpp -- this file never does `using namespace beatdown;` (it never
// names anything in that namespace), so it can't reach core/std_names.hpp either.
using std::string;
using std::system;
using std::vector;

using Catch::Matchers::ContainsSubstring;

struct CliResult { int code; string output; };

static string quote(const string& text) {
#ifdef _WIN32
    return "\"" + text + "\"";
#else
    string quoted = "'";
    for (char character : text) quoted += (character == '\'') ? "'\\''" : string(1, character);
    return quoted + "'";
#endif
}

static CliResult run_cli(const vector<string>& args, const fs::path& log) {
    string cmd = quote(BEATDOWN_BIN);
    for (auto& arg : args) cmd += " " + quote(arg);
    cmd += " > " + quote(log.string()) + " 2>&1";
#ifdef _WIN32
    cmd = "\"" + cmd + "\"";
    int rc = system(cmd.c_str());
#else
    int raw = system(cmd.c_str());
    int rc = WIFEXITED(raw) ? WEXITSTATUS(raw) : -1;
#endif
    return {rc, read_file(log)};
}

TEST_CASE("cli: --help and --version exit 0") {
    TempDir temp_dir;
    auto help_result = run_cli({"--help"}, temp_dir.path / "h.log");
    REQUIRE(help_result.code == 0);
    REQUIRE_THAT(help_result.output, ContainsSubstring("--format"));
    auto version_result = run_cli({"--version"}, temp_dir.path / "v.log");
    REQUIRE(version_result.code == 0);
    REQUIRE_THAT(version_result.output, ContainsSubstring("0.2.0"));
}

TEST_CASE("cli: bad arguments exit 2") {
    TempDir temp_dir;
    REQUIRE(run_cli({}, temp_dir.path / "a.log").code == 2);
    REQUIRE(run_cli({temp_dir.path.string(), temp_dir.path.string(), "--bitrate", "300"}, temp_dir.path / "b.log").code == 2);
    REQUIRE(run_cli({temp_dir.path.string(), temp_dir.path.string(), "--bitrate", "8"}, temp_dir.path / "g.log").code == 2);   // MPEG-2 only
    // Task 18 fix round 2: below 128 kbps CBR, LAME omits its own Info/LAME tag when it won't fit
    // one CBR frame, so the content verifier can't certify it reliably (see the task report).
    REQUIRE(run_cli({temp_dir.path.string(), temp_dir.path.string(), "--bitrate", "112"}, temp_dir.path / "g2.log").code == 2);
    REQUIRE(run_cli({temp_dir.path.string(), temp_dir.path.string(), "--bitrate", "192", "--vbr", "0"}, temp_dir.path / "c.log").code == 2);
    REQUIRE(run_cli({temp_dir.path.string(), temp_dir.path.string(), "--format", "ogg"}, temp_dir.path / "d.log").code == 2);
    REQUIRE(run_cli({temp_dir.path.string(), temp_dir.path.string(), "--quiet", "--verbose"}, temp_dir.path / "e.log").code == 2);
    REQUIRE(run_cli({(temp_dir.path / "missing").string(), (temp_dir.path / "out").string()}, temp_dir.path / "f.log").code == 2);
}

TEST_CASE("cli: --bitrate 128 is accepted and converts") {
    TempDir temp_dir;
    make_audio(temp_dir.path / "src/a.wav", {.seconds = 0.3});
    auto result = run_cli({(temp_dir.path / "src").string(), (temp_dir.path / "out").string(), "--bitrate", "128"}, temp_dir.path / "1.log");
    REQUIRE(result.code == 0);
    REQUIRE(fs::exists(temp_dir.path / "out/a.mp3"));
}

TEST_CASE("cli: converts a folder, then skips everything on the second run") {
    TempDir temp_dir;
    make_audio(temp_dir.path / "src/one.wav", {.seconds = 0.3});
    make_audio(temp_dir.path / "src/sub/two.wav", {.seconds = 0.3});
    auto result = run_cli({(temp_dir.path / "src").string(), (temp_dir.path / "out").string(), "--jobs", "2"}, temp_dir.path / "1.log");
    REQUIRE(result.code == 0);
    REQUIRE_THAT(result.output, ContainsSubstring("Converted 2, skipped 0, failed 0"));
    REQUIRE(fs::exists(temp_dir.path / "out/one.mp3"));
    REQUIRE(fs::exists(temp_dir.path / "out/sub/two.mp3"));
    auto second_result = run_cli({(temp_dir.path / "src").string(), (temp_dir.path / "out").string()}, temp_dir.path / "2.log");
    REQUIRE(second_result.code == 0);
    REQUIRE_THAT(second_result.output, ContainsSubstring("Converted 0, skipped 2"));
}

TEST_CASE("cli: converts M4A (AAC and ALAC) alongside WAV, to MP3 and to FLAC") {
    TempDir temp_dir;
    make_audio(temp_dir.path / "src/one.wav", {.seconds = 0.3});
    make_m4a(temp_dir.path / "src/two.m4a", M4aCodec::Aac, {.seconds = 0.5});
    make_m4a(temp_dir.path / "src/sub/three.m4a", M4aCodec::Alac, {.seconds = 0.3});
    auto mp3_result = run_cli({(temp_dir.path / "src").string(), (temp_dir.path / "mp3").string()}, temp_dir.path / "1.log");
    INFO(mp3_result.output);
    REQUIRE(mp3_result.code == 0);
    REQUIRE_THAT(mp3_result.output, ContainsSubstring("Converted 3, skipped 0, failed 0"));
    REQUIRE(fs::exists(temp_dir.path / "mp3/two.mp3"));
    REQUIRE(fs::exists(temp_dir.path / "mp3/sub/three.mp3"));
    auto flac_result = run_cli({(temp_dir.path / "src").string(), (temp_dir.path / "flac").string(), "--format", "flac"}, temp_dir.path / "2.log");
    INFO(flac_result.output);
    REQUIRE(flac_result.code == 0);
    REQUIRE_THAT(flac_result.output, ContainsSubstring("Converted 3, skipped 0, failed 0"));
    REQUIRE(fs::exists(temp_dir.path / "flac/two.flac"));
    REQUIRE(fs::exists(temp_dir.path / "flac/sub/three.flac"));
}

TEST_CASE("cli: a corrupt file fails alone with exit 1 and is named") {
    TempDir temp_dir;
    make_audio(temp_dir.path / "src/good.wav", {.seconds = 0.2});
    write_bytes(temp_dir.path / "src/Broken Export.wav", kCorruptWav);
    auto result = run_cli({(temp_dir.path / "src").string(), (temp_dir.path / "out").string()}, temp_dir.path / "1.log");
    REQUIRE(result.code == 1);
    REQUIRE_THAT(result.output, ContainsSubstring("Broken Export.wav"));
    REQUIRE_THAT(result.output, ContainsSubstring("failed 1"));
    REQUIRE(fs::exists(temp_dir.path / "out/good.mp3"));
}

TEST_CASE("cli: --dry-run writes nothing; --format flac and --strip-suffix are accepted") {
    TempDir temp_dir;
    make_audio(temp_dir.path / "src/simple fact - slipz Mastered_Master.wav", {.seconds = 0.2});
    auto dry_run_result = run_cli({(temp_dir.path / "src").string(), (temp_dir.path / "out").string(), "--dry-run"}, temp_dir.path / "1.log");
    REQUIRE(dry_run_result.code == 0);
    REQUIRE_FALSE(fs::exists(temp_dir.path / "out/simple fact - slipz Mastered_Master.mp3"));
    auto flac_result = run_cli({(temp_dir.path / "src").string(), (temp_dir.path / "out").string(), "--format", "flac", "--tag-from-name", "--strip-suffix", " Mastered_Master", "--strip-suffix", "_x"}, temp_dir.path / "2.log");
    REQUIRE(flac_result.code == 0);
    REQUIRE(fs::exists(temp_dir.path / "out/simple fact - slipz Mastered_Master.flac"));
}

TEST_CASE("cli: refuses a destination whose parent is missing") {
    TempDir temp_dir;
    make_audio(temp_dir.path / "src/a.wav", {.seconds = 0.1});
    auto result = run_cli({(temp_dir.path / "src").string(), (temp_dir.path / "Volumes/LaCie/Music").string()}, temp_dir.path / "1.log");
    REQUIRE(result.code == 2);
    REQUIRE_THAT(result.output, ContainsSubstring("does not exist"));
    REQUIRE_FALSE(fs::exists(temp_dir.path / "Volumes"));
}

TEST_CASE("cli: converts a SoundCloud link through yt-dlp") {
    TempDir temp_dir;
    make_fragmented_m4a(temp_dir.path / "audio.m4a", {.seconds = 1.0});
    write_bytes(temp_dir.path / "info.txt", "id=1\ntitle=DJ Name - Some Edit\nuploader=dj\nduration=1.0\nacodec=mp4a.40.2\nabr=160\nformat_id=hls_aac_160k\n");
    ScopedEnv info("FAKE_YT_DLP_INFO", temp_dir.path / "info.txt");
    ScopedEnv audio("FAKE_YT_DLP_AUDIO", temp_dir.path / "audio.m4a");
    auto result = run_cli({"https://soundcloud.com/dj/some-edit", (temp_dir.path / "out").string(), "--yt-dlp", FAKE_YT_DLP}, temp_dir.path / "1.log");
    INFO(result.output);
    REQUIRE(result.code == 0);
    REQUIRE(fs::exists(temp_dir.path / "out/DJ Name - Some Edit.mp3"));
    REQUIRE_THAT(result.output, ContainsSubstring("this is lossy audio from SoundCloud (AAC, about 160 kbps)"));
}

TEST_CASE("cli: --use-yt-dlp sends a SoundCloud link to the yt-dlp on the PATH") {
    TempDir temp_dir;
    const string link = "https://soundcloud.com/dj/some-edit", out = (temp_dir.path / "out").string();
    make_fragmented_m4a(temp_dir.path / "audio.m4a", {.seconds = 1.0});
    write_bytes(temp_dir.path / "info.txt", "id=1\ntitle=DJ Name - Some Edit\nuploader=dj\nduration=1.0\nacodec=mp4a.40.2\nabr=160\nformat_id=hls_aac_160k\n");
    ScopedEnv info("FAKE_YT_DLP_INFO", temp_dir.path / "info.txt");
    ScopedEnv audio("FAKE_YT_DLP_AUDIO", temp_dir.path / "audio.m4a");
    ScopedEnv path("PATH", temp_dir.path / "bin");

    auto missing = run_cli({"--use-yt-dlp", link, out}, temp_dir.path / "1.log");
    REQUIRE(missing.code == 2);
    REQUIRE_THAT(missing.output, ContainsSubstring("needs yt-dlp"));

    fs::create_directories(temp_dir.path / "bin");
    fs::copy_file(FAKE_YT_DLP, temp_dir.path / "bin" / (string("yt-dlp") + fs::path(FAKE_YT_DLP).extension().string()));
    auto result = run_cli({"--use-yt-dlp", link, out}, temp_dir.path / "2.log");
    INFO(result.output);
    REQUIRE(result.code == 0);
    REQUIRE(fs::exists(temp_dir.path / "out/DJ Name - Some Edit.mp3"));
}

TEST_CASE("cli: --format m4a saves a link's AAC and is refused for files") {
    TempDir temp_dir;
    make_fragmented_m4a(temp_dir.path / "audio.m4a", {.seconds = 1.0});
    write_bytes(temp_dir.path / "info.txt", "id=1\ntitle=DJ Name - Some Edit\nduration=1.0\nacodec=mp4a.40.2\nabr=129\nformat_id=140\n");
    ScopedEnv info("FAKE_YT_DLP_INFO", temp_dir.path / "info.txt");
    ScopedEnv audio("FAKE_YT_DLP_AUDIO", temp_dir.path / "audio.m4a");
    ScopedEnv args("FAKE_YT_DLP_ARGS", temp_dir.path / "args.txt");
    auto link = run_cli({"https://youtu.be/abc", (temp_dir.path / "out").string(), "--format", "m4a", "--yt-dlp", FAKE_YT_DLP}, temp_dir.path / "1.log");
    INFO(link.output);
    REQUIRE(link.code == 0);
    REQUIRE(fs::exists(temp_dir.path / "out/DJ Name - Some Edit.m4a"));
    REQUIRE_THAT(read_file(temp_dir.path / "args.txt"), ContainsSubstring("[acodec^=mp4a]"));

    auto file = run_cli({(temp_dir.path / "audio.m4a").string(), (temp_dir.path / "files").string(), "--format", "m4a"}, temp_dir.path / "2.log");
    REQUIRE(file.code == 2);
    REQUIRE_THAT(file.output, ContainsSubstring("only works with a YouTube or SoundCloud link"));
    REQUIRE_FALSE(fs::exists(temp_dir.path / "files"));
}

TEST_CASE("cli: a link without yt-dlp, or to an unsupported page, exits 2") {
    TempDir temp_dir;
    string out = (temp_dir.path / "out").string();
    {
        ScopedEnv path("PATH", temp_dir.path);
        auto result = run_cli({"https://youtu.be/abc", out}, temp_dir.path / "1.log");
        REQUIRE(result.code == 2);
        REQUIRE_THAT(result.output, ContainsSubstring("needs yt-dlp"));
        REQUIRE_THAT(result.output, ContainsSubstring("To install it, run: "));
    }
    auto missing = run_cli({"https://youtu.be/abc", out, "--yt-dlp", (temp_dir.path / "nope").string()}, temp_dir.path / "2.log");
    REQUIRE(missing.code == 2);
    auto other_site = run_cli({"https://example.com/song", out, "--yt-dlp", FAKE_YT_DLP}, temp_dir.path / "3.log");
    REQUIRE(other_site.code == 2);
    REQUIRE_THAT(other_site.output, ContainsSubstring("only YouTube and SoundCloud"));
    REQUIRE_FALSE(fs::exists(out));
}

TEST_CASE("cli: --set-destination is used when no destination is given") {
    TempDir temp_dir;
    ScopedEnv config("XDG_CONFIG_HOME", temp_dir.path / "config");
    ScopedEnv app_data("APPDATA", temp_dir.path / "config");
    make_audio(temp_dir.path / "src/a.wav", {.seconds = 0.2});
    const string source = (temp_dir.path / "src").string();
    fs::create_directories(temp_dir.path / "work");

    // Relative, so it has to be saved as the folder it means now, not wherever beatdown runs next.
    const fs::path previous_folder = fs::current_path();
    fs::current_path(temp_dir.path / "work");
    auto saved = run_cli({"--set-destination", "Default"}, temp_dir.path / "1.log");
    fs::current_path(previous_folder);
    INFO(saved.output);
    REQUIRE(saved.code == 0);
    REQUIRE_FALSE(fs::exists(temp_dir.path / "work/Default"));

    auto converted = run_cli({source}, temp_dir.path / "2.log");
    INFO(converted.output);
    REQUIRE(converted.code == 0);
    REQUIRE(fs::exists(temp_dir.path / "work/Default/a.mp3"));
    REQUIRE_THAT(converted.output, ContainsSubstring("Saving to "));

    SECTION("a destination on the command line wins") {
        make_audio(temp_dir.path / "src/b.wav", {.seconds = 0.2});
        auto result = run_cli({source, (temp_dir.path / "other").string()}, temp_dir.path / "3.log");
        REQUIRE(result.code == 0);
        REQUIRE(fs::exists(temp_dir.path / "other/b.mp3"));
        REQUIRE_FALSE(fs::exists(temp_dir.path / "work/Default/b.mp3"));
        REQUIRE_THAT(result.output, !ContainsSubstring("Saving to "));
    }
    SECTION("an empty destination, as from an unset shell variable, is not replaced by the default") {
        make_audio(temp_dir.path / "src/b.wav", {.seconds = 0.2});
        auto result = run_cli({source, ""}, temp_dir.path / "3.log");
        REQUIRE(result.code == 2);
        REQUIRE_THAT(result.output, ContainsSubstring("the destination is empty"));
        REQUIRE_FALSE(fs::exists(temp_dir.path / "work/Default/b.mp3"));
    }
    SECTION("a folder that can't be used is refused and the saved one stays") {
        make_audio(temp_dir.path / "src/b.wav", {.seconds = 0.2});
        auto refused = run_cli({"--set-destination", (temp_dir.path / "Volumes/USB/Music").string()}, temp_dir.path / "3.log");
        REQUIRE(refused.code == 2);
        REQUIRE_THAT(refused.output, ContainsSubstring("does not exist"));
        REQUIRE(run_cli({"--set-destination", ""}, temp_dir.path / "4.log").code == 2);
        REQUIRE(run_cli({"--set-destination", temp_dir.path.string(), "--dry-run"}, temp_dir.path / "6.log").code == 2);
        REQUIRE(run_cli({source}, temp_dir.path / "5.log").code == 0);
        REQUIRE(fs::exists(temp_dir.path / "work/Default/b.mp3"));
    }
}

TEST_CASE("cli: an empty source is refused, not taken as the current folder") {
    TempDir temp_dir;
    auto result = run_cli({"", (temp_dir.path / "out").string()}, temp_dir.path / "1.log");
    REQUIRE(result.code == 2);
    REQUIRE_THAT(result.output, ContainsSubstring("the source is empty"));
}

TEST_CASE("cli: no destination and none saved exits 2 and says how to save one") {
    TempDir temp_dir;
    ScopedEnv config("XDG_CONFIG_HOME", temp_dir.path / "config");
    ScopedEnv app_data("APPDATA", temp_dir.path / "config");
    make_audio(temp_dir.path / "src/a.wav", {.seconds = 0.2});
    auto result = run_cli({(temp_dir.path / "src").string()}, temp_dir.path / "1.log");
    REQUIRE(result.code == 2);
    REQUIRE_THAT(result.output, ContainsSubstring("--set-destination"));
}
