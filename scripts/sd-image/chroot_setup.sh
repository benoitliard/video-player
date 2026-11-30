#!/bin/bash
# Runs inside the Raspberry Pi OS chroot (see assemble_image.sh).
# Installs the build dependencies, builds video_player and installs the service.
set -euo pipefail
export DEBIAN_FRONTEND=noninteractive

SRC=/opt/video-player/src
FILES=/opt/video-player/src/scripts/sd-image
BUILD=/tmp/video-player-build

apt-get update
apt-get install -y --no-install-recommends \
    build-essential cmake pkg-config \
    libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libswresample-dev \
    libsdl2-dev libssl-dev libjsoncpp-dev \
    libboost-dev libboost-system-dev libwebsocketpp-dev \
    mpv

# The image must run on a RPi 4 (Cortex-A72) and on a RPi 5 (Cortex-A76).
# Do not use -mcpu=native: in this chroot, "native" is the CPU of the build machine,
# and its instructions can be illegal on a RPi 4.
cmake -S "$SRC" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release \
      -DNATIVE_CPU_TUNING=OFF -DCMAKE_CXX_FLAGS="-mtune=cortex-a72"
cmake --build "$BUILD" -j"$(nproc)"
install -m 0755 "$BUILD/video_player" /usr/local/bin/video_player
rm -rf "$BUILD"

install -m 0755 "$FILES/video-player-launch" /usr/local/bin/video-player-launch
install -m 0644 "$FILES/video-player.service" /etc/systemd/system/video-player.service

# Diagnostic report on the boot partition (readable without keyboard or network).
install -m 0755 "$FILES/video-player-diag" /usr/local/bin/video-player-diag
install -m 0644 "$FILES/video-player-diag.service" /etc/systemd/system/video-player-diag.service
install -m 0644 "$FILES/video-player-diag.timer" /etc/systemd/system/video-player-diag.timer
systemctl enable video-player-diag.timer

# System user (UID < 1000). Do not use UID 1000: Raspberry Pi Imager renames that user
# when it applies the OS customisation (user name, password, Wi-Fi, SSH).
if ! id videoplayer >/dev/null 2>&1; then
    useradd --system --no-create-home --home-dir /nonexistent \
            --shell /usr/sbin/nologin --user-group videoplayer
fi
# video/render: display (DRM/KMS) and hardware decoder. audio: ALSA. input: ESC key.
for group in video render audio input; do
    if getent group "$group" >/dev/null; then
        usermod -aG "$group" videoplayer
    fi
done

install -d -m 0755 /srv/video-player/videos

# Default Wi-Fi (optional). Same tool as the OS customisation of Raspberry Pi Imager:
# it writes a NetworkManager connection (mode 600) and sets the Wi-Fi country.
if [ -n "${WIFI_SSID:-}" ]; then
    if ! [[ ${WIFI_PSK_HEX:-} =~ ^[0-9a-f]{64}$ ]]; then
        echo "WIFI_PSK_HEX must be a 64-character hexadecimal PSK" >&2
        exit 1
    fi
    /usr/lib/raspberrypi-sys-mods/imager_custom set_wlan "$WIFI_SSID" "$WIFI_PSK_HEX" "$WIFI_COUNTRY"
fi

systemctl enable video-player.service

# Optional SSH public key for root. Key login only: Debian's default
# "PermitRootLogin prohibit-password" refuses root passwords.
if [ -n "${SSH_AUTHORIZED_KEY:-}" ]; then
    if ! [[ $SSH_AUTHORIZED_KEY =~ ^(ssh-ed25519|ssh-rsa|ecdsa-sha2-nistp[0-9]+|sk-ssh-ed25519@openssh.com)\ [A-Za-z0-9+/=]+ ]]; then
        echo "SSH_AUTHORIZED_KEY is not an OpenSSH public key" >&2
        exit 1
    fi
    install -d -m 0700 /root/.ssh
    printf '%s\n' "$SSH_AUTHORIZED_KEY" > /root/.ssh/authorized_keys
    chmod 0600 /root/.ssh/authorized_keys
    systemctl enable ssh
fi

apt-get clean
rm -rf /var/lib/apt/lists/*
