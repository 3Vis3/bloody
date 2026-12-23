import assert from 'node:assert/strict';
import fs from 'node:fs';
import { performance } from 'node:perf_hooks';

const wasmPath = process.argv[2] || '/tmp/bloody-proofs/brainrot_impl_d.wasm';
const benchFrames = Number(process.argv[3] || 120);
const bytes = fs.readFileSync(wasmPath);
const mod = new WebAssembly.Module(bytes);
const imports = WebAssembly.Module.imports(mod);
assert.equal(imports.length, 0, `expected 0 Wasm imports, got ${imports.length}`);

const inst = new WebAssembly.Instance(mod, {});
const ex = inst.exports;
if (typeof ex.__wasm_call_ctors === 'function') ex.__wasm_call_ctors();
assert.equal(ex.init() >>> 0, 1, 'brainrot_wasm init failed');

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
const SCREEN_BAR = 1;
const SCREEN_PACT = 2;
const SCREEN_JOURNEY = 3;
const SCREEN_ARENA = 4;
const SCREEN_UTENSILS = 5;
const SCREEN_SHOP = 6;
const SCREEN_BREAKFAST = 7;
const SCREEN_DIALOGUE = 8;
const SCREEN_PAUSE = 9;
const SCREEN_SETTINGS = 10;
const SCREEN_VICTORY = 11;
const SCREEN_DEFEAT = 12;

// UI Action IDs (match brainrot_sim.UI_ACT_*)
const UI_ACT_SOLO = 1;
const UI_ACT_OPEN_SCREEN = 3;
const UI_ACT_BACK = 4;
const UI_ACT_SELECT_UTENSIL = 6;
const UI_ACT_BUY_UPGRADE = 7;
const UI_ACT_SELECT_BREAKFAST = 9;
const UI_ACT_SELECT_PACT = 10;
const UI_ACT_DEPART = 11;
const UI_ACT_DIALOGUE_NEXT = 15;
const UI_ACT_DIALOGUE_SKIP = 16;
const UI_ACT_JOURNEY_PLAY = 14;
const UI_ACT_ARENA_PAUSE = 29;
const UI_ACT_PAUSE_RESUME = 24;
const UI_ACT_OPEN_PAUSE_SETTINGS = 31;

const screensVisited = new Set();
let storageDirtyBytes = 0;

function stepSync(ax, ay, btns) {
  const n = ex.step_frame(ax, ay, btns >>> 0) >>> 0;
  const dirty = ex.storage_take_dirty() >>> 0;
  if (dirty > 0) storageDirtyBytes += dirty;
  screensVisited.add(ex.screen_num() >>> 0);
  return n;
}

function countRtBakes(cmdPtr, cmdLen) {
  if (cmdLen === 0) return 0;
  const dv = new DataView(ex.memory.buffer, cmdPtr, cmdLen);
  let o = 0;
  let bakes = 0;
  while (o < cmdLen) {
    const op = dv.getUint32(o, true);
    const plen = dv.getUint32(o + 4, true);
    if (op === OP_BEGIN_RT) bakes++;
    o += 8 + plen;
  }
  return bakes;
}

// ---------------------------------------------------------------------------
// Flow test: Title -> Dialogue (Prologue) -> Bar Hub -> Shop -> Utensils ->
// Breakfast -> Journey Map -> Pact -> Arena combat
// ---------------------------------------------------------------------------

// 1. Title screen
assert.equal(ex.screen_num() >>> 0, SCREEN_TITLE, 'should start on title screen');
screensVisited.add(SCREEN_TITLE);
stepSync(0, 0, 0);

// 2. Dispatch SOLO -> prologue dialogue (first time)
let scr = ex.dispatch_action(UI_ACT_SOLO, 0) >>> 0;
assert.equal(scr, SCREEN_DIALOGUE, `expected dialogue after SOLO, got ${scr}`);
screensVisited.add(scr);

// Advance through all prologue lines
const sceneLen = 20; // safe upper bound; DIALOGUE_NEXT auto-returns at end
for (let i = 0; i < sceneLen; i++) {
  scr = ex.dispatch_action(UI_ACT_DIALOGUE_NEXT, 0) >>> 0;
  screensVisited.add(scr);
  if (scr !== SCREEN_DIALOGUE) break;
}
assert.equal(ex.screen_num() >>> 0, SCREEN_BAR, 'should be at bar after prologue');
screensVisited.add(SCREEN_BAR);

// Step a few frames at the bar
for (let i = 0; i < 5; i++) stepSync(0, 0, 0);

