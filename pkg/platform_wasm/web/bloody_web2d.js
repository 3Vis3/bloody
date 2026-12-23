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
const OP_BEGIN_RT = 11;
const OP_END_RT = 12;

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
    const data = new Uint8Array(16).fill(255);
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

  // Slot 5: 64x64 radial glow (center alpha 0.875, 0.447 at r=0.32, smooth falloff to 0 at r=1)
  {
    const size = 64;
    const data = new Uint8Array(size * size * 4);
    for (let y = 0; y < size; y++) {
      for (let x = 0; x < size; x++) {
        const dx = (x + 0.5) / size * 2 - 1;
        const dy = (y + 0.5) / size * 2 - 1;
        const r = Math.min(1, Math.hypot(dx, dy));
        const a = 0.875 * Math.pow(Math.max(0, 1 - r), 2.1);
        const o = (y * size + x) * 4;
        data[o] = 255; data[o + 1] = 255; data[o + 2] = 255;
        data[o + 3] = Math.round(a * 255);
      }
    }
    textures.set(5, { width: size, height: size, data });
  }

  return textures;
}

// ---------------------------------------------------------------------------
// Shader source (shared layout between WebGPU WGSL and WebGL2 GLSL)
// ---------------------------------------------------------------------------

const WGSL_SHADER = `
@group(0) @binding(0) var sprite_tex: texture_2d<f32>;
@group(0) @binding(1) var sprite_samp: sampler;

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
  var texel = textureSample(sprite_tex, sprite_samp, i.uv);
  if (texel.a > 0.001) {
    texel = vec4<f32>(texel.rgb / texel.a, texel.a);
  }
  let p = i.uv * 2.0 - vec2<f32>(1.0, 1.0);
  let r = length(p);
  var alpha = i.color.a;
  if (i.shape > 0.5 && i.shape < 1.5) {
    let mask = 1.0 - smoothstep(0.92, 1.0, r);
    if (mask <= 0.01) { discard; }
    return vec4<f32>(i.color.rgb, alpha * mask);
  } else if (i.shape >= 1.5 && i.shape < 2.5) {
    let th = select(i.param, 0.34, i.param <= 0.001);
    let inner_r = clamp(0.96 - th, 0.05, 0.94);
    let aa = min(0.04, th * 0.35);
    let outer = 1.0 - smoothstep(0.96 - aa, 1.0, r);
    let inner = smoothstep(inner_r - aa, inner_r + aa, r);
    let mask = outer * inner;
    if (mask <= 0.01) { discard; }
    return vec4<f32>(i.color.rgb, alpha * mask);
  } else if (i.shape >= 2.5 && i.shape < 3.5) {
    let d = abs(p.x) + abs(p.y);
    let mask = 1.0 - smoothstep(0.92, 1.0, d);
    if (mask <= 0.01) { discard; }
    return vec4<f32>(i.color.rgb, alpha * mask);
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
    return vec4<f32>(i.color.rgb, alpha * mask);
  } else if (i.shape >= 3.5 && i.shape < 4.5) {
    let c = texel * i.color;
    if (c.a <= 0.01) { discard; }
    return c;
  } else if (i.shape >= 5.5 && i.shape < 6.5) {
    let ang = atan2(p.x, -p.y);
    let normalized = select(ang, ang + 6.2831853, ang < 0.0) / 6.2831853;
    if (normalized > i.param) { discard; }
    let mask = 1.0 - smoothstep(0.92, 1.0, r);
    if (mask <= 0.01) { discard; }
    return vec4<f32>(i.color.rgb, alpha * mask);
  }
  return vec4<f32>(i.color.rgb * texel.rgb, alpha * texel.a);
}
`;

