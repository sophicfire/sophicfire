#!/bin/bash
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
# Card RELEASE, step 3 (docs/commands/release.md): the disk image people download.
#
#   tools/release/make_dmg.sh <Sophicfire.app> <out.dmg>
#
# hdiutil only (no third-party tools): a folder with the signed app and a link to /Applications, made into a
# compressed read-only image (UDZO, opens on every macOS the app runs on), then the image itself signed with the same
# Developer ID and a timestamp (SF_SIGN_IDENTITY as in sign.sh; "-" leaves it unsigned) and its SHA-256 written next
# to it (<out.dmg>.sha256, the line shasum -a 256 -c reads).
set -euo pipefail

APP="${1:?usage: make_dmg.sh <Sophicfire.app> <out.dmg>}"
DMG="${2:?usage: make_dmg.sh <Sophicfire.app> <out.dmg>}"
IDENTITY="${SF_SIGN_IDENTITY:-Developer ID Application: WENDONG WANG (HK66C3B6SL)}"
VERSION="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$APP/Contents/Info.plist")"

STAGE="$(dirname "$DMG")/dmg-stage"
rm -rf "$STAGE" "$DMG" "$DMG.sha256"
mkdir -p "$STAGE"
ditto "$APP" "$STAGE/Sophicfire.app"
ln -s /Applications "$STAGE/Applications"

hdiutil create -volname "Sophicfire $VERSION" -srcfolder "$STAGE" -fs HFS+ -format UDZO -imagekey zlib-level=9 -ov "$DMG"
rm -rf "$STAGE"

if [ "$IDENTITY" != "-" ]; then
  codesign --force --timestamp --sign "$IDENTITY" "$DMG"
  codesign --verify --strict --verbose=2 "$DMG"
fi
hdiutil verify "$DMG" >/dev/null
(cd "$(dirname "$DMG")" && shasum -a 256 "$(basename "$DMG")" > "$(basename "$DMG").sha256")
echo "[dmg] $DMG ($(du -h "$DMG" | cut -f1)), sha256 $(cut -d' ' -f1 "$DMG.sha256")"
