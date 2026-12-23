import assert from 'node:assert/strict';
import fs from 'node:fs';
import { performance } from 'node:perf_hooks';

const wasmPath = process.argv[2] || '/tmp/bloody-proofs/skybreak.wasm';
const benchFrames = Number(process.argv[3] || 300);

const bytes = fs.readFileSync(wasmPath);
const mod = new WebAssembly.Module(bytes);
const imports = WebAssembly.Module.imports(mod);
assert.equal(imports.length, 0, `expected 0 Wasm imports, got ${imports.length}`);

const inst = new WebAssembly.Instance(mod, {});
const ex = inst.exports;
if (typeof ex.__wasm_call_ctors === 'function') ex.__wasm_call_ctors();
assert.equal(ex.init() >>> 0, 1, 'skybreak_wasm init failed');

// Verify font atlas export for crisp 2D HUD text in zero-import Wasm.
const atlasPtr = ex.font_atlas_ptr() >>> 0;
const atlasW = ex.font_atlas_width() >>> 0;
const atlasH = ex.font_atlas_height() >>> 0;
assert.ok(atlasPtr > 0 && atlasW > 0 && atlasH > 0, 'invalid font atlas export');

const SKY3_MAGIC = 0x33594b53;
const SKY3_VERSION = 1;

function validateSky3Frame(expectedLen) {
  const ptr = ex.frame_ptr() >>> 0;
  const len = ex.frame_len() >>> 0;
  assert.equal(len, expectedLen, 'frame_len mismatch');
  assert.equal(ex.cmd_ptr() >>> 0, ptr, 'cmd_ptr alias mismatch');
  assert.equal(ex.cmd_len() >>> 0, len, 'cmd_len alias mismatch');
  assert.ok(ptr > 0 && len >= 416, `SKY3 frame too short: ${len}`);

  const dv = new DataView(ex.memory.buffer, ptr, len);
  const magic = dv.getUint32(0, true);
  const version = dv.getUint32(4, true);
  const width = dv.getUint32(8, true);
  const height = dv.getUint32(12, true);
  const opVerts = dv.getUint32(16, true);
  const trVerts = dv.getUint32(20, true);
  const adVerts = dv.getUint32(24, true);
  const hudVerts = dv.getUint32(28, true);
  const hudRuns = dv.getUint32(32, true);
  const flags = dv.getUint32(36, true);
  const staticVerts = dv.getUint32(40, true);

  assert.equal(magic, SKY3_MAGIC, `bad SKY3 magic 0x${magic.toString(16)}`);
  assert.equal(version, SKY3_VERSION, `bad SKY3 version ${version}`);
  assert.equal(width, 1280);
  assert.equal(height, 720);

  const uploadStatic = (flags & 1) !== 0;
  const drawStatic = (flags & 2) !== 0;
  const expectedTotal =
    48 + 192 + 176 + (opVerts + trVerts + adVerts + (uploadStatic ? staticVerts : 0)) * 48 + hudVerts * 40 + hudRuns * 16;
  assert.equal(len, expectedTotal, `SKY3 byte length mismatch: ${len} != ${expectedTotal}`);

  return {
    bytes: len,
    flags,
    uploadStatic,
    drawStatic,
    staticOpaqueTris: staticVerts / 3,
    opaqueTris: opVerts / 3,
    translucentTris: trVerts / 3,
    additiveTris: adVerts / 3,
    hudQuads: hudVerts / 6,
    hudRuns,
  };
}

