#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <webgpu/webgpu.h>
#include <webgpu/wgpu.h>

/*
 * Cross-platform C11 shim implementing Bloody's gpu_api.Gpu contract over wgpu-native v29.
 * Uses WGPUBackendType_Undefined to automatically select Metal on macOS, Vulkan on Linux
 * (AMD RADV, NVIDIA, Intel, Lavapipe), and DX12/Vulkan on Windows.
 */

typedef struct BgnTexture {
    WGPUTexture texture;
    WGPUTextureView view;
    uint32_t width;
    uint32_t height;
    uint32_t format;
} BgnTexture;

typedef struct BgnDevice {
    WGPUInstance instance;
    WGPUAdapter adapter;
    WGPUDevice device;
    WGPUQueue queue;
    WGPUSampler sampler_linear;
    WGPUSampler sampler_nearest;
    WGPUSampler sampler_linear_clamp;
    WGPUSampler sampler_nearest_clamp;
    WGPUSampler sampler_comparison;
    WGPUSurface surface;
    uint32_t surface_width;
    uint32_t surface_height;
    uint32_t surface_format; /* 0 = RGBA8, 1 = BGRA8 */
    WGPUTexture current_surface_tex;
    BgnTexture surface_bgn_tex;
    uint32_t backend_type;
    uint32_t error_count;
    uint32_t has_polygon_mode_line;
    uint64_t submit_seq;
    volatile uint64_t completed_seq;
} BgnDevice;

typedef struct BgnWorkTicket {
    BgnDevice *dev;
    uint64_t seq;
} BgnWorkTicket;

typedef struct BgnBgEntry {
    uint32_t binding;
    uint32_t kind; /* 1 = buffer, 2 = texture, 3 = sampler (handle 1=linear, 0=nearest) */
    uint64_t handle;
    uint64_t offset;
    uint64_t size;
} BgnBgEntry;

#define BGN_MAX_BG_ENTRIES 16

typedef struct BgnBindGroup {
    uint32_t count;
    BgnBgEntry entries[BGN_MAX_BG_ENTRIES];
    WGPUBindGroup cached_bg;
    uint64_t cached_pipe_key;
    uint32_t cached_index;
} BgnBindGroup;

typedef struct BgnRenderPass {
    WGPUCommandEncoder encoder;
    WGPURenderPassEncoder pass;
    WGPURenderPipeline active_pipe;
} BgnRenderPass;

typedef struct BgnComputePass {
    WGPUCommandEncoder encoder;
    WGPUComputePassEncoder pass;
    WGPUComputePipeline active_pipe;
} BgnComputePass;

typedef struct BgnReadback {
    BgnDevice *dev;
    WGPUBuffer buf;
    uint64_t offset;
    uint64_t size;
    volatile uint32_t done;
    volatile uint32_t status;
} BgnReadback;

static WGPUStringView bgn_sv(const uint8_t *ptr, size_t len) {
    WGPUStringView sv;
    sv.data = (const char *)ptr;
    sv.length = len;
    return sv;
}

typedef struct BgnHandleWait {
    volatile uint32_t done;
    volatile uint32_t status;
    uint64_t handle;
} BgnHandleWait;

static void on_adapter_cb(
    WGPURequestAdapterStatus status,
    WGPUAdapter adapter,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    (void)message;
    (void)userdata2;
    BgnHandleWait *w = (BgnHandleWait *)userdata1;
    if (w) {
        w->status = (uint32_t)status;
        w->handle = (uint64_t)(uintptr_t)adapter;
        w->done = 1;
    }
}

static void on_device_cb(
    WGPURequestDeviceStatus status,
    WGPUDevice device,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    (void)message;
    (void)userdata2;
    BgnHandleWait *w = (BgnHandleWait *)userdata1;
    if (w) {
        w->status = (uint32_t)status;
        w->handle = (uint64_t)(uintptr_t)device;
        w->done = 1;
    }
}

static void on_uncaptured_error(
    WGPUDevice const *device,
    WGPUErrorType type,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    (void)device;
    (void)userdata2;
    BgnDevice *d = (BgnDevice *)userdata1;
    if (d) {
        d->error_count += 1;
    }
    fprintf(stderr, "[gpu_native wgpu error %u] %.*s\n",
            (unsigned)type, (int)message.length, message.data ? message.data : "");
}

static void on_map_cb(
    WGPUMapAsyncStatus status,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    (void)message;
    (void)userdata2;
    BgnReadback *rb = (BgnReadback *)userdata1;
    if (rb) {
        rb->status = (uint32_t)status;
        rb->done = 1;
    }
}

static void on_queue_work_done(
    WGPUQueueWorkDoneStatus status,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    (void)status;
    (void)message;
    (void)userdata2;
    BgnWorkTicket *wt = (BgnWorkTicket *)userdata1;
    if (wt) {
        if (wt->dev && wt->seq > wt->dev->completed_seq) {
            wt->dev->completed_seq = wt->seq;
        }
        free(wt);
    }
}

static WGPUTextureFormat map_tex_format(uint32_t fmt) {
    switch (fmt) {
        case 0: return WGPUTextureFormat_RGBA8Unorm;
        case 1: return WGPUTextureFormat_BGRA8Unorm;
        case 2: return WGPUTextureFormat_Depth32Float;
        case 3: return WGPUTextureFormat_RGBA16Float;
        case 4: return WGPUTextureFormat_RGBA8UnormSrgb;
        case 5: return WGPUTextureFormat_BGRA8UnormSrgb;
        case 6: return WGPUTextureFormat_R8Unorm;
        case 7: return WGPUTextureFormat_RG8Unorm;
        case 8: return WGPUTextureFormat_R32Float;
        case 9: return WGPUTextureFormat_RGBA32Float;
        case 10: return WGPUTextureFormat_Depth24PlusStencil8;
        default: return WGPUTextureFormat_RGBA8Unorm;
    }
}

static WGPUVertexFormat map_vert_format(uint32_t fmt) {
    switch (fmt) {
        case 0: return WGPUVertexFormat_Float32x2;
        case 1: return WGPUVertexFormat_Float32x3;
        case 2: return WGPUVertexFormat_Float32x4;
        case 3: return WGPUVertexFormat_Float32;
        case 4: return WGPUVertexFormat_Uint32x4;
        case 5: return WGPUVertexFormat_Unorm8x4;
        default: return WGPUVertexFormat_Float32x3;
    }
}

