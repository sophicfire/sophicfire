// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Faces and edges by index (batch 27A, docs/commands/mcp_ai_modeling.md). See PartsByIndex.h.
#include "core/PartsByIndex.h"

#include <algorithm>
#include <cmath>

#include "core/CurveMath.h"
#include "core/MergeFaces.h"
#include "core/ObjectInfo.h"
#include "core/SurfaceTools.h"

namespace dn {

const char* const kPartsIndexNote =
    "Names (list_faces' name / long_name) last across edits; indices are this object's own and change after an edit.";

namespace {

std::string kindOf(const Object& o)
{
    std::string kind = o.geometry->ClassId()->ClassName();
    if (kind.rfind("ON_", 0) == 0) kind.erase(0, 3);
    return kind;
}

std::string word(bool faces) { return faces ? "face" : "edge"; }

const ON_Brep* brepFor(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

}  // namespace

std::string checkParts(const Document& doc, ObjectId id, const std::vector<int>& indices, bool faces)
{
    const Object* o = doc.find(id);
    if (!o) return "No object with id " + std::to_string(id) + " (get_scene lists them).";
    const ON_Brep* b = ON_Brep::Cast(o->geometry.get());
    if (!b)
        return "Object " + std::to_string(id) + " is a " + kindOf(*o) +
               ": faces and edges by index are for polysurfaces (Brep; list_faces says which objects have them).";
    if (!doc.isVisible(*o)) return "Object " + std::to_string(id) + " is hidden: Show it first.";
    if (indices.empty()) return "Give at least one " + word(faces) + " index.";
    const int count = faces ? b->m_F.Count() : b->m_E.Count();
    std::vector<int> bad;
    for (int i : indices)
        if (i < 0 || i >= count) bad.push_back(i);
    if (bad.empty()) return {};
    std::string list;
    for (int i : bad) list += (list.empty() ? "" : ", ") + std::to_string(i);
    return "Object " + std::to_string(id) + " has no " + word(faces) + (bad.size() > 1 ? "s " : " ") + list + ": it has " +
           std::to_string(count) + " " + word(faces) + "s" +
           (count > 0 ? " (0-" + std::to_string(count - 1) + ")" : std::string()) + ". Nothing was changed. " +
           (faces ? "Indices may have changed after an edit: list_faces again."
                  : "Indices may have changed after an edit: list_edges again.");
}

std::string selectParts(Document& doc, ObjectId id, const std::vector<int>& indices, bool faces, const std::string& mode)
{
    if (mode != "set" && mode != "add" && mode != "remove") return "mode is set, add or remove (not '" + mode + "').";
    if (std::string why = checkParts(doc, id, indices, faces); !why.empty()) return why;
    auto mine = faces ? doc.faceParts() : doc.edgeParts();
    auto other = faces ? doc.edgeParts() : doc.faceParts();
    if (mode == "set") mine.clear();
    for (int i : indices) {
        const auto key = std::make_pair(id, i);
        const auto it = std::find(mine.begin(), mine.end(), key);
        if (mode == "remove") {
            if (it != mine.end()) mine.erase(it);
        } else if (it == mine.end()) {
            mine.push_back(key);
        }
    }
    if (mode != "remove") other.clear();  // faces or edges, one kind at a time (as Ctrl+Shift clicks)
    doc.clearSelection();                 // picked on their own: the objects' selection gives way
    doc.setFaceParts(faces ? mine : other);
    doc.setEdgeParts(faces ? other : mine);
    return {};
}

ON_3dPoint facePartPoint(const ON_Brep& b, int face) { return faceMiddlePoint(b, face); }

ON_3dPoint pointOnFace(const ON_Brep& b, int face, const ON_3dPoint& p)
{
    if (face < 0 || face >= b.m_F.Count() || !b.m_F[face].SurfaceOf()) return ON_3dPoint::UnsetPoint;
    double u = 0, v = 0;
    nearestOnSurface(*b.m_F[face].SurfaceOf(), p, u, v);
    return b.m_F[face].SurfaceOf()->PointAt(u, v);
}

ON_3dPoint edgePartPoint(const ON_Brep& b, int edge)
{
    if (edge < 0 || edge >= b.m_E.Count()) return ON_3dPoint::UnsetPoint;
    const ON_BrepEdge& e = b.m_E[edge];
    return e.PointAt(e.Domain().Mid());
}

std::optional<Input> partInput(const Document& doc, const Prompt& prompt, ObjectId id, int face, int edge, std::string& why)
{
    if ((face >= 0) == (edge >= 0)) {
        why = "part needs the object's id and either \"face\" or \"edge\" (an index from list_faces / list_edges).";
        return std::nullopt;
    }
    const bool faces = face >= 0;
    why = checkParts(doc, id, {faces ? face : edge}, faces);
    if (!why.empty()) return std::nullopt;
    const ON_Brep& b = *brepFor(doc, id);
    const std::string asked = prompt.text.empty() ? std::string() : " (its prompt: '" + prompt.text + "')";
    if (faces) {
        if (prompt.pickMeshFaces) {
            why = "The command asks for a mesh face" + asked + ": part= gives polysurface faces; click the mesh face instead.";
            return std::nullopt;
        }
        if (prompt.pickFaces || prompt.faceUnderCursor) return Input::pickedFace(id, face, facePartPoint(b, face));
    } else {
        if (prompt.pickMeshEdges || prompt.pickMeshVertices) {
            why = "The command asks for a mesh edge" + asked + ": part= gives polysurface edges; click the mesh edge instead.";
            return std::nullopt;
        }
        if (prompt.pickEdges || prompt.curveUnderCursor) return Input::pickedEdge(id, edge, edgePartPoint(b, edge));
    }
    why = "The command is not asking for " + std::string(faces ? "a face" : "an edge") + " now" + asked +
          ". Nothing was given to it.";
    return std::nullopt;
}

ON_3dPoint curvePointFor(const ON_Curve& c, const std::string& end)
{
    if (end == "start") return c.PointAtStart();
    if (end == "end") return c.PointAtEnd();
    return c.PointAt(middleParameter(c));
}

ObjectGiven objectInput(const Document& doc, const Prompt& prompt, ObjectId id, const std::string& end)
{
    ObjectGiven g;
    const Object* o = doc.find(id);
    if (!o) {
        g.why = "No object with id " + std::to_string(id) + " (get_scene lists them).";
        return g;
    }
    if (!doc.isVisible(*o)) {
        g.why = "Object " + std::to_string(id) + " is hidden: Show it first.";
        return g;
    }
    if (end != "" && end != "start" && end != "end") {
        g.why = "end is \"start\" or \"end\" (the curve's end the command should take as the one clicked near), not '" + end + "'.";
        return g;
    }
    const auto* curve = ON_Curve::Cast(o->geometry.get());
    const std::string kind = kindOf(*o);
    const std::string asked = prompt.text.empty() ? std::string() : " (its prompt: '" + prompt.text + "')";
    if (!end.empty() && !curve) {
        g.why = "Object " + std::to_string(id) + " is a " + kind + ": \"end\" is for curves. Nothing was given to the command.";
        return g;
    }
    if (prompt.pickMeshFaces || prompt.pickMeshEdges || prompt.pickMeshVertices || prompt.subdParts) {
        g.why = "The command asks for a part of a mesh or SubD" + asked + ", not a whole object: click the part instead.";
        return g;
    }
    if (prompt.pickCurve && curve) {
        g.input = Input::pickedCurve(id, curvePointFor(*curve, end));
        g.input->part = Input::kWholeObject;  // card 58G: by id, not a click at a point
        return g;
    }
    if (prompt.curveUnderCursor && curve) {
        g.input = Input::pickedEdge(id, -1, curvePointFor(*curve, end));
        return g;
    }
    if (prompt.selectObjects) {
        if (!selectKindAllows(prompt.selectKinds, *o->geometry)) {
            g.why = "The command does not take a " + kind + " here" + asked + ". Nothing was selected.";
            return g;
        }
        if (!doc.isSelectable(*o)) {
            g.why = "Object " + std::to_string(id) + " cannot be selected (locked, or on a locked layer).";
            return g;
        }
        g.select = true;
        if (!end.empty()) g.note = "\"end\" does not matter here: the object is only selected.";
        return g;
    }
    if (const auto* b = ON_Brep::Cast(o->geometry.get()); b && (prompt.pickFaces || prompt.faceUnderCursor)) {
        if (b->m_F.Count() == 1) {
            g.input = Input::pickedFace(id, 0, facePartPoint(*b, 0));
            return g;
        }
        g.why = "The command asks for a face" + asked + " and object " + std::to_string(id) + " has " + std::to_string(b->m_F.Count()) +
                " faces: give one with part={\"id\": " + std::to_string(id) + ", \"face\": i} (list_faces gives the indices).";
        return g;
    }
    if (prompt.pickEdges) {
        g.why = "The command asks for an edge" + asked + ": give one with part={\"id\": …, \"edge\": i} (list_edges gives the indices).";
        return g;
    }
    if (prompt.pickCurve || prompt.curveUnderCursor) {
        g.why = "The command asks for a curve" + asked + " and object " + std::to_string(id) + " is a " + kind + ". Nothing was given to it.";
        return g;
    }
    g.why = "The command is not asking for an object now" + asked +
            ": give it what it asks for (text, click or key), or select objects before a command that works on the selection.";
    return g;
}

std::vector<ON_3dVector> solidFaceNormalsAt(const Document& doc, const ON_3dPoint& p, double tol)
{
    std::vector<ON_3dVector> out;
    for (const Object& o : doc.objects()) {
        const auto* b = ON_Brep::Cast(o.geometry.get());
        if (!b || !doc.isVisible(o)) continue;
        const int solid = b->IsSolid();
        if (!solid) continue;
        ON_BoundingBox box = b->BoundingBox();
        box.m_min -= ON_3dVector(tol, tol, tol);
        box.m_max += ON_3dVector(tol, tol, tol);
        if (!box.IsPointIn(p)) continue;
        for (int i = 0; i < b->m_F.Count(); ++i) {
            const ON_BrepFace& f = b->m_F[i];
            double u = 0, v = 0;
            const ON_Surface* srf = f.SurfaceOf();
            if (!srf || nearestOnSurface(*srf, p, u, v) > tol) continue;
            ON_3dVector n = f.NormalAt(u, v);
            if (f.m_bRev) n.Reverse();
            if (solid == 2) n.Reverse();  // a solid facing in
            if (n.Unitize()) out.push_back(n);
        }
    }
    return out;
}

FaceDragApplied pushFaces(Document& doc, ObjectId id, const std::vector<int>& faces, double distance, PushBoolean boolean)
{
    FaceDragApplied a;
    if (std::string why = checkParts(doc, id, faces, true); !why.empty()) {
        a.why = why;
        return a;
    }
    if (!std::isfinite(distance) || std::abs(distance) <= doc.absoluteTolerance()) {
        a.why = "distance is 0: nothing to push (positive pushes out along the faces' outward normals, negative in).";
        return a;
    }
    const auto pickedFaces = doc.faceParts();
    const auto pickedEdges = doc.edgeParts();
    std::vector<std::pair<ObjectId, int>> parts;
    for (int f : faces)
        if (std::find(parts.begin(), parts.end(), std::make_pair(id, f)) == parts.end()) parts.emplace_back(id, f);
    doc.setFaceParts(parts);
    const PushBoolean was = pushBoolean();
    setPushBoolean(boolean);
    FaceDrag d;
    d.kind = FaceDrag::Kind::Push;
    d.distance = distance;
    const auto facesOf = [&doc](ObjectId oid) {
        const Object* o = doc.find(oid);
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        return b ? b->m_F.Count() : 0;
    };
    const int facesBefore = facesOf(id);
    // One undo step for the push and the faces merged after it.
    doc.beginUndo("Drag faces");
    doc.holdUndo(true);
    a = applyFaceDrag(doc, d);
    // Batch 31C (docs/commands/ai_native_plan_check.md): a stretch leaves the side faces split where the pushed faces
    // were (a box 9 -> 15 faces); faces lying in one plane are merged again, and the pushed faces found again in the
    // merged solid (by a point on each and its plane).
    if (a.changed && facesOf(id) > facesBefore)
        if (const Object* o = doc.find(id))
            if (const auto* b = ON_Brep::Cast(o->geometry.get())) {
                MergeFacesResult m = mergeCoplanarFaces(*b, doc.absoluteTolerance());
                if (m.brep && m.merged > 0 && m.brep->IsValid()) {
                    struct Where {
                        ON_3dPoint p;
                        ON_3dVector n;
                    };
                    std::vector<Where> pushed;
                    for (const auto& [oid, f] : doc.faceParts())
                        if (oid == id && f >= 0 && f < b->m_F.Count()) {
                            ON_Plane pl;
                            if (!b->m_F[f].IsPlanar(&pl, doc.absoluteTolerance())) continue;
                            ON_3dVector n = pl.Normal();
                            if (b->m_F[f].m_bRev) n = -n;
                            pushed.push_back({faceMiddlePoint(*b, f), n});
                        }
                    const ON_Brep& r = *m.brep;
                    doc.replace(id, r);
                    std::vector<std::pair<ObjectId, int>> again;
                    for (const Where& w : pushed)
                        for (int f = 0; f < r.m_F.Count(); ++f) {
                            ON_Plane pl;
                            if (!r.m_F[f].IsPlanar(&pl, doc.absoluteTolerance())) continue;
                            ON_3dVector n = pl.Normal();
                            if (r.m_F[f].m_bRev) n = -n;
                            ON_BoundingBox box = r.m_F[f].BoundingBox();
                            box.m_min -= ON_3dVector(1, 1, 1) * doc.absoluteTolerance();
                            box.m_max += ON_3dVector(1, 1, 1) * doc.absoluteTolerance();
                            if (n * w.n > 0.999 && std::abs(pl.DistanceTo(w.p)) < 10 * doc.absoluteTolerance() && box.IsPointIn(w.p)) {
                                if (std::find(again.begin(), again.end(), std::make_pair(id, f)) == again.end()) again.emplace_back(id, f);
                                break;
                            }
                        }
                    doc.setFaceParts(again);
                }
            }
    doc.holdUndo(false);
    doc.endUndo();
    setPushBoolean(was);  // the user's own choice (the status bar's Face button's menu) stays
    if (!a.changed) {
        doc.setFaceParts(pickedFaces);  // nothing done: the picks as they were
        doc.setEdgeParts(pickedEdges);
    } else {
        doc.setEdgeParts({});
    }
    return a;
}

}  // namespace dn
