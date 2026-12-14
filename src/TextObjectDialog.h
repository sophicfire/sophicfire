// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// TextObject's window (docs/commands/text_object.md): the text and how to make it. The settings are kept for next
// time while the program runs.

#include <optional>

#include "TextOutlines.h"

class QWidget;

namespace TextObjectDialog {
// Shows the window; the settings chosen, or nothing when cancelled.
std::optional<TextSettings> ask(QWidget* parent);
// Card 39M2c: the last settings used (the text empty), which TextObject's options start from.
TextSettings last();
}
