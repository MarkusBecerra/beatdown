#include "core/platform/platform.hpp"
#include <cerrno>
#include <fcntl.h>
#include <signal.h>  // NOLINT(modernize-deprecated-headers): sigaction is POSIX, and only <signal.h> promises it
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "core/unicode.hpp"

extern char** environ;   // POSIX has no header that declares it

namespace beatdown::platform {

static atomic<bool>* g_flag = nullptr;
static_assert(atomic<bool>::is_always_lock_free);

static void on_signal(int sig) {
    if (g_flag) g_flag->store(true);
    signal(sig, SIG_DFL);
}

void install_interrupt_handler(atomic<bool>& flag) {
    g_flag = &flag;
    struct sigaction sa {};
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
}

void console_utf8() {}

SNDFILE* sf_open_path(const fs::path& path, int mode, SF_INFO* info) {
    return sf_open(path.c_str(), mode, info);
}

optional<FileId> file_id(const fs::path& path) {
    struct stat file_stat{};
    if (stat(path.c_str(), &file_stat) != 0) return nullopt;
    return FileId{static_cast<uint64_t>(file_stat.st_dev), static_cast<uint64_t>(file_stat.st_ino)};
}

optional<string> ca_file() {
#ifndef __APPLE__
    // NOLINTNEXTLINE(concurrency-mt-unsafe): getenv only races with setenv, which beatdown never calls
    if (const char* chosen = getenv("SSL_CERT_FILE"); chosen && *chosen) return chosen;
    for (const char* file : {"/etc/ssl/certs/ca-certificates.crt",                  // Debian, Ubuntu, Arch, Alpine
                             "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",   // Fedora, RHEL
                             "/etc/ssl/ca-bundle.pem"})                             // openSUSE
        if (access(file, R_OK) == 0) return file;
#endif
    return nullopt;
}

optional<fs::path> config_folder() {
    // XDG says to ignore a relative path.
    if (const char* config = getenv("XDG_CONFIG_HOME"); config && *config == '/') return config;   // NOLINT(concurrency-mt-unsafe): see ca_file()
    if (const char* home = getenv("HOME"); home && *home) return fs::path(home) / ".config";       // NOLINT(concurrency-mt-unsafe): see ca_file()
    return nullopt;
}

optional<fs::path> find_program(string_view name) {
    const char* path_variable = getenv("PATH");   // NOLINT(concurrency-mt-unsafe): see ca_file()
    if (!path_variable) return nullopt;
    std::istringstream entries(path_variable);
    for (string entry; std::getline(entries, entry, ':');) {
        if (!entry.starts_with('/')) continue;   // relative, or empty, which means the current folder
        fs::path candidate = fs::path(entry) / name;
        error_code fs_error;
        if (fs::is_regular_file(candidate, fs_error) && access(candidate.c_str(), X_OK) == 0) return candidate;
    }
    return nullopt;
}

const char* yt_dlp_install_command() {
#if defined(__APPLE__) && defined(__aarch64__)
    // Without "brew update", Homebrew can install an old version from its outdated list.
    return "brew update && brew install yt-dlp";
#else
    // Distributions' own packages are often too old for YouTube, and so is the Python in some of them;
    // uv brings its own. --force replaces a copy that pipx installed. On an Intel Mac, Homebrew would have to compile Deno.
    return "uv tool install --force --python 3.13 --upgrade \"yt-dlp[default,deno]\"";
#endif
}

optional<int> run_program(const fs::path& program, const vector<string>& args, const fs::path& stdout_file,
                          const fs::path& stderr_file, const atomic<bool>& cancel, string& error) {
    vector<char*> argv{const_cast<char*>(program.c_str())};
    for (const string& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);

    posix_spawn_file_actions_t file_actions;
    posix_spawn_file_actions_init(&file_actions);
    posix_spawn_file_actions_addopen(&file_actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&file_actions, STDOUT_FILENO, stdout_file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    posix_spawn_file_actions_addopen(&file_actions, STDERR_FILENO, stderr_file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);

    // The program starts with the default signal behaviour, whatever ours is. It stays in our
    // process group, so Ctrl-C in the terminal reaches it too.
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    sigset_t default_signals, no_signals;
    sigemptyset(&no_signals);
    sigemptyset(&default_signals);
    for (int sig : {SIGINT, SIGTERM, SIGPIPE}) sigaddset(&default_signals, sig);
    posix_spawnattr_setsigdefault(&attributes, &default_signals);
    posix_spawnattr_setsigmask(&attributes, &no_signals);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);

    pid_t child = 0;
    int spawn_error = posix_spawn(&child, program.c_str(), &file_actions, &attributes, argv.data(), environ);
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&file_actions);
    if (spawn_error != 0) {
        error = "couldn't start " + path_to_utf8(program) + ": " + std::generic_category().message(spawn_error);
        return nullopt;
    }

    // Polling, because no portable wait takes a timeout or notices `cancel`.
    optional<chrono::steady_clock::time_point> kill_time;
    for (;;) {
        int status = 0;
        pid_t waited = waitpid(child, &status, WNOHANG);
        if (waited == child) return WIFSIGNALED(status) ? 128 + WTERMSIG(status) : WEXITSTATUS(status);
        if (waited < 0 && errno != EINTR) {
            error = "lost track of " + path_to_utf8(program) + ": " + std::generic_category().message(errno);
            return nullopt;
        }
        if (cancel && !kill_time) {
            kill(child, SIGTERM);
            kill_time = chrono::steady_clock::now() + chrono::seconds(3);
        } else if (kill_time && chrono::steady_clock::now() > *kill_time) {
            kill(child, SIGKILL);
        }
        sleep_for(chrono::milliseconds(20));
    }
}

}  // namespace beatdown::platform
