#!/bin/bash
# Builds a Raspberry Pi OS Lite (64-bit) SD card image with video_player installed
# as a service. The image runs on a Raspberry Pi 4 and on a Raspberry Pi 5.
#
# Needs Docker on an arm64 machine (Apple Silicon Mac, arm64 Linux).
#
# Usage: scripts/sd-image/build_sd_image.sh [--video <file>] [--wifi-ssid <name> --wifi-country <CC>]
#   --video <file>        Video to put in the image (played in a loop at startup).
#                         Without it, copy a video to the "videos" folder of the boot partition.
#   --wifi-ssid <name>    Default Wi-Fi network (WPA2 personal).
#   --wifi-country <CC>   Wi-Fi country code (ISO 3166, for example CA, FR). Required with
#                         --wifi-ssid: Raspberry Pi OS blocks the Wi-Fi until it is set.
#   The Wi-Fi password comes from the WIFI_PASSWORD variable, else the script asks for it.
#   The image keeps only the derived key (PSK), not the password. The PSK still gives
#   access to the network: do not share an image that contains it.
#
# Result: build/sd-image/video-player-<raspios-version>.img.xz
# Flash it with Raspberry Pi Imager ("Use custom"), and set the user, the password
# and SSH in the OS customisation of Imager.
set -euo pipefail

REPO=$(cd "$(dirname "$0")/../.." && pwd)
OUT_DIR="$REPO/build/sd-image"
BASE_DIR="$OUT_DIR/base"
LATEST_URL=https://downloads.raspberrypi.com/raspios_lite_arm64_latest
VIDEO=""
WIFI_SSID=""
WIFI_COUNTRY=""

while [ $# -gt 0 ]; do
    case $1 in
        --video) VIDEO=$2; shift 2 ;;
        --wifi-ssid) WIFI_SSID=$2; shift 2 ;;
        --wifi-country) WIFI_COUNTRY=$2; shift 2 ;;
        -h|--help) sed -n '2,22p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 1 ;;
    esac
done

if [ -n "$VIDEO" ] && [ ! -f "$VIDEO" ]; then
    echo "Video not found: $VIDEO" >&2
    exit 1
fi

WIFI_PSK_HEX=""
if [ -n "$WIFI_SSID" ]; then
    if ! [[ $WIFI_COUNTRY =~ ^[A-Z]{2}$ ]]; then
        echo "--wifi-country must be a 2-letter code in capitals (for example CA)" >&2
        exit 1
    fi
    if [ -z "${WIFI_PASSWORD:-}" ]; then
        read -rsp "Wi-Fi password for \"$WIFI_SSID\": " WIFI_PASSWORD
        echo
    fi
    if [ ${#WIFI_PASSWORD} -lt 8 ] || [ ${#WIFI_PASSWORD} -gt 63 ]; then
        echo "A WPA2 password has 8 to 63 characters" >&2
        exit 1
    fi
    # WPA2 PSK = PBKDF2-HMAC-SHA1(password, SSID, 4096 iterations, 32 bytes).
    # The password goes through the environment, never on a command line.
    WIFI_PSK_HEX=$(WIFI_SSID="$WIFI_SSID" WIFI_PASSWORD="$WIFI_PASSWORD" python3 -c '
import hashlib, os
print(hashlib.pbkdf2_hmac("sha1", os.environ["WIFI_PASSWORD"].encode(),
                          os.environ["WIFI_SSID"].encode(), 4096, 32).hex())')
    unset WIFI_PASSWORD
fi
export WIFI_SSID WIFI_COUNTRY WIFI_PSK_HEX

arch=$(docker info --format '{{.Architecture}}')
case $arch in
    aarch64|arm64) ;;
    *) echo "Docker must run on arm64 (found: $arch). The chroot runs Raspberry Pi OS binaries." >&2
       exit 1 ;;
esac

sha256() {
    if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | awk '{print $1}'
}

mkdir -p "$BASE_DIR"

# Resolve "latest" to a fixed file name (the download is kept for the next builds).
URL=$(curl -fsSIL -o /dev/null -w '%{url_effective}' "$LATEST_URL")
NAME=$(basename "$URL")
if [ ! -f "$BASE_DIR/$NAME" ]; then
    echo "==> Downloading $NAME"
    curl -fL --progress-bar -o "$BASE_DIR/$NAME.part" "$URL"
    mv "$BASE_DIR/$NAME.part" "$BASE_DIR/$NAME"
fi

echo "==> Checking the SHA-256 of $NAME"
expected=$(curl -fsSL "$URL.sha256" | awk '{print $1}')
actual=$(sha256 "$BASE_DIR/$NAME")
if [ -z "$expected" ] || [ "$expected" != "$actual" ]; then
    echo "Checksum error for $NAME (expected: ${expected:-none}, found: $actual)" >&2
    exit 1
fi

# Build tools and dependencies need about 1.5 GB. Add the size of the video.
EXTRA_MB=2560
VIDEO_NAME=""
VIDEO_SIZE=0
if [ -n "$VIDEO" ]; then
    VIDEO_NAME=$(basename "$VIDEO")
    VIDEO_SIZE=$(wc -c < "$VIDEO" | tr -d ' ')
    EXTRA_MB=$((EXTRA_MB + VIDEO_SIZE / 1048576 + 64))
fi

IMG_NAME="video-player-${NAME%.img.xz}.img"

# The video is sent on stdin: Docker Desktop cannot always mount folders such as ~/Downloads.
docker run --rm -i --privileged \
    -v "$REPO":/src:ro \
    -v "$OUT_DIR":/work \
    -e VIDEO_NAME="$VIDEO_NAME" \
    -e VIDEO_SIZE="$VIDEO_SIZE" \
    -e WIFI_SSID -e WIFI_COUNTRY -e WIFI_PSK_HEX \
    debian:trixie \
    bash /src/scripts/sd-image/assemble_image.sh "/work/base/$NAME" "/work/$IMG_NAME" "$EXTRA_MB" \
    < "${VIDEO:-/dev/null}"

echo
echo "Image: $OUT_DIR/$IMG_NAME.xz"
