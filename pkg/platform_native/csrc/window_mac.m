#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <QuartzCore/CAMetalLayer.h>

// AppKit owns the view and its layer. Blood holds the window until close.
@interface BpnMetalView : NSView
@end
@implementation BpnMetalView
- (CALayer *)makeBackingLayer { return [CAMetalLayer layer]; }
- (BOOL)wantsUpdateLayer { return YES; }
@end

// Physical key codes match the X11 input bits, independent of keyboard layout.
static uint64_t keyMask(unsigned short code) {
    switch (code) {
        case 13: return 1ull << 0;  // W
        case 1:  return 1ull << 1;  // S
        case 0:  return 1ull << 2;  // A
        case 2:  return 1ull << 3;  // D
        case 126:return 1ull << 4;  // Up
        case 125:return 1ull << 5;  // Down
        case 123:return 1ull << 6;  // Left
        case 124:return 1ull << 7;  // Right
        case 49: return 1ull << 8;  // Space
        case 36: return 1ull << 9;  // Return
        case 53: return 1ull << 10; // Escape
        case 38: return 1ull << 11; // J
        case 40: return 1ull << 12; // K
        case 3:  return 1ull << 11; // F
        case 14: return 1ull << 13; // E
        case 35: return 1ull << 14; // P
        case 18: return 1ull << 15; // 1
        case 19: return 1ull << 16; // 2
        case 20: return 1ull << 17; // 3
        case 12: return 1ull << 18; // Q
        case 15: return 1ull << 19; // R
        case 8:  return 1ull << 22; // C
        case 11: return 1ull << 23; // B
        case 5:  return 1ull << 24; // G
        case 21: return 1ull << 25; // 4
        case 23: return 1ull << 26; // 5
        case 48: return 1ull << 27; // Tab
        case 46: return 1ull << 28; // M
        default: return 0;
    }
}

@interface BpnWindow : NSWindow {
@public
    uint32_t width, height, buttons, clicks;
    uint64_t keys, pressed;
    float mouseX, mouseY, dx, dy, scroll;
    BOOL closed, resized, grabbed, wantsGrab;
}
- (void)syncSize;
- (void)grab:(BOOL)enable;
@end

@implementation BpnWindow
- (void)syncSize {
    NSView *view = self.contentView;
    NSSize size = [view convertSizeToBacking:view.bounds.size];
    if (size.width < 1 || size.height < 1) return;
    uint32_t w = (uint32_t)llround(size.width), h = (uint32_t)llround(size.height);
    resized = w != width || h != height;
    if (resized) {
        width = w;
        height = h;
        CAMetalLayer *layer = (CAMetalLayer *)view.layer;
        layer.contentsScale = self.backingScaleFactor;
        layer.drawableSize = CGSizeMake(w, h);
    }
}
- (void)grab:(BOOL)enable {
    if (enable == grabbed) return;
    if (enable) {
        if (!self.keyWindow || !NSApp.active) return;
        if (CGAssociateMouseAndMouseCursorPosition(false) != kCGErrorSuccess) return;
        [NSCursor hide];
    } else {
        CGAssociateMouseAndMouseCursorPosition(true);
        [NSCursor unhide];
    }
    grabbed = enable;
}
- (void)close {
    wantsGrab = NO;
    [self grab:NO];
    closed = YES;
    [super close];
}
- (void)resignKeyWindow {
    [self grab:NO];
    keys = pressed = buttons = clicks = 0;
    [super resignKeyWindow];
}
- (void)sendEvent:(NSEvent *)event {
    switch (event.type) {
        case NSEventTypeKeyDown:
            if (event.modifierFlags & NSEventModifierFlagCommand) {
                if (event.keyCode == 12 || event.keyCode == 13) {
                    [self performClose:nil];
                    return;
                }
                break;
            }
            keys |= keyMask(event.keyCode);
            pressed |= keyMask(event.keyCode);
            return;
        case NSEventTypeKeyUp:
            keys &= ~keyMask(event.keyCode);
            return;
        case NSEventTypeFlagsChanged:
            if (event.modifierFlags & NSEventModifierFlagShift) keys |= 1ull << 20;
            else keys &= ~(1ull << 20);
            if (event.modifierFlags & NSEventModifierFlagControl) keys |= 1ull << 21;
            else keys &= ~(1ull << 21);
            break;
        case NSEventTypeScrollWheel:
            scroll += event.scrollingDeltaY;
            break;
        case NSEventTypeMouseMoved:
        case NSEventTypeLeftMouseDown:
        case NSEventTypeLeftMouseUp:
        case NSEventTypeLeftMouseDragged:
        case NSEventTypeRightMouseDown:
        case NSEventTypeRightMouseUp:
        case NSEventTypeRightMouseDragged: {
            NSView *view = self.contentView;
            NSPoint p = [view convertPoint:event.locationInWindow fromView:nil];
            if (event.type == NSEventTypeLeftMouseUp) buttons &= ~1u;
            if (event.type == NSEventTypeRightMouseUp) buttons &= ~2u;
            if (!NSPointInRect(p, view.bounds)) break;
            if (event.type == NSEventTypeMouseMoved || event.type == NSEventTypeLeftMouseDragged ||
                event.type == NSEventTypeRightMouseDragged) {
                dx += event.deltaX;
                dy += event.deltaY;
            }
            if (event.type == NSEventTypeLeftMouseDown) { buttons |= 1u; clicks |= 1u; }
            if (event.type == NSEventTypeRightMouseDown) { buttons |= 2u; clicks |= 2u; }
            mouseX = 2 * p.x / view.bounds.size.width - 1;
            mouseY = 2 * p.y / view.bounds.size.height - 1;
            break;
        }
        default: break;
    }
    [super sendEvent:event];
}
@end

