# Bloody vs. Godot 4.3 / 4.4 feature parity gap analysis

This report compares the implemented Bloody packages under `pkg/` and `docs/rfc-0001-architecture.md` against Godot 4.3 and 4.4, focusing on Godot-specific workflows and strengths.

## 1. Godot 4 vs. Bloody parity matrix

| Subsystem | Godot 4.3 / 4.4 | Bloody today | Status |
| :--- | :--- | :--- | :--- |
| Scene composition, inheritance, instancing | Nested `.tscn` scenes, `PackedScene.instantiate()`, editable children, scene inheritance with overrides. | Full-world JSON envelope in `assets.SceneFile` (`pkg/assets/assets.blood`). No partial sub-scene prefabs, entity ID remapping, inheritance, or overrides. | Missing |
| Node discovery, groups, inspector metadata | Unique nodes (`%Node`), string groups, `@export` inspector hints (ranges, enums, categories). | Static `ecs.World.schema()`, `@ecs.World(kind, policy)`, and `ecs.Relation<R>`. No entity names, unique lookup paths, groups, or per-field inspector hints. | Partial |
| Signals and decoupled callbacks | Typed `signal` declarations, editor wiring, `connect`/`emit`, one-shot and deferred connections. | `physics2d.ContactEvent` returns `Vec<ContactEvent>`. No signal registry or typed event queues in `pkg/ecs`. | Missing |
| 2D tilemaps and autotiling | `TileMapLayer`, `TileSet` terrain autotiling, embedded physics/navigation/occlusion polygons, chunked rendering. | Arbitrary 4-corner textured quads (`render.RenderWorld.push_poly_2d`). No tilemap data structure, autotiler, chunk batching, or tile physics baking. | Missing |
| 2D camera, canvas layers, parallax, YSort | `Camera2D` (smoothing, limits, drag margins, zoom, rotation), `CanvasLayer`, `Parallax2D`, automatic `y_sort_enabled`. | Direct NDC quad submission (`render.Quad2D`) and screen-pixel UI helpers (`pkg/render/text.blood`). No `Camera2D`, `CanvasLayer`, parallax, or YSort. | Missing |
| 2D lighting, shadows, custom 2D shaders | `PointLight2D`, `DirectionalLight2D`, `LightOccluder2D` shadows, normal/specular `CanvasTexture`, custom `CanvasItem` shaders. | Fixed `render.SHADER_2D_WGSL` (SDF shapes, UV sprites, additive blend). No 2D lights, occluder shadows, or custom per-sprite 2D shaders. | Missing |
| 2D particles, vectors, 2D skeletal rigs | `GPUParticles2D`/`CPUParticles2D`, `Polygon2D`, `Line2D`, `Path2D`, `Skeleton2D` + IK. | Static SDF shapes and triangle helpers. No particle emitters, vector path tessellation, or 2D bones/IK. | Missing |
| 3D renderers, GI, fog, decals | Forward+/Mobile/Compatibility, SDFGI/VoxelGI/LightmapGI, volumetric fog, projected `Decal`, clustered PBR, shadows, HDR post-FX. | GPU-instanced Blinn-Phong (`render_3d_offscreen`) and 4-pass sky + faceted vertex-color + sorted translucent/additive + HUD (`render.SkyScene` in `pkg/render/sky_composite.blood`). Only 3 GPU formats (`Rgba8Unorm`, `Bgra8Unorm`, `Depth32Float`). No PBR, shadows, GI, volumetric fog, decals, or persistent `GpuCache`. | Partial |
| 3D prototyping (`GridMap`, CSG) and 3D particles | `GridMap` voxel placement, CSG booleans, `GPUParticles3D` with attractors and sub-emitters. | Procedural 3D mesh builders (`pkg/assets/assets.blood`, `pkg/render/sky_composite.blood`). No `GridMap`, CSG booleans, or 3D particles. | Missing |
| 3D skeletal animation, IK, `AnimationTree` | `Skeleton3D`, IK, `AnimationPlayer`, `AnimationTree` state machines and blend spaces, morph targets. | None. | Missing |
| Navigation and pathfinding | `NavigationServer2D/3D`, runtime NavMesh baking, `NavigationAgent2D/3D`, RVO2 avoidance, links. | `SpatialGrid2D` and linear-scan `Bvh3D`. No NavMesh, A*/funnel pathfinding, or RVO avoidance. | Missing |
| Control and UI node library | 40+ `Control` nodes (`HBox`/`VBox`/`Grid`/`Scroll`/`RichTextLabel`/`Tree`/`GraphEdit`/`LineEdit`), anchors, `Theme`, focus graph. | Immediate-mode drawing (`push_panel_2d`, `push_text_px`, `push_rounded_panel_px`, `push_bevel_bar_px`) + FreeType 96-glyph ASCII rasterizer (`pkg/platform_native/font_native.blood`). No container layout engine, scrolling/clipping widgets, text inputs, themes, or focus graph. | Missing |
| Localization and BiDi/RTL text | `TranslationServer` (`.po`/`.csv`), HarfBuzz/ICU shaping, BiDi/RTL, CJK/Arabic, MSDF fonts. | 96-slot ASCII + basic Latin fallback. No translation catalogs, Unicode shaping, or BiDi/RTL. | Missing |
| Visual editor, gizmos, remote scene tree | Dockable all-in-one editor, 2D/3D gizmos, live remote scene tree over TCP, property editors. | Per-game `editor.EditorController` (fixed 5-pane GPU layout + TUI dashboard) and `pkg/agent` row-level undo/redo. `GizmoMode` enum has no viewport rendering/drag handles; embedded viewport is 2D-only; `agent_native.serve_stdio` is batch stdio. | Partial |
| Live reload, debugging, profiling | Live GDScript and shader reload, debugger, frame/physics/GPU/network monitors. | `std.hot` native dylib reload (proven in Stage 0, not yet packaged as a host module), `render.RenderStats`, `gpu_native.device_error_count`. No file watcher, interactive debugger, or frame profiler. | Partial |
| Multi-platform export templates | One-click Linux, macOS, Windows, Web, Android, iOS export with PCK packing. | Linux X11 + Vulkan/Lavapipe native and 5-opcode untextured 2D Wasm pull-ABI. No Wayland/macOS/Windows/mobile windowing or export CLI. | Partial |
| Audio bus layout, DSP, spatial audio | `AudioBusLayout` routing, real-time DSP (reverb, low-pass, compressor, EQ), `AudioStreamPlayer2D/3D`, WAV/OGG/MP3 streaming. | `Audio.Sim` + Linux ALSA 64-voice oscillator synth with 3 gain-only buses. No sampled playback, DSP effects, spatial attenuation, or macOS/Windows/WebAudio backends. | Partial |
| Physics and `CharacterBody2D/3D` | GodotPhysics + Jolt 3D, `CharacterBody2D/3D` (`move_and_slide`, floor/wall/ceiling normals, slope clamp, stair snap, one-way), `Area2D/3D`, layers/masks, joints, raycasts. | Deterministic 2D AABB solver with `SpatialGrid2D` broadphase. No rotation, circles/capsules, layers/masks, raycasts, `move_and_slide`, or `pkg/physics3d`. | Partial (2D) / Missing (3D) |
| High-level multiplayer and RPCs | `MultiplayerAPI`, `@rpc` annotations, `MultiplayerSpawner`, `MultiplayerSynchronizer`, ENet UDP and WebRTC. | Policy-driven `WorldDelta`/`InterestDelta`, `NetEntityMap`, `PredictionBuffer`, WS binary codec, `MultiZoneServer<W>`, `Transport.TcpPeer`. No unreliable UDP, declarative typed RPCs, or automatic spawn synchronizer. | Ahead (MMO zones, rollback) / Partial (RPC, UDP) |
| Scripting, extensions, verification | GDScript, C#/.NET, GDExtension, external test plugins. | Single compiled zero-unsafe language (Blood), local C FFI via `extern service`, `@deriver`, built-in `verify.spec`, `verify.property`, `verify.compare`, `@budget(max_heap_allocs: 0)`. | Ahead |

