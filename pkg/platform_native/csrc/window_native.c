#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#ifdef __linux__
#include <dlfcn.h>
#include <poll.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#elif defined(__APPLE__)
#include <objc/runtime.h>
#include <objc/message.h>
#include <CoreGraphics/CoreGraphics.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

/*
 * Cross-platform native OS window and input event loop shim for Bloody platform_native.
 * Backends:
 *   0 = headless (fallback when no display server is present)
 *   1 = Linux Wayland (runtime-loaded libwayland-client.so.0 + xdg-shell)
 *   2 = Linux X11 (Xlib)
 *   3 = macOS Cocoa + CAMetalLayer (pure C11 via Objective-C runtime)
 *   4 = Windows Win32 (CreateWindowExA + PeekMessageA)
 */

#define BPN_BACKEND_HEADLESS 0u
#define BPN_BACKEND_WAYLAND  1u
#define BPN_BACKEND_X11      2u
#define BPN_BACKEND_METAL    3u
#define BPN_BACKEND_WIN32    4u

/* Key bitmask bits shared with platform_native.blood */
#define BPN_BIT_W      (1ULL << 0)
#define BPN_BIT_S      (1ULL << 1)
#define BPN_BIT_A      (1ULL << 2)
#define BPN_BIT_D      (1ULL << 3)
#define BPN_BIT_UP     (1ULL << 4)
#define BPN_BIT_DOWN   (1ULL << 5)
#define BPN_BIT_LEFT   (1ULL << 6)
#define BPN_BIT_RIGHT  (1ULL << 7)
#define BPN_BIT_SPACE  (1ULL << 8)
#define BPN_BIT_ENTER  (1ULL << 9)
#define BPN_BIT_ESC    (1ULL << 10)
#define BPN_BIT_J      (1ULL << 11)
#define BPN_BIT_K      (1ULL << 12)
#define BPN_BIT_E      (1ULL << 13)
#define BPN_BIT_P      (1ULL << 14)
#define BPN_BIT_1      (1ULL << 15)
#define BPN_BIT_2      (1ULL << 16)
#define BPN_BIT_3      (1ULL << 17)
#define BPN_BIT_Q      (1ULL << 18)
#define BPN_BIT_R      (1ULL << 19)
#define BPN_BIT_LSHIFT (1ULL << 20)
#define BPN_BIT_LCTRL  (1ULL << 21)
#define BPN_BIT_C      (1ULL << 22)
#define BPN_BIT_B      (1ULL << 23)
#define BPN_BIT_G      (1ULL << 24)
#define BPN_BIT_4      (1ULL << 25)
#define BPN_BIT_5      (1ULL << 26)
#define BPN_BIT_TAB    (1ULL << 27)
#define BPN_BIT_M      (1ULL << 28)

/* ============================================================================
 * Linux Wayland runtime ABI (loaded via dlopen("libwayland-client.so.0"))
 * ========================================================================== */
#ifdef __linux__

struct bpn_wl_display;
struct bpn_wl_proxy;
struct bpn_wl_array;
struct bpn_wl_interface;

typedef int32_t bpn_wl_fixed_t;

struct bpn_wl_message {
    const char *name;
    const char *signature;
    const struct bpn_wl_interface **types;
};

struct bpn_wl_interface {
    const char *name;
    int version;
    int method_count;
    const struct bpn_wl_message *methods;
    int event_count;
    const struct bpn_wl_message *events;
};

typedef struct BpnWlApi {
    void *lib;
    struct bpn_wl_display *(*display_connect)(const char *name);
    void (*display_disconnect)(struct bpn_wl_display *display);
    int (*display_roundtrip)(struct bpn_wl_display *display);
    int (*display_dispatch_pending)(struct bpn_wl_display *display);
    int (*display_flush)(struct bpn_wl_display *display);
    int (*display_prepare_read)(struct bpn_wl_display *display);
    int (*display_read_events)(struct bpn_wl_display *display);
    void (*display_cancel_read)(struct bpn_wl_display *display);
    int (*display_get_fd)(struct bpn_wl_display *display);
    void (*proxy_marshal)(struct bpn_wl_proxy *p, uint32_t opcode, ...);
    struct bpn_wl_proxy *(*proxy_marshal_constructor)(
        struct bpn_wl_proxy *proxy,
        uint32_t opcode,
        const struct bpn_wl_interface *interface,
        ...);
    struct bpn_wl_proxy *(*proxy_marshal_constructor_versioned)(
        struct bpn_wl_proxy *proxy,
        uint32_t opcode,
        const struct bpn_wl_interface *interface,
        uint32_t version,
        ...);
    int (*proxy_add_listener)(struct bpn_wl_proxy *proxy, void (**implementation)(void), void *data);
    void (*proxy_destroy)(struct bpn_wl_proxy *proxy);
    const struct bpn_wl_interface *wl_registry_interface;
    const struct bpn_wl_interface *wl_compositor_interface;
    const struct bpn_wl_interface *wl_surface_interface;
    const struct bpn_wl_interface *wl_seat_interface;
    const struct bpn_wl_interface *wl_pointer_interface;
    const struct bpn_wl_interface *wl_keyboard_interface;
} BpnWlApi;

static const struct bpn_wl_interface bpn_xdg_wm_base_interface;
static const struct bpn_wl_interface bpn_xdg_surface_interface;
static const struct bpn_wl_interface bpn_xdg_toplevel_interface;

static const struct bpn_wl_interface *bpn_xdg_null_types[4] = { NULL, NULL, NULL, NULL };
static const struct bpn_wl_interface *bpn_xdg_get_surface_types[2] = { &bpn_xdg_surface_interface, NULL };
static const struct bpn_wl_interface *bpn_xdg_get_toplevel_types[1] = { &bpn_xdg_toplevel_interface };
static const struct bpn_wl_interface *bpn_xdg_get_popup_types[3] = { NULL, &bpn_xdg_surface_interface, NULL };
static const struct bpn_wl_interface *bpn_xdg_set_parent_types[1] = { &bpn_xdg_toplevel_interface };

static const struct bpn_wl_message bpn_xdg_wm_base_requests[] = {
    { "destroy", "", bpn_xdg_null_types },
    { "create_positioner", "n", bpn_xdg_null_types },
    { "get_xdg_surface", "no", bpn_xdg_get_surface_types },
    { "pong", "u", bpn_xdg_null_types },
};

static const struct bpn_wl_message bpn_xdg_wm_base_events[] = {
    { "ping", "u", bpn_xdg_null_types },
};

static const struct bpn_wl_interface bpn_xdg_wm_base_interface = {
    "xdg_wm_base", 1,
    4, bpn_xdg_wm_base_requests,
    1, bpn_xdg_wm_base_events,
};

static const struct bpn_wl_message bpn_xdg_surface_requests[] = {
    { "destroy", "", bpn_xdg_null_types },
    { "get_toplevel", "n", bpn_xdg_get_toplevel_types },
    { "get_popup", "n?oo", bpn_xdg_get_popup_types },
    { "set_window_geometry", "iiii", bpn_xdg_null_types },
    { "ack_configure", "u", bpn_xdg_null_types },
};

static const struct bpn_wl_message bpn_xdg_surface_events[] = {
    { "configure", "u", bpn_xdg_null_types },
};

static const struct bpn_wl_interface bpn_xdg_surface_interface = {
    "xdg_surface", 1,
    5, bpn_xdg_surface_requests,
    1, bpn_xdg_surface_events,
};

static const struct bpn_wl_message bpn_xdg_toplevel_requests[] = {
    { "destroy", "", bpn_xdg_null_types },
    { "set_parent", "?o", bpn_xdg_set_parent_types },
    { "set_title", "s", bpn_xdg_null_types },
    { "set_app_id", "s", bpn_xdg_null_types },
    { "show_window_menu", "ouii", bpn_xdg_null_types },
    { "move", "ou", bpn_xdg_null_types },
    { "resize", "ouu", bpn_xdg_null_types },
    { "set_max_size", "ii", bpn_xdg_null_types },
    { "set_min_size", "ii", bpn_xdg_null_types },
    { "set_maximized", "", bpn_xdg_null_types },
    { "unset_maximized", "", bpn_xdg_null_types },
    { "set_fullscreen", "?o", bpn_xdg_null_types },
    { "unset_fullscreen", "", bpn_xdg_null_types },
    { "set_minimized", "", bpn_xdg_null_types },
};

static const struct bpn_wl_message bpn_xdg_toplevel_events[] = {
    { "configure", "iia", bpn_xdg_null_types },
    { "close", "", bpn_xdg_null_types },
};

