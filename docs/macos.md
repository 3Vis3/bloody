# Run Bloody on Apple Silicon

Run these commands at the repository root. Install the Xcode command line tools first. The build looks for Homebrew in `/opt/homebrew`.

```sh
brew install libpng freetype webp
mkdir -p target/blood
curl -fLsS https://github.com/anomalyco/blood/releases/download/v0.0.19/blood-0.0.19-macos-arm64.tar.gz -o target/blood.tar.gz
echo '7cbb55dae59d7224e2d1fb1c6a204a4d360105c258f7a8a0e463637ced922128  target/blood.tar.gz' | shasum -a 256 -c - && tar xzf target/blood.tar.gz -C target/blood
export PATH="$PWD/target/blood:$PATH"
bash scripts/setup-macos.sh
blood pkg fetch
blood check
```

The setup script checks the release checksum and installs wgpu-native v29.0.1.1 under `pkg/gpu_native/.wgpu`. Blood links the static archive so temporary test binaries can run outside the build directory. The demos use the system's Arial Black and Arial Bold Italic fonts.

## Play

```sh
blood build skybreak_native.main -o target/skybreak
blood build brainrot_native.main -o target/brainrot
target/skybreak play
target/brainrot play
```

Keep the repository root as the working directory so Brainrot can find its sprites. Click the window to focus it if you launch it from a background terminal. Use Escape or close the window to quit. When the entire window is covered, the demos pause until it becomes visible.

* Skybreak: WASD moves, Space jumps or glides, Shift sprints and E interacts. M toggles mouse capture. Escape releases the pointer before it quits. B toggles building. Q cycles pieces, R rotates the preview and a click places it. Keys 1 through 4 select islands.
* Brainrot Inferno: WASD or the arrows move. J, F or left click attacks. K, E or right click uses espresso. Space or Shift dashes.

The native macOS window supports keyboard and mouse input. The gamepad backend currently reads physical controllers only on Linux.

## Attach Bloody Studio

Build the games above first. In one terminal, run:

```sh
blood build studio.main -o target/studio
target/skybreak render-quickbuild target/skybreak.png
target/skybreak serve-rpc 7777
```

In another terminal at the repository root, run:

```sh
target/studio attach 7777 --viewport target/skybreak.png
```

Studio reads entity data over TCP. The viewport displays the supplied PNG and does not refresh when the simulation advances. The game runs in a separate inspection session. Close Studio and stop the server with Control+C when you finish.

## Verify the port

```sh
bash scripts/test-macos.sh
```

Use an unlocked desktop with an audio output. The script floats its test windows above normal windows so Metal can present frames. The native test posts local AppKit events and checks the mouse, keyboard, Retina size, Metal presentation before and after a resize, visibility changes, close and audio callback. It uses a silent voice. Each demo's `smoke` command requires 60 presented frames and rejects headless fallback. The script also checks the fonts, sprite sheets and TCP loopback, then runs `blood test`.

To inspect offscreen rendering without opening a window:

```sh
target/skybreak render-quickbuild target/skybreak.png
target/skybreak render-pbr-proof target/pbr.png
target/brainrot render-chiuse target/brainrot.png
```

Tested on an M1 Pro running macOS 27.3. Blood targets macOS 15 by default. A newer Homebrew libpng can raise a deployment target warning. Check the linked libraries before distributing binaries to older Macs.
