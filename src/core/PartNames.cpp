// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60A (docs/commands/batch60_ai_reliability.md): see PartNames.h.
#include "core/SolidOrientation.h"
#include "core/PartNames.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>

#include "core/Document.h"
#include "core/Measure.h"
#include "core/MeshSubDParts.h"
#include "core/ObjectInfo.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

const ON_Brep* brepFrom(const ON_Geometry& g, std::unique_ptr<ON_Brep>& holder)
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

// ---- a face's print: what it lies on, where its middle is and which way it faces ----------------------------------

struct Print {
    int index = -1;
    std::string type;  // plane, cylinder, cone, sphere, torus, freeform
    ON_3dPoint mid = ON_3dPoint::UnsetPoint;
    ON_2dPoint uv;
    ON_3dVector normal = ON_3dVector::ZeroVector;  // outward, at mid
    ON_3dPoint centre = ON_3dPoint::UnsetPoint;   // a point on the axis (cylinder, cone apex), the centre (sphere, torus)
    ON_3dVector axis = ON_3dVector::ZeroVector;
    double radius = 0;
    bool convex = true;  // curved faces: the normal points away from the axis / centre
    ON_BoundingBox box;
    const ON_Surface* surface = nullptr;  // freeform: to look at the old middle on it
    bool moved = false;                   // a hint moved it (its freeform surface no longer where it was)
};

int outwardSignOf(const ON_Brep& b) { return markedInward(b) ? -1 : 1; }

Print printOf(const ON_Brep& b, int fi, int sign, double tol)
{
    Print p;
    p.index = fi;
    const ON_BrepFace& f = b.m_F[fi];
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return p;
    p.surface = s;
    p.uv = faceMiddleUv(b, fi);
    p.mid = s->PointAt(p.uv.x, p.uv.y);
    ON_3dVector n = s->NormalAt(p.uv.x, p.uv.y);
    if (f.m_bRev) n = -n;
    n = n * double(sign);
    n.Unitize();
    p.normal = n;
    ON_Plane pl;
    ON_Sphere sph;
    ON_Cylinder cyl;
    ON_Cone cone;
    ON_Torus tor;
    if (s->IsPlanar(&pl, tol)) {
        p.type = "plane";
    } else if (s->IsCylinder(&cyl, tol)) {
        p.type = "cylinder", p.radius = cyl.circle.Radius(), p.axis = cyl.Axis(), p.centre = cyl.circle.Center();
    } else if (s->IsSphere(&sph, tol)) {
        p.type = "sphere", p.radius = sph.Radius(), p.centre = sph.Center();
    } else if (s->IsCone(&cone, tol)) {
        p.type = "cone", p.axis = cone.Axis(), p.centre = cone.ApexPoint();
    } else if (s->IsTorus(&tor, tol)) {
        p.type = "torus", p.radius = tor.major_radius, p.centre = tor.Center(), p.axis = tor.plane.zaxis;
    } else {
        p.type = "freeform";
    }
    p.axis.Unitize();
    if (p.centre.IsValid()) {
        ON_3dVector away = p.mid - p.centre;
        if (!p.axis.IsZero()) away = away - (away * p.axis) * p.axis;
        p.convex = away * p.normal >= 0;
    }
    p.box.Set(p.mid, false);
    for (int li = 0; li < f.LoopCount(); ++li)
        if (const ON_BrepLoop* l = f.Loop(li))
            for (int ti = 0; ti < l->TrimCount(); ++ti)
                if (const ON_BrepTrim* t = l->Trim(ti); t && t->m_ei >= 0) p.box.Union(b.m_E[t->m_ei].BoundingBox());
    return p;
}

void transformPrint(Print& p, const ON_Xform& x)
{
    if (p.mid.IsValid()) p.mid = x * p.mid;
    if (p.centre.IsValid()) p.centre = x * p.centre;
    auto dir = [&](ON_3dVector& v) {
        if (v.IsZero()) return;
        v = x * v;
        v.Unitize();
    };
    dir(p.normal);
    dir(p.axis);
    if (p.box.IsValid()) {
        ON_3dPointArray corners;
        p.box.GetCorners(corners);
        ON_BoundingBox nb;
        for (int k = 0; k < corners.Count(); ++k) nb.Set(x * corners[k], k > 0);
        p.box = nb;
    }
    p.moved = true;
}

// The face's surface offset `d` along its outward normal (OffsetFace, Shell's inner twin: d negative).
void offsetPrint(Print& p, double d)
{
    if (p.mid.IsValid()) p.mid = p.mid + d * p.normal;
    if (p.type == "cylinder" || p.type == "sphere" || p.type == "torus") p.radius += p.convex ? d : -d;
    if (p.box.IsValid()) {
        const double a = std::fabs(d);
        p.box.m_min -= ON_3dVector(a, a, a);
        p.box.m_max += ON_3dVector(a, a, a);
    }
    p.moved = true;
}

double offAxis(const ON_3dPoint& p, const ON_3dPoint& on, const ON_3dVector& axis)
{
    const ON_3dVector w = p - on;
    return (w - (w * axis) * axis).Length();
}

