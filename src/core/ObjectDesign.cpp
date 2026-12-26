// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 32C (docs/commands/ai_native_features.md): see ObjectDesign.h.
#include "core/ObjectDesign.h"
#include "core/Pattern.h"  // card 63A

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <mutex>
#include <set>

#include "core/Boolean.h"
#include "core/ClosestBetween.h"
#include "core/History.h"
#include "core/LayerNames.h"
#include "core/Cloner.h"  // card 62E
#include "core/Fields.h"  // card 62D
#include "core/Generators.h"  // card CODEGEN
#include "core/Modifiers.h"  // card 62A
#include "core/NodeTools.h"  // card TOOL-IF
#include "core/Measure.h"
#include "core/SubDRegions.h"
#include "core/arch/ArchObject.h"  // card 37E: find_objects kind= takes architecture kinds

namespace dn {

namespace {

// DNURBS's application id for its user data (the same as History's and the cage's).
const ON_UUID kDnurbsApp = ON_UuidFromString("6b0f2c71-3c55-4d7e-9a43-1e5d2b8c4a01");

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimmed(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string uuidText(const ON_UUID& id)
{
    char buf[40] = {};
    ON_UuidToString(id, buf);
    return buf;
}

const ON_Brep* brepOf(const ON_Geometry& g, std::unique_ptr<ON_Brep>& holder)
{
    if (const auto* b = ON_Brep::Cast(&g)) return b;
    if (const auto* x = ON_Extrusion::Cast(&g)) {
        holder.reset(x->BrepForm());
        return holder.get();
    }
    if (const auto* s = ON_Surface::Cast(&g)) {
        holder.reset(s->BrepForm());
        return holder.get();
    }
    return nullptr;
}

// ---- a face's trimmed region in its surface's (u, v), as polygons (as ObjectInfo's list_faces does)
std::vector<std::vector<ON_2dPoint>> loopPolygons(const ON_BrepFace& f)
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
        if (poly.size() >= 3) out.push_back(std::move(poly));
    }
    return out;
}

bool insideLoops(const std::vector<std::vector<ON_2dPoint>>& loops, const ON_2dPoint& p)
{
    if (loops.empty()) return true;
    bool in = false;
    for (const auto& poly : loops)
        for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
            if (((poly[i].y > p.y) != (poly[j].y > p.y)) &&
                p.x < (poly[j].x - poly[i].x) * (p.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
                in = !in;
    return in;
}

// What relations needs of one face: its kind and shape, its middle and outward normal there, points spread over it, its
// area, and its trimmed region (to tell whether a point lies on it).
struct FaceGeo {
    int index = -1;
    std::string type;  // plane, cylinder, cone, sphere, torus, freeform
    ON_3dPoint mid = ON_3dPoint::UnsetPoint;
    ON_3dVector normal = ON_3dVector::ZeroVector;  // outward, at mid
    ON_Plane plane;
    ON_3dPoint centre = ON_3dPoint::UnsetPoint;  // sphere, torus: centre; cylinder, cone: a point on the axis
    ON_3dVector axis = ON_3dVector::ZeroVector;
    double radius = 0;
    double area = 0;
    std::vector<ON_3dPoint> samples;
    std::vector<std::vector<ON_2dPoint>> loops;
    const ON_Surface* surface = nullptr;
};

ON_3dVector outward(const ON_Brep& b, const ON_BrepFace& f, double u, double v)
{
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return ON_3dVector::ZeroVector;
    ON_3dVector n = s->NormalAt(u, v);
    if (f.m_bRev) n = -n;
    if (b.IsSolid() && b.SolidOrientation() == -1) n = -n;
    n.Unitize();
    return n;
}

FaceGeo faceGeo(const ON_Brep& b, int fi, double tol)
{
    FaceGeo g;
    g.index = fi;
    const ON_BrepFace& f = b.m_F[fi];
    const ON_Surface* s = f.SurfaceOf();
    g.surface = s;
    if (!s) return g;
    g.loops = loopPolygons(f);
    ON_Interval du = f.Domain(0), dv = f.Domain(1);
    {
        double lo[2] = {ON_DBL_MAX, ON_DBL_MAX}, hi[2] = {-ON_DBL_MAX, -ON_DBL_MAX};
        for (const auto& poly : g.loops)
            for (const ON_2dPoint& p : poly)
                for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
        if (hi[0] > lo[0] && hi[1] > lo[1]) du.Set(lo[0], hi[0]), dv.Set(lo[1], hi[1]);
    }
    constexpr int kGrid = 9;
    ON_2dPoint best(du.Mid(), dv.Mid());
    double bestD = -1;
    for (int i = 0; i < kGrid; ++i)
        for (int j = 0; j < kGrid; ++j) {
            const ON_2dPoint p(du.ParameterAt((i + 0.5) / kGrid), dv.ParameterAt((j + 0.5) / kGrid));
            if (!insideLoops(g.loops, p)) continue;
            g.samples.push_back(s->PointAt(p.x, p.y));
            const double d = std::min(std::min(i, kGrid - 1 - i), std::min(j, kGrid - 1 - j));
            if (d > bestD) bestD = d, best = p;
        }
    g.mid = s->PointAt(best.x, best.y);
    g.normal = outward(b, f, best.x, best.y);
    ON_Plane pl;
    ON_Sphere sph;
    ON_Cylinder cyl;
    ON_Cone cone;
    ON_Torus tor;
    if (s->IsPlanar(&pl, tol)) {
        g.type = "plane";
        g.plane = ON_Plane(g.mid, g.normal);
    } else if (s->IsSphere(&sph, tol)) {
        g.type = "sphere", g.radius = sph.Radius(), g.centre = sph.Center();
    } else if (s->IsCylinder(&cyl, tol)) {
        g.type = "cylinder", g.radius = cyl.circle.Radius(), g.axis = cyl.Axis(), g.centre = cyl.circle.Center();
    } else if (s->IsCone(&cone, tol)) {
        g.type = "cone", g.axis = cone.Axis(), g.centre = cone.ApexPoint();
    } else if (s->IsTorus(&tor, tol)) {
        g.type = "torus", g.radius = tor.major_radius, g.centre = tor.Center(), g.axis = tor.plane.zaxis;
    } else {
        g.type = "freeform";
    }
    g.axis.Unitize();
    if (std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false)); one) g.area = brepArea(*one).value;
    return g;
}

std::vector<FaceGeo> facesOf(const ON_Brep& b, double tol)
{
    std::vector<FaceGeo> out;
    for (int i = 0; i < b.m_F.Count() && i < 2000; ++i) out.push_back(faceGeo(b, i, tol));
    return out;
}

// The (u, v) on the surface nearest `p`: the nearest of a coarse grid, then Gauss-Newton steps (openNURBS has no
// closest point on a surface of its own).
bool closestUV(const ON_Surface& s, const ON_3dPoint& p, double& u, double& v)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    constexpr int kGrid = 12;
    double best = ON_DBL_MAX;
    for (int i = 0; i <= kGrid; ++i)
        for (int j = 0; j <= kGrid; ++j) {
            const double a = du.ParameterAt(double(i) / kGrid), b = dv.ParameterAt(double(j) / kGrid);
            const double d = s.PointAt(a, b).DistanceTo(p);
            if (d < best) best = d, u = a, v = b;
        }
    bool repicked = false;
    for (int it = 0; it < 40; ++it) {
        ON_3dPoint q;
        ON_3dVector su, sv;
        if (!s.Ev1Der(u, v, q, su, sv)) return false;
        const ON_3dVector w = p - q;
        // Card 39B2: on a pole (one parameter's derivative 0: a revolved disc's middle), which way to go is set by that
        // parameter, not by a step: it is picked again, the one whose point a little off the pole is nearest.
        if (it < 2 && !repicked) {
            const double lu = su.Length(), lv = sv.Length();
            for (int k = 0; k < 2; ++k) {
                const bool onU = k == 0;  // u's derivative 0: pick u again
                if (!((onU ? lu : lv) < 1e-9 * std::max(lu, lv))) continue;
                const ON_Interval& other = onU ? dv : du;
                const double at = onU ? v : u, off = 1e-3 * other.Length();
                const double moved = std::clamp(at + (at - other.Min() < other.Max() - at ? off : -off), other.Min(), other.Max());
                const ON_Interval& mine = onU ? du : dv;
                double bestD = ON_DBL_MAX, bestT = onU ? u : v;
                for (int i = 0; i <= 72; ++i) {
                    const double t = mine.ParameterAt(i / 72.0);
                    const double d = (onU ? s.PointAt(t, moved) : s.PointAt(moved, t)).DistanceTo(p);
                    if (d < bestD) bestD = d, bestT = t;
                }
                (onU ? u : v) = bestT;
                repicked = true;
            }
            if (repicked) continue;  // the derivatives again, at the new parameter
        }
        // Card 39B2: damped (Levenberg-Marquardt), so a step from a pole goes on instead of stopping there. A revolved
        // disc's middle (a closed profile's bottom on the axis) has su = 0: undamped, det was 0 and the grid's pole point
        // was kept, so points near the middle were "not on the face" (a lamp's 154 mm2 stem top on the shade's bottom
        // gave a contact of 22.7).
        const double mu = 1e-6 * (su * su + sv * sv) + 1e-300;
        const double a = su * su + mu, b = su * sv, c = sv * sv + mu, r1 = su * w, r2 = sv * w;
        const double det = a * c - b * b;
        if (std::fabs(det) < 1e-30) break;
        const double dU = (c * r1 - b * r2) / det, dV = (a * r2 - b * r1) / det;
        u = std::clamp(u + dU, du.Min(), du.Max());
        v = std::clamp(v + dV, dv.Min(), dv.Max());
        if (std::fabs(dU) < 1e-12 * (1 + du.Length()) && std::fabs(dV) < 1e-12 * (1 + dv.Length())) break;
    }
    return true;
}

