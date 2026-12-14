// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// How linetypes look in the panels (docs/commands/linetypes.md): a short line drawn with a linetype's dashes, and a menu
// to choose one from, each row its look at full size beside its name.

#include <optional>
#include <vector>

#include <QPixmap>
#include <QString>

#include "opennurbs.h"

class QWidget;

namespace LinetypeLook {

// `width` pixels long, the dashes at `scale` times their screen size; null: a solid line.
QPixmap pixmap(const ON_Linetype* lt, int width, double scale);
// Its name ("Continuous" for null).
QString name(const ON_Linetype* lt);

struct Choice {
    QString label;
    int value = -1;                    // what choosing it gives
    const ON_Linetype* look = nullptr; // drawn so (null: solid)
};
// A menu at the pointer; the value chosen, or nothing when closed without a choice. `current` gets the tick.
std::optional<int> choose(QWidget* parent, const std::vector<Choice>& choices, std::optional<int> current);

}  // namespace LinetypeLook
