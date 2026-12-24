# Bloody Modeler Python SDK

`bloody_modeler.py` is a zero-dependency Python 3 library that authors declarative `bloody.model/1` 3D assets, drives the native `modeler_native` CLI, and pushes live scenes to Bloody Studio.

## Coordinate system and units

- Right-handed coordinates: `+Y` is up, `+Z` is front, `.L` is `+X`, and the floor sits at `y = 0`.
- Default document units are millimeters (`units="mm"`, converted to meters at `0.001`). Pass `units="m"` to author directly in meters.
- Use `blender_to_bloody(x, y, z)` to convert Blender coordinates (`+Z` up, `-Y` front) into `(x, z, -y)`.

## Build the native binary

```bash
blood build modeler_native.main -o target/modeler_native
```

`Model.build()`, `render()`, `audit()`, `validate()`, and `export()` find `target/modeler_native` automatically, check `BLOODY_MODELER_BIN`, or accept `bin_path=...`.

## Quick start

```python
from bloody_modeler import Model, X, Y, Z, rrect, circle

m = Model("workshop_lantern", units="mm", target_height_m=0.22)
brass = m.material("brass", color="#C9A24B", metallic=0.92, roughness=0.22)
enamel = m.material("enamel", color="#24558A", metallic=0.08, roughness=0.26, clearcoat=0.9, clearcoat_roughness=0.08)
glow = m.material("glow", color="#FFF2CC", roughness=0.2, emissive="#FF9E3D", emissive_strength=3.5)

base = m.cyl("base", at=(0, 12, 0), radius=52, length=24, material=brass, bevel=3)
base.socket("mount_bottom", at=(0, -12, 0))

m.cyl("lamp_core", at=(0, 92, 0), radius=30, length=136, material=glow)
m.loft(
    "hood",
    at=(0, 160, 0),
    sections=[
        (0, circle(58, segs=32)),
        (24, circle(42, segs=32)),
        (46, circle(18, segs=32)),
    ],
    material=enamel,
    cap_bevel=3,
)

res = m.build("out/lantern", views=("front_3q", "side"), sheet=True, export_glb="lantern.glb")
print(res["timings"], res["audit_passed"], res["round_trip_ok"])
```

## Builders and modifiers

### Profiles

- `rrect(w, h, r, segs=10)` or `rr(w, h, r, segs=10)`: rounded rectangle.
- `circle(r, segs=32)`: circle.
- `ellipse(rx, ry, segs=32)`: ellipse.
- `ngon(r, sides)`: regular polygon.
- `stadium(w, h, segs=16)`: capsule/stadium profile.
- `polygon(pts, closed=True)`: arbitrary 2D polygon (auto-oriented CCW when `closed=True`; open polyline when `closed=False` for open-shell lofts).

### Hierarchy and instancing

- `m.group(id, at=(0,0,0), rot_deg=(0,0,0), parent=None, name=None)`: empty transform group. Call any geometry builder directly on the returned `NodeHandle` to parent children under it.
- `m.joint(id, at=(0,0,0), parent=None, kind="hinge", axis=(1,0,0), limits_deg=(-90,90), rot_deg=(0,0,0))`: articulation joint exported to glTF `extras`.
- `m.between(id, a, b, parent=None, up=None)`: returns `(NodeHandle, length)` with origin at `a` and local `+Y` pointing toward `b`.
- `m.prototype(name, geometry, material=None, modifiers=None)` and `node.instance(id, prototype, at=..., rot_deg=..., scale=..., material=...)`: shared mesh instancing.

### Geometry builders

All geometry builders work on both `Model` and any `NodeHandle` and return a `NodeHandle`:

- `box(id, at, size, material, bevel=0, bevel_segs=3, rot_deg=(0,0,0))`
- `sphere(id, at, radii, material, lat_segs=20, lon_segs=32)` (`radii` accepts a scalar or `(rx, ry, rz)`)
- `cyl(id, at, radius, length, material, axis="y", bevel=0, bevel_segs=3, segs=32, radius_top=-1)`
- `cone(id, at, radius_bottom, radius_top, length, material, axis="y", bevel=0, segs=32)`
- `rod(id, p, q, radius, material, bevel=0, segs=24)`
- `torus(id, at, major_r, minor_r, material, axis="y", major_segs=48, minor_segs=14)`
- `slab(id, at, w, h, r, depth, material, axis="z", bevel=0, bevel_segs=3, corner_segs=10)`
- `rim(id, at, w, h, r, wall, depth, material, axis="z", bevel=0, bevel_segs=3, corner_segs=10)`
- `loft(id, at, sections, material, axis="y", closed_loop=False, cap_bevel=0, cap_bevel_segs=3)` (sections accept `(offset, profile)`, `(offset, w, h, r)`, `(offset, w, h, r, dx, dy)`, or a `LoftSection` dict). Pass open profiles (`polygon(pts, closed=False)`) followed by `.solidify(thickness)` and `.bend(...)` to author cloaks, capes, and leaves as open shells without end caps.
- `lathe(id, at, points, material, axis="y", segs=32, angle_deg=360.0, cap_ends=True)`
- `tube(id, path, radius, material, profile=None, segs_per_span=8, smooth_spline=True, cap_ends=True, up_hint=None, scales=None, cap="flat")`: Catmull-Rom swept tube or profile with optional per-point `scales` and `cap` styles (`"flat"`, `"round"`, or `"point"`).
- `sdf(id, prims, material, voxel=0.0, at=(0,0,0), rot_deg=(0,0,0))`: smooth all-quad watertight Surface Nets mesh from SDF primitives (`sdf_sphere`, `sdf_ellipsoid`, `sdf_capsule`, `sdf_cone`, `sdf_box`, `sdf_torus`, `sdf_chain`). Setting `voxel=0.0` picks `max_extent / 160` (capped at 256 grid cells per axis). Use one SDF per material region (for example the fur body, with a separate muzzle SDF under `allow_intersection`), and place eyes and noses in `op="subtract"` sockets.
- `extrude(id, at, profile, depth, material, axis="z", bevel=0, bevel_segs=2)`
- `mesh(id, positions, faces, material, at=(0,0,0), smooth=True, auto_smooth_deg=29.0)`

### Fluent modifier and metadata chaining

Every `NodeHandle` supports chaining:

- `.mirror(axis="x", weld=True, weld_eps=...)`
- `.array_linear(count, offset)`
- `.array_radial(count, axis="y", radius=0.0, angle_deg=360.0, start_deg=0.0)`
- `.subdiv(levels=1)`
- `.solidify(thickness)`
- `.taper(axis="y", factor=0.5)`
- `.bend(axis="y", bend_axis="x", angle_deg=45.0)`
- `.twist(axis="y", angle_deg=45.0)`
- `.weighted_normals(auto_smooth_deg=30.0)`
- `.socket(name, at=(0,0,0), rot_deg=(0,0,0), scale=(1,1,1))`
- `.bind(bone_name)`

### Audit expectations

Typed `pair_expectations` accept node IDs or `NodeHandle`s and resolve groups to all visible mesh nodes in their subtrees. Default `contact_tolerance` is 1 mm (`0.001` m).

- `m.expect_contact(a, b, max_gap=None)`: passes if the pair pierces or `min_distance <= max_gap` (defaults to `contact_tolerance`).
- `m.expect_clearance(a, b, min_gap)`: passes if the pair does not pierce and `min_distance >= min_gap`.
- `m.allow_intersection(a, b, max_depth=0.0)`: emits a `"seated"` expectation excluded from `penetration_limit`, passing when `max_depth == 0` or `depth <= max_depth`.
- `m.allow_detached(a)`: excludes node `a` from floating-part failures.

For emissive materials, set `emissive_strength >= 3.0` so bloom activates cleanly.

## Native CLI usage

```bash
target/modeler_native validate model.json
target/modeler_native audit model.json --out audit.json
target/modeler_native export model.json --out asset.glb --verify
target/modeler_native render model.json --out front_3q.png --view front_3q --mode pbr --ortho --size 960x1200 --ssaa 2
target/modeler_native build model.json --out-dir out/ --views front_3q,back_3q,side,front --sheet --export asset.glb --verify --audit --ortho --ssaa 2
```

`--sheet` writes a 3x2 orthographic contact sheet (`sheet.png`):

- Top row: `front` (clay), `side` (clay), `top` (clay).
- Bottom row: `back` (clay), `front_3q` (PBR), `front_3q` (part ID).

## Live Bloody Studio workflow

Start the live modeler server:

```bash
target/modeler_native serve model.json --port 7744 --width 800 --height 600 --ssaa 1
```

Attach Bloody Studio to the live Modeler workspace (interactive window or headless screenshot):

```bash
target/studio attach 7744 --workspace plugin:bloody.modeler
target/studio attach 7744 --workspace plugin:bloody.modeler --out studio_modeler.png
```

Push updated models from Python without restarting Studio:

```python
m.push_live(port=7744)
```
