// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39E (docs/commands/batch39_plan.md): the creative library's native batch (see CodeCreative.h). The JavaScript side
// works out every point in the model's coordinates (its transform stack applied) and sends plain specs; this makes the
// geometry, all of it checked before any is added, then adds it in one go with its colour, layer and print width.
//
// A spec: {t, ...geometry, col: [r, g, b], lay: "layer", w: print width, fill, line, ex: [x, y, z], pipe: r, cap, src}
//   t "pt"    p: [x, y, z]                                   a point
//   t "ln"    a, b: [x, y, z]                                a line
//   t "pl"    p: [x, y, z, x, y, z ...], c: closed           a polyline
//   t "pb"    p: 3n+1 points flat, c: closed                 a cubic polybezier: one degree-3 NURBS curve, its pieces
//                                                            joined at full-multiplicity knots (bezier, curveVertex)
//   t "conic" o, x, y: centre and half axes, a0, a1, m       a circle, arc or ellipse (an exact rational curve); m 1 chord,
//                                                            2 pie (closing lines)
//   t "path"  s: [["l", 6 numbers] | ["b", 12] | ["a", 11]], c   lines, bezier pieces and arcs joined in one curve
//   t "mesh"  v: flat vertices, f: [[i, j, k(, l)] ...]      a mesh
//   t "srf"   nu, nv, p: flat grid (u rows of v)            a degree-3 surface with those control points
// line false: the curve is not kept (a filled shape with noStroke, or an extrusion / pipe that replaces it).
#include "code/CodeCreative.h"

#include <QJsonArray>
#include <QJsonObject>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>

#include "core/Document.h"
#include "core/Pipe.h"
#include "core/SurfaceTools.h"