// Whether `p` lies on the face (within tol of its surface, inside its trims).
bool onFace(const FaceGeo& f, const ON_3dPoint& p, double tol)
{
    if (!f.surface) return false;
    double u = 0, v = 0;
    if (f.type == "plane") {
        if (std::fabs(f.normal * (p - f.mid)) > tol) return false;
    }
    if (!closestUV(*f.surface, p, u, v)) return false;
    if (f.surface->PointAt(u, v).DistanceTo(p) > tol) return false;
    return insideLoops(f.loops, ON_2dPoint(u, v));
}

// The share of a's points that lie on b.
double shareOn(const FaceGeo& a, const FaceGeo& b, double tol)
{
    if (a.samples.empty()) return 0;
    int n = 0;
    for (const ON_3dPoint& p : a.samples) n += onFace(b, p, tol) ? 1 : 0;
    return double(n) / double(a.samples.size());
}

// The area two faces share where they lie on each other (N-G2): a dense grid over the smaller face, the share of it that
// lies on the larger, times the smaller's area. The 9 x 9 grid of shareOn is too coarse for a small face on a large one
// (a 60 x 60 leg under a 1400 x 800 top: one or two of the top's 81 points land on the leg, 13827 instead of 3600).
double sharedArea(const FaceGeo& a, const FaceGeo& b, double tol)
{
    const FaceGeo& small = a.area <= b.area ? a : b;
    const FaceGeo& large = a.area <= b.area ? b : a;
    if (!small.surface) return 0;
    ON_Interval du = small.surface->Domain(0), dv = small.surface->Domain(1);
    {
        double lo[2] = {ON_DBL_MAX, ON_DBL_MAX}, hi[2] = {-ON_DBL_MAX, -ON_DBL_MAX};
        for (const auto& poly : small.loops)
            for (const ON_2dPoint& p : poly)
                for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
        if (hi[0] > lo[0] && hi[1] > lo[1]) du.Set(lo[0], hi[0]), dv.Set(lo[1], hi[1]);
    }
    constexpr int kGrid = 40;
    // Each grid cell weighted by its area on the surface (a plane's parameters need not be even).
    double inside = 0, on = 0;
    for (int i = 0; i < kGrid; ++i)
        for (int j = 0; j < kGrid; ++j) {
            const double u = du.ParameterAt((i + 0.5) / kGrid), v = dv.ParameterAt((j + 0.5) / kGrid);
            if (!insideLoops(small.loops, ON_2dPoint(u, v))) continue;
            ON_3dPoint q;
            ON_3dVector su, sv;
            if (!small.surface->Ev1Der(u, v, q, su, sv)) continue;
            const double w = ON_CrossProduct(su, sv).Length();
            inside += w;
            if (onFace(large, q, tol)) on += w;
        }
    return inside > 0 ? small.area * on / inside : 0;
}

// The distance between two lines (a point and a unit direction each); assumes them parallel.
double lineDistance(const ON_3dPoint& p, const ON_3dVector& d, const ON_3dPoint& q)
{
    const ON_3dVector w = q - p;
    return (w - (w * d) * d).Length();
}

bool parallel(const ON_3dVector& a, const ON_3dVector& b, double cosTol) { return std::fabs(a * b) >= cosTol; }

bool hasAxis(const FaceGeo& f) { return f.type == "cylinder" || f.type == "cone" || f.type == "torus"; }

Info facePair(int fa, int fb)
{
    Info r = Info::mapOf();
    r.set("face_a", Info::of(fa));
    r.set("face_b", Info::of(fb));
    return r;
}

std::string fmt(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", sig6(v));
    return buf;
}
std::string fmtPoint(const ON_3dPoint& p) { return "(" + fmt(p.x) + ", " + fmt(p.y) + ", " + fmt(p.z) + ")"; }

std::string label(const Object& o)
{
    std::string s = std::to_string(o.id);
    if (!o.name.empty()) s += " '" + o.name + "'";
    return s;
}

// ---- 3dm: DNURBS's user data on the attributes ------------------------------------------------------------------

void writeStrings(ON_BinaryArchive& a, const std::vector<std::string>& v, bool& ok)
{
    ok = ok && a.WriteInt(int(v.size()));
    for (const std::string& s : v) ok = ok && a.WriteString(ON_String(s.c_str()));
}
bool readString(ON_BinaryArchive& a, std::string& out)
{
    ON_String s;
    if (!a.ReadString(s)) return false;
    out = s.Array() ? s.Array() : "";
    return true;
}
void readStrings(ON_BinaryArchive& a, std::vector<std::string>& v, bool& ok)
{
    int n = 0;
    ok = ok && a.ReadInt(&n) && n >= 0 && n < 100000;
    for (int i = 0; ok && i < n; ++i) {
        std::string s;
        ok = readString(a, s);
        v.push_back(s);
    }
}

