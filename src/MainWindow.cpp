#include "MainWindow.h"
#include "FfmpegAudioDecoder.h"
#include "PcmAudioDevice.h"
#include "SurroundProcessor.h"
#include "MatrixSurroundDecoder.h"
#include "Ac3Passthrough.h"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioOutput>
#include <QAudioSink>
#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMediaDevices>
#include <QMediaPlayer>
#include <QPushButton>
#include <QSlider>
#include <QStyle>
#include <QVideoWidget>
#include <QVBoxLayout>
#include <QWidget>
#include <QUrl>
#include <QMetaObject>

#include <string>
#include <utility>
#include <vector>

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle("RetroSurround Player 0.3");
    resize(980, 620);

    auto* central = new QWidget(this);
    auto* root = new QVBoxLayout(central);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    videoWidget_ = new QVideoWidget(central);
    videoWidget_->setMinimumSize(640, 360);
    videoWidget_->setStyleSheet("background: #101010; border: 1px solid #555;");
    root->addWidget(videoWidget_, 1);

    timeline_ = new QSlider(Qt::Horizontal, central);
    timeline_->setRange(0, 0);
    root->addWidget(timeline_);

    auto* controls = new QHBoxLayout();
    auto* openButton = new QPushButton("Ouvrir…", central);
    playButton_ = new QPushButton("Lire", central);
    auto* stopButton = new QPushButton("Arrêter", central);
    controls->addWidget(openButton);
    controls->addWidget(playButton_);
    controls->addWidget(stopButton);

    controls->addSpacing(12);
    controls->addWidget(new QLabel("Décodage :", central));
    audioMode_ = new QComboBox(central);
    audioMode_->addItem("Direct / Dolby Digital", static_cast<int>(SurroundMode::Direct));
    audioMode_->addItem("Surround matriciel", 1);
    audioMode_->addItem("Matrice Lt/Rt — surround mono (PL-I style)", 2);
    audioMode_->addItem("Matrice Lt/Rt — surround stéréo (PL-II style)", 3);
    audioMode_->addItem("Multicanal natif", 4);
    audioMode_->addItem("Dolby Digital AC-3 — passthrough", 5);
    audioMode_->setToolTip("Décodage matriciel expérimental compatible Lt/Rt ; non certifié Dolby.");
    controls->addWidget(audioMode_, 1);

    controls->addWidget(new QLabel("Dynamique :", central));
    dynamicsMode_ = new QComboBox(central);
    dynamicsMode_->addItem("Complète — calme", 0);
    dynamicsMode_->addItem("Compressée — normal", 1);
    dynamicsMode_->addItem("Renforcée — bruyant", 2);
    dynamicsMode_->setToolTip("Traitement DRC appliqué au PCM décodé avant la sortie audio.");
    controls->addWidget(dynamicsMode_, 1);

    controls->addWidget(new QLabel("Volume :", central));
    volume_ = new QSlider(Qt::Horizontal, central);
    volume_->setRange(0, 100);
    volume_->setValue(70);
    volume_->setMaximumWidth(130);
    controls->addWidget(volume_);
    root->addLayout(controls);

    statusLabel_ = new QLabel("Prêt — sortie audio PCM FFmpeg.", central);
    statusLabel_->setStyleSheet("color: #333; padding: 3px;");
    root->addWidget(statusLabel_);
    setCentralWidget(central);

    player_ = new QMediaPlayer(this);
    audioOutput_ = new QAudioOutput(this);
    player_->setAudioOutput(audioOutput_);
    player_->setVideoOutput(videoWidget_);
    audioOutput_->setMuted(true);

    connect(openButton, &QPushButton::clicked, this, &MainWindow::openFile);
    connect(playButton_, &QPushButton::clicked, this, &MainWindow::togglePlayback);
    connect(stopButton, &QPushButton::clicked, this, &MainWindow::stopPlayback);
    connect(player_, &QMediaPlayer::positionChanged, this, &MainWindow::updatePosition);
    connect(player_, &QMediaPlayer::durationChanged, this, &MainWindow::updateDuration);
    connect(player_, &QMediaPlayer::playbackStateChanged, this, &MainWindow::updateStatus);
    connect(timeline_, &QSlider::sliderPressed, this, [this] { userSeeking_ = true; });
    connect(timeline_, &QSlider::sliderReleased, this, [this] {
        userSeeking_ = false;
        seek(timeline_->value());
    });
    connect(volume_, &QSlider::valueChanged, this, [this](int value) {
        if (audioSink_)
            audioSink_->setVolume(static_cast<float>(value) / 100.0f);
    });
    connect(audioMode_, &QComboBox::currentIndexChanged, this, [this](int) {
        if (currentFile_.isEmpty() || player_->source().isEmpty())
            return;
        const bool paused = player_->playbackState() != QMediaPlayer::PlayingState;
        startAudioPipeline(currentFile_, player_->position(), paused);
    });
    connect(dynamicsMode_, &QComboBox::currentIndexChanged, this, [this](int) {
        if (currentFile_.isEmpty() || player_->source().isEmpty())
            return;
        const bool paused = player_->playbackState() != QMediaPlayer::PlayingState;
        startAudioPipeline(currentFile_, player_->position(), paused);
    });
    connect(player_, &QMediaPlayer::errorOccurred, this,
        [this](QMediaPlayer::Error, const QString& error) {
            statusLabel_->setText("Erreur vidéo : " + error);
        });

    setStyleSheet(
        "QMainWindow { background: #d6d6d6; }"
        "QPushButton, QComboBox { padding: 4px 8px; }"
        "QSlider::groove:horizontal { height: 5px; background: #999; }"
        "QSlider::handle:horizontal { background: #f2f2f2; border: 1px solid #555; width: 12px; margin: -5px 0; }"
    );
}

