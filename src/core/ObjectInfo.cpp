// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ObjectInfo.h"

#include <algorithm>
#include <unordered_map>
#include <mutex>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <set>

#include "core/SolidOrientation.h"
#include "core/BrepWhere.h"
#include "core/Annotation.h"
#include "core/arch/ArchObject.h"  // card 35A
#include "core/arch/Placement.h"   // card 50B
#include "core/Blocks.h"
#include "core/BoundingBox.h"
#include "core/Cage.h"
#include "core/CurveMath.h"
#include "core/Dimension.h"
#include "core/Features.h"
#include "core/Hatch.h"  // batch 32D: hatchArea
#include "core/Document.h"
#include "core/LayerNames.h"
#include "core/Measure.h"
#include "core/Sdf.h"
#include "core/SdfExact.h"
#include "core/SurfaceQuality.h"
#include "core/SketchModel.h"
#include "core/SubD.h"
#include "core/SubDRegions.h"
#include "core/Units.h"
#include "core/SdfGlsl.h"
#include "core/SdfNurbs.h"
#include "core/Openings.h"

namespace dn {

// ---- Info --------------------------------------------------------------------------------------------------------

double sig6(double v)
{
    if (!std::isfinite(v) || std::fabs(v) < 1e-9) return 0;
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    const double r = std::strtod(buf, nullptr);
    return r == 0 ? 0 : r;
}

Info Info::of(bool v)
{
    Info i;
    i.kind = Kind::Bool;
    i.flag = v;
    return i;
}
Info Info::of(double v)
{
    Info i;
    i.kind = Kind::Number;
    i.number = sig6(v);
    return i;
}
Info Info::of(int v)
{
    Info i;
    i.kind = Kind::Number;
    i.number = v;
    return i;
}
Info Info::of(const std::string& v)
{
    Info i;
    i.kind = Kind::Text;
    i.text = v;
    return i;
}
Info Info::of(const char* v) { return of(std::string(v ? v : "")); }
Info Info::of(const ON_3dPoint& p) { return listOf({of(p.x), of(p.y), of(p.z)}); }
Info Info::of(const ON_3dVector& v) { return listOf({of(v.x), of(v.y), of(v.z)}); }
Info Info::listOf(std::vector<Info> items)
{
    Info i;
    i.kind = Kind::List;
    i.list = std::move(items);
    return i;
}
Info Info::mapOf()
{
    Info i;
    i.kind = Kind::Map;
    return i;
}

Info& Info::set(const std::string& key, Info v)
{
    kind = Kind::Map;
    for (auto& kv : map)
        if (kv.first == key) return kv.second = std::move(v);
    map.emplace_back(key, std::move(v));
    return map.back().second;
}

const Info* Info::get(const std::string& key) const
{
    for (const auto& kv : map)
        if (kv.first == key) return &kv.second;
    return nullptr;
}

namespace {

void quoted(std::string& out, const std::string& s)
{
    out += '"';
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') out += '\\', out += char(c);
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (c == '\r') out += "\\r";
        else if (c < 0x20) {
            char b[8];
            std::snprintf(b, sizeof b, "\\u%04x", c);
            out += b;
        } else {
            out += char(c);
        }
    }
    out += '"';
}

void dump(std::string& out, const Info& i)
{
    switch (i.kind) {
    case Info::Kind::Null: out += "null"; break;
    case Info::Kind::Bool: out += i.flag ? "true" : "false"; break;
    case Info::Kind::Number: {
        char b[40];
        std::snprintf(b, sizeof b, "%.15g", i.number);
        out += b;
        break;
    }
    case Info::Kind::Text: quoted(out, i.text); break;
    case Info::Kind::List:
        out += '[';
        for (size_t k = 0; k < i.list.size(); ++k) {
            if (k) out += ',';
            dump(out, i.list[k]);
        }
        out += ']';
        break;
    case Info::Kind::Map:
        out += '{';
        for (size_t k = 0; k < i.map.size(); ++k) {
            if (k) out += ',';
            quoted(out, i.map[k].first);
            out += ':';
            dump(out, i.map[k].second);
        }
        out += '}';
        break;
    }
}

}  // namespace

std::string Info::json() const
{
    std::string out;
    dump(out, *this);
    return out;
}

// ---- helpers -----------------------------------------------------------------------------------------------------

// Batch 29B / 30C (docs/commands/mcp_ai_round3.md, ai_native_schema.md): CageEdit's control cage and an SDF object have
// their own names, not "MorphControl" and "Mesh".
std::string objectKindName(const ON_Geometry& g)
{
    if (isCage(g)) return "Cage";
    if (isSdf(g)) return "SDF";
    std::string k = g.ClassId()->ClassName();
    if (k.rfind("ON_", 0) == 0) k.erase(0, 3);
    return k;
}

