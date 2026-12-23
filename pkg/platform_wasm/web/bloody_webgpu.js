// Browser WebGPU Pull-ABI Executor for Bloody Engine (`Gpu.Wasm` -> `navigator.gpu`)
// Executes binary commands emitted into Wasm linear memory onto a real HTML5 <canvas>.

const OP_CLEAR = 1;
const OP_WRITE_BUF = 2;
const OP_DRAW = 3;
const OP_DRAW_INDEXED = 4;
const OP_SUBMIT = 5;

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

  let gpuVbuf = device.createBuffer({
    size: 65536,
    usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST,
  });

  function frame() {
    exp.step_frame();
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
