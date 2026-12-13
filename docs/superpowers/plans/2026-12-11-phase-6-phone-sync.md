# Phase 6: Phone Sync and Strava Upload Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Finished rides go from the device to the phone over Bluetooth and on to Strava with no taps, and the phone can send settings and data pages to the device.

**Architecture:** The device gains a two-way file service behind the existing GATT service: a `SyncServer` streams the ride index and FIT files on a new Out characteristic with flow control, and a `TransferService` routes every control frame to it or to the existing `RouteReceiver`. The phone page (renamed `tools/phone/`) syncs on open, gzips each ride and uploads it through a small Cloudflare Worker that holds the Strava secret. A local WebSocket bridge in the simulator runs the same `TransferService`, so the whole path is tested before hardware.

**Tech Stack:** C++20, doctest, LVGL 9.6, cJSON, Node 22 (WebSocket, CompressionStream), Playwright, Cloudflare Workers (plain `fetch` handler, no npm dependencies).

**Spec:** `/root/.claude/plans/i-want-to-make-crispy-harbor-of-f1f5f433-d498-5c4c-9b2d-ed93239f29d5.md` (approved Phase 6 plan) and `docs/superpowers/specs/2026-12-11-computerhog-design.md`.

## Global Constraints

- Branch `claude/phase-6-phone-sync`; separate draft PR with base `claude/eloquent-feynman-k9l6ze`. No commits to PR #1.
- Builds with `-Werror -fno-exceptions -fno-rtti`; no LVGL 9.6 deprecated APIs.
- A GET of a ride never holds more than one chunk (<= 4096 bytes payload) of the file in memory.
- Out window: at most 4096 bytes sent past the phone's last `ACK_IN`.
- Index writes go through `write_atomic`. `rides/current.fit` and `rides/current.state` are never listed.
- A settings or pages file with any error is refused with error 9 and never saved.
- The Strava client secret lives only in the Worker. The Worker answers only `ALLOWED_ORIGIN` and stores nothing.
- Strava upload: `POST /api/v3/uploads`, `data_type` `fit.gz`, gzip via `CompressionStream('gzip')`; poll `GET /uploads/{id}`; an error containing "duplicate of" counts as synced.
- OAuth: `https://www.strava.com/oauth/authorize`, scope `activity:write`, `approval_prompt=auto`.
- UI copy, exactly: summary footnote "Open the ComputerHog page on your phone to upload to Strava"; banner title "Synced", value "1 ride" / "N rides".
- No em dashes in user-facing text or docs. CLAUDE.md screenshot and catalogue rules apply.

## Review Focus

1. Phone disconnects mid-GET, then reconnects and asks again: the device must drop the half-sent transfer and serve the new request from byte 0. (Task 3 test `disconnect mid get resets`.)
2. A ride finishes while the phone is connected and listing: the index must include it on the next LIST and never list `current.fit`. (Task 2 test `index skips ride in progress`.)
3. Strava token expired when the page opens: refresh first, never ask the rider to reconnect. A refresh that fails with 400/401 clears tokens and shows "Connect Strava" again. (Task 9 tests.)
4. Two rides with the same start minute (FIT name collision is already avoided by the recorder) and a ride deleted from storage: the index drops missing files on rebuild. (Task 2 test `index drops deleted rides`.)
5. A page sync interrupted by closing the tab: nothing is marked synced until Strava returned an activity id or a duplicate. (Task 9 test `mark only after strava answers`.)

---

### Task 1: `Storage::read_at`

**Files:**
- Modify: `hal/storage.hpp`, `hal/mem_storage.hpp/.cpp`, `platform/host/dir_storage.hpp/.cpp`
- Test: `tests/test_storage.cpp`

**Interfaces:**
- Produces: `virtual std::optional<std::vector<std::uint8_t>> read_at(std::string_view path, std::size_t offset, std::size_t len) = 0;` Returns at most `len` bytes from `offset`; empty vector at or past end; `nullopt` if the file is missing. Also `virtual std::optional<std::size_t> size(std::string_view path) = 0;`.