namespace {

constexpr double kTangentDegrees = 2.0;  // as tangentEdgeChain: within 2° counts as tangent

std::string utf8(const ON_wString& w)
{
    const ON_String s(w);
    return s.Array() ? std::string(s.Array()) : std::string();
}

// Batch 31C (docs/commands/ai_native_plan_check.md): an SDF object's parts, each with its shape, operation, blend, its
// own sizes and where it lies in the model (the box of the part alone, its centre), so a client can check a part's place
// without opening SDFEdit. Groups are listed too (their parts follow, "part" paths as SDFEdit's Part= takes them).
Info sdfPartsInfo(const SdfObject& obj)
{
    std::vector<Info> rows;
    for (const auto& [path, depth] : sdfPaths(obj.tree)) {
        if (path.empty()) continue;
        const SdfNode* n = sdfAt(obj.tree, path);
        if (!n) continue;
        Info row = Info::mapOf();
        row.set("part", Info::of(sdfPathText(path)));
        if (!n->name.empty()) row.set("name", Info::of(n->name));
        row.set("shape", Info::of(sdfShapeName(n->shape)));
        row.set("operation", Info::of(sdfOpName(n->op)));
        if (n->blend > 0) row.set("blend", Info::of(n->blend));
        if (n->hidden) row.set("hidden", Info::of(true));
        // The part's place: its own space -> the model, through its groups.
        ON_Xform x = obj.toWorld;
        SdfPath up;
        for (int i : path) {
            up.push_back(i);
            if (const SdfNode* a = sdfAt(obj.tree, up)) x = x * a->xform;
        }
        const ON_3dVector& z = n->size;
        const double sx = std::abs(z.x), sy = std::abs(z.y), sz = std::abs(z.z);
        ON_BoundingBox local;
        switch (n->shape) {
        case SdfShape::Sphere:
            row.set("radius", Info::of(sx));
            local = ON_BoundingBox(ON_3dPoint(-sx, -sx, -sx), ON_3dPoint(sx, sx, sx));
            break;
        case SdfShape::Box:
            row.set("size", Info::of(ON_3dVector(sx, sy, sz)));
            local = ON_BoundingBox(ON_3dPoint(-sx / 2, -sy / 2, -sz / 2), ON_3dPoint(sx / 2, sy / 2, sz / 2));
            break;
        case SdfShape::Cylinder:
        case SdfShape::Capsule:
            row.set("radius", Info::of(sx));
            row.set("height", Info::of(sz));
            local = ON_BoundingBox(ON_3dPoint(-sx, -sx, -sz / 2), ON_3dPoint(sx, sx, sz / 2));
            break;
        case SdfShape::Cone: {
            row.set("radius", Info::of(sx));
            row.set("top_radius", Info::of(sy));
            row.set("height", Info::of(sz));
            const double r = std::max(sx, sy);
            local = ON_BoundingBox(ON_3dPoint(-r, -r, -sz / 2), ON_3dPoint(r, r, sz / 2));
            break;
        }
        case SdfShape::Torus:
            row.set("radius", Info::of(sx));
            row.set("tube_radius", Info::of(sy));
            local = ON_BoundingBox(ON_3dPoint(-sx - sy, -sx - sy, -sy), ON_3dPoint(sx + sy, sx + sy, sy));
            break;
        case SdfShape::Extrude:
            row.set("height", Info::of(sz));
            for (const auto& loop : n->loops)
                for (const ON_2dPoint& q : loop) local.Set(ON_3dPoint(q.x, q.y, 0), local.IsValid());
            if (local.IsValid()) local.Set(ON_3dPoint(local.m_min.x, local.m_min.y, sz), true);
            break;
        case SdfShape::Revolve:
            for (const auto& loop : n->loops)
                for (const ON_2dPoint& q : loop) {
                    local.Set(ON_3dPoint(-std::abs(q.x), -std::abs(q.x), q.y), local.IsValid());
                    local.Set(ON_3dPoint(std::abs(q.x), std::abs(q.x), q.y), true);
                }
            break;
        default: break;  // a group, a plane, a sampled field: no box of its own
        }
        if (local.IsValid()) {
            ON_BoundingBox world;
            ON_3dPoint corners[8];
            local.GetCorners(corners);
            for (const ON_3dPoint& c : corners) world.Set(x * c, world.IsValid());
            row.set("centre", Info::of(world.Center()));
            row.set("box", boxInfo(world));
        }
        rows.push_back(std::move(row));
    }
    return Info::listOf(std::move(rows));
}

// Card 37C (docs/commands/batch37_plan.md): what a client needs to check an SDF object against the field itself: how it
// is drawn, how many parts, how finely its mesh is made and how far that mesh lies from the field (its points measured
// with the field; the volume and area below are the mesh's), and how to make it NURBS.
Info sdfFieldInfo(const SdfObject& obj, const ON_Mesh& m)
{
    Info r = Info::mapOf();
    r.set("display", Info::of(sdfDisplayOf(m)));
    r.set("parts", Info::of(sdfPartCount(obj.tree)));
    r.set("resolution", Info::of(obj.tree.resolution));
    std::vector<ON_3dPoint> pts;
    const int n = m.VertexCount(), every = std::max(1, n / 1500);
    for (int i = 0; i < n; i += every) pts.push_back(ON_3dPoint(m.m_V[i]));
    const SdfDeviation d = sdfDeviation(obj, pts);
    r.set("mesh_deviation", Info::of(d.max));
    r.set("mesh_deviation_mean", Info::of(d.mean));
    r.set("to_nurbs", Info::of("SDFToNURBS Quads=600 (or SDFToMesh Output=NURBS) makes a NURBS polysurface; its message gives the "
                               "deviation from the field and the volume against the field's. check deviation with ids=[the NURBS] "
                               "against=[this] measures with the field itself."));
    // Card 54A: which parts the conversion keeps exactly (Keep=Exact, the default) and why the others are converted.
    std::vector<Info> rows;
    for (const SdfExactPart& p : sdfExactParts(obj.tree)) {
        Info row = Info::mapOf();
        row.set("part", Info::of(p.path));
        row.set("name", Info::of(p.name));
        row.set("shape", Info::of(p.shape));
        row.set("exact", Info::of(p.exact));
        if (!p.exact) row.set("why", Info::of(p.why));
        if (p.copies > 1) row.set("copies", Info::of(p.copies));
        rows.push_back(std::move(row));
    }
    r.set("parts_exact", Info::listOf(std::move(rows)));
    r.set("keep_exact", Info::of("SDFToMesh / SDFToNURBS keep each exact part's own surface outside the blends (Keep=Exact, the "
                                 "default); only the blend bands are converted. All seams sharp (Blend 0) and all parts primitives: "
                                 "NURBS output is the parts' own solids joined by Boolean. Keep=None converts the whole object."));
    return r;
}

// The polysurface the object is (a Brep, or an extrusion's Brep form kept in `holder`); null for other kinds.
const ON_Brep* brepOf(const Object& o, std::unique_ptr<ON_Brep>& holder)
{
    if (const auto* b = ON_Brep::Cast(o.geometry.get())) return b;
    if (const auto* x = ON_Extrusion::Cast(o.geometry.get())) {
        holder.reset(x->BrepForm());
        return holder.get();
    }
    return nullptr;
}

ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}

// The outward normal of `face` at (u, v): the surface's normal, reversed for a reversed face, and once more for a solid
// whose faces all point in.
ON_3dVector faceNormal(const ON_Brep& b, const ON_BrepFace& f, double u, double v)
{
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return ON_3dVector::ZeroVector;
    ON_3dVector n = s->NormalAt(u, v);
    if (f.m_bRev) n = -n;
    if (markedInward(b)) n = -n;
    return unit(n);
}

// Where along the trim (its parameter) its 3D point comes nearest `p`.
double trimParameterNear(const ON_BrepTrim& t, const ON_Surface& s, const ON_3dPoint& p)
{
    const ON_Interval d = t.Domain();
    auto dist = [&](double x) {
        const ON_3dPoint uv = t.PointAt(x);
        return s.PointAt(uv.x, uv.y).DistanceTo(p);
    };
    constexpr int kSteps = 24;
    int best = 0;
    double bestD = ON_DBL_MAX;
    for (int i = 0; i <= kSteps; ++i)
        if (const double dd = dist(d.ParameterAt(double(i) / kSteps)); dd < bestD) bestD = dd, best = i;
    double lo = d.ParameterAt(double(std::max(0, best - 1)) / kSteps), hi = d.ParameterAt(double(std::min(kSteps, best + 1)) / kSteps);
    for (int k = 0; k < 40; ++k) {  // golden section
        const double a = lo + 0.382 * (hi - lo), c = lo + 0.618 * (hi - lo);
        if (dist(a) < dist(c)) hi = c;
        else lo = a;
    }
    return 0.5 * (lo + hi);
}

// Whether the faces on the two sides of the edge meet tangent (normals within 2° at a few points along it). False for
// an edge with one face, or more than two.
bool edgeTangent(const ON_Brep& b, const ON_BrepEdge& e)
{
    if (e.m_ti.Count() != 2) return false;
    const ON_BrepTrim& t0 = b.m_T[e.m_ti[0]];
    const ON_BrepTrim& t1 = b.m_T[e.m_ti[1]];
    const ON_BrepFace* f0 = t0.Face();
    const ON_BrepFace* f1 = t1.Face();
    if (!f0 || !f1 || !f0->SurfaceOf() || !f1->SurfaceOf()) return false;
    const double cosTol = std::cos(kTangentDegrees * ON_PI / 180);
    const ON_Interval d = e.Domain();
    for (double frac : {0.2, 0.5, 0.8}) {
        const ON_3dPoint p = e.PointAt(d.ParameterAt(frac));
        ON_3dVector n[2];
        const ON_BrepTrim* trims[2] = {&t0, &t1};
        const ON_BrepFace* faces[2] = {f0, f1};
        for (int k = 0; k < 2; ++k) {
            const ON_3dPoint uv = trims[k]->PointAt(trimParameterNear(*trims[k], *faces[k]->SurfaceOf(), p));
            n[k] = faceNormal(b, *faces[k], uv.x, uv.y);
        }
        if (n[0].IsZero() || n[1].IsZero()) return false;
        if (std::fabs(n[0] * n[1]) < cosTol) return false;
    }
    return true;
}

// A face's loops as closed polygons in its (u, v) parameters.
std::vector<std::vector<ON_2dPoint>> loopPolygons(const ON_Brep& b, const ON_BrepFace& f)
{
    std::vector<std::vector<ON_2dPoint>> out;
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* l = f.Loop(li);
        if (!l) continue;
        std::vector<ON_2dPoint> poly;
        for (int ti = 0; ti < l->TrimCount(); ++ti) {
            const ON_BrepTrim* t = l->Trim(ti);
            if (!t) continue;
            const ON_Interval d = t->Domain();
            const int n = ON_LineCurve::Cast(t->TrimCurveOf()) ? 1 : 16;
            for (int k = 0; k < n; ++k) {
                const ON_3dPoint p = t->PointAt(d.ParameterAt(double(k) / n));
                poly.emplace_back(p.x, p.y);
            }
        }
        (void)b;
        if (poly.size() >= 3) out.push_back(std::move(poly));
    }
    return out;
}

