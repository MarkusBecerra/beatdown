#include "core/soundcloud.hpp"

namespace beatdown {

namespace {

constexpr size_t kMaxText = 16 * 1024 * 1024;    // pages, scripts, playlists, API replies
constexpr size_t kMaxPiece = 32 * 1024 * 1024;   // ten seconds of audio is about 200 KB
constexpr double kLengthToleranceSeconds = 1.0;  // playlist against track; they agreed within 1 ms when measured

string describe(const HttpResponse& response) {
    if (!response.error.empty()) return "can't reach SoundCloud: " + response.error;
    if (response.status == 429) return "SoundCloud says there have been too many requests; try again later";
    return "SoundCloud answered with an error (HTTP " + to_string(response.status) + ")";
}

}  // namespace

bool SoundcloudFetcher::find_client_id(string& error) {
    client_id_.clear();
    const HttpResponse page = http_.get("https://soundcloud.com/", kMaxText);
    if (!page.ok()) { error = describe(page); return false; }
    if (auto id = client_id_from_page(page.body)) { client_id_ = *id; return true; }

    // The id has been in the last script on the page, so that's where to look first.
    const vector<string> scripts = script_urls(page.body);
    for (auto url = scripts.rbegin(); url != scripts.rend(); ++url) {
        const HttpResponse script = http_.get(*url, kMaxText);
        if (!script.ok()) continue;
        if (auto id = client_id_from_script(script.body)) { client_id_ = *id; return true; }
    }
    error = "can't find SoundCloud's client id; the site has probably changed, so beatdown needs an update";
    return false;
}

HttpResponse SoundcloudFetcher::api_get(const string& url, const string& query, string& error) {
    HttpResponse response;
    for (const bool first_try : {true, false}) {
        if (client_id_.empty() && !find_client_id(error)) return {};
        const char separator = url.find('?') == string::npos ? '?' : '&';
        response = http_.get(url + separator + query + "client_id=" + client_id_, kMaxText);
        if (!first_try || (response.status != 401 && response.status != 403)) break;
        client_id_.clear();
    }
    if (!response.ok()) error = describe(response);
    return response;
}

optional<SoundcloudTrack> SoundcloudFetcher::resolve(const string& link, string& error) {
    auto canonical = canonical_track_link(link);
    if (!canonical && is_soundcloud_short_link(link)) {
        const size_t scheme = link.find("://");
        const HttpResponse target = http_.get("https://" + (scheme == string::npos ? link : link.substr(scheme + 3)), kMaxText);
        if (!target.ok()) { error = describe(target); return nullopt; }
        canonical = canonical_track_link(target.final_url);
    }
    if (!canonical) { error = "not a link to a SoundCloud track"; return nullopt; }

    const HttpResponse reply = api_get("https://api-v2.soundcloud.com/resolve", "url=" + url_encode(*canonical) + "&", error);
    if (reply.status == 404) error = "SoundCloud has no track at that link (removed, or private?)";
    if (!reply.ok()) return nullopt;
    return parse_soundcloud_track(reply.body, error);
}

bool SoundcloudFetcher::fetch(const SoundcloudTrack& track, const fs::path& out, const atomic<bool>& cancel, string& error) {
    string query;
    if (!track.authorization.empty()) query += "track_authorization=" + url_encode(track.authorization) + "&";
    if (!track.secret_token.empty()) query += "secret_token=" + url_encode(track.secret_token) + "&";
    const HttpResponse location = api_get(track.stream_url, query, error);
    if (!location.ok()) return false;
    const auto playlist_url = parse_stream_location(location.body);
    if (!playlist_url) { error = "SoundCloud sent a reply beatdown doesn't understand"; return false; }

    const HttpResponse text = http_.get(*playlist_url, kMaxText);
    if (!text.ok()) { error = describe(text); return false; }
    const auto playlist = parse_hls_playlist(text.body, error);
    if (!playlist) return false;
    // A preview or a cut-off playlist would otherwise be saved as if it were the track.
    if (fabs(playlist->seconds - track.seconds) > kLengthToleranceSeconds) {
        char message[128];
        snprintf(message, sizeof message, "SoundCloud's stream is %.1f s long, but the track is %.1f s", playlist->seconds, track.seconds);
        error = message;
        return false;
    }

    error_code exists_error;
    if (fs::exists(fs::symlink_status(out, exists_error))) { error = "the file to download to already exists"; return false; }
    if (write_stream(*playlist, out, cancel, error)) return true;
    error_code ignored_error;
    fs::remove(out, ignored_error);
    return false;
}

bool SoundcloudFetcher::write_stream(const HlsPlaylist& playlist, const fs::path& out, const atomic<bool>& cancel, string& error) {
    ofstream file(out, ios::binary);
    if (!file) { error = "can't create the file to download to"; return false; }
    auto append = [&](const string& url, const vector<string_view>& boxes) {
        if (cancel) { error = "cancelled"; return false; }
        const HttpResponse piece = http_.get(url, kMaxPiece);
        if (!piece.ok()) { error = describe(piece); return false; }
        if (!has_mp4_boxes(piece.body, boxes)) { error = "part of SoundCloud's stream arrived damaged"; return false; }
        file.write(piece.body.data(), static_cast<streamsize>(piece.body.size()));
        if (!file) { error = "can't write the download (disk full?)"; return false; }
        return true;
    };
    if (!append(playlist.init_url, {"ftyp", "moov"})) return false;
    for (const string& url : playlist.segment_urls)
        if (!append(url, {"moof", "mdat"})) return false;
    file.close();
    if (!file) { error = "can't write the download (disk full?)"; return false; }
    return true;
}

}  // namespace beatdown
