#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#else
#include <pthread.h>
#endif

#ifdef __linux__
#include <dlfcn.h>
#include <unistd.h>
#include <alsa/asoundlib.h>
#elif defined(__APPLE__)
#include <AudioToolbox/AudioToolbox.h>
#endif

/*
 * Cross-platform real-time polyphonic native audio backend for Bloody.
 * Backends:
 *   0 = headless (software mix_block only)
 *   1 = Linux PipeWire / PulseAudio (runtime-loaded libpulse-simple.so.0)
 *   2 = Linux ALSA (snd_pcm)
 *   3 = macOS CoreAudio (AudioQueue)
 *   4 = Windows waveOut / WASAPI
 *
 * Implements audio_api.Audio with 64 voices, sampled PCM clips (up to 64 clips),
 * persistent per-bus looping tracks (set_track), linear pitch resampling, stereo
 * panning, ADSR envelopes, 4 bus volumes, and per-bus DSP effects (low-pass, delay).
 */

#define BAN_MAX_VOICES 64
#define BAN_MAX_CLIPS 64
#define BAN_MAX_BUSES 4
#define BAN_SAMPLE_RATE 48000u
#define BAN_PERIOD_FRAMES 1024u
#define BAN_SUBBLOCK_FRAMES 256u
#define BAN_DELAY_BUF_FRAMES 24000u

#define BAN_FX_NONE 0u
#define BAN_FX_LOWPASS 1u
#define BAN_FX_DELAY 2u

#define BAN_BACKEND_HEADLESS  0u
#define BAN_BACKEND_PIPEWIRE  1u
#define BAN_BACKEND_ALSA      2u
#define BAN_BACKEND_COREAUDIO 3u
#define BAN_BACKEND_WASAPI    4u

#ifdef _WIN32
typedef CRITICAL_SECTION BanMutex;
static void ban_mutex_init(BanMutex *m) { InitializeCriticalSection(m); }
static void ban_mutex_destroy(BanMutex *m) { DeleteCriticalSection(m); }
static void ban_mutex_lock(BanMutex *m) { EnterCriticalSection(m); }
static void ban_mutex_unlock(BanMutex *m) { LeaveCriticalSection(m); }
#else
typedef pthread_mutex_t BanMutex;
static void ban_mutex_init(BanMutex *m) { pthread_mutex_init(m, NULL); }
static void ban_mutex_destroy(BanMutex *m) { pthread_mutex_destroy(m); }
static void ban_mutex_lock(BanMutex *m) { pthread_mutex_lock(m); }
static void ban_mutex_unlock(BanMutex *m) { pthread_mutex_unlock(m); }
#endif

#ifdef __linux__
/* Minimal PulseAudio simple API ABI (compatible with PipeWire pipewire-pulse). */
typedef struct ban_pa_simple ban_pa_simple;

typedef struct ban_pa_sample_spec {
    int format;
    uint32_t rate;
    uint8_t channels;
} ban_pa_sample_spec;

typedef struct ban_pa_buffer_attr {
    uint32_t maxlength;
    uint32_t tlength;
    uint32_t prebuf;
    uint32_t minreq;
    uint32_t fragsize;
} ban_pa_buffer_attr;

typedef struct BanPulseApi {
    void *lib;
    ban_pa_simple *(*simple_new)(
        const char *server,
        const char *name,
        int dir,
        const char *dev,
        const char *stream_name,
        const ban_pa_sample_spec *ss,
        const void *map,
        const ban_pa_buffer_attr *attr,
        int *error);
    int (*simple_write)(ban_pa_simple *s, const void *data, size_t bytes, int *error);
    void (*simple_free)(ban_pa_simple *s);
} BanPulseApi;
#endif

typedef struct BanClip {
    uint32_t id;
    uint32_t in_use;
    uint32_t sample_rate;
    uint32_t channels;
    size_t num_frames;
    float *samples;
} BanClip;

typedef struct BanVoice {
    uint32_t id;
    uint32_t active;
    uint32_t is_clip;
    uint32_t sound_id;
    uint32_t clip_id;
    uint32_t bus; /* 0 = sfx, 1 = music, 2 = voice, 3 = ambient */
    float freq_hz;
    float gain;
    float pan;
    float pitch;
    float duration_sec;
    float elapsed_sec;
    double playhead_frames;
    uint32_t looping;
    uint32_t wave_kind; /* 0 = tri, 1 = sine, 2 = saw, 3 = square */
} BanVoice;

typedef struct BanTrack {
    uint32_t active;
    uint32_t track_id;
    float gain;
    double phase;
    double playhead_frames;
} BanTrack;

typedef struct BanBusFx {
    uint32_t kind;
    float p0;
    float p1;
    float p2;
    float lp_l;
    float lp_r;
    float *delay_l;
    float *delay_r;
    uint32_t delay_pos;
} BanBusFx;