static const struct bpn_wl_interface bpn_xdg_toplevel_interface = {
    "xdg_toplevel", 1,
    14, bpn_xdg_toplevel_requests,
    2, bpn_xdg_toplevel_events,
};

#define BPN_LOAD_SYM(lib_h, dst, name) do { \
    void *_sym = dlsym((lib_h), (name)); \
    if (!_sym) return 0; \
    memcpy(&(dst), &_sym, sizeof(dst)); \
} while (0)

static int bpn_wl_load_api(BpnWlApi *api) {
    memset(api, 0, sizeof(*api));
    api->lib = dlopen("libwayland-client.so.0", RTLD_LAZY | RTLD_LOCAL);
    if (!api->lib) return 0;

    BPN_LOAD_SYM(api->lib, api->display_connect, "wl_display_connect");
    BPN_LOAD_SYM(api->lib, api->display_disconnect, "wl_display_disconnect");
    BPN_LOAD_SYM(api->lib, api->display_roundtrip, "wl_display_roundtrip");
    BPN_LOAD_SYM(api->lib, api->display_dispatch_pending, "wl_display_dispatch_pending");
    BPN_LOAD_SYM(api->lib, api->display_flush, "wl_display_flush");
    BPN_LOAD_SYM(api->lib, api->display_prepare_read, "wl_display_prepare_read");
    BPN_LOAD_SYM(api->lib, api->display_read_events, "wl_display_read_events");
    BPN_LOAD_SYM(api->lib, api->display_cancel_read, "wl_display_cancel_read");
    BPN_LOAD_SYM(api->lib, api->display_get_fd, "wl_display_get_fd");
    BPN_LOAD_SYM(api->lib, api->proxy_marshal, "wl_proxy_marshal");
    BPN_LOAD_SYM(api->lib, api->proxy_marshal_constructor, "wl_proxy_marshal_constructor");
    BPN_LOAD_SYM(api->lib, api->proxy_marshal_constructor_versioned, "wl_proxy_marshal_constructor_versioned");
    BPN_LOAD_SYM(api->lib, api->proxy_add_listener, "wl_proxy_add_listener");
    BPN_LOAD_SYM(api->lib, api->proxy_destroy, "wl_proxy_destroy");

    api->wl_registry_interface = (const struct bpn_wl_interface *)dlsym(api->lib, "wl_registry_interface");
    api->wl_compositor_interface = (const struct bpn_wl_interface *)dlsym(api->lib, "wl_compositor_interface");
    api->wl_surface_interface = (const struct bpn_wl_interface *)dlsym(api->lib, "wl_surface_interface");
    api->wl_seat_interface = (const struct bpn_wl_interface *)dlsym(api->lib, "wl_seat_interface");
    api->wl_pointer_interface = (const struct bpn_wl_interface *)dlsym(api->lib, "wl_pointer_interface");
    api->wl_keyboard_interface = (const struct bpn_wl_interface *)dlsym(api->lib, "wl_keyboard_interface");

    if (!api->wl_registry_interface || !api->wl_compositor_interface ||
        !api->wl_surface_interface || !api->wl_seat_interface ||
        !api->wl_pointer_interface || !api->wl_keyboard_interface) {
        dlclose(api->lib);
        memset(api, 0, sizeof(*api));
        return 0;
    }

    bpn_xdg_get_surface_types[1] = api->wl_surface_interface;
    return 1;
}

#endif /* __linux__ */

/* ============================================================================
 * Window struct
 * ========================================================================== */

typedef struct BpnWindow {
    uint32_t backend_kind;
#ifdef __linux__
    /* X11 state */
    Display *dpy;
    Window win;
    Atom wm_delete;
    Cursor blank_cursor;
    /* Wayland state */
    BpnWlApi wl;
    struct bpn_wl_display *wl_display;
    struct bpn_wl_proxy *wl_registry;
    struct bpn_wl_proxy *wl_compositor;
    struct bpn_wl_proxy *wl_surface;
    struct bpn_wl_proxy *xdg_wm_base;
    struct bpn_wl_proxy *xdg_surface;
    struct bpn_wl_proxy *xdg_toplevel;
    struct bpn_wl_proxy *wl_seat;
    struct bpn_wl_proxy *wl_keyboard;
    struct bpn_wl_proxy *wl_pointer;
    uint32_t wl_pointer_enter_serial;
    uint32_t wl_configured;
    int32_t wl_pending_w;
    int32_t wl_pending_h;
#elif defined(__APPLE__)
    id ns_app;
    id ns_window;
    id ns_view;
    id metal_layer;
#elif defined(_WIN32)
    HINSTANCE hinstance;
    HWND hwnd;
#endif
    uint32_t width;
    uint32_t height;
    uint64_t keys_mask;
    float mouse_x;
    float mouse_y;
    float mouse_dx;
    float mouse_dy;
    float scroll_delta;
    float last_raw_x;
    float last_raw_y;
    uint32_t has_last_raw;
    uint32_t cursor_grabbed;
    uint32_t ignore_next_warp;
    uint32_t mouse_buttons;
    uint32_t should_close;
    uint32_t resized;
} BpnWindow;

/* ============================================================================
 * Linux key mapping + Wayland listeners
 * ========================================================================== */
#ifdef __linux__

static uint64_t map_x11_keysym(KeySym ks) {
    switch (ks) {
        case XK_w: case XK_W: return BPN_BIT_W;
        case XK_s: case XK_S: return BPN_BIT_S;
        case XK_a: case XK_A: return BPN_BIT_A;
        case XK_d: case XK_D: return BPN_BIT_D;
        case XK_Up: return BPN_BIT_UP;
        case XK_Down: return BPN_BIT_DOWN;
        case XK_Left: return BPN_BIT_LEFT;
        case XK_Right: return BPN_BIT_RIGHT;
        case XK_space: return BPN_BIT_SPACE;
        case XK_Shift_L: case XK_Shift_R: return BPN_BIT_LSHIFT;
        case XK_Control_L: case XK_Control_R: return BPN_BIT_LCTRL;
        case XK_Return: return BPN_BIT_ENTER;
        case XK_Escape: return BPN_BIT_ESC;
        case XK_Tab: return BPN_BIT_TAB;
        case XK_j: case XK_J: case XK_f: case XK_F: return BPN_BIT_J;
        case XK_k: case XK_K: return BPN_BIT_K;
        case XK_e: case XK_E: return BPN_BIT_E;
        case XK_p: case XK_P: return BPN_BIT_P;
        case XK_c: case XK_C: return BPN_BIT_C;
        case XK_b: case XK_B: return BPN_BIT_B;
        case XK_g: case XK_G: return BPN_BIT_G;
        case XK_m: case XK_M: return BPN_BIT_M;
        case XK_1: return BPN_BIT_1;
        case XK_2: return BPN_BIT_2;
        case XK_3: return BPN_BIT_3;
        case XK_4: return BPN_BIT_4;
        case XK_5: return BPN_BIT_5;
        case XK_q: case XK_Q: return BPN_BIT_Q;
        case XK_r: case XK_R: return BPN_BIT_R;
        default: return 0ULL;
    }
}

/* Linux evdev / input-event-codes keycodes delivered by wl_keyboard::key */
static uint64_t map_linux_keycode(uint32_t key) {
    switch (key) {
        case 17u:  return BPN_BIT_W;      /* KEY_W */
        case 31u:  return BPN_BIT_S;      /* KEY_S */
        case 30u:  return BPN_BIT_A;      /* KEY_A */
        case 32u:  return BPN_BIT_D;      /* KEY_D */
        case 103u: return BPN_BIT_UP;     /* KEY_UP */
        case 108u: return BPN_BIT_DOWN;   /* KEY_DOWN */
        case 105u: return BPN_BIT_LEFT;   /* KEY_LEFT */
        case 106u: return BPN_BIT_RIGHT;  /* KEY_RIGHT */
        case 57u:  return BPN_BIT_SPACE;  /* KEY_SPACE */
        case 42u:  case 54u: return BPN_BIT_LSHIFT; /* KEY_LEFTSHIFT / RIGHTSHIFT */
        case 29u:  case 97u: return BPN_BIT_LCTRL;  /* KEY_LEFTCTRL / RIGHTCTRL */
        case 28u:  return BPN_BIT_ENTER;  /* KEY_ENTER */
        case 1u:   return BPN_BIT_ESC;    /* KEY_ESC */
        case 15u:  return BPN_BIT_TAB;    /* KEY_TAB */
        case 36u:  case 33u: return BPN_BIT_J;      /* KEY_J / KEY_F */
        case 37u:  return BPN_BIT_K;      /* KEY_K */
        case 18u:  return BPN_BIT_E;      /* KEY_E */
        case 25u:  return BPN_BIT_P;      /* KEY_P */
        case 46u:  return BPN_BIT_C;      /* KEY_C */
        case 48u:  return BPN_BIT_B;      /* KEY_B */
        case 34u:  return BPN_BIT_G;      /* KEY_G */
        case 50u:  return BPN_BIT_M;      /* KEY_M */
        case 2u:   return BPN_BIT_1;      /* KEY_1 */
        case 3u:   return BPN_BIT_2;      /* KEY_2 */
        case 4u:   return BPN_BIT_3;      /* KEY_3 */
        case 5u:   return BPN_BIT_4;      /* KEY_4 */
        case 6u:   return BPN_BIT_5;      /* KEY_5 */
        case 16u:  return BPN_BIT_Q;      /* KEY_Q */
        case 19u:  return BPN_BIT_R;      /* KEY_R */
        default:   return 0ULL;
    }
}

