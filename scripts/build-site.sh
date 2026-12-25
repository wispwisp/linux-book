#!/usr/bin/env bash
# Build the site with mdBook into book/.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
mdbook build
