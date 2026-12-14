// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ShortPath, PolylineOnMesh and Catenary (docs/commands/paths_on_surfaces.md).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>

#include "core/Command.h"
#include "core/CrvOnSrf.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/PathsOnSurfaces.h"
#include "core/PointInput.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool isOption(const std::string& typed, const char* option)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(option).rfind(t, 0) == 0;
}

// ---- ShortPath: the shortest curve on a surface between two points on it.

class ShortPathCommand : public Command {
public:
    const char* name() const override { return "ShortPath"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (!m_object) {
            if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
            const Object* o = in.kind == Input::Kind::Face && in.object ? ctx.doc.find(ObjectId(in.object)) : nullptr;
            const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
            if (!b || in.part < 0 || in.part >= b->m_F.Count()) return cont(prompt(), "Click a surface, or a face of a polysurface.");
            m_object = ObjectId(in.object), m_face = in.part;
            m_finder = std::make_unique<ShortPathFinder>(b->m_F[m_face]);
            return cont(prompt());
        }
        const ON_BrepFace* f = face(ctx);
        if (!f) return {Step::State::Cancelled, {}, "The surface is gone."};
        std::optional<ON_3dPoint> p;
        switch (in.kind) {
        case Input::Kind::Text:
            p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            break;
        case Input::Kind::Face:
            if (ObjectId(in.object) != m_object || in.part != m_face) return cont(prompt(), "Click on the chosen surface.");
            p = in.point;
            break;
        case Input::Kind::Point: p = in.point; break;
        case Input::Kind::Enter: return {Step::State::Cancelled, {}, {}};
        default: break;
        }
        if (!p) return cont(prompt(), "Click on the surface.");
        double u = 0, v = 0;
        nearestOnSurface(*f, *p, u, v);
        if (!m_finder->inside(u, v)) return cont(prompt(), "That place is trimmed away; click on the surface.");
        ctx.lastPoint = f->PointAt(u, v);
        if (!m_start) {
            m_start = ON_2dPoint(u, v);
            m_startPoint = *ctx.lastPoint;
            return cont(prompt());
        }
        std::string why;
        auto c = m_finder->solve(*m_start, ON_2dPoint(u, v), ctx.doc.absoluteTolerance(), why);
        if (!c) return cont(prompt(), why);
        const ObjectId id = ctx.doc.add(*c, ctx.doc.currentLayer());
        if (!id) return {Step::State::Cancelled, {}, "The curve came out invalid; nothing was made."};
        ctx.doc.setSelection({id});
        return {Step::State::Done, {}, "Shortest path made, " + lengthText(ctx.doc, lengthOf(*c)) + " long."};
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_start) pv.markers.push_back(m_startPoint);
        const ON_BrepFace* f = face(ctx);
        if (!f || !m_start || !cursor.IsValid()) return pv;
        double u = 0, v = 0;
        nearestOnSurface(*f, cursor, u, v);
        if (!m_finder->inside(u, v)) return pv;
        const auto pts = m_finder->coarse(*m_start, ON_2dPoint(u, v));
        if (pts.size() >= 2) pv.shapes.push_back(pts);
        return pv;
    }

private:
    static double lengthOf(const ON_Curve& c)
    {
        return arcLength(c, c.Domain().Min(), c.Domain().Max());
    }
    const ON_BrepFace* face(const CommandContext& ctx) const
    {
        const Object* o = ctx.doc.find(m_object);
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        return b && m_face < b->m_F.Count() ? &b->m_F[m_face] : nullptr;
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_object) {
            p.text = "Select a surface";
            p.pickFaces = true;
            return p;
        }
        p.text = m_start ? "End of the path on the surface" : "Start of the path on the surface";
        p.hoverFace = std::make_pair(std::uint64_t(m_object), m_face);
        return p;
    }

    ObjectId m_object = 0;
    int m_face = -1;
    std::unique_ptr<ShortPathFinder> m_finder;
    std::optional<ON_2dPoint> m_start;
    ON_3dPoint m_startPoint;
};

// ---- PolylineOnMesh: a polyline on a mesh through clicked points, straight across each face.

