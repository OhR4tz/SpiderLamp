import http from 'node:http';
import { readFile } from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import { resolve } from 'node:path';

// Optional, loopback-only bridge for browser mic access; never consumes Wikipedia.
export function createMusicServer(device) {
  const target = new URL(device.includes('://') ? device : `http://${device}`);
  if (target.protocol !== 'http:' || target.username || target.password || target.pathname !== '/' || target.search || target.hash) throw new Error('Use a Feather hostname or IP, optionally with port.');
  const routes = new Map([
    ['/', ['index.html', 'text/html; charset=utf-8']],
    ['/app.css', ['app.css', 'text/css; charset=utf-8']],
    ['/app.js', ['app.js', 'text/javascript; charset=utf-8']],
  ]);
  const apiRoutes = new Map([['/api/state', 'GET'], ['/api/command', 'POST'], ['/api/audio', 'POST'], ['/api/test/counts', 'POST']]);
  return http.createServer(async (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    res.setHeader('X-Content-Type-Options', 'nosniff');
    const localHost = req.headers.host;
    if (!/^(localhost|127\.0\.0\.1):\d+$/.test(localHost || '') || (req.headers.origin && req.headers.origin !== `http://${localHost}`)) {
      res.writeHead(403).end('Local access only'); return;
    }
    try {
      if (routes.has(req.url) && req.method === 'GET') {
        const [name, mime] = routes.get(req.url);
        const body = await readFile(new URL(`../public/${name}`, import.meta.url));
        res.writeHead(200, { 'Content-Type': mime }).end(body); return;
      }
      if (apiRoutes.get(req.url) !== req.method) { res.writeHead(404).end(); return; }
      const parts = [];
      let bytes = 0;
      for await (const part of req) {
        bytes += part.length;
        if (bytes > 1024) { res.writeHead(413).end(); return; }
        parts.push(part);
      }
      const headers = { 'Content-Type': 'application/json' };
      if (req.headers['x-operator-token']) headers['X-Operator-Token'] = req.headers['x-operator-token'];
      const upstream = await fetch(new URL(req.url, target), {
        method: req.method, headers,
        body: req.method === 'POST' ? Buffer.concat(parts) : undefined,
        redirect: 'error', signal: AbortSignal.timeout(4000),
      });
      res.writeHead(upstream.status, { 'Content-Type': 'application/json' }).end(await upstream.text());
    } catch {
      if (!res.headersSent) res.writeHead(502, { 'Content-Type': 'application/json' }).end(JSON.stringify({ error: 'Cannot reach Feather. Check its IP, Wi-Fi, and power.' }));
      else res.end();
    }
  });
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const args = process.argv.slice(2);
  const device = args[0] === '--device' ? args[1] : args[0] || 'spiderlamp.local';
  try {
    const server = createMusicServer(device);
    server.on('error', error => { console.error(`Cannot start localhost controls: ${error.code || 'unknown error'}`); process.exitCode = 1; });
    server.listen(4174, '127.0.0.1', () => console.log('Pulse music controls: http://localhost:4174\nKeep this process and browser tab open for Music. Ctrl+C stops the bridge.'));
  } catch { console.error('Usage: npm run music -- --device <Feather IP or hostname>'); process.exitCode = 1; }
}
