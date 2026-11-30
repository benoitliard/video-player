#pragma once
#include <SDL2/SDL.h>
#include <string>

extern "C" {
    #include <libavcodec/avcodec.h>
    #include <libswscale/swscale.h>
    #include <libavutil/pixfmt.h>
}

class Renderer {
public:
    Renderer();
    ~Renderer();

    bool initialize(int width, int height);
    void cleanup();
    void renderFrame(AVFrame* frame);
    
private:
    SDL_Window* window;
    SDL_Renderer* renderer;
    SDL_Texture* texture;
    SwsContext* swsContext;  // Created on demand, only for frames that are not YUV420P

    // Conversion buffers (YUV420P, same size as the texture)
    uint8_t* yPlane;
    uint8_t* uPlane;
    uint8_t* vPlane;

    int textureWidth = 0;
    int textureHeight = 0;
    int chromaWidth = 0;
    int chromaHeight = 0;
    bool conversionLogged = false;
}; 