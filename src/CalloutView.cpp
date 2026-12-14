// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39I (docs/commands/callout.md): callouts drawn in a viewport. A small round badge in the kind's colour with its
// number, a rounded bubble with the text beside it, a thin leader to a small ring at the point; always facing the view,
// the same size in pixels, on top of the model. Their own look: nothing like the app's annotations (Dot, Leader, Text,
// dimensions), which are black text and arrows drawn as objects. The scope shows only while a callout is hovered or
// selected; a selected callout's region shows its points as handles.

#include "CalloutView.h"

#include <QDateTime>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QStyleHints>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "ViewportWidget.h"
#include "core/Meshing.h"
#include "core/SketchCurve.h"

CalloutUi& calloutUi()
{
    static CalloutUi ui;
    return ui;
}

bool calloutDarkTheme()
{
    if (const char* t = std::getenv("DNURBS_CALLOUT_THEME")) return std::string(t) == "dark";
    return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
}

void drawCalloutBadge(QPainter& q, const QPointF& at, double R, const dn::Callout& c, bool dark, bool selected)
{
    // A soft shadow, a white rim, the kind's colour, the number (done: a tick); a ring round it when selected.
    q.save();
    q.setRenderHint(QPainter::Antialiasing, true);
    q.setRenderHint(QPainter::TextAntialiasing, true);
    const QColor col = calloutColor(c.kind, c.done, dark);
    q.setPen(Qt::NoPen);
    q.setBrush(QColor(0, 0, 0, dark ? 70 : 38));
    q.drawEllipse(at + QPointF(0, 1.2 * R / 9), R + 1.6, R + 1.6);
    q.setBrush(Qt::white);
    q.drawEllipse(at, R + 1.5, R + 1.5);
    q.setBrush(col);
    q.drawEllipse(at, R, R);
    if (selected) {
        QColor ring = col;
        ring.setAlpha(140);
        q.setPen(QPen(ring, 1.5));
        q.setBrush(Qt::NoBrush);
        q.drawEllipse(at, R + 4.5, R + 4.5);
    }
    const QString label = c.done ? QStringLiteral("✓") : QString::number(c.number);
    QFont nf = q.font();
    nf.setBold(true);
    nf.setPixelSize(int(std::lround((label.size() >= 3 ? 9.0 : 11.0) * R / 9)));
    q.setFont(nf);
    q.setPen(Qt::white);
    q.drawText(QRectF(at.x() - R, at.y() - R - 0.5, 2 * R, 2 * R), Qt::AlignCenter, label);
    q.restore();
}

QColor calloutColor(dn::CalloutKind kind, bool done, bool dark)
{
    if (done) return dark ? QColor(0xA3, 0xA8, 0xB0) : QColor(0x8A, 0x8F, 0x98);
    switch (kind) {
    case dn::CalloutKind::Keep: return dark ? QColor(0x2B, 0xC4, 0x95) : QColor(0x13, 0xA0, 0x7A);
    case dn::CalloutKind::Ask: return dark ? QColor(0x9A, 0x83, 0xFF) : QColor(0x7A, 0x5C, 0xFA);
    case dn::CalloutKind::Change: break;
    }
    return dark ? QColor(0xFF, 0x8A, 0x45) : QColor(0xF2, 0x6B, 0x1D);
}

