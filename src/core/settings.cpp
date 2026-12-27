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

optional<fs::path> saved_destination() {
    const optional<fs::path> file = destination_file();
    if (!file) return nullopt;
    ifstream in(*file, ios::binary);
    fs::path folder = path_from_utf8(string(istreambuf_iterator<char>(in), {}));
    if (!folder.is_absolute()) return nullopt;   // missing or empty file, or not written by save_destination()
    return folder;
}

bool save_destination(const fs::path& folder, string& error) {
    const optional<fs::path> file = destination_file();
    if (!file) { error = "couldn't save the destination: this account has no home folder to keep settings in"; return false; }
    error_code fs_error;
    fs::create_directories(file->parent_path(), fs_error);
    ofstream out(*file, ios::binary | ios::trunc);
    out << path_to_utf8(folder);
    out.close();
    if (!out) { error = "couldn't save the destination in " + path_to_utf8(*file); return false; }
    return true;
}

}  // namespace beatdown
