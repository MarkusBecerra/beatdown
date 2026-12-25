#include "core/m4a_writer.hpp"
#include <algorithm>
#include <utility>
#include <vector>
#include "core/unicode.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/mathematics.h>
}

namespace beatdown {

namespace {

struct InputCloser { void operator()(AVFormatContext* context) const { avformat_close_input(&context); } };
struct OutputCloser {
    void operator()(AVFormatContext* context) const {
        avio_closep(&context->pb);
        avformat_free_context(context);
    }
};
struct PacketFreer { void operator()(AVPacket* packet) const { av_packet_free(&packet); } };
struct DictionaryFreer { void operator()(AVDictionary* dictionary) const { av_dict_free(&dictionary); } };

string failure(const string& what, int av_error) {
    char text[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(av_error, text, sizeof text);
    return what + ": " + text;
}

// "file:" keeps FFmpeg from reading a protocol into the name. It takes UTF-8 on Windows too.
string file_url(const fs::path& path) { return "file:" + path_to_utf8(path); }

// Reads `in` to its end, so that its length and any damage are known before anything is written.
string read_through(Decoder& in, const atomic<bool>& cancel) {
    const int64_t kFrames = 4096;
    vector<float> buffer(static_cast<size_t>(kFrames) * in.info().channels);
    while (in.read_float(buffer.data(), kFrames) > 0)
        if (cancel.load()) return "cancelled";
    return in.read_error().empty() ? "" : "cannot decode source: " + in.read_error();
}

void set_tags(AVFormatContext& output, const Tags& tags) {
    auto set = [&](const char* key, const optional<string>& value) {
        if (value && !value->empty()) av_dict_set(&output.metadata, key, sanitize_utf8(*value).c_str(), 0);
    };
    set("title", tags.title);
    set("artist", tags.artist);
    set("album", tags.album);
    set("date", tags.date);
    set("track", tags.track);
    set("genre", tags.genre);
    set("comment", tags.comment);
}

}  // namespace

string AacCopier::encode(Decoder& in, const fs::path& out, const Tags& tags,
                         const atomic<bool>& cancel, string* log) {
    if (in.info().ffmpeg_decoder != "aac")
        return "this isn't AAC audio, so it can't be saved as M4A without re-encoding; try --format mp3 or flac";
    if (string error = read_through(in, cancel); !error.empty()) return error;

    AVFormatContext* raw_input = nullptr;
    if (int result = avformat_open_input(&raw_input, file_url(in.path()).c_str(), av_find_input_format("mov"), nullptr); result < 0)
        return failure("cannot reopen the source", result);
    unique_ptr<AVFormatContext, InputCloser> input(raw_input);
    const int source_index = av_find_best_stream(input.get(), AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (source_index < 0) return failure("cannot reopen the source", source_index);
    const AVStream& source = *input->streams[source_index];

    // "ipod" is FFmpeg's name for the MP4 flavour that iTunes writes to .m4a files.
    AVFormatContext* raw_output = nullptr;
    if (int result = avformat_alloc_output_context2(&raw_output, nullptr, "ipod", file_url(out).c_str()); result < 0)
        return failure("cannot create M4A", result);
    unique_ptr<AVFormatContext, OutputCloser> output(raw_output);
    AVStream* stream = avformat_new_stream(output.get(), nullptr);
    if (!stream) return "out of memory";
    if (int result = avcodec_parameters_copy(stream->codecpar, source.codecpar); result < 0) return failure("cannot create M4A", result);
    stream->codecpar->codec_tag = 0;   // the muxer picks its own
    stream->time_base = source.time_base;
    set_tags(*output, tags);

    if (int result = avio_open(&output->pb, output->url, AVIO_FLAG_WRITE); result < 0) return failure("cannot create M4A", result);
    // The index goes in front of the audio, where iTunes puts it.
    AVDictionary* raw_options = nullptr;
    av_dict_set(&raw_options, "movflags", "+faststart", 0);
    const int header_result = avformat_write_header(output.get(), &raw_options);
    unique_ptr<AVDictionary, DictionaryFreer> options(raw_options);
    if (header_result < 0) return failure("cannot write M4A", header_result);

    // Packets are laid end to end, as they decode: a stream can start late or have gaps in its
    // timestamps. Only a negative start is kept, since that marks the encoder's priming.
    int64_t next_pts = 0;
    bool first = true;
    // Where the decoded audio ends. The file's length comes from the last packet's duration, and what
    // the source gives for that can count the encoder's padding, or leave out audio that decoded.
    const int64_t end = av_rescale_q(in.frames_read(), AVRational{1, in.info().sample_rate}, source.time_base);
    auto write = [&](AVPacket& packet) {
        packet.stream_index = 0;
        packet.pos = -1;
        av_packet_rescale_ts(&packet, source.time_base, stream->time_base);
        const int result = av_write_frame(output.get(), &packet);
        av_packet_unref(&packet);
        return result < 0 ? failure("cannot write M4A", result) : string();
    };
    unique_ptr<AVPacket, PacketFreer> packet(av_packet_alloc()), last(av_packet_alloc());   // `last` is held back until it's known whether it is
    if (!packet || !last) return "out of memory";
    for (;;) {
        if (cancel.load()) return "cancelled";
        const int result = av_read_frame(input.get(), packet.get());
        if (result == AVERROR_EOF) break;
        if (result < 0) return failure("cannot read the source", result);
        if (packet->stream_index != source_index) { av_packet_unref(packet.get()); continue; }
        if (std::exchange(first, false)) next_pts = std::min<int64_t>(packet->pts, 0);
        if (next_pts >= end) break;   // nothing but padding from here on
        packet->pts = packet->dts = next_pts;
        next_pts += packet->duration;
        if (last->data)
            if (string error = write(*last); !error.empty()) return error;
        av_packet_move_ref(last.get(), packet.get());
    }
    if (!last->data) return "no audio in the source";
    last->duration = end - last->pts;
    if (string error = write(*last); !error.empty()) return error;
    if (int result = av_write_trailer(output.get()); result < 0) return failure("cannot finish M4A", result);
    if (int result = avio_closep(&output->pb); result < 0) return failure("cannot finish M4A", result);
    if (log) *log += "m4a: AAC copied as it is, " + to_string(in.info().sample_rate) + " Hz\n";
    return "";
}

}  // namespace beatdown