MainWindow::~MainWindow() {
    stopAudioPipeline();
}

void MainWindow::startAudioPipeline(const QString& path, qint64 startPositionMs, bool paused) {
    const bool resumeVideo = player_->playbackState() == QMediaPlayer::PlayingState && !paused;
    if (resumeVideo)
        player_->pause();
    stopAudioPipeline();

    if (audioMode_->currentData().toInt() == 5) {
        if (paused) {
            statusLabel_->setText("Passthrough AC-3 sélectionné — en attente de lecture.");
            return;
        }
        stopRequested_.store(false);
        passthroughActive_ = true;
        audioThread_ = std::thread([this, path, startPositionMs] {
            std::string error;
            const bool ok = Ac3Passthrough::playFile(
                path.toStdString(), startPositionMs, stopRequested_, &error);
            if (!ok && !stopRequested_.load()) {
                QMetaObject::invokeMethod(this, [this, message = QString::fromStdString(error)] {
                    statusLabel_->setText("Passthrough AC-3 impossible : " + message);
                }, Qt::QueuedConnection);
            }
        });
        if (resumeVideo)
            player_->play();
        statusLabel_->setText("Passthrough AC-3 IEC 61937 — WASAPI exclusif (sans DRC).");
        return;
    }

    const QAudioDevice outputDevice = QMediaDevices::defaultAudioOutput();
    if (outputDevice.isNull()) {
        statusLabel_->setText("Aucune sortie audio Windows disponible.");
        if (resumeVideo) player_->play();
        return;
    }

    QAudioFormat format;
    format.setSampleRate(outputDevice.preferredFormat().sampleRate());
    format.setSampleFormat(QAudioFormat::Int16);

    // Prefer native 5.1 PCM when the selected Windows endpoint exposes it.
    format.setChannelConfig(QAudioFormat::ChannelConfigSurround5Dot1);
    if (!outputDevice.isFormatSupported(format)) {
        format.setSampleRate(48000);
        if (!outputDevice.isFormatSupported(format)) {
            format.setChannelConfig(QAudioFormat::ChannelConfigStereo);
            if (!outputDevice.isFormatSupported(format)) {
                statusLabel_->setText("La sortie Windows ne prend en charge ni le PCM 5.1 ni le stéréo 16 bits.");
                if (resumeVideo) player_->play();
                return;
            }
        }
    }
    const int outputChannels = format.channelCount();
    audioSampleRate_ = format.sampleRate();

    pcmDevice_ = std::make_unique<PcmAudioDevice>();
    pcmDevice_->setChannelCount(outputChannels);
    if (!pcmDevice_->start()) {
        pcmDevice_.reset();
        statusLabel_->setText("Impossible d'initialiser le tampon audio PCM.");
        if (resumeVideo) player_->play();
        return;
    }

    stopRequested_.store(false);
    const auto profile = static_cast<DynamicRangeProfile>(dynamicsMode_->currentData().toInt());
    const int selectedMode = audioMode_->currentData().toInt();
    const bool matrixMode = selectedMode >= 1 && selectedMode <= 3 && outputChannels == 6;
    const int decoderChannels = matrixMode ? 0 : outputChannels;
    PcmAudioDevice* const stream = pcmDevice_.get();
    audioThread_ = std::thread([this, path, startPositionMs, profile, stream,
                                selectedMode, matrixMode, decoderChannels] {
        std::string error;
        MatrixSurroundDecoder matrix;
        if (matrixMode) {
            const auto mode = selectedMode == 2 ? MatrixSurroundDecoder::Mode::ProLogicI :
                              selectedMode == 3 ? MatrixSurroundDecoder::Mode::ProLogicII :
                                                  MatrixSurroundDecoder::Mode::Surround;
            matrix.setMode(mode, audioSampleRate_);
        }
        std::vector<float> matrixOutput;
        const bool decoded = FfmpegAudioDecoder::decodeFile(
            path.toStdString(),
            [stream, &matrix, &matrixOutput, matrixMode](const float* pcm,
                    std::size_t frames, int channels, int sampleRate) {
                if (matrixMode && channels == 2) {
                    matrixOutput.resize(frames * 6U);
                    matrix.process(pcm, frames, matrixOutput.data());
                    return stream->writePcm(matrixOutput.data(), frames, 6);
                }
                return stream->writePcm(pcm, frames, channels);
            },
            profile, audioSampleRate_, decoderChannels, startPositionMs, &error);
        stream->finish();

        if (!decoded && !stopRequested_.load()) {
            QMetaObject::invokeMethod(this, [this, message = QString::fromStdString(error)] {
                statusLabel_->setText("Erreur de décodage audio : " + message);
            }, Qt::QueuedConnection);
        }
    });

    // Wait briefly for decoded PCM so the audio device does not start in silence.
    pcmDevice_->waitForBufferedData(
        static_cast<std::size_t>(audioSampleRate_) * static_cast<std::size_t>(outputChannels) * sizeof(std::int16_t) / 10U,
        2000U);

    audioSink_ = new QAudioSink(outputDevice, format, this);
    audioSink_->setBufferSize(audioSampleRate_ * format.bytesPerFrame() / 5);
    audioSink_->setVolume(static_cast<float>(volume_->value()) / 100.0f);
    audioSink_->start(pcmDevice_.get());
    if (audioSink_->error() != QAudio::NoError) {
        statusLabel_->setText("Impossible de démarrer la sortie audio Windows.");
        delete audioSink_;
        audioSink_ = nullptr;
        pcmDevice_->cancel();
        if (audioThread_.joinable())
            audioThread_.join();
        pcmDevice_.reset();
        if (resumeVideo) player_->play();
        return;
    }
    if (paused)
        audioSink_->suspend();
    if (resumeVideo)
        player_->play();

    const QString layoutName = outputChannels == 6 ? "PCM 5.1" : "PCM stéréo";
    const QString modeName = matrixMode ? " — matrice surround" : "";
    statusLabel_->setText(paused
        ? layoutName + modeName + " prêt — en pause."
        : "Décodage FFmpeg — sortie Windows " + layoutName + modeName + " active.");
}

