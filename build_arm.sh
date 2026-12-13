#!/bin/sh
# ---------------------------------------------------------------------------
# Build the ARM binary inside the Ubuntu VM.
#
#   chmod +x build_arm.sh && ./build_arm.sh
#
# Requires: arm-linux-gnueabihf-gcc   (check with: arm-linux-gnueabihf-gcc -v)
# Output:   ./star_tracker            (ARM 32-bit, statically linked)
# ---------------------------------------------------------------------------
set -e

CROSS=${CROSS:-arm-linux-gnueabihf-}
CC=${CROSS}gcc

command -v "$CC" >/dev/null 2>&1 || {
    echo "[ERROR] $CC not found."
    echo "        Ubuntu: sudo apt-get install gcc-arm-linux-gnueabihf"
    echo "        or use the 正点原子 toolchain and set CROSS=/opt/gcc-linaro.../bin/arm-linux-gnueabihf-"
    exit 1
}

echo "== compiler =="
"$CC" -v 2>&1 | tail -2

echo "== build =="
"$CC" -O2 -std=c99 -Wall -Wextra \
      -static -march=armv7-a -mfpu=neon -mfloat-abi=hard \
      -o star_tracker star_tracker.c -lm

echo "== result =="
file star_tracker
ls -lh star_tracker

echo
echo "Expected: ELF 32-bit LSB executable, ARM, EABI5, statically linked"
echo "If it says 'dynamically linked', the -static flag was lost - the board"
echo "will fail with 'not found'."