class DesignData : public ON_UserData {
    ON_OBJECT_DECLARE(DesignData);

public:
    DesignData()
    {
        m_userdata_uuid = DesignData::m_DesignData_class_rtti.Uuid();
        m_application_uuid = kDnurbsApp;
        m_userdata_copycount = 1;
    }
    DesignData(const DesignData& o) : ON_UserData(o), tags(o.tags), faces(o.faces), madeBy(o.madeBy), names(o.names), stack(o.stack) {}
    DesignData& operator=(const DesignData& o)
    {
        if (this != &o) {
            ON_UserData::operator=(o);
            tags = o.tags, faces = o.faces, madeBy = o.madeBy, names = o.names, stack = o.stack;
        }
        return *this;
    }
    bool GetDescription(ON_wString& d) override
    {
        d = L"Sophicfire tags, face names and provenance";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override
    {
        // 1.1 (card 60A): the faces' lasting names after the rest (1.0 readers stop before them). 1.2 (card 62A): the
        // modifier stack after them (the base and the layers; 1.1 readers stop before it).
        if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 2)) return false;
        bool ok = true;
        writeStrings(a, tags, ok);
        ok = ok && a.WriteInt(int(faces.size()));
        for (const auto& [i, l] : faces) {
            ok = ok && a.WriteInt(i) && a.WriteString(ON_String(l.name.c_str()));
            writeStrings(a, l.tags, ok);
            ok = ok && a.WritePoint(l.where) && a.WriteVector(l.normal);
        }
        ok = ok && a.WriteBool(bool(madeBy));
        if (madeBy) {
            const MadeBy& m = *madeBy;
            ok = ok && a.WriteString(ON_String(m.command.c_str()));
            writeStrings(a, m.input, ok);
            ok = ok && a.WriteInt(int(m.options.size()));
            for (const auto& [k, v] : m.options) ok = ok && a.WriteString(ON_String(k.c_str())) && a.WriteString(ON_String(v.c_str()));
            ok = ok && a.WriteInt(int(m.from.size()));
            for (size_t i = 0; i < m.from.size(); ++i)
                ok = ok && a.WriteUuid(m.from[i]) && a.WriteString(ON_String(i < m.fromCommand.size() ? m.fromCommand[i].c_str() : ""));
            writeStrings(a, m.changedBy, ok);
        }
        ok = ok && a.WriteBool(bool(names));
        if (names) {
            const PartNames& n = *names;
            ok = ok && a.WriteInt(int(n.faces.size()));
            for (const FaceName& f : n.faces) {
                ok = ok && a.WriteString(ON_String(f.alias.c_str())) && a.WriteString(ON_String(f.full.c_str()));
                writeStrings(a, f.mergedFrom, ok);
            }
            ok = ok && a.WriteInt(int(n.gone.size()));
            for (const GoneName& g : n.gone) {
                writeStrings(a, {g.alias, g.full, g.step, g.why, g.type}, ok);
                ok = ok && a.WritePoint(g.where) && a.WriteVector(g.normal) && a.WriteDouble(g.area);
            }
            ok = ok && a.WriteInt(n.holes) && a.WriteInt(n.fillets) && a.WriteInt(n.chamfers);
        }
        ok = ok && a.WriteBool(bool(stack));  // card 62A (1.2)
        if (stack) ok = ok && writeModifierStack(a, *stack);
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        bool ok = major == 1;
        std::vector<std::string> t;
        std::map<int, FaceLabel> f;
        std::shared_ptr<MadeBy> m;
        if (ok) readStrings(a, t, ok);
        int n = 0;
        ok = ok && a.ReadInt(&n) && n >= 0 && n < 1000000;
        for (int k = 0; ok && k < n; ++k) {
            int i = 0;
            FaceLabel l;
            ok = a.ReadInt(&i) && readString(a, l.name);
            readStrings(a, l.tags, ok);
            ok = ok && a.ReadPoint(l.where) && a.ReadVector(l.normal);
            if (ok) f[i] = l;
        }
        bool has = false;
        ok = ok && a.ReadBool(&has);
        if (ok && has) {
            m = std::make_shared<MadeBy>();
            ok = readString(a, m->command);
            readStrings(a, m->input, ok);
            ok = ok && a.ReadInt(&n) && n >= 0 && n < 100000;
            for (int k = 0; ok && k < n; ++k) {
                std::string key, value;
                ok = readString(a, key) && readString(a, value);
                m->options.emplace_back(key, value);
            }
            ok = ok && a.ReadInt(&n) && n >= 0 && n < 100000;
            for (int k = 0; ok && k < n; ++k) {
                ON_UUID u;
                std::string c;
                ok = a.ReadUuid(u) && readString(a, c);
                m->from.push_back(u);
                m->fromCommand.push_back(c);
            }
            readStrings(a, m->changedBy, ok);
        }
        std::shared_ptr<PartNames> pn;  // card 60A (1.1)
        if (ok && minor >= 1) {
            ok = a.ReadBool(&has);
            if (ok && has) {
                pn = std::make_shared<PartNames>();
                ok = a.ReadInt(&n) && n >= 0 && n < 1000000;
                for (int k = 0; ok && k < n; ++k) {
                    FaceName fn;
                    ok = readString(a, fn.alias) && readString(a, fn.full);
                    readStrings(a, fn.mergedFrom, ok);
                    pn->faces.push_back(std::move(fn));
                }
                ok = ok && a.ReadInt(&n) && n >= 0 && n < 100000;
                for (int k = 0; ok && k < n; ++k) {
                    std::vector<std::string> w;
                    readStrings(a, w, ok);
                    GoneName g;
                    if (w.size() == 5) g.alias = w[0], g.full = w[1], g.step = w[2], g.why = w[3], g.type = w[4];
                    ok = ok && a.ReadPoint(g.where) && a.ReadVector(g.normal) && a.ReadDouble(&g.area);
                    pn->gone.push_back(std::move(g));
                }
                ok = ok && a.ReadInt(&pn->holes) && a.ReadInt(&pn->fillets) && a.ReadInt(&pn->chamfers);
            }
        }
        std::shared_ptr<const ModifierStack> st;  // card 62A (1.2)
        if (ok && minor >= 2) {
            ok = a.ReadBool(&has);
            if (ok && has) st = readModifierStack(a);  // one that cannot be read is left out (the object keeps its result)
        }
        if (ok) tags = std::move(t), faces = std::move(f), madeBy = std::move(m), names = std::move(pn), stack = std::move(st);
        return a.EndRead3dmChunk() && ok;
    }

    std::vector<std::string> tags;
    std::map<int, FaceLabel> faces;
    std::shared_ptr<const MadeBy> madeBy;
    std::shared_ptr<const PartNames> names;  // card 60A
    std::shared_ptr<const ModifierStack> stack;  // card 62A
};

ON_OBJECT_IMPLEMENT(DesignData, ON_UserData, "4e8a1c3d-7b25-4f69-9d0e-6a2b5c8f1e47");

}  // namespace

// ---- tags and face labels ------------------------------------------------------------------------------------------

std::vector<std::string> normalTags(const std::vector<std::string>& tags)
{
    std::vector<std::string> out;
    for (const std::string& t : tags) {
        const std::string s = lower(trimmed(t));
        if (!s.empty() && std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s);
    }
    return out;
}

bool placeFaceLabel(const ON_Geometry& g, int face, FaceLabel& label)
{
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = brepOf(g, holder);
    if (const auto* s = ON_SubD::Cast(&g)) return placeSubDFaceLabel(*s, face, label);  // card 34C: SubD face groups
    if (!b) {
        // A mesh's face: its centre and normal.
        if (const auto* m = ON_Mesh::Cast(&g); m && face >= 0 && face < m->FaceCount()) {
            const ON_MeshFace& f = m->m_F[face];
            const int n = f.IsQuad() ? 4 : 3;
            ON_3dPoint c(0, 0, 0);
            for (int k = 0; k < n; ++k) c += ON_3dVector(m->Vertex(f.vi[k]));
            label.where = c / n;
            ON_3dVector nv;
            if (f.ComputeFaceNormal(m->m_V.Array(), nv)) label.normal = nv;
            return true;
        }
        return false;
    }
    if (face < 0 || face >= b->m_F.Count()) return false;
    const FaceGeo f = faceGeo(*b, face, 0.001);
    label.where = f.mid;
    label.normal = f.normal;
    return true;
}