- [ ] **Step 1:** Add tests `read_at returns the slice`, `read_at past end is empty`, `read_at missing file is nullopt`, `size of file` to `tests/test_storage.cpp`, run against both MemStorage and DirStorage (the file already has a helper running both).
- [ ] **Step 2:** `cmake --build build` fails: `read_at` not a member.
- [ ] **Step 3:** Implement in both. DirStorage uses `fopen` + `fseek` + `fread`, never reads the whole file.
- [ ] **Step 4:** `./build/tests/hog_tests -ts="*storage*"` passes.
- [ ] **Step 5:** Commit `storage: read a slice of a file`.

### Task 2: Ride index

**Files:**
- Create: `core/transfer/ride_index.hpp/.cpp`
- Modify: `core/record/fit_scan.hpp/.cpp` (add `session_timer_s`, `session_start_unix_s`), `core/record/recorder.cpp` (add the entry at finish), `core/CMakeLists.txt`
- Test: `tests/test_ride_index.cpp`

**Interfaces:**
- Consumes: `Storage::read_at`, `Storage::size` (Task 1), `scan_fit`, `crc32` (`core/transfer/crc32.hpp`).
- Produces:
  ```cpp
  struct RideEntry { std::string name; std::uint32_t size = 0, crc = 0;
                     std::int64_t start_utc = 0; double distance_m = 0; std::uint32_t moving_s = 0;
                     bool synced = false; };
  class RideIndex {
   public:
    static constexpr const char* kPath = "rides/index.json";
    explicit RideIndex(Storage& st);
    const std::vector<RideEntry>& refresh();     // load, drop missing, add unindexed rides, save if changed
    bool mark_synced(std::string_view name);     // false if not listed
    std::size_t unsynced() const;
    void add(const RideEntry& e);                // used by Recorder::finish
    std::string to_json() const;                 // {"version":1,"rides":[...]} newest first
  };
  RideEntry describe_ride(Storage& st, std::string_view path);  // scans the FIT once
  ```
  CRC is computed in 4096-byte `read_at` chunks.

- [ ] **Step 1:** Tests: `index built from rides on storage` (two recorded FITs from the existing recorder test helper, values match the FIT session), `index skips ride in progress`, `index drops deleted rides`, `corrupt index is rebuilt`, `mark synced survives reload`, `refresh does not rescan indexed rides` (count `read_at` calls through a counting Storage wrapper), `describe of a 3 MB ride stays under 8 KB peak` (`alloc::reset_peak`, `alloc::peak() - before < 8192`).
- [ ] **Step 2:** Build fails (no `ride_index.hpp`).
- [ ] **Step 3:** Implement. `scan_fit` takes a whole buffer today; add `FitScan scan_fit_stream(Storage&, std::string_view path)` that feeds `walk_fit` from 4096-byte chunks, or, if `walk_fit` cannot resume across chunks, read the session from the last 4 KB of the file (session and activity messages are at the end) and record a ruling.
- [ ] **Step 4:** `./build/tests/hog_tests -ts="*ride_index*"` passes; full ctest green.
- [ ] **Step 5:** Commit `transfer: ride index`.

### Task 3: SyncServer (LIST, GET, MARK)

**Files:**
- Create: `core/transfer/sync_server.hpp/.cpp`
- Modify: `core/transfer/route_receiver.hpp` (new constants), `core/CMakeLists.txt`
- Test: `tests/test_sync_server.cpp`

