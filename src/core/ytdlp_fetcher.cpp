#include "core/ytdlp_fetcher.hpp"
#include "core/platform/platform.hpp"
#include "core/unicode.hpp"

namespace beatdown {

namespace {

// What resolve asks yt-dlp to print, one line each, in this order. "|" gives an empty line instead
// of "NA" for a missing field.
enum Field { kId, kTitle, kTrack, kArtist, kUploader, kAlbum, kGenre, kReleased, kDuration, kCodec, kBitrate,
             kFormat, kLiveStatus, kPlaylistIndex, kPlaylistCount, kFieldCount };
constexpr const char* kFieldTemplates[] = {
    "%(id|)s", "%(title|)s", "%(track|)s", "%(artist|)s", "%(uploader,channel|)s", "%(album|)s", "%(genre|)s",
    "%(release_date,release_year|)s", "%(duration|)s", "%(acodec|)s", "%(abr|)s", "%(format_id|)s",
    "%(live_status|)s", "%(playlist_index|)s", "%(playlist_count|)s"};
static_assert(std::size(kFieldTemplates) == kFieldCount);

string read_text(const fs::path& path) {
    ifstream file(path, ios::binary);
    return string(istreambuf_iterator<char>(file), {});
}

// 0 for anything that isn't a sensible positive number.
double parse_number(const string& text) {
    double value = std::strtod(text.c_str(), nullptr);
    return value > 0 && value < 1e9 ? value : 0;
}

// yt-dlp gives a release date as 20240131, or only the year.
optional<string> parse_date(const string& text) {
    bool digits = text.find_first_not_of("0123456789") == string::npos;
    if (digits && text.size() == 4) return text;
    if (digits && text.size() == 8) return text.substr(0, 4) + "-" + text.substr(4, 2) + "-" + text.substr(6);
    return nullopt;
}

Tags tags_from_fields(const vector<string>& fields) {
    Tags tags;
    const string& artist = fields[kArtist];
    if (!artist.empty() && !fields[kTrack].empty()) {
        // SoundCloud's "track" is only the title again, so it can start with the artist.
        tags.artist = artist;
        tags.title = without_artist(fields[kTrack], artist);
    } else {
        string title = fields[kTitle].empty() ? fields[kId] : fields[kTitle];
        tags = tags_from_filename(title);
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access): tags_from_filename always sets the title
        if (!tags.artist || tags.artist->empty() || tags.title->empty()) {
            // "Name - Topic" is what YouTube calls the channels it makes for artists.
            string uploader = strip_suffixes(fields[kUploader], {" - Topic"});
            tags.title = title;
            tags.artist = artist.empty() ? uploader : artist;
            if (tags.artist->empty()) tags.artist = nullopt;   // NOLINT(bugprone-unchecked-optional-access): set just above
        }
    }
    if (!fields[kAlbum].empty()) tags.album = fields[kAlbum];
    if (!fields[kGenre].empty()) tags.genre = fields[kGenre];
    tags.date = parse_date(fields[kReleased]);
    return tags;
}

// How to repair the yt-dlp at `program`, if its warnings say that it can't handle YouTube. It carries on
// regardless, and then fails some downloads with errors that don't mention the cause.
string setup_advice(const string& stderr_text, const fs::path& program) {
    const string name = "yt-dlp (" + path_to_utf8(program) + ")";
    const string fix = string(", so downloads may fail. To fix that, run: ") + platform::yt_dlp_install_command() +
                       "\nIf you installed yt-dlp some other way, update or remove that copy.";
    if (stderr_text.find("No supported JavaScript runtime") != string::npos)
        return name + " couldn't find Deno, which it needs for YouTube" + fix;
    // The second is what YouTube's own changes do to a yt-dlp that's only a few weeks old.
    if (stderr_text.find("is older than 90 days") != string::npos || stderr_text.find("n challenge solving failed") != string::npos)
        return name + " looks out of date" + fix;
    return "";
}

// The last "ERROR:" line of yt-dlp's stderr, without the request to report it to yt-dlp's authors.
string describe_failure(const string& stderr_text, int exit_code, bool aac_only, const fs::path& program) {
    constexpr string_view kMarker = "ERROR:";
    constexpr size_t kMaxBytes = 300;
    string message;
    std::istringstream lines(stderr_text);
    for (string line; std::getline(lines, line);)
        if (line.starts_with(kMarker)) message = line.substr(kMarker.size());
    message = printable_line(message);
    string advice = setup_advice(stderr_text, program);
    if (!advice.empty()) advice = "\n" + advice;
    if (message.empty()) return "yt-dlp exited with code " + to_string(exit_code) + advice;
    if (message.find("Requested format is not available") != string::npos && aac_only)
        return "there is no full-length AAC audio at this link to save as M4A; try --format mp3 or flac" + advice;
    if (message.find("Requested format is not available") != string::npos)
        return "there is no full-length audio to download; the track may need a subscription" + advice;

    if (message.find("DRM protected") != string::npos) return "this track is copy-protected (DRM), so beatdown can't download it";

    // yt-dlp asks for a report only when it failed in a way it didn't expect, which usually means
    // that the site has changed.
    size_t report = std::min(message.find("please report this issue"), message.find("Please report this issue"));
    bool unexpected = report != string::npos;
    if (unexpected) {
        message.erase(report);
        message.erase(message.find_last_not_of("; ") + 1);
    }
    message.erase(std::min(message.find(" (caused by "), message.size()));   // says the same again, in Python
    message = utf8_prefix(message, kMaxBytes);
    // An outdated yt-dlp fails YouTube's JavaScript challenge with only a warning, and is then refused
    // the audio with a 403.
    bool refused = message.find("HTTP Error 403") != string::npos;
    if (!advice.empty()) return message + advice;
    if (unexpected || refused) message += string(" (updating yt-dlp may fix this: ") + platform::yt_dlp_install_command() + ")";
    return message;
}

// yt-dlp settles for less with only a warning, so what the user can do about it is read from there.
string better_audio_hint(const string& stderr_text, const fs::path& program) {
    if (stderr_text.find("Original download format is only available") != string::npos)
        return "The artist's original file is there for signed-in users: try --cookies-from-browser with the browser you use SoundCloud in, and --format mp3 or flac.";
    return setup_advice(stderr_text, program);
}

// `path` as literal text in an output template. yt-dlp expands environment variables in it before
// anything else, so a "$" has to come from the default value of a field that doesn't exist.
string escape_template(const string& path) {
    string escaped;
    for (char character : path) {
        if (character == '%') escaped += "%%";
        else if (character == '$') escaped += "%(_|$)s";
        else escaped += character;
    }
    return escaped;
}

// Deletes a folder and what is in it when the unique_ptr holding it goes out of scope.
struct RemoveFolder {
    void operator()(const fs::path* folder) const {
        error_code ignored;
        fs::remove_all(*folder, ignored);
    }
};

class YtDlpFetcher : public Fetcher {
public:
    YtDlpFetcher(const fs::path& program, const string& cookies_from_browser, const fs::path& work_dir, bool aac_only)
        : program_(program), cookies_from_browser_(cookies_from_browser), work_dir_(work_dir), aac_only_(aac_only) {}

