#include "core/link.hpp"
#include "core/unicode.hpp"

namespace beatdown {

namespace {

string ascii_lower(string_view text) {
    string lower(text);
    for (char& character : lower)
        if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
    return lower;
}

template <size_t Count>
bool is_one_of(string_view text, const string_view (&choices)[Count]) {
    return std::find(std::begin(choices), std::end(choices), text) != std::end(choices);
}

// Both sites' ids and names in links use only these characters.
bool is_name(string_view text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char character) {
        return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
               (character >= '0' && character <= '9') || character == '-' || character == '_';
    });
}

vector<string_view> split(string_view text, char separator) {
    vector<string_view> parts;
    while (!text.empty()) {
        size_t end = std::min(text.find(separator), text.size());
        if (end > 0) parts.push_back(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return parts;
}

constexpr const char* kPlaylist = "playlists and sets aren't supported yet; paste a link to one track";
constexpr const char* kProfile = "channels and profiles aren't supported yet; paste a link to one track";
constexpr const char* kNotATrack = "this link doesn't lead to a track; paste a link to one track";

// The two below return what is wrong with the link, or nullptr if it is a track.

const char* check_youtube(const vector<string_view>& path, string_view query) {
    static constexpr string_view kVideoPages[] = {"shorts", "live", "embed"};
    static constexpr string_view kChannelPages[] = {"channel", "c", "user"};
    if (path.empty()) return kNotATrack;
    if (path.size() == 1 && path[0] == "watch") {
        bool has_list = false;
        for (string_view parameter : split(query, '&')) {
            if (parameter.starts_with("v=") && is_name(parameter.substr(2))) return nullptr;
            has_list = has_list || parameter.starts_with("list=");
        }
        return has_list ? kPlaylist : kNotATrack;
    }
    if (path[0] == "playlist" || (path.size() == 2 && path[1] == "videoseries")) return kPlaylist;
    if (path[0].starts_with('@') || is_one_of(path[0], kChannelPages)) return kProfile;
    return path.size() == 2 && is_one_of(path[0], kVideoPages) && is_name(path[1]) ? nullptr : kNotATrack;
}

const char* check_soundcloud(const vector<string_view>& path) {
    static constexpr string_view kSitePages[] = {"discover", "search", "charts", "you", "stations", "tags", "pages",
                                                 "upload", "settings", "messages", "notifications", "stream", "feed"};
    static constexpr string_view kProfilePages[] = {"tracks", "albums", "reposts", "likes", "popular-tracks",
                                                    "comments", "followers", "following", "spotlight"};
    if (path.empty() || is_one_of(path[0], kSitePages)) return kNotATrack;
    if (path.size() == 1 || is_one_of(path[1], kProfilePages)) return kProfile;
    if (path[1] == "sets") return kPlaylist;
    bool is_track = is_name(path[0]) && is_name(path[1]);
    // A private track's link ends in its secret.
    bool ends_well = path.size() == 2 || (path.size() == 3 && path[2].starts_with("s-") && is_name(path[2]));
    return is_track && ends_well ? nullptr : kNotATrack;
}

string file_name_part(string_view text) {
    static constexpr string_view kReserved[] = {"con",  "prn",  "aux",  "nul",  "com1", "com2", "com3", "com4",
                                                "com5", "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3",
                                                "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
    constexpr size_t kMaxBytes = 180;   // file systems stop at 255; leaves room for the temporary name's additions
    string name = printable_line(text);
    for (char& character : name)
        if (string_view("/\\:*?\"<>|").find(character) != string_view::npos) character = '_';
    name.erase(0, name.find_first_not_of(". "));
    // Windows treats "CON", "con.mp3" and "CON .mp3" all as the console.
    string device = ascii_lower(string_view(name).substr(0, name.find('.')));
    device.erase(device.find_last_not_of(' ') + 1);
    if (is_one_of(device, kReserved)) name.insert(0, "_");
    name = utf8_prefix(name, kMaxBytes);
    name.erase(name.find_last_not_of(". ") + 1);
    return name;
}

}  // namespace

bool is_url(string_view source) {
    string start = ascii_lower(source.substr(0, 8));
    return start.starts_with("http://") || start == "https://";
}

optional<Site> parse_link(string_view url, string& error) {
    static constexpr string_view kYouTubeHosts[] = {"youtube.com", "www.youtube.com", "m.youtube.com", "music.youtube.com"};
    static constexpr string_view kSoundCloudHosts[] = {"soundcloud.com", "www.soundcloud.com", "m.soundcloud.com"};
    // Programs disagree on what these mean in a link, so none get through to yt-dlp.
    bool malformed = std::any_of(url.begin(), url.end(), [](char character) {
        unsigned char byte = static_cast<unsigned char>(character);
        return byte <= 0x20 || byte == 0x7F || byte == '\\';
    });
    if (!is_url(url) || malformed) {
        error = "this isn't a valid link";
        return nullopt;
    }

    string_view rest = url.substr(url.find("//") + 2);
    rest = rest.substr(0, rest.find('#'));
    size_t query_start = std::min(rest.find('?'), rest.size());
    string_view query = rest.substr(query_start);
    if (!query.empty()) query.remove_prefix(1);
    rest = rest.substr(0, query_start);
    size_t path_start = std::min(rest.find('/'), rest.size());
    // Compared whole, so a user name, password or port in front of or behind the host never matches.
    string host = ascii_lower(rest.substr(0, path_start));
    vector<string_view> path = split(rest.substr(path_start), '/');

    optional<Site> site;
    const char* problem = nullptr;
    if (is_one_of(host, kYouTubeHosts)) {
        site = Site::YouTube;
        problem = check_youtube(path, query);
    } else if (is_one_of(host, kSoundCloudHosts)) {
        site = Site::SoundCloud;
        problem = check_soundcloud(path);
    } else if (host == "youtu.be" || host == "on.soundcloud.com") {   // short links
        site = host == "youtu.be" ? Site::YouTube : Site::SoundCloud;
        problem = path.size() == 1 && is_name(path[0]) ? nullptr : kNotATrack;
    } else {
        problem = "only YouTube and SoundCloud links are supported";
    }
    if (!problem) return site;
    error = problem;
    return nullopt;
}

string link_file_stem(const optional<string>& artist, const string& title, const string& id) {
    string stem = file_name_part(title);
    if (!stem.empty() && artist && !file_name_part(*artist).empty()) {
        string prefix = *artist + " - ";
        bool repeated = ascii_lower(string_view(title).substr(0, prefix.size())) == ascii_lower(prefix);
        if (!repeated) stem = file_name_part(prefix + title);
    }
    if (stem.empty()) stem = file_name_part(id);
    return stem.empty() ? "track" : stem;
}

}  // namespace beatdown
