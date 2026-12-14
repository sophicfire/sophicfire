// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of direct editing (batch 25, docs/commands/direct_pick_drag.md), no command first:
// - Ctrl+Shift (or Cmd+Shift) click picks a face or an edge of a polysurface (Document::faceParts / edgeParts) at any
//   time; a plain click picks an edge in the Edge mode and a face in the Face mode (card 77R: the status bar's switch,
//   PickModeSwitch.h, the same modes as a SubD's), where the one under the cursor is highlighted;
// - picked faces get the gumball on them: its normal arrow pushes and pulls, the other arrows and the patches move the
//   faces, the arcs in the face turn them (DirectEdit.h), each drag one undo step;
// - a picked edge gets FilletEdge's arrow: pressed, FilletEdge starts with the edge and the drag goes to it
//   (MainWindowFilletDrag.cpp), released, the fillet is made;
// - a right click on the switch's Face button sets Boolean=Auto|None (a push into another solid joins it or carves it), remembered.
#include "MainWindow.h"

#include <QAction>
#include <QActionGroup>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QInputDialog>
#include <QLabel>
#include <QLineF>
#include <QMenu>
#include <QMouseEvent>
#include <QSettings>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include "Language.h"
#include "StatusBarFit.h"
#include "ViewportWidget.h"
#include "core/DirectEdit.h"
#include "core/FilletDrag.h"
#include "core/PickMode.h"
#include "core/Picking.h"

namespace {

bool cmdShiftHeld(Qt::KeyboardModifiers mods)
{
    if (mods & Qt::MetaModifier) mods |= Qt::ControlModifier;  // Control works like Cmd
    return (mods & Qt::ShiftModifier) && (mods & Qt::ControlModifier);
}

dn::Projector directProjector(const ViewportWidget* vp)
{
    return [vp](const ON_3dPoint& p) {
        if (!vp->inFrontOfCamera(p) || vp->clippedAway(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        const QPointF s = vp->worldToScreen(p);
        return ON_2dPoint(s.x(), s.y());
    };
}

double toSegment(const QPointF& p, const QPointF& a, const QPointF& b)
{
    const QPointF ab = b - a;
    const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
    double t = len2 > 0 ? ((p - a).x() * ab.x() + (p - a).y() * ab.y()) / len2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    const QPointF q = a + t * ab - p;
    return std::hypot(q.x(), q.y());
}

}  // namespace

unsigned MainWindow::directPartKinds(Qt::KeyboardModifiers mods) const
{
    if (m_runner.active()) return 0;
    if (cmdShiftHeld(mods)) return dn::SubDPickEdges | dn::SubDPickFaces;
    return dn::solidPickKinds(m_selFilter);
}

bool MainWindow::partHidden(ViewportWidget* vp, const QPointF& screen, dn::ObjectId id, const ON_3dPoint& at) const
{
    if (!at.IsValid()) return false;
    double nearest = 0;
    const dn::ObjectId hit = dn::pickFace(m_doc, directProjector(vp), [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); },
                                          ON_2dPoint(screen.x(), screen.y()), &nearest);
    if (!hit || hit == id) return false;
    // By more than 3 pixels, so an edge where two objects touch is not hidden by its neighbour.
    const double unit = vp->pixelsFor(at, 1.0);
    return nearest < vp->distanceFromViewer(at) - (unit > 1e-12 ? 3.0 / unit : 0.0);
}

dn::SubRef MainWindow::directPartUnder(ViewportWidget* vp, const QPointF& screen, unsigned kinds, bool& isEdge) const
{
    // An edge within a few pixels first (as Ctrl+Shift always did), else the face under the cursor.
    isEdge = false;
    if (kinds & dn::SubDPickEdges) {
        auto distance = [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); };
        const dn::SubRef e = dn::pickEdge(m_doc, directProjector(vp), ON_2dPoint(screen.x(), screen.y()), 6.0,
                                          vp->facesHide() ? std::function<double(const ON_3dPoint&)>(distance)
                                                          : std::function<double(const ON_3dPoint&)>());
        if (e) {
            isEdge = true;
            return e;
        }
    }
    if (!(kinds & dn::SubDPickFaces)) return {};
    const dn::SubRef f = faceUnder(vp, screen);
    return f && partHidden(vp, screen, f.id, f.at) ? dn::SubRef{} : f;  // a SubD or a mesh in front
}

