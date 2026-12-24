#pragma once
#include "core/converter.hpp"
#include "core/options.hpp"
#include "core/report.hpp"
#include "core/std_names.hpp"

namespace beatdown {
using ConvertFn = function<FileResult(const Job&, const Options&, const atomic<bool>&)>;
// The destination rule: true if options.destination (absolute) is a folder or could be created as one
// inside an existing folder. Otherwise reports why not. Creates nothing.
bool validate_destination(const Options& options, Reporter& reporter);
// R28: true if the destination has room for `estimated_bytes` plus a margin, or if that can't be told.
// Reports the figures, and the refusal if there isn't. options.destination must be absolute.
bool has_free_space(const Options& options, int64_t estimated_bytes, Reporter& reporter);
int run(const Options& options, Reporter& reporter, atomic<bool>& cancel, ConvertFn convert = convert_one);
}  // namespace beatdown
