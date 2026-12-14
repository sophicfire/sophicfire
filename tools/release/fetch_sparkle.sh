#!/bin/bash
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
# Card RELEASE (docs/commands/release.md, "Sparkle"): puts Sparkle (MIT, the in-app update check) in third_party/Sparkle.
# One pinned version from the project's own GitHub releases, refused when its SHA-256 is another. git ignores the folder.
set -euo pipefail
VERSION=2.11.0
SHA=34940e60a4f8a0b1c3bcbb8a6ecc15a0708b55d0b667e9a3bfc732df354bb89e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir "$TMP/x"
curl -fsSL -o "$TMP/s.tar.xz" "https://github.com/sparkle-project/Sparkle/releases/download/$VERSION/Sparkle-$VERSION.tar.xz"
echo "$SHA  $TMP/s.tar.xz" | shasum -a 256 -c -
tar -xf "$TMP/s.tar.xz" -C "$TMP/x"
DST="$ROOT/third_party/Sparkle"
mkdir -p "$DST"
rm -rf "$DST/Sparkle.framework" "$DST/bin"
ditto "$TMP/x/Sparkle.framework" "$DST/Sparkle.framework"
ditto "$TMP/x/bin" "$DST/bin"
cp "$TMP/x/LICENSE" "$DST/LICENSE"
echo "[sparkle] $VERSION in third_party/Sparkle; run cmake again"
