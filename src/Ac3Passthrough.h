#pragma once

#include <atomic>
#include <cstdint>
#include <string>

class Ac3Passthrough {
public:
    // Sends the original AC-3 elementary packets as IEC 61937 bursts through
    // the Windows default endpoint in WASAPI exclusive mode.
    static bool playFile(const std::string& path, std::int64_t startPositionMs,
                         const std::atomic_bool& stopRequested,
                         std::string* errorMessage = nullptr);
};