// Whether `f` lies on the surface `a` lay on (facing the same way, or the other way when `flipped`).
bool sameSurface(const Print& a, const Print& f, double near, bool flipped)
{
    if (a.type != f.type || !a.mid.IsValid() || !f.mid.IsValid()) return false;
    const double s = flipped ? -1 : 1;
    if (a.type == "plane") return s * (a.normal * f.normal) > 0.999 && std::fabs((f.mid - a.mid) * a.normal) <= near;
    if (a.type == "cylinder")
        return std::fabs(a.radius - f.radius) <= near && std::fabs(a.axis * f.axis) > 0.999 && offAxis(f.centre, a.centre, a.axis) <= near &&
               (a.convex == f.convex) != flipped;
    if (a.type == "sphere") return std::fabs(a.radius - f.radius) <= near && a.centre.DistanceTo(f.centre) <= near && (a.convex == f.convex) != flipped;
    if (a.type == "torus")
        return std::fabs(a.radius - f.radius) <= near && a.centre.DistanceTo(f.centre) <= near && std::fabs(a.axis * f.axis) > 0.999 &&
               (a.convex == f.convex) != flipped;
    if (a.type == "cone") return std::fabs(a.axis * f.axis) > 0.999 && a.centre.DistanceTo(f.centre) <= near && (a.convex == f.convex) != flipped;
    // Free-form: the old middle on the new face's surface (the same surface, trimmed again), facing the same way.
    if (!f.surface || a.moved || s * (a.normal * f.normal) < 0.9) return false;
    const ON_Interval du = f.surface->Domain(0), dv = f.surface->Domain(1);
    if (!du.Includes(a.uv.x) || !dv.Includes(a.uv.y)) return false;
    return f.surface->PointAt(a.uv.x, a.uv.y).DistanceTo(a.mid) <= 10 * near;
}

bool boxesMeet(const ON_BoundingBox& a, const ON_BoundingBox& b, double near)
{
    if (!a.IsValid() || !b.IsValid()) return true;
    for (int k = 0; k < 3; ++k)
        if (a.m_min[k] > b.m_max[k] + near || b.m_min[k] > a.m_max[k] + near) return false;
    return true;
}

// ---- names by where a face faces ----------------------------------------------------------------------------------

std::string compass(const ON_3dVector& n)
{
    static const char* const words[8] = {"east", "northeast", "north", "northwest", "west", "southwest", "south", "southeast"};
    double a = std::atan2(n.y, n.x) * 180 / ON_PI;
    if (a < 0) a += 360;
    return words[int(std::floor((a + 22.5) / 45)) % 8];
}

std::string whereWord(const Print& p)
{
    const ON_3dVector& n = p.normal;
    if (p.type == "plane") {
        if (n.z > 0.97) return "top";
        if (n.z < -0.97) return "bottom";
        if (n.z > 0.3) return "slope." + compass(n);
        if (n.z < -0.3) return "under." + compass(n);
        return "side." + compass(n);
    }
    if (p.type == "cylinder") return p.convex ? "wall" : "bore";
    if (p.type == "cone") return p.convex ? "cone" : "countersink";
    if (p.type == "sphere") return p.convex ? "dome" : "dish";
    if (p.type == "torus") return "ring";
    return "surface";
}

std::string uniqueIn(const std::string& base, std::set<std::string>& used)
{
    std::string a = base;
    for (int k = 2; used.count(lower(a)); ++k) a = base + "." + std::to_string(k);
    used.insert(lower(a));
    return a;
}

std::string splitSuffix(size_t k)
{
    std::string s;
    do {
        s.insert(s.begin(), char('a' + k % 26));
        k /= 26;
    } while (k-- > 0);
    return s;
}

bool positionLess(const ON_3dPoint& a, const ON_3dPoint& b, double near)
{
    for (int k = 0; k < 3; ++k)
        if (std::fabs(a[k] - b[k]) > near) return a[k] < b[k];
    return false;
}

std::string tagOf(const std::string& command, unsigned long revision)
{
    return (command.empty() ? std::string("?") : command) + (revision ? "#" + std::to_string(revision) : std::string());
}

// Whether two solids' faces are the same faces (the same number, joined the same way, on surfaces of the same kind):
// a move, a turn, a push that kept the faces, a copy.
bool sameTopology(const ON_Brep& a, const ON_Brep& b)
{
    if (a.m_F.Count() != b.m_F.Count() || a.m_E.Count() != b.m_E.Count() || a.m_L.Count() != b.m_L.Count()) return false;
    auto faceOf = [](const ON_Brep& x, int ti) { return x.m_T[ti].m_li >= 0 ? x.m_L[x.m_T[ti].m_li].m_fi : -1; };
    for (int e = 0; e < a.m_E.Count(); ++e) {
        const ON_BrepEdge &ea = a.m_E[e], &eb = b.m_E[e];
        if (ea.m_ti.Count() != eb.m_ti.Count()) return false;
        std::vector<int> fa, fb;
        for (int k = 0; k < ea.m_ti.Count(); ++k) fa.push_back(faceOf(a, ea.m_ti[k]));
        for (int k = 0; k < eb.m_ti.Count(); ++k) fb.push_back(faceOf(b, eb.m_ti[k]));
        std::sort(fa.begin(), fa.end());
        std::sort(fb.begin(), fb.end());
        if (fa != fb) return false;
    }
    for (int f = 0; f < a.m_F.Count(); ++f) {
        const ON_Surface* sa = a.m_F[f].SurfaceOf();
        const ON_Surface* sb = b.m_F[f].SurfaceOf();
        if (!sa || !sb || sa->ClassId() != sb->ClassId() || a.m_F[f].LoopCount() != b.m_F[f].LoopCount()) return false;
    }
    return true;
}

double faceArea(const ON_Brep& b, int fi)
{
    std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
    return one ? brepAreaQuick(*one) : 0;
}

void addGone(PartNames& n, GoneName g)
{
    n.gone.erase(std::remove_if(n.gone.begin(), n.gone.end(), [&](const GoneName& x) { return x.full == g.full && x.alias == g.alias; }), n.gone.end());
    n.gone.push_back(std::move(g));
    if (n.gone.size() > PartNames::kGoneKept) n.gone.erase(n.gone.begin(), n.gone.end() - long(PartNames::kGoneKept));
}

