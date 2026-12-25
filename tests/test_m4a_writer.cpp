#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include "core/content_check.hpp"
#include "core/encoder.hpp"
#include "core/unicode.hpp"
#include "core/verifier.hpp"
#include "fixtures.hpp"

using namespace beatdown;
using Catch::Matchers::ContainsSubstring;

namespace {

const EncodeSettings kM4a{.format = Format::M4a};

string copy_aac(const fs::path& source, const fs::path& out, const Tags& tags = {}, bool cancelled = false) {
    string error;
    auto decoder = Decoder::open(source, error);
    REQUIRE(decoder);
    atomic<bool> cancel{cancelled};
    return make_encoder(kM4a)->encode(*decoder, out, tags, cancel, nullptr);
}

vector<float> decode(const fs::path& file) {
    string error;
    auto decoder = Decoder::open(file, error);
    REQUIRE(decoder);
    vector<float> samples, buffer(4096 * static_cast<size_t>(decoder->info().channels));
    while (int64_t frames = decoder->read_float(buffer.data(), 4096))
        samples.insert(samples.end(), buffer.begin(), buffer.begin() + frames * decoder->info().channels);
    REQUIRE(decoder->read_error().empty());
    return samples;
}

// The contents of every 'mdat' box: the compressed audio itself, wherever the file keeps it.
string audio_bytes(const fs::path& file) {
    const string bytes = read_file(file);
    string audio;
    for (size_t at = 0; at + 8 <= bytes.size();) {
        size_t size = 0;
        for (int index = 0; index < 4; ++index) size = size * 256 + static_cast<unsigned char>(bytes[at + index]);
        REQUIRE(size >= 8);
        if (bytes.substr(at + 4, 4) == "mdat") audio += bytes.substr(at + 8, size - 8);
        at += size;
    }
    return audio;
}

// Moves every fragment from the `first`th on later by `ticks`, in its 'tfdt' box.
void delay_fragments(const fs::path& file, size_t first, unsigned ticks) {
    string bytes = read_file(file);
    size_t fragment = 0;
    for (size_t at = 0; (at = bytes.find("tfdt", at)) != string::npos; at += 4) {
        if (fragment++ < first) continue;
        size_t low = at + (bytes[at + 4] == 1 ? 15 : 11);   // the last byte of a 64- or 32-bit time
        for (unsigned carry = ticks; carry > 0; --low) {
            carry += static_cast<unsigned char>(bytes[low]);
            bytes[low] = static_cast<char>(carry & 0xFF);
            carry >>= 8;
        }
    }
    REQUIRE(fragment > first);
    write_bytes(file, bytes);
}

}  // namespace

TEST_CASE("AacCopier copies a stream that starts late or has a gap in its timestamps") {
    TempDir temp_dir;
    const fs::path out = temp_dir.path / "out.m4a";
    for (size_t first : {0, 1}) {
        const fs::path source = make_fragmented_m4a(temp_dir.path / "in.m4a");
        delay_fragments(source, first, 2048);
        REQUIRE(copy_aac(source, out) == "");
        const bool same_bytes = audio_bytes(out) == audio_bytes(source);
        CHECK(same_bytes);
        CHECK(verify_content(out, kM4a, source).error == "");
        string error;
        CHECK(Decoder::open(out, error)->info().frames == static_cast<int64_t>(decode(source).size()) / 2);
    }
}

