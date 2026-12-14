// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63A (docs/commands/batch63_pattern_cloth.md): the Properties panel's pattern piece rows, and the pattern view's
// overlay painted (the same painting the viewports use) into an image. Called from the panel tests' main
// (tests/test_layers_panel.cpp).
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <cmath>
#include <cstdio>

#include "PatternOverlayPaint.h"
#include "PropertiesPanel.h"
#include "core/Document.h"
#include "core/Pattern.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_pattern_panel_63a.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

dn::ObjectId rect(dn::Document& doc, double x0, double y0, double w, double h)
{
    ON_Polyline p;
    p.Append(ON_3dPoint(x0, y0, 0));
    p.Append(ON_3dPoint(x0 + w, y0, 0));
    p.Append(ON_3dPoint(x0 + w, y0 + h, 0));
    p.Append(ON_3dPoint(x0, y0 + h, 0));
    p.Append(p[0]);
    ON_PolylineCurve c(p);
    return doc.add(c);
}

// How many pixels in the image are near this colour.
int pixelsOf(const QImage& img, const ON_Color& c, int tol = 40)
{
    int n = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const QColor p = img.pixelColor(x, y);
            if (std::abs(p.red() - c.Red()) + std::abs(p.green() - c.Green()) + std::abs(p.blue() - c.Blue()) < tol) ++n;
        }
    return n;
}

// The colour at a world point (looking around it a little for the line's pixels).
bool colourNear(const QImage& img, const QPointF& at, const ON_Color& c)
{
    for (int dy = -3; dy <= 3; ++dy)
        for (int dx = -3; dx <= 3; ++dx) {
            const int x = int(std::lround(at.x())) + dx, y = int(std::lround(at.y())) + dy;
            if (x < 0 || y < 0 || x >= img.width() || y >= img.height()) continue;
            const QColor p = img.pixelColor(x, y);
            if (std::abs(p.red() - c.Red()) + std::abs(p.green() - c.Green()) + std::abs(p.blue() - c.Blue()) < 40) return true;
        }
    return false;
}

}  // namespace

void patternPanelChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    QString said;
    PropertiesPanel panel(doc, [&](const QString& s) { said = s; });
    const dn::ObjectId a = rect(doc, 0, 0, 100, 60);
    const dn::ObjectId b = rect(doc, 150, 0, 100, 60);
    std::string why;
    CHECK(dn::makePiece(doc, a, "Front", &why));
    CHECK(dn::makePiece(doc, b, "Back", &why));
    dn::SeamSide sa{doc.find(a)->uuid, 0}, sb{doc.find(b)->uuid, 0};
    dn::ObjectId pid = 0;
    CHECK(dn::parseSegmentRef(doc, "Front.seg2", pid, sa.segment));
    CHECK(dn::parseSegmentRef(doc, "Back.seg4", pid, sb.segment));
    std::string seamName;
    CHECK(dn::addSeam(doc, sa, {sb}, {}, &why, &seamName));

    // ---- the Properties panel
    doc.setSelection({a});
    panel.refresh();
    CHECK(panel.patternBox() && !panel.patternBox()->isHidden());
    CHECK(panel.findChild<QLineEdit*>(QStringLiteral("PieceName"))->text() == QStringLiteral("Front"));
    CHECK(panel.patternText().contains(QStringLiteral("seg1")) && panel.patternText().contains(QStringLiteral("seg4")));
    CHECK(panel.patternText().contains(QStringLiteral("seam1")) && panel.patternText().contains(QStringLiteral("Back.seg4")));
    CHECK(!panel.patternText().contains(QStringLiteral("⚠")));  // 60 against 60
    CHECK(panel.setPieceKind(true));
    CHECK(doc.find(a)->pattern->rigid);
    CHECK(panel.findChild<QComboBox*>(QStringLiteral("PieceKind"))->currentIndex() == 1);
    doc.undo();
    panel.refresh();
    CHECK(!doc.find(a)->pattern->rigid);
    CHECK(panel.findChild<QComboBox*>(QStringLiteral("PieceKind"))->currentIndex() == 0);
    CHECK(panel.setPieceShrink(1.2));
    CHECK(std::abs(doc.find(a)->pattern->shrink - 1.2) < 1e-9);
    CHECK(std::abs(panel.findChild<QDoubleSpinBox*>(QStringLiteral("PieceShrink"))->value() - 1.2) < 1e-9);
    // The spin box itself: a value typed there is one undo step.
    panel.findChild<QDoubleSpinBox*>(QStringLiteral("PieceForce"))->setValue(-200);
    CHECK(std::abs(doc.find(a)->pattern->force + 200) < 1e-9);
    CHECK(panel.setPieceThickness(1.5));
    CHECK(std::abs(doc.find(a)->pattern->thickness - 1.5) < 1e-9);
    CHECK(panel.setPieceColor(ON_Color(200, 30, 40)));
    CHECK(doc.find(a)->pattern->color == ON_Color(200, 30, 40));
    CHECK(panel.setPieceGrain(30));
    CHECK(doc.find(a)->pattern->grain && std::abs(*doc.find(a)->pattern->grain - 30) < 1e-9);
    CHECK(panel.setPieceGrain(std::nullopt));
    CHECK(!doc.find(a)->pattern->grain);
    CHECK(panel.setPieceName(QStringLiteral("前片")));
    CHECK(doc.find(a)->pattern->name == "前片" && doc.find(a)->name == "前片");
    CHECK(!panel.setPieceName(QStringLiteral("Back")));  // another piece's name: refused, said
    CHECK(!said.isEmpty());
    // Its 3D placement selected: the same rows.
    const dn::Object* proxy = dn::proxyOf(doc, *doc.find(a));
    CHECK(proxy != nullptr);
    if (proxy) {
        doc.setSelection({proxy->id});
        panel.refresh();
        CHECK(!panel.patternBox()->isHidden());
        CHECK(panel.findChild<QLineEdit*>(QStringLiteral("PieceName"))->text() == QStringLiteral("前片"));
    }
    // A seam whose sides differ: marked.
    const dn::ObjectId c = rect(doc, 300, 0, 100, 90);
    CHECK(dn::makePiece(doc, c, "Side", &why));
    dn::SeamSide sc{doc.find(c)->uuid, 0};
    CHECK(dn::parseSegmentRef(doc, "Side.seg2", pid, sc.segment));  // 90 long
    dn::SeamSide sa4{doc.find(a)->uuid, 0};
    CHECK(dn::parseSegmentRef(doc, "前片.seg4", pid, sa4.segment));  // 60 long
    CHECK(dn::addSeam(doc, sa4, {sc}, {}, &why));
    doc.setSelection({a});
    panel.refresh();
    CHECK(panel.patternText().contains(QStringLiteral("⚠")));
    // Nothing of a piece selected: hidden.
    doc.setSelection({});
    panel.refresh();
    CHECK(panel.patternBox()->isHidden());

    // ---- the pattern view's overlay: the seam in one colour on both sides, in both views; the mismatch yellow.
    const auto pattern = dn::patternOverlay(doc, 1);
    const auto placed = dn::patternOverlay(doc, 2);
    CHECK(!pattern.lines.empty() && !placed.lines.empty() && !pattern.arrows.empty());
    ON_BoundingBox box;
    for (const dn::Object* o : dn::pieceObjects(doc)) box.Union(o->geometry->BoundingBox());
    const double scale = 560.0 / box.Diagonal().x;
    auto top = [&](const ON_3dPoint& w) { return QPointF(20 + (w.x - box.m_min.x) * scale, 380 - (w.y - box.m_min.y) * scale); };
    QImage img(600, 400, QImage::Format_RGB32);
    img.fill(Qt::white);
    {
        QPainter p(&img);
        paintPatternOverlay(p, pattern, top, true);
    }
    const ON_Color seam1 = dn::seamColor(0);
    // Front.seg2 runs x = 100, y 0..60; Back.seg4 runs x = 150, y 60..0: both in seam1's colour, near their middles.
    CHECK(colourNear(img, top(ON_3dPoint(100, 12, 0)), seam1));  // off the middle, where the names are
    CHECK(colourNear(img, top(ON_3dPoint(150, 12, 0)), seam1));
    CHECK(pixelsOf(img, dn::kMismatchColor) > 20);  // seam2 (60 against 90): yellow
    CHECK(colourNear(img, top(ON_3dPoint(400, 15, 0)), dn::kMismatchColor));
    // Unsewn segments in their own colours (Front.seg1, the bottom side, the first colour).
    CHECK(colourNear(img, top(ON_3dPoint(20, 0, 0)), dn::segmentColor(0)));
    // The 3D side: the placements where the pieces lie (none moved), the same seam colour.
    QImage img3(600, 400, QImage::Format_RGB32);
    img3.fill(Qt::white);
    {
        QPainter p(&img3);
        paintPatternOverlay(p, placed, top, false);
    }
    CHECK(colourNear(img3, top(ON_3dPoint(100, 30, 0)), seam1));
    CHECK(colourNear(img3, top(ON_3dPoint(150, 30, 0)), seam1));
    // The pattern view shows only the 版片 layer; the 3D view beside it all but it.
    const auto ov1 = dn::patternLayerOverride(doc, 1), ov2 = dn::patternLayerOverride(doc, 2);
    CHECK(ov1 && ov2);
    if (ov1 && ov2) {
        const int pl = dn::findPatternLayer(doc), placeLayer = dn::findPlacementLayer(doc);
        CHECK(pl >= 0 && placeLayer >= 0);
        CHECK(!ov1->hide.count(pl) && ov1->hide.count(placeLayer));
        CHECK(ov2->hide.count(pl) && !ov2->hide.count(placeLayer));
        {
            const dn::PatternDrawScope scope(doc, 1);
            CHECK(doc.isVisible(*doc.find(a)) && !doc.isVisible(*dn::proxyOf(doc, *doc.find(a))));
        }
        {
            const dn::PatternDrawScope scope(doc, 2);
            CHECK(!doc.isVisible(*doc.find(a)) && doc.isVisible(*dn::proxyOf(doc, *doc.find(a))));
        }
        CHECK(doc.isVisible(*doc.find(a)) && doc.isVisible(*dn::proxyOf(doc, *doc.find(a))));
    }
}
