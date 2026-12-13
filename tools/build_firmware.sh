#!/usr/bin/env bash
# Builds the CC700 Pro firmware in the ESP-IDF container (the same image CI uses), so nothing
# but Docker or Podman is needed. The image ends up in platform/cc700pro/build/computerhog.bin.
#   tools/build_firmware.sh            build
#   tools/build_firmware.sh menuconfig any other idf.py command
set -euo pipefail
IDF_IMAGE="${IDF_IMAGE:-docker.io/espressif/idf:v5.4.2}"
root="$(cd "$(dirname "$0")/.." && pwd)"
engine="$(command -v docker || command -v podman || true)"
if [ -z "$engine" ]; then
  echo "needs docker or podman (or run idf.py build in platform/cc700pro with ESP-IDF 5.5)" >&2
  exit 1
fi
tty=()
[ -t 0 ] && tty=(-it)
exec "$engine" run --rm "${tty[@]}" -v "$root:/project" -w /project/platform/cc700pro \
  -e HOME=/tmp --user "$(id -u):$(id -g)" "$IDF_IMAGE" idf.py "${@:-build}"
