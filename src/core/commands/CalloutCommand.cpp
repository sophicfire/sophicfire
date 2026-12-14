// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Callout (card 39I, docs/commands/callout.md): a note label in the scene, DNURBS's own command. A click gives the point
// it points at and its default scope (the face clicked); Scope picks edges, vertices, the whole object, or a region: an
// exact sphere, a box made as a cage of control points (CageEdit's, core/Cage.h), a prism over a polygon, or a closed
// object's shape. Then its text; Enter makes it (one undo step), Escape gives it up. The callout is not an object.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>

#include "core/Callouts.h"
#include "core/Command.h"
#include "core/Hole.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

std::optional<double> numberOf(const std::string& text)
{
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end != 0 || !std::isfinite(v)) return std::nullopt;
    return v;
}

enum class Scope { Face, Edge, Vertex, Object, Sphere, Box, Prism, FromObject };
const char* scopeName(Scope s)
{
    switch (s) {
    case Scope::Edge: return "Edge";
    case Scope::Vertex: return "Vertex";
    case Scope::Object: return "Object";
    case Scope::Sphere: return "Sphere";
    case Scope::Box: return "Box";
    case Scope::Prism: return "Prism";
    case Scope::FromObject: return "FromObject";
    case Scope::Face: break;
    }
    return "Face";
}
const Scope kScopes[] = {Scope::Face, Scope::Edge, Scope::Vertex, Scope::Object, Scope::Sphere, Scope::Box, Scope::Prism, Scope::FromObject};

// Remembered while the program runs.
Scope& lastScope()
{
    static Scope s = Scope::Face;
    return s;
}
int* boxPoints()
{
    static int p[3] = {2, 2, 2};
    return p;
}
int& boxDegree()
{
    static int d = 1;
    return d;
}
bool& alignToFace()
{
    static bool a = false;
    return a;
}

const char* kindWord(CalloutKind k) { return k == CalloutKind::Keep ? "Keep" : k == CalloutKind::Ask ? "Ask" : "Change"; }

PreviewPolyline circleAt(const ON_Plane& plane, double r)
{
    PreviewPolyline pl;
    for (int i = 0; i <= 64; ++i) pl.push_back(plane.PointAt(r * std::cos(2 * ON_PI * i / 64), r * std::sin(2 * ON_PI * i / 64)));
    return pl;
}

