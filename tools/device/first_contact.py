#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""First contact with a Geoid CC700 Pro, before anything is ever written to it.

Read only: this script never writes, erases or burns anything on the device.

  1. Chip: an ESP32-S3 with 8 MB embedded PSRAM and 16 MB flash.
  2. Security: secure boot off, flash encryption off, download mode not disabled
     (eFuses, read with espefuse). A unit that fails here is locked: return it.
  3. Backup: the whole 16 MB flash, read 1 MB at a time. A piece the esptool flasher
     stub cannot read (c606-oss saw this at 0x5BE000 on a CC700 Pro) is read again in
     64 KB pieces, and any 64 KB the stub still fails on is read through the ROM
     loader (--no-stub).
  4. Verify: every partition of the backup against the device by MD5 on the chip
     (esptool verify-flash). nvs is allowed to differ, as the vendor firmware rewrites
     it while running; everything else must match. The bootloader and both app slots
     are checked as ESP32-S3 images (checksum and SHA-256).
  5. Writes flash-16MB.bin, one file per partition, efuse.json, SHA256SUMS and
     report.txt into backups/<date>-<MAC>/, notes which app slot the vendor
     firmware boots from, then resets the device back into its vendor firmware.

Needs esptool 5.3 or newer (pip install -r tools/device/requirements.txt) and a USB-C data cable.

  python3 tools/device/first_contact.py -p /dev/ttyACM0      (macOS: /dev/cu.usbmodem*, Windows: COM5)