uint64_t bgn_init(uint32_t force_fallback) {
    BgnDevice *d = (BgnDevice *)calloc(1, sizeof(BgnDevice));
    if (!d) return 0;

    WGPUInstanceDescriptor inst_desc = WGPU_INSTANCE_DESCRIPTOR_INIT;
    d->instance = wgpuCreateInstance(&inst_desc);
    if (!d->instance) {
        free(d);
        return 0;
    }

    BgnHandleWait aw = {0, 0, 0};
    WGPURequestAdapterOptions aopts = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
    /* Let wgpu-native select Metal (macOS), Vulkan (Linux AMD/NVIDIA/Intel), or DX12 (Windows). */
    aopts.backendType = WGPUBackendType_Undefined;
    aopts.powerPreference = WGPUPowerPreference_HighPerformance;
    aopts.forceFallbackAdapter = force_fallback ? WGPU_TRUE : WGPU_FALSE;
    WGPURequestAdapterCallbackInfo acb = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
    acb.mode = WGPUCallbackMode_AllowSpontaneous;
    acb.callback = on_adapter_cb;
    acb.userdata1 = &aw;
    wgpuInstanceRequestAdapter(d->instance, &aopts, acb);

    if (!aw.done || aw.handle == 0) {
        aw.done = 0;
        aw.handle = 0;
        aopts.forceFallbackAdapter = WGPU_TRUE;
        wgpuInstanceRequestAdapter(d->instance, &aopts, acb);
    }
    if (!aw.done || aw.handle == 0) {
        wgpuInstanceRelease(d->instance);
        free(d);
        return 0;
    }
    d->adapter = (WGPUAdapter)(uintptr_t)aw.handle;

    WGPUAdapterInfo info = WGPU_ADAPTER_INFO_INIT;
    if (wgpuAdapterGetInfo(d->adapter, &info) == WGPUStatus_Success) {
        d->backend_type = (uint32_t)info.backendType;
        wgpuAdapterInfoFreeMembers(info);
    }

    BgnHandleWait dw = {0, 0, 0};
    WGPUDeviceDescriptor ddesc = WGPU_DEVICE_DESCRIPTOR_INIT;
    ddesc.label = bgn_sv((const uint8_t *)"bloody_gpu_native", 17);
    ddesc.uncapturedErrorCallbackInfo.callback = on_uncaptured_error;
    ddesc.uncapturedErrorCallbackInfo.userdata1 = d;
    WGPUFeatureName req_features[1];
    if (wgpuAdapterHasFeature(d->adapter, (WGPUFeatureName)WGPUNativeFeature_PolygonModeLine)) {
        req_features[0] = (WGPUFeatureName)WGPUNativeFeature_PolygonModeLine;
        ddesc.requiredFeatureCount = 1;
        ddesc.requiredFeatures = req_features;
        d->has_polygon_mode_line = 1u;
    }
    WGPURequestDeviceCallbackInfo dcb = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
    dcb.mode = WGPUCallbackMode_AllowSpontaneous;
    dcb.callback = on_device_cb;
    dcb.userdata1 = &dw;
    wgpuAdapterRequestDevice(d->adapter, &ddesc, dcb);

    if (!dw.done || dw.handle == 0) {
        wgpuAdapterRelease(d->adapter);
        wgpuInstanceRelease(d->instance);
        free(d);
        return 0;
    }
    d->device = (WGPUDevice)(uintptr_t)dw.handle;
    d->queue = wgpuDeviceGetQueue(d->device);

    WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sd.addressModeU = WGPUAddressMode_Repeat;
    sd.addressModeV = WGPUAddressMode_Repeat;
    sd.addressModeW = WGPUAddressMode_Repeat;
    sd.magFilter = WGPUFilterMode_Linear;
    sd.minFilter = WGPUFilterMode_Linear;
    sd.mipmapFilter = WGPUMipmapFilterMode_Linear;
    sd.maxAnisotropy = 1;
    d->sampler_linear = wgpuDeviceCreateSampler(d->device, &sd);

    sd.magFilter = WGPUFilterMode_Nearest;
    sd.minFilter = WGPUFilterMode_Nearest;
    sd.mipmapFilter = WGPUMipmapFilterMode_Nearest;
    d->sampler_nearest = wgpuDeviceCreateSampler(d->device, &sd);

    sd.addressModeU = WGPUAddressMode_ClampToEdge;
    sd.addressModeV = WGPUAddressMode_ClampToEdge;
    sd.addressModeW = WGPUAddressMode_ClampToEdge;
    d->sampler_nearest_clamp = wgpuDeviceCreateSampler(d->device, &sd);

    sd.magFilter = WGPUFilterMode_Linear;
    sd.minFilter = WGPUFilterMode_Linear;
    sd.mipmapFilter = WGPUMipmapFilterMode_Linear;
    d->sampler_linear_clamp = wgpuDeviceCreateSampler(d->device, &sd);

    sd.compare = WGPUCompareFunction_LessEqual;
    d->sampler_comparison = wgpuDeviceCreateSampler(d->device, &sd);

    return (uint64_t)(uintptr_t)d;
}

void bgn_shutdown(uint64_t dev_h) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d) return;
    if (d->device) {
        (void)(wgpuDevicePoll(d->device, WGPU_TRUE, NULL) & 1u);
    }
    if (d->surface_bgn_tex.view) {
        wgpuTextureViewRelease(d->surface_bgn_tex.view);
        d->surface_bgn_tex.view = NULL;
    }
    if (d->current_surface_tex) {
        wgpuTextureRelease(d->current_surface_tex);
        d->current_surface_tex = NULL;
    }
    if (d->surface) {
        wgpuSurfaceUnconfigure(d->surface);
        wgpuSurfaceRelease(d->surface);
        d->surface = NULL;
    }
    if (d->sampler_comparison) wgpuSamplerRelease(d->sampler_comparison);
    if (d->sampler_linear_clamp) wgpuSamplerRelease(d->sampler_linear_clamp);
    if (d->sampler_nearest_clamp) wgpuSamplerRelease(d->sampler_nearest_clamp);
    if (d->sampler_linear) wgpuSamplerRelease(d->sampler_linear);
    if (d->sampler_nearest) wgpuSamplerRelease(d->sampler_nearest);
    if (d->queue) wgpuQueueRelease(d->queue);
    if (d->device) wgpuDeviceRelease(d->device);
    if (d->adapter) wgpuAdapterRelease(d->adapter);
    if (d->instance) wgpuInstanceRelease(d->instance);
    free(d);
}

/*
 * Attaches an OS native window surface to the wgpu instance and configures its swapchain.
 * kind: 1 = Wayland (handle_a = wl_display*, handle_b = wl_surface*),
 *       2 = Xlib (handle_a = Display*, handle_b = Window),
 *       3 = MetalLayer (handle_a = CAMetalLayer*, handle_b = 0),
 *       4 = WindowsHWND (handle_a = HINSTANCE, handle_b = HWND).
 */
uint32_t bgn_attach_surface(uint64_t dev_h, uint32_t kind, uint64_t handle_a, uint64_t handle_b, uint32_t width, uint32_t height) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d || !d->instance || !d->device || width == 0 || height == 0) return 0;

    if (d->surface) {
        wgpuSurfaceUnconfigure(d->surface);
        wgpuSurfaceRelease(d->surface);
        d->surface = NULL;
    }

    WGPUSurfaceDescriptor sdesc = WGPU_SURFACE_DESCRIPTOR_INIT;
    WGPUSurfaceSourceWaylandSurface wl_src = WGPU_SURFACE_SOURCE_WAYLAND_SURFACE_INIT;
    WGPUSurfaceSourceXlibWindow xlib_src = WGPU_SURFACE_SOURCE_XLIB_WINDOW_INIT;
    WGPUSurfaceSourceMetalLayer mtl_src = WGPU_SURFACE_SOURCE_METAL_LAYER_INIT;
    WGPUSurfaceSourceWindowsHWND hwnd_src = WGPU_SURFACE_SOURCE_WINDOWS_HWND_INIT;

    if (kind == 1 && handle_a && handle_b) {
        wl_src.display = (void *)(uintptr_t)handle_a;
        wl_src.surface = (void *)(uintptr_t)handle_b;
        sdesc.nextInChain = &wl_src.chain;
    } else if (kind == 2 && handle_a && handle_b) {
        xlib_src.display = (void *)(uintptr_t)handle_a;
        xlib_src.window = (uint64_t)handle_b;
        sdesc.nextInChain = &xlib_src.chain;
    } else if (kind == 3 && handle_a) {
        mtl_src.layer = (void *)(uintptr_t)handle_a;
        sdesc.nextInChain = &mtl_src.chain;
    } else if (kind == 4 && handle_a && handle_b) {
        hwnd_src.hinstance = (void *)(uintptr_t)handle_a;
        hwnd_src.hwnd = (void *)(uintptr_t)handle_b;
        sdesc.nextInChain = &hwnd_src.chain;
    } else {
        return 0;
    }

    d->surface = wgpuInstanceCreateSurface(d->instance, &sdesc);
    if (!d->surface) return 0;

    WGPUTextureFormat chosen = WGPUTextureFormat_BGRA8Unorm;
    d->surface_format = 1;
    WGPUSurfaceCapabilities caps = WGPU_SURFACE_CAPABILITIES_INIT;
    if (wgpuSurfaceGetCapabilities(d->surface, d->adapter, &caps) == WGPUStatus_Success) {
        for (size_t i = 0; i < caps.formatCount; ++i) {
            if (caps.formats[i] == WGPUTextureFormat_RGBA8Unorm) {
                chosen = WGPUTextureFormat_RGBA8Unorm;
                d->surface_format = 0;
                break;
            }
            if (caps.formats[i] == WGPUTextureFormat_BGRA8Unorm) {
                chosen = WGPUTextureFormat_BGRA8Unorm;
                d->surface_format = 1;
            }
        }
        wgpuSurfaceCapabilitiesFreeMembers(caps);
    }

    WGPUSurfaceConfiguration cfg = WGPU_SURFACE_CONFIGURATION_INIT;
    cfg.device = d->device;
    cfg.format = chosen;
    cfg.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
    cfg.width = width;
    cfg.height = height;
    cfg.presentMode = WGPUPresentMode_Fifo;
    cfg.alphaMode = WGPUCompositeAlphaMode_Auto;
    wgpuSurfaceConfigure(d->surface, &cfg);
    d->surface_width = width;
    d->surface_height = height;
    return d->error_count == 0 ? 1u : 0u;
}