static void bpn_wl_kbd_keymap(void *data, struct bpn_wl_proxy *kbd, uint32_t fmt, int32_t fd, uint32_t size) {
    (void)data; (void)kbd; (void)fmt; (void)size;
    if (fd >= 0) close(fd);
}

static void bpn_wl_kbd_enter(void *data, struct bpn_wl_proxy *kbd, uint32_t serial, struct bpn_wl_proxy *surf, struct bpn_wl_array *keys) {
    (void)data; (void)kbd; (void)serial; (void)surf; (void)keys;
}

static void bpn_wl_kbd_leave(void *data, struct bpn_wl_proxy *kbd, uint32_t serial, struct bpn_wl_proxy *surf) {
    (void)kbd; (void)serial; (void)surf;
    BpnWindow *w = (BpnWindow *)data;
    if (w) w->keys_mask = 0ULL;
}

static void bpn_wl_kbd_key(void *data, struct bpn_wl_proxy *kbd, uint32_t serial, uint32_t time_ms, uint32_t key, uint32_t state) {
    (void)kbd; (void)serial; (void)time_ms;
    BpnWindow *w = (BpnWindow *)data;
    if (!w) return;
    uint64_t bit = map_linux_keycode(key);
    if (bit) {
        if (state != 0u) w->keys_mask |= bit;
        else w->keys_mask &= ~bit;
    }
}

static void bpn_wl_kbd_modifiers(void *data, struct bpn_wl_proxy *kbd, uint32_t serial, uint32_t dep, uint32_t lat, uint32_t lock, uint32_t grp) {
    (void)data; (void)kbd; (void)serial; (void)dep; (void)lat; (void)lock; (void)grp;
}

static void bpn_wl_kbd_repeat_info(void *data, struct bpn_wl_proxy *kbd, int32_t rate, int32_t delay) {
    (void)data; (void)kbd; (void)rate; (void)delay;
}

