// Bloody WebAudio: Pull-ABI event ring consumer for Audio.Wasm.
// Drains binary events from Wasm memory and executes them on WebAudio nodes.

const OP_PLAY_TONE = 1;
const OP_PLAY_CLIP = 2;
const OP_STOP_VOICE = 3;
const OP_SET_MASTER = 4;
const OP_SET_BUS_FX = 5;
const OP_DEFINE_CLIP = 6;

const BUS_SFX = 0;
const BUS_MUSIC = 1;
const BUS_VOICE = 2;
const BUS_AMBIENT = 3;
const BUS_COUNT = 4;

const MAX_POLYPHONY = 18;
const PAN_CLAMP = 0.8;

export class BloodyWebAudio {
  constructor() {
    this.ctx = null;
    this.masterGain = null;
    this.compressor = null;
    this.buses = [];
    this.busFilters = [];
    this.busDelays = [];
    this.voices = new Map(); // voice_id -> { stop(), gainNode }
    this.clips = new Map();  // clip_id -> AudioBuffer
    this.muted = false;
    this.polyphony = 0;

    // Cached views over Wasm memory
    this._cachedBuffer = null;
    this._cachedDV = null;
  }

  async unlock() {
    if (this.ctx) {
      if (this.ctx.state === "suspended") await this.ctx.resume();
      return;
    }
    const AC = window.AudioContext || window.webkitAudioContext;
    this.ctx = new AC({ latencyHint: "interactive" });

    this.masterGain = this.ctx.createGain();
    this.masterGain.gain.value = 1.0;

    this.compressor = this.ctx.createDynamicsCompressor();
    this.compressor.threshold.value = -18;
    this.compressor.knee.value = 12;
    this.compressor.ratio.value = 4;
    this.compressor.attack.value = 0.003;
    this.compressor.release.value = 0.18;

    this.masterGain.connect(this.compressor);
    this.compressor.connect(this.ctx.destination);

    for (let i = 0; i < BUS_COUNT; i++) {
      const g = this.ctx.createGain();
      g.gain.value = 1.0;
      g.connect(this.masterGain);
      this.buses.push(g);
      this.busFilters.push(null);
      this.busDelays.push(null);
    }

    if (this.ctx.state === "suspended") await this.ctx.resume();
  }

  setMuted(muted) {
    this.muted = muted;
    if (this.masterGain) {
      this.masterGain.gain.value = muted ? 0.0 : 1.0;
    }
  }

  _ensureViews(memory) {
    if (memory.buffer !== this._cachedBuffer) {
      this._cachedBuffer = memory.buffer;
      this._cachedDV = new DataView(memory.buffer);
    }
  }

  _normGain(gain) {
    return gain / Math.sqrt(1 + this.polyphony * 0.11);
  }

  _clampPan(pan) {
    return Math.max(-PAN_CLAMP, Math.min(PAN_CLAMP, pan));
  }

  _trackVoice(voiceId, nodes) {
    this.polyphony++;
    this.voices.set(voiceId, nodes);
  }

  _untrackVoice(voiceId) {
    const v = this.voices.get(voiceId);
    if (v) {
      this.polyphony = Math.max(0, this.polyphony - 1);
      this.voices.delete(voiceId);
    }
  }

