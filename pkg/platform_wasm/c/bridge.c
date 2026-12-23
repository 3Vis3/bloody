#include <stdint.h>
#include <stddef.h>

static uint64_t g_bloody_wasm_slot = 0;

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
