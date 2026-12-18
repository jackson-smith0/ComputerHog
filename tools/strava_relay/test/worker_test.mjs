// Runs the Worker's fetch handler against fake Strava and Ride with GPS servers. node --test tools/strava_relay/test/worker_test.mjs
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

// Ride with GPS
const RW_SECRET = 'rw-secret-value';
const rwEnv = {
  ALLOWED_ORIGIN: ORIGIN,
  RWGPS_CLIENT_ID: 'rw1',
  RWGPS_CLIENT_SECRET: RW_SECRET,
  RWGPS_API_KEY: 'key1',
  RWGPS_REDIRECT_URI: 'https://rider.github.io/ComputerHog/',
  RWGPS_BASE: 'https://rwgps.test',
};

async function rwJson(res) {
  const text = await res.text();
  assert.ok(!text.includes(RW_SECRET), 'secret leaked in a response');
  return JSON.parse(text);
}

test('rwgps config gives the client id and redirect address', async () => {
  const res = await worker.fetch(req('/rwgps/config'), rwEnv);
  assert.equal(res.status, 200);
  assert.deepEqual(await rwJson(res), { client_id: 'rw1', redirect_uri: 'https://rider.github.io/ComputerHog/' });
});

test('a relay without Ride with GPS says so, and one without Strava says so', async () => {
  const res = await worker.fetch(req('/rwgps/config'), env);
  assert.equal(res.status, 404);
  assert.match((await json(res)).error, /not set up for Ride with GPS/);
  const s = await worker.fetch(req('/config'), rwEnv);
  assert.equal(s.status, 404);
  assert.match((await rwJson(s)).error, /not set up for Strava/);
});

test('rwgps token swap sends the secret and redirect address as JSON', async () => {
  answer = () => Response.json({ access_token: 'T', token_type: 'Bearer', scope: 'user', created_at: 1, user_id: 42 });
  const res = await worker.fetch(req('/rwgps/token', { method: 'POST', body: { code: 'G' } }), rwEnv);
  assert.equal(res.status, 200);
  assert.deepEqual(await rwJson(res), { access_token: 'T', user_id: 42 });
  assert.equal(calls[0].url, 'https://rwgps.test/oauth/token.json');
  assert.equal(calls[0].method, 'POST');
  assert.equal(calls[0].headers.get('x-rwgps-api-key'), 'key1');
  assert.deepEqual(JSON.parse(calls[0].body), {
    grant_type: 'authorization_code', code: 'G', client_id: 'rw1', client_secret: RW_SECRET,
    redirect_uri: 'https://rider.github.io/ComputerHog/',
  });
});

test('rwgps token: a refused app is a relay fault, a refused code passes on', async () => {
  answer = () => Response.json({ error: 'invalid_client' }, { status: 401 });
  const res = await worker.fetch(req('/rwgps/token', { method: 'POST', body: { code: 'G' } }), rwEnv);
  assert.equal(res.status, 502);
  assert.match((await rwJson(res)).error, /RWGPS_CLIENT_SECRET/);
  answer = () => Response.json({ error: 'invalid_grant', error_description: 'The code expired.' }, { status: 400 });
  const bad = await worker.fetch(req('/rwgps/token', { method: 'POST', body: { code: 'G' } }), rwEnv);
  assert.equal(bad.status, 400);
  assert.equal((await rwJson(bad)).error, 'The code expired.');
  const none = await worker.fetch(req('/rwgps/token', { method: 'POST', body: {} }), rwEnv);
  assert.equal(none.status, 400);
});

test('rwgps reads pass through with the token, the api key and only known query keys', async () => {
  answer = () => Response.json({ routes: [{ id: 5, name: 'Loop' }], meta: { pagination: { next_page_url: null } } });
  const res = await worker.fetch(req('/rwgps/api/routes.json?page=2&page_size=50&evil=1', { headers: { Authorization: 'Bearer T' } }), rwEnv);
  assert.equal(res.status, 200);
  assert.equal(res.headers.get('Access-Control-Allow-Origin'), ORIGIN);
  assert.equal((await rwJson(res)).routes[0].name, 'Loop');
  assert.equal(calls[0].url, 'https://rwgps.test/api/v1/routes.json?page=2&page_size=50');
  assert.equal(calls[0].headers.get('Authorization'), 'Bearer T');
  assert.equal(calls[0].headers.get('x-rwgps-api-key'), 'key1');
});

test('rwgps tcx download keeps the file and privacy code', async () => {
  answer = () => new Response('<TrainingCenterDatabase/>', { headers: { 'Content-Type': 'text/xml' } });
  const res = await worker.fetch(req('/rwgps/api/routes/123.tcx?privacy_code=abc', { headers: { Authorization: 'Bearer T' } }), rwEnv);
  assert.equal(res.status, 200);
  assert.equal(await res.text(), '<TrainingCenterDatabase/>');
  assert.equal(calls[0].url, 'https://rwgps.test/api/v1/routes/123.tcx?privacy_code=abc');
});

test('rwgps route outline passes through', async () => {
  answer = () => Response.json({ polyline: { data: 'abc' } });
  const res = await worker.fetch(req('/rwgps/api/routes/12/polyline.json', { headers: { Authorization: 'Bearer T' } }), rwEnv);
  assert.equal(res.status, 200);
  assert.equal(calls[0].url, 'https://rwgps.test/api/v1/routes/12/polyline.json');
});

