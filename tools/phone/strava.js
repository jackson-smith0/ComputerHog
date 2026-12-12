// Strava for the phone page: connect once through your relay (tools/strava_relay), keep the
// tokens on this phone, upload rides. See docs/strava-setup.md.
(function () {
  'use strict';
  const KEY = 'hog.strava';
  const STATE_KEY = 'hog.strava.state';
  const AUTHORIZE = 'https://www.strava.com/oauth/authorize';

  const fail = (explain, extra) => Object.assign({ explain }, extra || {});
  const RECONNECT = 'Your Strava sign-in has ended. Connect Strava again.';

  function load() {
    try { return JSON.parse(localStorage.getItem(KEY)) || {}; } catch (e) { return {}; }
  }
  function save(s) {
    try { localStorage.setItem(KEY, JSON.stringify(s)); } catch (e) { /* private mode */ }
  }

  // This page's address without Strava's answer in it, for the redirect.
  function pageUrl() {
    const u = new URL(location.href);
    for (const k of ['code', 'state', 'scope', 'error']) u.searchParams.delete(k);
    u.hash = '';
    return u.toString();
  }

  async function relay(path, init) {
    const s = load();
    let res;
    try {
      res = await fetch(s.relay.replace(/\/+$/, '') + path, init);
    } catch (e) {
      throw fail('Could not reach the relay. Check your connection and the relay address.');
    }
    let body = {};
    try { body = await res.json(); } catch (e) { body = {}; }
    return { status: res.status, ok: res.ok, body };
  }

  const HogStrava = {
    pollMs: window.__hogPollMs || 2000,
    pollLimitMs: window.__hogPollLimitMs || 60000,

    settings: load,
    configured() { const s = load(); return !!(s.relay && s.client_id); },
    connected() { return !!load().refresh_token; },

    // Remembers the relay address and asks it for the Strava Client ID.
    async setRelay(address) {
      let url;
      try { url = new URL(String(address).trim()); } catch (e) { throw fail('That is not a web address.'); }
      if (url.protocol !== 'https:' && url.hostname !== 'localhost') throw fail('The relay address must start with https://');
      save({ relay: url.origin + url.pathname.replace(/\/+$/, '') });
      const r = await relay('/config');
      if (!r.ok || !r.body.client_id) {
        save({});
        throw fail(r.status === 403 ? 'The relay refused this page. Check ALLOWED_ORIGIN in wrangler.toml.' : 'The relay did not answer as expected. Check its address.');
      }
      save({ relay: load().relay || url.origin, client_id: String(r.body.client_id) });
    },

    // Where to send the rider to allow uploads.
    connectUrl() {
      const s = load();
      const state = Math.random().toString(36).slice(2) + Date.now().toString(36);
      try { localStorage.setItem(STATE_KEY, state); } catch (e) { /* private mode */ }
      const q = new URLSearchParams({
        client_id: s.client_id,
        response_type: 'code',
        redirect_uri: pageUrl(),
        approval_prompt: 'auto',
        scope: 'activity:write',
        state,
      });
      return window.__hogFakeAuthorize ? window.__hogFakeAuthorize(q) : AUTHORIZE + '?' + q;
    },

    // Finishes connecting when Strava sent the rider back here. True if it did.
    async finishConnect() {
      const q = new URLSearchParams(location.search);
      if (!q.has('code') && !q.has('error')) return false;
      history.replaceState(null, '', pageUrl());
      let expected = null;
      try { expected = localStorage.getItem(STATE_KEY); localStorage.removeItem(STATE_KEY); } catch (e) { /* private mode */ }
      if (q.has('error')) throw fail('Strava access was not allowed.');
      if (!expected || q.get('state') !== expected) throw fail('That Strava sign-in did not start here. Try Connect Strava again.');
      if (!/activity:write/.test(q.get('scope') || '')) throw fail('Allow ComputerHog to upload activities to Strava, then try again.');
      const r = await relay('/token', {
        method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ code: q.get('code') }),
      });
      if (!r.ok) throw fail('Strava sign-in failed: ' + (r.body.error || r.status));
      save(Object.assign(load(), {
        access_token: r.body.access_token, refresh_token: r.body.refresh_token, expires_at: r.body.expires_at, athlete_id: r.body.athlete_id,
      }));
      return true;
    },

    disconnect() {
      const s = load();
      save({ relay: s.relay, client_id: s.client_id });
    },

    forget() { save({}); },

    // A current access token, renewed first if it ends within five minutes.
    async token() {
      const s = load();
      if (!s.refresh_token) throw fail('Connect Strava to upload rides.', { reconnect: true });
      if (s.access_token && s.expires_at - 300 > Date.now() / 1000) return s.access_token;
      const r = await relay('/refresh', {
        method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ refresh_token: s.refresh_token }),
      });
      if (r.status === 400 || r.status === 401) {
        this.disconnect();
        throw fail(RECONNECT, { reconnect: true });
      }
      if (!r.ok) throw fail('Could not renew the Strava sign-in: ' + (r.body.error || r.status));
      save(Object.assign(load(), { access_token: r.body.access_token, refresh_token: r.body.refresh_token, expires_at: r.body.expires_at }));
      return r.body.access_token;
    },

    // Uploads a FIT file. Resolves with { activityId } or { activityId, duplicate: true }.
    async upload(name, bytes, onStage) {
      const stage = onStage || (() => {});
      const token = await this.token();
      const gz = new Uint8Array(await new Response(new Blob([bytes]).stream().pipeThrough(new CompressionStream('gzip'))).arrayBuffer());
      const form = new FormData();
      form.append('data_type', 'fit.gz');
      form.append('external_id', name);
      form.append('file', new Blob([gz], { type: 'application/gzip' }), name + '.gz');
      stage('uploading');
      const auth = { Authorization: 'Bearer ' + token };
      const r = await relay('/upload', { method: 'POST', headers: auth, body: form });
      if (r.status === 401) { this.disconnect(); throw fail(RECONNECT, { reconnect: true }); }
      if (!r.ok) throw fail('Strava refused the ride: ' + (r.body.error || r.status));
      stage('processing');
      const started = Date.now();
      let up = r.body;
      for (;;) {
        const done = this.uploadResult(up);
        if (done) return done;
        if (Date.now() - started > this.pollLimitMs) throw fail('Strava is still processing this ride. Retry in a minute.');
        await new Promise((res) => setTimeout(res, this.pollMs));
        const p = await relay('/upload/' + up.id, { headers: auth });
        if (p.status === 401) { this.disconnect(); throw fail(RECONNECT, { reconnect: true }); }
        if (!p.ok) throw fail('Could not check the upload: ' + (p.body.error || p.status));
        up = p.body;
      }
    },

    uploadResult(up) {
      if (up.activity_id) return { activityId: up.activity_id };
      if (up.error) {
        const dup = /duplicate of(?: activity)? (\d+)/i.exec(up.error);
        if (dup) return { activityId: Number(dup[1]), duplicate: true };
        if (/duplicate/i.test(up.error)) return { activityId: null, duplicate: true };
        throw fail('Strava: ' + up.error);
      }
      return null;
    },
  };

  window.HogStrava = HogStrava;
})();