// The faces of a brep named on the spot, by where they face (no source).
std::shared_ptr<PartNames> namedOnTheSpot(const ON_Brep& b, const std::string& madeBy, unsigned long revision, double tol)
{
    auto out = std::make_shared<PartNames>();
    const int sign = outwardSignOf(b);
    std::set<std::string> used;
    const std::string tag = tagOf(madeBy, revision);
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const Print p = printOf(b, f, sign, tol);
        FaceName n;
        n.alias = uniqueIn(whereWord(p), used);
        n.full = tag + "/" + n.alias;
        out->faces.push_back(std::move(n));
    }
    return out;
}

// ExtrudeCrv's faces: cap.start (the one the curve lies in), cap.end, and a side for each of the curve's segments.
struct CurveSegments {
    ObjectId id = 0;
    std::vector<ON_3dPoint> mids;  // each segment's middle (by parameter), from segment 1
    ON_3dPoint start = ON_3dPoint::UnsetPoint;
    ON_3dVector dir = ON_3dVector::ZAxis;
};

CurveSegments segmentsOf(ObjectId id, const ON_Curve& c, double tol)
{
    CurveSegments s;
    s.id = id;
    s.start = c.PointAtStart();
    ON_Plane pl;
    if (c.IsPlanar(&pl, tol)) s.dir = pl.zaxis;
    if (const auto* poly = ON_PolylineCurve::Cast(&c)) {
        for (int k = 0; k + 1 < poly->PointCount(); ++k) s.mids.push_back(c.PointAt(poly->m_t[k] + 0.5 * (poly->m_t[k + 1] - poly->m_t[k])));
    } else if (const auto* pc = ON_PolyCurve::Cast(&c)) {
        for (int k = 0; k < pc->Count(); ++k)
            if (const ON_Curve* seg = pc->SegmentCurve(k)) s.mids.push_back(seg->PointAt(seg->Domain().Mid()));
    } else {
        // Split where it kinks (a NURBS polyline, a rectangle drawn as one curve).
        const ON_Interval d = c.Domain();
        std::vector<double> at{d[0]};
        double t = d[0];
        while (at.size() < 1000 && c.GetNextDiscontinuity(ON::continuity::G1_locus_continuous, t, d[1], &t)) at.push_back(t);
        if (at.back() < d[1]) at.push_back(d[1]);
        for (size_t k = 0; k + 1 < at.size(); ++k) s.mids.push_back(c.PointAt(0.5 * (at[k] + at[k + 1])));
    }
    return s;
}

}  // namespace

std::string stepCommandWord(const std::string& stepName)
{
    std::string s = trim(stepName);
    if (s.rfind("[AI]", 0) == 0) s = trim(s.substr(4));
    if (lower(s) == "drag faces") return "DragFaces";
    const size_t sp = s.find_first_of(" :(");
    if (sp != std::string::npos) s = s.substr(0, sp);
    return s.empty() ? std::string("?") : s;
}

