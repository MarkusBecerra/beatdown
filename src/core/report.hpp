#pragma once
#include <cstdint>
#include "core/converter.hpp"
#include "core/scanner.hpp"
#include "core/space.hpp"
#include "core/std_names.hpp"

namespace beatdown {

string format_size(int64_t bytes);
string format_secs(chrono::milliseconds ms);
string format_clock(chrono::milliseconds ms);

struct Summary {
    int converted = 0, skipped = 0, failed = 0, ignored = 0, cancelled = 0;
    int hot = 0;  // Task 18: converted MP3s whose decoded peak is above +1.0 dBFS
    int64_t bytes_in = 0, bytes_out = 0;
    chrono::milliseconds elapsed{0};
    vector<FileResult> failures;
    bool interrupted = false;
    bool space_refused = false;
    int would_convert = 0;   // number of jobs projected in a dry run
    bool dry_run = false;    // this summary describes a dry run
    bool disk_full = false;  // the batch stopped early because the destination disk filled up
    int exit_code() const { return interrupted ? 130 : (failed > 0 || space_refused) ? 1 : 0; }
};

class Reporter {
public:
    virtual ~Reporter() = default;
    virtual void plan(const Plan& job_plan, int jobs, const Options& options) = 0;
    virtual void space(const SpaceCheck& space_check, bool dry_run) = 0;
    virtual void file(const FileResult& result) = 0;
    virtual void skipped(const Job& job) = 0;
    // Dry-run projection for one to_convert job, called once per job in plan order instead of file().
    virtual void would_convert(const Job& job, int64_t estimated_bytes) = 0;
    virtual void summary(const Summary& summary_data) = 0;
    virtual void error(const string& message) = 0;
    // Something the user should know before the work starts, such as the quality of a link's audio.
    virtual void notice(const string& message) = 0;
};

class ConsoleReporter : public Reporter {
public:
    ConsoleReporter(ostream& out, bool quiet, bool verbose) : out_(out), quiet_(quiet), verbose_(verbose) {}
    void plan(const Plan& job_plan, int jobs, const Options& options) override;
    void space(const SpaceCheck& space_check, bool dry_run) override;
    void file(const FileResult& result) override;
    void skipped(const Job& job) override;
    void would_convert(const Job& job, int64_t estimated_bytes) override;
    void summary(const Summary& summary_data) override;
    void error(const string& message) override;
    void notice(const string& message) override;   // --quiet doesn't hide it: a warning has to be seen
private:
    ostream& out_;
    bool quiet_, verbose_;
    bool dry_run_ = false;  // learned from plan(); skipped() needs it since its signature carries no Options
    fs::path source_root_;  // learned from plan(); shortens failure paths in summary()
};

}  // namespace beatdown
