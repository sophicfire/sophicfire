// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// TileFaces' tile picker (docs/commands/subd_nodes_tiles.md; batch 23 card F): the built-in tile units and the ones
// saved with SaveTile, each with a small picture drawn from its mesh.

#include <QImage>
#include <QString>
#include <optional>
#include <string>

class QWidget;
class QDialog;
class ON_Mesh;

namespace dn {

// A picture of a unit mesh: its faces shaded, seen from above at an angle (drawn back to front).
QImage tileThumbnail(const ON_Mesh& unit, int size);
// The picker's window, made and filled but not shown (its list is the child "tileList", the search box "tileSearch",
// the categories "tileCategories"); the caller owns it.
QDialog* makeTilePicker(QWidget* parent, const std::string& current);
// The picker, opened on `current`; the chosen unit's name, nothing when cancelled.
std::optional<std::string> pickTile(QWidget* parent, const std::string& current);

}  // namespace dn
