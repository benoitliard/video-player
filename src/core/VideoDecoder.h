#pragma once
#include <string>
#include <thread>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <atomic>

extern "C" {
    #include <libavcodec/avcodec.h>
    #include <libavformat/avformat.h>
}

class AudioManager;  // Forward declaration

class VideoDecoder {
public:
    VideoDecoder();
    ~VideoDecoder();

    // allowHardwareDecoder: try the V4L2 M2M decoder first, then fall back to software.
    bool initialize(const std::string& path, bool allowHardwareDecoder = true);
    void startDecoding();
    void stopDecoding();
    AVFrame* getNextFrame();
    size_t queuedFrames() {
        std::lock_guard<std::mutex> lock(mutex);
        return frameQueue.size();
    }
    bool isUsingHardwareDecoder() const { return usingHardwareDecoder; }

    AVCodecContext* getCodecContext() const { return codecContext; }
    AVStream* getVideoStream() const;
    AVStream* getAudioStream() const;
    AVCodecContext* getAudioCodecContext() const { return audioCodecContext; }
    void setAudioManager(AudioManager* am) { audioManager = am; }

    void seekToStart() {
        if (formatContext && codecContext) {
            av_seek_frame(formatContext, -1, 0, AVSEEK_FLAG_BACKWARD);
            avcodec_flush_buffers(codecContext);
            if (audioCodecContext) {
                avcodec_flush_buffers(audioCodecContext);
            }
        }
    }

    void reset() {
        flushBuffers();
        // Réinitialiser les autres états si nécessaire
    }

private:
    void decodeThreadFunction();

    // Video decoder selection (hardware first, software fallback)
    bool openVideoDecoder(bool allowHardware);
    bool openVideoCodec(const AVCodec* codec, bool hardware);
    bool switchToSoftwareDecoder();
    // Sends one packet and queues every frame the decoder returns.
    // Returns false if the decoder rejected the packet.
    bool decodeVideoPacket(AVPacket* packet, AVFrame* frame, int64_t& frameCount);
    int receiveVideoFrames(AVFrame* frame, int64_t& frameCount);

    bool usingHardwareDecoder = false;

    AVFormatContext* formatContext;
    AVCodecContext* codecContext;
    AVCodecContext* audioCodecContext;
    int videoStreamIndex;
    int audioStreamIndex;
    AudioManager* audioManager;
    
    std::thread decodeThread;
    std::queue<AVFrame*> frameQueue;
    std::mutex mutex;
    std::condition_variable condition;
    std::atomic<bool> isRunning;
    
    static constexpr size_t MAX_QUEUE_SIZE = 30;
    static constexpr size_t MIN_FRAMES_TO_START = 5;
    // A hardware decoder that returns no frame after this many packets is abandoned.
    static constexpr int MAX_HW_PACKETS_WITHOUT_FRAME = 120;

    void flushBuffers() {
        avcodec_flush_buffers(codecContext);
    }
}; 