Exit status 0 means every check passed and the backup is verified. Keep the backup
folder somewhere safe (two copies): it is the only way back to the stock firmware.
For tests, HOG_ESPTOOL and HOG_ESPEFUSE replace the esptool and espefuse commands.
"""
import argparse
import binascii
import datetime
import hashlib
import json
import os
import re
import shlex
import struct
import subprocess
import sys

FLASH_SIZE = 16 * 1024 * 1024
PSRAM_MB = 8
CHUNK = 1024 * 1024
PIECE = 64 * 1024
ESP32S3_CHIP_ID = 9
# Partitions the vendor firmware may rewrite between the backup and the check.
MAY_CHANGE = {"nvs"}
# espefuse writes each eFuse's raw bits into its JSON summary from esptool 5.3 on.
MIN_ESPTOOL = (5, 3)


class Failed(Exception):
    pass


def command(env_name, module):
    override = os.environ.get(env_name)
    return shlex.split(override) if override else [sys.executable, "-m", module]


def run(cmd, quiet=False):
    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if not quiet and proc.returncode != 0:
        print(proc.stdout)
    return proc.returncode, proc.stdout


def esptool(port, *args, stub=True, after="no-reset"):
    cmd = command("HOG_ESPTOOL", "esptool") + ["--chip", "esp32s3", "-p", port,
                                                "--before", "default-reset", "--after", after]
    if not stub:
        cmd.append("--no-stub")
    return cmd + list(args)


# ---------------------------------------------------------------- parsing

def parse_chip(text):
    """Facts from esptool flash-id output."""
    info = {}
    m = re.search(r"Chip type:\s*(.+)", text) or re.search(r"Chip is (.+)", text)
    info["chip"] = m.group(1).strip() if m else None
    m = re.search(r"Features:\s*(.+)", text)
    info["features"] = m.group(1).strip() if m else ""
    m = re.search(r"Embedded PSRAM (\d+)MB", info["features"])
    info["psram_mb"] = int(m.group(1)) if m else 0
    m = re.search(r"Detected flash size:\s*(\d+)MB", text)
    info["flash_mb"] = int(m.group(1)) if m else 0
    m = re.search(r"MAC:\s*([0-9a-fA-F:]{17})", text)
    info["mac"] = m.group(1).lower() if m else None
    return info


def check_chip(info):
    problems = []
    if not info["chip"] or "ESP32-S3" not in info["chip"]:
        problems.append(f"chip is {info['chip'] or 'unknown'}, expected an ESP32-S3")
    if info["psram_mb"] != PSRAM_MB:
        problems.append(f"embedded PSRAM is {info['psram_mb'] or 'missing'} MB, expected {PSRAM_MB} MB")
    if info["flash_mb"] != FLASH_SIZE // (1024 * 1024):
        problems.append(f"flash is {info['flash_mb'] or 'unknown'} MB, expected 16 MB")
    return problems


def raw(efuses, name):
    e = efuses.get(name)
    if e is None:
        raise Failed(f"eFuse {name} missing from the espefuse summary")
    if "raw_value" not in e:
        # Never guess 0 here: that would pass a locked unit.
        raise Failed(f"eFuse {name} has no raw value: espefuse is too old, "
                     "pip install -r tools/device/requirements.txt")
    return int(str(e["raw_value"]), 0)


def parse_version(text):
    m = re.search(r"(\d+)\.(\d+)(?:\.(\d+))?", text)
    return tuple(int(g or 0) for g in m.groups()) if m else None


def otadata_slot(otadata, app_count):
    """Which ota_N the bootloader picks from the otadata partition, or None when no entry is
    valid (it then boots ota_0). Same rules as ESP-IDF's bootloader: the valid entry with the
    highest sequence number wins, and slot = (seq - 1) % number of OTA slots."""
    best = None
    for base in (0, 0x1000):
        entry = otadata[base:base + 32]
        if len(entry) < 32:
            continue
        seq, = struct.unpack("<I", entry[0:4])
        state, crc = struct.unpack("<II", entry[24:32])
        if seq in (0, 0xFFFFFFFF) or state in (3, 4):  # empty, INVALID or ABORTED
            continue
        if binascii.crc32(entry[0:4], 0xFFFFFFFF) != crc:
            continue
        if best is None or seq > best:
            best = seq
    if best is None or app_count == 0:
        return None
    return (best - 1) % app_count


def check_security(efuses):
    """Problems that make the unit unusable for custom firmware, and notes that do not."""
    problems, notes = [], []
    if raw(efuses, "SECURE_BOOT_EN"):
        problems.append("secure boot is on (SECURE_BOOT_EN)")
    if bin(raw(efuses, "SPI_BOOT_CRYPT_CNT")).count("1") % 2 == 1:
        problems.append("flash encryption is on (SPI_BOOT_CRYPT_CNT has an odd number of bits)")
    if raw(efuses, "DIS_DOWNLOAD_MODE"):
        problems.append("download mode is disabled (DIS_DOWNLOAD_MODE)")
    if raw(efuses, "ENABLE_SECURITY_DOWNLOAD"):
        problems.append("secure download mode is on (ENABLE_SECURITY_DOWNLOAD)")
    for name in ("DIS_USB_JTAG", "DIS_PAD_JTAG", "DIS_USB_SERIAL_JTAG"):
        if name in efuses and raw(efuses, name):
            notes.append(f"{name} is set")
    for i in range(6):
        e = efuses.get(f"KEY_PURPOSE_{i}")
        if e and str(e.get("value")) not in ("USER", "0"):
            notes.append(f"KEY_PURPOSE_{i} is {e.get('value')}")
    return problems, notes


def parse_partitions(flash):
    """Partition table entries (name, type, subtype, offset, size) from a flash image."""
    for base in [0x8000] + list(range(0, 0x10000, 0x1000)):
        if flash[base:base + 2] != b"\xaa\x50":
            continue
        out, p = [], base
        while flash[p:p + 2] == b"\xaa\x50":
            typ, sub, off, size = struct.unpack("<BBII", flash[p + 2:p + 12])
            name = flash[p + 12:p + 28].split(b"\0")[0].decode(errors="replace")
            out.append(dict(name=name, type=typ, sub=sub, off=off, size=size))
            p += 32
        return base, out
    return None, []


def check_image(data, what):
    """Checks an ESP32-S3 image (bootloader or app): header, segment checksum and the SHA-256
    appended by the build. Returns None if it is good, else the problem."""
    if len(data) < 24 or data[0] != 0xE9:
        return f"{what}: no image header (first byte {data[:1].hex() or 'missing'})"
    segments = data[1]
    chip_id = struct.unpack("<H", data[12:14])[0]
    hash_appended = data[23]
    if chip_id != ESP32S3_CHIP_ID:
        return f"{what}: image is for chip id {chip_id}, not the ESP32-S3"
    if not 1 <= segments <= 16:
        return f"{what}: {segments} segments"
    pos, checksum = 24, 0xEF
    for _ in range(segments):
        if pos + 8 > len(data):
            return f"{what}: truncated segment header"
        _, length = struct.unpack("<II", data[pos:pos + 8])
        pos += 8
        if pos + length > len(data):
            return f"{what}: truncated segment"
        for b in data[pos:pos + length]:
            checksum ^= b
        pos += length
    pos += 15 - (pos % 16)  # the checksum byte ends a 16-byte block
    if pos >= len(data):
        return f"{what}: no checksum byte"
    if data[pos] != checksum:
        return f"{what}: checksum {data[pos]:#04x}, expected {checksum:#04x}"
    end = pos + 1
    if hash_appended:
        if end + 32 > len(data):
            return f"{what}: no SHA-256"
        if hashlib.sha256(data[:end]).digest() != data[end:end + 32]:
            return f"{what}: SHA-256 does not match"
    return None


# ---------------------------------------------------------------- device steps

def read_region(port, off, size, path, log):
    code, out = run(esptool(port, "read-flash", hex(off), hex(size), path), quiet=True)
    if code == 0 and os.path.exists(path) and os.path.getsize(path) == size:
        with open(path, "rb") as f:
            return f.read()
    log(f"  the flasher stub could not read {off:#x}+{size:#x}; reading it in 64 KB pieces")
    data = bytearray()
    for p in range(off, off + size, PIECE):
        piece = path + ".piece"
        n = min(PIECE, off + size - p)  # the last piece of a region that is not 64 KB aligned
        code, out = run(esptool(port, "read-flash", hex(p), hex(n), piece), quiet=True)
        if code != 0:
            log(f"  {p:#x}: stub failed again, reading through the ROM loader (slow)")
            code, out = run(esptool(port, "read-flash", hex(p), hex(n), piece, stub=False), quiet=True)
            if code != 0:
                print(out)
                raise Failed(f"could not read flash at {p:#x}, even without the stub")
        with open(piece, "rb") as f:
            chunk = f.read()
        if len(chunk) != n:
            raise Failed(f"short read at {p:#x}")
        data += chunk
        os.remove(piece)
    return bytes(data)


def regions(table_at, parts):
    """Everything in the flash, partition by partition, with the gaps named too."""
    out = [dict(name="bootloader", off=0, size=table_at),
           dict(name="partition-table", off=table_at, size=0x1000)]
    pos = table_at + 0x1000
    for p in sorted(parts, key=lambda p: p["off"]):
        if p["off"] > pos:
            out.append(dict(name=f"gap-{pos:#x}", off=pos, size=p["off"] - pos))
        out.append(dict(name=p["name"], off=p["off"], size=p["size"]))
        pos = max(pos, p["off"] + p["size"])
    if pos < FLASH_SIZE:
        out.append(dict(name=f"gap-{pos:#x}", off=pos, size=FLASH_SIZE - pos))
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("-p", "--port", required=True, help="serial port, e.g. /dev/ttyACM0 or COM5")
    ap.add_argument("--out", default="backups", help="folder for the backup (default: backups)")
    a = ap.parse_args(argv)
    lines = []
    folder = None

    def log(msg=""):
        print(msg)
        lines.append(msg)

    try:
        code, out = run(command("HOG_ESPTOOL", "esptool") + ["version"], quiet=True)
        version = parse_version(out) if code == 0 else None
        if version is None:
            raise Failed("esptool is not installed: pip install -r tools/device/requirements.txt")
        if version[:2] < MIN_ESPTOOL:
            raise Failed(f"esptool {'.'.join(map(str, version))} is too old (5.3 or newer needed): "
                         "pip install -r tools/device/requirements.txt")
        log("1. Chip")
        code, out = run(esptool(a.port, "flash-id"))
        if code != 0:
            raise Failed("esptool could not talk to the device. Is it on, on a data cable, and "
                         "is no other program using the port?")
        chip = parse_chip(out)
        log(f"  {chip['chip']}; {chip['features']}; flash {chip['flash_mb']} MB; MAC {chip['mac']}")
        problems = check_chip(chip)
        if problems:
            raise Failed("unexpected hardware: " + "; ".join(problems))
        log("  ok: ESP32-S3, 8 MB PSRAM, 16 MB flash")

        stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
        folder = os.path.join(a.out, stamp + "-" + (chip["mac"] or "unknown").replace(":", ""))
        os.makedirs(os.path.join(folder, "partitions"), exist_ok=True)

        log("2. Security")
        efuse_path = os.path.join(folder, "efuse.json")
        code, out = run(command("HOG_ESPEFUSE", "espefuse") + [
            "--chip", "esp32s3", "-p", a.port, "summary", "--format", "json", "--file", efuse_path])
        if code != 0 or not os.path.exists(efuse_path):
            raise Failed("espefuse could not read the eFuses")
        with open(efuse_path) as f:
            efuses = json.load(f)
        problems, notes = check_security(efuses)
        for n in notes:
            log(f"  note: {n}")
        if problems:
            raise Failed("this unit is locked, return it: " + "; ".join(problems))
        log("  ok: secure boot off, flash encryption off, download mode on")

        log("3. Backup of all 16 MB (a few minutes)")
        flash = bytearray()
        for off in range(0, FLASH_SIZE, CHUNK):
            log(f"  reading {off:#09x} ({off // CHUNK + 1}/{FLASH_SIZE // CHUNK})")
            chunk_path = os.path.join(folder, "chunk.bin")
            flash += read_region(a.port, off, CHUNK, chunk_path, log)
            if os.path.exists(chunk_path):
                os.remove(chunk_path)
        image_path = os.path.join(folder, "flash-16MB.bin")
        with open(image_path, "wb") as f:
            f.write(flash)

        log("4. Verify")
        base, parts = parse_partitions(flash)
        if base is None:
            raise Failed("no partition table in the backup; the read went wrong")
        for p in parts:
            log(f"  {p['name']:<10} type {p['type']} sub {p['sub']:#04x} at {p['off']:#09x}, {p['size']:#09x} bytes")
        failed = []
        for r in regions(base, parts):
            path = os.path.join(folder, "partitions", r["name"] + ".bin")
            with open(path, "wb") as f:
                f.write(flash[r["off"]:r["off"] + r["size"]])
            code, out = run(esptool(a.port, "verify-flash", hex(r["off"]), path), quiet=True)
            if code != 0:
                # A stub or port problem fails the same way as a mismatch: ask the ROM loader too.
                code, out = run(esptool(a.port, "verify-flash", hex(r["off"]), path, stub=False), quiet=True)
            if code == 0:
                log(f"  {r['name']:<10} matches the device")
            elif r["name"] in MAY_CHANGE:
                log(f"  {r['name']:<10} differs: the running vendor firmware rewrites it, expected")
            else:
                log(f"  {r['name']:<10} DIFFERS from the device")
                failed.append(r["name"])
        if failed:
            raise Failed("the backup does not match the device in " + ", ".join(failed) + "; run again")
        apps = [p for p in parts if p["type"] == 0]
        ota = [p for p in parts if p["type"] == 0 and 0x10 <= p["sub"] < 0x20]
        od = next((p for p in parts if p["type"] == 1 and p["sub"] == 0), None)
        if od:
            slot = otadata_slot(bytes(flash[od["off"]:od["off"] + od["size"]]), len(ota))
            running = f"ota_{slot}" if slot is not None else "ota_0 (otadata empty)"
            log(f"  the vendor firmware boots from {running}")
        boot_problem = check_image(bytes(flash[0:base]), "bootloader")
        if boot_problem:
            raise Failed(boot_problem)
        log("  bootloader image is valid")
        for p in apps:
            data = bytes(flash[p["off"]:p["off"] + p["size"]])
            if data.count(0xFF) == len(data):
                log(f"  {p['name']} is empty")
                continue
            problem = check_image(data, p["name"])
            if problem:
                raise Failed(problem)
            log(f"  {p['name']} image is valid")
        if not any(flash[p["off"]] == 0xE9 for p in apps):
            raise Failed("no app image in the backup")

        sums = []
        for root, _, files in os.walk(folder):
            for name in sorted(files):
                if name in ("SHA256SUMS", "report.txt"):
                    continue
                path = os.path.join(root, name)
                with open(path, "rb") as f:
                    sums.append(f"{hashlib.sha256(f.read()).hexdigest()}  {os.path.relpath(path, folder)}")
        with open(os.path.join(folder, "SHA256SUMS"), "w") as f:
            f.write("\n".join(sorted(sums, key=lambda s: s.split("  ")[1])) + "\n")

        log("5. Done: every check passed and the backup is verified")
        log(f"  {os.path.abspath(folder)}")
        log("  Copy this folder somewhere safe, twice. Restore the stock firmware later with:")
        log(f"  python3 tools/device/flash_app.py -p {a.port} --restore {folder}")
        with open(os.path.join(folder, "report.txt"), "w") as f:
            f.write("\n".join(lines) + "\n")
        run(esptool(a.port, "flash-id", after="hard-reset"), quiet=True)
        return 0
    except Failed as e:
        log(f"STOP: {e}")
        log("Nothing was written to the device.")
        if folder:
            with open(os.path.join(folder, "report.txt"), "w") as f:
                f.write("\n".join(lines) + "\n")
        return 1


if __name__ == "__main__":
    sys.exit(main())
