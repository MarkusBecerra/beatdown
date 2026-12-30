#pragma once
#include <cstdint>
#include <sndfile.h>
#include "core/std_names.hpp"

namespace beatdown::platform {
// First Ctrl-C sets `flag`; a second one restores the default action so the user can force-quit.
void install_interrupt_handler(atomic<bool>& flag);
void console_utf8();
SNDFILE* sf_open_path(const fs::path& path, int mode, SF_INFO* info);

// A file's identity: unlike its size or content, this doesn't change when the file is written to,
// only if it's deleted and recreated (or moved to another volume). `device`/`index` are POSIX's
// st_dev/st_ino, or Windows' volume serial number and 64-bit file index.
struct FileId {
    uint64_t device = 0;
    uint64_t index = 0;
    bool operator==(const FileId&) const = default;
};

// nullopt if `path` doesn't exist or its identity can't be queried.
optional<FileId> file_id(const fs::path& path);

// The file Linux keeps its trusted web certificates in, which differs between distributions, or the
// one SSL_CERT_FILE names. nullopt on macOS and Windows, whose own stores need no file.
optional<string> ca_file();

// The folder where programs keep this user's settings: %APPDATA% on Windows, otherwise
// $XDG_CONFIG_HOME or ~/.config. nullopt if the environment doesn't say.
optional<fs::path> config_folder();

// The full path of program `name` ("yt-dlp", without ".exe") from the PATH variable, or nullopt.
// Relative PATH entries are ignored and the current folder is never searched, so a file planted in
// a downloads folder can't be picked up. On Windows only .exe files count: .bat and .cmd files run
// through cmd.exe, which has its own quoting rules and could turn a link into a command.
optional<fs::path> find_program(string_view name);

// The command that installs the newest yt-dlp and Deno, which it needs for YouTube, or updates them.
const char* yt_dlp_install_command();

// Runs `program` with `args` (UTF-8) and waits for it. No shell is involved: every argument
// arrives exactly as given. Its stdin is empty; stdout and stderr go to the two files, which are
// created or replaced; on Windows it also starts in stdout_file's folder. When `cancel` becomes true the program, and on Windows everything it
// started, is stopped. Returns its exit code (128 + signal if a signal ended it), or nullopt with
// `error` set if it couldn't be started. After a cancel the return value means nothing.
optional<int> run_program(const fs::path& program, const vector<string>& args, const fs::path& stdout_file,
                          const fs::path& stderr_file, const atomic<bool>& cancel, string& error);
}  // namespace beatdown::platform

// A template specialization of std::hash must be declared inside namespace std -- there is no way
// to spell that with a using-declaration or alias, so this reopens it, same as unrefactored code
// would. Once inside, `hash`/`uint64_t` below resolve to std::hash/std::uint64_t unqualified by
// ordinary (non-ADL) enclosing-scope lookup, the same rule that lets code inside `namespace
// beatdown` drop the std:: prefix -- no using-declaration involved.
namespace std {
template <>
struct hash<beatdown::platform::FileId> {
    size_t operator()(const beatdown::platform::FileId& id) const noexcept {
        return hash<uint64_t>()(id.device) ^ (hash<uint64_t>()(id.index) << 1);
    }
};
}  // namespace std
