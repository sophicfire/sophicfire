// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card PERF-DWG (docs/commands/dwg_import.md, 大图纸性能): many plain lines are drawn in batches on the card. Run in the
// capture child process of dnurbs_viewport_tests (it has OpenGL): the picture of a drawing with hundreds of lines and
// block instances shows every line in its colour, a selected line in the selection colour, and the picture after the
// selection is dropped is the one before it.
#include <QImage>
#include <cmath>
#include <cstdio>
#include <functional>

#include "ViewportWidget.h"
#include "core/Blocks.h"
#include "core/Document.h"
#include "core/ObjectInfo.h"

namespace {
bool reddish(QRgb c) { return qRed(c) > 150 && qGreen(c) < 110 && qBlue(c) < 110; }
bool bluish(QRgb c) { return qBlue(c) > 150 && qRed(c) < 110 && qGreen(c) < 140; }
}  // namespace

void batchedLinesChecks(const std::function<void(bool, const char*)>& check)
{
    dn::Document doc;
    dn::Layer red{"Red", ON_Color(220, 30, 30)}, blue{"Blue", ON_Color(30, 60, 220)};
    const int r = doc.addLayer(red), b = doc.addLayer(blue);
    // 400 short lines on a grid, red and blue taking turns by row.
    std::vector<dn::ObjectId> lines;
    for (int i = 0; i < 20; ++i)
        for (int j = 0; j < 20; ++j)
            lines.push_back(doc.add(ON_LineCurve(ON_3dPoint(j * 10.0, i * 10.0, 0), ON_3dPoint(j * 10.0 + 6, i * 10.0, 0)), i % 2 ? b : r));
    // A block of two lines (an L) on the blue layer, placed 60 times to the right of the grid.
    const dn::ObjectId l1 = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(6, 0, 0)), b);
    const dn::ObjectId l2 = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 6, 0)), b);
    const dn::ObjectId first = dn::makeBlock(doc, {l1, l2}, ON_3dPoint(0, 0, 0), "L");
    const ON_UUID block = doc.blockNamed("L")->id;
    for (int k = 1; k < 60; ++k) dn::addInstance(doc, block, ON_Xform::TranslationTransformation(220 + (k % 6) * 12.0, (k / 6) * 12.0, 0), b);
    check(first != 0 && dn::blockInstances(doc, block).size() == 60, "PERF-DWG: 60 instances made");
    if (const dn::Object* o = doc.find(first)) {
        // The first instance moved where the others are (it was made at the origin, on the grid).
        doc.replace(first, [&] {
            ON_InstanceRef ref(*dn::instanceRef(*o));
            ref.Transform(ON_Xform::TranslationTransformation(220, 0, 0));
            return ref;
        }());
    }
    ViewportWidget vp(ViewportWidget::View::Top, QStringLiteral("Top"));
    vp.resize(640, 480);
    vp.setDocument(&doc);
    ON_BoundingBox all;
    for (const dn::Object& o : doc.objects()) all.Union(dn::objectBox(doc, o));
    vp.zoomTo(all);
    ViewportWidget::CaptureOptions opt;
    opt.width = 640, opt.height = 480;
    opt.grid = false, opt.axes = false;
    auto pixelNear = [&](const QImage& pic, const ON_3dPoint& p, const std::function<bool(QRgb)>& want) {
        const QPointF s = vp.worldToScreen(p);
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx) {
                const int x = int(s.x()) + dx, y = int(s.y()) + dy;
                if (x >= 0 && y >= 0 && x < pic.width() && y < pic.height() && want(pic.pixel(x, y))) return true;
            }
        return false;
    };
    const QImage before = vp.capture(opt);
    int shown = 0;
    for (int i = 0; i < 20; ++i)
        for (int j = 0; j < 20; ++j) shown += pixelNear(before, ON_3dPoint(j * 10.0 + 3, i * 10.0, 0), i % 2 ? bluish : reddish);
    std::printf("    batched lines: %d of 400 shown in their layer's colour\n", shown);
    check(shown == 400, "PERF-DWG: every line of the grid drawn in its layer's colour");
    int instances = 0;
    for (int k = 0; k < 60; ++k) instances += pixelNear(before, ON_3dPoint(220 + (k % 6) * 12.0 + 3, (k / 6) * 12.0, 0), bluish);
    check(instances == 60, "PERF-DWG: every block instance drawn where it is placed");
    // One line selected: it shows in the selection colour, the others as they were.
    doc.setSelection({lines[45]});
    const QImage picked = vp.capture(opt);
    auto yellowish = [](QRgb c) { return qRed(c) > 180 && qGreen(c) > 150 && qBlue(c) < 120; };
    check(pixelNear(picked, ON_3dPoint(5 * 10.0 + 3, 2 * 10.0, 0), yellowish), "PERF-DWG: the selected line in the selection colour");
    check(pixelNear(picked, ON_3dPoint(6 * 10.0 + 3, 2 * 10.0, 0), reddish), "PERF-DWG: its neighbour as it was");
    doc.clearSelection();
    const QImage after = vp.capture(opt);
    int differ = 0;
    for (int y = 0; y < before.height(); ++y)
        for (int x = 0; x < before.width(); ++x) differ += before.pixel(x, y) != after.pixel(x, y);
    check(differ == 0, "PERF-DWG: the picture after the selection is dropped is the one before it");
    // A layer turned off: its lines and the instances on it go.
    dn::Layer off = doc.layers()[size_t(b)];
    off.visible = false;
    doc.setLayer(b, off);
    const QImage hidden = vp.capture(opt);
    check(!pixelNear(hidden, ON_3dPoint(3, 10, 0), bluish) && pixelNear(hidden, ON_3dPoint(3, 0, 0), reddish) &&
              !pixelNear(hidden, ON_3dPoint(223, 12, 0), bluish),
          "PERF-DWG: a layer turned off takes its lines and instances with it");
    dn::Layer on = doc.layers()[size_t(b)];
    on.visible = true;
    doc.setLayer(b, on);

    // The view's own frames (not a capture) keep each object's lines between frames: what changed must show at once.
    // The grabbed picture is in device pixels: points are looked for by the widget's own scale.
    auto frame = [&] { return vp.grabFramebuffer(); };
    auto near = [&](const QImage& pic, const ON_3dPoint& p, const std::function<bool(QRgb)>& want) {
        const double k = double(pic.width()) / vp.width();
        const QPointF s = vp.worldToScreen(p) * k;
        for (int dy = -3; dy <= 3; ++dy)
            for (int dx = -3; dx <= 3; ++dx) {
                const int x = int(s.x()) + dx, y = int(s.y()) + dy;
                if (x >= 0 && y >= 0 && x < pic.width() && y < pic.height() && want(pic.pixel(x, y))) return true;
            }
        return false;
    };
    const QImage still0 = frame(), still1 = frame();
    check(still0 == still1 && near(still0, ON_3dPoint(3, 0, 0), reddish), "PERF-DWG: a still view draws the same frame again");
    doc.setSelection({lines[0]});
    const QImage sel = frame();
    check(near(sel, ON_3dPoint(3, 0, 0), yellowish) && near(sel, ON_3dPoint(13, 0, 0), reddish), "PERF-DWG: kept lines: a selection shows at once");
    doc.clearSelection();
    check(frame() == still0, "PERF-DWG: kept lines: the selection dropped, the frame as before");
    // A line moved (a new geometry), one deleted, a layer's colour changed: each shows in the next frame.
    doc.replace(lines[1], ON_LineCurve(ON_3dPoint(10, 50, 0), ON_3dPoint(16, 50, 0)));
    doc.remove(lines[2]);
    dn::Layer recoloured = doc.layers()[size_t(r)];
    recoloured.color = ON_Color(30, 60, 220);
    doc.setLayer(r, recoloured);
    const QImage changed = frame();
    check(near(changed, ON_3dPoint(13, 50, 0), bluish) && !near(changed, ON_3dPoint(13, 0, 0), bluish) &&
              !near(changed, ON_3dPoint(23, 0, 0), bluish) && near(changed, ON_3dPoint(33, 0, 0), bluish),
          "PERF-DWG: kept lines: a moved, a deleted line and a layer's new colour show in the next frame");
}
