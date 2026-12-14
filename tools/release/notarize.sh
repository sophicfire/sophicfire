#!/bin/bash
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
# Card RELEASE, step 5 (docs/commands/release.md): Apple's notarization, then the ticket stapled onto the image.
#
#   tools/release/notarize.sh <Sophicfire-x.y.z.dmg>
#
# THIS SENDS THE IMAGE TO APPLE. Run it only after the owner has said yes for this release (release.sh asks first).
#
#   1. xcrun notarytool submit <dmg> --keychain-profile sophicfire-notary --wait   (uploads; Apple scans the app; a
#      few minutes). The keychain profile was made once by the owner (xcrun notarytool store-credentials
#      sophicfire-notary ...); this script refers to it by name only and never sees the password or key in it.
#   2. On "Accepted": xcrun stapler staple <dmg>, so it opens without a network check the first time.
#   3. Checks again: stapler validate, spctl on the image ("accepted ... source=Notarized Developer ID") and on the app
#      inside it, codesign --verify --deep --strict.
#   4. The image changed (the ticket is inside it): its .sha256 is written again.
# On "Invalid": the log (notarytool log <id>) is saved next to the image and the script stops.
# SF_NOTARY_PROFILE overrides the profile's name.
set -euo pipefail

DMG="${1:?usage: notarize.sh <Sophicfire-x.y.z.dmg>}"
PROFILE="${SF_NOTARY_PROFILE:-sophicfire-notary}"
OUT="$(dirname "$DMG")/notary-submit.json"

echo "[notarize] submitting $DMG with keychain profile $PROFILE (this uploads it to Apple)"
xcrun notarytool submit "$DMG" --keychain-profile "$PROFILE" --wait --timeout 30m --output-format json | tee "$OUT"
ID="$(/usr/bin/python3 -c 'import json,sys; print(json.load(open(sys.argv[1])).get("id",""))' "$OUT")"
STATUS="$(/usr/bin/python3 -c 'import json,sys; print(json.load(open(sys.argv[1])).get("status",""))' "$OUT")"
if [ "$STATUS" != "Accepted" ]; then
  [ -n "$ID" ] && xcrun notarytool log "$ID" --keychain-profile "$PROFILE" "$(dirname "$DMG")/notary-log.json" || true
  echo "[notarize] not accepted ($STATUS); Apple's log: $(dirname "$DMG")/notary-log.json" >&2
  exit 1
fi
xcrun notarytool log "$ID" --keychain-profile "$PROFILE" "$(dirname "$DMG")/notary-log.json" || true

xcrun stapler staple "$DMG"
xcrun stapler validate "$DMG"
spctl -a -vv -t open --context context:primary-signature "$DMG"

MNT="$(mktemp -d /tmp/sf-notarize-check-XXXXXX)"
hdiutil attach "$DMG" -readonly -nobrowse -noautoopen -mountpoint "$MNT" >/dev/null
trap 'hdiutil detach "$MNT" -quiet || true; rmdir "$MNT" 2>/dev/null || true' EXIT
codesign --verify --deep --strict --verbose=2 "$MNT/Sophicfire.app"
spctl -a -vv -t exec "$MNT/Sophicfire.app"

(cd "$(dirname "$DMG")" && shasum -a 256 "$(basename "$DMG")" > "$(basename "$DMG").sha256")
echo "[notarize] done: $DMG notarized and stapled, sha256 $(cut -d' ' -f1 "$DMG.sha256")"