bool insideLoops(const std::vector<std::vector<ON_2dPoint>>& loops, const ON_2dPoint& p)
{
    bool in = false;
    for (const auto& poly : loops)
        for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
            if (((poly[i].y > p.y) != (poly[j].y > p.y)) &&
                p.x < (poly[j].x - poly[i].x) * (p.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
                in = !in;
    return in;
}

// A point in the middle of the trimmed face, in (u, v): of a grid over its loops' extent, the point inside its loops
// farthest from them (measured with that extent scaled to a unit square).
ON_2dPoint faceMiddle(const ON_Brep& b, const ON_BrepFace& f)
{
    ON_Interval du = f.Domain(0), dv = f.Domain(1);
    const auto loops = loopPolygons(b, f);
    if (loops.empty()) return ON_2dPoint(du.Mid(), dv.Mid());
    double lo[2] = {ON_DBL_MAX, ON_DBL_MAX}, hi[2] = {-ON_DBL_MAX, -ON_DBL_MAX};
    for (const auto& poly : loops)
        for (const ON_2dPoint& p : poly)
            for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
    if (hi[0] > lo[0] && hi[1] > lo[1]) du.Set(lo[0], hi[0]), dv.Set(lo[1], hi[1]);
    const ON_2dPoint centre(du.Mid(), dv.Mid());
    const double su = du.Length() > 0 ? du.Length() : 1, sv = dv.Length() > 0 ? dv.Length() : 1;
    auto distToLoops = [&](const ON_2dPoint& p) {
        double best = ON_DBL_MAX;
        for (const auto& poly : loops)
            for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
                const ON_2dVector a((poly[j].x - poly[i].x) / su, (poly[j].y - poly[i].y) / sv);
                const ON_2dVector w((p.x - poly[i].x) / su, (p.y - poly[i].y) / sv);
                const double len2 = a * a;
                const double t = len2 > 0 ? std::clamp((w * a) / len2, 0.0, 1.0) : 0;
                best = std::min(best, (w - t * a).Length());
            }
        return best;
    };
    constexpr int kGrid = 15;
    ON_2dPoint best = centre;
    double bestD = -1;
    for (int i = 0; i < kGrid; ++i)
        for (int j = 0; j < kGrid; ++j) {
            const ON_2dPoint p(du.ParameterAt((i + 0.5) / kGrid), dv.ParameterAt((j + 0.5) / kGrid));
            if (!insideLoops(loops, p)) continue;
            if (const double d = distToLoops(p); d > bestD) bestD = d, best = p;
        }
    return best;
}

struct FaceShape {
    std::string type;  // plane / cylinder / cone / sphere / torus / freeform
    double radius = 0, minorRadius = 0;
    ON_3dPoint centre = ON_3dPoint::UnsetPoint;
    ON_3dVector axis = ON_3dVector::ZeroVector;
};

FaceShape shapeOf(const ON_Surface& s, double tol)
{
    FaceShape out;
    ON_Plane plane;
    ON_Sphere sph;
    ON_Cylinder cyl;
    ON_Cone cone;
    ON_Torus tor;
    if (s.IsPlanar(&plane, tol)) {
        out.type = "plane";
    } else if (s.IsSphere(&sph, tol)) {
        out.type = "sphere", out.radius = sph.Radius(), out.centre = sph.Center();
    } else if (s.IsCylinder(&cyl, tol)) {
        out.type = "cylinder", out.radius = cyl.circle.Radius(), out.axis = cyl.Axis();
    } else if (s.IsCone(&cone, tol)) {
        out.type = "cone", out.centre = cone.ApexPoint(), out.axis = cone.Axis();
    } else if (s.IsTorus(&tor, tol)) {
        out.type = "torus", out.radius = tor.major_radius, out.minorRadius = tor.minor_radius, out.centre = tor.Center(), out.axis = tor.plane.zaxis;
    } else {
        out.type = "freeform";
    }
    return out;
}

// The faces next to face `fi` (across its edges), and which of them it meets tangent along at least one edge.
void neighboursOf(const ON_Brep& b, int fi, const std::vector<char>& tangent, std::vector<int>& next, std::vector<int>& tangentNext)
{
    std::set<int> all, tan;
    const ON_BrepFace& f = b.m_F[fi];
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* l = f.Loop(li);
        if (!l) continue;
        for (int ti = 0; ti < l->TrimCount(); ++ti) {
            const ON_BrepTrim* t = l->Trim(ti);
            if (!t || t->m_ei < 0) continue;
            const ON_BrepEdge& e = b.m_E[t->m_ei];
            for (int k = 0; k < e.m_ti.Count(); ++k) {
                const int other = b.m_T[e.m_ti[k]].m_li >= 0 ? b.m_L[b.m_T[e.m_ti[k]].m_li].m_fi : -1;
                if (other < 0 || other == fi) continue;
                all.insert(other);
                if (tangent[size_t(t->m_ei)]) tan.insert(other);
            }
        }
    }
    next.assign(all.begin(), all.end());
    tangentNext.assign(tan.begin(), tan.end());
}

Info pageNote(int total, int from, int shown, const char* what)
{
    (void)total, (void)from, (void)shown;
    // Card 60A: names last, indices do not.
    return Info::of(std::string("name (short) and long_name (where it came from) last across edits (booleans, fillets, pushes ...): give them "
                                "instead of indices (faces=[\"top\"], edge \"side.north|top\"). Indices are Sophicfire's own ") +
                    what + " indices (from 0) and change after an edit of this object.");
}

const char* const kNotPolysurface = "Faces and edges are listed for surfaces and polysurfaces only (this object is a kind %s).";

Info notPolysurface(const Object& o)
{
    char b[200];
    std::snprintf(b, sizeof b, kNotPolysurface, objectKindName(*o.geometry).c_str());
    Info r = Info::mapOf();
    r.set("id", Info::of(double(o.id)));
    r.set("error", Info::of(std::string(b)));
    return r;
}

}  // namespace

// ---- boxes -------------------------------------------------------------------------------------------------------

// Batch 33C: an object's tight box, kept while its geometry is the same (geometry is never changed in place: an edit
// replaces it). get_scene asks for every object's box twice a call: a plate with a few holes took seconds each time.
static ON_BoundingBox cachedTightBox(const std::shared_ptr<const ON_Geometry>& g)
{
    static std::mutex lock;
    static std::unordered_map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, ON_BoundingBox>> boxes;
    {
        std::lock_guard<std::mutex> hold(lock);
        const auto it = boxes.find(g.get());
        if (it != boxes.end() && it->second.first.lock() == g) return it->second.second;
    }
    const ON_BoundingBox box = tightBoxIn({g.get()}, ON_Plane::World_xy);
    std::lock_guard<std::mutex> hold(lock);
    if (boxes.size() > 4096)
        for (auto it = boxes.begin(); it != boxes.end();) it = it->second.first.expired() ? boxes.erase(it) : std::next(it);
    boxes[g.get()] = {g, box};
    return box;
}

