const $ = id => document.getElementById(id);
const tokenKey = 'spiderlamp.operatorToken';
let token = sessionStorage.getItem(tokenKey) || '';
let polling = false;
let controlsInitialized = false;
let pendingCommand = null;
let lastCommandId = null;
let lastConfirmedCommandId = null;

async function api(path, options = {}) {
  const headers = options.method === 'POST'
    ? { 'Content-Type': 'application/json', 'X-Operator-Token': token }
    : {};
  const response = await fetch(path, { ...options, headers, cache: 'no-store' });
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
  if (!controlsInitialized) {
    $('color-a').value = data.command.colorA;
    $('color-b').value = data.command.colorB;
    const percent = Math.round(data.command.brightness * 100);
    $('brightness').value = percent;
    $('brightness-value').textContent = `${percent}%`;
    const modeInput = document.querySelector(`input[name="mode"][value="${data.command.mode}"]`);
    if (modeInput) modeInput.checked = true;
    controlsInitialized = true;
  }
  const isTest = !!data.testing?.active;
  const status = $('feed-status');
  const feedText = isTest ? 'Test counts active' : !data.feed.connected ? 'Feed disconnected' : data.feed.stale ? 'Feed quiet / stale' : 'Stream connected';
  status.className = `status-pill ${isTest ? 'warn' : !data.feed.connected ? 'error' : data.feed.stale ? 'warn' : ''}`;
  status.lastChild.textContent = feedText;
  $('test-banner').hidden = !isTest;
  $('stream-detail').textContent = data.feed.connected ? (data.feed.stale ? 'Connected, no recent signal' : 'Connected') : 'Disconnected';
  $('feed-time').textContent = relativeTime(data.feed.lastEventAtMs, data.serverTimeMs);
  $('window-label').textContent = isTest ? 'Simulated counts · ends automatically' : 'Edits in the last 5 seconds';
  for (const kind of ['human', 'bot']) {
    const count = data.activity[kind];
    $(`${kind}-count`).textContent = count;
    $(`${kind}-glow`).style.setProperty('--intensity', String(Math.min(0.48, 0.08 + count * 0.035)));
    showLatest(kind, data.latest[kind], isTest);
  }
  const modeNames = { wikipedia: 'Live Wikipedia', solid: 'Solid', fade: 'Slow fade', identify: 'Identify' };
  $('requested-mode').textContent = modeNames[data.command.mode] || data.command.mode;
  $('applied-mode').textContent = data.command.id ? data.command.id.slice(0, 8) : '—';
  if (pendingCommand && data.command.id === pendingCommand.id && data.command.mode === pendingCommand.mode) {
    lastConfirmedCommandId = pendingCommand.id;
    pendingCommand = null;
    $('command-message').textContent = 'Applied by lamp.';
    $('command-status').textContent = 'Applied by lamp';
    $('command-status').className = 'mini-pill applied';
  } else if (pendingCommand && pendingCommand.previousId !== null && data.command.id !== pendingCommand.previousId) {
    pendingCommand = null;
    $('command-message').textContent = 'Lamp mode changed since your command. Current mode is shown here.';
    $('command-status').textContent = 'Lamp mode changed';
    $('command-status').className = 'mini-pill';
  } else if (pendingCommand) {
    $('command-status').textContent = 'Sent · awaiting lamp';
    $('command-status').className = 'mini-pill';
  } else {
    if (lastConfirmedCommandId && data.command.id !== lastConfirmedCommandId) {
      $('command-message').textContent = 'Lamp mode changed since your command. Current mode is shown here.';
      lastConfirmedCommandId = null;
    }
    $('command-status').textContent = lastConfirmedCommandId ? 'Applied by lamp' : 'Current lamp mode';
    $('command-status').className = 'mini-pill applied';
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

$('brightness').addEventListener('input', () => { $('brightness-value').textContent = `${$('brightness').value}%`; });

async function sendCommand(mode) {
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
    lastConfirmedCommandId = null;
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
$('disconnect').addEventListener('click', () => { token = ''; sessionStorage.removeItem(tokenKey); setAccess(); });

setAccess();
poll();
setInterval(poll, 1_000);
