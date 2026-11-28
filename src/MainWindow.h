#pragma once

#include <QMainWindow>
#include <QUrl>

#include <atomic>
#include <memory>
#include <thread>

class QComboBox;
class QLabel;
class QMediaPlayer;
class QAudioOutput;
class QAudioSink;
class QSlider;
class QVideoWidget;
class QPushButton;
class PcmAudioDevice;

class MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

private slots:
    void openFile();
    void togglePlayback();
    void stopPlayback();
    void updatePosition(qint64 position);
    void updateDuration(qint64 duration);
    void seek(int value);
    void updateStatus();

private:
    void startAudioPipeline(const QString& path, qint64 startPositionMs, bool paused);
    void stopAudioPipeline();

    QMediaPlayer* player_ = nullptr;
    QAudioOutput* audioOutput_ = nullptr;
    QAudioSink* audioSink_ = nullptr;
    std::unique_ptr<PcmAudioDevice> pcmDevice_;
    std::thread audioThread_;
    std::atomic_bool stopRequested_{false};
    int audioSampleRate_ = 48000;
    QVideoWidget* videoWidget_ = nullptr;
    QSlider* timeline_ = nullptr;
    QSlider* volume_ = nullptr;
    QPushButton* playButton_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QComboBox* audioMode_ = nullptr;
    QComboBox* dynamicsMode_ = nullptr;
    QString currentFile_;
    bool userSeeking_ = false;
    bool passthroughActive_ = false;
};