uint32_t bgn_configure_surface(uint64_t dev_h, uint32_t width, uint32_t height, uint32_t fmt, uint32_t vsync) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d || !d->surface || width == 0 || height == 0) return 0;
    WGPUSurfaceConfiguration cfg = WGPU_SURFACE_CONFIGURATION_INIT;
    cfg.device = d->device;
    cfg.format = map_tex_format(fmt);
    cfg.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
    cfg.width = width;
    cfg.height = height;
    cfg.presentMode = vsync ? WGPUPresentMode_Fifo : WGPUPresentMode_Immediate;
    cfg.alphaMode = WGPUCompositeAlphaMode_Auto;
    wgpuSurfaceConfigure(d->surface, &cfg);
    d->surface_width = width;
    d->surface_height = height;
    d->surface_format = fmt;
    return d->error_count == 0 ? 1u : 0u;
}

uint32_t bgn_surface_format(uint64_t dev_h) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    return (d && d->surface) ? d->surface_format : 0u;
}

uint32_t bgn_surface_width(uint64_t dev_h) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    return (d && d->surface && d->surface_width > 0u) ? d->surface_width : 1280u;
}

uint32_t bgn_surface_height(uint64_t dev_h) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    return (d && d->surface && d->surface_height > 0u) ? d->surface_height : 720u;
}

uint64_t bgn_acquire_swapchain(uint64_t dev_h) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d || !d->surface) return 0;
    WGPUSurfaceTexture st = WGPU_SURFACE_TEXTURE_INIT;
    wgpuSurfaceGetCurrentTexture(d->surface, &st);
    if ((st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal &&
         st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal) || !st.texture) {
        if (st.texture) wgpuTextureRelease(st.texture);
        return 0;
    }
    WGPUTextureView view = wgpuTextureCreateView(st.texture, NULL);
    if (!view) {
        wgpuTextureRelease(st.texture);
        return 0;
    }
    d->current_surface_tex = st.texture;
    d->surface_bgn_tex.texture = st.texture;
    d->surface_bgn_tex.view = view;
    d->surface_bgn_tex.width = d->surface_width;
    d->surface_bgn_tex.height = d->surface_height;
    d->surface_bgn_tex.format = d->surface_format;
    return (uint64_t)(uintptr_t)&d->surface_bgn_tex;
}

uint32_t bgn_present_swapchain(uint64_t dev_h) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d || !d->surface) return 0;
    WGPUStatus res = wgpuSurfacePresent(d->surface);
    if (res != WGPUStatus_Success) d->error_count++;
    if (d->surface_bgn_tex.view) {
        wgpuTextureViewRelease(d->surface_bgn_tex.view);
        d->surface_bgn_tex.view = NULL;
    }
    if (d->current_surface_tex) {
        wgpuTextureRelease(d->current_surface_tex);
        d->current_surface_tex = NULL;
    }
    return res == WGPUStatus_Success ? 1u : 0u;
}

uint32_t bgn_error_count(uint64_t dev_h) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    return d ? d->error_count : 0;
}

uint32_t bgn_backend_type(uint64_t dev_h) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    return d ? d->backend_type : 0;
}

uint64_t bgn_create_buffer(uint64_t dev_h, uint64_t size, uint64_t usage) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d) return 0;
    WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
    desc.size = size;
    desc.usage = (WGPUBufferUsage)usage;
    desc.mappedAtCreation = WGPU_FALSE;
    return (uint64_t)(uintptr_t)wgpuDeviceCreateBuffer(d->device, &desc);
}

void bgn_destroy_buffer(uint64_t buf_h) {
    if (buf_h) wgpuBufferRelease((WGPUBuffer)(uintptr_t)buf_h);
}

void bgn_write_buffer(uint64_t dev_h, uint64_t buf_h, uint64_t offset, const uint8_t *data, size_t len) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d || !buf_h || !data || len == 0) return;
    wgpuQueueWriteBuffer(d->queue, (WGPUBuffer)(uintptr_t)buf_h, offset, data, len);
}

uint64_t bgn_create_texture(uint64_t dev_h, uint32_t width, uint32_t height, uint32_t fmt, uint64_t usage, uint32_t mip_levels, uint32_t sample_count) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d || width == 0 || height == 0) return 0;
    WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
    desc.usage = (WGPUTextureUsage)usage;
    desc.dimension = WGPUTextureDimension_2D;
    desc.size.width = width;
    desc.size.height = height;
    desc.size.depthOrArrayLayers = 1;
    desc.format = map_tex_format(fmt);
    desc.mipLevelCount = mip_levels > 0u ? mip_levels : 1u;
    desc.sampleCount = sample_count > 0u ? sample_count : 1u;
    WGPUTexture tex = wgpuDeviceCreateTexture(d->device, &desc);
    if (!tex) return 0;
    WGPUTextureView view = wgpuTextureCreateView(tex, NULL);
    if (!view) {
        wgpuTextureRelease(tex);
        return 0;
    }
    BgnTexture *t = (BgnTexture *)calloc(1, sizeof(BgnTexture));
    t->texture = tex;
    t->view = view;
    t->width = width;
    t->height = height;
    t->format = fmt;
    return (uint64_t)(uintptr_t)t;
}

uint64_t bgn_create_texture_array(
    uint64_t dev_h,
    uint32_t width,
    uint32_t height,
    uint32_t array_layers,
    uint32_t dimension,
    uint32_t fmt,
    uint64_t usage,
    uint32_t mip_levels,
    uint32_t sample_count)
{
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d || width == 0 || height == 0 || array_layers == 0) return 0;
    uint32_t layers = (dimension == 2u) ? 6u : array_layers;
    if (dimension == 2u && array_layers != 6u) return 0;

    WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
    desc.usage = (WGPUTextureUsage)usage;
    desc.dimension = WGPUTextureDimension_2D;
    desc.size.width = width;
    desc.size.height = height;
    desc.size.depthOrArrayLayers = layers;
    desc.format = map_tex_format(fmt);
    desc.mipLevelCount = mip_levels > 0u ? mip_levels : 1u;
    desc.sampleCount = sample_count > 0u ? sample_count : 1u;
    WGPUTexture tex = wgpuDeviceCreateTexture(d->device, &desc);
    if (!tex) return 0;

    WGPUTextureViewDescriptor vdesc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    vdesc.format = desc.format;
    if (dimension == 2u) {
        vdesc.dimension = WGPUTextureViewDimension_Cube;
    } else if (dimension == 1u) {
        vdesc.dimension = WGPUTextureViewDimension_2DArray;
    } else {
        vdesc.dimension = WGPUTextureViewDimension_2D;
    }
    vdesc.baseMipLevel = 0;
    vdesc.mipLevelCount = desc.mipLevelCount;
    vdesc.baseArrayLayer = 0;
    vdesc.arrayLayerCount = layers;
    vdesc.aspect = WGPUTextureAspect_All;

    WGPUTextureView view = wgpuTextureCreateView(tex, &vdesc);
    if (!view) {
        wgpuTextureRelease(tex);
        return 0;
    }
    BgnTexture *t = (BgnTexture *)calloc(1, sizeof(BgnTexture));
    t->texture = tex;
    t->view = view;
    t->width = width;
    t->height = height;
    t->format = fmt;
    return (uint64_t)(uintptr_t)t;
}

