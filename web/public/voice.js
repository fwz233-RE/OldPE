// OldPE Web 3D Proximity & Global Voice Client (/ws/voice)
// Shared binary Opus 16kHz mono 20ms protocol with VR client.
(() => {
  const CODEC_OPUS = 1;
  const SCOPE_3D = 0;
  const SCOPE_GLOBAL = 1;
  const FLAG_EOS = 0x01;
  const FLAG_CLIP = 0x02;

  const SAMPLE_RATE = 16000;
  const FRAME_SAMPLES = 320; // 20ms @ 16kHz
  const MAX_PTT_FRAMES = 750; // 15s max single PTT clip
  const DOWN_HDR = 20;
  const UP_HDR = 6;

  const PREF_MODE = 'oldpe_voice_mode';     // 'ptt' | 'live'
  const PREF_SCOPE = 'oldpe_voice_scope';   // '3d' | 'global'
  const PREF_VOL = 'oldpe_voice_volume';

  const WORKLET_CODE = `
    class OldPEVoiceCapture extends AudioWorkletProcessor {
      constructor() {
        super();
        this._buf = new Float32Array(1024);
        this._len = 0;
      }
      process(inputs) {
        const ch = inputs[0] && inputs[0][0];
        if (!ch || !ch.length) return true;
        for (let i = 0; i < ch.length; i++) {
          this._buf[this._len++] = ch[i];
          if (this._len >= 256) {
            this.port.postMessage(this._buf.slice(0, this._len));
            this._len = 0;
          }
        }
        return true;
      }
    }
    registerProcessor('oldpe-voice-capture', OldPEVoiceCapture);
  `;

  // Crisp pixel-art microphone SVG icons (no text)
  const SVG_MIC = `<svg viewBox="0 0 16 16" shape-rendering="crispEdges" aria-hidden="true">
    <rect x="6" y="2" width="4" height="6" fill="currentColor"/>
    <rect x="4" y="6" width="1" height="3" fill="currentColor"/>
    <rect x="11" y="6" width="1" height="3" fill="currentColor"/>
    <rect x="5" y="9" width="6" height="1" fill="currentColor"/>
    <rect x="7" y="10" width="2" height="3" fill="currentColor"/>
    <rect x="5" y="13" width="6" height="1" fill="currentColor"/>
  </svg>`;

  const SVG_MIC_OFF = `<svg viewBox="0 0 16 16" shape-rendering="crispEdges" aria-hidden="true">
    <rect x="6" y="2" width="4" height="6" fill="currentColor" opacity="0.55"/>
    <rect x="4" y="6" width="1" height="3" fill="currentColor" opacity="0.55"/>
    <rect x="11" y="6" width="1" height="3" fill="currentColor" opacity="0.55"/>
    <rect x="5" y="9" width="6" height="1" fill="currentColor" opacity="0.55"/>
    <rect x="7" y="10" width="2" height="3" fill="currentColor" opacity="0.55"/>
    <rect x="5" y="13" width="6" height="1" fill="currentColor" opacity="0.55"/>
    <path d="M2 2 L14 14" stroke="#ff5555" stroke-width="2"/>
  </svg>`;

  function clamp(v, lo, hi) { return v < lo ? lo : (v > hi ? hi : v); }

  class OldPEVoiceClient {
    constructor() {
      this.module = null;
      this.token = '';
      this.ws = null;
      this.connected = false;
      this.wantConnected = false;
      this.reconnectTimer = null;
      this.pingTimer = null;
      this.selfId = 0;

      // Config (Web defaults: PTT hold-to-record + 3D proximity)
      this.mode = localStorage.getItem(PREF_MODE) === 'live' ? 'live' : 'ptt';
      this.scope = localStorage.getItem(PREF_SCOPE) === 'global' ? 'global' : '3d';
      const savedVol = parseFloat(localStorage.getItem(PREF_VOL));
      this.volume = Number.isFinite(savedVol) ? clamp(savedVol, 0, 1.5) : 1.0;
      this.deafened = false;
      this.liveMuted = false;

      this.cfg = { refDist: 6, maxDist: 28, cullDist: 32 };
      this.peers = new Map();

      // Audio contexts & mic
      this.playCtx = null;
      this.masterGain = null;
      this.micStream = null;
      this.micCtx = null;
      this.micSource = null;
      this.micNode = null;
      this.micSink = null;
      this.micReady = false;
      this.micStarting = null;

      // Resampler state
      this.rsPos = 0;
      this.frameAccum = new Float32Array(FRAME_SAMPLES);
      this.frameAccumLen = 0;

      // Wasm scratch buffers & encoder
      this.encHandle = 0;
      this.wasmInPtr = 0;
      this.wasmOutPtr = 0;
      this.wasmDecInPtr = 0;
      this.wasmDecOutPtr = 0;
      this.wasmPosePtr = 0;
      this.wasmHudPtr = 0;

      // TX state
      this.seq = 0;
      this.uttId = 1;
      this.pttPointerDown = false;
      this.activePointerId = null;
      this.pttHolding = false;
      this.pttFrames = [];
      this.pttSendTimer = null;
      this.pttSending = false;
      this.vadActive = false;
      this.vadHangoverFrames = 0;
      this.isSendingLive = false;

      // In-world & HUD state
      this.inWorld = false;
      this.isTouch = false;
      this.lastBtnRectKey = '';
      this.listener = { valid: false, x: 0, y: 64, z: 0, yawDeg: 0 };
      this.rafId = 0;
      this.uiBuilt = false;
      this.toastTimer = null;

      this._bindGlobalKeys();
    }

    init(mod) {
      this.module = mod;
      this._ensureWasmBuffers();
      if (!this.uiBuilt) this._buildUI();
    }

    _ensureWasmBuffers() {
      const M = this.module;
      if (!M || !M._malloc || !M._oldpe_opus_enc_create) return false;
      if (!this.wasmInPtr) this.wasmInPtr = M._malloc(FRAME_SAMPLES * 4);
      if (!this.wasmOutPtr) this.wasmOutPtr = M._malloc(512);
      if (!this.wasmDecInPtr) this.wasmDecInPtr = M._malloc(512);
      if (!this.wasmDecOutPtr) this.wasmDecOutPtr = M._malloc(FRAME_SAMPLES * 4);
      if (!this.wasmPosePtr) this.wasmPosePtr = M._malloc(16);
      if (!this.wasmHudPtr) this.wasmHudPtr = M._malloc(16);
      if (!this.encHandle) {
        this.encHandle = M._oldpe_opus_enc_create(SAMPLE_RATE, 20000);
      }
      return Boolean(this.encHandle && this.wasmInPtr && this.wasmOutPtr);
    }

    connect(token) {
      if (!token) return;
      this.token = token;
      this.wantConnected = true;
      if (!this.uiBuilt) this._buildUI();
      this._openWs();
      this._startPoseLoop();
      if (this.mode === 'live' && !this.liveMuted) {
        this._ensureMic().catch(() => {});
      }
    }

    disconnect() {
      this.wantConnected = false;
      this.connected = false;
      this.inWorld = false;
      clearTimeout(this.reconnectTimer);
      this.reconnectTimer = null;
      clearInterval(this.pingTimer);
      this.pingTimer = null;
      this._cancelPttSend();
      this.pttPointerDown = false;
      this.activePointerId = null;
      this.pttHolding = false;
      this.pttFrames = [];
      this.vadActive = false;
      this.isSendingLive = false;
      if (this.ws) {
        try { this.ws.close(1000, 'leave'); } catch {}
        this.ws = null;
      }
      this._clearPeers();
      this._stopMic();
      this._stopPoseLoop();
      this._renderUI();
    }

    _openWs() {
      if (!this.wantConnected || !this.token) return;
      clearTimeout(this.reconnectTimer);
      this.reconnectTimer = null;
      if (this.ws && (this.ws.readyState === WebSocket.OPEN || this.ws.readyState === WebSocket.CONNECTING)) return;

      const proto = location.protocol === 'https:' ? 'wss:' : 'ws:';
      const url = `${proto}//${location.host}/ws/voice?token=${encodeURIComponent(this.token)}`;
      const ws = new WebSocket(url);
      ws.binaryType = 'arraybuffer';
      this.ws = ws;

      ws.onopen = () => {
        if (this.ws !== ws) return;
        this.connected = true;
        this._sendControl({ type: 'config', scope: this.scope, deafened: this.deafened });
        clearInterval(this.pingTimer);
        this.pingTimer = setInterval(() => {
          if (this.ws === ws && ws.readyState === WebSocket.OPEN) {
            this._sendControl({ type: 'ping', t: Date.now() });
          }
        }, 15000);
        this._renderUI();
      };

      ws.onmessage = (ev) => {
        if (this.ws !== ws) return;
        if (typeof ev.data === 'string') {
          this._onControlMessage(ev.data);
        } else if (ev.data instanceof ArrayBuffer) {
          this._onAudioFrame(new Uint8Array(ev.data));
        }
      };

      ws.onerror = () => {};

      ws.onclose = () => {
        if (this.ws !== ws) return;
        this.ws = null;
        this.connected = false;
        clearInterval(this.pingTimer);
        this.pingTimer = null;
        this._clearPeers();
        this._renderUI();
        if (this.wantConnected) {
          this.reconnectTimer = setTimeout(() => this._openWs(), 2500);
        }
      };
    }

    _sendControl(obj) {
      if (this.ws && this.ws.readyState === WebSocket.OPEN) {
        try { this.ws.send(JSON.stringify(obj)); } catch {}
      }
    }

    _onControlMessage(raw) {
      let msg;
      try { msg = JSON.parse(raw); } catch { return; }
      if (!msg || typeof msg !== 'object') return;
      if (msg.type === 'hello') {
        this.selfId = msg.selfId || 0;
        if (msg.cfg) {
          this.cfg = {
            refDist: msg.cfg.refDist || 6,
            maxDist: msg.cfg.maxDist || 28,
            cullDist: msg.cfg.cullDist || 32,
          };
        }
        this._clearPeers();
        if (Array.isArray(msg.peers)) {
          for (const p of msg.peers) this._addPeer(p.id, p.username, p.scope);
        }
        this._renderSpeakers();
      } else if (msg.type === 'peer_join') {
        this._addPeer(msg.id, msg.username, msg.scope);
      } else if (msg.type === 'peer_leave') {
        this._removePeer(msg.id);
        this._renderSpeakers();
      } else if (msg.type === 'peer_state') {
        const p = this.peers.get(msg.id);
        if (p) p.scope = msg.scope === 'global' ? 'global' : '3d';
      }
    }

    _addPeer(id, username, scope) {
      if (!id || id === this.selfId) return;
      let p = this.peers.get(id);
      if (p) {
        p.username = username || p.username;
        p.scope = scope === 'global' ? 'global' : '3d';
        return p;
      }
      p = {
        id,
        username: username || ('Player#' + id),
        scope: scope === 'global' ? 'global' : '3d',
        muted: false,
        decHandle: 0,
        panner: null,
        stereoPanner: null,
        gain: null,
        nextTime: 0,
        lastSeq: -1,
        lastUtt: -1,
        lastRxMs: 0,
        x: 0, y: 64, z: 0,
        lastPacketScope: SCOPE_3D,
        speaking: false,
      };
      this.peers.set(id, p);
      return p;
    }

    _removePeer(id) {
      const p = this.peers.get(id);
      if (!p) return;
      this.peers.delete(id);
      if (p.decHandle && this.module && this.module._oldpe_opus_dec_destroy) {
        try { this.module._oldpe_opus_dec_destroy(p.decHandle); } catch {}
      }
      try { if (p.panner) p.panner.disconnect(); } catch {}
      try { if (p.stereoPanner) p.stereoPanner.disconnect(); } catch {}
      try { if (p.gain) p.gain.disconnect(); } catch {}
    }

    _clearPeers() {
      for (const id of Array.from(this.peers.keys())) {
        this._removePeer(id);
      }
    }

    _ensurePlayCtx() {
      if (this.playCtx) {
        if (this.playCtx.state === 'suspended') {
          this.playCtx.resume().catch(() => {});
        }
        return this.playCtx;
      }
      const AC = window.AudioContext || window.webkitAudioContext;
      if (!AC) return null;
      try {
        this.playCtx = new AC();
        this.masterGain = this.playCtx.createGain();
        this.masterGain.gain.value = this.deafened ? 0 : this.volume;
        this.masterGain.connect(this.playCtx.destination);
      } catch {
        this.playCtx = null;
      }
      return this.playCtx;
    }

    // Create & unlock capture AudioContext synchronously inside user gesture (critical for mobile Safari/Chrome!)
    _ensureMicCtxSync() {
      if (this.micCtx) {
        if (this.micCtx.state === 'suspended') {
          this.micCtx.resume().catch(() => {});
        }
        return this.micCtx;
      }
      const AC = window.AudioContext || window.webkitAudioContext;
      if (!AC) return null;
      try {
        this.micCtx = new AC();
        if (this.micCtx.state === 'suspended') {
          this.micCtx.resume().catch(() => {});
        }
      } catch {
        this.micCtx = null;
      }
      return this.micCtx;
    }

    _ensurePeerAudio(peer) {
      const ctx = this._ensurePlayCtx();
      if (!ctx || !this.masterGain) return false;
      if (!this._ensureWasmBuffers()) return false;
      if (!peer.decHandle) {
        peer.decHandle = this.module._oldpe_opus_dec_create(SAMPLE_RATE);
        if (!peer.decHandle) return false;
      }
      if (!peer.gain) {
        peer.gain = ctx.createGain();
        peer.gain.gain.value = 1.0;
        if (typeof ctx.createPanner === 'function') {
          try {
            const pn = ctx.createPanner();
            pn.panningModel = 'HRTF';
            pn.distanceModel = 'linear';
            pn.refDistance = this.cfg.refDist;
            pn.maxDistance = this.cfg.cullDist;
            pn.rolloffFactor = 1;
            pn.coneInnerAngle = 360;
            pn.coneOuterAngle = 360;
            pn.connect(peer.gain);
            peer.panner = pn;
          } catch {
            peer.panner = null;
          }
        }
        if (!peer.panner && typeof ctx.createStereoPanner === 'function') {
          try {
            const sp = ctx.createStereoPanner();
            sp.connect(peer.gain);
            peer.stereoPanner = sp;
          } catch {}
        }
        peer.gain.connect(this.masterGain);
      }
      return true;
    }

    _applyPeerSpatial(peer) {
      if (!peer.gain || !this.playCtx) return;
      const now = this.playCtx.currentTime;
      if (peer.muted || this.deafened) {
        peer.gain.gain.setTargetAtTime(0, now, 0.02);
        return;
      }
      if (peer.lastPacketScope === SCOPE_GLOBAL || !this.listener.valid) {
        if (peer.panner) {
          if (peer.panner.positionX) {
            peer.panner.positionX.setValueAtTime(0, now);
            peer.panner.positionY.setValueAtTime(0, now);
            peer.panner.positionZ.setValueAtTime(0, now);
          } else {
            peer.panner.setPosition(0, 0, 0);
          }
        } else if (peer.stereoPanner) {
          peer.stereoPanner.pan.setValueAtTime(0, now);
        }
        peer.gain.gain.setTargetAtTime(1.0, now, 0.02);
        return;
      }

      const dx = peer.x - this.listener.x;
      const dy = peer.y - this.listener.y;
      const dz = peer.z - this.listener.z;
      const dist = Math.sqrt(dx * dx + dy * dy + dz * dz);
      const refD = this.cfg.refDist;
      const maxD = this.cfg.maxDist;
      const cullD = this.cfg.cullDist;

      let extraFade = 1.0;
      if (dist >= cullD) extraFade = 0.0;
      else if (dist > maxD) extraFade = clamp((cullD - dist) / Math.max(0.5, cullD - maxD), 0, 1);

      if (peer.panner) {
        if (peer.panner.positionX) {
          peer.panner.positionX.setTargetAtTime(dx, now, 0.025);
          peer.panner.positionY.setTargetAtTime(dy, now, 0.025);
          peer.panner.positionZ.setTargetAtTime(dz, now, 0.025);
        } else {
          peer.panner.setPosition(dx, dy, dz);
        }
        peer.gain.gain.setTargetAtTime(extraFade, now, 0.025);
      } else {
        let vol = 1.0;
        if (dist >= cullD) vol = 0.0;
        else if (dist > refD) vol = clamp(1.0 - (dist - refD) / Math.max(1, maxD - refD), 0, 1) * extraFade;
        peer.gain.gain.setTargetAtTime(vol, now, 0.025);
        if (peer.stereoPanner) {
          const horiz = Math.sqrt(dx * dx + dz * dz);
          let pan = 0;
          if (horiz > 0.25) {
            const rad = (this.listener.yawDeg || 0) * Math.PI / 180;
            const rx = -Math.cos(rad), rz = -Math.sin(rad);
            pan = clamp(((dx * rx + dz * rz) / horiz) * Math.min(1, horiz / 2.5) * 0.85, -0.85, 0.85);
          }
          peer.stereoPanner.pan.setTargetAtTime(pan, now, 0.025);
        }
      }
    }

    _onAudioFrame(u8) {
      if (u8.length < DOWN_HDR || !this.module) return;
      const dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength);
      const meta = dv.getUint8(0);
      const codec = meta & 0x0f;
      const scope = (meta >> 4) & 0x0f;
      const flags = dv.getUint8(1);
      if (codec !== CODEC_OPUS) return;

      const speakerId = dv.getUint16(2, true);
      const seq = dv.getUint16(4, true);
      const uttId = dv.getUint16(6, true);
      const sx = dv.getFloat32(8, true);
      const sy = dv.getFloat32(12, true);
      const sz = dv.getFloat32(16, true);
      const payloadLen = u8.length - DOWN_HDR;

      let peer = this.peers.get(speakerId);
      if (!peer) peer = this._addPeer(speakerId, 'Player#' + speakerId, scope === SCOPE_GLOBAL ? 'global' : '3d');
      if (!peer || peer.muted || this.deafened) return;

      peer.x = sx;
      peer.y = sy;
      peer.z = sz;
      peer.lastPacketScope = scope;

      const isEos = (flags & FLAG_EOS) !== 0;
      if (payloadLen === 0 && isEos) {
        peer.speaking = false;
        peer.lastSeq = -1;
        this._renderSpeakers();
        return;
      }

      if (!this._ensurePeerAudio(peer)) return;

      const nowMs = performance.now();
      const gap = (peer.lastUtt === uttId && peer.lastSeq >= 0) ? ((seq - peer.lastSeq) & 0xffff) : 1;
      if (gap === 0 || gap > 32768) return;

      const M = this.module;
      const ctx = this.playCtx;
      if (!ctx) return;
      if (ctx.state !== 'running') ctx.resume().catch(() => {});

      const nowAudio = ctx.currentTime;
      if (peer.lastUtt !== uttId || nowMs - peer.lastRxMs > 260 || peer.nextTime < nowAudio - 0.02 || peer.nextTime > nowAudio + 0.45) {
        peer.nextTime = nowAudio + 0.06;
      }

      if (gap > 1 && gap <= 3 && peer.lastUtt === uttId) {
        for (let m = 1; m < gap; m++) {
          const nPlc = M._oldpe_opus_decode_f32(peer.decHandle, 0, 0, this.wasmDecOutPtr, FRAME_SAMPLES);
          if (nPlc > 0) this._queuePeerPcm(peer, nPlc);
        }
      }

      M.HEAPU8.set(u8.subarray(DOWN_HDR), this.wasmDecInPtr);
      const nDec = M._oldpe_opus_decode_f32(peer.decHandle, this.wasmDecInPtr, payloadLen, this.wasmDecOutPtr, FRAME_SAMPLES);
      if (nDec > 0) {
        this._queuePeerPcm(peer, nDec);
      }

      peer.lastSeq = seq;
      peer.lastUtt = uttId;
      peer.lastRxMs = nowMs;
      const wasSpeaking = peer.speaking;
      peer.speaking = !isEos;
      this._applyPeerSpatial(peer);
      if (!wasSpeaking || isEos) this._renderSpeakers();
    }

    _queuePeerPcm(peer, sampleCount) {
      const ctx = this.playCtx;
      if (!ctx || !peer.gain) return;
      const buf = ctx.createBuffer(1, sampleCount, SAMPLE_RATE);
      const ch = buf.getChannelData(0);
      const base = this.wasmDecOutPtr >> 2;
      ch.set(this.module.HEAPF32.subarray(base, base + sampleCount));
      const src = ctx.createBufferSource();
      src.buffer = buf;
      src.connect(peer.panner || peer.stereoPanner || peer.gain);
      const startAt = Math.max(ctx.currentTime + 0.005, peer.nextTime);
      src.start(startAt);
      peer.nextTime = startAt + (sampleCount / SAMPLE_RATE);
    }

    // ---- Mic Capture & Opus Encoding ----
    async _ensureMic() {
      if (this.micReady) {
        if (this.micCtx && this.micCtx.state !== 'running') {
          await this.micCtx.resume().catch(() => {});
        }
        return true;
      }
      if (this.micStarting) return this.micStarting;

      // Unlock/create both AudioContexts synchronously before awaiting getUserMedia!
      this._ensurePlayCtx();
      const ctx = this._ensureMicCtxSync();

      this.micStarting = (async () => {
        if (!window.isSecureContext || !navigator.mediaDevices || !navigator.mediaDevices.getUserMedia) {
          this._toast('需 HTTPS 环境才能使用麦克风');
          return false;
        }
        if (!ctx || !this._ensureWasmBuffers()) {
          this._toast('语音编码器尚未就绪');
          return false;
        }
        let stream;
        try {
          stream = await navigator.mediaDevices.getUserMedia({
            audio: {
              channelCount: 1,
              echoCancellation: true,
              noiseSuppression: true,
              autoGainControl: true,
            },
            video: false,
          });
        } catch {
          this._toast('未获得麦克风权限');
          return false;
        }

        if (ctx.state !== 'running') {
          await ctx.resume().catch(() => {});
        }
        const source = ctx.createMediaStreamSource(stream);
        const zeroGain = ctx.createGain();
        zeroGain.gain.value = 0;
        zeroGain.connect(ctx.destination);

        let node = null;
        if (ctx.audioWorklet && typeof Blob !== 'undefined') {
          try {
            const blob = new Blob([WORKLET_CODE], { type: 'application/javascript' });
            const url = URL.createObjectURL(blob);
            await ctx.audioWorklet.addModule(url);
            URL.revokeObjectURL(url);
            node = new AudioWorkletNode(ctx, 'oldpe-voice-capture');
            node.port.onmessage = (ev) => this._onMicChunk(ev.data, ctx.sampleRate);
          } catch {
            node = null;
          }
        }
        if (!node && typeof ctx.createScriptProcessor === 'function') {
          node = ctx.createScriptProcessor(1024, 1, 1);
          node.onaudioprocess = (ev) => {
            const ch = ev.inputBuffer.getChannelData(0);
            this._onMicChunk(ch, ctx.sampleRate);
          };
        }
        if (!node) {
          stream.getTracks().forEach((t) => t.stop());
          this._toast('当前浏览器不支持录音');
          return false;
        }

        source.connect(node);
        node.connect(zeroGain);
        this.micStream = stream;
        this.micSource = source;
        this.micNode = node;
        this.micSink = zeroGain;
        this.micReady = true;
        this.rsPos = 0;
        this.frameAccumLen = 0;
        return true;
      })().finally(() => {
        this.micStarting = null;
      });
      return this.micStarting;
    }

    _stopMic() {
      this.micReady = false;
      try { if (this.micNode) this.micNode.disconnect(); } catch {}
      try { if (this.micSource) this.micSource.disconnect(); } catch {}
      try { if (this.micSink) this.micSink.disconnect(); } catch {}
      if (this.micStream) {
        this.micStream.getTracks().forEach((t) => { try { t.stop(); } catch {} });
      }
      if (this.micCtx) {
        this.micCtx.close().catch(() => {});
      }
      this.micNode = null;
      this.micSource = null;
      this.micSink = null;
      this.micStream = null;
      this.micCtx = null;
    }

    _onMicChunk(inputFloat32, inRate) {
      if (!this.connected || !this.encHandle) return;
      const shouldCapture = (this.mode === 'ptt' && this.pttHolding)
        || (this.mode === 'live' && !this.liveMuted && this.inWorld);
      if (!shouldCapture) return;

      const ratio = inRate / SAMPLE_RATE;
      const len = inputFloat32.length;
      let pos = this.rsPos;
      while (pos < len) {
        const i0 = Math.floor(pos);
        const i1 = i0 + 1 < len ? i0 + 1 : i0;
        const frac = pos - i0;
        const sample = inputFloat32[i0] * (1 - frac) + inputFloat32[i1] * frac;
        this.frameAccum[this.frameAccumLen++] = sample;
        if (this.frameAccumLen >= FRAME_SAMPLES) {
          this._onFrame16k(this.frameAccum);
          this.frameAccumLen = 0;
        }
        pos += ratio;
      }
      this.rsPos = pos - len;
    }

    _encodeFrame(pcm320) {
      const M = this.module;
      if (!M || !this.encHandle) return null;
      const base = this.wasmInPtr >> 2;
      M.HEAPF32.set(pcm320, base);
      const nBytes = M._oldpe_opus_encode_f32(this.encHandle, this.wasmInPtr, FRAME_SAMPLES, this.wasmOutPtr, 512);
      if (nBytes <= 0) return null;
      return M.HEAPU8.slice(this.wasmOutPtr, this.wasmOutPtr + nBytes);
    }

    _sendAudioPacket(payload, flags, uttId) {
      if (!this.ws || this.ws.readyState !== WebSocket.OPEN) return;
      const len = payload ? payload.length : 0;
      const pkt = new Uint8Array(UP_HDR + len);
      const dv = new DataView(pkt.buffer);
      const scopeByte = this.scope === 'global' ? SCOPE_GLOBAL : SCOPE_3D;
      dv.setUint8(0, (scopeByte << 4) | CODEC_OPUS);
      dv.setUint8(1, flags);
      dv.setUint16(2, (this.seq++) & 0xffff, true);
      dv.setUint16(4, uttId & 0xffff, true);
      if (len > 0) pkt.set(payload, UP_HDR);
      try { this.ws.send(pkt); } catch {}
    }

    _onFrame16k(pcm320) {
      if (this.mode === 'ptt') {
        if (!this.pttHolding) return;
        if (this.pttFrames.length >= MAX_PTT_FRAMES) {
          this.endPtt();
          return;
        }
        const opus = this._encodeFrame(pcm320);
        if (opus) this.pttFrames.push(opus);
        return;
      }

      // Live mode: RMS VAD with 320ms (16-frame) hangover
      let sumSq = 0;
      for (let i = 0; i < FRAME_SAMPLES; i++) sumSq += pcm320[i] * pcm320[i];
      const rms = Math.sqrt(sumSq / FRAME_SAMPLES);
      if (rms > 0.015) {
        if (!this.vadActive) {
          this.vadActive = true;
          this.uttId = (this.uttId + 1) & 0xffff || 1;
          this.isSendingLive = true;
          this._renderUI();
        }
        this.vadHangoverFrames = 16;
      } else if (this.vadActive) {
        if (this.vadHangoverFrames > 0) {
          this.vadHangoverFrames--;
        } else {
          this.vadActive = false;
          this.isSendingLive = false;
          this._sendAudioPacket(null, FLAG_EOS, this.uttId);
          this._renderUI();
          return;
        }
      } else {
        return;
      }

      const opus = this._encodeFrame(pcm320);
      if (opus) this._sendAudioPacket(opus, 0, this.uttId);
    }

    // ---- PTT Hold-to-Record & Release-to-Send (race-free on mobile!) ----
    startPtt() {
      if (!this.connected || !this.inWorld || this.mode !== 'ptt') return;
      this.pttPointerDown = true;
      this._ensurePlayCtx();
      this._ensureMicCtxSync();
      this._cancelPttSend();

      if (this.micReady) {
        if (this.micCtx && this.micCtx.state !== 'running') {
          this.micCtx.resume().catch(() => {});
        }
        this.pttFrames = [];
        this.frameAccumLen = 0;
        this.rsPos = 0;
        this.pttHolding = true;
        this._renderUI();
        return;
      }

      // First press: request mic permission; only enter recording if finger/key is STILL held after grant!
      const wasReady = this.micReady;
      this._ensureMic().then((ok) => {
        if (!ok || !this.connected || !this.inWorld || this.mode !== 'ptt') {
          this.pttHolding = false;
          this._renderUI();
          return;
        }
        if (!this.pttPointerDown) {
          if (!wasReady) this._toast('麦克风已就绪，按住即可说话');
          this.pttHolding = false;
          this._renderUI();
          return;
        }
        this.pttFrames = [];
        this.frameAccumLen = 0;
        this.rsPos = 0;
        this.pttHolding = true;
        this._renderUI();
      });
    }

    endPtt() {
      this.pttPointerDown = false;
      this.activePointerId = null;
      if (!this.pttHolding) {
        this._renderUI();
        return;
      }
      this.pttHolding = false;

      // Flush partial tail frame so short utterances never get dropped
      if (this.frameAccumLen > 0) {
        this.frameAccum.fill(0, this.frameAccumLen);
        const tail = this._encodeFrame(this.frameAccum);
        if (tail) this.pttFrames.push(tail);
        this.frameAccumLen = 0;
      }

      const frames = this.pttFrames;
      this.pttFrames = [];
      if (frames.length >= 1) {
        this._sendPttClip(frames);
      }
      this._renderUI();
    }

    _sendPttClip(frames) {
      this._cancelPttSend();
      const utt = (this.uttId = (this.uttId + 1) & 0xffff || 1);
      let idx = 0;
      this.pttSending = true;

      const sendOne = () => {
        if (idx >= frames.length || !this.connected) {
          this.pttSending = false;
          this.pttSendTimer = null;
          this._renderUI();
          return false;
        }
        const isLast = idx === frames.length - 1;
        const flags = FLAG_CLIP | (isLast ? FLAG_EOS : 0);
        this._sendAudioPacket(frames[idx], flags, utt);
        idx++;
        if (isLast) {
          this.pttSending = false;
          this.pttSendTimer = null;
          this._renderUI();
          return false;
        }
        return true;
      };

      // Prefill 4 frames immediately then pace at 18ms so 3D pos tracks live & bandwidth stays flat
      for (let i = 0; i < 4; i++) {
        if (!sendOne()) return;
      }
      this.pttSendTimer = setInterval(() => {
        if (!sendOne() && this.pttSendTimer) {
          clearInterval(this.pttSendTimer);
          this.pttSendTimer = null;
        }
      }, 18);
    }

    _cancelPttSend() {
      if (this.pttSendTimer) {
        clearInterval(this.pttSendTimer);
        this.pttSendTimer = null;
      }
      if (this.pttSending) {
        this.pttSending = false;
        this._sendAudioPacket(null, FLAG_CLIP | FLAG_EOS, this.uttId);
      }
    }

    // ---- Settings API (invoked from native MCPE Pause -> Web Settings -> Voice Chat) ----
    async setMode(nextMode) {
      if (nextMode !== 'ptt' && nextMode !== 'live') return;
      if (this.mode === nextMode) return;
      if (this.pttHolding || this.pttPointerDown) this.endPtt();
      if (this.vadActive) {
        this.vadActive = false;
        this.isSendingLive = false;
        this._sendAudioPacket(null, FLAG_EOS, this.uttId);
      }
      this.mode = nextMode;
      localStorage.setItem(PREF_MODE, nextMode);
      if (nextMode === 'live') {
        this.liveMuted = false;
        const ok = await this._ensureMic();
        if (!ok) this.liveMuted = true;
      }
      this._renderUI();
    }

    setScope(nextScope) {
      if (nextScope !== '3d' && nextScope !== 'global') return;
      this.scope = nextScope;
      localStorage.setItem(PREF_SCOPE, nextScope);
      this._sendControl({ type: 'config', scope: this.scope, deafened: this.deafened });
      this._renderUI();
    }

    setDeafened(val) {
      this.deafened = Boolean(val);
      if (this.masterGain && this.playCtx) {
        this.masterGain.gain.setTargetAtTime(this.deafened ? 0 : this.volume, this.playCtx.currentTime, 0.02);
      }
      this._sendControl({ type: 'config', scope: this.scope, deafened: this.deafened });
      this._renderUI();
    }

    setVolume(v) {
      this.volume = clamp(Number(v) || 0, 0, 1.5);
      localStorage.setItem(PREF_VOL, String(this.volume));
      if (this.masterGain && this.playCtx && !this.deafened) {
        this.masterGain.gain.setTargetAtTime(this.volume, this.playCtx.currentTime, 0.02);
      }
    }

    async toggleLiveMute() {
      if (this.liveMuted) {
        this.liveMuted = false;
        this._renderUI();
        const ok = await this._ensureMic();
        if (!ok) {
          this.liveMuted = true;
          this._renderUI();
        }
      } else {
        this.liveMuted = true;
        if (this.vadActive) {
          this.vadActive = false;
          this.isSendingLive = false;
          this._sendAudioPacket(null, FLAG_EOS, this.uttId);
        }
        this._renderUI();
      }
    }

    // ---- 60fps Listener Pose + Exact In-World HUD Sync ----
    _startPoseLoop() {
      if (this.rafId) return;
      const canvas = document.getElementById('canvas');
      const tick = () => {
        if (!this.wantConnected) {
          this.rafId = 0;
          return;
        }
        const M = this.module;
        if (M && M._oldpe_get_voice_hud_state && this.wasmHudPtr) {
          const flags = M._oldpe_get_voice_hud_state(this.wasmHudPtr);
          const nowInWorld = (flags & 1) !== 0;
          const nowTouch = (flags & 2) !== 0;
          const stateChanged = (nowInWorld !== this.inWorld || nowTouch !== this.isTouch);
          this.inWorld = nowInWorld;
          this.isTouch = nowTouch;

          // If leaving world / opening menu while holding PTT, cleanly release!
          if (!nowInWorld && (this.pttHolding || this.pttPointerDown)) {
            this.endPtt();
          }

          if (nowInWorld && nowTouch && canvas && this.elTouchBtn) {
            const base = this.wasmHudPtr >> 2;
            const F = M.HEAPF32;
            const nx = F[base], ny = F[base + 1], nw = F[base + 2], nh = F[base + 3];
            if (nw > 0 && nh > 0) {
              const r = canvas.getBoundingClientRect();
              const x = Math.round(r.left + nx * r.width);
              const y = Math.round(r.top + ny * r.height);
              const w = Math.max(24, Math.round(nw * r.width));
              const h = Math.max(24, Math.round(nh * r.height));
              const rk = `${x},${y},${w},${h}`;
              if (rk !== this.lastBtnRectKey) {
                this.lastBtnRectKey = rk;
                this.elTouchBtn.style.left = x + 'px';
                this.elTouchBtn.style.top = y + 'px';
                this.elTouchBtn.style.width = w + 'px';
                this.elTouchBtn.style.height = h + 'px';
              }
            }
          }
          if (stateChanged) this._renderUI();
        }

        if (this.inWorld && M && M._oldpe_get_listener_pose && this.wasmPosePtr) {
          const valid = M._oldpe_get_listener_pose(this.wasmPosePtr);
          if (valid) {
            const base = this.wasmPosePtr >> 2;
            const F = M.HEAPF32;
            this.listener.x = F[base];
            this.listener.y = F[base + 1];
            this.listener.z = F[base + 2];
            this.listener.yawDeg = F[base + 3];
            this.listener.valid = true;

            if (this.playCtx && this.playCtx.listener) {
              const L = this.playCtx.listener;
              const rad = this.listener.yawDeg * Math.PI / 180;
              const fx = -Math.sin(rad);
              const fz = Math.cos(rad);
              const now = this.playCtx.currentTime;
              try {
                if (L.forwardX) {
                  L.positionX.setValueAtTime(0, now);
                  L.positionY.setValueAtTime(0, now);
                  L.positionZ.setValueAtTime(0, now);
                  L.forwardX.setValueAtTime(fx, now);
                  L.forwardY.setValueAtTime(0, now);
                  L.forwardZ.setValueAtTime(fz, now);
                  L.upX.setValueAtTime(0, now);
                  L.upY.setValueAtTime(1, now);
                  L.upZ.setValueAtTime(0, now);
                } else if (L.setOrientation) {
                  L.setPosition(0, 0, 0);
                  L.setOrientation(fx, 0, fz, 0, 1, 0);
                }
              } catch {}
            }
          }
        }

        const nowMs = performance.now();
        let speakerChanged = false;
        for (const p of this.peers.values()) {
          if (p.speaking && nowMs - p.lastRxMs > 420) {
            p.speaking = false;
            speakerChanged = true;
          }
          if (p.speaking || (nowMs - p.lastRxMs < 600)) {
            this._applyPeerSpatial(p);
          }
        }
        if (speakerChanged) this._renderSpeakers();

        this.rafId = requestAnimationFrame(tick);
      };
      this.rafId = requestAnimationFrame(tick);
    }

    _stopPoseLoop() {
      if (this.rafId) {
        cancelAnimationFrame(this.rafId);
        this.rafId = 0;
      }
    }

    // ---- Keyboard Push-to-Talk (Hold V; completely silent/empty UI on desktop when idle) ----
    _bindGlobalKeys() {
      window.addEventListener('keydown', (e) => {
        if (e.code !== 'KeyV' || e.repeat || e.ctrlKey || e.metaKey || e.altKey) return;
        if (!this.connected || !this.inWorld || this.mode !== 'ptt') return;
        const ae = document.activeElement;
        if (ae && (ae.tagName === 'INPUT' || ae.tagName === 'TEXTAREA')) return;
        if (this.module && this.module._oldpe_is_typing_or_menu && this.module._oldpe_is_typing_or_menu()) return;
        e.preventDefault();
        e.stopPropagation();
        this.startPtt();
      }, true);

      window.addEventListener('keyup', (e) => {
        if (e.code !== 'KeyV') return;
        if (this.pttHolding || this.pttPointerDown) {
          e.preventDefault();
          e.stopPropagation();
          this.endPtt();
        }
      }, true);

      window.addEventListener('blur', () => {
        if (this.pttHolding || this.pttPointerDown) this.endPtt();
      });
    }

    // ---- Minimal Native-Aligned Pixel UI (Touch: single icon button between Pause & Chat; Desktop: empty when idle) ----
    _buildUI() {
      this.uiBuilt = true;
      const style = document.createElement('style');
      style.textContent = `
        #voiceTouchBtn {
          position: fixed; z-index: 60; display: none;
          align-items: center; justify-content: center;
          padding: 0; margin: 0; box-sizing: border-box;
          border: 2px solid rgba(0, 0, 0, 0.72);
          background: rgba(110, 110, 110, 0.78);
          color: #ffffff;
          box-shadow: inset 2px 2px 0 rgba(255,255,255,0.28), inset -2px -2px 0 rgba(0,0,0,0.38);
          user-select: none; -webkit-user-select: none; -webkit-touch-callout: none;
          touch-action: none; cursor: pointer; outline: none;
          -webkit-tap-highlight-color: transparent;
        }
        #voiceTouchBtn.visible { display: flex; }
        #voiceTouchBtn svg { width: 64%; height: 64%; pointer-events: none; filter: drop-shadow(1px 1px 0 rgba(0,0,0,0.8)); }
        #voiceTouchBtn.rec {
          background: rgba(190, 44, 44, 0.92);
          border-color: #ff6666;
          box-shadow: 0 0 10px rgba(255, 70, 70, 0.75), inset 2px 2px 0 rgba(255,255,255,0.28);
        }
        #voiceTouchBtn.sending {
          background: rgba(45, 130, 62, 0.9);
          border-color: #55ff55;
        }
        #voiceTouchBtn.live-on {
          background: rgba(54, 126, 42, 0.85);
          border-color: #36d64a;
        }
        #voiceTouchBtn.live-talking {
          background: rgba(70, 168, 52, 0.95);
          border-color: #66ff66;
          box-shadow: 0 0 10px rgba(85, 255, 85, 0.7);
        }
        #voiceTouchBtn.muted {
          background: rgba(70, 70, 70, 0.72);
          color: #cccccc;
        }
        #voiceOverlayInfo {
          position: fixed; right: 10px; top: 54px; z-index: 59;
          display: flex; flex-direction: column; align-items: flex-end; gap: 4px;
          pointer-events: none; user-select: none; -webkit-user-select: none;
          font-family: "Courier New", "PingFang SC", "Microsoft YaHei", monospace;
        }
        .v-badge {
          background: rgba(18, 18, 18, 0.78); color: #e8ffe8;
          border: 2px solid #000; padding: 2px 7px; font-size: 11px; font-weight: 700;
          text-shadow: 1px 1px 0 #000; display: flex; align-items: center; gap: 5px;
        }
        .v-dot { width: 6px; height: 6px; background: #55ff55; display: inline-block; }
        .v-dot.rec { background: #ff5555; }
        #voiceToast {
          background: rgba(24, 20, 20, 0.88); color: #ffdf8e;
          border: 2px solid #000; padding: 3px 8px; font-size: 11px;
          text-shadow: 1px 1px 0 #000; display: none;
        }
      `;
      document.head.appendChild(style);

      const btn = document.createElement('button');
      btn.id = 'voiceTouchBtn';
      btn.type = 'button';
      btn.setAttribute('aria-label', 'Voice');
      btn.innerHTML = SVG_MIC;
      document.body.appendChild(btn);

      const info = document.createElement('div');
      info.id = 'voiceOverlayInfo';
      info.innerHTML = `<div id="voiceSpeakers"></div><div id="voiceToast"></div>`;
      document.body.appendChild(info);

      this.elTouchBtn = btn;
      this.elSpeakers = info.querySelector('#voiceSpeakers');
      this.elToast = info.querySelector('#voiceToast');

      // Block all touch/mouse/context events from reaching MCPE canvas
      btn.addEventListener('contextmenu', (e) => { e.preventDefault(); e.stopPropagation(); });
      for (const ev of ['mousedown', 'mouseup', 'mousemove', 'touchstart', 'touchmove', 'touchend', 'touchcancel', 'click']) {
        btn.addEventListener(ev, (e) => {
          e.stopPropagation();
          if (ev === 'touchstart' || ev === 'touchmove') e.preventDefault();
        }, { passive: false });
      }

      btn.addEventListener('pointerdown', (e) => {
        e.preventDefault();
        e.stopPropagation();
        try { btn.setPointerCapture(e.pointerId); } catch {}
        if (this.mode === 'ptt') {
          this.activePointerId = e.pointerId;
          this.startPtt();
        } else {
          this.toggleLiveMute();
        }
      });

      const releasePointer = (e) => {
        if (this.mode !== 'ptt') return;
        if (this.activePointerId !== null && e.pointerId !== undefined && e.pointerId !== this.activePointerId) return;
        if (this.pttPointerDown || this.pttHolding) {
          this.endPtt();
        }
      };
      btn.addEventListener('pointerup', releasePointer);
      btn.addEventListener('pointercancel', releasePointer);
      btn.addEventListener('lostpointercapture', releasePointer);
      window.addEventListener('pointerup', releasePointer);
      window.addEventListener('pointercancel', releasePointer);

      this._renderUI();
    }

    _toast(msg) {
      if (!this.elToast) return;
      this.elToast.textContent = msg;
      this.elToast.style.display = 'block';
      clearTimeout(this.toastTimer);
      this.toastTimer = setTimeout(() => {
        if (this.elToast) this.elToast.style.display = 'none';
      }, 2400);
    }

    _renderSpeakers() {
      if (!this.elSpeakers) return;
      if (!this.inWorld || !this.connected) {
        this.elSpeakers.innerHTML = '';
        return;
      }
      let html = '';
      // On desktop (no visible mic button), show a tiny active indicator ONLY while transmitting
      if (!this.isTouch) {
        if (this.pttHolding) {
          html += `<div class="v-badge"><span class="v-dot rec"></span><span>MIC</span></div>`;
        } else if (this.pttSending || this.isSendingLive) {
          html += `<div class="v-badge"><span class="v-dot"></span><span>MIC</span></div>`;
        }
      }
      for (const p of this.peers.values()) {
        if (!p.speaking || p.muted || this.deafened) continue;
        html += `<div class="v-badge"><span class="v-dot"></span><span>${this._esc(p.username)}</span></div>`;
      }
      this.elSpeakers.innerHTML = html;
    }

    _esc(s) {
      return String(s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
    }

    _renderUI() {
      if (!this.uiBuilt || !this.elTouchBtn) return;
      const showTouchBtn = this.inWorld && this.isTouch && this.connected;
      this.elTouchBtn.className = showTouchBtn ? 'visible' : '';
      if (showTouchBtn) {
        if (this.mode === 'ptt') {
          this.elTouchBtn.innerHTML = SVG_MIC;
          if (this.pttHolding) this.elTouchBtn.classList.add('rec');
          else if (this.pttSending) this.elTouchBtn.classList.add('sending');
        } else {
          if (this.liveMuted) {
            this.elTouchBtn.innerHTML = SVG_MIC_OFF;
            this.elTouchBtn.classList.add('muted');
          } else {
            this.elTouchBtn.innerHTML = SVG_MIC;
            this.elTouchBtn.classList.add(this.isSendingLive ? 'live-talking' : 'live-on');
          }
        }
      }
      this._renderSpeakers();
    }
  }

  window.OldPEVoice = new OldPEVoiceClient();
})();
