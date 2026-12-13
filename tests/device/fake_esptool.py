#!/usr/bin/env python3
"""Stands in for esptool and espefuse in test_first_contact.py. The "device" is a flash image
file plus a few FAKE_* environment variables:
  FAKE_FLASH         16 MB flash image
  FAKE_PSRAM         embedded PSRAM in MB (default 8)
  FAKE_EFUSE         JSON object of eFuse raw values to change, e.g. {"SECURE_BOOT_EN": "0x1"}
  FAKE_STUB_BAD      address whose 4 KB sector the flasher stub cannot read (as c606-oss saw)
  FAKE_FLIP_READ     address where read-flash returns a wrong byte (a bad transfer)
  FAKE_NVS_CHANGED   the vendor firmware rewrote nvs after the backup
  FAKE_LOG           file to append each command line to
"""
import hashlib, json, os, sys

def main():
    args = sys.argv[1:]
    if os.environ.get("FAKE_LOG"):
        with open(os.environ["FAKE_LOG"], "a") as f:
            f.write(" ".join(args) + "\n")
    if args and args[0] == "efuse":
        return efuse(args[1:])
    stub = "--no-stub" not in args
    words = [a for a in args if a != "--no-stub"]
    i = 0
    while i < len(words) and words[i].startswith("-"):
        i += 2
    cmd, rest = words[i], words[i + 1:]
    flash = open(os.environ["FAKE_FLASH"], "rb").read()
    print("Connected to ESP32-S3 on /dev/fake:")
    print("Chip type:          ESP32-S3 (QFN56) (revision v0.2)")
    psram = int(os.environ.get("FAKE_PSRAM", "8"))
    print("Features:           Wi-Fi, BT 5 (LE), Dual Core + LP Core, 240MHz, Embedded PSRAM %dMB (AP_3v3)" % psram)
    print("MAC:                aa:bb:cc:dd:ee:ff")
    if cmd == "flash-id":
        print("Detected flash size: %dMB" % (len(flash) // (1024 * 1024)))
        return 0
    if cmd == "read-flash":
        off, size, out = int(rest[0], 0), int(rest[1], 0), rest[2]
        bad = os.environ.get("FAKE_STUB_BAD")
        if stub and bad and off <= int(bad, 0) < off + size:
            print("A fatal error occurred: Packet content transfer stopped")
            return 2
        data = bytearray(flash[off:off + size])
        flip = os.environ.get("FAKE_FLIP_READ")
        if flip and off <= int(flip, 0) < off + size:
            data[int(flip, 0) - off] ^= 0x40
        open(out, "wb").write(data)
        return 0
    if cmd == "verify-flash":
        off, path = int(rest[0], 0), rest[1]
        want = open(path, "rb").read()
        have = flash[off:off + len(want)]
        if os.environ.get("FAKE_NVS_CHANGED") and off == 0x9000:
            have = bytes([have[0] ^ 1]) + have[1:]
        ok = hashlib.md5(have).digest() == hashlib.md5(want).digest()
        print("Verification successful (digest matched)." if ok else "Verification failed (digest mismatch).")
        return 0 if ok else 2
    print("fake esptool: unknown command " + cmd)
    return 2

def efuse(args):
    path = args[args.index("--file") + 1]
    fuses = {name: {"raw_value": "0x0", "value": False} for name in (
        "SECURE_BOOT_EN", "SPI_BOOT_CRYPT_CNT", "DIS_DOWNLOAD_MODE", "ENABLE_SECURITY_DOWNLOAD",
        "DIS_USB_JTAG", "DIS_PAD_JTAG", "DIS_USB_SERIAL_JTAG")}
    for i in range(6):
        fuses["KEY_PURPOSE_%d" % i] = {"raw_value": "0x0", "value": "USER"}
    for name, raw in json.loads(os.environ.get("FAKE_EFUSE", "{}")).items():
        fuses[name]["raw_value"] = raw
    json.dump(fuses, open(path, "w"))
    return 0

if __name__ == "__main__":
    sys.exit(main())
