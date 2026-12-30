#include "core/settings.hpp"
#include "core/platform/platform.hpp"
#include "core/unicode.hpp"

namespace beatdown {

// The whole file is the path in UTF-8, so any path survives without an escaping rule.
static optional<fs::path> destination_file() {
    optional<fs::path> folder = platform::config_folder();
    if (!folder) return nullopt;
    return *folder / "beatdown" / "destination";
}

optional<fs::path> saved_destination(string& error) {
    error.clear();
    const optional<fs::path> file = destination_file();
    if (!file) return nullopt;
    error_code fs_error;
    const fs::file_type type = fs::status(*file, fs_error).type();
    if (type == fs::file_type::not_found) return nullopt;
    if (type == fs::file_type::regular) {   // opening a folder succeeds on Linux, and reading it throws
        ifstream in(*file, ios::binary);
        fs::path folder = path_from_utf8(string(istreambuf_iterator<char>(in), {}));
        if (folder.is_absolute()) return folder;
    }
    error = "couldn't read the saved destination from " + path_to_utf8(*file) + ". Save it again with --set-destination";
    return nullopt;
}

bool save_destination(const fs::path& folder, string& error) {
    const optional<fs::path> file = destination_file();
    if (!file) { error = "couldn't save the destination: this account has no home folder to keep settings in"; return false; }
    error_code fs_error;
    fs::create_directories(file->parent_path(), fs_error);
    // Written beside the old one and renamed over it, so that a full disk doesn't lose the old one.
    fs::path temporary = *file;
    temporary += ".new";
    ofstream out(temporary, ios::binary | ios::trunc);
    out << path_to_utf8(folder);
    out.close();
    if (out) fs::rename(temporary, *file, fs_error);
    if (!out || fs_error) {
        error = "couldn't save the destination in " + path_to_utf8(*file);
        fs::remove(temporary, fs_error);
        return false;
    }
    return true;
}

}  // namespace beatdown