std::shared_ptr<const PartNames> nameParts(const ON_Geometry& g, const NameStep& step, const std::vector<NameSource>& sources, double tol)
{
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* bp = brepFrom(g, holder);
    if (!bp || bp->m_F.Count() == 0 || bp->m_F.Count() > kMaxNamedFaces) return nullptr;
    const ON_Brep& b = *bp;
    const std::string cmd = step.command.empty() ? std::string("?") : step.command;
    const std::string tag = tagOf(cmd, step.revision);

    // The sources as solids, with names (made on the spot for one that has none).
    struct Src {
        const NameSource* s = nullptr;
        std::unique_ptr<ON_Brep> holder;
        const ON_Brep* brep = nullptr;
        std::shared_ptr<const PartNames> names;
    };
    std::vector<Src> srcs;
    for (const NameSource& s : sources) {
        if (!s.geometry) continue;
        Src x;
        x.s = &s;
        x.brep = brepFrom(*s.geometry, x.holder);
        if (!x.brep || x.brep->m_F.Count() == 0 || x.brep->m_F.Count() > kMaxNamedFaces) continue;
        x.names = partNamesFor(*s.geometry, s.names, s.madeBy, tol);
        if (!x.names) continue;
        srcs.push_back(std::move(x));
    }

    // The quick way: the same faces as one source (moved, turned, pushed without changing which faces there are, copied).
    for (const Src& x : srcs) {
        if ((!x.s->sameObject && srcs.size() != 1) || x.s->hint.shell != 0 || !sameTopology(*x.brep, b)) continue;
        return std::make_shared<PartNames>(*x.names);
    }

    const ON_BoundingBox bbox = b.BoundingBox();
    const double size = bbox.IsValid() ? bbox.Diagonal().Length() : 1;
    const double near = std::max(10 * tol, 1e-5 * size);
    const int sign = outwardSignOf(b);
    std::vector<Print> now;
    now.reserve(size_t(b.m_F.Count()));
    for (int f = 0; f < b.m_F.Count(); ++f) now.push_back(printOf(b, f, sign, tol));

    // Each source face's print, as the step's hints put it; Shell's inner twins after them.
    struct Old {
        int src = 0, face = 0;
        bool inner = false;  // Shell's inner twin
        Print p;
    };
    std::vector<Old> old;
    for (size_t j = 0; j < srcs.size(); ++j) {
        const Src& x = srcs[j];
        const int s0 = outwardSignOf(*x.brep);
        for (int i = 0; i < x.brep->m_F.Count(); ++i) {
            Print p = printOf(*x.brep, i, s0, tol);
            if (const auto m = x.s->hint.moved.find(i); m != x.s->hint.moved.end()) transformPrint(p, m->second);
            if (const auto o = x.s->hint.offset.find(i); o != x.s->hint.offset.end()) offsetPrint(p, o->second);
            old.push_back({int(j), i, false, p});
            if (x.s->hint.shell != 0) {
                Print twin = p;
                offsetPrint(twin, -std::fabs(x.s->hint.shell));
                old.push_back({int(j), i, true, twin});
            }
        }
    }

    // What each new face lies on: the same face (0), a cutter's face turned inside out (1), Shell's inner twin (2).
    struct Cand {
        size_t old = 0;
        int kind = 0;
    };
    std::vector<std::vector<Cand>> cands(now.size());
    std::map<size_t, std::vector<int>> claims;  // old print -> the new faces on it
    for (size_t f = 0; f < now.size(); ++f) {
        for (size_t k = 0; k < old.size(); ++k)
            if (!old[k].inner && boxesMeet(old[k].p.box, now[f].box, near) && sameSurface(old[k].p, now[f], near, false)) cands[f].push_back({k, 0});
        if (cands[f].empty())
            for (size_t k = 0; k < old.size(); ++k)
                if (boxesMeet(old[k].p.box, now[f].box, near) && sameSurface(old[k].p, now[f], near, true))
                    cands[f].push_back({k, old[k].inner ? 2 : 1});
        // Card 58H (batch46 line 249): of several old faces on the same surface (an L's two coplanar faces), one that
        // only touches the new face along an edge (its box meets the new one's within `near`, without overlap) is not
        // where the new face came from when another overlaps it properly.
        if (cands[f].size() > 1) {
            auto overlap = [&](const ON_BoundingBox& a, const ON_BoundingBox& b) {
                if (!a.IsValid() || !b.IsValid()) return 1.0;
                double v = 1;
                for (int k = 0; k < 3; ++k)
                    v *= std::max(0.0, std::min(a.m_max[k], b.m_max[k]) - std::max(a.m_min[k], b.m_min[k])) + 2 * near;
                return v;
            };
            double best = 0;
            for (const Cand& c : cands[f])
                if (c.kind == cands[f][0].kind) best = std::max(best, overlap(old[c.old].p.box, now[f].box));
            std::vector<Cand> kept;
            for (const Cand& c : cands[f])
                if (c.kind != cands[f][0].kind || overlap(old[c.old].p.box, now[f].box) > 1e-2 * best) kept.push_back(c);
            if (!kept.empty()) cands[f] = std::move(kept);
        }
        for (const Cand& c : cands[f]) claims[c.old].push_back(int(f));
    }

    // The source most of the result came from comes first (its names stay as they are; another's that clash are numbered).
    std::vector<int> matched(srcs.size(), 0);
    for (const auto& cs : cands)
        if (!cs.empty() && cs[0].kind == 0) ++matched[size_t(old[cs[0].old].src)];
    std::vector<size_t> rank(srcs.size());
    for (size_t j = 0; j < srcs.size(); ++j) rank[j] = j;
    std::stable_sort(rank.begin(), rank.end(), [&](size_t a, size_t c) {
        if (srcs[a].s->sameObject != srcs[c].s->sameObject) return srcs[a].s->sameObject;
        return matched[a] > matched[c];
    });
    std::vector<int> rankOf(srcs.size(), 0);
    for (size_t r = 0; r < rank.size(); ++r) rankOf[rank[r]] = int(r);

    auto out = std::make_shared<PartNames>();
    if (!rank.empty()) {
        const PartNames& first = *srcs[rank[0]].names;
        out->gone = first.gone;
        for (const Src& x : srcs) {
            out->holes = std::max(out->holes, x.names->holes);
            out->fillets = std::max(out->fillets, x.names->fillets);
            out->chamfers = std::max(out->chamfers, x.names->chamfers);
        }
    }
    out->faces.resize(now.size());
    std::set<std::string> used;
    std::map<int, int> holeOf;  // cutter source -> its hole number
    std::vector<char> named(now.size(), 0);

    // The order faces are named in: those from the first source, then the others, then the new ones; by index within.
    std::vector<size_t> order(now.size());
    for (size_t f = 0; f < now.size(); ++f) order[f] = f;
    auto rankOfFace = [&](size_t f) {
        if (cands[f].empty()) return int(srcs.size()) + 1;
        int r = int(srcs.size());
        for (const Cand& c : cands[f]) r = std::min(r, rankOf[size_t(old[c.old].src)] + (c.kind == 1 ? int(srcs.size()) : 0));
        return r;
    };
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t c) { return rankOfFace(a) < rankOfFace(c); });

    std::set<size_t> handedOn;  // old prints whose name went on
    for (size_t f : order) {
        if (cands[f].empty()) continue;
        // The face's own source: of several (merged), the first source's, the largest claim first.
        const Cand* pick = &cands[f][0];
        for (const Cand& c : cands[f])
            if (rankOf[size_t(old[c.old].src)] < rankOf[size_t(old[pick->old].src)]) pick = &c;
        const Old& o = old[pick->old];
        const FaceName& was = srcs[size_t(o.src)].names->faces[size_t(o.face)];
        FaceName n;
        std::string alias = was.alias, full = was.full;
        // Split: the pieces in order of where they lie, .a, .b ...
        std::vector<int> pieces = claims[pick->old];
        pieces.erase(std::remove_if(pieces.begin(), pieces.end(), [&](int x) {
                         // A piece that is mainly another source's face (merged into it) is not a piece of this one.
                         const Cand* p2 = &cands[size_t(x)][0];
                         for (const Cand& c : cands[size_t(x)])
                             if (rankOf[size_t(old[c.old].src)] < rankOf[size_t(old[p2->old].src)]) p2 = &c;
                         return p2->old != pick->old;
                     }),
                     pieces.end());
        if (pieces.size() > 1) {
            std::stable_sort(pieces.begin(), pieces.end(), [&](int a, int c) { return positionLess(now[size_t(a)].mid, now[size_t(c)].mid, near); });
            const size_t k = size_t(std::find(pieces.begin(), pieces.end(), int(f)) - pieces.begin());
            alias += "." + splitSuffix(k);
            full += "." + splitSuffix(k);
        }
        if (pick->kind == 1) {
            auto h = holeOf.find(o.src);
            if (h == holeOf.end()) h = holeOf.emplace(o.src, ++out->holes).first;
            alias = "hole" + std::to_string(h->second) + "." + alias;
            full = tag + "/cut:" + full;
        } else if (pick->kind == 2) {
            alias += ".inner";
            full = tag + "/inner:" + full;
        }
        n.alias = uniqueIn(alias, used);
        n.full = full;
        if (cands[f].size() > 1) {
            n.mergedFrom = was.mergedFrom.empty() ? std::vector<std::string>{was.full} : was.mergedFrom;
            for (const Cand& c : cands[f]) {
                if (&c == pick) continue;
                const Old& oc = old[c.old];
                const FaceName& w2 = srcs[size_t(oc.src)].names->faces[size_t(oc.face)];
                for (const std::string& m : w2.mergedFrom.empty() ? std::vector<std::string>{w2.full} : w2.mergedFrom)
                    if (std::find(n.mergedFrom.begin(), n.mergedFrom.end(), m) == n.mergedFrom.end()) n.mergedFrom.push_back(m);
                if (c.old != pick->old && claims[c.old].size() == 1)
                    addGone(*out, {w2.alias, w2.full, cmd, "merged into " + n.alias, oc.p.type, oc.p.mid, oc.p.normal, 0});
            }
        } else if (!was.mergedFrom.empty() && pieces.size() <= 1) {
            n.mergedFrom = was.mergedFrom;
        }
        for (const Cand& c : cands[f]) handedOn.insert(c.old);
        if (pieces.size() > 1 && f == size_t(pieces[0])) {
            std::string into;
            for (size_t k = 0; k < pieces.size(); ++k) into += (k ? ", " : "") + was.alias + "." + splitSuffix(k);
            addGone(*out, {was.alias, was.full, cmd, "split into " + into, o.p.type, o.p.mid, o.p.normal, 0});
        }
        out->faces[f] = std::move(n);
        named[f] = 1;
    }

    // New faces: fillets and chamfers by the faces they join; ExtrudeCrv's by the curve's segments; the rest by where
    // they face.
    const std::string lc = lower(cmd);
    const bool fillet = lc.find("fillet") != std::string::npos || lc.find("blend") != std::string::npos;
    const bool chamfer = lc.find("chamfer") != std::string::npos;
    std::vector<CurveSegments> curves;
    if (lc.rfind("extrude", 0) == 0)
        for (const auto& [id, cg] : step.curves)
            if (const auto* c = ON_Curve::Cast(cg.get())) curves.push_back(segmentsOf(id, *c, tol));
    std::vector<std::string> role(now.size());
    if (!curves.empty()) {
        const CurveSegments& cs = curves[0];
        ON_3dVector d = cs.dir;
        d.Unitize();
        int startCap = -1, endCap = -1;
        double best = ON_DBL_MAX;
        for (size_t f = 0; f < now.size(); ++f) {
            if (named[f] || now[f].type != "plane" || std::fabs(now[f].normal * d) < 0.999) continue;
            const double dist = std::fabs((cs.start - now[f].mid) * now[f].normal);
            if (dist < best) best = dist, startCap = int(f);
        }
        if (startCap >= 0 && best <= near * 10) {
            role[size_t(startCap)] = "cap.start";
            for (size_t f = 0; f < now.size(); ++f)
                if (int(f) != startCap && !named[f] && now[f].type == "plane" && now[f].normal * now[size_t(startCap)].normal < -0.999) endCap = int(f);
            if (endCap >= 0) role[size_t(endCap)] = "cap.end";
        }
        for (size_t f = 0; f < now.size(); ++f) {
            if (named[f] || !role[f].empty()) continue;
            int seg = -1;
            double bestD = ON_DBL_MAX;
            for (size_t k = 0; k < cs.mids.size(); ++k) {
                const ON_3dVector w = now[f].mid - cs.mids[k];
                const double off = (w - (w * d) * d).Length();
                if (off < bestD) bestD = off, seg = int(k);
            }
            if (seg >= 0 && bestD <= std::max(near * 10, 1e-3 * size))
                role[f] = "side:crv" + std::to_string(cs.id) + ".seg" + std::to_string(seg + 1);
        }
    }
    std::vector<int> newFaces;
    for (size_t f = 0; f < now.size(); ++f)
        if (!named[f]) newFaces.push_back(int(f));
    for (int f : newFaces) {
        FaceName n;
        if ((fillet && now[size_t(f)].type != "plane") || (chamfer && now[size_t(f)].type == "plane")) {
            // The two faces it joins (the named neighbours it shares the longest edges with: a fillet's or chamfer's
            // long sides, not its ends), for its long name: the edge it took the place of.
            std::map<int, double> along;
            const ON_BrepFace& face = b.m_F[f];
            for (int li = 0; li < face.LoopCount(); ++li)
                if (const ON_BrepLoop* l = face.Loop(li))
                    for (int ti = 0; ti < l->TrimCount(); ++ti) {
                        const ON_BrepTrim* t = l->Trim(ti);
                        if (!t || t->m_ei < 0) continue;
                        const ON_BrepEdge& e = b.m_E[t->m_ei];
                        double len = 0;
                        const ON_Interval dom = e.Domain();
                        ON_3dPoint q = e.PointAt(dom[0]);
                        for (int k = 1; k <= 8; ++k) {
                            const ON_3dPoint r = e.PointAt(dom.ParameterAt(k / 8.0));
                            len += q.DistanceTo(r);
                            q = r;
                        }
                        for (int k = 0; k < e.m_ti.Count(); ++k) {
                            const ON_BrepTrim& t2 = b.m_T[e.m_ti[k]];
                            const int other = t2.m_li >= 0 ? b.m_L[t2.m_li].m_fi : -1;
                            if (other >= 0 && other != f && named[size_t(other)]) along[other] += len;
                        }
                    }
            std::vector<std::pair<double, int>> byLength;
            for (const auto& [o2, len] : along) byLength.emplace_back(-len, o2);
            std::sort(byLength.begin(), byLength.end());
            std::vector<std::string> joins;
            for (size_t k = 0; k < byLength.size() && k < 2; ++k) joins.push_back(out->faces[size_t(byLength[k].second)].alias);
            std::sort(joins.begin(), joins.end());
            std::string between;
            for (const std::string& j : joins) between += (between.empty() ? "" : "|") + j;
            const std::string word = fillet ? "fillet" : "chamfer";
            const int k = fillet ? ++out->fillets : ++out->chamfers;
            n.alias = uniqueIn(word + std::to_string(k), used);
            n.full = tag + "/" + word + (between.empty() ? std::string() : ":" + between);
        } else {
            n.alias = uniqueIn(whereWord(now[size_t(f)]), used);
            n.full = tag + "/" + (role[size_t(f)].empty() ? n.alias : role[size_t(f)]);
        }
        out->faces[size_t(f)] = std::move(n);
    }

    // The names that did not go on: gone, with what they looked like. Their areas are measured after (card 77N), only for
    // those still among the last kGoneKept.
    std::map<std::pair<std::string, std::string>, size_t> toMeasure;  // (full, alias) -> its old print
    for (size_t k = 0; k < old.size(); ++k) {
        if (handedOn.count(k) || old[k].inner) continue;
        const Src& x = srcs[size_t(old[k].src)];
        // Only the first source's (and the solid itself, changed): a cutter's faces that left nothing are not missed.
        if (rankOf[size_t(old[k].src)] != 0 && !x.s->sameObject) continue;
        const FaceName& was = x.names->faces[size_t(old[k].face)];
        addGone(*out, {was.alias, was.full, cmd, "removed by " + cmd, old[k].p.type, old[k].p.mid, old[k].p.normal, 0});
        toMeasure[{was.full, was.alias}] = k;
    }
    for (GoneName& g : out->gone) {
        const auto it = toMeasure.find({g.full, g.alias});
        if (it == toMeasure.end()) continue;
        const Src& x = srcs[size_t(old[it->second].src)];
        const int face = old[it->second].face;
        if (x.s->areas) {
            const auto known = x.s->areas->find(face);
            g.area = known != x.s->areas->end() ? known->second : ((*x.s->areas)[face] = faceArea(*x.brep, face));
        } else {
            g.area = faceArea(*x.brep, face);
        }
    }
    return out;
}

