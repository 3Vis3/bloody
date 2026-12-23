// Bloody WebFont: Canvas2D proportional font atlas builder.
// Rasterizes ASCII 32..126 + middle dot into a 16x6 atlas and packs the
// 800-byte LE descriptor consumed by render.FontAtlas.from_wasm_desc.

const GLYPH_COUNT = 96;
const ATLAS_COLS = 16;
const ATLAS_ROWS = 6;
const DESC_BYTES = 800;

// Slot mapping: ASCII 32..126 -> slots 0..94, middle dot (U+00B7) -> slot 95
function slotForCodePoint(cp) {
  if (cp >= 32 && cp <= 126) return cp - 32;
  if (cp === 0x00B7) return 95;
  return 0;
}

/**
 * Build a proportional font atlas using Canvas2D measureText().
 * Returns { canvas, desc, cellW, cellH, cols, rows, pixelSize }.
 */
export function buildWebFontAtlas({
  family = "monospace",
  weight = "normal",
  style = "normal",
  pixelSize = 16,
  outlinePx = 0,
  outlineColor = "#000000",
} = {}) {
  const fontStr = `${style} ${weight} ${pixelSize}px ${family}`;

  // Measure to find cell dimensions
  const measureCanvas = document.createElement("canvas");
  const mctx = measureCanvas.getContext("2d");
  mctx.font = fontStr;

  let maxAdvance = 0;
  let maxHeight = pixelSize;
  const advances = new Float32Array(GLYPH_COUNT);
  const bearings = new Float32Array(GLYPH_COUNT);

  for (let slot = 0; slot < GLYPH_COUNT; slot++) {
    let ch;
    if (slot < 95) {
      ch = String.fromCharCode(32 + slot);
    } else {
      ch = "\u00B7"; // middle dot
    }
    const m = mctx.measureText(ch);
    const adv = m.width;
    advances[slot] = adv / pixelSize;
    bearings[slot] = (m.actualBoundingBoxLeft || 0) / pixelSize;
    if (adv > maxAdvance) maxAdvance = adv;
    const h = (m.actualBoundingBoxAscent || pixelSize * 0.8) + (m.actualBoundingBoxDescent || pixelSize * 0.2);
    if (h > maxHeight) maxHeight = h;
  }

  const cellW = Math.ceil(maxAdvance) + outlinePx * 2 + 2;
  const cellH = Math.ceil(maxHeight) + outlinePx * 2 + 2;
  const atlasW = cellW * ATLAS_COLS;
  const atlasH = cellH * ATLAS_ROWS;

  const canvas = document.createElement("canvas");
  canvas.width = atlasW;
  canvas.height = atlasH;
  const ctx = canvas.getContext("2d");
  ctx.font = fontStr;
  ctx.textBaseline = "alphabetic";
  ctx.fillStyle = "#ffffff";

  const baselineRatio = 0.80;
  const baselineY = cellH * baselineRatio;

  for (let slot = 0; slot < GLYPH_COUNT; slot++) {
    let ch;
    if (slot < 95) {
      ch = String.fromCharCode(32 + slot);
    } else {
      ch = "\u00B7";
    }
    const col = slot % ATLAS_COLS;
    const row = Math.floor(slot / ATLAS_COLS);
    const cx = col * cellW;
    const cy = row * cellH;

    if (outlinePx > 0) {
      ctx.strokeStyle = outlineColor;
      ctx.lineWidth = outlinePx * 2;
      ctx.lineJoin = "round";
      ctx.strokeText(ch, cx + cellW / 2, cy + baselineY + 1);
    }
    ctx.fillText(ch, cx + cellW / 2, cy + baselineY);
  }

  // Pack 800-byte LE descriptor
  const desc = new ArrayBuffer(DESC_BYTES);
  const dv = new DataView(desc);
  dv.setUint32(0, 0, true);                    // reserved/tex_id (0 = use argument)
  dv.setUint32(4, ATLAS_COLS, true);           // cols
  dv.setUint32(8, ATLAS_ROWS, true);           // rows
  dv.setFloat32(12, cellW, true);              // cell_w
  dv.setFloat32(16, cellH, true);              // cell_h
  dv.setFloat32(20, pixelSize, true);          // pixel_size
  dv.setFloat32(24, baselineRatio, true);      // baseline_ratio
  dv.setFloat32(28, 0.0, true);                // origin_x_ratio
  for (let i = 0; i < GLYPH_COUNT; i++) {
    dv.setFloat32(32 + i * 4, advances[i], true);
  }
  for (let i = 0; i < GLYPH_COUNT; i++) {
    dv.setFloat32(416 + i * 4, bearings[i], true);
  }

  return {
    canvas,
    desc: new Uint8Array(desc),
    cellW,
    cellH,
    cols: ATLAS_COLS,
    rows: ATLAS_ROWS,
    pixelSize,
    advances,
    bearings,
  };
}

/**
 * Write a font descriptor into Wasm linear memory.
 * @param {WebAssembly.Memory} memory
 * @param {number} ptr - Byte offset in Wasm memory
 * @param {Uint8Array} desc - 800-byte descriptor from buildWebFontAtlas
 * @param {number} texId - Texture slot id (overrides descriptor's stored id)
 */
export function writeFontDescToWasm(memory, ptr, desc, texId) {
  const u8 = new Uint8Array(memory.buffer);
  u8.set(desc, ptr);
  // Patch tex_id at offset 0
  const dv = new DataView(memory.buffer);
  dv.setUint32(ptr, texId >>> 0, true);
}
