#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# From c606-oss (https://github.com/HighwayStar/c606-oss), tools/flash_poc.py at commit
# ec9f1ee6ef88bda847091ef94180399831e63f87. Modified for ComputerHog on 2026-12-13: one board
# (the CC700 Pro) and its image path, esptool 5 command names, --full-backup left to
# first_contact.py, backups read in 1 MB pieces (a single large read fails on this device),
# --restore writes otadata back, and images are checked before writing.
"""Flash the ComputerHog app into the vendor's ota_0 slot without touching the
bootloader, partition table or NVS.

Run tools/device/first_contact.py once before the first flash: it checks the unit
and keeps a verified full backup.

  1. reads the partition table from the device (0x8000, or scans for it)
  2. (unless --no-backup) dumps the regions it is about to modify (ota_0 and
     otadata) to backup-<timestamp>-<name>.bin
  3. writes the image (platform/cc700pro/build/computerhog.bin) at the ota_0 offset
  4. erases otadata so the bootloader falls back to ota_0

--restore <backup folder> writes the saved ota_0 and otadata back, so the unit boots the
same slot as before (the vendor firmware may have been running from ota_1). Any image
is checked as an ESP32-S3 app before it is written.

The partition table is read from the device (on the CC700 Pro ota_0 is at
0x20000, 0x7D0000 bytes).

Restore the vendor firmware later with:
  tools/device/flash_app.py -p PORT --restore backups/<folder>

Requires esptool 5 (pip install -r tools/device/requirements.txt).
"""
import argparse, os, struct, subprocess, sys, tempfile, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import first_contact  # noqa: E402  (image check and the chunked flash read)

DEFAULT_APP = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..",
                           "platform", "cc700pro", "build", "computerhog.bin")

def esptool(port, *args, after="no-reset"):
    cmd = first_contact.command("HOG_ESPTOOL", "esptool") + [
        "--chip", "esp32s3", "-p", port, "--after", after] + list(args)
    print("+", " ".join(cmd))
    subprocess.run(cmd, check=True)

def read_flash(port, off, size, out):
    # With first_contact.py's fallbacks: a plain stub read fails at some addresses on this device.
    data = first_contact.read_region(port, off, size, out, print)
    with open(out, "wb") as f:
        f.write(data)

def parse_parttable(data):
    ents = {}
    for base in [0x8000, 0x7000, 0x9000] + list(range(0, 0x10000, 0x1000)):
        if data[base:base + 2] != b"\xaa\x50":
            continue
        p = base
        while data[p:p + 2] == b"\xaa\x50":
            typ, sub, off, size = struct.unpack("<BBII", data[p + 2:p + 12])
            name = data[p + 12:p + 28].split(b"\0")[0].decode(errors="replace")
            ents[name] = dict(type=typ, sub=sub, off=off, size=size)
            p += 32
        return base, ents
    return None, ents

def restore_files(path):
    """The ota_0 and otadata images of a backup: a first_contact.py folder, or the
    <stamp>-ota_0.bin this script saved (its <stamp>-otadata.bin must sit next to it)."""
    if os.path.isdir(path):
        d = os.path.join(path, "partitions")
        return os.path.join(d, "ota_0.bin"), os.path.join(d, "otadata.bin")
    if path.endswith("-ota_0.bin"):
        return path, path[:-len("-ota_0.bin")] + "-otadata.bin"
    sys.exit(f"{path}: give the backup folder from first_contact.py, or a <stamp>-ota_0.bin "
             "saved by this script with its <stamp>-otadata.bin next to it")

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-p", "--port", required=True)
    ap.add_argument("--app", help="firmware image (default: platform/cc700pro/build/computerhog.bin)")
    ap.add_argument("--no-backup", action="store_true")
    ap.add_argument("--restore", metavar="BACKUP",
                    help="put the stock firmware back: ota_0 and otadata from a backup folder")
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()

    otadata_img = None
    if a.restore:
        img, otadata_img = restore_files(a.restore)
        for f in (img, otadata_img):
            if not os.path.exists(f):
                sys.exit(f"{f} not found")
    else:
        img = a.app or DEFAULT_APP
        if not os.path.exists(img):
            sys.exit(f"{img} not found (build first: tools/build_firmware.sh)")
    data = open(img, "rb").read()
    if not (a.restore and data.count(0xFF) == len(data)):  # a backed-up ota_0 may be empty
        problem = first_contact.check_image(data, img)
        if problem:
            sys.exit(f"not an ESP32-S3 app image, refusing to write it: {problem}")

    with tempfile.TemporaryDirectory() as td:
        pt = os.path.join(td, "pt.bin")
        read_flash(a.port, 0, 0x10000, pt)
        base, ents = parse_parttable(open(pt, "rb").read())
    if base is None:
        sys.exit("no partition table found in the first 64 KB - refusing to guess")
    print(f"partition table @ {base:#x}:")
    for n, e in ents.items():
        print(f"  {n:16s} type={e['type']} sub={e['sub']:#04x} off={e['off']:#09x} size={e['size']:#09x}")

    app_slot = ents.get("ota_0") or ents.get("factory") or ents.get("app0")
    if not app_slot or app_slot["type"] != 0:
        sys.exit("no ota_0/factory app partition found")
    otadata = next((e for e in ents.values() if e["type"] == 1 and e["sub"] == 0), None)
    if otadata_img and (not otadata or os.path.getsize(otadata_img) != otadata["size"]):
        sys.exit(f"{otadata_img} does not match this device's otadata partition")

    sz = len(data)
    if sz > app_slot["size"]:
        sys.exit(f"{img} ({sz} bytes) does not fit into the app slot ({app_slot['size']} bytes)")
    if otadata_img:
        then = f" and write {otadata_img} to otadata @ {otadata['off']:#x}"
    elif otadata:
        then = f" and erase otadata @ {otadata['off']:#x}"
    else:
        then = " (no otadata partition)"
    print(f"\nwill write {img} ({sz} bytes) to {app_slot['off']:#x}" + then)
    if a.dry_run:
        return

    if not a.no_backup:
        # In 1 MB reads with the same fallbacks as first_contact.py: one stub read of all of
        # ota_0 fails at 0x5BE000 on this device.
        stamp = time.strftime("backup-%Y%m%d-%H%M%S")
        regions = [("ota_0", app_slot)] + ([("otadata", otadata)] if otadata else [])
        for name, e in regions:
            out = f"{stamp}-{name}.bin"
            print(f"\nbackup {name} -> {out}")
            saved = bytearray()
            for off in range(e["off"], e["off"] + e["size"], first_contact.CHUNK):
                size = min(first_contact.CHUNK, e["off"] + e["size"] - off)
                saved += first_contact.read_region(a.port, off, size, out + ".part", print)
                if os.path.exists(out + ".part"):
                    os.remove(out + ".part")
            with open(out, "wb") as f:
                f.write(saved)

    esptool(a.port, "write-flash", hex(app_slot["off"]), img)
    if otadata_img:
        esptool(a.port, "write-flash", hex(otadata["off"]), otadata_img)
    elif otadata:
        esptool(a.port, "erase-region", hex(otadata["off"]), hex(otadata["size"]))
    esptool(a.port, "chip-id", after="hard-reset")
    print("\ndone - device reset")

if __name__ == "__main__":
    main()
