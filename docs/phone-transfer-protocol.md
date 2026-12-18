# Phone transfer over Bluetooth

How a phone and ComputerHog exchange files: the phone sends routes (GPX, TCX or FIT),
`settings.json` and `pages.json` to the device, and pulls the list of rides and the ride FIT files
from it. The device side is `core/transfer/transfer_service.cpp` (with `route_receiver.cpp` and
`sync_server.cpp`); the phone side is `tools/phone/protocol.js`, used by the ComputerHog phone
page. A native iPhone app should follow this document.

One transfer runs at a time, in either direction. A request while one runs gets error 7, busy.

## GATT service

| What | UUID | Properties |
|---|---|---|
| Route transfer service | `6b1e0001-7a3c-4c1e-9d2a-0c0ffee0a1b2` | |
| Control characteristic | `6b1e0002-7a3c-4c1e-9d2a-0c0ffee0a1b2` | write, notify |
| Data characteristic | `6b1e0003-7a3c-4c1e-9d2a-0c0ffee0a1b2` | write without response |
| Out characteristic | `6b1e0004-7a3c-4c1e-9d2a-0c0ffee0a1b2` | notify |

The device advertises the service UUID, so a phone can filter its device list by it.

## Frames

All numbers are little-endian.

Phone to device, on the control characteristic:

| Frame | Bytes |
|---|---|
| START | `0x01`, `u32 size`, `u32 crc32`, `u8 format` (0 GPX, 1 TCX, 2 FIT, 3 settings.json, 4 pages.json, 5 rwgps.json: a Ride with GPS sign-in for route sync), `u8 name_len`, name (UTF-8, at most 64 bytes) |
| END | `0x02` |
| ABORT | `0x03`; cancels the transfer running in either direction |
| LIST | `0x04`; the device sends its list of rides on Out (see Pulling rides) |
| GET | `0x05`, `u8 name_len`, a ride file name from the list (for example `2026-12-11-073000.fit`); the device sends that file on Out |
| MARK_SYNCED | `0x06`, `u8 name_len`, a ride file name; the device records that the ride is on Strava and answers DONE with the name |
| ACK_IN | `0x07`, `u32 bytes_received`; the phone's acknowledgement of Out data, every 4096 bytes and at the end |
| READ_SETTINGS | `0x08`; the device streams its `settings.json` on Out (kind 2), or `{}` when it has none |
| HELLO | `0x09`, `u8 key_len` (16), this phone's pairing key; see Pairing |
| PAIR | `0x0A`, `u32 code`, the 16 byte pairing key, `u8 name_len`, what to call this phone (UTF-8, at most 24 bytes); see Pairing |

Phone to device, on the data characteristic:

| Frame | Bytes |
|---|---|
| DATA | `u16 seq` (0, 1, 2 ... wrapping at 65535), then up to `max_payload` bytes of the file |

Device to phone, as notifications on the control characteristic:

| Notification | Bytes |
|---|---|
| READY | `0x10`, `u16 max_payload` (the negotiated MTU less 5, at most 510) |
| ACK | `0x11`, `u32 bytes_received`; every 4096 bytes and once more at END |
| DONE | `0x12`, `u8 name_len`, the saved file name (for example `Sunday_loop.gpx`) |
| ERROR | `0x13`, `u8 code`, `u8 msg_len`, a short English message (UTF-8, cut to fit the MTU) |
| OUT_START | `0x14`, `u32 size`, `u32 crc32`, `u8 kind` (0 ride list, 1 ride FIT file, 2 settings.json) |
| OUT_END | `0x15`; sent after the last Out frame |
| WELCOME | `0x16`, `u8 name_len`, the name the device knows this phone by (cut to fit the MTU); HELLO or PAIR went through |

Device to phone, as notifications on the Out characteristic:

| Frame | Bytes |
|---|---|
| OUT | `u16 seq` (0, 1, 2 ... wrapping at 65535), then up to `mtu - 5` bytes (at most 510) |