typedef struct BanDevice {
    BanMutex mu;
#ifndef _WIN32
    pthread_t thread;
#else
    HANDLE thread;
    HANDLE wave_event;
    HWAVEOUT wave_out;
    WAVEHDR wave_hdrs[3];
    int16_t wave_bufs[3][BAN_PERIOD_FRAMES * 2u];
#endif
    volatile int running;
    int has_hw;
    uint32_t backend_code;
#ifdef __linux__
    BanPulseApi pa;
    ban_pa_simple *pa_stream;
    snd_pcm_t *pcm;
#elif defined(__APPLE__)
    AudioQueueRef aq;
    AudioQueueBufferRef aq_bufs[3];
#endif
    uint32_t sample_rate;
    uint32_t next_voice;
    uint32_t next_clip;
    uint64_t total_played;
    float master_gain;
    float bus_gain[BAN_MAX_BUSES];
    BanBusFx bus_fx[BAN_MAX_BUSES];
    BanTrack tracks[BAN_MAX_BUSES];
    BanVoice voices[BAN_MAX_VOICES];
    BanClip clips[BAN_MAX_CLIPS];
} BanDevice;

static float ban_osc(uint32_t kind, float phase) {
    float p = phase - floorf(phase);
    switch (kind) {
        case 1: return sinf(p * 6.283185307f);
        case 2: return p * 2.0f - 1.0f;
        case 3: return p < 0.5f ? 0.8f : -0.8f;
        default: return p < 0.5f ? (p * 4.0f - 1.0f) : (3.0f - p * 4.0f);
    }
}

static BanClip *ban_find_clip(BanDevice *d, uint32_t clip_id) {
    for (int i = 0; i < BAN_MAX_CLIPS; ++i) {
        if (d->clips[i].in_use && d->clips[i].id == clip_id) {
            return &d->clips[i];
        }
    }
    return NULL;
}

static void ban_sample_clip_frame(const BanClip *clip, double ph, uint32_t looping, float *out_l, float *out_r) {
    size_t i0 = (size_t)ph;
    if (i0 >= clip->num_frames) i0 = clip->num_frames - 1u;
    float frac = (float)(ph - (double)i0);
    size_t i1 = (i0 + 1u < clip->num_frames) ? (i0 + 1u) : (looping ? 0u : i0);
    uint32_t ch = clip->channels > 0u ? clip->channels : 1u;
    if (ch == 1u) {
        float a = clip->samples[i0];
        float b = clip->samples[i1];
        float s = a + (b - a) * frac;
        *out_l = s;
        *out_r = s;
    } else {
        float a0 = clip->samples[i0 * ch];
        float b0 = clip->samples[i1 * ch];
        float a1 = clip->samples[i0 * ch + 1u];
        float b1 = clip->samples[i1 * ch + 1u];
        *out_l = a0 + (b0 - a0) * frac;
        *out_r = a1 + (b1 - a1) * frac;
    }
}

