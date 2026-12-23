#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#ifdef __linux__
#include <X11/Xlib.h>
#include <X11/keysym.h>
#endif

/*
 * Native OS window and input event loop shim for Bloody platform_native.
 * Opens a real X11 window on Linux when DISPLAY is available, polls keyboard
 * and pointer events non-blockingly, and cleanly returns 0 on headless servers.
 */

/* Key bitmask bits shared with platform_native.blood */
#define BPN_BIT_W     (1ULL << 0)
#define BPN_BIT_S     (1ULL << 1)
#define BPN_BIT_A     (1ULL << 2)
#define BPN_BIT_D     (1ULL << 3)
#define BPN_BIT_UP    (1ULL << 4)
#define BPN_BIT_DOWN  (1ULL << 5)
#define BPN_BIT_LEFT  (1ULL << 6)
#define BPN_BIT_RIGHT (1ULL << 7)
#define BPN_BIT_SPACE (1ULL << 8)
#define BPN_BIT_ENTER (1ULL << 9)
#define BPN_BIT_ESC   (1ULL << 10)
#define BPN_BIT_J     (1ULL << 11)
#define BPN_BIT_K     (1ULL << 12)
#define BPN_BIT_E     (1ULL << 13)
#define BPN_BIT_P     (1ULL << 14)
#define BPN_BIT_1     (1ULL << 15)
#define BPN_BIT_2     (1ULL << 16)
#define BPN_BIT_3     (1ULL << 17)
#define BPN_BIT_Q     (1ULL << 18)
#define BPN_BIT_R     (1ULL << 19)

typedef struct BpnWindow {
#ifdef __linux__
    Display *dpy;
    Window win;
    Atom wm_delete;
#endif
    uint32_t width;
    uint32_t height;
    uint64_t keys_mask;
    float mouse_x;
    float mouse_y;
    uint32_t mouse_buttons;
    uint32_t should_close;
    uint32_t resized;
} BpnWindow;

#ifdef __linux__
static uint64_t map_keysym(KeySym ks) {
    switch (ks) {
        case XK_w: case XK_W: return BPN_BIT_W;
        case XK_s: case XK_S: return BPN_BIT_S;
        case XK_a: case XK_A: return BPN_BIT_A;
        case XK_d: case XK_D: return BPN_BIT_D;
        case XK_Up: return BPN_BIT_UP;
        case XK_Down: return BPN_BIT_DOWN;
        case XK_Left: return BPN_BIT_LEFT;
        case XK_Right: return BPN_BIT_RIGHT;
        case XK_space: case XK_Shift_L: case XK_Shift_R: return BPN_BIT_SPACE;
        case XK_Return: return BPN_BIT_ENTER;
        case XK_Escape: return BPN_BIT_ESC;
        case XK_j: case XK_J: case XK_f: case XK_F: return BPN_BIT_J;
        case XK_k: case XK_K: return BPN_BIT_K;
        case XK_e: case XK_E: return BPN_BIT_E;
        case XK_p: case XK_P: return BPN_BIT_P;
        case XK_1: return BPN_BIT_1;
        case XK_2: return BPN_BIT_2;
        case XK_3: return BPN_BIT_3;
        case XK_q: case XK_Q: return BPN_BIT_Q;
        case XK_r: case XK_R: return BPN_BIT_R;
        default: return 0ULL;
    }
}
#endif

uint64_t bpn_window_open(const uint8_t *title, size_t title_len, uint32_t width, uint32_t height) {
#ifdef __linux__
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

    char title_buf[256];
    size_t n = title_len < 255 ? title_len : 255;
    if (title && n > 0) memcpy(title_buf, title, n);
    title_buf[n] = '\0';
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
    w->dpy = dpy;
    w->win = win;
    w->wm_delete = wm_delete;
    w->width = width;
    w->height = height;
    return (uint64_t)(uintptr_t)w;
#else
    (void)title; (void)title_len; (void)width; (void)height;
    return 0;
#endif
}

void bpn_window_close(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    if (!w) return;
#ifdef __linux__
    if (w->dpy) {
        if (w->win) XDestroyWindow(w->dpy, w->win);
        XCloseDisplay(w->dpy);
    }
#endif
    free(w);
}

uint32_t bpn_window_poll(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    if (!w) return 0;
    w->resized = 0;
#ifdef __linux__
    while (XPending(w->dpy) > 0) {
        XEvent ev;
        XNextEvent(w->dpy, &ev);
        if (ev.type == ClientMessage) {
            if ((Atom)ev.xclient.data.l[0] == w->wm_delete) {
                w->should_close = 1;
            }
        } else if (ev.type == ConfigureNotify) {
            uint32_t nw = (uint32_t)ev.xconfigure.width;
            uint32_t nh = (uint32_t)ev.xconfigure.height;
            if (nw > 0 && nh > 0 && (nw != w->width || nh != w->height)) {
                w->width = nw;
                w->height = nh;
                w->resized = 1;
            }
        } else if (ev.type == KeyPress) {
            KeySym ks = XLookupKeysym(&ev.xkey, 0);
            w->keys_mask |= map_keysym(ks);
        } else if (ev.type == KeyRelease) {
            KeySym ks = XLookupKeysym(&ev.xkey, 0);
            w->keys_mask &= ~map_keysym(ks);
        } else if (ev.type == MotionNotify) {
            if (w->width > 0 && w->height > 0) {
                w->mouse_x = ((float)ev.xmotion.x / (float)w->width) * 2.0f - 1.0f;
                w->mouse_y = 1.0f - ((float)ev.xmotion.y / (float)w->height) * 2.0f;
            }
        } else if (ev.type == ButtonPress) {
            if (ev.xbutton.button == 1) w->mouse_buttons |= 1u;
            if (ev.xbutton.button == 3) w->mouse_buttons |= 2u;
        } else if (ev.type == ButtonRelease) {
            if (ev.xbutton.button == 1) w->mouse_buttons &= ~1u;
            if (ev.xbutton.button == 3) w->mouse_buttons &= ~2u;
        }
    }
#endif
    return w->should_close;
}

uint64_t bpn_window_metal_layer(uint64_t win_h) {
    (void)win_h;
    return 0;
}

uint64_t bpn_window_x11_display(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
#ifdef __linux__
    return w ? (uint64_t)(uintptr_t)w->dpy : 0;
#else
    (void)w; return 0;
#endif
}

uint64_t bpn_window_x11_window(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
#ifdef __linux__
    return w ? (uint64_t)w->win : 0;
#else
    (void)w; return 0;
#endif
}

uint32_t bpn_window_width(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->width : 0;
}

uint32_t bpn_window_height(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->height : 0;
}

uint64_t bpn_window_keys_mask(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->keys_mask : 0;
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
    return w ? w->mouse_buttons : 0;
}

uint32_t bpn_window_resized(uint64_t win_h) {
    BpnWindow *w = (BpnWindow *)(uintptr_t)win_h;
    return w ? w->resized : 0;
}
