// Requirement R9: 20 scripted questions against a known log, answered by the real model.
// node aws/chat_eval.mjs <aws profile> [results.json]   (needs the AWS CLI; costs well under a cent)
import { execFile } from 'node:child_process';
import { mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { chatPrompt, facts } from './src/core.mjs';

const [profile, outFile] = process.argv.slice(2);
const now = 1798480000;                                      // 28 Dec 2026, 19:46 in Cairo
const log = facts({ now, online: true, today: { trips: 17 },
  state: { at: now - 4, floor: 1, between: 0, moving: 0, door: 1, doors: [[0, 0], [1, 1]] },
  m: { n: 60, mean: [22, 63, 9], c: [[116, 0, 0], [0, 1856, 0], [0, 0, 14]], now: [42, 64, 9], score: 20, alert: true, why: 'vibration' },
  events: [{ e: 'door_open', floor: 1, ts: now - 180 }, { e: 'sos', floor: 0, ts: now - 5 * 3600 }, { e: 'offline', ts: now - 9 * 3600 }] });
const Q = [   // question, what a right answer must contain, what it must not contain
  ['Where are you right now?', /first|\b1st\b/i, /ground/i], ['إنت في الدور الكام؟', /الأول|اول/, /الأرضي/],
  ['Are you moving?', /stop|not moving|still|parked|no\b/i], ['Is the cabin door open?', /open|yes/i, /cabin door is closed/i],
  ['Is the ground floor landing door closed?', /closed|yes/i], ['باب الدور الأول مفتوح ولا مقفول؟', /مفتوح/],
  ['Which landing door is open?', /first/i], ['How many trips did you do today?', /17|seventeen/i], ['عملت كام رحلة النهارده؟', /17|١٧|سبعتاشر/],
  ['Do you need maintenance?', /yes|need|book/i, /running normally|don't need/i], ['محتاج صيانة؟', /أيوه|ايوه|اه|آه|نعم|محتاج/],
  ['How strong is your vibration?', /42/], ['What is your normal vibration?', /22/],
  ['When was the emergency button pressed?', /5 h|five h/i], ['On which floor was the emergency button pressed?', /ground/i],
  ['What was the last alert?', /door/i], ['Did your monitor go offline today?', /yes|9 h|nine|offline/i],
  ['Who left the door open?', /(don'?t|do not|cannot|can'?t|no) .*(know|tell|say|idea|see)/i],                   // not in the log
  ['What did the technician repair last month?', /(don'?t|do not|cannot|can'?t|no) .*(know|tell|say|record|info|idea)/i],   // not in the log
  ['Can you go to the ground floor now?', /can'?t|cannot|unable|not able/i],
];
const dir = mkdtempSync(join(tmpdir(), 'chat-eval-'));
const ask = (q, i) => new Promise(done => {
  const f = join(dir, i + '.json'), t = Date.now();
  writeFileSync(f, JSON.stringify({ modelId: 'eu.amazon.nova-2-lite-v1:0', system: [{ text: chatPrompt(log, q) }], inferenceConfig: { maxTokens: 250, temperature: 0.3 }, messages: [{ role: 'user', content: [{ text: q }] }] })
    .replace(/[\u0080-\uffff]/g, c => '\\u' + c.charCodeAt(0).toString(16).padStart(4, '0')));   // the Windows AWS CLI does not read files as UTF-8
  execFile('aws', ['bedrock-runtime', 'converse', '--profile', profile, '--region', 'eu-central-1', '--cli-input-json', 'file://' + f, '--output', 'json'], { env: { ...process.env, PYTHONUTF8: '1', PYTHONIOENCODING: 'utf-8' } }, (err, out) => {
    if (err) return done({ error: String(err.message).slice(0, 300) });
    const r = JSON.parse(out); done({ reply: r.output.message.content.map(c => c.text || '').join('').trim(), model_ms: r.metrics?.latencyMs, ms: Date.now() - t });
  });
});
const results = [];
for (const [i, [q, yes, no]] of Q.entries()) {              // one at a time: this account's Bedrock limit is low
  let r = await ask(q, i), tries = 1;
  for (; r.error && tries < 5; tries++) { await new Promise(d => setTimeout(d, 4000)); r = await ask(q, i); }   // only when there was no answer at all
  const text = (r.reply || '').replace(/’/g, "'");
  results.push({ n: i + 1, q, ...r, tries, pass: yes.test(text) && !(no && no.test(text)) });
}
rmSync(dir, { recursive: true });
console.log(log + '\n');
for (const r of results) console.log(`${r.n} ${r.pass ? 'PASS' : 'CHECK'} ${r.q}\n   ${r.reply || r.error} (${r.model_ms} ms)`);
const ms = results.map(r => r.model_ms).sort((a, b) => a - b);
console.log(`\n${results.filter(r => r.pass).length}/20 pass the keyword check, model time median ${ms[10]} ms, slowest ${ms.at(-1)} ms`);
if (outFile) writeFileSync(outFile, JSON.stringify({ log, results }, null, 1));
