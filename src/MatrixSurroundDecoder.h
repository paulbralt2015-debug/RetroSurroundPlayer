#pragma once

#include <cstddef>
#include <vector>

// Generic analog matrix-surround decoder for stereo Lt/Rt-like material.
// It is not a Dolby-licensed or certified Pro Logic decoder.
class MatrixSurroundDecoder {
public:
    enum class Mode { Surround, ProLogicI, ProLogicII };

    void setMode(Mode mode, int sampleRate);
    void reset();
    void process(const float* stereo, std::size_t frames, float* output5_1);

private:
    Mode mode_ = Mode::Surround;
    int sampleRate_ = 48000;
    std::vector<float> delayLeft_;
    std::vector<float> delayRight_;
    std::size_t delayPosition_ = 0;
    float lowPassLeft_ = 0.0f;
    float lowPassRight_ = 0.0f;
    float highPassLeft_ = 0.0f;
    float highPassRight_ = 0.0f;
    float previousInputLeft_ = 0.0f;
    float previousInputRight_ = 0.0f;
    float centerEnergy_ = 0.0f;
    float sideEnergy_ = 0.0f;
    float leftEnergy_ = 0.0f;
    float rightEnergy_ = 0.0f;
};
