// A pretend relay and Strava for testing the page: open it with ?fake_strava=<mode>. The relay
// address is https://relay.fake. Modes: 1 (uploads work), duplicate, error, slow (never
// finishes processing), refreshfail (renewing the sign-in is refused). Uploads land in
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
  let nextId = 1;
  const uploads = {};
  const realFetch = window.fetch.bind(window);
  const json = (body, status) => new Response(JSON.stringify(body), { status: status || 200, headers: { 'Content-Type': 'application/json' } });
  const valid = new Set(['A1', 'A2']);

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
      if (mode === 'refreshfail') return json({ error: 'Bad Request (refresh_token invalid)', status: 400 }, 400);
      return json({ access_token: 'A2', refresh_token: 'R2', expires_at: Math.floor(Date.now() / 1000) + 21600 });
    }
    if (!valid.has(token)) return json({ error: 'Authorization Error', status: 401 }, 401);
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
      if (mode === 'slow' || u.polls < 2) return json({ id: +m[1], status: 'Your activity is still being processed.', error: null, activity_id: null });
      if (mode === 'duplicate') return json({ id: +m[1], status: 'There was an error processing your activity.', error: 'ride.fit.gz duplicate of activity 4242', activity_id: null });
      if (mode === 'error') return json({ id: +m[1], status: 'There was an error processing your activity.', error: 'Time information is missing from the file.', activity_id: null });
      return json({ id: +m[1], status: 'Your activity is ready.', error: null, activity_id: 9000 + +m[1] });
    }
    return json({ error: 'Not found', status: 404 }, 404);
  };
})();
