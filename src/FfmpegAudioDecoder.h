#pragma once

#include "DynamicRangeProcessor.h"

#include <cstddef>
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
                           std::string* errorMessage = nullptr);
};
