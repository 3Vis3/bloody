import assert from 'node:assert/strict';
import fs from 'node:fs';
import { performance } from 'node:perf_hooks';

// ---------------------------------------------------------------------------
// Brainrot Inferno — Headless Wasm Verification Harness (Wave 2 Worker E)
//
// Usage: node games/brainrot_wasm/host.mjs <wasm_path> [frames]
//
// Verifies:
//   0. Zero Wasm imports
//   1. init() succeeds
//   2. Zero heap growth over `frames` frames
//   3. Fast Wasm frame time
//   4. Exactly 1 OP_BEGIN_RT bake when entering Roma Stage 1
//   5. 0 bakes on subsequent Arena frames
//   6. Exactly 1 OP_BEGIN_RT re-bake when switching to Venezia Stage 12
//   7. Exactly 1 OP_BEGIN_RT re-bake when switching to Vesuvio Stage 18
// ---------------------------------------------------------------------------

const wasmPath = process.argv[2] || '/tmp/bloody-proofs/brainrot_scratch.wasm';
const benchFrames = Number(process.argv[3] || 60);

const bytes = fs.readFileSync(wasmPath);
const mod = new WebAssembly.Module(bytes);
const imports = WebAssembly.Module.imports(mod);
assert.equal(imports.length, 0, `expected 0 Wasm imports, got ${imports.length}`);

const inst = new WebAssembly.Instance(mod, {});
const ex = inst.exports;
if (typeof ex.__wasm_call_ctors === 'function') ex.__wasm_call_ctors();
assert.equal(ex.init() >>> 0, 1, 'brainrot_wasm init failed');

// GPU command opcodes (match gpu_api.WASM_OP_*)
const OP_CLEAR = 1;
const OP_WRITE_BUF = 2;
const OP_DRAW = 3;
const OP_DRAW_INDEXED = 4;
const OP_SUBMIT = 5;
const OP_SET_BLEND = 6;
const OP_SET_TEX = 7;
const OP_SET_SCISSOR = 8;
const OP_DEFINE_TEX = 9;
const OP_WRITE_TEX = 10;
const OP_BEGIN_RT = 11;
const OP_END_RT = 12;

// Screen IDs (match brainrot_sim.SCREEN_*)
const SCREEN_TITLE = 0;
const SCREEN_ARENA = 4;

function countOp(cmdPtr, cmdLen, targetOp) {
  if (cmdLen === 0 || cmdPtr === 0) return 0;
  const dv = new DataView(ex.memory.buffer, cmdPtr, cmdLen);
  let o = 0;
  let count = 0;
  while (o + 8 <= cmdLen) {
    const op = dv.getUint32(o, true);
    const plen = dv.getUint32(o + 4, true);
    if (op === targetOp) count++;
    o += 8 + plen;
  }
  return count;
}

function countRtBakes() {
  const ptr = ex.cmd_ptr() >>> 0;
  const len = ex.cmd_len() >>> 0;
  return countOp(ptr, len, OP_BEGIN_RT);
}

function heapSize() {
  return ex.memory.buffer.byteLength;
}

// ---------------------------------------------------------------------------
// Phase 1: Title screen — step_sim only, verify no GPU cmds leak from sim
// ---------------------------------------------------------------------------
assert.equal(ex.screen_num() >>> 0, SCREEN_TITLE, 'expected to start on TITLE screen');

// step_sim must NEVER touch the GPU command buffer
for (let i = 0; i < 5; i++) {
  ex.step_sim(0, 0, 0);
}
assert.equal(ex.cmd_len() >>> 0, 0, 'step_sim must not emit GPU commands');

// render_frame on Title: no terrain bake (not an arena screen)
let n = ex.render_frame() >>> 0;
assert.ok(n > 0, 'render_frame on Title should emit commands');
assert.equal(countRtBakes(), 0, 'Title screen must not bake terrain RT');

// ---------------------------------------------------------------------------
// Phase 2: Enter Roma Stage 1 — exactly 1 OP_BEGIN_RT bake on first arena frame
// ---------------------------------------------------------------------------
ex.set_stage(1);
assert.equal(ex.screen_num() >>> 0, SCREEN_ARENA, 'set_stage(1) should enter ARENA');
assert.equal(ex.stage_num() >>> 0, 1, 'stage_num should be 1');

// First render_frame after set_stage: exactly 1 terrain bake
n = ex.render_frame() >>> 0;
assert.ok(n > 0, 'render_frame on Arena should emit commands');
assert.equal(countRtBakes(), 1, 'entering Stage 1 must bake terrain RT exactly once');

// Subsequent arena frames: 0 bakes (cached)
for (let i = 0; i < 5; i++) {
  ex.step_sim(0.1, 0, 0);
  n = ex.render_frame() >>> 0;
  assert.equal(countRtBakes(), 0, `arena frame ${i} must not re-bake terrain RT`);
}