ON_BoundingBox objectBox(const Document& doc, const Object& o)
{
    if (!o.geometry) return ON_BoundingBox();
    if (const ON_InstanceRef* r = instanceRef(o)) return blockBox(doc, r->m_instance_definition_uuid, r->m_xform);
    // Batch 30C (docs/commands/ai_native_schema.md): a SubD's box is its smooth surface's, not its control net's (a
    // SubDCylinder of radius 30 has a net 66.5 across: its points are pulled out so the surface runs through radius 30).
    // The limit points of the net subdivided once or twice (a heavy SubD once: this runs for every object of get_scene).
    if (const auto* sd = ON_SubD::Cast(o.geometry.get())) {
        const ON_Mesh m = subdSurfaceMesh(*sd, sd->FaceCount() > 4000 ? 1 : 2);
        ON_BoundingBox box;
        for (int i = 0; i < m.VertexCount(); ++i) box.Set(ON_3dPoint(m.Vertex(i)), box.IsValid());
        if (box.IsValid()) return box;
    }
    // Batch 31C (docs/commands/ai_native_plan_check.md): a text's box is its words' (at the size they are drawn), not
    // the point the text hangs from; a leader's or dimension's takes its words in too.
    ON_BoundingBox words;
    if (const auto* a = ON_Annotation::Cast(o.geometry.get()); a && isShownDimension(*o.geometry)) {
        const DimDrawing dr = anyDimensionDrawing(*o.geometry, doc.effectiveDimStyle(*a), doc.modelSpaceAnnotationScaling());
        if (!dr.text.empty() && dr.textWidth > 0) {
            const double tall = dr.blockHeight > 0 ? dr.blockHeight : dr.textHeight;
            const ON_3dVector x = dr.textX * (dr.textWidth / 2), y = dr.textY * (tall / 2);
            const ON_3dPoint c = dr.textCenter - double(dr.textAlign) * x;  // the block's middle
            for (const ON_3dPoint& p : {c - x - y, c + x - y, c + x + y, c - x + y}) words.Set(p, words.IsValid());
        }
        if (ON_Text::Cast(o.geometry.get()) && words.IsValid()) return words;
    }
    ON_BoundingBox box = cachedTightBox(o.geometry);
    if (words.IsValid()) box.Union(words);
    // Batch 30C: a Sketch object's loose edges (a stair's rails) are in its box too, not only its faces.
    if (isSketchObject(o))
        if (const auto model = sketchModelOf(doc, o.id))
            for (const auto& chain : model->looseChains())
                for (const ON_3dPoint& p : chain) box.Set(p, box.IsValid());
    if (!box.IsValid()) box = o.geometry->BoundingBox();
    return box;
}

Info boxInfo(const ON_BoundingBox& box)
{
    Info r = Info::mapOf();
    if (!box.IsValid()) return r;
    r.set("min", Info::of(box.m_min));
    r.set("max", Info::of(box.m_max));
    r.set("size", Info::of(box.m_max - box.m_min));
    return r;
}

// ---- get_object --------------------------------------------------------------------------------------------------

namespace {

void curveDetails(Info& r, const ON_Curve& c, double tol)
{
    ON_NurbsCurve n;
    if (c.GetNurbForm(n)) {
        r.set("degree", Info::of(n.Degree()));
        r.set("control_points", Info::of(n.CVCount()));
        r.set("rational", Info::of(n.IsRational()));
    }
    if (const auto* pc = ON_PolyCurve::Cast(&c)) r.set("segments", Info::of(pc->Count()));
    if (const auto* pl = ON_PolylineCurve::Cast(&c)) r.set("points", Info::of(pl->PointCount()));
    r.set("closed", Info::of(c.IsClosed()));
    ON_Plane plane;
    const bool planar = c.IsPlanar(&plane, tol);
    r.set("planar", Info::of(planar));
    if (planar && !c.IsLinear(tol)) r.set("plane_normal", Info::of(plane.zaxis));
    r.set("length", Info::of(arcLength(c, c.Domain()[0], c.Domain()[1])));
    r.set("start", Info::of(c.PointAtStart()));
    r.set("end", Info::of(c.PointAtEnd()));
    // Batch 32D (docs/commands/ai_native_features.md): the unit tangents at the ends, in the curve's direction.
    r.set("start_tangent", Info::of(c.TangentAt(c.Domain()[0])));
    r.set("end_tangent", Info::of(c.TangentAt(c.Domain()[1])));
    ON_Arc arc;
    if (c.IsLinear(tol)) {
        r.set("shape", Info::of("line"));
    } else if (c.IsArc(nullptr, &arc, tol)) {
        r.set("shape", Info::of(arc.IsCircle() ? "circle" : "arc"));
        r.set("centre", Info::of(arc.Center()));
        r.set("radius", Info::of(arc.Radius()));
        if (!arc.IsCircle()) r.set("angle_degrees", Info::of(arc.AngleDegrees()));
    } else if (const auto* pc = ON_PolyCurve::Cast(&c)) {
        (void)pc;
        r.set("shape", Info::of("polycurve"));
    } else if (ON_PolylineCurve::Cast(&c)) {
        r.set("shape", Info::of("polyline"));
    } else {
        r.set("shape", Info::of("curve"));
    }
}

// Card 35L-D (docs/commands/ai_modeling_logic.md): a polysurface's holes through (genus) and openings, as card 35L-B
// gives them for a SubD: each face is a disc with a hole per inner loop, so chi = V - E + F - (inner loops); for each
// connected piece chi = 2 - 2g - b, b its open boundaries (chains of naked edges).
void brepTopology(Info& r, const ON_Brep& b)
{
    const int nf = b.m_F.Count(), ne = b.m_E.Count(), nv = b.m_V.Count();
    if (nf == 0) return;
    std::vector<int> up(size_t(nf + nv));
    for (size_t i = 0; i < up.size(); ++i) up[i] = int(i);
    auto root = [&](int i) {
        while (up[size_t(i)] != i) i = up[size_t(i)] = up[size_t(up[size_t(i)])];
        return i;
    };
    auto join = [&](int a, int c) { up[size_t(root(a))] = root(c); };
    // Faces joined across shared edges: the pieces. Naked edges joined at their ends (as vertices nf + v): the openings.
    std::vector<int> firstFace(size_t(ne), -1);
    for (int ei = 0; ei < ne; ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        for (int k = 0; k < e.m_ti.Count(); ++k) {
            const int ti = e.m_ti[k];
            if (ti < 0 || ti >= b.m_T.Count()) continue;
            const int fi = b.m_T[ti].FaceIndexOf();
            if (fi < 0) continue;
            if (firstFace[size_t(ei)] < 0) firstFace[size_t(ei)] = fi;
            else join(fi, firstFace[size_t(ei)]);
        }
        if (e.m_ti.Count() == 1 && e.m_vi[0] >= 0 && e.m_vi[1] >= 0) join(nf + e.m_vi[0], nf + e.m_vi[1]);
    }
    std::set<int> pieces, openings;
    for (int fi = 0; fi < nf; ++fi) pieces.insert(root(fi));
    for (int ei = 0; ei < ne; ++ei)
        if (b.m_E[ei].m_ti.Count() == 1 && b.m_E[ei].m_vi[0] >= 0) openings.insert(root(nf + b.m_E[ei].m_vi[0]));
    const int euler = nv - ne + nf - (b.m_L.Count() - nf);
    const int p = int(pieces.size()), o = int(openings.size());
    const int genus = std::max(0, (2 * p - o - euler) / 2);
    Info k = Info::mapOf();
    k.set("genus", Info::of(genus));
    k.set("openings", Info::of(o));
    k.set("pieces", Info::of(p));
    k.set("euler", Info::of(euler));
    k.set("summary", Info::of(std::to_string(genus) + (genus == 1 ? " hole" : " holes") + " through, " + std::to_string(o) +
                              (o == 1 ? " opening" : " openings") + ", " + std::to_string(p) + (p == 1 ? " piece" : " pieces")));
    r.set("topology", std::move(k));
}

void brepDetails(Info& r, const ON_Brep& b)
{
    r.set("valid", Info::of(bool(b.IsValid())));
    r.set("closed", Info::of(bool(b.IsSolid())));
    r.set("faces", Info::of(b.m_F.Count()));
    r.set("edges", Info::of(b.m_E.Count()));
    int open = 0;
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (b.m_E[i].m_ti.Count() == 1) ++open;
    r.set("open_edges", Info::of(open));
    r.set("vertices", Info::of(b.m_V.Count()));
    r.set("area", Info::of(brepArea(b).value));
    if (b.IsSolid()) {
        const MassProperties m = brepVolumeProperties(b);
        r.set("volume", Info::of(m.size));
        r.set("volume_centroid", Info::of(m.centroid()));
    }
    r.set("faces_and_edges", Info::of("list_faces and list_edges give each face and edge by index."));
    brepTopology(r, b);
    // Batch 34A (docs/commands/ai_freeform.md): how its surfaces are built: degree, control points, rational, trimmed,
    // kinks (knot lines where the surface turns a corner). One face: its own; more: the totals.
    const int nf = b.m_F.Count();
    if (nf == 1) {
        const SurfaceStructure st = surfaceStructure(b, 0);
        if (st.degreeU > 0) {
            Info s = Info::mapOf();
            s.set("degree", Info::listOf({Info::of(st.degreeU), Info::of(st.degreeV)}));
            s.set("control_points", Info::listOf({Info::of(st.pointsU), Info::of(st.pointsV)}));
            s.set("spans", Info::listOf({Info::of(st.spansU), Info::of(st.spansV)}));
            s.set("rational", Info::of(st.rational));
            s.set("trimmed", Info::of(st.trimmed));
            s.set("closed_uv", Info::listOf({Info::of(st.closedU), Info::of(st.closedV)}));
            s.set("kinks", Info::of(st.kinks));
            r.set("surface", s);
        }
    } else if (nf > 1) {
        int degMax = 0, points = 0, rational = 0, trimmed = 0, kinks = 0;
        for (int fi = 0; fi < nf && fi < 2000; ++fi) {
            const SurfaceStructure st = surfaceStructure(b, fi);
            degMax = std::max({degMax, st.degreeU, st.degreeV});
            points += st.pointsU * st.pointsV;
            rational += st.rational, trimmed += st.trimmed, kinks += st.kinks;
        }
        Info s = Info::mapOf();
        s.set("degree_max", Info::of(degMax));
        s.set("control_points", Info::of(points));
        s.set("rational_faces", Info::of(rational));
        s.set("trimmed_faces", Info::of(trimmed));
        s.set("kinks", Info::of(kinks));
        if (nf > 2000) s.set("note", Info::of("the first 2000 faces"));
        r.set("surfaces", s);
    }
}

}  // namespace

