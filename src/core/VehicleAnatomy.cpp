// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67F (docs/commands/batch67_vehicles.md "67F"): a car's anatomy (VehicleAnatomy.h): the hard points, the fittings
// placed by them, and check vehicle_anatomy.
#include "core/VehicleAnatomy.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>

#include "core/HardSurface.h"
#include "core/MoreIntersect.h"
#include "core/PointsFromObjects.h"
#include "core/VehicleParts.h"

namespace dn::vehicle {

namespace {

using P = ON_3dPoint;
using V = ON_3dVector;
constexpr double kPi = 3.14159265358979323846;

std::string f2(double v, int d = 2)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", d, v);
    return b;
}

CheckItem item(const std::string& name, bool pass, const std::string& text, const std::string& level = "")
{
    CheckItem c;
    c.item = name;
    c.pass = pass;
    c.text = text;
    c.level = level.empty() ? (pass ? "pass" : "fail") : level;
    return c;
}

bool endsWith(const std::string& s, const std::string& e) { return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0; }

// Per form: the side openings (front to rear) and so the pillars.
void openingsOf(Anatomy& a, const std::string& form, int rows)
{
    auto set = [&](std::initializer_list<SideOpening> o) { a.openings = o; };
    if (form == "suv") set({{"front door glass", true}, {"rear door glass", true}, {"quarter glass", false}});
    else if (form == "van") set({{"front door glass", true}, {"sliding door glass", true}, {"quarter glass", false}});
    else if (form == "sports") set({{"door glass", true}, {"quarter glass", false}});
    else if (form == "convertible") set({{"door glass", true}});
    else if (form == "pickup") {
        if (rows >= 2) set({{"front door glass", true}, {"rear door glass", true}});
        else set({{"door glass", true}});
    } else if (rows >= 2) set({{"front door glass", true}, {"rear door glass", true}});
    else set({{"door glass", true}, {"quarter glass", false}});
    a.pillars.clear();
    for (size_t i = 0; i <= a.openings.size(); ++i) a.pillars.push_back(char('A' + i));
    a.doors = 0;
    for (const auto& o : a.openings) a.doors += o.door;
}

double lastPillarDefault(const std::string& form)
{
    if (form == "sedan") return 0.3;
    if (form == "hatchback") return 0.36;
    if (form == "fastback") return 0.34;
    if (form == "suv") return 0.16;
    if (form == "sports") return 0.3;
    if (form == "pickup") return 0.14;
    if (form == "van") return 0.14;
    return 0.25;
}

}  // namespace

bool anatomyBuilt()
{
    static const bool on = std::getenv("DNURBS_VEHICLE_67F_OFF") == nullptr;
    return on;
}

double Anatomy::beltAt(double x) const
{
    const double t = std::clamp((cowlX - x) / std::max(0.5, cowlX - tail), 0.0, 1.0);
    return beltZ + beltRise * t;
}

std::map<std::string, AnatomyRange> anatomyRanges(const std::string& category)
{
    std::map<std::string, AnatomyRange> out;
    Json entry;
    std::string why;
    if (!library().resolve(category, entry, why)) return out;
    const Json* an = entry.get("anatomy");
    if (!an || !an->isObject()) return out;
    for (const auto& [k, v] : an->fields)
        if (v.isArray() && v.items.size() == 2 && v.items[0].isNumber() && v.items[1].isNumber()) {
            AnatomyRange r;
            r.lo = v.items[0].n, r.hi = v.items[1].n, r.set = true;
            out[k] = r;
        }
    return out;
}

Anatomy anatomyOf(const Package& p)
{
    Anatomy a;
    if (p.family != "car") return a;
    a.car = true;
    const std::string& f = p.form;
    const double wb = p.n("wheelbase"), d = p.n("wheel_d");
    a.frontAxle = wb;
    a.nose = wb + p.n("front_overhang");
    a.tail = -p.n("rear_overhang");
    a.wheelR = d / 2;
    a.width = p.n("width");
    const double belt = p.n("belt"), roof = p.n("roof"), deck = p.n("deck");
    a.open = roof <= belt + 0.05;
    a.cowlX = wb - p.n("cowl");
    a.cowlZ = belt;
    a.headerX = wb - p.n("roof_front");
    a.roofZ = roof;
    a.roofRearX = wb - p.n("roof_rear");
    a.rearBaseX = std::max(wb - p.n("rear_glass_base"), a.tail + 0.06);
    a.rearBaseZ = std::max(deck, belt);
    if (f == "pickup") a.rearBaseX = a.roofRearX - 0.05, a.rearBaseZ = belt;
    a.screenBow = p.n("screen_bow", f == "van" ? 0.1 : f == "sports" ? 0.17 : 0.13);
    a.rearBow = f == "pickup" || f == "van" || f == "suv" ? 0.05 : 0.1;
    a.beltZ = belt;
    a.beltRise = p.n("belt_rise", f == "sports" || f == "fastback" ? 0.04 : 0.02);
    a.shoulderZ = belt - 0.07;
    a.rail = p.n("rail", f == "sports" ? 0.055 : 0.07);
    a.dloTopZ = roof - 0.035 - a.rail;
    const int rows = std::max(1, int(std::lround(p.n("rows", 2))));
    openingsOf(a, f, rows);
    // Pillar widths seen from the side (across the pillar).
    for (size_t i = 0; i < a.pillars.size(); ++i) {
        const char c = a.pillars[i];
        const bool last = i + 1 == a.pillars.size();
        const std::string key = std::string(1, char(std::tolower(c))) + "_pillar";
        const double def = c == 'A' ? (f == "sports" ? 0.075 : 0.085) : last ? lastPillarDefault(f) : (f == "suv" && c == 'C' ? 0.1 : 0.085);
        a.pillarWidth[c] = p.n(key, def);
    }
    a.pillarsBlack = p.n("glass_wrap", 0) > 0.5 || p.n("pillar_black", 0) > 0.5;
    // The doors: the B pillar behind the first row's seat, the C pillar (with a quarter glass) behind the second's.
    const double hip1 = wb - p.n("first_row"), pitch = p.n("row_pitch", 0.85);
    const double archR = d / 2 + std::max(0.035, p.n("arch_gap", 0.05));
    const bool twoDoor = !a.openings.empty() && a.openings[0].name == "door glass";
    a.bX = twoDoor ? hip1 - 0.3 : hip1 - 0.2;
    if (f == "van") a.bX = hip1 - 0.25;
    // Clear of the rear arch: a rear door reaches round it (the dogleg), a long coupe door ends in front of it.
    a.bX = std::max(a.bX, archR + (twoDoor ? 0.08 : 0.35));
    if (a.openings.size() >= 3) {
        const double hip2 = hip1 - pitch;
        a.cX = f == "van" ? hip2 - 0.45 : hip2 - 0.32;
        a.cX = std::clamp(a.cX, archR + 0.1, a.bX - 0.6);
    } else if (twoDoor && a.openings.size() == 2) {
        a.cX = a.bX;  // a coupe: the quarter glass right behind the door
    }
    const double aFoot = a.cowlX - a.screenBow;
    const double archFrontRear = wb - archR;  // the front arch's rear edge
    a.frontDoorFrontX = std::min(aFoot - 0.02, archFrontRear - 0.06);
    a.frontDoorRearX = a.bX;
    // The rear door's rear edge at the belt: the C pillar's middle (a quarter glass behind) or the rear pillar's foot.
    const double slopeR = (a.roofRearX - a.rearBaseX) / std::max(0.2, roof - a.rearBaseZ);
    const double last = a.pillarWidth[a.pillars.back()];
    const double rearCornerAtBelt = a.rearBaseX + a.rearBow;
    if (a.openings.size() >= 3) a.rearDoorRearX = a.cX;
    else if (a.doors >= 2) a.rearDoorRearX = rearCornerAtBelt + last * std::sqrt(1 + slopeR * slopeR) - 0.025;
    else a.rearDoorRearX = a.bX;
    a.sillZ = p.n("ground_clearance") + (f == "sports" ? 0.09 : 0.12);
    const double fl = p.n("front_lip"), noseZ = p.n("nose"), rl = p.n("rear_lip");
    a.bonnetFrontX = a.nose - std::clamp(0.3 * (noseZ - fl), 0.1, 0.2);
    a.bumperFrontZ = fl + 0.45 * (noseZ - fl);
    a.bumperRearZ = rl + 0.45 * (deck - rl);
    a.lampZ1 = noseZ - 0.035;
    a.lampZ0 = std::max(a.bumperFrontZ + 0.03, a.lampZ1 - std::clamp(0.3 * (noseZ - fl), 0.06, 0.16));
    a.tailLampZ1 = deck - (f == "pickup" ? 0.14 : 0.035);  // a pickup's: on the bed's corner posts, under its rim
    a.tailLampZ0 = std::max(a.bumperRearZ + 0.04, a.tailLampZ1 - 0.13);
    a.ranges = anatomyRanges(p.category);
    return a;
}

