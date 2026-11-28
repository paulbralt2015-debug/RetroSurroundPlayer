#include "Ac3Passthrough.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <ksmedia.h>
#include <wrl/client.h>
#endif

extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/error.h>
}

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
namespace {
using Microsoft::WRL::ComPtr;

std::string avError(int code) {
    char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, buffer, sizeof(buffer));
    return buffer;
}

class WasapiAc3Writer {
public:
    bool open(int sampleRate, int channels, std::string* error) {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        comInitialized_ = SUCCEEDED(com);
        if (FAILED(com) && com != RPC_E_CHANGED_MODE)
            return fail(error, "Initialisation COM/WASAPI impossible.");

        ComPtr<IMMDeviceEnumerator> enumerator;
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
            CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
        if (FAILED(hr))
            return fail(error, "Création de l'énumérateur audio Windows impossible.");

        ComPtr<IMMDevice> device;
        hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        if (FAILED(hr))
            return fail(error, "Aucune sortie audio Windows par défaut.");

        hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                              reinterpret_cast<void**>(audioClient_.GetAddressOf()));
        if (FAILED(hr))
            return fail(error, "Activation WASAPI impossible.");

        WAVEFORMATEXTENSIBLE_IEC61937 format{};
        format.FormatExt.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        format.FormatExt.Format.nChannels = 2;
        format.FormatExt.Format.nSamplesPerSec = static_cast<DWORD>(sampleRate);
        format.FormatExt.Format.nAvgBytesPerSec = static_cast<DWORD>(sampleRate * 4);
        format.FormatExt.Format.nBlockAlign = 4;
        format.FormatExt.Format.wBitsPerSample = 16;
        format.FormatExt.Format.cbSize = 34;
        format.FormatExt.Samples.wValidBitsPerSample = 16;
        format.FormatExt.dwChannelMask = channels >= 6 ? KSAUDIO_SPEAKER_5POINT1 : KSAUDIO_SPEAKER_STEREO;
        format.FormatExt.SubFormat = KSDATAFORMAT_SUBTYPE_IEC61937_DOLBY_DIGITAL;
        format.dwEncodedSamplesPerSec = static_cast<DWORD>(sampleRate);
        format.dwEncodedChannelCount = static_cast<DWORD>(channels);
        format.dwAverageBytesPerSec = 0;

        hr = audioClient_->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE,
            reinterpret_cast<WAVEFORMATEX*>(&format), nullptr);
        if (hr != S_OK)
            return fail(error, "La sortie Windows ne déclare pas le passthrough AC-3 IEC 61937.");

        hr = audioClient_->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE,
            AUDCLNT_STREAMFLAGS_NOPERSIST, 10000000, 10000000,
            reinterpret_cast<WAVEFORMATEX*>(&format), nullptr);
        if (FAILED(hr))
            return fail(error, "Ouverture exclusive IEC 61937 impossible. Vérifie HDMI/S/PDIF et le pilote audio.");

        hr = audioClient_->GetBufferSize(&bufferFrames_);
        if (FAILED(hr) || bufferFrames_ == 0)
            return fail(error, "Taille du tampon WASAPI invalide.");

        hr = audioClient_->GetService(IID_PPV_ARGS(&renderClient_));
        if (FAILED(hr))
            return fail(error, "Accès au flux de sortie WASAPI impossible.");

        hr = audioClient_->Start();
        if (FAILED(hr))
            return fail(error, "Démarrage du passthrough WASAPI impossible.");
        started_ = true;
        return true;
    }

    bool write(const std::uint8_t* data, int size,
               const std::atomic_bool& stopRequested, std::string* error) {
        if (!data || size < 0)
            return false;
        pending_.insert(pending_.end(), data, data + size);
        const std::size_t aligned = pending_.size() & ~std::size_t(3);
        if (aligned == 0)
            return true;
        if (!sendFrames(pending_.data(), aligned / 4U, stopRequested, error))
            return false;
        pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(aligned));
        return true;
    }

    void close() {
        if (started_ && audioClient_)
            audioClient_->Stop();
        started_ = false;
        renderClient_.Reset();
        audioClient_.Reset();
        if (comInitialized_)
            CoUninitialize();
        comInitialized_ = false;
    }

    ~WasapiAc3Writer() { close(); }

private:
    bool fail(std::string* error, const char* message) {
        if (error) *error = message;
        return false;
    }

    bool sendFrames(const std::uint8_t* bytes, std::size_t frames,
                    const std::atomic_bool& stopRequested, std::string* error) {
        std::size_t offset = 0;
        while (offset < frames && !stopRequested.load()) {
            UINT32 padding = 0;
            HRESULT hr = audioClient_->GetCurrentPadding(&padding);
            if (FAILED(hr)) {
                if (error) *error = "Lecture du tampon WASAPI impossible.";
                return false;
            }
            const UINT32 freeFrames = padding < bufferFrames_ ? bufferFrames_ - padding : 0;
            if (freeFrames == 0) {
                Sleep(2);
                continue;
            }
            const UINT32 count = static_cast<UINT32>(
                std::min<std::size_t>(frames - offset, freeFrames));
            BYTE* destination = nullptr;
            hr = renderClient_->GetBuffer(count, &destination);
            if (FAILED(hr)) {
                Sleep(2);
                continue;
            }
            std::memcpy(destination, bytes + offset * 4U, static_cast<std::size_t>(count) * 4U);
            hr = renderClient_->ReleaseBuffer(count, 0);
            if (FAILED(hr)) {
                if (error) *error = "Écriture du flux IEC 61937 impossible.";
                return false;
            }
            offset += count;
        }
        return !stopRequested.load();
    }

    ComPtr<IAudioClient> audioClient_;
    ComPtr<IAudioRenderClient> renderClient_;
    UINT32 bufferFrames_ = 0;
    bool started_ = false;
    bool comInitialized_ = false;
    std::vector<std::uint8_t> pending_;
};

