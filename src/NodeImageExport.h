// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card NODEIMG (docs/commands/node_image_export.md): the node graph written out as a picture that can be read: PNG at a
// scale or a width, SVG (text kept as text) or PDF; always in full detail whatever the canvas's zoom, on white, without
// the dot grid; the whole graph, the selected nodes, one comment frame or given nodes, with a margin.

#include <QImage>
#include <QSize>
#include <QString>
#include <QStringList>
#include <optional>

#include "NodeCanvas.h"

class NodeEditorWindow;

namespace nodeimg {

enum class Format { Png, Svg, Pdf };
std::optional<Format> formatFrom(const QString& word);  // "png", "svg", "pdf" (any case, a leading dot allowed)
QString suffixOf(Format f);

struct Options {
    Format format = Format::Png;
    double scale = 2;  // PNG: pixels per canvas unit (1, 2, 4 ...)
    int width = 0;     // PNG: the picture's width in pixels instead (0: by scale)
    NodeCanvas::ImageScope scope;
    double margin = 40;  // canvas units around what is drawn
};

struct Result {
    bool ok = false;
    QString error;
    QString path;
    QSize size;        // PNG: pixels; SVG and PDF: canvas units (points)
    double scale = 1;  // PNG: the scale used (lowered for a picture too big)
    int nodes = 0;
    QStringList notes;
    QRectF source;     // card 77H: the canvas rectangle drawn (margin included), so a point on the canvas can be found in the picture
};

// A file in the temporary folder for a picture of this format (the MCP op's default).
QString tempPath(Format f);
// Writes the picture; `path` gets the format's suffix when it has none (or another).
Result write(NodeCanvas* canvas, const Options& o, const QString& path);
// The PNG drawn in memory (tests, the MCP answer); null when the scope covers nothing.
QImage render(NodeCanvas* canvas, const Options& o, Result* info = nullptr);

// The Export Image dialog (the toolbar, the canvas's right-click menu): format, size, what to draw, margin; then where.
// `scope` is the choice it opens with. False when cancelled or it could not be written (the editor says why).
bool exportDialog(NodeEditorWindow* editor, const NodeCanvas::ImageScope& scope);

}  // namespace nodeimg