std::string notSelectableWhy(const Document& doc, const Object& o)
{
    const bool layerOk = o.layer >= 0 && o.layer < int(doc.layers().size());
    // Card 39M2c: while ShowSelected / UnlockSelected wait, the hidden (locked) objects are the ones to pick, as a click
    // in the view picks them (Document::isSelectable); before, select refused them and the commands could not be used
    // through MCP.
    if (doc.reveal() == Document::Reveal::Hidden) {
        if (!o.hidden) return "only hidden objects can be picked while ShowSelected waits";
    } else if (doc.reveal() == Document::Reveal::Locked) {
        if (!o.locked || o.hidden) return "only locked objects (not hidden) can be picked while UnlockSelected waits";
    } else {
        // Card 39Z: a reference is locked on purpose; it is hidden and shown without picking it.
        if (o.reference && o.locked && !o.hidden)
            return "it is a reference (locked on purpose): reference_mesh op=reference visible=false hides it, visible=true shows it "
                   "(SetReference Visible=No Id=" + std::to_string(o.id) + "); on=false makes it an ordinary object";
        if (o.locked) return "it is locked (Unlock unlocks every locked object)";
        if (o.hidden) return "it is hidden (Show shows every hidden object)";
    }
    if (layerOk && doc.layerLocked(o.layer))
        return "its layer " + layerFullName(doc, o.layer) + " is locked (-Layer Unlock " + layerFullName(doc, o.layer) +
               " Enter, or the Layers panel)";
    if (layerOk && !doc.layerShown(o.layer))
        return "its layer " + layerFullName(doc, o.layer) + " is off (-Layer On " + layerFullName(doc, o.layer) +
               " Enter, or the Layers panel)";
    // Card 77F: what is not in the space worked in was dropped without a word ("selected": 0).
    if (!doc.inSpace(o)) {
        if (ON_UuidIsNotNil(o.space)) return "it is on a page layout, and that page is not the one shown (Layout <its name> shows it)";
        if (doc.activeDetail()) return "it is hidden in the detail worked in (ShowInDetail shows everything there again)";
        return "it is in the model, and a page layout is shown: Detail Enable (with the detail selected) works in a detail, where the "
               "model's objects can be picked; Layout Model goes back to the model";
    }
    return {};
}

