import test from 'node:test';
import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { runInNewContext } from 'node:vm';

test('generated firmware page has inline assets and runs script after its DOM', async () => {
  const header = await readFile(new URL('../firmware/SpiderLamp/web_assets.h', import.meta.url), 'utf8');
  assert.match(header, /WEB_HTML\[\] PROGMEM/);
  assert.match(header, /<style>/);
  for (const removed of ['solid', 'cycle', 'aurora', 'music']) assert.doesNotMatch(header, new RegExp('name="mode" value="'+removed+'"'));
  assert.doesNotMatch(header, /href="\/app\.css"|src="\/app\.js"/);
  assert.ok(header.indexOf('id="test-bot"') > 0);
  assert.ok(header.indexOf('id="test-bot"') < header.indexOf("$('test-bot').addEventListener"));
  assert.ok(header.indexOf("$('test-bot').addEventListener") < header.indexOf('</body>'));
  for (const mode of ['wikipedia', 'stack', 'elevator', 'bloom', 'broken', 'sparks', 'fade']) {
    assert.match(header, new RegExp(`name="mode" value="${mode}"`));
  }
});

test('local dashboard reads public state and sends unlocked writes and tracks lamp state', async () => {
  const source = await readFile(new URL('../public/app.js', import.meta.url), 'utf8');
  const html = await readFile(new URL('../public/index.html', import.meta.url), 'utf8');
  const ids = new Set([...html.matchAll(/id="([^"]+)"/g)].map(match => match[1]));
  const elements = new Map();
  const calls = [];
  const radio = { value: 'wikipedia', checked: false };
  let intervalFn;
  let commandNumber = 0;
  let unreachable = false;
  function element(id) {
    assert.ok(ids.has(id), `Dashboard code references missing HTML element ${id}`);
    if (!elements.has(id)) elements.set(id, {
      value: '', textContent: '', hidden: false, className: '', href: '',
      lastChild: { textContent: '' },
      style: { setProperty() {} },
      listeners: {},
      addEventListener(name, fn) { this.listeners[name] = fn; },
      removeAttribute(name) { if (name === 'href') this.href = ''; },
      scrollIntoView() {},
    });
    return elements.get(id);
  }
  const state = {
    serverTimeMs: 1_000_000, feed: { connected: false, stale: true, lastEventAtMs: null,
      endpoint: 'https://stream.wikimedia.org/v2/stream/recentchange', status: 'reconnecting',
      httpStatus: 503, reconnects: 2, eventsReceived: 1030, qualifyingEvents: 71,
      parseErrors: 0, sourceAgeMs: 800, staleEdits: 3, lastSignalAgeMs: null, lastError: 'Stream HTTP response rejected' },
    activity: { human: 2, bot: 1 }, latest: { human: { title: '日本語'.repeat(14), url: '', timestampMs: 999_000 }, bot: null },
    command: { id: 'abcdefab-1234-1234-1234-123456789abc', mode: 'wikipedia', colorA: '#FF9A24', colorB: '#9B59FF', brightness: 0.12 },
    testing: { active: false },
    device: { wifiConnected: true, network: 'test-network', ip: '192.0.2.10',
      rssi: -48, clockSynchronized: true, uptimeMs: 120000,
      ledDriver: 'spi-dma', ledOutputReady: true, ledFramesA: 122, ledFramesB: 122,
      ledErrorsA: 0, ledErrorsB: 0 },
  };
  const context = {
    document: { getElementById: element, querySelector: () => radio },
    setInterval(fn) { intervalFn = fn; },
    AbortSignal,
    fetch: async (path, options) => {
      if (unreachable) throw new Error('Connection lost');
      calls.push({ path, options });
      return { ok: true, json: async () => path === '/api/state' ? state : path === '/api/command' ? { command: { id: `web-${++commandNumber}`, mode: JSON.parse(options.body).mode } } : { ok: true } };
    },
  };
  runInNewContext(source, context);
  await new Promise(setImmediate);
  assert.equal(calls[0].path, '/api/state');
  assert.equal(calls[0].options.headers['X-Operator-Token'], undefined);
  assert.equal(element('human-count').textContent, 2);
  assert.equal(element('feed-status').lastChild.textContent, 'Feed disconnected');
  assert.equal(element('human-latest').textContent, '日本語'.repeat(14));
  assert.equal(element('human-latest').href, '');
  assert.equal(element('http-status').textContent, 503);
  assert.equal(element('wifi-name').textContent, 'test-network');
  assert.equal(element('events-seen').textContent, 1030);
  assert.equal(element('source-age').textContent, '0.8s');
  assert.equal(element('stale-edits').textContent, 3);
  assert.equal(element('led-driver').textContent, 'SPI / DMA');
  assert.equal(element('led-output').textContent, 'Ready');
  assert.equal(element('led-frames').textContent, '122 / 122');
  assert.equal(element('led-errors').textContent, '0 / 0');
  state.device.ledOutputReady = false;
  state.device.ledErrorsA = 1;
  intervalFn();
  await new Promise(setImmediate);
  assert.equal(element('led-output').textContent, 'Initialization failed');
  assert.equal(element('led-errors').textContent, '1 / 0');
  state.device.ledOutputReady = true;
  state.device.ledErrorsA = 0;
  assert.equal(element('last-error').textContent, 'Stream HTTP response rejected');
  state.feed.connected = true;
  state.feed.stale = false;
  state.feed.status = 'live';
  state.feed.httpStatus = 200;
  state.feed.lastSignalAgeMs = 400;
  intervalFn();
  await new Promise(setImmediate);
  assert.equal(element('feed-status').lastChild.textContent, 'Stream connected');
  assert.equal(element('http-status').textContent, 200);
  assert.equal(element('feed-time').textContent, 'Just now');

  element('color-a').value = '#ff9a24';
  element('color-b').value = '#9b59ff';
  element('brightness').value = '12';
  element('command-form').listeners.submit({ preventDefault() {} });
  await new Promise(setImmediate);
  const command = calls.find(call => call.path === '/api/command');
  assert.ok(command);
  assert.equal(command.options.headers['X-Operator-Token'], undefined);
  assert.equal(JSON.parse(command.options.body).mode, 'wikipedia');
  assert.doesNotMatch(html, /id="auth-panel"|LOCK CONTROLS|UNLOCK LOCAL CONTROLS/);
  assert.equal(element('command-status').textContent, 'Sent · awaiting lamp');
  assert.equal(element('command-message').textContent, 'Sent. Waiting for the lamp to apply it.');

  state.command.id = 'web-1';
  intervalFn();
  await new Promise(setImmediate);
  assert.equal(element('command-status').textContent, 'Applied by lamp');
  assert.equal(element('command-message').textContent, 'Applied by lamp.');

  // The physical button changes the mode without creating a website revision.
  const unchangedId = state.command.id;
  state.command.mode = 'stack';
  intervalFn();
  await new Promise(setImmediate);
  assert.equal(state.command.id, unchangedId);
  assert.equal(element('requested-mode').textContent, 'Color Stack');
  assert.equal(element('command-status').textContent, 'Lamp mode changed');

  // An explicit repeat of the same mode still receives its own revision.
  element('command-form').listeners.submit({ preventDefault() {} });
  await new Promise(setImmediate);
  assert.equal(element('command-status').textContent, 'Sent · awaiting lamp');
  state.command.id = 'button-2';
  state.command.mode = 'fade';
  intervalFn();
  await new Promise(setImmediate);
  assert.equal(element('command-status').textContent, 'Lamp mode changed');
  assert.equal(element('requested-mode').textContent, 'Slow fade');

  for (const [mode, label] of [
    ['stack', 'Color Stack'], ['elevator', 'Ratchet'],
    ['bloom', 'Acid Scan'], ['broken', 'Broken Signal'], ['sparks', 'Warehouse Sparks'], ['wikipedia', 'Live Wikipedia'],
  ]) {
    radio.value = mode;
    element('command-form').listeners.submit({ preventDefault() {} });
    await new Promise(setImmediate);
    const sent = calls.filter(call => call.path === '/api/command').at(-1);
    assert.equal(JSON.parse(sent.options.body).mode, mode);
    assert.equal(element('command-status').textContent, 'Sent · awaiting lamp');
    state.command.id = `web-${commandNumber}`;
    state.command.mode = mode;
    intervalFn();
    await new Promise(setImmediate);
    assert.equal(element('requested-mode').textContent, label);
    assert.equal(element('command-status').textContent, 'Applied by lamp');
  }

  // Activity polls must never send a mode command or undo a form selection.
  const postCount = calls.filter(call => call.options.method === 'POST').length;
  radio.value = 'elevator';
  state.activity.human = 120;
  state.activity.bot = 3;
  intervalFn();
  await new Promise(setImmediate);
  assert.equal(element('human-count').textContent, 120);
  assert.equal(radio.value, 'elevator');
  assert.equal(calls.filter(call => call.options.method === 'POST').length, postCount);

  // Button brightness adjustment updates live feedback without a mode command.
  const heldMode = state.command.mode;
  const heldId = state.command.id;
  state.command.brightness = 0.19;
  state.command.brightnessEditing = true;
  intervalFn();
  await new Promise(setImmediate);
  assert.equal(element('lamp-brightness').textContent, '19%');
  assert.match(element('button-status').textContent, /BRIGHTNESS ADJUST/);
  assert.equal(Number(element('brightness').value), 19);
  assert.equal(state.command.mode, heldMode);
  assert.equal(state.command.id, heldId);
  assert.equal(calls.filter(call => call.options.method === 'POST').length, postCount);

  // Live device updates must not destroy an unsent browser slider adjustment.
  element('brightness').value = '22';
  element('brightness').listeners.input();
  state.command.brightness = 0.17;
  state.command.brightnessEditing = false;
  intervalFn();
  await new Promise(setImmediate);
  assert.equal(element('lamp-brightness').textContent, '17%');
  assert.match(element('button-status').textContent, /EFFECT SELECT/);
  assert.equal(Number(element('brightness').value), 22);
  assert.equal(element('brightness-value').textContent, '22%');

  element('test-bot').listeners.click();
  await new Promise(setImmediate);
  const testCall = calls.find(call => call.path === '/api/test/counts');
  assert.deepEqual(JSON.parse(testCall.options.body), { human: 0, bot: 20 });

  // A connected socket with stale stream data must not look healthy.
  state.feed.stale = true;
  state.feed.status = 'stale';
  state.feed.lastSignalAgeMs = 47000;
  intervalFn();
  await new Promise(setImmediate);
  assert.equal(element('feed-status').lastChild.textContent, 'Feed quiet / stale');
  assert.equal(element('feed-time').textContent, '47s ago');
  state.feed.status = 'catching-up';
  state.feed.sourceAgeMs = 18000;
  state.feed.staleEdits = 64;
  intervalFn();
  await new Promise(setImmediate);
  assert.equal(element('feed-status').lastChild.textContent, 'Stream behind / catching up');
  assert.equal(element('source-age').textContent, '18.0s');
  assert.equal(element('stale-edits').textContent, 64);
  state.feed.status = 'delayed';
  state.feed.stale = false;
  state.feed.sourceAgeMs = 8000;
  intervalFn();
  await new Promise(setImmediate);
  assert.equal(element('feed-status').lastChild.textContent, 'Stream delayed');
  assert.match(element('feed-status').className, /warn/);
  assert.equal(element('source-age').textContent, '8.0s');

  // A failed controller poll must clear previous live data and diagnostics.
  unreachable = true;
  intervalFn();
  await new Promise(setImmediate);
  assert.equal(element('api-state').textContent, 'Controller offline');
  assert.equal(element('http-status').textContent, '—');
  assert.equal(element('human-count').textContent, '—');
  assert.equal(element('wifi-name').textContent, '—');
  assert.equal(element('led-output').textContent, '—');
  assert.equal(element('led-errors').textContent, '—');
  assert.equal(element('source-age').textContent, '—');
});