struct bpn_wl_keyboard_listener {
    void (*keymap)(void *, struct bpn_wl_proxy *, uint32_t, int32_t, uint32_t);
    void (*enter)(void *, struct bpn_wl_proxy *, uint32_t, struct bpn_wl_proxy *, struct bpn_wl_array *);
    void (*leave)(void *, struct bpn_wl_proxy *, uint32_t, struct bpn_wl_proxy *);
    void (*key)(void *, struct bpn_wl_proxy *, uint32_t, uint32_t, uint32_t, uint32_t);
    void (*modifiers)(void *, struct bpn_wl_proxy *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
    void (*repeat_info)(void *, struct bpn_wl_proxy *, int32_t, int32_t);
};

static const struct bpn_wl_keyboard_listener bpn_wl_kbd_listener = {
    bpn_wl_kbd_keymap,
    bpn_wl_kbd_enter,
    bpn_wl_kbd_leave,
    bpn_wl_kbd_key,
    bpn_wl_kbd_modifiers,
    bpn_wl_kbd_repeat_info,
};

static void bpn_wl_ptr_enter(void *data, struct bpn_wl_proxy *ptr, uint32_t serial, struct bpn_wl_proxy *surf, bpn_wl_fixed_t sx, bpn_wl_fixed_t sy) {
    (void)ptr; (void)surf;
    BpnWindow *w = (BpnWindow *)data;
    if (!w) return;
    w->wl_pointer_enter_serial = serial;
    float rx = (float)sx / 256.0f;
    float ry = (float)sy / 256.0f;
    w->last_raw_x = rx;
    w->last_raw_y = ry;
    w->has_last_raw = 1u;
    if (w->width > 0u && w->height > 0u) {
        w->mouse_x = (rx / (float)w->width) * 2.0f - 1.0f;
        w->mouse_y = 1.0f - (ry / (float)w->height) * 2.0f;
    }
    if (w->cursor_grabbed && w->wl_pointer) {
        w->wl.proxy_marshal(w->wl_pointer, 0u, serial, NULL, 0, 0);
    }
}

static void bpn_wl_ptr_leave(void *data, struct bpn_wl_proxy *ptr, uint32_t serial, struct bpn_wl_proxy *surf) {
    (void)ptr; (void)serial; (void)surf;
    BpnWindow *w = (BpnWindow *)data;
    if (w) w->has_last_raw = 0u;
}

static void bpn_wl_ptr_motion(void *data, struct bpn_wl_proxy *ptr, uint32_t time_ms, bpn_wl_fixed_t sx, bpn_wl_fixed_t sy) {
    (void)ptr; (void)time_ms;
    BpnWindow *w = (BpnWindow *)data;
    if (!w) return;
    float rx = (float)sx / 256.0f;
    float ry = (float)sy / 256.0f;
    if (w->width > 0u && w->height > 0u) {
        w->mouse_x = (rx / (float)w->width) * 2.0f - 1.0f;
        w->mouse_y = 1.0f - (ry / (float)w->height) * 2.0f;
    }
    if (w->has_last_raw) {
        w->mouse_dx += rx - w->last_raw_x;
        w->mouse_dy += ry - w->last_raw_y;
    }
    w->last_raw_x = rx;
    w->last_raw_y = ry;
    w->has_last_raw = 1u;
}

static void bpn_wl_ptr_button(void *data, struct bpn_wl_proxy *ptr, uint32_t serial, uint32_t time_ms, uint32_t button, uint32_t state) {
    (void)ptr; (void)serial; (void)time_ms;
    BpnWindow *w = (BpnWindow *)data;
    if (!w) return;
    /* BTN_LEFT = 0x110 (272), BTN_RIGHT = 0x111 (273) */
    if (button == 0x110u) {
        if (state != 0u) w->mouse_buttons |= 1u;
        else w->mouse_buttons &= ~1u;
    } else if (button == 0x111u) {
        if (state != 0u) w->mouse_buttons |= 2u;
        else w->mouse_buttons &= ~2u;
    }
}

static void bpn_wl_ptr_axis(void *data, struct bpn_wl_proxy *ptr, uint32_t time_ms, uint32_t axis, bpn_wl_fixed_t value) {
    (void)ptr; (void)time_ms;
    BpnWindow *w = (BpnWindow *)data;
    if (!w) return;
    if (axis == 0u) {
        float v = (float)value / 256.0f;
        /* Wayland vertical scroll positive is downward; invert to match X11 up=+1 */
        w->scroll_delta -= v * 0.1f;
    }
}

static void bpn_wl_ptr_frame(void *data, struct bpn_wl_proxy *ptr) { (void)data; (void)ptr; }
static void bpn_wl_ptr_axis_source(void *data, struct bpn_wl_proxy *ptr, uint32_t src) { (void)data; (void)ptr; (void)src; }
static void bpn_wl_ptr_axis_stop(void *data, struct bpn_wl_proxy *ptr, uint32_t t, uint32_t a) { (void)data; (void)ptr; (void)t; (void)a; }
static void bpn_wl_ptr_axis_discrete(void *data, struct bpn_wl_proxy *ptr, uint32_t a, int32_t d) { (void)data; (void)ptr; (void)a; (void)d; }
static void bpn_wl_ptr_axis_value120(void *data, struct bpn_wl_proxy *ptr, uint32_t a, int32_t v) { (void)data; (void)ptr; (void)a; (void)v; }
static void bpn_wl_ptr_axis_reldir(void *data, struct bpn_wl_proxy *ptr, uint32_t a, uint32_t d) { (void)data; (void)ptr; (void)a; (void)d; }
static void bpn_wl_ptr_warp(void *data, struct bpn_wl_proxy *ptr, bpn_wl_fixed_t x, bpn_wl_fixed_t y) { (void)data; (void)ptr; (void)x; (void)y; }

struct bpn_wl_pointer_listener {
    void (*enter)(void *, struct bpn_wl_proxy *, uint32_t, struct bpn_wl_proxy *, bpn_wl_fixed_t, bpn_wl_fixed_t);
    void (*leave)(void *, struct bpn_wl_proxy *, uint32_t, struct bpn_wl_proxy *);
    void (*motion)(void *, struct bpn_wl_proxy *, uint32_t, bpn_wl_fixed_t, bpn_wl_fixed_t);
    void (*button)(void *, struct bpn_wl_proxy *, uint32_t, uint32_t, uint32_t, uint32_t);
    void (*axis)(void *, struct bpn_wl_proxy *, uint32_t, uint32_t, bpn_wl_fixed_t);
    void (*frame)(void *, struct bpn_wl_proxy *);
    void (*axis_source)(void *, struct bpn_wl_proxy *, uint32_t);
    void (*axis_stop)(void *, struct bpn_wl_proxy *, uint32_t, uint32_t);
    void (*axis_discrete)(void *, struct bpn_wl_proxy *, uint32_t, int32_t);
    void (*axis_value120)(void *, struct bpn_wl_proxy *, uint32_t, int32_t);
    void (*axis_relative_direction)(void *, struct bpn_wl_proxy *, uint32_t, uint32_t);
    void (*warp)(void *, struct bpn_wl_proxy *, bpn_wl_fixed_t, bpn_wl_fixed_t);
};

static const struct bpn_wl_pointer_listener bpn_wl_ptr_listener = {
    bpn_wl_ptr_enter,
    bpn_wl_ptr_leave,
    bpn_wl_ptr_motion,
    bpn_wl_ptr_button,
    bpn_wl_ptr_axis,
    bpn_wl_ptr_frame,
    bpn_wl_ptr_axis_source,
    bpn_wl_ptr_axis_stop,
    bpn_wl_ptr_axis_discrete,
    bpn_wl_ptr_axis_value120,
    bpn_wl_ptr_axis_reldir,
    bpn_wl_ptr_warp,
};

static void bpn_wl_seat_caps(void *data, struct bpn_wl_proxy *seat, uint32_t caps) {
    BpnWindow *w = (BpnWindow *)data;
    if (!w) return;
    /* WL_SEAT_CAPABILITY_POINTER = 1, WL_SEAT_CAPABILITY_KEYBOARD = 2 */
    if ((caps & 1u) && !w->wl_pointer) {
        w->wl_pointer = w->wl.proxy_marshal_constructor(seat, 0u, w->wl.wl_pointer_interface, NULL);
        if (w->wl_pointer) {
            w->wl.proxy_add_listener(w->wl_pointer, (void (**)(void))&bpn_wl_ptr_listener, w);
        }
    } else if (!(caps & 1u) && w->wl_pointer) {
        w->wl.proxy_destroy(w->wl_pointer);
        w->wl_pointer = NULL;
    }

    if ((caps & 2u) && !w->wl_keyboard) {
        w->wl_keyboard = w->wl.proxy_marshal_constructor(seat, 1u, w->wl.wl_keyboard_interface, NULL);
        if (w->wl_keyboard) {
            w->wl.proxy_add_listener(w->wl_keyboard, (void (**)(void))&bpn_wl_kbd_listener, w);
        }
    } else if (!(caps & 2u) && w->wl_keyboard) {
        w->wl.proxy_destroy(w->wl_keyboard);
        w->wl_keyboard = NULL;
    }
}

static void bpn_wl_seat_name(void *data, struct bpn_wl_proxy *seat, const char *name) {
    (void)data; (void)seat; (void)name;
}

struct bpn_wl_seat_listener {
    void (*capabilities)(void *, struct bpn_wl_proxy *, uint32_t);
    void (*name)(void *, struct bpn_wl_proxy *, const char *);
};

static const struct bpn_wl_seat_listener bpn_wl_seat_listener = {
    bpn_wl_seat_caps,
    bpn_wl_seat_name,
};

static void bpn_xdg_wm_base_ping(void *data, struct bpn_wl_proxy *wm_base, uint32_t serial) {
    BpnWindow *w = (BpnWindow *)data;
    if (w) {
        w->wl.proxy_marshal(wm_base, 3u, serial);
    }
}

struct bpn_xdg_wm_base_listener {
    void (*ping)(void *, struct bpn_wl_proxy *, uint32_t);
};

static const struct bpn_xdg_wm_base_listener bpn_xdg_wm_base_listener = {
    bpn_xdg_wm_base_ping,
};

static void bpn_xdg_surface_configure(void *data, struct bpn_wl_proxy *xdg_surf, uint32_t serial) {
    BpnWindow *w = (BpnWindow *)data;
    if (!w) return;
    w->wl.proxy_marshal(xdg_surf, 4u, serial); /* ack_configure */
    if (w->wl_pending_w > 0 && w->wl_pending_h > 0) {
        uint32_t nw = (uint32_t)w->wl_pending_w;
        uint32_t nh = (uint32_t)w->wl_pending_h;
        if (nw != w->width || nh != w->height) {
            w->width = nw;
            w->height = nh;
            w->resized = 1u;
        }
        w->wl_pending_w = 0;
        w->wl_pending_h = 0;
    }
    w->wl_configured = 1u;
    if (w->wl_surface) {
        w->wl.proxy_marshal(w->wl_surface, 6u); /* wl_surface::commit */
    }
}

struct bpn_xdg_surface_listener {
    void (*configure)(void *, struct bpn_wl_proxy *, uint32_t);
};

static const struct bpn_xdg_surface_listener bpn_xdg_surface_listener = {
    bpn_xdg_surface_configure,
};

static void bpn_xdg_toplevel_configure(void *data, struct bpn_wl_proxy *tl, int32_t width, int32_t height, struct bpn_wl_array *states) {
    (void)tl; (void)states;
    BpnWindow *w = (BpnWindow *)data;
    if (!w) return;
    if (width > 0 && height > 0) {
        w->wl_pending_w = width;
        w->wl_pending_h = height;
    }
}

static void bpn_xdg_toplevel_close(void *data, struct bpn_wl_proxy *tl) {
    (void)tl;
    BpnWindow *w = (BpnWindow *)data;
    if (w) w->should_close = 1u;
}

struct bpn_xdg_toplevel_listener {
    void (*configure)(void *, struct bpn_wl_proxy *, int32_t, int32_t, struct bpn_wl_array *);
    void (*close)(void *, struct bpn_wl_proxy *);
};

static const struct bpn_xdg_toplevel_listener bpn_xdg_toplevel_listener = {
    bpn_xdg_toplevel_configure,
    bpn_xdg_toplevel_close,
};

static void bpn_wl_reg_global(void *data, struct bpn_wl_proxy *reg, uint32_t name, const char *iface, uint32_t version) {
    BpnWindow *w = (BpnWindow *)data;
    if (!w || !iface) return;
    if (strcmp(iface, "wl_compositor") == 0 && !w->wl_compositor) {
        uint32_t v = version < 4u ? version : 4u;
        w->wl_compositor = w->wl.proxy_marshal_constructor_versioned(
            reg, 0u, w->wl.wl_compositor_interface, v, name, iface, v, NULL);
    } else if (strcmp(iface, "xdg_wm_base") == 0 && !w->xdg_wm_base) {
        w->xdg_wm_base = w->wl.proxy_marshal_constructor_versioned(
            reg, 0u, &bpn_xdg_wm_base_interface, 1u, name, iface, 1u, NULL);
        if (w->xdg_wm_base) {
            w->wl.proxy_add_listener(w->xdg_wm_base, (void (**)(void))&bpn_xdg_wm_base_listener, w);
        }
    } else if (strcmp(iface, "wl_seat") == 0 && !w->wl_seat) {
        w->wl_seat = w->wl.proxy_marshal_constructor_versioned(
            reg, 0u, w->wl.wl_seat_interface, 1u, name, iface, 1u, NULL);
        if (w->wl_seat) {
            w->wl.proxy_add_listener(w->wl_seat, (void (**)(void))&bpn_wl_seat_listener, w);
        }
    }
}

static void bpn_wl_reg_global_remove(void *data, struct bpn_wl_proxy *reg, uint32_t name) {
    (void)data; (void)reg; (void)name;
}

struct bpn_wl_registry_listener {
    void (*global)(void *, struct bpn_wl_proxy *, uint32_t, const char *, uint32_t);
    void (*global_remove)(void *, struct bpn_wl_proxy *, uint32_t);
};

static const struct bpn_wl_registry_listener bpn_wl_reg_listener = {
    bpn_wl_reg_global,
    bpn_wl_reg_global_remove,
};

static void bpn_close_wayland(BpnWindow *w) {
    if (!w || !w->wl.lib) return;
    if (w->wl_keyboard) { w->wl.proxy_destroy(w->wl_keyboard); w->wl_keyboard = NULL; }
    if (w->wl_pointer) { w->wl.proxy_destroy(w->wl_pointer); w->wl_pointer = NULL; }
    if (w->wl_seat) { w->wl.proxy_destroy(w->wl_seat); w->wl_seat = NULL; }
    if (w->xdg_toplevel) {
        w->wl.proxy_marshal(w->xdg_toplevel, 0u);
        w->wl.proxy_destroy(w->xdg_toplevel);
        w->xdg_toplevel = NULL;
    }
    if (w->xdg_surface) {
        w->wl.proxy_marshal(w->xdg_surface, 0u);
        w->wl.proxy_destroy(w->xdg_surface);
        w->xdg_surface = NULL;
    }
    if (w->wl_surface) {
        w->wl.proxy_marshal(w->wl_surface, 0u);
        w->wl.proxy_destroy(w->wl_surface);
        w->wl_surface = NULL;
    }
    if (w->xdg_wm_base) {
        w->wl.proxy_marshal(w->xdg_wm_base, 0u);
        w->wl.proxy_destroy(w->xdg_wm_base);
        w->xdg_wm_base = NULL;
    }
    if (w->wl_compositor) { w->wl.proxy_destroy(w->wl_compositor); w->wl_compositor = NULL; }
    if (w->wl_registry) { w->wl.proxy_destroy(w->wl_registry); w->wl_registry = NULL; }
    if (w->wl_display) { w->wl.display_disconnect(w->wl_display); w->wl_display = NULL; }
    dlclose(w->wl.lib);
    memset(&w->wl, 0, sizeof(w->wl));
}

static BpnWindow *bpn_try_open_wayland(const char *title_buf, uint32_t width, uint32_t height) {
    const char *wl_env = getenv("WAYLAND_DISPLAY");
    if (!wl_env || wl_env[0] == '\0') return NULL;

    BpnWindow *w = (BpnWindow *)calloc(1, sizeof(BpnWindow));
    if (!w) return NULL;
    if (!bpn_wl_load_api(&w->wl)) {
        free(w);
        return NULL;
    }

    w->wl_display = w->wl.display_connect(NULL);
    if (!w->wl_display) {
        dlclose(w->wl.lib);
        free(w);
        return NULL;
    }

    w->backend_kind = BPN_BACKEND_WAYLAND;
    w->width = width;
    w->height = height;

    w->wl_registry = w->wl.proxy_marshal_constructor(
        (struct bpn_wl_proxy *)w->wl_display, 1u, w->wl.wl_registry_interface, NULL);
    if (!w->wl_registry) {
        bpn_close_wayland(w);
        free(w);
        return NULL;
    }
    w->wl.proxy_add_listener(w->wl_registry, (void (**)(void))&bpn_wl_reg_listener, w);
    w->wl.display_roundtrip(w->wl_display);

    if (!w->wl_compositor || !w->xdg_wm_base) {
        bpn_close_wayland(w);
        free(w);
        return NULL;
    }

    w->wl_surface = w->wl.proxy_marshal_constructor(
        w->wl_compositor, 0u, w->wl.wl_surface_interface, NULL);
    if (!w->wl_surface) {
        bpn_close_wayland(w);
        free(w);
        return NULL;
    }

    w->xdg_surface = w->wl.proxy_marshal_constructor(
        w->xdg_wm_base, 2u, &bpn_xdg_surface_interface, NULL, w->wl_surface);
    if (!w->xdg_surface) {
        bpn_close_wayland(w);
        free(w);
        return NULL;
    }
    w->wl.proxy_add_listener(w->xdg_surface, (void (**)(void))&bpn_xdg_surface_listener, w);

    w->xdg_toplevel = w->wl.proxy_marshal_constructor(
        w->xdg_surface, 1u, &bpn_xdg_toplevel_interface, NULL);
    if (!w->xdg_toplevel) {
        bpn_close_wayland(w);
        free(w);
        return NULL;
    }
    w->wl.proxy_add_listener(w->xdg_toplevel, (void (**)(void))&bpn_xdg_toplevel_listener, w);

    w->wl.proxy_marshal(w->xdg_toplevel, 2u, title_buf); /* set_title */
    w->wl.proxy_marshal(w->xdg_toplevel, 3u, "bloody");  /* set_app_id */
    w->wl.proxy_marshal(w->wl_surface, 6u);              /* wl_surface::commit */
    w->wl.display_roundtrip(w->wl_display);
    w->resized = 0u;

    return w;
}

/* 1x1 fully transparent cursor used to hide the pointer while grabbed on X11. */
static Cursor bpn_make_blank_cursor(Display *dpy, Window win) {
    char data[1] = { 0 };
    Pixmap blank = XCreateBitmapFromData(dpy, win, data, 1, 1);
    if (blank == None) return None;
    XColor black;
    memset(&black, 0, sizeof(black));
    Cursor cursor = XCreatePixmapCursor(dpy, blank, blank, &black, &black, 0, 0);
    XFreePixmap(dpy, blank);
    return cursor;
}

#endif /* __linux__ */

/* ============================================================================
 * macOS Cocoa + CAMetalLayer pure C11 backend
 * ========================================================================== */
#ifdef __APPLE__

typedef struct BpnNSPoint {
    double x;
    double y;
} BpnNSPoint;

typedef struct BpnNSSize {
    double width;
    double height;
} BpnNSSize;

typedef struct BpnNSRect {
    BpnNSPoint origin;
    BpnNSSize size;
} BpnNSRect;

static id bpn_msg_id(id obj, const char *sel_name) {
    return ((id (*)(id, SEL))objc_msgSend)(obj, sel_registerName(sel_name));
}

static void bpn_msg_void(id obj, const char *sel_name) {
    ((void (*)(id, SEL))objc_msgSend)(obj, sel_registerName(sel_name));
}

static void bpn_msg_void_id(id obj, const char *sel_name, id arg) {
    ((void (*)(id, SEL, id))objc_msgSend)(obj, sel_registerName(sel_name), arg);
}

static void bpn_msg_void_bool(id obj, const char *sel_name, signed char arg) {
    ((void (*)(id, SEL, signed char))objc_msgSend)(obj, sel_registerName(sel_name), arg);
}

static signed char bpn_msg_bool(id obj, const char *sel_name) {
    return ((signed char (*)(id, SEL))objc_msgSend)(obj, sel_registerName(sel_name));
}

static unsigned long bpn_msg_ulong(id obj, const char *sel_name) {
    return ((unsigned long (*)(id, SEL))objc_msgSend)(obj, sel_registerName(sel_name));
}

static unsigned short bpn_msg_ushort(id obj, const char *sel_name) {
    return ((unsigned short (*)(id, SEL))objc_msgSend)(obj, sel_registerName(sel_name));
}

static double bpn_msg_double(id obj, const char *sel_name) {
#if defined(__x86_64__)
    return ((double (*)(id, SEL))objc_msgSend_fpret)(obj, sel_registerName(sel_name));
#else
    return ((double (*)(id, SEL))objc_msgSend)(obj, sel_registerName(sel_name));
#endif
}

static BpnNSPoint bpn_msg_point(id obj, const char *sel_name) {
    return ((BpnNSPoint (*)(id, SEL))objc_msgSend)(obj, sel_registerName(sel_name));
}

static BpnNSRect bpn_msg_rect(id obj, const char *sel_name) {
#if defined(__x86_64__)
    return ((BpnNSRect (*)(id, SEL))objc_msgSend_stret)(obj, sel_registerName(sel_name));
#else
    return ((BpnNSRect (*)(id, SEL))objc_msgSend)(obj, sel_registerName(sel_name));
#endif
}

/* macOS virtual keycodes (HIToolbox/Events.h) */
static uint64_t map_macos_keycode(unsigned short kc) {
    switch (kc) {
        case 0x0Du: return BPN_BIT_W;
        case 0x01u: return BPN_BIT_S;
        case 0x00u: return BPN_BIT_A;
        case 0x02u: return BPN_BIT_D;
        case 0x7Eu: return BPN_BIT_UP;
        case 0x7Du: return BPN_BIT_DOWN;
        case 0x7Bu: return BPN_BIT_LEFT;
        case 0x7Cu: return BPN_BIT_RIGHT;
        case 0x31u: return BPN_BIT_SPACE;
        case 0x24u: return BPN_BIT_ENTER;
        case 0x35u: return BPN_BIT_ESC;
        case 0x30u: return BPN_BIT_TAB;
        case 0x26u: case 0x03u: return BPN_BIT_J;
        case 0x28u: return BPN_BIT_K;
        case 0x0Eu: return BPN_BIT_E;
        case 0x23u: return BPN_BIT_P;
        case 0x08u: return BPN_BIT_C;
        case 0x0Bu: return BPN_BIT_B;
        case 0x05u: return BPN_BIT_G;
        case 0x2Eu: return BPN_BIT_M;
        case 0x12u: return BPN_BIT_1;
        case 0x13u: return BPN_BIT_2;
        case 0x14u: return BPN_BIT_3;
        case 0x15u: return BPN_BIT_4;
        case 0x17u: return BPN_BIT_5;
        case 0x0Cu: return BPN_BIT_Q;
        case 0x0Fu: return BPN_BIT_R;
        case 0x38u: case 0x3Cu: return BPN_BIT_LSHIFT;
        case 0x3Bu: case 0x3Eu: return BPN_BIT_LCTRL;
        default: return 0ULL;
    }
}

#endif /* __APPLE__ */

/* ============================================================================
 * Windows Win32 backend
 * ========================================================================== */
#ifdef _WIN32

static uint64_t map_win32_vk(WPARAM vk) {
    switch (vk) {
        case 'W': return BPN_BIT_W;
        case 'S': return BPN_BIT_S;
        case 'A': return BPN_BIT_A;
        case 'D': return BPN_BIT_D;
        case VK_UP: return BPN_BIT_UP;
        case VK_DOWN: return BPN_BIT_DOWN;
        case VK_LEFT: return BPN_BIT_LEFT;
        case VK_RIGHT: return BPN_BIT_RIGHT;
        case VK_SPACE: return BPN_BIT_SPACE;
        case VK_RETURN: return BPN_BIT_ENTER;
        case VK_ESCAPE: return BPN_BIT_ESC;
        case VK_TAB: return BPN_BIT_TAB;
        case 'J': case 'F': return BPN_BIT_J;
        case 'K': return BPN_BIT_K;
        case 'E': return BPN_BIT_E;
        case 'P': return BPN_BIT_P;
        case 'C': return BPN_BIT_C;
        case 'B': return BPN_BIT_B;
        case 'G': return BPN_BIT_G;
        case 'M': return BPN_BIT_M;
        case '1': return BPN_BIT_1;
        case '2': return BPN_BIT_2;
        case '3': return BPN_BIT_3;
        case '4': return BPN_BIT_4;
        case '5': return BPN_BIT_5;
        case 'Q': return BPN_BIT_Q;
        case 'R': return BPN_BIT_R;
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return BPN_BIT_LSHIFT;
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return BPN_BIT_LCTRL;
        default: return 0ULL;
    }
}

static LRESULT CALLBACK bpn_win32_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    if (!w) {
        return DefWindowProcA(hwnd, msg, wp, lp);
    }
    switch (msg) {
        case WM_CLOSE:
            w->should_close = 1u;
            return 0;
        case WM_DESTROY:
            w->should_close = 1u;
            return 0;
        case WM_SIZE: {
            uint32_t nw = (uint32_t)(lp & 0xFFFFu);
            uint32_t nh = (uint32_t)((lp >> 16) & 0xFFFFu);
            if (nw > 0u && nh > 0u && (nw != w->width || nh != w->height)) {
                w->width = nw;
                w->height = nh;
                w->resized = 1u;
            }
            return 0;
        }
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            uint64_t bit = map_win32_vk(wp);
            if (bit) w->keys_mask |= bit;
            return 0;
        }
        case WM_KEYUP:
        case WM_SYSKEYUP: {
            uint64_t bit = map_win32_vk(wp);
            if (bit) w->keys_mask &= ~bit;
            return 0;
        }
        case WM_MOUSEMOVE: {
            int ix = (int)(short)(lp & 0xFFFFu);
            int iy = (int)(short)((lp >> 16) & 0xFFFFu);
            float rx = (float)ix;
            float ry = (float)iy;
            if (w->width > 0u && w->height > 0u) {
                w->mouse_x = (rx / (float)w->width) * 2.0f - 1.0f;
                w->mouse_y = 1.0f - (ry / (float)w->height) * 2.0f;
            }
            if (w->cursor_grabbed) {
                float cx = (float)(w->width / 2u);
                float cy = (float)(w->height / 2u);
                if (w->ignore_next_warp && ix == (int)cx && iy == (int)cy) {
                    w->ignore_next_warp = 0u;
                } else {
                    w->mouse_dx += rx - cx;
                    w->mouse_dy += ry - cy;
                    POINT pt;
                    pt.x = (LONG)cx;
                    pt.y = (LONG)cy;
                    ClientToScreen(hwnd, &pt);
                    SetCursorPos(pt.x, pt.y);
                    w->ignore_next_warp = 1u;
                }
            } else {
                if (w->has_last_raw) {
                    w->mouse_dx += rx - w->last_raw_x;
                    w->mouse_dy += ry - w->last_raw_y;
                }
                w->last_raw_x = rx;
                w->last_raw_y = ry;
                w->has_last_raw = 1u;
            }
            return 0;
        }
        case WM_LBUTTONDOWN: w->mouse_buttons |= 1u; return 0;
        case WM_LBUTTONUP:   w->mouse_buttons &= ~1u; return 0;
        case WM_RBUTTONDOWN: w->mouse_buttons |= 2u; return 0;
        case WM_RBUTTONUP:   w->mouse_buttons &= ~2u; return 0;
        case WM_MOUSEWHEEL: {
            short delta = (short)((wp >> 16) & 0xFFFFu);
            w->scroll_delta += (float)delta / 120.0f;
            return 0;
        }
        default:
            return DefWindowProcA(hwnd, msg, wp, lp);
    }
}

