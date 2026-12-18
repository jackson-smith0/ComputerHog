// Ride with GPS for the phone page: sign in once through your relay (tools/strava_relay), keep the
// token on this phone, list routes and download one as TCX (which keeps its cue sheet). See
// docs/ridewithgps-setup.md.
(function () {
  'use strict';
  const KEY = 'hog.rwgps';
  // Set while the rider is away signing in, so the code Ride with GPS sends back is not taken
  // for a Strava one (both come back to this page as ?code=).
  const PENDING_KEY = 'hog.rwgps.pending';
  const SENT_KEY = 'hog.rwgps.sent';
  const TIMEOUT_MS = window.__hogRelayTimeoutMs || 30000;
  const AUTHORIZE = 'https://ridewithgps.com/oauth/authorize';
  const PAGE_SIZE = 20;

  const fail = (explain, extra) => Object.assign({ explain }, extra || {});

  function load() {
    try { return JSON.parse(localStorage.getItem(KEY)) || {}; } catch (e) { return {}; }
  }
  function save(s) {
    try { localStorage.setItem(KEY, JSON.stringify(s)); } catch (e) { /* private mode */ }
  }

  async function relay(path, init) {
    const s = load();
    const abort = new AbortController();
    const timer = setTimeout(() => abort.abort(), TIMEOUT_MS);
    try {
      let res;
      try {
        res = await fetch(s.relay + path, Object.assign({}, init, { signal: abort.signal }));
      } catch (e) {
        if (abort.signal.aborted) throw fail('The relay did not answer in time. Try again in a minute.');
        throw fail('Could not reach the relay. Check your connection and the relay address.');
      }
      return res;
    } finally {
      clearTimeout(timer);
    }
  }

  async function body(res) {
    try { return await res.json(); } catch (e) { return {}; }
  }

  // A read through the relay with the rider's token. A 401 ends the sign-in.
  async function api(path, raw) {
    const s = load();
    if (!s.token) throw fail('Connect Ride with GPS to see your routes.', { reconnect: true });
    const res = await relay('/rwgps/api/' + path, { headers: { Authorization: 'Bearer ' + s.token } });
    if (res.status === 401) {
      save({ relay: s.relay, client_id: s.client_id, redirect_uri: s.redirect_uri });
      throw fail('Ride with GPS signed you out. Connect again.', { reconnect: true });
    }
    if (!res.ok) throw fail((await body(res)).error || 'Ride with GPS answered ' + res.status + '.');
    return raw ? new Uint8Array(await res.arrayBuffer()) : body(res);
  }

  function summary(r) {
    return {
      id: r.id,
      name: r.name || 'Route ' + r.id,
      distance_m: +r.distance || 0,
      climb_m: r.elevation_gain == null ? null : +r.elevation_gain,
      updated_at: r.updated_at || r.created_at || null,
      first: r.first_lat == null ? null : { lat: +r.first_lat, lon: +r.first_lng },
    };
  }

  // Google's encoded polyline, as Ride with GPS gives it for a route's outline.
  function decodePolyline(str) {
    const out = [];
    let i = 0, lat = 0, lon = 0;
    while (i < str.length) {
      for (const which of [0, 1]) {
        let shift = 0, result = 0, b;
        do {
          b = str.charCodeAt(i++) - 63;
          result |= (b & 0x1f) << shift;
          shift += 5;
        } while (b >= 0x20 && i < str.length);
        const d = result & 1 ? ~(result >> 1) : result >> 1;
        if (which === 0) lat += d; else lon += d;
      }
      out.push({ lat: lat / 1e5, lon: lon / 1e5 });
    }
    return out;
  }

  // A route link as Ride with GPS shares it: ridewithgps.com/routes/123, maybe with
  // ?privacy_code=abc for a private route shared with you.
  function parseLink(text) {
    const m = /ridewithgps\.com\/routes\/(\d+)/i.exec(String(text || ''));
    if (!m) return null;
    const code = /[?&]privacy_code=([A-Za-z0-9]+)/.exec(String(text));
    return { id: +m[1], privacy_code: code ? code[1] : null };
  }

  const HogRwgps = {
    PAGE_SIZE,
    settings: load,
    configured() { const s = load(); return !!(s.relay && s.client_id); },
    connected() { return !!load().token; },
    userName() { return load().user_name || ''; },
    // The sign-in the bike computer keeps to sync pinned routes by itself (rwgps.json).
    unitSignIn() {
      const s = load();
      return JSON.stringify({ relay: s.relay, token: s.token, oauth: true, user_name: s.user_name || '' });
    },
    parseLink,
    decodePolyline,

    // True when this page was just opened by Ride with GPS's answer to a sign-in started here
    // in the last 15 minutes. Strava's answer always carries `state`; Ride with GPS's never does.
    pendingReturn() {
      const q = new URLSearchParams(location.search);
      if (q.has('state') || (!q.has('code') && !q.has('error'))) return false;
      let t = 0;
      try { t = +localStorage.getItem(PENDING_KEY) || 0; } catch (e) { return false; }
      return Date.now() - t < 15 * 60 * 1000;
    },

    // Remembers the relay address and asks it for the Ride with GPS client.
    async setRelay(address) {
      let url;
      try { url = new URL(String(address).trim()); } catch (e) { throw fail('That is not a web address.'); }
      if (url.protocol !== 'https:' && url.hostname !== 'localhost') throw fail('The relay address must start with https://');
      const relayAddr = url.origin + url.pathname.replace(/\/+$/, '');
      save({ relay: relayAddr });
      const res = await relay('/rwgps/config');
      const b = await body(res);
      if (!res.ok || !b.client_id || !b.redirect_uri) {
        save({});
        if (res.status === 403) throw fail('The relay refused this page. Check ALLOWED_ORIGIN in wrangler.toml.');
        if (res.status === 404 && b.error) throw fail(b.error + ' Check RWGPS_CLIENT_ID in wrangler.toml.');
        throw fail('The relay did not answer as expected. Check its address.');
      }
      save({ relay: relayAddr, client_id: String(b.client_id), redirect_uri: String(b.redirect_uri) });
    },

    // Where to send the rider to allow ComputerHog. Ride with GPS sends them back to the
    // relay's redirect address, which must be this page.
    connectUrl() {
      const s = load();
      try { localStorage.setItem(PENDING_KEY, String(Date.now())); } catch (e) { /* private mode */ }
      const q = new URLSearchParams({ client_id: s.client_id, redirect_uri: s.redirect_uri, response_type: 'code' });
      return window.__hogFakeRwAuthorize ? window.__hogFakeRwAuthorize(q) : AUTHORIZE + '?' + q;
    },

    // Finishes signing in when Ride with GPS sent the rider back here. True if it did.
    async finishConnect() {
      if (!this.pendingReturn()) return false;
      const q = new URLSearchParams(location.search);
      try { localStorage.removeItem(PENDING_KEY); } catch (e) { /* private mode */ }
      const u = new URL(location.href);
      for (const k of ['code', 'error', 'error_description']) u.searchParams.delete(k);
      history.replaceState(null, '', u.toString());
      if (q.has('error')) throw fail('Ride with GPS access was not allowed.');
      const res = await relay('/rwgps/token', {
        method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ code: q.get('code') }),
      });
      const b = await body(res);
      if (!res.ok || !b.access_token) throw fail('Ride with GPS sign-in failed: ' + (b.error || res.status));
      save(Object.assign(load(), { token: b.access_token, user_id: b.user_id }));
      try {
        const me = await api('users/current.json');
        if (me.user && me.user.name) save(Object.assign(load(), { user_name: String(me.user.name) }));
      } catch (e) {
        if (e && e.reconnect) throw e;  // the new token was refused at once
        /* otherwise the name is only for show */
      }
      return true;
    },

    // Signs out here and asks Ride with GPS to drop the token.
    async signOut() {
      const s = load();
      save({ relay: s.relay, client_id: s.client_id, redirect_uri: s.redirect_uri });
      if (!s.token) return;
      try {
        await relay('/rwgps/revoke', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ token: s.token }) });
      } catch (e) { /* signed out here anyway */ }
    },

    forget() { save({}); },

    // One page of the rider's routes, newest first by Ride with GPS's order, maybe filtered by name.
    async routes(page, name) {
      const q = new URLSearchParams({ page: String(page || 1), page_size: String(PAGE_SIZE) });
      if (name) q.set('name', name);
      const b = await api('routes.json?' + q);
      const p = (b.meta && b.meta.pagination) || {};
      return { routes: (b.routes || []).map(summary), total: p.record_count == null ? null : +p.record_count, more: !!p.next_page_url };
    },

    // The routes in the rider's pinned collection.
    async pinned() {
      const b = await api('collections/pinned.json');
      return { routes: ((b.collection && b.collection.routes) || []).map(summary), total: null, more: false };
    },

    async route(id, privacyCode) {
      const b = await api('routes/' + id + '.json' + (privacyCode ? '?privacy_code=' + encodeURIComponent(privacyCode) : ''));
      return summary(b.route || b);
    },

    async outline(id) {
      const b = await api('routes/' + id + '/polyline.json');
      const enc = (b.polyline && b.polyline.data) || '';
      return typeof enc === 'string' && enc ? decodePolyline(enc) : [];
    },

    tcx(id, privacyCode) {
      return api('routes/' + id + '.tcx' + (privacyCode ? '?privacy_code=' + encodeURIComponent(privacyCode) : ''), true);
    },

    // Routes sent to the device from this phone, to mark them in the list.
    markSent(id) {
      try {
        const s = JSON.parse(localStorage.getItem(SENT_KEY) || '[]');
        if (!s.includes(id)) s.push(id);
        localStorage.setItem(SENT_KEY, JSON.stringify(s.slice(-500)));
      } catch (e) { /* private mode */ }
    },
    wasSent(id) {
      try { return JSON.parse(localStorage.getItem(SENT_KEY) || '[]').includes(id); } catch (e) { return false; }
    },
  };

  window.HogRwgps = HogRwgps;
})();
