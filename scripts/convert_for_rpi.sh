#!/bin/bash
# Converts a video for the player on a Raspberry Pi 4:
# H.264 High, 8-bit 4:2:0, AAC stereo 48 kHz, MP4 with "faststart".
#
# Usage: convert_for_rpi.sh [--720p] <input> <output.mp4>
#   Default: 1920x1080. The hardware H.264 decoder of the Raspberry Pi 4 plays 1080p30
#            with about 20 % CPU. Use 1080p for a 1080p or 4K display.
#   --720p:  1280x720, smaller file, for a 720p display or the software decoder.
# The aspect ratio is kept (black bars when necessary). The frame rate is not changed.
# A video that is already H.264 8-bit 4:2:0 up to 1080p does not need a conversion.
set -euo pipefail

WIDTH=1920
HEIGHT=1080
MAXRATE=10M
if [ "${1:-}" = "--720p" ]; then
    WIDTH=1280
    HEIGHT=720
    MAXRATE=5M
    shift
fi

if [ "$#" -ne 2 ]; then
    echo "Usage: $0 [--720p] <input> <output.mp4>" >&2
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
