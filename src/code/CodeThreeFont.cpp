// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-JS2 (docs/commands/three_js_scripts_2.md): a three.js Font from a font installed on the system, read by Qt as
// the TextObject command reads it (src/TextOutlines.cpp: QFont by family, bold, italic; Helvetica when none is named), so
// TextGeometry works without a font file. Each glyph's outline is written as typeface JSON does it ('m x y', 'l x y',
// 'b x y c1x c1y c2x c2y' with the end point first, y up, in units of `resolution` per em), outlines turned clockwise and
// holes counter-clockwise (by how deep each contour sits inside the others), the way three.js's ShapePath.toShapes takes
// a font's solids and holes.
#include "code/CodeThree.h"

#include <QCoreApplication>
#include <QFont>
#include <QGuiApplication>
#include <QHash>
#include <QMutex>
#include <QPainterPath>
#include <QRawFont>

#include <cmath>
#include <vector>

namespace dn::code {

namespace {

constexpr double kResolution = 1000;

struct Seg {
    bool cubic = false;
    QPointF c1, c2, to;
};
struct Contour {
    QPointF start;
    std::vector<Seg> segs;
    std::vector<QPointF> poly;  // points along it, for its area and what it lies inside
};

QPointF bez(const QPointF& a, const QPointF& b, const QPointF& c, const QPointF& d, double t)
{
    const double u = 1 - t;
    return a * (u * u * u) + b * (3 * u * u * t) + c * (3 * u * t * t) + d * (t * t * t);
}

double area(const std::vector<QPointF>& p)
{
    double a = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const QPointF& q = p[i];
        const QPointF& r = p[(i + 1) % p.size()];
        a += q.x() * r.y() - r.x() * q.y();
    }
    return a / 2;
}

bool inside(const std::vector<QPointF>& poly, const QPointF& p)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const QPointF& a = poly[i];
        const QPointF& b = poly[j];
        if ((a.y() > p.y()) != (b.y() > p.y()) && p.x() < (b.x() - a.x()) * (p.y() - a.y()) / (b.y() - a.y()) + a.x()) in = !in;
    }
    return in;
}

Contour reversed(const Contour& c)
{
    Contour r;
    QPointF from = c.start;
    std::vector<QPointF> starts;  // where each segment starts
    for (const Seg& s : c.segs) {
        starts.push_back(from);
        from = s.to;
    }
    r.start = from;
    for (size_t i = c.segs.size(); i-- > 0;) {
        const Seg& s = c.segs[i];
        Seg t;
        t.cubic = s.cubic;
        t.c1 = s.c2;
        t.c2 = s.c1;
        t.to = starts[i];
        r.segs.push_back(t);
    }
    r.poly.assign(c.poly.rbegin(), c.poly.rend());
    return r;
}

QString n(double v)
{
    const double r = std::round(v * 1000) / 1000;
    return QString::number(r == 0 ? 0.0 : r, 'g', 12);
}

struct Face {
    QRawFont raw;
    QString family;
};

Face* faceOf(const QString& family, int weight, bool italic, QString& why)
{
    static QMutex mu;
    static QHash<QString, Face*> faces;  // kept for the process (a handful at most)
    const QString key = QStringLiteral("%1|%2|%3").arg(family).arg(weight).arg(italic);
    QMutexLocker lock(&mu);
    if (Face* f = faces.value(key)) return f;
    if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        why = QStringLiteral("fonts are read through Sophicfire's window (no window system here)");
        return nullptr;
    }
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {  // Qt's offscreen platform cannot read Windows' fonts
        why = QStringLiteral("fonts are read through Sophicfire's window (not when it runs without one)");
        return nullptr;
    }
#endif
    QFont font(family);
    font.setPixelSize(int(kResolution));
    font.setWeight(QFont::Weight(weight));
    font.setItalic(italic);
    QRawFont raw = QRawFont::fromFont(font);
    if (!raw.isValid()) {
        why = QStringLiteral("no font %1 on this system").arg(family);
        return nullptr;
    }
    auto* f = new Face{raw, raw.familyName()};
    faces.insert(key, f);
    return f;
}

}  // namespace