Info objectDetails(const Document& doc, const Object& o, bool measureForm)
{
    Info r = Info::mapOf();
    r.set("id", Info::of(double(o.id)));
    if (!o.geometry) return r;
    const ON_Geometry& g = *o.geometry;
    r.set("kind", Info::of(objectKindName(g)));
    const auto& layers = doc.layers();
    r.set("layer", Info::of(o.layer >= 0 && o.layer < int(layers.size()) ? layers[size_t(o.layer)].name : std::string()));
    // Batch 30C (docs/commands/ai_native_schema.md): what the AI could not read in the third self-test. The layer's full
    // name when it sits in another (Make2D's lines: "Make2D::Top::Visible" says which view), the layer's switches (its
    // parents' counted) and the object's own; a hidden or locked one cannot be selected.
    const bool layerOk = o.layer >= 0 && o.layer < int(layers.size());
    if (layerOk && layers[size_t(o.layer)].parent >= 0) r.set("layer_path", Info::of(layerFullName(doc, o.layer)));
    r.set("layer_on", Info::of(layerOk ? doc.layerShown(o.layer) : true));
    r.set("layer_locked", Info::of(layerOk ? doc.layerLocked(o.layer) : false));
    r.set("hidden", Info::of(o.hidden));
    r.set("locked", Info::of(o.locked));
    if (!o.name.empty()) r.set("name", Info::of(o.name));
    // Card 52B (docs/commands/structure.md): its user text (StructureFunicular's numbers ride on its objects as
    // struct.funicular.* keys; struct.region on 52A's regions ...).
    if (!o.userStrings.empty()) {
        Info u = Info::mapOf();
        // Card 63D: a very long value (a cloth's per-triangle stretch) is cut short here; the object keeps all of it.
        for (const auto& [k, v] : o.userStrings) {
            if (v.size() <= 2000) {
                u.set(k, Info::of(v));
                continue;
            }
            size_t cut = 200;
            while (cut > 0 && (static_cast<unsigned char>(v[cut]) & 0xC0) == 0x80) --cut;  // not inside a UTF-8 character
            u.set(k, Info::of(v.substr(0, cut) + " ... (" + std::to_string(v.size()) + " bytes in all, kept on the object)"));
        }
        r.set("user_text", u);
    }
    {
        // Batch 34A (docs/commands/ai_freeform.md): the colour it is drawn in, and whether that is its own or its layer's.
        const ON_Color c = doc.displayColor(o);
        char hex[16];
        std::snprintf(hex, sizeof hex, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
        r.set("colour", Info::of(std::string(hex)));
        r.set("colour_from", Info::of(o.color != ON_Color::UnsetColor ? "object" : "layer"));
    }
    const ON_BoundingBox box = objectBox(doc, o);
    if (box.IsValid()) {
        r.set("box", boxInfo(box));
        r.set("centre", Info::of(box.Center()));
    }
    r.set("units", Info::of(unitsName(doc.units())));
    const double tol = doc.absoluteTolerance();
    std::unique_ptr<ON_Brep> holder;
    if (const auto* c = ON_Curve::Cast(&g)) {
        curveDetails(r, *c, tol);
    } else if (const ON_Brep* b = brepOf(o, holder)) {
        if (holder) r.set("extrusion", Info::of(true));
        brepDetails(r, *b);
        // Batch 30C: a Sketch object's loose lines (a stair's rails), which are not faces.
        if (isSketchObject(o))
            if (const auto model = sketchModelOf(doc, o.id); model && !model->looseChains().empty()) {
                r.set("sketch", Info::of(true));
                r.set("loose_lines", Info::of(int(model->looseChains().size())));
            }
        if (measureForm) r.set("openings", openingsInfo(openingsOf(o.geometry)));  // card 39J2: open rims and recess mouths, counted
    } else if (const auto* m = ON_Mesh::Cast(&g)) {
        if (isSdf(g))
            r.set("sdf", Info::of("An SDF object: its shape is a tree of SDF shapes (the SDF commands and Sdf panel edit it); "
                                  "the numbers below are of the mesh it is shown as. A mesh command makes it a plain mesh."));
        if (isSdf(g))
            if (const auto sdf = sdfOf(g)) r.set("sdf_parts", sdfPartsInfo(*sdf)), r.set("sdf_field", sdfFieldInfo(*sdf, *m));
        r.set("vertices", Info::of(m->VertexCount()));
        r.set("faces", Info::of(m->FaceCount()));
        r.set("closed", Info::of(bool(m->IsClosed())));
        r.set("valid", Info::of(bool(m->IsValid())));
        r.set("area", Info::of(meshArea(*m)));
        if (m->IsClosed()) r.set("volume", Info::of(meshVolume(*m)));
        if (measureForm && !isSdf(g)) r.set("openings", openingsInfo(openingsOf(o.geometry)));  // card 39J2
    } else if (const auto* s = ON_SubD::Cast(&g)) {
        // Batch 30C: "box" is the smooth surface's; the control net's (larger: its points stand off the surface) apart.
        if (ON_BoundingBox net = s->BoundingBox(); net.IsValid()) r.set("control_net_box", boxInfo(net));
        r.set("vertices", Info::of(int(s->VertexCount())));
        r.set("faces", Info::of(int(s->FaceCount())));
        r.set("edges", Info::of(int(s->EdgeCount())));
        r.set("closed", Info::of(s->IsSolid()));
        // Batch 32A (docs/commands/ai_native_features.md): area and, closed, volume of the smooth surface, measured on
        // its mesh as drawn (each vertex on the limit surface; the chords make it a little smaller, well under 0.1 %).
        const ON_Mesh smooth = subdSurfaceMesh(*s);
        if (smooth.FaceCount() > 0) {
            r.set("area", Info::of(meshArea(smooth)));
            if (s->IsSolid()) r.set("volume", Info::of(std::abs(meshVolume(smooth))));
        }
        if (measureForm) r.set("openings", openingsInfo(openingsOf(o.geometry)));  // card 39J2: open rims and recess mouths (cups), counted
        if (measureForm) addSubDQuality(o, r, tol);  // card 34C (batch 35: and the NURBS form's seams): extraordinary points, edges by kind, face groups
    } else if (const auto* p = ON_Point::Cast(&g)) {
        r.set("point", Info::of(p->point));
    } else if (const auto* pc = ON_PointCloud::Cast(&g)) {
        r.set("points", Info::of(pc->PointCount()));
    } else if (const auto* d = ON_TextDot::Cast(&g)) {
        r.set("text", Info::of(utf8(d->PrimaryText())));
        r.set("point", Info::of(d->CenterPoint()));
    } else if (const auto* h = ON_Hatch::Cast(&g)) {
        // Batch 32D (docs/commands/ai_native_features.md): a hatch's pattern, scale, angle and area.
        const int pi = h->PatternIndex();
        const bool known = pi >= 0 && pi < int(doc.hatchPatterns().size());
        r.set("pattern", Info::of(known ? utf8(ON_wString(doc.hatchPattern(pi).Name())) : std::string()));
        r.set("pattern_scale", Info::of(h->PatternScale()));
        r.set("pattern_angle_degrees", Info::of(h->PatternRotation() * 180.0 / ON_PI));
        r.set("loops", Info::of(h->LoopCount()));
        r.set("area", Info::of(hatchArea(*h)));
        r.set("plane_normal", Info::of(h->Plane().zaxis));
    } else if (const auto* a = ON_Annotation::Cast(&g)) {
        if (const auto* dim = ON_Dimension::Cast(&g)) {
            // Batch 30C: a dimension's measured value and the text it shows (its style's units and rounding).
            const char* type = "dimension";
            switch (a->Type()) {
            case ON::AnnotationType::Aligned: type = "aligned"; break;
            case ON::AnnotationType::Rotated: type = "linear"; break;
            case ON::AnnotationType::Angular:
            case ON::AnnotationType::Angular3pt: type = "angular"; break;
            case ON::AnnotationType::Radius: type = "radius"; break;
            case ON::AnnotationType::Diameter: type = "diameter"; break;
            case ON::AnnotationType::Ordinate: type = "ordinate"; break;
            default: break;
            }
            r.set("dimension", Info::of(type));
            const bool angular = std::string(type) == "angular";
            r.set("value", Info::of(angular ? dim->Measurement() * 180 / ON_PI : dim->Measurement()));
            if (angular) r.set("value_units", Info::of("degrees"));
            const std::string shown = anyDimensionDrawing(g, doc.effectiveDimStyle(*a)).text;
            if (!shown.empty()) r.set("shows", Info::of(shown));
        }
        r.set("text", Info::of(utf8(a->PlainText())));
        r.set("position", Info::of(a->Plane().origin));
        r.set("height", Info::of(textHeight(*a, doc.effectiveDimStyle(*a))));
    } else if (const ON_InstanceRef* ir = instanceRef(o)) {
        const BlockDefinition* def = doc.block(ir->m_instance_definition_uuid);
        r.set("block", Info::of(def ? def->name : std::string()));
        r.set("insertion_point", Info::of(ir->m_xform * ON_3dPoint::Origin));
        std::vector<Info> rows;
        for (int i = 0; i < 4; ++i) rows.push_back(Info::listOf({Info::of(ir->m_xform[i][0]), Info::of(ir->m_xform[i][1]),
                                                                  Info::of(ir->m_xform[i][2]), Info::of(ir->m_xform[i][3])}));
        r.set("transform", Info::listOf(std::move(rows)));
    }
    if (arch::isArch(o)) r.set("arch", arch::details(doc, o));  // card 35A: an architecture object's kind and parameters
    // Card 50B: a placed component's (or a 35A door's or window's) placement: type, host, s / z / piece / level ...
    if (Info pl = place::details(doc, o); pl.kind == Info::Kind::Map) r.set("placement", std::move(pl));
    if (place::isHost(o)) r.set("openings_placed", Info::of(int(place::componentsOn(doc, o.id).size())));
    return r;
}

// Batch 27A (docs/commands/mcp_ai_modeling.md): the same point as list_faces' 'point', for a click by index.
// Batch 32B (docs/commands/ai_native_features.md): what core/Features reads faces and edges with (ObjectInfo.h).
const ON_Brep* polysurfaceOf(const Object& o, std::unique_ptr<ON_Brep>& holder) { return brepOf(o, holder); }
bool edgeFacesTangent(const ON_Brep& b, int edge) { return edge >= 0 && edge < b.m_E.Count() && edgeTangent(b, b.m_E[edge]); }
ON_3dVector outwardNormalAt(const ON_Brep& b, int face, double u, double v) { return faceNormal(b, b.m_F[face], u, v); }
ON_2dPoint faceMiddleUv(const ON_Brep& b, int face) { return faceMiddle(b, b.m_F[face]); }

ON_3dPoint faceMiddlePoint(const ON_Brep& b, int face)
{
    if (face < 0 || face >= b.m_F.Count()) return ON_3dPoint::UnsetPoint;
    const ON_BrepFace& f = b.m_F[face];
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return ON_3dPoint::UnsetPoint;
    const ON_2dPoint mid = faceMiddle(b, f);
    return s->PointAt(mid.x, mid.y);
}

// ---- list_faces / list_edges -------------------------------------------------------------------------------------

namespace {

// Batch 30C: the parts of a polysurface a filter leaves, in the order listed (all when there is no filter); `distance`
// filled for `near`. Empty with `why` for a bad normal.
std::vector<int> filteredParts(const ON_Brep& b, bool faces, const PartsFilter& filter, std::vector<double>& distance, std::string& why)
{
    const int total = faces ? b.m_F.Count() : b.m_E.Count();
    std::vector<int> listed;
    std::optional<ON_3dVector> dir = filter.normal;
    if (dir && !dir->Unitize()) {
        why = "normal is a direction: [x, y, z], not all 0 (e.g. [0, 0, 1] for faces facing up).";
        return listed;
    }
    std::vector<ON_3dPoint> where(size_t(total), ON_3dPoint::UnsetPoint);
    std::vector<ON_3dVector> normals(size_t(total), ON_3dVector::ZeroVector);
    auto faceAt = [&](int fi, ON_3dPoint& p, ON_3dVector& n) {
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Surface* s = f.SurfaceOf();
        if (!s) return;
        const ON_2dPoint mid = faceMiddle(b, f);
        p = s->PointAt(mid.x, mid.y);
        n = faceNormal(b, f, mid.x, mid.y);
    };
    for (int i = 0; i < total; ++i) {
        if (faces) {
            faceAt(i, where[size_t(i)], normals[size_t(i)]);
            continue;
        }
        const ON_BrepEdge& e = b.m_E[i];
        where[size_t(i)] = e.PointAt(e.Domain().Mid());
        ON_3dVector sum = ON_3dVector::ZeroVector;
        for (int k = 0; k < e.m_ti.Count(); ++k) {
            const ON_BrepTrim& t = b.m_T[e.m_ti[k]];
            if (t.m_li < 0) continue;
            const ON_BrepFace& f = b.m_F[b.m_L[t.m_li].m_fi];
            if (!f.SurfaceOf()) continue;
            // The trim's own surface parameters at its middle (openNURBS has no closest point on a surface).
            const ON_2dPoint uv = t.PointAt(t.Domain().Mid());
            sum += faceNormal(b, f, uv.x, uv.y);
        }
        normals[size_t(i)] = unit(sum);
    }
    const double angle = std::clamp(filter.angle, 0.0, 180.0);
    const double cosMin = std::cos(angle * ON_PI / 180) - 1e-9;
    for (int i = 0; i < total; ++i) {
        if (dir && !(normals[size_t(i)] * *dir >= cosMin)) continue;
        if (filter.only && !std::binary_search(filter.only->begin(), filter.only->end(), i)) continue;  // card 35L-B: where=
        listed.push_back(i);
    }
    distance.assign(size_t(total), 0);
    if (filter.near) {
        for (int i : listed) distance[size_t(i)] = where[size_t(i)].IsValid() ? where[size_t(i)].DistanceTo(*filter.near) : ON_DBL_MAX;
        std::stable_sort(listed.begin(), listed.end(), [&](int a, int c) { return distance[size_t(a)] < distance[size_t(c)]; });
        listed.resize(std::min(listed.size(), size_t(std::clamp(filter.count, 1, kMaxRows))));
    }
    return listed;
}

// Card 35L-B (docs/commands/ai_modeling_logic.md): a row's condition to find it again after edits (where=).
Info findAgainInfo(const FindAgain& f)
{
    Info r = Info::mapOf();
    r.set("where", f.where);
    r.set("says", Info::of(f.says));
    if (!f.unique) r.set("note", Info::of("other parts lie at the same place: this condition finds them too"));
    return r;
}

std::string filterText(const PartsFilter& filter, int matchedByNormal, int total)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", std::clamp(filter.angle, 0.0, 180.0));
    std::string how;
    if (filter.normal)
        how = std::string("facing within ") + buf + " degrees of the normal given (" + std::to_string(matchedByNormal) + " of " +
              std::to_string(total) + ")";
    if (filter.near)
        how += std::string(how.empty() ? "" : "; ") + "nearest the point first, at most " + std::to_string(std::clamp(filter.count, 1, kMaxRows));
    return how;
}

}  // namespace


