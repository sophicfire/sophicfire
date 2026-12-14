// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Smooth's window (docs/commands/smooth_softmove.md): the factor, the number of steps, which axes, FixBoundaries and World
// or CPlane. Every change is passed on at once so the viewports can show the result before OK.

#include <functional>
#include <optional>

#include "core/Smooth.h"

class QWidget;

namespace SmoothDialog {
// Shows the window starting from `start`, calling `changed` on each change; the settings chosen, or nothing when cancelled.
std::optional<dn::SmoothSettings> ask(QWidget* parent, const dn::SmoothSettings& start,
                                      const std::function<void(const dn::SmoothSettings&)>& changed);
}
