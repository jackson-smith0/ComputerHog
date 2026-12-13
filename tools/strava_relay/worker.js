// ComputerHog Strava relay: a Cloudflare Worker that holds your Strava app's client secret.
// The phone page cannot swap Strava's login code for tokens itself (Strava refuses that from a
// browser), so it asks this Worker. Uploads pass through it too. It stores nothing.
//
// Settings (wrangler.toml and `wrangler secret put`):
//   STRAVA_CLIENT_ID      your Strava API application's Client ID
//   STRAVA_CLIENT_SECRET  its Client Secret (a Worker secret, never in a file)
//   ALLOWED_ORIGIN        the phone page's origin, e.g. https://you.github.io (comma-separated for more)
//   STRAVA_BASE           optional, for tests; defaults to https://www.strava.com

const DEFAULT_BASE = 'https://www.strava.com';
// A gzipped ride is far smaller: the device keeps rides of at most 4 MiB before compression.
const MAX_UPLOAD_BYTES = 8 * 1024 * 1024;

function allowedOrigin(request, env) {
  const origin = request.headers.get('Origin');
  if (!origin) return null;
  const allowed = String(env.ALLOWED_ORIGIN || '').split(',').map((s) => s.trim()).filter(Boolean);
  return allowed.includes(origin) ? origin : null;
}

function cors(origin) {
  return {
    'Access-Control-Allow-Origin': origin,
    'Access-Control-Allow-Methods': 'GET, POST, OPTIONS',
    'Access-Control-Allow-Headers': 'Authorization, Content-Type',
    'Access-Control-Max-Age': '86400',
    Vary: 'Origin',
  };
}

function reply(origin, body, status = 200) {
  return new Response(JSON.stringify(body), {
    status,
    headers: { 'Content-Type': 'application/json', ...cors(origin) },
  });
}

// Strava's error text: "message" plus the first field error, without anything we sent.
function stravaError(body, status) {
  let text = typeof body?.message === 'string' ? body.message : `Strava answered ${status}`;
  const e = Array.isArray(body?.errors) ? body.errors[0] : null;
  if (e && (e.field || e.code)) text += ` (${[e.resource, e.field, e.code].filter(Boolean).join(' ')})`;
  return text;
}

async function callStrava(origin, url, init) {
  let res;
  try {
    res = await fetch(url, init);
  } catch {
    return { error: reply(origin, { error: 'Could not reach Strava. Try again.', status: 502 }, 502) };
  }
  let body = null;
  try {
    body = await res.json();
  } catch {
    body = null;
  }
  if (!res.ok) return { error: reply(origin, { error: stravaError(body, res.status), status: res.status }, res.status) };
  return { res, body };
}

async function tokens(origin, env, grant) {
  const base = env.STRAVA_BASE || DEFAULT_BASE;
  const r = await callStrava(origin, `${base}/oauth/token`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
    body: new URLSearchParams({ client_id: env.STRAVA_CLIENT_ID, client_secret: env.STRAVA_CLIENT_SECRET, ...grant }).toString(),
  });
  // Strava answers 401 when it refuses the app itself (a wrong client ID or secret) and 400 when
  // it refuses the code or refresh token. Passing a 401 on would make the page drop a refresh
  // token that is still good, so it is sent as a relay fault instead.
  if (r.error && r.error.status === 401) {
    return reply(origin, { error: 'Strava refused the relay\'s app settings. Check STRAVA_CLIENT_ID and STRAVA_CLIENT_SECRET.', status: 502 }, 502);
  }
  if (r.error) return r.error;
  const b = r.body || {};
  return reply(origin, {
    access_token: b.access_token,
    refresh_token: b.refresh_token,
    expires_at: b.expires_at,
    athlete_id: b.athlete?.id ?? null,
  });
}

// The upload form, checked before anything goes to Strava: multipart, not too large, with a file.
async function readUpload(request) {
  const type = request.headers.get('Content-Type') || '';
  if (!/^multipart\/form-data;/i.test(type)) return { error: 'Send the ride as multipart/form-data.', status: 415 };
  const declared = Number(request.headers.get('Content-Length'));
  if (declared > MAX_UPLOAD_BYTES) return { error: 'The ride is too large to upload.', status: 413 };
  let bytes;
  try {
    bytes = await request.arrayBuffer();
  } catch {
    return { error: 'The upload was cut off. Try again.', status: 400 };
  }
  if (bytes.byteLength > MAX_UPLOAD_BYTES) return { error: 'The ride is too large to upload.', status: 413 };
  let body;
  try {
    body = await new Response(bytes, { headers: { 'Content-Type': type } }).formData();
  } catch {
    return { error: 'The upload is not a valid form.', status: 400 };
  }
  if (!(body.get('file') instanceof Blob)) return { error: 'The upload has no file.', status: 400 };
  return { body };
}

async function readJson(request) {
  try {
    return await request.json();
  } catch {
    return {};
  }
}

export default {
  async fetch(request, env) {
    const origin = allowedOrigin(request, env);
    if (!origin) return new Response('Forbidden', { status: 403 });
    if (request.method === 'OPTIONS') return new Response(null, { status: 204, headers: cors(origin) });

    const url = new URL(request.url);
    const base = env.STRAVA_BASE || DEFAULT_BASE;
    const path = url.pathname.replace(/\/+$/, '');

    if (request.method === 'GET' && path === '/config') {
      return reply(origin, { client_id: env.STRAVA_CLIENT_ID });
    }
    if (request.method === 'POST' && path === '/token') {
      const { code } = await readJson(request);
      if (!code) return reply(origin, { error: 'No Strava code was sent.', status: 400 }, 400);
      return tokens(origin, env, { code: String(code), grant_type: 'authorization_code' });
    }
    if (request.method === 'POST' && path === '/refresh') {
      const { refresh_token: refresh } = await readJson(request);
      if (!refresh) return reply(origin, { error: 'No refresh token was sent.', status: 400 }, 400);
      return tokens(origin, env, { refresh_token: String(refresh), grant_type: 'refresh_token' });
    }

    const auth = request.headers.get('Authorization');
    const upload = path === '/upload' && request.method === 'POST';
    const status = request.method === 'GET' && /^\/upload\/\d+$/.test(path);
    if (upload || status) {
      if (!auth || !/^Bearer \S+$/.test(auth)) {
        return reply(origin, { error: 'Not connected to Strava.', status: 401 }, 401);
      }
      const init = { method: request.method, headers: { Authorization: auth } };
      if (upload) {
        const form = await readUpload(request);
        if (form.error) return reply(origin, { error: form.error, status: form.status }, form.status);
        init.body = form.body;
      }
      const target = upload ? `${base}/api/v3/uploads` : `${base}/api/v3/uploads/${path.split('/')[2]}`;
      const r = await callStrava(origin, target, init);
      if (r.error) return r.error;
      return reply(origin, r.body, r.res.status);
    }
    return reply(origin, { error: 'Not found', status: 404 }, 404);
  },
};