struct SpdifOutput {
    WasapiAc3Writer* writer = nullptr;
    const std::atomic_bool* stopRequested = nullptr;
    std::string* error = nullptr;
};

int writeSpdif(void* opaque, const std::uint8_t* buffer, int size) {
    auto* output = static_cast<SpdifOutput*>(opaque);
    if (output->stopRequested->load())
        return AVERROR_EXIT;
    return output->writer->write(buffer, size, *output->stopRequested, output->error)
        ? size : AVERROR(EIO);
}
}
#endif

bool Ac3Passthrough::playFile(const std::string& path, std::int64_t startPositionMs,
                              const std::atomic_bool& stopRequested,
                              std::string* errorMessage) {
#ifndef _WIN32
    (void)path; (void)startPositionMs; (void)stopRequested;
    if (errorMessage) *errorMessage = "Le passthrough WASAPI est disponible uniquement sous Windows.";
    return false;
#else
    AVFormatContext* input = nullptr;
    AVFormatContext* output = nullptr;
    AVPacket* packet = nullptr;
    AVIOContext* io = nullptr;
    std::uint8_t* ioBuffer = nullptr;
    WasapiAc3Writer writer;
    int result = avformat_open_input(&input, path.c_str(), nullptr, nullptr);
    if (result < 0) {
        if (errorMessage) *errorMessage = "Ouverture du média impossible : " + avError(result);
        return false;
    }

    result = avformat_find_stream_info(input, nullptr);
    if (result < 0) {
        if (errorMessage) *errorMessage = "Lecture des flux impossible : " + avError(result);
        avformat_close_input(&input);
        return false;
    }

    const int streamIndex = av_find_best_stream(input, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (streamIndex < 0 || input->streams[streamIndex]->codecpar->codec_id != AV_CODEC_ID_AC3) {
        if (errorMessage) *errorMessage = "Passthrough direct disponible ici uniquement pour les pistes Dolby Digital AC-3.";
        avformat_close_input(&input);
        return false;
    }

    AVStream* source = input->streams[streamIndex];
    const int sampleRate = source->codecpar->sample_rate > 0 ? source->codecpar->sample_rate : 48000;
    const int channels = source->codecpar->ch_layout.nb_channels > 0
        ? source->codecpar->ch_layout.nb_channels : 2;

    if (!writer.open(sampleRate, channels, errorMessage)) {
        avformat_close_input(&input);
        return false;
    }

    result = avformat_alloc_output_context2(&output, nullptr, "spdif", nullptr);
    if (result < 0 || !output) {
        if (errorMessage) *errorMessage = "Muxer IEC 61937 FFmpeg indisponible.";
        writer.close();
        avformat_close_input(&input);
        return false;
    }

    AVStream* target = avformat_new_stream(output, nullptr);
    if (!target || avcodec_parameters_copy(target->codecpar, source->codecpar) < 0) {
        if (errorMessage) *errorMessage = "Préparation du flux AC-3 IEC 61937 impossible.";
        avformat_free_context(output);
        writer.close();
        avformat_close_input(&input);
        return false;
    }
    target->time_base = source->time_base;

    SpdifOutput opaque{&writer, &stopRequested, errorMessage};
    ioBuffer = static_cast<std::uint8_t*>(av_malloc(32768));
    io = avio_alloc_context(ioBuffer, 32768, 1, &opaque, nullptr, &writeSpdif, nullptr);
    if (!io) {
        if (errorMessage) *errorMessage = "Allocation du tampon IEC 61937 impossible.";
        av_free(ioBuffer);
        avformat_free_context(output);
        writer.close();
        avformat_close_input(&input);
        return false;
    }
    output->pb = io;
    output->flags |= AVFMT_FLAG_CUSTOM_IO;

    result = avformat_write_header(output, nullptr);
    if (result < 0) {
        if (errorMessage) *errorMessage = "Initialisation du flux IEC 61937 impossible : " + avError(result);
    }

    if (result >= 0 && startPositionMs > 0) {
        const std::int64_t timestamp = av_rescale_q(startPositionMs,
            AVRational{1, 1000}, source->time_base);
        av_seek_frame(input, streamIndex, timestamp, AVSEEK_FLAG_BACKWARD);
    }

    packet = av_packet_alloc();
    if (result >= 0 && !packet) {
        result = AVERROR(ENOMEM);
        if (errorMessage) *errorMessage = "Mémoire insuffisante pour les paquets AC-3.";
    }

    while (result >= 0 && !stopRequested.load() &&
           (result = av_read_frame(input, packet)) >= 0) {
        if (packet->stream_index == streamIndex) {
            av_packet_rescale_ts(packet, source->time_base, target->time_base);
            packet->stream_index = target->index;
            result = av_interleaved_write_frame(output, packet);
        }
        av_packet_unref(packet);
    }

    if (result == AVERROR_EOF)
        result = 0;
    if (output && result >= 0 && !stopRequested.load())
        av_write_trailer(output);

    if (packet) av_packet_free(&packet);
    if (io) avio_context_free(&io);
    if (output) {
        output->pb = nullptr;
        avformat_free_context(output);
    }
    writer.close();
    avformat_close_input(&input);

    if (stopRequested.load())
        return true;
    if (result < 0) {
        if (errorMessage && errorMessage->empty())
            *errorMessage = "Erreur de transmission AC-3 : " + avError(result);
        return false;
    }
    if (errorMessage) errorMessage->clear();
    return true;
#endif
}