// ---------------------------------------------------------------- rays

void BodyRays::add(const ON_Brep& b, double tol)
{
    breps_.push_back(std::make_shared<ON_Brep>(b));
    std::unique_ptr<ON_Mesh> m = dn::meshOfBrep(b, tol);
    if (!m) return;
    m->ConvertQuadsToTriangles();
    for (int i = 0; i < m->FaceCount(); ++i) {
        const ON_MeshFace& f = m->m_F[i];
        Tri t;
        t.a = P(m->m_V[f.vi[0]]), t.b = P(m->m_V[f.vi[1]]), t.c = P(m->m_V[f.vi[2]]);
        t.n = ON_CrossProduct(t.b - t.a, t.c - t.a);
        if (!t.n.Unitize()) continue;
        tris_.push_back(t);
    }
}

bool BodyRays::hit(const P& from, const V& dirIn, double reach, P& at, V& normal) const
{
    if (hitMesh(from, dirIn, reach, at, normal)) return true;
    V dir = dirIn;
    if (!dir.Unitize()) return false;
    // On the surfaces: the point, and the normal from two rays beside it.
    auto cast = [&](const P& o, P& q) {
        double best = -1;
        for (const auto& b : breps_) {
            const double t = dn::rayToBrep(*b, o, dir, reach);
            if (t >= 0 && (best < 0 || t < best)) best = t;
        }
        if (best < 0) return false;
        q = o + dir * best;
        return true;
    };
    if (!cast(from, at)) return false;
    V u = ON_CrossProduct(dir, V(0, 0, 1));
    if (!u.Unitize()) u = V(1, 0, 0);
    V w = ON_CrossProduct(dir, u);
    w.Unitize();
    P a, c;
    if (cast(from + u * 0.01, a) && cast(from + w * 0.01, c)) {
        normal = ON_CrossProduct(a - at, c - at);
        if (normal.Unitize()) {
            if (normal * dir > 0) normal = -normal;
            return true;
        }
    }
    normal = -dir;
    return true;
}

bool BodyRays::hitMesh(const P& from, const V& dirIn, double reach, P& at, V& normal) const
{
    V dir = dirIn;
    if (!dir.Unitize()) return false;
    double best = reach;
    const Tri* hitT = nullptr;
    for (const Tri& t : tris_) {
        const V e1 = t.b - t.a, e2 = t.c - t.a;
        const V pv = ON_CrossProduct(dir, e2);
        const double det = e1 * pv;
        if (std::fabs(det) < 1e-14) continue;
        const double inv = 1.0 / det;
        const V tv = from - t.a;
        const double u = (tv * pv) * inv;
        if (u < -1e-9 || u > 1 + 1e-9) continue;
        const V qv = ON_CrossProduct(tv, e1);
        const double v = (dir * qv) * inv;
        if (v < -1e-9 || u + v > 1 + 1e-9) continue;
        const double s = (e2 * qv) * inv;
        // Only faces looking back at the ray (the body's outside): a ray slipping through a gap in the mesh then misses
        // instead of landing on the far side's inside, and is cast on the surfaces.
        if (t.n * dir > 0) continue;
        if (s > 1e-6 && s < best) best = s, hitT = &t;
    }
    if (!hitT) return false;
    at = from + dir * best;
    normal = hitT->n;
    if (normal * dir > 0) normal = -normal;
    return true;
}

double BodyRays::distance(const P& q, P* nearest) const
{
    double best = 1e300;
    P bestP = q;
    for (const Tri& t : tris_) {
        // The nearest point on the triangle (by its regions: a corner, an edge, the inside).
        const V ab = t.b - t.a, ac = t.c - t.a, ap = q - t.a;
        const double d1 = ab * ap, d2 = ac * ap;
        P c;
        if (d1 <= 0 && d2 <= 0) c = t.a;
        else {
            const V bp = q - t.b;
            const double d3 = ab * bp, d4 = ac * bp;
            if (d3 >= 0 && d4 <= d3) c = t.b;
            else {
                const double vc = d1 * d4 - d3 * d2;
                if (vc <= 0 && d1 >= 0 && d3 <= 0) c = t.a + ab * (d1 / (d1 - d3));
                else {
                    const V cp = q - t.c;
                    const double d5 = ab * cp, d6 = ac * cp;
                    if (d6 >= 0 && d5 <= d6) c = t.c;
                    else {
                        const double vb = d5 * d2 - d1 * d6;
                        if (vb <= 0 && d2 >= 0 && d6 <= 0) c = t.a + ac * (d2 / (d2 - d6));
                        else {
                            const double va = d3 * d6 - d5 * d4;
                            if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) c = t.b + (t.c - t.b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
                            else {
                                const double den = 1.0 / (va + vb + vc);
                                c = t.a + ab * (vb * den) + ac * (vc * den);
                            }
                        }
                    }
                }
            }
        }
        const double dd = c.DistanceTo(q);
        if (dd < best) best = dd, bestP = c;
    }
    if (nearest) *nearest = bestP;
    return best;
}

// ---------------------------------------------------------------- the fittings

