#!/usr/bin/env bash
# Experimental native RGB24/BGR24 v3.1 — builds the checked-out fork source.
# Builds in a new source directory; does not install or replace system HyperHDR.
# Usage: bash hyperhdr-v22-native-rgb-test.sh [--build|--probe|--run]
set -euo pipefail

BRANCH=experimental/v22-native-rgb24-v3.1
SCRIPT_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ -f "$SCRIPT_ROOT/include/lut-calibrator/NativeRgbRefinement.h" && -d "$SCRIPT_ROOT/.git" ]] && grep -q naturalSmoothWeight "$SCRIPT_ROOT/include/lut-calibrator/NativeRgbCalibration.h"; then
    DEFAULT_SRC="$SCRIPT_ROOT"
else
    DEFAULT_SRC="$HOME/HyperHDR-native-rgb24-v3.1"
fi
SRC="${HYPERHDR_RGB_SRC:-$DEFAULT_SRC}"
SERVICE="${HYPERHDR_SERVICE:-hyperhdr@$(id -un)}"
JOBS="${JOBS:-1}"
MODE="${1:---build}"

if [[ "$(id -u)" = 0 ]]; then
    echo "Run as your normal Pi user, not as root."
    exit 1
fi

stop_service_for_test() {
    if [[ "$(systemctl show "$SERVICE" --property=LoadState --value)" != loaded ]]; then
        echo "Service $SERVICE was not found. Set HYPERHDR_SERVICE to the installed unit."
        exit 1
    fi
    local was_active=0
    if systemctl is-active --quiet "$SERVICE"; then was_active=1; fi
    sudo -v
    if [[ "$was_active" == 1 ]]; then
        trap 'echo "Restoring original HyperHDR service..."; sudo systemctl start "$SERVICE"' EXIT
    fi
    trap 'exit 130' INT
    trap 'exit 143' TERM
    sudo systemctl stop "$SERVICE"
}

case "$MODE" in
    --probe)
        command -v v4l2-ctl >/dev/null || { echo "Install v4l-utils first."; exit 1; }
        DEV="${VIDEO_DEVICE:-/dev/video0}"
        echo "Supported formats on $DEV:"
        FORMATS="$(v4l2-ctl -d "$DEV" --list-formats-ext)"
        printf '%s\n' "$FORMATS"
        FOURCC="${VIDEO_FOURCC:-BGR3}"
        [[ "$FOURCC" == BGR3 || "$FOURCC" == RGB3 ]] || { echo "Select BGR3 or RGB3"; exit 1; }
        if ! grep -Fq "'$FOURCC'" <<< "$FORMATS"; then
            echo "$FOURCC is not enumerated on $DEV. Check the correct capture node."
            exit 1
        fi
        stop_service_for_test
        WIDTH="${WIDTH:-1280}"; HEIGHT="${HEIGHT:-720}"; FPS="${FPS:-60}"
        echo "Testing native $FOURCC at ${WIDTH}x${HEIGHT}@${FPS} (120 frames; 15s timeout)..."
        timeout 15s v4l2-ctl -d "$DEV" \
            --set-fmt-video=width="$WIDTH",height="$HEIGHT",pixelformat="$FOURCC" \
            --set-parm="$FPS" --get-fmt-video --get-parm \
            --stream-mmap=4 --stream-count=120 --stream-to=/dev/null
        echo "Capture request completed. Confirm the reported format was $FOURCC."
        exit 0
        ;;
    --run)
        BIN="$SRC/build/bin/hyperhdr"
        if [[ ! -x "$BIN" ]]; then
            echo "Build the experimental executable first: $0 --build"
            exit 1
        fi
        if [[ -n "${HYPERHDR_TEST_DATA:-}" ]]; then
            RUN_DATA="$(realpath -e "$HYPERHDR_TEST_DATA")"
            case "$RUN_DATA" in
                "$HOME"/hyperhdr-native-rgb-config.*) ;;
                *) echo "Only an existing native RGB test config directory may be resumed."; exit 1 ;;
            esac
            [[ -f "$RUN_DATA/db/hyperhdr.db" ]] || { echo "Test database missing"; exit 1; }
            stop_service_for_test
            echo "Resuming separate test configuration $RUN_DATA"
        else
            DATA="${HYPERHDR_USERDATA:-}"
            if [[ -z "$DATA" ]]; then
                candidates=()
                for d in "$HOME/.hyperhdr" "$HOME/.config/HyperHDR" "$HOME/.config/hyperhdr"; do
                    if [[ -f "$d/db/hyperhdr.db" ]]; then candidates+=("$d"); fi
                done
                if [[ "${#candidates[@]}" != 1 ]]; then
                    echo "Cannot uniquely locate the existing HyperHDR database."
                    echo "Check: systemctl cat $SERVICE"
                    echo "Then run with HYPERHDR_USERDATA=/path/to/data $0 --run"
                    exit 1
                fi
                DATA="${candidates[0]}"
            fi
            if [[ ! -f "$DATA/db/hyperhdr.db" ]]; then
                echo "Existing HyperHDR database not found: $DATA/db/hyperhdr.db"
                exit 1
            fi
            RUN_DATA="$(mktemp -d "$HOME/hyperhdr-native-rgb-config.XXXXXX")"
            stop_service_for_test
            echo "Copying configuration from $DATA to separate test directory $RUN_DATA"
            cp -a "$DATA/." "$RUN_DATA/"
        fi
        echo "Starting experimental HyperHDR; select BGR24 (BGR3) or rgb24-v4l2 (RGB3) in the video grabber."
        echo "Use SDR first with tone mapping off. For HDR calibration, use the official HDR10 test video. Ctrl+C restores the original service."
        cd "$SRC/build"
        echo "Test diagnostics and generated LUT files remain in $RUN_DATA"
        "$BIN" --service --userdata "$RUN_DATA" --debug 2>&1 | tee "$RUN_DATA/native-rgb-test.log"
        exit 0
        ;;
    --build)
        ;;
    *)
        echo "Usage: $0 [--build|--probe|--run]"
        exit 2
        ;;