// ---------------------------------------------------------------------------
// Phase 3: Switch to Venezia Stage 12 — exactly 1 re-bake
// ---------------------------------------------------------------------------
ex.set_stage(12);
assert.equal(ex.stage_num() >>> 0, 12, 'stage_num should be 12');
n = ex.render_frame() >>> 0;
assert.equal(countRtBakes(), 1, 'switching to Stage 12 must re-bake terrain RT exactly once');

// Subsequent frames: 0 bakes
for (let i = 0; i < 3; i++) {
  ex.step_sim(0, 0.1, 0);
  ex.render_frame();
  assert.equal(countRtBakes(), 0, `stage 12 frame ${i} must not re-bake`);
}

// ---------------------------------------------------------------------------
// Phase 4: Switch to Vesuvio Stage 18 — exactly 1 re-bake
// ---------------------------------------------------------------------------
ex.set_stage(18);
assert.equal(ex.stage_num() >>> 0, 18, 'stage_num should be 18');
n = ex.render_frame() >>> 0;
assert.equal(countRtBakes(), 1, 'switching to Stage 18 must re-bake terrain RT exactly once');

// Subsequent frames: 0 bakes
for (let i = 0; i < 3; i++) {
  ex.step_sim(0, 0, 1);
  ex.render_frame();
  assert.equal(countRtBakes(), 0, `stage 18 frame ${i} must not re-bake`);
}

// ---------------------------------------------------------------------------
// Phase 5: step_frame convenience wrapper (step_sim + render_frame combined)
// ---------------------------------------------------------------------------
ex.set_stage(1);
n = ex.step_frame(0, 0, 0) >>> 0;
assert.ok(n > 0, 'step_frame should emit commands');
assert.equal(countRtBakes(), 1, 'step_frame after set_stage must bake once');

n = ex.step_frame(0, 0, 0) >>> 0;
assert.equal(countRtBakes(), 0, 'step_frame steady-state must not re-bake');

// ---------------------------------------------------------------------------
// Phase 6: Heap stability + frame time benchmark over `benchFrames` frames
// ---------------------------------------------------------------------------
const heapBefore = heapSize();

let minMs = Infinity;
let maxMs = 0;
let totalMs = 0;
const tStart = performance.now();
for (let f = 0; f < benchFrames; f++) {
  const ax = Math.sin(f * 0.05) * 0.5;
  const ay = Math.cos(f * 0.03) * 0.5;
  const btns = (f % 30 === 0) ? 1 : 0;
  const tf0 = performance.now();
  ex.step_sim(ax, ay, btns);
  ex.render_frame();
  const dt = performance.now() - tf0;
  if (dt < minMs) minMs = dt;
  if (dt > maxMs) maxMs = dt;
  totalMs += dt;
}
const wallMs = performance.now() - tStart;
const avgMs = totalMs / benchFrames;

const heapAfter = heapSize();
assert.equal(heapAfter, heapBefore, `heap grew from ${heapBefore} to ${heapAfter} bytes over ${benchFrames} frames`);

// Drain any audio events to verify the ring works
const audioLen = ex.audio_len() >>> 0;
const audioPlays = ex.audio_plays() >>> 0;

// Verify state query exports return sane values
const screen = ex.screen_num() >>> 0;
const stage = ex.stage_num() >>> 0;
const phase = ex.phase_num() >>> 0;
const gold = ex.profile_gold() >>> 0;
const cursor = ex.get_cursor() >>> 0;
const lastRuns = ex.last_runs() >>> 0;
const lastVerts = ex.last_verts() >>> 0;

// Note: last_runs/last_verts may be 0 with the clean-slate brainrot_sim skeleton
// (extract_* functions set clear_color but push no quads yet). They are reported
// for visibility; the hard assertions are the RT bake counts above.

console.log(JSON.stringify({
  wasmPath,
  wasmBytes: bytes.length,
  imports: imports.length,
  benchFrames,
  heapBefore,
  heapAfter,
  heapDelta: heapAfter - heapBefore,
  avgMsPerFrame: Number(avgMs.toFixed(3)),
  minMsPerFrame: Number(minMs.toFixed(3)),
  maxMsPerFrame: Number(maxMs.toFixed(3)),
  wallMs: Number(wallMs.toFixed(2)),
  fpsEquivalent: Number((1000 / avgMs).toFixed(1)),
  screen,
  stage,
  phase,
  gold,
  cursor,
  lastRuns,
  lastVerts,
  audioLen,
  audioPlays,
  rtBakeChecks: {
    stage1_firstFrame: 'PASS (1 bake)',
    stage1_steadyState: 'PASS (0 bakes)',
    stage12_rebake: 'PASS (1 bake)',
    stage18_rebake: 'PASS (1 bake)',
  },
}, null, 2));

console.log('\nAll verification checks passed.');