**Interfaces:**
- Constants in `namespace transfer`: `kOutUuid = "6b1e0004-7a3c-4c1e-9d2a-0c0ffee0a1b2"`; ops `kList = 0x04, kGet = 0x05, kMarkSynced = 0x06, kAckIn = 0x07`; notes `kOutStart = 0x14, kOutEnd = 0x15`; errors `kBadSettings = 9, kNoSuchRide = 10`; `kOutKindIndex = 0, kOutKindFit = 1`.
- Frames:
  - `LIST` `[0x04]`. `GET` `[0x05, u8 len, name]` (name like `2026-12-11-0730.fit`, no `/`, ends `.fit`, else error 10). `MARK_SYNCED` `[0x06, u8 len, name]`, answered `DONE` with the name, or error 10. `ACK_IN` `[0x07, u32 bytes_received]`.
  - Control notify `OUT_START` `[0x14, u32 size, u32 crc, u8 kind]`, then Out frames `[u16 seq, payload]` (payload = `min(mtu-5, 510)`), then control notify `OUT_END` `[0x15]` after the last Out frame.
- Produces:
  ```cpp
  struct Outgoing { std::vector<Bytes> control; std::vector<Bytes> out; };  // Bytes = std::vector<std::uint8_t>
  class SyncServer {
   public:
    SyncServer(Storage& st, RideIndex& index);
    Outgoing on_control(std::span<const std::uint8_t> frame, std::uint16_t mtu);
    Outgoing pump();          // more Out frames while the window allows
    bool busy() const;
    void on_disconnect();
    std::size_t take_marked();  // rides marked synced since the last call
  };
  ```

- [ ] **Step 1:** Tests: `list streams the index json` (reassemble Out, CRC matches, parses), `get streams a ride byte for byte`, `window stops at 4096 unacked bytes` (pump returns nothing until ACK_IN), `ack in resumes`, `get missing ride is error 10`, `get with a path is error 10`, `mark synced answers done and updates index`, `disconnect mid get resets`, `get of a 3 MB ride holds one chunk` (alloc peak < 8192 over the whole transfer), `take_marked counts`.
- [ ] **Step 2:** Build fails.
- [ ] **Step 3:** Implement; reads with `read_at` one payload at a time.
- [ ] **Step 4:** `-ts="*sync_server*"` passes; full ctest green.
- [ ] **Step 5:** Commit `transfer: stream rides to the phone`.

### Task 4: TransferService and settings/pages upload

**Files:**
- Create: `core/transfer/transfer_service.hpp/.cpp`
- Modify: `core/transfer/route_receiver.hpp/.cpp` (formats 3 and 4 with an injected checker), `ui/app.hpp/.cpp` (own the service, reload settings/pages when one lands)
- Test: `tests/test_transfer_service.cpp`, `tests/test_route_receiver.cpp`

**Interfaces:**
- Consumes: `RouteReceiver`, `SyncServer`, `Outgoing`.
- Produces:
  ```cpp
  using ConfigCheck = std::function<bool(std::string_view text, std::string& why)>;
  struct ConfigChecks { ConfigCheck settings; ConfigCheck pages; };
  class TransferService {
   public:
    TransferService(Storage&, RouteLibrary&, RideIndex&, ConfigChecks);
    Outgoing on_control(std::span<const std::uint8_t> frame, std::uint16_t mtu);
    Outgoing on_data(std::span<const std::uint8_t> frame);
    Outgoing pump();
    void on_disconnect();
    std::optional<std::string> take_received();   // routes/…, settings.json or pages.json
    std::size_t take_synced();
  };
  ```
  START format 3 saves to `settings.json`, format 4 to `pages.json`, both via `write_atomic`, max 64 KiB. The checkers wrap `parse_settings_json` and `parse_pages_json` (built in `ui/`, injected by `App`).

- [ ] **Step 1:** Tests: `opcodes route to the right handler`, `second operation while one runs is busy` (START during GET and LIST during START both error 7), `settings upload saved when valid`, `settings with errors is refused with 9 and storage unchanged`, `pages upload saved when valid`, `config over 64 KiB is too large`, `disconnect resets both`.
- [ ] **Step 2:** Build fails.
- [ ] **Step 3:** Implement. `App` re-reads `settings.json` or `pages.json` when `take_received()` names one, and stays on the current page.
- [ ] **Step 4:** Full ctest green.
- [ ] **Step 5:** Commit `transfer: one service for routes, rides and settings`.

