#!/bin/bash
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
# Card RELEASE (docs/commands/release.md): the one command for a macOS release.
#
#   tools/release/snapshot.py          the clean public copy in dist/public/sophicfire; the steps below run in that copy
#   tools/release/release.sh bump <x.y.z|patch|minor|major>   set the version (CMakeLists.txt project()), add its
#                                                             CHANGELOG.md section to fill in
#   tools/release/release.sh            build, package, sign, make the .dmg, check it, write the notes (all on this Mac)
#   tools/release/release.sh --notarize send the .dmg to Apple, staple, check again           (asks before sending)
#   tools/release/release.sh --publish  GitHub Release v<version> with the .dmg, notes, sha256 (asks before publishing)
#   tools/release/release.sh --all      the three above in a row, asking before each of the last two
#
# Options: --skip-build (reuse build/release), --adhoc (sign ad hoc, to try the steps without the Developer ID),
#          --jobs N (ninja -j, default 6), --yes (answer the two questions yes: only when the owner typed it).
# Everything goes to dist/<version>/ (git-ignored): Sophicfire.app, Sophicfire-<version>.dmg, .sha256, notes-<version>.md.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
cd "$ROOT"

if [ "${1:-}" = "bump" ]; then
  python3 "$HERE/bump_version.py" "${2:?release.sh bump <x.y.z|patch|minor|major>}"
  exit 0
fi

LOCAL=1 NOTARIZE=0 PUBLISH=0 SKIP_BUILD=() JOBS=6 YES=0
while [ $# -gt 0 ]; do
  case "$1" in
    --notarize) LOCAL=0; NOTARIZE=1 ;;
    --publish) LOCAL=0; PUBLISH=1 ;;
    --all) LOCAL=1; NOTARIZE=1; PUBLISH=1 ;;
    --skip-build) SKIP_BUILD=(--skip-build) ;;
    --adhoc) export SF_SIGN_IDENTITY=- ;;
    --jobs) JOBS="$2"; shift ;;
    --yes) YES=1 ;;
    -h|--help) sed -n '4,18p' "$0"; exit 0 ;;
    *) echo "release.sh: unknown option $1 (--help)" >&2; exit 2 ;;
  esac
  shift
done

VERSION="$(sed -nE 's/^project\(DNURBS VERSION ([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' CMakeLists.txt)"
[ -n "$VERSION" ] || { echo "release.sh: no version in CMakeLists.txt" >&2; exit 1; }
DIST="$ROOT/dist/$VERSION"
APP="$DIST/Sophicfire.app"
DMG="$DIST/Sophicfire-$VERSION.dmg"

ask() {  # ask "<question>": yes only when typed at a terminal (or --yes)
  [ "$YES" = 1 ] && return 0
  if [ ! -t 0 ]; then echo "release.sh: $1 -- needs a yes typed at a terminal (or --yes); stopping." >&2; return 1; fi
  read -r -p "$1 [y/N] " reply
  [ "$reply" = y ] || [ "$reply" = Y ] || [ "$reply" = yes ]
}

# The source people get and the program they download are the same: both come from the clean copy snapshot.py makes.
if git ls-files --error-unmatch docs/路线图.md >/dev/null 2>&1; then
  [ "${SF_SIGN_IDENTITY:-}" = "-" ] || { echo "release.sh: this is the working repository: run it in the public copy (tools/release/snapshot.py makes it); here only --adhoc" >&2; exit 1; }
fi

echo "== Sophicfire $VERSION =="
if [ "$LOCAL" = 1 ]; then
  echo "-- 1/5 build and package"
  python3 "$HERE/package.py" ${SKIP_BUILD[@]+"${SKIP_BUILD[@]}"} --jobs "$JOBS"
  echo "-- 2/5 sign (${SF_SIGN_IDENTITY:-Developer ID})"
  "$HERE/sign.sh" "$APP"
  echo "-- 3/5 disk image"
  "$HERE/make_dmg.sh" "$APP" "$DMG"
  echo "-- 4/5 run the app from the image"
  python3 "$HERE/smoke_test.py" "$DMG"
  echo "-- 5/5 release notes"
  python3 "$HERE/notes.py" "$VERSION" --allow-unreleased || echo "release.sh: write the CHANGELOG.md section for $VERSION (release.sh bump makes it) before --publish"
  echo "== ready: $DMG ($(du -h "$DMG" | cut -f1)); next: release.sh --notarize =="
fi

if [ "$NOTARIZE" = 1 ]; then
  [ -f "$DMG" ] || { echo "release.sh: no $DMG (run release.sh first)" >&2; exit 1; }
  [ "${SF_SIGN_IDENTITY:-}" != "-" ] || { echo "release.sh: an ad hoc image cannot be notarized" >&2; exit 1; }
  if ask "Send $DMG to Apple for notarization?"; then
    "$HERE/notarize.sh" "$DMG"
    python3 "$HERE/notes.py" "$VERSION" --allow-unreleased   # the sha256 changed with the stapled ticket
  else
    echo "release.sh: notarization not sent"; exit 1
  fi
fi

if [ "$PUBLISH" = 1 ]; then
  python3 "$HERE/notes.py" "$VERSION"   # refuses a CHANGELOG.md section still dated "unreleased"
  if ask "Publish GitHub Release v$VERSION (it also makes the tag v$VERSION on GitHub)?"; then
    "$HERE/publish_github.sh" "$VERSION"
  else
    echo "release.sh: not published"; exit 1
  fi
fi
