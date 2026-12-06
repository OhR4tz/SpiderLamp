const $ = id => document.getElementById(id);
const tokenKey = 'spiderlamp.operatorToken';
let token = sessionStorage.getItem(tokenKey) || '';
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
  music: 'Music',
};

async function api(path, options = {}) {
  const headers = options.method === 'POST'
    ? { 'Content-Type': 'application/json', 'X-Operator-Token': token }
    : {};
  const response = await fetch(path, { ...options, headers, cache: 'no-store', signal: options.signal || AbortSignal.timeout(5000) });
  let result = {};
  try { result = await response.json(); } catch { /* Show HTTP status below. */ }
  if (!response.ok) throw new Error(response.status === 401 || response.status === 403 ? 'Invalid operator token.' : result.error || `HTTP ${response.status}`);
  return result;
}

function setAccess() {
  $('auth-panel').hidden = !!token;
  $('dashboard').hidden = false;
  $('disconnect').hidden = !token;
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
  if (musicCapture && data.command.mode !== 'music' && !pendingCommand) stopMusic('Mic stopped: lamp mode changed.');
  if (!controlsInitialized) {
    $('color-a').value = data.command.colorA;
    $('color-b').value = data.command.colorB;
    const modeInput = document.querySelector(`input[name="mode"][value="${data.command.mode}"]`);
    if (modeInput) modeInput.checked = true;
    controlsInitialized = true;
  }
  const currentBrightness = Math.round(data.command.brightness * 100);
  $('lamp-brightness').textContent = `${currentBrightness}%`;
  if (!brightnessDirty && (!pendingCommand || data.command.id === pendingCommand.id)) {
    $('brightness').value = currentBrightness;
    $('brightness-value').textContent = `${currentBrightness}%`;
  }
  const isTest = !!data.testing?.active;
  const status = $('feed-status');
  const feedText = isTest ? 'Test counts active' : !data.feed.connected ? 'Feed disconnected' : data.feed.stale ? 'Feed quiet / stale' : 'Stream connected';
  status.className = `status-pill ${isTest ? 'warn' : !data.feed.connected ? 'error' : data.feed.stale ? 'warn' : ''}`;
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
  $('parse-errors').textContent = data.feed.parseErrors ?? '—';
  $('last-error').textContent = data.feed.lastError || 'None reported';
  const device = data.device || {};
  $('wifi-name').textContent = device.wifiConnected ? device.network || 'Connected' : 'Disconnected';
  $('wifi-signal').textContent = device.wifiConnected && typeof device.rssi === 'number' ? `${device.rssi} dBm` : '—';
  $('device-ip').textContent = device.ip || '—';
  $('clock-state').textContent = device.clockSynchronized ? 'Synchronized / TLS ready' : 'Waiting for network time';
  $('device-uptime').textContent = typeof device.uptimeMs === 'number' ? `${Math.floor(device.uptimeMs / 3600000)}h ${Math.floor(device.uptimeMs / 60000) % 60}m` : '—';
  $('window-label').textContent = isTest ? 'Simulated counts · ends automatically' : 'Edits in the last 5 seconds';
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
    for (const id of ['wifi-name', 'wifi-signal', 'device-ip', 'clock-state', 'device-uptime', 'reconnect-count', 'events-seen', 'qualified-count', 'parse-errors', 'lamp-brightness', 'requested-mode']) $(id).textContent = '—';
    for (const kind of ['human', 'bot']) {
      $(`${kind}-count`).textContent = '—';
      $(`${kind}-glow`).style.setProperty('--intensity', '0.08');
      $(`${kind}-latest`).textContent = 'Lamp unavailable';
      $(`${kind}-latest`).removeAttribute('href');
    }
  } finally { polling = false; }
}

$('auth-form').addEventListener('submit', event => {
  event.preventDefault();
  token = $('token').value.trim();
  sessionStorage.setItem(tokenKey, token);
  $('token').value = '';
  $('auth-error').textContent = '';
  setAccess();
});

$('brightness').addEventListener('input', () => {
  brightnessDirty = true;
  $('brightness-value').textContent = `${$('brightness').value}%`;
});

async function sendCommand(mode) {
  if (mode !== 'music') stopMusic();
  if (!token) { $('auth-error').textContent = 'Unlock controls to send commands.'; $('auth-panel').scrollIntoView(); return; }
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
  if (error.message === 'Invalid operator token.') {
    token = ''; sessionStorage.removeItem(tokenKey); setAccess();
    $('auth-error').textContent = 'Invalid operator token. Try again.';
  }
}

$('command-form').addEventListener('submit', event => {
  event.preventDefault();
  sendCommand(document.querySelector('input[name="mode"]:checked').value);
});
$('identify').addEventListener('click', () => sendCommand('identify'));

