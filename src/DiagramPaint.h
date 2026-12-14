// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 41B (docs/commands/diagram.md): painting a diagram sheet (core/Diagram.h) with Qt: the preview, the 2x PNG and
// the PDF. The SVG comes from the core (dn::diagramSvg). Text is set in the style's fonts, the bundled OFL ones (IBM Plex
// Mono, Noto Sans SC, assets/fonts) registered once.

#include <QImage>
#include <QString>

class QPainter;

namespace dn {
struct DiagramSheet;
}

// Registers the bundled fonts (once); how many families were added.
int loadDiagramFonts();
// Where the bundled fonts were looked for and found (empty: not found; the system's fonts stand in).
QString diagramFontsFolder();
void paintDiagram(QPainter& p, const dn::DiagramSheet& sheet);
// The sheet as a picture, `scale` pixels per drawing unit (2: the 2x PNG).
QImage diagramImage(const dn::DiagramSheet& sheet, double scale = 2);
// Writes the file; false with `why` when it could not.
bool writeDiagramFile(const dn::DiagramSheet& sheet, const QString& path, QString* why = nullptr);