#endif /* _WIN32 */

/* ============================================================================
 * Public C ABI
 * ========================================================================== */

uint64_t bpn_window_open(const uint8_t *title, size_t title_len, uint32_t width, uint32_t height) {
    char title_buf[256];
    size_t n = title_len < 255u ? title_len : 255u;
    if (title && n > 0u) memcpy(title_buf, title, n);
    title_buf[n] = '\0';

#ifdef __linux__
    /* Prefer Wayland when WAYLAND_DISPLAY is set and libwayland-client is available. */
    BpnWindow *wl_win = bpn_try_open_wayland(title_buf, width, height);
    if (wl_win) {
        return (uint64_t)(uintptr_t)wl_win;
    }

    /* Fall back cleanly to X11 when DISPLAY is available. */
    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) return 0;

    int scr = DefaultScreen(dpy);
    Window root = RootWindow(dpy, scr);
    Window win = XCreateSimpleWindow(
        dpy, root, 64, 64, width, height, 0,
        BlackPixel(dpy, scr), BlackPixel(dpy, scr));
    if (!win) {
        XCloseDisplay(dpy);
        return 0;
    }

    XStoreName(dpy, win, title_buf);

    Atom wm_delete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(dpy, win, &wm_delete, 1);
    XSelectInput(dpy, win,
        ExposureMask | StructureNotifyMask |
        KeyPressMask | KeyReleaseMask |
        ButtonPressMask | ButtonReleaseMask | PointerMotionMask);
    XMapWindow(dpy, win);
    XFlush(dpy);

    BpnWindow *w = (BpnWindow *)calloc(1, sizeof(BpnWindow));
    if (!w) {
        XDestroyWindow(dpy, win);
        XCloseDisplay(dpy);
        return 0;
    }
    w->backend_kind = BPN_BACKEND_X11;
    w->dpy = dpy;
    w->win = win;
    w->wm_delete = wm_delete;
    w->width = width;
    w->height = height;
    return (uint64_t)(uintptr_t)w;

