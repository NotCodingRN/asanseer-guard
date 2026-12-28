// Lambda entry: the IoT rule calls it with one device message, the HTTP API with one request.
import { readFileSync } from 'node:fs';
import { createPrivateKey, sign } from 'node:crypto';
import { DynamoDBClient } from '@aws-sdk/client-dynamodb';
import { DynamoDBDocumentClient, GetCommand, PutCommand, DeleteCommand, UpdateCommand, QueryCommand } from '@aws-sdk/lib-dynamodb';
import { IoTDataPlaneClient, PublishCommand } from '@aws-sdk/client-iot-data-plane';
import { BedrockRuntimeClient, ConverseCommand } from '@aws-sdk/client-bedrock-runtime';
import { api, ingest, wants } from './core.mjs';

const { TABLE, SITE, SESSION_KEY, VAPID_PUBLIC, VAPID_PRIVATE, IOT_ENDPOINT } = process.env;
const ddb = DynamoDBDocumentClient.from(new DynamoDBClient({}), { marshallOptions: { removeUndefinedValues: true } });
const iot = new IoTDataPlaneClient({ endpoint: `https://${IOT_ENDPOINT}` });

const bedrock = new BedrockRuntimeClient({ maxAttempts: 2 });
async function ask(system, turns) {                          // turns: user, assistant, user, ...
  const r = await bedrock.send(new ConverseCommand({ modelId: 'eu.amazon.nova-2-lite-v1:0', system: [{ text: system }], inferenceConfig: { maxTokens: 250, temperature: 0.3 },
    messages: turns.map((text, i) => ({ role: i % 2 ? 'assistant' : 'user', content: [{ text }] })) }), { abortSignal: AbortSignal.timeout(15000) });
  const reply = r.output.message.content.map(c => c.text || '').join('').trim();
  if (!reply) throw Error('empty reply, ' + r.stopReason);
  return reply;
}
const publish = c => iot.send(new PublishCommand({ topic: `asg/${SITE}/cmd`, qos: 1, payload: Buffer.from(c) }));
const key = sk => ({ TableName: TABLE, Key: { pk: SITE, sk } });
const db = {
  get: async sk => (await ddb.send(new GetCommand(key(sk)))).Item,
  put: item => ddb.send(new PutCommand({ TableName: TABLE, Item: { ...item, pk: SITE } })),
  del: sk => ddb.send(new DeleteCommand(key(sk))),
  add: async (sk, inc) => {                                  // returns the new values
    const k = Object.keys(inc);
    return (await ddb.send(new UpdateCommand({ ...key(sk), ReturnValues: 'ALL_NEW', UpdateExpression: 'ADD ' + k.map((_, i) => `#${i} :${i}`).join(', '),
      ExpressionAttributeNames: Object.fromEntries(k.map((x, i) => [`#${i}`, x])), ExpressionAttributeValues: Object.fromEntries(k.map((x, i) => [`:${i}`, inc[x]])) }))).Attributes;
  },
  set: async (sk, fields, ver) => {                          // with ver: only if nobody changed it meanwhile
    const k = Object.keys(fields), names = Object.fromEntries(k.map((x, i) => [`#${i}`, x])), values = Object.fromEntries(k.map((x, i) => [`:${i}`, fields[x]]));
    if (ver !== undefined) { names['#v'] = 'ver'; values[':v'] = ver; }
    try {
      await ddb.send(new UpdateCommand({ ...key(sk), UpdateExpression: 'SET ' + k.map((_, i) => `#${i} = :${i}`).join(', '), ConditionExpression: ver === undefined ? undefined : '#v = :v',
        ExpressionAttributeNames: names, ExpressionAttributeValues: values }));
      return true;
    } catch (e) { if (e.name === 'ConditionalCheckFailedException') return false; throw e; }
  },
  async query(prefix, { from = prefix, limit, desc = false } = {}) {
    const items = []; let start;
    do {
      const r = await ddb.send(new QueryCommand({ TableName: TABLE, KeyConditionExpression: 'pk = :p AND sk BETWEEN :a AND :b',
        ExpressionAttributeValues: { ':p': SITE, ':a': from, ':b': prefix + '~' }, ScanIndexForward: !desc, Limit: limit, ExclusiveStartKey: start }));
      items.push(...r.Items); start = r.LastEvaluatedKey;
    } while (start && !(limit && items.length >= limit));
    return items;
  },
};

