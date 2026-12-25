#pragma once
#include <cstdint>
#include "core/std_names.hpp"
#include "core/tags.hpp"

// Reading what SoundCloud's website sends its own player. Everything here is a pure function of
// text that came off the network, so none of it is trusted: a malformed document gives an error,
// never a crash, and a URL is only followed if it is https on one of SoundCloud's own hosts.
namespace beatdown {

// A link to one track in the form SoundCloud's API accepts: https://soundcloud.com/artist/track,
// plus the s-... token of a private share link. Tracking parameters are dropped, and www. and m.
// become the plain host (the API answers 404 to m.). nullopt for anything else, sets included.
optional<string> canonical_track_link(string_view link);

// on.soundcloud.com/..., what the phone app's share button gives. It redirects to the real
// link. Returns the address to request, nullopt for anything else.
optional<string> canonical_short_link(string_view link);

// https, on soundcloud.com, soundcloud.cloud or sndcdn.com or a subdomain of one.
bool is_soundcloud_url(string_view url);

// The id the web player identifies itself with. It changes, so it's read from the site each time:
// from the front page's embedded data or, failing that, from one of the page's scripts.
optional<string> client_id_from_page(string_view html);
optional<string> client_id_from_script(string_view javascript);
vector<string> script_urls(string_view html);   // SoundCloud's own scripts only, in page order

struct SoundcloudTrack {
    string id;
    bool has_original = false;   // the artist lets signed-in listeners download the uploaded file
    Tags tags;
    double seconds = 0;
    int kbps = 0;             // of the stream picked below; SoundCloud calls it aac_160k and so on
    string stream_url;        // API address that answers with the stream's playlist
    string authorization;     // goes back to the API with stream_url
    string secret_token;      // private share links only
};

// Reads the API's description of a track and picks its best stream. Tracks beatdown can't save
// whole give an error that says why: copy-protected, preview only, blocked in this country.
optional<SoundcloudTrack> parse_soundcloud_track(string_view json, string& error);

// The {"url": "..."} the API answers a stream_url with.
optional<string> parse_stream_location(string_view json);

struct HlsPlaylist {
    string init_url;              // the MP4 header
    vector<string> segment_urls;  // the audio, in order
    double seconds = 0;
};

optional<HlsPlaylist> parse_hls_playlist(string_view text, string& error);

// Whether `bytes` is a complete run of MP4 boxes that includes every one of `required`. A piece
// cut short in transit, or an error page sent in place of one, isn't.
bool has_mp4_boxes(string_view bytes, const vector<string_view>& required);

string url_encode(string_view text);

}  // namespace beatdown
