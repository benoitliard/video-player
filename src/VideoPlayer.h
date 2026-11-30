#pragma once
#include "core/AudioManager.h"
#include "core/VideoDecoder.h"
#include "core/Renderer.h"
#include "core/WebSocketController.h"
#include <string>
#include <thread>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <chrono>

class VideoPlayer {
public:
    VideoPlayer();
    ~VideoPlayer();

    bool initialize(const std::string& videoPath, uint16_t wsPort = 9002,
                    bool allowHardwareDecoder = true);
    void run();
    void stop();
    // Thread-safe and async-signal-safe: asks run() to stop and return.
    void requestStop() { stopRequested = true; }
    void play();
    void pause();
    void reset();
    void setVolume(int volume);
    bool isPaused() const { return paused; }

private:
    AudioManager audioManager;
    VideoDecoder decoder;
    Renderer renderer;
    WebSocketController wsController;
    
    bool isRunning;
    bool isDecodingFinished;
    
    std::thread decodeThread;
    std::mutex videoMutex;
    std::condition_variable videoCondition;
    std::queue<AVFrame*> videoFrameQueue;
    
    struct AudioState {
        int stream_index;
        AVCodecContext* codec_ctx;
        SDL_AudioDeviceID deviceId;
    } audio;
    
    bool initializeSDL();
    bool openVideoFile(const std::string& videoPath);
    bool initializeAudio();
    void processFrame();
    void renderFrame(AVFrame* frame);
    void decodeThreadFunction();
    void cleanup();
    static void audioCallback(void* userdata, Uint8* stream, int len);
    
    static constexpr size_t MAX_QUEUE_SIZE = 10;
    
    std::atomic<bool> paused;  // Written by the WebSocket thread
    int volume;
    std::atomic<bool> shouldReset;
    std::atomic<bool> stopRequested{false};  // Written by signals and the WebSocket thread
    static_assert(std::atomic<bool>::is_always_lock_free, "requestStop() must be signal-safe");

    // PTS-based frame pacing
    AVFrame* heldFrame = nullptr;
    std::chrono::steady_clock::time_point ptsWallStart;
    int64_t ptsFirstPts = AV_NOPTS_VALUE;
    int64_t ptsLastPts = AV_NOPTS_VALUE;
    AVRational ptsTimeBase = {0, 0};
    std::chrono::microseconds frameDuration{33333};  // From the stream frame rate
    int consecutiveDrops = 0;
    // Show at least one frame in MAX_CONSECUTIVE_DROPS + 1, so the picture keeps moving.
    static constexpr int MAX_CONSECUTIVE_DROPS = 5;

    // Playback statistics, logged every 10 s
    void logStatsIfDue();
    std::chrono::steady_clock::time_point statsStart{};
    uint64_t statsRendered = 0;
    uint64_t statsDropped = 0;
    uint64_t statsQueueEmpty = 0;
};