bool MainWindow::directPartClick(ViewportWidget* vp, const QPointF& screen, Qt::KeyboardModifiers mods)
{
    const unsigned kinds = directPartKinds(mods);
    if (!kinds) return false;
    bool edge = false;
    const dn::SubRef r = directPartUnder(vp, screen, kinds, edge);
    if (!r) return false;  // nothing of a polysurface there: a click as usual
    const dn::Object* o = m_doc.find(r.id);
    if (!o || !ON_Brep::Cast(o->geometry.get())) return false;
    const bool toggle = cmdShiftHeld(mods), add = !toggle && (mods & Qt::ShiftModifier);
    auto faces = m_doc.faceParts();
    auto edges = m_doc.edgeParts();
    auto& mine = edge ? edges : faces;
    auto& other = edge ? faces : edges;
    const auto key = std::make_pair(r.id, r.index);
    const auto it = std::find(mine.begin(), mine.end(), key);
    if (toggle) {
        if (it != mine.end()) mine.erase(it);
        else mine.push_back(key);
    } else if (add) {
        if (it == mine.end()) mine.push_back(key);
    } else {
        mine = {key};
    }
    other.clear();  // faces or edges, one kind at a time
    // Picked on their own: the objects' selection gives way, and a SubD's parts (the gumball works on one or the other).
    m_doc.clearSelection();
    if (!m_doc.subdParts().empty()) m_doc.clearPointSelection();
    m_doc.setFaceParts(faces);
    m_doc.setEdgeParts(edges);
    if (edge) say(qtr("Edges picked: %1. Drag the gumball to move them, the blue arrow to fillet them; FilletEdge and ChamferEdge start with them.", int(edges.size())));
    else if (!faces.empty()) say(qtr("Faces picked: %1. Drag the gumball: the normal arrow pushes and pulls, the others move and turn.", int(faces.size())));
    updateGumball();
    replayHover();
    return true;
}

bool MainWindow::meshFacePartClick(ViewportWidget* vp, const QPointF& screen, Qt::KeyboardModifiers mods)
{
    if (!(directPartKinds(mods) & dn::SubDPickFaces)) return false;  // Cmd+Shift, or the Face mode (card 77R)
    const dn::SubRef r = dn::pickMeshFace(m_doc, directProjector(vp), [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); },
                                          ON_2dPoint(screen.x(), screen.y()));
    if (!r || partHidden(vp, screen, r.id, r.at)) return false;
    // Cmd+Shift on a picked face takes it out again; in the Face mode a click takes that one, Shift adds. The objects'
    // selection gives way.
    auto faces = m_doc.meshFaceParts();
    const auto key = std::make_pair(r.id, r.index);
    const auto it = std::find(faces.begin(), faces.end(), key);
    if (cmdShiftHeld(mods) && it != faces.end()) faces.erase(it);
    else if (!cmdShiftHeld(mods) && !(mods & Qt::ShiftModifier)) faces = {key};
    else if (it == faces.end()) faces.push_back(key);
    m_doc.clearSelection();
    if (!m_doc.subdParts().empty()) m_doc.clearPointSelection();
    m_doc.setMeshFaceParts(faces);
    say(qtr("Mesh faces picked: %1. Delete deletes them; ExtractMeshFaces makes them a mesh of their own.", int(faces.size())));
    replayHover();
    return true;
}

