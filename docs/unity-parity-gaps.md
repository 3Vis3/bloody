# Bloody vs. Unity 6 (6000.x) feature parity gap analysis

This report compares the implemented Bloody packages under `pkg/` and `docs/rfc-0001-architecture.md` against Unity 6 (6000.x Core, URP, HDRP, DOTS, and Netcode).

## 1. Unity 6 vs. Bloody parity matrix

| Subsystem | Unity 6 (6000.x) | Bloody today | Status |
| :--- | :--- | :--- | :--- |
| Core entity and DOTS ECS storage | Hybrid GameObject + DOTS `Entities` 16 KB chunk SoA archetypes, `Burst` SIMD, `JobHandle` dependency DAG. | Compile-time `@derive(ecs.Columns)` SoA tables, `ecs.Dense<T>`, `ecs.Sparse<T>`, generational `ecs.Entities`, 256-bit `ecs.Mask`, `@derive(ecs.World)`, static `ecs.IntegrateKern` (`Serial`/`Pool`). No job DAG or singleton resource fields. | Ahead (zero-unsafe SoA, value worlds) / Partial (no job DAG) |
| Prefabs, variants, `ScriptableObject` | Nested prefabs, prefab variants with sparse overrides, `ScriptableObject` typed data assets. | Whole-world `assets.SceneFile` JSON snapshots and `ecs.Relation<ecs.ChildOf>`. No partial prefab templates, overrides, variants, or typed `ScriptableObject` asset registry. | Missing |
| Serialization and Addressables | Binary/YAML serialization, Addressables labeled bundles, async ref-counted loading, CDN catalog updates. | Blake3 `AssetId`, generational `Handle<T>`, `AssetStore<T>`, synchronous `AssetSource` (`Mem`/`Fs`), `verify.spec`-proved `AssetGraph`, native PNG/WebP decoding. No async streaming, ref-counted unload, or glTF/FBX/audio importers. | Partial |
| Render graph and GPU API | URP/HDRP RenderGraph API with automatic pass culling, transient aliasing, HDR/MSAA/MRT/stencil/mip/cubemap/bindless. | Data-only `render.RenderGraph.plan` computes pass order and `alias_slot` lifetimes. `pkg/gpu_api` provides 14 linear handles (`Gpu.Sim`, `Gpu.Native`, `Gpu.Wasm`), 3 texture formats (`Rgba8Unorm`, `Bgra8Unorm`, `Depth32Float`), single sample/mip/target, no persistent `GpuCache`. | Partial |
| 3D PBR, Shader Graph, GPU Resident Drawer | GGX PBR, Shader Graph, SRP Batcher, GPU Resident Drawer (GPU-driven instancing and occlusion culling, Forward+). | GPU-instanced Blinn-Phong + Fresnel + fog (`render.render_3d_offscreen`) plus stylized sky dome and flat-faceted vertex-colored 3D (`render.SkyScene` in `pkg/render/sky_composite.blood`). No PBR, normal/roughness/metallic maps, multi-light clustering, shadow maps, indirect draw, or material graph. | Partial |
| Lighting, GI, probes, post-processing | Baked lightmaps, Adaptive Probe Volumes, Reflection Probes, Post-Processing Volume stack (bloom, ACES grading, vignette, DoF, motion blur, SSAO, TAA). | Hemisphere ambient, 1 directional light, distance fog, procedural sky dome. No shadow maps, GI, probes, HDR target, or post-processing stack. | Missing |
| Cinemachine camera rig | Virtual cameras, priority blending, follow/aim damping, noise shake, impulses, obstacle spring arm. | Single `render.Camera3D` value struct (`view_proj`, `frame_bounds`). | Missing |
| Particles and VFX Graph | Shuriken CPU ParticleSystem and GPU compute VFX Graph (billboards, trails, ribbons, collision). | `gpu_api` compute passes work on `Gpu.Native`, and `sky_composite.blood` sorts additive 3D meshes. No emitter definitions, particle pools, or GPU VFX system. | Missing |
| Terrain, foliage, decals | Heightmap terrain, multi-layer splatmaps, LOD quadtree/clipmap, instanced grass/tree foliage, Decal Projector. | Static `assets.gen_terrain_mesh` heightmap grid. No splatmaps, terrain LOD chunks, foliage instancing, terrain collision, or projected decals. | Missing |
| 2D sprites, atlases, 9-slice, tilemaps | Sprite Atlas packer, 9-slice, Grid/Tilemap with Rule Tiles, 2D lights/shadows. | `Quad2D` UV sub-rects, SDF circles/rings/dashed rings/diamonds, 4-corner quads, rotated sprites, contiguous batching. No 9-slice, chunked tilemaps, `Camera2D`, or 2D lights. | Partial |
| Animation, rigging, Timeline | Mecanim `Animator`, 1D/2D blend trees, Avatar retargeting, IK, Timeline cutscene sequencer. | None. `spatial.Transform3D` has yaw and pitch only without quaternions. | Missing |
| 2D and 3D physics | Box2D (2D) and PhysX 5 / Havok (3D): rigid bodies, joints, `CharacterController`, ragdolls, wheels, cloth, raycasts, layers. | Deterministic 2D AABB solver with `SpatialGrid2D` broadphase (`pkg/physics2d`). No 2D rotation/circles/capsules/joints/raycasts/layers; no `pkg/physics3d`; linear-scan `Bvh3D`. | Partial (2D) / Missing (3D) |
| AI navigation | `NavMeshSurface` runtime baking, `NavMeshAgent`, RVO avoidance, obstacle carving, off-mesh links. | None. | Missing |
| Audio mixer and spatial sound | PCM/Vorbis/MP3 decoding, streaming, 3D rolloff/Doppler, `AudioMixer` buses, DSP effects, sidechain ducking, snapshots. | `Audio.Sim` + Linux ALSA 64-voice oscillator synth with 3 fixed bus gains (`pkg/audio_native`). No sampled clip playback, streaming, 3D spatialization, DSP chains, or macOS/Windows/WebAudio output. | Partial |
| UI (UI Toolkit and uGUI) | UI Toolkit (Flexbox, virtualized lists) + uGUI (anchors, ScrollRect, world-space Canvas, SDF text). | `pkg/render/text.blood` adds FreeType TrueType proportional `FontAtlas`, `push_text_px`, rounded panels, and bevel bars. No Flexbox/anchor layout, clipping/scrolling, focus nav, text inputs, or world-space Canvas. | Partial |
| Input system | Action Maps, composite 2D vectors, Control Schemes, runtime JSON rebinding, multi-device pairing. | 20 hardcoded keys, 2 axis pairs, pointer coords, `input.ActionMap` (64 bits), `input.InputLog`, Linux X11 polling. No edge press/release, gamepads, control schemes, rebinding persistence, or Wasm input. | Partial |
| Profiler and diagnostics | Deep CPU/GPU/Memory Profiler, Frame Debugger draw-call stepping. | `render.RenderStats`, `gpu_native.device_error_count`, `@budget(max_heap_allocs: 0)`. No frame timeline, GPU timestamps, or memory profiler. | Partial |
| Cross-platform build profiles | Windows, macOS, Linux, WebGL/WebGPU, iOS, Android, consoles via IL2CPP/Burst. | Linux X11 + Vulkan/Lavapipe and zero-import `wasm32-unknown-unknown` 2D pull-ABI. `gpu_native` has Wayland/Metal surface hooks, while `platform_native` opens X11 only. | Partial |
| Networking and Multiplayer Play Mode | Ghost snapshots, delta bit-packing, prediction, lag compensation, interest, local multi-client Play Mode. | Built-in `pkg/net` (`@ecs.World(policy: "replicate=...")`, `WorldDelta`, `InterestDelta`, `PredictionBuffer`, WS codec) and `MultiZoneServer<W>`. Missing UDP/QUIC datagrams, bit-level compression, interpolation, lag comp, and local multi-client launcher. | Ahead (ECS integration, multi-zone) / Partial (transport, lag comp) |
| Editor and automated verification | Unity Editor (Scene/Game views, gizmos, Inspector, Play Mode), Test Framework. | Built-in `pkg/agent` JSON-RPC 2.0 + `RowDelta` undo/redo, GUI + TUI `pkg/editor`, `pkg/test_runner`, `std.hot` live dylib reload, `verify.spec` proofs. Editor lacks 3D viewport embedding, 3D gizmos, asset browser, and live TCP attach. | Ahead (agent RPC, undo, proofs) / Partial (3D editor UX) |

