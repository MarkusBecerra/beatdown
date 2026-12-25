#pragma once
#include <cstdint>
#include "core/std_names.hpp"
#include "core/tags.hpp"

namespace beatdown {

enum class Format { Mp3, Flac, M4a };   // M4a copies AAC as it is, so it's for links only

struct EncodeSettings {
    Format format = Format::Mp3;
    int bitrate = 320;          // CBR kbps, used when vbr is unset (R7, R27)
    optional<int> vbr;          // LAME VBR quality 0..9 when set (R27)
};

// Set when the source file was downloaded from a YouTube or SoundCloud link rather than picked by
// the user. It is what allows lossy sources that a local conversion refuses.
struct LinkSource {
    Tags tags;             // what the site says; the file's own tags win over these
    double seconds = 0.0;  // the length the site gives, 0 if it doesn't say; catches a cut-off download
};

struct Options {
    fs::path source;
    fs::path destination;
    EncodeSettings encode;
    int jobs = 0;               // 0 = hardware concurrency (R13)
    bool overwrite = false;     // R12
    bool recursive = true;      // R1
    bool tag_from_name = false; // R9
    vector<string> strip_suffixes; // R9
    bool dry_run = false;       // R15
    bool quiet = false;         // R20
    bool verbose = false;       // R20
    optional<LinkSource> link;  // set by run_link() only
    optional<int64_t> space_override_available;  // tests only: pretend this many bytes are free

    int effective_jobs() const {
        if (jobs > 0) return jobs;
        unsigned hardware_threads = thread::hardware_concurrency();
        return hardware_threads == 0 ? 1 : static_cast<int>(hardware_threads);
    }
    const char* output_extension() const {
        switch (encode.format) {
            case Format::Flac: return ".flac";
            case Format::M4a: return ".m4a";
            case Format::Mp3: break;
        }
        return ".mp3";
    }
};

}  // namespace beatdown