#elif defined(__APPLE__)
    Class cls_app = objc_getClass("NSApplication");
    Class cls_win = objc_getClass("NSWindow");
    Class cls_str = objc_getClass("NSString");
    Class cls_mtl = objc_getClass("CAMetalLayer");
    if (!cls_app || !cls_win || !cls_str || !cls_mtl) return 0;

    id app = bpn_msg_id((id)cls_app, "sharedApplication");
    if (!app) return 0;
    ((signed char (*)(id, SEL, long))objc_msgSend)(app, sel_registerName("setActivationPolicy:"), 0L);

    BpnNSRect rect = { { 100.0, 100.0 }, { (double)width, (double)height } };
    /* Titled (1) | Closable (2) | Miniaturizable (4) | Resizable (8) = 15 */
    unsigned long style = 15UL;
    id raw_win = bpn_msg_id((id)cls_win, "alloc");
    id ns_win = ((id (*)(id, SEL, BpnNSRect, unsigned long, unsigned long, signed char))objc_msgSend)(
        raw_win,
        sel_registerName("initWithContentRect:styleMask:backing:defer:"),
        rect, style, 2UL /* NSBackingStoreBuffered */, 0);
    if (!ns_win) return 0;

    bpn_msg_void_bool(ns_win, "setReleasedWhenClosed:", 0);
    id ns_title = ((id (*)(id, SEL, const char *))objc_msgSend)(
        (id)cls_str, sel_registerName("stringWithUTF8String:"), title_buf);
    if (ns_title) bpn_msg_void_id(ns_win, "setTitle:", ns_title);

    id view = bpn_msg_id(ns_win, "contentView");
    id layer = bpn_msg_id((id)cls_mtl, "layer");
    if (!view || !layer) {
        bpn_msg_void(ns_win, "close");
        return 0;
    }
    bpn_msg_void_bool(view, "setWantsLayer:", 1);
    bpn_msg_void_id(view, "setLayer:", layer);
    bpn_msg_void_bool(ns_win, "setAcceptsMouseMovedEvents:", 1);
    bpn_msg_void_id(ns_win, "makeKeyAndOrderFront:", (id)0);
    bpn_msg_void_bool(app, "activateIgnoringOtherApps:", 1);
    bpn_msg_void(app, "finishLaunching");

    BpnWindow *w = (BpnWindow *)calloc(1, sizeof(BpnWindow));
    if (!w) {
        bpn_msg_void(ns_win, "close");
        return 0;
    }
    w->backend_kind = BPN_BACKEND_METAL;
    w->ns_app = app;
    w->ns_window = ns_win;
    w->ns_view = view;
    w->metal_layer = layer;
    w->width = width;
    w->height = height;
    return (uint64_t)(uintptr_t)w;

