# Unreal Engine 5 (5.4 / 5.5) vs. Bloody feature parity gap analysis

This report compares the Bloody engine in `pkg/` and `docs/rfc-0001-architecture.md` against Unreal Engine 5.4 and 5.5, with a focus on scaling to AAA 3D worlds and MMOs without rewriting the core simulation model.

## 1. Unreal Engine 5 vs. Bloody parity matrix

| Subsystem | Unreal Engine 5.4 / 5.5 | Bloody today | Status |
| :--- | :--- | :--- | :--- |
| Large World Coordinates | 64-bit `FVector` (`double`) across world transforms, physics, and rendering origin rebase. | 64-bit `f64` `spatial.WorldPos`, `spatial.Transform3D`, `spatial.Aabb3D`, and camera-relative `f32` projection (`pkg/spatial/spatial.blood`, proven at 100,000 km). Missing 3D quaternions, roll in `Transform3D`, and `f64` 3D physics integration. | Partial |
| World Partition, HLODs, Data Layers, Level Instances | Grid-based spatial cell streaming, hierarchical proxy LODs, runtime Data Layers, One File Per Actor conflict-free editing, and instanced sub-levels. | Whole-world `assets.SceneFile` JSON snapshot (`pkg/assets/assets.blood`) and manual multi-zone server partitions (`server_native.MultiZoneServer<W>`). No spatial cell streaming, HLOD generation, Data Layers, per-entity files, or level instances. | Missing |
| Render Dependency Graph | Dynamic RDG compiling pass dependencies, barriers, async compute, and transient resource aliasing pools. | Data-only `render.RenderGraph.plan` computes topological `pass_order` and `ResourceLifetime` with `alias_slot` (`pkg/render/render.blood`). No transient GPU pool executes the plan, and passes recreate buffers and pipelines each frame. | Partial |
| Geometry virtualization, meshlets, LODs | Nanite virtualized micropolygon meshlets, GPU cluster culling, Hi-Z occlusion, and automatic LOD chains. | Static `assets.MeshData` with `Vertex3D` and `u32` indices (`pkg/assets/assets.blood`), CPU batching by `(mesh_id, texture_id)`. No meshlets, LOD chains, frustum culling, occlusion culling, or indirect draw in `pkg/gpu_api`. | Missing |
| Lighting, GI, reflections | Lumen dynamic GI and reflections, deferred and forward PBR, clustered lights. | Single directional light Blinn-Phong + Fresnel + fog (`pkg/render/render.blood`), plus flat-faceted vertex lighting (`pkg/render/sky_composite.blood`). No PBR, multi-light clustering, GI, or reflections. | Missing |
| Shadows and anti-aliasing | Virtual Shadow Maps (VSM), cascaded shadow maps, TSR, and TAA. | No shadow maps, comparison samplers, HDR render targets, MSAA, or temporal antialiasing (`pkg/gpu_api` exposes only `Rgba8Unorm`, `Bgra8Unorm`, and `Depth32Float`). | Missing |
| GPU particles and VFX | Niagara compute-driven particle graphs, GPU ribbon and mesh emitters, fluid grids. | `gpu_api.Gpu` supports compute passes (`begin_compute`, `dispatch`). No particle emitter module, GPU particle simulation, or ribbon rendering. | Missing |
| Material system | Node-based Material Graph, compiled permutations, Material Instances, Substrate. | Hardcoded WGSL strings and per-draw tint, specular, and shininess. No material assets, instances, or shader graph. | Missing |
| Terrain, foliage, PCG | `ALandscape` clipmap terrain with streaming weightmaps, GPU-culled instanced foliage, PCG graphs. | Static `assets.gen_terrain_mesh` heightmap grid and procedural `ColorMesh` builders. No streaming terrain, LOD heightfields, foliage culling, or PCG graph. | Missing |
| Sky atmosphere and volumetric clouds | Bruneton multi-scattering physical sky atmosphere, aerial perspective LUTs, ray-marched volumetric clouds. | Stylized 3-stop gradient sky dome with analytic sun disc, Mie halo, 2D FBM cloud deck, stars, and aurora (`pkg/render/sky_composite.blood`). No physical scattering LUTs or volumetric ray-marching. | Partial |
| Gameplay Ability System (GAS) | Hierarchical Gameplay Tags, Attributes and Modifiers, Gameplay Effects, Gameplay Cues, client-predicted abilities. | No ability, tag, attribute, or effect module. Games implement stats directly in custom ECS tables. | Missing |
| Networked character movement | `CharacterMovementComponent` and Mover 2.0 with rollback-ready input simulation, client prediction, and server correction. | `net.PredictionBuffer` (`verify.spec`-proved tick monotonicity) and `input.InputLog`. No 3D character controller, ground sweep, step-up, or movement state reconciliation. | Partial |
| AI, crowds, navigation | Behavior Trees, StateTree, Smart Objects, Mass Entity crowd ECS, Recast NavMesh, ZoneGraph lanes. | Engine-wide compile-time SoA ECS (`@derive(ecs.Columns)`) matches Mass Entity layout across every entity. Missing StateTree, Behavior Trees, Smart Objects, NavMesh, and ZoneGraph. | Ahead (SoA ECS) / Missing (AI & Nav) |
| Animation and cinematics | Control Rig procedural IK, Motion Matching, Animation Blueprints, layered blends, IK Retargeter, Sequencer. | None. | Missing |
| Physics | Chaos Physics (3D rigid bodies, constraints, vehicles, cloth, destruction, deterministic rewind). | Deterministic 2D AABB solver with `SpatialGrid2D` broadphase (`pkg/physics2d`). No `pkg/physics3d`, 3D rigid bodies, convex hulls, raycasts, vehicles, cloth, or destruction. | Partial (2D) / Missing (3D) |
| Audio | MetaSounds procedural DSP graph, sampled asset streaming, 3D spatialization, occlusion, submixes. | `Audio.Sim` and Linux ALSA 64-voice oscillator synth with 3 buses (`pkg/audio_native`). No sampled clips, streaming, DSP graph, 3D attenuation, or macOS/WebAudio output. | Partial |
| MMO replication and replay | Iris Replication System (spatial grid filtering, prioritization, dormancy, quantization, fast-array deltas) and DemoNetDriver replay. | `@ecs.World(policy: "replicate=...")`, `NetEntityMap`, `WorldDelta`, `InterestDelta`, `MultiZoneServer<W>`, and `agent.TraceFile` input replay. Missing spatial grid replication, prioritization, dormancy, bit-packed quantization, unreliable UDP/QUIC transport, and network packet replay. | Partial |
| Profiling and diagnostics | Unreal Insights binary trace profiler (CPU, GPU, memory, network); Gameplay Debugger HUD. | `render.RenderStats`, `gpu_native.device_error_count`, and `@budget(max_heap_allocs: 0)`. No binary trace profiler, GPU timestamp queries, or live debug HUD overlay. | Missing |
| Live coding, scripting, editor | Live Coding C++ hot reload, Blueprint visual scripting, full 3D Unreal Editor. | RFC Stage 0 verified 0.33 s `std.hot` dylib reload with JSON schema migration, unified `pkg/agent` JSON-RPC transactions, GUI + TUI `pkg/editor`. Missing reusable `pkg/hot_reload` host, visual scripting, and 3D editor viewport with gizmos. | Partial / Ahead (agent RPC) |
| Automated testing and verification | Functional Tests, Automation Tool, Gauntlet multi-process soak testing. | `pkg/test_runner`, `verify.spec` formal proofs, `verify.compare`, `agent.TraceFile` deterministic replay, `pkg/inspect_cli`. No multi-node soak orchestrator. | Ahead (formal proofs & determinism) |

