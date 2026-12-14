#!/bin/bash
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
# Card RELEASE, step 2 (docs/commands/release.md): sign Sophicfire.app with the Developer ID, inside out.
#
#   tools/release/sign.sh <Sophicfire.app>
#
# Every Mach-O file outside a framework (dylibs, Qt plug-ins, node packs), then each framework as a bundle, then the
# app with tools/release/entitlements.plist; all with the hardened runtime (--options runtime) and Apple's secure
# timestamp (--timestamp, which asks Apple's timestamp server over the network). Then the checks:
# codesign --verify --deep --strict, and spctl, which says "Unnotarized Developer ID" until notarize.sh has run.
#
# The identity is the one in the login keychain, by name only; this script never reads, exports or unlocks keychain
# items. If macOS asks for keychain access, answer it in the window (Always Allow) or stop here.
# SF_SIGN_IDENTITY overrides the name; SF_SIGN_IDENTITY=- signs ad hoc (no timestamp), for trying the steps only.
set -euo pipefail

APP="${1:?usage: sign.sh <Sophicfire.app>}"
APP="$(cd "$(dirname "$APP")" && pwd)/$(basename "$APP")"
HERE="$(cd "$(dirname "$0")" && pwd)"
IDENTITY="${SF_SIGN_IDENTITY:-Developer ID Application: WENDONG WANG (HK66C3B6SL)}"
ENT="$HERE/entitlements.plist"

if [ "$IDENTITY" = "-" ]; then
  SIGN=(codesign --force --options runtime --sign -)
else
  SIGN=(codesign --force --options runtime --timestamp --sign "$IDENTITY")
fi

is_macho() {
  [ -f "$1" ] && [ ! -L "$1" ] || return 1
  local m
  m="$(xxd -p -l 4 "$1" 2>/dev/null)"
  case "$m" in cffaedfe|feedfacf|cafebabe|bebafeca) return 0 ;; esac
  return 1
}

plutil -lint "$ENT" >/dev/null
echo "[sign] identity: $IDENTITY"

# 1. Loose Mach-O files (not the main program, not inside a framework), deepest first.
count=0
while IFS= read -r f; do
  case "$f" in
    *.framework/*) continue ;;
    "$APP/Contents/MacOS/Sophicfire") continue ;;
  esac
  if is_macho "$f"; then
    "${SIGN[@]}" "$f"
    count=$((count + 1))
  fi
done < <(find "$APP/Contents" -type f | awk '{ print gsub("/", "/") "\t" $0 }' | sort -rn | cut -f2-)
echo "[sign] $count libraries and plug-ins signed"

# 2. What a framework holds besides its own library (Sparkle's Autoupdate, Updater.app and XPC services, when it is
#    built in; Qt's frameworks hold nothing such): helper programs, then nested bundles, keeping their entitlements.
while IFS= read -r f; do
  case "${f#"$APP/"}" in *.app/*|*.xpc/*) continue ;; esac   # inside Sophicfire.app: its own name must not count
  fwname="$(basename "${f%%.framework/*}")"
  [ "$(basename "$f")" = "$fwname" ] && continue   # the framework's own library: signed with the framework
  if is_macho "$f"; then "${SIGN[@]}" "$f"; fi
done < <(find "$APP/Contents/Frameworks" -path "*.framework/Versions/*" -type f 2>/dev/null)
while IFS= read -r b; do
  "${SIGN[@]}" --preserve-metadata=entitlements "$b"
done < <(find "$APP/Contents/Frameworks" -path "*.framework/*" \( -name "*.xpc" -o -name "*.app" \) -type d 2>/dev/null | sort -r)

# 3. Frameworks as bundles (codesign signs Versions/Current and seals its resources).
fw=0
while IFS= read -r f; do
  "${SIGN[@]}" "$f"
  fw=$((fw + 1))
done < <(find "$APP/Contents/Frameworks" -maxdepth 1 -name "*.framework" -type d | sort)
echo "[sign] $fw frameworks signed"

# 4. The app, with its entitlements.
"${SIGN[@]}" --entitlements "$ENT" "$APP"
echo "[sign] app signed"

# 5. Checks.
codesign --verify --deep --strict --verbose=2 "$APP"
# Each program file by this identity: --deep accepts one signed by somebody else or ad hoc, Apple's notary does not.
if [ "$IDENTITY" != "-" ]; then
  team="$(codesign -dv "$APP" 2>&1 | sed -n 's/^TeamIdentifier=//p')"
  bad=0
  while IFS= read -r f; do
    is_macho "$f" || continue
    got="$(codesign -dv --verbose=2 "$f" 2>&1 || true)"
    if ! grep -q "^TeamIdentifier=$team$" <<<"$got" || ! grep -q "^Timestamp=" <<<"$got"; then
      echo "[sign] NOT SIGNED BY $team: ${f#"$APP/"}" >&2; bad=$((bad + 1))
    fi
  done < <(find "$APP/Contents" -type f)
  [ "$bad" = 0 ] || { echo "[sign] $bad files are not signed with this identity" >&2; exit 1; }
  echo "[sign] every program file is signed by team $team, with a timestamp"
fi
codesign -dv --verbose=2 "$APP" 2>&1 | grep -E "^(Identifier|Format|Authority|TeamIdentifier|Timestamp|Runtime Version|CodeDirectory)" || true
codesign -d --entitlements - --xml "$APP" 2>/dev/null | plutil -p - 2>/dev/null || true
spctl -a -vv -t exec "$APP" 2>&1 || true   # before notarization: "rejected (Unnotarized Developer ID)" is expected