const GLSL_VERT = `#version 300 es
precision highp float;
layout(location=0) in vec2 a_pos;
layout(location=1) in vec2 a_uv;
layout(location=2) in vec4 a_color;
layout(location=3) in vec2 a_shape_flags;
uniform float u_flip_y;
out vec2 v_uv;
out vec4 v_color;
out float v_shape;
out float v_param;
void main() {
  gl_Position = vec4(a_pos.x, a_pos.y * u_flip_y, 0.0, 1.0);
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
  vec4 texel = texture(u_tex, v_uv);
  if (v_shape < 0.5) {
    if (texel.a > 0.001) { texel.rgb /= texel.a; }
    vec4 c = vec4(v_color.rgb * texel.rgb, v_color.a * texel.a);
    if (c.a <= 0.005) discard;
    outColor = c;
    return;
  }
  if (v_shape >= 3.5 && v_shape < 4.5) {
    if (texel.a <= 0.004) discard;
    vec4 c = vec4((texel.rgb / texel.a) * v_color.rgb, texel.a * v_color.a);
    if (c.a <= 0.01) discard;
    outColor = c;
    return;
  }
  vec2 p = v_uv * 2.0 - vec2(1.0, 1.0);
  float r = length(p);
  float alpha = v_color.a;
  if (v_shape < 1.5) {
    float mask = 1.0 - smoothstep(0.92, 1.0, r);
    if (mask <= 0.01) discard;
    outColor = vec4(v_color.rgb, alpha * mask);
    return;
  } else if (v_shape < 2.5) {
    float th = v_param <= 0.001 ? 0.34 : v_param;
    float inner_r = clamp(0.96 - th, 0.05, 0.94);
    float aa = min(0.04, th * 0.35);
    float outer = 1.0 - smoothstep(0.96 - aa, 1.0, r);
    float inner = smoothstep(inner_r - aa, inner_r + aa, r);
    float mask = outer * inner;
    if (mask <= 0.01) discard;
    outColor = vec4(v_color.rgb, alpha * mask);
    return;
  } else if (v_shape < 3.5) {
    float d = abs(p.x) + abs(p.y);
    float mask = 1.0 - smoothstep(0.92, 1.0, d);
    if (mask <= 0.01) discard;
    outColor = vec4(v_color.rgb, alpha * mask);
    return;
  } else if (v_shape < 5.5) {
    float th = v_param <= 0.001 ? 0.06 : v_param;
    float inner_r = clamp(0.96 - th, 0.05, 0.94);
    float aa = min(0.04, th * 0.35);
    float outer = 1.0 - smoothstep(0.96 - aa, 1.0, r);
    float inner = smoothstep(inner_r - aa, inner_r + aa, r);
    float ang = atan(p.y, p.x);
    float dash = step(0.0, sin(ang * 14.0));
    float mask = outer * inner * dash;
    if (mask <= 0.01) discard;
    outColor = vec4(v_color.rgb, alpha * mask);
    return;
  } else if (v_shape < 6.5) {
    float ang = atan(p.x, -p.y);
    float normalized = (ang < 0.0 ? ang + 6.2831853 : ang) / 6.2831853;
    if (normalized > v_param) discard;
    float mask = 1.0 - smoothstep(0.92, 1.0, r);
    if (mask <= 0.01) discard;
    outColor = vec4(v_color.rgb, alpha * mask);
    return;
  }
  outColor = vec4(v_color.rgb * texel.rgb, alpha * texel.a);
}`;

// ---------------------------------------------------------------------------
// WebGL2 backend
// ---------------------------------------------------------------------------

