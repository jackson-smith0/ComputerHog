#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Signs a firmware image for updates over Wi-Fi: writes <image>.sig next to it.

  python3 tools/ota/sign.py platform/cc700pro/build/computerhog.bin

The key comes from the OTA_SIGNING_KEY environment variable (the release workflow) or
--key (default ~/.computerhog/update-signing-key.pem). The signature is checked against
platform/cc700pro/main/update_key.pub.pem, the key the firmware has built in.
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ota_common  # noqa: E402


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("image")
    ap.add_argument("--key", default=ota_common.DEFAULT_KEY)
    ap.add_argument("--pub", default=ota_common.PUBLIC_KEY, help="public key to check the signature with")
    ap.add_argument("-o", "--out", help="signature file (default <image>.sig)")
    a = ap.parse_args(argv)

    with open(a.image, "rb") as f:
        data = f.read()
    problem = ota_common.image_problem(data)
    if problem:
        print(f"{a.image}: {problem}", file=sys.stderr)
        return 1
    sig = ota_common.sign(ota_common.read_key(a.key), data)
    with open(a.pub, "rb") as f:
        if not ota_common.verify(f.read(), data, sig):
            print(f"the key does not match {a.pub}: the firmware would refuse this image", file=sys.stderr)
            return 1
    out = a.out or a.image + ".sig"
    with open(out, "wb") as f:
        f.write(sig)
    print(f"signed {ota_common.image_version(data)}: {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
