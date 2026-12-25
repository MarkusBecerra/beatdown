#include "core/soundcloud.hpp"
#include <ranges>
#include "core/unicode.hpp"

namespace beatdown {

namespace {

constexpr size_t kMaxText = size_t{16} * 1024 * 1024;    // pages, scripts, playlists, API replies
constexpr size_t kMaxPiece = size_t{32} * 1024 * 1024;   // ten seconds of audio is about 200 KB
constexpr double kLengthToleranceSeconds = 1.0;  // playlist against track; they agreed within 1 ms when measured

string describe(const HttpResponse& response) {
    if (!response.error.empty()) return "can't reach SoundCloud: " + response.error;
    if (response.status == 429) return "SoundCloud says there have been too many requests; try again later";
    return "SoundCloud answered with an error (HTTP " + to_string(response.status) + ")";
}

// Deletes a file when the unique_ptr holding it goes out of scope (a move-only scope guard).
struct RemoveFile { void operator()(const fs::path* path) const { error_code ignored_error; fs::remove(*path, ignored_error); } };

}  // namespace

HttpResponse SoundcloudFetcher::get(const string& url, size_t max_bytes) {
    HttpResponse response = http_.get(url, max_bytes);
    if (response.ok() && !is_soundcloud_url(response.final_url)) return {0, "", "", "it redirected to another site"};
    return response;
}

bool SoundcloudFetcher::find_client_id(const string& refused, string& error) {
    client_id_.clear();
    const HttpResponse page = get("https://soundcloud.com/", kMaxText);
    if (!page.ok()) { error = describe(page); return false; }
    if (auto id = client_id_from_page(page.body); id && *id != refused) { client_id_ = *id; return true; }

    // The id has been in the last script on the page, so that's where to look first.
    const vector<string> scripts = script_urls(page.body);
    for (const string& url : std::views::reverse(scripts)) {
        const HttpResponse script = get(url, kMaxText);
        if (!script.ok()) continue;
        if (auto id = client_id_from_script(script.body); id && *id != refused) { client_id_ = *id; return true; }
    }
    error = "can't find a client id that SoundCloud accepts; the site has probably changed, so beatdown needs an update";
    return false;
}

HttpResponse SoundcloudFetcher::api_get(const string& url, const string& query, string& error) {
    HttpResponse response;
    string refused;
    for (const bool first_try : {true, false}) {
        if (client_id_.empty() && !find_client_id(refused, error)) {
            if (!refused.empty()) error = describe(response);   // the refusal says more than the lack of another id
            return {};
        }
        const char separator = url.find('?') == string::npos ? '?' : '&';
        response = get(url + separator + query + "client_id=" + client_id_, kMaxText);
        if (!first_try || (response.status != 401 && response.status != 403)) break;
        refused = std::exchange(client_id_, "");
    }
    if (!response.ok()) error = describe(response);
    return response;
}

optional<RemoteTrack> SoundcloudFetcher::resolve(const string& url, Site site, const atomic<bool>& cancel, string& error) {
    if (cancel) { error = "cancelled"; return nullopt; }
    auto found = look_up(url, error);
    if (!found) return nullopt;
    RemoteTrack track;
    track.url = url;
    track.site = site;
    track.id = found->id;
    track.tags = found->tags;
    if (!track.tags.title) track.tags.title = "SoundCloud track " + found->id;
    track.seconds = found->seconds;
    track.codec = "aac";
    track.kbps = found->kbps;
    if (found->has_original)
        track.hint = "The artist's original file is there for signed-in users: try --cookies-from-browser with the browser you use SoundCloud in, and --format mp3 or flac. That needs yt-dlp.";
    found_url_ = url;
    found_ = std::move(*found);
    return track;
}

optional<fs::path> SoundcloudFetcher::fetch(const RemoteTrack& track, const fs::path& dir, const string& stem,
                                            const atomic<bool>& cancel, string& error) {
    if (track.url != found_url_ && !resolve(track.url, track.site, cancel, error)) return nullopt;
    fs::path out = dir / path_from_utf8(stem + ".m4a");
    return save(found_, out, cancel, error) ? optional(out) : nullopt;
}

optional<SoundcloudTrack> SoundcloudFetcher::look_up(const string& link, string& error) {
    auto canonical = canonical_track_link(link);
    if (auto short_link = canonical_short_link(link); short_link && !canonical) {
        const HttpResponse target = get(*short_link, kMaxText);
        if (!target.ok()) { error = describe(target); return nullopt; }
        canonical = canonical_track_link(target.final_url);
    }
    if (!canonical) { error = "not a link to a SoundCloud track"; return nullopt; }

    const HttpResponse reply = api_get("https://api-v2.soundcloud.com/resolve", "url=" + url_encode(*canonical) + "&", error);
    if (reply.status == 404) error = "SoundCloud has no track at that link (removed, or private?)";
    if (!reply.ok()) return nullopt;
    return parse_soundcloud_track(reply.body, error);
}

bool SoundcloudFetcher::save(const SoundcloudTrack& track, const fs::path& out, const atomic<bool>& cancel, string& error) {
    string query;
    if (!track.authorization.empty()) query += "track_authorization=" + url_encode(track.authorization) + "&";
    if (!track.secret_token.empty()) query += "secret_token=" + url_encode(track.secret_token) + "&";
    const HttpResponse location = api_get(track.stream_url, query, error);
    if (!location.ok()) return false;
    const auto playlist_url = parse_stream_location(location.body);
    if (!playlist_url) { error = "SoundCloud sent a reply beatdown doesn't understand"; return false; }

    const HttpResponse text = get(*playlist_url, kMaxText);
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
    fs::path part = out;
    part += ".part";
    unique_ptr<const fs::path, RemoveFile> remove_part{&part};   // after the rename there's nothing left to remove
    if (!write_stream(*playlist, part, cancel, error)) return false;
    error_code rename_error;
    fs::rename(part, out, rename_error);
    if (rename_error) { error = "can't rename the finished download: " + rename_error.message(); return false; }
    return true;
}

bool SoundcloudFetcher::write_stream(const HlsPlaylist& playlist, const fs::path& out, const atomic<bool>& cancel, string& error) {
    ofstream file(out, ios::binary);
    if (!file) { error = "can't create the file to download to"; return false; }
    auto append = [&](const string& url, const vector<string_view>& boxes) {
        if (cancel) { error = "cancelled"; return false; }
        const HttpResponse piece = get(url, kMaxPiece);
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
