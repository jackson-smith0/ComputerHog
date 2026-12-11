#!/usr/bin/env bash
# Regenerates docs/route-sender.png from the route sender page. Needs Node and Playwright.
set -euo pipefail
cd "$(dirname "$0")/.."
node tools/route_sender/screenshot.cjs docs/route-sender.png
echo "wrote docs/route-sender.png"