std::shared_ptr<const PartNames> partNamesFor(const ON_Geometry& g, const std::shared_ptr<const PartNames>& kept, const std::string& madeBy, double tol)
{
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = brepFrom(g, holder);
    if (!b || b->m_F.Count() == 0 || b->m_F.Count() > kMaxNamedFaces) return nullptr;
    if (kept && int(kept->faces.size()) == b->m_F.Count()) return kept;
    auto n = namedOnTheSpot(*b, madeBy.empty() ? std::string("File") : madeBy, 0, tol);
    if (kept) n->gone = kept->gone;
    return n;
}

std::shared_ptr<const PartNames> partNamesOf(const Object& o, double tol)
{
    if (!o.geometry) return nullptr;
    return partNamesFor(*o.geometry, o.partNames, o.madeBy ? stepCommandWord(o.madeBy->command) : std::string(), tol);
}

std::vector<EdgeName> edgeNames(const ON_Brep& b, const PartNames& names)
{
    std::vector<EdgeName> out(size_t(b.m_E.Count()));
    std::map<std::string, std::vector<int>> byPair;
    auto faceName = [&](int f) -> const FaceName* { return f >= 0 && f < int(names.faces.size()) ? &names.faces[size_t(f)] : nullptr; };
    for (int e = 0; e < b.m_E.Count(); ++e) {
        std::vector<int> fs;
        const ON_BrepEdge& ed = b.m_E[e];
        for (int k = 0; k < ed.m_ti.Count(); ++k) {
            const ON_BrepTrim& t = b.m_T[ed.m_ti[k]];
            if (t.m_li >= 0) fs.push_back(b.m_L[t.m_li].m_fi);
        }
        std::vector<std::pair<std::string, std::string>> parts;
        for (int f : fs)
            if (const FaceName* n = faceName(f)) parts.emplace_back(n->alias, n->full);
        if (fs.size() == 2 && fs[0] == fs[1] && !parts.empty())
            parts = {{parts[0].first + ".seam", parts[0].second + ".seam"}};  // a closed face's own seam
        else if (parts.size() == 1)
            parts.emplace_back("open", "open");
        std::sort(parts.begin(), parts.end());
        std::string a, f;
        for (const auto& [x, y] : parts) {
            a += (a.empty() ? "" : "|") + x;
            f += (f.empty() ? "" : "|") + y;
        }
        if (a.empty()) a = f = "edge";
        out[size_t(e)] = {a, f};
        byPair[lower(a)].push_back(e);
    }
    // Two faces meeting along several edges: .2, .3 ... in order of where the edges lie (the first keeps the plain name).
    for (auto& [k, es] : byPair) {
        if (es.size() < 2) continue;
        std::stable_sort(es.begin(), es.end(), [&](int x, int y) {
            const ON_3dPoint px = b.m_E[x].PointAt(b.m_E[x].Domain().Mid()), py = b.m_E[y].PointAt(b.m_E[y].Domain().Mid());
            return positionLess(px, py, 1e-6);
        });
        for (size_t i = 1; i < es.size(); ++i) {
            out[size_t(es[i])].alias += "." + std::to_string(i + 1);
            out[size_t(es[i])].full += "." + std::to_string(i + 1);
        }
    }
    return out;
}

