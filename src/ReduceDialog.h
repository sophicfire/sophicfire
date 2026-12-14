// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ReduceMesh's window (docs/commands/mesh_reduce_trim.md): the share of faces to keep (a slider and a percent) or a face
// count, KeepBoundary and KeepCreases. Every change is passed on at once so the viewports show the reduced meshes before OK.

#include <functional>
#include <optional>

#include "core/MeshReduce.h"

class QWidget;

namespace ReduceDialog {
// Shows the window for meshes of `faces` faces starting from `start`, calling `changed` on each change; the request
// chosen, or nothing when cancelled.
std::optional<dn::ReduceRequest> ask(QWidget* parent, const dn::ReduceRequest& start, long faces,
                                     const std::function<void(const dn::ReduceRequest&)>& changed);
}
