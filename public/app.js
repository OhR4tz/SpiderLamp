const $ = id => document.getElementById(id);
let polling = false;
let controlsInitialized = false;
let brightnessDirty = false;
let pendingCommand = null;
let lastCommandId = null;
let lastConfirmedCommand = null;

const modeNames = {
  wikipedia: 'Live Wikipedia',
  stack: 'Color Stack',
  elevator: 'Ratchet',
  bloom: 'Acid Scan',
  broken: 'Broken Signal',
  sparks: 'Warehouse Sparks',
  fade: 'Slow fade',
  identify: 'Identify',
};

async function api(path, options = {}) {
  const headers = options.method === 'POST'
    ? { 'Content-Type': 'application/json' }
    : {};
  const response = await fetch(path, { ...options, headers, cache: 'no-store', signal: options.signal || AbortSignal.timeout(5000) });
  let result = {};
  try { result = await response.json(); } catch { /* Show HTTP status below. */ }
  if (!response.ok) throw new Error(result.error || `HTTP ${response.status}`);
  return result;
}

function relativeTime(ms, now) {
  if (!ms || !now) return 'No signal yet';
  const seconds = Math.max(0, Math.round((now - ms) / 1000));
  return seconds < 2 ? 'Just now' : `${seconds}s ago`;
}

