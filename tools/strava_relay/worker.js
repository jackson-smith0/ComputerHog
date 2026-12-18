// ComputerHog relay: a Cloudflare Worker that holds your Strava and Ride with GPS app secrets.
// The phone page cannot swap a login code for a token itself (that needs the app's secret, which
// must not sit in a web page), so it asks this Worker. Strava uploads and Ride with GPS route
// reads pass through it too. It stores nothing. Either service can be left unset.
//
// The bike computer itself also uses it to sync Ride with GPS routes over Wi-Fi: it sends no
// Origin (it is not a browser) and may only sign in (/rwgps/login) and read (/rwgps/api/...).
//
// Settings (wrangler.toml and `wrangler secret put`):
//   ALLOWED_ORIGIN        the phone page's origin, e.g. https://you.github.io (comma-separated for more)
//   STRAVA_CLIENT_ID      your Strava API application's Client ID
//   STRAVA_CLIENT_SECRET  its Client Secret (a Worker secret, never in a file)
//   RWGPS_CLIENT_ID       your Ride with GPS API client's Client ID
//   RWGPS_CLIENT_SECRET   its Client Secret (a Worker secret, never in a file)
//   RWGPS_API_KEY         its API key, sent with every Ride with GPS request
//   RWGPS_REDIRECT_URI    the Redirect URI set on the API client (the phone page's address)
//   STRAVA_BASE, RWGPS_BASE  optional, for tests

const DEFAULT_BASE = 'https://www.strava.com';
const RWGPS_BASE = 'https://ridewithgps.com';
// The Ride with GPS reads the page may make, and nothing else: the signed-in user, their routes,
// their pinned collection, one route's details, its outline and its TCX file (which keeps the
// cue sheet).
const RWGPS_READS = [
  /^users\/current\.json$/,
  /^routes\.json$/,
  /^collections\/pinned\.json$/,
  /^routes\/\d+\.(json|tcx)$/,
  /^routes\/\d+\/polyline\.json$/,
];
const RWGPS_QUERY = new Set(['page', 'page_size', 'name', 'privacy_code']);
// A gzipped ride is far smaller: the device keeps rides of at most 4 MiB before compression.
const MAX_UPLOAD_BYTES = 8 * 1024 * 1024;

function allowedOrigin(request, env) {
  const origin = request.headers.get('Origin');
  if (!origin) return null;
  const allowed = String(env.ALLOWED_ORIGIN || '').split(',').map((s) => s.trim()).filter(Boolean);
  return allowed.includes(origin) ? origin : null;
}

// The bike computer's requests carry no Origin: they may sign in and read Ride with GPS, and
// get no CORS headers (a browser page always sends an Origin, so this opens nothing to pages).
function deviceAllowed(request, path) {
  return !request.headers.get('Origin') && (path === '/rwgps/login' || path.startsWith('/rwgps/api/'));
}