// Verify all 4 islands upload rich static geometry once on frame 1, then send only dynamic meshes on frame 2.
const islandSummaries = [];
for (let isl = 0; isl < 4; isl++) {
  assert.equal(ex.select_island(isl) >>> 0, isl);
  const n1 = ex.step_frame_3d(0.2, -0.6, 0.015, -0.005, 0, 0, 1280, 720) >>> 0;
  const info1 = validateSky3Frame(n1);
  assert.equal(info1.uploadStatic, true, `island ${isl} frame 1 must upload static mesh`);
  assert.equal(info1.drawStatic, true, `island ${isl} frame 1 must draw static mesh`);
  assert.ok(info1.staticOpaqueTris >= 1000, `island ${isl} expected rich 3D static geometry, got ${info1.staticOpaqueTris}`);
  assert.ok(info1.hudQuads >= 20, `island ${isl} expected live HUD quads, got ${info1.hudQuads}`);

  const n2 = ex.step_frame_3d(0.2, -0.6, 0.015, -0.005, 0, 0, 1280, 720) >>> 0;
  const info2 = validateSky3Frame(n2);
  assert.equal(info2.uploadStatic, false, `island ${isl} frame 2 must NOT re-upload static mesh`);
  assert.equal(info2.drawStatic, true, `island ${isl} frame 2 must keep drawing retained static mesh`);
  assert.ok(info2.bytes < info1.bytes * 0.4, `island ${isl} steady frame should be < 40% of upload frame (${info2.bytes} vs ${info1.bytes})`);
  islandSummaries.push({ island: isl, uploadBytes: info1.bytes, steadyBytes: info2.bytes, staticOpaqueTris: info1.staticOpaqueTris, dynamicOpaqueTris: info2.opaqueTris, hudQuads: info2.hudQuads });
}

// Reset to Duskfall and test building + combat actions + 300-frame benchmark.
assert.equal(ex.select_island(0) >>> 0, 0);
const initialBuilds = ex.build_count() >>> 0;

// Warmup 15 frames with jump, place, rotate, and mouse look.
for (let f = 0; f < 15; f++) {
  let acts = 0;
  if (f === 3) acts |= 1 << 0; // ACT_JUMP
  if (f === 6) acts |= 1 << 4; // ACT_PLACE
  if (f === 9) acts |= 1 << 5; // ACT_ROTATE
  const n = ex.step_frame_3d(0.35, -0.75, 0.012, 0.002, acts, 0, 1280, 720) >>> 0;
  validateSky3Frame(n);
}
assert.ok((ex.build_count() >>> 0) >= initialBuilds + 1, 'expected placed quick-build piece');

// Switch to combat mode and run the 300-frame timed benchmark.
let minMs = Infinity;
let maxMs = 0;
let lastFrame = null;
const tStart = performance.now();
for (let f = 0; f < benchFrames; f++) {
  let acts = 0;
  if (f === 0) acts |= 1 << 3; // ACT_BUILD_MODE toggle to combat
  if (f % 15 === 5) acts |= 1 << 9; // ACT_FIRE
  if (f % 60 === 10) acts |= 1 << 0; // ACT_JUMP
  const tf0 = performance.now();
  const n = ex.step_frame_3d(
    Math.sin(f * 0.05) * 0.7,
    -0.8,
    0.008,
    Math.cos(f * 0.04) * 0.003,
    acts,
    0,
    1280,
    720,
  ) >>> 0;
  const dt = performance.now() - tf0;
  if (dt < minMs) minMs = dt;
  if (dt > maxMs) maxMs = dt;
  if (f === benchFrames - 1) {
    lastFrame = validateSky3Frame(n);
  }
}
const totalMs = performance.now() - tStart;
const avgMs = totalMs / benchFrames;

console.log(
  JSON.stringify(
    {
      wasmPath,
      wasmBytes: bytes.length,
      imports: imports.length,
      fontAtlas: { width: atlasW, height: atlasH },
      benchFrames,
      totalMs: Number(totalMs.toFixed(2)),
      avgMsPerFrame: Number(avgMs.toFixed(3)),
      minMsPerFrame: Number(minMs.toFixed(3)),
      maxMsPerFrame: Number(maxMs.toFixed(3)),
      fpsEquivalent: Number((1000 / avgMs).toFixed(1)),
      island: ex.island_num() >>> 0,
      aliveCount: ex.alive_count() >>> 0,
      elims: ex.elims_count() >>> 0,
      builds: ex.build_count() >>> 0,
      lastFrame,
      islandSummaries,
    },
    null,
    2,
  ),
);