namespace dn::code {

namespace {

ON_3dPoint P3(const QJsonArray& a, int i = 0)
{
    return ON_3dPoint(a.at(i).toDouble(), a.at(i + 1).toDouble(), a.at(i + 2).toDouble());
}
ON_3dVector V3(const QJsonArray& a, int i = 0)
{
    return ON_3dVector(a.at(i).toDouble(), a.at(i + 1).toDouble(), a.at(i + 2).toDouble());
}

// A circle, arc or ellipse with this centre and half axes (any directions: a sheared or mirrored one too), from a0 to
// a1 (radians, from the x half axis towards the y one). A round one (axes square and equally long) is an arc curve; any
// other one is the unit circle's exact rational form mapped by the axes.
std::unique_ptr<ON_Curve> conic(const ON_3dPoint& o, const ON_3dVector& xv, const ON_3dVector& yv, double a0, double a1, QString& why)
{
    const double rx = xv.Length(), ry = yv.Length();
    if (!(rx > 0) || !(ry > 0) || !std::isfinite(rx) || !std::isfinite(ry)) {
        why = QStringLiteral("its size is 0");
        return nullptr;
    }
    if (!(a1 > a0)) {
        why = QStringLiteral("its end angle is not past its start");
        return nullptr;
    }
    const bool full = a1 - a0 >= 2 * ON_PI - 1e-12;
    const double cosine = std::abs(xv * yv) / (rx * ry);
    if (cosine < 1e-9 && std::abs(rx - ry) <= 1e-9 * std::max(rx, ry)) {
        const ON_Plane pl(o, xv, yv);
        if (full) return std::make_unique<ON_ArcCurve>(ON_Circle(pl, rx));
        return std::make_unique<ON_ArcCurve>(ON_Arc(ON_Circle(pl, rx), ON_Interval(a0, std::min(a1, a0 + 2 * ON_PI))));
    }
    const ON_Circle unit(ON_Plane::World_xy, 1.0);
    auto n = std::make_unique<ON_NurbsCurve>();
    if (full) {
        if (!unit.GetNurbForm(*n)) return why = QStringLiteral("could not be made"), nullptr;
    } else {
        const ON_Arc arc(unit, ON_Interval(a0, a1));
        if (!arc.GetNurbForm(*n)) return why = QStringLiteral("could not be made"), nullptr;
    }
    ON_3dVector zv = ON_CrossProduct(xv, yv);
    if (!zv.Unitize()) {
        why = QStringLiteral("its two axes are in a line (it is flat)");
        return nullptr;
    }
    ON_Xform m(1);
    for (int r = 0; r < 3; ++r) {
        m.m_xform[r][0] = xv[r];
        m.m_xform[r][1] = yv[r];
        m.m_xform[r][2] = zv[r];
        m.m_xform[r][3] = o[r];
    }
    n->Transform(m);
    return n;
}

// The degree-3 NURBS curve of joined bezier pieces: 3n+1 control points, knots 0 0 0 1 1 1 ... n n n.
std::unique_ptr<ON_NurbsCurve> polyBezier(const std::vector<ON_3dPoint>& cv)
{
    const int count = int(cv.size());
    if (count < 4 || (count - 1) % 3 != 0) return nullptr;
    const int pieces = (count - 1) / 3;
    auto c = std::make_unique<ON_NurbsCurve>(3, false, 4, count);
    for (int i = 0; i < count; ++i) c->SetCV(i, cv[size_t(i)]);
    for (int k = 0; k < pieces + 1; ++k)
        for (int j = 0; j < 3; ++j) c->m_knot[3 * k + j] = k;
    return c;
}

std::vector<ON_3dPoint> flatPoints(const QJsonArray& a)
{
    std::vector<ON_3dPoint> out;
    out.reserve(size_t(a.size() / 3));
    for (int i = 0; i + 2 < a.size(); i += 3) out.push_back(P3(a, i));
    return out;
}

// The spec's geometry (null with `why` when it cannot be made).
std::unique_ptr<ON_Geometry> geometryOf(const QJsonObject& s, double tol, QString& why)
{
    const QString t = s.value(QStringLiteral("t")).toString();
    const bool closed = s.value(QStringLiteral("c")).toBool();
    if (t == u"pt") return std::make_unique<ON_Point>(P3(s.value(QStringLiteral("p")).toArray()));
    if (t == u"ln") {
        const ON_3dPoint a = P3(s.value(QStringLiteral("a")).toArray()), b = P3(s.value(QStringLiteral("b")).toArray());
        if (a.DistanceTo(b) <= tol * 1e-3) return why = QStringLiteral("its two ends are at the same place"), nullptr;
        return std::make_unique<ON_LineCurve>(a, b);
    }
    if (t == u"pl") {
        std::vector<ON_3dPoint> pts = flatPoints(s.value(QStringLiteral("p")).toArray());
        ON_Polyline pl;
        for (const auto& p : pts)
            if (pl.Count() == 0 || pl.Last()->DistanceTo(p) > 1e-12) pl.Append(p);
        if (closed && pl.Count() > 2 && pl[0].DistanceTo(*pl.Last()) > 1e-12) pl.Append(pl[0]);
        if (pl.Count() < 2) return why = QStringLiteral("it needs two points or more in different places"), nullptr;
        if (closed && pl.Count() < 4) return why = QStringLiteral("a closed shape needs three points or more"), nullptr;
        return std::make_unique<ON_PolylineCurve>(pl);
    }
    if (t == u"pb") {
        std::vector<ON_3dPoint> cv = flatPoints(s.value(QStringLiteral("p")).toArray());
        auto c = polyBezier(cv);
        if (!c) return why = QStringLiteral("a bezier needs 4 points, and 3 more for each piece after"), nullptr;
        return c;
    }
    if (t == u"conic") {
        const QJsonArray o = s.value(QStringLiteral("o")).toArray();
        auto c = conic(P3(o), V3(s.value(QStringLiteral("x")).toArray()), V3(s.value(QStringLiteral("y")).toArray()),
                       s.value(QStringLiteral("a0")).toDouble(), s.value(QStringLiteral("a1")).toDouble(), why);
        if (!c) return nullptr;
        const int mode = s.value(QStringLiteral("m")).toInt();
        if (mode == 0 || c->IsClosed()) return c;
        // Chord: the ends joined by a line; pie: both ends joined to the centre.
        auto pc = std::make_unique<ON_PolyCurve>();
        const ON_3dPoint a = c->PointAtStart(), b = c->PointAtEnd(), centre = P3(o);
        pc->Append(c.release());
        if (mode == 1) pc->Append(new ON_LineCurve(b, a));
        else {
            pc->Append(new ON_LineCurve(b, centre));
            pc->Append(new ON_LineCurve(centre, a));
        }
        return pc;
    }
    if (t == u"path") {
        auto pc = std::make_unique<ON_PolyCurve>();
        for (const auto& segV : s.value(QStringLiteral("s")).toArray()) {
            const QJsonArray seg = segV.toArray();
            const QString k = seg.at(0).toString();
            if (k == u"l") {
                const ON_3dPoint a = P3(seg, 1), b = P3(seg, 4);
                if (a.DistanceTo(b) > 1e-12) pc->Append(new ON_LineCurve(a, b));
            } else if (k == u"b") {
                auto b = polyBezier({P3(seg, 1), P3(seg, 4), P3(seg, 7), P3(seg, 10)});
                if (b) pc->Append(b.release());
            } else if (k == u"a") {
                QString w;
                auto a = conic(P3(seg, 1), V3(seg, 4), V3(seg, 7), seg.at(10).toDouble(), seg.at(11).toDouble(), w);
                if (a) pc->Append(a.release());
            }
        }
        if (pc->Count() == 0) return why = QStringLiteral("it has no length"), nullptr;
        if (closed && pc->PointAtStart().DistanceTo(pc->PointAtEnd()) > 1e-9) pc->Append(new ON_LineCurve(pc->PointAtEnd(), pc->PointAtStart()));
        pc->CloseGaps();
        if (pc->Count() == 1) {
            ON_Curve* only = pc->HarvestSegment(0);
            return std::unique_ptr<ON_Geometry>(only);
        }
        return pc;
    }
    if (t == u"mesh") {
        const std::vector<ON_3dPoint> vs = flatPoints(s.value(QStringLiteral("v")).toArray());
        const QJsonArray faces = s.value(QStringLiteral("f")).toArray();
        if (vs.size() < 3 || faces.isEmpty()) return why = QStringLiteral("a mesh needs 3 vertices and a face"), nullptr;
        auto m = std::make_unique<ON_Mesh>(int(faces.size()), int(vs.size()), false, false);
        for (const auto& p : vs) m->m_V.Append(ON_3fPoint(p));
        for (const auto& fv : faces) {
            const QJsonArray f = fv.toArray();
            int v[4] = {-1, -1, -1, -1};
            for (int j = 0; j < int(f.size()) && j < 4; ++j) v[j] = f[j].toInt(-1);
            for (int j = 0; j < int(f.size()) && j < 4; ++j)
                if (v[j] < 0 || v[j] >= int(vs.size())) return why = QStringLiteral("a face names a vertex that is not there"), nullptr;
            if (f.size() == 3) m->SetTriangle(m->m_F.Count(), v[0], v[1], v[2]);
            else if (f.size() == 4) m->SetQuad(m->m_F.Count(), v[0], v[1], v[2], v[3]);
        }
        m->ComputeVertexNormals();
        m->Compact();
        return m;
    }
    if (t == u"srf") {
        const int nu = s.value(QStringLiteral("nu")).toInt(), nv = s.value(QStringLiteral("nv")).toInt();
        const QJsonArray p = s.value(QStringLiteral("p")).toArray();
        if (nu < 2 || nv < 2 || p.size() != nu * nv * 3) return why = QStringLiteral("a surface needs a grid of 2 x 2 points or more"), nullptr;
        const int ou = std::min(4, nu), ov = std::min(4, nv);
        auto srf = std::make_unique<ON_NurbsSurface>(3, false, ou, ov, nu, nv);
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < nv; ++j) srf->SetCV(i, j, P3(p, (i * nv + j) * 3));
        srf->MakeClampedUniformKnotVector(0, 1.0);
        srf->MakeClampedUniformKnotVector(1, 1.0);
        std::unique_ptr<ON_Brep> b(ON_Brep::New());
        ON_Surface* face = srf.release();
        if (!b->Create(face)) {
            delete face;
            return why = QStringLiteral("these points do not make a valid surface"), nullptr;
        }
        return b;
    }
    why = QStringLiteral("no shape type %1").arg(t);
    return nullptr;
}

struct Made {
    std::unique_ptr<ON_Geometry> g;
    ON_Color colour = ON_Color::UnsetColor;
    int layer = -1;
    double width = 0;
    size_t spec = 0;
};

ON_Color colourOf(const QJsonValue& v)
{
    const QJsonArray c = v.toArray();
    if (c.size() < 3) return ON_Color::UnsetColor;
    auto ch = [](double x) { return int(std::lround(std::clamp(x, 0.0, 255.0))); };
    return ON_Color(ch(c[0].toDouble()), ch(c[1].toDouble()), ch(c[2].toDouble()));
}

// A closed copy of an open curve (its end joined to its start by a line), for a filled shape that was left open.
std::unique_ptr<ON_Curve> closedCurve(const ON_Curve& c)
{
    if (c.IsClosed()) return std::unique_ptr<ON_Curve>(c.DuplicateCurve());
    auto pc = std::make_unique<ON_PolyCurve>();
    pc->Append(c.DuplicateCurve());
    pc->Append(new ON_LineCurve(c.PointAtEnd(), c.PointAtStart()));
    return pc;
}

PipeCap capOf(const QString& s)
{
    if (s.compare(QStringLiteral("round"), Qt::CaseInsensitive) == 0) return PipeCap::Round;
    if (s.compare(QStringLiteral("none"), Qt::CaseInsensitive) == 0) return PipeCap::None;
    return PipeCap::Flat;
}

// What one curve turns into for extrude / pipe ("" when it worked).
QString extrudeOne(const ON_Curve& c, const ON_3dVector& v, double tol, std::unique_ptr<ON_Geometry>& out)
{
    std::string w;
    auto b = extrudeCurve(c, v, c.IsClosed(), tol, w);
    if (!b) return QStringLiteral("could not be extruded%1").arg(w.empty() ? QString() : QStringLiteral(": ") + QString::fromStdString(w));
    out = std::move(b);
    return {};
}
QString pipeOne(const ON_Curve& c, double r, PipeCap cap, double tol, std::unique_ptr<ON_Geometry>& out)
{
    if (!(r > 0)) return QStringLiteral("a pipe needs a radius above 0 (pipe(r), or strokeWeight)");
    PipeResult p = makePipe(c, {{c.PointAtStart(), r}, {c.PointAtEnd(), r}}, cap, tol);
    if (!p.brep) return QStringLiteral("could not be piped: %1").arg(QString::fromStdString(p.error));
    out = std::move(p.brep);
    return {};
}

QString specName(const QJsonObject& s, int i)
{
    const QString src = s.value(QStringLiteral("src")).toString();
    return QStringLiteral("shape %1 (%2)").arg(i + 1).arg(src.isEmpty() ? s.value(QStringLiteral("t")).toString() : src);
}

}  // namespace

