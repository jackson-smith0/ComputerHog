#!/usr/bin/env python3
"""tools/device/first_contact.py against a fake device (fake_esptool.py)."""
import hashlib
import json
import os
import shlex
import binascii
import struct
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SCRIPT = os.path.join(ROOT, "tools", "device", "first_contact.py")
FLASH_APP = os.path.join(ROOT, "tools", "device", "flash_app.py")
FAKE = os.path.join(HERE, "fake_esptool.py")
MB = 1024 * 1024

# The CC700 Pro's vendor layout (c606-oss HARDWARE.md).
PARTS = [("nvs", 1, 0x02, 0x9000, 0x4000), ("otadata", 1, 0x00, 0xD000, 0x2000),
         ("phy_init", 1, 0x01, 0xF000, 0x1000), ("coredump", 1, 0x03, 0x10000, 0x10000),
         ("ota_0", 0, 0x10, 0x20000, 0x7D0000), ("ota_1", 0, 0x11, 0x7F0000, 0x7D0000)]


def esp_image(payload, chip_id=9):
    """A minimal ESP32-S3 image: one segment, checksum and the appended SHA-256."""
    payload = payload + b"\0" * (-len(payload) % 4)
    head = bytes([0xE9, 1, 2, 0x4F]) + struct.pack("<I", 0x40370000)
    ext = bytes([0xEE, 0, 0, 0]) + struct.pack("<H", chip_id) + bytes([0]) + b"\0" * 2 + b"\xff\xff" + b"\0" * 4 + bytes([1])
    img = head + ext + struct.pack("<II", 0x3FC90000, len(payload)) + payload
    checksum = 0xEF
    for b in payload:
        checksum ^= b
    img += b"\0" * (15 - len(img) % 16) + bytes([checksum])
    return img + hashlib.sha256(img).digest()


def otadata_entry(seq):
    head = struct.pack("<I", seq) + b"\xff" * 20 + struct.pack("<I", 2)  # state VALID
    return head + struct.pack("<I", binascii.crc32(head[0:4], 0xFFFFFFFF))


def flash_image(app=None, ota_seq=None):
    flash = bytearray(b"\xff" * (16 * MB))
    boot = esp_image(b"bootloader" * 100)
    flash[0:len(boot)] = boot
    table = b""
    for name, typ, sub, off, size in PARTS:
        table += b"\xaa\x50" + struct.pack("<BBII", typ, sub, off, size) + name.encode().ljust(16, b"\0") + b"\0" * 4
    flash[0x8000:0x8000 + len(table)] = table
    flash[0x9000:0x9100] = bytes(range(256))  # some nvs content
    app = app if app is not None else esp_image(os.urandom(200000))
    flash[0x20000:0x20000 + len(app)] = app
    if ota_seq is not None:
        flash[0xD000:0xD000 + 32] = otadata_entry(ota_seq)
        flash[0x7F0000:0x7F0000 + len(app)] = app
    return flash