namespace {

std::string labelWordsOf(int face, const FaceLabel& l)
{
    std::string w = l.name.empty() ? std::string() : "'" + l.name + "'";
    if (w.empty())
        for (const std::string& t : l.tags) w += (w.empty() ? "tag " : ", ") + t;
    return w + " (face " + std::to_string(face) + ")";
}

// Card 39J3: whether face f lies on the same surface as face a was on (a plane in the same place facing the same way, a
// cylinder of the same axis and radius ...): the same face, grown, shrunk or partly cut away.
bool sameSurface(const FaceGeo& a, const FaceGeo& f, double near)
{
    if (a.type != f.type || !a.mid.IsValid() || !f.mid.IsValid()) return false;
    auto offAxis = [](const ON_3dPoint& p, const ON_3dPoint& on, const ON_3dVector& axis) {
        const ON_3dVector w = p - on;
        return (w - (w * axis) * axis).Length();
    };
    if (a.type == "plane") return a.normal * f.normal > 0.999 && std::fabs((f.mid - a.mid) * a.normal) <= near;
    if (a.type == "sphere") return std::fabs(a.radius - f.radius) <= near && a.centre.DistanceTo(f.centre) <= near;
    if (a.type == "torus")
        return std::fabs(a.radius - f.radius) <= near && a.centre.DistanceTo(f.centre) <= near && std::fabs(a.axis * f.axis) > 0.999;
    if (a.type == "cylinder")
        return std::fabs(a.radius - f.radius) <= near && std::fabs(a.axis * f.axis) > 0.999 && offAxis(f.centre, a.centre, a.axis) <= near &&
               a.normal * f.normal > -0.5;
    if (a.type == "cone") return std::fabs(a.axis * f.axis) > 0.999 && a.centre.DistanceTo(f.centre) <= near;
    // Free-form: the old middle on the new face's surface, facing the same way.
    if (!f.surface || a.normal * f.normal < 0.9) return false;
    double u = 0, v = 0;
    return closestUV(*f.surface, a.mid, u, v) && f.surface->PointAt(u, v).DistanceTo(a.mid) <= 10 * near;
}

// How far face f's points are from a's middle (the nearest): of several pieces on the same surface, the one that kept it.
double nearestTo(const FaceGeo& f, const ON_3dPoint& p)
{
    double d = f.mid.IsValid() ? f.mid.DistanceTo(p) : ON_DBL_MAX;
    for (const ON_3dPoint& q : f.samples) d = std::min(d, q.DistanceTo(p));
    return d;
}

}  // namespace

std::string faceLabelWords(int face, const FaceLabel& l) { return labelWordsOf(face, l); }

namespace {
std::mutex g_lostLock;
std::map<const Document*, std::vector<LostFaceName>> g_lost;  // by document (the window's one lives as long as it runs)
unsigned long g_lostSerial = 0;
}  // namespace

void noteLostFaceName(const Document& doc, ObjectId id, const std::string& what, const std::string& step)
{
    const std::lock_guard<std::mutex> hold(g_lostLock);
    auto& l = g_lost[&doc];
    l.push_back({++g_lostSerial, id, what, step});
    if (l.size() > 50) l.erase(l.begin());
}

std::vector<LostFaceName> lostFaceNames(const Document& doc)
{
    const std::lock_guard<std::mutex> hold(g_lostLock);
    const auto it = g_lost.find(&doc);
    return it == g_lost.end() ? std::vector<LostFaceName>{} : it->second;
}

unsigned long lostFaceNameSerial()
{
    const std::lock_guard<std::mutex> hold(g_lostLock);
    return g_lostSerial;
}

std::map<int, FaceLabel> followFaceLabels(const ON_Geometry& before, const ON_Geometry& after, const std::map<int, FaceLabel>& labels,
                                          double tol, std::vector<std::string>* lost, bool sameObject)
{
    // Card 34C (docs/commands/ai_freeform.md): a SubD's face groups follow its faces through edits.
    if (const auto *s0 = ON_SubD::Cast(&before), *s1 = ON_SubD::Cast(&after); s0 && s1) return followSubDFaceLabels(*s0, *s1, labels, tol);
    auto loseAll = [&](const std::map<int, FaceLabel>& gone) {
        if (lost)
            for (const auto& [i, l] : gone) lost->push_back(faceLabelWords(i, l));
        return std::map<int, FaceLabel>{};
    };
    std::unique_ptr<ON_Brep> h0, h1;
    const ON_Brep* b0 = brepOf(before, h0);
    const ON_Brep* b1 = brepOf(after, h1);
    if (!b0 || !b1) {
        const auto* m0 = ON_Mesh::Cast(&before);
        const auto* m1 = ON_Mesh::Cast(&after);
        if (sameObject && m0 && m1 && m0->FaceCount() == m1->FaceCount()) return labels;
        return loseAll(labels);
    }
    // Card 39J3: each label is found again by the geometry of the face it was on, never by index alone: first the face
    // on the same surface (the same plane, cylinder ...: a top made smaller by a fillet or with a hole cut in it is still
    // the top; of several pieces, the one nearest the old middle); then, on the same object with as many faces, the face
    // at the same index if it is of the same kind facing the same way (a face pushed or pulled); then the one face of the
    // same kind facing the same way right across from it (moved along its normal). A label none of these finds is lost
    // and said so (`lost`), not given to another face.
    std::map<int, FaceLabel> out;
    const std::vector<FaceGeo> now = facesOf(*b1, tol);
    const ON_BoundingBox box = after.BoundingBox();
    const double size = box.IsValid() ? box.Diagonal().Length() : 1;
    const double near = std::max(10 * tol, 1e-4 * size);
    const bool sameCount = sameObject && b0->m_F.Count() == b1->m_F.Count();
    std::map<int, FaceGeo> old;
    for (const auto& [i, l] : labels)
        if (i >= 0 && i < b0->m_F.Count()) old[i] = faceGeo(*b0, i, tol);
    std::set<int> taken;
    std::map<int, int> found;  // label's face -> new face
    // 1: the same surface.
    for (const auto& [i, l] : labels) {
        if (!old.count(i)) continue;
        const FaceGeo& a = old.at(i);
        int best = -1;
        double bestD = ON_DBL_MAX;
        for (const FaceGeo& f : now) {
            if (taken.count(f.index) || !sameSurface(a, f, near)) continue;
            const double d = nearestTo(f, a.mid) + (sameCount && f.index == i ? 0 : 1e-9);
            if (d < bestD) bestD = d, best = f.index;
        }
        if (best >= 0) taken.insert(best), found[i] = best;
    }
    // 2 and 3: a face moved (pushed or pulled).
    for (const auto& [i, l] : labels) {
        if (found.count(i) || !old.count(i)) continue;
        const FaceGeo& a = old.at(i);
        if (sameCount && i < int(now.size()) && !taken.count(i) && now[size_t(i)].type == a.type && now[size_t(i)].normal * a.normal > 0.9) {
            taken.insert(i), found[i] = i;
            continue;
        }
        if (!sameObject || a.type != "plane") continue;
        int one = -1, count = 0;
        const double reach = std::max(near, 0.5 * std::sqrt(std::max(a.area, 0.0)));
        for (const FaceGeo& f : now) {
            if (taken.count(f.index) || f.type != a.type || f.normal * a.normal < 0.999) continue;
            const ON_3dVector w = f.mid - a.mid;
            if ((w - (w * a.normal) * a.normal).Length() > reach) continue;
            ++count, one = f.index;
        }
        if (count == 1) taken.insert(one), found[i] = one;
    }
    for (const auto& [i, l] : labels) {
        const auto it = found.find(i);
        if (it == found.end()) {
            if (lost) lost->push_back(faceLabelWords(i, l));
            continue;
        }
        FaceLabel n = l;
        placeFaceLabel(after, it->second, n);
        out[it->second] = n;
    }
    return out;
}

// ---- 3dm --------------------------------------------------------------------------------------------------------------

void designToAttributes(const Object& o, ON_3dmObjectAttributes& attrs)
{
    if (o.tags.empty() && o.faceLabels.empty() && !o.madeBy && !o.partNames && !o.modifiers) return;
    auto* d = new DesignData;
    d->tags = o.tags;
    d->faces = o.faceLabels;
    d->madeBy = o.madeBy;
    d->names = o.partNames;
    d->stack = o.modifiers;  // card 62A
    if (!attrs.AttachUserData(d)) delete d;
}

void designFromAttributes(Document& doc, ObjectId id, const ON_3dmObjectAttributes& attrs)
{
    const auto* d = DesignData::Cast(attrs.GetUserData(DesignData::m_DesignData_class_rtti.Uuid()));
    if (!d) return;
    if (!d->tags.empty()) doc.setObjectTags(id, d->tags);
    if (!d->faces.empty()) doc.setFaceLabels(id, d->faces);
    if (d->madeBy) doc.setObjectMadeBy(id, d->madeBy);
    if (d->names) doc.setObjectPartNames(id, d->names);  // card 60A
    if (d->stack) doc.setObjectModifiers(id, d->stack, nullptr);  // card 62A: the object's geometry is the result
}

// ---- get_object -------------------------------------------------------------------------------------------------------

