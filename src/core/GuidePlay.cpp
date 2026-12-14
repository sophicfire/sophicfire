// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Clicks and parts given to a waiting command without a window (core/GuidePlay.h). Moved here from
// tests/test_command_guides.cpp in batch 30A, so the command structure's walk gives them the same way.
#include "core/GuidePlay.h"

#include <algorithm>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/MeshSubDParts.h"
#include "core/PartsByIndex.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"

namespace dn {

Input guideClickAt(const Document& doc, const Prompt& prompt, const ON_3dPoint& p)
{
    double best = 1e300;
    Input in = Input::picked(p);
    auto brepOf = [](const Object& o, ON_Brep& keep) -> const ON_Brep* {
        if (const auto* b = ON_Brep::Cast(o.geometry.get())) return b;
        if (const auto* e = ON_Extrusion::Cast(o.geometry.get()); e && e->BrepForm(&keep)) return &keep;
        return nullptr;
    };
    for (const auto& o : doc.objects()) {
        if (o.hidden) continue;
        if (prompt.subdParts & SubDPickEdges) {
            // A SubD's edge: the nearest edge of its control net.
            const auto* s = ON_SubD::Cast(o.geometry.get());
            if (!s) continue;
            const SubDNet net = subdNet(*s);
            for (const auto& [edgeId, ends] : subdIndex(*s).edges) {
                const ON_Line seg(net.pts[size_t(ends.first)], net.pts[size_t(ends.second)]);
                double t = 0;
                seg.ClosestPointTo(p, &t);
                const ON_3dPoint q = seg.PointAt(std::clamp(t, 0.0, 1.0));
                if (q.DistanceTo(p) < best) best = q.DistanceTo(p), in = Input::pickedEdge(o.id, int(edgeId), q);
            }
        } else if (prompt.pickEdges || prompt.pickFaces || prompt.faceUnderCursor) {
            // Card 39M2d: a prompt taking an edge or a curve (SketchExtrudeAlong's path): a curve object counts too, as a
            // click on it does in the view (before, only the edges were looked at, and the nearest Sketch edge won).
            if (prompt.pickEdges && prompt.pickCurve)
                if (const auto* c = ON_Curve::Cast(o.geometry.get())) {
                    const ON_3dPoint q = c->PointAt(closestParameter(*c, p));
                    if (q.DistanceTo(p) < best) best = q.DistanceTo(p), in = Input::pickedCurve(o.id, q);
                    continue;
                }
            ON_Brep keep;
            const ON_Brep* b = brepOf(o, keep);
            if (!b) continue;
            if (prompt.pickEdges)
                for (int i = 0; i < b->m_E.Count(); ++i) {
                    const ON_Curve* c = b->m_E[i].EdgeCurveOf();
                    if (!c) continue;
                    const double t = closestParameter(*c, p);
                    const double d = c->PointAt(t).DistanceTo(p);
                    if (d < best) best = d, in = Input::pickedEdge(o.id, i, c->PointAt(t));
                }
            else
                for (int i = 0; i < b->m_F.Count(); ++i) {
                    // Near enough for a click: the face's surface sampled on a grid.
                    const ON_Surface* s = b->m_F[i].SurfaceOf();
                    if (!s) continue;
                    const ON_Interval du = s->Domain(0), dv = s->Domain(1);
                    for (int a = 0; a <= 40; ++a)
                        for (int k = 0; k <= 40; ++k) {
                            const ON_3dPoint q = s->PointAt(du.ParameterAt(a / 40.0), dv.ParameterAt(k / 40.0));
                            const double d = q.DistanceTo(p);
                            if (d < best) best = d, in = Input::pickedFace(o.id, i, q);
                        }
                }
        } else if (prompt.pickCurve || prompt.curveUnderCursor) {
            // A curve, a surface's edge or a mesh's edge under the cursor: the object and the point clicked on it.
            auto consider = [&](const ON_3dPoint& q) {
                const double d = q.DistanceTo(p);
                if (d < best) best = d, in = Input::pickedCurve(o.id, q);
            };
            if (const auto* c = ON_Curve::Cast(o.geometry.get())) consider(c->PointAt(closestParameter(*c, p)));
            ON_Brep keep;
            if (const ON_Brep* b = brepOf(o, keep))
                for (int i = 0; i < b->m_E.Count(); ++i)
                    if (const ON_Curve* c = b->m_E[i].EdgeCurveOf()) consider(c->PointAt(closestParameter(*c, p)));
            if (const auto* m = ON_Mesh::Cast(o.geometry.get()))
                for (int f = 0; f < m->m_F.Count(); ++f) {
                    const ON_MeshFace& face = m->m_F[f];
                    const int n = face.IsQuad() ? 4 : 3;
                    for (int k = 0; k < n; ++k) {
                        const ON_Line seg(ON_3dPoint(m->m_V[face.vi[k]]), ON_3dPoint(m->m_V[face.vi[(k + 1) % n]]));
                        double t = 0;
                        seg.ClosestPointTo(p, &t);
                        consider(seg.PointAt(std::clamp(t, 0.0, 1.0)));
                    }
                }
        }
    }
    return in;
}

std::string guideGivePart(Document& doc, CommandRunner& run, ObjectId id, bool many, std::string kind, const std::vector<int>& indices)
{
    if (!kind.empty() && kind.back() == 's') kind.pop_back();
    if (kind == "vertice") kind = "vertex";
    const PartKind k = kind == "face" ? PartKind::Face : kind == "edge" ? PartKind::Edge : PartKind::Vertex;
    if (kind != "face" && kind != "edge" && kind != "vertex") return "parts: no kind (faces, edges or vertices)";
    const Object* o = doc.find(id);
    const bool meshOrSubD = o && hasMeshSubDParts(*o->geometry);
    if (many) {
        if (meshOrSubD) {
            const auto p = selectMeshSubDParts(doc, run.active() ? &run.prompt() : nullptr, id, indices, k, "set");
            if (!p.why.empty()) return "select_parts: " + p.why;
            if (p.input) run.input(*p.input);
            return {};
        }
        if (k == PartKind::Vertex) return "select_parts: vertices are for meshes and SubD";
        const std::string why = selectParts(doc, id, indices, k == PartKind::Face, "set");
        return why.empty() ? std::string() : "select_parts: " + why;
    }
    if (!run.active()) return "a part, but no command waits";
    if (indices.empty()) return "part: no index";
    if (meshOrSubD) {
        const PartGiven g = meshSubDPartInput(doc, run.prompt(), id, k, indices[0]);
        if (!g.why.empty()) return "part: " + g.why;
        if (g.pick) {
            doc.clearSelection();
            doc.selectSubDPart(*g.pick, true);
        } else
            run.input(*g.input);
        return {};
    }
    std::string why;
    const auto in = partInput(doc, run.prompt(), id, k == PartKind::Face ? indices[0] : -1, k == PartKind::Edge ? indices[0] : -1, why);
    if (!in) return "part: " + why;
    run.input(*in);
    return {};
}

}  // namespace dn
