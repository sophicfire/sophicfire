// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card LIKE (docs/commands/likeness.md): the window's side of check likeness: the likeness={...} options read into
// the core's request, reference images loaded (given with their placement, or the views' placed background bitmaps
// found by the direction they face), and the overlay pictures drawn: ours over the reference, ours outside in red,
// missing in blue, the largest gaps numbered, the reference's turns in green. Kept apart from MainWindowControl.cpp and
// McpBridge.cpp (a few hook lines there).

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <QJsonObject>
#include <QString>

#include "core/Likeness.h"
#include "core/ViewImages.h"

namespace dnmcp::likeness {

// The check's arguments' likeness part (likeness={...} or true) read into `out`; false with `why` when it does not read.
// Returns true and leaves `out` unset when likeness is not asked for.
bool requestOf(const QJsonObject& req, std::optional<dn::LikenessRequest>& out, QString& why);

// The images: likeness.images=[{"view", "path", "origin", "width", "height", "plane"}], else each view's placed bitmap
// (plane mode) of the viewports given as (title, bitmap). Notes say what was used or how to place one.
void loadImages(const QJsonObject& req, const std::vector<std::pair<QString, dn::ViewBitmap>>& bitmaps, dn::LikenessRequest& out,
                QStringList& notes, QString& why);

// The pictures: one PNG a view plus all of them stacked, in `dir` (made when missing); answers {"pictures": [paths],
// "picture_png": the stacked one as base64 when inlined}.
QJsonObject pictures(const dn::LikenessResult& r, const QString& dir, bool inlined, int maxWidth = 1100);
// Card CAGE3: the structure drawings (likeness.drawing=true), SW and side, ours beside the reference: answers
// {"drawing_pictures": [paths], "drawing": the stacked one, "drawing_sections": [each section's reason], "drawing_png"}.
QJsonObject drawingPictures(const dn::LikenessResult& r, const QString& dir, bool inlined, int maxWidth = 1100);

// The default folder for the pictures (the system's temporary folder / sophicfire-likeness).
QString defaultDir();

}  // namespace dnmcp::likeness
