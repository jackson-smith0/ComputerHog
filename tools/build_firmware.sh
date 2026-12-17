#!/usr/bin/env bash
# Builds the CC700 Pro firmware in the ESP-IDF container (the same image CI uses), so nothing
# but Docker or Podman is needed. The image ends up in platform/cc700pro/build/computerhog.bin.
#   tools/build_firmware.sh            build
#   tools/build_firmware.sh menuconfig any other idf.py command
# HOG_VERSION, HOG_TEST_CRASH (tools/ota/README.md) and HOG_TEST_SOUNDS (platform/cc700pro/main/
# buzzer_sounds.hpp) are passed on; they are read when the build
# folder is configured, so use a fresh one with them (-B build-crash build).
set -euo pipefail
# Same image as the CI firmware job, pinned by digest.
IDF_IMAGE="${IDF_IMAGE:-docker.io/espressif/idf:v5.4.2@sha256:4317595a911886e04cbc6d731315d5fc2918e510b6733fc7d03381ab2d270082}"
root="$(cd "$(dirname "$0")/.." && pwd)"
engine="$(command -v docker || command -v podman || true)"
if [ -z "$engine" ]; then
  echo "needs docker or podman (or run idf.py build in platform/cc700pro with ESP-IDF 5.4.2)" >&2
  exit 1
fi
tty=()
[ -t 0 ] && tty=(-it)
exec "$engine" run --rm "${tty[@]}" -v "$root:/project" -w /project/platform/cc700pro \
  -e HOME=/tmp -e HOG_VERSION="${HOG_VERSION:-}" -e HOG_TEST_CRASH="${HOG_TEST_CRASH:-}" -e HOG_TEST_SOUNDS="${HOG_TEST_SOUNDS:-}" --user "$(id -u):$(id -g)" "$IDF_IMAGE" idf.py "${@:-build}"