QJsonObject threeFontData(const QString& familyIn, int weight, bool italic, QString& why)
{
    const QString family = familyIn.trimmed().isEmpty() ? QStringLiteral("Helvetica") : familyIn.trimmed();
    Face* f = faceOf(family, weight, italic, why);
    if (!f) return {};
    const QRawFont& r = f->raw;
    const double scale = kResolution / r.pixelSize();
    QJsonObject o;
    o[QStringLiteral("familyName")] = f->family;
    o[QStringLiteral("resolution")] = kResolution;
    o[QStringLiteral("ascender")] = r.ascent() * scale;
    o[QStringLiteral("descender")] = -r.descent() * scale;
    o[QStringLiteral("underlinePosition")] = -r.underlinePosition() * scale;
    o[QStringLiteral("underlineThickness")] = r.lineThickness() * scale;
    o[QStringLiteral("boundingBox")] = QJsonObject{{"yMin", -r.descent() * scale}, {"yMax", r.ascent() * scale},
                                                   {"xMin", 0}, {"xMax", r.averageCharWidth() * scale}};
    o[QStringLiteral("cssFontWeight")] = weight >= 600 ? QStringLiteral("bold") : QStringLiteral("normal");
    o[QStringLiteral("cssFontStyle")] = italic ? QStringLiteral("italic") : QStringLiteral("normal");
    o[QStringLiteral("original_font_information")] = QJsonObject{{"family", f->family}, {"asked", family}};
    if (f->family.compare(family, Qt::CaseInsensitive) != 0) o[QStringLiteral("substituted")] = f->family;
    return o;
}

QJsonObject threeGlyph(const QString& familyIn, int weight, bool italic, const QString& ch)
{
    const QString family = familyIn.trimmed().isEmpty() ? QStringLiteral("Helvetica") : familyIn.trimmed();
    QString why;
    Face* f = faceOf(family, weight, italic, why);
    if (!f || ch.isEmpty()) return {};
    const QList<quint32> idx = f->raw.glyphIndexesForString(ch);
    if (idx.isEmpty() || idx.front() == 0) return {};  // not in this font (three.js then uses '?')
    const QList<QPointF> adv = f->raw.advancesForGlyphIndexes(QList<quint32>{idx.front()});
    const double scale = kResolution / f->raw.pixelSize();
    const QPainterPath path = f->raw.pathForGlyph(idx.front());
    auto at = [&](double x, double y) { return QPointF(x * scale, -y * scale); };  // y up

    std::vector<Contour> contours;
    for (int i = 0; i < path.elementCount(); ++i) {
        const QPainterPath::Element e = path.elementAt(i);
        if (e.type == QPainterPath::MoveToElement) {
            contours.push_back(Contour{at(e.x, e.y), {}, {at(e.x, e.y)}});
        } else if (contours.empty()) {
            continue;
        } else if (e.type == QPainterPath::LineToElement) {
            Seg s;
            s.to = at(e.x, e.y);
            if (s.to != (contours.back().segs.empty() ? contours.back().start : contours.back().segs.back().to)) {
                contours.back().segs.push_back(s);
                contours.back().poly.push_back(s.to);
            }
        } else if (e.type == QPainterPath::CurveToElement && i + 2 < path.elementCount()) {
            const QPointF from = contours.back().segs.empty() ? contours.back().start : contours.back().segs.back().to;
            Seg s;
            s.cubic = true;
            s.c1 = at(e.x, e.y);
            s.c2 = at(path.elementAt(i + 1).x, path.elementAt(i + 1).y);
            s.to = at(path.elementAt(i + 2).x, path.elementAt(i + 2).y);
            contours.back().segs.push_back(s);
            for (int k = 1; k <= 6; ++k) contours.back().poly.push_back(bez(from, s.c1, s.c2, s.to, k / 6.0));
            i += 2;
        }
    }
    // Outlines clockwise, holes counter-clockwise: by how many other contours each one lies inside.
    QString o;
    for (size_t i = 0; i < contours.size(); ++i) {
        Contour c = contours[i];
        if (c.segs.empty() || c.poly.size() < 3) continue;
        int depth = 0;
        for (size_t j = 0; j < contours.size(); ++j)
            if (j != i && contours[j].poly.size() >= 3 && inside(contours[j].poly, c.poly[c.poly.size() / 2])) ++depth;
        const bool solid = depth % 2 == 0;
        const double a = area(c.poly);
        if ((solid && a > 0) || (!solid && a < 0)) c = reversed(c);
        o += QStringLiteral("m %1 %2 ").arg(n(c.start.x()), n(c.start.y()));
        for (const Seg& s : c.segs) {
            if (s.cubic)
                o += QStringLiteral("b %1 %2 %3 %4 %5 %6 ").arg(n(s.to.x()), n(s.to.y()), n(s.c1.x()), n(s.c1.y()), n(s.c2.x()), n(s.c2.y()));
            else
                o += QStringLiteral("l %1 %2 ").arg(n(s.to.x()), n(s.to.y()));
        }
    }
    const QRectF box = path.boundingRect();
    QJsonObject g;
    g[QStringLiteral("ha")] = adv.isEmpty() ? 0.0 : adv.front().x() * scale;
    g[QStringLiteral("x_min")] = box.left() * scale;
    g[QStringLiteral("x_max")] = box.right() * scale;
    g[QStringLiteral("o")] = o.trimmed();
    return g;
}

}  // namespace dn::code
