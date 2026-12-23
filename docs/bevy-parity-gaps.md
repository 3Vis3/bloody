# Bloody vs. Bevy (0.15 / 0.16) feature parity gap analysis

This document compares the implemented Bloody packages under `pkg/` and `docs/rfc-0001-architecture.md` against Bevy 0.15 and 0.16.

## 1. Subsystem parity matrix

| Subsystem | Bevy (0.15 / 0.16) | Bloody today | Status |
| :--- | :--- | :--- | :--- |
| ECS storage and world schema | Runtime archetype tables and sparse sets (`World`, `Table`, `SparseSets`), type-erased via `TypeId` and `unsafe`. | Compile-time `@derive(ecs.Columns)` SoA tables, `ecs.Dense<T>`, `ecs.Sparse<T>`, `ecs.Entities` generational slots, 256-bit `ecs.Mask`, `@derive(ecs.World)` (`pkg/ecs/entity.blood`, `pkg/ecs/table.blood`, `pkg/ecs/derivers.blood`). | Ahead (safety, SoA) / Partial (no singletons) |
| Queries, filters, and change detection | `Query<D, F>` with `With`, `Without`, `Or`, `Changed<T>`, `Added<T>`, per-component ticks. | Direct slice loops over `{T}.Columns` and `row_of(e)` joins; table-level `epoch: u64` and 64-entity Blake3 `chunk_hash` (`pkg/ecs/table.blood`). No query combinators or per-entity change ticks. | Partial |
| Resources, bundles, and states | Singleton `Resource`, `Bundle` / required components, `States` / `SubStates` with `OnEnter`/`OnExit`. | `@derive(ecs.World)` treats every non-`Entities` field as an `ecs.Table`. Games store singletons in 1-row tables. No bundles, required components, or state machines. | Missing |
| Observers, hooks, events, and commands | `Observer` / `Trigger<E>`, `OnAdd`/`OnRemove` hooks, double-buffered `Events<E>`, deferred `Commands`. | `physics2d.ContactEvent` returned as `Vec<ContactEvent>`. No engine-wide event queue, component hooks, observers, or `Commands` buffer in `pkg/ecs`. | Missing |
| Relations and transform hierarchy | `ChildOf` / `Children` relations, `Transform` (`Vec3`/`Quat`/`Vec3`), dirty-propagated `GlobalTransform`, `Visibility` propagation, recursive despawn. | `ecs.Relation<R>` (`ChildOf`, `InZone`, `Targeting`, `EquippedIn`) with `add_acyclic` (`pkg/ecs/table.blood`). `spatial.propagate_child_transforms_3d` handles yaw and pitch only (no `Quat`, no roll, linear scan, no 2D propagation or recursive despawn). | Partial |
| Reflection and scenes | `bevy_reflect`, `DynamicScene` partial sub-scene spawn with entity remapping. | `@derive(ecs.World)` emits `ecs.Reflect` over JSON and `bind.Pack`; `assets.SceneFile` serializes full `WorldSnapshot`. No partial prefabs with entity remapping. | Partial |
| Scheduling and concurrency | `App`/`Plugin` builder, multi-stage schedules, `SystemSet` ordering, `run_if`, automatic parallel DAG. | `spatial.FixedClock` accumulator, manual static composition, `IntegrateKern` (`Serial` vs. `Pool` over `std.tasks.par_for_chunks_mut`), native multi-world (`MultiZoneServer<W>`). No schedule builder or automatic system DAG. | Partial |
| GPU abstraction (`wgpu`) | Full `wgpu` wrapper: HDR/sRGB formats, MSAA, mipmaps, cubemaps, MRT, indirect draw, custom blend/stencil. | `pkg/gpu_api` defines 14 linear typestate handles (`Gpu.Sim`, `Gpu.Native`, `Gpu.Wasm`). Only 3 texture formats (`Rgba8Unorm`, `Bgra8Unorm`, `Depth32Float`), single sample, 1 mip, single target, alpha or additive blend, no cubemaps, comparison samplers, indirect draw, or `set_viewport`. | Partial |
| 3D rendering | `StandardMaterial` GGX PBR, metallic/roughness/normal/AO/emissive maps, clustered lights, IBL, cascaded/point shadows, HDR, bloom, tonemapping, FXAA/TAA/MSAA, SSAO, frustum culling. | `pkg/render` has GPU-instanced Blinn-Phong + Fresnel + fog, 1 directional light, 64-bit camera-relative `WorldPos`, procedural meshes/textures, data-only `RenderGraph.plan`. No PBR, shadow maps, multi-light, post-FX, frustum culling, persistent GPU cache, or `render_3d_to_surface`. | Partial |
| 2D rendering | `Camera2d`, sprites, `TextureAtlas`, 2D meshes, custom `Material2d`, sorting layers. | `Quad2D`, SDF circles/rings/dashed rings/diamonds, UV sprites, rotated and 4-corner quads, additive blending, contiguous batching. No `Camera2D`, tilemap chunks, 2D lighting, or persistent GPU cache. | Partial |
| UI and text rendering | `bevy_ui` (`taffy` Flexbox/Grid), `cosmic-text` TrueType/OpenType shaping, clipping, scrolling, focus. | Manual NDC helpers and 5x7 ASCII bitmap atlas (TrueType FreeType rasterizer and rounded UI primitives being added in parallel). No Flexbox/Grid layout engine, clipping, scrolling, or focus. | Missing / In progress |
| Assets and hot reload | Async `AssetServer`, ref-counted `Handle<T>`, glTF/KTX2/OGG/WAV/TTF loaders, file-watcher hot reload, `dynamic_linking`. | Blake3 `AssetId`, generational `Handle<T>`, `AssetStore<T>`, synchronous `AssetSource` (`Mem`/`Fs`), `verify.spec`-proved `AssetGraph`, native PNG and WebP decoding. No async loader, ref-counting GC, glTF/audio loaders, or file watcher. | Partial |
| Windowing, input, cross-platform | `winit` (X11/Wayland/macOS/Windows/Wasm/mobile), multi-window, full keyboard/IME, gamepad, touch, clipboard, cursor lock, HiDPI. | Linux X11 windowing with 20-key bitmask and 2 mouse buttons. `gpu_native` supports Wayland and Metal surfaces, but `platform_native` only opens X11. `Gpu.Wasm` omits texture upload, 3D passes, and browser input/audio wiring. | Partial |
| Audio | WAV/OGG/FLAC/MP3 decoding, streaming music, 3D spatial audio, cross-platform (`cpal`). | `Audio.Sim` + Linux ALSA 64-voice oscillator synth (`pkg/audio_native`). No sampled PCM/WAV/OGG clip playback, streaming, 3D spatial attenuation, DSP filters, or macOS/Windows/WebAudio output. | Partial |
| Physics and spatial indexing | `avian`/`rapier`: 2D and 3D rigid bodies, rotation, shapes, joints, triggers, raycast, shapecast, CCD, dynamic BVH. | Deterministic 2D AABB solver + grid broadphase (`pkg/physics2d`); 64-bit `WorldPos` and flat linear-scan `Bvh3D` (`pkg/spatial`). No 2D rotation/circles/capsules/joints/raycast, no tree BVH, and no `pkg/physics3d`. | Partial (2D) / Missing (3D) |
| Animation | Skeletal skinning, `AnimationClip`, `AnimationGraph` blend trees, morph targets, spline curves. | None. Games animate with manual timers. | Missing |
| Networking and multi-zone servers | Third-party crates only (`lightyear`, `bevy_replicon`, `renet`). | Built-in `pkg/net` (`@ecs.World(policy: "replicate=...")`, `WorldDelta`, `InterestDelta`, `verify.spec`-proved `PredictionBuffer`, RFC 6455 WS codec, `Transport.Sim`) and `pkg/server_native` (`MultiZoneServer<W>`, `Transport.TcpPeer`). | Ahead |
| Editor, inspection, verification | Basic `bevy_remote` JSON inspection; no built-in editor, undo log, or model checking. | Built-in `pkg/agent` (JSON-RPC 2.0, row-level `RowDelta` undo/redo, `TraceFile` replay), `pkg/editor` (GPU GUI + TUI), `pkg/test_runner`, `verify.spec` proofs. | Ahead |
| Diagnostics and profiling | `DiagnosticsStore`, `bevy_gizmos`, `tracing` spans. | `render.RenderStats` and `gpu_native.device_error_count`. No frame profiler or 3D debug gizmos. | Partial |

