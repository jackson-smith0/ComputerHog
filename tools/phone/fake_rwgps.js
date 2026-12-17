// A pretend relay and Ride with GPS for testing the page: open it with ?fake_rwgps=<mode>. The
// relay address is https://rwrelay.fake. Modes: 1 (works; 45 routes, 2 pinned), empty (no routes),
// expired (every read answers 401), denied (the rider refuses access on Ride with GPS).
// window.__fakeRwRevoked lists revoked tokens; window.__fakeRwReads lists the paths read.
(function () {
  'use strict';
  const params = new URLSearchParams(location.search);
  if (!params.has('fake_rwgps')) return;
  const mode = params.get('fake_rwgps');
  const RELAY = 'https://rwrelay.fake';
  window.HogFakeRwRelay = RELAY;
  window.__fakeRwRevoked = [];
  window.__fakeRwReads = [];
  const realFetch = window.fetch.bind(window);
  const json = (b, status) => new Response(JSON.stringify(b), { status: status || 200, headers: { 'Content-Type': 'application/json' } });

  const NAMES = ['Minuteman to Concord', 'Blue Hills climbs', 'Charles River spin', 'Wachusett out and back', 'Cape Ann coastal'];
  const routes = mode === 'empty' ? [] : Array.from({ length: 45 }, (_, i) => ({
    id: 1000 + i,
    name: i < NAMES.length ? NAMES[i] : 'Route ' + (i + 1),
    distance: 20000 + i * 1500,
    elevation_gain: 100 + i * 20,
    first_lat: 42.36 + i * 0.001,
    first_lng: -71.06,
    updated_at: new Date(Date.UTC(2026, 11, 14 - (i % 28))).toISOString(),
  }));

  // A small TCX with two course points, named after the route.
  function tcx(r) {
    const pts = [];
    for (let i = 0; i <= 40; i++) {
      const lat = r.first_lat + (i < 20 ? i : 20) * 0.0009;
      const lon = r.first_lng + (i < 20 ? 0 : i - 20) * 0.0012;
      pts.push(`<Trackpoint><Position><LatitudeDegrees>${lat.toFixed(6)}</LatitudeDegrees><LongitudeDegrees>${lon.toFixed(6)}</LongitudeDegrees></Position><AltitudeMeters>${(20 + Math.sin(i / 5) * 15).toFixed(1)}</AltitudeMeters></Trackpoint>`);
    }
    return `<?xml version="1.0" encoding="UTF-8"?><TrainingCenterDatabase xmlns="http://www.garmin.com/xmlschemas/TrainingCenterDatabase/v2"><Courses><Course><Name>${r.name}</Name><Track>${pts.join('')}</Track>` +
      `<CoursePoint><Name>Right</Name><Position><LatitudeDegrees>${(r.first_lat + 0.018).toFixed(6)}</LatitudeDegrees><LongitudeDegrees>${r.first_lng.toFixed(6)}</LongitudeDegrees></Position><PointType>Right</PointType><Notes>Right onto Main St</Notes></CoursePoint>` +
      `<CoursePoint><Name>Left</Name><Position><LatitudeDegrees>${(r.first_lat + 0.018).toFixed(6)}</LatitudeDegrees><LongitudeDegrees>${(r.first_lng + 0.012).toFixed(6)}</LongitudeDegrees></Position><PointType>Left</PointType><Notes>Left onto Elm St</Notes></CoursePoint>` +
      '</Course></Courses></TrainingCenterDatabase>';
  }

  // Ride with GPS's authorize page answers at once, as if the rider tapped Allow.
  window.__hogFakeRwAuthorize = (q) => {
    const back = new URL(q.get('redirect_uri'));
    for (const [k, v] of new URLSearchParams(location.search)) if (k.startsWith('fake')) back.searchParams.set(k, v);
    if (mode === 'denied') back.searchParams.set('error', 'access_denied');
    else back.searchParams.set('code', 'RWCODE');
    return back.toString();
  };

  window.fetch = async (input, init) => {
    const url = String(input instanceof Request ? input.url : input);
    if (!url.startsWith(RELAY)) return realFetch(input, init);
    await new Promise((r) => setTimeout(r, 5));
    const u = new URL(url);
    const path = u.pathname;
    const method = (init && init.method) || 'GET';
    if (path === '/rwgps/config') return json({ client_id: 'rw1', redirect_uri: location.origin + location.pathname });
    if (path === '/rwgps/token' && method === 'POST') return json({ access_token: 'RWTOKEN', user_id: 9 });
    if (path === '/rwgps/revoke' && method === 'POST') {
      window.__fakeRwRevoked.push(JSON.parse(init.body).token);
      return json({});
    }
    if (!path.startsWith('/rwgps/api/')) return json({ error: 'Not found', status: 404 }, 404);
    const sub = path.slice('/rwgps/api/'.length);
    window.__fakeRwReads.push(sub + u.search);
    const auth = (init && init.headers && init.headers.Authorization) || '';
    if (auth !== 'Bearer RWTOKEN' || mode === 'expired') return json({ error: 'Ride with GPS signed you out. Connect again.', status: 401 }, 401);
    if (sub === 'users/current.json') return json({ user: { id: 9, name: 'Jackson' } });
    if (sub === 'routes.json') {
      const name = (u.searchParams.get('name') || '').toLowerCase();
      const list = routes.filter((r) => r.name.toLowerCase().includes(name));
      const page = +(u.searchParams.get('page') || 1), size = +(u.searchParams.get('page_size') || 20);
      const slice = list.slice((page - 1) * size, page * size);
      return json({ routes: slice, meta: { pagination: { record_count: list.length, page_count: Math.ceil(list.length / size), page_size: size, next_page_url: page * size < list.length ? 'next' : null } } });
    }
    if (sub === 'collections/pinned.json') return json({ collection: { id: 1, name: 'Pinned', routes: routes.slice(1, 3) } });
    let m = /^routes\/(\d+)\/polyline\.json$/.exec(sub);
    if (m) return json({ polyline: { parent_type: 'route', parent_id: +m[1], data: 'en`sFbhlaSiAoDlCaBa@mAWi@sBwC' } });
    m = /^routes\/(\d+)\.(json|tcx)$/.exec(sub);
    const r = m && (routes.find((x) => x.id === +m[1]) || (+m[1] === 777 && u.searchParams.get('privacy_code') === 'abc'
      ? { id: 777, name: 'Shared secret loop', distance: 30000, elevation_gain: 300, first_lat: 42.3, first_lng: -71.1 } : null));
    if (!r) return json({ error: 'Ride with GPS has no such route, or it is private.', status: 404 }, 404);
    if (m[2] === 'json') return json({ route: r });
    return new Response(tcx(r), { headers: { 'Content-Type': 'application/vnd.garmin.tcx+xml' } });
  };
})();
