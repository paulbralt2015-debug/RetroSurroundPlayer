#pragma once

#include <cstddef>
#include <functional>
#include <string>

class FfmpegAudioDecoder {
public:
    // Decodes the first audio stream to interleaved float PCM. The callback
    // receives frame count, channel count and sample rate for each block.
    // Return false from the callback to stop decoding early.
    using PcmCallback =
        std::function<bool(const float*, std::size_t, int, int)>;

    static bool decodeFile(const std::string& filePath,
                           const PcmCallback& onPcm,
                           std::string* errorMessage = nullptr);
};