    optional<RemoteTrack> resolve(const string& url, Site site, const atomic<bool>& cancel, string& error) override {
        // A line break inside a value would shift every later line.
        vector<string> args{"--replace-in-metadata", "id,title,track,artist,uploader,channel,album,genre", "[\\r\\n]+", " "};
        for (const char* field : kFieldTemplates) args.insert(args.end(), {"--print", field});
        string warnings;
        optional<string> output = run(args, url, site, cancel, error, &warnings);
        if (!output) return nullopt;

        vector<string> fields;
        std::istringstream lines(*output);
        for (string line; std::getline(lines, line);) fields.push_back(printable_line(line));
        if (fields.size() != kFieldCount) {
            error = fields.empty() ? "yt-dlp found nothing at this link" : "yt-dlp's answer couldn't be read";
            return nullopt;
        }
        // A short link can lead anywhere on the site.
        if (!fields[kPlaylistIndex].empty() && fields[kPlaylistCount] != "1") {
            error = "this link leads to a playlist, set or profile, which aren't supported yet; paste a link to one track";
            return nullopt;
        }
        const string& live = fields[kLiveStatus];
        if (live == "is_live" || live == "is_upcoming" || live == "post_live") {
            error = "this is a live stream that hasn't finished yet";
            return nullopt;
        }

        RemoteTrack track;
        track.url = url;
        track.site = site;
        track.id = fields[kId];
        track.tags = tags_from_fields(fields);
        track.seconds = parse_number(fields[kDuration]);
        track.codec = fields[kCodec] == "none" ? "" : fields[kCodec];
        track.kbps = static_cast<int>(llround(parse_number(fields[kBitrate])));
        track.hint = better_audio_hint(warnings, program_);
        track.original = site == Site::SoundCloud && fields[kFormat] == "download";
        return track;
    }

