#pragma once
#include "core/std_names.hpp"

namespace beatdown {

// The folder --set-destination saved, or nullopt if there is none.
optional<fs::path> saved_destination();

// Saves `folder`, which has to be absolute. False with `error` set if it couldn't.
[[nodiscard]] bool save_destination(const fs::path& folder, string& error);

}  // namespace beatdown