static uint64_t ban_mix_locked(BanDevice *d, uint32_t sr, float *out_stereo, uint64_t frames) {
    memset(out_stereo, 0, (size_t)(frames * 2u) * sizeof(float));
    if (sr == 0 || frames == 0) return 0;
    float dt = 1.0f / (float)sr;

    float bus_l[BAN_MAX_BUSES][BAN_SUBBLOCK_FRAMES];
    float bus_r[BAN_MAX_BUSES][BAN_SUBBLOCK_FRAMES];

    static const float track_roots[8] = {
        110.00f, 123.47f, 130.81f, 146.83f, 164.81f, 174.61f, 196.00f, 220.00f
    };

    uint64_t done_frames = 0;
    while (done_frames < frames) {
        uint64_t chunk = frames - done_frames;
        if (chunk > BAN_SUBBLOCK_FRAMES) chunk = BAN_SUBBLOCK_FRAMES;

        for (int b = 0; b < BAN_MAX_BUSES; ++b) {
            memset(bus_l[b], 0, (size_t)chunk * sizeof(float));
            memset(bus_r[b], 0, (size_t)chunk * sizeof(float));
        }

        /* Mix active one-shot / looping voices */
        for (int i = 0; i < BAN_MAX_VOICES; ++i) {
            BanVoice *v = &d->voices[i];
            if (!v->active) continue;
            uint32_t bi = v->bus < BAN_MAX_BUSES ? v->bus : 0u;
            float pan_l = v->pan > 0.0f ? (1.0f - v->pan) : 1.0f;
            float pan_r = v->pan < 0.0f ? (1.0f + v->pan) : 1.0f;

            if (!v->is_clip) {
                float t = v->elapsed_sec;
                for (uint64_t f = 0; f < chunk; ++f) {
                    if (!v->looping && t >= v->duration_sec) break;
                    float env = 1.0f;
                    if (t < 0.004f) env = t / 0.004f;
                    if (!v->looping && v->duration_sec > 0.01f && t > v->duration_sec - 0.01f) {
                        float rem = (v->duration_sec - t) / 0.01f;
                        if (rem < env) env = rem < 0.0f ? 0.0f : rem;
                    }
                    float s = ban_osc(v->wave_kind, t * v->freq_hz) * v->gain * env;
                    bus_l[bi][f] += s * pan_l;
                    bus_r[bi][f] += s * pan_r;
                    t += dt;
                }
                v->elapsed_sec = t;
                if (!v->looping && t >= v->duration_sec) {
                    v->active = 0;
                }
            } else {
                BanClip *clip = ban_find_clip(d, v->clip_id);
                if (!clip || clip->num_frames == 0 || !clip->samples) {
                    v->active = 0;
                    continue;
                }
                float pitch = v->pitch < 0.05f ? 0.05f : v->pitch;
                double step = ((double)clip->sample_rate / (double)sr) * (double)pitch;
                double ph = v->playhead_frames;
                double cf = (double)clip->num_frames;
                int finished = 0;

                for (uint64_t f = 0; f < chunk; ++f) {
                    if (ph >= cf) {
                        if (v->looping) {
                            while (ph >= cf) ph -= cf;
                        } else {
                            finished = 1;
                            break;
                        }
                    }
                    float sl, sr_s;
                    ban_sample_clip_frame(clip, ph, v->looping, &sl, &sr_s);
                    bus_l[bi][f] += sl * v->gain * pan_l;
                    bus_r[bi][f] += sr_s * v->gain * pan_r;
                    ph += step;
                }
                v->playhead_frames = ph;
                if (!v->looping && (finished || ph >= cf)) {
                    v->active = 0;
                }
            }
        }

        /* Mix persistent per-bus tracks (uploaded clip loop or procedural harmonic bed) */
        for (int b = 0; b < BAN_MAX_BUSES; ++b) {
            BanTrack *tr = &d->tracks[b];
            if (!tr->active || tr->track_id == 0u || tr->gain <= 0.0f) continue;

            BanClip *clip = ban_find_clip(d, tr->track_id);
            if (clip && clip->num_frames > 0u && clip->samples) {
                double step = (double)clip->sample_rate / (double)sr;
                double ph = tr->playhead_frames;
                double cf = (double)clip->num_frames;
                for (uint64_t f = 0; f < chunk; ++f) {
                    while (ph >= cf) ph -= cf;
                    float sl, sr_s;
                    ban_sample_clip_frame(clip, ph, 1u, &sl, &sr_s);
                    bus_l[b][f] += sl * tr->gain;
                    bus_r[b][f] += sr_s * tr->gain;
                    ph += step;
                }
                tr->playhead_frames = ph;
            } else {
                float f0 = track_roots[tr->track_id % 8u];
                float f1 = f0 * 1.5f;
                float f2 = f0 * 2.0f;
                double t = tr->phase;
                for (uint64_t f = 0; f < chunk; ++f) {
                    float lfo = 0.75f + 0.25f * sinf((float)(t * 2.5));
                    float amp = 0.25f * lfo * tr->gain;
                    float sl = (0.50f * sinf((float)(t * (double)f0 * 6.283185307))
                              + 0.30f * sinf((float)(t * (double)f1 * 6.283185307))
                              + 0.20f * sinf((float)(t * (double)f2 * 6.283185307))) * amp;
                    float sr_s = (0.50f * sinf((float)(t * (double)(f0 * 1.002f) * 6.283185307))
                                + 0.30f * sinf((float)(t * (double)(f1 * 0.998f) * 6.283185307))
                                + 0.20f * sinf((float)(t * (double)f2 * 6.283185307))) * amp;
                    bus_l[b][f] += sl;
                    bus_r[b][f] += sr_s;
                    t += (double)dt;
                }
                tr->phase = t;
            }
        }

        /* Apply per-bus gain + DSP effect chain and sum to master stereo output */
        for (int b = 0; b < BAN_MAX_BUSES; ++b) {
            float bg = d->bus_gain[b] * d->master_gain;
            BanBusFx *fx = &d->bus_fx[b];
            if (fx->kind == BAN_FX_LOWPASS) {
                float max_cut = (float)sr * 0.45f;
                float cut = fx->p0;
                if (cut < 20.0f) cut = 20.0f;
                if (cut > max_cut) cut = max_cut;
                float rc = 1.0f / (6.283185307f * cut);
                float alpha = dt / (rc + dt);
                float lp_l = fx->lp_l;
                float lp_r = fx->lp_r;
                for (uint64_t f = 0; f < chunk; ++f) {
                    lp_l = lp_l + alpha * (bus_l[b][f] - lp_l);
                    lp_r = lp_r + alpha * (bus_r[b][f] - lp_r);
                    out_stereo[(done_frames + f) * 2u] += lp_l * bg;
                    out_stereo[(done_frames + f) * 2u + 1u] += lp_r * bg;
                }
                fx->lp_l = lp_l;
                fx->lp_r = lp_r;
            } else if (fx->kind == BAN_FX_DELAY && fx->delay_l && fx->delay_r) {
                uint32_t d_frames = (uint32_t)((fx->p0 * 0.001f) * (float)sr);
                if (d_frames < 1u) d_frames = 1u;
                if (d_frames >= BAN_DELAY_BUF_FRAMES) d_frames = BAN_DELAY_BUF_FRAMES - 1u;
                float fb = fx->p1;
                if (fb < 0.0f) fb = 0.0f;
                if (fb > 0.95f) fb = 0.95f;
                float wet = fx->p2;
                if (wet < 0.0f) wet = 0.0f;
                if (wet > 1.0f) wet = 1.0f;
                float dry = 1.0f - wet;
                uint32_t pos = fx->delay_pos;
                for (uint64_t f = 0; f < chunk; ++f) {
                    uint32_t rp = (pos + BAN_DELAY_BUF_FRAMES - d_frames) % BAN_DELAY_BUF_FRAMES;
                    float il = bus_l[b][f];
                    float ir = bus_r[b][f];
                    float dl = fx->delay_l[rp];
                    float dr = fx->delay_r[rp];
                    fx->delay_l[pos] = il + dl * fb;
                    fx->delay_r[pos] = ir + dr * fb;
                    out_stereo[(done_frames + f) * 2u] += (il * dry + dl * wet) * bg;
                    out_stereo[(done_frames + f) * 2u + 1u] += (ir * dry + dr * wet) * bg;
                    pos = (pos + 1u) % BAN_DELAY_BUF_FRAMES;
                }
                fx->delay_pos = pos;
            } else {
                for (uint64_t f = 0; f < chunk; ++f) {
                    out_stereo[(done_frames + f) * 2u] += bus_l[b][f] * bg;
                    out_stereo[(done_frames + f) * 2u + 1u] += bus_r[b][f] * bg;
                }
            }
        }
        done_frames += chunk;
    }
    return frames;
}

