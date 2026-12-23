import assert from 'node:assert/strict';
import fs from 'node:fs';

const wasmPath = process.argv[2] || '/tmp/bloody-proofs/skybreak.wasm';
const bytes = fs.readFileSync(wasmPath);
const mod = new WebAssembly.Module(bytes);
const imports = WebAssembly.Module.imports(mod);
assert.equal(imports.length, 0, `expected 0 Wasm imports, got ${imports.length}`);

const inst = new WebAssembly.Instance(mod, {});
const ex = inst.exports;
if (typeof ex.__wasm_call_ctors === 'function') ex.__wasm_call_ctors();
assert.equal(ex.init() >>> 0, 1, 'skybreak_wasm init failed');

const OP_CLEAR = 1, OP_WRITE_BUF = 2, OP_DRAW = 3, OP_DRAW_INDEXED = 4, OP_SUBMIT = 5;

let lastLen = 0;
for (let f = 0; f < 45; f++) {
  const buttons = (f === 10 ? 1 : 0) | (f === 20 ? 2 : 0) | (f === 30 ? 4 : 0);
  lastLen = ex.step_frame(0.5, -0.7, buttons) >>> 0;
}

const ptr = ex.cmd_ptr() >>> 0;
const len = ex.cmd_len() >>> 0;
assert.equal(len, lastLen);
assert.ok(ptr > 0 && len > 64);

const dv = new DataView(ex.memory.buffer, ptr, len);
let off = 0;
const ops = [];
let drawVerts = 0;
while (off < len) {
  const op = dv.getUint32(off, true);
  const plen = dv.getUint32(off + 4, true);
  off += 8;
  if (op === OP_CLEAR) {
    ops.push('CLEAR');
  } else if (op === OP_WRITE_BUF) {
    ops.push(`WRITE_BUF(${dv.getUint32(off + 8, true)})`);
  } else if (op === OP_DRAW) {
    const verts = dv.getUint32(off, true);
    drawVerts += verts;
    ops.push(`DRAW(${verts})`);
  } else if (op === OP_DRAW_INDEXED) {
    ops.push(`DRAW_INDEXED(${dv.getUint32(off, true)})`);
  } else if (op === OP_SUBMIT) {
    ops.push('SUBMIT');
  } else {
    throw new Error(`Unknown pull-ABI opcode ${op} at offset ${off - 8}`);
  }
  off += plen;
}
assert.equal(off, len, 'command framing mismatch');
assert.ok(drawVerts >= 300, `expected rich HUD+scene vertices, got ${drawVerts}`);
assert.ok((ex.build_count() >>> 0) >= 2, 'expected placed quick-build piece');

console.log(JSON.stringify({
  wasmPath,
  wasmBytes: bytes.length,
  imports: imports.length,
  framesStepped: 45,
  island: ex.island_num() >>> 0,
  builds: ex.build_count() >>> 0,
  lastFrameCommandBytes: len,
  drawVertices: drawVerts,
  ops,
}, null, 2));