The CRC is CRC-32 as in zip and PNG (reflected, polynomial `0xEDB88320`, check value
`0xCBF43926` for `"123456789"`).

## Error codes

| Code | Meaning | When |
|---|---|---|
| 1 | too large | START announces more than 4 MiB (64 KiB for settings and pages) |
| 2 | bad sequence | a DATA frame has the wrong sequence number, or END comes with no transfer |
| 3 | size mismatch | START announces 0 bytes, more data arrives than announced, or END comes early |
| 4 | bad CRC | the bytes received do not match the CRC in START |
| 5 | not a route file | START is malformed or names an unknown format, or the file has fewer than 2 route points |
| 6 | storage full or write failed | the device could not store the file, or could not read a ride it is sending |
| 7 | busy | a request while another transfer is running (that transfer carries on) |
| 8 | aborted | the phone sent ABORT, or a transfer in either direction did not move for 30 s (message `timed out`) |
| 9 | file has errors | a settings.json or pages.json that the device cannot use in full; it keeps its current file. The message is the first problem found, for example `max_hr: 300 is outside 100 to 230, using 190` |
| 10 | no such ride | GET or MARK_SYNCED names a ride that is not on the device, is not a ride file name or cannot be read, or the ride was deleted while being sent |
| 11 | not paired | HELLO with a key the device does not know, PAIR while pairing is not open (message `pairing is not open on the unit`), or any other frame before HELLO or PAIR went through on this connection |
| 12 | wrong code | PAIR with a code that is not the one on screen; the message says `wrong code, 2 tries left`, `wrong code, the unit shows a new one` after the third, or `too many wrong codes, pairing closed` after the third code |

After any error the device deletes what it received and is ready for a new START. DATA frames that
arrive after an error are ignored. A phone that goes quiet without disconnecting does not keep the
device busy: after 30 s with no frame from the phone and none sent to it, the transfer is dropped
with error 8. A slow link that is still taking OUT frames is not dropped.

## Pairing

Only paired phones may use the service. Each phone page makes a random 16 byte key once and keeps
it. On every connection, after enabling notifications, the phone writes HELLO with its key:

- WELCOME: the device knows this phone. Carry on.
- ERROR 11: it does not. The rider opens Settings, Phone, Pair a phone or computer on the device,
  which shows a 6 digit code for 2 minutes, and types it on the phone. The phone writes PAIR with
  the code, its key and a name (`iPhone`, `Mac`). WELCOME means the device saved the phone in
  `phones.json` (at most 4; a fifth replaces the oldest, the same key replaces itself). ERROR 12
  means a wrong code; after 3 the device shows a new one (good until the same 2 minutes are up),
  and after 3 codes pairing closes (`too many wrong codes, pairing closed`), so at most 9 guesses
  are checked each time the rider opens pairing. Pairing also closes after 2 minutes, after a
  phone paired, or when the rider leaves the code screen.

Until HELLO or PAIR goes through, every other frame is answered ERROR 11 and DATA frames are
dropped. A phone forgotten on the device (Settings, Phone, tap it, Forget) is refused from its
next frame, even on a connection that is already open.

The device advertises the service only while a phone is paired or the code is on screen: every
100 ms while pairing, about once a second otherwise. It takes one phone at a time and stops
advertising while one is connected. Its Bluetooth name is `ComputerHog` and the last four hex
digits of its address, for example `ComputerHog 4F2A`.

The key travels unencrypted, like everything else here: this keeps strangers' phones from
sending routes or reading rides, but does not stop someone recording the radio traffic.
The simulator's headless bridge (`hog_sim --headless --bridge`) needs no pairing (its address
carries its own secret); the interactive simulator does.

## A transfer

1. Connect, enable notifications on the control characteristic, write HELLO (see Pairing).
2. Write START. Wait for READY (or ERROR).
3. Write the file in DATA frames of at most `max_payload` bytes. After every 4096 bytes the device
   sends ACK; wait for it before sending more, so a slow storage write never drops frames.
