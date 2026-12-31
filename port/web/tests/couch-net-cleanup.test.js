// Red-first & regression tests for Wave 4 couch/net/cleanup changes:
// - p2p.js / net.js runtime window.COZY_ICE_SERVERS + TURN relay candidate preservation
// - p2p.js / net.js background tab keepalive heartbeat while document.hidden
// - touch.js non-blocking web_shared gamepad rumble consumer & deduplication
// - debug.gpu_stable_vertex_arrays removal (preserving indexed_draws & network.smooth_catch_up)
//
// Run: node --test "port/web/tests/couch-net-cleanup.test.js"

'use strict';

const test = require('node:test');
const assert = require('node:assert');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const ROOT = path.resolve(__dirname, '../../..');
const SITE = path.resolve(__dirname, '../site');

function loadSiteScript(filename, sandboxExtras = {}) {
  const code = fs.readFileSync(path.join(SITE, filename), 'utf8');
  const listeners = new Map();
  const doc = {
    hidden: false,
    visibilityState: 'visible',
    pointerLockElement: null,
    exitPointerLock: () => {},
    addEventListener(type, fn) {
      if (!listeners.has(type)) listeners.set(type, new Set());
      listeners.get(type).add(fn);
    },
    removeEventListener(type, fn) {
      if (listeners.has(type)) listeners.get(type).delete(fn);
    },
    dispatch(type) {
      for (const fn of listeners.get(type) || []) fn();
    },
    createElement() {
      return {
        style: {},
        className: '',
        textContent: '',
        classList: { add() {}, remove() {} },
        append() {},
        addEventListener() {},
      };
    },
  };
  const win = {
    document: doc,
    navigator: {
      maxTouchPoints: 0,
      getGamepads: () => [],
      vibrate: () => {},
    },
    performance: { now: () => Date.now() },
    matchMedia: () => ({ matches: false }),
    addEventListener: () => {},
    requestAnimationFrame: () => 0,
    setInterval,
    clearInterval,
    setTimeout,
    clearTimeout,
    TextEncoder,
    TextDecoder,
    Uint8Array,
    Int32Array,
    Uint32Array,
    ArrayBuffer,
    Atomics,
    Promise,
    Map,
    Set,
    Math,
    Date,
    Number,
    String,
    Array,
    Object,
    RegExp,
    JSON,
    console,
    crypto: globalThis.crypto,
    ...sandboxExtras,
  };
  win.window = win;
  win.self = win;
  win.globalThis = win;
  const context = vm.createContext(win);
  vm.runInContext(code, context, { filename });
  return { win, doc };
}