Info listFaces(const Document& doc, const Object& o, int from, int limit, const PartsFilter& filter)
{
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* bp = brepOf(o, holder);
    if (!bp) return notPolysurface(o);
    const ON_Brep& b = *bp;
    const double tol = doc.absoluteTolerance();
    const int total = b.m_F.Count();
    std::vector<double> distance;
    std::string why;
    PartsFilter byNormal = filter;
    byNormal.near.reset();
    const std::vector<int> listed = filteredParts(b, true, filter, distance, why);
    if (!why.empty()) {
        Info e = Info::mapOf();
        e.set("error", Info::of(why));
        return e;
    }
    const int shown = int(listed.size());
    from = std::clamp(from, 0, shown);
    limit = std::clamp(limit, 1, kMaxRows);
    const int to = std::min(shown, from + limit);
    std::vector<char> tangent(size_t(b.m_E.Count()), 0);
    std::vector<char> tangentDone(size_t(b.m_E.Count()), 0);
    auto tangentOf = [&](int ei) {
        if (!tangentDone[size_t(ei)]) tangentDone[size_t(ei)] = 1, tangent[size_t(ei)] = edgeTangent(b, b.m_E[ei]);
        return bool(tangent[size_t(ei)]);
    };
    const FeatureSet features = recognizeFeatures(b, tol);  // batch 32B
    const auto again = brepWhereCache(b, true, tol);        // card 35L-B: each row's find_again
    int flipSign = 0;  // batch 34A: outwardSign(b), found once when needed
    const auto names = partNamesOf(o, tol);  // card 60A
    std::vector<Info> rows;
    for (int j = from; j < to; ++j) {
        const int fi = listed[size_t(j)];
        const ON_BrepFace& f = b.m_F[fi];
        Info row = Info::mapOf();
        row.set("index", Info::of(fi));
        if (names && fi < int(names->faces.size())) {  // card 60A: its lasting names
            const FaceName& n = names->faces[size_t(fi)];
            row.set("name", Info::of(n.alias));
            row.set("long_name", Info::of(n.full));
            if (!n.mergedFrom.empty()) {
                std::vector<Info> m;
                for (const std::string& x : n.mergedFrom) m.push_back(Info::of(x));
                row.set("merged_from", Info::listOf(std::move(m)));
            }
        }
        const ON_Surface* s = f.SurfaceOf();
        const FaceShape shape = s ? shapeOf(*s, tol) : FaceShape{"freeform"};
        // Batch 34A (docs/commands/ai_freeform.md): a free-form face FilletEdge made is a fillet (core/Features says what
        // is a fillet) with its radius (its own smallest radius of curvature: the rolling ball's; a variable one's ends
        // from the feature), and a free-form face says how it is curved.
        FaceCurvature c;
        if (shape.type == "freeform" && s) {
            if (!flipSign) flipSign = outwardSign(b);
            c = faceCurvature(b, fi, 8, 0, flipSign);
        }
        const int feat = features.featureOfFace[size_t(fi)];
        const bool filletHere = features.filletFace[size_t(fi)];
        if (shape.type == "freeform" && filletHere) {
            row.set("type", Info::of("fillet"));
            row.set("surface", Info::of("freeform"));
            const Feature* fe = feat >= 0 ? &features.features[size_t(feat)] : nullptr;
            const bool variable = fe && fe->faces.size() == 1 && fe->info.get("radius_start");
            if (variable) {
                for (const char* k : {"radius_start", "radius_end", "start", "end"})
                    if (const Info* v = fe->info.get(k)) row.set(k, *v);
            } else if (c.measured && c.radiusMin > 0) {
                row.set("radius", Info::of(c.radiusMin));
            }
        } else {
            row.set("type", Info::of(shape.type));
        }
        if (shape.type == "freeform" && s) {
            if (c.measured) {
                Info k = Info::mapOf();
                k.set("shape", Info::of(c.shape));
                k.set("gaussian_sign", Info::of(c.gaussianSign));
                k.set("radius_min", Info::of(c.radiusMin));
                if (c.radiusMax > 0) k.set("radius_max", Info::of(c.radiusMax));
                else k.set("radius_max", Info::of("flat in some direction"));
                if (c.signChanges) k.set("sign_changes", Info::of(c.signChanges));
                row.set("curvature", k);
            }
        }
        if (shape.radius > 0) row.set("radius", Info::of(shape.radius));
        if (shape.minorRadius > 0) row.set("minor_radius", Info::of(shape.minorRadius));
        if (shape.centre.IsValid()) row.set(shape.type == "cone" ? "apex" : "centre", Info::of(shape.centre));
        if (!shape.axis.IsZero()) row.set("axis", Info::of(unit(shape.axis)));
        const ON_2dPoint mid = faceMiddle(b, f);
        if (s) {
            row.set("point", Info::of(s->PointAt(mid.x, mid.y)));
            row.set("normal", Info::of(faceNormal(b, f, mid.x, mid.y)));
        }
        std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
        if (one) {
            row.set("area", Info::of(brepArea(*one).value));
            ON_BoundingBox fb = tightBoxIn({one.get()}, ON_Plane::World_xy);
            if (!fb.IsValid()) fb = one->BoundingBox();
            Info bi = boxInfo(fb);
            row.set("box", bi);
        }
        // Edges first, so the neighbours know which meet tangent.
        for (int li = 0; li < f.LoopCount(); ++li)
            if (const ON_BrepLoop* l = f.Loop(li))
                for (int ti = 0; ti < l->TrimCount(); ++ti)
                    if (const ON_BrepTrim* t = l->Trim(ti); t && t->m_ei >= 0) tangentOf(t->m_ei);
        std::vector<int> next, tangentNext;
        neighboursOf(b, fi, tangent, next, tangentNext);
        std::vector<Info> n, tn;
        for (int k : next) n.push_back(Info::of(k));
        for (int k : tangentNext) tn.push_back(Info::of(k));
        row.set("neighbours", Info::listOf(std::move(n)));
        row.set("tangent_neighbours", Info::listOf(std::move(tn)));
        {
            // Batch 32B (docs/commands/ai_native_features.md): one recognizer says what is a fillet (core/Features): a
            // plain side cylinder of a filleted boss is not one. The chain is the fillet feature's faces (the tangent
            // fillet faces joined to it), and 'feature' the list_features number listing the face.
            const bool fillet = features.filletFace[size_t(fi)];
            row.set("fillet", Info::of(fillet));
            const int k = features.featureOfFace[size_t(fi)];
            if (fillet && k >= 0 && features.features[size_t(k)].faces.size() > 1) {
                std::vector<Info> c;
                for (int x : features.features[size_t(k)].faces) c.push_back(Info::of(x));
                row.set("fillet_chain", Info::listOf(std::move(c)));
            }
            if (k >= 0) row.set("feature", Info::of(k));
        }
        row.set("find_again", findAgainInfo(brepFindAgain(b, true, fi, again)));
        if (filter.near) row.set("distance", Info::of(distance[size_t(fi)]));
        rows.push_back(std::move(row));
    }
    Info r = Info::mapOf();
    r.set("id", Info::of(double(o.id)));
    r.set("faces_total", Info::of(total));
    if (filter.any()) {
        std::vector<double> d2;
        std::string w2;
        r.set("filter", Info::of(filterText(filter, int(filteredParts(b, true, byNormal, d2, w2).size()), total)));
        r.set("matched", Info::of(shown));
    }
    r.set("from", Info::of(from));
    r.set("faces", Info::listOf(std::move(rows)));
    if (to < shown) r.set("next", Info::of(to));
    r.set("note", pageNote(shown, from, to - from, "face"));
    return r;
}

