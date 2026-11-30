#include "VideoPlayer.h"
#include <iostream>
#include <string>

static void printUsage(const char* program) {
    std::cerr << "Usage: " << program << " [--no-hwdec] <video_file>" << std::endl;
    std::cerr << "  --no-hwdec  Do not try the hardware (V4L2 M2M) video decoder" << std::endl;
}

int main(int argc, char* argv[]) {
    std::string videoPath;
    bool allowHardwareDecoder = true;

    for (int i = 1; i < argc; i++) {
        const std::string arg = argv[i];
        if (arg == "--no-hwdec") {
            allowHardwareDecoder = false;
        } else if (videoPath.empty()) {
            videoPath = arg;
        } else {
            printUsage(argv[0]);
            return 1;
        }
    }

    if (videoPath.empty()) {
        printUsage(argv[0]);
        return 1;
    }

    VideoPlayer player;

    if (!player.initialize(videoPath, 9002, allowHardwareDecoder)) {
        return 1;
    }

    player.run();

    return 0;
}
