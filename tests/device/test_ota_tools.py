#!/usr/bin/env python3
"""tools/ota: making the key, signing, and pushing to a fake unit on this computer."""
import base64
import http.server
import io
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), "tools", "ota"))
try:
    import cryptography  # noqa: F401
except ImportError:
    print("cryptography is not installed: skipping")
    sys.exit(77)
import make_key  # noqa: E402
import ota_common  # noqa: E402
import push  # noqa: E402
import sign  # noqa: E402


def fake_image(name=b"computerhog", version=b"v0.5.0", size=40000):
    """An ESP32 app image header and description, enough for the checks on the computer."""
    data = bytearray(os.urandom(size))
    data[0] = 0xE9
    struct.pack_into("<I", data, 0x20, 0xABCD5432)
    data[0x20 + 16:0x20 + 48] = version.ljust(32, b"\0")
    data[0x20 + 48:0x20 + 80] = name.ljust(32, b"\0")
    return bytes(data)


class FakeUnit:
    """The unit's /info and /update, and its answer to the discovery broadcast."""

    def __init__(self, public_pem):
        unit = self
        self.received = None
        self.public_pem = public_pem

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def do_GET(self):
                body = json.dumps({"name": "computerhog", "version": "v0.4.0"}).encode()
                self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def do_POST(self):
                n = int(self.headers["Content-Length"])
                data = self.rfile.read(n)
                sig = base64.b64decode(self.headers["X-Signature"])
                ok = ota_common.verify(unit.public_pem, data, sig)
                unit.received = data
                body = (b"Installed v0.5.0. Restart it from Settings > Updates on the unit.\n" if ok
                        else b"Not signed with your key\n")
                self.send_response(200 if ok else 422)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        self.http = http.server.HTTPServer(("127.0.0.1", 0), Handler)
        self.port = self.http.server_address[1]
        threading.Thread(target=self.http.serve_forever, daemon=True).start()
        self.udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.udp.bind(("127.0.0.1", 0))
        self.udp_port = self.udp.getsockname()[1]
        threading.Thread(target=self._answer, daemon=True).start()

    def _answer(self):
        while True:
            try:
                data, addr = self.udp.recvfrom(64)
            except OSError:
                return
            if data == b"computerhog?":
                self.udp.sendto(b"computerhog v0.4.0", addr)

    def close(self):
        self.http.shutdown()
        self.udp.close()


class OtaTools(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.key = os.path.join(self.dir, "keys", "k.pem")
        self.pub = os.path.join(self.dir, "pub.pem")
        os.environ.pop("OTA_SIGNING_KEY", None)
        out = io.StringIO()
        sys.stdout, saved = out, sys.stdout
        try:
            self.assertEqual(make_key.main(["--key", self.key, "--pub-out", self.pub]), 0)
        finally:
            sys.stdout = saved

    def tearDown(self):
        shutil.rmtree(self.dir)

    def test_the_key_is_private_and_never_replaced(self):
        self.assertEqual(os.stat(self.key).st_mode & 0o777, 0o600)
        with open(self.key, "rb") as f:
            before = f.read()
        self.assertEqual(make_key.main(["--key", self.key, "--pub-out", self.pub]), 1)
        with open(self.key, "rb") as f:
            self.assertEqual(f.read(), before)

    def test_sign_writes_a_signature_the_public_key_accepts(self):
        image = os.path.join(self.dir, "computerhog.bin")
        data = fake_image()
        with open(image, "wb") as f:
            f.write(data)
        self.assertEqual(sign.main([image, "--key", self.key, "--pub", self.pub]), 0)
        with open(image + ".sig", "rb") as f:
            sig = f.read()
        with open(self.pub, "rb") as f:
            pub = f.read()
        self.assertTrue(ota_common.verify(pub, data, sig))
        self.assertFalse(ota_common.verify(pub, data[:-1] + b"x", sig))
        # OpenSSL reads the same DER signature (as mbedTLS on the unit does).
        if shutil.which("openssl"):
            r = subprocess.run(["openssl", "dgst", "-sha256", "-verify", self.pub, "-signature",
                                image + ".sig", image], capture_output=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_sign_refuses_a_key_the_firmware_does_not_have(self):
        other = os.path.join(self.dir, "other.pem")
        with open(other, "wb") as f:
            f.write(ota_common.new_key_pem()[0])
        image = os.path.join(self.dir, "computerhog.bin")
        with open(image, "wb") as f:
            f.write(fake_image())
        self.assertEqual(sign.main([image, "--key", other, "--pub", self.pub]), 1)
        self.assertFalse(os.path.exists(image + ".sig"))

    def test_the_key_can_come_from_the_environment(self):
        with open(self.key, "rb") as f:
            os.environ["OTA_SIGNING_KEY"] = f.read().decode()
        try:
            image = os.path.join(self.dir, "computerhog.bin")
            with open(image, "wb") as f:
                f.write(fake_image())
            self.assertEqual(sign.main([image, "--key", "/nonexistent", "--pub", self.pub]), 0)
        finally:
            del os.environ["OTA_SIGNING_KEY"]

    def test_images_that_are_not_computerhog_are_refused(self):
        self.assertIsNone(ota_common.image_problem(fake_image()))
        self.assertIn("not computerhog", ota_common.image_problem(fake_image(name=b"vendor_app")))
        self.assertEqual(ota_common.image_problem(b"\0" * 1000), "not an ESP32 app image")
        self.assertEqual(ota_common.image_version(fake_image(version=b"v1.2.3")), "v1.2.3")

    def test_push_finds_the_unit_and_sends_a_signed_image(self):
        with open(self.pub, "rb") as f:
            unit = FakeUnit(f.read())
        try:
            found = push.find_unit(timeout=2, port=unit.udp_port, broadcast="127.0.0.1")
            self.assertEqual(found, ("127.0.0.1", "computerhog v0.4.0"))
            image = os.path.join(self.dir, "computerhog.bin")
            data = fake_image(size=100000)
            with open(image, "wb") as f:
                f.write(data)
            out = io.StringIO()
            sys.stdout, saved = out, sys.stdout
            try:
                rc = push.main([image, "--host", "127.0.0.1", "--port", str(unit.port), "--key", self.key])
            finally:
                sys.stdout = saved
            self.assertEqual(rc, 0, out.getvalue())
            self.assertEqual(unit.received, data)
            self.assertIn("running v0.4.0", out.getvalue())
            self.assertIn("sent 100%", out.getvalue())
            self.assertIn("Installed v0.5.0", out.getvalue())
        finally:
            unit.close()

    def test_push_reports_what_the_unit_refused(self):
        with open(self.pub, "rb") as f:
            unit = FakeUnit(f.read())
        try:
            other = os.path.join(self.dir, "other.pem")
            with open(other, "wb") as f:
                f.write(ota_common.new_key_pem()[0])
            image = os.path.join(self.dir, "computerhog.bin")
            with open(image, "wb") as f:
                f.write(fake_image())
            out = io.StringIO()
            sys.stdout, saved = out, sys.stdout
            try:
                rc = push.main([image, "--host", "127.0.0.1", "--port", str(unit.port), "--key", other])
            finally:
                sys.stdout = saved
            self.assertEqual(rc, 1)
            self.assertIn("Not signed with your key", out.getvalue())
        finally:
            unit.close()


if __name__ == "__main__":
    unittest.main()
