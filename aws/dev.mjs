// Run the app on this PC with a pretend elevator, no AWS needed:  node aws/dev.mjs  -> http://localhost:8080  (password for all three accounts: password)
import { createServer } from 'node:http';
import { readFileSync } from 'node:fs';
import { pathToFileURL } from 'node:url';
import { api, ingest, withPassword } from './src/core.mjs';

export function memoryDb() {
  const m = new Map(), copy = x => x && structuredClone(x);
  return { get: async k => copy(m.get(k)), put: async i => { if ('pk' in i) throw Error('pk is the table key'); m.set(i.sk, copy(i)); }, del: async k => { m.delete(k); },
    add: async (sk, inc) => { const x = m.get(sk) || { sk }; for (const k in inc) x[k] = (x[k] || 0) + inc[k]; m.set(sk, x); return copy(x); },
    set: async (sk, f, ver) => { const x = m.get(sk) || { sk }; if (ver !== undefined && x.ver !== ver) return false; m.set(sk, { ...x, ...f }); return true; },
    query: async (p, { from = p, limit = Infinity, desc } = {}) => { const r = [...m.values()].filter(x => x.sk >= from && x.sk <= p + '~').sort((a, b) => (a.sk < b.sk ? -1 : 1)); return (desc ? r.reverse() : r).slice(0, limit).map(copy); } };
}

if (import.meta.url === pathToFileURL(process.argv[1]).href) {
  const db = memoryDb(), publish = async c => console.log('cmd:', c), ctx = { db, publish, notify: async e => console.log('push:', e.e, e.floor) }, now = () => Math.floor(Date.now() / 1000);
  for (const [id, name] of [['admin', 'House admin'], ['0', 'Resident A'], ['1', 'Resident B']]) await db.put(withPassword({ sk: `user#${id}`, id, name, phone: '' }, 'password'));
  for (let i = 0; i < 400; i++) await ingest({ t: 'evt', e: 'trip', from: i % 2, to: 1 - i % 2, s: 8 + i % 3, v: (i > 385 ? 30 + (i - 385) : 20) + i * 7 % 5, pk: 60 + i % 9, ts: now() - Math.floor((400 - i) * 6300) }, ctx);
  await ingest({ t: 'floors', n: [0, 1] }, ctx);
  await ingest({ t: 'evt', e: 'door_open', floor: 1, open_s: 12, landing: 1 }, ctx);
  let f = 0;
  const tele = () => ingest({ t: 'tele', floor: f = 1 - f, between: 0, door: 0, moving: 0, p: 100300, v: 21, mpu: 1, doors: [[0, 0], [1, 1]], sim: 1 }, ctx);
  await tele(); setInterval(tele, 4000);
  const types = { html: 'text/html', js: 'text/javascript', png: 'image/png', webmanifest: 'application/manifest+json' };
  createServer(async (q, s) => {
    const u = new URL(q.url, 'http://x');
    if (!u.pathname.startsWith('/api/')) {
      const file = u.pathname === '/' ? 'index.html' : u.pathname.slice(1);
      if (!/^[a-z0-9-]+\.(html|js|png|webmanifest)$/.test(file)) { s.writeHead(404); return s.end(); }
      s.writeHead(200, { 'content-type': types[file.split('.')[1]] }); return s.end(readFileSync(new URL(`src/app/${file}`, import.meta.url)));
    }
    if (u.pathname === '/api/dev-sos') { await ingest({ t: 'evt', e: 'sos', floor: 1 }, ctx); return s.end(); }   // pretend somebody pressed the button
    let b = ''; for await (const c of q) b += c;
    const r = await api({ method: q.method, path: u.pathname, query: Object.fromEntries(u.searchParams), auth: q.headers.authorization, body: b && JSON.parse(b) },
      { db, sessionKey: 'dev', vapidPublic: '', publish, ask: async (system, turns) => `(pretend reply to "${turns.at(-1)}")\n${system.split('FACTS\n')[1]}` });
    s.writeHead(r.status, { 'content-type': r.type }); s.end(r.body);
  }).listen(8080, '127.0.0.1', () => console.log('http://localhost:8080  password: password'));
}
