// Bloody Web2D: Pull-ABI command stream executor for Gpu.Wasm.
// Tries WebGPU first, falls back to WebGL2. Zero per-frame JS allocations.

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

const BLEND_ALPHA = 0;
const BLEND_ADDITIVE = 1;
const BLEND_PREMULTIPLIED = 2;

const VERT_STRIDE = 40; // pos(2) + uv(2) + color(4) + shape_flags(2) = 10 floats

// ---------------------------------------------------------------------------
// Procedural textures
// ---------------------------------------------------------------------------

export function createProceduralTextures() {
  const textures = new Map();

  // Slot 0: 2x2 white
  {
    const data = new Uint8Array(2 * 2 * 4);
    for (let i = 0; i < 4; i++) {
      data[i * 4] = 255; data[i * 4 + 1] = 255; data[i * 4 + 2] = 255; data[i * 4 + 3] = 255;
    }
    textures.set(0, { width: 2, height: 2, data });
  }

  // Slot 1: 64x64 checker
  {
    const size = 64, cell = 8;
    const data = new Uint8Array(size * size * 4);
    for (let y = 0; y < size; y++) {
      for (let x = 0; x < size; x++) {
        const on = ((x / cell) | 0) % 2 === ((y / cell) | 0) % 2;
        const v = on ? 200 : 60;
        const o = (y * size + x) * 4;
        data[o] = v; data[o + 1] = v; data[o + 2] = v; data[o + 3] = 255;
      }
    }
    textures.set(1, { width: size, height: size, data });
  }

  // Slot 5: 64x64 radial glow with center alpha 0.875, smooth falloff
  {
    const size = 64;
    const data = new Uint8Array(size * size * 4);
    const cx = (size - 1) / 2, cy = (size - 1) / 2;
    const maxR = size / 2;
    for (let y = 0; y < size; y++) {
      for (let x = 0; x < size; x++) {
        const dx = x - cx, dy = y - cy;
        const r = Math.sqrt(dx * dx + dy * dy) / maxR;
        const t = Math.max(0, Math.min(1, r));
        const falloff = 1 - t * t * (3 - 2 * t); // smoothstep
        const a = Math.round(0.875 * falloff * 255);
        const o = (y * size + x) * 4;
        data[o] = 255; data[o + 1] = 255; data[o + 2] = 255; data[o + 3] = a;
      }
    }
    textures.set(5, { width: size, height: size, data });
  }

  return textures;
}

// ---------------------------------------------------------------------------
// Shader source (shared between WebGPU WGSL and WebGL2 GLSL)
// ---------------------------------------------------------------------------

const WGSL_SHADER = `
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
  @location(3) param: f32,
}
@vertex fn vs_2d(v: VsIn) -> VsOut {
  var o: VsOut;
  o.clip = vec4<f32>(v.pos, 0.0, 1.0);
  o.uv = v.uv;
  o.color = v.color;
  o.shape = v.shape_flags.x;
  o.param = v.shape_flags.y;
  return o;
}
@fragment fn fs_2d(i: VsOut) -> @location(0) vec4<f32> {
  let p = i.uv * 2.0 - vec2<f32>(1.0, 1.0);
  let r = length(p);
  var alpha = i.color.a;
  if (i.shape > 0.5 && i.shape < 1.5) {
    let mask = 1.0 - smoothstep(0.92, 1.0, r);
    if (mask <= 0.01) { discard; }
    alpha = alpha * mask;
    return vec4<f32>(i.color.rgb, alpha);
  } else if (i.shape >= 1.5 && i.shape < 2.5) {
    let th = select(i.param, 0.34, i.param <= 0.001);
    let inner_r = clamp(0.96 - th, 0.05, 0.94);
    let aa = min(0.04, th * 0.35);
    let outer = 1.0 - smoothstep(0.96 - aa, 1.0, r);
    let inner = smoothstep(inner_r - aa, inner_r + aa, r);
    let mask = outer * inner;
    if (mask <= 0.01) { discard; }
    alpha = alpha * mask;
    return vec4<f32>(i.color.rgb, alpha);
  } else if (i.shape >= 2.5 && i.shape < 3.5) {
    let d = abs(p.x) + abs(p.y);
    let mask = 1.0 - smoothstep(0.92, 1.0, d);
    if (mask <= 0.01) { discard; }
    alpha = alpha * mask;
    return vec4<f32>(i.color.rgb, alpha);
  } else if (i.shape >= 4.5 && i.shape < 5.5) {
    let th = select(i.param, 0.06, i.param <= 0.001);
    let inner_r = clamp(0.96 - th, 0.05, 0.94);
    let aa = min(0.04, th * 0.35);
    let outer = 1.0 - smoothstep(0.96 - aa, 1.0, r);
    let inner = smoothstep(inner_r - aa, inner_r + aa, r);
    let ang = atan2(p.y, p.x);
    let dash = step(0.0, sin(ang * 14.0));
    let mask = outer * inner * dash;
    if (mask <= 0.01) { discard; }
    alpha = alpha * mask;
    return vec4<f32>(i.color.rgb, alpha);
  } else if (i.shape >= 3.5 && i.shape < 4.5) {
    let c = i.color;
    if (c.a <= 0.01) { discard; }
    return c;
  } else if (i.shape >= 5.5 && i.shape < 6.5) {
    // Conic cooldown pie sweep: param = progress 0..1
    let ang = atan2(p.y, p.x);
    let normalized = (ang + 3.14159265) / 6.2831853;
    if (normalized > i.param) { discard; }
    let mask = 1.0 - smoothstep(0.92, 1.0, r);
    if (mask <= 0.01) { discard; }
    alpha = alpha * mask;
    return vec4<f32>(i.color.rgb, alpha);
  }
  return vec4<f32>(i.color.rgb, alpha);
}
`;