TEST_CASE("AacCopier keeps the compressed audio byte for byte and the decoded length exact") {
    TempDir temp_dir;
    const fs::path out = temp_dir.path / path_from_utf8("copy \xC3\xA9 100%.m4a");
    vector<fs::path> sources;
    // 1.01 s doesn't fill the last AAC frame, so the encoder pads it.
    for (int rate : {44100, 48000})
        for (int channels : {1, 2}) {
            const FixtureSpec spec{.rate = rate, .channels = channels, .seconds = 1.01};
            const string name = to_string(rate) + "-" + to_string(channels);
            sources.push_back(make_m4a(temp_dir.path / (name + "-plain.m4a"), M4aCodec::Aac, spec));
            sources.push_back(make_fragmented_m4a(temp_dir.path / (name + "-empty.m4a"), spec));
            sources.push_back(make_fragmented_m4a(temp_dir.path / (name + "-delay.m4a"), spec, "+delay_moov"));
        }
    string joined;
    for (const string& piece : split_fragments(sources[0])) joined += piece;
    sources.push_back(temp_dir.path / "44100-1-joined.m4a");
    write_bytes(sources.back(), joined);

    for (const fs::path& source : sources) {
        INFO(source.filename().string());
        REQUIRE(copy_aac(source, out) == "");
        const bool same_bytes = audio_bytes(out) == audio_bytes(source);
        CHECK(same_bytes);
        const vector<float> samples = decode(source);
        const bool same_samples = decode(out) == samples;   // Catch2 would print all of them
        CHECK(same_samples);
        AudioInfo info;
        info.sample_rate = source.filename().string().starts_with("48") ? 48000 : 44100;
        info.channels = source.filename().string().find("-1-") != string::npos ? 1 : 2;
        info.frames = static_cast<int64_t>(samples.size()) / info.channels;
        CHECK(verify_output(out, kM4a, info) == "");
        CHECK(verify_content(out, kM4a, source).error == "");
    }
}

TEST_CASE("AacCopier turns a fragmented stream into an ordinary M4A with its index in front") {
    TempDir temp_dir;
    const fs::path source = make_fragmented_m4a(temp_dir.path / "in.m4a"), out = temp_dir.path / "out.m4a";
    REQUIRE(read_file(source).find("moof") != string::npos);
    REQUIRE(copy_aac(source, out) == "");
    const string bytes = read_file(out);
    REQUIRE(bytes.substr(4, 8) == "ftypM4A ");
    REQUIRE(bytes.find("moof") == string::npos);
    REQUIRE(bytes.find("moov") < bytes.find("mdat"));
}

TEST_CASE("AacCopier writes every tag, in Unicode") {
    TempDir temp_dir;
    const Tags tags{.title = "T\xC3\xADtulo", .artist = "Artist", .album = "Album", .date = "2024-01-31",
                    .track = "3", .genre = "House", .comment = "Comment"};
    const fs::path out = temp_dir.path / "out.m4a";
    REQUIRE(copy_aac(make_fragmented_m4a(temp_dir.path / "in.m4a"), out, tags) == "");
    string error;
    const Tags read = Decoder::open(out, error)->tags();
    REQUIRE(read.title == tags.title);
    REQUIRE(read.artist == tags.artist);
    REQUIRE(read.album == tags.album);
    REQUIRE(read.date == tags.date);
    REQUIRE(read.track == tags.track);
    REQUIRE(read.genre == tags.genre);
    REQUIRE(read.comment == tags.comment);
}

TEST_CASE("AacCopier refuses audio that isn't AAC, and stops when cancelled") {
    TempDir temp_dir;
    const fs::path out = temp_dir.path / "out.m4a";
    for (const fs::path& source : {make_m4a(temp_dir.path / "alac.m4a", M4aCodec::Alac), make_webm(temp_dir.path / "opus.webm", WebmCodec::Opus),
                                   make_audio(temp_dir.path / "pcm.wav")})
        REQUIRE_THAT(copy_aac(source, out), ContainsSubstring("isn't AAC"));
    REQUIRE(copy_aac(make_m4a(temp_dir.path / "aac.m4a", M4aCodec::Aac), out, {}, true) == "cancelled");
}

TEST_CASE("an M4A that doesn't match its source fails verification") {
    TempDir temp_dir;
    const fs::path source = make_m4a(temp_dir.path / "source.m4a", M4aCodec::Aac);
    const fs::path quieter = make_m4a(temp_dir.path / "quieter.m4a", M4aCodec::Aac, {.amplitude = 0.499});
    const fs::path shorter = make_m4a(temp_dir.path / "shorter.m4a", M4aCodec::Aac, {.seconds = 0.9});
    REQUIRE(verify_content(source, kM4a, source).error == "");
    REQUIRE_THAT(verify_content(quieter, kM4a, source).error, ContainsSubstring("mismatch"));
    REQUIRE_THAT(verify_content(shorter, kM4a, source).error, ContainsSubstring("frame count"));
    AudioInfo info;
    info.sample_rate = 48000;
    info.channels = 2;
    info.frames = 48000;
    REQUIRE(verify_output(source, kM4a, info) == "");
    REQUIRE_THAT(verify_output(shorter, kM4a, info), ContainsSubstring("frames"));
}