class FirstContact(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        self.flash = flash_image()
        self.env = dict(os.environ)
        self.env["FAKE_FLASH"] = os.path.join(self.dir, "device.bin")
        self.env["FAKE_LOG"] = os.path.join(self.dir, "commands.log")
        self.env["HOG_ESPTOOL"] = shlex.join([sys.executable, FAKE])
        self.env["HOG_ESPEFUSE"] = shlex.join([sys.executable, FAKE, "efuse"])

    def tearDown(self):
        self.tmp.cleanup()

    def run_script(self, **fake):
        with open(self.env["FAKE_FLASH"], "wb") as f:
            f.write(self.flash)
        env = dict(self.env, **fake)
        out = os.path.join(self.dir, "backups")
        p = subprocess.run([sys.executable, SCRIPT, "-p", "/dev/fake", "--out", out], env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=600)
        folders = os.listdir(out) if os.path.isdir(out) else []
        return p.returncode, p.stdout, os.path.join(out, folders[0]) if folders else None

    def commands(self):
        with open(self.env["FAKE_LOG"]) as f:
            return f.read()

    def assert_never_wrote(self):
        for word in ("write-flash", "erase", "burn", "write_flash"):
            self.assertNotIn(word, self.commands())

    def test_good_unit_gives_verified_backup(self):
        code, out, folder = self.run_script()
        self.assertEqual(code, 0, out)
        with open(os.path.join(folder, "flash-16MB.bin"), "rb") as f:
            self.assertEqual(f.read(), bytes(self.flash))
        with open(os.path.join(folder, "partitions", "ota_0.bin"), "rb") as f:
            self.assertEqual(f.read(), bytes(self.flash[0x20000:0x20000 + 0x7D0000]))
        self.assertTrue(os.path.exists(os.path.join(folder, "efuse.json")))
        self.assertIn("ota_0 image is valid", out)
        self.assertIn("ota_1 is empty", out)
        with open(os.path.join(folder, "SHA256SUMS")) as f:
            sums = f.read()
        self.assertIn("flash-16MB.bin", sums)
        self.assertIn(hashlib.sha256(bytes(self.flash)).hexdigest(), sums)
        self.assertIn("every check passed", open(os.path.join(folder, "report.txt")).read())
        self.assert_never_wrote()
        self.assertIn("--after hard-reset", self.commands().splitlines()[-1])

    def test_sector_the_stub_cannot_read_comes_through_the_rom_loader(self):
        code, out, folder = self.run_script(FAKE_STUB_BAD="0x5BE000")
        self.assertEqual(code, 0, out)
        with open(os.path.join(folder, "flash-16MB.bin"), "rb") as f:
            self.assertEqual(f.read(), bytes(self.flash))
        no_stub = [l for l in self.commands().splitlines() if "--no-stub" in l]
        self.assertEqual(len(no_stub), 1)
        self.assertIn("0x5b0000 0x10000", no_stub[0])

    def test_nvs_rewritten_by_the_vendor_firmware_is_allowed(self):
        code, out, _ = self.run_script(FAKE_NVS_CHANGED="1")
        self.assertEqual(code, 0, out)
        self.assertIn("nvs        differs", out)

    def test_bad_transfer_fails_verification(self):
        code, out, _ = self.run_script(FAKE_FLIP_READ="0x300000")
        self.assertEqual(code, 1, out)
        self.assertIn("DIFFERS", out)
        self.assertIn("ota_0", out.splitlines()[-2])

    def test_secure_boot_stops_before_the_backup(self):
        code, out, folder = self.run_script(FAKE_EFUSE=json.dumps({"SECURE_BOOT_EN": "0x1"}))
        self.assertEqual(code, 1, out)
        self.assertIn("locked, return it", out)
        self.assertNotIn("read-flash", self.commands())
        self.assertFalse(os.path.exists(os.path.join(folder, "flash-16MB.bin")))

    def test_flash_encryption_stops(self):
        code, out, _ = self.run_script(FAKE_EFUSE=json.dumps({"SPI_BOOT_CRYPT_CNT": "0x1"}))
        self.assertEqual(code, 1, out)
        self.assertIn("flash encryption is on", out)
        # two bits set: encryption was turned on and off again
        code, out, _ = self.run_script(FAKE_EFUSE=json.dumps({"SPI_BOOT_CRYPT_CNT": "0x3"}))
        self.assertEqual(code, 0, out)

    def test_wrong_psram_stops(self):
        code, out, _ = self.run_script(FAKE_PSRAM="2")
        self.assertEqual(code, 1, out)
        self.assertIn("PSRAM is 2 MB, expected 8 MB", out)
        self.assertNotIn("read-flash", self.commands())

    def test_espefuse_without_raw_values_never_passes(self):
        code, out, _ = self.run_script(FAKE_NO_RAW="1")
        self.assertEqual(code, 1, out)
        self.assertIn("has no raw value", out)
        self.assertNotIn("read-flash", self.commands())

    def test_old_esptool_stops_first(self):
        code, out, _ = self.run_script(FAKE_VERSION="5.2.0")
        self.assertEqual(code, 1, out)
        self.assertIn("esptool 5.2.0 is too old", out)
        self.assertNotIn("flash-id", self.commands())

    def test_verify_retries_through_the_rom_loader(self):
        code, out, _ = self.run_script(FAKE_VERIFY_STUB="1")
        self.assertEqual(code, 0, out)
        self.assertNotIn("DIFFERS", out)

    def test_reports_the_slot_the_vendor_firmware_boots(self):
        code, out, _ = self.run_script()
        self.assertIn("boots from ota_0 (otadata empty)", out)
        self.flash = flash_image(ota_seq=2)
        code, out, _ = self.run_script()
        self.assertEqual(code, 0, out)
        self.assertIn("boots from ota_1", out)
        self.assertIn("ota_1 image is valid", out)

    def test_corrupt_app_image_fails(self):
        app = bytearray(esp_image(os.urandom(5000)))
        app[100] ^= 1
        self.flash = flash_image(bytes(app))
        code, out, _ = self.run_script()
        self.assertEqual(code, 1, out)
        self.assertIn("ota_0: checksum", out)



class FlashApp(unittest.TestCase):
    """tools/device/flash_app.py: install, back up and restore against the fake device."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        self.device = os.path.join(self.dir, "device.bin")
        self.stock = flash_image(ota_seq=2)  # vendor firmware running from ota_1
        with open(self.device, "wb") as f:
            f.write(self.stock)
        self.env = dict(os.environ, FAKE_FLASH=self.device, FAKE_LOG=os.path.join(self.dir, "log"),
                        HOG_ESPTOOL=shlex.join([sys.executable, FAKE]),
                        HOG_ESPEFUSE=shlex.join([sys.executable, FAKE, "efuse"]))

    def tearDown(self):
        self.tmp.cleanup()

    def run_tool(self, script, *args, **fake):
        p = subprocess.run([sys.executable, script, "-p", "/dev/fake", *args], env=dict(self.env, **fake),
                           cwd=self.dir, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                           timeout=600)
        return p.returncode, p.stdout

    def device_bytes(self):
        with open(self.device, "rb") as f:
            return f.read()

    def test_install_then_restore_puts_the_stock_flash_back(self):
        code, out = self.run_tool(SCRIPT, "--out", "backups")
        self.assertEqual(code, 0, out)
        backup = os.path.join(self.dir, "backups", os.listdir(os.path.join(self.dir, "backups"))[0])
        app = os.path.join(self.dir, "computerhog.bin")
        with open(app, "wb") as f:
            f.write(esp_image(b"computerhog" * 1000))
        # the stub cannot read 0x5BE000, which lies inside ota_0
        code, out = self.run_tool(FLASH_APP, "--app", app, FAKE_STUB_BAD="0x5BE000")
        self.assertEqual(code, 0, out)
        now = self.device_bytes()
        self.assertEqual(now[0x20000:0x20000 + os.path.getsize(app)], open(app, "rb").read())
        self.assertEqual(now[0xD000:0xF000], b"\xff" * 0x2000)  # otadata erased: boots ota_0
        self.assertEqual(now[:0x20000][:0xD000], bytes(self.stock[:0xD000]))
        self.assertEqual(now[0x7F0000:], bytes(self.stock[0x7F0000:]))
        saved = [f for f in os.listdir(self.dir) if f.endswith("-ota_0.bin")]
        self.assertEqual(len(saved), 1)
        self.assertEqual(open(os.path.join(self.dir, saved[0]), "rb").read(), bytes(self.stock[0x20000:0x7F0000]))

        code, out = self.run_tool(FLASH_APP, "--restore", backup, "--no-backup")
        self.assertEqual(code, 0, out)
        self.assertEqual(self.device_bytes(), bytes(self.stock))

    def test_backup_of_a_small_region_keeps_its_size_when_the_stub_fails(self):
        app = os.path.join(self.dir, "computerhog.bin")
        with open(app, "wb") as f:
            f.write(esp_image(b"computerhog" * 1000))
        # otadata is 8 KB: the fallback must not read a whole 64 KB piece for it
        code, out = self.run_tool(FLASH_APP, "--app", app, FAKE_STUB_BAD="0xD000")
        self.assertEqual(code, 0, out)
        saved = [f for f in os.listdir(self.dir) if f.endswith("-otadata.bin")]
        self.assertEqual(len(saved), 1)
        self.assertEqual(open(os.path.join(self.dir, saved[0]), "rb").read(), bytes(self.stock[0xD000:0xF000]))

    def test_refuses_a_file_that_is_not_an_app(self):
        nvs = os.path.join(self.dir, "nvs.bin")
        with open(nvs, "wb") as f:
            f.write(bytes(self.stock[0x9000:0xD000]))
        code, out = self.run_tool(FLASH_APP, "--app", nvs)
        self.assertNotEqual(code, 0)
        self.assertIn("refusing to write it", out)
        self.assertEqual(self.device_bytes(), bytes(self.stock))

    def test_restore_needs_the_saved_otadata(self):
        lone = os.path.join(self.dir, "backup-x-ota_0.bin")
        with open(lone, "wb") as f:
            f.write(bytes(self.stock[0x20000:0x7F0000]))
        code, out = self.run_tool(FLASH_APP, "--restore", lone)
        self.assertNotEqual(code, 0)
        self.assertIn("otadata.bin not found", out)
        self.assertEqual(self.device_bytes(), bytes(self.stock))


if __name__ == "__main__":
    unittest.main()
