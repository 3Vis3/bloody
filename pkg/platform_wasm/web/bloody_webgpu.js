// Browser WebGPU Pull-ABI Executor + Gamepad API Bridge for Bloody Engine (`Gpu.Wasm` -> `navigator.gpu`)
// Executes binary commands emitted into Wasm linear memory onto an HTML5 <canvas>,
// polls up to 4 connected gamepads via `navigator.getGamepads()`, and drives dual-rumble haptics.

const OP_CLEAR = 1;
const OP_WRITE_BUF = 2;
const OP_DRAW = 3;
const OP_DRAW_INDEXED = 4;
const OP_SUBMIT = 5;

const PAD_SOUTH = 1 << 0;
const PAD_EAST = 1 << 1;
const PAD_WEST = 1 << 2;
const PAD_NORTH = 1 << 3;
const PAD_LB = 1 << 4;
const PAD_RB = 1 << 5;
const PAD_SELECT = 1 << 6;
const PAD_START = 1 << 7;
const PAD_LSTICK = 1 << 8;
const PAD_RSTICK = 1 << 9;
const PAD_DPAD_UP = 1 << 10;
const PAD_DPAD_DOWN = 1 << 11;
const PAD_DPAD_LEFT = 1 << 12;
const PAD_DPAD_RIGHT = 1 << 13;

const SHADER_2D_WGSL = `
struct VsIn {
  @location(0) pos: vec2<f32>,
  @location(1) uv: vec2<f32>,
  @location(2) color: vec4<f32>,
  @location(3) shape_flags: vec2<f32>,
}
struct VsOut {
  @builtin(position) clip: vec4<f32>,
  @location(0) uv: vec2<f32>,
  @location(1) color: vec4<f32>,
  @location(2) shape: f32,
}
@vertex fn vs_2d(v: VsIn) -> VsOut {
  var o: VsOut;
  o.clip = vec4<f32>(v.pos, 0.0, 1.0);
  o.uv = v.uv;
  o.color = v.color;
  o.shape = v.shape_flags.x;
  return o;
}
@fragment fn fs_2d(i: VsOut) -> @location(0) vec4<f32> {
  let p = i.uv * 2.0 - vec2<f32>(1.0, 1.0);
  let r = length(p);
  if (i.shape > 0.5 && i.shape < 1.5 && r > 1.0) { discard; }
  if (i.shape >= 1.5 && i.shape < 2.5 && (r > 1.0 || r < 0.6)) { discard; }
  if (i.shape >= 2.5 && i.shape < 3.5 && (abs(p.x) + abs(p.y)) > 1.0) { discard; }
  return i.color;
}
`;

function readBrowserGamepad(gp) {
  if (!gp || !gp.connected) {
    return { connected: 0, buttons: 0, lx: 0, ly: 0, rx: 0, ry: 0, lt: 0, rt: 0 };
  }
  const b = gp.buttons || [];
  const pressed = (idx) => !!(b[idx] && (b[idx].pressed || b[idx].value > 0.5));
  let mask = 0;
  if (pressed(0)) mask |= PAD_SOUTH;
  if (pressed(1)) mask |= PAD_EAST;
  if (pressed(2)) mask |= PAD_WEST;
  if (pressed(3)) mask |= PAD_NORTH;
  if (pressed(4)) mask |= PAD_LB;
  if (pressed(5)) mask |= PAD_RB;
  if (pressed(8)) mask |= PAD_SELECT;
  if (pressed(9)) mask |= PAD_START;
  if (pressed(10)) mask |= PAD_LSTICK;
  if (pressed(11)) mask |= PAD_RSTICK;
  if (pressed(12)) mask |= PAD_DPAD_UP;
  if (pressed(13)) mask |= PAD_DPAD_DOWN;
  if (pressed(14)) mask |= PAD_DPAD_LEFT;
  if (pressed(15)) mask |= PAD_DPAD_RIGHT;

  const ax = gp.axes || [];
  const dead = (v) => (Math.abs(v || 0) < 0.15 ? 0 : v);
  const lt = b[6] ? b[6].value : 0;
  const rt = b[7] ? b[7].value : 0;
  return {
    connected: 1,
    buttons: mask >>> 0,
    lx: dead(ax[0]),
    ly: dead(ax[1]),
    rx: dead(ax[2]),
    ry: dead(ax[3]),
    lt,
    rt,
  };
}