## 2. UE5 and AAA-MMO prioritized gaps

### P0: Architectural prerequisites for AAA and MMO scale

1. **World Partition spatial cell streaming, One File Per Entity, Data Layers, and HLODs (`pkg/world_stream`)**: 64-bit `CellCoord` partitions, per-entity JSON files (`cells/<cx>_<cy>_<cz>/<guid>.json`) for conflict-free human/agent edits, `DataLayerMask`, HLOD proxy swapping, and `verify.spec` cell-lifecycle proofs.
2. **Persistent `linear struct render.GpuCache`, materialized RDG `TransientPool`, and indirect draw (`pkg/gpu_api`, `pkg/render`)**: add HDR/sRGB/depth-array formats, comparison samplers, `draw_indexed_indirect`, and `dispatch_indirect`; allocate `PlannedGraph` alias slots in `TransientPool`.
3. **Iris-grade MMO replication (`pkg/net`, `pkg/server_native`)**: 3D hierarchical `SpatialGrid3D`, `@derive(ecs.Columns)` `RepState` with dormancy and priority budgets, 64-entity `chunk_hash` skipping, `BitWriter`/`BitReader` fixed-point quantization, QUIC unreliable datagrams + reliable streams, and `DemoRecorder`.
4. **Deterministic 3D physics with `f64` world support (`pkg/physics3d`)**: `spatial.Quat` + SAH `BvhTree3D`, `service Physics3D` with pure-Blood `Physics3D.Pure` (deterministic server/Wasm/test) and optional `pkg/physics3d_jolt` C11 shim, solving islands in cell-local space.
5. **Meshlet pipeline, GPU-driven culling, and automatic LOD generation (`pkg/render`, `pkg/assets`)**: 64-vertex/124-triangle meshlets with bounding spheres and normal cones, WGSL compute frustum/backface/Hi-Z culling on `Tier1Desktop`, and CPU `BvhTree3D` LOD selection on `Tier0WebGpu`.

