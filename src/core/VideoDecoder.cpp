#include "VideoDecoder.h"
#include "AudioManager.h"
#include "../utils/Logger.h"

extern "C" {
    #include <libavutil/imgutils.h>  // Ajout de cet include pour av_image_copy
    #include <libavutil/pixdesc.h>
}

namespace {

// V4L2 M2M decoder for a codec, or nullptr if the codec has none.
const char* hardwareDecoderName(AVCodecID id) {
    switch (id) {
        case AV_CODEC_ID_H264: return "h264_v4l2m2m";
        case AV_CODEC_ID_HEVC: return "hevc_v4l2m2m";
        default: return nullptr;
    }
}

// The hardware H.264 decoder of the Raspberry Pi 4 accepts 8-bit 4:2:0 up to 1080p.
// Do not try it for other streams: it can open correctly and then return no frame.
bool hardwareDecoderCanHandle(const AVCodecParameters* par) {
    if (par->codec_id != AV_CODEC_ID_H264) {
        return true;
    }
    const bool is8bit420 = par->format == AV_PIX_FMT_YUV420P || par->format == AV_PIX_FMT_YUVJ420P;
    return is8bit420 && par->width <= 1920 && par->height <= 1088;
}

// The player copies frames in system memory, so it cannot use GPU-only formats
// (DRM_PRIME, VAAPI...). Prefer YUV420P, which the renderer shows without conversion.
enum AVPixelFormat pickSoftwareFormat(AVCodecContext*, const enum AVPixelFormat* formats) {
    enum AVPixelFormat firstSoftware = AV_PIX_FMT_NONE;
    for (const enum AVPixelFormat* f = formats; *f != AV_PIX_FMT_NONE; ++f) {
        const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get(*f);
        if (!desc || (desc->flags & AV_PIX_FMT_FLAG_HWACCEL)) {
            continue;
        }
        if (*f == AV_PIX_FMT_YUV420P) {
            return *f;
        }
        if (firstSoftware == AV_PIX_FMT_NONE) {
            firstSoftware = *f;
        }
    }
    return firstSoftware;
}

std::string pixelFormatName(int format) {
    const char* name = av_get_pix_fmt_name(static_cast<AVPixelFormat>(format));
    return name ? name : "unknown";
}

} // namespace

VideoDecoder::VideoDecoder()
    : formatContext(nullptr)
    , codecContext(nullptr)
    , audioCodecContext(nullptr)
    , videoStreamIndex(-1)
    , audioStreamIndex(-1)
    , audioManager(nullptr)
    , isRunning(false) {
}

VideoDecoder::~VideoDecoder() {
    stopDecoding();
}

bool VideoDecoder::openVideoCodec(const AVCodec* codec, bool hardware) {
    const AVCodecParameters* par = formatContext->streams[videoStreamIndex]->codecpar;

    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    if (!ctx) {
        Logger::logError("Could not allocate video codec context");
        return false;
    }

    if (avcodec_parameters_to_context(ctx, par) < 0) {
        Logger::logError("Could not copy video codec params");
        avcodec_free_context(&ctx);
        return false;
    }

    ctx->get_format = pickSoftwareFormat;
    ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;  // Réduire la latence
    ctx->flags |= AV_CODEC_FLAG_OUTPUT_CORRUPT;  // Permet de continuer même avec des frames corrompues
    ctx->err_recognition = 0;  // Moins strict sur les erreurs

    if (!hardware) {
        // 0 = one thread per CPU core. A single thread is too slow for 1080p on a RPi 4.
        ctx->thread_count = 0;
    }

    if (avcodec_open2(ctx, codec, nullptr) < 0) {
        avcodec_free_context(&ctx);
        return false;
    }

    codecContext = ctx;
    usingHardwareDecoder = hardware;
    Logger::logInfo("Video decoder: " + std::string(codec->name) +
                    (hardware ? " (hardware)"
                              : " (software, " + std::to_string(ctx->thread_count) + " threads)"));
    return true;
}

