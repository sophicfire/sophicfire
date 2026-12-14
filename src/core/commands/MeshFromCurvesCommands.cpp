// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshFromCurvesCommands.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/MeshFromCurves.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}
std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}
std::string count(long n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::vector<ObjectId> selectedOf(const Document& doc, unsigned kinds)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id))
            if (o->geometry && selectKindAllows(kinds, *o->geometry)) ids.push_back(id);
    return ids;
}

const ON_Mesh* meshOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
}

// A curve's corners when it is a polyline (lines and polylines, a polycurve of lines, a degree-1 NURBS curve).
bool polylineOf(const ON_Curve& c, std::vector<ON_3dPoint>& out)
{
    ON_SimpleArray<ON_3dPoint> pts;
    if (c.IsPolyline(&pts) < 2) return false;
    out.assign(pts.Array(), pts.Array() + pts.Count());
    return true;
}

}  // namespace

double& MeshFromCurvesCommand::rememberedMaxEdge()
{
    static double d = 0;
    return d;
}

const char* MeshFromCurvesCommand::name() const
{
    switch (m_kind) {
    case Kind::Polyline: return "MeshPolyline";
    case Kind::Lines: return "MeshFromLines";
    case Kind::Points: return "MeshFromPoints";
    case Kind::Append: return "AppendToMesh";
    }
    return "";
}

Prompt MeshFromCurvesCommand::prompt() const
{
    Prompt p;
    if (m_askMaxEdge) {
        p.text = "Longest edge to keep (0: no limit) <" + number(rememberedMaxEdge()) + ">";
        return p;
    }
    p.selectObjects = true;
    switch (m_kind) {
    case Kind::Polyline:
        p.text = "Select closed polylines (outlines and the holes inside them). Press Enter when done";
        p.selectKinds = SelectCurves;
        break;
    case Kind::Lines:
        p.text = "Select lines. Press Enter when done";
        p.selectKinds = SelectCurves;
        break;
    case Kind::Points:
        p.text = "Select points or point clouds. Press Enter when done";
        p.selectKinds = SelectPoints;
        p.options = {{"MaxEdgeLength", number(rememberedMaxEdge())}};
        break;
    case Kind::Append:
        p.text = m_target ? "Select meshes to append. Press Enter when done" : "Select the mesh to append to. Press Enter when done";
        p.selectKinds = SelectMeshes;
        break;
    }
    return p;
}

Step MeshFromCurvesCommand::start(CommandContext& ctx, const std::string&)
{
    if (m_kind == Kind::Append) {
        const auto meshes = selectedOf(ctx.doc, SelectMeshes);
        if (meshes.size() == 1) {
            m_target = meshes[0];
            ctx.doc.clearSelection();
        } else if (!meshes.empty()) {
            ctx.doc.clearSelection();
        }
        return cont();
    }
    const unsigned kinds = m_kind == Kind::Points ? SelectPoints : SelectCurves;
    if (!selectedOf(ctx.doc, kinds).empty()) return run(ctx);
    return cont();
}

Step MeshFromCurvesCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_askMaxEdge) {
        if (in.kind == Input::Kind::Enter) {
            m_askMaxEdge = false;
            return cont();
        }
        if (in.kind == Input::Kind::Text)
            if (const auto v = parseNumber(in.text)) {
                if (*v < 0) return cont("The length cannot be negative.");
                rememberedMaxEdge() = *v;
                m_askMaxEdge = false;
                return cont();
            }
        return cont("Type a length.");
    }
    if (in.kind == Input::Kind::Text) {
        if (m_kind == Kind::Points && isOption(in.text, "MaxEdgeLength")) {
            m_askMaxEdge = true;
            return cont();
        }
        return cont("Unknown input: \"" + in.text + "\"");
    }
    if (in.kind != Input::Kind::Enter) return cont();
    if (m_kind == Kind::Append) {
        if (!m_target) {
            const auto meshes = selectedOf(ctx.doc, SelectMeshes);
            if (meshes.empty()) return {Step::State::Cancelled, {}, {}};
            if (meshes.size() > 1) return cont("Select one mesh: the one the others go into.");
            m_target = meshes[0];
            ctx.doc.clearSelection();
            return cont();
        }
        return append(ctx);
    }
    return run(ctx);
}