class CalloutCommand : public Command {
public:
    const char* name() const override { return "Callout"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_scope = lastScope();
        if (!args.empty())
            for (size_t at = 0; at < args.size();) {
                size_t end = args.find(' ', at);
                if (end == std::string::npos) end = args.size();
                takeOption(args.substr(at, end - at));
                at = end + 1;
            }
        return cont(ctx);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, "Callout given up."};
        if (m_stage == Stage::Text) {
            if (in.kind == Input::Kind::Enter) return finish(ctx, "");
            // Card 39I2: the kind can still change here (the prompt's Kind option, the Callouts panel's kind buttons):
            // "Kind" alone or "Kind=Keep" exactly; any other text is the callout's.
            if (in.kind == Input::Kind::Text && (in.text == "Kind" || lower(in.text).rfind("kind=", 0) == 0) && takeOption(in.text)) return cont(ctx);
            if (in.kind == Input::Kind::Text) return finish(ctx, in.text);
            return cont(ctx, "Type the callout's text, or press Enter for none.");
        }
        if (in.kind == Input::Kind::Text) {
            if (takeOption(in.text)) return cont(ctx);
            const std::string t = lower(in.text);
            if (m_stage == Stage::SphereRadius || m_stage == Stage::BoxHeight || m_stage == Stage::PrismHeight) {
                const auto v = numberOf(in.text);
                if (!v || *v == 0 || (m_stage == Stage::SphereRadius && *v < 0)) return cont(ctx, "Type a number (not 0).");
                if (m_stage == Stage::SphereRadius) return sphereDone(ctx, *v);
                return heightDone(ctx, *v);
            }
            if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return point(ctx, *p, 0, -1, false);
            return cont(ctx, "Click where the callout points, or type a point.");
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_stage == Stage::MoreParts) return toText(ctx);
            if (m_stage == Stage::PrismPoints) {
                if (m_outline.size() < 3) return cont(ctx, "A prism needs at least 3 points round its outline.");
                m_stage = Stage::PrismHeight;
                return cont(ctx);
            }
            if (m_stage == Stage::Pick) return {Step::State::Cancelled, {}, {}};
            return cont(ctx);
        }
        m_vertexGiven = false;
        if (in.kind == Input::Kind::Face || in.kind == Input::Kind::Edge || in.kind == Input::Kind::Curve)
            return point(ctx, in.point, in.object, in.part, in.kind == Input::Kind::Edge || in.kind == Input::Kind::Curve);
        // Card CALL-SUBD: a mesh's or a SubD's vertex given by index (MCP send_input part={"id", "vertex"}): its point,
        // with the object and the vertex (a mesh's topology vertex, a SubD vertex's id).
        if (in.kind == Input::Kind::Point && in.point.IsValid() && in.object && in.part >= 0) {
            m_vertexGiven = true;
            return point(ctx, in.point, in.object, in.part, false);
        }
        if (in.kind == Input::Kind::Point && in.point.IsValid()) return point(ctx, in.point, 0, -1, false);
        return cont(ctx);
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        // Card CALL-SUBD: the parts taken so far (a polysurface's, a SubD's or a mesh's) outlined in the kind's colour.
        if (m_stage == Stage::MoreParts && m_object) {
            PreviewMarks marks;
            marks.color = m_kind == CalloutKind::Keep ? ON_Color(19, 160, 122) : m_kind == CalloutKind::Ask ? ON_Color(122, 92, 250) : ON_Color(242, 107, 29);
            marks.width = 3.0f;
            const CalloutScope kind = partScope();
            for (const CalloutPart& part : m_parts) {
                CalloutPartShape shape;
                calloutPartShape(ctx.doc, m_object, kind, part.index, shape);
                for (const auto& l : shape.lines) {
                    ON_Polyline pl;
                    for (const auto& q : l) pl.Append(q);
                    if (pl.Count() >= 2) marks.curves.push_back(std::make_shared<ON_PolylineCurve>(pl));
                }
                for (const auto& d : shape.dots) marks.dots.push_back(d);
            }
            if (!marks.curves.empty() || !marks.dots.empty()) pv.marks.push_back(std::move(marks));
        }
        if (!cursor.IsValid()) return pv;
        if (m_stage != Stage::Pick) pv.markers.push_back(m_anchor);
        switch (m_stage) {
        case Stage::SphereRadius: {
            const double r = m_anchor.DistanceTo(cursor);
            ON_Plane p = ctx.cplane;
            p.origin = m_anchor;
            p.UpdateEquation();
            pv.shapes.push_back(circleAt(p, r));
            pv.guides.push_back({m_anchor, cursor});
            pv.readout = "radius " + lengthText(ctx.doc, r);
            break;
        }
        case Stage::BoxCorner2: {
            double u0, v0, u1, v1;
            m_plane.ClosestPointTo(m_anchor, &u0, &v0);
            m_plane.ClosestPointTo(cursor, &u1, &v1);
            pv.shapes.push_back({m_plane.PointAt(u0, v0), m_plane.PointAt(u1, v0), m_plane.PointAt(u1, v1), m_plane.PointAt(u0, v1), m_plane.PointAt(u0, v0)});
            pv.readout = lengthText(ctx.doc, std::abs(u1 - u0)) + " x " + lengthText(ctx.doc, std::abs(v1 - v0));
            break;
        }
        case Stage::PrismPoints: {
            PreviewPolyline pl = m_outline;
            pl.push_back(m_plane.ClosestPointTo(cursor));
            if (!m_outline.empty()) pl.push_back(m_outline.front());
            pv.shapes.push_back(pl);
            for (const auto& q : m_outline) pv.markers.push_back(q);
            break;
        }
        case Stage::BoxHeight:
        case Stage::PrismHeight: {
            const double h = heightAt(cursor);
            const CalloutRegion r = regionFor(h);
            if (const auto* pts = r.points()) {
                if (r.shape == CalloutRegion::Shape::Cage)
                    for (const auto& [a, b] : cageLatticeLines(r)) pv.shapes.push_back({(*pts)[size_t(a)], (*pts)[size_t(b)]});
                else
                    for (const auto& [a, b] : polyhedronEdges(r.poly)) pv.shapes.push_back({(*pts)[size_t(a)], (*pts)[size_t(b)]});
            }
            pv.readout = "height " + lengthText(ctx.doc, h);
            break;
        }
        default: break;
        }
        return pv;
    }