bool VideoDecoder::openVideoDecoder(bool allowHardware) {
    const AVCodecParameters* par = formatContext->streams[videoStreamIndex]->codecpar;

    if (allowHardware && hardwareDecoderCanHandle(par)) {
        const char* hwName = hardwareDecoderName(par->codec_id);
        const AVCodec* hwCodec = hwName ? avcodec_find_decoder_by_name(hwName) : nullptr;
        if (hwCodec) {
            // The decoder name can exist without a usable device (for example HEVC on a
            // Raspberry Pi, or any codec on a desktop PC). Only avcodec_open2 tells.
            if (openVideoCodec(hwCodec, true)) {
                return true;
            }
            Logger::logInfo("Hardware decoder " + std::string(hwName) +
                            " not usable, falling back to software decoder");
        }
    }

    const AVCodec* swCodec = avcodec_find_decoder(par->codec_id);
    if (!swCodec) {
        Logger::logError("Unsupported video codec");
        return false;
    }

    if (!openVideoCodec(swCodec, false)) {
        Logger::logError("Could not open video codec");
        return false;
    }
    return true;
}

bool VideoDecoder::switchToSoftwareDecoder() {
    Logger::logError("Hardware decoder returned no frame, switching to software decoder");

    avcodec_free_context(&codecContext);
    usingHardwareDecoder = false;

    if (!openVideoDecoder(false)) {
        return false;
    }

    seekToStart();
    return true;
}

bool VideoDecoder::initialize(const std::string& path, bool allowHardwareDecoder) {
    formatContext = avformat_alloc_context();
    if (!formatContext) {
        Logger::logError("Could not allocate format context");
        return false;
    }

    if (avformat_open_input(&formatContext, path.c_str(), nullptr, nullptr) < 0) {
        Logger::logError("Could not open video file");
        return false;
    }

    if (avformat_find_stream_info(formatContext, nullptr) < 0) {
        Logger::logError("Could not find stream info");
        return false;
    }

    // Find video and audio streams
    for (unsigned int i = 0; i < formatContext->nb_streams; i++) {
        if (formatContext->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
            videoStreamIndex = i;
        } else if (formatContext->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            audioStreamIndex = i;
        }
    }

    if (videoStreamIndex == -1) {
        Logger::logError("Could not find video stream");
        return false;
    }

    Logger::logInfo("Video dimensions: " + std::to_string(formatContext->streams[videoStreamIndex]->codecpar->width) +
                   "x" + std::to_string(formatContext->streams[videoStreamIndex]->codecpar->height));
    Logger::logInfo("Input pixel format: " +
                    pixelFormatName(formatContext->streams[videoStreamIndex]->codecpar->format));

    if (!openVideoDecoder(allowHardwareDecoder)) {
        return false;
    }

    // Initialize audio codec if available
    if (audioStreamIndex >= 0) {
        const AVCodec* audioCodec = avcodec_find_decoder(formatContext->streams[audioStreamIndex]->codecpar->codec_id);
        if (!audioCodec) {
            Logger::logError("Unsupported audio codec");
            return false;
        }

        audioCodecContext = avcodec_alloc_context3(audioCodec);
        if (!audioCodecContext) {
            Logger::logError("Could not allocate audio codec context");
            return false;
        }

        if (avcodec_parameters_to_context(audioCodecContext, formatContext->streams[audioStreamIndex]->codecpar) < 0) {
            Logger::logError("Could not copy audio codec params");
            return false;
        }

        if (avcodec_open2(audioCodecContext, audioCodec, nullptr) < 0) {
            Logger::logError("Could not open audio codec");
            return false;
        }

        Logger::logInfo("Audio codec initialized successfully");
    }

    // Ajouter un délai initial pour permettre le remplissage des buffers
    Logger::logInfo("Waiting for initial buffering...");
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    return true;
}

void VideoDecoder::startDecoding() {
    isRunning = true;
    decodeThread = std::thread(&VideoDecoder::decodeThreadFunction, this);
}

