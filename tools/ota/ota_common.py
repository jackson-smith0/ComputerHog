# SPDX-License-Identifier: GPL-3.0-or-later
"""Shared by make_key.py, sign.py and push.py: the signing key, signatures and image checks.

Updates over Wi-Fi are signed with ECDSA P-256 over SHA-256 of the whole image. The private
key stays on the computer that signs (and in the GitHub secret OTA_SIGNING_KEY for releases);
the public half is built into the firmware from platform/cc700pro/main/update_key.pub.pem.
"""
import os
import struct

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
DEFAULT_KEY = os.path.join(os.path.expanduser("~"), ".computerhog", "update-signing-key.pem")
PUBLIC_KEY = os.path.join(REPO, "platform", "cc700pro", "main", "update_key.pub.pem")
DEFAULT_IMAGE = os.path.join(REPO, "platform", "cc700pro", "build", "computerhog.bin")


def _crypto():
    try:
        from cryptography.hazmat.primitives import hashes, serialization
        from cryptography.hazmat.primitives.asymmetric import ec
    except ImportError:
        raise SystemExit("needs the cryptography package: pip install -r tools/device/requirements.txt")
    return hashes, serialization, ec


def new_key_pem():
    """A new private key as PEM bytes, and its public key as PEM bytes."""
    hashes, serialization, ec = _crypto()
    key = ec.generate_private_key(ec.SECP256R1())
    private = key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                serialization.NoEncryption())
    return private, public_pem(private)


def public_pem(private_pem):
    hashes, serialization, ec = _crypto()
    key = serialization.load_pem_private_key(private_pem, password=None)
    return key.public_key().public_bytes(serialization.Encoding.PEM,
                                         serialization.PublicFormat.SubjectPublicKeyInfo)


def sign(private_pem, data):
    """DER signature of `data` (what the firmware checks with mbedtls_pk_verify)."""
    hashes, serialization, ec = _crypto()
    key = serialization.load_pem_private_key(private_pem, password=None)
    if not isinstance(key, ec.EllipticCurvePrivateKey) or key.curve.name != "secp256r1":
        raise SystemExit("the signing key must be an ECDSA P-256 key (make it with tools/ota/make_key.py)")
    return key.sign(data, ec.ECDSA(hashes.SHA256()))


def verify(public_pem_bytes, data, signature):
    hashes, serialization, ec = _crypto()
    from cryptography.exceptions import InvalidSignature
    key = serialization.load_pem_public_key(public_pem_bytes)
    try:
        key.verify(signature, data, ec.ECDSA(hashes.SHA256()))
        return True
    except InvalidSignature:
        return False


def read_key(path):
    """The private key: the OTA_SIGNING_KEY environment variable (CI) or the file."""
    env = os.environ.get("OTA_SIGNING_KEY", "").strip()
    if env:
        return env.encode() + b"\n"
    if not os.path.exists(path):
        raise SystemExit(f"no signing key at {path}: make one with python3 tools/ota/make_key.py")
    with open(path, "rb") as f:
        return f.read()


def image_problem(data):
    """Why `data` is not a ComputerHog app image, or None. The unit checks again in full."""
    if len(data) < 0x20 + 256 or data[0] != 0xE9:
        return "not an ESP32 app image"
    magic, = struct.unpack_from("<I", data, 0x20)
    if magic != 0xABCD5432:
        return "no app description in the image"
    name = data[0x20 + 48:0x20 + 80].split(b"\0")[0].decode(errors="replace")
    if name != "computerhog":
        return f"the image is '{name}', not computerhog"
    return None


def image_version(data):
    return data[0x20 + 16:0x20 + 48].split(b"\0")[0].decode(errors="replace")