const GLSL_VERT = `#version 300 es
layout(location=0) in vec2 a_pos;
layout(location=1) in vec2 a_uv;
layout(location=2) in vec4 a_color;
layout(location=3) in vec2 a_shape_flags;
out vec2 v_uv;
out vec4 v_color;
out float v_shape;
out float v_param;
void main() {
  gl_Position = vec4(a_pos, 0.0, 1.0);
  v_uv = a_uv;
  v_color = a_color;
  v_shape = a_shape_flags.x;
  v_param = a_shape_flags.y;
}`;

const GLSL_FRAG = `#version 300 es
precision highp float;
in vec2 v_uv;
in vec4 v_color;
in float v_shape;
in float v_param;
uniform sampler2D u_tex;
out vec4 outColor;
void main() {
  vec2 p = v_uv * 2.0 - vec2(1.0, 1.0);
  float r = length(p);
  float alpha = v_color.a;
  if (v_shape > 0.5 && v_shape < 1.5) {
    float mask = 1.0 - smoothstep(0.92, 1.0, r);
    if (mask <= 0.01) discard;
    alpha *= mask;
    outColor = vec4(v_color.rgb, alpha);
    return;
  } else if (v_shape >= 1.5 && v_shape < 2.5) {
    float th = v_param <= 0.001 ? 0.34 : v_param;
    float inner_r = clamp(0.96 - th, 0.05, 0.94);
    float aa = min(0.04, th * 0.35);
    float outer = 1.0 - smoothstep(0.96 - aa, 1.0, r);
    float inner = smoothstep(inner_r - aa, inner_r + aa, r);
    float mask = outer * inner;
    if (mask <= 0.01) discard;
    alpha *= mask;
    outColor = vec4(v_color.rgb, alpha);
    return;
  } else if (v_shape >= 2.5 && v_shape < 3.5) {
    float d = abs(p.x) + abs(p.y);
    float mask = 1.0 - smoothstep(0.92, 1.0, d);
    if (mask <= 0.01) discard;
    alpha *= mask;
    outColor = vec4(v_color.rgb, alpha);
    return;
  } else if (v_shape >= 4.5 && v_shape < 5.5) {
    float th = v_param <= 0.001 ? 0.06 : v_param;
    float inner_r = clamp(0.96 - th, 0.05, 0.94);
    float aa = min(0.04, th * 0.35);
    float outer = 1.0 - smoothstep(0.96 - aa, 1.0, r);
    float inner = smoothstep(inner_r - aa, inner_r + aa, r);
    float ang = atan(p.y, p.x);
    float dash = step(0.0, sin(ang * 14.0));
    float mask = outer * inner * dash;
    if (mask <= 0.01) discard;
    alpha *= mask;
    outColor = vec4(v_color.rgb, alpha);
    return;
  } else if (v_shape >= 3.5 && v_shape < 4.5) {
    vec4 texel = texture(u_tex, v_uv);
    vec4 c = texel * v_color;
    if (c.a <= 0.01) discard;
    outColor = c;
    return;
  } else if (v_shape >= 5.5 && v_shape < 6.5) {
    float ang = atan(p.y, p.x);
    float normalized = (ang + 3.14159265) / 6.2831853;
    if (normalized > v_param) discard;
    float mask = 1.0 - smoothstep(0.92, 1.0, r);
    if (mask <= 0.01) discard;
    alpha *= mask;
    outColor = vec4(v_color.rgb, alpha);
    return;
  }
  vec4 texel = texture(u_tex, v_uv);
  outColor = vec4(v_color.rgb * texel.rgb, alpha * texel.a);
}`;

