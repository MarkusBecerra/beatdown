#pragma once
#include "core/fetcher.hpp"
#include "core/http.hpp"
#include "core/soundcloud_parse.hpp"
#include "core/std_names.hpp"

namespace beatdown {

// Saves the audio SoundCloud streams, the way its own web player gets it: no account, no official
// API, and the AAC exactly as served, never re-encoded. Copy-protected tracks are refused.
class SoundcloudFetcher : public Fetcher {
public:
    explicit SoundcloudFetcher(HttpClient& http) : http_(http) {}

    optional<RemoteTrack> resolve(const string& url, Site site, const atomic<bool>& cancel, string& error) override;

    // Saves the stream as a fragmented MP4 (.m4a). It's written under a temporary name and renamed
    // once complete, so a file without ".part" is the whole track. `dir` must be a folder nothing
    // else writes to.
    optional<fs::path> fetch(const RemoteTrack& track, const fs::path& dir, const string& stem,
                             const atomic<bool>& cancel, string& error) override;

private:
    optional<SoundcloudTrack> look_up(const string& link, string& error);
    bool save(const SoundcloudTrack& track, const fs::path& out, const atomic<bool>& cancel, string& error);
    // http_.get(), with a response that ended up on somebody else's host turned into an error.
    HttpResponse get(const string& url, size_t max_bytes);
    // `refused` is an id the API has just turned down, which is passed over.
    bool find_client_id(const string& refused, string& error);
    // GET on the API with the client id added; looks up a fresh id once if this one is refused.
    HttpResponse api_get(const string& url, const string& query, string& error);
    bool write_stream(const HlsPlaylist& playlist, const fs::path& out, const atomic<bool>& cancel, string& error);

    HttpClient& http_;
    string client_id_;
    // What the last resolve() found, for the fetch() that follows it.
    string found_url_;
    SoundcloudTrack found_;
};

}  // namespace beatdown
