#include <stdint.h>
#include <stddef.h>

static uint64_t g_bloody_wasm_slot = 0;

typedef struct BloodyWasmPad {
    uint32_t connected;
    uint32_t buttons;
    float lx, ly, rx, ry, lt, rt;
    float rumble_low;
    float rumble_high;
    uint32_t rumble_ms;
} BloodyWasmPad;

static BloodyWasmPad g_bloody_wasm_pads[4];

uint64_t bloody_wasm_slot_get(void) {
    return g_bloody_wasm_slot;
}

void bloody_wasm_slot_set(uint64_t v) {
    g_bloody_wasm_slot = v;
}

uint32_t bloody_wasm_slice_ptr(const uint8_t *ptr, size_t len) {
    (void)len;
    return (uint32_t)(uintptr_t)ptr;
}

void bloody_wasm_pad_set(
    uint32_t slot, uint32_t connected, uint32_t buttons,
    float lx, float ly, float rx, float ry, float lt, float rt
) {
    if (slot >= 4u) return;
    BloodyWasmPad *p = &g_bloody_wasm_pads[slot];
    p->connected = connected;
    p->buttons = buttons;
    p->lx = lx; p->ly = ly;
    p->rx = rx; p->ry = ry;
    p->lt = lt; p->rt = rt;
}

uint32_t bloody_wasm_pad_connected(uint32_t slot) {
    return slot < 4u ? g_bloody_wasm_pads[slot].connected : 0u;
}

uint32_t bloody_wasm_pad_buttons(uint32_t slot) {
    return slot < 4u ? g_bloody_wasm_pads[slot].buttons : 0u;
}

float bloody_wasm_pad_axis(uint32_t slot, uint32_t axis_idx) {
    if (slot >= 4u) return 0.0f;
    BloodyWasmPad *p = &g_bloody_wasm_pads[slot];
    switch (axis_idx) {
        case 0u: return p->lx;
        case 1u: return p->ly;
        case 2u: return p->rx;
        case 3u: return p->ry;
        case 4u: return p->lt;
        case 5u: return p->rt;
        default: return 0.0f;
    }
}

void bloody_wasm_rumble_set(uint32_t slot, float low_freq, float high_freq, uint32_t duration_ms) {
    if (slot >= 4u) return;
    g_bloody_wasm_pads[slot].rumble_low = low_freq;
    g_bloody_wasm_pads[slot].rumble_high = high_freq;
    g_bloody_wasm_pads[slot].rumble_ms = duration_ms;
}

uint32_t bloody_wasm_rumble_pop_ms(uint32_t slot) {
    if (slot >= 4u) return 0u;
    uint32_t ms = g_bloody_wasm_pads[slot].rumble_ms;
    g_bloody_wasm_pads[slot].rumble_ms = 0u;
    return ms;
}

float bloody_wasm_rumble_low(uint32_t slot) {
    return slot < 4u ? g_bloody_wasm_pads[slot].rumble_low : 0.0f;
}

float bloody_wasm_rumble_high(uint32_t slot) {
    return slot < 4u ? g_bloody_wasm_pads[slot].rumble_high : 0.0f;
}

// ---- Pointer state (mouse/touch) ----

static float g_pointer_x = 0.0f;
static float g_pointer_y = 0.0f;
static uint32_t g_pointer_buttons = 0u;
static uint32_t g_pointer_down_edges = 0u;
static uint32_t g_pointer_up_edges = 0u;
static float g_pointer_wheel = 0.0f;

void bloody_wasm_pointer_set(float x, float y, uint32_t buttons, float wheel) {
    uint32_t newly_down = buttons & ~g_pointer_buttons;
    uint32_t newly_up = g_pointer_buttons & ~buttons;
    g_pointer_down_edges |= newly_down;
    g_pointer_up_edges |= newly_up;
    g_pointer_x = x;
    g_pointer_y = y;
    g_pointer_buttons = buttons;
    g_pointer_wheel += wheel;
}

float bloody_wasm_pointer_x(void) {
    return g_pointer_x;
}

float bloody_wasm_pointer_y(void) {
    return g_pointer_y;
}

