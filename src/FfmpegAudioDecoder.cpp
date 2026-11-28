#include "FfmpegAudioDecoder.h"
#include "DynamicRangeProcessor.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <limits>
#include <vector>

namespace {
std::string ffmpegError(int code) {
    char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, buffer, sizeof(buffer));
    return buffer;
}

bool fail(std::string* output, const std::string& message) {
    if (output) *output = message;
    return false;
}
}

bool FfmpegAudioDecoder::decodeFile(const std::string& filePath,
                                    const PcmCallback& onPcm,
                                    DynamicRangeProfile dynamicsProfile,
                                    int outputSampleRate,
                                    int outputChannels,
                                    std::int64_t startPositionMs,
                                    std::string* errorMessage) {
    if (filePath.empty() || !onPcm || outputSampleRate <= 0 ||
        outputChannels < 0 || outputChannels > 8 || startPositionMs < 0)
        return fail(errorMessage, "Paramètres de décodage audio invalides.");

    AVFormatContext* format = nullptr;
    AVCodecContext* codec = nullptr;
    AVPacket* packet = nullptr;
    AVFrame* frame = nullptr;
    SwrContext* resampler = nullptr;
    AVChannelLayout outputLayout{};
    bool outputLayoutInitialized = false;
    bool success = false;
    bool callbackStopped = false;

    auto cleanup = [&] {
        if (resampler) swr_free(&resampler);
        if (outputLayoutInitialized) av_channel_layout_uninit(&outputLayout);
        if (frame) av_frame_free(&frame);
        if (packet) av_packet_free(&packet);
        if (codec) avcodec_free_context(&codec);
        if (format) avformat_close_input(&format);
    };

    int result = avformat_open_input(&format, filePath.c_str(), nullptr, nullptr);
    if (result < 0) {
        const auto message = "Ouverture du média impossible : " + ffmpegError(result);
        cleanup();
        return fail(errorMessage, message);
    }

    result = avformat_find_stream_info(format, nullptr);
    if (result < 0) {
        const auto message = "Lecture des informations audio impossible : " + ffmpegError(result);
        cleanup();
        return fail(errorMessage, message);
    }

    const int streamIndex = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (streamIndex < 0) {
        cleanup();
        return fail(errorMessage, "Aucune piste audio détectée dans ce fichier.");
    }

    AVStream* stream = format->streams[streamIndex];
    const AVCodec* decoder = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!decoder) {
        cleanup();
        return fail(errorMessage, "Codec audio non pris en charge par cette version FFmpeg.");
    }

    codec = avcodec_alloc_context3(decoder);
    if (!codec) {
        cleanup();
        return fail(errorMessage, "Mémoire insuffisante pour créer le décodeur audio.");
    }

    result = avcodec_parameters_to_context(codec, stream->codecpar);
    if (result < 0 || (result = avcodec_open2(codec, decoder, nullptr)) < 0) {
        const auto message = "Initialisation du décodeur audio impossible : " + ffmpegError(result);
        cleanup();
        return fail(errorMessage, message);
    }

    if (codec->ch_layout.nb_channels <= 0) {
        av_channel_layout_default(&codec->ch_layout, 2);
    }
    if (outputChannels == 0)
        result = av_channel_layout_copy(&outputLayout, &codec->ch_layout);
    else {
        av_channel_layout_default(&outputLayout, outputChannels);
        result = 0;
    }
    if (result < 0) {
        cleanup();
        return fail(errorMessage, "Disposition des canaux audio invalide.");
    }
    outputLayoutInitialized = true;

    result = swr_alloc_set_opts2(&resampler,
                                 &outputLayout, AV_SAMPLE_FMT_FLT, outputSampleRate,
                                 &codec->ch_layout, codec->sample_fmt, codec->sample_rate,
                                 0, nullptr);
    if (result < 0 || !resampler || (result = swr_init(resampler)) < 0) {
        const auto message = "Initialisation du convertisseur PCM impossible : " + ffmpegError(result);
        cleanup();
        return fail(errorMessage, message);
    }

    packet = av_packet_alloc();
    frame = av_frame_alloc();
    if (!packet || !frame) {
        cleanup();
        return fail(errorMessage, "Mémoire insuffisante pour les buffers audio.");
    }

    const int channels = outputLayout.nb_channels;
    const int sampleRate = outputSampleRate;

    if (startPositionMs > 0) {
        const std::int64_t timestamp = av_rescale_q(
            startPositionMs, AVRational{1, 1000}, stream->time_base);
        result = av_seek_frame(format, streamIndex, timestamp, AVSEEK_FLAG_BACKWARD);
        if (result < 0) {
            const auto message = "Positionnement de la piste audio impossible : " + ffmpegError(result);
            cleanup();
            return fail(errorMessage, message);
        }
        avcodec_flush_buffers(codec);
    }
    std::vector<float> pcm;
    DynamicRangeProcessor dynamics;
    dynamics.setProfile(dynamicsProfile);

    auto receiveFrames = [&]() -> bool {
        while (true) {
            const int receiveResult = avcodec_receive_frame(codec, frame);
            if (receiveResult == AVERROR(EAGAIN) || receiveResult == AVERROR_EOF)
                return true;
            if (receiveResult < 0) {
                if (errorMessage) *errorMessage = "Erreur pendant le décodage audio : " + ffmpegError(receiveResult);
                return false;
            }

            const int outputCapacity = static_cast<int>(av_rescale_rnd(
                swr_get_delay(resampler, codec->sample_rate) + frame->nb_samples,
                sampleRate, codec->sample_rate, AV_ROUND_UP));
            if (outputCapacity <= 0) {
                av_frame_unref(frame);
                continue;
            }

            const std::size_t sampleCount =
                static_cast<std::size_t>(outputCapacity) * static_cast<std::size_t>(channels);
            pcm.resize(sampleCount);
            uint8_t* outputPlanes[] = {
                reinterpret_cast<uint8_t*>(pcm.data())
            };
            const int converted = swr_convert(
                resampler, outputPlanes, outputCapacity,
                const_cast<const uint8_t**>(frame->extended_data), frame->nb_samples);
            if (converted < 0) {
                if (errorMessage) *errorMessage = "Conversion PCM impossible : " + ffmpegError(converted);
                return false;
            }

            if (converted > 0) {
                // DRC is applied only to decoded PCM. Encoded passthrough packets
                // never enter this decoder callback or this processing stage.
                dynamics.processFrame(pcm.data(), static_cast<std::size_t>(converted),
                                      channels, static_cast<float>(sampleRate));
            }
            if (converted > 0 &&
                !onPcm(pcm.data(), static_cast<std::size_t>(converted), channels, sampleRate)) {
                callbackStopped = true;
                av_frame_unref(frame);
                return true;
            }
            av_frame_unref(frame);
        }
    };

    while ((result = av_read_frame(format, packet)) >= 0) {
        if (packet->stream_index == streamIndex) {
            result = avcodec_send_packet(codec, packet);
            if (result < 0 && result != AVERROR(EAGAIN)) {
                if (errorMessage) *errorMessage = "Envoi du paquet au décodeur impossible : " + ffmpegError(result);
                av_packet_unref(packet);
                cleanup();
                return false;
            }
            if (!receiveFrames()) {
                av_packet_unref(packet);
                cleanup();
                return false;
            }
        }
        av_packet_unref(packet);
        if (callbackStopped) break;
    }

    if (!callbackStopped) {
        avcodec_send_packet(codec, nullptr);
        if (!receiveFrames()) {
            cleanup();
            return false;
        }
    }

    success = true;
    cleanup();
    if (errorMessage) errorMessage->clear();
    return success;
}
