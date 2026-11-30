#include "VideoPlayer.h"
#include "utils/Logger.h"
#include <signal.h>
#include <algorithm>
#include <cstdio>
#include <thread>

static VideoPlayer* g_player = nullptr;

// Only async-signal-safe work here: set a flag. The main loop stops the player.
// (Logging, joining threads or calling exit() here can deadlock on a lock that the
// interrupted thread holds.)
static void signal_handler(int) {
    if (g_player) {
        g_player->requestStop();
    }
}

VideoPlayer::VideoPlayer() : isRunning(false), isDecodingFinished(false), paused(false), volume(100), shouldReset(false), wsController(this) {
    g_player = this;
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
}

VideoPlayer::~VideoPlayer() {
    stop();
}

bool VideoPlayer::initialize(const std::string& videoPath, uint16_t wsPort,
                             bool allowHardwareDecoder) {
    // Initialize SDL first
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) < 0) {
        Logger::logError("SDL initialization failed: " + std::string(SDL_GetError()));
        return false;
    }

    if (!decoder.initialize(videoPath, allowHardwareDecoder)) {
        Logger::logError("Failed to initialize decoder");
        return false;
    }

    if (!renderer.initialize(decoder.getCodecContext()->width, 
                           decoder.getCodecContext()->height)) {
        Logger::logError("Failed to initialize renderer");
        return false;
    }

    // Initialize audio if stream exists
    if (decoder.getAudioStream()) {
        Logger::logInfo("Audio stream found, initializing audio...");
        decoder.setAudioManager(&audioManager);
        if (!audioManager.initialize(decoder.getAudioCodecContext(), decoder.getAudioStream())) {
            Logger::logError("Audio initialization failed");
        } else {
            Logger::logInfo("Audio initialized successfully");
        }
    } else {
        Logger::logInfo("No audio stream found");
    }

    // Initialiser le WebSocketController
    if (!wsController.initialize("0.0.0.0", wsPort)) {
        Logger::logError("Failed to initialize WebSocket controller");
        return false;
    }

    // Démarrer le WebSocketController dans un thread séparé
    std::thread wsThread([this]() {
        wsController.start();
    });
    wsThread.detach();  // Détacher le thread pour qu'il s'exécute en arrière-plan

    isRunning = true;
    decoder.startDecoding();
    
    return true;
}

void VideoPlayer::run() {
    while (isRunning && !stopRequested) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
                case SDL_QUIT:
                    requestStop();
                    break;
                case SDL_KEYDOWN:
                    if (event.key.keysym.sym == SDLK_ESCAPE) {
                        Logger::logInfo("ESC pressed, stopping playback...");
                        requestStop();
                    }
                    break;
            }
        }
        if (stopRequested) {
            break;
        }

        if (!paused) {
            processFrame();
        } else {
            SDL_Delay(10);  // Éviter d'utiliser trop de CPU en pause
        }

        if (shouldReset.exchange(false)) {
            decoder.seekToStart();
            if (heldFrame) { av_frame_free(&heldFrame); heldFrame = nullptr; }
            ptsFirstPts = AV_NOPTS_VALUE;
            ptsLastPts = AV_NOPTS_VALUE;
        }
    }

    Logger::logInfo("Stopping playback...");
    stop();
}

void VideoPlayer::processFrame() {
    using Clock = std::chrono::steady_clock;

    if (ptsTimeBase.num == 0) {
        AVStream* vs = decoder.getVideoStream();
        if (vs) {
            ptsTimeBase = vs->time_base;
            AVRational rate = vs->avg_frame_rate.num > 0 ? vs->avg_frame_rate : vs->r_frame_rate;
            if (rate.num > 0 && rate.den > 0) {
                frameDuration = std::chrono::microseconds(av_rescale(1000000, rate.den, rate.num));
            }
        }
    }

    if (!heldFrame)
        heldFrame = decoder.getNextFrame();

    if (!heldFrame) {
        ++statsQueueEmpty;
        SDL_Delay(1);
        logStatsIfDue();
        return;
    }

    if (heldFrame->pts != AV_NOPTS_VALUE && ptsTimeBase.num != 0) {
        // Detect loop: PTS jumped backwards (decoder seeked to start)
        if (ptsFirstPts == AV_NOPTS_VALUE || heldFrame->pts < ptsLastPts) {
            ptsFirstPts = heldFrame->pts;
            ptsWallStart = Clock::now();
        }
        ptsLastPts = heldFrame->pts;
        double frameSec = static_cast<double>(heldFrame->pts - ptsFirstPts)
                        * ptsTimeBase.num / ptsTimeBase.den;
        auto target = ptsWallStart
                    + std::chrono::microseconds(static_cast<int64_t>(frameSec * 1e6));
        auto now = Clock::now();

        if (now < target) {
            // Early: sleep instead of spinning (a spinning loop takes a full CPU core
            // from the decoder). Wake up at least every 5 ms for the SDL events.
            std::this_thread::sleep_until(std::min(target, now + std::chrono::milliseconds(5)));
            return;
        }

        auto late = now - target;
        if (late > std::chrono::seconds(1)) {
            // After a pause or a long stall: restart the clock from this frame,
            // do not drop a second of video.
            ptsFirstPts = heldFrame->pts;
            ptsWallStart = now;
        } else if (late > 2 * frameDuration && consecutiveDrops < MAX_CONSECUTIVE_DROPS) {
            // Late: skip this frame to stay at real-time speed. Before, every frame was
            // shown, so a slow decoder or display played the video in slow motion.
            av_frame_free(&heldFrame);
            ++consecutiveDrops;
            ++statsDropped;
            logStatsIfDue();
            return;
        }
    }

    renderer.renderFrame(heldFrame);
    av_frame_free(&heldFrame);
    heldFrame = nullptr;
    consecutiveDrops = 0;
    ++statsRendered;
    logStatsIfDue();
}

void VideoPlayer::logStatsIfDue() {
    using Clock = std::chrono::steady_clock;
    auto now = Clock::now();
    if (statsStart == Clock::time_point{}) {
        statsStart = now;
        return;
    }
    auto elapsed = now - statsStart;
    if (elapsed < std::chrono::seconds(10)) {
        return;
    }

    double seconds = std::chrono::duration<double>(elapsed).count();
    char line[160];
    std::snprintf(line, sizeof(line),
                  "Playback: %.1f fps shown, %.1f fps dropped (late), queue %zu frames, decoder %s",
                  statsRendered / seconds, statsDropped / seconds, decoder.queuedFrames(),
                  decoder.isUsingHardwareDecoder() ? "hardware" : "software");
    Logger::logInfo(line);

    statsStart = now;
    statsRendered = 0;
    statsDropped = 0;
    statsQueueEmpty = 0;
}

void VideoPlayer::stop() {
    isRunning = false;
    if (heldFrame) { av_frame_free(&heldFrame); heldFrame = nullptr; }
    decoder.stopDecoding();
    audioManager.stop();
    wsController.stop();
}

void VideoPlayer::play() {
    paused = false;
}

void VideoPlayer::pause() {
    paused = true;
}

void VideoPlayer::reset() {
    shouldReset = true;
}

void VideoPlayer::setVolume(int vol) {
    volume = std::min(100, std::max(0, vol));
    // Appliquer le volume à l'audio
    if (audioManager.isInitialized()) {
        audioManager.setVolume(volume / 100.0f);
    }
}