QJsonValue creativeOp(Document& doc, const QString& op, const QJsonValue& data, const std::function<int(const QString&)>& layerOf, QStringList& notes,
                      QString& why)
{
    int skipped = 0, dropped = 0;
    QString skipWhy, dropWhy;
    const double tol = doc.absoluteTolerance();
    std::vector<Made> made;
    QJsonArray answer;
    std::map<QString, int> layers;
    auto layerIndex = [&](const QJsonValue& v) {
        const QString name = v.toString();
        if (name.isEmpty()) return -1;
        auto it = layers.find(name);
        if (it != layers.end()) return it->second;
        return layers[name] = layerOf(name);
    };
    std::vector<ObjectId> removeAfter;

    if (op == u"make") {
        const QJsonArray specs = data.toArray();
        made.reserve(size_t(specs.size()) * 2);
        for (int i = 0; i < specs.size(); ++i) {
            const QJsonObject s = specs[i].toObject();
            QString w;
            std::unique_ptr<ON_Geometry> g = geometryOf(s, tol, w);
            if (!g) {
                // A shape with nothing to it (a line from a point to itself, a polygon on one spot), as a random walk
                // easily draws: left out and told about; the rest is made.
                if (!dropped++) dropWhy = QStringLiteral("%1: %2").arg(specName(s, i), w);
                answer.append(QJsonArray());
                continue;
            }
            Made base;
            base.colour = colourOf(s.value(QStringLiteral("col")));
            base.width = s.value(QStringLiteral("w")).toDouble();
            base.spec = size_t(i);
            const QJsonValue lay = s.value(QStringLiteral("lay"));
            const ON_Curve* curve = ON_Curve::Cast(g.get());
            const bool keepLine = s.value(QStringLiteral("line")).toBool(true);
            std::unique_ptr<ON_Geometry> kept = (!curve || keepLine) ? std::move(g) : nullptr;
            const ON_Curve* shape = curve;  // still owned by `g` or `kept`
            std::unique_ptr<ON_Geometry> owner = std::move(g);
            if (kept) {
                base.g = std::move(kept);
                base.layer = -2;
                made.push_back(std::move(base));
            }
            // Filled: a flat surface bounded by the shape, in the fill's colour.
            if (shape && s.value(QStringLiteral("fill")).toBool()) {
                std::unique_ptr<ON_Curve> closed = closedCurve(*shape);
                ON_Plane plane;
                if (closed->IsPlanar(&plane, tol)) {
                    PlanarSurfaces ps = planarSurfaces({closed.get()}, plane.zaxis.z < 0 ? -plane.zaxis : plane.zaxis, tol);
                    for (auto& b : ps.breps) {
                        Made m;
                        m.g = std::move(b);
                        m.colour = s.contains(QStringLiteral("fcol")) ? colourOf(s.value(QStringLiteral("fcol"))) : colourOf(s.value(QStringLiteral("col")));
                        m.spec = size_t(i);
                        m.layer = -2;  // set below
                        made.push_back(std::move(m));
                    }
                }
            }
            // Extruded or piped: the solid (the curve kept only when asked).
            std::unique_ptr<ON_Geometry> solid;
            // One that cannot be extruded or piped keeps its curve and is told about (the others go on).
            QString e;
            if (shape && s.contains(QStringLiteral("ex"))) e = extrudeOne(*shape, V3(s.value(QStringLiteral("ex")).toArray()), tol, solid);
            else if (shape && s.contains(QStringLiteral("pipe")))
                e = pipeOne(*shape, s.value(QStringLiteral("pipe")).toDouble(), capOf(s.value(QStringLiteral("cap")).toString()), tol, solid);
            if (!e.isEmpty()) {
                if (!skipped++) skipWhy = QStringLiteral("%1: %2").arg(specName(s, i), e);
                if (owner && !kept) {
                    Made m;
                    m.g = std::move(owner);
                    m.colour = colourOf(s.value(QStringLiteral("col")));
                    m.width = s.value(QStringLiteral("w")).toDouble();
                    m.spec = size_t(i);
                    m.layer = -2;
                    made.push_back(std::move(m));
                }
            }
            if (solid) {
                Made m;
                m.g = std::move(solid);
                m.colour = colourOf(s.value(QStringLiteral("col")));
                m.spec = size_t(i);
                m.layer = -2;
                made.push_back(std::move(m));
            }
            // The layer of everything this spec made.
            const int li = layerIndex(lay);
            for (auto it = made.rbegin(); it != made.rend() && it->spec == size_t(i) && it->layer == -2; ++it) it->layer = li;
            answer.append(QJsonArray());
        }
    } else if (op == u"extrude" || op == u"pipe") {
        const QJsonObject d = data.toObject();
        const bool keep = d.value(QStringLiteral("keep")).toBool();
        size_t k = 0;
        for (const auto& idV : d.value(QStringLiteral("ids")).toArray()) {
            const ObjectId id = ObjectId(idV.toDouble());
            const Object* o = doc.find(id);
            const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (!c) {
                why = QStringLiteral("%1: object %2 is not a curve").arg(op).arg(qint64(id));
                return {};
            }
            Made m;
            const QString e = op == u"extrude" ? extrudeOne(*c, V3(d.value(QStringLiteral("v")).toArray()), tol, m.g)
                                               : pipeOne(*c, d.value(QStringLiteral("r")).toDouble(), capOf(d.value(QStringLiteral("cap")).toString()), tol, m.g);
            if (!e.isEmpty()) {
                if (!skipped++) skipWhy = QStringLiteral("%1: object %2 %3").arg(op).arg(qint64(id)).arg(e);
                answer.append(QJsonArray());
                ++k;
                continue;
            }
            m.colour = o->color;
            m.layer = o->layer;
            m.width = o->printWidth;
            m.spec = k++;
            made.push_back(std::move(m));
            if (!keep) removeAfter.push_back(id);
            answer.append(QJsonArray());
        }
    } else {
        why = QStringLiteral("creative: no op %1").arg(op);
        return {};
    }

    // Everything checked: added in one go.
    for (const Made& m : made) {
        ON_TextLog log;
        if (!m.g->IsValid(&log)) {
            why = QStringLiteral("shape %1: the geometry made is not valid").arg(m.spec + 1);
            return {};
        }
    }
    doc.beginUndo("code: creative");
    std::vector<QJsonArray> ids(size_t(answer.size()));
    for (Made& m : made) {
        const ObjectId id = doc.add(*m.g, m.layer);
        if (!id) continue;
        if (m.colour != ON_Color::UnsetColor) doc.setObjectColor(id, m.colour);
        if (m.width > 0) doc.setObjectPrintWidth(id, m.width);
        ids[m.spec].append(qint64(id));
    }
    for (ObjectId id : removeAfter) doc.remove(id);
    doc.endUndo();
    if (dropped)
        notes << QStringLiteral("%1 shape%2 had nothing to make and %3 left out; the first: %4").arg(dropped).arg(dropped == 1 ? "" : "s", dropped == 1 ? "was" : "were", dropWhy);
    if (skipped)
        notes << QStringLiteral("%1 shape%2 could not be made solid and stayed curves; the first: %3").arg(skipped).arg(skipped == 1 ? "" : "s", skipWhy);
    QJsonArray out;
    for (auto& a : ids) out.append(a);
    return out;
}

}  // namespace dn::code