// ---------------------------------------------------------------------------
// WebGL2 backend
// ---------------------------------------------------------------------------

function createWebGL2Backend(canvas, textureMap) {
  const gl = canvas.getContext("webgl2", { alpha: false, antialias: false });
  if (!gl) return null;

  function compileShader(type, src) {
    const sh = gl.createShader(type);
    gl.shaderSource(sh, src);
    gl.compileShader(sh);
    if (!gl.getShaderParameter(sh, gl.COMPILE_STATUS)) {
      throw new Error("Shader compile: " + gl.getShaderInfoLog(sh));
    }
    return sh;
  }

  const vs = compileShader(gl.VERTEX_SHADER, GLSL_VERT);
  const fs = compileShader(gl.FRAGMENT_SHADER, GLSL_FRAG);
  const prog = gl.createProgram();
  gl.attachShader(prog, vs);
  gl.attachShader(prog, fs);
  gl.linkProgram(prog);
  if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) {
    throw new Error("Program link: " + gl.getProgramInfoLog(prog));
  }

  const vao = gl.createVertexArray();
  const vbo = gl.createBuffer();
  let vboCapacity = 0;

  gl.bindVertexArray(vao);
  gl.bindBuffer(gl.ARRAY_BUFFER, vbo);
  const stride = VERT_STRIDE;
  gl.enableVertexAttribArray(0);
  gl.vertexAttribPointer(0, 2, gl.FLOAT, false, stride, 0);
  gl.enableVertexAttribArray(1);
  gl.vertexAttribPointer(1, 2, gl.FLOAT, false, stride, 8);
  gl.enableVertexAttribArray(2);
  gl.vertexAttribPointer(2, 4, gl.FLOAT, false, stride, 16);
  gl.enableVertexAttribArray(3);
  gl.vertexAttribPointer(3, 2, gl.FLOAT, false, stride, 32);
  gl.bindVertexArray(null);

  const uTexLoc = gl.getUniformLocation(prog, "u_tex");

  // Texture cache: tex_id -> WebGLTexture
  const glTextures = new Map();
  const whiteTex = gl.createTexture();
  gl.bindTexture(gl.TEXTURE_2D, whiteTex);
  gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, 2, 2, 0, gl.RGBA, gl.UNSIGNED_BYTE,
    new Uint8Array([255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255]));
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
  glTextures.set(0, whiteTex);

  function uploadTexture(id, source) {
    let tex = glTextures.get(id);
    if (!tex) {
      tex = gl.createTexture();
      glTextures.set(id, tex);
    }
    gl.bindTexture(gl.TEXTURE_2D, tex);
    if (source.data) {
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, source.width, source.height, 0, gl.RGBA, gl.UNSIGNED_BYTE, source.data);
    } else if (source instanceof ImageBitmap || source instanceof HTMLCanvasElement || source instanceof HTMLImageElement) {
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, source);
    }
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
  }

  // Pre-upload procedural textures
  for (const [id, src] of textureMap) {
    uploadTexture(id, src);
  }

  let curBlend = -1;
  let curTex = -1;

  function applyBlend(mode) {
    if (mode === curBlend) return;
    curBlend = mode;
    if (mode === BLEND_ADDITIVE) {
      gl.enable(gl.BLEND);
      gl.blendFunc(gl.SRC_ALPHA, gl.ONE);
    } else if (mode === BLEND_PREMULTIPLIED) {
      gl.enable(gl.BLEND);
      gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
    } else {
      gl.enable(gl.BLEND);
      gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);
    }
  }

  function applyTexture(id) {
    if (id === curTex) return;
    curTex = id;
    const tex = glTextures.get(id) || whiteTex;
    gl.activeTexture(gl.TEXTURE0);
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.uniform1i(uTexLoc, 0);
  }

  return {
    kind: "webgl2",
    gl,
    setTexture(id, source) { uploadTexture(id, source); },
    beginFrame(clearR, clearG, clearB, clearA) {
      gl.viewport(0, 0, canvas.width, canvas.height);
      gl.clearColor(clearR, clearG, clearB, clearA);
      gl.clear(gl.COLOR_BUFFER_BIT);
      gl.useProgram(prog);
      gl.bindVertexArray(vao);
      curBlend = -1;
      curTex = -1;
    },
    writeVertices(bytes, byteLen) {
      if (byteLen > vboCapacity) {
        vboCapacity = Math.max(byteLen * 2, 65536);
        gl.bindBuffer(gl.ARRAY_BUFFER, vbo);
        gl.bufferData(gl.ARRAY_BUFFER, vboCapacity, gl.DYNAMIC_DRAW);
      }
      gl.bindBuffer(gl.ARRAY_BUFFER, vbo);
      gl.bufferSubData(gl.ARRAY_BUFFER, 0, bytes.subarray(0, byteLen));
    },
    setBlend(mode) { applyBlend(mode); },
    setTexture(id) { applyTexture(id); },
    setScissor(x, y, w, h) {
      gl.enable(gl.SCISSOR_TEST);
      gl.scissor(x, canvas.height - y - h, w, h);
    },
    clearScissor() { gl.disable(gl.SCISSOR_TEST); },
    draw(vertCount, firstVert) {
      gl.drawArrays(gl.TRIANGLES, firstVert, vertCount);
    },
    endFrame() {
      gl.bindVertexArray(null);
    },
  };
}