function createWebGL2Backend(canvas, textureMap) {
  const gl = canvas.getContext("webgl2", {
    alpha: false,
    antialias: false,
    powerPreference: "high-performance",
    premultipliedAlpha: false,
  });
  if (!gl) return null;

  let isSoftware = false;
  try {
    const dbg = gl.getExtension("WEBGL_debug_renderer_info");
    if (dbg) {
      const r = String(gl.getParameter(dbg.UNMASKED_RENDERER_WEBGL) || "");
      isSoftware = /SwiftShader|llvmpipe|Software|Basic Render/i.test(r);
    }
  } catch (_) {}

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
  let vboCapacity = 512 * 1024;

  gl.bindVertexArray(vao);
  gl.bindBuffer(gl.ARRAY_BUFFER, vbo);
  gl.bufferData(gl.ARRAY_BUFFER, vboCapacity, gl.DYNAMIC_DRAW);
  gl.enableVertexAttribArray(0);
  gl.vertexAttribPointer(0, 2, gl.FLOAT, false, VERT_STRIDE, 0);
  gl.enableVertexAttribArray(1);
  gl.vertexAttribPointer(1, 2, gl.FLOAT, false, VERT_STRIDE, 8);
  gl.enableVertexAttribArray(2);
  gl.vertexAttribPointer(2, 4, gl.FLOAT, false, VERT_STRIDE, 16);
  gl.enableVertexAttribArray(3);
  gl.vertexAttribPointer(3, 2, gl.FLOAT, false, VERT_STRIDE, 32);
  gl.bindVertexArray(null);

  const uTexLoc = gl.getUniformLocation(prog, "u_tex");
  const uFlipYLoc = gl.getUniformLocation(prog, "u_flip_y");
  gl.useProgram(prog);
  gl.uniform1i(uTexLoc, 0);
  gl.uniform1f(uFlipYLoc, 1.0);

  const glTextures = new Map();
  const glFbos = new Map();
  let activeRtTex = null;
  let activeRtId = -1;
  const whiteTex = gl.createTexture();
  gl.bindTexture(gl.TEXTURE_2D, whiteTex);
  gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, 2, 2, 0, gl.RGBA, gl.UNSIGNED_BYTE, new Uint8Array(16).fill(255));
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
  glTextures.set(0, whiteTex);

  const anisoExt =
    gl.getExtension("EXT_texture_filter_anisotropic") ||
    gl.getExtension("WEBKIT_EXT_texture_filter_anisotropic");
  const maxAniso = anisoExt
    ? Math.min(8, gl.getParameter(anisoExt.MAX_TEXTURE_MAX_ANISOTROPY_EXT) || 1)
    : 1;

  function uploadTexture(id, source, opts = {}) {
    let tex = glTextures.get(id);
    if (!tex) {
      tex = gl.createTexture();
      glTextures.set(id, tex);
    }
    gl.bindTexture(gl.TEXTURE_2D, tex);
    // Upload premultiplied alpha so bilinear and mipmap filtering around transparent
    // sprite and glyph edges never bleeds dark RGB fringe into visible pixels.
    gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, true);
    const w = source.width || source.displayWidth || 2;
    const h = source.height || source.displayHeight || 2;
    if (source.data) {
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, w, h, 0, gl.RGBA, gl.UNSIGNED_BYTE, source.data);
    } else if (source instanceof ImageBitmap || source instanceof HTMLCanvasElement || source instanceof HTMLImageElement) {
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, source);
    }
    gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, false);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);

    // Keep font atlases (HTMLCanvasElement) and small textures crisp with pure LINEAR;
    // use LINEAR_MIPMAP_NEAREST + anisotropy on large art sheets to avoid trilinear blur
    // while preventing shimmer when downscaling large sprites.
    const isCanvasFont = typeof HTMLCanvasElement !== "undefined" && source instanceof HTMLCanvasElement;
    const useMips = opts.mipmaps !== undefined ? !!opts.mipmaps : (!isCanvasFont && w >= 256 && h >= 256);
    if (useMips) {
      gl.generateMipmap(gl.TEXTURE_2D);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_NEAREST);
      if (anisoExt && maxAniso > 1) {
        gl.texParameterf(gl.TEXTURE_2D, anisoExt.TEXTURE_MAX_ANISOTROPY_EXT, maxAniso);
      }
    } else {
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    }
  }

  for (const [id, src] of textureMap) {
    uploadTexture(id, src);
  }

  let curBlend = -1;
  let curTex = -1;
  let scissorEnabled = false;

  function applyBlend(mode) {
    if (mode === curBlend) return;
    curBlend = mode;
    if (mode === BLEND_ADDITIVE) {
      gl.blendFuncSeparate(gl.SRC_ALPHA, gl.ONE, gl.ONE, gl.ONE);
    } else if (mode === BLEND_PREMULTIPLIED) {
      gl.blendFuncSeparate(gl.ONE, gl.ONE_MINUS_SRC_ALPHA, gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
    } else {
      gl.blendFuncSeparate(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA, gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
    }
  }

  function applyTexture(id) {
    if (id === curTex) return;
    curTex = id;
    gl.bindTexture(gl.TEXTURE_2D, glTextures.get(id) || whiteTex);
  }

  return {
    kind: "WebGL2",
    isSoftware,
    gl,
    uploadTexture(id, source) {
      uploadTexture(id, source);
      curTex = -1;
    },
    beginRenderTarget(id, w, h, clearR, clearG, clearB, clearA) {
      let entry = glFbos.get(id);
      if (!entry || entry.w !== w || entry.h !== h) {
        if (entry) {
          gl.deleteFramebuffer(entry.fbo);
          gl.deleteTexture(entry.tex);
        }
        const tex = gl.createTexture();
        gl.bindTexture(gl.TEXTURE_2D, tex);
        gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, w, h, 0, gl.RGBA, gl.UNSIGNED_BYTE, null);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
        const fbo = gl.createFramebuffer();
        gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
        gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, tex, 0);
        entry = { fbo, tex, w, h };
        glFbos.set(id, entry);
        glTextures.set(id, tex);
      } else {
        gl.bindFramebuffer(gl.FRAMEBUFFER, entry.fbo);
      }
      activeRtTex = entry.tex;
      activeRtId = id;
      if (scissorEnabled) {
        gl.disable(gl.SCISSOR_TEST);
        scissorEnabled = false;
      }
      gl.viewport(0, 0, w, h);
      gl.clearColor(clearR * clearA, clearG * clearA, clearB * clearA, clearA);
      gl.clear(gl.COLOR_BUFFER_BIT);
      gl.useProgram(prog);
      gl.uniform1f(uFlipYLoc, -1.0);
      gl.bindVertexArray(vao);
      gl.enable(gl.BLEND);
      gl.activeTexture(gl.TEXTURE0);
      curBlend = -1;
      curTex = -1;
      applyBlend(BLEND_ALPHA);
      applyTexture(0);
    },
    endRenderTarget() {
      gl.bindFramebuffer(gl.FRAMEBUFFER, null);
      if (activeRtTex) {
        gl.bindTexture(gl.TEXTURE_2D, activeRtTex);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
      }
      activeRtTex = null;
      activeRtId = -1;
      gl.useProgram(prog);
      gl.uniform1f(uFlipYLoc, 1.0);
      curTex = -1;
    },
    beginFrame(clearR, clearG, clearB, clearA) {
      gl.bindFramebuffer(gl.FRAMEBUFFER, null);
      if (scissorEnabled) {
        gl.disable(gl.SCISSOR_TEST);
        scissorEnabled = false;
      }
      gl.viewport(0, 0, canvas.width, canvas.height);
      gl.clearColor(clearR, clearG, clearB, clearA);
      gl.clear(gl.COLOR_BUFFER_BIT);
      gl.useProgram(prog);
      gl.uniform1f(uFlipYLoc, 1.0);
      gl.bindVertexArray(vao);
      gl.enable(gl.BLEND);
      gl.activeTexture(gl.TEXTURE0);
      curBlend = -1;
      curTex = -1;
      applyBlend(BLEND_ALPHA);
      applyTexture(0);
    },
    writeVertices(bytes, byteLen) {
      gl.bindBuffer(gl.ARRAY_BUFFER, vbo);
      if (byteLen > vboCapacity) {
        vboCapacity = Math.max(byteLen * 2, 512 * 1024);
      }
      gl.bufferData(gl.ARRAY_BUFFER, vboCapacity, gl.STREAM_DRAW);
      gl.bufferSubData(gl.ARRAY_BUFFER, 0, bytes.subarray(0, byteLen));
    },
    setBlend(mode) { applyBlend(mode); },
    bindTexture(id) { applyTexture(id); },
    setScissor(x, y, w, h) {
      gl.enable(gl.SCISSOR_TEST);
      scissorEnabled = true;
      gl.scissor(x, canvas.height - y - h, w, h);
    },
    draw(vertCount, firstVert) {
      gl.drawArrays(gl.TRIANGLES, firstVert, vertCount);
    },
    endFrame() {
      if (scissorEnabled) {
        gl.disable(gl.SCISSOR_TEST);
        scissorEnabled = false;
      }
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
  const bgLayout = device.createBindGroupLayout({
    entries: [
      { binding: 0, visibility: GPUShaderStage.FRAGMENT, texture: { sampleType: "float" } },
      { binding: 1, visibility: GPUShaderStage.FRAGMENT, sampler: { type: "filtering" } },
    ],
  });
  const pipeLayout = device.createPipelineLayout({ bindGroupLayouts: [bgLayout] });

  function makePipeline(blendMode) {
    let blend;
    if (blendMode === BLEND_ADDITIVE) {
      blend = {
        color: { srcFactor: "src-alpha", dstFactor: "one", operation: "add" },
        alpha: { srcFactor: "one", dstFactor: "one", operation: "add" },
      };
    } else if (blendMode === BLEND_PREMULTIPLIED) {
      blend = {
        color: { srcFactor: "one", dstFactor: "one-minus-src-alpha", operation: "add" },
        alpha: { srcFactor: "one", dstFactor: "one-minus-src-alpha", operation: "add" },
      };
    } else {
      blend = {
        color: { srcFactor: "src-alpha", dstFactor: "one-minus-src-alpha", operation: "add" },
        alpha: { srcFactor: "one", dstFactor: "one-minus-src-alpha", operation: "add" },
      };
    }
    return device.createRenderPipeline({
      layout: pipeLayout,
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

  const gpuTextures = new Map();
  const bindGroups = new Map();

  function uploadTexture(id, source) {
    const width = source.width || source.displayWidth || 2;
    const height = source.height || source.displayHeight || 2;
    let tex = gpuTextures.get(id);
    if (!tex || tex.width !== width || tex.height !== height) {
      if (tex) tex.destroy();
      tex = device.createTexture({
        size: [width, height],
        format: "rgba8unorm",
        usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST | GPUTextureUsage.RENDER_ATTACHMENT,
      });
      gpuTextures.set(id, tex);
      bindGroups.set(id, device.createBindGroup({
        layout: bgLayout,
        entries: [
          { binding: 0, resource: tex.createView() },
          { binding: 1, resource: sampler },
        ],
      }));
    }
    if (source.data) {
      const src = source.data;
      const premul = new Uint8Array(src.length);
      for (let i = 0; i < src.length; i += 4) {
        const a = src[i + 3] / 255;
        premul[i] = Math.round(src[i] * a);
        premul[i + 1] = Math.round(src[i + 1] * a);
        premul[i + 2] = Math.round(src[i + 2] * a);
        premul[i + 3] = src[i + 3];
      }
      device.queue.writeTexture(
        { texture: tex },
        premul,
        { bytesPerRow: width * 4, rowsPerImage: height },
        [width, height],
      );
    } else if (source instanceof ImageBitmap || source instanceof HTMLCanvasElement) {
      device.queue.copyExternalImageToTexture({ source }, { texture: tex, premultipliedAlpha: true }, [width, height]);
    }
  }

  uploadTexture(0, { width: 2, height: 2, data: new Uint8Array(16).fill(255) });
  for (const [id, src] of textureMap) {
    uploadTexture(id, src);
  }

  let vbufCapacity = 512 * 1024;
  let vbuf = device.createBuffer({ size: vbufCapacity, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });

  // Pre-allocated flat draw list (zero per-frame allocations)
  const clearValue = { r: 0, g: 0, b: 0, a: 1 };
  let drawCap = 256;
  let drawBlend = new Uint8Array(drawCap);
  let drawTex = new Uint32Array(drawCap);
  let drawFirst = new Uint32Array(drawCap);
  let drawCount = new Uint32Array(drawCap);
  let drawHasScissor = new Uint8Array(drawCap);
  let drawScissor = new Uint32Array(drawCap * 4);
  let numDraws = 0;

  let curBlend = BLEND_ALPHA;
  let curTex = 0;
  let hasScissor = false;
  let scX = 0, scY = 0, scW = 0, scH = 0;

  function growDrawPool() {
    const next = drawCap * 2;
    const grow = (arr, Ctor) => { const n = new Ctor(next); n.set(arr); return n; };
    drawBlend = grow(drawBlend, Uint8Array);
    drawTex = grow(drawTex, Uint32Array);
    drawFirst = grow(drawFirst, Uint32Array);
    drawCount = grow(drawCount, Uint32Array);
    drawHasScissor = grow(drawHasScissor, Uint8Array);
    const ns = new Uint32Array(next * 4);
    ns.set(drawScissor);
    drawScissor = ns;
    drawCap = next;
  }

  let activeRtView = null;
  function flushPass(targetView) {
    const enc = device.createCommandEncoder();
    const pass = enc.beginRenderPass({
      colorAttachments: [{
        view: targetView,
        loadOp: "clear",
        storeOp: "store",
        clearValue,
      }],
    });
    pass.setVertexBuffer(0, vbuf);
    let lastBlend = -1;
    let lastTex = -1;
    for (let i = 0; i < numDraws; i++) {
      const b = drawBlend[i];
      if (b !== lastBlend) {
        pass.setPipeline(b === BLEND_ADDITIVE ? pipeAdd : b === BLEND_PREMULTIPLIED ? pipePremul : pipeAlpha);
        lastBlend = b;
      }
      const t = drawTex[i];
      if (t !== lastTex) {
        pass.setBindGroup(0, bindGroups.get(t) || bindGroups.get(0));
        lastTex = t;
      }
      if (drawHasScissor[i]) {
        const so = i * 4;
        pass.setScissorRect(drawScissor[so], drawScissor[so + 1], drawScissor[so + 2], drawScissor[so + 3]);
      }
      pass.draw(drawCount[i], 1, drawFirst[i], 0);
    }
    pass.end();
    device.queue.submit([enc.finish()]);
    numDraws = 0;
  }

  return {
    kind: "WebGPU",
    device,
    uploadTexture(id, source) { uploadTexture(id, source); },
    beginRenderTarget(id, w, h, r, g, b, a) {
      let tex = gpuTextures.get(id);
      if (!tex || tex.width !== w || tex.height !== h) {
        if (tex) tex.destroy();
        tex = device.createTexture({
          size: [w, h],
          format,
          usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.RENDER_ATTACHMENT,
        });
        gpuTextures.set(id, tex);
        bindGroups.set(id, device.createBindGroup({
          layout: bgLayout,
          entries: [
            { binding: 0, resource: tex.createView() },
            { binding: 1, resource: sampler },
          ],
        }));
      }
      activeRtView = tex.createView();
      clearValue.r = r; clearValue.g = g; clearValue.b = b; clearValue.a = a;
      numDraws = 0;
      curBlend = BLEND_ALPHA;
      curTex = 0;
      hasScissor = false;
    },
    endRenderTarget() {
      if (activeRtView) {
        flushPass(activeRtView);
        activeRtView = null;
      }
    },
    beginFrame(r, g, b, a) {
      activeRtView = null;
      clearValue.r = r; clearValue.g = g; clearValue.b = b; clearValue.a = a;
      numDraws = 0;
      curBlend = BLEND_ALPHA;
      curTex = 0;
      hasScissor = false;
    },
    writeVertices(bytes, byteLen) {
      if (byteLen > vbufCapacity) {
        vbuf.destroy();
        vbufCapacity = Math.max(byteLen * 2, 512 * 1024);
        vbuf = device.createBuffer({ size: vbufCapacity, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });
      }
      device.queue.writeBuffer(vbuf, 0, bytes.buffer, bytes.byteOffset, byteLen);
    },
    setBlend(mode) { curBlend = mode; },
    bindTexture(id) { curTex = id; },
    setScissor(x, y, w, h) {
      hasScissor = true;
      scX = x; scY = y; scW = w; scH = h;
    },
    draw(vertCount, firstVert) {
      if (numDraws >= drawCap) growDrawPool();
      const idx = numDraws++;
      drawBlend[idx] = curBlend;
      drawTex[idx] = curTex;
      drawFirst[idx] = firstVert;
      drawCount[idx] = vertCount;
      drawHasScissor[idx] = hasScissor ? 1 : 0;
      if (hasScissor) {
        const so = idx * 4;
        drawScissor[so] = scX;
        drawScissor[so + 1] = scY;
        drawScissor[so + 2] = scW;
        drawScissor[so + 3] = scH;
      }
    },
    endFrame() {
      flushPass(ctx.getCurrentTexture().createView());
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
  } catch (_) {
    backend = null;
  }
  if (!backend) {
    backend = createWebGL2Backend(canvas, textureMap || new Map());
  }
  if (!backend) {
    throw new Error("Neither WebGPU nor WebGL2 is available in this browser");
  }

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

  const stats = { vertices: 0, draws: 0 };

  return {
    backend: backend.kind,
    isSoftware: !!backend.isSoftware,
    stats,
    setTexture(id, source) { backend.uploadTexture(id, source); },
    executeFrame(memory, ptr, len) {
      ensureViews(memory);
      const dv = cachedDV;
      const u8 = cachedU8;

      let off = ptr;
      const end = ptr + len;
      let verts = 0;
      let draws = 0;
      let uploadedVerts = false;
      let pendingVertOff = 0;
      let pendingVertLen = 0;
      let inMainFrame = false;
      let inRt = false;

      while (off < end) {
        const op = dv.getUint32(off, true);
        const plen = dv.getUint32(off + 4, true);
        off += 8;
        switch (op) {
          case OP_BEGIN_RT: {
            const rtId = dv.getUint32(off, true);
            const rtW = dv.getUint32(off + 4, true);
            const rtH = dv.getUint32(off + 8, true);
            const r = dv.getFloat32(off + 12, true);
            const g = dv.getFloat32(off + 16, true);
            const b = dv.getFloat32(off + 20, true);
            const a = dv.getFloat32(off + 24, true);
            backend.beginRenderTarget(rtId, rtW, rtH, r, g, b, a);
            inRt = true;
            uploadedVerts = false;
            break;
          }
          case OP_END_RT: {
            if (inRt) {
              backend.endRenderTarget();
              inRt = false;
            }
            uploadedVerts = false;
            pendingVertLen = 0;
            break;
          }
          case OP_CLEAR: {
            const r = dv.getFloat32(off, true);
            const g = dv.getFloat32(off + 4, true);
            const b = dv.getFloat32(off + 8, true);
            const a = dv.getFloat32(off + 12, true);
            backend.beginFrame(r, g, b, a);
            inMainFrame = true;
            break;
          }
          case OP_WRITE_BUF: {
            const byteLen = dv.getUint32(off + 8, true);
            pendingVertOff = off + 12;
            pendingVertLen = byteLen;
            uploadedVerts = false;
            break;
          }
          case OP_SET_BLEND: {
            backend.setBlend(dv.getUint32(off, true));
            break;
          }
          case OP_SET_TEX: {
            backend.bindTexture(dv.getUint32(off, true));
            break;
          }
          case OP_SET_SCISSOR: {
            backend.setScissor(
              dv.getUint32(off, true),
              dv.getUint32(off + 4, true),
              dv.getUint32(off + 8, true),
              dv.getUint32(off + 12, true),
            );
            break;
          }
          case OP_WRITE_TEX: {
            const texId = dv.getUint32(off, true);
            const w = dv.getUint32(off + 4, true);
            const h = dv.getUint32(off + 8, true);
            const rgba = u8.subarray(off + 12, off + plen);
            backend.uploadTexture(texId, { width: w, height: h, data: rgba });
            break;
          }
          case OP_DRAW: {
            const vertCount = dv.getUint32(off, true);
            const firstVert = dv.getUint32(off + 8, true);
            if (!uploadedVerts && pendingVertLen > 0) {
              backend.writeVertices(u8.subarray(pendingVertOff, pendingVertOff + pendingVertLen), pendingVertLen);
              uploadedVerts = true;
            }
            backend.draw(vertCount, firstVert);
            if (!inRt) {
              verts += vertCount;
              draws++;
            }
            break;
          }
          case OP_SUBMIT: {
            if (inMainFrame) {
              backend.endFrame();
              inMainFrame = false;
            }
            break;
          }
          case OP_DEFINE_TEX: {
            const texId = dv.getUint32(off, true);
            const w = Math.max(1, dv.getUint32(off + 4, true));
            const h = Math.max(1, dv.getUint32(off + 8, true));
            backend.uploadTexture(texId, { width: w, height: h, data: new Uint8Array(w * h * 4) });
            break;
          }
          case OP_DRAW_INDEXED: {
            const idxCount = dv.getUint32(off, true);
            const firstIdx = dv.getUint32(off + 8, true);
            if (!uploadedVerts && pendingVertLen > 0) {
              backend.writeVertices(u8.subarray(pendingVertOff, pendingVertOff + pendingVertLen), pendingVertLen);
              uploadedVerts = true;
            }
            backend.draw(idxCount, firstIdx);
            if (!inRt) {
              verts += idxCount;
              draws++;
            }
            break;
          }
          default:
            break;
        }
        off += plen;
      }

      if (inMainFrame) backend.endFrame();
      stats.vertices = verts;
      stats.draws = draws;
    },
  };
}
