#pragma once
#include <iostream>
#include <string>

class Logger {
public:
    static void logInfo(const std::string& message);
    static void logError(const std::string& message);
    static void logPerformance(const std::string& message);

    // Per-frame logs. Off by default: set VIDEO_PLAYER_DEBUG=1 to enable them.
    // Several lines per frame cost CPU on a Raspberry Pi and wear the SD card.
    static bool debugEnabled();
};

// The message is built only when debug logs are enabled.
#define LOG_DEBUG(message) \
    do { if (Logger::debugEnabled()) Logger::logInfo(message); } while (0)