### P1: Core AAA 3D and MMO gameplay, rendering, and tooling

6. **Cascaded and Virtual Shadow Maps, GGX PBR, clustered lighting, ACES tonemapping, and TAA (`pkg/render`)**.
7. **Gameplay Ability System (`pkg/gas`)**: hierarchical `GameplayTag` bitsets, `@derive(ecs.Columns)` `AttrSet`, deterministic `ActiveEffect` stacks, and `PredictionKey` rollback integration.
8. **Network-predicted 3D character movement (`pkg/mover`)**: pure `mover.step_character` over `service Physics3D` with rollback replay and exponential visual smoothing.
9. **Skeletal animation, layered blend graphs, Control Rig IK, and Motion Matching (`pkg/anim`)**: flat `Vec<AnimNode>` data graphs + `SkinningKern` + `PoseDatabase` feature search.
10. **AI StateTree, Smart Objects, and NavMesh/ZoneGraph (`pkg/ai`, `pkg/nav`)**: flat data `StateTree`, `ecs.Relation<ai.ClaimedSlot>` smart objects, Recast-style NavMesh A*/funnel pathing, and spline lanes.
11. **Unreal Insights-style binary trace profiler and Gameplay Debugger (`pkg/trace`, `pkg/debug_hud`)**: zero-alloc ring-buffered `service Tracer`, GPU timestamp queries, and JSON-RPC trace/debug queries.

### P2: High-end visuals, procedural worlds, audio graphs, and cinematics

12. **Bruneton physical sky atmosphere and temporal volumetric clouds (`pkg/render`)**.
13. **Niagara-style GPU compute particle system (`pkg/vfx`)**.
14. **Streaming CDLOD terrain, GPU-culled foliage, and deterministic `pkg/pcg` graph**.
15. **MetaSounds-style procedural DSP audio graph and sampled clip streaming (`pkg/audio_api`, `pkg/audio_native`)**.
16. **Material instances, `pkg/sequencer` keyframe tracks, and packaged `pkg/hot_reload` host**.

## 3. Where Bloody beats Unreal Engine 5

1. **Sub-second iteration and lean binaries**: 0.33 s warm dylib rebuilds and 7.7 KB to 20.9 KB Wasm binaries vs. multi-minute C++ builds.
2. **WebAssembly as a day-1 target**: `caps: []` cores, `Serial`/`Pool` layers, and zero-import Wasm pull ABI.
3. **Zero-unsafe compile-time SoA ECS everywhere**: Mass-Entity cache layout for every entity without `UObject` GC pauses.
4. **Whole-world value semantics and bit-identical determinism**: cloneable `World`, `CanonicalEq`, `Sim` layers, and `verify.compare`.
5. **Built-in `verify.spec` formal model checking in `blood test`**.
6. **Compile-time linear GPU handle typestate safety** (14 linear GPU handles).
7. **Agent-first JSON-RPC inspection, unified undo/redo transactions, and headless Lavapipe/TUI verification** with zero binary `.uasset` lock-in.
8. **Malleable pay-for-what-you-use modularity** (2D games omit 3D; MMO servers compile zero GPU deps).
