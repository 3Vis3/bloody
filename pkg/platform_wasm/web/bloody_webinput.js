// Bloody WebInput: Keyboard, pointer, gamepad, canvas DPR, and fixed-timestep loop.

const BTN_LMB = 1;
const BTN_RMB = 2;
const BTN_MMB = 4;

/**
 * Attach keyboard, pointer, and gamepad input to a canvas.
 * Gamepad polling only runs when gamepads are connected (zero wasted work otherwise).
 *
 * handlers: {
 *   onKeyDown(code), onKeyUp(code),
 *   onPointerMove(x, y), onPointerDown(x, y, button), onPointerUp(x, y, button),
 *   onWheel(delta),
 *   getGamepads() -> array of { connected, buttons, axes } (called each poll)
 * }
 */
export function attachWebInput(canvas, handlers) {
  const keysDown = new Set();
  let pointerX = 0;
  let pointerY = 0;
  let pointerButtons = 0;
  let wheelDelta = 0;
  let gamepadsSeen = false;

  function toCanvasCoords(e) {
    const rect = canvas.getBoundingClientRect();
    return {
      x: e.clientX - rect.left,
      y: e.clientY - rect.top,
    };
  }

  function onKeyDown(e) {
    keysDown.add(e.code);
    if (handlers.onKeyDown) handlers.onKeyDown(e.code);
    if (e.code === "Space" || e.code.startsWith("Arrow")) e.preventDefault();
  }

  function onKeyUp(e) {
    keysDown.delete(e.code);
    if (handlers.onKeyUp) handlers.onKeyUp(e.code);
  }

  function onPointerMove(e) {
    const { x, y } = toCanvasCoords(e);
    pointerX = x;
    pointerY = y;
    if (handlers.onPointerMove) handlers.onPointerMove(x, y);
  }

  function onPointerDown(e) {
    const { x, y } = toCanvasCoords(e);
    pointerX = x;
    pointerY = y;
    let bit = 0;
    if (e.button === 0) bit = BTN_LMB;
    else if (e.button === 2) bit = BTN_RMB;
    else if (e.button === 1) bit = BTN_MMB;
    pointerButtons |= bit;
    if (handlers.onPointerDown) handlers.onPointerDown(x, y, bit);
    canvas.setPointerCapture(e.pointerId);
  }

  function onPointerUp(e) {
    const { x, y } = toCanvasCoords(e);
    pointerX = x;
    pointerY = y;
    let bit = 0;
    if (e.button === 0) bit = BTN_LMB;
    else if (e.button === 2) bit = BTN_RMB;
    else if (e.button === 1) bit = BTN_MMB;
    pointerButtons &= ~bit;
    if (handlers.onPointerUp) handlers.onPointerUp(x, y, bit);
  }

  function onWheel(e) {
    e.preventDefault();
    wheelDelta += e.deltaY;
    if (handlers.onWheel) handlers.onWheel(e.deltaY);
  }

  function onContextMenu(e) {
    e.preventDefault();
  }

  window.addEventListener("keydown", onKeyDown);
  window.addEventListener("keyup", onKeyUp);
  canvas.addEventListener("pointermove", onPointerMove);
  canvas.addEventListener("pointerdown", onPointerDown);
  canvas.addEventListener("pointerup", onPointerUp);
  canvas.addEventListener("wheel", onWheel, { passive: false });
  canvas.addEventListener("contextmenu", onContextMenu);

  return {
    keysDown,
    getPointer() {
      const wheel = wheelDelta;
      wheelDelta = 0;
      return { x: pointerX, y: pointerY, buttons: pointerButtons, wheel };
    },
    /**
     * Poll gamepads. Returns null when no gamepads have ever been seen (zero cost).
     * Once a gamepad is detected, polling runs every frame.
     */
    pollGamepads() {
      if (typeof navigator.getGamepads !== "function") return null;
      const pads = navigator.getGamepads();
      if (!gamepadsSeen) {
        let any = false;
        for (let i = 0; i < pads.length; i++) {
          if (pads[i] && pads[i].connected) { any = true; break; }
        }
        if (!any) return null;
        gamepadsSeen = true;
      }
      const result = [];
      for (let i = 0; i < 4; i++) {
        const gp = pads[i];
        if (!gp || !gp.connected) {
          result.push(null);
          continue;
        }
        let buttons = 0;
        const b = gp.buttons || [];
        for (let bi = 0; bi < b.length && bi < 16; bi++) {
          if (b[bi] && (b[bi].pressed || b[bi].value > 0.5)) {
            buttons |= (1 << bi);
          }
        }
        const axes = gp.axes || [];
        result.push({
          connected: true,
          buttons,
          lx: axes[0] || 0,
          ly: axes[1] || 0,
          rx: axes[2] || 0,
          ry: axes[3] || 0,
          lt: b[6] ? b[6].value : 0,
          rt: b[7] ? b[7].value : 0,
        });
      }
      return result;
    },
    detach() {
      window.removeEventListener("keydown", onKeyDown);
      window.removeEventListener("keyup", onKeyUp);
      canvas.removeEventListener("pointermove", onPointerMove);
      canvas.removeEventListener("pointerdown", onPointerDown);
      canvas.removeEventListener("pointerup", onPointerUp);
      canvas.removeEventListener("wheel", onWheel);
      canvas.removeEventListener("contextmenu", onContextMenu);
    },
  };
}

