# Wi-Fi and firmware updates over Wi-Fi

The CC700 Pro's ESP32-S3 has Wi-Fi, and its flash has two app slots (`ota_0` at 0x20000 and
`ota_1` at 0x7F0000, 0x7D0000 bytes each). ComputerHog runs from one; an update goes into the
other, is checked, and only then set to start. USB (`tools/device/flash_app.py`) still works
the same way and is always the way back.

## On the unit

**Settings > Wi-Fi** scans and lists the networks in range: the joined one first, then saved
ones, then by signal. Tap a network to join it. A secured network asks for its password on an
on-screen keyboard (`ABC` for capitals, `1#` and `#+=` for digits and symbols; the tick or Start
joins, the keyboard key or a long Lap goes back). Joined networks are remembered (up to 8, in
`computerhog/wifi.json` on the eMMC; nothing goes into the vendor's NVS). Tap a saved network to
join it, type a new password or forget it.

The radio comes on when the Wi-Fi or Updates page opens and stays on until you leave Settings
(or, after leaving, until an update has been written). Starting a ride stops a GitHub download
that is still running, so the radio never runs during a ride. Opening either page joins the
strongest saved network in range by itself.

**Settings > Updates** shows the version running and two ways to update:

- **Check for update** asks GitHub for the latest release of this repository. If it is newer,
  the row becomes **Install vX.Y.Z**: the unit downloads `computerhog.bin` (resuming if the
  connection drops) and `computerhog.bin.sig` from the release.
- **Send from computer** waits for `tools/ota/push.py` on a computer on the same network, and
  shows the unit's address.

Either way the row then says **Restart now**. After the restart the new firmware is on trial:
if it resets three more times before its screens have run for 5 seconds (a crash at start), the
unit goes back to the previous firmware by itself and Updates says so. Turning the unit off and
on also starts the new firmware.

## What an image must pass

1. An ECDSA P-256 signature over the whole file, made with your key. The public half is built in
   from `platform/cc700pro/main/update_key.pub.pem`. A build without that file refuses every
   update over Wi-Fi.
2. ESP-IDF's image check (`esp_ota_end`: header, checksum and SHA-256 of the image).
3. The app name in the image must be `computerhog`.
4. Its version must be newer than the one running, and an image downloaded from a release must
   carry exactly that release's version. A good signature alone is not enough, because every
   image ever signed stays valid: without this check anyone on the same Wi-Fi could send an
   old release (they are public on GitHub) while the unit waits for the computer. Versions are
   what `git describe` gives (`v0.5.0`, `v0.5.0-3-gabc1234`); an image whose version is not of
   that form, such as a bare commit hash from a clone without tags, is refused over Wi-Fi.
   To go back to an older version, install it over USB.

## One-time setup (Mac)

In Terminal:

```bash
cd ~/Desktop/ComputerHog
source .venv/bin/activate
pip install -r tools/device/requirements.txt
python3 tools/ota/make_key.py
```

`make_key.py` makes `~/.computerhog/update-signing-key.pem` (private: keep a backup, never commit
it) and writes the public half to `platform/cc700pro/main/update_key.pub.pem`, which goes into the
repository. It never replaces a key that exists.

For GitHub releases, add the private key as a repository secret:

```bash
pbcopy < ~/.computerhog/update-signing-key.pem
```

then on GitHub: the repository's Settings > Secrets and variables > Actions > New repository
secret, name `OTA_SIGNING_KEY`, paste, Add secret.

The first firmware with the key built in goes on over USB as usual (`tools/device/flash_app.py`).

## Pushing from the Mac

On the unit: Settings > Updates > Send from computer. Then:

```bash
python3 tools/ota/push.py path/to/computerhog.bin
```

It signs the image with your key, finds the unit by a broadcast on the local network (UDP port
8033; pass `--host 192.168.x.y` with the address the unit shows if that does not work), sends it
over HTTP to port 8032 and prints what the unit says. macOS may ask once whether Terminal may
find devices on the local network: allow it. A release's own `computerhog.bin.sig` can be used
with `--sig` instead of signing again.

## Releases

Publishing a GitHub release with a tag `vX.Y.Z` runs `.github/workflows/release.yml`: it builds
the firmware at that tag with that version, signs it with the `OTA_SIGNING_KEY` secret and
attaches `computerhog.bin`, `computerhog.bin.sig` and `computerhog.elf`. Units offer it when the
tag is newer than the version they run (`v0.5.0` is newer than `v0.4.0-3-gabc1234`; a build from a
clone without tags is older than any release).

## Testing the rollback

`HOG_TEST_CRASH=1 HOG_VERSION=v0.1.0-900-g0 tools/build_firmware.sh -B build-crash build` builds
firmware that crashes at every start, in `platform/cc700pro/build-crash/` (pick a version newer
than the one on the unit, or it is refused; delete the image and its signature afterwards). Install
it only with `push.py`: the unit should come back on the firmware it had (after one restart with the
vendor bootloader's own rollback, or four with only the firmware's),
with Updates saying the update didn't start. (Over USB there is no previous firmware to go back
to; flash a normal build to recover.)

## Bootloader

The vendor bootloader is not changed. The firmware asks for rollback support
(`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`), which marks a new image as on trial in `otadata`; if the
vendor bootloader acts on it too, it also goes back on its own after a reset before confirmation.
On Jackson's unit it seems to (Dec 15 test: the crash-test image was abandoned after one restart),
so a bad update usually comes back after a single restart. The firmware does not depend on that: `ota_boot_guard()` counts the starts in RTC memory and sets
the previous slot to start itself.