Info faceLabelInfo(int face, const FaceLabel& l)
{
    Info r = Info::mapOf();
    r.set("face", Info::of(face));
    if (!l.name.empty()) r.set("name", Info::of(l.name));
    if (!l.tags.empty()) {
        std::vector<Info> t;
        for (const std::string& s : l.tags) t.push_back(Info::of(s));
        r.set("tags", Info::listOf(std::move(t)));
    }
    return r;
}

Info madeByInfo(const Document& doc, const Object& o)
{
    Info r = Info::mapOf();
    const MadeBy* m = o.madeBy.get();
    const HistoryRecord* h = historyOf(o);
    const std::string command = m && !m->command.empty() ? m->command : h ? h->command : std::string();
    r.set("command", command.empty() ? Info::of("unknown (made before Sophicfire recorded it, or read from a file that does not say)") : Info::of(command));
    if (m && !m->input.empty()) {
        std::vector<Info> lines;
        for (const std::string& s : m->input) lines.push_back(Info::of(trimmed(s)));
        r.set("input", Info::listOf(std::move(lines)));
    }
    if (m && !m->options.empty()) {
        Info opts = Info::mapOf();
        for (const auto& [k, v] : m->options) opts.set(k, Info::of(v));
        r.set("options", std::move(opts));
    }
    if (m && !m->from.empty()) {
        std::vector<Info> from;
        for (size_t i = 0; i < m->from.size(); ++i) {
            Info f = Info::mapOf();
            if (const Object* p = doc.findUuid(m->from[i])) f.set("id", Info::of(double(p->id)));
            else f.set("id", Info::of("gone (used up or deleted)"));
            if (i < m->fromCommand.size() && !m->fromCommand[i].empty()) f.set("made_by", Info::of(m->fromCommand[i]));
            from.push_back(std::move(f));
        }
        r.set("from", Info::listOf(std::move(from)));
    }
    if (m && !m->changedBy.empty()) {
        std::vector<Info> c;
        for (const std::string& s : m->changedBy) c.push_back(Info::of(s));
        r.set("changed_by", Info::listOf(std::move(c)));
    }
    if (h) {
        Info hi = Info::mapOf();
        std::vector<Info> parents;
        bool allThere = true;
        for (const ON_UUID& u : h->parents) {
            if (const Object* p = doc.findUuid(u)) parents.push_back(Info::of(double(p->id)));
            else parents.push_back(Info::of("gone")), allThere = false;
        }
        hi.set("command", Info::of(h->command));
        hi.set("parents", Info::listOf(std::move(parents)));
        if (!h->values.empty()) {
            Info vals = Info::mapOf();
            for (const auto& [k, v] : h->values) vals.set(k, Info::of(v));
            hi.set("values", std::move(vals));
        }
        hi.set("follows_parents", Info::of(historySettings().update && allThere));
        std::string how = "Recomputable (construction history): change a parent (move its control points, Move or edit it) and this "
                          "object is made again from it, keeping its id";
        // Card TOOL-IF: a live result of a node tool: its options as the tool takes them (words, not places in a list)
        // and what the tool reports for it now.
        std::map<std::string, std::string> toolOptions;
        if (nodetools::isLiveResult(o)) {
            Info ti = Info::mapOf();
            ti.set("command", Info::of(h->command));
            toolOptions = nodetools::liveOptions(o);
            Info opts = Info::mapOf();
            for (const auto& [k, v] : toolOptions) opts.set(k, Info::of(v));
            ti.set("options", std::move(opts));
            const auto reports = nodetools::liveReadouts(doc, o);
            if (!reports.empty()) {
                Info rp = Info::mapOf();
                for (const auto& [name, text] : reports) rp.set(name, Info::of(text));
                ti.set("reports", std::move(rp));
            }
            hi.set("tool", std::move(ti));
        }
        if (!toolOptions.empty()) {
            how += "; or change one of the tool's options (tool.options, in the tool's own words; describe_command " + h->command +
                   " gives their values and ranges) and make it again: set_history_value {\"id\": " + std::to_string(o.id) + ", \"key\": \"" +
                   toolOptions.begin()->first + "\", \"value\": \"" + toolOptions.begin()->second + "\"}";
        } else if (!h->values.empty()) {
            const std::string k = h->values.begin()->first;
            how += "; or change one of the values above and make it again: set_history_value {\"id\": " + std::to_string(o.id) +
                   ", \"key\": \"" + k + "\", \"value\": " + fmt(h->values.begin()->second) + "}";
        }
        if (!historySettings().update) how += ". History Update is off now: HistoryUpdate makes it again.";
        else how += ".";
        hi.set("how", Info::of(how));
        r.set("history", std::move(hi));
    } else if (const gen::Store store = gen::readStore(doc); const auto og = gen::objectGenerator(store, doc, o)) {
        // Card CODEGEN (core/Generators.h): made by a code generator kept in the model: its values can be changed and it
        // runs again, the objects keeping their ids and the steps done on them after.
        Info gi = Info::mapOf();
        gi.set("name", Info::of(og->run->generator));
        gi.set("run", Info::of(og->run->id));
        gi.set("slot", Info::of(og->slot));
        std::function<Info(const json::Value&)> conv = [&](const json::Value& v) -> Info {
            if (v.isNumber()) return Info::of(v.n);
            if (v.isBool()) return Info::of(v.b);
            if (v.isString()) return Info::of(v.s);
            if (v.isArray()) {
                std::vector<Info> items;
                for (const json::Value& x : v.items) items.push_back(conv(x));
                return Info::listOf(std::move(items));
            }
            return Info();
        };
        Info vals = Info::mapOf();
        for (const auto& [k, v] : og->run->values.fields) vals.set(k, conv(v));
        gi.set("values", std::move(vals));
        if (og->generator) {
            std::vector<Info> ps;
            for (const gen::Param& p : og->generator->params) {
                Info pi = Info::mapOf();
                pi.set("name", Info::of(p.name));
                pi.set("type", Info::of(p.type));
                pi.set("default", conv(p.value));
                if (p.min) pi.set("min", Info::of(*p.min));
                if (p.max) pi.set("max", Info::of(*p.max));
                if (p.step) pi.set("step", Info::of(*p.step));
                if (!p.about.empty()) pi.set("about", Info::of(p.about));
                // Card GENSLIDER: the value this run has, and how a panel (or a client) drives it: a slider's range and
                // steps (its own min/max/step, else around the value), a switch, a point, text or a typed field.
                const json::Value* now = og->run->values.get(p.name);
                pi.set("value", conv(now ? *now : p.value));
                pi.set("control", Info::of(gen::controlOf(p)));
                if (p.type == "number" || p.type == "integer") {
                    const gen::SliderScale sc = gen::sliderScale(p, now && now->isNumber() ? now->n : p.value.isNumber() ? p.value.n : 0);
                    Info sl = Info::mapOf();
                    sl.set("min", Info::of(sc.min));
                    sl.set("max", Info::of(sc.max));
                    sl.set("step", Info::of(sc.step));
                    if (!sc.boundedBelow || !sc.boundedAbove)
                        sl.set("open", Info::of(std::string(!sc.boundedBelow && !sc.boundedAbove ? "both ends" : !sc.boundedBelow ? "below" : "above") +
                                                ": no min/max declared there, the slider's end is only where it starts; values past it are taken"));
                    pi.set("slider", std::move(sl));
                }
                ps.push_back(std::move(pi));
            }
            gi.set("params", Info::listOf(std::move(ps)));
            gi.set("trusted", Info::of(gen::trusted(*og->generator)));
            // Card GENSLIDER: how long its last run took here, and so how the slider panel re-runs it.
            const double secs = gen::lastRunSeconds(og->generator->name, og->run->id);
            if (secs >= 0) gi.set("last_run_seconds", Info::of(std::round(secs * 1000) / 1000));
            gi.set("slider_runs", Info::of(std::string(!gen::trusted(*og->generator) ? "never (not trusted here: RunGenerator Id= asks the person first)"
                                                       : secs < 0                        ? "while dragging until a run takes 0.2 s or more (not run here yet)"
                                                       : secs < gen::kLiveBelowSeconds   ? "while dragging (a run takes under 0.2 s)"
                                                                                         : "when the slider is let go (a run takes 0.2 s or more)")));
        } else {
            gi.set("params", Info::of("the generator is no longer in this model"));
        }
        gi.set("objects_of_run", Info::of(int(gen::runObjects(*og->run, doc).size())));
        if (!og->run->after.empty()) {
            std::vector<Info> after;
            for (const auto& step : og->run->after) after.push_back(Info::of(step.empty() ? std::string() : step.back()));
            gi.set("steps_after", Info::listOf(std::move(after)));
        }
        const std::string k = og->generator && !og->generator->params.empty() ? og->generator->params.front().name : std::string("NAME");
        gi.set("how", Info::of("Recomputable (a code generator kept in the model): change a value and it runs again, its objects keeping their ids "
                               "when it makes as many, and the steps done on them after it (steps_after) run again: set_history_value {\"id\": " +
                               std::to_string(o.id) + ", \"key\": \"" + k + "\", \"value\": ...}, or the line RunGenerator Id=" + std::to_string(o.id) + " " + k +
                               "=VALUE. run_code generator=" + og->run->generator + " shows its code."));
        r.set("generator", std::move(gi));
    } else if (!command.empty()) {
        std::string how = "Not recomputable: " + command + " made it once. To change it, edit it (push_face, Scale, FilletEdge ...) or undo and "
                          "run " + command + " again with other inputs";
        // Card 62F (scoring): an object with a modifier stack (a reference copy too) is changed through its values or
        // its base; editing its result directly bakes the stack (and takes a reference copy out of its group).
        if (o.modifiers)
            how = "Its modifier stack keeps it live: change a layer's values (modifiers op=set) or its base (modifiers op=edit_base "
                  "on=true, then push_face or commands, then on=false" +
                  std::string(o.modifiers->shareKey.empty() ? "" : "; every reference copy sharing the base follows") +
                  "). Editing the result itself (push_face, Scale, FilletEdge ... without edit_base) bakes the stack. " + command +
                  " made the base once";
        if (canRecordHistory(command))
            how += "; " + command + " can record construction history: run 'History Record=Yes' (or press Record History) before it, "
                   "and its result follows its inputs and takes set_history_value";
        r.set("how", Info::of(how + "."));
    }
    return r;
}