function cors(origin) {
  if (!origin) return {};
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

function rwgpsHeaders(env, extra = {}) {
  const h = { Accept: 'application/json', ...extra };
  if (env.RWGPS_API_KEY) h['x-rwgps-api-key'] = env.RWGPS_API_KEY;
  return h;
}

async function rwgpsToken(origin, env, code) {
  const base = env.RWGPS_BASE || RWGPS_BASE;
  let res;
  try {
    res = await fetch(`${base}/oauth/token.json`, {
      method: 'POST',
      headers: rwgpsHeaders(env, { 'Content-Type': 'application/json' }),
      body: JSON.stringify({
        grant_type: 'authorization_code',
        code,
        client_id: env.RWGPS_CLIENT_ID,
        client_secret: env.RWGPS_CLIENT_SECRET,
        redirect_uri: env.RWGPS_REDIRECT_URI,
      }),
    });
  } catch {
    return reply(origin, { error: 'Could not reach Ride with GPS. Try again.', status: 502 }, 502);
  }
  let b = null;
  try {
    b = await res.json();
  } catch {
    b = null;
  }
  if (res.status === 401) {
    return reply(origin, { error: 'Ride with GPS refused the relay\'s app settings. Check RWGPS_CLIENT_ID and RWGPS_CLIENT_SECRET.', status: 502 }, 502);
  }
  if (!res.ok || !b?.access_token) {
    const why = typeof b?.error_description === 'string' ? b.error_description : `Ride with GPS answered ${res.status}`;
    const status = res.ok ? 502 : res.status;
    return reply(origin, { error: why, status }, status);
  }
  return reply(origin, { access_token: b.access_token, user_id: b.user_id ?? null });
}

// Email and password sign-in for the bike computer, which has no browser for OAuth. Ride with
// GPS answers with a token for the API key's client; the password goes no further.
async function rwgpsLogin(origin, env, email, password) {
  const base = env.RWGPS_BASE || RWGPS_BASE;
  let res;
  try {
    res = await fetch(`${base}/api/v1/auth_tokens.json`, {
      method: 'POST',
      headers: rwgpsHeaders(env, { 'Content-Type': 'application/json' }),
      body: JSON.stringify({ user: { email, password } }),
    });
  } catch {
    return reply(origin, { error: 'Could not reach Ride with GPS. Try again.', status: 502 }, 502);
  }
  let b = null;
  try {
    b = await res.json();
  } catch {
    b = null;
  }
  const t = b?.auth_token;
  if (res.status === 401 || res.status === 403 || res.status === 422) {
    return reply(origin, { error: 'Ride with GPS did not accept that email and password.', status: 401 }, 401);
  }
  if (!res.ok || !t?.auth_token) {
    return reply(origin, { error: `Ride with GPS answered ${res.status}`, status: 502 }, 502);
  }
  return reply(origin, { token: t.auth_token, user_id: t.user?.id ?? null, user_name: t.user?.name ?? '' });
}

async function rwgpsRevoke(origin, env, token) {
  const base = env.RWGPS_BASE || RWGPS_BASE;
  try {
    await fetch(`${base}/oauth/revoke.json`, {
      method: 'POST',
      headers: rwgpsHeaders(env, { 'Content-Type': 'application/json' }),
      body: JSON.stringify({ client_id: env.RWGPS_CLIENT_ID, client_secret: env.RWGPS_CLIENT_SECRET, token }),
    });
  } catch {
    // Signing out on the phone goes ahead anyway; the token can also be removed on ridewithgps.com.
  }
  return reply(origin, {});
}

// One allowed read, passed through with the rider's token. JSON and TCX come back as they are.
async function rwgpsRead(origin, env, sub, params, auth) {
  if (!RWGPS_READS.some((re) => re.test(sub))) return reply(origin, { error: 'Not found', status: 404 }, 404);
  // "Bearer <OAuth token>" from the phone page (or handed to the bike computer), or
  // "Token <auth token>" from the bike computer's own email sign-in.
  const m = /^(Bearer|Token) (\S+)$/.exec(auth || '');
  if (!m) return reply(origin, { error: 'Not connected to Ride with GPS.', status: 401 }, 401);
  const who = m[1] === 'Bearer' ? { Authorization: auth } : { 'x-rwgps-auth-token': m[2] };
  const q = new URLSearchParams();
  for (const [k, v] of params) if (RWGPS_QUERY.has(k)) q.append(k, v);
  const base = env.RWGPS_BASE || RWGPS_BASE;
  const target = `${base}/api/v1/${sub}${q.size ? `?${q}` : ''}`;
  let res;
  try {
    res = await fetch(target, { headers: rwgpsHeaders(env, who) });
  } catch {
    return reply(origin, { error: 'Could not reach Ride with GPS. Try again.', status: 502 }, 502);
  }
  if (!res.ok) {
    const error = res.status === 401 ? 'Ride with GPS signed you out. Connect again.'
      : res.status === 404 ? 'Ride with GPS has no such route, or it is private.'
      : `Ride with GPS answered ${res.status}`;
    return reply(origin, { error, status: res.status }, res.status);
  }
  const type = sub.endsWith('.tcx') ? 'application/vnd.garmin.tcx+xml' : 'application/json';
  return new Response(res.body, { status: 200, headers: { 'Content-Type': type, ...cors(origin) } });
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
    const url = new URL(request.url);
    const base = env.STRAVA_BASE || DEFAULT_BASE;
    const path = url.pathname.replace(/\/+$/, '');
    const origin = allowedOrigin(request, env);
    if (!origin && !deviceAllowed(request, path)) return new Response('Forbidden', { status: 403 });
    if (request.method === 'OPTIONS') return new Response(null, { status: 204, headers: cors(origin) });

    if (path.startsWith('/rwgps/')) {
      if (!env.RWGPS_CLIENT_ID) return reply(origin, { error: 'This relay is not set up for Ride with GPS.', status: 404 }, 404);
      const sub = path.slice('/rwgps/'.length);
      if (request.method === 'GET' && sub === 'config') {
        return reply(origin, { client_id: env.RWGPS_CLIENT_ID, redirect_uri: env.RWGPS_REDIRECT_URI });
      }
      if (request.method === 'POST' && sub === 'token') {
        const { code } = await readJson(request);
        if (!code) return reply(origin, { error: 'No Ride with GPS code was sent.', status: 400 }, 400);
        return rwgpsToken(origin, env, String(code));
      }
      if (request.method === 'POST' && sub === 'login') {
        const { email, password } = await readJson(request);
        if (!email || !password) return reply(origin, { error: 'Enter your Ride with GPS email and password.', status: 400 }, 400);
        return rwgpsLogin(origin, env, String(email), String(password));
      }
      if (request.method === 'POST' && sub === 'revoke') {
        const { token } = await readJson(request);
        if (!token) return reply(origin, { error: 'No token was sent.', status: 400 }, 400);
        return rwgpsRevoke(origin, env, String(token));
      }
      if (request.method === 'GET' && sub.startsWith('api/')) {
        return rwgpsRead(origin, env, sub.slice(4), url.searchParams, request.headers.get('Authorization'));
      }
      return reply(origin, { error: 'Not found', status: 404 }, 404);
    }

    if (!env.STRAVA_CLIENT_ID) return reply(origin, { error: 'This relay is not set up for Strava.', status: 404 }, 404);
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