#if defined(__linux__) || defined(_WIN32)
static void ban_float_to_s16(const float *src, int16_t *dst, uint32_t sample_count) {
    for (uint32_t i = 0; i < sample_count; ++i) {
        float x = src[i];
        if (x > 1.0f) x = 1.0f;
        if (x < -1.0f) x = -1.0f;
        dst[i] = (int16_t)(x * 32767.0f);
    }
}
#endif

#ifdef __linux__

static int ban_should_try_pulse(void) {
    const char *pw_dir = getenv("PIPEWIRE_RUNTIME_DIR");
    if (pw_dir && pw_dir[0] != '\0') return 1;
    const char *pa_srv = getenv("PULSE_SERVER");
    if (pa_srv && pa_srv[0] != '\0') return 1;
    const char *xdg = getenv("XDG_RUNTIME_DIR");
    if (xdg && xdg[0] != '\0') {
        char path[512];
        snprintf(path, sizeof(path), "%s/pipewire-0", xdg);
        if (access(path, F_OK) == 0) return 1;
        snprintf(path, sizeof(path), "%s/pulse/native", xdg);
        if (access(path, F_OK) == 0) return 1;
    }
    return 0;
}

static int ban_load_pulse_api(BanPulseApi *api) {
    memset(api, 0, sizeof(*api));
    api->lib = dlopen("libpulse-simple.so.0", RTLD_LAZY | RTLD_LOCAL);
    if (!api->lib) return 0;

    void *s_new = dlsym(api->lib, "pa_simple_new");
    void *s_write = dlsym(api->lib, "pa_simple_write");
    void *s_free = dlsym(api->lib, "pa_simple_free");
    if (!s_new || !s_write || !s_free) {
        dlclose(api->lib);
        memset(api, 0, sizeof(*api));
        return 0;
    }
    memcpy(&api->simple_new, &s_new, sizeof(api->simple_new));
    memcpy(&api->simple_write, &s_write, sizeof(api->simple_write));
    memcpy(&api->simple_free, &s_free, sizeof(api->simple_free));
    return 1;
}

static void *ban_pulse_thread(void *arg) {
    BanDevice *d = (BanDevice *)arg;
    float fbuf[BAN_PERIOD_FRAMES * 2u];
    int16_t sbuf[BAN_PERIOD_FRAMES * 2u];
    int err = 0;

    while (d->running) {
        ban_mutex_lock(&d->mu);
        ban_mix_locked(d, d->sample_rate, fbuf, BAN_PERIOD_FRAMES);
        ban_mutex_unlock(&d->mu);

        ban_float_to_s16(fbuf, sbuf, BAN_PERIOD_FRAMES * 2u);
        if (d->pa.simple_write(d->pa_stream, sbuf, sizeof(sbuf), &err) < 0) {
            break;
        }
    }
    return NULL;
}

