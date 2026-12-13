#!/usr/bin/env bash
# Regenerates the README pictures of the phone page (docs/phone-*.png). Needs Node and Playwright.
set -euo pipefail
cd "$(dirname "$0")/.."
node tools/phone/screenshot.cjs docs
echo "wrote docs/phone-rides.png, docs/phone-routes.png and docs/phone-device.png"
