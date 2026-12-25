#pragma once
#include "core/fetcher.hpp"
#include "core/std_names.hpp"

namespace beatdown {

// A Fetcher that runs the yt-dlp program at `program`. `cookies_from_browser` ("firefox",
// "chrome:Profile 1") is handed to yt-dlp's option of the same name; empty means signed out.
// `aac_only` takes the best AAC stream, even where the site has better audio in another format.
// `work_dir` must exist; yt-dlp's captured output is written there.
unique_ptr<Fetcher> make_ytdlp_fetcher(const fs::path& program, const string& cookies_from_browser, const fs::path& work_dir,
                                       bool aac_only = false);

}  // namespace beatdown
