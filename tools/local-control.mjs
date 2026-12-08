import http from 'node:http';
import { readFile } from 'node:fs/promises';

const device = new URL(process.argv[2] || 'http://spiderlamp.local');
if (device.protocol !== 'http:' || device.username || device.password || device.pathname !== '/' || device.search || device.hash) {
  throw new Error('Use an HTTP Feather address, for example http://spiderlamp.local');
}
const assets = new Map([
  ['/', ['index.html', 'text/html; charset=utf-8']],
  ['/app.js', ['app.js', 'text/javascript; charset=utf-8']],
  ['/app.css', ['app.css', 'text/css; charset=utf-8']],
]);
const apiRoutes = new Map([
  ['/api/state', 'GET'], ['/api/command', 'POST'], ['/api/test/counts', 'POST'],
]);

const server = http.createServer(async (req, res) => {
  res.setHeader('Cache-Control', 'no-store');
  res.setHeader('X-Content-Type-Options', 'nosniff');
  const host = req.headers.host;
  if (!/^(localhost|127\.0\.0\.1):4173$/.test(host || '') ||
      (req.headers.origin && req.headers.origin !== `http://${host}`)) {
    res.writeHead(403).end('Local access only'); return;
  }
  try {
    if (req.method === 'GET' && assets.has(req.url)) {
      const [file, mime] = assets.get(req.url);
      const body = await readFile(new URL(`../public/${file}`, import.meta.url));
      res.writeHead(200, { 'Content-Type': mime }).end(body); return;
    }
    if (apiRoutes.get(req.url) !== req.method) { res.writeHead(404).end(); return; }
    const parts = [];
    let size = 0;
    for await (const part of req) {
      size += part.length;
      if (size > 1024) { res.writeHead(413).end(); return; }
      parts.push(part);
    }
    const upstream = await fetch(new URL(req.url, device), {
      method: req.method,
      headers: { 'Content-Type': 'application/json' },
      body: req.method === 'POST' ? Buffer.concat(parts) : undefined,
      redirect: 'error', signal: AbortSignal.timeout(4000),
    });
    res.writeHead(upstream.status, { 'Content-Type': 'application/json' }).end(await upstream.text());
  } catch {
    if (!res.headersSent) res.writeHead(502, { 'Content-Type': 'application/json' }).end(JSON.stringify({ error: 'Cannot reach Feather. Check its power and local Wi-Fi.' }));
    else res.end();
  }
});
server.on('error', error => {
  console.error(`Cannot start localhost controls: ${error.code || error.message}`);
  process.exitCode = 1;
});
server.listen(4173, '127.0.0.1', () => console.log('Pulse: http://localhost:4173\nRelaying controls to the Feather over Wi-Fi. Ctrl+C stops this local server.'));
