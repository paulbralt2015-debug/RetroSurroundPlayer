#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>

enum class DynamicRangeProfile {
    Full,
    Compressed,
    Enhanced
};

// PCM-only linked-channel compressor. Call processFrame() with interleaved
// decoded PCM. Do not call it for encoded Dolby passthrough bitstreams.
class DynamicRangeProcessor {
public:
    void setProfile(DynamicRangeProfile profile) noexcept {
        if (profile_ != profile) {
            profile_ = profile;
            reset();
        }
    }

    DynamicRangeProfile profile() const noexcept { return profile_; }

    void reset() noexcept {
        envelope_ = 0.0f;
        gain_ = 1.0f;
    }

    // Processes one interleaved PCM block. All channels share one detector
    // and gain, preserving their relative balance and surround image.
    void processFrame(float* interleaved, std::size_t frameCount,
                      int channelCount, float sampleRate) noexcept {
        if (!interleaved || frameCount == 0 || channelCount <= 0 ||
            !std::isfinite(sampleRate) || sampleRate <= 0.0f ||
            profile_ == DynamicRangeProfile::Full) {
            return;
        }

        const bool compressed = profile_ == DynamicRangeProfile::Compressed;
        const float thresholdDb = compressed ? -18.0f : -30.0f;
        const float ratio = compressed ? 3.0f : 6.0f;
        const float attackMs = compressed ? 12.0f : 5.0f;
        const float releaseMs = compressed ? 180.0f : 280.0f;
        const float attack = std::exp(-1.0f / (0.001f * attackMs * sampleRate));
        const float release = std::exp(-1.0f / (0.001f * releaseMs * sampleRate));

        for (std::size_t frame = 0; frame < frameCount; ++frame) {
            float peak = 0.0f;
            const std::size_t offset = frame * static_cast<std::size_t>(channelCount);
            for (int channel = 0; channel < channelCount; ++channel) {
                const float sample = interleaved[offset + static_cast<std::size_t>(channel)];
                if (std::isfinite(sample))
                    peak = std::max(peak, std::abs(sample));
            }

            const float detectorCoefficient = peak > envelope_ ? attack : release;
            envelope_ = detectorCoefficient * envelope_ +
                        (1.0f - detectorCoefficient) * peak;

            const float levelDb = 20.0f * std::log10(std::max(envelope_, 1.0e-6f));
            const float compressedDb = levelDb > thresholdDb
                ? thresholdDb + (levelDb - thresholdDb) / ratio
                : levelDb;
            const float targetGain = std::pow(10.0f, (compressedDb - levelDb) / 20.0f);
            const float gainCoefficient = targetGain < gain_ ? attack : release;
            gain_ = gainCoefficient * gain_ + (1.0f - gainCoefficient) * targetGain;

            for (int channel = 0; channel < channelCount; ++channel) {
                float& sample = interleaved[offset + static_cast<std::size_t>(channel)];
                if (std::isfinite(sample))
                    sample = std::clamp(sample * gain_, -1.0f, 1.0f);
            }
        }
    }

    // Convenience path for mono/stereo callers processing a single sample.
    float processSample(float input, float sampleRate) noexcept {
        processFrame(&input, 1, 1, sampleRate);
        return input;
    }

private:
    DynamicRangeProfile profile_ = DynamicRangeProfile::Full;
    float envelope_ = 0.0f;
    float gain_ = 1.0f;
};
