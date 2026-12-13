// Runs the Worker's fetch handler against a fake Strava. node --test tools/strava_relay/test/worker_test.mjs
import { test, beforeEach } from 'node:test';
import assert from 'node:assert/strict';
import worker from '../worker.js';

const ORIGIN = 'https://rider.github.io';
const SECRET = 'very-secret-value';
const env = {
  STRAVA_CLIENT_ID: '12345',
  STRAVA_CLIENT_SECRET: SECRET,
  ALLOWED_ORIGIN: ORIGIN,
  STRAVA_BASE: 'https://strava.test',
};

let calls;
let answer;
beforeEach(() => {
  calls = [];
  answer = () => Response.json({});
  globalThis.fetch = async (url, init = {}) => {
    const body = init.body instanceof FormData || init.body == null ? init.body : await new Response(init.body).text();
    calls.push({ url: String(url), method: init.method || 'GET', headers: new Headers(init.headers), body });
    return answer(String(url), init);
  };
});

function req(path, { method = 'GET', origin = ORIGIN, body, headers = {} } = {}) {
  const h = new Headers(headers);
  if (origin) h.set('Origin', origin);
  if (body && !(body instanceof FormData) && typeof body !== 'string') {
    h.set('Content-Type', 'application/json');
    body = JSON.stringify(body);
  }
  return new Request('https://relay.test' + path, { method, headers: h, body });
}

async function json(res) {
  const text = await res.text();
  assert.ok(!text.includes(SECRET), 'secret leaked in a response');
  return JSON.parse(text);
}

test('config gives the client id', async () => {
  const res = await worker.fetch(req('/config'), env);
  assert.equal(res.status, 200);
  assert.equal(res.headers.get('Access-Control-Allow-Origin'), ORIGIN);
  assert.deepEqual(await json(res), { client_id: '12345' });
});

test('token swap sends the secret to Strava and returns tokens', async () => {
  answer = () => Response.json({ access_token: 'A', refresh_token: 'R', expires_at: 1900000000, athlete: { id: 77, firstname: 'X' } });
  const res = await worker.fetch(req('/token', { method: 'POST', body: { code: 'C0DE' } }), env);
  assert.equal(res.status, 200);
  assert.deepEqual(await json(res), { access_token: 'A', refresh_token: 'R', expires_at: 1900000000, athlete_id: 77 });
  assert.equal(calls.length, 1);
  assert.equal(calls[0].url, 'https://strava.test/oauth/token');
  assert.equal(calls[0].method, 'POST');
  assert.equal(calls[0].headers.get('Content-Type'), 'application/x-www-form-urlencoded');
  const sent = Object.fromEntries(new URLSearchParams(calls[0].body));
  assert.deepEqual(sent, { client_id: '12345', client_secret: SECRET, code: 'C0DE', grant_type: 'authorization_code' });
});

test('refresh', async () => {
  answer = () => Response.json({ access_token: 'A2', refresh_token: 'R2', expires_at: 1900003600 });
  const res = await worker.fetch(req('/refresh', { method: 'POST', body: { refresh_token: 'R' } }), env);
  assert.equal(res.status, 200);
  assert.deepEqual(await json(res), { access_token: 'A2', refresh_token: 'R2', expires_at: 1900003600, athlete_id: null });
  assert.deepEqual(Object.fromEntries(new URLSearchParams(calls[0].body)), { client_id: '12345', client_secret: SECRET, refresh_token: 'R', grant_type: 'refresh_token' });
});

test('a refused app (wrong secret) is a relay fault, not a refused refresh token', async () => {
  answer = () => Response.json({ message: 'Authorization Error', errors: [{ resource: 'Application', field: 'client_secret', code: 'invalid' }] }, { status: 401 });
  const res = await worker.fetch(req('/refresh', { method: 'POST', body: { refresh_token: 'R' } }), env);
  assert.equal(res.status, 502);
  assert.match((await json(res)).error, /STRAVA_CLIENT_SECRET/);
  answer = () => Response.json({ message: 'Bad Request', errors: [{ resource: 'RefreshToken', field: 'refresh_token', code: 'invalid' }] }, { status: 400 });
  const bad = await worker.fetch(req('/refresh', { method: 'POST', body: { refresh_token: 'R' } }), env);
  assert.equal(bad.status, 400);
});

test('missing code or refresh token is a 400 and Strava is not called', async () => {
  for (const path of ['/token', '/refresh']) {
    const res = await worker.fetch(req(path, { method: 'POST', body: {} }), env);
    assert.equal(res.status, 400);
    assert.ok((await json(res)).error);
  }
  assert.equal(calls.length, 0);
});