namespace {

bool isIndexText(const std::string& s)
{
    return !s.empty() && s.size() < 9 && std::all_of(s.begin(), s.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); });
}

double angleBetween(const ON_3dVector& a, const ON_3dVector& b)
{
    const double c = std::clamp(a * b, -1.0, 1.0);
    return std::acos(c) * 180 / ON_PI;
}

std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.4g", sig6(v));
    return buf;
}

// The face now most like a gone one: of the same kind, facing the nearest way, its middle nearest; and why, in words.
std::string mostSimilarFace(const ON_Brep& b, const PartNames& names, const GoneName& g, double tol)
{
    const int sign = outwardSignOf(b);
    const ON_BoundingBox box = b.BoundingBox();
    const double size = box.IsValid() ? std::max(box.Diagonal().Length(), 1e-9) : 1;
    int best = -1;
    double bestScore = ON_DBL_MAX;
    Print bp;
    for (int f = 0; f < b.m_F.Count() && f < int(names.faces.size()); ++f) {
        const Print p = printOf(b, f, sign, tol);
        double score = (p.type == g.type ? 0 : 1) + angleBetween(p.normal, g.normal) / 90 + (g.where.IsValid() ? p.mid.DistanceTo(g.where) / size : 0);
        if (score < bestScore) bestScore = score, best = f, bp = p;
    }
    if (best < 0) return "no face is left to compare";
    std::string why = "'" + names.faces[size_t(best)].alias + "' (face " + std::to_string(best) + ", " + names.faces[size_t(best)].full + "): ";
    why += bp.type == g.type ? "the same kind (" + g.type + ")" : "a " + bp.type + " (it was a " + g.type + ")";
    why += ", facing " + num(angleBetween(bp.normal, g.normal)) + " degrees from where it faced";
    if (g.where.IsValid()) why += ", its middle " + num(bp.mid.DistanceTo(g.where)) + " from where its middle was";
    if (g.area > 0) why += ", area " + num(faceArea(b, best)) + " (it was " + num(g.area) + ")";
    return why;
}