class PolylineOnMeshCommand : public Command {
public:
    const char* name() const override { return "PolylineOnMesh"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (lower(args).find("closed") != std::string::npos) m_closed = true;
        const auto sel = ctx.doc.selected();
        if (sel.size() == 1)
            if (const Object* o = ctx.doc.find(sel[0]); o && ON_Mesh::Cast(o->geometry.get())) m_mesh = sel[0];
        if (m_mesh) ctx.doc.clearSelection();
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (!m_mesh) {
            if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select a mesh in a viewport, then press Enter.");
            for (ObjectId id : ctx.doc.selected())
                if (const Object* o = ctx.doc.find(id); o && ON_Mesh::Cast(o->geometry.get())) {
                    m_mesh = id;
                    break;
                }
            if (!m_mesh) return {Step::State::Cancelled, {}, {}};
            ctx.doc.clearSelection();
            return cont(prompt());
        }
        const ON_Mesh* m = mesh(ctx);
        if (!m) return {Step::State::Cancelled, {}, "The mesh is gone."};
        std::optional<ON_3dPoint> p;
        int face = -1;
        switch (in.kind) {
        case Input::Kind::Enter: return make(ctx);
        case Input::Kind::Text:
            if (isOption(in.text, "closed")) {
                m_closed = !m_closed;
                return cont(prompt());
            }
            if (isOption(in.text, "undo")) {
                if (!m_points.empty()) m_points.pop_back(), m_faces.pop_back();
                return cont(prompt());
            }
            p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            break;
        case Input::Kind::Face:
            if (ObjectId(in.object) != m_mesh) return cont(prompt(), "Click on the chosen mesh.");
            p = in.point, face = in.part;
            break;
        case Input::Kind::Point: p = in.point; break;
        default: break;
        }
        if (!p || !p->IsValid()) return cont(prompt(), "Click on the mesh.");
        // On the mesh: the clicked face's point, or the nearest place.
        const MeshNearest n = nearestOnMesh(*m, *p);
        if (face < 0 || face >= m->FaceCount() || n.face == face) face = n.face;
        const ON_3dPoint q = n.face == face ? n.point : *p;
        m_points.push_back(q), m_faces.push_back(face);
        ctx.lastPoint = q;
        return cont(prompt());
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        pv.markers = m_points;
        const ON_Mesh* m = mesh(ctx);
        if (!m || m_points.empty()) return pv;
        PreviewPolyline line = path(*m, false);
        if (cursor.IsValid()) {
            const MeshNearest n = nearestOnMesh(*m, cursor);
            if (n.face >= 0) {
                const auto seg = pathOnMesh(*m, m_points.back(), m_faces.back(), n.point, n.face);
                if (line.empty()) line.push_back(m_points.back());
                line.insert(line.end(), seg.begin() + 1, seg.end());
            }
        }
        if (line.size() >= 2) pv.shapes.push_back(line);
        return pv;
    }

private:
    const ON_Mesh* mesh(const CommandContext& ctx) const
    {
        const Object* o = ctx.doc.find(m_mesh);
        return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
    }
    std::vector<ON_3dPoint> path(const ON_Mesh& m, bool closed) const
    {
        std::vector<ON_3dPoint> out;
        if (m_points.empty()) return out;
        out.push_back(m_points.front());
        const size_t n = m_points.size();
        for (size_t i = 1; i < n + (closed ? 1 : 0); ++i) {
            const size_t a = i - 1, b = i % n;
            const auto seg = pathOnMesh(m, m_points[a], m_faces[a], m_points[b], m_faces[b]);
            for (size_t k = 1; k < seg.size(); ++k)
                if (seg[k].DistanceTo(out.back()) > 1e-12) out.push_back(seg[k]);
        }
        return out;
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_mesh) {
            p.text = "Select a mesh to draw on. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectMeshes;
            return p;
        }
        p.text = m_points.empty() ? "Start of polyline on the mesh"
                                  : m_points.size() < 2 ? "Next point" : "Next point. Press Enter when done";
        p.pickFaces = true;
        p.pickMeshFaces = true;
        p.options = {{"Closed", m_closed ? "Yes" : "No"}};
        if (!m_points.empty()) p.options.push_back({"Undo", {}});
        return p;
    }
    Step make(CommandContext& ctx)
    {
        const ON_Mesh* m = mesh(ctx);
        if (!m || m_points.size() < 2) return {Step::State::Cancelled, {}, m_points.empty() ? "" : "Pick at least two points."};
        const bool closed = m_closed && m_points.size() >= 3;
        std::vector<ON_3dPoint> pts = path(*m, closed);
        if (closed) pts.back() = pts.front();
        ON_3dPointArray arr;
        for (const ON_3dPoint& q : pts) arr.Append(q);
        if (arr.Count() < 2) return {Step::State::Cancelled, {}, "No polyline could be made."};
        const ObjectId id = ctx.doc.add(ON_PolylineCurve(arr), ctx.doc.currentLayer());
        if (!id) return {Step::State::Cancelled, {}, "The polyline came out invalid; nothing was made."};
        ctx.doc.setSelection({id});
        return {Step::State::Done, {}, "Polyline on the mesh made, " + std::to_string(arr.Count()) + " points" + (closed ? ", closed." : ".")};
    }

    ObjectId m_mesh = 0;
    bool m_closed = false;
    std::vector<ON_3dPoint> m_points;
    std::vector<int> m_faces;
};