async function startTest(human, bot) {
  if (!token) { $('auth-error').textContent = 'Unlock controls to start a test.'; $('auth-panel').scrollIntoView(); return; }
  try {
    await api('/api/test/counts', { method: 'POST', body: JSON.stringify({ human, bot }) });
    await poll();
  } catch (error) { handleWriteError(error); }
}
$('test-human').addEventListener('click', () => startTest(20, 0));
$('test-bot').addEventListener('click', () => startTest(0, 20));
$('disconnect').addEventListener('click', () => { stopMusic(); token = ''; sessionStorage.removeItem(tokenKey); setAccess(); });

let musicCapture = null;
let micStarting = false;
let micGeneration = 0;
function stopMusic(message = 'Mic off. Lamps fade when sound updates stop.') {
  ++micGeneration;
  if (musicCapture) {
    clearTimeout(musicCapture.timer);
    musicCapture.stream.getTracks().forEach(track => track.stop());
    musicCapture.source.disconnect();
    musicCapture.context.close().catch(() => {});
    musicCapture = null;
  }
  $('mic-start').disabled = false;
  $('mic-stop').disabled = true;
  $('mic-status').textContent = message;
  $('mic-levels').textContent = 'BASS 0 / MID 0 / HIGH 0';
}

async function startMusic() {
  if (micStarting || musicCapture) return;
  if (!token) { $('mic-status').textContent = 'Unlock controls first.'; return; }
  if ($('requested-mode').textContent !== modeNames.music) { $('mic-status').textContent = 'Select Music and LOAD EFFECT first.'; return; }
  if (!globalThis.isSecureContext || !navigator.mediaDevices?.getUserMedia) {
    $('mic-status').textContent = 'Open http://localhost:4174 using npm run music on your computer. Browsers block the mic on the Feather HTTP address.';
    return;
  }
  micStarting = true;
  const generation = ++micGeneration;
  let stream, context;
  try {
    context = new AudioContext();
    await context.resume();
    stream = await navigator.mediaDevices.getUserMedia({ audio: { echoCancellation: false, noiseSuppression: false, autoGainControl: false }, video: false });
    if (generation !== micGeneration) { stream.getTracks().forEach(track => track.stop()); await context.close(); return; }
    const source = context.createMediaStreamSource(stream);
    const analyser = context.createAnalyser();
    analyser.fftSize = 2048;
    analyser.smoothingTimeConstant = 0.65;
    source.connect(analyser); // Deliberately not connected to speakers.
    const bins = new Uint8Array(analyser.frequencyBinCount);
    const capture = { stream, context, source, timer: null, generation };
    musicCapture = capture;
    $('mic-start').disabled = true;
    $('mic-stop').disabled = false;
    stream.getTracks().forEach(track => track.addEventListener('ended', () => { if (musicCapture === capture) stopMusic('Microphone disconnected.'); }));
    const band = (low, high) => {
      const first = Math.max(1, Math.ceil(low * analyser.fftSize / context.sampleRate));
      const end = Math.min(bins.length, Math.ceil(high * analyser.fftSize / context.sampleRate));
      let energy = 0;
      for (let i = first; i < end; ++i) energy += (bins[i] / 255) ** 2;
      return Math.min(1, Math.max(0, Math.sqrt(energy / Math.max(1, end - first)) - 0.08) * Number($('mic-gain').value));
    };
    async function tick() {
      if (musicCapture !== capture) return;
      if (document.hidden || context.state !== 'running') { stopMusic('Mic stopped: keep this tab visible and audio active.'); return; }
      analyser.getByteFrequencyData(bins);
      const levels = { bass: band(40, 220), mid: band(220, 2500), high: band(2500, 10000) };
      try {
        await api('/api/audio', { method: 'POST', body: JSON.stringify(levels), signal: AbortSignal.timeout(1000) });
        if (musicCapture !== capture) return;
        $('mic-status').textContent = 'MIC LIVE / sending sound levels over Wi-Fi';
        $('mic-levels').textContent = `BASS ${Math.round(levels.bass * 100)} / MID ${Math.round(levels.mid * 100)} / HIGH ${Math.round(levels.high * 100)}`;
        capture.timer = setTimeout(tick, 80); // One request at a time; at most 12.5 Hz.
      } catch (error) { if (musicCapture === capture) { stopMusic(`Mic stopped: ${error.message}`); handleWriteError(error); } }
    }
    tick();
  } catch (error) {
    stream?.getTracks().forEach(track => track.stop());
    if (context && context.state !== 'closed') await context.close().catch(() => {});
    if (generation === micGeneration) stopMusic(`Cannot start microphone: ${error.message}`);
  } finally { micStarting = false; }
}
$('mic-start').addEventListener('click', startMusic);
$('mic-stop').addEventListener('click', () => stopMusic());
if (typeof globalThis.addEventListener === 'function') {
  globalThis.addEventListener('pagehide', () => stopMusic());
  document.addEventListener('visibilitychange', () => { if (document.hidden) stopMusic('Mic stopped: tab hidden.'); });
}

setAccess();
poll();
setInterval(poll, 1_000);
