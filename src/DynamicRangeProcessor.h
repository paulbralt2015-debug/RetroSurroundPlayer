#pragma once

#include <algorithm>
#include <cmath>

enum class DynamicRangeProfile {
    Full,
    Compressed,
    Enhanced
};

// Sample-domain compressor. Process decoded floating-point PCM after AC-3
// decoding; never apply this to an encoded passthrough bitstream.
class DynamicRangeProcessor {
public:
    void setProfile(DynamicRangeProfile profile) noexcept { profile_ = profile; }
    DynamicRangeProfile profile() const noexcept { return profile_; }
    void reset() noexcept { envelope_ = 0.0f; gain_ = 1.0f; }

    float processSample(float input, float sampleRate) noexcept {
        if (profile_ == DynamicRangeProfile::Full) return input;

        const float thresholdDb = profile_ == DynamicRangeProfile::Compressed ? -18.0f : -30.0f;
        const float ratio = profile_ == DynamicRangeProfile::Compressed ? 3.0f : 6.0f;
        const float attackMs = profile_ == DynamicRangeProfile::Compressed ? 12.0f : 5.0f;
        const float releaseMs = profile_ == DynamicRangeProfile::Compressed ? 180.0f : 280.0f;

        const float magnitude = std::abs(input);
        const float attack = std::exp(-1.0f / (0.001f * attackMs * sampleRate));
        const float release = std::exp(-1.0f / (0.001f * releaseMs * sampleRate));
        const float coefficient = magnitude > envelope_ ? attack : release;
        envelope_ = coefficient * envelope_ + (1.0f - coefficient) * magnitude;

        const float levelDb = 20.0f * std::log10(std::max(envelope_, 1.0e-6f));
        const float compressedDb = levelDb > thresholdDb
            ? thresholdDb + (levelDb - thresholdDb) / ratio
            : levelDb;
        const float targetGain = std::pow(10.0f, (compressedDb - levelDb) / 20.0f);

        const float gainCoefficient = targetGain < gain_ ? attack : release;
        gain_ = gainCoefficient * gain_ + (1.0f - gainCoefficient) * targetGain;
        return std::clamp(input * gain_, -1.0f, 1.0f);
    }

private:
    DynamicRangeProfile profile_ = DynamicRangeProfile::Full;
    float envelope_ = 0.0f;
    float gain_ = 1.0f;
};
