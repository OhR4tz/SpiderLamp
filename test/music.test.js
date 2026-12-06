import test from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import { once } from 'node:events';
import { readFile } from 'node:fs/promises';
import { runInNewContext } from 'node:vm';
import { createMusicServer } from '../tools/music-local.mjs';

test('localhost bridge forwards authenticated levels and rejects foreign origins and routes', async t => {
  const received = [];
  const device = http.createServer(async (req, res) => {
    let body = '';
    for await (const part of req) body += part;
    received.push({ url: req.url, token: req.headers['x-operator-token'], body });
    res.writeHead(200, { 'Content-Type': 'application/json' }).end('{"ok":true}');
  }).listen(0, '127.0.0.1');
  await once(device, 'listening');
  const bridge = createMusicServer(`127.0.0.1:${device.address().port}`).listen(0, '127.0.0.1');
  await once(bridge, 'listening');
  t.after(() => { bridge.closeAllConnections(); bridge.close(); device.closeAllConnections(); device.close(); });
  const base = `http://127.0.0.1:${bridge.address().port}`;
  const page = await fetch(base);
  assert.match(await page.text(), /name="mode" value="music"/);
  const levels = JSON.stringify({ bass: 0.8, mid: 0.4, high: 0.1 });
  const result = await fetch(`${base}/api/audio`, { method: 'POST', headers: { 'X-Operator-Token': 'test-only', Origin: base }, body: levels });
  assert.equal(result.status, 200);
  assert.deepEqual(received[0], { url: '/api/audio', token: 'test-only', body: levels });
  assert.equal((await fetch(`${base}/api/audio`, { method: 'POST', headers: { Origin: 'https://example.org' }, body: levels })).status, 403);
  assert.equal((await fetch(`${base}/api/audio`, { method: 'POST', body: 'x'.repeat(1025) })).status, 413);
  assert.equal((await fetch(`${base}/secrets.h`)).status, 404);
  assert.equal(received.length, 1);
  assert.throws(() => createMusicServer('http://user:password@example.org'));
});

test('browser sends bounded bands without mode commands and releases mic on stop/error', async () => {
  const source = await readFile(new URL('../public/app.js', import.meta.url), 'utf8');
  const elements = new Map(), calls = [], timers = [];
  let stopped = 0, closed = 0, denied = false;
  const element = id => {
    if (!elements.has(id)) elements.set(id, {
      value: id === 'mic-gain' ? '2' : '', textContent: '', style: { setProperty() {} },
      lastChild: {}, listeners: {}, addEventListener(name, fn) { this.listeners[name] = fn; },
      removeAttribute() {}, scrollIntoView() {},
    });
    return elements.get(id);
  };
  class AudioContext {
    state = 'running'; sampleRate = 48000;
    async resume() {}
    async close() { ++closed; this.state = 'closed'; }
    createMediaStreamSource() { return { connect() {}, disconnect() {} }; }
    createAnalyser() { return { frequencyBinCount: 1024, getByteFrequencyData(bins) { bins.fill(180); } }; }
  }
  const context = {
    document: { hidden: false, getElementById: element, querySelector: () => ({ value: 'music' }) },
    sessionStorage: { getItem: () => 'test-only', setItem() {}, removeItem() {} },
    isSecureContext: true, AudioContext, Uint8Array, AbortSignal,
    navigator: { mediaDevices: { async getUserMedia() {
      if (denied) throw new Error('Permission denied');
      return { getTracks: () => [{ stop() { ++stopped; }, addEventListener() {} }] };
    } } },
    setInterval() {}, setTimeout(fn) { timers.push(fn); return timers.length; }, clearTimeout() {},
    async fetch(path, options) {
      if (path === '/api/state') throw new Error('offline fixture');
      calls.push({ path, options });
      return { ok: true, async json() { return {}; } };
    },
  };
  runInNewContext(source, context);
  await new Promise(setImmediate);
  element('requested-mode').textContent = 'Music';
  await context.startMusic();
  await new Promise(setImmediate);
  assert.equal(calls.length, 1);
  assert.equal(calls[0].path, '/api/audio');
  const bands = JSON.parse(calls[0].options.body);
  assert.deepEqual(Object.keys(bands), ['bass', 'mid', 'high']);
  for (const value of Object.values(bands)) assert.ok(value >= 0 && value <= 1);
  assert.equal(calls[0].options.headers['X-Operator-Token'], 'test-only');
  assert.match(element('mic-status').textContent, /MIC LIVE/);
  context.stopMusic();
  assert.equal(stopped, 1); assert.equal(closed, 1);
  await timers[0]();
  assert.equal(calls.length, 1, 'Stopped captures send no more packets');
  denied = true;
  await context.startMusic();
  assert.match(element('mic-status').textContent, /Permission denied/);
  assert.equal(closed, 2);
  context.isSecureContext = false;
  await context.startMusic();
  assert.match(element('mic-status').textContent, /localhost:4174/);
});