// ---- Catenary: a chain hanging between two points.

class CatenaryCommand : public Command {
public:
    const char* name() const override { return "Catenary"; }
    // "From Length" (the menu's variant): after the ends, the length is asked for; "Through Point": a point to hang through.
    // Card 39A: "From Parameter": after the ends, the catenary's parameter; "From Apex": the lowest point, then one end
    // (the other mirrored at the same height).
    Step start(CommandContext&, const std::string& args) override
    {
        const std::string a = lower(args);
        m_fromLength = a.find("length") != std::string::npos;
        m_fromParameter = a.find("parameter") != std::string::npos;
        m_fromApex = a.find("apex") != std::string::npos;
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (m_fromApex) return apexInput(ctx, in);
        if (m_askParameter) {
            std::optional<double> k;
            if (in.kind == Input::Kind::Enter) k = defaultParameter();
            else if (in.kind == Input::Kind::Text) k = parseNumber(in.text);
            if (!k) return cont(prompt(), "Type the catenary's parameter (its radius at the lowest point).");
            std::string why;
            const double L = catenaryLengthForParameter(m_ends[0], m_ends[1], m_down, *k, why);
            if (!std::isfinite(L)) return cont(prompt(), why);
            return make(ctx, L);
        }
        if (in.kind == Input::Kind::Text && m_ends.size() == 2 && !m_askLength) {
            if (isOption(in.text, "gravity")) {
                m_world = !m_world;
                m_down = down(ctx);
                return cont(prompt());
            }
            if (isOption(in.text, "length")) {
                m_askLength = true;
                return cont(prompt());
            }
            if (const auto L = parseNumber(in.text)) return make(ctx, *L);
        }
        if (m_askLength) {
            if (in.kind == Input::Kind::Enter) return make(ctx, defaultLength());
            const auto L = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
            if (!L) return cont(prompt(), "Type the chain's length.");
            return make(ctx, *L);
        }
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) {
            p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        } else if (in.kind == Input::Kind::Enter) {
            return {Step::State::Cancelled, {}, {}};
        }
        if (!p) return cont(prompt());
        ctx.lastPoint = *p;
        if (m_ends.size() < 2) {
            if (!m_ends.empty() && p->DistanceTo(m_ends[0]) <= ctx.doc.absoluteTolerance())
                return cont(prompt(), "The end must be somewhere else than the start.");
            m_ends.push_back(*p);
            if (m_ends.size() == 2) m_down = down(ctx), m_askLength = m_fromLength, m_askParameter = m_fromParameter;
            return cont(prompt());
        }
        std::string why;
        const double L = catenaryLengthThrough(m_ends[0], m_ends[1], m_down, *p, why);
        if (!std::isfinite(L)) return cont(prompt(), why);
        return make(ctx, L);
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        pv.markers = m_ends;
        if (m_fromApex) {
            if (m_ends.size() == 1 && cursor.IsValid()) {
                ON_3dPoint other;
                double L = 0;
                std::string why;
                if (catenaryFromApex(m_ends[0], cursor, down(ctx), other, L, why)) {
                    pv.shapes.push_back(catenaryPoints(other, cursor, down(ctx), L, 64));
                    pv.readout = lengthText(ctx.doc, L);
                }
            }
            return pv;
        }
        if (m_ends.size() == 1 && cursor.IsValid()) pv.guides.push_back({m_ends[0], cursor});
        if (m_ends.size() == 2 && !m_askLength && cursor.IsValid()) {
            std::string why;
            const double L = catenaryLengthThrough(m_ends[0], m_ends[1], m_down, cursor, why);
            if (std::isfinite(L)) {
                pv.shapes.push_back(catenaryPoints(m_ends[0], m_ends[1], m_down, L, 64));
                pv.readout = lengthText(ctx.doc, L);
            } else {
                pv.guides.push_back({m_ends[0], m_ends[1]});
            }
        }
        return pv;
    }