Info listEdges(const Document& doc, const Object& o, int from, int limit, const PartsFilter& filter)
{
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* bp = brepOf(o, holder);
    if (!bp) return notPolysurface(o);
    const ON_Brep& b = *bp;
    const double tol = doc.absoluteTolerance();
    const int total = b.m_E.Count();
    std::vector<double> distance;
    std::string why;
    PartsFilter byNormal = filter;
    byNormal.near.reset();
    const std::vector<int> listed = filteredParts(b, false, filter, distance, why);
    if (!why.empty()) {
        Info e = Info::mapOf();
        e.set("error", Info::of(why));
        return e;
    }
    const int shown = int(listed.size());
    from = std::clamp(from, 0, shown);
    limit = std::clamp(limit, 1, kMaxRows);
    const int to = std::min(shown, from + limit);
    std::vector<Info> rows;
    bool sizeKnown = false;
    double modelSize = 0;
    const auto again = brepWhereCache(b, false, tol);  // card 35L-B: each row's find_again
    const auto names = partNamesOf(o, tol);            // card 60A: named by their faces
    const std::vector<EdgeName> edgeNamesNow = names ? edgeNames(b, *names) : std::vector<EdgeName>{};
    for (int j = from; j < to; ++j) {
        const int ei = listed[size_t(j)];
        const ON_BrepEdge& e = b.m_E[ei];
        Info row = Info::mapOf();
        row.set("index", Info::of(ei));
        if (ei < int(edgeNamesNow.size())) {
            row.set("name", Info::of(edgeNamesNow[size_t(ei)].alias));
            row.set("long_name", Info::of(edgeNamesNow[size_t(ei)].full));
        }
        ON_Arc arc;
        if (e.IsLinear(tol)) {
            row.set("type", Info::of("line"));
        } else if (e.IsArc(nullptr, &arc, tol)) {
            row.set("type", Info::of("arc"));
            row.set("centre", Info::of(arc.Center()));
            row.set("radius", Info::of(arc.Radius()));
            if (arc.IsCircle()) row.set("full_circle", Info::of(true));
        } else {
            row.set("type", Info::of("curve"));
        }
        row.set("start", Info::of(e.PointAtStart()));
        row.set("end", Info::of(e.PointAtEnd()));
        row.set("length", Info::of(arcLength(e, e.Domain()[0], e.Domain()[1])));
        std::set<int> faces;
        for (int k = 0; k < e.m_ti.Count(); ++k) {
            const ON_BrepTrim& t = b.m_T[e.m_ti[k]];
            if (t.m_li >= 0) faces.insert(b.m_L[t.m_li].m_fi);
        }
        std::vector<Info> fl;
        for (int f : faces) fl.push_back(Info::of(f));
        row.set("faces", Info::listOf(std::move(fl)));
        row.set("tangent", Info::of(edgeTangent(b, e)));
        row.set("open", Info::of(e.m_ti.Count() == 1));
        // Batch 34A (docs/commands/ai_freeform.md): how the faces meet here, G0 / G1 / G2, with the largest angle between
        // them and the curvature difference across (a share of the larger; check continuity gives where).
        if (e.m_ti.Count() == 2) {
            QualityLimits lim;
            lim.distance = std::max(10 * tol, 1e-9);
            if (!sizeKnown) {
                const ON_BoundingBox bb = b.BoundingBox();
                modelSize = bb.IsValid() ? bb.Diagonal().Length() : 0;
                sizeKnown = true;
            }
            lim.size = modelSize;
            const SeamQuality q = edgeQuality(b, ei, lim, 9);
            if (q.measured) {
                row.set("continuity", Info::of(q.level));
                row.set("angle_degrees", Info::of(q.angle));
                row.set("curvature_difference", Info::of(q.curvature));
            }
        }
        row.set("find_again", findAgainInfo(brepFindAgain(b, false, ei, again)));
        if (filter.near) row.set("distance", Info::of(distance[size_t(ei)]));
        rows.push_back(std::move(row));
    }
    Info r = Info::mapOf();
    r.set("id", Info::of(double(o.id)));
    r.set("edges_total", Info::of(total));
    if (filter.any()) {
        std::vector<double> d2;
        std::string w2;
        r.set("filter", Info::of(filterText(filter, int(filteredParts(b, false, byNormal, d2, w2).size()), total)));
        r.set("matched", Info::of(shown));
    }
    r.set("from", Info::of(from));
    r.set("edges", Info::listOf(std::move(rows)));
    if (to < shown) r.set("next", Info::of(to));
    r.set("note", pageNote(shown, from, to - from, "edge"));
    return r;
}

}  // namespace dn