bool MainWindow::directPartBox(ViewportWidget* vp, const QRectF& r, bool crossing, Qt::KeyboardModifiers mods)
{
    // Card 77R: in the Edge and Face modes a box takes the solids' edges or faces as it does a SubD's: a window those
    // wholly inside it, a crossing box those it touches; hidden ones too, as a box picks objects. Shift adds.
    const unsigned kinds = cmdShiftHeld(mods) ? 0 : directPartKinds(mods);
    if (!kinds) return false;
    const ON_2dPoint a(r.left(), r.top()), b(r.right(), r.bottom());
    std::vector<std::pair<dn::ObjectId, int>> edges, faces, meshFaces;
    std::set<std::pair<dn::ObjectId, int>> in;
    for (const dn::SubRef& e : dn::edgesInRect(m_doc, directProjector(vp), a, b, crossing)) in.insert({e.id, e.index});
    if (kinds & dn::SubDPickEdges) edges.assign(in.begin(), in.end());
    if (kinds & dn::SubDPickFaces) {
        std::set<dn::ObjectId> ids;
        for (const auto& e : in) ids.insert(e.first);
        for (dn::ObjectId id : ids) {
            const dn::Object* o = m_doc.find(id);
            const ON_Brep* brep = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
            for (int f = 0; brep && f < brep->m_F.Count(); ++f) {
                int all = 0, taken = 0;
                for (int li = 0; li < brep->m_F[f].LoopCount(); ++li)
                    for (int ti = 0; ti < brep->m_F[f].Loop(li)->TrimCount(); ++ti)
                        if (const int e = brep->m_F[f].Loop(li)->Trim(ti)->m_ei; e >= 0) {
                            ++all;
                            taken += int(in.count({id, e}));
                        }
                if (crossing ? taken > 0 : all > 0 && taken == all) faces.push_back({id, f});
            }
        }
        for (const dn::SubRef& f : dn::meshFacesInRect(m_doc, directProjector(vp), a, b, crossing)) meshFaces.push_back({f.id, f.index});
    }
    if (edges.empty() && faces.empty() && meshFaces.empty()) return false;
    auto added = [&](std::vector<std::pair<dn::ObjectId, int>> had, const std::vector<std::pair<dn::ObjectId, int>>& more) {
        if (!(mods & Qt::ShiftModifier)) return more;
        for (const auto& k : more)
            if (std::find(had.begin(), had.end(), k) == had.end()) had.push_back(k);
        return had;
    };
    faces = added(m_doc.faceParts(), faces);
    edges = added(m_doc.edgeParts(), edges);
    meshFaces = added(m_doc.meshFaceParts(), meshFaces);
    if (!faces.empty()) edges.clear();  // faces or edges, one kind at a time
    m_doc.clearSelection();
    if (!m_doc.subdParts().empty()) m_doc.clearPointSelection();
    m_doc.setFaceParts(faces);
    m_doc.setEdgeParts(edges);
    m_doc.setMeshFaceParts(meshFaces);
    say(edges.empty() ? qtr("Faces picked: %1.", int(faces.size() + meshFaces.size())) : qtr("Edges picked: %1.", int(edges.size())));
    updateGumball();
    replayHover();
    return true;
}

void MainWindow::addDirectHover(ViewportWidget* vp, const QPointF& screen, dn::Preview& preview) const
{
    if (m_runner.active()) return;
    const Qt::KeyboardModifiers mods = QGuiApplication::keyboardModifiers();
    const unsigned subd = subdPartKinds(mods);
    if (const unsigned kinds = directPartKinds(mods); kinds && !(subd && subdPartUnder(vp, screen, subd))) {  // a SubD's part there is taken first
        bool edge = false;
        const dn::SubRef r = directPartUnder(vp, screen, kinds, edge);
        if (r) {
            if (const dn::Object* o = m_doc.find(r.id))
                if (const ON_Brep* b = ON_Brep::Cast(o->geometry.get())) {
                    dn::PreviewMarks m = edge ? dn::edgeHoverMarks(*b, r.index) : dn::faceHoverMarks(*b, r.index);
                    if (!m.curves.empty()) preview.marks.push_back(std::move(m));
                }
        } else if (kinds & dn::SubDPickFaces) {  // card 77R: a mesh's face
            const dn::SubRef f = dn::pickMeshFace(m_doc, directProjector(vp), [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); },
                                                  ON_2dPoint(screen.x(), screen.y()));
            const dn::Object* o = f && !partHidden(vp, screen, f.id, f.at) ? m_doc.find(f.id) : nullptr;
            if (const ON_Mesh* mesh = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr; mesh && f.index < mesh->m_F.Count()) {
                const ON_MeshFace& mf = mesh->m_F[f.index];
                ON_Polyline pl;
                for (int k = 0; k < (mf.IsQuad() ? 4 : 3); ++k) pl.Append(mesh->Vertex(mf.vi[k]));
                pl.Append(pl[0]);
                dn::PreviewMarks m;
                m.color = ON_Color(90, 160, 255);
                m.width = 2.4f;
                m.curves.push_back(std::make_shared<ON_PolylineCurve>(pl));
                preview.marks.push_back(std::move(m));
            }
        }
    }
    if (auto h = directEdgeHandle(vp)) preview.handle = *h;
}

