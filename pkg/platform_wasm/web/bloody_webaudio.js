// Bloody WebAudio: Pull-ABI event ring consumer for Audio.Wasm.
// Drains binary events from Wasm memory and executes them on WebAudio nodes.

const OP_PLAY_TONE = 1;
const OP_PLAY_CLIP = 2;
const OP_STOP_VOICE = 3;
const OP_SET_MASTER = 4;
const OP_SET_BUS_FX = 5;
const OP_DEFINE_CLIP = 6;
const OP_SET_BUS_GAIN = 7;
const OP_SET_TRACK = 8;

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
    this.busInputs = [];   // per-bus input node; all voices and tracks feed through it
    this.busDry = [];      // per-bus dry path gain (input -> dry -> bus)
    this.busFilters = [];
    this.busDelays = [];
    this.busDelayAux = []; // { fb, wet } nodes paired with busDelays[bus]
    this.voices = new Map(); // voice_id -> { stop(), gainNode }
    this.clips = new Map();  // clip_id -> AudioBuffer
    this.tracks = new Map(); // track_id -> AudioBuffer registered via registerTrack
    this.busTracks = new Map(); // bus -> active track handle
    this.muted = false;
    this.polyphony = 0;
    this._visibilityHooked = false;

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
      // Voices and tracks connect to the bus input, never directly to the bus
      // gain, so bus FX applies to them and FX changes catch playing voices.
      const input = this.ctx.createGain();
      input.gain.value = 1.0;
      const dry = this.ctx.createGain();
      dry.gain.value = 1.0;
      input.connect(dry);
      dry.connect(g);
      this.busInputs.push(input);
      this.busDry.push(dry);
      this.busFilters.push(null);
      this.busDelays.push(null);
      this.busDelayAux.push(null);
    }

    if (typeof document !== "undefined" && !this._visibilityHooked) {
      this._visibilityHooked = true;
      document.addEventListener("visibilitychange", () => {
        if (!this.ctx) return;
        if (document.hidden) {
          if (this.ctx.state === "running") this.ctx.suspend();
        } else if (!this.muted && this.ctx.state === "suspended") {
          this.ctx.resume();
        }
      });
    }

    if (this.ctx.state === "suspended") await this.ctx.resume();
  }

  setMuted(muted) {
    this.muted = muted;
    if (this.masterGain) {
      this.masterGain.gain.value = muted ? 0.0 : 1.0;
    }
  }

  setBusGain(bus, gain) {
    if (!this.ctx || bus >= BUS_COUNT || !this.buses[bus]) return;
    const clamped = Math.max(0, Math.min(2, gain));
    this.buses[bus].gain.setTargetAtTime(clamped, this.ctx.currentTime, 0.015);
  }

  registerTrack(trackId, audioBuffer) {
    this.tracks.set(trackId, audioBuffer);
  }

  setTrack(bus, trackId, gain) {
    if (!this.ctx || bus >= BUS_COUNT) return;
    const now = this.ctx.currentTime;
    const clampedGain = Math.max(0, Math.min(2, gain));
    const prev = this.busTracks.get(bus);
    if (prev) {
      if (prev.trackId === trackId && trackId !== 0) {
        // Same track already playing: retarget gain without retriggering.
        prev.out.gain.setTargetAtTime(clampedGain, now, 0.015);
        return;
      }
      this.busTracks.delete(bus);
      prev.stop(now);
    }
    if (trackId === 0) return;
    const buffer = this.tracks.get(trackId);
    const track = buffer
      ? this._startBufferTrack(bus, trackId, buffer, clampedGain, now)
      : this._startProceduralTrack(bus, trackId, clampedGain, now);
    this.busTracks.set(bus, track);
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
    // Match Audio.Sim bus assignment: music >= 200, voice >= 100, else SFX.
    const busIdx = soundId >= 200 ? BUS_MUSIC : soundId >= 100 ? BUS_VOICE : BUS_SFX;
    panner.connect(this.busInputs[busIdx]);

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
    panner.connect(this.busInputs[busIdx]);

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

    if (bus >= BUS_COUNT || !this.ctx) return;
    const input = this.busInputs[bus];

    // Reset the input to dry-only, then tear down the old FX nodes.
    input.disconnect();
    input.connect(this.busDry[bus]);
    this.busDry[bus].gain.value = 1.0;
    if (this.busFilters[bus]) {
      this.busFilters[bus].disconnect();
      this.busFilters[bus] = null;
    }
    if (this.busDelays[bus]) {
      this.busDelays[bus].disconnect();
      this.busDelays[bus] = null;
    }
    if (this.busDelayAux[bus]) {
      this.busDelayAux[bus].fb.disconnect();
      this.busDelayAux[bus].wet.disconnect();
      this.busDelayAux[bus] = null;
    }

    if (kind === 1) {
      // LowPass: input -> filter -> bus, dry path muted
      const filter = this.ctx.createBiquadFilter();
      filter.type = "lowpass";
      filter.frequency.value = Math.max(20, Math.min(p0, this.ctx.sampleRate * 0.45));
      input.connect(filter);
      filter.connect(this.buses[bus]);
      this.busDry[bus].gain.value = 0.0;
      this.busFilters[bus] = filter;
    } else if (kind === 2) {
      // Delay: input feeds the delay line, wet returns to the bus, and the
      // dry path keeps (1 - mix) so the effect matches the Audio.Sim mix.
      const delay = this.ctx.createDelay(1.0);
      delay.delayTime.value = Math.max(0.001, p0 * 0.001);
      const fb = this.ctx.createGain();
      fb.gain.value = Math.max(0, Math.min(0.95, p1));
      const wet = this.ctx.createGain();
      const mix = Math.max(0, Math.min(1, p2));
      wet.gain.value = mix;
      input.connect(delay);
      delay.connect(fb);
      fb.connect(delay);
      delay.connect(wet);
      wet.connect(this.buses[bus]);
      this.busDry[bus].gain.value = 1.0 - mix;
      this.busDelays[bus] = delay;
      this.busDelayAux[bus] = { fb, wet };
    }
  }

  _setBusGain(dv, off) {
    const bus = dv.getUint32(off, true);
    const gain = dv.getFloat32(off + 4, true);
    this.setBusGain(bus, gain);
  }

  _setTrack(dv, off) {
    const bus = dv.getUint32(off, true);
    const trackId = dv.getUint32(off + 4, true);
    const gain = dv.getFloat32(off + 8, true);
    this.setTrack(bus, trackId, gain);
  }

  _startBufferTrack(bus, trackId, buffer, gain, now) {
    const ctx = this.ctx;
    const out = ctx.createGain();
    out.gain.setValueAtTime(0, now);
    out.gain.setTargetAtTime(gain, now, 0.25);
    out.connect(this.busInputs[bus]);
    const src = ctx.createBufferSource();
    src.buffer = buffer;
    src.loop = true;
    src.connect(out);
    src.start(now);
    return {
      trackId,
      bus,
      out,
      stop: (t) => {
        out.gain.setTargetAtTime(0, t, 0.2);
        try { src.stop(t + 1.2); } catch (e) {}
        src.onended = () => { out.disconnect(); };
      },
    };
  }

  _startProceduralTrack(bus, trackId, gain, now) {
    const ctx = this.ctx;
    const out = ctx.createGain();
    out.gain.setValueAtTime(0, now);
    out.gain.setTargetAtTime(gain, now, 0.4);
    out.connect(this.busInputs[bus]);

    // All roots sit in the same pentatonic family so any track_id is consonant.
    const roots = [55.0, 65.41, 73.42, 82.41, 98.0];
    const penta = [0, 3, 5, 7, 10];
    const root = roots[trackId % roots.length];
    const bpm = 72 + (trackId % 5) * 6;
    const beatSec = 60 / bpm;
    const oscs = [];

    // Bass pulse: low sine chopped by an LFO on its gain.
    const bass = ctx.createOscillator();
    bass.type = "sine";
    bass.frequency.value = root;
    const bassGain = ctx.createGain();
    bassGain.gain.value = 0.28;
    const lfo = ctx.createOscillator();
    lfo.type = "sine";
    lfo.frequency.value = bpm / 60 / 2;
    const lfoDepth = ctx.createGain();
    lfoDepth.gain.value = 0.24;
    lfo.connect(lfoDepth);
    lfoDepth.connect(bassGain.gain);
    bass.connect(bassGain);
    bassGain.connect(out);
    bass.start(now);
    lfo.start(now);
    oscs.push(bass, lfo);

    // Pad: detuned root and fifth through a lowpass, kept very quiet.
    const padFilter = ctx.createBiquadFilter();
    padFilter.type = "lowpass";
    padFilter.frequency.value = 600 + (trackId % 3) * 300;
    const padGain = ctx.createGain();
    padGain.gain.value = 0.045;
    padFilter.connect(padGain);
    padGain.connect(out);
    const padMults = [2, 2 * Math.pow(2, 7 / 12)];
    const padDetunes = [-4, 4];
    for (let i = 0; i < 2; i++) {
      const o = ctx.createOscillator();
      o.type = "triangle";
      o.frequency.value = root * padMults[i];
      o.detune.value = padDetunes[i];
      o.connect(padFilter);
      o.start(now);
      oscs.push(o);
    }

    // Pentatonic arpeggio: lookahead scheduler, one short-lived osc per note.
    const patterns = [
      [0, 1, 2, 3, 4, 3, 2, 1],
      [0, 2, 4, 5, 7, 4, 2, 1],
      [0, 4, 2, 3, 1, 4, 2, 0],
    ];
    const pattern = patterns[trackId % patterns.length];
    const arpType = trackId % 2 === 0 ? "triangle" : "sine";
    const stepSec = beatSec / 2;
    let step = 0;
    let nextTime = now + 0.1;
    const scheduleNote = (idx, t) => {
      const deg = pattern[idx % pattern.length];
      const semi = penta[deg % penta.length] + 12 * Math.floor(deg / penta.length);
      const osc = ctx.createOscillator();
      osc.type = arpType;
      osc.frequency.value = root * 4 * Math.pow(2, semi / 12);
      const g = ctx.createGain();
      const dur = stepSec * 1.8;
      g.gain.setValueAtTime(0, t);
      g.gain.linearRampToValueAtTime(0.09, t + 0.008);
      g.gain.exponentialRampToValueAtTime(0.0005, t + dur);
      osc.connect(g);
      g.connect(out);
      osc.start(t);
      osc.stop(t + dur + 0.02);
      osc.onended = () => { osc.disconnect(); g.disconnect(); };
    };
    const timer = setInterval(() => {
      while (nextTime < ctx.currentTime + 0.25) {
        scheduleNote(step, nextTime);
        step++;
        nextTime += stepSec;
      }
    }, 120);

    return {
      trackId,
      bus,
      out,
      stop: (t) => {
        clearInterval(timer);
        out.gain.setTargetAtTime(0, t, 0.25);
        for (const o of oscs) {
          try { o.stop(t + 1.2); } catch (e) {}
        }
        setTimeout(() => {
          out.disconnect();
          bassGain.disconnect();
          lfoDepth.disconnect();
          padFilter.disconnect();
          padGain.disconnect();
        }, 1600);
      },
    };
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
        case OP_SET_BUS_GAIN: this._setBusGain(dv, off); break;
        case OP_SET_TRACK: this._setTrack(dv, off); break;
      }
      off += plen;
    }
  }
}
