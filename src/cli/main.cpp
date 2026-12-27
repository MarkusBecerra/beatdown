#include <CLI/CLI.hpp>
#include "core/curl_client.hpp"
#include "core/link_runner.hpp"
#include "core/options.hpp"
#include "core/platform/platform.hpp"
#include "core/report.hpp"
#include "core/runner.hpp"
#include "core/settings.hpp"
#include "core/soundcloud.hpp"
#include "core/unicode.hpp"
#include "core/version.hpp"
#include "core/ytdlp_fetcher.hpp"

// main.cpp's own code lives at global scope (not inside `namespace beatdown`), so it can't reach
// core/std_names.hpp's beatdown-scoped using-declarations; core/report.hpp pulls that header in
// transitively for its types, so these just re-expose the handful of std:: names this file itself
// needs, the same way tests/fixtures.hpp does for the test binary's global-scope helpers.
using std::atomic;
using std::cerr;
using std::cout;
using std::exception;
using std::getenv;
using std::optional;
using std::string;

namespace fs = std::filesystem;

// "~/x" is common inside quotes in the PRD's own examples, where the shell does not expand it.
// B1: built with beatdown::path_from_utf8, never the deprecated fs::u8path; HOME/USERPROFILE is
// used as-is since it's the platform's native string, not UTF-8 bytes to reinterpret.
static fs::path expand_tilde(const string& raw_path) {
    if (raw_path.size() >= 2 && raw_path[0] == '~' && (raw_path[1] == '/' || raw_path[1] == '\\')) {
#ifdef _WIN32
        const char* home = getenv("USERPROFILE");  // NOLINT(concurrency-mt-unsafe): runs before any thread starts
#else
        const char* home = getenv("HOME");  // NOLINT(concurrency-mt-unsafe): runs before any thread starts
#endif
        if (home) return fs::path(home) / beatdown::path_from_utf8(raw_path.substr(2));
    }
    return beatdown::path_from_utf8(raw_path);
}

static atomic<bool> g_cancel{false};

// A link instead of a folder: everything run() doesn't need to know about, then run_link().
static int convert_link(const beatdown::Options& options, const string& url, bool use_yt_dlp, const string& yt_dlp,
                        const string& cookies_from_browser, beatdown::Reporter& reporter) {
    string error;
    optional<beatdown::Site> site = beatdown::parse_link(url, error);
    if (!site) { reporter.error(error); return 2; }
    // yt-dlp is the one that can sign in, and saying where it is counts as asking for it.
    if (*site == beatdown::Site::SoundCloud && !use_yt_dlp && yt_dlp.empty() && cookies_from_browser.empty()) {
        auto scratch = beatdown::ScratchFolder::create(error);
        if (!scratch) { reporter.error(error); return 1; }
        beatdown::CurlClient http(g_cancel, beatdown::is_soundcloud_url);
        beatdown::SoundcloudFetcher fetcher(http);
        return beatdown::run_link(options, url, *site, fetcher, *scratch, reporter, g_cancel);
    }
    std::error_code fs_error;
    optional<fs::path> program = yt_dlp.empty() ? beatdown::platform::find_program("yt-dlp") : fs::absolute(expand_tilde(yt_dlp), fs_error);
    if (!program || !fs::is_regular_file(*program, fs_error)) {
        reporter.error(yt_dlp.empty() ? "this link needs yt-dlp, a separate free program, and it isn't on your PATH.\n"
                                        "To install it, run: " + string(beatdown::platform::yt_dlp_install_command()) + "\n"
                                        "Help: https://github.com/MarkusBecerra/beatdown#from-a-link\n"
                                        "If you already have it, say where with --yt-dlp PATH"
                                      : "there is no yt-dlp program at " + yt_dlp);
        return 2;
    }
    auto scratch = beatdown::ScratchFolder::create(error);
    if (!scratch) { reporter.error(error); return 1; }
    auto fetcher = beatdown::make_ytdlp_fetcher(*program, cookies_from_browser, scratch->path(),
                                                 options.encode.format == beatdown::Format::M4a);
    return beatdown::run_link(options, url, *site, *fetcher, *scratch, reporter, g_cancel);
}