void bgn_destroy_texture(uint64_t tex_h) {
    BgnTexture *t = (BgnTexture *)(uintptr_t)tex_h;
    if (!t) return;
    if (t->view) wgpuTextureViewRelease(t->view);
    if (t->texture) wgpuTextureRelease(t->texture);
    free(t);
}

void bgn_write_texture_rgba8(uint64_t dev_h, uint64_t tex_h, uint32_t width, uint32_t height, const uint8_t *rgba, size_t len) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    BgnTexture *t = (BgnTexture *)(uintptr_t)tex_h;
    if (!d || !t || !rgba || width == 0 || height == 0) return;
    if (len < (size_t)width * (size_t)height * 4) return;
    WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    dst.texture = t->texture;
    dst.mipLevel = 0;
    dst.aspect = WGPUTextureAspect_All;

    WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
    layout.offset = 0;
    layout.bytesPerRow = width * 4;
    layout.rowsPerImage = height;

    WGPUExtent3D ext = WGPU_EXTENT_3D_INIT;
    ext.width = width;
    ext.height = height;
    ext.depthOrArrayLayers = 1;
    wgpuQueueWriteTexture(d->queue, &dst, rgba, len, &layout, &ext);
}

uint64_t bgn_compile_shader(uint64_t dev_h, const uint8_t *wgsl, size_t len) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d || !wgsl || len == 0) return 0;
    WGPUShaderSourceWGSL src = WGPU_SHADER_SOURCE_WGSL_INIT;
    src.code = bgn_sv(wgsl, len);
    WGPUShaderModuleDescriptor desc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    desc.nextInChain = &src.chain;
    return (uint64_t)(uintptr_t)wgpuDeviceCreateShaderModule(d->device, &desc);
}

void bgn_destroy_shader(uint64_t sh_h) {
    if (sh_h) wgpuShaderModuleRelease((WGPUShaderModule)(uintptr_t)sh_h);
}

uint64_t bgn_create_render_pipeline(
    uint64_t dev_h,
    uint64_t sh_h,
    const uint8_t *vs_ptr, size_t vs_len,
    const uint8_t *fs_ptr, size_t fs_len,
    uint32_t color_fmt,
    uint32_t has_depth,
    uint32_t depth_fmt,
    uint32_t cull_back,
    uint32_t vertex_stride,
    const uint8_t *attr_bytes, size_t attr_len)
{
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d || !sh_h) return 0;

    WGPUBlendState blend = WGPU_BLEND_STATE_INIT;
    blend.color.operation = WGPUBlendOperation_Add;
    blend.color.srcFactor = WGPUBlendFactor_SrcAlpha;
    blend.color.dstFactor = (cull_back & 2u) ? WGPUBlendFactor_One : WGPUBlendFactor_OneMinusSrcAlpha;
    blend.alpha.operation = WGPUBlendOperation_Add;
    blend.alpha.srcFactor = WGPUBlendFactor_One;
    blend.alpha.dstFactor = (cull_back & 2u) ? WGPUBlendFactor_One : WGPUBlendFactor_OneMinusSrcAlpha;

    WGPUColorTargetState color_target = WGPU_COLOR_TARGET_STATE_INIT;
    color_target.format = map_tex_format(color_fmt);
    color_target.blend = &blend;
    color_target.writeMask = WGPUColorWriteMask_All;

    WGPUFragmentState frag = WGPU_FRAGMENT_STATE_INIT;
    frag.module = (WGPUShaderModule)(uintptr_t)sh_h;
    frag.entryPoint = bgn_sv(fs_ptr, fs_len);
    frag.targetCount = 1;
    frag.targets = &color_target;

    WGPUVertexAttribute attrs[16];
    WGPUVertexBufferLayout vbuf_layout = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
    uint32_t attr_count = (uint32_t)(attr_len / 12);
    if (attr_count > 16) attr_count = 16;
    for (uint32_t i = 0; i < attr_count; ++i) {
        uint32_t loc = 0, off = 0, vfmt = 0;
        memcpy(&loc, attr_bytes + i * 12 + 0, 4);
        memcpy(&off, attr_bytes + i * 12 + 4, 4);
        memcpy(&vfmt, attr_bytes + i * 12 + 8, 4);
        attrs[i].format = map_vert_format(vfmt);
        attrs[i].offset = (uint64_t)off;
        attrs[i].shaderLocation = loc;
    }

    WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    desc.layout = NULL;
    desc.vertex.module = (WGPUShaderModule)(uintptr_t)sh_h;
    desc.vertex.entryPoint = bgn_sv(vs_ptr, vs_len);
    if (vertex_stride > 0 && attr_count > 0) {
        vbuf_layout.arrayStride = (uint64_t)vertex_stride;
        vbuf_layout.stepMode = WGPUVertexStepMode_Vertex;
        vbuf_layout.attributeCount = attr_count;
        vbuf_layout.attributes = attrs;
        desc.vertex.bufferCount = 1;
        desc.vertex.buffers = &vbuf_layout;
    }

    desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    desc.primitive.frontFace = WGPUFrontFace_CCW;
    desc.primitive.cullMode = (cull_back & 1u) ? WGPUCullMode_Back : WGPUCullMode_None;
    desc.multisample.count = 1;
    desc.multisample.mask = 0xFFFFFFFFu;
    uint32_t depth_only = (cull_back & 8u) != 0u;
    uint32_t depth_write = (cull_back & 4u) == 0u;
    desc.fragment = depth_only ? NULL : &frag;

    WGPUDepthStencilState ds = WGPU_DEPTH_STENCIL_STATE_INIT;
    if (has_depth || depth_only) {
        ds.format = map_tex_format(depth_fmt);
        ds.depthWriteEnabled = (depth_write || depth_only) ? WGPUOptionalBool_True : WGPUOptionalBool_False;
        ds.depthCompare = depth_only ? WGPUCompareFunction_LessEqual : WGPUCompareFunction_Less;
        if (depth_only) {
            ds.depthBias = 2;
            ds.depthBiasSlopeScale = 2.0f;
            ds.depthBiasClamp = 0.0f;
        }
        desc.depthStencil = &ds;
    }

    return (uint64_t)(uintptr_t)wgpuDeviceCreateRenderPipeline(d->device, &desc);
}