## 2. Prioritized gaps and idiomatic Blood designs

### P0: Blocks shipping real 2D and 3D games

1. **Persistent `linear struct render.GpuCache` and `render_3d_to_surface`**: currently shaders, pipelines, textures, and vertex buffers rebuild every frame, and 3D lacks swapchain presentation. Store linear GPU handles outside cloneable `World` in a `Vec.new_linear` cache with reusable staging ring buffers.
2. **Full `gpu_api` formats, PBR 3D pass, multi-light, and shadow maps**: add `Rgba16Float`, sRGB formats, MSAA, mipmaps, cubemaps, comparison samplers, and MRT; materialize `RenderGraph.plan` alias slots in a `linear struct render.TransientPool`; run `@derive(ecs.Columns)` PBR/light passes with `@derive(abi.Wgsl)` uniforms.
3. **Asset loaders for glTF 2.0 / GLB, WAV/OGG audio, and TTF/OTF fonts**: pure-Blood glTF 2.0/GLB and WAV decoders in `pkg/assets` (`caps: []` for Wasm parity), plus thin C11 shims in `pkg/platform_native` behind `service` contracts for OGG and FreeType fonts.
4. **Sampled audio playback and cross-platform audio**: extend `service Audio` with `upload_clip` and `play_clip`, keep `Audio.Sim` deterministic, compute 3D spatial pan/attenuation in pure Blood from 64-bit `WorldPos`, and add CoreAudio, PipeWire/PulseAudio, and WebAudio backends.
5. **Cross-platform windowing, full HID input, and Wasm WebGPU parity**: expand `InputFrame` to HID scancode bitsets, edge-triggered press/release, mouse delta/scroll, HiDPI scale, and 4 gamepads; add Wayland and macOS Cocoa window shims; expand `Gpu.Wasm` pull-ABI opcodes for textures, bind groups, 3D passes, and browser input.
6. **Quaternions, indexed `Relation<R>`, singleton `@ecs.World(kind: "resource")`, and `ecs.EventQueue<T>`**: add `spatial.Quat` + topological 3D/2D transform propagation, O(1) subject/object relation maps with `despawn_recursive`, singleton resource fields in `@derive(ecs.World)`, and double-buffered `EventQueue<T>` + opt-in per-row change ticks.