void VideoDecoder::stopDecoding() {
    {
        // Change the flag under the lock: else the decode thread can check it, then
        // start to wait after notify_all() and never wake up (lost wake-up).
        std::lock_guard<std::mutex> lock(mutex);
        isRunning = false;
    }
    condition.notify_all();
    
    if (decodeThread.joinable()) {
        decodeThread.join();
    }

    // Cleanup resources
    if (codecContext) {
        avcodec_free_context(&codecContext);
    }
    if (formatContext) {
        avformat_close_input(&formatContext);
    }
}

AVFrame* VideoDecoder::getNextFrame() {
    std::unique_lock<std::mutex> lock(mutex);
    if (frameQueue.empty()) {
        return nullptr;
    }
    
    AVFrame* frame = frameQueue.front();
    frameQueue.pop();
    lock.unlock();
    condition.notify_one();
    return frame;
}

AVStream* VideoDecoder::getVideoStream() const {
    if (videoStreamIndex >= 0) {
        return formatContext->streams[videoStreamIndex];
    }
    return nullptr;
}

AVStream* VideoDecoder::getAudioStream() const {
    if (audioStreamIndex >= 0) {
        return formatContext->streams[audioStreamIndex];
    }
    return nullptr;
}

int VideoDecoder::receiveVideoFrames(AVFrame* frame, int64_t& frameCount) {
    int queued = 0;

    while (true) {
        int ret = avcodec_receive_frame(codecContext, frame);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
            break;
        }
        if (ret < 0) {
            Logger::logError("Error receiving video frame: " + std::to_string(ret));
            break;
        }

        // Vérification plus stricte des buffers vidéo
        if (!frame || !frame->data[0] || !frame->buf[0]) {
            Logger::logError("Invalid video frame data - skipping");
            continue;
        }

        LOG_DEBUG("Creating video frame copy...");
                
        // Utiliser av_frame_alloc et av_frame_ref au lieu de av_frame_clone
        AVFrame* frame_copy = av_frame_alloc();
        if (!frame_copy) {
            Logger::logError("Failed to allocate video frame");
            continue;
        }

        // Copier les propriétés de base avant av_frame_ref
        frame_copy->format = frame->format;
        frame_copy->width = frame->width;
        frame_copy->height = frame->height;

        ret = av_frame_get_buffer(frame_copy, 32);
        if (ret < 0) {
            Logger::logError("Failed to allocate frame buffers");
            av_frame_free(&frame_copy);
            continue;
        }

        ret = av_frame_copy(frame_copy, frame);
        if (ret < 0) {
            Logger::logError("Failed to copy frame data");
            av_frame_free(&frame_copy);
            continue;
        }

        ret = av_frame_copy_props(frame_copy, frame);
        if (ret < 0) {
            Logger::logError("Failed to copy frame properties");
            av_frame_free(&frame_copy);
            continue;
        }

        LOG_DEBUG("Video frame copy created successfully");

        {
            std::unique_lock<std::mutex> lock(mutex);
            frameQueue.push(frame_copy);
            ++queued;
            condition.notify_one();
            LOG_DEBUG("Video frame " + std::to_string(frameCount) + " queued");
            ++frameCount;
        }
    }

    return queued;
}

