#!/bin/bash
# Runs in a privileged arm64 Debian container (started by build_sd_image.sh).
# Turns the official Raspberry Pi OS Lite image into the video player image.
#
# Usage: assemble_image.sh <base.img.xz> <output.img> <extra_mb>
#   /src           repository (read-only)
#   VIDEO_NAME     when set, the video is read on stdin and saved with this name
#   VIDEO_SIZE     size of the video in bytes (checked after the copy)
set -euo pipefail

BASE_XZ=$1
OUT_IMG=$2
EXTRA_MB=$3
VIDEO_NAME=${VIDEO_NAME:-}
VIDEO_SIZE=${VIDEO_SIZE:-0}

ROOT=/mnt/rpi-root
ROOT_LOOP=""
BOOT_LOOP=""

log() { echo "==> $*"; }

cleanup() {
    set +e
    if mountpoint -q "$ROOT"; then
        umount -R "$ROOT"
    fi
    [ -n "$BOOT_LOOP" ] && losetup -d "$BOOT_LOOP" 2>/dev/null
    [ -n "$ROOT_LOOP" ] && losetup -d "$ROOT_LOOP" 2>/dev/null
}
trap cleanup EXIT

log "Installing the image tools"
apt-get update -qq
apt-get install -y -qq --no-install-recommends xz-utils fdisk e2fsprogs mount util-linux >/dev/null

log "Decompressing $(basename "$BASE_XZ")"
xz -dc -T0 "$BASE_XZ" > "$OUT_IMG"

log "Adding ${EXTRA_MB} MB to the root partition"
truncate -s +"${EXTRA_MB}M" "$OUT_IMG"
echo ', +' | sfdisk --quiet --no-reread --no-tell-kernel -N 2 "$OUT_IMG"

read -r BOOT_START BOOT_SECTORS < <(partx -g -o START,SECTORS --nr 1 "$OUT_IMG")
read -r ROOT_START ROOT_SECTORS < <(partx -g -o START,SECTORS --nr 2 "$OUT_IMG")

# Loop devices with an offset: partition device nodes (loopXp1) do not appear in a container.
BOOT_LOOP=$(losetup -f --show -o $((BOOT_START * 512)) --sizelimit $((BOOT_SECTORS * 512)) "$OUT_IMG")
ROOT_LOOP=$(losetup -f --show -o $((ROOT_START * 512)) --sizelimit $((ROOT_SECTORS * 512)) "$OUT_IMG")

# e2fsck returns 1 when it corrected something: that is not an error.
e2fsck -fy "$ROOT_LOOP" >/dev/null || [ $? -le 1 ]
resize2fs "$ROOT_LOOP" >/dev/null

mkdir -p "$ROOT"
mount "$ROOT_LOOP" "$ROOT"
mount "$BOOT_LOOP" "$ROOT/boot/firmware"

log "Copying the sources to /opt/video-player/src"
install -d "$ROOT/opt/video-player/src"
tar -C /src --exclude=./.git --exclude=./build --exclude=./.omc -cf - . | tar -C "$ROOT/opt/video-player/src" -xf -

log "Copying the settings file and the videos folder to the boot partition"
install -m 0644 /src/scripts/sd-image/video-player.env "$ROOT/boot/firmware/video-player.env"
install -d "$ROOT/boot/firmware/videos"

# Optional HDMI output mode (kernel KMS "video=" option), for example 1920x1080@60.
# On a 4K display, the Raspberry Pi 4 GPU draws 4 times more pixels than in 1080p.
if [ -n "${HDMI_MODE:-}" ]; then
    if ! [[ $HDMI_MODE =~ ^[0-9]+x[0-9]+(@[0-9]+)?$ ]]; then
        echo "HDMI_MODE must look like 1920x1080@60" >&2
        exit 1
    fi
    log "Setting the HDMI output mode to $HDMI_MODE"
    # cmdline.txt must stay on one line.
    sed -i -E -e 's/ video=HDMI-A-[0-9]:[^ ]*//g' \
        -e "1 s/\$/ video=HDMI-A-1:$HDMI_MODE video=HDMI-A-2:$HDMI_MODE/" \
        "$ROOT/boot/firmware/cmdline.txt"
fi

if [ -n "$VIDEO_NAME" ]; then
    log "Copying the video: $VIDEO_NAME"
    install -d "$ROOT/srv/video-player/videos"
    cat > "$ROOT/srv/video-player/videos/$VIDEO_NAME"
    chmod 0644 "$ROOT/srv/video-player/videos/$VIDEO_NAME"
    copied=$(stat -c %s "$ROOT/srv/video-player/videos/$VIDEO_NAME")
    if [ "$copied" != "$VIDEO_SIZE" ]; then
        echo "Video copy incomplete: $copied bytes instead of $VIDEO_SIZE" >&2
        exit 1
    fi
fi

log "Preparing the chroot"
mount -t proc proc "$ROOT/proc"
mount -t sysfs sys "$ROOT/sys"
mount --bind /dev "$ROOT/dev"
mount --bind /dev/pts "$ROOT/dev/pts"

# Network: use the DNS of the container, put the original file back after.
if [ -e "$ROOT/etc/resolv.conf" ] || [ -L "$ROOT/etc/resolv.conf" ]; then
    mv "$ROOT/etc/resolv.conf" "$ROOT/etc/resolv.conf.video-player-orig"
fi
cp /etc/resolv.conf "$ROOT/etc/resolv.conf"

# Do not start services in the chroot.
printf '#!/bin/sh\nexit 101\n' > "$ROOT/usr/sbin/policy-rc.d"
chmod 0755 "$ROOT/usr/sbin/policy-rc.d"

# Libraries preloaded for a Raspberry Pi CPU can fail in a chroot.
if [ -f "$ROOT/etc/ld.so.preload" ]; then
    mv "$ROOT/etc/ld.so.preload" "$ROOT/etc/ld.so.preload.video-player-orig"
fi

log "Building and installing video_player in the chroot"
chroot "$ROOT" /bin/bash /opt/video-player/src/scripts/sd-image/chroot_setup.sh </dev/null

log "Restoring the chroot files"
rm -f "$ROOT/usr/sbin/policy-rc.d"
if [ -f "$ROOT/etc/ld.so.preload.video-player-orig" ]; then
    mv "$ROOT/etc/ld.so.preload.video-player-orig" "$ROOT/etc/ld.so.preload"
fi
rm -f "$ROOT/etc/resolv.conf"
if [ -e "$ROOT/etc/resolv.conf.video-player-orig" ] || [ -L "$ROOT/etc/resolv.conf.video-player-orig" ]; then
    mv "$ROOT/etc/resolv.conf.video-player-orig" "$ROOT/etc/resolv.conf"
fi

log "Free space in the image:"
df -h "$ROOT" "$ROOT/boot/firmware" | sed 's/^/    /'

umount -R "$ROOT"
e2fsck -fy "$ROOT_LOOP" >/dev/null || [ $? -le 1 ]
losetup -d "$BOOT_LOOP"; BOOT_LOOP=""
losetup -d "$ROOT_LOOP"; ROOT_LOOP=""

log "Compressing the image (xz)"
rm -f "$OUT_IMG.xz"
xz -T0 -3 "$OUT_IMG"

log "Image ready: $(basename "$OUT_IMG").xz"