// 3. Open Shop and buy an upgrade (verify storage dirty + gold decrement)
const goldBefore = ex.profile_gold() >>> 0;
scr = ex.dispatch_action(UI_ACT_OPEN_SCREEN, SCREEN_SHOP) >>> 0;
assert.equal(scr, SCREEN_SHOP, `expected shop, got ${scr}`);
screensVisited.add(scr);
stepSync(0, 0, 0);

// Buy HP upgrade (param 0)
scr = ex.dispatch_action(UI_ACT_BUY_UPGRADE, 0) >>> 0;
screensVisited.add(scr);
const goldAfter = ex.profile_gold() >>> 0;
assert.ok(goldAfter < goldBefore, `expected gold to decrease: ${goldBefore} -> ${goldAfter}`);

// Step to flush profile_dirty -> storage
stepSync(0, 0, 0);
const dirtyAfterBuy = ex.storage_take_dirty() >>> 0;
// storage_take_dirty was already called inside stepSync; check via direct call
// Actually stepSync already drains it. Verify storageDirtyBytes accumulated.
assert.ok(storageDirtyBytes > 0, 'expected storage dirty bytes after shop purchase');

// Back to bar
scr = ex.dispatch_action(UI_ACT_BACK, 0) >>> 0;
screensVisited.add(scr);

// 4. Utensils screen: select a different utensil
scr = ex.dispatch_action(UI_ACT_OPEN_SCREEN, SCREEN_UTENSILS) >>> 0;
assert.equal(scr, SCREEN_UTENSILS, `expected utensils, got ${scr}`);
screensVisited.add(scr);
stepSync(0, 0, 0);
scr = ex.dispatch_action(UI_ACT_SELECT_UTENSIL, 1) >>> 0; // Cucchiaio
screensVisited.add(scr);
stepSync(0, 0, 0);
scr = ex.dispatch_action(UI_ACT_BACK, 0) >>> 0;
screensVisited.add(scr);

// 5. Breakfast screen: select breakfast
scr = ex.dispatch_action(UI_ACT_OPEN_SCREEN, SCREEN_BREAKFAST) >>> 0;
assert.equal(scr, SCREEN_BREAKFAST, `expected breakfast, got ${scr}`);
screensVisited.add(scr);
stepSync(0, 0, 0);
scr = ex.dispatch_action(UI_ACT_SELECT_BREAKFAST, 1) >>> 0; // Cornetto
screensVisited.add(scr);
stepSync(0, 0, 0);
scr = ex.dispatch_action(UI_ACT_BACK, 0) >>> 0;
screensVisited.add(scr);

// 6. Journey Map -> select stage -> play
scr = ex.dispatch_action(UI_ACT_OPEN_SCREEN, SCREEN_JOURNEY) >>> 0;
assert.equal(scr, SCREEN_JOURNEY, `expected journey, got ${scr}`);
screensVisited.add(scr);
stepSync(0, 0, 0);
// UI_ACT_JOURNEY_STAGE = 13, param = stage
scr = ex.dispatch_action(13, 1) >>> 0; // select stage 1
screensVisited.add(scr);
stepSync(0, 0, 0);
scr = ex.dispatch_action(UI_ACT_JOURNEY_PLAY, 0) >>> 0;
assert.equal(scr, SCREEN_ARENA, `expected arena after journey play, got ${scr}`);
screensVisited.add(scr);

// 7. Arena warm-up: 10 frames, assert EXACTLY 1 terrain RT bake
let warmupRtBakes = 0;
for (let w = 0; w < 10; w++) {
  const n = stepSync(0.5, 0.25, w % 4 === 0 ? 1 : 0);
  const p = ex.cmd_ptr() >>> 0;
  warmupRtBakes += countRtBakes(p, n);
}
assert.equal(warmupRtBakes, 1, `expected exactly 1 terrain RT bake during warm-up, got ${warmupRtBakes}`);

// 8. Benchmark active arena combat frames
const memBefore = ex.memory.buffer.byteLength;
const frameTimes = new Float64Array(benchFrames);
let lastLen = 0;
let audioEventFrames = 0;

for (let f = 0; f < benchFrames; f++) {
  const buttons = (f % 10 === 0 ? 1 : 0) | (f % 60 === 15 ? 2 : 0) | (f % 90 === 25 ? 4 : 0);
  const t0 = performance.now();
  lastLen = ex.step_frame(0.7, 0.25, buttons) >>> 0;
  frameTimes[f] = performance.now() - t0;
  if ((ex.audio_len() >>> 0) > 0) audioEventFrames++;
  const dirty = ex.storage_take_dirty() >>> 0;
  if (dirty > 0) storageDirtyBytes += dirty;
  screensVisited.add(ex.screen_num() >>> 0);
}

