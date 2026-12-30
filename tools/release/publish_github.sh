#!/bin/bash
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
# Card RELEASE, step 6 (docs/commands/release.md): the GitHub Release.
#
#   tools/release/publish_github.sh <version>
#
# THIS PUBLISHES. Run it only after the owner has said yes for this release (release.sh asks first), and only on a
# notarized, stapled image (it refuses an image without a stapled ticket).
#
#   1. Checks: dist/<version>/Sophicfire-<version>.dmg exists, stapler validate passes, its .sha256 matches,
#      dist/<version>/notes-<version>.md exists (notes.py), the working tree is clean and HEAD is on main.
#   2. gh release create v<version> --target <HEAD's commit> --title "Sophicfire <version>" --notes-file <notes>
#      <dmg> <dmg>.sha256, the Windows and Linux packages and the four tutorial PDFs   -- this also makes the tag v<version> on GitHub, on that commit. Stable only: never
#      --prerelease, never --draft.
#      With Sparkle in the app, appcast.xml goes with it (appcast.py: the owner's EdDSA key signs it; installed copies
#      read it at releases/latest/download/appcast.xml).
#   3. Prints the release's address.
set -euo pipefail

VERSION="${1:?usage: publish_github.sh <version>}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
DIST="$ROOT/dist/$VERSION"
DMG="$DIST/Sophicfire-$VERSION.dmg"
NOTES="$DIST/notes-$VERSION.md"

[ -f "$DMG" ] || { echo "no $DMG (release.sh first)" >&2; exit 1; }
[ -f "$NOTES" ] || { echo "no $NOTES (release.sh first)" >&2; exit 1; }
xcrun stapler validate "$DMG" >/dev/null || { echo "$DMG is not notarized and stapled (release.sh --notarize first)" >&2; exit 1; }
(cd "$DIST" && shasum -a 256 -c "Sophicfire-$VERSION.dmg.sha256")
cd "$ROOT"
# The source people get and the program they download are the same: both come from the clean copy snapshot.py makes.
if git ls-files --error-unmatch docs/路线图.md >/dev/null 2>&1; then
  echo "this is the working repository: publish from the public copy (tools/release/snapshot.py)" >&2; exit 1
fi
[ -z "$(git status --porcelain --untracked-files=no)" ] || { echo "the working tree has changes: commit them first" >&2; exit 1; }
BRANCH="$(git rev-parse --abbrev-ref HEAD)"
[ "$BRANCH" = "main" ] || { echo "HEAD is on $BRANCH, not main" >&2; exit 1; }
COMMIT="$(git rev-parse HEAD)"
# The GitHub repository: SF_GITHUB_REPO=owner/name, else the one gh finds from this clone's remote.
if [ -n "${SF_GITHUB_REPO:-}" ]; then
  export GH_REPO="$SF_GITHUB_REPO"   # every gh command below (and gh api's {owner}/{repo}) uses it
elif [ -z "$(git remote)" ]; then
  echo "no git remote: set SF_GITHUB_REPO=owner/name" >&2; exit 1
fi
gh auth status >/dev/null
# The commit must already be on GitHub (main pushed): the tag is made there, on it.
gh api "repos/{owner}/{repo}/commits/$COMMIT" --silent 2>/dev/null \
  || { echo "commit $COMMIT is not on GitHub yet: push this copy's main first (the owner says when)" >&2; exit 1; }

# The tutorial books go with every release: the README links to releases/latest/download/<name>
# (python3 tools/tutorial_book/make_books.py --release dist/<version> puts them there).
BOOKS=()
for b in Guide-en Guide-zh Nodes-en Nodes-zh; do
  [ -f "$DIST/Sophicfire-$b.pdf" ] || { echo "no $DIST/Sophicfire-$b.pdf (make_books.py --release $DIST)" >&2; exit 1; }
  BOOKS+=("$DIST/Sophicfire-$b.pdf")
done

# Windows (release.md, "Windows"): the installer, the zip and their checksums, from the cloud build of this same commit.
WIN=()
for e in exe zip; do
  f="$DIST/Sophicfire-$VERSION-windows-x64.$e"
  [ -f "$f" ] || { echo "no $f (the windows workflow's package)" >&2; exit 1; }
  WIN+=("$f")
done
(cd "$DIST" && shasum -a 256 "Sophicfire-$VERSION-windows-x64.exe" "Sophicfire-$VERSION-windows-x64.zip" > "Sophicfire-$VERSION-windows-x64.sha256")
WIN+=("$DIST/Sophicfire-$VERSION-windows-x64.sha256")

# Linux (docs/commands/linux.md): the package and its checksum, from the cloud build of this same commit.
LIN="Sophicfire-$VERSION-linux-x86_64.tar.xz"
[ -f "$DIST/$LIN" ] || { echo "no $DIST/$LIN (the linux workflow's package)" >&2; exit 1; }
(cd "$DIST" && shasum -a 256 "$LIN" > "$LIN.sha256")
LINUX=("$DIST/$LIN" "$DIST/$LIN.sha256")

EXTRA=()
if [ -d "$DIST/Sophicfire.app/Contents/Frameworks/Sparkle.framework" ]; then
  REPO="$(gh repo view ${GH_REPO:+"$GH_REPO"} --json nameWithOwner --jq .nameWithOwner)"
  BASE="https://github.com/$REPO/releases"
  FEED="$(/usr/libexec/PlistBuddy -c 'Print :SUFeedURL' "$DIST/Sophicfire.app/Contents/Info.plist")"
  [ "$FEED" = "$BASE/latest/download/appcast.xml" ] || { echo "the app looks for updates at $FEED, not in $REPO" >&2; exit 1; }
  python3 "$ROOT/tools/release/appcast.py" "$VERSION" --url "$BASE/download/v$VERSION/Sophicfire-$VERSION.dmg" --page "$BASE/tag/v$VERSION"
  EXTRA=("$DIST/appcast.xml")
fi

gh release create "v$VERSION" --target "$COMMIT" --title "Sophicfire $VERSION" \
  --notes-file "$NOTES" "$DMG" "$DMG.sha256" "${WIN[@]}" "${LINUX[@]}" "${BOOKS[@]}" ${EXTRA[@]+"${EXTRA[@]}"}
gh release view "v$VERSION" --json url --jq .url
