// node --test aws/test.mjs
import test from 'node:test';
import assert from 'node:assert/strict';
import { api, CHAT_LIMIT, health, ingest, learn, LEARN_TRIPS, localDay, phoneNumber, wants, withPassword } from './src/core.mjs';
import { memoryDb } from './dev.mjs';

const NOW = 1798480000, json = r => JSON.parse(r.body);
async function setup() {
  const db = memoryDb(), sent = [], cmds = [], asked = [], publish = async c => cmds.push(c), tokens = {};
  const raw = (method, path, o = {}) => api({ method, path, auth: 'Bearer ' + (o.token ?? tokens[o.as ?? 'admin']), query: o.query, ip: o.ip, body: o.body }, { db, now: o.now ?? NOW, sessionKey: 'k', publish, vapidPublic: 'v', ask: async (sys, turns) => { asked.push({ sys, turns }); if (turns.at(-1) === 'fail') throw Error('x'); return 'hi'; } });
  for (const id of ['admin', '0', '1']) { await db.put(withPassword({ sk: `user#${id}`, id, name: 'n' + id, phone: '' }, 'pass-' + id)); tokens[id] = json(await raw('POST', '/api/login', { token: '', body: { id, password: 'pass-' + id } })).token; }
  return { db, sent, cmds, asked, tokens, call: raw, ctx: { db, publish, now: NOW, notify: async e => sent.push(e.e) } };
}

