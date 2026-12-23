#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>

#ifdef __linux__
#include <alsa/asoundlib.h>
#elif defined(__APPLE__)
#include <AudioToolbox/AudioQueue.h>
#endif

/*
 * Real-time polyphonic native audio backend for Bloody (ALSA on Linux, Audio Queue on macOS).
 * Implements audio_api.Audio with 64 voices, oscillator + sampled PCM clip playback (up to 64 clips),
 * linear pitch resampling, stereo panning, ADSR envelopes, 4 bus volumes, per-bus DSP effects
 * (1-pole low-pass and delay), and live PCM output.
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
    pthread_mutex_t mu;
    pthread_t thread;
    volatile int running;
    int has_hw;
#ifdef __linux__
    snd_pcm_t *pcm;
#elif defined(__APPLE__)
    AudioQueueRef queue;
#endif
    uint32_t sample_rate;
    uint32_t next_voice;
    uint32_t next_clip;
    uint64_t total_played;
    float master_gain;
    float bus_gain[BAN_MAX_BUSES];
    BanBusFx bus_fx[BAN_MAX_BUSES];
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

static uint64_t ban_mix_locked(BanDevice *d, uint32_t sr, float *out_stereo, uint64_t frames) {
    memset(out_stereo, 0, (size_t)(frames * 2u) * sizeof(float));
    if (sr == 0 || frames == 0) return 0;
    float dt = 1.0f / (float)sr;

    float bus_l[BAN_MAX_BUSES][BAN_SUBBLOCK_FRAMES];
    float bus_r[BAN_MAX_BUSES][BAN_SUBBLOCK_FRAMES];

    uint64_t done_frames = 0;
    while (done_frames < frames) {
        uint64_t chunk = frames - done_frames;
        if (chunk > BAN_SUBBLOCK_FRAMES) chunk = BAN_SUBBLOCK_FRAMES;

        for (int b = 0; b < BAN_MAX_BUSES; ++b) {
            memset(bus_l[b], 0, (size_t)chunk * sizeof(float));
            memset(bus_r[b], 0, (size_t)chunk * sizeof(float));
        }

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
                uint32_t ch = clip->channels > 0u ? clip->channels : 1u;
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
                    size_t i0 = (size_t)ph;
                    float frac = (float)(ph - (double)i0);
                    size_t i1 = (i0 + 1u < clip->num_frames) ? (i0 + 1u) : (v->looping ? 0u : i0);
                    float sl, sr_s;
                    if (ch == 1u) {
                        float a = clip->samples[i0];
                        float b = clip->samples[i1];
                        sl = a + (b - a) * frac;
                        sr_s = sl;
                    } else {
                        float a0 = clip->samples[i0 * ch];
                        float b0 = clip->samples[i1 * ch];
                        float a1 = clip->samples[i0 * ch + 1u];
                        float b1 = clip->samples[i1 * ch + 1u];
                        sl = a0 + (b0 - a0) * frac;
                        sr_s = a1 + (b1 - a1) * frac;
                    }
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

#ifdef __linux__
static void *ban_alsa_thread(void *arg) {
    BanDevice *d = (BanDevice *)arg;
    float fbuf[BAN_PERIOD_FRAMES * 2u];
    int16_t sbuf[BAN_PERIOD_FRAMES * 2u];

    while (d->running) {
        pthread_mutex_lock(&d->mu);
        ban_mix_locked(d, d->sample_rate, fbuf, BAN_PERIOD_FRAMES);
        pthread_mutex_unlock(&d->mu);

        for (uint32_t i = 0; i < BAN_PERIOD_FRAMES * 2u; ++i) {
            float x = fbuf[i];
            if (x > 1.0f) x = 1.0f;
            if (x < -1.0f) x = -1.0f;
            sbuf[i] = (int16_t)(x * 32767.0f);
        }
        snd_pcm_sframes_t written = snd_pcm_writei(d->pcm, sbuf, BAN_PERIOD_FRAMES);
        if (written < 0) {
            snd_pcm_recover(d->pcm, (int)written, 1);
        }
    }
    return NULL;
}
#elif defined(__APPLE__)
static void ban_output(void *context, AudioQueueRef queue, AudioQueueBufferRef buffer) {
    BanDevice *d = context;
    float *samples = buffer->mAudioData;
    // Avoid waiting for game code to finish a clip upload on the audio thread.
    if (pthread_mutex_trylock(&d->mu) == 0) {
        ban_mix_locked(d, BAN_SAMPLE_RATE, samples, BAN_PERIOD_FRAMES);
        pthread_mutex_unlock(&d->mu);
        for (unsigned i = 0; i < BAN_PERIOD_FRAMES * 2; i++) {
            samples[i] = fmaxf(-1, fminf(1, samples[i]));
        }
    } else {
        memset(samples, 0, buffer->mAudioDataBytesCapacity);
    }
    buffer->mAudioDataByteSize = BAN_PERIOD_FRAMES * 2 * sizeof(float);
    AudioQueueEnqueueBuffer(queue, buffer, 0, NULL);
}

static int ban_start_queue(BanDevice *d) {
    AudioStreamBasicDescription format = {
        .mSampleRate = BAN_SAMPLE_RATE,
        .mFormatID = kAudioFormatLinearPCM,
        .mFormatFlags = kAudioFormatFlagsNativeFloatPacked,
        .mBytesPerPacket = sizeof(float) * 2,
        .mFramesPerPacket = 1,
        .mBytesPerFrame = sizeof(float) * 2,
        .mChannelsPerFrame = 2,
        .mBitsPerChannel = 32,
    };
    if (AudioQueueNewOutput(&format, ban_output, d, NULL, NULL, 0, &d->queue)) return 0;
    for (int i = 0; i < 3; i++) {
        AudioQueueBufferRef buffer;
        UInt32 size = BAN_PERIOD_FRAMES * format.mBytesPerFrame;
        if (AudioQueueAllocateBuffer(d->queue, size, &buffer)) goto failed;
        memset(buffer->mAudioData, 0, size);
        buffer->mAudioDataByteSize = size;
        if (AudioQueueEnqueueBuffer(d->queue, buffer, 0, NULL)) goto failed;
    }
    if (AudioQueueStart(d->queue, NULL) == noErr) return 1;
failed:
    AudioQueueDispose(d->queue, true);
    d->queue = NULL;
    return 0;
}
#endif

uint64_t ban_init(uint32_t open_hw) {
    BanDevice *d = (BanDevice *)calloc(1, sizeof(BanDevice));
    if (!d) return 0;
    pthread_mutex_init(&d->mu, NULL);
    d->sample_rate = BAN_SAMPLE_RATE;
    d->next_voice = 1u;
    d->next_clip = 1u;
    d->master_gain = 1.0f;
    d->bus_gain[0] = 1.0f;
    d->bus_gain[1] = 0.7f;
    d->bus_gain[2] = 1.0f;
    d->bus_gain[3] = 1.0f;

#ifdef __linux__
    if (open_hw) {
        snd_pcm_t *pcm = NULL;
        if (snd_pcm_open(&pcm, "default", SND_PCM_STREAM_PLAYBACK, 0) == 0) {
            if (snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
                                   2, BAN_SAMPLE_RATE, 1, 50000) == 0) {
                d->pcm = pcm;
                d->has_hw = 1;
                d->running = 1;
                if (pthread_create(&d->thread, NULL, ban_alsa_thread, d) != 0) {
                    d->running = 0;
                    d->has_hw = 0;
                    snd_pcm_close(pcm);
                    d->pcm = NULL;
                }
            } else {
                snd_pcm_close(pcm);
            }
        }
    }
#elif defined(__APPLE__)
    if (open_hw) d->has_hw = ban_start_queue(d);
#else
    (void)open_hw;
#endif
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
    if (d->pcm) {
        snd_pcm_drop(d->pcm);
        snd_pcm_close(d->pcm);
        d->pcm = NULL;
    }
#elif defined(__APPLE__)
    if (d->queue) {
        AudioQueueStop(d->queue, true);
        AudioQueueDispose(d->queue, true);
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
    pthread_mutex_destroy(&d->mu);
    free(d);
}

uint32_t ban_has_hardware(uint64_t dev_h) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    return d ? (uint32_t)d->has_hw : 0u;
}

uint32_t ban_play(uint64_t dev_h, uint32_t sound_id, float freq_hz, float gain, float pan, float duration_sec, uint32_t looping) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d) return 0u;
    pthread_mutex_lock(&d->mu);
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
    pthread_mutex_unlock(&d->mu);
    return id;
}

uint32_t ban_upload_clip(uint64_t dev_h, const float *samples, size_t sample_len, uint32_t sample_rate, uint32_t channels) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d || !samples || sample_len == 0) return 0u;
    if (channels == 0u) channels = 1u;
    if (sample_rate == 0u) sample_rate = BAN_SAMPLE_RATE;
    size_t num_frames = sample_len / (size_t)channels;
    if (num_frames == 0) return 0u;

    pthread_mutex_lock(&d->mu);
    int slot = -1;
    for (int i = 0; i < BAN_MAX_CLIPS; ++i) {
        if (!d->clips[i].in_use) { slot = i; break; }
    }
    if (slot < 0) {
        pthread_mutex_unlock(&d->mu);
        return 0u;
    }
    float *copy = (float *)malloc(sample_len * sizeof(float));
    if (!copy) {
        pthread_mutex_unlock(&d->mu);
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
    pthread_mutex_unlock(&d->mu);
    return cid;
}

uint32_t ban_play_clip(uint64_t dev_h, uint32_t clip_id, float gain, float pan, float pitch, uint32_t bus, uint32_t looping) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d) return 0u;
    pthread_mutex_lock(&d->mu);
    if (!ban_find_clip(d, clip_id)) {
        pthread_mutex_unlock(&d->mu);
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
    pthread_mutex_unlock(&d->mu);
    return id;
}

void ban_set_bus_effect(uint64_t dev_h, uint32_t bus, uint32_t kind, float p0, float p1, float p2) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d || bus >= BAN_MAX_BUSES) return;
    pthread_mutex_lock(&d->mu);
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
    pthread_mutex_unlock(&d->mu);
}

void ban_stop(uint64_t dev_h, uint32_t voice_id) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d) return;
    pthread_mutex_lock(&d->mu);
    for (int i = 0; i < BAN_MAX_VOICES; ++i) {
        if (d->voices[i].active && d->voices[i].id == voice_id) {
            d->voices[i].active = 0u;
        }
    }
    pthread_mutex_unlock(&d->mu);
}

void ban_set_master_gain(uint64_t dev_h, float gain) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d) return;
    if (gain < 0.0f) gain = 0.0f;
    if (gain > 2.0f) gain = 2.0f;
    pthread_mutex_lock(&d->mu);
    d->master_gain = gain;
    pthread_mutex_unlock(&d->mu);
}

void ban_set_bus_gain(uint64_t dev_h, uint32_t bus, float gain) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d || bus >= BAN_MAX_BUSES) return;
    if (gain < 0.0f) gain = 0.0f;
    if (gain > 2.0f) gain = 2.0f;
    pthread_mutex_lock(&d->mu);
    d->bus_gain[bus] = gain;
    pthread_mutex_unlock(&d->mu);
}

uint64_t ban_active_voices(uint64_t dev_h) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d) return 0u;
    pthread_mutex_lock(&d->mu);
    uint64_t c = 0u;
    for (int i = 0; i < BAN_MAX_VOICES; ++i) {
        if (d->voices[i].active) c += 1u;
    }
    pthread_mutex_unlock(&d->mu);
    return c;
}

uint64_t ban_total_played(uint64_t dev_h) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d) return 0u;
    pthread_mutex_lock(&d->mu);
    uint64_t t = d->total_played;
    pthread_mutex_unlock(&d->mu);
    return t;
}

uint64_t ban_mix_block(uint64_t dev_h, uint32_t sample_rate, float *out_stereo, size_t out_len) {
    BanDevice *d = (BanDevice *)(uintptr_t)dev_h;
    if (!d || !out_stereo || out_len < 2) return 0u;
    pthread_mutex_lock(&d->mu);
    uint64_t frames = ban_mix_locked(d, sample_rate, out_stereo, (uint64_t)(out_len / 2u));
    pthread_mutex_unlock(&d->mu);
    return frames;
}
