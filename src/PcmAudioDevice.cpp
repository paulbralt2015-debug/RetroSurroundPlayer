#include "PcmAudioDevice.h"

#include <QMutexLocker>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace {
constexpr std::size_t BufferCapacity = 2U * 1024U * 1024U;
}

PcmAudioDevice::PcmAudioDevice(QObject* parent)
    : QIODevice(parent), buffer_(BufferCapacity) {}

bool PcmAudioDevice::start() {
    resetBuffer();
    return open(QIODevice::ReadOnly);
}

void PcmAudioDevice::setChannelCount(int channels) {
    QMutexLocker lock(&mutex_);
    if (channels >= 1 && channels <= 8 && used_ == 0)
        channelCount_ = channels;
}

bool PcmAudioDevice::writePcm(const float* samples, std::size_t frames, int channels) {
    if (!samples || channels != channelCount_ || channels < 1 || channels > 8)
        return false;

    const std::size_t sampleCount = frames * static_cast<std::size_t>(channels);
    std::size_t offset = 0;
    QMutexLocker lock(&mutex_);

    while (offset < sampleCount && !cancelled_) {
        while (used_ == buffer_.size() && !cancelled_)
            spaceAvailable_.wait(&mutex_);
        if (cancelled_)
            return false;

        const std::size_t freeBytes = buffer_.size() - used_;
        const std::size_t writableSamples = std::min(
            sampleCount - offset, freeBytes / sizeof(std::int16_t));
        if (writableSamples == 0)
            continue;

        for (std::size_t i = 0; i < writableSamples; ++i) {
            const float value = std::clamp(samples[offset + i], -1.0f, 1.0f);
            const auto pcm = static_cast<std::int16_t>(
                std::lrint(value * (value < 0.0f ? 32768.0f : 32767.0f)));
            const auto* bytes = reinterpret_cast<const char*>(&pcm);
            buffer_[writePos_] = bytes[0];
            buffer_[(writePos_ + 1U) % buffer_.size()] = bytes[1];
            writePos_ = (writePos_ + sizeof(pcm)) % buffer_.size();
            used_ += sizeof(pcm);
        }
        offset += writableSamples;
    }

    lock.unlock();
    dataAvailable_.wakeAll();
    emit readyRead();
    return offset == sampleCount;
}

void PcmAudioDevice::cancel() {
    QMutexLocker lock(&mutex_);
    cancelled_ = true;
    spaceAvailable_.wakeAll();
    dataAvailable_.wakeAll();
}

void PcmAudioDevice::finish() {
    QMutexLocker lock(&mutex_);
    finished_ = true;
    dataAvailable_.wakeAll();
}

bool PcmAudioDevice::waitForBufferedData(std::size_t minimumBytes, unsigned long timeoutMs) {
    QMutexLocker lock(&mutex_);
    if (used_ < minimumBytes && !finished_ && !cancelled_)
        dataAvailable_.wait(&mutex_, timeoutMs);
    return used_ >= minimumBytes || finished_;
}

void PcmAudioDevice::resetBuffer() {
    QMutexLocker lock(&mutex_);
    cancelled_ = false;
    finished_ = false;
    readPos_ = writePos_ = used_ = 0;
}

qint64 PcmAudioDevice::readData(char* data, qint64 maxSize) {
    if (!data || maxSize <= 0)
        return 0;

    QMutexLocker lock(&mutex_);
    const std::size_t requested = static_cast<std::size_t>(maxSize);
    const std::size_t readable = std::min(used_, requested);
    const std::size_t firstPart = std::min(readable, buffer_.size() - readPos_);
    std::copy_n(buffer_.data() + readPos_, firstPart, data);
    const std::size_t secondPart = readable - firstPart;
    if (secondPart > 0)
        std::copy_n(buffer_.data(), secondPart, data + firstPart);

    readPos_ = (readPos_ + readable) % buffer_.size();
    used_ -= readable;
    if (readable > 0)
        spaceAvailable_.wakeOne();
    return static_cast<qint64>(readable);
}

qint64 PcmAudioDevice::writeData(const char*, qint64) {
    return -1;
}

qint64 PcmAudioDevice::bytesAvailable() const {
    auto* self = const_cast<PcmAudioDevice*>(this);
    QMutexLocker lock(&self->mutex_);
    return static_cast<qint64>(self->used_) + QIODevice::bytesAvailable();
}

bool PcmAudioDevice::isSequential() const {
    return true;
}