#elif defined(_WIN32)
    HINSTANCE hinst = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = bpn_win32_wndproc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "BloodyPlatformWindow";
    RegisterClassA(&wc);

    DWORD style = WS_OVERLAPPEDWINDOW;
    RECT rc = { 0, 0, (LONG)width, (LONG)height };
    AdjustWindowRectEx(&rc, style, FALSE, 0);

    HWND hwnd = CreateWindowExA(
        0, wc.lpszClassName, title_buf, style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        NULL, NULL, hinst, NULL);
    if (!hwnd) return 0;

    BpnWindow *w = (BpnWindow *)calloc(1, sizeof(BpnWindow));
    if (!w) {
        DestroyWindow(hwnd);
        return 0;
    }
    w->backend_kind = BPN_BACKEND_WIN32;
    w->hinstance = hinst;
    w->hwnd = hwnd;
    w->width = width;
    w->height = height;
    SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)(uintptr_t)w);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    return (uint64_t)(uintptr_t)w;

#else
    (void)title_buf; (void)width; (void)height;
    return 0;
#endif
}

void bpn_window_close(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    if (!w) return;
#ifdef __linux__
    if (w->backend_kind == BPN_BACKEND_WAYLAND) {
        bpn_close_wayland(w);
    } else if (w->backend_kind == BPN_BACKEND_X11 && w->dpy) {
        if (w->cursor_grabbed) XUngrabPointer(w->dpy, CurrentTime);
        if (w->blank_cursor) XFreeCursor(w->dpy, w->blank_cursor);
        if (w->win) XDestroyWindow(w->dpy, w->win);
        XCloseDisplay(w->dpy);
    }
#elif defined(__APPLE__)
    if (w->cursor_grabbed) {
        CGAssociateMouseAndMouseCursorPosition(true);
        CGDisplayShowCursor(kCGDirectMainDisplay);
    }
    if (w->ns_window) {
        bpn_msg_void(w->ns_window, "close");
        bpn_msg_void(w->ns_window, "release");
    }
#elif defined(_WIN32)
    if (w->cursor_grabbed) {
        ClipCursor(NULL);
        ShowCursor(TRUE);
    }
    if (w->hwnd) {
        SetWindowLongPtrA(w->hwnd, GWLP_USERDATA, 0);
        DestroyWindow(w->hwnd);
    }
#endif
    free(w);
}

uint32_t bpn_window_poll(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    if (!w) return 0u;
    w->resized = 0u;
    w->mouse_dx = 0.0f;
    w->mouse_dy = 0.0f;
    w->scroll_delta = 0.0f;

#ifdef __linux__
    if (w->backend_kind == BPN_BACKEND_WAYLAND && w->wl_display) {
        w->wl.display_dispatch_pending(w->wl_display);
        w->wl.display_flush(w->wl_display);
        if (w->wl.display_prepare_read(w->wl_display) == 0) {
            struct pollfd pfd;
            pfd.fd = w->wl.display_get_fd(w->wl_display);
            pfd.events = POLLIN;
            pfd.revents = 0;
            if (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN)) {
                w->wl.display_read_events(w->wl_display);
            } else {
                w->wl.display_cancel_read(w->wl_display);
            }
        }
        w->wl.display_dispatch_pending(w->wl_display);
    } else if (w->backend_kind == BPN_BACKEND_X11 && w->dpy) {
        while (XPending(w->dpy) > 0) {
            XEvent ev;
            XNextEvent(w->dpy, &ev);
            if (ev.type == ClientMessage) {
                if ((Atom)ev.xclient.data.l[0] == w->wm_delete) {
                    w->should_close = 1u;
                }
            } else if (ev.type == ConfigureNotify) {
                uint32_t nw = (uint32_t)ev.xconfigure.width;
                uint32_t nh = (uint32_t)ev.xconfigure.height;
                if (nw > 0u && nh > 0u && (nw != w->width || nh != w->height)) {
                    w->width = nw;
                    w->height = nh;
                    w->resized = 1u;
                }
            } else if (ev.type == KeyPress) {
                KeySym ks = XLookupKeysym(&ev.xkey, 0);
                w->keys_mask |= map_x11_keysym(ks);
            } else if (ev.type == KeyRelease) {
                KeySym ks = XLookupKeysym(&ev.xkey, 0);
                w->keys_mask &= ~map_x11_keysym(ks);
            } else if (ev.type == MotionNotify) {
                float rx = (float)ev.xmotion.x;
                float ry = (float)ev.xmotion.y;
                if (w->width > 0u && w->height > 0u) {
                    w->mouse_x = (rx / (float)w->width) * 2.0f - 1.0f;
                    w->mouse_y = 1.0f - (ry / (float)w->height) * 2.0f;
                }
                if (w->cursor_grabbed) {
                    float cx = (float)w->width * 0.5f;
                    float cy = (float)w->height * 0.5f;
                    if (w->ignore_next_warp && rx == cx && ry == cy) {
                        /* Synthetic event from our own warp back to center. */
                        w->ignore_next_warp = 0u;
                    } else {
                        w->mouse_dx += rx - cx;
                        w->mouse_dy += ry - cy;
                        XWarpPointer(w->dpy, None, w->win, 0, 0, 0, 0, (int)cx, (int)cy);
                        w->ignore_next_warp = 1u;
                    }
                } else {
                    if (w->has_last_raw) {
                        w->mouse_dx += rx - w->last_raw_x;
                        w->mouse_dy += ry - w->last_raw_y;
                    }
                    w->last_raw_x = rx;
                    w->last_raw_y = ry;
                    w->has_last_raw = 1u;
                }
            } else if (ev.type == ButtonPress) {
                if (ev.xbutton.button == 1) w->mouse_buttons |= 1u;
                if (ev.xbutton.button == 3) w->mouse_buttons |= 2u;
                if (ev.xbutton.button == 4) w->scroll_delta += 1.0f;
                if (ev.xbutton.button == 5) w->scroll_delta -= 1.0f;
            } else if (ev.type == ButtonRelease) {
                if (ev.xbutton.button == 1) w->mouse_buttons &= ~1u;
                if (ev.xbutton.button == 3) w->mouse_buttons &= ~2u;
            }
        }
    }

