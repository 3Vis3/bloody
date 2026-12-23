#!/bin/bash
# Install only the wgpu headers and static archive for this checkout.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $(uname -sm) != "Darwin arm64" ]]; then
    echo "This setup requires an Apple Silicon Mac." >&2
    exit 1
fi
dest=pkg/gpu_native/.wgpu
if [[ -f "$dest/include/webgpu/wgpu.h" && -f "$dest/static/libwgpu_native.a" ]]; then
    echo "Using existing $dest"
    exit 0
fi
if [[ -e "$dest" || -L "$dest" ]]; then
    echo "Incomplete installation at $dest. Move it aside before retrying." >&2
    exit 1
fi
tmp=$(mktemp -d pkg/gpu_native/.install.XXXXXXXX)
trap 'rm -rf "$tmp"' EXIT
zip="$tmp/wgpu.zip"
curl -fLsS --retry 2 https://github.com/gfx-rs/wgpu-native/releases/download/v29.0.1.1/wgpu-macos-aarch64-release.zip -o "$zip"
echo "a5797a37b1adf720bcd5dcffb291edbbd5b7b14be0a3874c28e6393a655a7a3e  $zip" | shasum -a 256 -c -
unzip -q "$zip" 'include/*' 'lib/libwgpu_native.a' -d "$tmp/sdk"
mv "$tmp/sdk/lib" "$tmp/sdk/static"
mv "$tmp/sdk" "$dest"
