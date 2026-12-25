#include "core/soundcloud_parse.hpp"
#include <charconv>
#include <locale>
#include <nlohmann/json.hpp>
#include "core/unicode.hpp"

namespace beatdown {

namespace {

using nlohmann::json;

constexpr string_view kHttps = "https://";

bool is_alnum(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

string lower(string_view text) {
    string out(text);
    for (char& c : out) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

struct SplitUrl {
    string host;        // lower case
    string_view path;   // without the leading slash, query or fragment
};

// https URLs only. A port, a user name or any character that has no business in a URL is refused
// rather than interpreted, so this can't disagree with the HTTP library about which host is meant.
optional<SplitUrl> split_https(string_view url) {
    for (char c : url) if (c <= ' ' || c == '\\' || c == '"' || c == '\x7f') return nullopt;
    if (lower(url.substr(0, kHttps.size())) != kHttps) return nullopt;
    url.remove_prefix(kHttps.size());
    const size_t host_end = std::min(url.find_first_of("/?#"), url.size());
    SplitUrl split{lower(url.substr(0, host_end)), url.substr(host_end)};
    for (char c : split.host) if (!is_alnum(c) && c != '.' && c != '-') return nullopt;
    split.path = split.path.substr(0, split.path.find_first_of("?#"));
    if (split.path.starts_with('/')) split.path.remove_prefix(1);
    return split;
}

// People paste links without the scheme, or with http.
string with_https(string_view link) {
    const string start = lower(link.substr(0, 8));
    if (start.starts_with("https://")) return string(link);
    if (start.starts_with("http://")) link.remove_prefix(7);
    return string(kHttps) + string(link);
}

bool is_slug(string_view text) {
    if (text.empty()) return false;
    for (char c : text) if (!is_alnum(c) && c != '-' && c != '_') return false;
    return true;
}

optional<string> read_client_id(string_view text) {
    constexpr size_t kLength = 32;
    if (text.size() <= kLength || text[kLength] != '"') return nullopt;
    text = text.substr(0, kLength);
    for (char c : text) if (!is_alnum(c)) return nullopt;
    return string(text);
}

// json::value() throws when a key holds another type than expected; these just say it's not there.
const json* member(const json& object, const char* key) {
    if (!object.is_object()) return nullptr;
    auto found = object.find(key);
    return found == object.end() ? nullptr : &*found;
}

string text_member(const json& object, const char* key) {
    const json* value = member(object, key);
    return value && value->is_string() ? value->get<string>() : string();
}

// Free text typed by uploaders, which ends up in tags, file names and the terminal.
optional<string> tag_text(const string& text) {
    string line = printable_line(text);
    return line.empty() ? nullopt : optional(line);
}

// The credited artist if there is one, otherwise the one in an "Artist - Title" title, otherwise
// the uploader: the same order yt-dlp's tags are put together in, so a track gets the same name.
Tags track_tags(const optional<string>& title, const optional<string>& credited, const optional<string>& uploader) {
    Tags tags;
    tags.title = title;
    tags.artist = credited ? credited : uploader;
    if (!title) return tags;
    if (credited) {
        tags.title = without_artist(*title, *credited);
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): tags_from_filename always sets the title
    } else if (Tags split = tags_from_filename(*title); split.artist && !split.artist->empty() && !split.title->empty()) {
        return split;
    }
    return tags;
}

// "aac_160k" -> 160; 0 for a preset that isn't AAC at a stated rate.
int aac_kbps(string_view preset) {
    if (!preset.starts_with("aac_") || !preset.ends_with('k')) return 0;
    preset = preset.substr(4, preset.size() - 5);
    int kbps = 0;
    auto [end, failure] = std::from_chars(preset.data(), preset.data() + preset.size(), kbps);
    return failure == std::errc() && end == preset.data() + preset.size() && kbps > 0 ? kbps : 0;
}

}  // namespace

optional<string> canonical_track_link(string_view link) {
    const string url = with_https(link);
    auto split = split_https(url);
    if (!split || (split->host != "soundcloud.com" && split->host != "www.soundcloud.com" && split->host != "m.soundcloud.com")) return nullopt;

    vector<string_view> parts;
    for (string_view rest = split->path; !rest.empty();) {
        const size_t slash = std::min(rest.find('/'), rest.size());
        parts.push_back(rest.substr(0, slash));
        rest.remove_prefix(std::min(slash + 1, rest.size()));
    }
    const bool is_private = parts.size() == 3 && parts[2].starts_with("s-");
    if (parts.size() != 2 && !is_private) return nullopt;
    for (string_view part : parts) if (!is_slug(part)) return nullopt;
    // Pages of the site and of an artist's profile that have the shape of a track link.
    static const unordered_set<string_view> kSitePages{"charts", "discover", "pages", "search", "stations", "tags", "you"};
    static const unordered_set<string_view> kProfilePages{"albums", "comments", "followers", "following", "likes", "popular-tracks", "reposts", "sets", "spotlight", "tracks"};
    if (kSitePages.contains(parts[0]) || kProfilePages.contains(parts[1])) return nullopt;

    string canonical = string(kHttps) + "soundcloud.com";
    for (string_view part : parts) canonical += "/" + string(part);
    return canonical;
}

optional<string> canonical_short_link(string_view link) {
    const string url = with_https(link);
    auto split = split_https(url);
    if (!split || split->host != "on.soundcloud.com") return nullopt;
    string_view code = split->path;
    if (code.ends_with('/')) code.remove_suffix(1);
    if (!is_slug(code)) return nullopt;
    return string(kHttps) + "on.soundcloud.com/" + string(code);
}

bool is_soundcloud_url(string_view url) {
    auto split = split_https(url);
    if (!split) return false;
    for (string_view domain : {"soundcloud.com", "soundcloud.cloud", "sndcdn.com"})
        if (split->host == domain || split->host.ends_with("." + string(domain))) return true;
    return false;
}

optional<string> client_id_from_page(string_view html) {
    constexpr string_view kMarker = R"("hydratable":"apiClient","data":{"id":")";
    const size_t at = html.find(kMarker);
    return at == string_view::npos ? nullopt : read_client_id(html.substr(at + kMarker.size()));
}

optional<string> client_id_from_script(string_view javascript) {
    constexpr string_view kMarker = "client_id:\"";
    for (size_t at = javascript.find(kMarker); at != string_view::npos; at = javascript.find(kMarker, at + 1))
        if (auto id = read_client_id(javascript.substr(at + kMarker.size()))) return id;
    return nullopt;
}

vector<string> script_urls(string_view html) {
    constexpr string_view kTag = "<script", kSource = "src=\"";
    vector<string> urls;
    for (size_t at = html.find(kTag); at != string_view::npos; at = html.find(kTag, at + 1)) {
        string_view tag = html.substr(at, html.find('>', at) - at);
        const size_t source = tag.find(kSource);
        if (source == string_view::npos) continue;
        tag.remove_prefix(source + kSource.size());
        const string_view url = tag.substr(0, tag.find('"'));
        if (is_soundcloud_url(url)) urls.emplace_back(url);
    }
    return urls;
}

optional<SoundcloudTrack> parse_soundcloud_track(string_view text, string& error) {
    const json document = json::parse(text, nullptr, false);
    const string kind = text_member(document, "kind");
    if (kind.empty()) { error = "SoundCloud sent a reply beatdown doesn't understand"; return nullopt; }
    if (kind != "track") { error = "that link is a " + printable_line(kind) + ", not a single track"; return nullopt; }

    SoundcloudTrack track;
    bool copy_protected = false, preview = false;
    const json* media = member(document, "media");
    const json* transcodings = media ? member(*media, "transcodings") : nullptr;
    if (transcodings && transcodings->is_array()) {
        for (const json& entry : *transcodings) {
            const json* format = member(entry, "format");
            const string protocol = format ? text_member(*format, "protocol") : string();
            const json* snipped = member(entry, "snipped");
            // ctr-encrypted-hls and cbc-encrypted-hls, plus the older encrypted-hls.
            if (protocol.find("encrypted") != string::npos) { copy_protected = true; continue; }
            if (snipped && snipped->is_boolean() && snipped->get<bool>()) { preview = true; continue; }
            const int kbps = aac_kbps(text_member(entry, "preset"));
            const string url = text_member(entry, "url");
            if (protocol != "hls" || kbps <= track.kbps || !is_soundcloud_url(url)) continue;
            track.kbps = kbps;
            track.stream_url = url;
        }
    }
    if (track.kbps == 0) {
        error = copy_protected ? "this track is copy-protected (DRM), so beatdown can't save it"
              : preview ? "SoundCloud only offers a preview of this track without a subscription"
              : text_member(document, "policy") == "BLOCK" ? "SoundCloud doesn't offer this track in your country"
              : "SoundCloud offers no stream of this track that beatdown can save";
        return nullopt;
    }

    const json* duration = member(document, "duration");   // milliseconds
    if (duration && duration->is_number()) track.seconds = duration->get<double>() / 1000;
    if (!(track.seconds > 0)) { error = "SoundCloud didn't say how long this track is"; return nullopt; }

    if (const json* id = member(document, "id"); id && id->is_number_unsigned()) track.id = to_string(id->get<uint64_t>());
    auto is_true = [&](const char* key) { const json* value = member(document, key); return value && value->is_boolean() && value->get<bool>(); };
    track.has_original = is_true("downloadable") && is_true("has_downloads_left");
    track.authorization = text_member(document, "track_authorization");
    track.secret_token = text_member(document, "secret_token");
    const json* publisher = member(document, "publisher_metadata");
    const json* user = member(document, "user");
    track.tags = track_tags(tag_text(text_member(document, "title")), publisher ? tag_text(text_member(*publisher, "artist")) : nullopt,
                            user ? tag_text(text_member(*user, "username")) : nullopt);
    track.tags.genre = tag_text(text_member(document, "genre"));
    return track;
}

optional<string> parse_stream_location(string_view text) {
    const string url = text_member(json::parse(text, nullptr, false), "url");
    return is_soundcloud_url(url) ? optional(url) : nullopt;
}

optional<HlsPlaylist> parse_hls_playlist(string_view text, string& error) {
    constexpr size_t kMaxSegments = 20000;   // over two days of ten-second pieces
    constexpr string_view kDuration = "#EXTINF:", kMap = "#EXT-X-MAP:", kKey = "#EXT-X-KEY:", kUri = "URI=\"";
    HlsPlaylist playlist;
    bool complete = false;
    if (!text.starts_with("#EXTM3U")) { error = "SoundCloud sent a stream playlist beatdown doesn't understand"; return nullopt; }
    while (!text.empty()) {
        const size_t newline = std::min(text.find('\n'), text.size());
        string_view line = text.substr(0, newline);
        text.remove_prefix(std::min(newline + 1, text.size()));
        if (line.ends_with('\r')) line.remove_suffix(1);

        if (line.starts_with(kKey) && line.find("METHOD=NONE") == string_view::npos) {
            error = "this track is copy-protected (DRM), so beatdown can't save it";
            return nullopt;
        }
        // Pieces given as ranges of one file aren't something SoundCloud does today. Ignoring the
        // tag would fetch the whole file once per piece.
        if (line.find("BYTERANGE") != string_view::npos && line.starts_with("#EXT-X-")) {
            error = "SoundCloud sent a stream playlist beatdown doesn't understand";
            return nullopt;
        }
        if (line.starts_with(kMap)) {
            const size_t uri = line.find(kUri);
            if (uri == string_view::npos || !playlist.init_url.empty()) { error = "SoundCloud sent a stream playlist beatdown doesn't understand"; return nullopt; }
            line.remove_prefix(uri + kUri.size());
            playlist.init_url = line.substr(0, line.find('"'));
        } else if (line.starts_with(kDuration)) {
            // Not from_chars: Apple's standard library lacks it for double. strtod would follow the
            // locale; a stream in the classic locale doesn't.
            std::istringstream number{string(line.substr(kDuration.size()))};
            number.imbue(std::locale::classic());
            double seconds = 0;
            if (number >> seconds && seconds > 0) playlist.seconds += seconds;
        } else if (line == "#EXT-X-ENDLIST") {
            complete = true;
        } else if (!line.empty() && !line.starts_with('#')) {
            playlist.segment_urls.emplace_back(line);
        }
    }
    bool trusted = is_soundcloud_url(playlist.init_url);
    for (const string& url : playlist.segment_urls) trusted = trusted && is_soundcloud_url(url);
    if (!complete || !trusted || playlist.segment_urls.empty() || playlist.segment_urls.size() > kMaxSegments) {
        error = "SoundCloud sent a stream playlist beatdown doesn't understand";
        return nullopt;
    }
    return playlist;
}

bool has_mp4_boxes(string_view bytes, const vector<string_view>& required) {
    vector<string_view> found;
    while (!bytes.empty()) {
        if (bytes.size() < 8) return false;
        uint32_t size = 0;
        for (int index = 0; index < 4; ++index) size = size << 8 | static_cast<unsigned char>(bytes[index]);
        if (size < 8 || size > bytes.size()) return false;
        found.push_back(bytes.substr(4, 4));
        bytes.remove_prefix(size);
    }
    for (string_view type : required)
        if (std::find(found.begin(), found.end(), type) == found.end()) return false;
    return true;
}

string url_encode(string_view text) {
    constexpr string_view kHex = "0123456789ABCDEF";
    string out;
    for (char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (is_alnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += c;
        else { out += '%'; out += kHex[byte >> 4]; out += kHex[byte & 15]; }
    }
    return out;
}

}  // namespace beatdown