esac

if [[ "$(uname -m)" != aarch64 ]]; then
    echo "This build script targets a 64-bit Raspberry Pi OS installation (aarch64)."
    exit 1
fi
if [[ ! "$JOBS" =~ ^[1-9][0-9]*$ ]]; then
    echo "Invalid JOBS; use a positive integer."
    exit 1
fi

echo "Installing upstream build dependencies (no package removals)."
sudo apt-get update
sudo apt-get install -y --no-remove \
    build-essential cmake flatbuffers-compiler git libasound2-dev \
    libayatana-appindicator3-dev libegl-dev libflatbuffers-dev libftdi1-dev \
    libgl-dev libglvnd-dev libgtk-3-dev liblzma-dev libpipewire-0.3-dev \
    libssl-dev libsystemd-dev libturbojpeg0-dev libusb-1.0-0-dev libx11-dev \
    libzstd-dev ninja-build patchelf pkg-config python3 qt6-serialport-dev \
    qt6-base-dev unzip wget chrpath libudev-dev v4l-utils

if [[ ! -e "$SRC" ]]; then
    git clone --recursive --branch "$BRANCH" \
        https://github.com/EvoSems/HyperHDR.git "$SRC"
fi
cd "$SRC"
if [[ ! -f include/lut-calibrator/NativeRgbRefinement.h ]] || ! grep -q naturalSmoothWeight include/lut-calibrator/NativeRgbCalibration.h; then
    echo "Source checkout does not contain the native RGB v3.1 refinement."
    exit 1
fi
git submodule update --init --recursive
echo "Building Git commit $(git rev-parse HEAD)"
echo "Running independent native RGB decoder and calibration checks..."
g++ -std=c++17 -Wall -Wextra -Werror -O2 -Iinclude \
    tests/codec_test/bgr24_topdown_test.cpp -o bgr24-topdown-selftest
./bgr24-topdown-selftest
g++ -std=c++17 -Wall -Wextra -Werror -O2 -Iinclude \
    tests/codec_test/native_rgb_calibration_test.cpp -o native-rgb-calibration-selftest
./native-rgb-calibration-selftest

echo "Building experimental release; this may take a while on the Pi 4."
# Disable optional CEC support for this test build to avoid extra build dependencies.
# System-installed HyperHDR remains unchanged.
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DPLATFORM=rpi -DENABLE_V4L2=ON -DENABLE_CEC=OFF
cmake --build build --parallel "$JOBS"
test -x "$SRC/build/bin/hyperhdr"

echo "BUILD COMPLETE: $SRC/build/bin/hyperhdr"
echo "No system HyperHDR binaries or service files were replaced."
echo "Next: bash $0 --run"