namespace {

QColor alpha(QColor c, int a)
{
    c.setAlpha(a);
    return c;
}

bool finite(const QPointF& p) { return std::isfinite(p.x()) && std::isfinite(p.y()); }

// The polygon turned counterclockwise on screen: faces seen from the front and from the back then add up instead of
// cancelling under the winding rule (a closed shape's tint covers all of it, evenly).
QPolygonF turnedOneWay(QPolygonF poly)
{
    double area = 0;
    for (int i = 0; i < poly.size(); ++i) {
        const QPointF a = poly[i], b = poly[(i + 1) % poly.size()];
        area += a.x() * b.y() - b.x() * a.y();
    }
    if (area < 0) std::reverse(poly.begin(), poly.end());
    return poly;
}

// A polysurface's (or surface's, or extrusion's) brep; held in `holder` when made.
const ON_Brep* brepOf(const dn::Object& o, std::unique_ptr<ON_Brep>& holder)
{
    if (const auto* b = ON_Brep::Cast(o.geometry.get())) return b;
    if (const auto* e = ON_Extrusion::Cast(o.geometry.get())) holder.reset(e->BrepForm());
    else if (const auto* s = ON_Surface::Cast(o.geometry.get())) holder.reset(s->BrepForm());
    return holder.get();
}

// One face's display mesh, kept while its object's geometry is the same.
std::shared_ptr<const dn::DisplayMesh> faceMesh(const dn::Object& o, int face)
{
    struct Entry {
        std::weak_ptr<const ON_Geometry> geometry;
        std::shared_ptr<const dn::DisplayMesh> mesh;
    };
    static std::map<std::pair<const ON_Geometry*, int>, Entry> cache;
    const auto key = std::make_pair(o.geometry.get(), face);
    if (auto it = cache.find(key); it != cache.end() && !it->second.geometry.expired()) return it->second.mesh;
    if (cache.size() > 400) cache.clear();
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = brepOf(o, holder);
    if (!b || face < 0 || face >= b->m_F.Count()) return nullptr;
    std::unique_ptr<ON_Brep> one(b->DuplicateFace(face, false));
    if (!one) return nullptr;
    auto mesh = std::make_shared<const dn::DisplayMesh>(dn::meshBrep(*one));
    cache[key] = {o.geometry, mesh};
    return mesh;
}

// Lines of at most `width` pixels (words kept whole where there are spaces; CJK text broken anywhere), at most
// `maxLines`, the last ending in "…" when cut.
QStringList wrapLines(const QString& text, const QFontMetricsF& fm, double width, int maxLines)
{
    QStringList lines;
    QString rest = text.simplified();
    while (!rest.isEmpty()) {
        if (int(lines.size()) == maxLines - 1) {
            lines << fm.elidedText(rest, Qt::ElideRight, width);
            break;
        }
        int n = 0;
        while (n < rest.size() && fm.horizontalAdvance(rest.left(n + 1)) <= width) ++n;
        if (n >= rest.size()) {
            lines << rest;
            break;
        }
        const int space = rest.left(n + 1).lastIndexOf(u' ');
        if (space > 0) n = space;
        n = std::max(n, 1);
        lines << rest.left(n).trimmed();
        rest = rest.mid(n).trimmed();
    }
    return lines;
}

// Fine diagonal lines over a path (Keep: "do not touch").
void hatch(QPainter& p, const QPainterPath& path, const QColor& c)
{
    p.save();
    p.setClipPath(path, Qt::IntersectClip);
    p.setPen(QPen(c, 0.9));
    const QRectF r = path.boundingRect();
    const double step = 6;
    for (double x = r.left() - r.height(); x < r.right(); x += step) p.drawLine(QPointF(x, r.bottom()), QPointF(x + r.height(), r.top()));
    p.restore();
}

void boxedText(QPainter& p, const QPointF& at, const QString& text, bool dark)
{
    QFont f = p.font();
    f.setPixelSize(11);
    p.setFont(f);
    const QFontMetricsF fm(f);
    const QRectF r(at.x() + 10, at.y() - 22, fm.horizontalAdvance(text) + 12, 18);
    p.setPen(Qt::NoPen);
    p.setBrush(dark ? QColor(30, 32, 36, 235) : QColor(255, 255, 255, 240));
    p.drawRoundedRect(r, 5, 5);
    p.setPen(dark ? QColor(235, 236, 238) : QColor(30, 32, 36));
    p.drawText(r, Qt::AlignCenter, text);
}

}  // namespace

