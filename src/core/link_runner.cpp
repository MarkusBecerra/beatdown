#include "core/link_runner.hpp"
#include "core/runner.hpp"
#include "core/space.hpp"
#include "core/unicode.hpp"

namespace beatdown {

unique_ptr<ScratchFolder> ScratchFolder::create(string& error) {
    error_code fs_error;
    fs::path base = fs::temp_directory_path(fs_error);
    std::random_device random;
    for (int attempt = 0; attempt < 10 && !fs_error; ++attempt) {
        fs::path path = base / ("beatdown-" + to_string(random()) + to_string(random()));
        if (!fs::create_directory(path, fs_error)) continue;   // false without an error: the name is taken
        unique_ptr<ScratchFolder> folder(new ScratchFolder(path));
        fs::permissions(path, fs::perms::owner_all, fs_error);
        if (!fs_error) return folder;
    }
    error = "cannot create a temporary folder" + (fs_error ? ": " + fs_error.message() : string());
    return nullptr;
}

ScratchFolder::~ScratchFolder() {
    error_code ignored;
    fs::remove_all(path_, ignored);
}

namespace {

string codec_name(const string& codec) {
    if (codec.starts_with("mp4a") || codec.starts_with("aac")) return "AAC";
    if (codec == "opus") return "Opus";
    if (codec == "mp3") return "MP3";
    return codec;
}

string quality_warning(const RemoteTrack& track, Format format) {
    if (track.original)
        return "SoundCloud has the file the artist uploaded, so beatdown will use that. If they uploaded an MP3, it's still lossy.";
    const char* site = track.site == Site::YouTube ? "YouTube" : "SoundCloud";
    string details = codec_name(track.codec);
    if (track.kbps > 0) details += (details.empty() ? "about " : ", about ") + to_string(track.kbps) + " kbps";
    string warning = string("Warning: this is lossy audio from ") + site + (details.empty() ? "" : " (" + details + ")") +
                     ". It won't sound as good as a WAV or FLAC of the same track.";
    if (format == Format::Mp3) warning += " An MP3 compresses it a second time; --format flac or m4a doesn't.";
    if (format == Format::M4a) warning += " The M4A keeps it exactly as the site sent it.";
    if (!track.hint.empty()) warning += "\n" + track.hint;
    return warning;
}

int stop(const string& error, const atomic<bool>& cancel, Reporter& reporter) {
    if (!cancel) {
        reporter.error(error);
        return 1;
    }
    Summary summary;
    summary.interrupted = true;
    summary.cancelled = 1;
    reporter.summary(summary);
    return summary.exit_code();
}

}  // namespace

int run_link(const Options& options, const string& url, Site site, Fetcher& fetcher, const ScratchFolder& scratch,
             Reporter& reporter, atomic<bool>& cancel) {
    Options link_options = options;
    error_code fs_error;
    link_options.destination = fs::absolute(options.destination, fs_error);
    // run() checks this too, but a missing drive should be reported before the download.
    if (!validate_destination(link_options, reporter)) return 2;

    string error;
    optional<RemoteTrack> track = fetcher.resolve(url, site, cancel, error);
    if (!track) return stop(error, cancel, reporter);
    const string stem = link_file_stem(track->tags.artist, track->tags.title.value_or(""), track->id);
    reporter.notice("Found \"" + stem + "\"");
    reporter.notice(quality_warning(*track, options.encode.format));
    reporter.notice("Only download music you have permission to use.");

    Job job;
    job.source = path_from_utf8(stem);
    job.output = link_options.destination / path_from_utf8(stem + options.output_extension());
    job.source_bytes = static_cast<int64_t>(track->seconds * track->kbps * 125.0);
    const bool exists = !options.overwrite && fs::exists(job.output, fs_error);
    AudioInfo guess;   // close enough for an estimate: the sites stream stereo at 44.1 or 48 kHz, decoded to float
    guess.channels = 2;
    guess.sample_rate = 48000;
    guess.bits = 32;
    guess.frames = static_cast<int64_t>(track->seconds * guess.sample_rate);
    const bool copied = options.encode.format == Format::M4a && job.source_bytes > 0;   // so the size is known
    const int64_t estimate = copied ? job.source_bytes : estimate_output_bytes(guess, options.encode);
    if (!exists && !has_free_space(link_options, estimate, reporter)) return 1;
    if (exists || options.dry_run) {
        Plan plan;
        Summary summary;
        summary.dry_run = options.dry_run;
        if (exists) {
            job.note = "output exists";
            plan.skipped.push_back(job);
            summary.skipped = 1;
        } else {
            plan.to_convert.push_back(job);
            summary.would_convert = 1;
        }
        reporter.plan(plan, options.effective_jobs(), link_options);
        if (exists) {
            reporter.skipped(job);
        } else {
            reporter.would_convert(job, estimate);
        }
        reporter.summary(summary);
        return 0;
    }

    reporter.notice("Downloading...");
    optional<fs::path> file = fetcher.fetch(*track, scratch.path(), stem, cancel, error);
    if (!file) return stop(error, cancel, reporter);
    link_options.source = *file;
    link_options.link = LinkSource{track->tags, track->seconds};
    return run(link_options, reporter, cancel);
}

}  // namespace beatdown
