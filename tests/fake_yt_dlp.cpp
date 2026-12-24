// A stand-in for the yt-dlp program that needs no network. It understands the options that
// src/core/ytdlp_fetcher.cpp uses and is controlled by environment variables, all optional:
//
//   FAKE_YT_DLP_ARGS   file to append the received arguments to: one per line, then an empty line
//                      after each run
//   FAKE_YT_DLP_INFO   file of "field=value" lines that answer --print ("title=Artist - Song");
//                      \n in a value is a line break. Fields not listed are missing, like yt-dlp's.
//   FAKE_YT_DLP_AUDIO  file to "download": copied to where --output says, with its own extension
//   FAKE_YT_DLP_ERROR  text to print to stderr as "ERROR: <text>", exiting with code 1
//   FAKE_YT_DLP_WARNING  text to print to stderr as "WARNING: <text>"
//   FAKE_YT_DLP_SLEEP  seconds to wait before answering. A download has written a .part file by then.
//
// Without --print it downloads, as yt-dlp does. It prints an error and exits with code 2 for a
// --print or --output template that it can't fill in.

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using std::string;

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static fs::path env_path(const char* name) {
#ifdef _WIN32
    const wchar_t* value = _wgetenv(fs::path(name).c_str());
#else
    const char* value = std::getenv(name);
#endif
    return value ? fs::path(value) : fs::path();
}

static string to_utf8(const fs::path& text) {
    auto units = text.u8string();
    return string(reinterpret_cast<const char*>(units.data()), units.size());
}

// "%(first,second|default)s" -> the first of the fields that has a value, or the default.
static string fill_field(const string& field_template, const std::map<string, string>& info) {
    size_t bar = field_template.find('|'), end = field_template.rfind(")s");
    if (!field_template.starts_with("%(") || bar == string::npos || end != field_template.size() - 2) {
        std::cerr << "fake_yt_dlp: unsupported template " << field_template << "\n";
        std::exit(2);
    }
    string names = field_template.substr(2, bar - 2) + ",";
    for (size_t comma; (comma = names.find(',')) != string::npos; names.erase(0, comma + 1))
        if (auto found = info.find(names.substr(0, comma)); found != info.end()) return found->second;
    return field_template.substr(bar + 1, end - bar - 1);
}

static string fill_output(const string& output_template, const std::map<string, string>& info) {
    string path;
    for (size_t index = 0; index < output_template.size(); ++index) {
        if (output_template[index] != '%') { path += output_template[index]; continue; }
        if (output_template[index + 1] == '%') { path += '%'; ++index; continue; }
        size_t end = output_template.find(")s", index);
        if (end == string::npos) end = output_template.size();
        string field = output_template.substr(index, end + 2 - index);
        path += field == "%(ext)s" ? info.at("ext") : fill_field(field, info);
        index = end + 1;
    }
    return path;
}

static int run(const std::vector<string>& args) {
    if (fs::path log = env_path("FAKE_YT_DLP_ARGS"); !log.empty()) {
        std::ofstream file(log, std::ios::binary | std::ios::app);
        for (const string& arg : args) file << arg << "\n";
        file << "\n";
    }

    std::map<string, string> info;
    std::ifstream info_file(env_path("FAKE_YT_DLP_INFO"), std::ios::binary);
    for (string line; std::getline(info_file, line);) {
        if (line.ends_with('\r')) line.pop_back();
        size_t equals = line.find('=');
        if (equals == string::npos) continue;
        string value = line.substr(equals + 1);
        for (size_t at; (at = value.find("\\n")) != string::npos;) value.replace(at, 2, "\n");
        info[line.substr(0, equals)] = value;
    }

    std::vector<string> prints;
    string output;
    for (size_t index = 0; index + 1 < args.size() && args[index] != "--"; ++index) {
        if (args[index] == "--print") prints.push_back(args[++index]);
        else if (args[index] == "--output") output = args[++index];
    }

    fs::path audio = env_path("FAKE_YT_DLP_AUDIO"), destination, partial;
    if (prints.empty() && !audio.empty()) {
        info["ext"] = to_utf8(audio.extension()).substr(1);
        string filled = fill_output(output, info);
        destination = fs::path(std::u8string(filled.begin(), filled.end()));
        partial = destination;
        partial += ".part";
        fs::copy_file(audio, partial);
    }

    if (fs::path seconds = env_path("FAKE_YT_DLP_SLEEP"); !seconds.empty())
        std::this_thread::sleep_for(std::chrono::duration<double>(std::stod(seconds.string())));

    if (fs::path message = env_path("FAKE_YT_DLP_WARNING"); !message.empty()) std::cerr << "WARNING: " << to_utf8(message) << "\n";
    if (fs::path message = env_path("FAKE_YT_DLP_ERROR"); !message.empty()) {
        std::cerr << "WARNING: something unimportant\nERROR: " << to_utf8(message) << "\n";
        return 1;
    }
    for (const string& field_template : prints) std::cout << fill_field(field_template, info) << "\n";
    if (!destination.empty()) fs::rename(partial, destination);
    return 0;
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    _setmode(_fileno(stdout), _O_BINARY);   // yt-dlp ends its lines with \n on Windows too
#else
int main(int argc, char** argv) {
#endif
    std::vector<string> args;
    for (int index = 1; index < argc; ++index) args.push_back(to_utf8(argv[index]));
    return run(args);
}
