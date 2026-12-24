#pragma once
#include "core/fetcher.hpp"
#include "core/options.hpp"
#include "core/report.hpp"
#include "core/std_names.hpp"

namespace beatdown {

// A private folder under the system's temporary folder, deleted with everything in it when this
// goes out of scope. Not on the destination, which is often a slow USB stick and may not exist yet.
class ScratchFolder {
public:
    // nullptr with `error` set if it can't be created.
    static unique_ptr<ScratchFolder> create(string& error);
    ~ScratchFolder();
    ScratchFolder(const ScratchFolder&) = delete;
    ScratchFolder& operator=(const ScratchFolder&) = delete;
    const fs::path& path() const { return path_; }

private:
    explicit ScratchFolder(const fs::path& path) : path_(path) {}
    fs::path path_;
};

// Converts the one track behind `url`: looks it up, warns about its quality, downloads it into
// `scratch` and hands the file to run(). Nothing is downloaded if the output already exists or for a
// dry run. `options.source` and `options.link` are ignored. Returns the exit code, like run().
int run_link(const Options& options, const string& url, Site site, Fetcher& fetcher, const ScratchFolder& scratch,
             Reporter& reporter, atomic<bool>& cancel);

}  // namespace beatdown