### Task 5: Device screens

**Files:**
- Modify: `ui/summary_screen.cpp`, `ui/app.hpp/.cpp`, `tests/test_ui_smoke.cpp`, `platform/sim/main.cpp` (screenshot of the banner), `docs/screens/*`

**Interfaces:**
- Produces: `void App::rides_synced(std::size_t n, std::uint32_t now_ms);` shows banner "Synced" / "1 ride" or "N rides" for 3000 ms on whatever screen is up.

- [ ] **Step 1:** UI smoke tests: `summary tells you how to upload` (finds the footnote text), `synced banner shows the count and goes away` (visible at +0, gone at +3001 ms).
- [ ] **Step 2:** Tests fail.
- [ ] **Step 3:** Implement; footnote in the muted text colour under the lap table.
- [ ] **Step 4:** `tools/update_screens.sh`, look at the new summary and banner images in both themes; full ctest green.
- [ ] **Step 5:** Commit `ui: point to the phone page after a ride` with `docs/screens/`.

### Task 6: Protocol in JavaScript, golden frames

**Files:**
- Modify: `tools/route_sender/protocol.js`, `tools/route_sender/make_frames.cjs`, `tests/CMakeLists.txt`, `tests/test_route_receiver.cpp` (or a new `tests/test_golden_frames.cpp`)
- Rename doc: `git mv docs/route-transfer-protocol.md docs/phone-transfer-protocol.md`, add the new ops, notes, errors and the Out characteristic.

**Interfaces:**
- Produces in `HogProtocol`: `OUT`, `listFrame()`, `getFrame(name)`, `markFrame(name)`, `ackInFrame(n)`, `parseOutFrame(bytes) -> {seq, payload}`, `parseNotification` handles `0x14` (`{type:'outStart', size, crc, kind}`) and `0x15` (`{type:'outEnd'}`), `ERRORS[9]` "The device found errors in that file and kept its current one.", `ERRORS[10]` "That ride is no longer on the device.", formats `settings: 3`, `pages: 4`.

- [ ] **Step 1:** Extend `make_frames.cjs` to write the new frames; C++ test `golden frames from the phone page decode` feeds them to `TransferService` and checks the answers.
- [ ] **Step 2:** Fails (unknown functions in make_frames).
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Full ctest green.
- [ ] **Step 5:** Commit `phone: protocol for rides and settings`.

### Task 7: Strava relay Worker

**Files:**
- Create: `tools/strava_relay/worker.js`, `tools/strava_relay/wrangler.toml`, `tools/strava_relay/test/worker_test.mjs`, `docs/strava-setup.md`
- Modify: `tests/CMakeLists.txt` (ctest `strava_relay`, `node --test`)

**Interfaces:**
- Env: `STRAVA_CLIENT_ID`, `STRAVA_CLIENT_SECRET` (secret), `ALLOWED_ORIGIN`, optional `STRAVA_BASE` (tests point it at a fake).
- Routes (all JSON, CORS for `ALLOWED_ORIGIN` only, `OPTIONS` preflight):
  - `GET /config` -> `{client_id}`
  - `POST /token {code}` -> Strava `oauth/token` `grant_type=authorization_code` -> `{access_token, refresh_token, expires_at, athlete_id}`
  - `POST /refresh {refresh_token}` -> same shape
  - `POST /upload` multipart passthrough to `/api/v3/uploads` with the caller's `Authorization` header
  - `GET /upload/:id` passthrough
  - Strava errors come back as `{error, status}` with Strava's status.