static void *ban_alsa_thread(void *arg) {
    BanDevice *d = (BanDevice *)arg;
    float fbuf[BAN_PERIOD_FRAMES * 2u];
    int16_t sbuf[BAN_PERIOD_FRAMES * 2u];

    while (d->running) {
        ban_mutex_lock(&d->mu);
        ban_mix_locked(d, d->sample_rate, fbuf, BAN_PERIOD_FRAMES);
        ban_mutex_unlock(&d->mu);

        ban_float_to_s16(fbuf, sbuf, BAN_PERIOD_FRAMES * 2u);
        snd_pcm_sframes_t written = snd_pcm_writei(d->pcm, sbuf, BAN_PERIOD_FRAMES);
        if (written < 0) {
            snd_pcm_recover(d->pcm, (int)written, 1);
        }
    }
    return NULL;
}

#elif defined(__APPLE__)

static void ban_coreaudio_cb(void *userdata, AudioQueueRef aq, AudioQueueBufferRef buf) {
    BanDevice *d = (BanDevice *)userdata;
    if (!d || !d->running) return;
    float *out = (float *)buf->mAudioData;
    uint64_t frames = buf->mAudioDataBytesCapacity / (2u * sizeof(float));
    ban_mutex_lock(&d->mu);
    ban_mix_locked(d, d->sample_rate, out, frames);
    ban_mutex_unlock(&d->mu);
    for (uint64_t i = 0; i < frames * 2u; ++i) {
        if (out[i] > 1.0f) out[i] = 1.0f;
        if (out[i] < -1.0f) out[i] = -1.0f;
    }
    buf->mAudioDataByteSize = (UInt32)(frames * 2u * sizeof(float));
    AudioQueueEnqueueBuffer(aq, buf, 0, NULL);
}

#elif defined(_WIN32)

static DWORD WINAPI ban_win32_thread(LPVOID arg) {
    BanDevice *d = (BanDevice *)arg;
    float fbuf[BAN_PERIOD_FRAMES * 2u];

    while (d->running) {
        int submitted = 0;
        for (int i = 0; i < 3; ++i) {
            if (!(d->wave_hdrs[i].dwFlags & WHDR_INQUEUE)) {
                ban_mutex_lock(&d->mu);
                ban_mix_locked(d, d->sample_rate, fbuf, BAN_PERIOD_FRAMES);
                ban_mutex_unlock(&d->mu);
                ban_float_to_s16(fbuf, d->wave_bufs[i], BAN_PERIOD_FRAMES * 2u);
                waveOutWrite(d->wave_out, &d->wave_hdrs[i], sizeof(WAVEHDR));
                submitted = 1;
            }
        }
        if (!submitted) {
            WaitForSingleObject(d->wave_event, 20);
        }
    }
    return 0;
}

#endif

