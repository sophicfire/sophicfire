// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 56B (docs/commands/batch56_plan.md): keeping Sophicfire out of macOS's App Nap while AI work goes on.
//
// App Nap slows an app whose windows are hidden, covered or minimised: its timers come late and its main thread gets a
// sliver of a core. Card 64E held a "user-initiated" activity for a headless instance's whole life; batch 55 saw the
// same stall in a windowed `--control` instance (a long MCP job at 0% CPU for about 350 s). Now:
//
//   holdForLife(reason)   headless and --control instances (they exist to answer calls): held until the process ends.
//   touch()               a request on the control channel (a windowed Sophicfire with AI control on): held from now
//                         until the grace period (default 180 s, DNURBS_AWAKE_GRACE_S) passes with no request; an MCP
//                         client waiting on long work polls `state`, which keeps it held, so a long job is never napped,
//                         and an idle app naps again as before.
//   held()                whether an activity is held now (for the `memory` / `state` answers and the tests).
//
// Elsewhere than macOS these do nothing.
namespace dn::awake {

void holdForLife(const char* reason);
void touch();
bool held();
// The grace period in seconds (DNURBS_AWAKE_GRACE_S, else 180).
double graceSeconds();

}  // namespace dn::awake