export async function mountBloodyWebGpu(canvas, wasmUrl) {
  if (!navigator.gpu) throw new Error("WebGPU not supported in this browser");
  const adapter = await navigator.gpu.requestAdapter();
  const device = await adapter.requestDevice();
  const ctx = canvas.getContext("webgpu");
  const format = navigator.gpu.getPreferredCanvasFormat();
  ctx.configure({ device, format, alphaMode: "opaque" });

  const module = device.createShaderModule({ code: SHADER_2D_WGSL });
  const pipeline = device.createRenderPipeline({
    layout: "auto",
    vertex: {
      module,
      entryPoint: "vs_2d",
      buffers: [{
        arrayStride: 40,
        attributes: [
          { shaderLocation: 0, offset: 0, format: "float32x2" },
          { shaderLocation: 1, offset: 8, format: "float32x2" },
          { shaderLocation: 2, offset: 16, format: "float32x4" },
          { shaderLocation: 3, offset: 32, format: "float32x2" },
        ],
      }],
    },
    fragment: { module, entryPoint: "fs_2d", targets: [{ format }] },
    primitive: { topology: "triangle-list" },
  });

  const resp = await fetch(wasmUrl);
  const { instance } = await WebAssembly.instantiate(await resp.arrayBuffer(), {});
  const exp = instance.exports;
  if (typeof exp.__wasm_call_ctors === "function") exp.__wasm_call_ctors();
  exp.init();

  const keysDown = new Set();
  window.addEventListener("keydown", (e) => keysDown.add(e.code));
  window.addEventListener("keyup", (e) => keysDown.delete(e.code));

  let gpuVbuf = device.createBuffer({
    size: 65536,
    usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST,
  });

  function pollInputAndRumble() {
    const pads = typeof navigator.getGamepads === "function" ? navigator.getGamepads() : [];
    let p0 = { connected: 0, buttons: 0, lx: 0, ly: 0, rx: 0, ry: 0, lt: 0, rt: 0 };

    for (let slot = 0; slot < 4; slot++) {
      const gp = pads[slot] || null;
      const st = readBrowserGamepad(gp);
      if (slot === 0) p0 = st;
      if (typeof exp.set_gamepad === "function") {
        exp.set_gamepad(slot, st.connected, st.buttons, st.lx, st.ly, st.rx, st.ry, st.lt, st.rt);
      }
      if (gp && gp.vibrationActuator && typeof exp.pop_rumble_ms === "function") {
        const ms = exp.pop_rumble_ms(slot) >>> 0;
        if (ms > 0) {
          const strong = typeof exp.rumble_low === "function" ? exp.rumble_low(slot) : 0.5;
          const weak = typeof exp.rumble_high === "function" ? exp.rumble_high(slot) : 0.5;
          gp.vibrationActuator.playEffect("dual-rumble", {
            startDelay: 0,
            duration: ms,
            strongMagnitude: Math.max(0, Math.min(1, strong)),
            weakMagnitude: Math.max(0, Math.min(1, weak)),
          }).catch(() => {});
        }
      }
    }

    let ax = (keysDown.has("KeyD") || keysDown.has("ArrowRight") ? 1 : 0)
      - (keysDown.has("KeyA") || keysDown.has("ArrowLeft") ? 1 : 0);
    let ay = (keysDown.has("KeyW") || keysDown.has("ArrowUp") ? 1 : 0)
      - (keysDown.has("KeyS") || keysDown.has("ArrowDown") ? 1 : 0);
    let btns = (keysDown.has("KeyJ") || keysDown.has("Space") ? 1 : 0)
      | (keysDown.has("ShiftLeft") || keysDown.has("KeyE") ? 2 : 0)
      | (keysDown.has("KeyK") || keysDown.has("KeyR") ? 4 : 0);

    if (p0.connected) {
      if (Math.abs(p0.lx) > 0.01) ax = p0.lx;
      if (Math.abs(p0.ly) > 0.01) ay = -p0.ly;
      if (p0.buttons & PAD_DPAD_LEFT) ax = -1;
      if (p0.buttons & PAD_DPAD_RIGHT) ax = 1;
      if (p0.buttons & PAD_DPAD_UP) ay = 1;
      if (p0.buttons & PAD_DPAD_DOWN) ay = -1;
      if ((p0.buttons & (PAD_SOUTH | PAD_WEST)) || p0.rt > 0.35) btns |= 1;
      if (p0.buttons & (PAD_EAST | PAD_RB)) btns |= 2;
      if (p0.buttons & (PAD_NORTH | PAD_LB)) btns |= 4;
    }
    return { ax, ay, btns };
  }

  function frame() {
    const { ax, ay, btns } = pollInputAndRumble();
    if (exp.step_frame.length >= 3) {
      exp.step_frame(ax, ay, btns);
    } else {
      exp.step_frame();
    }
    const ptr = exp.cmd_ptr() >>> 0;
    const len = exp.cmd_len() >>> 0;
    const dv = new DataView(exp.memory.buffer, ptr, len);
    const bytes = new Uint8Array(exp.memory.buffer, ptr, len);

    let clear = { r: 0.04, g: 0.06, b: 0.12, a: 1.0 };
    let vcount = 0;
    let off = 0;
    while (off < len) {
      const op = dv.getUint32(off, true);
      const plen = dv.getUint32(off + 4, true);
      off += 8;
      if (op === OP_CLEAR) {
        clear = {
          r: dv.getFloat32(off, true),
          g: dv.getFloat32(off + 4, true),
          b: dv.getFloat32(off + 8, true),
          a: dv.getFloat32(off + 12, true),
        };
      } else if (op === OP_WRITE_BUF) {
        const byteLen = dv.getUint32(off + 8, true);
        if (byteLen > gpuVbuf.size) {
          gpuVbuf.destroy();
          gpuVbuf = device.createBuffer({ size: byteLen * 2, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });
        }
        device.queue.writeBuffer(gpuVbuf, 0, bytes.subarray(off + 12, off + 12 + byteLen));
      } else if (op === OP_DRAW) {
        vcount = dv.getUint32(off, true);
      } else if (op === OP_SUBMIT) {
        const enc = device.createCommandEncoder();
        const pass = enc.beginRenderPass({
          colorAttachments: [{
            view: ctx.getCurrentTexture().createView(),
            loadOp: "clear",
            storeOp: "store",
            clearValue: clear,
          }],
        });
        if (vcount > 0) {
          pass.setPipeline(pipeline);
          pass.setVertexBuffer(0, gpuVbuf);
          pass.draw(vcount, 1, 0, 0);
        }
        pass.end();
        device.queue.submit([enc.finish()]);
      }
      off += plen;
    }
    requestAnimationFrame(frame);
  }
  requestAnimationFrame(frame);
  return { device, exp };
}