const memAfter = ex.memory.buffer.byteLength;
assert.equal(memAfter - memBefore, 0, `expected memDeltaBytes === 0, got ${memAfter - memBefore}`);

const ptr = ex.cmd_ptr() >>> 0;
const len = ex.cmd_len() >>> 0;
assert.equal(len, lastLen);
assert.ok(ptr > 0 && len > 64);

const dv = new DataView(ex.memory.buffer, ptr, len);
let off = 0;
let drawVerts = 0;
let drawCalls = 0;
let texSwitches = 0;
let blendSwitches = 0;
let writeBufBytes = 0;
let hasClear = false;
let hasSubmit = false;

while (off < len) {
  const op = dv.getUint32(off, true);
  const plen = dv.getUint32(off + 4, true);
  off += 8;
  if (op === OP_CLEAR) {
    hasClear = true;
  } else if (op === OP_WRITE_BUF) {
    writeBufBytes += dv.getUint32(off + 8, true);
  } else if (op === OP_DRAW) {
    drawVerts += dv.getUint32(off, true);
    drawCalls++;
  } else if (op === OP_DRAW_INDEXED) {
    drawCalls++;
  } else if (op === OP_SET_BLEND) {
    blendSwitches++;
  } else if (op === OP_SET_TEX) {
    texSwitches++;
  } else if (op === OP_SET_SCISSOR || op === OP_DEFINE_TEX || op === OP_WRITE_TEX || op === OP_BEGIN_RT || op === OP_END_RT) {
    // valid pull-ABI opcodes
  } else if (op === OP_SUBMIT) {
    hasSubmit = true;
  } else {
    throw new Error(`Unknown pull-ABI opcode ${op} at offset ${off - 8}`);
  }
  off += plen;
}
assert.equal(off, len, 'command framing mismatch');
assert.ok(hasClear && hasSubmit, 'missing CLEAR or SUBMIT');
assert.ok(drawVerts >= 180, `expected >= 180 draw vertices, got ${drawVerts}`);
assert.ok(drawCalls <= 45, `expected <= 45 batched draw runs, got ${drawCalls}`);
assert.ok(audioEventFrames > 0, 'expected Audio.Wasm events during active combat');

// 9. Pause & Settings transitions
scr = ex.dispatch_action(UI_ACT_ARENA_PAUSE, 0) >>> 0;
assert.equal(scr, SCREEN_PAUSE, `expected pause screen, got ${scr}`);
screensVisited.add(scr);
stepSync(0, 0, 0);

scr = ex.dispatch_action(UI_ACT_OPEN_PAUSE_SETTINGS, 0) >>> 0;
assert.equal(scr, SCREEN_SETTINGS, `expected settings screen, got ${scr}`);
screensVisited.add(scr);
stepSync(0, 0, 0);

scr = ex.dispatch_action(UI_ACT_BACK, 0) >>> 0;
screensVisited.add(scr);

scr = ex.dispatch_action(UI_ACT_PAUSE_RESUME, 0) >>> 0;
assert.equal(scr, SCREEN_ARENA, `expected arena after resume, got ${scr}`);
screensVisited.add(scr);
stepSync(0, 0, 0);

// Compute timing stats
const sorted = Array.from(frameTimes).sort((a, b) => a - b);
const sum = sorted.reduce((a, b) => a + b, 0);
const avgMs = sum / benchFrames;
const p95Ms = sorted[Math.min(benchFrames - 1, Math.floor(benchFrames * 0.95))];

console.log(JSON.stringify({
  wasmPath,
  wasmBytes: bytes.length,
  imports: imports.length,
  benchFrames,
  screensVisited: [...screensVisited].sort((a, b) => a - b),
  storageDirtyBytes,
  avgMsPerFrame: Number(avgMs.toFixed(4)),
  p95MsPerFrame: Number(p95Ms.toFixed(4)),
  drawRuns: drawCalls,
  drawVertices: drawVerts,
  lastRunsExport: ex.last_runs() >>> 0,
  texSwitches,
  blendSwitches,
  writeBufBytes,
  lastFrameCommandBytes: len,
  audioPlays: ex.audio_plays() >>> 0,
  audioEventFrames,
  memBytes: memAfter,
  memDeltaBytes: memAfter - memBefore,
  finalScreen: ex.screen_num() >>> 0,
  finalStage: ex.stage_num() >>> 0,
  finalPhase: ex.phase_num() >>> 0,
  finalGold: ex.profile_gold() >>> 0,
}, null, 2));
