#include "MatrixSurroundDecoder.h"

#include <algorithm>
#include <cmath>

void MatrixSurroundDecoder::setMode(Mode mode, int sampleRate) {
    mode_ = mode;
    sampleRate_ = std::max(sampleRate, 8000);
    reset();
}

void MatrixSurroundDecoder::reset() {
    const std::size_t delayFrames = static_cast<std::size_t>(sampleRate_) *
        (mode_ == Mode::ProLogicII ? 20U : 15U) / 1000U;
    delayLeft_.assign(std::max<std::size_t>(delayFrames, 1U), 0.0f);
    delayRight_.assign(std::max<std::size_t>(delayFrames, 1U), 0.0f);
    delayPosition_ = 0;
    lowPassLeft_ = lowPassRight_ = 0.0f;
    highPassLeft_ = highPassRight_ = 0.0f;
    previousInputLeft_ = previousInputRight_ = 0.0f;
    centerEnergy_ = sideEnergy_ = leftEnergy_ = rightEnergy_ = 0.0f;
}

void MatrixSurroundDecoder::process(const float* stereo, std::size_t frames, float* out) {
    if (!stereo || !out)
        return;

    const float attack = std::exp(-1.0f / (0.010f * sampleRate_));
    const float release = std::exp(-1.0f / (0.080f * sampleRate_));
    const float surroundLp = 1.0f - std::exp(-2.0f * 3.1415926535f * 7000.0f / sampleRate_);
    const float surroundHp = std::exp(-2.0f * 3.1415926535f * 100.0f / sampleRate_);

    for (std::size_t i = 0; i < frames; ++i) {
        const float left = std::clamp(stereo[i * 2U], -1.0f, 1.0f);
        const float right = std::clamp(stereo[i * 2U + 1U], -1.0f, 1.0f);
        const float mid = 0.5f * (left + right);
        const float side = 0.5f * (left - right);

        const float cTarget = mid * mid;
        const float sTarget = side * side;
        const float lTarget = left * left;
        const float rTarget = right * right;
        centerEnergy_ = (cTarget > centerEnergy_ ? attack : release) * centerEnergy_ +
                        (1.0f - (cTarget > centerEnergy_ ? attack : release)) * cTarget;
        sideEnergy_ = (sTarget > sideEnergy_ ? attack : release) * sideEnergy_ +
                      (1.0f - (sTarget > sideEnergy_ ? attack : release)) * sTarget;
        leftEnergy_ = (lTarget > leftEnergy_ ? attack : release) * leftEnergy_ +
                      (1.0f - (lTarget > leftEnergy_ ? attack : release)) * lTarget;
        rightEnergy_ = (rTarget > rightEnergy_ ? attack : release) * rightEnergy_ +
                       (1.0f - (rTarget > rightEnergy_ ? attack : release)) * rTarget;

        // Adaptive steering favours a stable phantom centre when L/R are strongly correlated.
        const float dominance = centerEnergy_ / (centerEnergy_ + sideEnergy_ + 1.0e-7f);
        const float centerGain = std::clamp(0.65f + 0.70f * (dominance - 0.5f), 0.35f, 1.0f);
        const float center = mid * centerGain;
        const float frontLeft = left - 0.70710678f * center;
        const float frontRight = right - 0.70710678f * center;

        lowPassLeft_ += surroundLp * (side - lowPassLeft_);
        const float hpLeft = lowPassLeft_ - previousInputLeft_ + surroundHp * highPassLeft_;
        previousInputLeft_ = lowPassLeft_;
        highPassLeft_ = hpLeft;

        float rearLeft = 0.0f;
        float rearRight = 0.0f;
        if (mode_ == Mode::ProLogicI) {
            const float delayed = delayLeft_[delayPosition_];
            delayLeft_[delayPosition_] = hpLeft;
            const float monoRear = delayed * 0.65f;
            rearLeft = monoRear;
            rearRight = monoRear;
        } else {
            // Two decorrelated matrix-surround feeds; this is a generic PLII-style
            // matrix expansion, not an implementation of Dolby's proprietary steering.
            lowPassRight_ += surroundLp * (-side - lowPassRight_);
            const float hpRight = lowPassRight_ - previousInputRight_ + surroundHp * highPassRight_;
            previousInputRight_ = lowPassRight_;
            highPassRight_ = hpRight;
            const float delayedLeft = delayLeft_[delayPosition_];
            const float delayedRight = delayRight_[delayPosition_];
            delayLeft_[delayPosition_] = hpLeft;
            delayRight_[delayPosition_] = hpRight;
            rearLeft = delayedLeft * 0.72f;
            rearRight = delayedRight * 0.72f;
        }

        const std::size_t o = i * 6U;
        out[o] = std::clamp(frontLeft, -1.0f, 1.0f);      // FL
        out[o + 1U] = std::clamp(frontRight, -1.0f, 1.0f); // FR
        out[o + 2U] = std::clamp(center, -1.0f, 1.0f);   // FC
        out[o + 3U] = 0.0f;                              // LFE (not present in matrix stereo)
        out[o + 4U] = std::clamp(rearLeft, -1.0f, 1.0f); // BL
        out[o + 5U] = std::clamp(rearRight, -1.0f, 1.0f);// BR

        delayPosition_ = (delayPosition_ + 1U) % delayLeft_.size();
    }
}