const GoneName* goneNamed(const PartNames& n, const std::string& key)
{
    for (auto it = n.gone.rbegin(); it != n.gone.rend(); ++it)
        if (lower(it->alias) == key || lower(it->full) == key) return &*it;
    return nullptr;
}

std::optional<int> faceByName(const PartNames& n, const std::string& key)
{
    for (size_t f = 0; f < n.faces.size(); ++f)
        if (lower(n.faces[f].alias) == key) return int(f);
    for (size_t f = 0; f < n.faces.size(); ++f)
        if (lower(n.faces[f].full) == key) return int(f);
    return std::nullopt;
}

// "top" split: top.a, top.b ... (and deeper splits of them).
std::vector<int> piecesOf(const PartNames& n, const std::string& key)
{
    std::vector<int> out;
    for (size_t f = 0; f < n.faces.size(); ++f) {
        const std::string a = lower(n.faces[f].alias), l = lower(n.faces[f].full);
        for (const std::string& s : {a, l})
            if (s.size() > key.size() + 1 && s.compare(0, key.size(), key) == 0 && s[key.size()] == '.' && std::isalpha(static_cast<unsigned char>(s[key.size() + 1]))) {
                out.push_back(int(f));
                break;
            }
    }
    return out;
}

}  // namespace

std::vector<int> resolveParts(const Document& doc, const Object& o, bool faces, const std::vector<PartRef>& refs, std::string& why, std::vector<std::string>* said)
{
    std::vector<int> out;
    why.clear();
    const double tol = doc.absoluteTolerance();
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = o.geometry ? brepFrom(*o.geometry, holder) : nullptr;
    std::shared_ptr<const PartNames> names;
    std::vector<EdgeName> edges;
    auto ensure = [&]() -> bool {
        if (names) return true;
        if (!b) {
            why = "object " + std::to_string(o.id) + " is not a polysurface: its parts have no names here (give indices).";
            return false;
        }
        names = partNamesOf(o, tol);
        if (!names) {
            why = "object " + std::to_string(o.id) + " has too many faces to name (over " + std::to_string(kMaxNamedFaces) + "): give indices.";
            return false;
        }
        if (!faces) edges = edgeNames(*b, *names);
        return true;
    };
    const std::string what = faces ? "face" : "edge";
    for (const PartRef& r : refs) {
        if (const int* i = std::get_if<int>(&r)) {
            out.push_back(*i);
            continue;
        }
        const std::string given = trim(std::get<std::string>(r));
        if (isIndexText(given)) {
            out.push_back(std::stoi(given));
            continue;
        }
        if (!ensure()) return {};
        const std::string key = lower(given);
        if (faces) {
            if (const auto f = faceByName(*names, key)) {
                out.push_back(*f);
                if (said) said->push_back("'" + given + "' is face " + std::to_string(*f));
                continue;
            }
            // Merged into another face: that face (the name is traced, not guessed).
            bool merged = false;
            for (size_t f = 0; f < names->faces.size() && !merged; ++f)
                for (const std::string& m : names->faces[f].mergedFrom)
                    if (lower(m) == key || (goneNamed(*names, key) && lower(goneNamed(*names, key)->full) == lower(m))) {
                        out.push_back(int(f));
                        if (said) said->push_back("'" + given + "' was merged into '" + names->faces[f].alias + "' (face " + std::to_string(f) + ")");
                        merged = true;
                        break;
                    }
            if (merged) continue;
            if (const auto pieces = piecesOf(*names, key); !pieces.empty()) {
                why = "face '" + given + "' was split; its pieces now:";
                for (int p : pieces) why += " '" + names->faces[size_t(p)].alias + "' (face " + std::to_string(p) + ")";
                why += ". Give one of them (or several).";
                return {};
            }
            if (const GoneName* g = goneNamed(*names, key)) {
                why = "face '" + given + "' no longer exists on object " + std::to_string(o.id) + " (" + g->why + "); the most similar now is " +
                      mostSimilarFace(*b, *names, *g, tol) + ". Not taken: check it is the one you mean and give its name.";
                return {};
            }
            why = "object " + std::to_string(o.id) + " has no face named '" + given + "'. Its faces:";
            for (size_t f = 0; f < names->faces.size() && f < 60; ++f) why += (f ? ", " : " ") + names->faces[f].alias;
            if (names->faces.size() > 60) why += " ...";
            why += " (list_faces gives each with its long name).";
            return {};
        }
        // Edges: the name as listed, or "a|b" in either order with either kind of face name.
        int found = -1;
        for (size_t e = 0; e < edges.size() && found < 0; ++e)
            if (lower(edges[e].alias) == key || lower(edges[e].full) == key) found = int(e);
        std::vector<std::string> sides;
        if (found < 0) {
            size_t a = 0;
            while (true) {
                const size_t bar = key.find('|', a);
                sides.push_back(trim(key.substr(a, bar == std::string::npos ? std::string::npos : bar - a)));
                if (bar == std::string::npos) break;
                a = bar + 1;
            }
            if (sides.size() == 2) {
                std::vector<std::string> as;
                bool all = true;
                std::string missing;
                for (const std::string& s : sides) {
                    if (s == "open") {
                        as.push_back("open");
                        continue;
                    }
                    const auto f = faceByName(*names, s);
                    if (!f) {
                        all = false;
                        missing = s;
                        break;
                    }
                    as.push_back(lower(names->faces[size_t(*f)].alias));
                }
                if (all) {
                    std::sort(as.begin(), as.end());
                    const std::string want = as[0] + "|" + as[1];
                    for (size_t e = 0; e < edges.size() && found < 0; ++e)
                        if (lower(edges[e].alias) == want) found = int(e);
                    if (found < 0) {
                        // Replaced by a fillet or a chamfer between them?
                        for (size_t f = 0; f < names->faces.size(); ++f) {
                            const std::string l = lower(names->faces[f].full);
                            if (l.find("/fillet:" + want) != std::string::npos || l.find("/chamfer:" + want) != std::string::npos) {
                                why = "edge '" + given + "' no longer exists: face '" + names->faces[f].alias + "' (face " + std::to_string(f) + ", " +
                                      names->faces[f].full + ") took its place; its edges now:";
                                for (size_t e = 0; e < edges.size(); ++e)
                                    if (lower(edges[e].alias).find(lower(names->faces[f].alias) + "|") != std::string::npos ||
                                        lower(edges[e].alias).find("|" + lower(names->faces[f].alias)) != std::string::npos)
                                        why += " '" + edges[e].alias + "' (edge " + std::to_string(e) + ")";
                                why += ".";
                                return {};
                            }
                        }
                        why = "faces '" + as[0] + "' and '" + as[1] + "' do not meet along an edge on object " + std::to_string(o.id) + ".";
                        return {};
                    }
                } else {
                    const GoneName* g = goneNamed(*names, missing);
                    why = "edge '" + given + "': face '" + missing + "' " +
                          (g ? "no longer exists (" + g->why + "); the face most like it now is " + mostSimilarFace(*b, *names, *g, tol) + ". Not taken."
                             : "is not one of object " + std::to_string(o.id) + "'s faces (list_faces names them).");
                    return {};
                }
            }
        }
        if (found < 0) {
            why = "object " + std::to_string(o.id) + " has no edge named '" + given + "' (an edge is named by its two faces, 'side.north|top'; list_edges names each).";
            return {};
        }
        out.push_back(found);
        if (said) said->push_back("'" + given + "' is edge " + std::to_string(found));
    }
    return out;
}

