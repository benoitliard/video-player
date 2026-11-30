#!/usr/bin/env python3
"""Draws a calibration chart to measure the visible part of a masked screen.

Each numbered frame is drawn N pixels inside the screen edges (every 20 pixels).
On the screen, read on each side the smallest number that is fully visible: that is the
number of pixels hidden by the mask on that side. Use these values to set VIDEO_SCALE,
VIDEO_SHIFT_X and VIDEO_SHIFT_Y in video-player.env.

Usage: make_calibration.py [output.png] [width] [height]   (needs Pillow)
"""
import sys
from PIL import Image, ImageDraw, ImageFont

OUT = sys.argv[1] if len(sys.argv) > 1 else "calibration-1920x1080.png"
W = int(sys.argv[2]) if len(sys.argv) > 2 else 1920
H = int(sys.argv[3]) if len(sys.argv) > 3 else 1080
STEP = 20
MAX_INSET = 300
COLORS = [(255, 255, 255), (255, 220, 0), (0, 220, 255), (255, 80, 200)]

FONT_PATHS = [
    "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
]


def font(size):
    for path in FONT_PATHS:
        try:
            return ImageFont.truetype(path, size)
        except OSError:
            pass
    return ImageFont.load_default()


img = Image.new("RGB", (W, H), (0, 0, 0))
draw = ImageDraw.Draw(img)
label_font = font(22)

for i, inset in enumerate(range(0, MAX_INSET + 1, STEP)):
    color = COLORS[i % len(COLORS)]
    left, top, right, bottom = inset, inset, W - 1 - inset, H - 1 - inset
    draw.rectangle([left, top, right, bottom], outline=color, width=2)
    text = str(inset)
    # Labels just inside their frame, at a different place for each frame (no overlap).
    along_x = 360 + i * 76
    along_y = 330 + i * 26
    draw.text((left + 5, along_y), text, fill=color, font=label_font, anchor="lm")    # left
    draw.text((right - 5, along_y), text, fill=color, font=label_font, anchor="rm")   # right
    draw.text((along_x, top + 4), text, fill=color, font=label_font, anchor="mt")     # top
    draw.text((along_x, bottom - 4), text, fill=color, font=label_font, anchor="mb")  # bottom

# Screen center and instructions
cx, cy = W // 2, H // 2
draw.line([cx - 40, cy, cx + 40, cy], fill=(255, 0, 0), width=3)
draw.line([cx, cy - 40, cx, cy + 40], fill=(255, 0, 0), width=3)
title = font(40)
draw.text((cx, cy - 110), "Calibration", fill=(255, 255, 255), font=title, anchor="mm")
info = font(28)
draw.text((cx, cy + 90), "Note the smallest number fully visible on each side:",
          fill=(200, 200, 200), font=info, anchor="mm")
draw.text((cx, cy + 135), "left, right, top, bottom", fill=(200, 200, 200), font=info, anchor="mm")

img.save(OUT)
print(OUT)
