// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card RELEASE (docs/commands/release.md, section "Sparkle"): checking for a newer version, on the Mac with Sparkle
// (MIT). Built when Sparkle.framework is in third_party/Sparkle (tools/release/fetch_sparkle.sh); without it none of
// this is compiled. An app built for working on it has no appcast address: there it never starts and nothing is checked.
//
// What was agreed: a small appcast signed with the owner's EdDSA key; never a forced update (a newer version is shown,
// the person chooses); the automatic check can be switched off (Settings, and Sparkle's own first-run question); only
// the version number goes out (the request's User-Agent "Sophicfire/<version> Sparkle/<version>", no system profile);
// get_state tells AI clients when a newer version is out ("update": {...}).

#include <QJsonObject>
#include <QString>

namespace dn::update {

// Whether this app has an appcast address and a public key (a packaged one); without them the rest does nothing.
bool configured();
// Starts Sparkle's updater once the window is up: the appcast address and the public key come from Info.plist
// (SUFeedURL, SUPublicEDKey, written by tools/release/package.py when Sparkle is built in).
void start();
// The automatic daily check, on or off (Sparkle keeps it in the app's settings as SUEnableAutomaticChecks).
bool automaticChecks();
void setAutomaticChecks(bool on);
// Help > Check for Updates...: Sparkle's own window, which says "up to date" or offers the new version.
void checkNow();
// For get_state: {"automatic": bool, "available": bool, "latest": "x.y.z", "notes": url} once a check found one.
QJsonObject stateJson();

}  // namespace dn::update
