#pragma once
#include "core/link.hpp"
#include "core/std_names.hpp"
#include "core/tags.hpp"

namespace beatdown {

struct RemoteTrack {
    string url;
    Site site = Site::YouTube;
    string id;
    Tags tags;               // title is always set
    double seconds = 0.0;    // 0 if the site doesn't say
    string codec;            // as the site names it ("opus", "mp4a.40.2"); may be empty
    int kbps = 0;            // 0 if unknown
    string hint;             // how to get better audio than this, if the fetcher knows of a way
    bool original = false;   // the file the artist uploaded, not a stream made from it
};

// Gets the audio behind a link. yt-dlp is the only implementation; the interface is here so that
// beatdown's own downloader can replace it later (issues #29 and #30).
class Fetcher {
public:
    virtual ~Fetcher() = default;
    // Looks the track up without downloading it. nullopt with `error` set on failure or cancel.
    virtual optional<RemoteTrack> resolve(const string& url, Site site, const atomic<bool>& cancel, string& error) = 0;
    // Downloads the audio into the existing folder `dir`, byte for byte as the site served it, and
    // returns the file. Its name is `stem` plus an extension. nullopt with `error` set on failure
    // or cancel.
    virtual optional<fs::path> fetch(const RemoteTrack& track, const fs::path& dir, const string& stem,
                                     const atomic<bool>& cancel, string& error) = 0;
};

}  // namespace beatdown
