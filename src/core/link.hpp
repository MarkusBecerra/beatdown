#pragma once
#include "core/std_names.hpp"

namespace beatdown {

enum class Site { YouTube, SoundCloud };

// True for anything starting with http:// or https:// (any case), supported or not.
bool is_url(string_view source);

// Which site a link to one track belongs to. Anything else (another site, a playlist, a channel,
// a SoundCloud set) returns nullopt with `error` saying what is wrong with it.
optional<Site> parse_link(string_view url, string& error);

// "Artist - Title" (or just the title, if it already starts that way) as a file name that is valid
// on every OS, without an extension. `id` is used if nothing printable is left.
string link_file_stem(const optional<string>& artist, const string& title, const string& id);

}  // namespace beatdown
