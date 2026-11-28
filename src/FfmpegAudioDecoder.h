#pragma once

#include "DynamicRangeProcessor.h"

#include <cstddef>\n#include <cstdint>
#include <functional>
#include <string>

class FfmpegAudioDecoder {
public:
    // Callback receives interleaved float PCM after optional linked-channel DRC.
    using PcmCallback =
        std::function<bool(const float*, std::size_t, int, int)>;

    static bool decodeFile(const std::string& filePath,
                           const PcmCallback& onPcm,
                           DynamicRangeProfile dynamicsProfile = DynamicRangeProfile::Full,
                           int outputSampleRate = 48000,
                           int outputChannels = 2,
                           std::int64_t startPositionMs = 0,
                           std::string* errorMessage = nullptr);
};