uint32_t bloody_wasm_pointer_buttons(void) {
    return g_pointer_buttons;
}

uint32_t bloody_wasm_pointer_down_edges(void) {
    uint32_t e = g_pointer_down_edges;
    g_pointer_down_edges = 0u;
    return e;
}

uint32_t bloody_wasm_pointer_up_edges(void) {
    uint32_t e = g_pointer_up_edges;
    g_pointer_up_edges = 0u;
    return e;
}

float bloody_wasm_pointer_wheel(void) {
    float w = g_pointer_wheel;
    g_pointer_wheel = 0.0f;
    return w;
}

// ---- Canvas metrics ----

static uint32_t g_canvas_width = 1280u;
static uint32_t g_canvas_height = 720u;
static float g_canvas_dpr = 1.0f;

void bloody_wasm_canvas_set(uint32_t width, uint32_t height, float dpr) {
    g_canvas_width = width;
    g_canvas_height = height;
    g_canvas_dpr = dpr;
}

uint32_t bloody_wasm_canvas_width(void) {
    return g_canvas_width;
}

uint32_t bloody_wasm_canvas_height(void) {
    return g_canvas_height;
}

float bloody_wasm_canvas_dpr(void) {
    return g_canvas_dpr;
}

// ---- Persistent storage slot ----

#define BLOODY_WASM_STORAGE_CAP 4096u
#define BLOODY_WASM_STORAGE_WORDS (BLOODY_WASM_STORAGE_CAP / 4u)

static uint8_t g_storage_buf[BLOODY_WASM_STORAGE_CAP];
static uint32_t g_storage_len = 0u;
static uint32_t g_storage_dirty = 0u;

uint32_t bloody_wasm_storage_ptr(void) {
    return (uint32_t)(uintptr_t)g_storage_buf;
}

uint32_t bloody_wasm_storage_cap(void) {
    return BLOODY_WASM_STORAGE_CAP;
}

uint32_t bloody_wasm_storage_len(void) {
    return g_storage_len;
}

void bloody_wasm_storage_set_len(uint32_t len) {
    g_storage_len = len > BLOODY_WASM_STORAGE_CAP ? BLOODY_WASM_STORAGE_CAP : len;
    g_storage_dirty = 0u;
}

void bloody_wasm_storage_mark_dirty(uint32_t len) {
    g_storage_len = len > BLOODY_WASM_STORAGE_CAP ? BLOODY_WASM_STORAGE_CAP : len;
    g_storage_dirty = 1u;
}

uint32_t bloody_wasm_storage_take_dirty(void) {
    if (g_storage_dirty == 0u) return 0u;
    g_storage_dirty = 0u;
    return g_storage_len;
}

uint32_t bloody_wasm_storage_read_u32(uint32_t word_idx) {
    if (word_idx >= BLOODY_WASM_STORAGE_WORDS) return 0u;
    uint32_t off = word_idx * 4u;
    return (uint32_t)g_storage_buf[off]
         | ((uint32_t)g_storage_buf[off + 1u] << 8)
         | ((uint32_t)g_storage_buf[off + 2u] << 16)
         | ((uint32_t)g_storage_buf[off + 3u] << 24);
}

void bloody_wasm_storage_write_u32(uint32_t word_idx, uint32_t val) {
    if (word_idx >= BLOODY_WASM_STORAGE_WORDS) return;
    uint32_t off = word_idx * 4u;
    g_storage_buf[off] = (uint8_t)(val & 0xFFu);
    g_storage_buf[off + 1u] = (uint8_t)((val >> 8) & 0xFFu);
    g_storage_buf[off + 2u] = (uint8_t)((val >> 16) & 0xFFu);
    g_storage_buf[off + 3u] = (uint8_t)((val >> 24) & 0xFFu);
}

// ---- Cursor style hint ----

static uint32_t g_cursor_style = 0u;

void bloody_wasm_cursor_set(uint32_t style) {
    g_cursor_style = style;
}

uint32_t bloody_wasm_cursor_get(void) {
    return g_cursor_style;
}
