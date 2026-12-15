#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Sends firmware to the unit over Wi-Fi, from a computer on the same network.

On the unit: Settings > Updates > Send from computer (it shows its address). Then:

  python3 tools/ota/push.py computerhog.bin                 finds the unit and sends it
  python3 tools/ota/push.py computerhog.bin --host 192.168.1.42

The image is signed here with your key (~/.computerhog/update-signing-key.pem) unless a
signature is given with --sig (a release's computerhog.bin.sig). The unit checks the
signature and the image, writes it to its spare slot and offers "Restart now"; if the new
firmware does not start properly, the unit goes back to the one it had.
"""
import argparse
import base64
import http.client
import json
import os
import socket
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ota_common  # noqa: E402

PUSH_PORT = 8032
DISCOVERY_PORT = 8033


def find_unit(timeout=3.0, port=DISCOVERY_PORT, broadcast="255.255.255.255"):
    """Asks the local network for a unit that is waiting; returns (address, reply) or None."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    s.settimeout(0.5)
    try:
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            s.sendto(b"computerhog?", (broadcast, port))
            try:
                data, (addr, _) = s.recvfrom(256)
            except socket.timeout:
                continue
            if data.startswith(b"computerhog "):
                return addr, data.decode(errors="replace")
    finally:
        s.close()
    return None


def push(host, data, signature, port=PUSH_PORT, out=None):
    """Sends the image; returns (ok, message from the unit)."""
    out = out or sys.stdout
    c = http.client.HTTPConnection(host, port, timeout=120)
    c.putrequest("POST", "/update")
    c.putheader("Content-Type", "application/octet-stream")
    c.putheader("Content-Length", str(len(data)))
    c.putheader("X-Signature", base64.b64encode(signature).decode())
    c.endheaders()
    chunk = 16 * 1024
    last = -1
    for i in range(0, len(data), chunk):
        c.send(data[i:i + chunk])
        pct = (i + len(data[i:i + chunk])) * 100 // len(data)
        if pct // 10 != last // 10:
            print(f"  sent {pct}%", file=out, flush=True)
            last = pct
    print("  checking on the unit...", file=out, flush=True)
    r = c.getresponse()
    body = r.read().decode(errors="replace").strip()
    c.close()
    return r.status == 200, body


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("image", nargs="?", default=ota_common.DEFAULT_IMAGE)
    ap.add_argument("--host", help="the unit's address, as Settings > Updates shows it")
    ap.add_argument("--key", default=ota_common.DEFAULT_KEY, help="signing key")
    ap.add_argument("--sig", help="use this signature instead of signing here")
    ap.add_argument("--port", type=int, default=PUSH_PORT, help=argparse.SUPPRESS)
    a = ap.parse_args(argv)

    with open(a.image, "rb") as f:
        data = f.read()
    problem = ota_common.image_problem(data)
    if problem:
        print(f"{a.image}: {problem}", file=sys.stderr)
        return 1
    if a.sig:
        with open(a.sig, "rb") as f:
            signature = f.read()
    else:
        signature = ota_common.sign(ota_common.read_key(a.key), data)
    print(f"image: {a.image} ({ota_common.image_version(data)}, {len(data) // 1024} KB)")

    host = a.host
    if not host:
        print("looking for the unit (Settings > Updates > Send from computer)...")
        found = find_unit()
        if not found:
            print("No unit answered. Check it shows 'Waiting for computer' and is on the same "
                  "Wi-Fi as this computer, or pass --host with the address it shows.", file=sys.stderr)
            return 1
        host = found[0]
    try:
        c = http.client.HTTPConnection(host, a.port, timeout=10)
        c.request("GET", "/info")
        info = json.loads(c.getresponse().read() or b"{}")
        c.close()
        print(f"unit: {host}, running {info.get('version', '?')}")
        ok, message = push(host, data, signature, a.port)
    except OSError as e:
        print(f"could not reach the unit at {host}:{a.port}: {e}", file=sys.stderr)
        return 1
    print(message)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