std::string subdPartName(int kind, unsigned componentId)
{
    return std::string(kind == 0 ? "vertex" : kind == 1 ? "edge" : "face") + "@" + std::to_string(componentId);
}

std::optional<int> resolveSubDPart(const ON_SubD& s, int kind, const std::string& name, std::string& why)
{
    const std::string key = lower(trim(name));
    if (isIndexText(key)) return std::stoi(key);
    const std::string word = kind == 0 ? "vertex@" : kind == 1 ? "edge@" : "face@";
    if (key.rfind(word, 0) != 0 || !isIndexText(key.substr(word.size()))) {
        why = "a SubD's " + word.substr(0, word.size() - 1) + " is named " + word + "<id> (list_faces / list_edges / list_vertices give each its name), not '" + name + "'.";
        return std::nullopt;
    }
    const unsigned id = unsigned(std::stoul(key.substr(word.size())));
    const SubDNumbering n = subdNumbering(s);
    const std::vector<unsigned>& ids = kind == 0 ? n.vertexIds : kind == 1 ? n.edgeIds : n.faceIds;
    for (size_t i = 0; i < ids.size(); ++i)
        if (ids[i] == id) return int(i);
    why = "the SubD has no " + word.substr(0, word.size() - 1) + " '" + name + "' now (an edit took it away; list them again for what there is).";
    return std::nullopt;
}

std::string partWords(const Object& o, bool face, int index, double tol)
{
    std::string w = std::string(face ? "face " : "edge ") + std::to_string(index);
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = o.geometry ? brepFrom(*o.geometry, holder) : nullptr;
    const auto names = b ? partNamesOf(o, tol) : nullptr;
    if (!names) return w;
    if (face && index >= 0 && index < int(names->faces.size())) return w + " '" + names->faces[size_t(index)].alias + "'";
    if (!face && index >= 0 && index < b->m_E.Count()) return w + " '" + edgeNames(*b, *names)[size_t(index)].alias + "'";
    return w;
}

}  // namespace dn
