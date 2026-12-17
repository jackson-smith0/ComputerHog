// Strava for the phone page: connect once through your relay (tools/strava_relay), keep the
// tokens on this phone, upload rides. See docs/strava-setup.md.
(function () {
  'use strict';
  const KEY = 'hog.strava';
  const STATE_KEY = 'hog.strava.state';
  const BRIDGE_KEY = 'hog.bridge';  // the simulator's address, kept out of what goes to Strava
  // How long a relay call may take before it counts as failed: a hung call would otherwise hold
  // the ride at "Uploading" and the renewal lock that other tabs wait on.
  const TIMEOUT_MS = window.__hogRelayTimeoutMs || 30000;
  const UPLOAD_TIMEOUT_MS = window.__hogRelayTimeoutMs || 120000;
  const AUTHORIZE = 'https://www.strava.com/oauth/authorize';

  const fail = (explain, extra) => Object.assign({ explain }, extra || {});
  const RECONNECT = 'Your Strava sign-in has ended. Connect Strava again.';

  function load() {
    try { return JSON.parse(localStorage.getItem(KEY)) || {}; } catch (e) { return {}; }
  }
  // Other tabs of this page hear about every save at once: a localStorage write can take a second
  // or more to show in another tab, and a tab that renews with a refresh token Strava has
  // already replaced would be refused.
  const channel = typeof BroadcastChannel === 'function' ? new BroadcastChannel(KEY) : null;
  if (channel) {
    channel.onmessage = (e) => {
      // A message that arrives late must not put older tokens over newer ones.
      const s = e.data || {};
      const now = load();
      if (s.refresh_token && now.refresh_token && s.refresh_token !== now.refresh_token && (s.expires_at || 0) < (now.expires_at || 0)) return;
      try { localStorage.setItem(KEY, JSON.stringify(s)); } catch (err) { /* private mode */ }
    };
  }
  function save(s) {
    try { localStorage.setItem(KEY, JSON.stringify(s)); } catch (e) { /* private mode */ }
    if (channel) channel.postMessage(s);
  }

  // This page's address without Strava's answer in it. For Strava (the redirect), without the
  // simulator's address either: it holds the bridge token. bridge.js puts it back on return.
  function pageUrl(forStrava) {
    const u = new URL(location.href);
    for (const k of ['code', 'state', 'scope', 'error']) u.searchParams.delete(k);
    if (forStrava) u.searchParams.delete('bridge');
    u.hash = '';
    return u.toString();
  }

  async function relay(path, init, timeoutMs) {
    const s = load();
    const abort = new AbortController();
    const timer = setTimeout(() => abort.abort(), timeoutMs || TIMEOUT_MS);
    try {
      let res;
      try {
        res = await fetch(s.relay.replace(/\/+$/, '') + path, Object.assign({}, init, { signal: abort.signal }));
      } catch (e) {
        if (abort.signal.aborted) throw fail('The relay did not answer in time. Retry in a minute.');
        throw fail('Could not reach the relay. Check your connection and the relay address.');
      }
      let body = {};
      try { body = await res.json(); } catch (e) {
        if (abort.signal.aborted) throw fail('The relay did not answer in time. Retry in a minute.');
        body = {};
      }
      return { status: res.status, ok: res.ok, body };
    } finally {
      clearTimeout(timer);
    }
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
      const state = Array.from(crypto.getRandomValues(new Uint8Array(16)), (b) => b.toString(16).padStart(2, '0')).join('');
      try { localStorage.setItem(STATE_KEY, state); } catch (e) { /* private mode */ }
      try {
        // Kept in this tab with this sign-in's state, for bridge.js to put back when Strava
        // answers it.
        const bridge = new URLSearchParams(location.search).get('bridge');
        if (bridge) sessionStorage.setItem(BRIDGE_KEY, JSON.stringify({ state, bridge }));
        else sessionStorage.removeItem(BRIDGE_KEY);
      } catch (e) { /* private mode */ }
      const q = new URLSearchParams({
        client_id: s.client_id,
        response_type: 'code',
        redirect_uri: pageUrl(true),
        approval_prompt: 'auto',
        scope: 'activity:write',
        state,
      });
      return window.__hogFakeAuthorize ? window.__hogFakeAuthorize(q) : AUTHORIZE + '?' + q;
    },

    // Finishes connecting when Strava sent the rider back here. True if it did.
    async finishConnect() {
      if (window.HogRwgps && window.HogRwgps.pendingReturn()) return false;  // Ride with GPS's answer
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

    // A current access token, renewed first if it ends within five minutes. With `rejected` (a
    // token Strava just answered 401 to), renewed even if the phone's clock says it is still good.
    async token(rejected) {
      const s = load();
      if (!s.refresh_token) throw fail('Connect Strava to upload rides.', { reconnect: true });
      if (s.access_token && s.access_token !== rejected && s.expires_at - 300 > Date.now() / 1000) return s.access_token;
      return this.refresh(rejected);
    },

    // One renewal at a time: Strava replaces the refresh token on every renewal, so a second one
    // sent with the old token would be refused and sign the rider out. Callers in this page share
    // the renewal in flight; other tabs wait on a lock and then use what the first one saved.
    refresh(rejected) {
      if (!this._refreshing) this._refreshing = this._refreshLocked(rejected).finally(() => { this._refreshing = null; });
      return this._refreshing;
    },

    async _refreshLocked(rejected) {
      const locks = navigator.locks;
      if (!locks || !locks.request) return this._refreshOnce(rejected);
      const NAME = 'hog.strava.refresh';
      const seen = load().refresh_token;
      let waited = false;
      const got = await locks.request(NAME, { ifAvailable: true }, (lock) => {
        if (!lock) { waited = true; return null; }
        return this._refreshOnce(rejected).then((token) => ({ token }));
      });
      if (got) return got.token;
      return locks.request(NAME, async () => {
        // Another tab renewed while this one waited. Its save reaches this tab's storage a moment
        // later, so wait for it before deciding to renew again.
        for (let i = 0; waited && i < 20 && load().refresh_token === seen; i++) await new Promise((r) => setTimeout(r, 50));
        return this._refreshOnce(rejected);
      });
    },

    async _refreshOnce(rejected) {
      const s = load();
      if (!s.refresh_token) throw fail('Connect Strava to upload rides.', { reconnect: true });
      // Renewed by another tab while this one waited for the lock.
      if (s.access_token && s.access_token !== rejected && s.expires_at - 300 > Date.now() / 1000) return s.access_token;
      const r = await relay('/refresh', {
        method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ refresh_token: s.refresh_token }),
      });
      // Strava refuses a refresh token with 400. The relay sends a refused app (its own settings)
      // as 502, and anything else is not a reason to drop a refresh token that may still be good.
      if (r.status === 400) {
        // Refused: another tab may have just renewed with this same refresh token, and its save
        // can take a moment to reach this tab. Use that renewal if it arrives.
        for (let i = 0; i < 20 && load().refresh_token === s.refresh_token; i++) await new Promise((res) => setTimeout(res, 50));
        const now = load();
        if (now.refresh_token && now.refresh_token !== s.refresh_token && now.access_token) return now.access_token;
        // Only a refused renewal ends the sign-in.
        if (now.refresh_token === s.refresh_token) this.disconnect();
        throw fail(RECONNECT, { reconnect: true });
      }
      if (!r.ok) throw fail('Could not renew the Strava sign-in: ' + (r.body.error || r.status));
      save(Object.assign(load(), { access_token: r.body.access_token, refresh_token: r.body.refresh_token, expires_at: r.body.expires_at }));
      return r.body.access_token;
    },

    // A relay call with the access token. A 401 renews the token once and tries again: the
    // phone's clock may be wrong, or Strava may have ended the token early.
    async authed(path, init, timeoutMs) {
      let token = await this.token();
      for (let attempt = 0; ; attempt++) {
        const r = await relay(path, Object.assign({}, init, { headers: { Authorization: 'Bearer ' + token } }), timeoutMs);
        if (r.status !== 401) return r;
        if (attempt > 0) throw fail('Strava did not accept the sign-in. Retry in a minute.');
        token = await this.token(token);
      }
    },

    // Uploads a FIT file. Resolves with { activityId } or { activityId, duplicate: true }.
    async upload(name, bytes, onStage) {
      const stage = onStage || (() => {});
      await this.token();
      if (typeof CompressionStream !== 'function') {
        throw fail('This browser cannot compress the ride for Strava. Use Chrome, or Safari 16.4 or later.');
      }
      const gz = new Uint8Array(await new Response(new Blob([bytes]).stream().pipeThrough(new CompressionStream('gzip'))).arrayBuffer());
      const form = new FormData();
      form.append('data_type', 'fit.gz');
      form.append('external_id', name);
      form.append('file', new Blob([gz], { type: 'application/gzip' }), name + '.gz');
      stage('uploading');
      const r = await this.authed('/upload', { method: 'POST', body: form }, UPLOAD_TIMEOUT_MS);
      if (!r.ok) throw fail('Strava refused the ride: ' + (r.body.error || r.status));
      stage('processing');
      const started = Date.now();
      let up = r.body;
      for (;;) {
        const done = this.uploadResult(up);
        if (done) return done;
        if (Date.now() - started > this.pollLimitMs) throw fail('Strava is still processing this ride. Retry in a minute.');
        await new Promise((res) => setTimeout(res, this.pollMs));
        const p = await this.authed('/upload/' + up.id);
        if (!p.ok) throw fail('Could not check the upload: ' + (p.body.error || p.status));
        up = p.body;
      }
    },

    uploadResult(up) {
      if (up.activity_id) return { activityId: up.activity_id };
      if (up.error) {
        const dup = /duplicate of(?: activity)? (\d+)/i.exec(up.error);
        if (dup) return { activityId: Number(dup[1]), duplicate: true };
        if (/duplicate of/i.test(up.error)) return { activityId: null, duplicate: true };
        throw fail('Strava: ' + up.error);
      }
      return null;
    },
  };

  window.HogStrava = HogStrava;
})();