uint64_t bgn_create_render_pipeline_ex(
    uint64_t dev_h,
    uint64_t sh_h,
    const uint8_t *vs_ptr, size_t vs_len,
    const uint8_t *fs_ptr, size_t fs_len,
    uint32_t color_fmt,
    uint32_t has_depth,
    uint32_t depth_fmt,
    uint32_t blend_mode,
    uint32_t topology,
    uint32_t polygon_mode,
    uint32_t cull_mode,
    uint32_t sample_count,
    uint32_t depth_write,
    uint32_t depth_only,
    uint32_t vertex_stride,
    const uint8_t *attr_bytes, size_t attr_len)
{
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d || !sh_h) return 0;

    WGPUBlendState blend = WGPU_BLEND_STATE_INIT;
    int use_blend = 1;
    if (blend_mode == 0u) {
        /* Opaque */
        use_blend = 0;
    } else if (blend_mode == 2u) {
        /* Additive */
        blend.color.operation = WGPUBlendOperation_Add;
        blend.color.srcFactor = WGPUBlendFactor_SrcAlpha;
        blend.color.dstFactor = WGPUBlendFactor_One;
        blend.alpha.operation = WGPUBlendOperation_Add;
        blend.alpha.srcFactor = WGPUBlendFactor_One;
        blend.alpha.dstFactor = WGPUBlendFactor_One;
    } else if (blend_mode == 3u) {
        /* Premultiplied */
        blend.color.operation = WGPUBlendOperation_Add;
        blend.color.srcFactor = WGPUBlendFactor_One;
        blend.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
        blend.alpha.operation = WGPUBlendOperation_Add;
        blend.alpha.srcFactor = WGPUBlendFactor_One;
        blend.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    } else {
        /* Alpha */
        blend.color.operation = WGPUBlendOperation_Add;
        blend.color.srcFactor = WGPUBlendFactor_SrcAlpha;
        blend.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
        blend.alpha.operation = WGPUBlendOperation_Add;
        blend.alpha.srcFactor = WGPUBlendFactor_One;
        blend.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    }

    WGPUColorTargetState color_target = WGPU_COLOR_TARGET_STATE_INIT;
    color_target.format = map_tex_format(color_fmt);
    color_target.blend = use_blend ? &blend : NULL;
    color_target.writeMask = WGPUColorWriteMask_All;

    WGPUFragmentState frag = WGPU_FRAGMENT_STATE_INIT;
    frag.module = (WGPUShaderModule)(uintptr_t)sh_h;
    frag.entryPoint = bgn_sv(fs_ptr, fs_len);
    frag.targetCount = 1;
    frag.targets = &color_target;

    WGPUVertexAttribute attrs[16];
    WGPUVertexBufferLayout vbuf_layout = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
    uint32_t attr_count = (uint32_t)(attr_len / 12);
    if (attr_count > 16) attr_count = 16;
    for (uint32_t i = 0; i < attr_count; ++i) {
        uint32_t loc = 0, off = 0, vfmt = 0;
        memcpy(&loc, attr_bytes + i * 12 + 0, 4);
        memcpy(&off, attr_bytes + i * 12 + 4, 4);
        memcpy(&vfmt, attr_bytes + i * 12 + 8, 4);
        attrs[i].format = map_vert_format(vfmt);
        attrs[i].offset = (uint64_t)off;
        attrs[i].shaderLocation = loc;
    }

    WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    desc.layout = NULL;
    desc.vertex.module = (WGPUShaderModule)(uintptr_t)sh_h;
    desc.vertex.entryPoint = bgn_sv(vs_ptr, vs_len);
    if (vertex_stride > 0 && attr_count > 0) {
        vbuf_layout.arrayStride = (uint64_t)vertex_stride;
        vbuf_layout.stepMode = WGPUVertexStepMode_Vertex;
        vbuf_layout.attributeCount = attr_count;
        vbuf_layout.attributes = attrs;
        desc.vertex.bufferCount = 1;
        desc.vertex.buffers = &vbuf_layout;
    }

    desc.primitive.topology = (topology == 1u) ? WGPUPrimitiveTopology_LineList : WGPUPrimitiveTopology_TriangleList;
    desc.primitive.frontFace = WGPUFrontFace_CCW;
    if (cull_mode == 1u) {
        desc.primitive.cullMode = WGPUCullMode_Back;
    } else if (cull_mode == 2u) {
        desc.primitive.cullMode = WGPUCullMode_Front;
    } else {
        desc.primitive.cullMode = WGPUCullMode_None;
    }

    WGPUPrimitiveStateExtras prim_extras;
    memset(&prim_extras, 0, sizeof(prim_extras));
    if (polygon_mode == 1u && d->has_polygon_mode_line) {
        prim_extras.chain.sType = (WGPUSType)WGPUSType_PrimitiveStateExtras;
        prim_extras.polygonMode = WGPUPolygonMode_Line;
        prim_extras.conservative = WGPU_FALSE;
        desc.primitive.nextInChain = &prim_extras.chain;
    }

    desc.multisample.count = sample_count > 0u ? sample_count : 1u;
    desc.multisample.mask = 0xFFFFFFFFu;
    desc.fragment = depth_only ? NULL : &frag;

    WGPUDepthStencilState ds = WGPU_DEPTH_STENCIL_STATE_INIT;
    if (has_depth || depth_only) {
        ds.format = map_tex_format(depth_fmt);
        ds.depthWriteEnabled = (depth_write || depth_only) ? WGPUOptionalBool_True : WGPUOptionalBool_False;
        ds.depthCompare = depth_only ? WGPUCompareFunction_LessEqual : WGPUCompareFunction_Less;
        if (depth_only) {
            ds.depthBias = 2;
            ds.depthBiasSlopeScale = 2.0f;
            ds.depthBiasClamp = 0.0f;
        }
        desc.depthStencil = &ds;
    }

    return (uint64_t)(uintptr_t)wgpuDeviceCreateRenderPipeline(d->device, &desc);
}

void bgn_destroy_render_pipeline(uint64_t pipe_h) {
    if (pipe_h) wgpuRenderPipelineRelease((WGPURenderPipeline)(uintptr_t)pipe_h);
}

uint64_t bgn_create_compute_pipeline(uint64_t dev_h, uint64_t sh_h, const uint8_t *entry_ptr, size_t entry_len) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d || !sh_h) return 0;
    WGPUComputePipelineDescriptor desc = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    desc.layout = NULL;
    desc.compute.module = (WGPUShaderModule)(uintptr_t)sh_h;
    desc.compute.entryPoint = bgn_sv(entry_ptr, entry_len);
    return (uint64_t)(uintptr_t)wgpuDeviceCreateComputePipeline(d->device, &desc);
}

void bgn_destroy_compute_pipeline(uint64_t pipe_h) {
    if (pipe_h) wgpuComputePipelineRelease((WGPUComputePipeline)(uintptr_t)pipe_h);
}

uint64_t bgn_bg_begin(void) {
    BgnBindGroup *bg = (BgnBindGroup *)calloc(1, sizeof(BgnBindGroup));
    return (uint64_t)(uintptr_t)bg;
}

void bgn_bg_bind_buffer(uint64_t bg_h, uint32_t binding, uint64_t buf_h, uint64_t offset, uint64_t size) {
    BgnBindGroup *bg = (BgnBindGroup *)(uintptr_t)bg_h;
    if (!bg || bg->count >= BGN_MAX_BG_ENTRIES) return;
    BgnBgEntry *e = &bg->entries[bg->count++];
    e->binding = binding;
    e->kind = 1;
    e->handle = buf_h;
    e->offset = offset;
    e->size = size;
}

void bgn_bg_bind_texture(uint64_t bg_h, uint32_t binding, uint64_t tex_h) {
    BgnBindGroup *bg = (BgnBindGroup *)(uintptr_t)bg_h;
    if (!bg || bg->count >= BGN_MAX_BG_ENTRIES) return;
    BgnBgEntry *e = &bg->entries[bg->count++];
    e->binding = binding;
    e->kind = 2;
    e->handle = tex_h;
    e->offset = 0;
    e->size = 0;
}