test('rwgps refuses other paths, writes and missing tokens', async () => {
  for (const p of ['/rwgps/api/routes/1.json/../../users', '/rwgps/api/trips.json', '/rwgps/api/routes/abc.tcx', '/rwgps/api/routes/1.gpx']) {
    const res = await worker.fetch(req(p, { headers: { Authorization: 'Bearer T' } }), rwEnv);
    assert.equal(res.status, 404, p);
  }
  const del = await worker.fetch(req('/rwgps/api/routes/1.json', { method: 'POST', headers: { Authorization: 'Bearer T' } }), rwEnv);
  assert.equal(del.status, 404);
  const anon = await worker.fetch(req('/rwgps/api/routes.json'), rwEnv);
  assert.equal(anon.status, 401);
  assert.equal(calls.length, 0);
});

test('rwgps signed out and missing route errors read well', async () => {
  answer = () => new Response('', { status: 401 });
  const out = await worker.fetch(req('/rwgps/api/users/current.json', { headers: { Authorization: 'Bearer T' } }), rwEnv);
  assert.equal(out.status, 401);
  assert.match((await rwJson(out)).error, /signed you out/);
  answer = () => new Response('', { status: 404 });
  const gone = await worker.fetch(req('/rwgps/api/routes/9.json', { headers: { Authorization: 'Bearer T' } }), rwEnv);
  assert.equal(gone.status, 404);
});

test('rwgps revoke sends the secret and always answers', async () => {
  answer = () => { throw new Error('offline'); };
  const res = await worker.fetch(req('/rwgps/revoke', { method: 'POST', body: { token: 'T' } }), rwEnv);
  assert.equal(res.status, 200);
  assert.equal(calls[0].url, 'https://rwgps.test/oauth/revoke.json');
  assert.equal(JSON.parse(calls[0].body).client_secret, RW_SECRET);
});

test('a request from another site is refused before Ride with GPS is touched', async () => {
  const res = await worker.fetch(req('/rwgps/config', { origin: 'https://evil.example' }), rwEnv);
  assert.equal(res.status, 403);
});

test('the bike computer signs in with email and password: the api key goes along, the password no further', async () => {
  answer = () => Response.json({ auth_token: { auth_token: 'AT9', user: { id: 7, name: 'Jackson' } } }, { status: 201 });
  const res = await worker.fetch(req('/rwgps/login', { method: 'POST', origin: null, body: { email: 'j@x.test', password: 'pw' } }), rwEnv);
  assert.equal(res.status, 200);
  assert.equal(res.headers.get('Access-Control-Allow-Origin'), null);
  const b = await rwJson(res);
  assert.deepEqual(b, { token: 'AT9', user_id: 7, user_name: 'Jackson' });
  assert.equal(calls[0].url, 'https://rwgps.test/api/v1/auth_tokens.json');
  assert.equal(calls[0].headers.get('x-rwgps-api-key'), 'key1');
  assert.deepEqual(JSON.parse(calls[0].body), { user: { email: 'j@x.test', password: 'pw' } });
  assert.ok(!JSON.stringify(b).includes('pw'));
});

test('a wrong password reads well, and missing fields do not call Ride with GPS', async () => {
  answer = () => Response.json({ error: 'nope' }, { status: 401 });
  const res = await worker.fetch(req('/rwgps/login', { method: 'POST', origin: null, body: { email: 'j@x.test', password: 'bad' } }), rwEnv);
  assert.equal(res.status, 401);
  assert.match((await rwJson(res)).error, /did not accept/);
  calls = [];
  const none = await worker.fetch(req('/rwgps/login', { method: 'POST', origin: null, body: { email: 'j@x.test' } }), rwEnv);
  assert.equal(none.status, 400);
  assert.equal(calls.length, 0);
});

test('the bike computer reads with its own token, or the phone page token handed to it', async () => {
  answer = () => Response.json({ collection: { routes: [] } });
  const own = await worker.fetch(req('/rwgps/api/collections/pinned.json', { origin: null, headers: { Authorization: 'Token AT9' } }), rwEnv);
  assert.equal(own.status, 200);
  assert.equal(calls[0].headers.get('x-rwgps-auth-token'), 'AT9');
  assert.equal(calls[0].headers.get('Authorization'), null);
  assert.equal(calls[0].headers.get('x-rwgps-api-key'), 'key1');
  const oauth = await worker.fetch(req('/rwgps/api/collections/pinned.json', { origin: null, headers: { Authorization: 'Bearer T' } }), rwEnv);
  assert.equal(oauth.status, 200);
  assert.equal(calls[1].headers.get('Authorization'), 'Bearer T');
});

test('without an Origin only sign-in and reads are open: no token swap, no config, no Strava', async () => {
  for (const [p, method] of [['/rwgps/config', 'GET'], ['/rwgps/token', 'POST'], ['/rwgps/revoke', 'POST'], ['/config', 'GET'], ['/upload', 'POST']]) {
    const res = await worker.fetch(req(p, { method, origin: null, body: method === 'POST' ? {} : undefined }), { ...rwEnv, ...env });
    assert.equal(res.status, 403, p);
  }
  assert.equal(calls.length, 0);
});