void addDesignDetails(const Document& doc, const Object& o, Info& details)
{
    if (!o.tags.empty()) {
        std::vector<Info> t;
        for (const std::string& s : o.tags) t.push_back(Info::of(s));
        details.set("tags", Info::listOf(std::move(t)));
    }
    if (!o.faceLabels.empty()) {
        std::vector<Info> f;
        for (const auto& [i, l] : o.faceLabels) f.push_back(faceLabelInfo(i, l));
        details.set("named_faces", Info::listOf(std::move(f)));
    }
    details.set("made_by", madeByInfo(doc, o));
    // Card 63A: a pattern piece's data, or which piece a placement proxy places (the cloth tool changes them).
    if (o.pattern) details.set("pattern_piece", pieceInfo(doc, o));
    else if (const Object* piece = pieceOfProxy(doc, o)) details.set("placement_of", Info::of(piece->pattern->name));
    // Card 62A: after where it came from (other objects: made_by, history), its own modifier stack.
    if (o.modifiers) details.set("modifiers", modifiersInfo(o, &doc));  // with 62B's sharing
    // Card 62D: a field object lists its layers (and handles); the fields tool changes and samples it.
    if (o.geometry)
        if (const auto f = fieldOf(*o.geometry)) details.set("field", fieldInfo(*f, &doc));
    // Card 62E: a cloner lists its mode, values, sources, effectors and its clones (each one's index, place, scale, turn and
    // variant; many summed up).
    if (isCloner(o)) details.set("cloner", clonerInfo(doc, o));
}

// ---- find_objects -----------------------------------------------------------------------------------------------------

namespace {

bool kindMatches(const ON_Geometry& g, const std::string& want)
{
    if (want.empty()) return true;
    const std::string w = lower(want);
    const std::string k = lower(objectKindName(g));
    if (k == w || "on_" + w == k) return true;
    if (w == "curve" || w == "curves") return ON_Curve::Cast(&g) != nullptr;
    if (w == "surface" || w == "surfaces") {
        if (ON_Surface::Cast(&g)) return true;
        const auto* b = ON_Brep::Cast(&g);
        return b && b->m_F.Count() == 1;
    }
    if (w == "polysurface" || w == "solid" || w == "brep") {
        if (ON_Extrusion::Cast(&g)) return w != "solid" || ON_Extrusion::Cast(&g)->IsSolid();
        const auto* b = ON_Brep::Cast(&g);
        return b && (w == "brep" || (w == "solid" ? b->IsSolid() : b->m_F.Count() > 1));
    }
    if (w == "mesh" || w == "meshes") return ON_Mesh::Cast(&g) != nullptr;
    return false;
}

bool hasAll(const std::vector<std::string>& have, const std::vector<std::string>& want)
{
    for (const std::string& t : want)
        if (std::find(have.begin(), have.end(), t) == have.end()) return false;
    return true;
}

}  // namespace

std::vector<FoundObject> findObjects(const Document& doc, const FindQuery& q)
{
    std::vector<FoundObject> out;
    const std::vector<std::string> tags = normalTags(q.tags), faceTags = normalTags(q.faceTags);
    const std::string name = lower(trimmed(q.name)), faceName = lower(trimmed(q.faceName)), layer = lower(trimmed(q.layer));
    arch::Kind archKind = arch::kindFromName(trimmed(q.kind));
    if (archKind == arch::Kind::None && q.kind.size() > 1 && (q.kind.back() == 's' || q.kind.back() == 'S'))
        archKind = arch::kindFromName(trimmed(q.kind.substr(0, q.kind.size() - 1)));
    for (const Object& o : doc.objects()) {
        if (!o.geometry) continue;
        if (q.shownOnly && !notSelectableWhy(doc, o).empty()) continue;
        if (!name.empty()) {
            const std::string n = lower(o.name);
            if (q.exactName ? n != name : n.find(name) == std::string::npos) continue;
        }
        if (!hasAll(o.tags, tags)) continue;
        // Card 37E: an architecture kind (wall, window, door, room, roof ... or their plurals) matches those objects.
        if (archKind != arch::Kind::None ? arch::kindOf(o) != archKind : !kindMatches(*o.geometry, q.kind)) continue;
        if (!layer.empty()) {
            const auto& layers = doc.layers();
            if (o.layer < 0 || o.layer >= int(layers.size())) continue;
            if (lower(layers[size_t(o.layer)].name) != layer && lower(layerFullName(doc, o.layer)) != layer) continue;
        }
        if (q.minSize || q.maxSize) {
            const ON_BoundingBox box = objectBox(doc, o);
            if (!box.IsValid()) continue;
            const ON_3dVector d = box.Diagonal();
            const double size = std::max({d.x, d.y, d.z});
            if (q.minSize && size < *q.minSize) continue;
            if (q.maxSize && size > *q.maxSize) continue;
        }
        FoundObject f{o.id, {}};
        if (!faceName.empty() || !faceTags.empty()) {
            for (const auto& [i, l] : o.faceLabels)
                if ((faceName.empty() || lower(l.name).find(faceName) != std::string::npos) && hasAll(l.tags, faceTags)) f.faces.push_back(i);
            if (f.faces.empty()) continue;
        }
        out.push_back(std::move(f));
    }
    return out;
}

