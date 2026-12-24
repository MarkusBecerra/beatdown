#pragma once
#include "core/std_names.hpp"

namespace beatdown {

// Invalid or truncated UTF-8 becomes U+FFFD, one per bad byte; decoding resumes at the next byte.
u16string utf8_to_utf16(string_view text);
// Honours a leading byte-order mark; an unpaired surrogate becomes U+FFFD.
string utf16_to_utf8(u16string_view units);
string latin1_to_utf8(string_view text);

// Tag text from files is only nominally UTF-8. Valid UTF-8 is returned unchanged, except that the
// noncharacters U+FFFE and U+FFFF each become U+FFFD: libFLAC's vorbis-comment validation rejects
// them outright, and libsndfile doesn't handle that rejection safely. Anything else that isn't
// valid UTF-8 is taken to be Windows-1252 (what older Windows tools write) and the whole string is
// re-decoded from it, with cp1252's five undefined bytes becoming U+FFFD. The result is always
// valid UTF-8.
string sanitize_utf8(string_view text);

// Text from the internet as one line that is safe to print: sanitize_utf8, then every control
// character (C0, DEL, C1, so no terminal escape sequences) becomes a space, runs of spaces become
// one, the ends are trimmed, and characters that reorder the text around them are dropped.
string printable_line(string_view text);
// The longest start of valid UTF-8 `text` that fits in `max_bytes` without splitting a character.
string utf8_prefix(const string& text, size_t max_bytes);

string path_to_utf8(const fs::path& path);

// Builds a path from UTF-8 bytes via std::u8string, so `text` is interpreted as UTF-8
// on every platform (including Windows, where fs::path is natively UTF-16). Use this
// instead of the deprecated fs::u8path for any non-ASCII path.
fs::path path_from_utf8(string_view text);

}  // namespace beatdown