4. Write END. The device checks the size and CRC, reads the file as a route, and saves it under
   `routes/`. It answers ACK and DONE, or ERROR.
5. The rider sees "Route received" on the device and picks Navigate or Later (during a ride, Later is
   preselected and the question closes itself after 10 s).

The device keeps the partial file in `routes/incoming.part` and deletes it on any error, ABORT or
disconnect, so an interrupted transfer starts again from the beginning.

## Settings and pages

START with format 3 or 4 sends `settings.json` or `pages.json` the same way as a route. At END the
device checks the whole file with the same parser it uses at start-up. Any problem refuses the
file with error 9, with the first problem as the message, and nothing is saved. Two exceptions:
settings keys the device does not know are ignored, as at start-up, so a file read with
READ_SETTINGS can always be sent back; and an empty settings file is refused. Otherwise it replaces the old file in one step (a power cut
leaves the old or the new one) and answers DONE with `settings.json` or `pages.json`. The device
shows "SETTINGS SAVED" or "PAGES SAVED" and uses the new file from its next start.

## Reading settings

Write READ_SETTINGS. The device answers OUT_START (kind 2), OUT frames and OUT_END, acknowledged
with ACK_IN as for rides. The phone page fills its form from this file and, when sending, changes
only the keys the form shows, so zones and keys it does not know are kept. Zones the device cannot
use (it already ignores them and uses its defaults) are left out rather than sent back to be refused.

## Pulling rides

1. Write LIST. The device answers OUT_START (kind 0), then OUT frames, then OUT_END. The bytes are
   the list of rides, newest first:
   `{"version":1,"more":0,"unlisted":0,"pending":0,"rides":[{"name":"2026-12-11-073000.fit","size":123456,"crc":305419896,"start":1765438200,"distance_m":42195.5,"moving_s":5400,"synced":false}]}`.
   `start` is Unix seconds (UTC). The list holds at most 100 rides: every ride with
   `"synced": false` first, then the newest synced ones. `more` counts the synced rides left out
   and `unlisted` the rides with `"synced": false` left out (more than 100 waiting). Once the
   listed ones are synced, LIST again to get the rest.
   The ride being recorded (`current.fit`) and rides that could not be recovered after a power cut
   (`unrecovered-N.fit`) are never listed. A ride name is printable ASCII without `/`, `\` or `"`,
   at most 64 bytes, not starting with `.`, ending in `.fit`.
   The device describes each ride once, as it saves it. Rides that reached `rides/` another way
   are read a megabyte at a time, so one LIST never takes long: `pending` counts the rides not read
   yet. While it is above 0 and going down, write LIST again after syncing the rides listed. Only
   LIST reads new rides: GET and MARK_SYNCED read just the ride they name. A ride the device could
   not read is left out of LIST (and not counted in `pending`) until its file changes.
2. For each ride with `"synced": false`, write GET with its name. The device answers OUT_START
   (kind 1, with the file's size and CRC), OUT frames and OUT_END. If the file changed since the
   ride was listed, OUT_START has its new size and CRC.
3. While receiving, write ACK_IN with the total bytes received after every 4096 bytes and once at
   the end. The device never sends more than 4096 bytes past the last ACK_IN.
4. Check the CRC. After the ride is on Strava (or Strava says it is a duplicate), write
   MARK_SYNCED. The device records it in `rides/index.json` and shows "SYNCED".

A disconnect, ABORT or error drops the transfer; asking again starts from byte 0.

## Saved file names

The name from START becomes the file name: ASCII letters, digits, `-` and `_` are kept, spaces
become `_`, everything else (slashes, dots, accents) is dropped, `_` is trimmed from both ends,
the result is cut to 40 characters and is `route` if nothing is left. If that file exists, `-2`,
`-3` and so on are added before the extension, so a route is never overwritten.
