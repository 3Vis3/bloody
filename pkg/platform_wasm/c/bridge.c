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