test('upload passes the file and bearer through', async () => {
  answer = () => Response.json({ id: 999, status: 'Your activity is still being processed.', error: null }, { status: 201 });
  const form = new FormData();
  form.append('data_type', 'fit.gz');
  form.append('file', new Blob([new Uint8Array([1, 2, 3])]), 'ride.fit.gz');
  const res = await worker.fetch(req('/upload', { method: 'POST', body: form, headers: { Authorization: 'Bearer A' } }), env);
  assert.equal(res.status, 201);
  assert.equal((await json(res)).id, 999);
  assert.equal(calls[0].url, 'https://strava.test/api/v3/uploads');
  assert.equal(calls[0].headers.get('Authorization'), 'Bearer A');
  assert.ok(calls[0].body instanceof FormData);
  const file = calls[0].body.get('file');
  assert.deepEqual([...new Uint8Array(await file.arrayBuffer())], [1, 2, 3]);
  assert.equal(calls[0].body.get('data_type'), 'fit.gz');
});

test('upload status passes through', async () => {
  answer = () => Response.json({ id: 999, activity_id: 555, error: null });
  const res = await worker.fetch(req('/upload/999', { headers: { Authorization: 'Bearer A' } }), env);
  assert.equal(res.status, 200);
  assert.equal((await json(res)).activity_id, 555);
  assert.equal(calls[0].url, 'https://strava.test/api/v3/uploads/999');
  assert.equal(calls[0].headers.get('Authorization'), 'Bearer A');
});

test('upload without a bearer token is a 401 and Strava is not called', async () => {
  const res = await worker.fetch(req('/upload/999'), env);
  assert.equal(res.status, 401);
  assert.equal(calls.length, 0);
});

test('another origin gets 403', async () => {
  for (const origin of ['https://evil.example', null]) {
    const res = await worker.fetch(req('/config', { origin }), env);
    assert.equal(res.status, 403);
    assert.equal(res.headers.get('Access-Control-Allow-Origin'), null);
  }
});

test('several allowed origins, for trying the page locally', async () => {
  const two = { ...env, ALLOWED_ORIGIN: ORIGIN + ', http://localhost:8000' };
  const res = await worker.fetch(req('/config', { origin: 'http://localhost:8000' }), two);
  assert.equal(res.status, 200);
  assert.equal(res.headers.get('Access-Control-Allow-Origin'), 'http://localhost:8000');
});

test('preflight answers', async () => {
  const res = await worker.fetch(req('/upload', { method: 'OPTIONS', headers: { 'Access-Control-Request-Method': 'POST' } }), env);
  assert.equal(res.status, 204);
  assert.equal(res.headers.get('Access-Control-Allow-Origin'), ORIGIN);
  assert.match(res.headers.get('Access-Control-Allow-Headers'), /Authorization/i);
  assert.match(res.headers.get('Access-Control-Allow-Methods'), /POST/);
});

test('a Strava 401 comes back readable with its status', async () => {
  answer = () => Response.json({ message: 'Authorization Error', errors: [{ resource: 'Athlete', field: 'access_token', code: 'invalid' }] }, { status: 401 });
  const res = await worker.fetch(req('/upload/1', { headers: { Authorization: 'Bearer old' } }), env);
  assert.equal(res.status, 401);
  const body = await json(res);
  assert.equal(body.status, 401);
  assert.match(body.error, /Authorization Error/);
});

test('a failed token swap does not echo the request', async () => {
  answer = () => Response.json({ message: 'Bad Request', errors: [{ field: 'code', code: 'invalid' }] }, { status: 400 });
  const res = await worker.fetch(req('/token', { method: 'POST', body: { code: 'bad' } }), env);
  assert.equal(res.status, 400);
  assert.match((await json(res)).error, /Bad Request/);
});

test('Strava unreachable is a 502', async () => {
  globalThis.fetch = async () => { throw new TypeError('network down'); };
  const res = await worker.fetch(req('/token', { method: 'POST', body: { code: 'C' } }), env);
  assert.equal(res.status, 502);
  assert.ok((await json(res)).error);
});

test('unknown path is 404', async () => {
  const res = await worker.fetch(req('/nope'), env);
  assert.equal(res.status, 404);
});

test('upload refuses what is not a ride form, with CORS headers, before calling Strava', async () => {
  const auth = { Authorization: 'Bearer A' };
  const cases = [
    ['plain text', req('/upload', { method: 'POST', body: 'hello', headers: { ...auth, 'Content-Type': 'text/plain' } }), 415],
    ['multipart that does not parse', req('/upload', { method: 'POST', body: 'garbage', headers: { ...auth, 'Content-Type': 'multipart/form-data; boundary=x' } }), 400],
    ['a form without a file', (() => { const f = new FormData(); f.append('data_type', 'fit.gz'); return req('/upload', { method: 'POST', body: f, headers: auth }); })(), 400],
    ['too large', (() => { const f = new FormData(); f.append('file', new Blob([new Uint8Array(8 * 1024 * 1024 + 1)]), 'big.fit.gz'); return req('/upload', { method: 'POST', body: f, headers: auth }); })(), 413],
  ];
  for (const [what, request, status] of cases) {
    const res = await worker.fetch(request, env);
    assert.equal(res.status, status, what);
    assert.equal(res.headers.get('Access-Control-Allow-Origin'), ORIGIN, what + ': CORS header');
    assert.ok((await json(res)).error, what + ': error text');
  }
  assert.equal(calls.length, 0);
});