std::optional<dn::Preview::Handle> MainWindow::directEdgeHandle(const ViewportWidget* vp) const
{
    if (m_runner.active()) return std::nullopt;
    const auto edges = m_doc.edgeParts();
    if (edges.empty()) return std::nullopt;
    const auto& [id, ei] = edges.back();
    const dn::Object* o = m_doc.find(id);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!b) return std::nullopt;
    const dn::EdgeHandle h = dn::edgeHandle(*b, ei);
    if (!h.valid()) return std::nullopt;
    // A fixed length on screen: 50 pixels.
    const QPointF a = vp->worldToScreen(h.base), c = vp->worldToScreen(h.base + h.dir);
    const double perUnit = QLineF(a, c).length();
    if (!std::isfinite(perUnit) || perUnit < 1e-9) return std::nullopt;
    dn::Preview::Handle out;
    out.base = h.base;
    out.tip = h.tip(50.0 / perUnit);
    out.text = qtr("Drag to fillet").toStdString();
    return out;
}

bool MainWindow::directEdgeArrowEvent(QObject* watched, QEvent* event)
{
    auto* vp = qobject_cast<ViewportWidget*>(watched);
    if (!vp) return false;
    const QEvent::Type type = event->type();
    if (type == QEvent::MouseButtonRelease && m_directFillet) {
        auto* e = static_cast<QMouseEvent*>(event);
        if (e->button() != Qt::LeftButton) return false;
        m_directFillet = false;
        if (!m_runner.active() || !m_handleDragging) return false;
        // The drag ends as FilletEdge's would, then Enter makes the fillet: one step to undo.
        m_handleDragging = false;
        handleDrag(vp, e->position(), 2);
        vp->setSnapMarker(ON_3dPoint::UnsetPoint, QString());
        m_runner.input(dn::Input::enter());
        updateGumball();
        replayHover();
        return true;
    }
    if (type != QEvent::MouseButtonPress) return false;
    auto* e = static_cast<QMouseEvent*>(event);
    if (e->button() != Qt::LeftButton || vp->onTitle(e->position())) return false;
    const auto h = directEdgeHandle(vp);
    if (!h) return false;
    const QPointF tip = vp->worldToScreen(h->tip), base = vp->worldToScreen(h->base);
    if (toSegment(e->position(), base + 0.35 * (tip - base), tip) > 8) return false;
    m_runner.start("FilletEdge", "");
    if (!m_runner.active() || !m_runner.prompt().dragHandle) return true;
    m_directFillet = true;
    m_handleDragging = true;
    handleDrag(vp, e->position(), 0);
    return true;
}

bool MainWindow::directGumball()
{
    // Picked edges (2026-12-03): the gumball's move arrows on the last one; FilletEdge's arrow stays beside it.
    if (m_doc.faceParts().empty() && !m_doc.edgeParts().empty()) {
        const bool show = !m_runner.active() && !m_dragging;
        const ON_Plane frame = dn::edgePartsFrame(m_doc);
        for (auto* v : m_viewports) {
            v->setGumballHandles(show ? unsigned(dn::GumballMoveHandles) : m_gumballHandles);
            if (!v->gumballDragging()) v->setGumball(show && frame.IsValid() ? frame.origin : ON_3dPoint::UnsetPoint, false, frame);
        }
        return true;
    }
    const auto faces = m_doc.faceParts();
    const bool show = !faces.empty() && !m_runner.active() && !m_dragging;
    // Faces move and turn; they are not scaled.
    const unsigned faceHandles = (m_gumballHandles & (dn::GumballMoveHandles | dn::GumballRotateHandles))
                                     ? (m_gumballHandles & (dn::GumballMoveHandles | dn::GumballRotateHandles))
                                     : unsigned(dn::GumballMoveHandles | dn::GumballRotateHandles);
    for (auto* v : m_viewports) v->setGumballHandles(show ? faceHandles : m_gumballHandles);
    if (faces.empty()) return false;
    const ON_Plane frame = dn::facePartsFrame(m_doc);
    for (auto* v : m_viewports)
        if (!v->gumballDragging()) v->setGumball(show ? frame.origin : ON_3dPoint::UnsetPoint, false, frame);
    return true;
}