bool VideoDecoder::decodeVideoPacket(AVPacket* packet, AVFrame* frame, int64_t& frameCount) {
    // A decoder can refuse a packet until its output is read (AVERROR(EAGAIN)).
    // Hardware decoders do this often. Read the frames, then send the same packet again.
    int idleRetries = 0;

    while (isRunning) {
        int ret = avcodec_send_packet(codecContext, packet);
        if (ret == 0) {
            receiveVideoFrames(frame, frameCount);
            return true;
        }
        if (ret != AVERROR(EAGAIN)) {
            Logger::logError("Error sending video packet: " + std::to_string(ret));
            return false;
        }

        if (receiveVideoFrames(frame, frameCount) > 0) {
            idleRetries = 0;
        } else if (++idleRetries >= 100) {
            Logger::logError("Video decoder accepts no packet and returns no frame");
            return false;
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    return false;
}

void VideoDecoder::decodeThreadFunction() {
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    
    int64_t video_frame_count = 0;
    int64_t audio_frame_count = 0;
    int hw_packets_without_frame = 0;
    
    Logger::logInfo("Starting decode thread, buffering initial frames...");
    
    // Attendre un peu avant de commencer le décodage vidéo
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    
    while (isRunning) {
        {
            std::unique_lock<std::mutex> lock(mutex);
            condition.wait(lock, [this] {
                return !isRunning || frameQueue.size() < MAX_QUEUE_SIZE;
            });
        }
        if (!isRunning) {
            break;
        }

        int ret = av_read_frame(formatContext, packet);
        if (ret < 0) {
            if (ret == AVERROR_EOF) {
                Logger::logInfo("End of file reached, seeking to start");
                seekToStart();
                continue;
            }
            break;
        }

        // Traiter d'abord quelques paquets audio avant de commencer la vidéo
        if (video_frame_count == 0 && audio_frame_count < 5 && 
            packet->stream_index == audioStreamIndex && audioCodecContext && audioManager) {
            // Traitement des paquets audio initiaux
            // ... code existant pour l'audio ...
        }
        // Traitement normal des paquets
        else if (packet->stream_index == videoStreamIndex) {
            LOG_DEBUG("Processing video packet - size: " + std::to_string(packet->size) +
                          ", pts: " + std::to_string(packet->pts));

            decodeVideoPacket(packet, frame, video_frame_count);

            // A hardware decoder can open correctly and then return nothing
            // (unsupported profile, not enough GPU memory...). Do not stay on a black screen.
            if (usingHardwareDecoder && video_frame_count == 0 &&
                ++hw_packets_without_frame >= MAX_HW_PACKETS_WITHOUT_FRAME) {
                av_packet_unref(packet);
                if (!switchToSoftwareDecoder()) {
                    Logger::logError("No usable video decoder, stopping decode thread");
                    break;
                }
                continue;
            }
        }
        // Traitement des paquets audio
        else if (packet->stream_index == audioStreamIndex && audioCodecContext && audioManager) {
            LOG_DEBUG("Processing audio packet - size: " + std::to_string(packet->size) + 
                          ", pts: " + std::to_string(packet->pts));
            
            ret = avcodec_send_packet(audioCodecContext, packet);
            if (ret < 0) {
                Logger::logError("Error sending audio packet: " + std::to_string(ret));
                av_packet_unref(packet);
                continue;
            }

            while (ret >= 0) {
                ret = avcodec_receive_frame(audioCodecContext, frame);
                if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                    break;
                }
                if (ret < 0) {
                    Logger::logError("Error receiving audio frame: " + std::to_string(ret));
                    break;
                }

                LOG_DEBUG("Cloning audio frame " + std::to_string(audio_frame_count));
                AVFrame* frame_copy = av_frame_clone(frame);
                if (!frame_copy) {
                    Logger::logError("Failed to clone audio frame");
                    continue;
                }

                // Gérer le PTS négatif
                if (frame_copy->pts < 0 || frame_copy->pts == AV_NOPTS_VALUE) {
                    frame_copy->pts = audio_frame_count * frame_copy->nb_samples;
                    LOG_DEBUG("Corrected audio PTS: " + std::to_string(frame_copy->pts));
                }

                LOG_DEBUG("Pushing audio frame " + std::to_string(audio_frame_count));
                audioManager->pushFrame(frame_copy);
                LOG_DEBUG("Audio frame " + std::to_string(audio_frame_count) + " pushed");
                ++audio_frame_count;
            }
        }

        av_packet_unref(packet);
    }

    av_frame_free(&frame);
    av_packet_free(&packet);
    Logger::logInfo("Decode thread terminated");
}