#elif defined(__APPLE__)
    if (w->ns_app && w->ns_window) {
        Class cls_str = objc_getClass("NSString");
        id mode = ((id (*)(id, SEL, const char *))objc_msgSend)(
            (id)cls_str, sel_registerName("stringWithUTF8String:"), "kCFRunLoopDefaultMode");
        for (;;) {
            id ev = ((id (*)(id, SEL, unsigned long long, id, id, signed char))objc_msgSend)(
                w->ns_app,
                sel_registerName("nextEventMatchingMask:untilDate:inMode:dequeue:"),
                ~0ULL, (id)0, mode, 1);
            if (!ev) break;
            unsigned long etype = bpn_msg_ulong(ev, "type");
            if (etype == 10UL) { /* NSEventTypeKeyDown */
                unsigned short kc = bpn_msg_ushort(ev, "keyCode");
                w->keys_mask |= map_macos_keycode(kc);
            } else if (etype == 11UL) { /* NSEventTypeKeyUp */
                unsigned short kc = bpn_msg_ushort(ev, "keyCode");
                w->keys_mask &= ~map_macos_keycode(kc);
            } else if (etype == 12UL) { /* NSEventTypeFlagsChanged */
                unsigned long flags = bpn_msg_ulong(ev, "modifierFlags");
                if (flags & (1UL << 17)) w->keys_mask |= BPN_BIT_LSHIFT;
                else w->keys_mask &= ~BPN_BIT_LSHIFT;
                if (flags & (1UL << 18)) w->keys_mask |= BPN_BIT_LCTRL;
                else w->keys_mask &= ~BPN_BIT_LCTRL;
            } else if (etype == 1UL) { /* LeftMouseDown */
                w->mouse_buttons |= 1u;
            } else if (etype == 2UL) { /* LeftMouseUp */
                w->mouse_buttons &= ~1u;
            } else if (etype == 3UL) { /* RightMouseDown */
                w->mouse_buttons |= 2u;
            } else if (etype == 4UL) { /* RightMouseUp */
                w->mouse_buttons &= ~2u;
            } else if (etype == 5UL || etype == 6UL || etype == 7UL) { /* MouseMoved / Dragged */
                BpnNSPoint pt = bpn_msg_point(ev, "locationInWindow");
                if (w->width > 0u && w->height > 0u) {
                    w->mouse_x = ((float)pt.x / (float)w->width) * 2.0f - 1.0f;
                    w->mouse_y = ((float)pt.y / (float)w->height) * 2.0f - 1.0f;
                }
                w->mouse_dx += (float)bpn_msg_double(ev, "deltaX");
                w->mouse_dy += (float)bpn_msg_double(ev, "deltaY");
            } else if (etype == 22UL) { /* ScrollWheel */
                w->scroll_delta += (float)bpn_msg_double(ev, "scrollingDeltaY");
            }
            if (etype != 10UL && etype != 11UL) {
                bpn_msg_void_id(w->ns_app, "sendEvent:", ev);
            }
        }
        bpn_msg_void(w->ns_app, "updateWindows");

        if (!bpn_msg_bool(w->ns_window, "isVisible")) {
            w->should_close = 1u;
        } else if (w->ns_view) {
            BpnNSRect bounds = bpn_msg_rect(w->ns_view, "bounds");
            uint32_t nw = (uint32_t)bounds.size.width;
            uint32_t nh = (uint32_t)bounds.size.height;
            if (nw > 0u && nh > 0u && (nw != w->width || nh != w->height)) {
                w->width = nw;
                w->height = nh;
                w->resized = 1u;
            }
        }
    }

#elif defined(_WIN32)
    if (w->hwnd) {
        MSG msg;
        while (PeekMessageA(&msg, w->hwnd, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                w->should_close = 1u;
            } else {
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
        }
    }
#endif
    return w->should_close;
}

uint32_t bpn_window_backend_kind(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->backend_kind : BPN_BACKEND_HEADLESS;
}

uint64_t bpn_window_handle_a(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    if (!w) return 0u;
#ifdef __linux__
    if (w->backend_kind == BPN_BACKEND_WAYLAND) return (uint64_t)(uintptr_t)w->wl_display;
    if (w->backend_kind == BPN_BACKEND_X11) return (uint64_t)(uintptr_t)w->dpy;
    return 0u;
#elif defined(__APPLE__)
    return (uint64_t)(uintptr_t)w->metal_layer;
#elif defined(_WIN32)
    return (uint64_t)(uintptr_t)w->hinstance;
#else
    return 0u;
#endif
}

uint64_t bpn_window_handle_b(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    if (!w) return 0u;
#ifdef __linux__
    if (w->backend_kind == BPN_BACKEND_WAYLAND) return (uint64_t)(uintptr_t)w->wl_surface;
    if (w->backend_kind == BPN_BACKEND_X11) return (uint64_t)w->win;
    return 0u;
#elif defined(__APPLE__)
    return 0u;
#elif defined(_WIN32)
    return (uint64_t)(uintptr_t)w->hwnd;
#else
    return 0u;
#endif
}

uint64_t bpn_window_metal_layer(uint64_t win_h) {
    (void)win_h;
    return 0u;
}

uint64_t bpn_window_x11_display(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
#ifdef __linux__
    return (w && w->backend_kind == BPN_BACKEND_X11) ? (uint64_t)(uintptr_t)w->dpy : 0u;
#else
    (void)w; return 0u;
#endif
}

uint64_t bpn_window_x11_window(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
#ifdef __linux__
    return (w && w->backend_kind == BPN_BACKEND_X11) ? (uint64_t)w->win : 0u;
#else
    (void)w; return 0u;
#endif
}

uint32_t bpn_window_width(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->width : 0u;
}

uint32_t bpn_window_height(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->height : 0u;
}

uint64_t bpn_window_keys_mask(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->keys_mask : 0u;
}

float bpn_window_mouse_x(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->mouse_x : 0.0f;
}

float bpn_window_mouse_y(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->mouse_y : 0.0f;
}

uint32_t bpn_window_mouse_buttons(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->mouse_buttons : 0u;
}

uint32_t bpn_window_resized(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->resized : 0u;
}

float bpn_window_mouse_dx(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->mouse_dx : 0.0f;
}

float bpn_window_mouse_dy(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->mouse_dy : 0.0f;
}

float bpn_window_scroll_delta(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->scroll_delta : 0.0f;
}

void bpn_window_set_cursor_grab(uint64_t win_h, uint32_t grabbed) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    if (!w) return;
#ifdef __linux__
    if (w->backend_kind == BPN_BACKEND_WAYLAND) {
        w->cursor_grabbed = grabbed ? 1u : 0u;
        if (grabbed && w->wl_pointer) {
            w->wl.proxy_marshal(w->wl_pointer, 0u, w->wl_pointer_enter_serial, NULL, 0, 0);
            w->wl.display_flush(w->wl_display);
        }
        return;
    }
    if (w->backend_kind != BPN_BACKEND_X11 || !w->dpy || !w->win) return;
    if (grabbed && !w->cursor_grabbed) {
        if (!w->blank_cursor) {
            w->blank_cursor = bpn_make_blank_cursor(w->dpy, w->win);
        }
        XGrabPointer(w->dpy, w->win, False,
            ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
            GrabModeAsync, GrabModeAsync, w->win, w->blank_cursor, CurrentTime);
        w->cursor_grabbed = 1u;
        w->has_last_raw = 0u;
        w->mouse_dx = 0.0f;
        w->mouse_dy = 0.0f;
        int cx = (int)(w->width / 2u);
        int cy = (int)(w->height / 2u);
        XWarpPointer(w->dpy, None, w->win, 0, 0, 0, 0, cx, cy);
        /* Skip the synthetic motion event produced by the warp above. */
        w->ignore_next_warp = 1u;
        XFlush(w->dpy);
    } else if (!grabbed && w->cursor_grabbed) {
        XUngrabPointer(w->dpy, CurrentTime);
        XUndefineCursor(w->dpy, w->win);
        w->cursor_grabbed = 0u;
        w->ignore_next_warp = 0u;
        w->has_last_raw = 0u;
        XFlush(w->dpy);
    }
#elif defined(__APPLE__)
    if (grabbed && !w->cursor_grabbed) {
        CGAssociateMouseAndMouseCursorPosition(false);
        CGDisplayHideCursor(kCGDirectMainDisplay);
        w->cursor_grabbed = 1u;
    } else if (!grabbed && w->cursor_grabbed) {
        CGAssociateMouseAndMouseCursorPosition(true);
        CGDisplayShowCursor(kCGDirectMainDisplay);
        w->cursor_grabbed = 0u;
    }
#elif defined(_WIN32)
    if (!w->hwnd) return;
    if (grabbed && !w->cursor_grabbed) {
        RECT cr;
        GetClientRect(w->hwnd, &cr);
        POINT tl = { cr.left, cr.top };
        POINT br = { cr.right, cr.bottom };
        ClientToScreen(w->hwnd, &tl);
        ClientToScreen(w->hwnd, &br);
        RECT clip = { tl.x, tl.y, br.x, br.y };
        ClipCursor(&clip);
        ShowCursor(FALSE);
        w->cursor_grabbed = 1u;
        w->has_last_raw = 0u;
        POINT center = { (tl.x + br.x) / 2, (tl.y + br.y) / 2 };
        SetCursorPos(center.x, center.y);
        w->ignore_next_warp = 1u;
    } else if (!grabbed && w->cursor_grabbed) {
        ClipCursor(NULL);
        ShowCursor(TRUE);
        w->cursor_grabbed = 0u;
        w->ignore_next_warp = 0u;
        w->has_last_raw = 0u;
    }
#else
    (void)grabbed;
#endif
}
