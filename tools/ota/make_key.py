#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes the key that signs firmware for updates over Wi-Fi. Run once, on your own computer.

  python3 tools/ota/make_key.py            makes ~/.computerhog/update-signing-key.pem
  python3 tools/ota/make_key.py --public   prints the public half of the key you have

The private key never leaves your computer (keep a copy somewhere safe: without it, new
firmware can only be installed over USB). The public half is written to
platform/cc700pro/main/update_key.pub.pem, which goes into the repository so every build
accepts updates signed with your key and nothing else.
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ota_common  # noqa: E402


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--key", default=ota_common.DEFAULT_KEY, help="where the private key goes")
    ap.add_argument("--pub-out", default=ota_common.PUBLIC_KEY, help="where the public key goes")
    ap.add_argument("--public", action="store_true", help="only print the public key of --key")
    a = ap.parse_args(argv)

    if a.public:
        sys.stdout.write(ota_common.public_pem(ota_common.read_key(a.key)).decode())
        return 0
    if os.path.exists(a.key):
        print(f"{a.key} already exists; not replacing it (a new key would stop updates signed "
              "with the old one). Use --public to see its public key.", file=sys.stderr)
        return 1
    private, public = ota_common.new_key_pem()
    os.makedirs(os.path.dirname(a.key), mode=0o700, exist_ok=True)
    fd = os.open(a.key, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "wb") as f:
        f.write(private)
    with open(a.pub_out, "wb") as f:
        f.write(public)
    print(f"private key: {a.key} (keep it secret, keep a backup)")
    print(f"public key:  {a.pub_out}")
    print()
    sys.stdout.write(public.decode())
    return 0


if __name__ == "__main__":
    sys.exit(main())
