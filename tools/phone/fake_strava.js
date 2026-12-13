// A pretend relay and Strava for testing the page: open it with ?fake_strava=<mode>. The relay
// address is https://relay.fake. Modes: 1 (uploads work), duplicate, error, slow (never
// finishes processing), refreshfail (renewing the sign-in is refused), revoke (the first access
// token is refused with 401 though it has not expired), errorthenslow (the first upload fails, the
// rest never finish processing), hang (renewals and uploads never answer), hangupload (uploads
// never answer), relayfault (the relay's own Strava app settings are refused: 502 to renewals).
// ?relaytimeout=N makes the page give up on a relay call after N ms. Each renewal makes a new
// refresh token
// and refuses the old one, as Strava does. ?refreshms=N makes each renewal take N ms. Uploads land in
// window.__fakeUploads (name, unzipped bytes, token) and renewals are counted in
// window.__fakeRefreshes.
(function () {
  'use strict';
  const params = new URLSearchParams(location.search);
  if (!params.has('fake_strava')) return;
  const mode = params.get('fake_strava');
  const RELAY = 'https://relay.fake';
  window.__fakeUploads = [];
  window.__fakeRefreshes = 0;
  window.HogFakeRelay = RELAY;
  window.__hogPollMs = 50;
  window.__hogPollLimitMs = 1500;
  if (params.has('relaytimeout')) window.__hogRelayTimeoutMs = +params.get('relaytimeout');
  // A call that never answers, until the page gives up on it.
  const hang = (init) => new Promise((resolve, reject) => {
    const signal = init && init.signal;
    if (signal) signal.addEventListener('abort', () => reject(new DOMException('aborted', 'AbortError')));
  });
  let nextId = 1;
  const uploads = {};
  const realFetch = window.fetch.bind(window);
  const json = (body, status) => new Response(JSON.stringify(body), { status: status || 200, headers: { 'Content-Type': 'application/json' } });
  const valid = new Set(['A1', 'A2']);
  let refreshToken = null;  // the one refresh token Strava accepts, once one renewal has been made

  // Strava's authorize page answers at once, as if the rider tapped Authorize.
  window.__hogFakeAuthorize = (q) => {
    const back = new URL(q.get('redirect_uri'));
    back.searchParams.set('code', 'FAKECODE');
    back.searchParams.set('state', q.get('state'));
    back.searchParams.set('scope', 'read,activity:write');
    return back.toString();
  };

  window.fetch = async (input, init) => {
    const url = String(input instanceof Request ? input.url : input);
    if (!url.startsWith(RELAY)) return realFetch(input, init);
    await new Promise((r) => setTimeout(r, 5));
    const path = url.slice(RELAY.length);
    const method = (init && init.method) || 'GET';
    const auth = (init && init.headers && (init.headers.Authorization || init.headers.authorization)) || '';
    const token = auth.replace(/^Bearer /, '');
    if (path === '/config') return json({ client_id: '999' });
    if (path === '/token' && method === 'POST') {
      return json({ access_token: 'A1', refresh_token: 'R1', expires_at: Math.floor(Date.now() / 1000) + 21600, athlete_id: 7 });
    }
    if (path === '/refresh' && method === 'POST') {
      window.__fakeRefreshes++;
      if (mode === 'hang') return hang(init);
      if (mode === 'relayfault') return json({ error: 'Strava refused the relay\'s app settings. Check STRAVA_CLIENT_ID and STRAVA_CLIENT_SECRET.', status: 502 }, 502);
      if (params.has('refreshms')) await new Promise((r) => setTimeout(r, +params.get('refreshms')));
      if (mode === 'refreshfail') return json({ error: 'Bad Request (refresh_token invalid)', status: 400 }, 400);
      // Like Strava, each renewal replaces the refresh token: the old one is refused after that.
      const given = JSON.parse(init.body).refresh_token;
      if (refreshToken && given !== refreshToken) return json({ error: 'Bad Request (refresh_token invalid)', status: 400 }, 400);
      refreshToken = 'R' + (window.__fakeRefreshes + 1);
      const access = 'A' + (window.__fakeRefreshes + 1);
      valid.add(access);
      return json({ access_token: access, refresh_token: refreshToken, expires_at: Math.floor(Date.now() / 1000) + 21600 });
    }
    // revoke: Strava ends the first access token early, though its expiry time has not passed.
    if (mode === 'revoke' && token === 'A1') valid.delete('A1');
    if (!valid.has(token)) return json({ error: 'Authorization Error', status: 401 }, 401);
    if (path === '/upload' && method === 'POST' && (mode === 'hang' || mode === 'hangupload')) return hang(init);
    if (path === '/upload' && method === 'POST') {
      const form = init.body;
      const file = form.get('file');
      const raw = new Uint8Array(await new Response(file.stream().pipeThrough(new DecompressionStream('gzip'))).arrayBuffer());
      const id = nextId++;
      window.__fakeUploads.push({ name: form.get('external_id'), type: form.get('data_type'), bytes: Array.from(raw), token });
      uploads[id] = { polls: 0 };
      return json({ id, status: 'Your activity is still being processed.', error: null, activity_id: null }, 201);
    }
    const m = /^\/upload\/(\d+)$/.exec(path);
    if (m && uploads[m[1]]) {
      const u = uploads[m[1]];
      u.polls++;
      if (mode === 'errorthenslow' && +m[1] === 1) return json({ id: 1, status: 'There was an error processing your activity.', error: 'Time information is missing from the file.', activity_id: null });
      if (mode === 'slow' || mode === 'errorthenslow' || u.polls < 2) return json({ id: +m[1], status: 'Your activity is still being processed.', error: null, activity_id: null });
      if (mode === 'duplicate') return json({ id: +m[1], status: 'There was an error processing your activity.', error: 'ride.fit.gz duplicate of activity 4242', activity_id: null });
      if (mode === 'error') return json({ id: +m[1], status: 'There was an error processing your activity.', error: 'Time information is missing from the file.', activity_id: null });
      return json({ id: +m[1], status: 'Your activity is ready.', error: null, activity_id: 9000 + +m[1] });
    }
    return json({ error: 'Not found', status: 404 }, 404);
  };
})();
