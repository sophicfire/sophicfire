// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Text's and EditText's window (docs/commands/text_leader_dot.md): the words, several lines if wanted, and for a text
// the letters' height.

#include <optional>

#include "core/Command.h"

class QWidget;

namespace AnnotationTextDialog {
// Shows the window starting from `start`; what was entered, or nothing when cancelled.
std::optional<dn::AnnotationRequest> ask(QWidget* parent, const dn::AnnotationRequest& start);
}