test('p2p.js merges window.COZY_ICE_SERVERS ahead of STUN defaults and preserves relay candidates when TURN is configured', async () => {
  const createdConfigs = [];
  const describedTexts = [];
  const fakeCert = { id: 'cert-1' };

  class FakeRTCPeerConnection {
    static async generateCertificate() {
      return fakeCert;
    }
    constructor(config) {
      createdConfigs.push(config);
      this.config = config;
      this.localDescription = null;
      this.onicecandidate = null;
      this.closed = false;
    }
    createDataChannel(label, opts) {
      this.dc = {
        label,
        opts,
        readyState: 'open',
        bufferedAmount: 0,
        sent: [],
        send(data) { this.sent.push(data); },
      };
      return this.dc;
    }
    async createOffer() {
      return {
        type: 'offer',
        sdp: [
          'v=0',
          'a=mid:0',
          'a=ice-ufrag:abcd',
          'a=ice-pwd:012345678901234567890123',
          'a=fingerprint:sha-256 ' + Array(32).fill('AA').join(':'),
          'a=candidate:1 1 udp 2122260223 192.168.1.50 50001 typ host',
          'a=candidate:2 1 udp 1686052607 203.0.113.10 50002 typ srflx raddr 192.168.1.50 rport 50001',
          'a=candidate:3 1 udp 41885439 198.51.100.77 60003 typ relay raddr 203.0.113.10 rport 50002',
          '',
        ].join('\r\n'),
      };
    }
    async setLocalDescription(desc) {
      this.localDescription = desc;
    }
    close() {
      this.closed = true;
    }
  }

  const heap = new Uint8Array(65536);
  let nextPtr = 64;
  const fakeModule = {
    HEAPU8: heap,
    _malloc(n) { const p = nextPtr; nextPtr += n + 16; return p; },
    _free() {},
    _web_p2p_fingerprint() {},
    _web_p2p_described(index, ptr) {
      let end = ptr;
      while (heap[end] !== 0) end++;
      describedTexts.push(new TextDecoder().decode(heap.subarray(ptr, end)));
    },
    _web_p2p_receive() {},
  };

  // Case 1: TURN configured via window.COZY_ICE_SERVERS -> merged ahead of STUN defaults AND relay candidate kept
  const { win } = loadSiteScript('p2p.js', {
    RTCPeerConnection: FakeRTCPeerConnection,
    COZY_ICE_SERVERS: [
      { urls: ['turn:turn.example.com:3478?transport=udp', 'turns:turn.example.com:443?transport=tcp'], username: 'u', credential: 'p' },
    ],
  });
  win.HaloP2P.attach(fakeModule);
  win.HaloP2P.command(1, 0, null); // COMMAND_CREATE
  await new Promise((r) => setTimeout(r, 20));

  assert.strictEqual(createdConfigs.length, 1);
  assert.ok(createdConfigs[0].iceServers.length >= 2, 'TURN server should be merged alongside STUN defaults');
  assert.deepStrictEqual(createdConfigs[0].iceServers[0].urls, [
    'turn:turn.example.com:3478?transport=udp',
    'turns:turn.example.com:443?transport=tcp',
  ]);
  assert.ok(
    createdConfigs[0].iceServers.some((s) => [].concat(s.urls).some((u) => u.startsWith('stun:'))),
    'STUN defaults must remain present',
  );
  assert.ok(describedTexts.length >= 1);
  const tokensWithTurn = describedTexts[0].split(' ');
  assert.ok(tokensWithTurn.includes('203.0.113.10:50002'), 'srflx candidate should be present');
  assert.ok(tokensWithTurn.includes('198.51.100.77:60003'), 'relay candidate must be preserved when TURN is configured');
  assert.ok(
    tokensWithTurn.indexOf('198.51.100.77:60003') < tokensWithTurn.indexOf('192.168.1.50:50001'),
    'relay candidate should rank ahead of private host candidates',
  );
  win.HaloP2P.command(5, 0, null); // COMMAND_CLOSE

  // Case 2: No TURN configured -> relay candidates are NOT included
  describedTexts.length = 0;
  createdConfigs.length = 0;
  const { win: winNoTurn } = loadSiteScript('p2p.js', {
    RTCPeerConnection: FakeRTCPeerConnection,
  });
  winNoTurn.HaloP2P.attach(fakeModule);
  winNoTurn.HaloP2P.command(1, 0, null);
  await new Promise((r) => setTimeout(r, 20));
  assert.ok(describedTexts.length >= 1);
  const tokensNoTurn = describedTexts[0].split(' ');
  assert.ok(tokensNoTurn.includes('203.0.113.10:50002'));
  assert.ok(!tokensNoTurn.includes('198.51.100.77:60003'), 'relay candidate should stay filtered out without TURN');
  winNoTurn.HaloP2P.command(5, 0, null);
});

test('p2p.js runs background tab heartbeat while document.hidden and swallows 1-byte keepalive on receive', async () => {
  const pcs = [];
  let intervalCb = null;
  let clearedIntervals = 0;
  let receivedCalls = 0;

  class FakeRTCPeerConnection {
    static async generateCertificate() { return {}; }
    constructor() {
      pcs.push(this);
      this.localDescription = null;
    }
    createDataChannel() {
      this.dc = { readyState: 'open', bufferedAmount: 0, sent: [], send(b) { this.sent.push(b); } };
      return this.dc;
    }
    async createOffer() { return { type: 'offer', sdp: 'v=0\r\na=mid:0\r\na=ice-ufrag:aaaa\r\na=ice-pwd:012345678901234567890123\r\n' }; }
    async setLocalDescription(d) { this.localDescription = d; }
    close() {}
  }

  const heap = new Uint8Array(4096);
  const fakeModule = {
    HEAPU8: heap,
    _malloc: () => 64,
    _free: () => {},
    _web_p2p_fingerprint: () => {},
    _web_p2p_described: () => {},
    _web_p2p_receive: () => { receivedCalls++; },
  };

  const { win, doc } = loadSiteScript('p2p.js', {
    RTCPeerConnection: FakeRTCPeerConnection,
    setInterval: (fn) => { intervalCb = fn; return 42; },
    clearInterval: () => { clearedIntervals++; intervalCb = null; },
  });
  win.HaloP2P.attach(fakeModule);
  win.HaloP2P.command(1, 0, null);
  await new Promise((r) => setTimeout(r, 20));
  assert.strictEqual(pcs.length, 1);

  // Transition to hidden -> heartbeat starts and sends 1-byte keepalive on tick
  doc.hidden = true;
  doc.visibilityState = 'hidden';
  doc.dispatch('visibilitychange');
  assert.strictEqual(typeof intervalCb, 'function', 'background heartbeat timer should start when document.hidden');
  intervalCb();
  assert.strictEqual(pcs[0].dc.sent.length, 1, 'keepalive tick should send a ping packet on open DataChannel');
  assert.strictEqual(pcs[0].dc.sent[0].byteLength, 1);
  assert.strictEqual(pcs[0].dc.sent[0][0], 0);

  // Inbound 1-byte keepalive [0] must be swallowed without invoking _web_p2p_receive
  pcs[0].dc.onmessage({ data: new Uint8Array([0]).buffer });
  assert.strictEqual(receivedCalls, 0, 'keepalive packet must not be forwarded to _web_p2p_receive');

  // Normal packet IS forwarded
  pcs[0].dc.onmessage({ data: new Uint8Array([0x5a, 0x01, 0x02]).buffer });
  assert.strictEqual(receivedCalls, 1);

  // Transition back to visible -> heartbeat stops cleanly
  doc.hidden = false;
  doc.visibilityState = 'visible';
  doc.dispatch('visibilitychange');
  assert.ok(clearedIntervals >= 1, 'background heartbeat should stop when tab becomes visible');
  win.HaloP2P.command(5, 0, null);
});