uint64_t ban_init(uint32_t open_hw) {
    BanDevice *d = (BanDevice *)calloc(1, sizeof(BanDevice));
    if (!d) return 0;
    ban_mutex_init(&d->mu);
    d->sample_rate = BAN_SAMPLE_RATE;
    d->next_voice = 1u;
    d->next_clip = 1u;
    d->master_gain = 1.0f;
    d->bus_gain[0] = 1.0f;
    d->bus_gain[1] = 0.7f;
    d->bus_gain[2] = 1.0f;
    d->bus_gain[3] = 1.0f;
    d->backend_code = BAN_BACKEND_HEADLESS;

    if (open_hw) {
#ifdef __linux__
        /* Prefer PipeWire / PulseAudio via runtime-loaded libpulse-simple.so.0 */
        if (ban_should_try_pulse() && ban_load_pulse_api(&d->pa)) {
            ban_pa_sample_spec ss;
            ss.format = 3; /* PA_SAMPLE_S16LE */
            ss.rate = BAN_SAMPLE_RATE;
            ss.channels = 2u;
            ban_pa_buffer_attr attr;
            attr.maxlength = (uint32_t)-1;
            attr.tlength = BAN_PERIOD_FRAMES * 2u * (uint32_t)sizeof(int16_t) * 2u;
            attr.prebuf = (uint32_t)-1;
            attr.minreq = (uint32_t)-1;
            attr.fragsize = (uint32_t)-1;
            int err = 0;
            d->pa_stream = d->pa.simple_new(
                NULL, "Bloody", 1 /* PA_STREAM_PLAYBACK */, NULL, "Audio",
                &ss, NULL, &attr, &err);
            if (d->pa_stream) {
                d->has_hw = 1;
                d->backend_code = BAN_BACKEND_PIPEWIRE;
                d->running = 1;
                if (pthread_create(&d->thread, NULL, ban_pulse_thread, d) != 0) {
                    d->running = 0;
                    d->has_hw = 0;
                    d->backend_code = BAN_BACKEND_HEADLESS;
                    d->pa.simple_free(d->pa_stream);
                    d->pa_stream = NULL;
                }
            }
            if (!d->has_hw && d->pa.lib) {
                dlclose(d->pa.lib);
                memset(&d->pa, 0, sizeof(d->pa));
            }
        }

        /* Fallback to ALSA if PipeWire/PulseAudio was unavailable */
        if (!d->has_hw) {
            snd_pcm_t *pcm = NULL;
            if (snd_pcm_open(&pcm, "default", SND_PCM_STREAM_PLAYBACK, 0) == 0) {
                if (snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
                                       2, BAN_SAMPLE_RATE, 1, 50000) == 0) {
                    d->pcm = pcm;
                    d->has_hw = 1;
                    d->backend_code = BAN_BACKEND_ALSA;
                    d->running = 1;
                    if (pthread_create(&d->thread, NULL, ban_alsa_thread, d) != 0) {
                        d->running = 0;
                        d->has_hw = 0;
                        d->backend_code = BAN_BACKEND_HEADLESS;
                        snd_pcm_close(pcm);
                        d->pcm = NULL;
                    }
                } else {
                    snd_pcm_close(pcm);
                }
            }
        }

#elif defined(__APPLE__)
        AudioStreamBasicDescription fmt;
        memset(&fmt, 0, sizeof(fmt));
        fmt.mSampleRate = (Float64)BAN_SAMPLE_RATE;
        fmt.mFormatID = kAudioFormatLinearPCM;
        fmt.mFormatFlags = kLinearPCMFormatFlagIsFloat | kLinearPCMFormatFlagIsPacked;
        fmt.mFramesPerPacket = 1;
        fmt.mChannelsPerFrame = 2;
        fmt.mBitsPerChannel = 32;
        fmt.mBytesPerFrame = 8;
        fmt.mBytesPerPacket = 8;

        if (AudioQueueNewOutput(&fmt, ban_coreaudio_cb, d, NULL, NULL, 0, &d->aq) == noErr && d->aq) {
            d->running = 1;
            UInt32 buf_bytes = BAN_PERIOD_FRAMES * 2u * (UInt32)sizeof(float);
            int ok = 1;
            for (int i = 0; i < 3; ++i) {
                if (AudioQueueAllocateBuffer(d->aq, buf_bytes, &d->aq_bufs[i]) != noErr) {
                    ok = 0;
                    break;
                }
                memset(d->aq_bufs[i]->mAudioData, 0, buf_bytes);
                d->aq_bufs[i]->mAudioDataByteSize = buf_bytes;
                AudioQueueEnqueueBuffer(d->aq, d->aq_bufs[i], 0, NULL);
            }
            if (ok && AudioQueueStart(d->aq, NULL) == noErr) {
                d->has_hw = 1;
                d->backend_code = BAN_BACKEND_COREAUDIO;
            } else {
                d->running = 0;
                AudioQueueDispose(d->aq, true);
                d->aq = NULL;
            }
        }

#elif defined(_WIN32)
        WAVEFORMATEX wfx;
        memset(&wfx, 0, sizeof(wfx));
        wfx.wFormatTag = WAVE_FORMAT_PCM;
        wfx.nChannels = 2;
        wfx.nSamplesPerSec = BAN_SAMPLE_RATE;
        wfx.wBitsPerSample = 16;
        wfx.nBlockAlign = 4;
        wfx.nAvgBytesPerSec = BAN_SAMPLE_RATE * 4;

        d->wave_event = CreateEventA(NULL, FALSE, FALSE, NULL);
        if (d->wave_event &&
            waveOutOpen(&d->wave_out, WAVE_MAPPER, &wfx, (DWORD_PTR)d->wave_event, 0, CALLBACK_EVENT) == MMSYSERR_NOERROR) {
            for (int i = 0; i < 3; ++i) {
                memset(&d->wave_hdrs[i], 0, sizeof(WAVEHDR));
                d->wave_hdrs[i].lpData = (LPSTR)d->wave_bufs[i];
                d->wave_hdrs[i].dwBufferLength = sizeof(d->wave_bufs[i]);
                waveOutPrepareHeader(d->wave_out, &d->wave_hdrs[i], sizeof(WAVEHDR));
            }
            d->running = 1;
            d->thread = CreateThread(NULL, 0, ban_win32_thread, d, 0, NULL);
            if (d->thread) {
                d->has_hw = 1;
                d->backend_code = BAN_BACKEND_WASAPI;
            } else {
                d->running = 0;
                for (int i = 0; i < 3; ++i) {
                    waveOutUnprepareHeader(d->wave_out, &d->wave_hdrs[i], sizeof(WAVEHDR));
                }
                waveOutClose(d->wave_out);
                d->wave_out = NULL;
                CloseHandle(d->wave_event);
                d->wave_event = NULL;
            }
        } else if (d->wave_event) {
            CloseHandle(d->wave_event);
            d->wave_event = NULL;
        }
#endif
    }
    return (uint64_t)(uintptr_t)d;
}

