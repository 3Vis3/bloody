# Bloody

Bloody is a zero-unsafe, agent-first game engine written in [Blood](https://blood-lang.org/). It pairs a lean compile-time Entity Component System core with pluggable `caps: []` domain modules so 2D games, 3D action games, headless MMO servers, and WebAssembly builds link only the systems they use.

| Skybreak (3D Quick Build Workshop) | Skybreak (Cinder Crown) |
| :---: | :---: |
| ![Skybreak Quick Build Workshop on Bloody Vulkan](docs/images/skybreak-quickbuild.webp) | ![Skybreak Cinder Crown on Bloody Vulkan](docs/images/skybreak-cindercrown.webp) |
| **Brainrot Inferno (Chiuse di mezzanotte)** | **Bloody Studio (live TCP attach to Skybreak 3D)** |
| ![Brainrot Inferno Chiuse di mezzanotte on Bloody Vulkan](docs/images/brainrot-chiuse.webp) | ![Bloody Studio attached over TCP JSON-RPC to Skybreak 3D](docs/images/studio-skybreak.webp) |
| **Hardware GGX PBR, PCF Shadows, and HDR Bloom** | **Bloody Studio (PBR 3D Sandbox)** |
| ![Bloody GGX PBR, PCF directional shadows, point lights, and ACES HDR bloom](docs/images/pbr-shadows.webp) | ![Bloody Studio PBR 3D Sandbox with XYZ transform gizmo](docs/images/studio-pbr.webp) |

## Core design

- **Compile-time SoA ECS.** `@derive(ecs.Columns)` and `@derive(ecs.World)` generate typed contiguous columns, generational entity IDs, 256-bit component masks, O(1) indexed relations, singleton resources (`@ecs.World(kind: "resource")`), and `ecs.Reflect` JSON and binary codecs without `unsafe` or runtime `Any`.
- **Whole-world value semantics and determinism.** Every `World` clones, compares with NaN-normalizing `ecs.CanonicalEq`, snapshots to JSON or `bind.Pack`, and runs the same code under `Serial`, `Tasks.Deterministic`, and `PoolTasks`.
- **Linear GPU typestates and swappable layers.** `service Gpu` enforces leak-free resource lifetimes across 14 `linear` handle types, with `Gpu.Sim` for headless tests, `Gpu.Native` over `wgpu-native` v29 (Vulkan and Metal), and a zero-import `Gpu.Wasm` pull ABI for `wasm32-unknown-unknown`.
- **64-bit large-world coordinates.** `spatial.WorldPos` stores `f64` coordinates and projects camera-relative `f32` matrices during render extraction.
- **Unified agent, editor, and module extension protocol.** Coding agents over JSON-RPC 2.0 (`pkg/agent`), the in-process editor (`pkg/editor`), and Bloody Studio (`pkg/studio`) share one transaction log with row-level undo and redo. Any `caps: []` engine module can emit `agent.StudioExtension` descriptors (telemetry metrics, clickable commands, and normalized viewport debug overlays) discovered over `studio.extensions` and executed over `studio.ext_invoke` with zero UI or GPU dependencies in the module.
- **Formal checks in `blood test`.** Core invariants in `pkg/ecs`, `pkg/assets`, `pkg/net`, and `pkg/world_stream` run `verify.spec` finite model checks alongside unit tests and `@budget(max_heap_allocs: 0)` checks.

## Package layout

All 31 packages live under `pkg/` and follow a strict split between the lean core, optional `caps: []` domain modules, and thin platform backends.

### Lean core (`caps: []`)

| Package | Role |
| :--- | :--- |
| `pkg/ecs` | Generational `Entities`, `@derive(ecs.Columns)`, `@derive(ecs.World)`, indexed `Relation<R>`, `EventQueue<T>`, `IntegrateKern` (`Serial`/`Pool`), `Reflect`. |
| `pkg/spatial` | 64-bit `WorldPos`, `Vec2`/`Vec3`/`Mat4`/`Quat`, `Transform3D`, `SpatialGrid2D`, `Bvh3D`, `FixedClock`, hierarchy propagation. |
| `pkg/input` | `InputFrame`, `ActionMap`, `InputLog`, 256-key `HidKeys`, `GamepadState`, `ActionScheme` with JSON rebinding. |
| `pkg/assets` | Blake3 `AssetId`, `Handle<T>`, `AssetStore<T>`, `AssetGraph` DAG (`verify.spec` proved), pure-Blood glTF 2.0/GLB and WAV/PCM codecs, `DataAssetStore<T>`, procedural meshes and textures. |
| `pkg/gpu_api` | Linear-handle `service Gpu` (`Rgba8Unorm`, `Bgra8Unorm`, `Rgba16Float`, sRGB, `Depth32Float`, `depth_write`, `depth_only`), `Gpu.Sim`, `Gpu.Wasm`. |
| `pkg/audio_api` | `service Audio` (`play`, `upload_clip`, `play_clip`, `set_bus_effect`), `Audio.Sim`, 3D spatial attenuation. |
| `pkg/render` | Data-only `RenderGraph.plan`, persistent `linear struct GpuCache` and `TransientPool`, 2D SDF/sprite/TrueType text (`text.blood`), 3D instanced Blinn-Phong, 3-pass GGX PBR + 3x3 PCF shadows + 8 point lights + ACES HDR bloom (`pbr_cache.blood`), 4-pass sky + faceted + translucent + HUD composite (`sky_composite.blood`), DEFLATE PNG encoder, and 2D/3D TUI renderer. |

### Pluggable domain modules (`caps: []`)

| Package | Role |
| :--- | :--- |
| `pkg/physics2d` | Deterministic 2D AABB solver, broadphase, `Character2D` `move_and_slide_2d`, one-way platforms, triggers, `raycast_2d`. |
| `pkg/physics3d` | Binned-SAH binary `BvhTree3D` (`raycast`, `sphere_cast`, `query_frustum`), `Body3D`, `Character3D` `move_and_slide_3d`, `Integrate3DKern` (`Serial`/`Pool`). |
| `pkg/nav` | Convex polygon `NavMesh`, A* and funnel string-pulling (`find_path`), off-mesh links, `CrowdAvoidKern` ORCA/RVO avoidance. |
| `pkg/anim` | `SkeletonAsset`, `AnimClip`, masked and crossfade blend graphs, `AnimStateMachine`, Two-Bone IK, `SkinningKern`, deterministic `TimelineAsset`. |
| `pkg/camera` | `VirtualCamera`, `CameraImpulse`, and `CameraBrain` priority blending with 64-bit origin recentering. |
| `pkg/vfx` | SoA `ParticleEmitter`/`Particle`, `VfxKern` (`Serial`/`Pool`), billboard extraction, `VFX_COMPUTE_WGSL`. |
| `pkg/ui_layout` | Two-pass Flexbox layout solver over `ChildOf`, hit-testing, focus navigation. |
| `pkg/tilemap` | `Camera2D`, 16x16 chunk `tilemap.Layer`, 4-bit autotiling, run-length AABB collider baking. |
| `pkg/gas` | Hierarchical `GameplayTag` bitsets, `Attribute`, `ActiveEffect` stacks, `AbilitySlot`, `PredictionKey` rollback. |
| `pkg/world_stream` | 64-bit `CellCoord` World Partition streaming (`verify.spec` proved) and nested `PrefabDef` instantiation with variant overrides. |
| `pkg/net` | Policy-driven `WorldDelta` and `InterestDelta`, `NetEntityMap`, `PredictionBuffer` (`verify.spec` proved), RFC 6455 binary framing, `Transport.Sim`. |
| `pkg/diagnostics` | Ring-buffered `Profiler` (avg, p95, `ecs.Reflect` memory) and 3D wireframe `DebugGizmos`. |
| `pkg/hot_reload` | `ReloadSession` (ABI hash check and automatic JSON schema migration) and `service FileWatcher`. |

### Platform backends and tooling

- **Native backends**: `pkg/gpu_native` (`wgpu-native` v29 Vulkan/Metal, swapchains, compute, readback), `pkg/platform_native` (X11 windows, Linux `evdev` 4-controller hot-plug and `FF_RUMBLE` haptics, PNG/WebP decoding, FreeType TrueType font atlas rasterizer), `pkg/audio_native` (64-voice ALSA synth and sampled PCM/DSP mixer), `pkg/server_native` (`MultiZoneServer<W>`, `Transport.TcpPeer` over OS sockets).
- **WebAssembly**: `pkg/platform_wasm` (zero-import pull-ABI bridge, WebGPU host executor, browser `navigator.getGamepads()` and dual-rumble bridge), `pkg/wasm_smoke`.
- **Agent and editor tooling**: `pkg/agent` (JSON-RPC 2.0 protocol, row-level undo/redo, and declarative `StudioExtension` registry), `pkg/agent_native` (batch stdio and live non-blocking TCP JSON-RPC server and client with extension routing), `pkg/inspect_cli`, `pkg/editor` (in-process controller plus 2D/3D viewport transform gizmos), `pkg/studio` (standalone game-agnostic desktop Studio built on Blood's native `ui` and `ui.kit` packages, with scrollable docks, editable inspector fields, GPU `v.image` viewport, vector `ui.canvas` gizmos and overlays, and live TCP module extension discovery), `pkg/test_runner`.

## Example games

Thirteen game packages under `games/` exercise every engine layer without encoding game logic into `pkg/*`:

- **Skybreak** (`games/skybreak_sim`, `games/skybreak_native`, `games/skybreak_wasm`): third-person stylized 3D island game across Duskfall Quick Build, Jade Coast, Cinder Crown, and Frostbell Peaks with procedural sky dome, faceted geometry, translucent build holograms, FreeType HUD, 6-panel isolated fixtures, and zero-import Wasm build.
- **Brainrot Inferno** (`games/brainrot_sim`, `games/brainrot_native`, `games/brainrot_wasm`): isometric action roguelite with 16 WebP sprite sheets, FreeType outlined typography, 6 boss rituals, 1 to 4 player TCP co-op replication, ALSA audio, 6-panel isolated visual fixtures, and zero-import Wasm build.
- **Pong** (`games/pong_sim`, `games/pong_native`, `games/pong_wasm`): shared simulation rendered in 2D, 3D, TUI, and WebAssembly.
- **Additional stress tests**: `games/arena3d`, `games/dungeon_crawl`, `games/solar_colony`, and `games/swarm2d`.

## Quick start

For Apple Silicon, follow the [macOS setup and tests](docs/macos.md). The native demos use AppKit, Metal and Audio Queue Services.

Prerequisites: Blood `v0.0.19` on `PATH`, Clang 16+, `lld` (`ld.lld` and `wasm-ld`), and `wgpu-native` v29 in `/usr/local` for native GPU builds.

1. Check all packages and run the full test suite (`146` tests across `pkg/` and `games/`):

```sh
blood check
blood test
blood lint pkg/ games/
```

2. Build and render Skybreak or the PBR showcase on native Vulkan:

```sh
blood build skybreak_native.main -o /tmp/skybreak_native
/tmp/skybreak_native render-quickbuild /tmp/skybreak_quickbuild.png
/tmp/skybreak_native render-pbr-proof /tmp/pbr_shadows.png
/tmp/skybreak_native play
```

3. Build and render Brainrot Inferno or run its live TCP co-op test:

```sh
blood build brainrot_native.main -o /tmp/brainrot_native
/tmp/brainrot_native render-venezia /tmp/brainrot_venezia.png
/tmp/brainrot_native coop-test
```

4. Build and verify zero-import WebAssembly modules in Node.js:

```sh
blood build skybreak_wasm --target wasm32-unknown-unknown --emit cdylib -o /tmp/skybreak.wasm
node games/skybreak_wasm/host.mjs /tmp/skybreak.wasm

blood build brainrot_wasm --target wasm32-unknown-unknown --emit cdylib -o /tmp/brainrot.wasm
node games/brainrot_wasm/host.mjs /tmp/brainrot.wasm
```

5. Launch Bloody Studio standalone or attach it over live TCP JSON-RPC to a running game:

```sh
blood build studio.main -o /tmp/bloody_studio
/tmp/bloody_studio demo /tmp/studio_pbr.png

# Attach Bloody Studio to a live Skybreak 3D process over 127.0.0.1:7777
/tmp/skybreak_native serve-rpc 7777 &
/tmp/bloody_studio attach 7777
```

## Documentation

- [Architecture RFC](docs/rfc-0001-architecture.md)
- [Bevy parity audit](docs/bevy-parity-gaps.md)
- [Godot 4 parity audit](docs/godot-parity-gaps.md)
- [Unity 6 parity audit](docs/unity-parity-gaps.md)
- [Unreal Engine 5 parity audit](docs/unreal-parity-gaps.md)
