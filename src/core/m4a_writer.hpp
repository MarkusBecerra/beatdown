#pragma once
#include "core/encoder.hpp"

namespace beatdown {

// Not really an encoder: moves the source's AAC packets, untouched, into an ordinary M4A file. What
// sites serve is a fragmented MP4, which many players can't open or seek in. Refuses a source that
// isn't AAC in an MP4 container.
class AacCopier : public Encoder {
public:
    string encode(Decoder& in, const fs::path& out, const Tags& tags,
                  const atomic<bool>& cancel, string* verbose_log) override;
};

}  // namespace beatdown