void ban_shutdown(uint64_t dev_h) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d) return;
#ifdef __linux__
    if (d->running) {
        d->running = 0;
        pthread_join(d->thread, NULL);
    }
    if (d->pa_stream) {
        d->pa.simple_free(d->pa_stream);
        d->pa_stream = NULL;
    }
    if (d->pa.lib) {
        dlclose(d->pa.lib);
        memset(&d->pa, 0, sizeof(d->pa));
    }
    if (d->pcm) {
        snd_pcm_drop(d->pcm);
        snd_pcm_close(d->pcm);
        d->pcm = NULL;
    }
#elif defined(__APPLE__)
    if (d->aq) {
        d->running = 0;
        AudioQueueStop(d->aq, true);
        AudioQueueDispose(d->aq, true);
        d->aq = NULL;
    }
#elif defined(_WIN32)
    if (d->running) {
        d->running = 0;
        if (d->wave_event) SetEvent(d->wave_event);
        if (d->thread) {
            WaitForSingleObject(d->thread, 2000);
            CloseHandle(d->thread);
            d->thread = NULL;
        }
    }
    if (d->wave_out) {
        waveOutReset(d->wave_out);
        for (int i = 0; i < 3; ++i) {
            waveOutUnprepareHeader(d->wave_out, &d->wave_hdrs[i], sizeof(WAVEHDR));
        }
        waveOutClose(d->wave_out);
        d->wave_out = NULL;
    }
    if (d->wave_event) {
        CloseHandle(d->wave_event);
        d->wave_event = NULL;
    }
#endif
    for (int i = 0; i < BAN_MAX_CLIPS; ++i) {
        free(d->clips[i].samples);
        d->clips[i].samples = NULL;
    }
    for (int b = 0; b < BAN_MAX_BUSES; ++b) {
        free(d->bus_fx[b].delay_l);
        free(d->bus_fx[b].delay_r);
        d->bus_fx[b].delay_l = NULL;
        d->bus_fx[b].delay_r = NULL;
    }
    ban_mutex_destroy(&d->mu);
    free(d);
}

uint32_t ban_has_hardware(uint64_t dev_h) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    return d ? (uint32_t)d->has_hw : 0u;
}

uint32_t ban_backend_code(uint64_t dev_h) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    return d ? d->backend_code : BAN_BACKEND_HEADLESS;
}

uint32_t ban_play(uint64_t dev_h, uint32_t sound_id, float freq_hz, float gain, float pan, float duration_sec, uint32_t looping) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d) return 0u;
    ban_mutex_lock(&d->mu);
    uint32_t id = d->next_voice++;
    d->total_played += 1u;
    int slot = -1;
    for (int i = 0; i < BAN_MAX_VOICES; ++i) {
        if (!d->voices[i].active) { slot = i; break; }
    }
    if (slot < 0) slot = 0;
    BanVoice *v = &d->voices[slot];
    memset(v, 0, sizeof(*v));
    v->id = id;
    v->active = 1u;
    v->is_clip = 0u;
    v->sound_id = sound_id;
    v->bus = sound_id >= 200u ? 1u : (sound_id >= 100u ? 2u : 0u);
    v->freq_hz = freq_hz;
    v->gain = gain;
    v->pan = pan;
    v->duration_sec = duration_sec;
    v->elapsed_sec = 0.0f;
    v->looping = looping;
    v->wave_kind = sound_id % 4u;
    ban_mutex_unlock(&d->mu);
    return id;
}

uint32_t ban_upload_clip(uint64_t dev_h, const float *samples, size_t sample_len, uint32_t sample_rate, uint32_t channels) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d || !samples || sample_len == 0) return 0u;
    if (channels == 0u) channels = 1u;
    if (sample_rate == 0u) sample_rate = BAN_SAMPLE_RATE;
    size_t num_frames = sample_len / (size_t)channels;
    if (num_frames == 0) return 0u;

    ban_mutex_lock(&d->mu);
    int slot = -1;
    for (int i = 0; i < BAN_MAX_CLIPS; ++i) {
        if (!d->clips[i].in_use) { slot = i; break; }
    }
    if (slot < 0) {
        ban_mutex_unlock(&d->mu);
        return 0u;
    }
    float *copy = (float *)malloc(sample_len * sizeof(float));
    if (!copy) {
        ban_mutex_unlock(&d->mu);
        return 0u;
    }
    memcpy(copy, samples, sample_len * sizeof(float));
    uint32_t cid = d->next_clip++;
    d->clips[slot].id = cid;
    d->clips[slot].in_use = 1u;
    d->clips[slot].sample_rate = sample_rate;
    d->clips[slot].channels = channels;
    d->clips[slot].num_frames = num_frames;
    d->clips[slot].samples = copy;
    ban_mutex_unlock(&d->mu);
    return cid;
}