void bgn_bg_bind_sampler(uint64_t bg_h, uint32_t binding, uint32_t linear_filter) {
    BgnBindGroup *bg = (BgnBindGroup *)(uintptr_t)bg_h;
    if (!bg || bg->count >= BGN_MAX_BG_ENTRIES) return;
    BgnBgEntry *e = &bg->entries[bg->count++];
    e->binding = binding;
    e->kind = 3;
    e->handle = (uint64_t)linear_filter;
    e->offset = 0;
    e->size = 0;
}

uint64_t bgn_bg_build(uint64_t bg_h) {
    return bg_h;
}

void bgn_bg_discard(uint64_t bg_h) {
    BgnBindGroup *bg = (BgnBindGroup *)(uintptr_t)bg_h;
    if (!bg) return;
    if (bg->cached_bg) wgpuBindGroupRelease(bg->cached_bg);
    free(bg);
}

void bgn_bg_destroy(uint64_t bg_h) {
    bgn_bg_discard(bg_h);
}

static WGPUBindGroup ensure_bg(BgnDevice *d, BgnBindGroup *bg, WGPUBindGroupLayout layout, uint64_t pipe_key, uint32_t index) {
    if (!bg->cached_bg || bg->cached_pipe_key != pipe_key || bg->cached_index != index) {
        if (bg->cached_bg) {
            wgpuBindGroupRelease(bg->cached_bg);
            bg->cached_bg = NULL;
        }
        WGPUBindGroupEntry wentries[BGN_MAX_BG_ENTRIES];
        for (uint32_t i = 0; i < bg->count; ++i) {
            wentries[i] = (WGPUBindGroupEntry)WGPU_BIND_GROUP_ENTRY_INIT;
            wentries[i].binding = bg->entries[i].binding;
            if (bg->entries[i].kind == 1) {
                wentries[i].buffer = (WGPUBuffer)(uintptr_t)bg->entries[i].handle;
                wentries[i].offset = bg->entries[i].offset;
                wentries[i].size = bg->entries[i].size;
            } else if (bg->entries[i].kind == 2) {
                BgnTexture *t = (BgnTexture *)(uintptr_t)bg->entries[i].handle;
                wentries[i].textureView = t ? t->view : NULL;
            } else if (bg->entries[i].kind == 3) {
                switch (bg->entries[i].handle) {
                    case 0: wentries[i].sampler = d->sampler_nearest; break;
                    case 1: wentries[i].sampler = d->sampler_linear; break;
                    case 2: wentries[i].sampler = d->sampler_linear_clamp; break;
                    case 3: wentries[i].sampler = d->sampler_nearest_clamp; break;
                    case 4: wentries[i].sampler = d->sampler_comparison; break;
                    default: wentries[i].sampler = d->sampler_linear; break;
                }
            }
        }
        WGPUBindGroupDescriptor bgd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
        bgd.layout = layout;
        bgd.entryCount = bg->count;
        bgd.entries = wentries;
        bg->cached_bg = wgpuDeviceCreateBindGroup(d->device, &bgd);
        bg->cached_pipe_key = pipe_key;
        bg->cached_index = index;
    }
    return bg->cached_bg;
}

uint64_t bgn_begin_encoder(uint64_t dev_h) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d) return 0;
    WGPUCommandEncoderDescriptor desc = WGPU_COMMAND_ENCODER_DESCRIPTOR_INIT;
    return (uint64_t)(uintptr_t)wgpuDeviceCreateCommandEncoder(d->device, &desc);
}

void bgn_copy_buffer(uint64_t enc_h, uint64_t src_h, uint64_t src_off, uint64_t dst_h, uint64_t dst_off, uint64_t len) {
    if (!enc_h || !src_h || !dst_h || len == 0) return;
    wgpuCommandEncoderCopyBufferToBuffer(
        (WGPUCommandEncoder)(uintptr_t)enc_h,
        (WGPUBuffer)(uintptr_t)src_h, src_off,
        (WGPUBuffer)(uintptr_t)dst_h, dst_off, len);
}

void bgn_copy_buf_to_tex(uint64_t enc_h, uint64_t src_h, uint64_t src_off, uint32_t bpr, uint32_t rpi, uint64_t dst_tex_h) {
    BgnTexture *t = (BgnTexture *)(uintptr_t)dst_tex_h;
    if (!enc_h || !src_h || !t) return;
    WGPUTexelCopyBufferInfo src = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    src.buffer = (WGPUBuffer)(uintptr_t)src_h;
    src.layout.offset = src_off;
    src.layout.bytesPerRow = bpr;
    src.layout.rowsPerImage = rpi;

    WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    dst.texture = t->texture;
    dst.mipLevel = 0;
    dst.aspect = WGPUTextureAspect_All;

    WGPUExtent3D ext = WGPU_EXTENT_3D_INIT;
    ext.width = t->width;
    ext.height = t->height;
    ext.depthOrArrayLayers = 1;
    wgpuCommandEncoderCopyBufferToTexture((WGPUCommandEncoder)(uintptr_t)enc_h, &src, &dst, &ext);
}

void bgn_copy_tex_to_buf(uint64_t enc_h, uint64_t src_tex_h, uint64_t dst_buf_h, uint64_t dst_off, uint32_t bpr, uint32_t rpi) {
    BgnTexture *t = (BgnTexture *)(uintptr_t)src_tex_h;
    if (!enc_h || !t || !dst_buf_h) return;
    WGPUTexelCopyTextureInfo src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    src.texture = t->texture;
    src.mipLevel = 0;
    src.aspect = WGPUTextureAspect_All;

    WGPUTexelCopyBufferInfo dst = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    dst.buffer = (WGPUBuffer)(uintptr_t)dst_buf_h;
    dst.layout.offset = dst_off;
    dst.layout.bytesPerRow = bpr;
    dst.layout.rowsPerImage = rpi;

    WGPUExtent3D ext = WGPU_EXTENT_3D_INIT;
    ext.width = t->width;
    ext.height = t->height;
    ext.depthOrArrayLayers = 1;
    wgpuCommandEncoderCopyTextureToBuffer((WGPUCommandEncoder)(uintptr_t)enc_h, &src, &dst, &ext);
}

uint64_t bgn_begin_render(
    uint64_t enc_h,
    uint64_t color_tex_h,
    uint32_t load_op,
    uint32_t store_op,
    double cr, double cg, double cb, double ca,
    uint32_t has_depth,
    uint64_t depth_tex_h,
    uint32_t depth_load_op,
    uint32_t depth_store_op,
    float depth_clear)
{
    WGPUCommandEncoder enc = (WGPUCommandEncoder)(uintptr_t)enc_h;
    if (!enc) return 0;
    if (color_tex_h == 0 && !(has_depth && depth_tex_h)) return 0;

    WGPURenderPassColorAttachment color_att = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    WGPURenderPassDepthStencilAttachment depth_att = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
    WGPURenderPassDescriptor pass_desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;

    if (color_tex_h != 0) {
        BgnTexture *ct = (BgnTexture *)(uintptr_t)color_tex_h;
        color_att.view = ct->view;
        color_att.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
        color_att.loadOp = (load_op == 0) ? WGPULoadOp_Clear : WGPULoadOp_Load;
        color_att.storeOp = (store_op == 0) ? WGPUStoreOp_Store : WGPUStoreOp_Discard;
        color_att.clearValue.r = cr;
        color_att.clearValue.g = cg;
        color_att.clearValue.b = cb;
        color_att.clearValue.a = ca;
        pass_desc.colorAttachmentCount = 1;
        pass_desc.colorAttachments = &color_att;
    } else {
        pass_desc.colorAttachmentCount = 0;
        pass_desc.colorAttachments = NULL;
    }

    if (has_depth && depth_tex_h) {
        BgnTexture *dt = (BgnTexture *)(uintptr_t)depth_tex_h;
        depth_att.view = dt->view;
        depth_att.depthLoadOp = (depth_load_op == 0) ? WGPULoadOp_Clear : WGPULoadOp_Load;
        depth_att.depthStoreOp = (depth_store_op == 0) ? WGPUStoreOp_Store : WGPUStoreOp_Discard;
        depth_att.depthClearValue = depth_clear;
        if (dt->format == 10u) {
            depth_att.stencilLoadOp = WGPULoadOp_Clear;
            depth_att.stencilStoreOp = WGPUStoreOp_Discard;
            depth_att.stencilClearValue = 0u;
        }
        pass_desc.depthStencilAttachment = &depth_att;
    }

    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &pass_desc);
    BgnRenderPass *rp = (BgnRenderPass *)calloc(1, sizeof(BgnRenderPass));
    rp->encoder = enc;
    rp->pass = pass;
    return (uint64_t)(uintptr_t)rp;
}

