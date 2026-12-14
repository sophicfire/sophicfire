// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "TextOutlines.h"

#include <algorithm>
#include <cmath>

#include <QFont>
#include <QFontMetricsF>
#include <QPainterPath>
#include <QStringList>

namespace {

// One closed contour of a painter path (y down, in font units) as a curve (y up, scaled and moved): a polycurve that
// turns sharply only between its segments (each run of smoothly joined curved pieces made one NURBS segment; straight
// pieces stay lines), so it explodes into the letter's strokes and its extrusion gets a flat wall for each straight side.
std::shared_ptr<const ON_Curve> contour(const std::vector<std::pair<int, QPointF>>& els, double scale, double dx, double dy)
{
    auto at = [&](const QPointF& p) { return ON_3dPoint(p.x() * scale + dx, -p.y() * scale + dy, 0); };
    std::vector<std::unique_ptr<ON_Curve>> pieces;
    ON_3dPoint cur = at(els.front().second);
    const ON_3dPoint start = cur;
    const double tiny = 1e-9 * std::max(1.0, scale);
    for (size_t i = 1; i < els.size(); ++i) {
        const int type = els[i].first;
        if (type == QPainterPath::LineToElement) {
            const ON_3dPoint to = at(els[i].second);
            if (to.DistanceTo(cur) > tiny) pieces.push_back(std::make_unique<ON_LineCurve>(cur, to));
            cur = to;
        } else if (type == QPainterPath::CurveToElement && i + 2 < els.size()) {
            ON_BezierCurve bz(3, false, 4);
            bz.SetCV(0, cur);
            bz.SetCV(1, at(els[i].second));
            bz.SetCV(2, at(els[i + 1].second));
            const ON_3dPoint to = at(els[i + 2].second);
            bz.SetCV(3, to);
            auto n = std::make_unique<ON_NurbsCurve>();
            bz.GetNurbForm(*n);
            if (to.DistanceTo(cur) > tiny || n->ControlPolygonLength() > tiny) pieces.push_back(std::move(n));
            cur = to;
            i += 2;
        }
    }
    if (cur.DistanceTo(start) > tiny) pieces.push_back(std::make_unique<ON_LineCurve>(cur, start));
    if (pieces.empty()) return nullptr;
    // Corners: where one piece leaves at an angle to the way the one before arrives.
    const size_t n = pieces.size();
    // Also where a straight piece meets a curved one, even smoothly: a flat wall and a curved wall then stay apart
    // (one face bending from flat into round shades with a smear across it).
    auto corner = [&](size_t k) {  // between piece k-1 and piece k
        const ON_Curve* before = pieces[(k + n - 1) % n].get();
        const ON_Curve* after = pieces[k].get();
        if ((ON_LineCurve::Cast(before) != nullptr) != (ON_LineCurve::Cast(after) != nullptr)) return true;
        ON_3dVector a = before->TangentAt(before->Domain().Max());
        ON_3dVector b = after->TangentAt(after->Domain().Min());
        return a * b < std::cos(2.0 * ON_PI / 180);
    };
    size_t first = 0;
    while (first < n && !corner(first)) ++first;
    if (first == n) first = 0;  // smooth all round (an O drawn in one go): one run
    std::vector<std::unique_ptr<ON_Curve>> runs;
    for (size_t k = 0; k < n;) {
        ON_PolyCurve run;
        size_t m = 0;
        do {
            run.Append(pieces[(first + k + m) % n]->DuplicateCurve());
            ++m;
        } while (k + m < n && !corner((first + k + m) % n));
        if (m == 1) runs.emplace_back(run.SegmentCurve(0)->DuplicateCurve());
        else runs.emplace_back(run.NurbsCurve());
        k += m;
    }
    if (runs.size() == 1) {
        std::shared_ptr<ON_Curve> one(std::move(runs[0]));
        return one->IsClosed() ? one : nullptr;
    }
    auto pc = std::make_shared<ON_PolyCurve>();
    for (auto& r : runs) pc->AppendAndMatch(r.release());
    return pc->IsClosed() ? pc : nullptr;
}

}  // namespace

std::vector<std::shared_ptr<const ON_Curve>> textOutlines(const TextSettings& s)
{
    std::vector<std::shared_ptr<const ON_Curve>> out;
    QFont font(s.family);
    font.setPointSizeF(200);  // large, so the outlines Qt gives are fine
    font.setBold(s.bold);
    font.setItalic(s.italic);
    const QFontMetricsF fm(font);
    const double cap = fm.capHeight() > 0 ? fm.capHeight() : fm.ascent() * 0.7;
    const double scale = s.height / cap;
    const QStringList lines = s.text.split(u'\n');
    for (int li = 0; li < lines.size(); ++li) {
        const QString& line = lines[li];
        if (line.trimmed().isEmpty()) continue;
        QPainterPath path;
        path.addText(QPointF(0, 0), font, line);
        const double width = fm.horizontalAdvance(line) * scale;
        const double dx = s.align == TextSettings::Align::Left ? 0 : s.align == TextSettings::Align::Center ? -width / 2 : -width;
        const double dy = -1.6 * s.height * li;
        std::vector<std::pair<int, QPointF>> els;
        auto flush = [&]() {
            if (els.size() > 1)
                if (auto c = contour(els, scale, dx, dy)) out.push_back(c);
            els.clear();
        };
        for (int i = 0; i < path.elementCount(); ++i) {
            const QPainterPath::Element e = path.elementAt(i);
            if (e.type == QPainterPath::MoveToElement) flush();
            els.push_back({int(e.type), QPointF(e.x, e.y)});
        }
        flush();
    }
    return out;
}
