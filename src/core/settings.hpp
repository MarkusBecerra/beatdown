#pragma once
#include "core/std_names.hpp"

namespace beatdown {

// The folder --set-destination saved, or nullopt if there is none. `error` is set if there is one
// but it can't be read, and is empty otherwise.
optional<fs::path> saved_destination(string& error);

// Saves `folder`, which has to be absolute. False with `error` set if it couldn't, in which case
// the folder saved before is kept.
[[nodiscard]] bool save_destination(const fs::path& folder, string& error);

}  // namespace beatdown