// --set-destination: the folder has to pass the same check as one on the command line, so a typo
// shows now rather than at the next conversion.
static int set_destination(const string& folder, beatdown::Reporter& reporter) {
    if (folder.empty()) { reporter.error("--set-destination needs a folder"); return 2; }
    beatdown::Options options;
    std::error_code fs_error;
    options.destination = fs::absolute(expand_tilde(folder), fs_error);
    if (!beatdown::validate_destination(options, reporter)) return 2;
    string error;
    if (!beatdown::save_destination(options.destination, error)) { reporter.error(error); return 1; }
    reporter.notice("From now on, beatdown writes to " + beatdown::path_to_utf8(options.destination) + " unless you give another destination.");
    return 0;
}

// A function-try-block: the catch clauses at the bottom cover the whole body, including CLI11's
// setup calls above the parse, so no exception can reach std::terminate. Past parsing, an
// exception is a bug rather than a usage error, so the handlers say so and exit 1.
int main(int argc, char** argv) try {
    beatdown::platform::console_utf8();
    CLI::App app{"Convert a folder of WAV/AIFF/FLAC/M4A files to 320 kbps MP3 (or FLAC) for rekordbox.", "beatdown"};
    argv = app.ensure_utf8(argv);
    app.set_version_flag("--version", string("beatdown ") + beatdown::version());
    app.get_formatter()->column_width(22);

    beatdown::Options options;
    string source, destination, new_default, format = "mp3", yt_dlp, cookies_from_browser;
    int vbr = -1;
    bool no_recursive = false, use_yt_dlp = false;

    auto* source_opt = app.add_option("source", source, "Folder (or single file) of WAV / AIFF / FLAC / M4A files, or a YouTube or SoundCloud link");
    auto* destination_opt = app.add_option("destination", destination, "Folder to write outputs into; its last component is created if missing (default: the one saved with --set-destination)");
    auto* set_destination_opt = app.add_option("--set-destination", new_default, "Save a folder to use whenever no destination is given, then exit");
    app.add_option("--format", format, "Output format: mp3 (320 kbps CBR), flac (lossless) or, for links only, m4a (the site's own AAC, not re-encoded)")
        ->check(CLI::IsMember({"mp3", "flac", "m4a"}))->default_str("mp3");
    // Task 18 fix round 2: restricted to the settings the content verifier can certify soundly.
    // Below 128 kbps CBR, LAME omits its own Info/LAME tag when it won't fit in one CBR frame, so
    // mpg123 has no gapless data and returns the whole (longer, padded) stream, which always
    // fails the exact-length check; below ~112 kbps, LAME's own encoder lowpass also drops under
    // 16 kHz, so bright material fails the level check even when the length is fine. VBR level 4
    // and 9 similarly fail on real bright-material probes (see the task report for the numbers).
    // None of this is club-quality material at these rates anyway.
    auto* bitrate = app.add_option("--bitrate", options.encode.bitrate, "MP3 CBR bitrate in kbps (128-320: lower isn't club quality and can't be verified reliably)")
        ->check(CLI::IsMember({128, 160, 192, 224, 256, 320}))->default_str("320");
    auto* vbr_opt = app.add_option("--vbr", vbr, "MP3 VBR at LAME quality N (0 = best, 8 = lowest verified) instead of --bitrate")
        ->check(CLI::IsMember({0, 1, 2, 3, 5, 6, 7, 8}));
    bitrate->excludes(vbr_opt);
    app.add_option("--jobs", options.jobs, "Parallel encodes (default: all hardware threads)")->check(CLI::PositiveNumber);
    app.add_flag("--overwrite", options.overwrite, "Re-encode even if the output already exists");
    app.add_flag("--no-recursive", no_recursive, "Only the top level of <source>");
    app.add_flag("--tag-from-name", options.tag_from_name, "Derive Artist/Title from \"Artist - Title\" filenames when the source is untagged");
    // Repeatable, one value per occurrence: allow_extra_args(false) stops a single "--strip-suffix
    // X" from also swallowing a following bare token; ->expected(1) is deliberately NOT set here —
    // it would cap the *total* values received across every occurrence at 1 (CLI11's default
    // MultiOptionPolicy::Throw compares the combined count against expected_max_), so a second
    // "--strip-suffix Y" would fail to parse with "At most 1 required but received 2" instead of
    // appending a second entry.
    app.add_option("--strip-suffix", options.strip_suffixes, "Drop trailing text from the derived Title (repeatable)")->allow_extra_args(false);
    app.add_flag("--use-yt-dlp", use_yt_dlp, "Download SoundCloud links with yt-dlp too, instead of beatdown's own downloader");
    app.add_option("--yt-dlp", yt_dlp, "Where the yt-dlp program is (default: the one on your PATH); implies --use-yt-dlp");
    app.add_option("--cookies-from-browser", cookies_from_browser, "Download links signed in as you are in this browser, e.g. firefox (passed on to yt-dlp)");
    app.add_flag("--dry-run", options.dry_run, "Show the plan, write nothing");
    auto* quiet = app.add_flag("--quiet", options.quiet, "Only the summary and failures");
    auto* verbose = app.add_flag("--verbose", options.verbose, "Encoder settings and skipped files");
    quiet->excludes(verbose);

    try {
        app.parse(argc, argv);
        // It goes alone: any other option would be ignored, and --dry-run would be a false promise.
        if (set_destination_opt->count() > 0)
            for (const CLI::Option* option : app.get_options())
                if (option != set_destination_opt && option->count() > 0) throw CLI::ExcludesError("--set-destination", option->get_name());
        // Not ->required(), because --set-destination goes without a source.
        if (source_opt->count() == 0 && set_destination_opt->count() == 0) throw CLI::RequiredError("source");
    } catch (const CLI::CallForHelp& help) {
        return app.exit(help);
    } catch (const CLI::CallForVersion& version) {
        return app.exit(version);
    } catch (const CLI::ParseError& parse_error) {
        app.exit(parse_error);
        return 2;
    }

    options.encode.format = format == "flac" ? beatdown::Format::Flac : format == "m4a" ? beatdown::Format::M4a : beatdown::Format::Mp3;
    if (vbr >= 0) options.encode.vbr = vbr;
    options.recursive = !no_recursive;

    beatdown::platform::install_interrupt_handler(g_cancel);
    beatdown::ConsoleReporter reporter(cout, options.quiet, options.verbose);
    if (set_destination_opt->count() > 0) return set_destination(new_default, reporter);
    // "$UNSET" on the command line is a mistake, not a request for the default. It has to stop here:
    // on macOS, fs::absolute("") is the current folder, so beatdown would read or write there.
    for (const CLI::Option* option : {source_opt, destination_opt})
        if (option->count() > 0 && option->as<string>().empty()) { reporter.error("the " + option->get_name() + " is empty"); return 2; }
    if (destination_opt->count() > 0) {
        options.destination = expand_tilde(destination);
    } else {
        string error;
        optional<fs::path> saved = beatdown::saved_destination(error);
        if (!saved) {
            reporter.error(!error.empty() ? error : "no destination folder given. Add one after the source, or save one for every run:\n"
                                                    "beatdown --set-destination FOLDER");
            return 2;
        }
        options.destination = *saved;
        if (!options.quiet) reporter.notice("Saving to " + beatdown::path_to_utf8(*saved));
    }
    if (beatdown::is_url(source)) return convert_link(options, source, use_yt_dlp, yt_dlp, cookies_from_browser, reporter);
    if (options.encode.format == beatdown::Format::M4a) {
        reporter.error("--format m4a only works with a YouTube or SoundCloud link; use mp3 or flac for files");
        return 2;
    }
    options.source = expand_tilde(source);
    return beatdown::run(options, reporter, g_cancel);
} catch (const exception& caught) {
    cerr << "beatdown: internal error: " << caught.what() << "\n";
    return 1;
} catch (...) {
    cerr << "beatdown: internal error: unknown exception\n";
    return 1;
}
