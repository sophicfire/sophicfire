// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// QuadRemesh's window (docs/commands/remesh_ngons.md): TargetQuadCount, AdaptiveSize, DetectHardEdges, Symmetry and
// Output. Preview passes the settings on, so the viewports show the quads before OK.

#include <functional>
#include <optional>

#include "core/QuadRemesh.h"

class QWidget;

namespace QuadRemeshDialog {
// Shows the window for objects whose meshes have `faces` faces, starting from `start`; `preview` is called when Preview
// is pressed. The settings chosen, or nothing when cancelled.
std::optional<dn::QuadRemeshSettings> ask(QWidget* parent, const dn::QuadRemeshSettings& start, long faces,
                                          const std::function<void(const dn::QuadRemeshSettings&)>& preview);
}
