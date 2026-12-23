#pragma once
#include "core/http.hpp"
#include "core/soundcloud_parse.hpp"
#include "core/std_names.hpp"

namespace beatdown {

// Saves the audio SoundCloud streams, the way its own web player gets it: no account, no official
// API, and the AAC exactly as served, never re-encoded. Copy-protected tracks are refused.
class SoundcloudFetcher {
public:
    explicit SoundcloudFetcher(HttpClient& http) : http_(http) {}

    // Looks up a pasted link: the track's tags, length and best stream. Downloads no audio.
    optional<SoundcloudTrack> resolve(const string& link, string& error);

    // Writes the stream to `out`, a fragmented MP4 (.m4a) that must not exist yet. Any failure,
    // cancellation included, deletes it again: a file that is there is the whole track.
    bool fetch(const SoundcloudTrack& track, const fs::path& out, const atomic<bool>& cancel, string& error);

private:
    bool find_client_id(string& error);
    // GET on the API with the client id added; looks up a fresh id once if this one is refused.
    HttpResponse api_get(const string& url, const string& query, string& error);
    bool write_stream(const HlsPlaylist& playlist, const fs::path& out, const atomic<bool>& cancel, string& error);

    HttpClient& http_;
    string client_id_;
};

}  // namespace beatdown
