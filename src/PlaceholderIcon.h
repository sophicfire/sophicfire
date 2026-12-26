// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Stand-in icons until DNURBS's own artwork exists: a rounded square with the command's initials.
// Rhino's and McNeel's icons are never used.

#include <QIcon>
#include <functional>

class QPainter;
#include <QString>

namespace PlaceholderIcon {

// Initials of a command name: "PolylineOnMesh" -> "POM", "4View" -> "4V".
QString initials(const QString& commandName);

// muted = true draws the not-yet-implemented look.
QIcon make(const QString& commandName, bool muted);

// The icon for a command: its own artwork (assets/icons/<id>.svg) once the command is implemented,
// otherwise the placeholder. See docs/图标规范.md.
QIcon forCommand(const QString& commandId, const QString& commandName, bool implemented);
bool hasArtwork(const QString& commandId);

// Roadmap 15, item 5: an icon drawn only when it is first shown, at the size it is shown at (card 56D's engine, for a
// panel's pictures that take time to work out: the panel is built with the window, long before anyone opens it).
// `draw` paints the picture into a square that many device pixels wide.
QIcon drawnLater(std::function<void(QPainter&, int)> draw);

}  // namespace PlaceholderIcon