function showLatest(kind, latest, isTest) {
  const el = $(`${kind}-latest`);
  if (isTest) { el.textContent = 'Test count active'; el.removeAttribute('href'); return; }
  if (!latest || typeof latest.title !== 'string' || !latest.title.trim()) {
    el.textContent = 'Waiting for an edit'; el.removeAttribute('href'); return;
  }
  el.textContent = latest.title;
  if (typeof latest.url === 'string' && /^https:\/\/[a-z][a-z0-9-]*\.wikipedia\.org\/wiki\//i.test(latest.url)) el.href = latest.url;
  else el.removeAttribute('href');
}

function render(data) {
  if (!controlsInitialized) {
    $('color-a').value = data.command.colorA;
    $('color-b').value = data.command.colorB;
    const modeInput = document.querySelector(`input[name="mode"][value="${data.command.mode}"]`);
    if (modeInput) modeInput.checked = true;
    controlsInitialized = true;
  }
  $('button-status').textContent = data.command.brightnessEditing ? 'BUTTON / BRIGHTNESS ADJUST: +10% per press. Double-press to exit.' : 'BUTTON / EFFECT SELECT: double-press to adjust brightness.';
  const currentBrightness = Math.round(data.command.brightness * 100);
  $('lamp-brightness').textContent = `${currentBrightness}%`;
  if (!brightnessDirty && (!pendingCommand || data.command.id === pendingCommand.id)) {
    $('brightness').value = currentBrightness;
    $('brightness-value').textContent = `${currentBrightness}%`;
  }
  const isTest = !!data.testing?.active;
  const status = $('feed-status');
  const feedText = isTest ? 'Test counts active' : !data.feed.connected ? 'Feed disconnected' : data.feed.status === 'catching-up' ? 'Stream behind / catching up' : data.feed.status === 'delayed' ? 'Stream delayed' : data.feed.stale ? 'Feed quiet / stale' : 'Stream connected';
  status.className = `status-pill ${isTest ? 'warn' : !data.feed.connected ? 'error' : data.feed.stale || data.feed.status === 'delayed' ? 'warn' : ''}`;
  status.lastChild.textContent = feedText;
  $('test-banner').hidden = !isTest;
  $('stream-detail').textContent = data.feed.connected ? (data.feed.stale ? 'Connected, no recent signal' : 'Connected') : 'Disconnected';
  $('feed-time').textContent = typeof data.feed.lastSignalAgeMs === 'number'
    ? (data.feed.lastSignalAgeMs < 2000 ? 'Just now' : `${Math.floor(data.feed.lastSignalAgeMs / 1000)}s ago`)
    : relativeTime(data.feed.lastEventAtMs, data.serverTimeMs);
  $('api-url').textContent = data.feed.endpoint || 'https://stream.wikimedia.org/v2/stream/recentchange';
  $('api-state').textContent = data.feed.status ? data.feed.status.replaceAll('-', ' ') : data.feed.connected ? 'Live' : 'Disconnected';
  $('http-status').textContent = data.feed.httpStatus || '—';
  $('reconnect-count').textContent = data.feed.reconnects ?? '—';
  $('events-seen').textContent = data.feed.eventsReceived ?? '—';
  $('qualified-count').textContent = data.feed.qualifyingEvents ?? '—';
  $('source-age').textContent = typeof data.feed.sourceAgeMs === 'number' ? `${(data.feed.sourceAgeMs / 1000).toFixed(1)}s` : '—';
  $('stale-edits').textContent = data.feed.staleEdits ?? '—';
  $('parse-errors').textContent = data.feed.parseErrors ?? '—';
  $('last-error').textContent = data.feed.lastError || 'None reported';
  const device = data.device || {};
  $('led-driver').textContent = device.ledDriver === 'spi-dma' ? 'SPI / DMA' : device.ledDriver || '—';
  $('led-output').textContent = device.ledOutputReady === true ? 'Ready' : device.ledOutputReady === false ? 'Initialization failed' : '—';
  $('led-frames').textContent = typeof device.ledFramesA === 'number' && typeof device.ledFramesB === 'number' ? `${device.ledFramesA} / ${device.ledFramesB}` : '—';
  $('led-errors').textContent = typeof device.ledErrorsA === 'number' && typeof device.ledErrorsB === 'number' ? `${device.ledErrorsA} / ${device.ledErrorsB}` : '—';
  $('wifi-name').textContent = device.wifiConnected ? device.network || 'Connected' : 'Disconnected';
  $('wifi-signal').textContent = device.wifiConnected && typeof device.rssi === 'number' ? `${device.rssi} dBm` : '—';
  $('device-ip').textContent = device.ip || '—';
  $('clock-state').textContent = device.clockSynchronized ? 'Synchronized / TLS ready' : 'Waiting for network time';
  $('device-uptime').textContent = typeof device.uptimeMs === 'number' ? `${Math.floor(device.uptimeMs / 3600000)}h ${Math.floor(device.uptimeMs / 60000) % 60}m` : '—';
  $('window-label').textContent = isTest ? 'Simulated counts · ends automatically' : 'Edits received in the last 5 seconds';
  for (const kind of ['human', 'bot']) {
    const count = data.activity[kind];
    $(`${kind}-count`).textContent = count;
    $(`${kind}-glow`).style.setProperty('--intensity', String(Math.min(0.48, 0.08 + count * 0.035)));
    showLatest(kind, data.latest[kind], isTest);
  }
  $('requested-mode').textContent = modeNames[data.command.mode] || data.command.mode;
  $('applied-mode').textContent = data.command.id ? data.command.id.slice(0, 8) : '—';
  if (pendingCommand && data.command.id === pendingCommand.id && data.command.mode === pendingCommand.mode) {
    lastConfirmedCommand = { id: pendingCommand.id, mode: pendingCommand.mode };
    pendingCommand = null;
    $('command-message').textContent = 'Applied by lamp.';
    $('command-status').textContent = 'Applied by lamp';
    $('command-status').className = 'mini-pill applied';
  } else if (pendingCommand && (data.command.id === pendingCommand.id ||
             (pendingCommand.previousId !== null && data.command.id !== pendingCommand.previousId))) {
    pendingCommand = null;
    lastConfirmedCommand = null;
    $('command-message').textContent = 'Lamp mode changed since your command. Current mode is shown here.';
    $('command-status').textContent = 'Lamp mode changed';
    $('command-status').className = 'mini-pill';
  } else if (pendingCommand) {
    $('command-status').textContent = 'Sent · awaiting lamp';
    $('command-status').className = 'mini-pill';
  } else {
    const modeChanged = lastConfirmedCommand &&
      (data.command.id !== lastConfirmedCommand.id || data.command.mode !== lastConfirmedCommand.mode);
    if (modeChanged) {
      $('command-message').textContent = 'Lamp mode changed since your command. Current mode is shown here.';
      lastConfirmedCommand = null;
    }
    $('command-status').textContent = modeChanged ? 'Lamp mode changed' : lastConfirmedCommand ? 'Applied by lamp' : 'Current lamp mode';
    $('command-status').className = modeChanged ? 'mini-pill' : 'mini-pill applied';
  }
  lastCommandId = data.command.id;
}

async function poll() {
  if (polling) return;
  polling = true;
  try { render(await api('/api/state')); }
  catch {
    $('feed-status').className = 'status-pill error';
    $('feed-status').lastChild.textContent = 'Lamp unavailable';
    $('stream-detail').textContent = 'Unavailable';
    $('feed-time').textContent = '—';
    $('command-status').textContent = 'Lamp unavailable';
    $('command-status').className = 'mini-pill';
    $('api-state').textContent = 'Controller offline';
    $('http-status').textContent = '—';
    $('last-error').textContent = 'Cannot reach the controller. Check local Wi-Fi.';
    for (const id of ['source-age', 'stale-edits', 'led-driver', 'led-output', 'led-frames', 'led-errors', 'wifi-name', 'wifi-signal', 'device-ip', 'clock-state', 'device-uptime', 'reconnect-count', 'events-seen', 'qualified-count', 'parse-errors', 'lamp-brightness', 'requested-mode']) $(id).textContent = '—';
    for (const kind of ['human', 'bot']) {
      $(`${kind}-count`).textContent = '—';
      $(`${kind}-glow`).style.setProperty('--intensity', '0.08');
      $(`${kind}-latest`).textContent = 'Lamp unavailable';
      $(`${kind}-latest`).removeAttribute('href');
    }
  } finally { polling = false; }
}

$('brightness').addEventListener('input', () => {
  brightnessDirty = true;
  $('brightness-value').textContent = `${$('brightness').value}%`;
});

async function sendCommand(mode) {
  const command = {
    mode,
    colorA: $('color-a').value,
    colorB: $('color-b').value,
    brightness: Number($('brightness').value) / 100,
  };
  try {
    const response = await api('/api/command', { method: 'POST', body: JSON.stringify(command) });
    if (!response.command || typeof response.command.id !== 'string') throw new Error('Lamp did not return a command ID.');
    pendingCommand = { id: response.command.id, mode, previousId: lastCommandId };
    brightnessDirty = false;
    lastConfirmedCommand = null;
    $('command-message').textContent = 'Sent. Waiting for the lamp to apply it.';
    $('command-status').textContent = 'Sent · awaiting lamp';
    $('command-status').className = 'mini-pill';
    await poll();
  } catch (error) { handleWriteError(error); }
}

function handleWriteError(error) {
  $('command-message').textContent = error.message;
}

$('command-form').addEventListener('submit', event => {
  event.preventDefault();
  sendCommand(document.querySelector('input[name="mode"]:checked').value);
});
$('identify').addEventListener('click', () => sendCommand('identify'));

async function startTest(human, bot) {
  try {
    await api('/api/test/counts', { method: 'POST', body: JSON.stringify({ human, bot }) });
    await poll();
  } catch (error) { handleWriteError(error); }
}
$('test-human').addEventListener('click', () => startTest(20, 0));
$('test-bot').addEventListener('click', () => startTest(0, 20));

poll();
setInterval(poll, 1_000);
