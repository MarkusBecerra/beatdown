#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include "core/platform/platform.hpp"
#include "core/unicode.hpp"
#include "fixtures.hpp"
#include "set_env.hpp"

using namespace beatdown;

TEST_CASE("file_id agrees for two paths naming the same file and differs for two different files") {
    TempDir temp_dir;
    write_bytes(temp_dir.path / "a.txt", "hello");
    write_bytes(temp_dir.path / "b.txt", "hello");   // same content as a.txt; identity must still differ

    auto id_a = platform::file_id(temp_dir.path / "a.txt");
    auto id_b = platform::file_id(temp_dir.path / "b.txt");
    REQUIRE(id_a);
    REQUIRE(id_b);
    REQUIRE(id_a != id_b);

    // "dir/./file" names the same file as "dir/file" on every OS without needing any extra setup
    // (every directory has a "." entry), so this branch always runs; the symlink branch is tried
    // first since it's closer to the real cases this exists for (NFC/NFD twins, a symlinked
    // destination), but needs a privilege this environment might not have (e.g. Windows without
    // Developer Mode or elevation).
    error_code fs_error;
    fs::create_symlink(temp_dir.path / "a.txt", temp_dir.path / "a-link.txt", fs_error);
    if (!fs_error) REQUIRE(platform::file_id(temp_dir.path / "a-link.txt") == id_a);
    REQUIRE(platform::file_id(temp_dir.path / "." / "a.txt") == id_a);
}

TEST_CASE("file_id returns nullopt for a path that doesn't exist") {
    TempDir temp_dir;
    REQUIRE_FALSE(platform::file_id(temp_dir.path / "nope.txt"));
}

TEST_CASE("find_program searches only the absolute folders in PATH") {
    TempDir temp_dir;
#ifdef _WIN32
    const string separator = ";", file_name = "some-tool.exe";
#else
    const string separator = ":", file_name = "some-tool";
#endif
    fs::path wrong = temp_dir.path / "wrong", right = temp_dir.path / path_from_utf8("m\xC3\xBCsic tools");
    fs::create_directories(wrong / file_name);   // a folder of that name is not a program
    fs::create_directories(right);
    fs::copy_file(path_from_utf8(FAKE_YT_DLP), right / file_name);

    {
        ScopedEnv path("PATH", path_from_utf8(path_to_utf8(wrong) + separator + separator + path_to_utf8(right)));
        REQUIRE(platform::find_program("some-tool") == right / file_name);
        REQUIRE_FALSE(platform::find_program("another-tool"));
    }
    fs::path original_folder = fs::current_path();
    fs::current_path(right);
    {
        ScopedEnv path("PATH", path_from_utf8("." + separator + separator + path_to_utf8(wrong)));
        CHECK_FALSE(platform::find_program("some-tool"));
    }
    fs::current_path(original_folder);
#ifndef _WIN32
    fs::permissions(right / file_name, fs::perms::owner_read);
    ScopedEnv path("PATH", right);
    REQUIRE_FALSE(platform::find_program("some-tool"));
#endif
}

TEST_CASE("run_program passes every argument on unchanged") {
    TempDir temp_dir;
    ScopedEnv log("FAKE_YT_DLP_ARGS", temp_dir.path / "args.txt");
    vector<string> args{"plain", "", "two words", "\"", "say \"hi\"", "back\\slash", "ends with\\", "\\\"", "a\\\\\"b c\\\\", "%PATH%", "%(ext)s",
                        "a&b|c>d<e^f", "$HOME `x` 'y' *", "caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC \xF0\x9F\x8E\xB5", "tab\there"};
    string expected;
    for (const string& arg : args) expected += arg + "\n";
    atomic<bool> cancel{false};
    string error;
    auto code = platform::run_program(path_from_utf8(FAKE_YT_DLP), args, temp_dir.path / "out", temp_dir.path / "err", cancel, error);
    INFO(error);
    REQUIRE(code == 0);
    REQUIRE(read_file(temp_dir.path / "args.txt") == expected + "\n");
}

TEST_CASE("run_program captures stdout and stderr and returns the exit code") {
    TempDir temp_dir;
    write_bytes(temp_dir.path / "out", "something longer from before");
    write_bytes(temp_dir.path / "info", "title=Song\n");
    ScopedEnv info("FAKE_YT_DLP_INFO", temp_dir.path / "info");
    atomic<bool> cancel{false};
    string error;
    auto run = [&] {
        return platform::run_program(path_from_utf8(FAKE_YT_DLP), {"--print", "%(title|)s", "--", "x"}, temp_dir.path / "out",
                                     temp_dir.path / "err", cancel, error);
    };
    REQUIRE(run() == 0);
    REQUIRE(read_file(temp_dir.path / "out") == "Song\n");
    REQUIRE(read_file(temp_dir.path / "err").empty());
    ScopedEnv failing("FAKE_YT_DLP_ERROR", "broken");
    REQUIRE(run() == 1);
    REQUIRE(read_file(temp_dir.path / "out").empty());
    REQUIRE_THAT(read_file(temp_dir.path / "err"), Catch::Matchers::ContainsSubstring("ERROR: broken"));
}

TEST_CASE("run_program reports a program that can't be started") {
    TempDir temp_dir;
    atomic<bool> cancel{false};
    string error;
    REQUIRE_FALSE(platform::run_program(temp_dir.path / "nope", {}, temp_dir.path / "out", temp_dir.path / "err", cancel, error));
    REQUIRE_THAT(error, Catch::Matchers::ContainsSubstring("nope"));
}

TEST_CASE("run_program stops the program when cancelled") {
    TempDir temp_dir;
    ScopedEnv slow("FAKE_YT_DLP_SLEEP", "60");
    atomic<bool> cancel{true};
    string error;
    auto start = chrono::steady_clock::now();
    platform::run_program(path_from_utf8(FAKE_YT_DLP), {}, temp_dir.path / "out", temp_dir.path / "err", cancel, error);
    REQUIRE(chrono::steady_clock::now() - start < chrono::seconds(20));
}