- [ ] **Step 1:** Tests in `worker_test.mjs` with a fake `fetch`: `token swap sends secret and returns tokens`, `refresh`, `upload passes the file and bearer through`, `other origin gets 403`, `preflight answers`, `strava 401 passes through readably`, `secret never appears in any response`.
- [ ] **Step 2:** `node --test tools/strava_relay/test` fails.
- [ ] **Step 3:** Implement `export default { fetch(request, env) }`. Write `docs/strava-setup.md` (Strava app, callback domain `jackson-smith0.github.io`, `npx wrangler deploy`, `npx wrangler secret put STRAVA_CLIENT_SECRET`, paste Client ID and Worker URL).
- [ ] **Step 4:** ctest `strava_relay` passes.
- [ ] **Step 5:** Commit `strava relay worker`.

### Task 8: Move the phone page and add tabs

**Files:**
- `git mv tools/route_sender tools/phone`; `git mv tools/update_sender_screen.sh tools/update_phone_screens.sh`
- Modify: `tools/phone/index.html`, `sender.css`, `sender.js` (becomes the Routes tab), `.github/workflows/pages.yml`, `tests/CMakeLists.txt`, README links, CLAUDE.md if it names the path
- Create: `tools/phone/device.js` (one shared connection)

**Interfaces:**
- Produces `class HogDevice` (global): `connect()`, `reconnect()` (uses `navigator.bluetooth.getDevices()` when present), `send(kind, bytes, name)`, `list() -> rides[]`, `get(name, onProgress) -> Uint8Array` (checks CRC), `mark(name)`, `on('disconnect')`. Fake mode `?fake=1` and bridge mode `?bridge=ws://…` both plug in below it.

- [ ] **Step 1:** Rename `sender_test.cjs` to `phone_test.cjs`; existing route tests must still pass after clicking the Routes tab. Add `tabs switch and keep one connection`.
- [ ] **Step 2:** Fails (no tabs).
- [ ] **Step 3:** Implement tabs (Rides, Routes, Device), move connection code into `device.js`.
- [ ] **Step 4:** ctest `phone_page` (renamed from `route_sender`) passes.
- [ ] **Step 5:** Commit `phone: one page with tabs`.

### Task 9: Rides tab, auto sync and Strava upload

**Files:**
- Create: `tools/phone/strava.js`, `tools/phone/sync.js`
- Modify: `tools/phone/fake_device.js` (holds rides, answers LIST/GET/MARK), `tools/phone/index.html`, `tools/phone/test/phone_test.cjs`

**Interfaces:**
- `HogStrava`: `configured()`, `connectUrl()`, `finishConnect(code)` (from `?code=` on return, then strips it from the URL), `token()` (refreshes when `expires_at - 300 < now`), `upload(name, fitBytes) -> {activityId}` or `{duplicate: true}`, `disconnect()`. Storage key `hog.strava`. Fake Strava via `?fake_strava=1` (also `?fake_strava=duplicate|error|expired`).
- `syncRides(device, strava, ui)`: list, for each unsynced ride get, gzip, upload, poll every 2 s up to 60 s, then `mark`. Strava not connected: rides are still pulled and offered as Download FIT, nothing is marked.

- [ ] **Step 1:** Playwright tests: `opening the page syncs two new rides`, `synced ride is skipped`, `duplicate counts as synced`, `strava error keeps ride unsynced with retry`, `expired token refreshes first`, `failed refresh asks to connect again`, `mark only after strava answers` (close after upload, before poll result: nothing marked), `download fit link gives identical bytes`, `without strava rides are pulled but not marked`.
- [ ] **Step 2:** Fail.
- [ ] **Step 3:** Implement. Each ride row: date, distance, moving time, status ("Synced" with a "View on Strava" link to `https://www.strava.com/activities/<id>`, "Uploading…", "Failed: <reason>" with Retry).
- [ ] **Step 4:** ctest `phone_page` passes.
- [ ] **Step 5:** Commit `phone: sync rides and upload to strava`.

