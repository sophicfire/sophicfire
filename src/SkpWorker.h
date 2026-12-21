// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SketchUp files (docs/commands/skp.md) are read and written in a process of their own, this program run again as
// `Sophicfire --skp-worker ...`: the gigabytes a big file takes are given back when it ends, and a damaged file brings
// down only it. No window, no settings, no Dock icon: main() goes to dn::skpWorkerMain before anything else.
namespace dn::skp {
// Sets the core's hook (dn::setSkpWorker). Called once at start.
void install();
}  // namespace dn::skp
