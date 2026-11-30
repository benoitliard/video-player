#include "Renderer.h"
#include "../utils/Logger.h"

Renderer::Renderer() 
    : window(nullptr)
    , renderer(nullptr)
    , texture(nullptr)
    , swsContext(nullptr)
    , yPlane(nullptr)
    , uPlane(nullptr)
    , vPlane(nullptr) {
}

Renderer::~Renderer() {
    cleanup();
}

bool Renderer::initialize(int width, int height) {
    // Force KMSDRM driver for hardware acceleration
    if (!SDL_SetHint(SDL_HINT_RENDER_DRIVER, "KMSDRM")) {
        Logger::logError("Failed to set KMSDRM hint");
    }
    if (!SDL_SetHint(SDL_HINT_RENDER_VSYNC, "1")) {
        Logger::logError("Failed to set VSYNC hint");
    }
    if (!SDL_SetHint(SDL_HINT_VIDEO_DOUBLE_BUFFER, "1")) {
        Logger::logError("Failed to set double buffer hint");
    }
    // Bilinear filter when the video and the display sizes differ. SDL uses
    // "nearest" by default: a 720p video on a 1080p output looks jagged.
    if (!SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear")) {
        Logger::logError("Failed to set scale quality hint");
    }

    window = SDL_CreateWindow(
        "Video Player",
        SDL_WINDOWPOS_UNDEFINED,
        SDL_WINDOWPOS_UNDEFINED,
        1920, 1080,
        SDL_WINDOW_SHOWN | SDL_WINDOW_FULLSCREEN_DESKTOP
    );

    if (!window) {
        Logger::logError("Window creation failed: " + std::string(SDL_GetError()));
        return false;
    }

    renderer = SDL_CreateRenderer(window, -1, 
        SDL_RENDERER_ACCELERATED | 
        SDL_RENDERER_PRESENTVSYNC | 
        SDL_RENDERER_TARGETTEXTURE
    );

    if (!renderer) {
        Logger::logError("Renderer creation failed: " + std::string(SDL_GetError()));
        return false;
    }

    texture = SDL_CreateTexture(
        renderer,
        SDL_PIXELFORMAT_IYUV,
        SDL_TEXTUREACCESS_STREAMING,
        width,
        height
    );

    if (!texture) {
        Logger::logError("Texture creation failed: " + std::string(SDL_GetError()));
        return false;
    }

    textureWidth = width;
    textureHeight = height;
    // Chroma planes are half size, rounded up (odd dimensions)
    chromaWidth = (width + 1) / 2;
    chromaHeight = (height + 1) / 2;

    // Allouer les buffers YUV. They are used only when a frame needs a conversion.
    // swscale can write a few bytes after the end of a line, so add a margin.
    static constexpr size_t PADDING = 64;
    yPlane = new uint8_t[static_cast<size_t>(width) * height + PADDING];
    uPlane = new uint8_t[static_cast<size_t>(chromaWidth) * chromaHeight + PADDING];
    vPlane = new uint8_t[static_cast<size_t>(chromaWidth) * chromaHeight + PADDING];

    // Log the output: on a Raspberry Pi 4, a 4K display costs much more GPU time
    // than a 1080p display for the same video.
    SDL_RendererInfo info;
    SDL_DisplayMode mode;
    int outW = 0, outH = 0;
    SDL_GetRendererOutputSize(renderer, &outW, &outH);
    if (SDL_GetRendererInfo(renderer, &info) == 0 &&
        SDL_GetCurrentDisplayMode(SDL_GetWindowDisplayIndex(window), &mode) == 0) {
        Logger::logInfo("Display: " + std::to_string(mode.w) + "x" + std::to_string(mode.h) +
                        "@" + std::to_string(mode.refresh_rate) + "Hz, output " +
                        std::to_string(outW) + "x" + std::to_string(outH) +
                        ", video driver " + SDL_GetCurrentVideoDriver() +
                        ", renderer " + info.name +
                        ((info.flags & SDL_RENDERER_ACCELERATED) ? " (accelerated)" : " (software)"));
    }

    SDL_RenderSetLogicalSize(renderer, width, height);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);

    return true;
}

void Renderer::renderFrame(AVFrame* frame) {
    if (!frame || !texture) return;

    const AVPixelFormat format = static_cast<AVPixelFormat>(frame->format);
    const bool matchesTexture = format == AV_PIX_FMT_YUV420P
        && frame->width == textureWidth
        && frame->height == textureHeight
        && frame->linesize[0] > 0 && frame->linesize[1] > 0 && frame->linesize[2] > 0;

    if (matchesTexture) {
        // Usual case: give the decoder planes to SDL directly, without an extra copy.
        SDL_UpdateYUVTexture(
            texture,
            nullptr,
            frame->data[0], frame->linesize[0],
            frame->data[1], frame->linesize[1],
            frame->data[2], frame->linesize[2]
        );
    } else {
        // Other formats (NV12 from a hardware decoder, 10-bit, full range...) or sizes:
        // convert to the YUV420P layout of the texture.
        swsContext = sws_getCachedContext(
            swsContext,
            frame->width, frame->height, format,
            textureWidth, textureHeight, AV_PIX_FMT_YUV420P,
            SWS_BILINEAR, nullptr, nullptr, nullptr
        );

        if (!swsContext) {
            if (!conversionLogged) {
                Logger::logError("Cannot convert this video pixel format for display");
                conversionLogged = true;
            }
            return;
        }

        if (!conversionLogged) {
            Logger::logInfo("Video frames need a pixel format conversion before display (slower)");
            conversionLogged = true;
        }

        uint8_t* planes[4] = {yPlane, uPlane, vPlane, nullptr};
        int strides[4] = {textureWidth, chromaWidth, chromaWidth, 0};

        sws_scale(swsContext,
                  frame->data, frame->linesize, 0, frame->height,
                  planes, strides);

        SDL_UpdateYUVTexture(
            texture,
            nullptr,
            yPlane, strides[0],
            uPlane, strides[1],
            vPlane, strides[2]
        );
    }

    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, texture, nullptr, nullptr);
    SDL_RenderPresent(renderer);
}

void Renderer::cleanup() {
    delete[] yPlane;
    delete[] uPlane;
    delete[] vPlane;
    yPlane = uPlane = vPlane = nullptr;

    if (texture) {
        SDL_DestroyTexture(texture);
        texture = nullptr;
    }

    if (renderer) {
        SDL_DestroyRenderer(renderer);
        renderer = nullptr;
    }

    if (window) {
        SDL_DestroyWindow(window);
        window = nullptr;
    }

    if (swsContext) {
        sws_freeContext(swsContext);
        swsContext = nullptr;
    }
}