### Task 10: Device tab and editor "Send to device"

**Files:**
- Modify: `tools/phone/index.html`, create `tools/phone/settings_form.js`; `tools/page_editor/index.html`, `tools/page_editor/editor.js`; `tools/page_editor/test/*`

**Interfaces:**
- Settings form fields match the `parse_settings_json` keys: `units`, `theme`, `ftp_w`, `max_hr`, `hr_zones_pct`, `power_zones_pct`, `wheel_mm`, `auto_pause`, `auto_pause_kmh`, `utc_offset_min`. The device has no way to send its settings back in this phase, so the form starts from the defaults or the last values this page sent (kept in local storage under `hog.settings`), and sends format 3.
- Editor gets a "Send to device" button that loads `../phone/device.js` (or `/device.js` on Pages) and sends `pages.json` as format 4.

- [ ] **Step 1:** Playwright: `settings form sends valid json`, `device refusal shows its reason` (fake `?fail=9`), `editor send to device sends the same json as save`.
- [ ] **Step 2:** Fail.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** ctests `phone_page` and `page_editor` pass; run `tools/update_editor_catalog.sh` if the editor screenshot changed.
- [ ] **Step 5:** Commit `phone: send settings and pages`.

### Task 11: Simulator bridge

**Files:**
- Create: `platform/sim/ws_bridge.hpp/.cpp`, `platform/sim/sha1.hpp/.cpp`, `tests/sim_bridge_client.mjs`, `tests/test_sim_bridge.cmake`
- Modify: `platform/sim/main.cpp` (`--bridge PORT`, `--data-dir`), `tools/phone/device.js` (bridge transport), `tests/CMakeLists.txt`

**Interfaces:**
- WebSocket binary messages, first byte is the channel: `0` control write, `1` data write (phone to device); `0x10` control notify, `0x11` out notify (device to phone). MTU fixed at 247.
- `hog_sim --headless --bridge 8765 --data-dir DIR` serves until the client closes, then exits 0 (headless) so ctest can run it.

- [ ] **Step 1:** Unit test `sha1 known answers` (RFC 3174 vectors, and the RFC 6455 handshake example key `dGhlIHNhbXBsZSBub25jZQ==` -> `s3pPLMBiTxaQ9kYGzzhZRbK+xOo=`). ctest `sim_bridge`: record a ride with `--record` into DIR, start the bridge, the Node client lists, gets the ride, checks its CRC, marks it, and `fit_check.py` decodes the pulled file; the index then shows it synced.
- [ ] **Step 2:** Fail.
- [ ] **Step 3:** Implement with POSIX sockets, single client, blocking accept, `poll` with 50 ms timeout to call `pump()`.
- [ ] **Step 4:** Full ctest green.
- [ ] **Step 5:** Commit `sim: bridge the phone page to the simulator`.

### Task 12: Docs and screenshots

**Files:**
- Modify: `README.md` ("Sync rides to Strava" section), `docs/superpowers/specs/2026-12-11-computerhog-design.md` (Phase 6 renamed, Wi-Fi page and USB drive mode moved to Later, native iPhone app listed), `tools/update_phone_screens.sh` (Rides, Routes, Device tabs), `docs/phone-*.png`

- [ ] **Step 1:** `tools/update_phone_screens.sh`; look at each image.
- [ ] **Step 2:** Write the README section: what happens after a ride, one-time Strava setup (link to `docs/strava-setup.md`), Bluefy note, bridge instructions for trying it with the simulator, what still needs the device.
- [ ] **Step 3:** Full build and ctest green.
- [ ] **Step 4:** Commit `docs: phone sync and strava`.

### Task 13: Review, push, PR

- [ ] Fresh whole-branch review, one fix pass (each fix test-first).
- [ ] Push `claude/phase-6-phone-sync`, open the draft PR against `claude/eloquent-feynman-k9l6ze`, subscribe to its activity.