/**
 * Resize canvas backing store to match CSS size times devicePixelRatio.
 * Returns the effective DPR used.
 *
 * For responsive containers (canvas CSS-sized at 100vw x 100vh or similar),
 * call this on every resize (or via autoFitCanvas) so the backing store always
 * equals cssPixels * dpr and the browser never stretches a stale buffer.
 * Hidden or not-yet-laid-out canvases (zero rect) keep their previous size.
 */
export function fitCanvasDpr(canvas, maxDpr = 2.0) {
  const dpr = Math.min(window.devicePixelRatio || 1, maxDpr);
  const rect = canvas.getBoundingClientRect();
  if (rect.width <= 0 || rect.height <= 0) return dpr;
  const w = Math.max(1, Math.round(rect.width * dpr));
  const h = Math.max(1, Math.round(rect.height * dpr));
  if (canvas.width !== w || canvas.height !== h) {
    canvas.width = w;
    canvas.height = h;
  }
  return dpr;
}

/**
 * Keep a CSS-sized canvas sharp across container resizes and DPR changes.
 * Returns an unsubscribe function.
 */
export function autoFitCanvas(canvas, maxDpr = 2.0, onFit) {
  const apply = () => {
    const dpr = fitCanvasDpr(canvas, maxDpr);
    if (onFit) onFit(dpr);
  };
  apply();
  if (typeof ResizeObserver !== "function") return () => {};
  const ro = new ResizeObserver(apply);
  ro.observe(canvas);
  return () => ro.disconnect();
}

const CURSOR_CSS = ["default", "pointer", "crosshair"];

/**
 * Apply a cursor style hint to a canvas.
 * Maps 0 -> "default", 1 -> "pointer", 2 -> "crosshair"; unknown ids fall
 * back to "default". Matches platform_wasm.CURSOR_* constants.
 */
export function setCursorStyle(canvas, cursorId) {
  const css = CURSOR_CSS[cursorId] || "default";
  if (canvas.style.cursor !== css) {
    canvas.style.cursor = css;
  }
}

/**
 * Fixed-timestep game loop with dt clamping and interpolation alpha.
 * Keep `onStep` simulation-only (no GPU command buffer reset) and encode/execute
 * GPU commands exclusively in `onRender` so one-shot RT bakes and texture uploads
 * are never overwritten when multiple fixed steps run in a single animation frame.
 *
 * createFixedLoop({
 *   stepHz: 60,
 *   maxSteps: 5,
 *   onStep(alpha) -> void,   // called once per fixed step
 *   onRender(alpha) -> void, // called once per animation frame
 * })
 */
export function createFixedLoop({ stepHz = 60, maxSteps = 5, onStep, onRender }) {
  const stepSec = 1 / stepHz;
  let accumulator = 0;
  let lastTime = 0;
  let running = false;
  let rafId = 0;

  function frame(now) {
    if (!running) return;
    if (lastTime === 0) lastTime = now;
    let dt = (now - lastTime) / 1000;
    lastTime = now;
    if (dt > 0.1) dt = 0.1; // clamp to 100ms
    if (dt < 0) dt = 0;

    accumulator += dt;
    let steps = 0;
    while (accumulator >= stepSec && steps < maxSteps) {
      if (onStep) onStep(accumulator / stepSec);
      accumulator -= stepSec;
      steps++;
    }
    // Prevent spiral of death: drop excess time
    if (accumulator > stepSec * maxSteps) {
      accumulator = 0;
    }

    const alpha = Math.max(0, Math.min(1, accumulator / stepSec));
    if (onRender) onRender(alpha);
    rafId = requestAnimationFrame(frame);
  }

  return {
    start() {
      if (running) return;
      running = true;
      lastTime = 0;
      rafId = requestAnimationFrame(frame);
    },
    stop() {
      running = false;
      cancelAnimationFrame(rafId);
    },
    get alpha() {
      return Math.max(0, Math.min(1, accumulator / stepSec));
    },
  };
}