Step MeshFromCurvesCommand::run(CommandContext& ctx)
{
    const double tol = ctx.doc.absoluteTolerance();
    const unsigned kinds = m_kind == Kind::Points ? SelectPoints : SelectCurves;
    const std::vector<ObjectId> ids = selectedOf(ctx.doc, kinds);
    if (ids.empty()) return {Step::State::Cancelled, {}, m_kind == Kind::Points ? "No points selected." : "No curves selected."};
    std::vector<ON_Mesh> made;
    std::string msg;
    if (m_kind == Kind::Polyline) {
        std::vector<std::vector<ON_3dPoint>> loops;
        int notClosed = 0, notPolyline = 0;
        for (ObjectId id : ids) {
            const auto* c = ON_Curve::Cast(ctx.doc.find(id)->geometry.get());
            std::vector<ON_3dPoint> pts;
            if (!polylineOf(*c, pts)) {
                ++notPolyline;
                continue;
            }
            if (!c->IsClosed() && pts.front().DistanceTo(pts.back()) > tol) {
                ++notClosed;
                continue;
            }
            loops.push_back(std::move(pts));
        }
        int skipped = 0;
        made = meshPolylines(loops, ctx.cplane.zaxis, tol, &skipped);
        long faces = 0;
        for (const ON_Mesh& m : made) faces += m.m_F.Count();
        if (!made.empty()) msg = count(long(made.size()), "mesh", "meshes") + " made, " + count(faces, "face", "faces") + ".";
        std::string left;
        if (notPolyline) left += " " + count(notPolyline, "curve is", "curves are") + " not a polyline.";
        if (notClosed) left += " " + count(notClosed, "polyline is", "polylines are") + " not closed.";
        if (skipped) left += " " + count(skipped, "polyline has", "polylines have") + " no area to fill.";
        if (made.empty()) return {Step::State::Cancelled, {}, "No mesh made." + left};
        msg += left;
    } else if (m_kind == Kind::Lines) {
        std::vector<ON_Line> lines;
        int notLines = 0;
        for (ObjectId id : ids) {
            const auto* c = ON_Curve::Cast(ctx.doc.find(id)->geometry.get());
            std::vector<ON_3dPoint> pts;
            if (!polylineOf(*c, pts)) {
                ++notLines;
                continue;
            }
            for (size_t k = 1; k < pts.size(); ++k)
                if (pts[k - 1].DistanceTo(pts[k]) > tol) lines.emplace_back(pts[k - 1], pts[k]);
        }
        const LinesMesh r = meshFromLines(lines, ctx.cplane.zaxis, tol);
        std::string left;
        if (r.unused) left += " " + count(r.unused, "line was", "lines were") + " not used: they close no triangle or quad.";
        if (notLines) left += " " + count(notLines, "curve is", "curves are") + " not made of lines.";
        if (!r.mesh.m_F.Count()) return {Step::State::Cancelled, {}, "No mesh made: the lines close no triangle or quad." + left};
        made.push_back(r.mesh);
        msg = "Mesh made: " + count(r.quads, "quad", "quads") + ", " + count(r.triangles, "triangle", "triangles") + "." + left;
    } else {
        std::vector<ON_3dPoint> pts;
        for (ObjectId id : ids) {
            const ON_Geometry* g = ctx.doc.find(id)->geometry.get();
            if (const auto* p = ON_Point::Cast(g)) pts.push_back(p->point);
            else if (const auto* pc = ON_PointCloud::Cast(g))
                for (int k = 0; k < pc->m_P.Count(); ++k) pts.push_back(pc->m_P[k]);
        }
        const PointsMesh r = meshFromPoints(pts, ctx.cplane, rememberedMaxEdge(), tol);
        if (!r.mesh.m_F.Count())
            return {Step::State::Cancelled, {},
                    r.tooLong ? "No mesh made: every triangle has an edge longer than MaxEdgeLength."
                              : "No mesh made: the points need at least three not in one line (seen from the construction plane)."};
        made.push_back(r.mesh);
        msg = "Mesh made from " + count(r.mesh.m_V.Count(), "point", "points") + ": " + count(r.mesh.m_F.Count(), "face", "faces") + ".";
        if (r.duplicates) msg += " " + count(r.duplicates, "point was", "points were") + " at the place of another and used once.";
        if (r.tooLong) msg += " " + count(r.tooLong, "triangle", "triangles") + " with an edge longer than MaxEdgeLength left out.";
    }
    ctx.doc.clearSelection();
    for (const ON_Mesh& m : made) ctx.doc.select(ctx.doc.add(m));
    return {Step::State::Done, {}, msg};
}

Step MeshFromCurvesCommand::append(CommandContext& ctx)
{
    const ON_Mesh* target = meshOf(ctx.doc, m_target);
    if (!target) return {Step::State::Cancelled, {}, "The mesh is gone."};
    std::vector<ObjectId> others;
    for (ObjectId id : selectedOf(ctx.doc, SelectMeshes))
        if (id != m_target) others.push_back(id);
    if (others.empty()) return {Step::State::Cancelled, {}, "No meshes to append."};
    ON_Mesh all(*target);
    for (ObjectId id : others) all.Append(*meshOf(ctx.doc, id));
    all.DestroyRuntimeCache(true);
    ctx.doc.replace(m_target, all);
    for (ObjectId id : others) ctx.doc.remove(id);
    ctx.doc.clearSelection();
    ctx.doc.select(m_target);
    return {Step::State::Done, {},
            count(long(others.size()), "mesh", "meshes") + " appended: one mesh of " + count(all.m_V.Count(), "vertex", "vertices") +
                " and " + count(all.m_F.Count(), "face", "faces") + "."};
}

}  // namespace dn

DN_COMMAND("MeshPolyline", dn::MeshFromCurvesCommand(dn::MeshFromCurvesCommand::Kind::Polyline))
DN_COMMAND("MeshFromLines", dn::MeshFromCurvesCommand(dn::MeshFromCurvesCommand::Kind::Lines))
DN_COMMAND("MeshFromPoints", dn::MeshFromCurvesCommand(dn::MeshFromCurvesCommand::Kind::Points))
DN_COMMAND("AppendToMesh", dn::MeshFromCurvesCommand(dn::MeshFromCurvesCommand::Kind::Append))