uint32_t ban_play_clip(uint64_t dev_h, uint32_t clip_id, float gain, float pan, float pitch, uint32_t bus, uint32_t looping) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d) return 0u;
    ban_mutex_lock(&d->mu);
    if (!ban_find_clip(d, clip_id)) {
        ban_mutex_unlock(&d->mu);
        return 0u;
    }
    uint32_t id = d->next_voice++;
    d->total_played += 1u;
    int slot = -1;
    for (int i = 0; i < BAN_MAX_VOICES; ++i) {
        if (!d->voices[i].active) { slot = i; break; }
    }
    if (slot < 0) slot = 0;
    BanVoice *v = &d->voices[slot];
    memset(v, 0, sizeof(*v));
    v->id = id;
    v->active = 1u;
    v->is_clip = 1u;
    v->clip_id = clip_id;
    v->bus = bus < BAN_MAX_BUSES ? bus : 0u;
    v->gain = gain;
    v->pan = pan;
    v->pitch = pitch > 0.05f ? pitch : 0.05f;
    v->playhead_frames = 0.0;
    v->looping = looping;
    ban_mutex_unlock(&d->mu);
    return id;
}

void ban_set_track(uint64_t dev_h, uint32_t bus, uint32_t track_id, float gain) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d || bus >= BAN_MAX_BUSES) return;
    ban_mutex_lock(&d->mu);
    BanTrack *tr = &d->tracks[bus];
    if (track_id == 0u || gain <= 0.0f) {
        memset(tr, 0, sizeof(*tr));
    } else {
        if (gain > 2.0f) gain = 2.0f;
        if (tr->active && tr->track_id == track_id) {
            tr->gain = gain;
        } else {
            tr->active = 1u;
            tr->track_id = track_id;
            tr->gain = gain;
            tr->phase = 0.0;
            tr->playhead_frames = 0.0;
        }
    }
    ban_mutex_unlock(&d->mu);
}

void ban_set_bus_effect(uint64_t dev_h, uint32_t bus, uint32_t kind, float p0, float p1, float p2) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d || bus >= BAN_MAX_BUSES) return;
    ban_mutex_lock(&d->mu);
    BanBusFx *fx = &d->bus_fx[bus];
    fx->kind = kind;
    fx->p0 = p0;
    fx->p1 = p1;
    fx->p2 = p2;
    fx->lp_l = 0.0f;
    fx->lp_r = 0.0f;
    fx->delay_pos = 0u;
    if (kind == BAN_FX_DELAY) {
        if (!fx->delay_l) {
            fx->delay_l = (float *)calloc(BAN_DELAY_BUF_FRAMES, sizeof(float));
        } else {
            memset(fx->delay_l, 0, BAN_DELAY_BUF_FRAMES * sizeof(float));
        }
        if (!fx->delay_r) {
            fx->delay_r = (float *)calloc(BAN_DELAY_BUF_FRAMES, sizeof(float));
        } else {
            memset(fx->delay_r, 0, BAN_DELAY_BUF_FRAMES * sizeof(float));
        }
    }
    ban_mutex_unlock(&d->mu);
}

void ban_stop(uint64_t dev_h, uint32_t voice_id) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d) return;
    ban_mutex_lock(&d->mu);
    for (int i = 0; i < BAN_MAX_VOICES; ++i) {
        if (d->voices[i].active && d->voices[i].id == voice_id) {
            d->voices[i].active = 0u;
        }
    }
    ban_mutex_unlock(&d->mu);
}

void ban_set_master_gain(uint64_t dev_h, float gain) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d) return;
    if (gain < 0.0f) gain = 0.0f;
    if (gain > 2.0f) gain = 2.0f;
    ban_mutex_lock(&d->mu);
    d->master_gain = gain;
    ban_mutex_unlock(&d->mu);
}

void ban_set_bus_gain(uint64_t dev_h, uint32_t bus, float gain) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d || bus >= BAN_MAX_BUSES) return;
    if (gain < 0.0f) gain = 0.0f;
    if (gain > 2.0f) gain = 2.0f;
    ban_mutex_lock(&d->mu);
    d->bus_gain[bus] = gain;
    ban_mutex_unlock(&d->mu);
}

uint64_t ban_active_voices(uint64_t dev_h) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d) return 0u;
    ban_mutex_lock(&d->mu);
    uint64_t c = 0u;
    for (int i = 0; i < BAN_MAX_VOICES; ++i) {
        if (d->voices[i].active) c += 1u;
    }
    ban_mutex_unlock(&d->mu);
    return c;
}

uint64_t ban_total_played(uint64_t dev_h) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d) return 0u;
    ban_mutex_lock(&d->mu);
    uint64_t t = d->total_played;
    ban_mutex_unlock(&d->mu);
    return t;
}

uint64_t ban_mix_block(uint64_t dev_h, uint32_t sample_rate, float *out_stereo, size_t out_len) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d || !out_stereo || out_len < 2) return 0u;
    ban_mutex_lock(&d->mu);
    uint64_t frames = ban_mix_locked(d, sample_rate, out_stereo, (uint64_t)(out_len / 2u));
    ban_mutex_unlock(&d->mu);
    return frames;
}