namespace {

// What a gumball part does to the picked faces; false for parts that do nothing to faces (`why` says so).
bool faceDragOf(const dn::GumballShape& g, dn::GumballPart part, const dn::GumballDrag& d, dn::FaceDrag& fd, ON_Xform& shown,
                QString& why)
{
    using P = dn::GumballPart;
    shown = ON_Xform::IdentityTransformation;
    if (part == P::MoveZ || part == P::ExtrudeZ) {
        fd.kind = dn::FaceDrag::Kind::Push;
        fd.distance = d.move * g.frame.zaxis;
        shown = ON_Xform::TranslationTransformation(fd.distance * g.frame.zaxis);
        return true;
    }
    if (dn::isRotatePart(part)) {
        if (part == P::RotateZ) {
            why = qtr("Turning a face about its own normal leaves it where it is.");
            return false;
        }
        fd.kind = dn::FaceDrag::Kind::Rotate;
        fd.rotation = d.xf;
        shown = d.xf;
        return true;
    }
    if (dn::isScalePart(part)) {
        why = qtr("Faces are not scaled.");
        return false;
    }
    fd.kind = dn::FaceDrag::Kind::Move;
    fd.move = d.move;
    shown = ON_Xform::TranslationTransformation(d.move);
    return true;
}

}  // namespace

bool MainWindow::directGumballDrag(ViewportWidget* vp, dn::GumballPart part, const dn::GumballDrag& d, int phase)
{
    if (!m_runner.active() && m_doc.faceParts().empty() && !m_doc.edgeParts().empty()) {
        // Picked edges moved (the faces round them follow, as MoveEdge); arrows and patches move, nothing turns.
        const bool ok = d.ok && !dn::isRotatePart(part) && !dn::isScalePart(part);
        if (phase == 0) {
            dn::Preview pv = ok ? dn::edgeDragPreview(m_doc, d.move) : dn::Preview{};
            ViewportWidget::LiveDrag live;
            live.active = ok && !pv.shapes.empty();
            live.xf = ON_Xform::TranslationTransformation(d.move);
            QString text = QString::fromStdString(dn::gumballReadout(m_doc, part, d.value));
            if (!pv.readout.empty()) text += QStringLiteral("  ·  ") + qtr(QString::fromStdString(pv.readout));
            m_readout->setText(text);
            for (auto* v : m_viewports) {
                v->setLiveDrag(live);
                v->setPreview(pv);
            }
            return true;
        }
        for (auto* v : m_viewports) {
            v->setLiveDrag({});
            v->setPreview({});
            v->setSnapMarker(ON_3dPoint::UnsetPoint, QString());
        }
        m_readout->setText(QString());
        if (phase == 1 && ok) {
            const dn::EdgeDragApplied a = dn::applyEdgeDrag(m_doc, d.move);
            say(a.changed ? qtr("Edges moved.") : qtr("Edges not moved: %1", qtr(QString::fromStdString(a.why))));
        } else if (phase == 1 && !ok) {
            say(qtr("Picked edges are moved, not turned or scaled."));
        }
        updateGumball();
        return true;
    }
    if (m_runner.active() || m_doc.faceParts().empty()) return false;
    const dn::GumballShape g = vp->gumballShape();
    dn::FaceDrag fd;
    ON_Xform shown;
    QString why;
    const bool ok = d.ok && faceDragOf(g, part, d, fd, shown, why);
    if (phase == 0) {
        QElapsedTimer t;
        t.start();
        dn::Preview pv;
        if (ok) pv = dn::faceDragPreview(m_doc, fd);
        m_directFrameMs = double(t.nsecsElapsed()) / 1e6;
        ViewportWidget::LiveDrag live;
        live.active = ok && !pv.shapes.empty();
        live.xf = shown;
        QString text = QString::fromStdString(dn::gumballReadout(m_doc, part, d.value));
        const QString extra = ok ? QString::fromStdString(pv.readout) : why;
        if (!extra.isEmpty()) text += QStringLiteral("  ·  ") + qtr(extra);
        if (qEnvironmentVariableIsSet("DNURBS_DIRECT_TIMING")) {
            text += QStringLiteral("  ·  %1 ms").arg(m_directFrameMs, 0, 'f', 1);
            std::fprintf(stderr, "direct drag frame: %.1f ms\n", m_directFrameMs);
        }
        m_readout->setText(text);
        for (auto* v : m_viewports) {
            v->setLiveDrag(live);
            v->setPreview(pv);
        }
        return true;
    }
    for (auto* v : m_viewports) {
        v->setLiveDrag({});
        v->setPreview({});
        v->setSnapMarker(ON_3dPoint::UnsetPoint, QString());
    }
    m_readout->setText(QString());
    if (phase == 1 && ok) applyDirectDrag(fd);
    else if (phase == 1 && !why.isEmpty()) say(why);
    updateGumball();
    return true;
}

