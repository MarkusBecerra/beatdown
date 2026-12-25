#include "core/converter.hpp"
#include <cerrno>
#include <cstdio>
#include <limits>
#include <random>
#include <system_error>
#include "core/content_check.hpp"
#include "core/encoder.hpp"
#include "core/mp3_parse.hpp"
#include "core/space.hpp"
#include "core/std_names.hpp"
#include "core/unicode.hpp"
#include "core/verifier.hpp"

namespace beatdown {

fs::path temp_path_for(const fs::path& output) {
    thread_local mt19937_64 rng{random_device{}()};
    char hex[9];
    snprintf(hex, sizeof hex, "%08x", static_cast<unsigned>(rng() & 0xFFFFFFFFu));
    return output.parent_path() / path_from_utf8(".beatdown-" + path_to_utf8(output.filename()) + "." + hex + ".part");
}

Tags resolve_tags(const Decoder& decoder, const Options& options) {
    Tags tags = decoder.tags();
    if (options.link) tags = merge_tags(tags, options.link->tags);
    if (!options.tag_from_name) return tags;
    Tags derived = tags_from_filename(path_to_utf8(decoder.path().stem()));
    if (derived.title) derived.title = strip_suffixes(*derived.title, options.strip_suffixes);
    return merge_tags(tags, derived);
}

bool looks_like_disk_full(const string& error, int64_t available, int64_t estimated) {
    if (available < estimated) return true;
    return error.find("No space left") != string::npos || error.find("not enough space") != string::npos
        || error.find("There is not enough space") != string::npos;
}

FileResult convert_one(const Job& job, const Options& options, const atomic<bool>& cancel) {
    FileResult result;
    result.job = job;
    auto start_time = chrono::steady_clock::now();
    auto done = [&](Outcome outcome, string error_message = "") {
        result.outcome = outcome;
        result.error = std::move(error_message);
        result.elapsed = chrono::duration_cast<chrono::milliseconds>(chrono::steady_clock::now() - start_time);
        return result;
    };
    if (cancel.load()) return done(Outcome::Cancelled);

    string error_message;
    auto decoder = Decoder::open(job.source, error_message);
    if (!decoder) return done(Outcome::Failed, error_message);
    // Task 18 fix round 2: a source already coded as MP3 (however it's named -- an MP3 renamed
    // to .wav still decodes as MPEG) is refused outright rather than re-encoded, for either
    // output format: re-encoding lossy audio compounds its losses for no benefit.
    // The same goes for Opus. A link is the exception: the site has nothing better to offer.
    if (!options.link && decoder->info().is_mpeg()) return done(Outcome::Failed, "source is MP3 data — not re-encoding lossy audio");
    if (!options.link && decoder->info().is_opus()) return done(Outcome::Failed, "source is Opus audio — not re-encoding lossy audio");

    error_code fs_error;
    fs::create_directories(job.output.parent_path(), fs_error);
    if (fs_error) return done(Outcome::Failed, "cannot create " + path_to_utf8(job.output.parent_path()) + ": " + fs_error.message());

    fs::path tmp = temp_path_for(job.output);
    // Deletes the temp file on every early return. A unique_ptr with a custom deleter is a ready-made
    // scope guard: it's move-only, and release() disarms it once the file has been renamed into place.
    struct RemoveFile { void operator()(const fs::path* path) const { error_code ignored_error; fs::remove(*path, ignored_error); } };
    unique_ptr<const fs::path, RemoveFile> cleanup{&tmp};

    Tags tags = resolve_tags(*decoder, options);
    auto encoder = make_encoder(options.encode);
    string log;
    if (options.verbose && !decoder->info().ffmpeg_decoder.empty()) log = "decoder: " + decoder->info().ffmpeg_decoder + " (FFmpeg), ";
    string encode_error = encoder->encode(*decoder, tmp, tags, cancel, options.verbose ? &log : nullptr);
    result.verbose_log = log;
    if (encode_error == "cancelled") return done(Outcome::Cancelled);
    if (!encode_error.empty()) {
        // A write that fails for lack of space is reported so the runner can stop the batch (R28).
        error_code space_error;
        auto space_info = fs::space(job.output.parent_path(), space_error);
        int64_t estimated = estimate_output_bytes(decoder->info(), options.encode);
        int64_t available = space_error ? numeric_limits<int64_t>::max() : static_cast<int64_t>(space_info.available);
        result.disk_full = looks_like_disk_full(encode_error, available, estimated);
        return done(Outcome::Failed, encode_error);
    }
    // The encoders stop at the first read that returns nothing, which is also how a decoder that
    // gave up partway through (a damaged M4A) looks to them -- this is where the two differ.
    if (!decoder->read_error().empty()) return done(Outcome::Failed, "cannot decode source: " + decoder->read_error());
    // A cut-off download can still be a well-formed file, so only the site's own length gives it
    // away. The site may round that to a whole second; 2 s leaves room for that and for padding.
    const double decoded_seconds = double(decoder->frames_read()) / decoder->info().sample_rate;
    if (options.link && decoded_seconds + 2.0 < options.link->seconds) {
        char message[96];
        snprintf(message, sizeof message, "the download is incomplete: %.1f s of %.1f s", decoded_seconds, options.link->seconds);
        return done(Outcome::Failed, message);
    }
    AudioInfo source_info = decoder->info();
    if (source_info.is_mpeg()) {
        // libsndfile stops where an MP3's length header (or, without one, its own estimate) says the
        // audio ends. That can be too early, so count the frames that are really there.
        Mp3Info mp3;
        if (parse_mp3(job.source, mp3, error_message) && decoded_seconds + 1.0 < mp3.duration_seconds())
            return done(Outcome::Failed, "cannot read this MP3 to its end: its header gives the wrong length, or none");
        source_info.frames = decoder->frames_read();
    }
    string verify_error = verify_output(tmp, options.encode, source_info);
    if (!verify_error.empty()) return done(Outcome::Failed, "verification failed: " + verify_error);
    ContentCheckResult content_check = verify_content(tmp, options.encode, job.source);
    if (!content_check.error.empty()) return done(Outcome::Failed, "verification failed: " + content_check.error);
    result.peak_dbfs = content_check.peak_dbfs;

    auto src_mtime = fs::last_write_time(job.source, fs_error);
    if (fs_error) return done(Outcome::Failed, "cannot read source modification time: " + fs_error.message());
    fs::last_write_time(tmp, src_mtime, fs_error);
    if (fs_error) return done(Outcome::Failed, "cannot set modification time: " + fs_error.message());
    // Replaces an existing output (--overwrite) atomically on POSIX and with MSVC's std::filesystem.
    fs::rename(tmp, job.output, fs_error);
    if (fs_error) return done(Outcome::Failed, "cannot rename to " + path_to_utf8(job.output) + ": " + fs_error.message());
    (void)cleanup.release();
    result.output_bytes = static_cast<int64_t>(fs::file_size(job.output, fs_error));
    return done(Outcome::Converted);
}

}  // namespace beatdown
