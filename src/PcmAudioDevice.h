#pragma once

#include <QIODevice>
#include <QMutex>
#include <QWaitCondition>

#include <cstddef>
#include <vector>

class PcmAudioDevice final : public QIODevice {
public:
    explicit PcmAudioDevice(QObject* parent = nullptr);
    bool start();
    bool writePcm(const float* samples, std::size_t frames, int channels);
    void setChannelCount(int channels);
    void cancel();
    void finish();
    bool waitForBufferedData(std::size_t minimumBytes, unsigned long timeoutMs);
    void resetBuffer();

protected:
    qint64 readData(char* data, qint64 maxSize) override;
    qint64 writeData(const char*, qint64) override;
    qint64 bytesAvailable() const override;
    bool isSequential() const override;

private:
    QMutex mutex_;
    QWaitCondition spaceAvailable_;
    QWaitCondition dataAvailable_;
    std::vector<char> buffer_;
    std::size_t readPos_ = 0;
    std::size_t writePos_ = 0;
    std::size_t used_ = 0;
    bool cancelled_ = false;
    bool finished_ = false;
    int channelCount_ = 2;
};