test('a trip is counted once even if MQTT delivers it twice', async () => {
  const s = await setup(), trip = { t: 'evt', e: 'trip', from: 0, to: 1, s: 9, v: 20, ts: NOW - 60 };
  await ingest(trip, s.ctx); await ingest(trip, s.ctx);
  const { items } = json(await s.call('GET', '/api/stats', { as: '0' }));
  assert.equal(items[0].trips, 1); assert.equal(items[0].f1, 1);
});
test('buffered events keep their time, wrong clocks do not', async () => {
  const s = await setup();
  await ingest({ t: 'evt', e: 'sos', floor: 1, ts: NOW - 500 }, s.ctx); await ingest({ t: 'evt', e: 'stuck', floor: 1, ts: NOW + 99999 }, s.ctx);
  assert.deepEqual(json(await s.call('GET', '/api/state')).events.map(x => [x.e, x.ts]), [['stuck', NOW], ['sos', NOW - 500]]);
});
test('who gets told', () => {
  assert(wants('sos', 1, { floor: 0 })); assert(wants('door_open', 1, { floor: 1 })); assert(!wants('door_open', 1, { floor: 0 }));
  assert(wants('door_open', 1, { floor: null, admin: true })); assert(!wants('maint', undefined, { floor: 0 }));
});
test('model: few false alarms on normal rides, catches wear, recovers', () => {
  let seed = 7; const rnd = () => (seed = seed * 16807 % 2147483647) / 2147483647, gauss = () => Math.sqrt(-2 * Math.log(rnd())) * Math.cos(2 * Math.PI * rnd());
  const ride = (k = 1) => [20 * k + 2 * gauss(), 60 * k + 8 * gauss(), 9 + 0.7 * gauss()];
  let alarms = 0, caught = 0, tripsNeeded = 0;
  for (let lift = 0; lift < 200; lift++) {
    let m, r;
    for (let i = 0; i < LEARN_TRIPS + 300; i++) { r = learn(m, ride()); m = r.m; alarms += r.raise; }
    for (let i = 1; i <= 60; i++) { r = learn(m, ride(1.5)); m = r.m; if (r.raise) { caught++; tripsNeeded += i; break; } }
    assert(health(m) <= 50 || !m.alert);
    for (let i = 0; i < 100; i++) m = learn(m, ride()).m;
    assert(!m.alert);
  }
  console.log(`false alarms in 60000 normal rides: ${alarms}, 50% rougher rides caught: ${caught}/200, after ${(tripsNeeded / caught).toFixed(1)} trips`);
  assert(alarms <= 4); assert(caught >= 195);
});
test('one violent ride does not raise an alert, repeated ones do', () => {
  let r; for (let i = 0; i < 60; i++) r = learn(r?.m, [20 + i % 4, 60 + i % 7, 9 + i % 2]);
  r = learn(r.m, [400, 2000, 9]); assert(!r.raise); r = learn(r.m, [400, 2000, 9]); assert(r.raise);
});
test('maintenance alert reaches the admin by push and SMS', async () => {
  const s = await setup();
  for (let i = 0; i < 60; i++) await ingest({ t: 'evt', e: 'trip', from: i % 2, to: 1 - i % 2, s: 9, v: i < 40 ? 20 + i % 4 : 50, pk: 60, ts: NOW - 6000 + i * 60 }, s.ctx);
  assert.deepEqual(s.sent, ['maint']); assert.deepEqual(s.cmds, ['M']);
  assert.equal(json(await s.call('GET', '/api/state')).model.why, 'vibration');
  assert.equal((await s.call('POST', '/api/retrain', { as: '0', body: {} })).status, 403); await s.call('POST', '/api/retrain', { body: {} });
  assert.equal(json(await s.call('GET', '/api/state')).model, undefined);
});
test('sign-in: wrong, forged and expired are refused, guessing is slowed', async () => {
  const s = await setup(), t = s.tokens['0'];
  for (const token of ['', 'x', t.slice(0, -1) + (t.endsWith('A') ? 'B' : 'A'), t.replace(/^0/, 'admin'), 'user#0.9.1.x']) assert.equal((await s.call('GET', '/api/state', { token })).status, 401);
  assert.equal((await s.call('GET', '/api/state', { as: '0', now: NOW + 91 * 86400 })).status, 401);
  const login = (password, now) => s.call('POST', '/api/login', { token: '', now, body: { id: '0', password } });
  for (let i = 0; i < 10; i++) assert.equal((await login('nope')).status, 401);
  assert.equal((await login('pass-0')).status, 429); assert.equal((await login('pass-0', NOW + 601)).status, 200);
  for (const body of [undefined, {}, { id: 'fail#0', password: 'x' }, { id: '0', password: {} }]) assert.equal((await s.call('POST', '/api/login', { body })).status, 401);
});
test('profiles: own for residents, everyone for admin, numbers go to the ESP32', async () => {
  const s = await setup(), save = (as, body) => s.call('POST', '/api/profile', { as, body });
  assert.equal((await save('0', { name: 'A', phone: '010 1234 5678' })).status, 200); assert.equal(s.cmds.at(-1), 'P|0=+201012345678');
  assert.equal((await save('0', { id: '1', name: 'B', phone: '' })).status, 403); assert.equal((await save('0', { id: 'admin', name: 'B' })).status, 403);
  assert.equal((await save('admin', { id: '1', name: 'B', phone: '01123456789' })).status, 200); assert.equal(s.cmds.at(-1), 'P|0=+201012345678|1=+201123456789');
  assert.equal((await save('0', { name: 'A', phone: '123' })).status, 400); assert.equal((await save('0', { name: ' ', phone: '' })).status, 400);
  const st = json(await s.call('GET', '/api/state', { as: '0' })); assert.deepEqual(st.people, []); assert(!JSON.stringify(st).match(/hash|salt|1123456789/));
  assert(!JSON.stringify(json(await s.call('GET', '/api/state'))).match(/hash|salt/));
  await ingest({ t: 'status', online: 1 }, s.ctx); assert.equal(s.cmds.at(-1), 'P|0=+201012345678|1=+201123456789');
  assert.equal(phoneNumber('+2011123456789'), null); assert.equal(phoneNumber('+966501234567'), '+966501234567'); assert.equal(phoneNumber('1|A=+1'), null);
});
test('passwords: change signs out old phones, admin can reset', async () => {
  const s = await setup(), pw = (as, body) => s.call('POST', '/api/password', { as, body });
  assert.equal((await pw('0', { current: 'bad', password: 'longenough' })).status, 400); assert.equal((await pw('0', { current: 'pass-0', password: 'short' })).status, 400);
  assert.equal((await pw('0', { id: '1', password: 'longenough' })).status, 403);
  const r = json(await pw('0', { current: 'pass-0', password: 'longenough' }));
  assert.equal((await s.call('GET', '/api/state', { as: '0' })).status, 401); assert.equal((await s.call('GET', '/api/state', { token: r.token })).status, 200);
  await s.call('POST', '/api/sub', { as: '1', body: { endpoint: 'https://fcm.googleapis.com/x' } });
  assert.equal((await pw('admin', { id: '1', password: 'newtenant1' })).status, 200); assert.equal((await s.db.query('sub#')).length, 0);
});
test('admin-only actions, commands and push addresses', async () => {
  const s = await setup();
  for (const [m, p] of [['POST', '/api/cmd'], ['GET', '/api/export.csv']]) assert.equal((await s.call(m, p, { as: '1', body: { c: 'X' } })).status, 403);
  assert.equal((await s.call('POST', '/api/cmd', { body: { c: 'S1' } })).status, 200);
  for (const c of ['S100', 'S', 'X\nS1', 'P|A=+1', 'M', 5, null]) assert.equal((await s.call('POST', '/api/cmd', { body: { c } })).status, 400);
  for (const endpoint of ['http://fcm.googleapis.com/x', 'https://fcm.googleapis.com.evil.io/', 'https://169.254.169.254/', undefined]) assert.equal((await s.call('POST', '/api/sub', { body: { endpoint } })).status, 400);
});
test('telemetry, offline alert and export', async () => {
  const s = await setup();
  await ingest({ t: 'tele', floor: 1, doors: [[1, 1], ['x', null]], evil: 'x' }, s.ctx);
  const d = json(await s.call('GET', '/api/state')); assert.equal(d.online, true); assert.deepEqual(d.state.doors, [[1, 1], [0, 0]]); assert.equal(d.state.evil, undefined);
  await ingest({ t: 'status', online: 0 }, s.ctx); assert.deepEqual(s.sent, ['offline']);
  await ingest({ t: 'evt', e: 'trip', from: 0, to: 1, s: 7, v: 0, ts: NOW - 5 }, s.ctx); assert.match((await s.call('GET', '/api/export.csv')).body, /,trip,0,1,7,0,0\n/);
});
test('days follow Cairo time', () => assert.deepEqual(localDay(Date.UTC(2026, 11, 28, 22, 30) / 1000), { day: '2026-12-29', hour: 0 }));
test('vibration graph data: order, values and the learned range', async () => {
  const s = await setup(), trip = i => ingest({ t: 'evt', e: 'trip', from: i % 2, to: 1 - i % 2, s: 9, v: 20 + i % 4, pk: 60, ts: NOW - 60000 + i * 60 }, s.ctx);
  for (let i = 0; i < 10; i++) await trip(i);
  assert.equal(json(await s.call('GET', '/api/trips', { as: '0' })).range, null);
  for (let i = 10; i < 120; i++) await trip(i);
  const d = json(await s.call('GET', '/api/trips', { as: '0' }));
  assert.equal(d.trips.length, 100); assert.equal(d.trips.at(-1).ts, NOW - 60000 + 119 * 60); assert.deepEqual(d.trips.at(-1).x, [23, 60, 9]);
  assert(d.range[0][0] > 20 && d.range[0][1] > 23 && d.range[0][1] < 35);
});
test('chat: sees live facts but no private data, keeps order, is limited per person per day', async () => {
  const s = await setup(), chat = (as, body, now) => s.call('POST', '/api/chat', { as, body, now });
  await s.call('POST', '/api/profile', { as: '0', body: { name: 'Secretname', phone: '01012345678' } });
  await ingest({ t: 'tele', floor: 0, door: 1, doors: [[1, 1]] }, s.ctx);
  assert.equal(json(await chat('0', { text: 'where?', before: [['a', 'b'], 'bad', ['c', 'd']] })).reply, 'hi');
  const { sys, turns } = s.asked[0];
  assert.deepEqual(turns, ['a', 'b', 'c', 'd', 'where?']); assert.match(sys, /Live: cabin stopped at ground floor, cabin door open/); assert.match(sys, /first floor: open/); assert(!/Secretname|1012345678/.test(sys));
  assert.match((await chat('0', { text: 'x' }, NOW + 600), s.asked.at(-1).sys), /MONITOR OFFLINE, last known 10 min ago/);
  for (const body of [undefined, {}, { text: ' ' }, { text: 5 }, { text: 'x'.repeat(301) }]) assert.equal((await chat('0', body)).status, 400);
  assert.equal((await chat('0', { text: 'fail' })).status, 502);
  for (let i = 3; i < CHAT_LIMIT; i++) assert.equal((await chat('0', { text: 'x' })).status, 200);
  assert.equal((await chat('0', { text: 'x' })).status, 429); assert.equal((await chat('1', { text: 'x' })).status, 200); assert.equal((await chat('0', { text: 'x' }, NOW + 86400)).status, 200);
  assert.equal((await s.call('POST', '/api/chat', { token: 'x', body: { text: 'x' } })).status, 401);
});
test('chat: somebody in trouble gets the fixed answer, also over the limit, and the model is not asked', async () => {
  const s = await setup(); await s.db.add('chat#0#' + localDay(NOW).day, { n: 999 });
  for (const text of ['أنا محبوس جوه، أفتح الباب بإيدي؟', "I'm stuck in here", 'we are trapped', 'im stuck', 'There is smoke', 'فيه حريق', 'ana ma7bos']) { const r = await s.call('POST', '/api/chat', { as: '0', body: { text } }); assert.equal(r.status, 200, text); assert.match(json(r).reply, /180/); }
  assert.equal(s.asked.length, 0);
  for (const text of ['إنت فين دلوقتي؟', 'محتاج صيانة؟', 'Is any door open?', 'What happened today?']) assert.equal((await s.call('POST', '/api/chat', { as: '1', body: { text } })).status, 200);
  assert.equal(s.asked.length, 4);
});
test('parallel guesses are all counted, and one address cannot lock the owner out', async () => {
  const s = await setup(), login = (password, ip) => s.call('POST', '/api/login', { token: '', ip, body: { id: '0', password } });
  const r = await Promise.all(Array.from({ length: 50 }, () => login('wrong', 'bad')));
  assert.equal(r.filter(x => x.status === 401).length, 10); assert.equal(r.filter(x => x.status === 429).length, 40);
  assert.equal((await login('pass-0', 'bad')).status, 429); assert.equal((await login('pass-0', 'home')).status, 200);
  const many = await Promise.all(Array.from({ length: 200 }, (_, i) => login('wrong', 'bot' + i)));
  assert(many.filter(x => x.status === 401).length <= 100);
});
test('guessing the current password is limited too', async () => {
  const s = await setup(), r = await Promise.all(Array.from({ length: 30 }, () => s.call('POST', '/api/password', { as: '1', body: { current: 'wrong', password: 'whatever12' } })));
  assert.equal(r.filter(x => x.status === 400).length, 10); assert.equal(r.filter(x => x.status === 429).length, 20);
});
test('saving a profile during a password reset does not bring the old password back', async () => {
  const s = await setup(), get = s.db.get; let once = true;
  s.db.get = async k => { const u = await get(k); if (k === 'user#1' && once && ++reads === 2) { once = false; await s.call('POST', '/api/password', { body: { id: '1', password: 'newtenant1' } }); } return u; };
  let reads = 0;                                             // 1 = the sign-in check, 2 = the profile being edited
  await s.call('POST', '/api/profile', { as: '1', body: { name: 'Old', phone: '' } }); s.db.get = get;
  assert.equal(once, false); assert.equal((await get('user#1')).name, 'Old');
  assert.equal((await s.call('GET', '/api/state', { as: '1' })).status, 401);
  assert.equal((await s.call('POST', '/api/login', { token: '', body: { id: '1', password: 'newtenant1' } })).status, 200);
});
test('an account keeps its 10 newest phones for alerts and cannot push others out', async () => {
  const s = await setup(), sub = (as, i) => s.call('POST', '/api/sub', { as, now: NOW + i, body: { endpoint: 'https://fcm.googleapis.com/' + as + i } });
  await sub('1', 0); for (let i = 0; i < 25; i++) await sub('0', i);
  const all = await s.db.query('sub#'); assert.equal(all.filter(x => x.id === '1').length, 1);
  assert.deepEqual(all.filter(x => x.id === '0').map(x => x.at - NOW).sort((a, b) => a - b), [15, 16, 17, 18, 19, 20, 21, 22, 23, 24]);
});
test('the Android app gets only this person\'s alerts of the last hour', async () => {
  const s = await setup(), get = async as => json(await s.call('GET', '/api/alerts', { as })).items.map(x => x.e + x.floor).sort();
  for (const [e, floor, age] of [['sos', 0, 4000], ['sos', 1, 60], ['door_open', 0, 50], ['door_open', 1, 40], ['door_closed', 1, 30], ['sensor_lost', 0, 20]]) await ingest({ t: 'evt', e, floor, ts: NOW - age }, s.ctx);
  assert.deepEqual(await get('0'), ['door_open0', 'sos1']); assert.deepEqual(await get('1'), ['door_open1', 'sos1']);
  assert.deepEqual(await get('admin'), ['door_open0', 'door_open1', 'sensor_lost0', 'sos1']);
});