uint64_t bgn_begin_render_msaa(
    uint64_t enc_h,
    uint64_t msaa_color_tex_h,
    uint64_t resolve_tex_h,
    uint32_t load_op,
    uint32_t store_op,
    double cr, double cg, double cb, double ca,
    uint32_t has_depth,
    uint64_t depth_tex_h,
    uint32_t depth_load_op,
    uint32_t depth_store_op,
    float depth_clear)
{
    WGPUCommandEncoder enc = (WGPUCommandEncoder)(uintptr_t)enc_h;
    if (!enc || !msaa_color_tex_h || !resolve_tex_h) return 0;

    BgnTexture *mt = (BgnTexture *)(uintptr_t)msaa_color_tex_h;
    BgnTexture *rt = (BgnTexture *)(uintptr_t)resolve_tex_h;

    WGPURenderPassColorAttachment color_att = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    color_att.view = mt->view;
    color_att.resolveTarget = rt->view;
    color_att.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    color_att.loadOp = (load_op == 0) ? WGPULoadOp_Clear : WGPULoadOp_Load;
    color_att.storeOp = (store_op == 0) ? WGPUStoreOp_Store : WGPUStoreOp_Discard;
    color_att.clearValue.r = cr;
    color_att.clearValue.g = cg;
    color_att.clearValue.b = cb;
    color_att.clearValue.a = ca;

    WGPURenderPassDepthStencilAttachment depth_att = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
    WGPURenderPassDescriptor pass_desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    pass_desc.colorAttachmentCount = 1;
    pass_desc.colorAttachments = &color_att;

    if (has_depth && depth_tex_h) {
        BgnTexture *dt = (BgnTexture *)(uintptr_t)depth_tex_h;
        depth_att.view = dt->view;
        depth_att.depthLoadOp = (depth_load_op == 0) ? WGPULoadOp_Clear : WGPULoadOp_Load;
        depth_att.depthStoreOp = (depth_store_op == 0) ? WGPUStoreOp_Store : WGPUStoreOp_Discard;
        depth_att.depthClearValue = depth_clear;
        if (dt->format == 10u) {
            depth_att.stencilLoadOp = WGPULoadOp_Clear;
            depth_att.stencilStoreOp = WGPUStoreOp_Discard;
            depth_att.stencilClearValue = 0u;
        }
        pass_desc.depthStencilAttachment = &depth_att;
    }

    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &pass_desc);
    BgnRenderPass *rp = (BgnRenderPass *)calloc(1, sizeof(BgnRenderPass));
    rp->encoder = enc;
    rp->pass = pass;
    return (uint64_t)(uintptr_t)rp;
}

void bgn_set_render_pipeline(uint64_t pass_h, uint64_t pipe_h) {
    BgnRenderPass *rp = (BgnRenderPass *)(uintptr_t)pass_h;
    if (!rp || !rp->pass || !pipe_h) return;
    rp->active_pipe = (WGPURenderPipeline)(uintptr_t)pipe_h;
    wgpuRenderPassEncoderSetPipeline(rp->pass, rp->active_pipe);
}

void bgn_set_render_bind_group(uint64_t dev_h, uint64_t pass_h, uint32_t index, uint64_t bg_h) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    BgnRenderPass *rp = (BgnRenderPass *)(uintptr_t)pass_h;
    BgnBindGroup *bg = (BgnBindGroup *)(uintptr_t)bg_h;
    if (!d || !rp || !rp->pass || !rp->active_pipe || !bg) return;

    WGPUBindGroupLayout layout = wgpuRenderPipelineGetBindGroupLayout(rp->active_pipe, index);
    WGPUBindGroup wbg = ensure_bg(d, bg, layout, (uint64_t)(uintptr_t)rp->active_pipe, index);
    wgpuBindGroupLayoutRelease(layout);
    if (wbg) {
        wgpuRenderPassEncoderSetBindGroup(rp->pass, index, wbg, 0, NULL);
    }
}

void bgn_set_vertex_buffer(uint64_t pass_h, uint32_t slot, uint64_t buf_h, uint64_t offset, uint64_t size) {
    BgnRenderPass *rp = (BgnRenderPass *)(uintptr_t)pass_h;
    if (!rp || !rp->pass || !buf_h) return;
    wgpuRenderPassEncoderSetVertexBuffer(rp->pass, slot, (WGPUBuffer)(uintptr_t)buf_h, offset, size);
}

void bgn_set_index_buffer(uint64_t pass_h, uint64_t buf_h, uint32_t fmt, uint64_t offset, uint64_t size) {
    BgnRenderPass *rp = (BgnRenderPass *)(uintptr_t)pass_h;
    if (!rp || !rp->pass || !buf_h) return;
    WGPUIndexFormat ifmt = (fmt == 0) ? WGPUIndexFormat_Uint16 : WGPUIndexFormat_Uint32;
    wgpuRenderPassEncoderSetIndexBuffer(rp->pass, (WGPUBuffer)(uintptr_t)buf_h, ifmt, offset, size);
}

void bgn_set_viewport(uint64_t pass_h, float x, float y, float w, float h, float min_depth, float max_depth) {
    BgnRenderPass *rp = (BgnRenderPass *)(uintptr_t)pass_h;
    if (!rp || !rp->pass) return;
    wgpuRenderPassEncoderSetViewport(rp->pass, x, y, w, h, min_depth, max_depth);
}

void bgn_set_scissor(uint64_t pass_h, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    BgnRenderPass *rp = (BgnRenderPass *)(uintptr_t)pass_h;
    if (!rp || !rp->pass) return;
    wgpuRenderPassEncoderSetScissorRect(rp->pass, x, y, w, h);
}

void bgn_draw(uint64_t pass_h, uint32_t vertices, uint32_t instances, uint32_t first_v, uint32_t first_i) {
    BgnRenderPass *rp = (BgnRenderPass *)(uintptr_t)pass_h;
    if (!rp || !rp->pass) return;
    wgpuRenderPassEncoderDraw(rp->pass, vertices, instances, first_v, first_i);
}

void bgn_draw_indexed(uint64_t pass_h, uint32_t indices, uint32_t instances, uint32_t first_idx, int32_t base_v, uint32_t first_i) {
    BgnRenderPass *rp = (BgnRenderPass *)(uintptr_t)pass_h;
    if (!rp || !rp->pass) return;
    wgpuRenderPassEncoderDrawIndexed(rp->pass, indices, instances, first_idx, base_v, first_i);
}

void bgn_draw_indirect(uint64_t pass_h, uint64_t buf_h, uint64_t offset) {
    BgnRenderPass *rp = (BgnRenderPass *)(uintptr_t)pass_h;
    if (!rp || !rp->pass || !buf_h) return;
    wgpuRenderPassEncoderDrawIndirect(rp->pass, (WGPUBuffer)(uintptr_t)buf_h, offset);
}