void MainWindow::stopAudioPipeline() {
    stopRequested_.store(true);
    if (pcmDevice_)
        pcmDevice_->cancel();
    if (audioSink_) {
        audioSink_->stop();
        delete audioSink_;
        audioSink_ = nullptr;
    }
    if (audioThread_.joinable())
        audioThread_.join();
    pcmDevice_.reset();
    passthroughActive_ = false;
}

void MainWindow::openFile() {
    const QString path = QFileDialog::getOpenFileName(
        this, "Ouvrir une vidéo", QString(),
        "Fichiers vidéo (*.mp4 *.mkv *.avi *.mov *.wmv *.mpeg *.mpg *.m4v *.ts *.m2ts);;Tous les fichiers (*.*)");
    if (path.isEmpty())
        return;

    stopAudioPipeline();
    currentFile_ = path;
    player_->setSource(QUrl::fromLocalFile(path));
    startAudioPipeline(path, 0, false);
    player_->play();
    playButton_->setText("Pause");
}

void MainWindow::togglePlayback() {
    if (player_->playbackState() == QMediaPlayer::PlayingState) {
        player_->pause();
        if (passthroughActive_)
            stopAudioPipeline();
        else if (audioSink_)
            audioSink_->suspend();
        playButton_->setText("Lire");
    } else {
        player_->play();
        if (audioMode_->currentData().toInt() == 5 && !currentFile_.isEmpty())
            startAudioPipeline(currentFile_, player_->position(), false);
        else if (audioSink_)
            audioSink_->resume();
        else if (!currentFile_.isEmpty())
            startAudioPipeline(currentFile_, player_->position(), false);
        playButton_->setText("Pause");
    }
}

void MainWindow::stopPlayback() {
    player_->stop();
    stopAudioPipeline();
    playButton_->setText("Lire");
}

void MainWindow::updatePosition(qint64 position) {
    if (!userSeeking_)
        timeline_->setValue(static_cast<int>(position));
}

void MainWindow::updateDuration(qint64 duration) {
    timeline_->setRange(0, static_cast<int>(duration));
}

void MainWindow::seek(int value) {
    const bool paused = player_->playbackState() != QMediaPlayer::PlayingState;
    if (!paused)
        player_->pause();
    player_->setPosition(static_cast<qint64>(value));
    if (!currentFile_.isEmpty())
        startAudioPipeline(currentFile_, static_cast<qint64>(value), paused);
    if (!paused)
        player_->play();
}

void MainWindow::updateStatus() {
    playButton_->setText(player_->playbackState() == QMediaPlayer::PlayingState ? "Pause" : "Lire");
}