    optional<fs::path> fetch(const RemoteTrack& track, const fs::path& dir, const string& stem,
                             const atomic<bool>& cancel, string& error) override {
        // A folder of its own, under a plain name: whatever yt-dlp leaves behind goes with it, and
        // `stem` never has to survive yt-dlp's own file name rules.
        error_code fs_error;
        fs::path folder = fs::absolute(dir, fs_error) / ("yt-dlp-" + to_string(next_number_++));
        if (!fs_error) fs::create_directory(folder, fs_error);
        if (fs_error) {
            error = "couldn't create a folder for the download: " + fs_error.message();
            return nullopt;
        }
        unique_ptr<const fs::path, RemoveFolder> remover{&folder};
        if (!run({"--output", escape_template(path_to_utf8(folder / "audio")) + ".%(ext)s"}, track.url, track.site, cancel, error))
            return nullopt;

        vector<fs::path> files;
        for (const auto& entry : fs::directory_iterator(folder, fs_error))
            if (entry.path().extension() != ".part" && entry.path().extension() != ".ytdl") files.push_back(entry.path());
        if (files.size() != 1) {
            error = files.empty() ? "yt-dlp didn't download anything" : "yt-dlp downloaded more than one file";
            return nullopt;
        }
        fs::path destination = dir / path_from_utf8(stem + path_to_utf8(files[0].extension()));
        fs::rename(files[0], destination, fs_error);
        if (fs_error) {
            error = "couldn't move the download into place: " + fs_error.message();
            return nullopt;
        }
        return destination;
    }

private:
    // Runs yt-dlp on `url` and returns its stdout. The audio format is chosen here, so that resolve
    // and fetch agree on it.
    optional<string> run(const vector<string>& specific_args, const string& url, Site site, const atomic<bool>& cancel, string& error,
                         string* warnings = nullptr) {
        // The user's own configuration could convert, rename or move the download. --fixup would
        // rewrite it, but only on computers that have ffmpeg.
        vector<string> args{"--ignore-config", "--no-playlist", "--playlist-items", "1", "--color", "never",
                            "--encoding", "utf-8", "--no-progress", "--no-mtime", "--fixup", "never",
                            "--abort-on-unavailable-fragments"};   // the default leaves a hole in the track
        // Audio-only (beatdown can't read video files), and nothing that couldn't be converted.
        const string codec = aac_only_ ? "[acodec^=mp4a]" : "";
        if (site == Site::SoundCloud) {
            // Previews are 30-second clips. "quality" puts the artist's upload first; without
            // "br" next, a 64 kbps Opus stream would beat a 128 kbps MP3 one.
            // An upload in a format that beatdown can't read gives way to the stream.
            args.insert(args.end(), {"--format", "bestaudio" + codec + "[format_id!*=preview][audio_channels<=?2][ext!~='^(wma|asf|aac|ac3|amr|ape|wv|tta|ra|rm|mka)$']", "--format-sort", "quality,br"});
        } else {
            args.insert(args.end(), {"--format", "bestaudio" + codec + "[audio_channels<=?2]"});
        }
        if (!cookies_from_browser_.empty()) args.insert(args.end(), {"--cookies-from-browser", cookies_from_browser_});
        args.insert(args.end(), specific_args.begin(), specific_args.end());
        // Always https. And without the "#" part, which parse_link ignores but yt-dlp takes options from.
        const size_t after_scheme = url.find("://");
        args.insert(args.end(), {"--", "https" + url.substr(after_scheme, url.find('#') - after_scheme)});

        string base = "yt-dlp-" + to_string(next_number_++);
        fs::path stdout_file = work_dir_ / (base + ".out"), stderr_file = work_dir_ / (base + ".err");
        optional<int> exit_code = platform::run_program(program_, args, stdout_file, stderr_file, cancel, error);
        string output = read_text(stdout_file), errors = read_text(stderr_file);
        error_code ignored;
        fs::remove(stdout_file, ignored);
        fs::remove(stderr_file, ignored);
        if (cancel) {
            error = "cancelled";
            return nullopt;
        }
        if (!exit_code) return nullopt;
        if (*exit_code != 0) {
            error = describe_failure(errors, *exit_code, aac_only_, program_);
            return nullopt;
        }
        if (warnings) *warnings = errors;
        return output;
    }

    fs::path program_;
    string cookies_from_browser_;
    fs::path work_dir_;
    bool aac_only_;
    atomic<int> next_number_{1};   // keeps the files of simultaneous runs apart
};

}  // namespace

unique_ptr<Fetcher> make_ytdlp_fetcher(const fs::path& program, const string& cookies_from_browser, const fs::path& work_dir, bool aac_only) {
    return make_unique<YtDlpFetcher>(program, cookies_from_browser, work_dir, aac_only);
}

}  // namespace beatdown
