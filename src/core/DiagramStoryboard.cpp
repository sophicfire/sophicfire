// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41C: the storyboard's frames as step diagrams (DiagramStoryboard.h).
#include "core/DiagramStoryboard.h"

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <set>

#include "core/Boolean.h"
#include "core/DirectEdit.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/NamedItems.h"
#include "core/Storyboard.h"
#include "core/nodes/Json.h"

namespace dn {

bool diagramRoleIsOneStep(const std::string& role)
{
    static const std::set<std::string> one = {"operated", "removed", "previous", "arrow", "arrow_red", "drop", "guide", "sun_icon", "sun_light", "label"};
    return one.count(role) != 0;
}

namespace {

bool layerShownIn(const FrameCheckpoint& cp, int index)
{
    for (int i = index, guard = 0; i >= 0 && i < int(cp.layers.size()) && guard < 1000; i = cp.layers[size_t(i)].parent, ++guard)
        if (!cp.layers[size_t(i)].visible) return false;
    return true;
}

std::vector<const Object*> shownObjects(const FrameCheckpoint* cp)
{
    std::vector<const Object*> out;
    if (!cp) return out;
    for (const Object& o : cp->objects)
        if (o.geometry && !o.hidden && o.space == ON_nil_uuid && !o.reference && layerShownIn(*cp, o.layer)) out.push_back(&o);
    return out;
}

DiagramObject diagramObjectOf(const Object& o, const std::string& role)
{
    DiagramObject d;
    d.geometry = o.geometry;
    d.id = o.id;
    d.role = role;
    d.floor = diagramFloorFromName(o.name);  // card 45G
    for (const auto& [k, v] : o.userStrings) {
        if (k == kDiagramOutlineKey) d.outline = v;
        if (k == kDiagramTextKey) d.text = v;
    }
    return d;
}

// A mass: a solid or a surface (not a curve, a point, text ...).
bool isMassGeometry(const ON_Geometry* g)
{
    return ON_Brep::Cast(g) || ON_Extrusion::Cast(g) || ON_Mesh::Cast(g) || ON_SubD::Cast(g) || ON_Surface::Cast(g);
}

// Roles that make an object a mass whose change the diagram follows: none (a plain mass), this step's, and the tints.
bool followedRole(const std::string& r)
{
    return r.empty() || r == "operated" || r == "sun" || r == "landscape" || r == "water" || r.rfind("program:", 0) == 0;
}

std::shared_ptr<const ON_Brep> closedBrepOf(const ON_Geometry* g)
{
    if (const auto* b = ON_Brep::Cast(g)) {
        if (!b->IsSolid()) return nullptr;
        return std::shared_ptr<const ON_Brep>(std::shared_ptr<const ON_Brep>{}, b);  // not owned: the object keeps it
    }
    if (const auto* e = ON_Extrusion::Cast(g)) {
        ON_Brep* b = e->BrepForm();
        if (!b) return nullptr;
        if (!b->IsSolid()) {
            delete b;
            return nullptr;
        }
        return std::shared_ptr<const ON_Brep>(b);
    }
    return nullptr;
}

ON_BoundingBox boxOf(const ON_Geometry* g)
{
    ON_BoundingBox b;
    if (g) g->GetBoundingBox(b, false);
    return b;
}

bool boxesMeet(const ON_BoundingBox& a, const ON_BoundingBox& b, double tol)
{
    if (!a.IsValid() || !b.IsValid()) return false;
    for (int k = 0; k < 3; ++k)
        if (a.m_min[k] > b.m_max[k] + tol || b.m_min[k] > a.m_max[k] + tol) return false;
    return true;
}

// Whether a piece is more than a sliver (a boolean's leftover along a shared face).
bool significant(const ON_Brep& piece, const ON_BoundingBox& whole, double tol)
{
    const ON_BoundingBox b = boxOf(&piece);
    if (!b.IsValid() || !whole.IsValid()) return false;
    const ON_3dVector d = b.Diagonal(), w = whole.Diagonal();
    const double minSide = std::min({d.x, d.y, d.z});
    return minSide > std::max(400 * tol, 5e-3 * w.Length()) && d.x * d.y * d.z > 1e-5 * std::max(w.x * w.y * w.z, 1e-300);
}

// The planar faces of `a` that a step laid open: just outside each, the old solids had material.
std::vector<std::shared_ptr<const ON_Geometry>> newFaces(const ON_Brep& a, const std::vector<const ON_Brep*>& old, double size)
{
    std::vector<std::shared_ptr<const ON_Geometry>> out;
    const double eps = 2e-3 * size;
    for (int fi = 0; fi < a.m_F.Count(); ++fi) {
        const ON_Surface* srf = a.m_F[fi].SurfaceOf();
        if (!srf || !srf->IsPlanar(nullptr, 1e-6 * size)) continue;
        std::unique_ptr<ON_Brep> face(a.DuplicateFace(fi, false));
        if (!face) continue;
        const DisplayMesh m = meshBrep(*face);
        // The middle of its largest triangle, and which way the face looks there.
        double best = 0;
        ON_3dPoint at;
        ON_3dVector n;
        for (const auto& q : m.faces) {
            const ON_3dPoint &A = m.vertices[size_t(q[0])], &B = m.vertices[size_t(q[1])], &C = m.vertices[size_t(q[2])];
            ON_3dVector c = ON_CrossProduct(B - A, C - A);
            const double area = c.Length();
            if (area <= best) continue;
            best = area;
            at = (A + B + C) / 3;
            c.Unitize();
            if (!m.normals.empty() && c * m.normals[size_t(q[0])] < 0) c = -c;
            n = c;
        }
        if (best <= 0) continue;
        const ON_3dPoint outside = at + n * eps;
        if (std::any_of(old.begin(), old.end(), [&](const ON_Brep* b) { return insideSolid(*b, outside); }))
            out.push_back(std::shared_ptr<const ON_Geometry>(face.release()));
    }
    return out;
}

}  // namespace

std::vector<DiagramStep> diagramStepsFromFrames(const std::vector<DiagramFrame>& frames, double tol, std::vector<std::string>* notes,
                                                const DiagramStyle* style)
{
    const bool tintNew = (style ? *style : diagramStyle()).tintNewFaces;
    const bool pressArrow = (style ? *style : diagramStyle()).pressArrow;  // card 44G
    std::vector<DiagramStep> steps;
    tol = std::max(tol, 1e-9);
    for (const DiagramFrame& fr : frames) {
        DiagramStep step;
        step.title = fr.title;
        step.caption = fr.caption;
        std::map<ObjectId, const Object*> before;
        for (const Object* o : shownObjects(fr.before)) before[o->id] = o;
        std::set<ObjectId> stillThere;
        std::vector<const Object*> added;  // added or changed masses with a followed role (decided below)
        for (const Object* o : shownObjects(fr.after)) {
            const auto b = before.find(o->id);
            const std::string role = diagramRoleOf(o->userStrings);
            const std::string prevRole = b == before.end() ? std::string() : diagramRoleOf(b->second->userStrings);
            const bool fresh = b == before.end() || b->second->geometry != o->geometry;  // new, or its geometry changed
            const bool roleNew = b == before.end() || role != prevRole;
            if (b != before.end() && !fresh) stillThere.insert(o->id);
            if (role == "hidden" || ON_ClippingPlaneSurface::Cast(o->geometry.get())) continue;
            if (diagramRoleIsOneStep(role) && !fresh && !roleNew) {
                // Set in an earlier step and not touched since: a mass is plain again, a mark is not drawn.
                if (role == "operated") step.objects.push_back(diagramObjectOf(*o, ""));
                continue;
            }
            if (fresh && isMassGeometry(o->geometry.get()) && followedRole(role)) {
                added.push_back(o);
                continue;
            }
            step.objects.push_back(diagramObjectOf(*o, role));
        }
        // Masses gone (or whose geometry changed) since the frame before.
        std::vector<const Object*> gone;
        for (const auto& [id, o] : before) {
            if (stillThere.count(id)) continue;
            const std::string role = diagramRoleOf(o->userStrings);
            if (!isMassGeometry(o->geometry.get()) || !followedRole(role)) continue;
            gone.push_back(o);
        }
        // Sheets, meshes and SubD take no booleans: a new one is this step's; one changed in place shows its old self as the
        // step before; one gone is removed. Only closed solids are compared below.
        {
            auto solid = [](const Object* o) { return closedBrepOf(o->geometry.get()) != nullptr; };
            std::vector<const Object*> keepAdded, keepGone;
            std::set<ObjectId> changedInPlace;
            for (const Object* o : added) {
                if (solid(o)) {
                    keepAdded.push_back(o);
                    continue;
                }
                const std::string r = diagramRoleOf(o->userStrings);
                step.objects.push_back(diagramObjectOf(*o, r.empty() ? std::string("operated") : r));
                if (const auto b = before.find(o->id); b != before.end()) {
                    step.objects.push_back(diagramObjectOf(*b->second, "previous"));
                    changedInPlace.insert(o->id);
                    step.changed = true;
                }
            }
            for (const Object* o : gone) {
                if (changedInPlace.count(o->id)) continue;
                if (solid(o)) {
                    keepGone.push_back(o);
                    continue;
                }
                step.objects.push_back(diagramObjectOf(*o, "removed"));
                step.changed = true;
            }
            added = std::move(keepAdded);
            gone = std::move(keepGone);
        }
        // Group what came and what went where they meet: a replaced mass (carved, pressed, cut, grown).
        const size_t n = added.size() + gone.size();
        std::vector<int> parent(n);
        for (size_t i = 0; i < n; ++i) parent[i] = int(i);
        std::function<int(int)> root = [&](int i) { return parent[size_t(i)] == i ? i : parent[size_t(i)] = root(parent[size_t(i)]); };
        std::vector<ON_BoundingBox> boxes;
        for (const Object* o : added) boxes.push_back(boxOf(o->geometry.get()));
        for (const Object* o : gone) boxes.push_back(boxOf(o->geometry.get()));
        for (size_t a = 0; a < added.size(); ++a)
            for (size_t g = 0; g < gone.size(); ++g)
                if (boxesMeet(boxes[a], boxes[added.size() + g], tol)) parent[size_t(root(int(a)))] = root(int(added.size() + g));
        std::map<int, std::pair<std::vector<const Object*>, std::vector<const Object*>>> groups;
        for (size_t a = 0; a < added.size(); ++a) groups[root(int(a))].first.push_back(added[a]);
        for (size_t g = 0; g < gone.size(); ++g) groups[root(int(added.size() + g))].second.push_back(gone[g]);
        for (auto& [key, grp] : groups) {
            auto& [now, old] = grp;
            auto asStepRole = [](const Object& o) {
                const std::string r = diagramRoleOf(o.userStrings);
                return r.empty() ? std::string("operated") : r;
            };
            if (old.empty()) {  // new: this step's
                for (const Object* o : now) step.objects.push_back(diagramObjectOf(*o, asStepRole(*o)));
                continue;
            }
            const bool changedBefore = step.changed;  // card 42D: a mass only divided (programme bands) is not a change
            step.changed = true;
            if (now.empty()) {  // gone: removed
                for (const Object* o : old) step.objects.push_back(diagramObjectOf(*o, "removed"));
                continue;
            }
            // Replaced: the old ones are the step before; what they lost is removed, what was gained is this step's.
            const size_t beforeGhosts = step.objects.size();
            for (const Object* o : old) step.objects.push_back(diagramObjectOf(*o, "previous"));
            std::vector<std::shared_ptr<const ON_Brep>> keepA, keepB;
            std::vector<const ON_Brep*> A, B;
            bool solids = true;
            ON_BoundingBox whole;
            for (const Object* o : now) {
                auto b = closedBrepOf(o->geometry.get());
                if (!b) solids = false;
                else keepA.push_back(b), A.push_back(b.get());
                whole.Union(boxOf(o->geometry.get()));
            }
            for (const Object* o : old) {
                auto b = closedBrepOf(o->geometry.get());
                if (!b) solids = false;
                else keepB.push_back(b), B.push_back(b.get());
                whole.Union(boxOf(o->geometry.get()));
            }
            bool done = false;
            // Card 42D (42C's B8): the same volume in the same box: the mass was only divided (cut into programme bands,
            // split by floors), not changed: no ghost of the step before, the pieces in their own roles.
            if (solids) {
                double vNow = 0, vOld = 0;
                ON_BoundingBox bNow, bOld;
                auto edgeBox = [](const ON_Brep& x, ON_BoundingBox& box) {  // the edges' points: tight for any surface
                    for (int ei = 0; ei < x.m_E.Count(); ++ei) {
                        const ON_Interval d = x.m_E[ei].Domain();
                        for (int k = 0; k <= 8; ++k) box.Set(x.m_E[ei].PointAt(d.ParameterAt(k / 8.0)), true);
                    }
                };
                for (const ON_Brep* x : A) vNow += std::abs(brepVolumeProperties(*x).size), edgeBox(*x, bNow);
                for (const ON_Brep* x : B) vOld += std::abs(brepVolumeProperties(*x).size), edgeBox(*x, bOld);
                const double near = std::max(100 * tol, 1e-5 * whole.Diagonal().Length());
                if (vOld > 0 && std::abs(vNow - vOld) <= 1e-5 * vOld && bNow.IsValid() && bOld.IsValid() &&
                    bNow.m_min.DistanceTo(bOld.m_min) <= near && bNow.m_max.DistanceTo(bOld.m_max) <= near) {
                    step.objects.resize(beforeGhosts);
                    step.changed = changedBefore;
                    for (const Object* o : now) step.objects.push_back(diagramObjectOf(*o, diagramRoleOf(o->userStrings)));
                    continue;
                }
            }
            if (solids) {
                // The old and new solids share faces (a carve leaves the outside as it was); faces in one plane make a
                // boolean fragile, so each is taken against the other grown a hair about the middle of both: what is
                // left is the real difference, less a sliver too thin to count.
                const ON_3dPoint mid = whole.Center();
                const double hair = std::max(2e-3, 200 * tol / std::max(whole.Diagonal().Length(), 1e-12));
                std::vector<std::unique_ptr<ON_Brep>> grownA, grownB;
                std::vector<const ON_Brep*> GA, GB;
                for (const ON_Brep* x : A) {
                    grownA.emplace_back(x->Duplicate());
                    grownA.back()->Transform(ON_Xform::ScaleTransformation(mid, 1 + hair));
                    GA.push_back(grownA.back().get());
                }
                for (const ON_Brep* x : B) {
                    grownB.emplace_back(x->Duplicate());
                    grownB.back()->Transform(ON_Xform::ScaleTransformation(mid, 1 + hair));
                    GB.push_back(grownB.back().get());
                }
                // One solid against one: the installed solid boolean first (OCCT's in the app takes shared faces well),
                // then DNURBS's own against the other grown a hair.
                auto run = [&](const std::vector<const ON_Brep*>& x, const std::vector<const ON_Brep*>& y, const std::vector<const ON_Brep*>& grownY,
                               BooleanOp op) {
                    if (x.size() == 1 && y.size() == 1 && solidBooleaningInstalled()) {
                        std::string why;
                        auto pieces = directBoolean(*x[0], *y[0], op == BooleanOp::Difference ? DirectBooleanOp::Difference : DirectBooleanOp::Intersection, tol, why);
                        if (why.empty()) {
                            BooleanResult r;
                            r.breps = std::move(pieces);
                            return r;
                        }
                    }
                    return booleanSets(x, grownY, op, tol);
                };
                BooleanResult lost = run(B, A, GA, BooleanOp::Difference);
                // Card 44G: a wing pressed down shares three outer faces with what is left; when the grown-a-hair way
                // cannot place a piece, the boolean that handles faces in one plane (42D) is asked directly.
                if (!lost.error.empty() && A.size() == 1 && B.size() == 1) {
                    BooleanResult again = booleanSolids(*B[0], *A[0], BooleanOp::Difference, tol);
                    if (again.error.empty()) lost = std::move(again);
                }
                BooleanResult gained = run(A, B, GB, BooleanOp::Difference);
                std::vector<std::shared_ptr<const ON_Geometry>> lostPieces, gainedPieces;
                if (lost.error.empty())
                    for (auto& p : lost.breps)
                        if (p && significant(*p, whole, tol)) lostPieces.push_back(std::shared_ptr<const ON_Geometry>(p.release()));
                if (gained.error.empty()) {
                    for (auto& p : gained.breps)
                        if (p && significant(*p, whole, tol)) gainedPieces.push_back(std::shared_ptr<const ON_Geometry>(p.release()));
                    if (gainedPieces.empty()) {  // nothing gained: the new ones plain (their own roles)
                        for (const Object* o : now) step.objects.push_back(diagramObjectOf(*o, diagramRoleOf(o->userStrings)));
                        done = true;
                    } else {
                        // What stayed drawn plain and what was gained red, side by side (not one over the other).
                        BooleanResult rest = run(A, B, GB, BooleanOp::Intersection);
                        if (rest.error.empty()) {
                            for (auto& p : rest.breps) {
                                if (!p) continue;
                                DiagramObject d;
                                d.geometry = std::shared_ptr<const ON_Geometry>(p.release());
                                step.objects.push_back(std::move(d));
                            }
                            for (auto& g : gainedPieces) {
                                DiagramObject d;
                                d.geometry = g;
                                d.role = "operated";
                                step.objects.push_back(std::move(d));
                            }
                            done = true;
                        }
                    }
                }
                // Card 44G: pressed down: nothing gained, and every piece taken off lies off the ground and touches the
                // old mass's outside (a wing lowered, not a courtyard dug to the ground or an entrance cut at its foot).
                // The grammar draws it as the part taken off in red dashes and pale red, a fat black arrow down onto what is
                // left, and what is left plain.
                bool pressed = false;
                // Tight boxes: a solid from OCCT keeps its faces' surfaces larger than the faces.
                auto tight = [](const ON_Geometry* g) {  // a brep's edges' points (its faces lie within them here)
                    ON_BoundingBox b;
                    if (const auto* x = ON_Brep::Cast(g))
                        for (int ei = 0; ei < x->m_E.Count(); ++ei) {
                            const ON_Interval d = x->m_E[ei].Domain();
                            for (int k = 0; k <= 8; ++k) b.Set(x->m_E[ei].PointAt(d.ParameterAt(k / 8.0)), true);
                        }
                    if (!b.IsValid() && g) b = boxOf(g);
                    return b;
                };
                ON_BoundingBox oldBox;
                for (const Object* o : old) oldBox.Union(tight(o->geometry.get()));
                if (pressArrow && gainedPieces.empty() && !lostPieces.empty() && oldBox.IsValid()) {
                    pressed = true;
                    const double eps = std::max(100 * tol, 1e-3 * whole.Diagonal().Length());
                    for (const auto& g : lostPieces) {
                        const ON_BoundingBox lb = tight(g.get());
                        const bool offGround = lb.m_min.z > oldBox.m_min.z + eps;
                        const bool atEdge = lb.m_min.x <= oldBox.m_min.x + eps || lb.m_max.x >= oldBox.m_max.x - eps ||
                                            lb.m_min.y <= oldBox.m_min.y + eps || lb.m_max.y >= oldBox.m_max.y - eps;
                        if (!(offGround && atEdge)) pressed = false;
                    }
                    if (pressed)
                        for (const auto& g : lostPieces) {
                            const ON_BoundingBox lb = tight(g.get());
                            const double h = lb.m_max.z - lb.m_min.z;
                            const ON_3dPoint c = lb.Center();
                            DiagramObject d;
                            // Card 46C (44G's fresh agent: the arrow inside the pale red volume looked hung there): it
                            // comes down from above, its tip on the part pressed away, as the grammar's PRESS.
                            d.geometry = std::make_shared<ON_LineCurve>(ON_3dPoint(c.x, c.y, lb.m_max.z + 1.1 * h), ON_3dPoint(c.x, c.y, lb.m_max.z + 0.04 * h));
                            d.role = "arrow";
                            step.objects.push_back(std::move(d));
                        }
                }
                // Card 46C: an entrance cut at the foot (nothing gained; every piece taken off stands on the old mass's
                // ground and opens on its outside): the part taken off is drawn as red dashes only (outline "dashed"), so
                // the opening's laid-open faces show through as cut in, and a small red arrow points into it.
                bool entrance = false;
                std::vector<DiagramObject> entranceArrows;
                if (style ? style->entranceOpen : diagramStyle().entranceOpen)
                    if (!pressed && gainedPieces.empty() && !lostPieces.empty() && oldBox.IsValid()) {
                        entrance = true;
                        const double eps = std::max(100 * tol, 1e-3 * whole.Diagonal().Length());
                        for (const auto& g : lostPieces) {
                            const ON_BoundingBox lb = tight(g.get());
                            const bool onGround = lb.m_min.z <= oldBox.m_min.z + eps;
                            // the side it opens on, the way in (south first: the side a diagram usually faces)
                            ON_3dVector in(0, 0, 0);
                            if (lb.m_min.y <= oldBox.m_min.y + eps) in = ON_3dVector(0, 1, 0);
                            else if (lb.m_max.x >= oldBox.m_max.x - eps) in = ON_3dVector(-1, 0, 0);
                            else if (lb.m_min.x <= oldBox.m_min.x + eps) in = ON_3dVector(1, 0, 0);
                            else if (lb.m_max.y >= oldBox.m_max.y - eps) in = ON_3dVector(0, -1, 0);
                            const bool small = lb.Diagonal().Length() < 0.7 * oldBox.Diagonal().Length();
                            if (!onGround || in.IsZero() || !small) {
                                entrance = false;
                                break;
                            }
                            const ON_3dVector e = lb.m_max - lb.m_min;
                            const double depth = std::abs(in.x) * e.x + std::abs(in.y) * e.y, width = std::abs(in.x) * e.y + std::abs(in.y) * e.x;
                            ON_3dPoint face = lb.Center();
                            face.z = lb.m_min.z + 0.3 * e.z;
                            face = face - in * (0.5 * depth);  // the middle of the opening, low (where people walk in)
                            DiagramObject a;
                            a.geometry = std::make_shared<ON_LineCurve>(face - in * std::max(0.9 * depth, 0.6 * width), face + in * (0.35 * depth));
                            a.role = "arrow_red";
                            entranceArrows.push_back(std::move(a));
                        }
                    }
                if (entrance)
                    for (auto& a : entranceArrows) step.objects.push_back(std::move(a));
                // The faces it laid open are this step's (the cut face, the pressed wing's new roof).
                if (tintNew && !pressed && !lostPieces.empty())
                    for (const ON_Brep* x : A)
                        for (auto& f : newFaces(*x, B, whole.Diagonal().Length())) {
                            DiagramObject d;
                            d.geometry = f;
                            d.role = "operated";
                            step.objects.push_back(std::move(d));
                        }
                // What was lost (when that boolean worked), whatever became of the rest.
                for (auto& g : lostPieces) {
                    DiagramObject d;
                    d.geometry = g;
                    d.role = "removed";
                    if (entrance) d.outline = "dashed";  // card 46C
                    step.objects.push_back(std::move(d));
                }
            }
            if (!done)  // not solids, or a boolean failed: the new ones are this step's
                for (const Object* o : now) step.objects.push_back(diagramObjectOf(*o, asStepRole(*o)));
        }
        if (step.objects.empty() && notes) notes->push_back("frame \"" + fr.title + "\": nothing shown");
        steps.push_back(std::move(step));
    }
    return steps;
}

DiagramStoryboardSteps diagramStepsFromStoryboard(const Document& doc, const board::Board& b, const std::vector<int>& only, const DiagramStyle* style)
{
    DiagramStoryboardSteps out;
    std::vector<DiagramFrame> frames;
    const FrameCheckpoints& cps = doc.frameCheckpoints();
    auto at = [&](int f) -> const FrameCheckpoint* {
        const auto it = cps.find(f);
        return it == cps.end() ? nullptr : it->second.get();
    };
    for (int i = 0; i < int(b.frames.size()); ++i) {
        if (!only.empty() && std::find(only.begin(), only.end(), i) == only.end()) continue;
        const board::Frame& f = b.frames[size_t(i)];
        const FrameCheckpoint* after = at(i);
        if (!f.built || !after) {
            out.notes.push_back("frame " + std::to_string(i + 1) + " (" + f.title + ") is " + (f.built ? "built but its model was not kept" : "not built") +
                                ": left out");
            continue;
        }
        // The model before it: the nearest kept checkpoint before (the frame before, or before the first).
        const FrameCheckpoint* before = nullptr;
        for (int k = i - 1; k >= -1 && !before; --k) before = at(k);
        DiagramFrame d;
        d.title = f.title;
        d.caption = f.does;
        d.before = before;
        d.after = after;
        frames.push_back(d);
        out.frames.push_back(i);
    }
    out.steps = diagramStepsFromFrames(frames, doc.absoluteTolerance(), &out.notes, style);
    // Card 42D: a tile keeps its frame's number (frames 2 and 4 drawn alone are 02 and 04, not 01 and 02).
    for (size_t k = 0; k < out.steps.size() && k < out.frames.size(); ++k) out.steps[k].number = out.frames[k] + 1;
    return out;
}

}  // namespace dn
