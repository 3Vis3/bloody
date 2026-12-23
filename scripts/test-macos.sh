#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
wgpu=pkg/gpu_native/.wgpu
mkdir -p target
clang -std=c11 -Wall -Wextra -I"$wgpu/include" tests/macos.m \
    pkg/gpu_native/csrc/gpu_native_shim.c pkg/audio_native/csrc/audio_native_shim.c \
    "$wgpu/static/libwgpu_native.a" -liconv -framework AppKit -framework QuartzCore \
    -framework Metal -framework AudioToolbox -framework CoreGraphics -o target/test-macos
BLOODY_MACOS_TEST_WINDOW=1 target/test-macos
for game in skybreak brainrot; do
    blood build "${game}_native.main" -o "target/$game"
    BLOODY_MACOS_TEST_WINDOW=1 "target/$game" smoke
done
target/skybreak render-quickbuild target/skybreak.png | grep 'ttf=true'
target/brainrot render-chiuse target/brainrot.png | grep 'art_loaded=true tex_sheets=37 '
target/brainrot coop-test
blood test
