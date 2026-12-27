#include <catch2/catch_test_macros.hpp>
#include "core/platform/platform.hpp"
#include "core/settings.hpp"
#include "core/unicode.hpp"
#include "fixtures.hpp"
#include "set_env.hpp"

using namespace beatdown;

TEST_CASE("settings: a saved destination is read back, whatever characters it has") {
    TempDir temp_dir;
    ScopedEnv config("XDG_CONFIG_HOME", temp_dir.path / "config");
    ScopedEnv app_data("APPDATA", temp_dir.path / "config");
    REQUIRE_FALSE(saved_destination());

    string error;
    const fs::path first = temp_dir.path / path_from_utf8("M\xC3\xBAsica \xE9\x9F\xB3\xE6\xA5\xBD");
    REQUIRE(save_destination(first, error));
    REQUIRE(saved_destination() == first);

    const fs::path second = temp_dir.path / "B";
    REQUIRE(save_destination(second, error));
    REQUIRE(saved_destination() == second);
}

TEST_CASE("settings: saving reports a settings folder it can't create") {
    TempDir temp_dir;
    write_bytes(temp_dir.path / "file", "not a folder");
    ScopedEnv config("XDG_CONFIG_HOME", temp_dir.path / "file");
    ScopedEnv app_data("APPDATA", temp_dir.path / "file");
    string error;
    REQUIRE_FALSE(save_destination(temp_dir.path / "out", error));
    REQUIRE_FALSE(error.empty());
}

#ifndef _WIN32
TEST_CASE("settings: without XDG_CONFIG_HOME they are in ~/.config") {
    TempDir temp_dir;
    ScopedEnv config("XDG_CONFIG_HOME", "");
    ScopedEnv home("HOME", temp_dir.path);
    REQUIRE(platform::config_folder() == temp_dir.path / ".config");
}
#endif