test('net.js merges window.COZY_ICE_SERVERS and runs background tab heartbeat while document.hidden', async () => {
  const peerConfigs = [];
  const createdChannels = [];
  const intervals = [];
  let receivedFrames = 0;

  class FakeWebSocket {
    constructor() {
      this.readyState = 1;
      this.sent = [];
    }
    send(d) { this.sent.push(d); }
    close() { this.readyState = 3; }
  }

  class FakeRTCPeerConnection {
    constructor(config) {
      peerConfigs.push(config);
      this.iceGatheringState = 'complete';
      this.signalingState = 'stable';
    }
    createDataChannel(name) {
      const ch = { name, readyState: 'open', bufferedAmount: 0, sent: [], send(b) { this.sent.push(b); } };
      createdChannels.push(ch);
      return ch;
    }
    async createOffer() { return { type: 'offer', sdp: 'v=0\r\n' }; }
    async setLocalDescription(d) { this.localDescription = d; }
    addEventListener() {}
    close() {}
  }

  const heap = new Uint8Array(4096);
  const { win, doc } = loadSiteScript('net.js', {
    WebSocket: FakeWebSocket,
    RTCPeerConnection: FakeRTCPeerConnection,
    COZY_ICE_SERVERS: [{ urls: 'turn:turn.cozy.test:3478', username: 'a', credential: 'b' }],
    setInterval: (fn, ms) => {
      const entry = { fn, ms, cleared: false };
      intervals.push(entry);
      return entry;
    },
    clearInterval: (entry) => { if (entry) entry.cleared = true; },
  });

  win.HaloNet.attach({
    HEAPU8: heap,
    _malloc: () => 64,
    _free: () => {},
    _web_net_receive: () => { receivedFrames++; },
  });

  // Expose helper or trigger peer connection via room
  assert.strictEqual(typeof win.HaloNet.resolveIceServers, 'function', 'net.js should expose resolveIceServers');
  const resolved = win.HaloNet.resolveIceServers();
  assert.strictEqual(resolved[0].urls, 'turn:turn.cozy.test:3478');
  assert.ok(resolved.some((s) => [].concat(s.urls).some((u) => u.startsWith('stun:'))));

  await win.HaloNet.join('0123456789abcdef0123456789abcdef', ['ws://127.0.0.1:9999']);

  // Trigger hidden heartbeat
  const beforeIntervals = intervals.length;
  doc.hidden = true;
  doc.visibilityState = 'hidden';
  doc.dispatch('visibilitychange');
  assert.ok(intervals.length > beforeIntervals, 'net.js should start background heartbeat timer when hidden');
  const bgInterval = intervals[intervals.length - 1];
  assert.strictEqual(bgInterval.cleared, false);
  bgInterval.fn();

  doc.hidden = false;
  doc.visibilityState = 'visible';
  doc.dispatch('visibilitychange');
  assert.strictEqual(bgInterval.cleared, true, 'net.js should stop background heartbeat when visible');

  win.HaloNet.leave();
});

