# Route transfer over Bluetooth

How a phone sends a route file (GPX, TCX or FIT) to ComputerHog. The device side is
`core/transfer/route_receiver.cpp`; the phone side is `tools/route_sender/protocol.js`, used by
the route sender web page. A native iPhone app should follow this document.

## GATT service

| What | UUID | Properties |
|---|---|---|
| Route transfer service | `6b1e0001-7a3c-4c1e-9d2a-0c0ffee0a1b2` | |
| Control characteristic | `6b1e0002-7a3c-4c1e-9d2a-0c0ffee0a1b2` | write, notify |
| Data characteristic | `6b1e0003-7a3c-4c1e-9d2a-0c0ffee0a1b2` | write without response |

The device advertises the service UUID, so a phone can filter its device list by it.

## Frames

All numbers are little-endian.

Phone to device, on the control characteristic:

| Frame | Bytes |
|---|---|
| START | `0x01`, `u32 size`, `u32 crc32`, `u8 format` (0 GPX, 1 TCX, 2 FIT), `u8 name_len`, name (UTF-8, at most 64 bytes) |
| END | `0x02` |
| ABORT | `0x03` |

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
| ERROR | `0x13`, `u8 code`, `u8 msg_len`, a short English message |

The CRC is CRC-32 as in zip and PNG (reflected, polynomial `0xEDB88320`, check value
`0xCBF43926` for `"123456789"`).

## Error codes

| Code | Meaning | When |
|---|---|---|
| 1 | too large | START announces more than 4 MiB |
| 2 | bad sequence | a DATA frame has the wrong sequence number, or END comes with no transfer |
| 3 | size mismatch | START announces 0 bytes, more data arrives than announced, or END comes early |
| 4 | bad CRC | the bytes received do not match the CRC in START |
| 5 | not a route file | START is malformed or names an unknown format, or the file has fewer than 2 route points |
| 6 | storage full or write failed | the device could not store the file |
| 7 | busy | START while another transfer is running (that transfer carries on) |
| 8 | aborted | the phone sent ABORT |

After any error the device deletes what it received and is ready for a new START. DATA frames that
arrive after an error are ignored.

## A transfer

1. Connect, enable notifications on the control characteristic.
2. Write START. Wait for READY (or ERROR).
3. Write the file in DATA frames of at most `max_payload` bytes. After every 4096 bytes the device
   sends ACK; wait for it before sending more, so a slow storage write never drops frames.
4. Write END. The device checks the size and CRC, reads the file as a route, and saves it under
   `routes/`. It answers ACK and DONE, or ERROR.
5. The rider sees "Route received" on the device and picks Navigate or Later (during a ride, Later is
   preselected and the question closes itself after 10 s).

The device keeps the partial file in `routes/incoming.part` and deletes it on any error, ABORT or
disconnect, so an interrupted transfer starts again from the beginning.

## Saved file names

The name from START becomes the file name: ASCII letters, digits, `-` and `_` are kept, spaces
become `_`, everything else (slashes, dots, accents) is dropped, `_` is trimmed from both ends,
the result is cut to 40 characters and is `route` if nothing is left. If that file exists, `-2`,
`-3` and so on are added before the extension, so a route is never overwritten.
