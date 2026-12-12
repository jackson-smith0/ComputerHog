#!/usr/bin/env bash
# Regenerates the README pictures of the phone page. Needs Node and Playwright.
set -euo pipefail
cd "$(dirname "$0")/.."
node tools/phone/screenshot.cjs docs/route-sender.png
echo "wrote docs/route-sender.png"