Info findObjectsInfo(const Document& doc, const FindQuery& q, int limit)
{
    const std::vector<FoundObject> found = findObjects(doc, q);
    std::vector<Info> rows;
    for (const FoundObject& f : found) {
        if (int(rows.size()) >= limit) break;
        const Object* o = doc.find(f.id);
        Info r = Info::mapOf();
        r.set("id", Info::of(double(f.id)));
        r.set("kind", Info::of(objectKindName(*o->geometry)));
        if (const std::string ak = arch::kindNameOf(*o); !ak.empty()) r.set("arch", Info::of(ak));
        if (!o->name.empty()) r.set("name", Info::of(o->name));
        if (!o->tags.empty()) {
            std::vector<Info> t;
            for (const std::string& s : o->tags) t.push_back(Info::of(s));
            r.set("tags", Info::listOf(std::move(t)));
        }
        if (o->layer >= 0 && o->layer < int(doc.layers().size())) r.set("layer", Info::of(layerFullName(doc, o->layer)));
        if (const ON_BoundingBox box = objectBox(doc, *o); box.IsValid()) r.set("size", Info::of(ON_3dVector(box.Diagonal())));
        if (!f.faces.empty()) {
            std::vector<Info> faces;
            for (int i : f.faces) faces.push_back(faceLabelInfo(i, o->faceLabels.at(i)));
            r.set("faces", Info::listOf(std::move(faces)));
        }
        if (o->madeBy && !o->madeBy->command.empty()) r.set("made_by", Info::of(o->madeBy->command));
        rows.push_back(std::move(r));
    }
    Info r = Info::mapOf();
    r.set("found", Info::of(int(found.size())));
    if (int(found.size()) > limit) r.set("shown", Info::of(limit));
    r.set("objects", Info::listOf(std::move(rows)));
    return r;
}

// ---- relations --------------------------------------------------------------------------------------------------------

namespace {

constexpr double kCosParallel = 0.99985;  // within about 1 degree

struct Part {
    const Object* o = nullptr;
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* brep = nullptr;
    std::vector<FaceGeo> faces;
    ON_BoundingBox box;
    double area = 0, volume = 0;
    ON_3dPoint centroid = ON_3dPoint::UnsetPoint;
};

void fillPart(const Document& doc, Part& p, double tol)
{
    p.brep = brepOf(*p.o->geometry, p.holder);
    p.box = objectBox(doc, *p.o);
    if (p.brep) {
        p.faces = facesOf(*p.brep, tol);
        const MassProperties ap = brepAreaProperties(*p.brep);
        p.area = ap.size;
        p.centroid = ap.size > 0 ? ap.centroid() : p.box.Center();
        if (p.brep->IsSolid()) p.volume = brepVolume(*p.brep).value;
    } else if (const auto* m = ON_Mesh::Cast(p.o->geometry.get())) {
        p.area = meshArea(*m);
        p.centroid = p.box.Center();
    } else {
        p.centroid = p.box.Center();
    }
}

bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

Info pairRelations(const Part& a, const Part& b, double tol, std::string& summary)
{
    Info r = Info::mapOf();
    r.set("a", Info::of(double(a.o->id)));
    r.set("b", Info::of(double(b.o->id)));
    std::vector<std::string> said;

    // Nearest distance, and whether they pass into each other.
    ClosestPair cp;
    const bool gotDistance = closestBetween(*a.o->geometry, *b.o->geometry, tol, cp);
    bool interfere = false;
    double overlap = 0;
    if (a.brep && b.brep && a.brep->IsSolid() && b.brep->IsSolid()) {
        const BooleanResult br = booleanSolids(*a.brep, *b.brep, BooleanOp::Intersection, tol);
        if (br.error.empty()) {
            for (const auto& x : br.breps) overlap += brepVolume(*x).value;
            interfere = overlap > std::max(1e-9 * std::min(a.volume, b.volume), tol * tol * tol);
        }
    }
    const double gap = interfere ? 0.0 : gotDistance ? cp.distance : -1;
    const bool touching = !interfere && gotDistance && (cp.touching || cp.distance <= tol);
    const std::string state = interfere ? "overlap" : touching ? "touching" : gotDistance ? "apart" : "unknown";
    r.set("state", Info::of(state));
    if (gap >= 0) r.set("gap", Info::of(gap <= tol ? 0.0 : gap));
    if (interfere) r.set("overlap_volume", Info::of(overlap));
    if (gotDistance && !touching && !interfere) {
        r.set("nearest_a", Info::of(cp.a));
        r.set("nearest_b", Info::of(cp.b));
    }
    said.push_back(state == "overlap" ? "they overlap (volume " + fmt(overlap) + ")" : state == "touching" ? "touching (gap 0)"
                   : state == "apart" ? "apart, gap " + fmt(gap) : "distance not measured");

    // Face to face.
    std::vector<Info> contacts, coaxial, coplanar, facing, tangent, parallelAxes;
    std::set<std::pair<int, int>> axisPairsSeen;
    for (const FaceGeo& fa : a.faces) {
        for (const FaceGeo& fb : b.faces) {
            // Planes.
            if (fa.type == "plane" && fb.type == "plane") {
                const double dot = fa.normal * fb.normal;
                if (std::fabs(dot) < kCosParallel) continue;
                const double dist = std::fabs(fa.normal * (fb.mid - fa.mid));
                if (dist <= tol) {
                    if (dot < 0) {
                        const double area = sharedArea(fa, fb, tol);
                        if (area > 0) {
                            Info c = facePair(fa.index, fb.index);
                            c.set("type", Info::of("plane"));
                            c.set("area", Info::of(area));
                            c.set("normal_a", Info::of(fa.normal));
                            contacts.push_back(std::move(c));
                        }
                    } else {
                        Info c = facePair(fa.index, fb.index);
                        c.set("normal", Info::of(fa.normal));
                        coplanar.push_back(std::move(c));
                    }
                } else if (dot < 0 && fa.normal * (fb.mid - fa.mid) > 0) {
                    // Facing each other across a gap: some of one lies over the other.
                    int over = 0;
                    for (const ON_3dPoint& p : fa.samples) {
                        const ON_3dPoint q = p + fa.normal * dist;
                        if (onFace(fb, q, std::max(tol, dist * 1e-6))) ++over;
                    }
                    if (over > 0) {
                        Info c = facePair(fa.index, fb.index);
                        c.set("gap", Info::of(dist));
                        c.set("normal_a", Info::of(fa.normal));
                        facing.push_back(std::move(c));
                    }
                }
                continue;
            }
            // Axes: cylinders, cones, tori.
            if (hasAxis(fa) && hasAxis(fb) && parallel(fa.axis, fb.axis, kCosParallel)) {
                const double d = lineDistance(fa.centre, fa.axis, fb.centre);
                if (d <= tol) {
                    if (fa.type == "cylinder" && fb.type == "cylinder" && near(fa.radius, fb.radius, tol) && fa.normal * fb.normal < 0 &&
                        (shareOn(fa, fb, tol) > 0 || shareOn(fb, fa, tol) > 0)) {
                        Info c = facePair(fa.index, fb.index);
                        c.set("type", Info::of("cylinder"));
                        c.set("radius", Info::of(fa.radius));
                        c.set("area", Info::of(sharedArea(fa, fb, tol)));
                        contacts.push_back(std::move(c));
                    }
                    if (axisPairsSeen.insert({fa.index, fb.index}).second) {
                        Info c = facePair(fa.index, fb.index);
                        c.set("type_a", Info::of(fa.type));
                        c.set("type_b", Info::of(fb.type));
                        c.set("axis", Info::of(fa.axis));
                        c.set("through", Info::of(fa.centre));
                        if (fa.radius > 0) c.set("radius_a", Info::of(fa.radius));
                        if (fb.radius > 0) c.set("radius_b", Info::of(fb.radius));
                        coaxial.push_back(std::move(c));
                    }
                } else if (fa.type == "cylinder" && fb.type == "cylinder") {
                    if (touching && (near(d, fa.radius + fb.radius, tol) || near(d, std::fabs(fa.radius - fb.radius), tol))) {
                        Info c = facePair(fa.index, fb.index);
                        c.set("how", Info::of("cylinder against cylinder, along a line"));
                        tangent.push_back(std::move(c));
                    } else if (parallelAxes.size() < 10) {
                        Info c = facePair(fa.index, fb.index);
                        c.set("axis", Info::of(fa.axis));
                        c.set("distance", Info::of(d));
                        parallelAxes.push_back(std::move(c));
                    }
                }
                continue;
            }
            // Tangent: a cylinder or sphere against a plane.
            if (touching) {
                const FaceGeo* pl = fa.type == "plane" ? &fa : fb.type == "plane" ? &fb : nullptr;
                const FaceGeo* rd = fa.type == "plane" ? &fb : &fa;
                if (pl && (rd->type == "cylinder" || rd->type == "sphere")) {
                    bool ok = false;
                    if (rd->type == "cylinder" && std::fabs(rd->axis * pl->normal) < 1 - kCosParallel + 0.017)
                        ok = near(std::fabs(pl->normal * (rd->centre - pl->mid)), rd->radius, tol);
                    if (rd->type == "sphere") ok = near(std::fabs(pl->normal * (rd->centre - pl->mid)), rd->radius, tol);
                    if (ok) {
                        Info c = facePair(fa.index, fb.index);
                        c.set("how", Info::of(rd->type + " against a plane"));
                        tangent.push_back(std::move(c));
                    }
                }
                if (fa.type == "sphere" && fb.type == "sphere" && near(fa.centre.DistanceTo(fb.centre), fa.radius + fb.radius, tol)) {
                    Info c = facePair(fa.index, fb.index);
                    c.set("how", Info::of("sphere against sphere, at a point"));
                    tangent.push_back(std::move(c));
                }
            }
        }
    }
    auto cap = [](std::vector<Info>& v, size_t n) {
        if (v.size() > n) v.resize(n);
    };
    std::sort(facing.begin(), facing.end(), [](const Info& x, const Info& y) { return x.get("gap")->number < y.get("gap")->number; });
    cap(contacts, 20), cap(coaxial, 20), cap(coplanar, 20), cap(facing, 10), cap(tangent, 20);
    for (const Info& c : contacts)
        said.push_back("face " + std::to_string(int(c.get("face_a")->number)) + " of " + std::to_string(a.o->id) + " against face " +
                       std::to_string(int(c.get("face_b")->number)) + " of " + std::to_string(b.o->id) + " (" + c.get("type")->text +
                       ", area " + fmt(c.get("area")->number) + ")");
    if (!coaxial.empty()) {
        const Info& c = coaxial.front();
        const Info* ax = c.get("axis");
        said.push_back("coaxial (" + std::to_string(coaxial.size()) + " face pair" + (coaxial.size() > 1 ? "s" : "") + ", axis [" +
                       fmt(ax->list[0].number) + ", " + fmt(ax->list[1].number) + ", " + fmt(ax->list[2].number) + "])");
    }
    if (!coplanar.empty()) said.push_back("flush: " + std::to_string(coplanar.size()) + " coplanar face pair" + (coplanar.size() > 1 ? "s" : "") + " facing the same way");
    if (!facing.empty())
        said.push_back("face " + std::to_string(int(facing.front().get("face_a")->number)) + " of " + std::to_string(a.o->id) + " faces face " +
                       std::to_string(int(facing.front().get("face_b")->number)) + " of " + std::to_string(b.o->id) + " across " +
                       fmt(facing.front().get("gap")->number));
    if (!tangent.empty()) said.push_back("tangent (" + tangent.front().get("how")->text + ")");
    if (!parallelAxes.empty()) said.push_back("parallel axes " + fmt(parallelAxes.front().get("distance")->number) + " apart");
    auto put = [&](const char* key, std::vector<Info>& v) {
        if (!v.empty()) r.set(key, Info::listOf(std::move(v)));
    };
    put("contacts", contacts);
    put("coaxial", coaxial);
    put("coplanar", coplanar);
    put("facing", facing);
    put("tangent", tangent);
    put("parallel_axes", parallelAxes);

    // Mirror symmetric about a plane across a world axis halfway between them (same size and shape, mirrored).
    if (a.box.IsValid() && b.box.IsValid() && near(a.area, b.area, std::max(tol, 1e-3 * std::max(a.area, b.area)))) {
        const ON_3dVector da = a.box.Diagonal(), db = b.box.Diagonal();
        for (int k = 0; k < 3; ++k) {
            ON_3dVector n(0, 0, 0);
            n[k] = 1;
            const double mid = 0.5 * (a.centroid[k] + b.centroid[k]);
            if (near(a.centroid[k], b.centroid[k], tol)) continue;
            ON_3dPoint mc = a.centroid;
            mc[k] = 2 * mid - mc[k];
            if (mc.DistanceTo(b.centroid) > 10 * tol || (da - db).Length() > 10 * tol) continue;
            // Points of a mirrored lie on b.
            const std::vector<ON_3dPoint> pts = spreadPoints(*a.o->geometry, 40);
            bool all = !pts.empty();
            for (size_t i = 0; all && i < pts.size(); ++i) {
                ON_3dPoint m = pts[i];
                m[k] = 2 * mid - m[k];
                ON_Point pt(m);
                ClosestPair c2;
                all = closestBetween(pt, *b.o->geometry, tol, c2) && c2.distance <= 10 * tol;
            }
            if (!all) continue;
            Info s = Info::mapOf();
            const char* axisName[] = {"x", "y", "z"};
            s.set("plane", Info::of(std::string(k == 0 ? "YZ" : k == 1 ? "ZX" : "XY")));
            s.set("at", Info::of(std::string(axisName[k]) + " = " + fmt(mid)));
            s.set("normal", Info::of(n));
            r.set("symmetric", std::move(s));
            said.push_back(std::string("mirror images of each other about the plane ") + axisName[k] + " = " + fmt(mid));
            break;
        }
    }

    summary = label(*a.o) + " and " + label(*b.o) + ": ";
    for (size_t i = 0; i < said.size(); ++i) summary += (i ? "; " : "") + said[i];
    r.set("summary", Info::of(summary));
    return r;
}

}  // namespace