private:
    enum class Stage { Pick, MoreParts, SphereRadius, BoxCorner2, BoxHeight, PrismPoints, PrismHeight, Text };

    Step cont(const CommandContext& ctx, std::string msg = {}) const { return {Step::State::Continue, prompt(ctx), std::move(msg)}; }

    Prompt prompt(const CommandContext&) const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Pick:
            switch (m_scope) {
            case Scope::Face: p.text = "Click the face the callout is about"; break;
            case Scope::Edge: p.text = "Click the edge the callout is about"; break;
            case Scope::Vertex: p.text = "Click near the corner the callout is about"; break;
            case Scope::Object: p.text = "Click the object the callout is about"; break;
            case Scope::Sphere: p.text = "Centre of the sphere"; break;
            case Scope::Box: p.text = alignToFace() ? "First corner of the box, on a face (its plane)" : "First corner of the box, on the construction plane"; break;
            case Scope::Prism: p.text = alignToFace() ? "First point of the outline, on a face (its plane)" : "First point of the outline, on the construction plane"; break;
            case Scope::FromObject: p.text = "Click a closed object: the region takes its shape"; break;
            }
            break;
        case Stage::MoreParts: p.text = "More parts (Shift+click adds, Ctrl+click takes away). Press Enter for the text"; break;
        case Stage::SphereRadius: p.text = "Radius of the sphere"; break;
        case Stage::BoxCorner2: p.text = "Other corner of the box's base"; break;
        case Stage::BoxHeight:
        case Stage::PrismHeight: p.text = "Height"; break;
        case Stage::PrismPoints: p.text = "Next point of the outline. Press Enter when done"; break;
        case Stage::Text:
            p.text = "Callout text (Enter: none)";
            p.options = {{"Kind", kindWord(m_kind)}};  // card 39I2: still changeable (panel, prompt)
            return p;
        }
        p.options = {{"Kind", kindWord(m_kind)}};
        if (m_stage == Stage::Pick) {
            p.options.push_back({"Scope", scopeName(m_scope)});
            if (m_scope == Scope::Box) {
                p.options.push_back({"Points", std::to_string(boxPoints()[0]) + "," + std::to_string(boxPoints()[1]) + "," + std::to_string(boxPoints()[2])});
                p.options.push_back({"Degree", std::to_string(boxDegree())});
            }
            if (m_scope == Scope::Box || m_scope == Scope::Prism) p.options.push_back({"Align", alignToFace() ? "Face" : "CPlane"});
        }
        const bool parts = m_stage == Stage::Pick || m_stage == Stage::MoreParts;
        // Card CALL-SUBD: a SubD's and a mesh's parts are taken as a polysurface's are (faces, edges, a point on them).
        p.subdMeshParts = parts;
        if (parts && m_scope == Scope::Edge) {
            p.pickEdges = true;
        } else if (parts && (m_scope == Scope::Face || m_scope == Scope::Vertex || m_scope == Scope::FromObject)) {
            p.faceUnderCursor = true;
        } else if (parts && m_scope == Scope::Object) {
            p.faceUnderCursor = true;
            p.curveUnderCursor = true;
        } else if (m_stage == Stage::Pick) {  // regions: a point on a face, or off the faces on the construction plane
            p.faceUnderCursor = true;
            p.pointOffFace = true;
        }
        if (m_stage == Stage::BoxHeight || m_stage == Stage::PrismHeight) {
            const ON_3dPoint base = m_stage == Stage::BoxHeight ? m_corner2 : m_outline.back();
            p.constrainTo = ON_Line(base, base + m_plane.zaxis);
        }
        return p;
    }

    bool takeOption(const std::string& text)
    {
        const size_t eq = text.find('=');
        const std::string name = lower(eq == std::string::npos ? text : text.substr(0, eq));
        const std::string value = eq == std::string::npos ? std::string() : lower(text.substr(eq + 1));
        if (name == "kind") {
            if (value.empty()) m_kind = m_kind == CalloutKind::Change ? CalloutKind::Keep : m_kind == CalloutKind::Keep ? CalloutKind::Ask : CalloutKind::Change;
            else if (const auto k = calloutKindFrom(value)) m_kind = *k;
            else return false;
            return true;
        }
        if (m_stage != Stage::Pick) return false;
        if (name == "scope") {
            if (value.empty()) {
                size_t i = 0;
                while (kScopes[i] != m_scope) ++i;
                m_scope = kScopes[(i + 1) % std::size(kScopes)];
            } else {
                bool found = false;
                for (Scope s : kScopes)
                    if (lower(scopeName(s)) == value || lower(scopeName(s)) + "s" == value) m_scope = s, found = true;
                if (!found) return false;
            }
            lastScope() = m_scope;
            return true;
        }
        if (name == "points" && !value.empty()) {
            int n[3];
            const int got = std::sscanf(value.c_str(), "%d,%d,%d", &n[0], &n[1], &n[2]);
            if (got == 1) n[1] = n[2] = n[0];
            else if (got != 3) return false;
            for (int d = 0; d < 3; ++d) boxPoints()[d] = std::clamp(n[d], 2, 6);
            return true;
        }
        if (name == "degree" && (value == "1" || value == "3")) {
            boxDegree() = value == "3" ? 3 : 1;
            return true;
        }
        if (name == "align") {
            if (value.empty()) alignToFace() = !alignToFace();
            else if (value == "face") alignToFace() = true;
            else if (value == "cplane") alignToFace() = false;
            else return false;
            return true;
        }
        return false;
    }

    // The plane a region is made on: the construction plane through the point, or the clicked face's tangent plane.
    ON_Plane planeAt(const CommandContext& ctx, const ON_3dPoint& at, std::uint64_t object, int face) const
    {
        ON_Plane pl = ctx.cplane;
        if (alignToFace() && object)
            if (const Object* o = ctx.doc.find(object)) {
                if (const auto* b = ON_Brep::Cast(o->geometry.get()); b && face >= 0 && face < b->m_F.Count()) {
                    // The face's plane there, its x the construction plane's x laid onto it (as holes are placed).
                    const ON_Plane fp = holeFrame(*b, face, at, ctx.cplane);
                    if (fp.IsValid()) return fp;
                }
                // Card CALL-SUBD: a SubD's or a mesh's face: the plane of its piece nearest the point.
                CalloutPartShape shape;
                calloutPartShape(ctx.doc, object, CalloutScope::Faces, calloutPartIndexFromPick(ctx.doc, object, CalloutScope::Faces, face), shape);
                double best = 1e300;
                ON_3dVector n = ON_3dVector::ZeroVector;
                for (const auto& t : shape.triangles) {
                    ON_3dVector tn = ON_CrossProduct(t[1] - t[0], t[2] - t[0]);
                    const double d = ((t[0] + t[1] + t[2]) / 3).DistanceTo(at);
                    if (tn.Unitize() && d < best) best = d, n = tn;
                }
                if (!n.IsZero()) {
                    ON_3dVector x = ctx.cplane.xaxis - (ctx.cplane.xaxis * n) * n;
                    if (!x.Unitize()) x = ON_CrossProduct(n, ctx.cplane.yaxis), x.Unitize();
                    const ON_Plane fp(at, x, ON_CrossProduct(n, x));
                    if (fp.IsValid()) return fp;
                }
            }
        pl.origin = pl.ClosestPointTo(at);
        pl.UpdateEquation();
        return pl;
    }

    Step point(CommandContext& ctx, const ON_3dPoint& at, std::uint64_t object, int part, bool edge)
    {
        switch (m_stage) {
        case Stage::Pick: {
            m_anchor = at;
            switch (m_scope) {
            case Scope::Sphere:
                m_stage = Stage::SphereRadius;
                return cont(ctx);
            case Scope::Box:
                m_plane = planeAt(ctx, at, object, part);
                m_stage = Stage::BoxCorner2;
                return cont(ctx);
            case Scope::Prism:
                m_plane = planeAt(ctx, at, object, part);
                m_outline = {m_plane.ClosestPointTo(at)};
                m_stage = Stage::PrismPoints;
                return cont(ctx);
            case Scope::FromObject: {
                const Object* o = object ? ctx.doc.find(object) : nullptr;
                if (!o) return cont(ctx, "Click a closed object.");
                Polyhedron p = polyhedronFromObject(*o);
                if (p.empty()) return cont(ctx, "That object is not closed, or too detailed (more than 200 points meshed): pick another, or use Box or Prism.");
                m_region.shape = CalloutRegion::Shape::Polyhedron;
                m_region.poly = std::move(p);
                return toText(ctx);
            }
            default: break;
            }
            if (!object) return cont(ctx, std::string("Click on an object (its ") + (m_scope == Scope::Edge ? "edge" : "face") + ").");
            m_object = object;
            if (m_scope == Scope::Object) return toText(ctx);
            if (!addPart(ctx, at, part, edge, false)) return cont(ctx, "That part could not be taken: click another.");
            m_stage = Stage::MoreParts;
            return cont(ctx);
        }
        case Stage::MoreParts: {
            if (object != m_object) return cont(ctx, "Parts of the same object only. Press Enter for the text.");
            const bool remove = (ctx.held() & CommandContext::HeldControl) != 0 || (ctx.held() & CommandContext::HeldCommand) != 0;
            addPart(ctx, at, part, edge, remove);
            if (m_parts.empty()) return cont(ctx, "No part left in the scope: click one.");
            return cont(ctx);
        }
        case Stage::SphereRadius: return sphereDone(ctx, m_anchor.DistanceTo(at));
        case Stage::BoxCorner2: {
            m_corner2 = m_plane.ClosestPointTo(at);
            double u0, v0, u1, v1;
            m_plane.ClosestPointTo(m_anchor, &u0, &v0);
            m_plane.ClosestPointTo(m_corner2, &u1, &v1);
            if (std::abs(u1 - u0) < 1e-9 || std::abs(v1 - v0) < 1e-9) return cont(ctx, "The box's base needs a width and a depth: click another corner.");
            m_stage = Stage::BoxHeight;
            return cont(ctx);
        }
        case Stage::PrismPoints:
            m_outline.push_back(m_plane.ClosestPointTo(at));
            return cont(ctx);
        case Stage::BoxHeight:
        case Stage::PrismHeight: return heightDone(ctx, heightAt(at));
        default: return cont(ctx);
        }
    }

    CalloutScope partScope() const
    {
        return m_scope == Scope::Edge ? CalloutScope::Edges : m_scope == Scope::Vertex ? CalloutScope::Vertices : CalloutScope::Faces;
    }

    // A part clicked: the face or edge given, or (Vertex) the corner nearest the click. False when none. A SubD's part
    // comes as its component id and is kept by the index list_faces ... give (with its lasting name, face@12).
    bool addPart(const CommandContext& ctx, const ON_3dPoint& at, int part, bool edge, bool remove)
    {
        const Object* o = ctx.doc.find(m_object);
        if (!o) return false;
        const CalloutScope kind = partScope();
        if (m_scope == Scope::Edge && !edge) return false;
        int index = -1;
        if (m_scope == Scope::Vertex)
            index = m_vertexGiven ? calloutPartIndexFromPick(ctx.doc, m_object, kind, part) : calloutNearestVertex(ctx.doc, m_object, at);
        else
            index = calloutPartIndexFromPick(ctx.doc, m_object, kind, part);
        if (index < 0) return false;
        const auto it = std::find_if(m_parts.begin(), m_parts.end(), [&](const CalloutPart& p) { return p.index == index; });
        if (remove) {
            if (it != m_parts.end()) m_parts.erase(it);
            return true;
        }
        if (it == m_parts.end()) m_parts.push_back(calloutPartOf(ctx.doc, m_object, kind, index));
        return true;
    }

    Step sphereDone(CommandContext& ctx, double r)
    {
        if (!(r > 0)) return cont(ctx, "The radius must be more than 0.");
        m_region.shape = CalloutRegion::Shape::Sphere;
        m_region.centre = m_anchor;
        m_region.radius = r;
        return toText(ctx);
    }

    double heightAt(const ON_3dPoint& at) const { return (at - m_plane.origin) * m_plane.zaxis - (m_anchor - m_plane.origin) * m_plane.zaxis; }

    CalloutRegion regionFor(double h) const
    {
        CalloutRegion r;
        if (m_stage == Stage::BoxHeight) {
            double u0, v0, u1, v1;
            m_plane.ClosestPointTo(m_anchor, &u0, &v0);
            m_plane.ClosestPointTo(m_corner2, &u1, &v1);
            ON_Plane pl = m_plane;
            return cageRegion(pl, u0, u1, v0, v1, std::min(0.0, h), std::max(0.0, h), boxPoints(), boxDegree());
        }
        if (m_stage == Stage::PrismHeight) {
            r.shape = CalloutRegion::Shape::Polyhedron;
            r.poly = prismPolyhedron(m_plane, m_outline, h);
        }
        return r;
    }

    Step heightDone(CommandContext& ctx, double h)
    {
        if (std::abs(h) < 1e-9) return cont(ctx, "The height must not be 0.");
        m_region = regionFor(h);
        if (m_region.shape == CalloutRegion::Shape::None || (m_region.points() && m_region.points()->empty()))
            return cont(ctx, "The region could not be made.");
        return toText(ctx);
    }

    Step toText(CommandContext& ctx)
    {
        m_stage = Stage::Text;
        return cont(ctx);
    }

    Step finish(CommandContext& ctx, const std::string& text)
    {
        CalloutSet set = ctx.doc.callouts();
        Callout c;
        c.number = set.takeNumber();
        c.kind = m_kind;
        c.text = text;
        c.anchor = m_anchor;
        switch (m_scope) {
        case Scope::Face: c.scope = CalloutScope::Faces; break;
        case Scope::Edge: c.scope = CalloutScope::Edges; break;
        case Scope::Vertex: c.scope = CalloutScope::Vertices; break;
        case Scope::Object: c.scope = CalloutScope::Object; break;
        default: c.scope = CalloutScope::Region; break;
        }
        if (c.scope == CalloutScope::Region) {
            c.region = m_region;
            if (m_scope == Scope::FromObject)
                c.anchor = polyhedronCentre(c.region.poly);
        } else {
            c.object = m_object;
            if (const Object* o = ctx.doc.find(m_object)) c.objectUuid = o->uuid;
            c.parts = m_parts;
        }
        if (ctx.cameraNow) ctx.cameraNow(c.eye, c.target);
        set.items.push_back(c);
        ctx.doc.setCallouts(std::move(set));
        return {Step::State::Done, {}, "Callout " + std::to_string(c.number) + " (" + kindWord(c.kind) + ") put."};
    }

    Stage m_stage = Stage::Pick;
    Scope m_scope = Scope::Face;
    CalloutKind m_kind = CalloutKind::Change;
    ON_3dPoint m_anchor = ON_3dPoint::UnsetPoint, m_corner2 = ON_3dPoint::UnsetPoint;
    ON_Plane m_plane = ON_xy_plane;
    std::vector<ON_3dPoint> m_outline;
    std::uint64_t m_object = 0;
    std::vector<CalloutPart> m_parts;
    bool m_vertexGiven = false;  // the last input named its vertex (MCP part={"vertex"}), not a point near one
    CalloutRegion m_region;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Callout", dn::CalloutCommand())