  _playTone(dv, off) {
    const soundId = dv.getUint32(off, true);
    const freqHz = dv.getFloat32(off + 4, true);
    const gain = dv.getFloat32(off + 8, true);
    const pan = dv.getFloat32(off + 12, true);
    const durationSec = dv.getFloat32(off + 16, true);
    const looping = dv.getUint32(off + 20, true) !== 0;
    const voiceId = dv.getUint32(off + 24, true);

    if (this.polyphony >= MAX_POLYPHONY) return;

    const ctx = this.ctx;
    const now = ctx.currentTime;
    const normGain = this._normGain(gain);
    const clampedPan = this._clampPan(pan);

    const osc = ctx.createOscillator();
    const gainNode = ctx.createGain();
    const panner = ctx.createStereoPanner();
    panner.pan.value = clampedPan;

    // Punchy procedural synthesis based on soundId
    const toneType = soundId % 4;
    if (toneType === 0) {
      osc.type = "square";
    } else if (toneType === 1) {
      osc.type = "sawtooth";
    } else if (toneType === 2) {
      osc.type = "triangle";
    } else {
      osc.type = "sine";
    }

    // Pitch sweep: start slightly higher, drop to target
    const baseFreq = Math.max(20, freqHz);
    osc.frequency.setValueAtTime(baseFreq * 1.5, now);
    osc.frequency.exponentialRampToValueAtTime(baseFreq, now + 0.03);

    // Crisp ADSR envelope
    const attack = 0.005;
    const decay = Math.min(0.08, durationSec * 0.3);
    const sustain = 0.6;
    const release = Math.min(0.12, durationSec * 0.4);

    gainNode.gain.setValueAtTime(0, now);
    gainNode.gain.linearRampToValueAtTime(normGain, now + attack);
    gainNode.gain.linearRampToValueAtTime(normGain * sustain, now + attack + decay);
    if (!looping) {
      gainNode.gain.setValueAtTime(normGain * sustain, now + Math.max(attack + decay, durationSec - release));
      gainNode.gain.linearRampToValueAtTime(0, now + durationSec);
    }

    // Subtle harmonic burst for punch
    if (soundId % 3 === 0) {
      const harmonic = ctx.createOscillator();
      const hGain = ctx.createGain();
      harmonic.type = "sine";
      harmonic.frequency.value = baseFreq * 2.01;
      hGain.gain.setValueAtTime(normGain * 0.3, now);
      hGain.gain.exponentialRampToValueAtTime(0.001, now + 0.04);
      harmonic.connect(hGain);
      hGain.connect(panner);
      harmonic.start(now);
      harmonic.stop(now + 0.05);
    }

    // Subtle noise burst for percussive sounds
    if (soundId % 5 === 0) {
      const noiseLen = Math.floor(ctx.sampleRate * 0.03);
      const noiseBuf = ctx.createBuffer(1, noiseLen, ctx.sampleRate);
      const noiseData = noiseBuf.getChannelData(0);
      for (let i = 0; i < noiseLen; i++) {
        noiseData[i] = (Math.random() * 2 - 1) * (1 - i / noiseLen);
      }
      const noise = ctx.createBufferSource();
      noise.buffer = noiseBuf;
      const nGain = ctx.createGain();
      nGain.gain.value = normGain * 0.25;
      noise.connect(nGain);
      nGain.connect(panner);
      noise.start(now);
    }

    osc.connect(gainNode);
    gainNode.connect(panner);
    panner.connect(this.buses[BUS_SFX]);

    osc.start(now);
    if (!looping) {
      osc.stop(now + durationSec + 0.05);
      osc.onended = () => this._untrackVoice(voiceId);
    }

    this._trackVoice(voiceId, { stop: () => { try { osc.stop(); } catch (e) {} }, gainNode });
  }

  _playClip(dv, off) {
    const clipId = dv.getUint32(off, true);
    const gain = dv.getFloat32(off + 4, true);
    const pan = dv.getFloat32(off + 8, true);
    const pitch = dv.getFloat32(off + 12, true);
    const bus = dv.getUint32(off + 16, true);
    const looping = dv.getUint32(off + 20, true) !== 0;
    const voiceId = dv.getUint32(off + 24, true);

    const buf = this.clips.get(clipId);
    if (!buf) return;
    if (this.polyphony >= MAX_POLYPHONY) return;

    const ctx = this.ctx;
    const src = ctx.createBufferSource();
    src.buffer = buf;
    src.loop = looping;
    src.playbackRate.value = Math.max(0.05, pitch);

    const gainNode = ctx.createGain();
    gainNode.gain.value = this._normGain(gain);

    const panner = ctx.createStereoPanner();
    panner.pan.value = this._clampPan(pan);

    src.connect(gainNode);
    gainNode.connect(panner);
    const busIdx = bus < BUS_COUNT ? bus : BUS_SFX;
    let dest = this.buses[busIdx];
    // Route through bus FX if present
    if (this.busFilters[busIdx]) {
      panner.connect(this.busFilters[busIdx]);
      dest = null;
    }
    if (dest) panner.connect(dest);

    src.start();
    if (!looping) {
      src.onended = () => this._untrackVoice(voiceId);
    }

    this._trackVoice(voiceId, { stop: () => { try { src.stop(); } catch (e) {} }, gainNode });
  }