## 2. Godot-specific prioritized gaps and zero-unsafe Blood designs

### P0: Core Godot workflows

1. **Kinematic `CharacterBody2D` and `CharacterBody3D` (`move_and_slide`) with collision layers (`pkg/physics2d`, `pkg/physics3d`)**: swept Minkowski separation up to `max_slides`, floor/wall/ceiling normals, slope clamping, floor snap, one-way platforms, triggers, `raycast_2d`/`shapecast_2d`, and `Sweep2DKern` (`Serial`/`Pool`).
2. **Nested prefabs, entity remapping, overrides, and groups (`pkg/assets`, `pkg/ecs`)**: `assets.PrefabDef` with local index remapping via `ecs.Reflect`, nested child prefabs, `ecs.Groups` (64-bit group bitmask), and `ecs.InstanceOf` relation for override-only diffs.
3. **Typed compile-time signals and reactive event queues (`pkg/ecs`)**: double-buffered `ecs.SignalQueue<T>`, `@derive(ecs.Signals)` hubs, and `@ecs.World(kind: "resource")` singleton fields in `@derive(ecs.World)` with zero dynamic dispatch.
4. **`TileMapLayer` with Wang/blob autotiling, chunked GPU batching, and physics/nav baking (`pkg/tilemap`)**: 16x16 dirty-epoch chunks, deterministic 4-bit/8-bit autotile solvers, merged run-length AABB collider baking, and frustum-culled instanced rendering.
5. **`Camera2D`, `CanvasLayer` stack, parallax, and deterministic `YSort` (`pkg/render`)**: `Camera2D` smoothing/limits/drag/zoom/rotation passed as a GPU 2D `view_proj` uniform, layered `CanvasLayer` stacks, and deterministic `(sort_y, entity_index)` sorting.
6. **Sampled audio clips, `AudioBusLayout` DSP effects, and 2D/3D spatial attenuation (`pkg/audio_api`, `pkg/audio_native`)**: `upload_clip`/`play_clip`, bus routing + `DspEffect` enum (`LowPass`, `HighPass`, `Compressor`, `Reverb`, `Limiter`) shared between `Audio.Sim` and native callbacks using Blood's `pkg/audio` DSP blocks.