bool ViewportWidget::hiddenFromView(const ON_3dPoint& at) const
{
    if (!m_doc) return false;
    const QPointF s = worldToScreen(at);
    if (!finite(s)) return false;
    ON_Line ray = viewRay(s);
    ON_3dVector d = ray.to - ray.from;
    if (!d.Unitize()) return false;
    double reach = m_distance * 4;
    for (const dn::Object& o : m_doc->objects())
        if (o.geometry && m_doc->isVisible(o)) {
            ON_BoundingBox b;
            if (o.geometry->GetBoundingBox(b) && b.IsValid()) reach = std::max(reach, b.Diagonal().Length() + at.DistanceTo(b.Center()));
        }
    const ON_3dPoint from = perspective() ? ray.from : at - d * (reach * 2);
    const double length = from.DistanceTo(at);
    const double tol = std::max(length * 1e-4, m_doc->absoluteTolerance() * 10);
    const ON_Line seg(from, at);
    for (const dn::Object& o : m_doc->objects()) {
        if (!o.geometry || !m_doc->isVisible(o)) continue;
        if (!ON_Brep::Cast(o.geometry.get()) && !ON_Mesh::Cast(o.geometry.get()) && !ON_Extrusion::Cast(o.geometry.get()) &&
            !ON_SubD::Cast(o.geometry.get()) && !ON_Surface::Cast(o.geometry.get()))
            continue;
        ON_BoundingBox b;
        if (!o.geometry->GetBoundingBox(b) || !b.IsValid()) continue;
        // The segment against the box (slabs) first.
        double t0 = 0, t1 = length;
        bool misses = false;
        for (int k = 0; k < 3 && !misses; ++k) {
            const double o0 = from[k], dk = d[k];
            if (std::abs(dk) < 1e-15) {
                if (o0 < b.m_min[k] - tol || o0 > b.m_max[k] + tol) misses = true;
                continue;
            }
            double a = (b.m_min[k] - tol - o0) / dk, c = (b.m_max[k] + tol - o0) / dk;
            if (a > c) std::swap(a, c);
            t0 = std::max(t0, a), t1 = std::min(t1, c);
            if (t0 > t1) misses = true;
        }
        if (misses) continue;
        const auto mesh = dn::cachedMesh(o.geometry);
        if (!mesh) continue;
        if (const auto hit = dn::rayHitDisplayMesh(*mesh, seg); hit && from.DistanceTo(*hit) < length - tol) return true;
    }
    return false;
}