// ---------------------------------------------------------------------------
// WebGPU backend
// ---------------------------------------------------------------------------

async function createWebGPUBackend(canvas, textureMap) {
  if (!navigator.gpu) return null;
  const adapter = await navigator.gpu.requestAdapter();
  if (!adapter) return null;
  const device = await adapter.requestDevice();
  const ctx = canvas.getContext("webgpu");
  if (!ctx) return null;
  const format = navigator.gpu.getPreferredCanvasFormat();
  ctx.configure({ device, format, alphaMode: "opaque" });

  const module = device.createShaderModule({ code: WGSL_SHADER });

  function makePipeline(blendMode) {
    let blend;
    if (blendMode === BLEND_ADDITIVE) {
      blend = { color: { srcFactor: "src-alpha", dstFactor: "one" }, alpha: { srcFactor: "one", dstFactor: "one" } };
    } else if (blendMode === BLEND_PREMULTIPLIED) {
      blend = { color: { srcFactor: "one", dstFactor: "one-minus-src-alpha" }, alpha: { srcFactor: "one", dstFactor: "one-minus-src-alpha" } };
    } else {
      blend = { color: { srcFactor: "src-alpha", dstFactor: "one-minus-src-alpha" }, alpha: { srcFactor: "one", dstFactor: "one-minus-src-alpha" } };
    }
    return device.createRenderPipeline({
      layout: "auto",
      vertex: {
        module,
        entryPoint: "vs_2d",
        buffers: [{
          arrayStride: VERT_STRIDE,
          attributes: [
            { shaderLocation: 0, offset: 0, format: "float32x2" },
            { shaderLocation: 1, offset: 8, format: "float32x2" },
            { shaderLocation: 2, offset: 16, format: "float32x4" },
            { shaderLocation: 3, offset: 32, format: "float32x2" },
          ],
        }],
      },
      fragment: { module, entryPoint: "fs_2d", targets: [{ format, blend }] },
      primitive: { topology: "triangle-list" },
    });
  }

  const pipeAlpha = makePipeline(BLEND_ALPHA);
  const pipeAdd = makePipeline(BLEND_ADDITIVE);
  const pipePremul = makePipeline(BLEND_PREMULTIPLIED);

  const sampler = device.createSampler({ magFilter: "linear", minFilter: "linear" });

  // Texture cache
  const gpuTextures = new Map();
  const bindGroups = new Map();

  function uploadTexture(id, source) {
    let tex = gpuTextures.get(id);
    const width = source.width || source.displayWidth || 2;
    const height = source.height || source.displayHeight || 2;
    if (!tex) {
      tex = device.createTexture({
        size: [width, height],
        format: "rgba8unorm",
        usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST | GPUTextureUsage.RENDER_ATTACHMENT,
      });
      gpuTextures.set(id, tex);
      const bg = device.createBindGroup({
        layout: pipeAlpha.getBindGroupLayout(0),
        entries: [
          { binding: 0, resource: tex.createView() },
          { binding: 1, resource: sampler },
        ],
      });
      bindGroups.set(id, bg);
    }
    if (source.data) {
      device.queue.writeTexture(
        { texture: tex },
        source.data,
        { bytesPerRow: width * 4, rowsPerImage: height },
        [width, height],
      );
    } else if (source instanceof ImageBitmap || source instanceof HTMLCanvasElement) {
      device.queue.copyExternalImageToTexture(
        { source },
        { texture: tex },
        [width, height],
      );
    }
  }

  // White 2x2 fallback
  uploadTexture(0, { width: 2, height: 2, data: new Uint8Array([255,255,255,255, 255,255,255,255, 255,255,255,255, 255,255,255,255]) });
  for (const [id, src] of textureMap) {
    uploadTexture(id, src);
  }

  let vbuf = device.createBuffer({ size: 65536, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });
  let vbufCapacity = 65536;

  // Reusable command encoder state
  let clearValue = { r: 0, g: 0, b: 0, a: 1 };
  const pendingDraws = [];

  return {
    kind: "webgpu",
    device,
    setTexture(id, source) { uploadTexture(id, source); },
    beginFrame(r, g, b, a) {
      clearValue.r = r; clearValue.g = g; clearValue.b = b; clearValue.a = a;
      pendingDraws.length = 0;
    },
    writeVertices(bytes, byteLen) {
      if (byteLen > vbufCapacity) {
        vbuf.destroy();
        vbufCapacity = Math.max(byteLen * 2, 65536);
        vbuf = device.createBuffer({ size: vbufCapacity, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });
      }
      device.queue.writeBuffer(vbuf, 0, bytes.buffer, bytes.byteOffset, byteLen);
    },
    setBlend(mode) {
      pendingDraws.push({ pipe: mode === BLEND_ADDITIVE ? pipeAdd : mode === BLEND_PREMULTIPLIED ? pipePremul : pipeAlpha, tex: -1, scissor: null, draws: [] });
    },
    setTexture(id) {
      if (pendingDraws.length === 0) {
        pendingDraws.push({ pipe: pipeAlpha, tex: -1, scissor: null, draws: [] });
      }
      pendingDraws[pendingDraws.length - 1].tex = id;
    },
    setScissor(x, y, w, h) {
      if (pendingDraws.length === 0) {
        pendingDraws.push({ pipe: pipeAlpha, tex: -1, scissor: null, draws: [] });
      }
      pendingDraws[pendingDraws.length - 1].scissor = { x, y, w, h };
    },
    clearScissor() {},
    draw(vertCount, firstVert) {
      if (pendingDraws.length === 0) {
        pendingDraws.push({ pipe: pipeAlpha, tex: -1, scissor: null, draws: [] });
      }
      pendingDraws[pendingDraws.length - 1].draws.push({ vertCount, firstVert });
    },
    endFrame() {
      const enc = device.createCommandEncoder();
      const pass = enc.beginRenderPass({
        colorAttachments: [{
          view: ctx.getCurrentTexture().createView(),
          loadOp: "clear",
          storeOp: "store",
          clearValue,
        }],
      });
      pass.setVertexBuffer(0, vbuf);
      for (const batch of pendingDraws) {
        pass.setPipeline(batch.pipe);
        if (batch.tex >= 0) {
          const bg = bindGroups.get(batch.tex) || bindGroups.get(0);
          if (bg) pass.setBindGroup(0, bg);
        } else {
          const bg = bindGroups.get(0);
          if (bg) pass.setBindGroup(0, bg);
        }
        if (batch.scissor) {
          pass.setScissorRect(batch.scissor.x, batch.scissor.y, batch.scissor.w, batch.scissor.h);
        }
        for (const d of batch.draws) {
          pass.draw(d.vertCount, 1, d.firstVert, 0);
        }
      }
      pass.end();
      device.queue.submit([enc.finish()]);
    },
  };
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

export async function createBloodyWeb2D(canvas, textureMap) {
  let backend = null;
  try {
    backend = await createWebGPUBackend(canvas, textureMap || new Map());
  } catch (e) {
    backend = null;
  }
  if (!backend) {
    backend = createWebGL2Backend(canvas, textureMap || new Map());
  }
  if (!backend) {
    throw new Error("Neither WebGPU nor WebGL2 available");
  }

  // Cached views over Wasm memory (recreated only when buffer changes)
  let cachedBuffer = null;
  let cachedDV = null;
  let cachedU8 = null;

  function ensureViews(memory) {
    if (memory.buffer !== cachedBuffer) {
      cachedBuffer = memory.buffer;
      cachedDV = new DataView(cachedBuffer);
      cachedU8 = new Uint8Array(cachedBuffer);
    }
  }

  return {
    backend: backend.kind,
    setTexture(id, source) { backend.setTexture(id, source); },
    /**
     * Execute one frame of the Gpu.Wasm pull-ABI command stream.
     * @param {WebAssembly.Memory} memory - Wasm linear memory
     * @param {number} ptr - Byte offset of command buffer
     * @param {number} len - Byte length of command buffer
     */
    executeFrame(memory, ptr, len) {
      ensureViews(memory);
      const dv = cachedDV;
      const u8 = cachedU8;

      let off = ptr;
      const end = ptr + len;
      let clearR = 0.04, clearG = 0.06, clearB = 0.12, clearA = 1.0;
      let pendingVerts = null;
      let pendingVertLen = 0;

      // First pass: find clear color
      while (off < end) {
        const op = dv.getUint32(off, true);
        const plen = dv.getUint32(off + 4, true);
        off += 8;
        if (op === OP_CLEAR) {
          clearR = dv.getFloat32(off, true);
          clearG = dv.getFloat32(off + 4, true);
          clearB = dv.getFloat32(off + 8, true);
          clearA = dv.getFloat32(off + 12, true);
        }
        off += plen;
      }

      backend.beginFrame(clearR, clearG, clearB, clearA);

      // Second pass: execute commands
      off = ptr;
      while (off < end) {
        const op = dv.getUint32(off, true);
        const plen = dv.getUint32(off + 4, true);
        off += 8;
        switch (op) {
          case OP_WRITE_BUF: {
            const byteLen = dv.getUint32(off + 8, true);
            pendingVerts = u8.subarray(off + 12, off + 12 + byteLen);
            pendingVertLen = byteLen;
            break;
          }
          case OP_SET_BLEND: {
            const mode = dv.getUint32(off, true);
            backend.setBlend(mode);
            break;
          }
          case OP_SET_TEX: {
            const texId = dv.getUint32(off, true);
            backend.setTexture(texId);
            break;
          }
          case OP_SET_SCISSOR: {
            const x = dv.getUint32(off, true);
            const y = dv.getUint32(off + 4, true);
            const w = dv.getUint32(off + 8, true);
            const h = dv.getUint32(off + 12, true);
            backend.setScissor(x, y, w, h);
            break;
          }
          case OP_DRAW: {
            const vertCount = dv.getUint32(off, true);
            const firstVert = dv.getUint32(off + 8, true);
            if (pendingVerts && pendingVertLen > 0) {
              backend.writeVertices(pendingVerts, pendingVertLen);
              pendingVerts = null;
              pendingVertLen = 0;
            }
            backend.draw(vertCount, firstVert);
            break;
          }
          case OP_SUBMIT: {
            if (pendingVerts && pendingVertLen > 0) {
              backend.writeVertices(pendingVerts, pendingVertLen);
              pendingVerts = null;
              pendingVertLen = 0;
            }
            break;
          }
        }
        off += plen;
      }

      backend.endFrame();
    },
  };
}
