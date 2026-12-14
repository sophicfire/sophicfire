// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66A (docs/commands/batch66_jewelry_language.md "66A"): painting a jewelry entry's tiles (core/JewelryPreviews.h)
// with Qt. Each tile is drawn at its own scale so it fills its square (the 12 mm earrings as large as the 60 mm bangle);
// a style's four in a 2 x 2 square, a type's two side by side. Used by the preview tool and the Jewelry window.

#include <QImage>
#include <QString>
#include <string>
#include <vector>

#include "core/JewelryPreviews.h"

// One tile as a picture, `pixels` square (a pale grey ground; a tile that was not made says why in grey).
QImage jewelryTileImage(const dn::jewelry::previews::Tile& t, int pixels);
// The same in two halves: the drawing (no Qt: a preview thread makes it) and its painting (on the window's thread).
dn::DiagramSheet jewelryTileSheet(const dn::jewelry::previews::Tile& t);
QImage jewelryTileImage(const dn::DiagramSheet& sheet, int pixels, const std::string& why = {});
// The tiles composed: 2 x 2 for four, side by side for two, each `pixels` square; `labels` writes each tile's piece
// under it (small, grey).
QImage jewelrySheetImage(const std::vector<dn::jewelry::previews::Tile>& tiles, int pixels, bool labels = false);
// A picture as 8-bit with a palette of greys and its most used colours (line drawings keep their look at a fraction of
// the size), as the other ready-made pictures are written.
QImage jewelryPaletteImage(const QImage& full);