void bgn_draw_indexed_indirect(uint64_t pass_h, uint64_t buf_h, uint64_t offset) {
    BgnRenderPass *rp = (BgnRenderPass *)(uintptr_t)pass_h;
    if (!rp || !rp->pass || !buf_h) return;
    wgpuRenderPassEncoderDrawIndexedIndirect(rp->pass, (WGPUBuffer)(uintptr_t)buf_h, offset);
}

uint64_t bgn_end_render(uint64_t pass_h) {
    BgnRenderPass *rp = (BgnRenderPass *)(uintptr_t)pass_h;
    if (!rp) return 0;
    WGPUCommandEncoder enc = rp->encoder;
    if (rp->pass) {
        wgpuRenderPassEncoderEnd(rp->pass);
        wgpuRenderPassEncoderRelease(rp->pass);
    }
    free(rp);
    return (uint64_t)(uintptr_t)enc;
}

uint64_t bgn_begin_compute(uint64_t enc_h) {
    WGPUCommandEncoder enc = (WGPUCommandEncoder)(uintptr_t)enc_h;
    if (!enc) return 0;
    WGPUComputePassDescriptor desc = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, &desc);
    BgnComputePass *cp = (BgnComputePass *)calloc(1, sizeof(BgnComputePass));
    cp->encoder = enc;
    cp->pass = pass;
    return (uint64_t)(uintptr_t)cp;
}

void bgn_set_compute_pipeline(uint64_t pass_h, uint64_t pipe_h) {
    BgnComputePass *cp = (BgnComputePass *)(uintptr_t)pass_h;
    if (!cp || !cp->pass || !pipe_h) return;
    cp->active_pipe = (WGPUComputePipeline)(uintptr_t)pipe_h;
    wgpuComputePassEncoderSetPipeline(cp->pass, cp->active_pipe);
}

void bgn_set_compute_bind_group(uint64_t dev_h, uint64_t pass_h, uint32_t index, uint64_t bg_h) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    BgnComputePass *cp = (BgnComputePass *)(uintptr_t)pass_h;
    BgnBindGroup *bg = (BgnBindGroup *)(uintptr_t)bg_h;
    if (!d || !cp || !cp->pass || !cp->active_pipe || !bg) return;

    WGPUBindGroupLayout layout = wgpuComputePipelineGetBindGroupLayout(cp->active_pipe, index);
    WGPUBindGroup wbg = ensure_bg(d, bg, layout, (uint64_t)(uintptr_t)cp->active_pipe, index);
    wgpuBindGroupLayoutRelease(layout);
    if (wbg) {
        wgpuComputePassEncoderSetBindGroup(cp->pass, index, wbg, 0, NULL);
    }
}

void bgn_dispatch(uint64_t pass_h, uint32_t x, uint32_t y, uint32_t z) {
    BgnComputePass *cp = (BgnComputePass *)(uintptr_t)pass_h;
    if (!cp || !cp->pass) return;
    wgpuComputePassEncoderDispatchWorkgroups(cp->pass, x, y, z);
}

uint64_t bgn_end_compute(uint64_t pass_h) {
    BgnComputePass *cp = (BgnComputePass *)(uintptr_t)pass_h;
    if (!cp) return 0;
    WGPUCommandEncoder enc = cp->encoder;
    if (cp->pass) {
        wgpuComputePassEncoderEnd(cp->pass);
        wgpuComputePassEncoderRelease(cp->pass);
    }
    free(cp);
    return (uint64_t)(uintptr_t)enc;
}

uint64_t bgn_finish_encoder(uint64_t enc_h) {
    if (!enc_h) return 0;
    WGPUCommandEncoder enc = (WGPUCommandEncoder)(uintptr_t)enc_h;
    WGPUCommandBufferDescriptor desc = WGPU_COMMAND_BUFFER_DESCRIPTOR_INIT;
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, &desc);
    wgpuCommandEncoderRelease(enc);
    return (uint64_t)(uintptr_t)cmd;
}

void bgn_discard_encoder(uint64_t enc_h) {
    if (enc_h) wgpuCommandEncoderRelease((WGPUCommandEncoder)(uintptr_t)enc_h);
}

void bgn_discard_commands(uint64_t cmd_h) {
    if (cmd_h) wgpuCommandBufferRelease((WGPUCommandBuffer)(uintptr_t)cmd_h);
}

uint64_t bgn_submit(uint64_t dev_h, uint64_t cmd_h) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d || !cmd_h) return 0;
    WGPUCommandBuffer cmd = (WGPUCommandBuffer)(uintptr_t)cmd_h;
    wgpuQueueSubmit(d->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    uint64_t seq = ++d->submit_seq;
    BgnWorkTicket *wt = (BgnWorkTicket *)calloc(1, sizeof(BgnWorkTicket));
    if (wt) {
        wt->dev = d;
        wt->seq = seq;
        WGPUQueueWorkDoneCallbackInfo cb = WGPU_QUEUE_WORK_DONE_CALLBACK_INFO_INIT;
        cb.mode = WGPUCallbackMode_AllowSpontaneous;
        cb.callback = on_queue_work_done;
        cb.userdata1 = wt;
        wgpuQueueOnSubmittedWorkDone(d->queue, cb);
    }
    /* Non-blocking poll: advances callbacks without stalling the CPU frame pipeline. */
    (void)(wgpuDevicePoll(d->device, WGPU_FALSE, NULL) & 1u);
    return d->error_count == 0 ? seq : 0u;
}

uint32_t bgn_poll_fence(uint64_t dev_h, uint64_t seq) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d) return 0u;
    (void)(wgpuDevicePoll(d->device, WGPU_FALSE, NULL) & 1u);
    return (d->completed_seq >= seq) ? 1u : 0u;
}

uint64_t bgn_request_readback(uint64_t dev_h, uint64_t buf_h, uint64_t offset, uint64_t size) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d || !buf_h || size == 0) return 0;
    BgnReadback *rb = (BgnReadback *)calloc(1, sizeof(BgnReadback));
    rb->dev = d;
    rb->buf = (WGPUBuffer)(uintptr_t)buf_h;
    rb->offset = offset;
    rb->size = size;
    WGPUBufferMapCallbackInfo cb = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    cb.mode = WGPUCallbackMode_AllowSpontaneous;
    cb.callback = on_map_cb;
    cb.userdata1 = rb;
    wgpuBufferMapAsync(rb->buf, WGPUMapMode_Read, (size_t)offset, (size_t)size, cb);
    (void)(wgpuDevicePoll(d->device, WGPU_TRUE, NULL) & 1u);
    return (uint64_t)(uintptr_t)rb;
}

uint64_t bgn_poll_readback(uint64_t rb_h, uint8_t *dst, size_t dst_len) {
    BgnReadback *rb = (BgnReadback *)(uintptr_t)rb_h;
    if (!rb) return 0;
    if (!rb->done) {
        (void)(wgpuDevicePoll(rb->dev->device, WGPU_TRUE, NULL) & 1u);
    }
    if (!rb->done || rb->status != 1u) {
        free(rb);
        return 0;
    }
    const uint8_t *mapped = (const uint8_t *)wgpuBufferGetConstMappedRange(rb->buf, (size_t)rb->offset, (size_t)rb->size);
    size_t copy_n = rb->size < dst_len ? (size_t)rb->size : dst_len;
    if (mapped && dst && copy_n > 0) {
        memcpy(dst, mapped, copy_n);
    } else {
        copy_n = 0;
    }
    wgpuBufferUnmap(rb->buf);
    free(rb);
    return (uint64_t)copy_n;
}

void bgn_discard_readback(uint64_t rb_h) {
    BgnReadback *rb = (BgnReadback *)(uintptr_t)rb_h;
    if (!rb) return;
    if (rb->done && rb->status == 1u) {
        wgpuBufferUnmap(rb->buf);
    }
    free(rb);
}