  _stopVoice(dv, off) {
    const voiceId = dv.getUint32(off, true);
    const v = this.voices.get(voiceId);
    if (v) {
      v.stop();
      this._untrackVoice(voiceId);
    }
  }

  _setMaster(dv, off) {
    const gain = dv.getFloat32(off, true);
    if (this.masterGain && !this.muted) {
      this.masterGain.gain.value = Math.max(0, Math.min(2, gain));
    }
  }

  _setBusFx(dv, off) {
    const bus = dv.getUint32(off, true);
    const kind = dv.getUint32(off + 4, true);
    const p0 = dv.getFloat32(off + 8, true);
    const p1 = dv.getFloat32(off + 12, true);
    const p2 = dv.getFloat32(off + 16, true);

    if (bus >= BUS_COUNT) return;

    // Tear down existing FX
    if (this.busFilters[bus]) {
      this.busFilters[bus].disconnect();
      this.busFilters[bus] = null;
    }
    if (this.busDelays[bus]) {
      this.busDelays[bus].disconnect();
      this.busDelays[bus] = null;
    }

    if (kind === 1) {
      // LowPass
      const filter = this.ctx.createBiquadFilter();
      filter.type = "lowpass";
      filter.frequency.value = Math.max(20, Math.min(p0, this.ctx.sampleRate * 0.45));
      filter.connect(this.buses[bus]);
      this.busFilters[bus] = filter;
    } else if (kind === 2) {
      // Delay
      const delay = this.ctx.createDelay(1.0);
      delay.delayTime.value = Math.max(0.001, p0 * 0.001);
      const fb = this.ctx.createGain();
      fb.gain.value = Math.max(0, Math.min(0.95, p1));
      const wet = this.ctx.createGain();
      wet.gain.value = Math.max(0, Math.min(1, p2));
      delay.connect(fb);
      fb.connect(delay);
      delay.connect(wet);
      wet.connect(this.buses[bus]);
      this.busDelays[bus] = delay;
    }
  }

  _defineClip(dv, off, plen) {
    const clipId = dv.getUint32(off, true);
    const sampleRate = dv.getUint32(off + 4, true);
    const channels = dv.getUint32(off + 8, true);
    const sampleCount = (plen - 12) / 4;
    const ch = Math.max(1, channels);
    const frameCount = Math.floor(sampleCount / ch);

    const buf = this.ctx.createBuffer(ch, frameCount, sampleRate);
    for (let c = 0; c < ch; c++) {
      const data = buf.getChannelData(c);
      for (let i = 0; i < frameCount; i++) {
        data[i] = dv.getFloat32(off + 12 + (i * ch + c) * 4, true);
      }
    }
    this.clips.set(clipId, buf);
  }

  /**
   * Drain and execute all pending audio events from Wasm memory.
   * @param {WebAssembly.Memory} memory
   * @param {number} ptr - Byte offset of event ring
   * @param {number} len - Byte length of event ring
   */
  drainEvents(memory, ptr, len) {
    if (!this.ctx || len === 0) return;
    this._ensureViews(memory);
    const dv = this._cachedDV;

    let off = ptr;
    const end = ptr + len;
    while (off < end) {
      const op = dv.getUint32(off, true);
      const plen = dv.getUint32(off + 4, true);
      off += 8;
      switch (op) {
        case OP_PLAY_TONE: this._playTone(dv, off); break;
        case OP_PLAY_CLIP: this._playClip(dv, off); break;
        case OP_STOP_VOICE: this._stopVoice(dv, off); break;
        case OP_SET_MASTER: this._setMaster(dv, off); break;
        case OP_SET_BUS_FX: this._setBusFx(dv, off); break;
        case OP_DEFINE_CLIP: this._defineClip(dv, off, plen); break;
      }
      off += plen;
    }
  }
}