namespace {

struct Lumps {
    std::unique_ptr<ON_Brep> b;
    void add(std::unique_ptr<ON_Brep> x)
    {
        if (!x) return;
        if (!b) b = std::move(x);
        else b->Append(*x);
    }
};

const Part* shellNamed(const Package& pk, const char* name)
{
    for (const Part& x : pk.parts)
        if (x.role == "shell" && x.name == name) return &x;
    return nullptr;
}

const Part* partOf(const Package& pk, const std::string& role, const std::string& name)
{
    for (const Part& x : pk.parts)
        if (x.role == role && x.name == name) return &x;
    return nullptr;
}

void addPart(Package& pk, std::unique_ptr<ON_Brep> b, const std::string& role, const std::string& name)
{
    if (!b) {
        pk.notes.push_back("the " + name + " could not be fitted");
        return;
    }
    if (b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    Part part;
    part.geometry = std::shared_ptr<const ON_Geometry>(b.release());
    part.role = role;
    part.name = name;
    pk.parts.push_back(std::move(part));
}

void addCurve(Package& pk, const std::vector<P>& ptsIn, const std::string& name, const ON_Brep* on = nullptr)
{
    // Snapped onto the body's surface (the mesh the rays found it on is a few millimetres off), lifted 3 mm; a point far
    // off it (a ray through a gap) left out.
    std::vector<P> pts;
    for (const P& q : ptsIn) {
        ON_3dPoint near;
        if (!on || !dn::closestPointOn(*on, q, near)) {
            pts.push_back(q);
            continue;
        }
        if (near.DistanceTo(q) > 0.03) continue;
        V up = q - near;
        if (!up.Unitize()) up = V(0, 0, 1);
        pts.push_back(near + up * 0.003);
    }
    // In runs without a jump (a left-out point splits the line), each a polyline through its points.
    std::vector<std::vector<P>> runs(1);
    for (size_t i = 0; i < pts.size(); ++i) {
        if (i && pts[i].DistanceTo(pts[i - 1]) > 0.12) runs.emplace_back();
        runs.back().push_back(pts[i]);
    }
    // The longest run only: one line a name, so the package's part count stays the same when its history remakes it.
    std::sort(runs.begin(), runs.end(), [](const auto& x, const auto& y) { return x.size() > y.size(); });
    runs.resize(1);
    for (const auto& r : runs) {
        if (r.size() < 2) continue;
        ON_3dPointArray a;
        for (const P& q : r) a.Append(q);
        auto c = std::make_unique<ON_PolylineCurve>(a);
        if (!c->IsValid()) continue;
        Part part;
        part.geometry = std::shared_ptr<const ON_Geometry>(c.release());
        part.role = "seam";
        part.name = name;
        pk.parts.push_back(std::move(part));
    }
}

ON_Plane frameAt(const P& at, const V& nIn)
{
    V z = nIn;
    z.Unitize();
    V y = V(0, 0, 1) - z * z.z;
    if (!y.Unitize()) y = V(1, 0, 0);
    V x = ON_CrossProduct(y, z);
    x.Unitize();
    return ON_Plane(at, x, y);
}

// Radial projection in plan round a vertical axis at (cx, 0): the body's point at angle phi (0 straight ahead along
// `sign` x: towards the nose for 1, the tail for -1) and height z.
struct Radial {
    const BodyRays* rays;
    double cx, sign;
    bool at(double phi, double z, P& q, V& n) const
    {
        const V dir(sign * std::cos(phi), std::sin(phi), 0);
        const P far(cx + dir.x * 6, dir.y * 6, z);
        return rays->hit(far, -dir, 12, q, n);
    }
    // The angle where the hit's |y| (or, `byX`, its x along `sign`) reaches `want`, between a and b (monotone).
    double solve(double a, double b, double z, double want, bool byX) const
    {
        P q;
        V n;
        auto val = [&](double phi) {
            if (!at(phi, z, q, n)) return 1e9;
            return byX ? q.x * sign : std::fabs(q.y);
        };
        const double va = val(a), vb = val(b);
        const bool rising = vb > va;
        for (int it = 0; it < 40; ++it) {
            const double m = (a + b) / 2, vm = val(m);
            if ((vm < want) == rising) a = m;
            else b = m;
        }
        return (a + b) / 2;
    }
};

// A grid on the body by radial projection: phi from p0 to p1, z from zLo(t) to zHi(t) (t 0..1 along phi).
bool radialGrid(const Radial& r, double p0, double p1, const std::function<double(double)>& zLo, const std::function<double(double)>& zHi, int nu, int nv,
                std::vector<std::vector<P>>& g, std::vector<std::vector<V>>& n)
{
    g.assign(size_t(nu), {});
    n.assign(size_t(nu), {});
    for (int i = 0; i < nu; ++i) {
        const double t = double(i) / (nu - 1), phi = p0 + (p1 - p0) * t;
        for (int j = 0; j < nv; ++j) {
            const double s = double(j) / (nv - 1), z = zLo(t) + (zHi(t) - zLo(t)) * s;
            P q;
            V nn;
            if (!r.at(phi, z, q, nn)) return false;
            g[size_t(i)].push_back(q);
            n[size_t(i)].push_back(nn);
        }
    }
    return true;
}

std::vector<std::vector<P>> mirrorY(const std::vector<std::vector<P>>& g)
{
    std::vector<std::vector<P>> m = g;
    for (auto& row : m) {
        for (auto& q : row) q.y = -q.y;
        std::reverse(row.begin(), row.end());
    }
    return m;
}
std::vector<std::vector<V>> mirrorY(const std::vector<std::vector<V>>& g)
{
    std::vector<std::vector<V>> m = g;
    for (auto& row : m) {
        for (auto& q : row) q.y = -q.y;
        std::reverse(row.begin(), row.end());
    }
    return m;
}

}  // namespace

void fitCarAnatomy(Package& pk, const Params& prm)
{
    const Anatomy A = anatomyOf(pk);
    if (!A.car) return;
    const Part* body = shellNamed(pk, "body");
    if (!body) return;
    const ON_Brep* bb = ON_Brep::Cast(body->geometry.get());
    if (!bb) return;
    BodyRays lower, all;
    lower.add(*bb);
    all.add(*bb);
    const Part* gh = shellNamed(pk, "greenhouse");
    if (gh)
        if (const ON_Brep* g = ON_Brep::Cast(gh->geometry.get())) all.add(*g);
    const ON_BoundingBox box = bb->BoundingBox();
    const double nose = box.m_max.x, tail = box.m_min.x, W2 = (box.m_max.y - box.m_min.y) / 2;
    const std::string& f = pk.form;

    // ---- headlamps in the front corners, wrapping round them (the bonnet's front edge above, the fascia below).
    PartSpec ls = specOf("lamp", prm);
    if (prm.partValues.find("lamp.shape") == prm.partValues.end()) ls.shape = f == "suv" || f == "pickup" ? "split" : "slim";
    if (!prm.partValues.count("lamp.width")) ls.v["width"] = std::min(0.42, W2 * 0.4);
    if (!prm.partValues.count("lamp.height")) ls.v["height"] = A.lampZ1 - A.lampZ0;
    const double lampW = ls.get("width"), lampH = std::min(ls.get("height"), A.lampZ1 - A.bumperFrontZ - 0.01);
    double lampInnerY = std::max(0.05, W2 - 0.04 - lampW);  // the lamp's inner end on the front face
    // The plan's corner radii (VehicleBody.cpp): a lamp wraps round the corner onto the side.
    const double prN = pk.n("plan_round", f == "van" ? 0.35 : 0.45), prT = pk.n("plan_round_rear", 0.35);
    const Radial front{&lower, nose - 0.7, 1};
    const double zMidLamp = A.lampZ1 - lampH / 2;
    const double phiSide = std::atan2(W2 + 1, 0.7 - 0.2);  // well round on the side
    const double phiIn = front.solve(0.0, phiSide, zMidLamp, lampInnerY, false);
    // The lamp runs round onto the side to behind the corner's rounding.
    const double wrapTo = std::min(A.bonnetFrontX - 0.05, nose - 0.62 * prN - 0.06);
    const double phiOut = front.solve(phiIn, kPi / 2, zMidLamp, wrapTo, true);
    {
        Lumps L;
        const std::string shape = ls.shapeOr();
        std::vector<std::vector<P>> g;
        std::vector<std::vector<V>> n;
        if (shape == "round") {
            // Round lamps: the cells (card 67C) on the corner, facing out of it.
            P q;
            V nn;
            const double phiC = phiIn + 0.35 * (phiOut - phiIn);
            if (front.at(phiC, zMidLamp, q, nn)) {
                PartSpec rs = ls;
                rs.v["height"] = std::min(lampH, ls.get("height"));
                rs.v["depth"] = 0.03;
                std::string why;
                auto one = makePart(rs, frameAt(q, nn), why);
                if (one) {
                    ON_Brep other(*one);
                    ON_Xform m;
                    m.Mirror(ON_3dPoint::Origin, V(0, 1, 0));
                    other.Transform(m);
                    L.add(std::move(one));
                    L.add(std::make_unique<ON_Brep>(other));
                }
            }
        } else if (radialGrid(front, phiIn, phiOut, [&](double t) { return A.lampZ1 - lampH * (1 - (shape == "split" ? 0.45 : 0.35) * t); },
                              [&](double) { return A.lampZ1; }, 9, 4, g, n)) {
            L.add(conformalSlab(g, n, 0.004, 0.009));
            L.add(conformalSlab(mirrorY(g), mirrorY(n), 0.004, 0.009));
            // The daytime light: a bright line along the lamp's top edge.
            std::vector<std::vector<P>> gd;
            std::vector<std::vector<V>> nd;
            if (radialGrid(front, phiIn + 0.04 * (phiOut - phiIn), phiOut - 0.04 * (phiOut - phiIn), [&](double) { return A.lampZ1 - 0.024; },
                           [&](double) { return A.lampZ1 - 0.01; }, 9, 2, gd, nd)) {
                Lumps D;
                D.add(conformalSlab(gd, nd, 0.0, 0.014));
                D.add(conformalSlab(mirrorY(gd), mirrorY(nd), 0.0, 0.014));
                if (D.b) addPart(pk, std::move(D.b), "fitting", "daytime lights");
            }
            if (shape == "split") {
                // A lower block under the inner end.
                std::vector<std::vector<P>> g2;
                std::vector<std::vector<V>> n2;
                const double zb = std::max(A.bumperFrontZ + 0.01, A.lampZ1 - lampH - 0.09);
                if (radialGrid(front, phiIn, phiIn + 0.45 * (phiOut - phiIn), [&](double) { return zb; }, [&](double) { return zb + 0.06; }, 5, 3, g2, n2)) {
                    L.add(conformalSlab(g2, n2, 0.004, 0.006));
                    L.add(conformalSlab(mirrorY(g2), mirrorY(n2), 0.004, 0.006));
                }
            }
        }
        if (L.b) {
            // The grille stops short of where the lamps really begin.
            for (int i = 0; i < L.b->m_F.Count(); ++i) {
                const ON_BoundingBox fb = L.b->m_F[i].BoundingBox();
                if (fb.Center().y > 0.002) lampInnerY = std::min(lampInnerY, fb.m_min.y);
            }
            addPart(pk, std::move(L.b), "fitting", "headlamps");
            pk.fittedShapes["headlamps"] = shape;
            pk.fittedValues["headlamps.width"] = lampW;
            pk.fittedValues["headlamps.height"] = lampH;
            pk.fittedValues["headlamps.cells"] = ls.get("cells");
        }
    }
    // ---- the grille opening between the lamps' inner ends, from the bumper line up to under the bonnet's front edge;
    // the lower intake under the bumper line.
    {
        const bool shapeRound = ls.shapeOr() == "round";
        PartSpec gs = specOf("grille", prm);
        if (!prm.partValues.count("grille.shape")) gs.shape = f == "suv" || f == "pickup" ? "bars" : "mesh";
        const bool closed = gs.shapeOr() == "closed";
        const double gy = std::max(0.08, lampInnerY - 0.035);
        // At the lamps' inner ends' angle (both by the same radial projection), so the grille stops just short of them at
        // every height.
        const double phiG = std::min(front.solve(0.0, phiIn, (A.bumperFrontZ + A.lampZ1) / 2, gy, false), shapeRound ? 1e9 : 0.93 * phiIn);
        Lumps L, Bars;
        std::vector<std::vector<P>> g;
        std::vector<std::vector<V>> n;
        const double z0 = A.bumperFrontZ + 0.025, z1 = closed ? z0 + 0.035 : A.lampZ1 - 0.012;
        if (radialGrid(front, -phiG, phiG, [&](double) { return z0; }, [&](double t) { return z1 - (closed ? 0 : 0.02 * std::fabs(2 * t - 1)); }, 9, 4, g, n)) {
            L.add(conformalSlab(g, n, 0.006, 0.009));
            if (!closed) {
                // Its bars (card 67C's grille kinds: bars, or a mesh of bars both ways), lying in the opening.
                const int nb = std::clamp(int(std::lround(gs.get("bars"))), 2, 9);
                const double bw = std::min(0.012, (z1 - z0) / (3.0 * (nb + 1)));
                for (int b = 1; b <= nb; ++b) {
                    const double zb = z0 + (z1 - z0) * b / (nb + 1);
                    std::vector<std::vector<P>> gb;
                    std::vector<std::vector<V>> nbv;
                    if (radialGrid(front, -phiG * 0.97, phiG * 0.97, [&](double) { return zb - bw / 2; }, [&](double) { return zb + bw / 2; }, 9, 2, gb, nbv))
                        Bars.add(conformalSlab(gb, nbv, 0.002, 0.014));
                }
                if (gs.shapeOr() == "mesh") {
                    const int nc = std::max(3, int(std::lround(nb * 2 * gy / std::max(0.05, z1 - z0) * 0.6)));
                    const double dph = 0.004 / std::max(0.2, nose - front.cx);
                    for (int c = 1; c <= nc; ++c) {
                        const double ph = -phiG * 0.97 + 2 * phiG * 0.97 * c / (nc + 1);
                        std::vector<std::vector<P>> gc;
                        std::vector<std::vector<V>> ncv;
                        if (radialGrid(front, ph - dph, ph + dph, [&](double) { return z0 + 0.01; }, [&](double) { return z1 - 0.01; }, 2, 4, gc, ncv)) {
                            // Rows along the bar (up), two points across it.
                            std::vector<std::vector<P>> g2(4);
                            std::vector<std::vector<V>> n2(4);
                            for (int j = 0; j < 4; ++j)
                                for (int i = 0; i < 2; ++i) g2[size_t(j)].push_back(gc[size_t(i)][size_t(j)]), n2[size_t(j)].push_back(ncv[size_t(i)][size_t(j)]);
                            Bars.add(conformalSlab(g2, n2, 0.002, 0.013));
                        }
                    }
                }
            }
        }
        if (L.b) addPart(pk, std::move(L.b), "fitting", "grille");
        if (Bars.b) addPart(pk, std::move(Bars.b), "fitting", "grille bars");
        // The lower intake.
        std::vector<std::vector<P>> gi;
        std::vector<std::vector<V>> ni;
        const double zi0 = pk.n("front_lip") + 0.05, zi1 = A.bumperFrontZ - 0.035;
        if (zi1 > zi0 + 0.04) {
            const double phiI = front.solve(0.0, phiSide, (zi0 + zi1) / 2, std::min(W2 * 0.62, gy + 0.12), false);
            if (radialGrid(front, -phiI, phiI, [&](double) { return zi0; }, [&](double t) { return zi1 - 0.015 * std::fabs(2 * t - 1); }, 9, 3, gi, ni))
                addPart(pk, conformalSlab(gi, ni, 0.006, 0.009), "fitting", "lower intake");
        }
        // The bumper line round the nose, from behind one front corner to the other.
        std::vector<P> line;
        const double phiB = front.solve(0.0, kPi / 2, A.bumperFrontZ, A.frontAxle + A.wheelR + 0.12, true);
        for (int k = 0; k <= 60; ++k) {
            const double phi = -phiB + 2 * phiB * k / 60.0;
            P q;
            V nn;
            if (front.at(phi, A.bumperFrontZ, q, nn) && (line.empty() || q.DistanceTo(line.back()) < 0.2)) line.push_back(q + nn * 0.003);
        }
        addCurve(pk, line, "front bumper line", bb);
    }
    // ---- tail lamps in the rear corners, wrapping round them.
    {
        const Radial rear{&lower, tail + 0.7, -1};
        const double zm = (A.tailLampZ0 + A.tailLampZ1) / 2;
        const double tw = std::min(0.42, W2 * 0.42);
        // A narrowing tail (a teardrop): the inner end within the tail's own half width there.
        double tailHalf = W2;
        {
            P q;
            V nn;
            if (lower.hit(P(tail + 0.1, 3, zm), V(0, -1, 0), 6, q, nn)) tailHalf = q.y;
        }
        const double phiTi = rear.solve(0.0, std::atan2(W2 + 1, 0.5), zm, std::max(0.1, std::min(W2 - 0.04 - tw * 0.7, 0.6 * tailHalf)), false);
        const double phiTo = rear.solve(phiTi, kPi / 2, zm, -(tail + std::max(0.2, 0.8 * prT + 0.08)), true);
        std::vector<std::vector<P>> g;
        std::vector<std::vector<V>> n;
        Lumps L;
        // Every hit on the tail's own corner (a ray slipping through an open bed would land on its far wall): else wrap
        // less far round.
        for (double share : {1.0, 0.7, 0.45}) {
            const double p1 = phiTi + share * (phiTo - phiTi);
            if (!radialGrid(rear, phiTi, p1, [&](double t) { return A.tailLampZ0 + 0.03 * t; }, [&](double) { return A.tailLampZ1; }, 8, 4, g, n)) continue;
            bool onCorner = true;
            for (const auto& row : g)
                for (const P& q : row) onCorner = onCorner && q.x < tail + 0.6 && std::fabs(q.y) < W2 + 0.02;
            if (!onCorner) continue;
            L.add(conformalSlab(g, n, 0.004, 0.009));
            L.add(conformalSlab(mirrorY(g), mirrorY(n), 0.004, 0.009));
            break;
        }
        // An open bed's rear corner posts (a pickup): upright lamps on the corners, from the side.
        if (!L.b) {
            std::vector<std::vector<P>> gv;
            std::vector<std::vector<V>> nv;
            bool ok = true;
            for (int i = 0; i < 5 && ok; ++i) {
                const double z = A.tailLampZ1 - 0.32 + 0.24 * i / 4.0;
                std::vector<P> row;
                std::vector<V> nr;
                for (double dx : {0.02, 0.04, 0.062}) {
                    P q;
                    V nn;
                    ok = ok && lower.hit(P(tail + dx, 3, z), V(0, -1, 0), 6, q, nn);
                    row.push_back(q);
                    nr.push_back(nn);
                }
                gv.push_back(row);
                nv.push_back(nr);
            }
            if (ok) {
                L.add(conformalSlab(gv, nv, 0.004, 0.009));
                L.add(conformalSlab(mirrorY(gv), mirrorY(nv), 0.004, 0.009));
            }
        }
        if (L.b) addPart(pk, std::move(L.b), "fitting", "tail lamps");
        std::vector<P> line;
        const double phiB = rear.solve(0.0, kPi / 2, A.bumperRearZ, -(A.wheelR + 0.12), true);
        for (int k = 0; k <= 60; ++k) {
            const double phi = -phiB + 2 * phiB * k / 60.0;
            P q;
            V nn;
            if (rear.at(phi, A.bumperRearZ, q, nn) && (line.empty() || q.DistanceTo(line.back()) < 0.2)) line.push_back(q + nn * 0.003);
        }
        addCurve(pk, line, "rear bumper line", bb);
    }
    // ---- mirrors on the sail, at the A-pillar's foot.
    {
        PartSpec ms = specOf("mirror", prm);
        Lumps L;
        // An open car's: on the door's top in front of the windscreen's pillar.
        double x = A.cowlX - A.screenBow - (A.open ? 0.02 : 0.1), z = A.beltAt(A.cowlX) + (A.open ? -0.04 : 0.05);
        // A closed car's: on the sail just ahead of the first side glass's foot (the A pillar's foot).
        const Part* first = nullptr;
        for (const Part& w : pk.parts)
            if (w.role == "window" && endsWith(w.name, " left") && w.name.find("glass") != std::string::npos && w.geometry)
                if (!first || w.geometry->BoundingBox().Center().x > first->geometry->BoundingBox().Center().x) first = &w;
        if (const ON_Brep* fb = first ? ON_Brep::Cast(first->geometry.get()) : nullptr; fb && fb->m_F.Count() && !A.open) {
            const ON_Surface* s = fb->m_F[0].SurfaceOf();
            const ON_BoundingBox b = fb->BoundingBox();
            double bx = -1e300;
            for (int i = 0; s && i <= 20; ++i)
                for (int j = 0; j <= 20; ++j) {
                    const P q = s->PointAt(s->Domain(0).ParameterAt(i / 20.0), s->Domain(1).ParameterAt(j / 20.0));
                    if (q.z < b.m_min.z + 0.04) bx = std::max(bx, q.x);
                }
            if (bx > -1e299) x = bx + 0.03, z = b.m_min.z + 0.05;
        }
        for (int s : {1, -1}) {
            P q;
            V nn;
            if (!all.hit(P(x, s * 3.0, z), V(0, -s, 0), 6, q, nn)) continue;
            // The stalk out sideways (the sail may face up a little), the housing level.
            nn = V(0.15 * nn.x, s * 1.0, 0.12);
            nn.Unitize();
            std::string why;
            L.add(makePart(ms, frameAt(q - nn * 0.004, nn), why));
        }
        if (L.b) addPart(pk, std::move(L.b), "fitting", "mirrors");
    }
    // ---- door handles on the shoulder line, near each door's rear edge.
    {
        PartSpec hs = specOf("handle", prm);
        if (!prm.partValues.count("handle.shape")) hs.shape = f == "sports" ? "flush" : "bar";
        const double z = A.shoulderZ - 0.01;
        // Each door's rear edge as cut (the seams follow the pillars), at the handle's height.
        auto seamAt = [&](const char* name, double fallback) {
            for (const Part& x : pk.parts)
                if (x.role == "seam" && x.name == name)
                    if (const ON_Curve* c = ON_Curve::Cast(x.geometry.get())) {
                        double best = 1e9, bx = fallback;
                        for (int k = 0; k <= 60; ++k) {
                            const P q = c->PointAt(c->Domain().ParameterAt(k / 60.0));
                            if (std::fabs(q.z - z) < best) best = std::fabs(q.z - z), bx = q.x;
                        }
                        return bx;
                    }
            return fallback;
        };
        std::vector<double> xs = {seamAt(A.doors >= 2 ? "front door rear edge left" : "door rear edge left", A.frontDoorRearX) + 0.2};
        if (A.doors >= 2) xs.push_back(seamAt("rear door rear edge left", A.rearDoorRearX) + 0.19);
        for (int s : {1, -1}) {
            Lumps L;
            for (double x : xs) {
                P q;
                V nn;
                if (!lower.hit(P(x, s * 3.0, z), V(0, -s, 0), 6, q, nn)) continue;
                std::string why;
                L.add(makePart(hs, frameAt(q, nn), why));
            }
            if (L.b) addPart(pk, std::move(L.b), "fitting", s > 0 ? "door handles left" : "door handles right");
        }
    }
    // ---- wipers parked on the cowl along the windscreen's foot.
    {
        const Part* ws = partOf(pk, "window", "windscreen");
        if (!ws) ws = partOf(pk, "glass", "windscreen");
        BodyRays glass;
        if (ws)
            if (const ON_Brep* wb = ON_Brep::Cast(ws->geometry.get())) glass.add(*wb, 0.003);
        if (!glass.empty()) {
            const ON_BoundingBox gb = ws->geometry->BoundingBox();
            const double zFoot = gb.m_min.z;
            const double half = std::max(0.2, (gb.m_max.y - gb.m_min.y) / 2);
            Lumps L;
            // Two blades parked side by side, each a little higher at its tip.
            const double blades[2][2] = {{-0.86, -0.06}, {0.02, 0.8}};
            for (const auto& bl : blades) {
                std::vector<std::vector<P>> g;
                std::vector<std::vector<V>> n;
                bool ok = true;
                const int nu = 8;
                for (int i = 0; i < nu && ok; ++i) {
                    const double t = double(i) / (nu - 1);
                    const double y = half * (bl[0] + (bl[1] - bl[0]) * t);
                    const double z = zFoot + 0.028 + 0.012 * t;
                    std::vector<P> row;
                    std::vector<V> nr;
                    for (double dz : {-0.011, 0.011}) {
                        P q;
                        V nn;
                        if (!glass.hit(P(gb.m_max.x + 2, y, z + dz), V(-1, 0, 0), 6, q, nn)) {
                            ok = false;
                            break;
                        }
                        row.push_back(q);
                        nr.push_back(nn);
                    }
                    g.push_back(row);
                    n.push_back(nr);
                }
                if (ok) L.add(conformalSlab(g, n, 0.001, 0.012));
                // The arm's pivot on the cowl in front of the blade's start, under the bonnet's rear edge.
                P q;
                V nn;
                const double py = half * bl[0] + 0.03;
                const double footX = gb.m_max.x - A.screenBow * (py / half) * (py / half);
                if (lower.hit(P(footX + 0.03, py, zFoot + 0.12), V(0, 0, -1), 0.5, q, nn)) {
                    ON_Cylinder cyl(ON_Circle(ON_Plane(q - V(0, 0, 0.01), V(0, 0, 1)), 0.016), 0.028);
                    if (ON_Brep* c = ON_BrepCylinder(cyl, true, true)) L.add(std::unique_ptr<ON_Brep>(c));
                }
            }
            if (L.b) addPart(pk, std::move(L.b), "fitting", "wipers");
        }
    }
}

// ---------------------------------------------------------------- check vehicle_anatomy

namespace {

struct Cloud {
    std::vector<P> pts;
    bool ok() const { return !pts.empty(); }
};

void sampleOf(const ON_Geometry& g, Cloud& c, double tol = 0.004)
{
    if (const ON_Brep* b = ON_Brep::Cast(&g)) {
        if (auto m = dn::meshOfBrep(*b, tol))
            for (int i = 0; i < m->VertexCount(); ++i) c.pts.push_back(P(m->m_V[i]));
        // A face's untrimmed surface on a grid too (a pane's edges, where the mesh has few points).
        for (int fi = 0; fi < b->m_F.Count(); ++fi) {
            const ON_BrepFace& f = b->m_F[fi];
            if (f.m_li.Count() != 1 || b->m_L[f.m_li[0]].m_ti.Count() > 4) continue;
            const ON_Surface* s = f.SurfaceOf();
            if (!s) continue;
            const ON_Interval du = s->Domain(0), dv = s->Domain(1);
            for (int i = 0; i <= 30; ++i)
                for (int j = 0; j <= 30; ++j) c.pts.push_back(s->PointAt(du.ParameterAt(i / 30.0), dv.ParameterAt(j / 30.0)));
        }
    } else if (const ON_Curve* cv = ON_Curve::Cast(&g)) {
        const ON_Interval d = cv->Domain();
        for (int k = 0; k <= 40; ++k) c.pts.push_back(cv->PointAt(d.ParameterAt(k / 40.0)));
    }
}

Cloud cloudOf(const Part* p)
{
    Cloud c;
    if (p && p->geometry) sampleOf(*p->geometry, c);
    return c;
}

// The pieces of a part (the lumps of a brep: faces joined by shared edges) as clouds.
std::vector<Cloud> piecesOf(const Part* p)
{
    std::vector<Cloud> out;
    const ON_Brep* b = p && p->geometry ? ON_Brep::Cast(p->geometry.get()) : nullptr;
    if (!b) return out;
    const int nf = b->m_F.Count();
    std::vector<int> comp(size_t(nf), -1);
    int nc = 0;
    for (int s = 0; s < nf; ++s) {
        if (comp[size_t(s)] >= 0) continue;
        std::vector<int> stack = {s};
        comp[size_t(s)] = nc;
        while (!stack.empty()) {
            const int fi = stack.back();
            stack.pop_back();
            const ON_BrepFace& f = b->m_F[fi];
            for (int li = 0; li < f.m_li.Count(); ++li) {
                const ON_BrepLoop& l = b->m_L[f.m_li[li]];
                for (int ti = 0; ti < l.m_ti.Count(); ++ti) {
                    const ON_BrepTrim& t = b->m_T[l.m_ti[ti]];
                    if (t.m_ei < 0) continue;
                    const ON_BrepEdge& e = b->m_E[t.m_ei];
                    for (int k = 0; k < e.m_ti.Count(); ++k) {
                        const int f2 = b->m_T[e.m_ti[k]].FaceIndexOf();
                        if (f2 >= 0 && comp[size_t(f2)] < 0) comp[size_t(f2)] = nc, stack.push_back(f2);
                    }
                }
            }
        }
        ++nc;
    }
    out.resize(size_t(nc));
    for (int fi = 0; fi < nf; ++fi) {
        std::unique_ptr<ON_Brep> one(b->DuplicateFace(fi, false));
        if (one) sampleOf(*one, out[size_t(comp[size_t(fi)])]);
    }
    out.erase(std::remove_if(out.begin(), out.end(), [](const Cloud& c) { return !c.ok(); }), out.end());
    return out;
}

ON_BoundingBox boxOf(const Cloud& c)
{
    ON_BoundingBox b;
    for (const P& q : c.pts) b.Set(q, b.IsValid());
    return b;
}

// Within a band of z: the largest and smallest x, and the largest |y|.
struct Band {
    double xMax = -1e300, xMin = 1e300, yMax = 0;
    bool any = false;
};
Band bandOf(const Cloud& c, double z0, double z1, bool leftOnly)
{
    Band b;
    for (const P& q : c.pts) {
        if (q.z < z0 || q.z > z1) continue;
        if (leftOnly && q.y < 0.0) continue;
        b.any = true;
        b.xMax = std::max(b.xMax, q.x), b.xMin = std::min(b.xMin, q.x), b.yMax = std::max(b.yMax, std::fabs(q.y));
    }
    return b;
}

std::string rangeText(const AnatomyRange& r, const char* unit)
{
    const bool deg = unit[0] == 'd';
    return "(" + f2(r.lo, deg ? 0 : 2) + " to " + f2(r.hi, deg ? 0 : 2) + " " + unit + ")";
}

}  // namespace

std::vector<CheckItem> checkAnatomy(const Package& pk)
{
    std::vector<CheckItem> out;
    if (pk.family != "car") {
        out.push_back(item("anatomy", true, "a car's anatomy (pillars, bonnet, fascia, doors) is checked on cars; this is a " + pk.family, "info"));
        return out;
    }
    const Anatomy A = anatomyOf(pk);
    auto range = [&](const std::string& k, double lo, double hi) {
        auto it = A.ranges.find(k);
        if (it != A.ranges.end()) return it->second;
        AnatomyRange r;
        r.lo = lo, r.hi = hi, r.set = true;
        return r;
    };
    // The body surfaces (the body, the greenhouse) the fittings must touch.
    BodyRays body;
    const ON_Brep* lowerBody = nullptr;
    for (const Part& x : pk.parts)
        if (x.role == "shell" && !x.hidden)
            if (const ON_Brep* b = ON_Brep::Cast(x.geometry.get())) {
                body.add(*b, 0.004);
                if (x.name == "body") lowerBody = b;
            }
    if (body.empty() || !lowerBody) {
        out.push_back(item("body", false, "no body surface: the anatomy is drawn on the body (Body=1)"));
        return out;
    }
    const ON_BoundingBox lb = lowerBody->BoundingBox();
    const double W2 = (lb.m_max.y - lb.m_min.y) / 2, nose = lb.m_max.x, tail = lb.m_min.x;
    // The front axle from the wheels.
    double frontAxle = A.frontAxle, wheelZ = A.wheelR;
    for (const Part& x : pk.parts)
        if (x.role == "wheel" && x.geometry) {
            const ON_BoundingBox wb = x.geometry->BoundingBox();
            if (wb.Center().x > frontAxle - 0.5) frontAxle = wb.Center().x, wheelZ = wb.Center().z;
        }
    // ---- the glass: the windscreen, the side panes (left), the rear glass.
    const Part* ws = partOf(pk, "window", "windscreen");
    if (!ws) ws = partOf(pk, "glass", "windscreen");
    const Cloud screen = cloudOf(ws);
    struct Pane {
        std::string name;
        Cloud c;
        ON_BoundingBox b;
    };
    std::vector<Pane> side;
    for (const Part& x : pk.parts)
        if ((x.role == "window" || x.role == "pane") && endsWith(x.name, " left") && x.name.find("glass") != std::string::npos) {
            Pane p;
            p.name = x.name;
            p.c = cloudOf(&x);
            p.b = boxOf(p.c);
            if (p.c.ok()) side.push_back(std::move(p));
        }
    std::sort(side.begin(), side.end(), [](const Pane& a, const Pane& b) { return a.b.Center().x > b.b.Center().x; });
    const Cloud rearGlass = cloudOf(partOf(pk, "window", "rear glass"));
    // The windscreen's foot and top along its middle; its rake from vertical.
    double footX = A.cowlX, footZ = A.beltZ, rake = -1;
    if (screen.ok()) {
        P lo(0, 0, 1e300), hi(0, 0, -1e300);
        for (const P& q : screen.pts)
            if (std::fabs(q.y) < 0.12) {
                if (q.z < lo.z) lo = q;
                if (q.z > hi.z) hi = q;
            }
        if (hi.z > lo.z + 0.05) {
            rake = std::atan2(lo.x - hi.x, hi.z - lo.z) * 180 / kPi;
            footX = lo.x, footZ = lo.z;
        }
    }
    if (!A.open) {
        const AnatomyRange r = range("screen_rake", 45, 70);
        CheckItem c = item("screen_rake", rake >= r.lo && rake <= r.hi,
                           rake < 0 ? "no windscreen to measure" : "the windscreen leans back " + f2(rake, 1) + " deg from vertical " + rangeText(r, "deg"));
        c.value = rake, c.limit = r.hi, c.hasValue = rake >= 0, c.hasLimit = true, c.unit = "deg";
        out.push_back(c);
    }
    {
        const AnatomyRange r = range("dash_to_axle", 0.2, 0.8);
        const double v = frontAxle - footX;
        CheckItem c = item("dash_to_axle", v >= r.lo && v <= r.hi, "the front axle to the windscreen's foot (the cowl point) " + f2(v) + " m " + rangeText(r, "m"));
        c.value = v, c.hasValue = true, c.unit = " m";
        out.push_back(c);
        const AnatomyRange r2 = range("cowl_height", 0.4, 0.9);
        const double h = footZ - wheelZ;
        CheckItem c2 = item("cowl_height", h >= r2.lo && h <= r2.hi, "the cowl point " + f2(h) + " m over the front axle " + rangeText(r2, "m"));
        c2.value = h, c2.hasValue = true, c2.unit = " m";
        out.push_back(c2);
    }
    // ---- the pillars, seen from the side at the DLO's mid height.
    if (!A.open) {
        double dloLo = 1e300, dloHi = -1e300;
        for (const Pane& p : side) dloLo = std::min(dloLo, p.b.m_min.z), dloHi = std::max(dloHi, p.b.m_max.z);
        const double zm = side.empty() ? (A.beltZ + A.dloTopZ) / 2 : (dloLo + dloHi) / 2;
        const double z0 = zm - 0.04, z1 = zm + 0.04;
        // An edge's lean from vertical: its x at two heights (the smallest or the largest x there).
        auto leanOf = [&](const Cloud& c, bool useMin) {
            const Band a = bandOf(c, zm - 0.1, zm - 0.06, true), b = bandOf(c, zm + 0.06, zm + 0.1, true);
            if (!a.any || !b.any) return 0.0;
            const double xa = useMin ? a.xMin : a.xMax, xb = useMin ? b.xMin : b.xMax;
            return std::atan2(std::fabs(xa - xb), 0.16);
        };
        // Edges along the side, front to rear: the windscreen's side edge, each pane's front and rear, the rear glass.
        std::vector<std::pair<char, double>> widths;
        if (screen.ok() && !side.empty()) {
            const Band s = bandOf(screen, z0, z1, true), p0 = bandOf(side.front().c, z0, z1, true);
            if (s.any && p0.any) widths.push_back({'A', std::max(0.0, (s.xMin - p0.xMax) * std::cos(leanOf(screen, true)))});
            for (size_t i = 1; i < side.size(); ++i) {
                const Band a = bandOf(side[i - 1].c, z0, z1, true), b = bandOf(side[i].c, z0, z1, true);
                if (a.any && b.any) widths.push_back({char('A' + i), std::max(0.0, (a.xMin - b.xMax) * std::cos(leanOf(side[i].c, false)))});
            }
            const Band last = bandOf(side.back().c, z0, z1, true);
            Band rg = bandOf(rearGlass, z0, z1, true);
            if (!rg.any) rg = bandOf(rearGlass, zm, A.roofZ, true);
            if (last.any && rg.any) widths.push_back({char('A' + side.size()), std::max(0.0, (last.xMin - rg.xMax) * std::cos(leanOf(rearGlass, false)))});
            else if (last.any)
                // No rear glass at that height (a high deck): the rear pillar runs to the greenhouse's back.
                if (const Part* gh = partOf(pk, "shell", "greenhouse")) {
                    const Band g = bandOf(cloudOf(gh), z0, z1, true);
                    if (g.any) widths.push_back({char('A' + side.size()), std::max(0.0, last.xMin - g.xMin)});
                }
        }
        for (char c : A.pillars) {
            const std::string key = std::string(1, char(std::tolower(c))) + "_pillar";
            const AnatomyRange r = range(key, c == 'A' ? 0.05 : 0.04, c == A.pillars.back() ? 0.9 : 0.16);
            auto it = std::find_if(widths.begin(), widths.end(), [&](const auto& w) { return w.first == c; });
            std::string t;
            bool ok;
            double v = 0;
            if (it == widths.end()) {
                ok = false;
                t = std::string(1, c) + "-pillar: none (" + (c == 'B' ? "one pane runs on where a B pillar stands" : "no glass on both sides of it") + ")";
            } else {
                v = it->second;
                ok = v >= r.lo && v <= r.hi;
                t = std::string(1, c) + "-pillar " + f2(v, 3) + " m wide " + rangeText(r, "m");
            }
            CheckItem ci = item(key, ok, t);
            ci.value = v, ci.hasValue = it != widths.end(), ci.unit = " m";
            out.push_back(ci);
        }
        // The DLO's height over the overall height.
        if (!side.empty()) {
            const AnatomyRange r = range("dlo_share", 0.18, 0.4);
            double top = dloHi;
            for (const Part& x : pk.parts)
                if (x.role == "shell" && !x.hidden && x.geometry) top = std::max(top, x.geometry->BoundingBox().m_max.z);
            const double v = (dloHi - dloLo) / std::max(0.5, top);
            CheckItem c = item("dlo_share", v >= r.lo && v <= r.hi,
                               "the side glass (DLO) " + f2(dloHi - dloLo) + " m high, " + f2(v) + " of the height " + rangeText(r, "of the height"));
            c.value = v, c.hasValue = true;
            out.push_back(c);
        }
    }
    // ---- the fittings: touching the body, not sunk.
    auto touch = [&](const Cloud& c, double& gap, double& outside) {
        gap = 1e300, outside = 0;
        const size_t step = std::max<size_t>(1, c.pts.size() / 60);
        for (size_t i = 0; i < c.pts.size(); i += step) {
            P nearest;
            const double d = body.distance(c.pts[i], &nearest);
            gap = std::min(gap, d);
            // Outside: away from the car's middle line at that height.
            const V away = c.pts[i] - P(c.pts[i].x, 0, std::min(c.pts[i].z, 0.6 * lb.m_max.z));
            if ((c.pts[i] - nearest) * away > 0) outside = std::max(outside, d);
        }
    };
    std::string floating;
    int fittings = 0;
    for (const Part& x : pk.parts) {
        if (x.role != "fitting" || !x.geometry) continue;
        // Pieces that touch (a mirror's housing on its stalk, a handle's grip on its posts) count as one.
        std::vector<Cloud> pieces = piecesOf(&x);
        for (bool merged = true; merged;) {
            merged = false;
            for (size_t i = 0; i < pieces.size() && !merged; ++i)
                for (size_t j = i + 1; j < pieces.size() && !merged; ++j) {
                    ON_BoundingBox a = boxOf(pieces[i]);
                    const ON_BoundingBox b = boxOf(pieces[j]);
                    a.m_min -= V(0.003, 0.003, 0.003), a.m_max += V(0.003, 0.003, 0.003);
                    ON_BoundingBox both;
                    if (both.Intersection(a, b)) {
                        pieces[i].pts.insert(pieces[i].pts.end(), pieces[j].pts.begin(), pieces[j].pts.end());
                        pieces.erase(pieces.begin() + long(j));
                        merged = true;
                    }
                }
        }
        for (const Cloud& c : pieces) {
            ++fittings;
            double gap, outside;
            touch(c, gap, outside);
            const bool flo = gap > 0.012, sunk = outside < 0.001;
            if (flo || sunk) floating += (floating.empty() ? "" : "; ") + x.name + (flo ? " floats " + f2(gap * 1000, 0) + " mm off the body" : " sunk into the body");
        }
    }
    out.push_back(item("attached", floating.empty(),
                       floating.empty() ? "all " + std::to_string(fittings) + " fittings sit on the body: none floats off it (gap 12 mm at most) or sinks into it" : floating));
    // ---- the wipers parked on the cowl at the windscreen's foot.
    {
        const auto blades = piecesOf(partOf(pk, "fitting", "wipers"));
        std::string bad;
        int n = 0;
        for (const Cloud& c : blades) {
            const ON_BoundingBox b = boxOf(c);
            if (b.Diagonal().Length() < 0.1) continue;  // a pivot alone
            ++n;
            const bool low = b.m_min.z <= footZ + 0.06 && b.m_min.z >= footZ - 0.06;
            const bool along = b.m_max.y - b.m_min.y > 2 * (b.m_max.z - b.m_min.z);
            if (!low || !along)
                bad += (bad.empty() ? "" : "; ") + std::string("a blade ") + (low ? "standing up off the glass" : "at " + f2(b.m_min.z - footZ, 2) + " m over the glass's foot");
        }
        const bool ok = n >= 1 && bad.empty();
        out.push_back(item("wipers", ok, n == 0 ? "no wipers" : ok ? std::to_string(n) + " wiper blades parked along the windscreen's foot on the cowl" : bad));
    }
    // ---- the mirrors at the A-pillar's foot.
    {
        const auto ms = piecesOf(partOf(pk, "fitting", "mirrors"));
        // The A-pillar's foot: the first side pane's front-bottom corner, else the windscreen's foot corner.
        P foot(footX - A.screenBow, W2, A.beltZ);
        if (!side.empty()) {
            const Band b = bandOf(side.front().c, side.front().b.m_min.z, side.front().b.m_min.z + 0.05, true);
            if (b.any) foot = P(b.xMax, b.yMax, side.front().b.m_min.z);
        }
        std::string bad;
        int housings = 0;
        for (const Cloud& c : ms) {
            const ON_BoundingBox b = boxOf(c);
            if (b.Diagonal().Length() < 0.06) continue;  // a stalk
            ++housings;
            const P m = b.Center();
            const double dx = std::fabs(m.x - foot.x), dz = m.z - foot.z;
            if (dx > 0.22 || dz < -0.08 || dz > 0.2)
                bad += (bad.empty() ? "" : "; ") + std::string("a mirror ") + f2(dx, 2) + " m along and " + f2(dz, 2) + " m up from the A-pillar's foot";
        }
        const bool ok = housings >= 2 && bad.empty();
        out.push_back(item("mirrors", ok, housings < 2 ? "no mirror pair" : ok ? "both mirrors on the sail at the A-pillar's foot" : bad));
    }
    // ---- the door cuts at the pillars, clear of the arches; the handles on the shoulder line inside a door.
    std::vector<std::pair<double, double>> doors;  // front, rear x at the belt (left side)
    {
        auto seamX = [&](const std::string& name, double z) {
            const Cloud c = cloudOf(partOf(pk, "seam", name));
            double best = 1e300, x = 0;
            for (const P& q : c.pts)
                if (std::fabs(q.z - z) < best) best = std::fabs(q.z - z), x = q.x;
            return best < 0.08 ? x : -1e300;
        };
        const double zb = A.beltZ - 0.06;
        std::string bad;
        double ff = seamX("front door front edge left", zb);
        if (ff < -1e299) ff = seamX("door front edge left", zb);
        const double fr = seamX("front door rear edge left", zb);
        const double rr = seamX("rear door rear edge left", zb);
        // The B pillar from the glass.
        double bMid = A.bX;
        // At the glass's foot (the B pillar leans a little).
        if (side.size() >= 2) {
            const Band f0 = bandOf(side[0].c, side[0].b.m_min.z, side[0].b.m_min.z + 0.04, true), r1 = bandOf(side[1].c, side[1].b.m_min.z, side[1].b.m_min.z + 0.04, true);
            bMid = f0.any && r1.any ? (f0.xMin + r1.xMax) / 2 : (side[0].b.m_min.x + side[1].b.m_max.x) / 2;
        }
        if (A.doors >= 2) {
            if (fr < -1e299) bad += "no front door rear edge; ";
            else if (std::fabs(fr - bMid) > 0.07) bad += "the front door's rear edge " + f2(fr - bMid) + " m off the B pillar; ";
            if (rr < -1e299) bad += "no rear door rear edge; ";
            else {
                // At the belt it meets the rear pillar's foot: behind the rear door glass.
                double glassRear = A.rearDoorRearX;
                if (side.size() >= 2) glassRear = bandOf(side[1].c, side[1].b.m_min.z, side[1].b.m_min.z + 0.04, true).xMin;
                if (rr > glassRear + 0.06 || rr < glassRear - 0.25) bad += "the rear door's rear edge " + f2(rr - glassRear) + " m from its glass's rear corner; ";
                // Clear of the rear arch.
                const Cloud c = cloudOf(partOf(pk, "seam", "rear door rear edge left"));
                double near = 1e300;
                for (const P& q : c.pts) near = std::min(near, std::hypot(q.x, q.z - A.wheelR));
                if (near < A.wheelR + 0.06) bad += "the rear door's edge runs into the rear arch; ";
            }
            doors = {{ff, fr}, {fr, rr}};
        } else {
            const double dr = seamX("door rear edge left", zb);
            if (dr < -1e299) bad += "no door rear edge; ";
            else if (std::fabs(dr - bMid) > 0.08 && side.size() >= 2) bad += "the door's rear edge " + f2(dr - bMid) + " m off the B pillar; ";
            doors = {{ff, dr}};
        }
        // The front door's front edge: at the A pillar's foot, or just behind the front arch when the A pillar stands over
        // or ahead of the front wheel (a van).
        const double wantFF = std::min(footX - A.screenBow - 0.02, frontAxle - A.wheelR - 0.1);
        if (ff < -1e299) bad += "no front door front edge; ";
        else if (std::fabs(ff - wantFF) > 0.12)
            bad += "the front door's front edge " + f2(ff - wantFF) + " m from the A-pillar's foot (or the front arch); ";
        out.push_back(item("door_cuts", bad.empty(),
                           bad.empty() ? "the door cuts follow the pillars (front edge at the A-pillar's foot, rear edges at the B and rear pillars) and clear the arches"
                                       : bad.substr(0, bad.size() - 2)));
    }
    {
        const auto hs = piecesOf(partOf(pk, "fitting", "door handles left"));
        std::string bad;
        int n = 0;
        for (const Cloud& c : hs) {
            const ON_BoundingBox b = boxOf(c);
            if (b.m_max.x - b.m_min.x < 0.06) continue;  // a post of a bar handle
            ++n;
            const P m = b.Center();
            const bool onLine = m.z <= A.beltZ - 0.01 && m.z >= A.beltZ - 0.16;
            bool inDoor = false;
            for (const auto& [a, b2] : doors)
                if (a > -1e299 && b2 > -1e299 && m.x < a - 0.03 && m.x > b2 + 0.03) inDoor = true;
            if (!onLine || !inDoor)
                bad += (bad.empty() ? "" : "; ") + std::string("a handle at x ") + f2(m.x) + ", " + f2(A.beltZ - m.z) + " m under the belt" + (inDoor ? "" : " outside every door");
        }
        const bool ok = n > 0 && bad.empty();
        out.push_back(item("handles", ok, n == 0 ? "no door handles" : ok ? std::to_string(n) + " handles (left) on the shoulder line, each inside its door" : bad));
    }
    // ---- the lamps in the corners; the grille in the fascia between the headlamps.
    {
        const auto lamps = piecesOf(partOf(pk, "fitting", "headlamps"));
        const Cloud grille = cloudOf(partOf(pk, "fitting", "grille"));
        std::string bad;
        double innerL = 1e300, lampLo = 1e300, lampHi = -1e300;
        int corners = 0;
        // Round the corner: from the front face (near the nose) back onto the side (a point of it as far out as the
        // body's side there, where the side faces sideways).
        auto ontoSide = [&](const Cloud& c, double xFrom, double xTo, double facing = 0.5) {
            const size_t step = std::max<size_t>(1, c.pts.size() / 80);
            for (size_t i = 0; i < c.pts.size(); i += step) {
                const P& q = c.pts[i];
                if (q.y <= 0 || q.x < xFrom || q.x > xTo) continue;
                ON_3dPoint at;
                V nn;
                if (body.hit(P(q.x, 3, q.z), V(0, -1, 0), 6, at, nn) && at.y - q.y < 0.02 && std::fabs(nn.y) > facing) return true;
            }
            return false;
        };
        for (const Cloud& c : lamps) {
            const ON_BoundingBox b = boxOf(c);
            if (b.Center().y < 0) continue;
            innerL = std::min(innerL, b.m_min.y);
            lampLo = std::min(lampLo, b.m_min.z), lampHi = std::max(lampHi, b.m_max.z);
            if (b.m_max.x >= nose - 0.12 && b.m_max.x - b.m_min.x >= 0.08 && ontoSide(c, -1e9, nose - 0.1)) ++corners;
            // Round lamps do not wrap: in the corner is enough.
            else if (pk.fittedShapes.count("headlamps") && pk.fittedShapes.at("headlamps") == "round" && b.m_max.y >= 0.6 * W2 && b.m_max.x >= nose - 0.4) ++corners;
        }
        if (corners == 0) bad += "the headlamps do not sit in the front corners (wrapping round onto the side); ";
        const auto tails = piecesOf(partOf(pk, "fitting", "tail lamps"));
        int tc = 0;
        for (const Cloud& c : tails) {
            const ON_BoundingBox b = boxOf(c);
            if (b.Center().y <= 0) continue;
            if (b.m_min.x <= tail + 0.12 && b.m_max.x - b.m_min.x >= 0.05 && ontoSide(c, tail + 0.03, 1e9, 0.3)) ++tc;
            // In the corner without wrapping far (a pickup's on the bed's corner posts, a high or narrow tail's).
            else if (b.m_min.x <= tail + 0.1 && b.m_max.y >= (pk.form == "pickup" ? 0.55 : 0.7) * W2) ++tc;
        }
        if (tc == 0) bad += "the tail lamps do not sit in the rear corners (wrapping round onto the side); ";
        out.push_back(item("lamps", bad.empty(), bad.empty() ? "headlamps and tail lamps sit in the corners and wrap round them" : bad.substr(0, bad.size() - 2)));
        std::string gbad;
        const bool closedFront = grille.ok() && !partOf(pk, "fitting", "grille bars") && pk.fittedShapes.count("headlamps") &&
                                 boxOf(grille).m_max.z - boxOf(grille).m_min.z < 0.06;
        if (!grille.ok()) gbad = "no grille; ";
        else if (closedFront) {
            // A closed front: no opening, a panel low in the fascia between the lamps.
            const ON_BoundingBox g = boxOf(grille);
            if (innerL < 1e299 && g.m_max.y > innerL + 0.04) gbad += "the closed front's panel runs out past the headlamps' inner ends; ";
        } else {
            const ON_BoundingBox g = boxOf(grille);
            if (g.m_max.x < nose - 0.15) gbad += "the grille is not in the front fascia; ";
            if (innerL < 1e299 && g.m_max.y > innerL + 0.04) gbad += "the grille runs out past the headlamps' inner ends; ";
            if (lampHi > -1e299 && (g.m_max.z < 0.5 * (lampLo + lampHi) || g.m_min.z > lampHi))
                gbad += "the grille is not between the headlamps (its top " + f2(g.m_max.z) + " m against the lamps' " + f2(lampLo) + " to " + f2(lampHi) + " m); ";
        }
        out.push_back(item("grille", gbad.empty(), gbad.empty() ? "the grille opening sits in the fascia between the headlamps" : gbad.substr(0, gbad.size() - 2)));
    }
    // ---- the bonnet: shut lines along the fender tops, at the cowl and over the lamps.
    {
        const Cloud l = cloudOf(partOf(pk, "seam", "bonnet edge left")), rear = cloudOf(partOf(pk, "seam", "bonnet rear edge")),
                    front = cloudOf(partOf(pk, "seam", "bonnet front edge"));
        std::string bad;
        if (!l.ok()) bad += "no shut line along the fender top; ";
        else if (boxOf(l).m_min.y < 0.25 * W2) bad += "the bonnet's side shut line runs in the middle of the bonnet, not along the fender top; ";
        if (!rear.ok()) bad += "no shut line at the cowl; ";
        else if (std::fabs(boxOf(rear).Center().x - footX) > 0.2) bad += "the bonnet's rear edge " + f2(boxOf(rear).Center().x - footX) + " m from the windscreen's foot; ";
        if (!front.ok()) bad += "no bonnet front edge over the lamps and the grille; ";
        out.push_back(item("bonnet", bad.empty(), bad.empty() ? "the bonnet is bounded by shut lines along the fender tops, at the cowl and over the lamps" : bad.substr(0, bad.size() - 2)));
    }
    return out;
}

}  // namespace dn::vehicle