## 2. Prioritized Unity 6 gaps and idiomatic Blood designs

### P0: Core Unity 6 production workflows

1. **Prefab variants, nested prefabs, and `ScriptableObject` data assets (`pkg/assets`, `pkg/ecs`)**: `assets.Prefab` with local entity remapping + sparse variant override patches for `W: ecs.Reflect`, and `@derive(assets.DataAsset)` typed config tables referenced via `Copy` `assets.Handle<T>`.
2. **Persistent `linear struct render.GpuCache`, URP RenderGraph execution, PBR, and shadows (`pkg/gpu_api`, `pkg/render`)**: `Rgba16Float`/sRGB/depth-array/MSAA/mipmaps/comparison samplers/MRT, `TransientPool` materializing `PlannedGraph.alias_slot`, `@derive(abi.Wgsl)` PBR uniforms, `render_3d_to_surface`, and `draw_indexed_indirect`.
3. **Input Action Maps, Control Schemes, runtime rebinding, and multi-device HID (`pkg/input`, `pkg/platform_native`, `pkg/platform_wasm`)**: fixed `@derive(Copy)` `[u64; 4]` HID scancode bitmasks (down/pressed/released), 4 `GamepadState` slots, named `ActionScheme` contexts, `Composite2D`, and JSON `RebindOverride`.
4. **Quaternion `Transform3D`, SAH tree `Bvh3D`, and `pkg/physics3d` with `CharacterController3D`**: pure-Blood `Physics3DKern` (`Serial`/`Pool`) + optional Jolt C-API layer behind `service Physics3DSolver`.
5. **Post-Processing Volume stack (`pkg/render`)**: `@derive(Copy, ecs.Columns)` `PostProcessVolume` blended deterministically by priority/bounds into HDR `Rgba16Float` SSAO, Kawase bloom, ACES Filmic tonemapping, and vignette passes.

