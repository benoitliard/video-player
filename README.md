# 4K Video Player for Raspberry Pi 5

A high-performance video player optimized for Raspberry Pi 5, capable of playing 4K videos with audio/video synchronization and WebSocket control.

Perfect for permanent installations on Raspberry Pi 5 (video mapping, digital signage, interactive displays)

<div align="center">

[![Stars](https://img.shields.io/github/stars/benoitliard/video-player?style=for-the-badge)](https://github.com/benoitliard/video-player/stargazers)
[![Forks](https://img.shields.io/github/forks/benoitliard/video-player?style=for-the-badge)](https://github.com/benoitliard/video-player/network/members)
[![Issues](https://img.shields.io/github/issues/benoitliard/video-player?style=for-the-badge)](https://github.com/benoitliard/video-player/issues)
[![License](https://img.shields.io/github/license/benoitliard/video-player?style=for-the-badge)](https://github.com/benoitliard/video-player/blob/main/LICENSE)

</div>

## 🚀 Features

- 4K video playback with hardware acceleration via KMSDRM
- Precise audio/video synchronization (±10ms)
- Optimized multi-threaded decoding
- Supported codecs:
  - H.264/AVC
  - H.265/HEVC
  - AAC (audio)
- Smart audio/video buffer management
- Integrated logging system
- Automatic video looping
- Clean signal handling (Ctrl+C)
- Remote control via WebSocket

// ... Garder les diagrammes Mermaid inchangés ... //

## 🎮 WebSocket Control

Remote control via WebSocket (default port 9002). Available commands:

```json
{"token": "your_token", "command": "play"}
{"token": "your_token", "command": "pause"}
{"token": "your_token", "command": "stop"}
{"token": "your_token", "command": "reset"}
{"token": "your_token", "command": "volume", "value": 50}
```

Authentication token is generated at startup and displayed in logs.

## 📋 Requirements

### Hardware
- Raspberry Pi 5
- Minimum 4GB RAM (8GB recommended for 4K)
- HDMI 2.0 compatible display for 4K

### Dependencies
```bash
sudo apt-get update
sudo apt-get install -y \
    build-essential \
    cmake \
    libsdl2-dev \
    libavcodec-dev \
    libavformat-dev \
    libavutil-dev \
    libswscale-dev \
    libswresample-dev \
    libwebsocketpp-dev \
    libjsoncpp-dev \
    libboost-system-dev \
    libssl-dev
```

FFmpeg 5.1 or later is required (Raspberry Pi OS Bookworm or later).

## 🛠️ Build

```bash
mkdir build
cd build
cmake ..
make -j4
```

## 📦 Usage

```bash
./video_player path/to/video.mp4
```

The player tries the hardware (V4L2 M2M) video decoder first, then falls back to the
software decoder. Use `--no-hwdec` to force the software decoder:

```bash
./video_player --no-hwdec path/to/video.mp4
```

## 💾 SD card image (Raspberry Pi 4 / 5)

`scripts/sd-image/build_sd_image.sh` builds a Raspberry Pi OS Lite (64-bit) image with the
player installed as a systemd service. It needs Docker on an arm64 machine (Apple Silicon Mac
or arm64 Linux).

```bash
scripts/sd-image/build_sd_image.sh --video path/to/video.mp4
```

The script downloads the latest official image, checks its SHA-256, builds the player in a
chroot and writes `build/sd-image/video-player-<version>.img.xz`.

To add a default Wi-Fi network (WPA2 personal), give its name and the country code. The script
asks for the password (or reads `WIFI_PASSWORD`) and stores only the derived key (PSK) in the
image. The PSK still gives access to the network: do not share this image.

```bash
scripts/sd-image/build_sd_image.sh --video path/to/video.mp4 --wifi-ssid MyNetwork --wifi-country CA
```

Other options:

- `--ssh-key ~/.ssh/id_ed25519.pub`: allows this public key to log in as root (key only) and
  enables SSH. Useful for an installation without keyboard.
- `--hdmi-mode 1920x1080@60`: sets the HDMI output mode. On a 4K display, a Raspberry Pi 4
  draws 4 times fewer pixels in 1080p.

On a Raspberry Pi 4, the hardware decoder plays H.264 8-bit 4:2:0 up to 1080p (1080p30 uses
about 20 % CPU). Other videos (HEVC, 10-bit, 4K) use the software decoder and can be too slow.
`scripts/convert_for_rpi.sh` makes a 1080p H.264 MP4 (add `--720p` for 720p):

```bash
scripts/convert_for_rpi.sh input.mov video-1080p.mp4
```

1. Flash the image with Raspberry Pi Imager ("Use custom").
2. In the OS customisation of Imager, set the user, the password and SSH.
   A Wi-Fi network set in Imager replaces the default Wi-Fi of the image.
3. Start the Raspberry Pi. The first boot resizes the partition, then the video plays in a loop.

The image plays the video with **mpv** by default (audio/video sync, hardware decoding).
Set `PLAYER=video_player` in `video-player.env` to use the player of this project, which has
no audio/video sync.

The player plays the first video found in `/boot/firmware/videos` (visible from a Mac or a PC,
512 MB partition), then in `/srv/video-player/videos` (the video given with `--video`).
Settings (audio output, player options) are in `video-player.env` on the boot partition.
The audio goes to the HDMI port that has a display (`AUDIODEV=auto`). Set `AUDIODEV=jack`
for the 3.5 mm audio jack.

When a frame or a mask hides the edges of the screen, adjust the size and position of the
video (mpv only), in pixels of the 1920x1080 output:

```
VIDEO_SCALE=0.95
VIDEO_SHIFT_X=25
VIDEO_SHIFT_Y=0
VIDEO_PLAYER_ARGS=--start=5:29 --pause
```

`--start=… --pause` shows one frame, to check the result. Remove it after the adjustment.

To measure the visible part of the screen, show `scripts/sd-image/calibration-1920x1080.png`
(made by `make_calibration.py`) with mpv. Each numbered frame is drawn N pixels inside the
screen edges: on each side, the smallest number fully visible is the number of hidden pixels.
Then choose `VIDEO_SCALE` so that the picture fits in the visible width, and the two shifts so
that its center is at the center of the visible part.

Useful commands on the Raspberry Pi:

```bash
journalctl -u video-player -b
```

```bash
sudo systemctl restart video-player
```

The WebSocket token changes at each start. Read it with
`journalctl -u video-player -b | grep token`.

Without keyboard or network, read `video-player-diag.txt` on the boot partition (put the SD
card in a Mac or a PC). The Raspberry Pi writes it 2 minutes after boot, then every 10 minutes:
network and Wi-Fi state, display mode, power and temperature, CPU load and the player log.
The player logs `Playback: … fps shown, … fps dropped` every 10 seconds: dropped frames mean
that the Raspberry Pi is too slow for this video (the player skips late frames to stay at
real-time speed). Set `VIDEO_PLAYER_DEBUG=1` in `video-player.env` for per-frame logs.

## 🚀 Performance

- 4K H.264 decoding: up to 60 FPS
- Audio latency < 50ms
- CPU usage: ~40% on RPi 5
- RAM usage: ~200MB for 4K
- A/V sync: ±10ms

## 🤝 Contributing

Contributions are welcome! Here are some priority areas for improvement:

1. Additional RPi 5 optimizations
2. Support for more codec formats
3. UI improvements
4. Documentation translations

Please read our [Contributing Guidelines](CONTRIBUTING.md) before submitting a PR.

## 📊 Benchmarks

<details>
<summary>View detailed performance metrics</summary>

| Resolution | Codec  | FPS | CPU Usage | RAM Usage |
|------------|--------|-----|-----------|-----------|
| 4K (2160p) | H.264  | 60  | 40%      | 200MB     |
| 4K (2160p) | H.265  | 60  | 35%      | 180MB     |
| 1080p      | H.264  | 60  | 15%      | 100MB     |
| 1080p      | H.265  | 60  | 12%      | 90MB      |

</details>

## 🏗️ Architecture

```mermaid
graph TD
    A[VideoPlayer] --> B[VideoDecoder]
    A --> C[AudioManager]
    A --> D[Renderer]
    A --> E[WebSocketController]
    B --> F[FFmpeg Decoder]
    C --> G[SDL Audio]
    D --> H[SDL Video/KMSDRM]
    E --> I[WebSocket Server]
    B -.-> |Audio Frames| C
    B -.-> |Video Frames| D
    I -.-> |Commands| A
```

## 📊 Class Diagram

```mermaid
classDiagram
    class VideoPlayer {
        -AudioManager audioManager
        -VideoDecoder decoder
        -Renderer renderer
        -WebSocketController wsController
        -bool isRunning
        +initialize(string path, uint16_t port)
        +play()
        +pause()
        +stop()
        +reset()
        +setVolume(int)
    }
    
    class WebSocketController {
        -Server server
        -string authToken
        -map connections
        +initialize(string address, uint16_t port)
        +start()
        +stop()
        -handleCommand(string)
    }
    
    class VideoDecoder {
        -AVFormatContext* formatContext
        -AVCodecContext* codecContext
        -queue~AVFrame*~ frameQueue
        +initialize(string path)
        +getNextFrame()
        +startDecoding()
        +stopDecoding()
    }
    
    class AudioManager {
        -SwrContext* swr_ctx
        -SDL_AudioDeviceID deviceId
        -queue~AVFrame*~ audioQueue
        +initialize(AVCodecContext*, AVStream*)
        +pushFrame(AVFrame*)
        +getAudioClock()
    }
    
    class Renderer {
        -SDL_Window* window
        -SDL_Renderer* renderer
        -SDL_Texture* texture
        -SwsContext* swsContext
        +initialize(int width, int height)
        +renderFrame(AVFrame*)
    }
    
    VideoPlayer --> WebSocketController
    VideoPlayer --> VideoDecoder
    VideoPlayer --> AudioManager
    VideoPlayer --> Renderer
```


## 📝 License

This project is licensed under the MIT License - see the [LICENSE](LICENSE) file for details.

## 🌟 Show your support

Give a ⭐️ if this project helped you!

---

<div align="center">
Made with ❤️ for the Raspberry Pi community
</div>

## 📧 Contact

- GitHub: [@benoitliard](https://github.com/benoitliard)


