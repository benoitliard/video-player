#!/bin/bash
# Converts a video for the player on a Raspberry Pi 4:
# H.264 High, 8-bit 4:2:0, AAC stereo 48 kHz, MP4 with "faststart".
#
# Usage: convert_for_rpi.sh [--1080p] <input> <output.mp4>
#   Default: 1280x720. The Raspberry Pi 4 decodes and shows 2.25 times fewer pixels
#            than in 1080p, and the display scales the picture.
#   --1080p: 1920x1080, for a sharper picture when the Raspberry Pi keeps up.
# The aspect ratio is kept (black bars when necessary). The frame rate is not changed.
set -euo pipefail

WIDTH=1280
HEIGHT=720
MAXRATE=5M
if [ "${1:-}" = "--1080p" ]; then
    WIDTH=1920
    HEIGHT=1080
    MAXRATE=10M
    shift
fi

if [ "$#" -ne 2 ]; then
    echo "Usage: $0 [--1080p] <input> <output.mp4>" >&2
    exit 1
fi

INPUT=$1
OUTPUT=$2

ffmpeg -hide_banner -i "$INPUT" \
    -map 0:v:0 -map 0:a:0? -map_metadata -1 \
    -vf "scale=${WIDTH}:${HEIGHT}:force_original_aspect_ratio=decrease:flags=lanczos,pad=${WIDTH}:${HEIGHT}:(ow-iw)/2:(oh-ih)/2,format=yuv420p" \
    -c:v libx264 -preset slow -profile:v high -level:v 4.0 \
    -crf 20 -maxrate "$MAXRATE" -bufsize 10M -g 60 \
    -colorspace bt709 -color_primaries bt709 -color_trc bt709 -color_range tv \
    -c:a aac -b:a 128k -ac 2 -ar 48000 \
    -movflags +faststart \
    -y "$OUTPUT"