### P1: AA/AAA Unity-class capabilities

6. **Particle and GPU VFX system (`pkg/vfx`)**: SoA `ParticlePool` + `VfxKern` (`Serial`/`Pool`) for deterministic CPU particles, plus compute shader ping-pong GPU VFX pass.
7. **Heightmap terrain, splatmaps, and foliage instancing (`pkg/terrain`)**: tiled `TerrainAsset`, chunk frustum culling + LOD, WGSL 4-8 layer splatmaps, `sample_height`, and instanced foliage scatter.
8. **Cinemachine virtual camera rig (`pkg/camera`)**: `@derive(ecs.Columns)` `VirtualCamera`, `CameraImpulse` queue, `CameraBrain` priority blending + damping + `Bvh3D` spring-arm collision.
9. **AI Navigation (`pkg/nav`)**: convex polygon `NavMesh`, A* + funnel string-pulling, `@derive(ecs.Columns)` `NavAgent`, and `NavCrowdKern` (`Serial`/`Pool`) ORCA/RVO local avoidance.
10. **Skeletal animation, Mecanim state machines, IK, and Timeline sequencer (`pkg/anim`, `pkg/timeline`)**: data-driven `AnimStateMachine`, 1D/2D blend trees, `SkinningKern`, and deterministic `TimelineAsset` cutscene tracks scrubbable in `pkg/editor`.
11. **Addressables streaming catalogs and importers (`pkg/assets`)**: `assets.Catalog` labeled bundles, non-blocking `service AsyncAssetSource` (`LoadTicket`/`LoadPoll`), handle ref-counting, and pure-Blood glTF 2.0/GLB + WAV loaders.
12. **Deep Frame, GPU, and Memory Profiler (`pkg/profiler`)**: ring-buffered CPU scopes, GPU timestamps, `ecs.Reflect` table byte counts, exposed via `pkg/agent` JSON-RPC and `pkg/editor`.

### P2: Polish, audio, UI, and multiplayer

13. **Flexbox UI layout (`pkg/ui_layout`) with scissor clipping, focus navigation, and `WorldSpaceCanvas`**.
14. **`AudioMixer` snapshots, DSP effect buses, sidechain ducking, sampled clip playback, and 3D spatialization (`pkg/audio_api`, `pkg/audio_native`)**.
15. **Unreliable UDP/QUIC datagrams, quantized chunk deltas, client interpolation, server `LagCompHistory` rewind, and local Multiplayer Play Mode launcher**.
16. **Wayland and macOS Cocoa window shims and full `Gpu.Wasm` 3D/texture/input/audio pull-ABI parity**.

## 3. Where Bloody beats Unity 6

1. **Zero-unsafe compile-time SoA ECS without GameObject vs. DOTS fragmentation**.
2. **Whole-world value semantics, `CanonicalEq`, and zero-GC determinism**.
3. **Built-in `verify.spec` formal verification and `Sim` layers (`Gpu.Sim`, `Audio.Sim`, `Transport.Sim`)**.
4. **Native 64-bit large-world coordinates (`spatial.WorldPos`) from day one**.
5. **Compile-time linear GPU handle typestate safety (14 linear handles)**.
6. **Agent-first JSON-RPC, row-level undo/redo transactions, and built-in visual + TUI editor**.
7. **Built-in GPU-free `MultiZoneServer<W>` architecture**.
8. **Tiny zero-import WebAssembly pull-ABI (~21 KB) and 0.33 s `std.hot` live dylib reload**.