// Web push without a payload: only a signed header is needed, and the phone then asks /api/alert what happened.
const b64 = x => Buffer.from(x).toString('base64url');
function vapid(endpoint) {
  const pub = Buffer.from(VAPID_PUBLIC, 'base64url');
  const k = createPrivateKey({ format: 'jwk', key: { kty: 'EC', crv: 'P-256', x: b64(pub.subarray(1, 33)), y: b64(pub.subarray(33)), d: VAPID_PRIVATE } });
  const head = b64('{"typ":"JWT","alg":"ES256"}') + '.' + b64(JSON.stringify({ aud: new URL(endpoint).origin, exp: Math.floor(Date.now() / 1000) + 3600, sub: 'mailto:noreply@example.com' }));
  return `vapid t=${head}.${b64(sign('sha256', Buffer.from(head), { key: k, dsaEncoding: 'ieee-p1363' }))}, k=${VAPID_PUBLIC}`;
}
async function notify(evt) {
  const subs = (await db.query('sub#')).filter(s => wants(evt.e, evt.floor, s));
  await Promise.all(subs.map(async s => {
    try {
      const r = await fetch(s.endpoint, { method: 'POST', headers: { authorization: vapid(s.endpoint), ttl: '3600', urgency: 'high' }, signal: AbortSignal.timeout(8000) });
      if (r.status === 404 || r.status === 410) await db.del(s.sk);     // app removed or notifications turned off
      else if (!r.ok) console.error('push refused', r.status, await r.text());
    } catch (e) { console.error('push failed', e.message); }
  }));
}

const FILES = { '/.well-known/assetlinks.json': ['assetlinks.json', 'application/json'],   // proves the Android app belongs to this site
  '/': ['index.html', 'text/html; charset=utf-8'], '/sw.js': ['sw.js', 'text/javascript'], '/manifest.webmanifest': ['manifest.webmanifest', 'application/manifest+json'],
  '/icon-192.png': ['icon-192.png', 'image/png'], '/icon-512.png': ['icon-512.png', 'image/png'] };
const HEADERS = { 'x-content-type-options': 'nosniff', 'referrer-policy': 'no-referrer', 'cache-control': 'no-cache',
  'content-security-policy': "default-src 'self'; script-src 'self' 'unsafe-inline'; style-src 'self' 'unsafe-inline'; frame-ancestors 'none'" };

export async function handler(event) {
  if (!event.requestContext) return ingest(event, { db, notify, publish });
  const method = event.requestContext.http.method, path = event.rawPath;
  if (method === 'GET' && Object.hasOwn(FILES, path)) {
    const [file, type] = FILES[path];
    return { statusCode: 200, headers: { ...HEADERS, 'content-type': type }, body: readFileSync(new URL(`./app/${file}`, import.meta.url)).toString('base64'), isBase64Encoded: true };
  }
  let body;
  if (event.body) try { body = JSON.parse(event.isBase64Encoded ? Buffer.from(event.body, 'base64').toString() : event.body); } catch { return { statusCode: 400, body: 'Bad JSON' }; }
  const r = await api({ method, path, query: event.queryStringParameters, auth: event.headers?.authorization, ip: event.requestContext.http.sourceIp, body },
    { db, sessionKey: SESSION_KEY, vapidPublic: VAPID_PUBLIC, publish, ask });
  return { statusCode: r.status, headers: { ...HEADERS, 'content-type': r.type }, body: r.body };
}
