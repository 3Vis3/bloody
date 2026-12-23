import assert from 'node:assert/strict';
import fs from 'node:fs';

const wasmPath = process.argv[2] || '/tmp/bloody-proofs/brainrot.wasm';
const bytes = fs.readFileSync(wasmPath);
const mod = new WebAssembly.Module(bytes);
const imports = WebAssembly.Module.imports(mod);
assert.equal(imports.length, 0, `expected 0 Wasm imports, got ${imports.length}`);

const inst = new WebAssembly.Instance(mod, {});
const ex = inst.exports;
if (typeof ex.__wasm_call_ctors === 'function') ex.__wasm_call_ctors();
assert.equal(ex.init() >>> 0, 1, 'brainrot_wasm init failed');

const OP_CLEAR = 1, OP_WRITE_BUF = 2, OP_DRAW = 3, OP_DRAW_INDEXED = 4, OP_SUBMIT = 5;

let lastLen = 0;
for (let f = 0; f < 45; f++) {
  const buttons = (f % 10 === 0 ? 1 : 0) | (f === 15 ? 2 : 0) | (f === 25 ? 4 : 0);
  lastLen = ex.step_frame(0.7, 0.25, buttons) >>> 0;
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
assert.ok(drawVerts >= 600, `expected rich isometric vertices, got ${drawVerts}`);

console.log(JSON.stringify({
  wasmPath,
  wasmBytes: bytes.length,
  imports: imports.length,
  framesStepped: 45,
  stage: ex.stage_num() >>> 0,
  lastFrameCommandBytes: len,
  drawVertices: drawVerts,
  ops,
}, null, 2));