void MainWindow::applyDirectDrag(const dn::FaceDrag& fd)
{
    const dn::FaceDragApplied a = dn::applyFaceDrag(m_doc, fd);
    if (!a.changed) {
        say(qtr("Faces not changed: %1", qtr(QString::fromStdString(a.why))));
        return;
    }
    QString line = qtr("Faces dragged (%1).", QString::fromStdString(a.how));
    if (a.joined) line += QLatin1Char(' ') + qtr("Joined with %1 solid(s) it was pushed into.", int(a.joined));
    if (a.carved) line += QLatin1Char(' ') + qtr("Carved %1 solid(s) it was pushed through.", int(a.carved));
    say(line);
}

bool MainWindow::directGumballTyped(ViewportWidget* vp, dn::GumballPart part)
{
    if (!m_runner.active() && m_doc.faceParts().empty() && !m_doc.edgeParts().empty()) {
        if (!dn::isMovePart(part)) return true;
        bool ok = false;
        const double value = QInputDialog::getDouble(this, qtr("Direct edit"), qtr("Distance (mm)"), 0, -1e9, 1e9, 4, &ok);
        if (!ok || value == 0) return true;
        const dn::GumballShape g = vp->gumballShape();
        const int axis = dn::gumballAxis(part);
        const dn::EdgeDragApplied a = dn::applyEdgeDrag(m_doc, value * g.axis(axis >= 0 ? axis : 0));
        say(a.changed ? qtr("Edges moved.") : qtr("Edges not moved: %1", qtr(QString::fromStdString(a.why))));
        updateGumball();
        return true;
    }
    if (m_runner.active() || m_doc.faceParts().empty()) return false;
    if (part == dn::GumballPart::Center || part == dn::GumballPart::None) return false;
    const dn::GumballShape g = vp->gumballShape();
    const bool turn = dn::isRotatePart(part);
    if (dn::isScalePart(part) || part == dn::GumballPart::RotateZ) return true;
    bool ok = false;
    const double value = QInputDialog::getDouble(this, qtr("Direct edit"), turn ? qtr("Angle (degrees)") : qtr("Distance (mm)"), 0,
                                                 -1e9, 1e9, 4, &ok);
    if (!ok || value == 0) return true;
    dn::FaceDrag fd;
    const int axis = dn::gumballAxis(part);
    if (turn) {
        fd.kind = dn::FaceDrag::Kind::Rotate;
        fd.rotation.Rotation(value * ON_PI / 180.0, g.axis(axis), g.frame.origin);
    } else if (axis == 2) {
        fd.kind = dn::FaceDrag::Kind::Push;
        fd.distance = value;
    } else {
        fd.kind = dn::FaceDrag::Kind::Move;
        fd.move = value * g.axis(axis >= 0 ? axis : 0);
    }
    applyDirectDrag(fd);
    updateGumball();
    return true;
}

void MainWindow::loadDirectBoolean()
{
    const QString kept = QSettings().value(QStringLiteral("direct/boolean"), QStringLiteral("Auto")).toString();
    dn::setPushBoolean(kept == QStringLiteral("None") ? dn::PushBoolean::None : dn::PushBoolean::Auto);
}

void MainWindow::directBooleanMenu(const QPoint& global)
{
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("directBooleanMenu"));
    auto* group = new QActionGroup(&menu);
    for (const auto& [b, text] : {std::pair{dn::PushBoolean::Auto, qtr("Boolean=Auto: a push out joins the solid it reaches, a push in carves it")},
                                  std::pair{dn::PushBoolean::None, qtr("Boolean=None: only the face moves")}}) {
        QAction* a = menu.addAction(text, this, [this, b] { setDirectBoolean(b); });
        a->setCheckable(true);
        a->setChecked(dn::pushBoolean() == b);
        group->addAction(a);
    }
    menu.exec(global);
}

void MainWindow::setDirectBoolean(dn::PushBoolean b)
{
    dn::setPushBoolean(b);
    QSettings().setValue(QStringLiteral("direct/boolean"), b == dn::PushBoolean::None ? QStringLiteral("None") : QStringLiteral("Auto"));
    say(b == dn::PushBoolean::None ? qtr("Boolean=None: pushing a face into another solid leaves that solid alone.")
                                   : qtr("Boolean=Auto: pushing a face into another solid joins it (out) or carves it (in)."));
}
