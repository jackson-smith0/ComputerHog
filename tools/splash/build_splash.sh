#!/usr/bin/env bash
# Regenerates ui/images/splash_frames.c, the startup screen's waving Sir Loin, from
# sir-loin-wave.gif here (Jackson's art). See build_splash.py for what is done to each frame.
# Needs python3 with Pillow and numpy. The .c file is committed, so normal builds need neither.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
python3 "$here/build_splash.py" "$here/sir-loin-wave.gif" "$root/ui/images/splash_frames.c"
