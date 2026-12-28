// Deploy or update everything:  node aws/deploy.mjs <aws-profile> [region]
// Makes aws/.secrets.json (first passwords, session and push keys) and esp32_main/aws_certs.h (device certificate). Both are git-ignored: keep them.
import { execFileSync } from 'node:child_process';
import { existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { createECDH, randomBytes, randomInt } from 'node:crypto';
import { fileURLToPath } from 'node:url';
import { withPassword } from './src/core.mjs';

const [profile, region = 'eu-central-1'] = process.argv.slice(2);
if (!profile) throw 'usage: node aws/deploy.mjs <aws-profile> [region]';
const SITE = 'zc448-asg-7k2', STACK = 'asanseer-guard';
process.chdir(fileURLToPath(new URL('.', import.meta.url)));
const aws = (...a) => execFileSync('aws', [...a, '--profile', profile, '--region', region, '--output', 'json'], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'inherit'] });
const get = (...a) => JSON.parse(aws(...a));

console.log('account', get('sts', 'get-caller-identity').Account, region);
let s = existsSync('.secrets.json') ? JSON.parse(readFileSync('.secrets.json', 'utf8')) : {};
if (!s.sessionKey) {
  const code = () => Array.from({ length: 12 }, () => 'ABCDEFGHJKMNPQRSTVWXYZ23456789'[randomInt(30)]).join('');
  const ec = createECDH('prime256v1'); ec.generateKeys();
  s = { firstPasswords: { admin: code(), ground: code(), first: code() }, sessionKey: randomBytes(32).toString('hex'),
    vapidPublic: s.vapidPublic || ec.getPublicKey('base64url'), vapidPrivate: s.vapidPrivate || Buffer.from(ec.getPrivateKey('hex').padStart(64, '0'), 'hex').toString('base64url') };
  writeFileSync('.secrets.json', JSON.stringify(s, null, 2), { mode: 0o600 });
}
const host = get('iot', 'describe-endpoint', '--endpoint-type', 'iot:Data-ATS').endpointAddress;

mkdirSync('build', { recursive: true });
// parameters go through a file so the secrets are not on the command line
writeFileSync('build/params.json', JSON.stringify({ Parameters: { Site: SITE, IotEndpoint: host, SessionKey: s.sessionKey, VapidPublic: s.vapidPublic, VapidPrivate: s.vapidPrivate } }), { mode: 0o600 });
try {
  execFileSync('aws', ['cloudformation', 'deploy', '--template-file', 'template.yaml', '--stack-name', STACK, '--capabilities', 'CAPABILITY_IAM', '--no-fail-on-empty-changeset',
    '--parameter-overrides', 'file://build/params.json', '--tags', 'Project=asanseer-guard', '--profile', profile, '--region', region], { stdio: 'inherit' });
} finally { rmSync('build/params.json'); }

rmSync('build/code.zip', { force: true });
const tar = process.platform === 'win32' ? 'C:/Windows/System32/tar.exe' : 'bsdtar';     // both can write zip files
execFileSync(tar, ['-a', '-cf', 'build/code.zip', '-C', 'src', 'index.mjs', 'core.mjs', 'app']);
aws('lambda', 'update-function-code', '--function-name', STACK, '--zip-file', 'fileb://build/code.zip');
aws('lambda', 'wait', 'function-updated-v2', '--function-name', STACK);

const out = Object.fromEntries(get('cloudformation', 'describe-stacks', '--stack-name', STACK).Stacks[0].Outputs.map(o => [o.OutputKey, o.OutputValue]));
// first run only: make the three accounts; later runs keep whatever people changed in the app
const have = get('dynamodb', 'query', '--table-name', out.Table, '--key-condition-expression', 'pk = :p AND begins_with(sk, :u)', '--expression-attribute-values', JSON.stringify({ ':p': { S: SITE }, ':u': { S: 'user#' } })).Items.map(i => i.id.S);
for (const [id, name, pw] of [['admin', 'House admin', s.firstPasswords.admin], ['0', 'Ground floor', s.firstPasswords.ground], ['1', 'First floor', s.firstPasswords.first]]) {
  if (have.includes(id)) continue;
  const u = withPassword({ id, name, phone: '' }, pw);
  aws('dynamodb', 'put-item', '--table-name', out.Table, '--item', JSON.stringify({ pk: { S: SITE }, sk: { S: `user#${id}` }, id: { S: id }, name: { S: name }, phone: { S: '' }, salt: { S: u.salt }, hash: { S: u.hash }, ver: { N: '1' } }));
}
if (!existsSync('../esp32_main/aws_certs.h')) {
  const ca = await (await fetch('https://www.amazontrust.com/repository/AmazonRootCA1.pem')).text();
  if (!ca.includes('BEGIN CERTIFICATE')) throw 'could not download the Amazon root certificate';
  const c = get('iot', 'create-keys-and-certificate', '--set-as-active');
  const pem = x => `R"PEM(${x.trim()}\n)PEM"`;
  writeFileSync('../esp32_main/aws_certs.h', `#pragma once\n// Made by aws/deploy.mjs. Private: never share or commit.\nconst char* AWS_HOST = "${host}";\nconst char* SITE = "${SITE}";\n` +
    `const char AWS_CA[] = ${pem(ca)};\nconst char AWS_CERT[] = ${pem(c.certificatePem)};\nconst char AWS_KEY[] = ${pem(c.keyPair.PrivateKey)};\n`, { mode: 0o600 });
  aws('iot', 'attach-policy', '--policy-name', out.Policy, '--target', c.certificateArn);
  aws('iot', 'attach-thing-principal', '--thing-name', SITE, '--principal', c.certificateArn);
}
console.log('\nApp:', out.Url, '\nFirst passwords: aws/.secrets.json\nDevice certificate: esp32_main/aws_certs.h');