### P1: Needed for AA/AAA scale

7. **Skeletal animation and blend graphs (`pkg/anim`)**: `@derive(ecs.Columns)` `SkeletonInstance` and `AnimPlayer`, data-driven blend graphs, `SkinningKern` (`Serial`/`Pool`), and GPU joint storage buffers.
8. **Dynamic tree `Bvh3D`, frustum culling, extended `physics2d`, and `pkg/physics3d`**: SAH AABB tree with `query_frustum` and `raycast`; 2D circles/capsules/OBBs/joints/sensors; SoA `Body3D.Columns` + optional C-API Jolt layer.
9. **Flexbox UI layout engine (`pkg/ui_layout`)**: pure-Blood Flexbox solver over `ecs.Relation<ecs.ChildOf>` emitting `Quad2D` + `set_scissor`, powering both in-game HUDs and `pkg/editor`.
10. **Async `AssetLoaderKern`, `service FileWatcher` hot reload, and `pkg/hot_reload` host wrapper**: background decoding on native (`Serial` on Wasm), live texture/shader/scene reload via `inotify`/`kqueue`, and reusable `std.hot` + JSON schema migration wrapper.
11. **Multi-table query helpers, `pkg/diagnostics`, and 3D `DebugGizmos`**: `@derive(ecs.Query)` join helpers, ring-buffered frame/pass/alloc metrics, and wireframe debug line overlays.

### P2: Ecosystem and high-end polish

12. **`Camera2D`, instanced tilemap chunks, and 2D lighting**.
13. **GPU-driven desktop tiers (`draw_indexed_indirect`, compute frustum culling, bindless arrays)**.
14. **Partial `assets.Prefab` instantiation with entity remapping**.
15. **Unreliable UDP/QUIC datagram channel, client entity interpolation, and WebTransport bridge**.
16. **3D viewport embedding, 3D gizmos, raycast picking, and live TCP JSON-RPC attach in `pkg/editor`**.

## 3. Where Bloody already beats stock Bevy

1. **Zero-unsafe compile-time SoA ECS** (`@derive(ecs.Columns)`, `@derive(ecs.World)`) with safe disjoint column borrowing.
2. **Whole-world value semantics and canonical equality** (`ecs.CanonicalEq`, cloning, JSON/`bind.Pack` snapshots, `verify.compare`).
3. **Deterministic simulation layers and `verify.spec` formal model checks** (`Gpu.Sim`, `Audio.Sim`, `Transport.Sim`, `Tasks.Deterministic`).
4. **Built-in 64-bit large-world coordinates** (`WorldPos` and camera-relative `f32` projection).
5. **Built-in policy-driven networking, spatial interest, and multi-zone server** (`pkg/net`, `pkg/server_native`).
6. **Unified agent JSON-RPC, row-level undo/redo transactions, and built-in visual + TUI editor** (`pkg/agent`, `pkg/editor`).
7. **Compile-time linear GPU handle typestates** (`pkg/gpu_api`, 14 linear handle types).
8. **Built-in data-only `RenderGraph` lifetime aliasing planner** (`pkg/render`).
9. **Zero-import WebAssembly pull-ABI** (`pkg/platform_wasm`, `Gpu.Wasm`).
10. **Built-in headless TUI renderer and pure-Blood DEFLATE PNG encoder** (`pkg/render`).
11. **Layout-checked `std.hot` live code reload with JSON schema fallback**.