uint64_t bpn_window_open(const uint8_t *title, size_t len, uint32_t w, uint32_t h) {
    if (![NSThread isMainThread] || !w || !h) return 0;
    @autoreleasepool {
        if (!NSApp) {
            [NSApplication sharedApplication];
            [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
            [NSApp finishLaunching];
        }
        NSScreen *screen = NSScreen.mainScreen;
        if (!screen) return 0;
        // WindowConfig uses drawable pixels. AppKit uses points.
        CGFloat scale = screen.backingScaleFactor;
        NSRect rect = NSMakeRect(0, 0, w / scale, h / scale);
        NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                  NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
        BpnWindow *win = [[BpnWindow alloc] initWithContentRect:rect styleMask:style
                                    backing:NSBackingStoreBuffered defer:NO screen:screen];
        if (!win) return 0;
        win.releasedWhenClosed = NO;
        // Automated presentation tests need an unobscured drawable even if the
        // terminal regains focus between test processes.
        if (getenv("BLOODY_MACOS_TEST_WINDOW")) win.level = NSFloatingWindowLevel;
        win.title = [[[NSString alloc] initWithBytes:title length:len encoding:NSUTF8StringEncoding] autorelease] ?: @"Bloody";
        win.acceptsMouseMovedEvents = YES;
        win.contentMinSize = NSMakeSize(160, 90);
        BpnMetalView *view = [[[BpnMetalView alloc] initWithFrame:rect] autorelease];
        view.wantsLayer = YES;
        win.contentView = view;
        [win center];
        [win makeKeyAndOrderFront:nil];
        [NSApp activate];
        // Launching a CLI binary from a background terminal may leave it behind
        // the terminal window. Show it once without forcing keyboard focus.
        if (!NSApp.active) [win orderFrontRegardless];
        [win syncSize];
        return (uintptr_t)win;
    }
}

void bpn_window_close(uint64_t handle) {
    @autoreleasepool {
        BpnWindow *win = (BpnWindow *)handle;
        if (win && !win->closed) [win close];
        [win release];
    }
}

uint32_t bpn_window_poll(uint64_t handle) {
    BpnWindow *win = (BpnWindow *)handle;
    if (!win) return 0;
    @autoreleasepool {
        // Keep taps that begin and end in one frame visible to the simulation.
        win->pressed = 0;
        win->clicks = 0;
        win->dx = win->dy = win->scroll = 0;
        // AppKit can deliver the first visibility change after makeKeyAndOrderFront.
        // Limit the wait so the caller can still run timers while hidden.
        NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:0.05];
        while (!win->closed) {
            BOOL visible = (win.occlusionState & NSWindowOcclusionStateVisible) != 0;
            NSEvent *event = [NSApp nextEventMatchingMask:NSEventMaskAny
                untilDate:visible ? NSDate.distantPast : deadline inMode:NSDefaultRunLoopMode dequeue:YES];
            if (!event) break;
            [NSApp sendEvent:event];
        }
        if (!win->closed) {
            [NSApp updateWindows];
            if (!(win.occlusionState & NSWindowOcclusionStateVisible)) {
                [win grab:NO];
                return 2;
            }
            [win grab:win->wantsGrab];
            [win syncSize];
        }
        return win->closed;
    }
}

uint64_t bpn_window_metal_layer(uint64_t h) {
    return h ? (uintptr_t)((BpnWindow *)h).contentView.layer : 0;
}
uint32_t bpn_window_backend_kind(uint64_t h) { return h ? 3u : 0u; }
uint64_t bpn_window_handle_a(uint64_t h) { return bpn_window_metal_layer(h); }
uint64_t bpn_window_handle_b(uint64_t h) { (void)h; return 0; }
uint64_t bpn_window_x11_display(uint64_t h) { (void)h; return 0; }
uint64_t bpn_window_x11_window(uint64_t h) { (void)h; return 0; }
uint32_t bpn_window_width(uint64_t h) { return h ? ((BpnWindow *)h)->width : 0; }
uint32_t bpn_window_height(uint64_t h) { return h ? ((BpnWindow *)h)->height : 0; }
uint32_t bpn_window_resized(uint64_t h) { return h ? ((BpnWindow *)h)->resized : 0; }
float bpn_window_mouse_dx(uint64_t h) { return h ? ((BpnWindow *)h)->dx : 0; }
float bpn_window_mouse_dy(uint64_t h) { return h ? ((BpnWindow *)h)->dy : 0; }
float bpn_window_scroll_delta(uint64_t h) { return h ? ((BpnWindow *)h)->scroll : 0; }
void bpn_window_set_cursor_grab(uint64_t h, uint32_t enabled) {
    BpnWindow *win = (BpnWindow *)h;
    if (!win || win->closed) return;
    win->wantsGrab = enabled != 0;
    [win grab:win->wantsGrab];
}
uint64_t bpn_window_keys_mask(uint64_t h) {
    BpnWindow *win = (BpnWindow *)h;
    return win ? win->keys | win->pressed : 0;
}
float bpn_window_mouse_x(uint64_t h) { return h ? ((BpnWindow *)h)->mouseX : 0; }
float bpn_window_mouse_y(uint64_t h) { return h ? ((BpnWindow *)h)->mouseY : 0; }
uint32_t bpn_window_mouse_buttons(uint64_t h) {
    BpnWindow *win = (BpnWindow *)h;
    return win ? win->buttons | win->clicks : 0;
}