void ViewportWidget::drawCallouts(QPainter& p) const
{
    CalloutUi& ui = calloutUi();
    auto& hits = ui.hits[this];
    hits.clear();
    if (!m_doc || !ui.shown || m_layoutRole == 1) return;
    const dn::CalloutSet& set = m_doc->callouts();
    if (set.items.empty()) return;
    const bool dark = calloutDarkTheme();
    const bool small = width() < 300 || height() < 220;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    // Which anchors the model hides: worked out again once the view and the model have stayed the same for 150 ms (and
    // at once the first time, for a picture, or when callouts came or went). While the view turns the last answer
    // stands: turning stays as quick as without callouts (--bench-orbit), the dashes catch up when it stops.
    {
        struct Pending {
            std::array<double, 11> key{};
            qint64 since = 0;
        };
        static std::map<const ViewportWidget*, Pending> pending;
        std::array<double, 11> key{};
        for (size_t i = 0; i < 10; ++i) key[i] = m_lastDrawn[i];
        key[10] = double(m_doc->changeCount()) + 1e6 * double(m_doc->calloutsVersion());
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        Pending& pd = pending[this];
        if (key != pd.key) pd.key = key, pd.since = now;
        const bool fresh = m_calloutHidden.size() != set.items.size() || m_capture;
        if (key != m_calloutHiddenKey || fresh) {
            if (fresh || now - pd.since >= 150) {
                m_calloutHidden.clear();
                for (const dn::Callout& c : set.items) m_calloutHidden[c.number] = hiddenFromView(c.anchor);
                m_calloutHiddenKey = key;
                m_calloutHiddenAt = now;
            } else {
                QTimer::singleShot(170, const_cast<ViewportWidget*>(this), [w = const_cast<ViewportWidget*>(this)] { w->update(); });
            }
        }
    }

    auto project = [&](const ON_3dPoint& q) { return worldToScreen(q); };
    auto polygonOf = [&](const std::vector<ON_3dPoint>& pts, const std::vector<int>& idx, QPolygonF& out) {
        out.clear();
        for (int i : idx) {
            const QPointF s = project(pts[size_t(i)]);
            if (!finite(s)) return false;
            out << s;
        }
        return true;
    };
    auto meshPath = [&](const dn::DisplayMesh& m, QPainterPath& path) {
        std::vector<QPointF> at(m.vertices.size());
        for (size_t i = 0; i < m.vertices.size(); ++i) at[i] = project(m.vertices[i]);
        for (const auto& f : m.faces) {
            QPolygonF poly;
            bool ok = true;
            for (int k = 0; k < (f[3] == f[2] ? 3 : 4); ++k) {
                const QPointF s = at[size_t(f[size_t(k)])];
                if (!finite(s)) ok = false;
                poly << s;
            }
            if (ok) path.addPolygon(turnedOneWay(poly)), path.closeSubpath();
        }
    };

    // ---- what comes inside a region being dragged, tinted lightly
    if (ui.dragging && ui.selected) {
        if (const dn::Callout* c = set.find(ui.selected)) {
            const QColor col = calloutColor(c->kind, c->done, dark);
            QPainterPath path;
            path.setFillRule(Qt::WindingFill);
            for (const dn::RegionContent& rc : ui.live) {
                const dn::Object* o = m_doc->find(rc.object);
                if (!o) continue;
                for (int f : rc.faces)
                    if (auto m = faceMesh(*o, f)) meshPath(*m, path);
            }
            p.fillPath(path, alpha(col, 46));
        }
    }

    // ---- the scope of the hovered and the selected callout
    for (const dn::Callout& c : set.items) {
        if (c.number != ui.hover && c.number != ui.selected) continue;
        const QColor col = calloutColor(c.kind, c.done, dark);
        const bool keep = c.kind == dn::CalloutKind::Keep && !c.done;
        const dn::Object* o = m_doc->find(c.object);
        // Card CALL-SUBD: a SubD's or a mesh's parts, drawn from their shapes (core/Callouts.h calloutPartShape).
        const bool meshOrSubD = o && (ON_SubD::Cast(o->geometry.get()) || ON_Mesh::Cast(o->geometry.get()));
        auto partShapes = [&]() {
            std::vector<dn::CalloutPartShape> out;
            if (!o) return out;
            for (int i : dn::resolveScope(*m_doc, c).indices) {
                out.emplace_back();
                dn::calloutPartShape(*m_doc, c.object, c.scope, i, out.back());
            }
            return out;
        };
        if (c.scope == dn::CalloutScope::Faces || c.scope == dn::CalloutScope::Object) {
            QPainterPath path;
            path.setFillRule(Qt::WindingFill);
            if (meshOrSubD && c.scope == dn::CalloutScope::Faces) {
                for (const auto& s : partShapes())
                    for (const auto& t : s.triangles) {
                        QPolygonF poly;
                        for (const auto& q : t) poly << project(q);
                        if (finite(poly[0]) && finite(poly[1]) && finite(poly[2])) path.addPolygon(turnedOneWay(poly)), path.closeSubpath();
                    }
            } else if (o && c.scope == dn::CalloutScope::Faces) {
                for (int f : dn::resolveScope(*m_doc, c).indices)
                    if (auto m = faceMesh(*o, f)) meshPath(*m, path);
            } else if (o) {
                if (auto m = dn::cachedMesh(o->geometry); m && m->faces.size() < 40000) meshPath(*m, path);
            }
            p.fillPath(path, alpha(col, c.scope == dn::CalloutScope::Faces ? (keep ? 50 : 64) : 44));
            if (keep) hatch(p, path, alpha(col, 105));
        } else if (c.scope == dn::CalloutScope::Edges && meshOrSubD) {
            p.setPen(QPen(alpha(col, 230), 3.2, keep ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            for (const auto& s : partShapes())
                for (const auto& l : s.lines) {
                    QPolygonF line;
                    for (const auto& q : l) line << project(q);
                    p.drawPolyline(line);
                }
        } else if (c.scope == dn::CalloutScope::Edges && o) {
            std::unique_ptr<ON_Brep> holder;
            if (const ON_Brep* b = brepOf(*o, holder))
                for (int e : dn::resolveScope(*m_doc, c).indices) {
                    if (e < 0 || e >= b->m_E.Count()) continue;
                    const ON_BrepEdge& edge = b->m_E[e];
                    QPolygonF line;
                    const int n = edge.IsLinear() ? 1 : 40;
                    for (int i = 0; i <= n; ++i) line << project(edge.PointAt(edge.Domain().ParameterAt(double(i) / n)));
                    p.setPen(QPen(alpha(col, 230), 3.2, keep ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                    p.setBrush(Qt::NoBrush);
                    p.drawPolyline(line);
                }
        } else if (c.scope == dn::CalloutScope::Vertices && o) {
            p.setPen(QPen(Qt::white, 1.4));
            p.setBrush(col);
            for (const auto& s : partShapes())  // a polysurface's, a mesh's topology or a SubD's vertex
                for (const auto& q : s.dots) {
                    const QPointF at = project(q);
                    if (q.IsValid() && finite(at)) p.drawEllipse(at, 4.5, 4.5);
                }
        }
        if (c.scope != dn::CalloutScope::Region) continue;
        const dn::CalloutRegion& r = (ui.dragging && ui.dragRegion && c.number == ui.selected) ? *ui.dragRegion : c.region;
        const bool selected = c.number == ui.selected;
        CalloutHit hit;
        hit.number = c.number;
        if (r.shape == dn::CalloutRegion::Shape::Sphere) {
            const QPointF sc = project(r.centre);
            const Camera cam = camera();
            const QPointF se = project(r.centre + cam.right * r.radius), su = project(r.centre + cam.up * r.radius);
            if (finite(sc) && finite(se)) {
                const double rad = std::max(std::hypot(se.x() - sc.x(), se.y() - sc.y()), finite(su) ? std::hypot(su.x() - sc.x(), su.y() - sc.y()) : 0.0);
                QPainterPath path;
                path.addEllipse(sc, rad, rad);
                p.fillPath(path, alpha(col, 26));
                if (keep) hatch(p, path, alpha(col, 95));
                p.setPen(QPen(alpha(col, 210), 1.2));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(sc, rad, rad);
                // The equator, faint, so it reads as a ball.
                QPolygonF eq;
                for (int i = 0; i <= 64; ++i) {
                    const double a = 2 * ON_PI * i / 64;
                    eq << project(r.centre + ON_3dVector(std::cos(a), std::sin(a), 0) * r.radius);
                }
                p.setPen(QPen(alpha(col, 110), 0.9, Qt::DashLine));
                p.drawPolyline(eq);
                if (selected) {
                    hit.handles.push_back({-1, sc});
                    hit.handles.push_back({-2, sc + QPointF(rad, 0)});
                }
            }
        } else if (r.shape == dn::CalloutRegion::Shape::Polyhedron || r.shape == dn::CalloutRegion::Shape::Cage) {
            const bool cage = r.shape == dn::CalloutRegion::Shape::Cage;
            const dn::Polyhedron shell = cage ? dn::cageBoundary(r, 6) : r.poly;
            const bool folded = cage ? dn::polyhedronFolded(dn::cageBoundary(r, 3)) : (!dn::polyhedronClosed(r.poly) || dn::polyhedronFolded(r.poly));
            QPainterPath path;
            path.setFillRule(Qt::WindingFill);
            QPolygonF poly;
            for (const auto& f : shell.faces)
                if (polygonOf(shell.points, f, poly)) path.addPolygon(turnedOneWay(poly)), path.closeSubpath();
            p.fillPath(path, alpha(folded ? QColor(0xD6, 0x45, 0x45) : col, 34));
            if (keep) hatch(p, path, alpha(col, 95));
            const QColor line = folded ? QColor(0xD6, 0x45, 0x45) : col;
            const std::vector<ON_3dPoint>& pts = *r.points();
            const auto edges = cage ? dn::cageLatticeLines(r) : dn::polyhedronEdges(r.poly);
            if (cage) {
                // The cage's twelve sides, solid; the lattice between its points, faint and dashed.
                ON_NurbsCage nc;
                if (dn::cageOf(r, nc)) {
                    p.setPen(QPen(alpha(line, 215), 1.2));
                    p.setBrush(Qt::NoBrush);
                    for (int axis = 0; axis < 3; ++axis)
                        for (int a = 0; a < 2; ++a)
                            for (int b = 0; b < 2; ++b) {
                                QPolygonF pl;
                                for (int i = 0; i <= 24; ++i) {
                                    double uvw[3];
                                    uvw[axis] = i / 24.0;
                                    uvw[(axis + 1) % 3] = a;
                                    uvw[(axis + 2) % 3] = b;
                                    pl << project(nc.PointAt(uvw[0], uvw[1], uvw[2]));
                                }
                                p.drawPolyline(pl);
                            }
                }
                p.setPen(QPen(alpha(line, selected ? 150 : 90), 0.9, Qt::DashLine));
            } else {
                p.setPen(QPen(alpha(line, 215), 1.1, folded ? Qt::DashLine : Qt::SolidLine));
            }
            p.setBrush(Qt::NoBrush);
            for (const auto& [a, b] : edges) {
                const QPointF sa = project(pts[size_t(a)]), sb = project(pts[size_t(b)]);
                if (!finite(sa) || !finite(sb)) continue;
                p.drawLine(sa, sb);
                if (selected) hit.edges.push_back({{a, b}, QLineF(sa, sb)});
            }
            if (selected)
                for (size_t i = 0; i < pts.size(); ++i)
                    if (const QPointF s = project(pts[i]); finite(s)) hit.handles.push_back({int(i), s});
            if (folded) {
                const QPointF s = project(dn::polyhedronCentre(shell));
                if (finite(s)) boxedText(p, s, QStringLiteral("⚠ folds through itself"), dark);
            }
        }
        // Handles: small rounds in the kind's colour, the picked ones filled.
        for (const auto& [idx, s] : hit.handles) {
            const bool picked = ui.points.count(idx) > 0;
            const double rr = (ui.hoverHandle == idx ? 4.6 : picked ? 4.3 : 3.6) * (idx == -1 ? 1.15 : 1.0);
            p.setPen(QPen(picked ? QColor(Qt::white) : col, 1.5));
            p.setBrush(picked ? col : (dark ? QColor(36, 38, 42) : QColor(Qt::white)));
            p.drawEllipse(s, rr, rr);
        }
        hits.push_back(std::move(hit));
    }

    // ---- badges and bubbles: placed top to bottom, moved apart where they would cover each other
    QFont textFont = p.font();
    textFont.setPixelSize(12);
    textFont.setBold(false);
    QFont numFont = textFont;
    numFont.setPixelSize(11);
    numFont.setBold(true);
    const QFontMetricsF fm(textFont);
    const double R = 9;  // the badge's radius (18 px across)
    struct Item {
        const dn::Callout* c;
        QPointF anchor;
        bool hidden;
        QPointF badge;
        QRectF bubble;
        QStringList lines;
    };
    std::vector<Item> items;
    for (const dn::Callout& c : set.items) {
        const QPointF s = project(c.anchor);
        if (!finite(s) || !inFrontOfCamera(c.anchor)) continue;
        if (s.x() < -400 || s.y() < -400 || s.x() > width() + 400 || s.y() > height() + 400) continue;
        const auto h = m_calloutHidden.find(c.number);
        items.push_back({&c, s, h != m_calloutHidden.end() && h->second, {}, {}, {}});
    }
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.anchor.y() < b.anchor.y(); });
    std::vector<QRectF> taken;
    for (Item& it : items) {
        const dn::Callout& c = *it.c;
        const bool expanded = c.number == ui.hover || c.number == ui.selected;
        if (!small && !c.text.empty()) {
            // Wrapped once per text (measuring is the costly part of drawing a bubble).
            static QHash<QString, QStringList> wrapped;
            const QString text = QString::fromStdString(c.text);
            const QString key = QString::number(expanded ? 8 : 2) + QLatin1Char('|') + text;
            auto w = wrapped.constFind(key);
            if (w == wrapped.cend()) {
                if (wrapped.size() > 500) wrapped.clear();
                w = wrapped.insert(key, wrapLines(text, fm, 240, expanded ? 8 : 2));
            }
            it.lines = *w;
        }
        const double lineH = fm.height();
        const double h = it.lines.isEmpty() ? 2 * R : 2 * std::round(std::max(22.0, it.lines.size() * lineH + 8) / 2);  // even: whole pixels
        double textW = 0;
        for (const QString& l : it.lines) textW = std::max(textW, fm.horizontalAdvance(l));
        const double w = it.lines.isEmpty() ? 2 * R : 2 * R + 6 + textW + 11;
        QPointF offset = (ui.dragBubble && c.number == ui.selected) ? *ui.dragBubble : QPointF(c.bubbleDx, c.bubbleDy);
        const bool placed = offset != QPointF(0, 0);
        auto frame = [&](const QPointF& badge) { return QRectF(badge.x() - R, badge.y() - h / 2, w, h); };
        QPointF badge = it.anchor + QPointF(36, -36) + offset;
        if (!placed) {
            auto clash = [&](const QRectF& r) {
                if (r.right() > width() - 6 || r.left() < 6 || r.top() < 34 || r.bottom() > height() - 6) return true;  // off the view
                for (const QRectF& t : taken)
                    if (r.adjusted(-3, -3, 3, 3).intersects(t)) return true;
                return false;
            };
            const std::vector<QPointF> tries = {{36, -36}, {36, -36 + (h + 6)}, {36, -36 - (h + 6)}, {36, -36 + 2 * (h + 6)},
                                                {-36 - w + 2 * R, -36}, {-36 - w + 2 * R, -36 + (h + 6)}, {36, -36 + 3 * (h + 6)},
                                                {-36 - w + 2 * R, -36 - (h + 6)}};
            for (const QPointF& t : tries)
                if (!clash(frame(it.anchor + t))) {
                    badge = it.anchor + t;
                    break;
                }
        }
        it.badge = QPointF(std::round(badge.x()), std::round(badge.y()));  // whole pixels: the picture laid on stays sharp
        badge = it.badge;
        it.bubble = it.lines.isEmpty() ? QRectF() : frame(badge);
        taken.push_back(it.lines.isEmpty() ? QRectF(badge.x() - R, badge.y() - R, 2 * R, 2 * R) : it.bubble);
    }
    // Leaders and anchor rings first, so no leader crosses a bubble drawn after it.
    for (const Item& it : items) {
        const QColor col = calloutColor(it.c->kind, it.c->done, dark);
        QPointF d = it.badge - it.anchor;
        const double len = std::hypot(d.x(), d.y());
        if (len > R + 5) {
            d /= len;
            QPen pen(alpha(col, 235), 1.0, Qt::SolidLine, Qt::RoundCap);
            if (it.hidden) pen.setDashPattern({3.0, 2.5});
            p.setPen(pen);
            p.drawLine(it.anchor + d * 3.5, it.badge - d * (R + 1.5));
        }
        if (it.hidden) {
            p.setPen(QPen(col, 1.2));
            p.setBrush(Qt::NoBrush);
        } else {
            p.setPen(QPen(Qt::white, 1.2));
            p.setBrush(col);
        }
        p.drawEllipse(it.anchor, 2.7, 2.7);
    }
    // Each bubble and badge painted once into a small picture and laid on (kept while its text, kind, state, number
    // and theme stay the same): thirty callouts cost about as much as none when the view turns (--bench-orbit).
    const qreal dpr = p.device() ? p.device()->devicePixelRatioF() : 1.0;
    static QHash<QString, QImage> sprites;
    for (const Item& it : items) {
        const dn::Callout& c = *it.c;
        const QRectF frame = (it.bubble.isEmpty() ? QRectF(it.badge.x() - R, it.badge.y() - R, 2 * R, 2 * R) : it.bubble).adjusted(-6, -6, 6, 6);
        QString key = it.lines.join(QChar(0x1f));
        key += QChar(0x1e);
        key += QString::number((((c.number * 4 + int(c.kind)) * 2 + int(c.done)) * 2 + int(c.number == ui.selected)) * 2 + int(dark));
        key += QChar(0x1e);
        key += QString::number(int(std::lround(frame.width() * 8 + dpr * 1000000)));
        auto sprite = sprites.constFind(key);
        if (sprite == sprites.cend()) {
            if (sprites.size() > 600) sprites.clear();
            QImage img(QSize(int(std::ceil(frame.width() * dpr)), int(std::ceil(frame.height() * dpr))), QImage::Format_ARGB32_Premultiplied);
            img.setDevicePixelRatio(dpr);
            img.fill(Qt::transparent);
            QPainter q(&img);
            q.setRenderHint(QPainter::Antialiasing, true);
            q.setRenderHint(QPainter::TextAntialiasing, true);
            q.translate(-frame.topLeft());
            q.setOpacity(c.done ? 0.82 : 1.0);
            if (!it.bubble.isEmpty()) {
                const double rad = std::min(it.bubble.height() / 2, 11.0);
                q.setPen(Qt::NoPen);
                q.setBrush(QColor(0, 0, 0, dark ? 60 : 16));
                q.drawRoundedRect(it.bubble.translated(0, 2.5).adjusted(-0.5, -0.5, 0.5, 0.5), rad, rad);
                q.setBrush(QColor(0, 0, 0, dark ? 40 : 14));
                q.drawRoundedRect(it.bubble.translated(0, 1), rad, rad);
                q.setBrush(dark ? QColor(40, 42, 47, 242) : QColor(255, 255, 255, 240));
                q.setPen(QPen(dark ? QColor(255, 255, 255, 28) : QColor(0, 0, 0, 22), 1));
                q.drawRoundedRect(it.bubble, rad, rad);
                q.setFont(textFont);
                q.setPen(c.done ? (dark ? QColor(160, 164, 170) : QColor(118, 122, 130)) : (dark ? QColor(234, 236, 239) : QColor(34, 36, 41)));
                const double lineH = fm.height();
                double y = it.bubble.center().y() - it.lines.size() * lineH / 2 + fm.ascent();
                for (const QString& l : it.lines) {
                    q.drawText(QPointF(it.badge.x() + R + 6, y), l);
                    y += lineH;
                }
            }
            q.setFont(numFont);
            drawCalloutBadge(q, it.badge, R, c, dark, c.number == ui.selected);  // shared with the Callouts panel (39I2)
            q.end();
            sprite = sprites.insert(key, img);
        }
        p.drawImage(frame.topLeft(), *sprite);
        p.setOpacity(1.0);
        auto found = std::find_if(hits.begin(), hits.end(), [&](const CalloutHit& h) { return h.number == c.number; });
        if (found == hits.end()) {
            hits.push_back({});
            found = hits.end() - 1;
            found->number = c.number;
        }
        found->anchor = it.anchor;
        found->badge = QRectF(it.badge.x() - R - 2, it.badge.y() - R - 2, 2 * R + 4, 2 * R + 4);
        found->bubble = it.bubble;
    }
    // While dragging: the size beside the handle, and a window over points.
    if (ui.dragging && !ui.readout.empty()) boxedText(p, ui.readoutAt, QString::fromStdString(ui.readout), dark);
    if (ui.pointBox && ui.boxIn == this) {
        p.setPen(QPen(dark ? QColor(220, 222, 226) : QColor(40, 40, 40), 1, Qt::DashLine));
        p.setBrush(QColor(255, 255, 255, 30));
        p.drawRect(ui.pointBox->normalized());
    }
    p.restore();
}