Info relations(const Document& doc, const std::vector<ObjectId>& ids, double tol)
{
    Info out = Info::mapOf();
    std::vector<const Object*> objs;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) {
            out.set("error", Info::of("No object with id " + std::to_string(id) + " (get_scene lists them)."));
            return out;
        }
        if (std::find(objs.begin(), objs.end(), o) == objs.end()) objs.push_back(o);
    }
    if (objs.empty()) {
        out.set("error", Info::of("Give ids: two or more parts (or one, for the parts near it)."));
        return out;
    }
    std::vector<std::pair<size_t, size_t>> pairs;
    std::vector<std::unique_ptr<Part>> parts;
    auto partOf = [&](const Object* o) {
        auto p = std::make_unique<Part>();
        p->o = o;
        fillPart(doc, *p, tol);
        parts.push_back(std::move(p));
        return parts.size() - 1;
    };
    for (const Object* o : objs) partOf(o);
    if (objs.size() == 1) {
        // Every shown object whose box comes near it.
        const ON_BoundingBox box = parts[0]->box;
        const double reach = std::max(10 * tol, 0.5 * box.Diagonal().Length());
        ON_BoundingBox grown = box;
        grown.m_min -= ON_3dVector(reach, reach, reach);
        grown.m_max += ON_3dVector(reach, reach, reach);
        for (const Object& o : doc.objects()) {
            if (&o == objs[0] || !o.geometry || o.hidden || o.reference || !doc.inSpace(o) || ON_Curve::Cast(o.geometry.get()) || ON_Point::Cast(o.geometry.get())) continue;
            const ON_BoundingBox b = objectBox(doc, o);
            if (!b.IsValid() || grown.IsDisjoint(b)) continue;
            pairs.emplace_back(0, partOf(&o));
            if (pairs.size() >= 20) break;
        }
        out.set("near", Info::of(int(pairs.size())));
    } else {
        for (size_t i = 0; i < objs.size(); ++i)
            for (size_t j = i + 1; j < objs.size(); ++j) pairs.emplace_back(i, j);
        if (pairs.size() > 66) {
            out.set("error", Info::of("At most 12 parts at a time (" + std::to_string(objs.size()) + " given)."));
            return out;
        }
    }
    std::vector<Info> rows, lines;
    for (const auto& [i, j] : pairs) {
        std::string summary;
        rows.push_back(pairRelations(*parts[i], *parts[j], tol, summary));
        lines.push_back(Info::of(summary));
    }
    out.set("tolerance", Info::of(tol));
    out.set("summary", Info::listOf(std::move(lines)));
    out.set("pairs", Info::listOf(std::move(rows)));
    return out;
}

}  // namespace dn