### P1: Production 2D/3D features and editor ergonomics

7. **`PointLight2D` / `LightOccluder2D` 2D shadows and compute `GpuParticleSystem` (`pkg/render`)**.
8. **Control UI layout engine, themes, focus graph, and widgets (`pkg/ui_controls`)**: `RectTransform`, `BoxContainer`, `GridContainer`, `ScrollContainer`, `Tree`, `Slider`, `LineEdit`, `RichTextLabel` driving both game HUDs and `pkg/editor`.
9. **`NavigationServer2D/3D` (`pkg/nav`)**: convex polygon NavMeshes, A* + funnel pathing, and `NavAvoidKern` (`Serial`/`Pool`) ORCA/RVO2 crowd avoidance.
10. **Interactive viewport gizmos, live non-blocking TCP JSON-RPC remote inspector (`agent_native.serve_tcp_nonblocking`), and `pkg/profiler`**.
11. **Persistent `linear struct render.GpuCache`, custom WGSL material shaders, PBR/shadows, and `anim.AnimationTree`**.

### P2: Export pipeline, multiplayer ergonomics, and prototyping

12. **Multi-platform export CLI (`bloody export`), Wayland/macOS window shims, and full `Gpu.Wasm` 3D/texture/input/audio pull-ABI**.
13. **`net.SpawnSync` (`MultiplayerSpawner`), `@derive(net.Rpc)` typed RPCs, and UDP/QUIC unreliable datagrams**.
14. **Pure-Blood CSG boolean mesh builders, `GridMap3D`, projected 3D decals, froxel volumetric fog, and `.po`/`.csv` `TranslationTable` + HarfBuzz shaping**.

## 3. Where Bloody beats Godot 4

1. **Zero-unsafe compile-time SoA ECS (`pkg/ecs`)** vs. heap-allocated OOP `SceneTree` nodes with virtual dispatch.
2. **Whole-world value semantics and bit-identical determinism** (`CanonicalEq`, `World` cloning, 10,000-tick `Serial` vs. `Pool` parity).
3. **Built-in `verify.spec` formal model checking and `@budget(max_heap_allocs: 0)` enforcement**.
4. **Default 64-bit large-world coordinates (`spatial.WorldPos`)** without recompiling the engine or breaking extensions.
5. **Compile-time linear GPU handles (14 typestate types) and pure-data `RenderGraph.plan`**.
6. **Agent-first unified JSON-RPC, row-level undo/redo transactions, headless PNG, and TUI inspection**.
7. **First-class multi-world GPU-free headless servers (`MultiZoneServer<W>`) and spatial interest queries**.
8. **Single compiled language with layout-checked `std.hot` live reload** instead of GDScript/C#/GDExtension splits.
9. **Tiny zero-import WebAssembly pull-ABI (~21 KB)** without Emscripten or COOP/COEP `SharedArrayBuffer` constraints.