private:
    ON_3dVector down(const CommandContext& ctx) const { return m_world ? -ON_3dVector::ZAxis : -ctx.cplane.zaxis; }
    double defaultLength() const { return m_ends.size() == 2 ? 1.2 * m_ends[0].DistanceTo(m_ends[1]) : 0; }
    // The parameter offered: as wide as the ends are apart (a chain sagging about an eighth of the span).
    double defaultParameter() const { return m_ends.size() == 2 ? m_ends[0].DistanceTo(m_ends[1]) : 0; }
    Step apexInput(CommandContext& ctx, const Input& in)
    {
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) {
            if (isOption(in.text, "gravity")) {
                m_world = !m_world;
                return cont(prompt());
            }
            p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        } else if (in.kind == Input::Kind::Enter) {
            return {Step::State::Cancelled, {}, {}};
        }
        if (!p) return cont(prompt());
        ctx.lastPoint = *p;
        if (m_ends.empty()) {
            m_ends.push_back(*p);
            return cont(prompt());
        }
        ON_3dPoint other;
        double L = 0;
        std::string why;
        m_down = down(ctx);
        if (!catenaryFromApex(m_ends[0], *p, m_down, other, L, why)) return cont(prompt(), why);
        const ON_3dPoint apex = m_ends[0];
        m_ends = {other, *p};
        Step s = make(ctx, L);
        if (s.state == Step::State::Continue) m_ends = {apex};
        return s;
    }
    Prompt prompt() const
    {
        Prompt p;
        if (m_fromApex) {
            p.text = m_ends.empty() ? "Lowest point of chain" : "End of chain (the other end mirrored at the same height)";
            p.options = {{"Gravity", m_world ? "WorldZ" : "CPlaneZ"}};
            return p;
        }
        if (m_askParameter) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "%.4g", defaultParameter());
            p.text = std::string("Catenary parameter (its radius at the lowest point) <") + buf + ">";
            return p;
        }
        if (m_ends.empty()) p.text = "Start of chain";
        else if (m_ends.size() == 1) p.text = "End of chain";
        else if (m_askLength) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "%.4g", defaultLength());
            p.text = std::string("Length of the chain <") + buf + ">";
            return p;
        } else {
            p.text = "Point the chain hangs through, or its length";
            p.options = {{"Length", {}}, {"Gravity", m_world ? "WorldZ" : "CPlaneZ"}};
        }
        return p;
    }
    Step make(CommandContext& ctx, double L)
    {
        std::string why;
        auto c = catenary(m_ends[0], m_ends[1], m_down, L, ctx.doc.absoluteTolerance(), why);
        if (!c) {
            m_askLength = false;
            return cont(prompt(), why);
        }
        const ObjectId id = ctx.doc.add(*c, ctx.doc.currentLayer());
        if (!id) return {Step::State::Cancelled, {}, "The chain came out invalid; nothing was made."};
        ctx.doc.setSelection({id});
        return {Step::State::Done, {}, "Catenary made, " + lengthText(ctx.doc, L) + " long."};
    }

    std::vector<ON_3dPoint> m_ends;
    ON_3dVector m_down = -ON_3dVector::ZAxis;
    bool m_world = false;
    bool m_askLength = false;
    bool m_fromLength = false;
    bool m_fromParameter = false, m_askParameter = false;
    bool m_fromApex = false;
};

}  // namespace

}  // namespace dn

DN_COMMAND("ShortPath", dn::ShortPathCommand())
DN_COMMAND("PolylineOnMesh", dn::PolylineOnMeshCommand())
DN_COMMAND("Catenary", dn::CatenaryCommand())
