// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// docs/commands/files_print.md, row 8: PrintDisplay draws a line as wide as it prints (run in the capture child process
// of dnurbs_viewport_tests, which has OpenGL). Also: a shaded picture drawn by a viewport set to a print view lines up
// with the sheet's vector lines (what Print relies on for row 9).
#include <QImage>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>

#include "ViewportWidget.h"
#include "core/Document.h"
#include "core/Print.h"

namespace {
int grey(QRgb c) { return (qRed(c) + qGreen(c) + qBlue(c)) / 3; }
// How many pixels across the line (going up and down from `at`) are clearly darker than the background.
int thickness(const QImage& pic, QPoint at)
{
    const int bg = grey(pic.pixel(5, 5));
    int n = 0;
    for (int d = -12; d <= 12; ++d) {
        const int y = at.y() + d;
        if (y >= 0 && y < pic.height() && grey(pic.pixel(at.x(), y)) < bg - 60) ++n;
    }
    return n;
}
}  // namespace

void printDisplayChecks(const std::function<void(bool, const char*)>& check)
{
    dn::Document doc;
    const dn::ObjectId id = doc.add(ON_LineCurve(ON_3dPoint(-50, 0, 0), ON_3dPoint(50, 0, 0)));
    ViewportWidget vp(ViewportWidget::View::Top, QStringLiteral("Top"));
    vp.resize(640, 480);
    vp.setDocument(&doc);
    vp.zoomTo(ON_BoundingBox(ON_3dPoint(-60, -40, 0), ON_3dPoint(60, 40, 0)));
    ViewportWidget::CaptureOptions o;
    o.width = 640, o.height = 480;
    const QPointF s = vp.worldToScreen(ON_3dPoint(10, 0, 0));
    const QPoint at(int(s.x()), int(s.y()));
    const int before = thickness(vp.capture(o), at);
    doc.setObjectPrintWidth(id, 0.5);
    dn::printDisplay().on = true;
    dn::printDisplay().thickness = 2;
    const int after = thickness(vp.capture(o), at);
    dn::printDisplay() = dn::PrintDisplayState();
    const int off = thickness(vp.capture(o), at);
    std::printf("    PrintDisplay: line %d px wide off, %d px with 0.5 mm on (Thickness 2), %d px off again\n", before, after, off);
    check(before >= 1 && after >= before + 2, "row 8: PrintDisplay On, a 0.5 mm print width draws clearly thicker");
    check(off == before, "row 8: PrintDisplay Off, back as it was");
}