test('touch.js polls web_shared rumble slots on rAF, applies vibrationActuator.playEffect asynchronously, and deduplicates by seq', () => {
  const sharedHeader = fs.readFileSync(path.join(ROOT, 'port/web/src/web_shared.h'), 'utf8');
  assert.match(sharedHeader, /_web_rumble_ports\s*=\s*_web_programs_linked\s*\+\s*1/, 'web_shared.h must append _web_rumble_ports after _web_programs_linked');

  const effects = [[], []];
  let resets = [0, 0];
  const fakePads = [
    null,
    {
      connected: true,
      vibrationActuator: {
        playEffect(type, params) { effects[0].push({ type, params }); return Promise.resolve('complete'); },
        reset() { resets[0]++; return Promise.resolve('complete'); },
      },
    },
    {
      connected: true,
      vibrationActuator: {
        playEffect(type, params) { effects[1].push({ type, params }); return Promise.resolve('complete'); },
        reset() { resets[1]++; return Promise.resolve('complete'); },
      },
    },
  ];

  let rafCallback = null;
  const { win } = loadSiteScript('touch.js', {
    navigator: {
      maxTouchPoints: 0,
      getGamepads: () => fakePads,
      vibrate: () => {},
    },
    requestAnimationFrame: (cb) => { rafCallback = cb; return 1; },
  });

  // Allocate shared memory matching web_shared.h (base word 0 -> _web_rumble_ports = 591)
  const buf = new ArrayBuffer(4096);
  const words = new Int32Array(buf);
  const fakeModule = {
    HEAPU32: new Uint32Array(buf),
    _web_state: () => 0,
  };
  const fakeOverlay = {
    hidden: true,
    clientWidth: 960,
    clientHeight: 540,
    textContent: '',
    append() {},
    addEventListener() {},
  };

  win.HaloTouch.start(fakeModule, fakeOverlay);
  assert.strictEqual(typeof rafCallback, 'function');

  // Frame 1 with seq=0: no playEffect calls
  rafCallback();
  assert.strictEqual(effects[0].length, 0);
  assert.strictEqual(effects[1].length, 0);

  // Worker writes rumble to port 0 (left=32768, right=65535, duration=2000, seq=1)
  const RUMBLE_BASE = 591;
  Atomics.store(words, RUMBLE_BASE + 0, 32768);
  Atomics.store(words, RUMBLE_BASE + 1, 65535);
  Atomics.store(words, RUMBLE_BASE + 2, 2000);
  Atomics.store(words, RUMBLE_BASE + 3, 1);

  rafCallback();
  assert.strictEqual(effects[0].length, 1);
  assert.strictEqual(effects[0][0].type, 'dual-rumble');
  assert.strictEqual(effects[0][0].params.duration, 2000);
  assert.ok(Math.abs(effects[0][0].params.strongMagnitude - 32768 / 65535) < 0.001);
  assert.strictEqual(effects[0][0].params.weakMagnitude, 1);
  assert.strictEqual(effects[1].length, 0);

  // Frame 3 with unchanged seq=1: deduplicated, NO second playEffect call
  rafCallback();
  assert.strictEqual(effects[0].length, 1);

  // Worker writes port 1 rumble (seq=1) and stops port 0 (left=0, right=0, duration=0, seq=2)
  Atomics.store(words, RUMBLE_BASE + 0, 0);
  Atomics.store(words, RUMBLE_BASE + 1, 0);
  Atomics.store(words, RUMBLE_BASE + 2, 0);
  Atomics.store(words, RUMBLE_BASE + 3, 2);

  Atomics.store(words, RUMBLE_BASE + 4, 16384);
  Atomics.store(words, RUMBLE_BASE + 5, 0);
  Atomics.store(words, RUMBLE_BASE + 6, 1500);
  Atomics.store(words, RUMBLE_BASE + 7, 1);

  rafCallback();
  assert.strictEqual(resets[0], 1, 'stopping rumble should reset port 0 actuator');
  assert.strictEqual(effects[1].length, 1, 'port 1 should rumble independently');
  assert.strictEqual(effects[1][0].params.duration, 1500);
});

test('debug.gpu_stable_vertex_arrays is removed while indexed_draws, pictures.mjs compat, and network.smooth_catch_up stay intact', () => {
  const portConfig = fs.readFileSync(path.join(ROOT, 'port/linux/src/port_config.c'), 'utf8');
  const d3d8Gl = fs.readFileSync(path.join(ROOT, 'port/linux/src/d3d8_gl.c'), 'utf8');
  const pictures = fs.readFileSync(path.join(ROOT, 'port/web/tests/pictures.mjs'), 'utf8');

  assert.ok(!portConfig.includes('debug.gpu_stable_vertex_arrays'), 'debug.gpu_stable_vertex_arrays must be removed from port_config.c');
  assert.ok(!d3d8Gl.includes('debug.gpu_stable_vertex_arrays'), 'debug.gpu_stable_vertex_arrays must be removed from d3d8_gl.c');
  assert.ok(!d3d8Gl.includes('index_arrays_as_they_are'), 'index_arrays_as_they_are must be removed from d3d8_gl.c');
  assert.ok(portConfig.includes('"network.smooth_catch_up"'), 'network.smooth_catch_up MUST remain intact');
  assert.ok(d3d8Gl.includes('index_cache_get('), 'indexed_draws / index_cache_get must remain intact');
  assert.ok(pictures.includes("renderer.includes('debug.gpu_stable_vertex_arrays')"), 'pictures.mjs backward-compat check must remain intact');
});
