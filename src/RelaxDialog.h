// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SubDRelax's window (docs/commands/subd_stitch_relax.md): strength, rounds, rings, PreserveBoundary and Tangential.
// Every change is passed on at once so the viewports can show the result before OK.

#include <functional>
#include <optional>

#include "core/SubDRelax.h"

class QWidget;

namespace RelaxDialog {
// Shows the window starting from `start`, calling `changed` on each change; the options chosen, or nothing when cancelled.
std::optional<dn::RelaxOptions> ask(QWidget* parent, const dn::RelaxOptions& start, const std::function<void(const dn::RelaxOptions&)>& changed);
}
