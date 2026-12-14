// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66A: check style_fit for jewelry (JewelryFit.h).
#include "core/JewelryFit.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>

#include "core/Document.h"
#include "core/Jewelry.h"
#include "core/JewelryStyle.h"
#include "core/Measure.h"
#include "core/Meshing.h"

namespace dn::jewelry::fit {

const char* const kRoleKey = "Jewelry.Role";
const char* const kUnitKey = "Jewelry.Unit";
const char* const kFaceKey = "Jewelry.Face";
const char* const kBandKey = "Jewelry.Band";
const char* const kPieceKey = "Jewelry.Piece";
const char* const kFabricationKey = "Jewelry.Fabrication";

namespace {

using dn::form::FitShape;
constexpr const char* kSlot = "jewelry.piece";
constexpr double kPi = 3.14159265358979323846;

bool isMetal(const std::string& role) { return role != "gem"; }
// The parts that make the piece's body under its decoration.
bool isBody(const std::string& role) { return role == "shank" || role == "band" || role == "plate" || role == "step" || role == "table"; }
// The parts that are not the decorated face (the band round the finger, the fittings).
bool isFitting(const std::string& role) { return role == "shank" || role == "band" || role == "post" || role == "bail"; }

std::shared_ptr<DisplayMesh> meshOf(const ON_Geometry& g)
{
    MeshSettings ms;
    ms.maxDeviation = 0.02;
    ms.maxAngle = 14;
    if (const ON_Brep* b = ON_Brep::Cast(&g)) return std::make_shared<DisplayMesh>(meshBrep(*b, ms));
    if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) {
        std::unique_ptr<ON_Brep> b(e->BrepForm());
        if (b) return std::make_shared<DisplayMesh>(meshBrep(*b, ms));
    }
    if (const ON_Mesh* m = ON_Mesh::Cast(&g)) return std::make_shared<DisplayMesh>(displayOf(*m));
    return nullptr;
}

struct GemRow {
    GemSpec spec;
    ON_3dPoint at;   // the girdle's middle, in the unit's face frame (mm)
    ON_3dPoint world;
    double size() const { return std::max(spec.width, spec.length); }
};

// The front view of one unit: a grid over its face, the top-most part in each cell.
struct Front {
    double cell = 0.08, x0 = 0, y0 = 0;
    int n = 0;
    std::vector<float> top, bottom, bodyTop;
    std::vector<signed char> role;  // index into roles, -1 empty
    std::vector<std::string> roles;
    bool inReach(int i, int j, double radius) const { return std::hypot(x0 + (i + 0.5) * cell, y0 + (j + 0.5) * cell) <= radius; }
};

struct Analysis {
    const Piece* piece = nullptr;
    double k = 1;                    // model units per mm
    std::vector<GemRow> gems;        // unit 0's
    int centre = -1;                 // the largest gem
    std::vector<int> partsOfUnit;    // unit 0's part indices
    Front front;
    bool frontMade = false;
    double radius = 10;              // mm
    ON_Plane face;                   // unit 0's (model units)
    ON_Xform toFace;                 // model -> face frame in mm

    double z(const ON_3dPoint& p) const { return (toFace * p).z; }

    const Front& getFront()
    {
        if (frontMade) return front;
        frontMade = true;
        Front& F = front;
        const double R = radius * 1.18 + 1.0;
        F.cell = std::clamp(R / 180.0, 0.04, 0.15);
        F.n = int(std::ceil(2 * R / F.cell));
        F.x0 = F.y0 = -0.5 * F.n * F.cell;
        const size_t N = size_t(F.n) * size_t(F.n);
        F.top.assign(N, -1e9f);
        F.bottom.assign(N, 1e9f);
        F.bodyTop.assign(N, -1e9f);
        F.role.assign(N, -1);
        std::map<std::string, int> roleIx;
        for (int pi : partsOfUnit) {
            const Part& part = piece->parts[size_t(pi)];
            if (part.role == "post" || part.role == "bail") continue;
            auto m = meshOf(*part.geometry);
            if (!m) continue;
            if (!roleIx.count(part.role)) {
                roleIx[part.role] = int(F.roles.size());
                F.roles.push_back(part.role);
            }
            const signed char ri = static_cast<signed char>(roleIx[part.role]);
            const bool metal = isMetal(part.role), body = isBody(part.role);
            std::vector<ON_3dPoint> v(m->vertices.size());
            for (size_t i = 0; i < v.size(); ++i) v[i] = toFace * m->vertices[i];
            auto tri = [&](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) {
                // Below the face's depth (a ring's band under the finger): not seen from the front.
                if (a.z < -3.5 && b.z < -3.5 && c.z < -3.5) return;
                const double minx = std::min({a.x, b.x, c.x}), maxx = std::max({a.x, b.x, c.x});
                const double miny = std::min({a.y, b.y, c.y}), maxy = std::max({a.y, b.y, c.y});
                int i0 = std::max(0, int(std::floor((minx - F.x0) / F.cell))), i1 = std::min(F.n - 1, int(std::floor((maxx - F.x0) / F.cell)));
                int j0 = std::max(0, int(std::floor((miny - F.y0) / F.cell))), j1 = std::min(F.n - 1, int(std::floor((maxy - F.y0) / F.cell)));
                const double d = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
                if (std::fabs(d) < 1e-12) return;
                for (int j = j0; j <= j1; ++j)
                    for (int i = i0; i <= i1; ++i) {
                        const double px = F.x0 + (i + 0.5) * F.cell, py = F.y0 + (j + 0.5) * F.cell;
                        const double l1 = ((b.x - px) * (c.y - py) - (c.x - px) * (b.y - py)) / d;
                        const double l2 = ((c.x - px) * (a.y - py) - (a.x - px) * (c.y - py)) / d;
                        const double l3 = 1 - l1 - l2;
                        if (l1 < -1e-9 || l2 < -1e-9 || l3 < -1e-9) continue;
                        const float zz = float(l1 * a.z + l2 * b.z + l3 * c.z);
                        if (zz < -3.5f) continue;
                        const size_t ix = size_t(j) * size_t(F.n) + size_t(i);
                        if (zz > F.top[ix]) F.top[ix] = zz, F.role[ix] = ri;
                        if (metal && !isFitting(part.role) && zz < F.bottom[ix]) F.bottom[ix] = zz;
                        if (body && zz > F.bodyTop[ix]) F.bodyTop[ix] = zz;
                    }
            };
            for (const auto& f : m->faces) {
                tri(v[size_t(f[0])], v[size_t(f[1])], v[size_t(f[2])]);
                if (f[2] != f[3]) tri(v[size_t(f[0])], v[size_t(f[2])], v[size_t(f[3])]);
            }
        }
        return F;
    }
};

Analysis* analysisOf(const FitShape& s, std::string& why)
{
    auto& slot = s.slot(kSlot);
    if (!slot) {
        why = "not a jewelry piece: a jewelry type or style is measured on a piece (check style_fit kind=jewelry)";
        return nullptr;
    }
    return static_cast<Analysis*>(slot.get());
}

// `ownOnly` (card 77N): without the stones the style laid over the type.
void read(const Piece& p, Analysis& A, bool ownOnly = false)
{
    A.piece = &p;
    A.k = p.scale > 0 ? p.scale : 1;
    const Unit u0 = p.units.empty() ? Unit() : p.units.front();
    A.face = u0.face;
    A.radius = u0.radius;
    ON_Xform toFace;
    toFace.ChangeBasis(ON_Plane::World_xy, A.face);
    A.toFace = ON_Xform::DiagonalTransformation(1.0 / A.k) * toFace;
    for (size_t i = 0; i < p.parts.size(); ++i) {
        const Part& part = p.parts[i];
        if (part.unit != 0 || !part.geometry) continue;
        if (ownOnly && part.fromStyle && part.role == "gem") continue;
        A.partsOfUnit.push_back(int(i));
        if (part.role == "gem")
            if (auto gi = gemOf(*part.geometry)) {
                GemRow r;
                r.spec = gi->spec;
                r.world = gi->frame.origin;
                r.at = A.toFace * gi->frame.origin;
                A.gems.push_back(r);
            }
    }
    double best = -1;
    for (size_t i = 0; i < A.gems.size(); ++i) {
        const double a = A.gems[i].spec.width * A.gems[i].spec.length;
        // The centre: the largest; among equals, the one nearest the face's middle.
        const double score = a - 1e-3 * std::hypot(A.gems[i].at.x, A.gems[i].at.y);
        if (score > best) best = score, A.centre = int(i);
    }
}

double median(std::vector<double> v)
{
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v.size() % 2 ? v[v.size() / 2] : 0.5 * (v[v.size() / 2 - 1] + v[v.size() / 2]);
}

std::vector<int> haloOf(const Analysis& A)
{
    std::vector<int> out;
    if (A.centre < 0) return out;
    const GemRow& c = A.gems[size_t(A.centre)];
    for (size_t i = 0; i < A.gems.size(); ++i) {
        if (int(i) == A.centre) continue;
        const GemRow& g = A.gems[i];
        if (g.size() > 0.35 * c.spec.width) continue;
        const double d = std::hypot(g.at.x - c.at.x, g.at.y - c.at.y);
        if (d <= 0.5 * c.size() + 2.2 * g.size() + 0.6) out.push_back(int(i));
    }
    return out;
}

// Whether a cell is the decorated face: something on top that is not the band under it (seen through an opening).
bool faceCell(const Front& F, size_t ix)
{
    if (F.role[ix] < 0) return false;
    const std::string& r = F.roles[size_t(F.role[ix])];
    return r != "shank" && r != "band" && r != "rim";
}

// The share of the face's cells (within reach) whose top-most part has one of these roles.
bool frontShare(Analysis& A, const std::set<std::string>& roles, double& v, std::string& why)
{
    const Front& F = A.getFront();
    long covered = 0, hit = 0;
    for (int j = 0; j < F.n; ++j)
        for (int i = 0; i < F.n; ++i) {
            const size_t ix = size_t(j) * size_t(F.n) + size_t(i);
            if (!faceCell(F, ix) || !F.inReach(i, j, A.radius)) continue;
            ++covered;
            if (roles.count(F.roles[size_t(F.role[ix])])) ++hit;
        }
    if (covered == 0) return why = "nothing seen from the front", false;
    v = double(hit) / double(covered);
    return true;
}

struct JMeasure {
    const char* name;
    const char* what;
    const char* unit;
    std::function<bool(Analysis&, double&, std::string&)> fn;
};

const std::vector<JMeasure>& table()
{
    static const std::vector<JMeasure> t = {
        {"stone_count", "how many stones one unit has (an earring of a pair counts its own)", "count",
         [](Analysis& A, double& v, std::string&) {
             v = double(A.gems.size());
             return true;
         }},
        {"centre_rise", "how high the centre (largest) stone's girdle stands over the metal under it, a share of its width", "ratio",
         [](Analysis& A, double& v, std::string& why) {
             if (A.centre < 0) return why = "no stone", false;
             const GemRow& c = A.gems[size_t(A.centre)];
             const Front& F = A.getFront();
             const double r = 0.5 * c.spec.width;
             double body = -1e9, metalTop = -1e9;
             for (int j = 0; j < F.n; ++j)
                 for (int i = 0; i < F.n; ++i) {
                     const double x = F.x0 + (i + 0.5) * F.cell, y = F.y0 + (j + 0.5) * F.cell;
                     if (std::hypot(x - c.at.x, y - c.at.y) > r) continue;
                     const size_t ix = size_t(j) * size_t(F.n) + size_t(i);
                     body = std::max(body, double(F.bodyTop[ix]));
                     if (F.bottom[ix] < 1e8) metalTop = std::max(metalTop, double(F.bottom[ix]));
                 }
             double under = body > -1e8 ? body : metalTop;
             if (under < -1e8) under = c.at.z + gemCuletBottom(c.spec);  // nothing under it: from its own culet
             v = (c.at.z - under) / c.spec.width;
             return true;
         }},
        {"halo_stones", "how many small stones (at most a third of the centre's width) ring the centre stone", "count",
         [](Analysis& A, double& v, std::string& why) {
             if (A.centre < 0) return why = "no stone", false;
             v = double(haloOf(A).size());
             return true;
         }},
        {"halo_ratio", "the ringing stones' width, a share of the centre stone's", "ratio",
         [](Analysis& A, double& v, std::string& why) {
             const auto h = haloOf(A);
             if (h.empty()) return why = "no small stones round the centre", false;
             std::vector<double> w;
             for (int i : h) w.push_back(A.gems[size_t(i)].spec.width);
             v = median(w) / A.gems[size_t(A.centre)].spec.width;
             return true;
         }},
        {"side_stones", "how many stones besides the centre are at least 0.4 of its width", "count",
         [](Analysis& A, double& v, std::string& why) {
             if (A.centre < 0) return why = "no stone", false;
             int n = 0;
             for (size_t i = 0; i < A.gems.size(); ++i)
                 if (int(i) != A.centre && A.gems[i].spec.width >= 0.4 * A.gems[size_t(A.centre)].spec.width) ++n;
             v = n;
             return true;
         }},
        {"stone_spread", "the largest stone's width over the median stone's (1: all alike)", "ratio",
         [](Analysis& A, double& v, std::string& why) {
             if (A.gems.empty()) return why = "no stone", false;
             std::vector<double> w;
             double mx = 0;
             for (const GemRow& g : A.gems) w.push_back(g.spec.width), mx = std::max(mx, g.spec.width);
             v = mx / median(w);
             return true;
         }},
        {"band_cover", "how much of a ring's or bangle's band (round its axis) carries stones", "share",
         [](Analysis& A, double& v, std::string& why) {
             const Piece& p = *A.piece;
             if (!p.hasBand || !(p.innerRadius > 0)) return why = "no band (a ring or a bangle)", false;
             const ON_3dPoint c = p.axis.PointAt(0.5);
             ON_3dVector ax = p.axis.Direction();
             ax.Unitize();
             ON_Plane pl(c, ax);
             std::vector<std::pair<double, double>> iv;
             for (const Part& part : p.parts) {
                 if (part.role != "gem") continue;
                 auto gi = gemOf(*part.geometry);
                 if (!gi) continue;
                 ON_3dVector d = gi->frame.origin - c;
                 const double x = d * pl.xaxis, y = d * pl.yaxis, r = std::hypot(x, y);
                 if (r < 1e-9) continue;
                 const double half = 0.5 * std::max(gi->spec.width, gi->spec.length) * A.k / r;
                 const double a = std::atan2(y, x);
                 iv.push_back({a - half, a + half});
             }
             // The union of the arcs, on a fine ring of 720 steps.
             std::vector<char> on(720, 0);
             for (const auto& [a0, a1] : iv)
                 for (double a = a0; a <= a1; a += 2 * kPi / 1440) {
                     double t = std::fmod(a, 2 * kPi);
                     if (t < 0) t += 2 * kPi;
                     on[size_t(std::min(719, int(t / (2 * kPi) * 720)))] = 1;
                 }
             v = double(std::count(on.begin(), on.end(), 1)) / 720.0;
             return true;
         }},
        {"prongs", "how many claws hold the centre stone", "count",
         [](Analysis& A, double& v, std::string& why) {
             if (A.centre < 0) return why = "no stone", false;
             const GemRow& c = A.gems[size_t(A.centre)];
             int n = 0;
             for (int pi : A.partsOfUnit) {
                 const Part& part = A.piece->parts[size_t(pi)];
                 if (part.role != "prong") continue;
                 const ON_BoundingBox bb = part.geometry->BoundingBox();
                 const ON_3dPoint q = A.toFace * bb.Center();
                 const double d = std::hypot(q.x - c.at.x, q.y - c.at.y);
                 const double longest = std::max({bb.Diagonal().x, bb.Diagonal().y, bb.Diagonal().z}) / A.k;
                 if (d <= 0.5 * c.size() + 0.9 && longest > 0.25 * c.spec.width) ++n;  // a claw, not a bead
             }
             v = n;
             return true;
         }},
        {"bezels", "how many rims of metal (bezels, collets) close round stones", "count",
         [](Analysis& A, double& v, std::string&) {
             int n = 0;
             for (int pi : A.partsOfUnit) n += A.piece->parts[size_t(pi)].role == "bezel";
             v = n;
             return true;
         }},
        {"straight_share", "the decorated metal's area that is flat faces (straight, stepped work), a share of all of it", "share",
         [](Analysis& A, double& v, std::string& why) {
             double all = 0, flat = 0;
             for (int pi : A.partsOfUnit) {
                 const Part& part = A.piece->parts[size_t(pi)];
                 if (!isMetal(part.role) || isFitting(part.role)) continue;
                 std::unique_ptr<ON_Brep> own;
                 const ON_Brep* b = ON_Brep::Cast(part.geometry.get());
                 if (!b)
                     if (const ON_Extrusion* e = ON_Extrusion::Cast(part.geometry.get())) own.reset(e->BrepForm()), b = own.get();
                 if (!b) continue;
                 all += meshBrep(*b, MeshSettings{0.05 * A.k, 20}).area();
                 for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                     const ON_BrepFace& f = b->m_F[fi];
                     if (!f.IsPlanar(nullptr, 1e-4 * A.k)) continue;
                     std::unique_ptr<ON_Brep> one(b->DuplicateFace(fi, false));
                     if (one) flat += std::fabs(brepArea(*one).value);
                 }
             }
             if (all <= 0) return why = "no decorated metal", false;
             v = flat / all;
             return true;
         }},
        {"tiers", "how many flat levels the front steps through (stepped work): heights of flat metal seen from the front, each over 2 % of it", "count",
         [](Analysis& A, double& v, std::string& why) {
             const Front& F = A.getFront();
             // A cell is flat when its neighbours' tops are level with it; the flat cells' heights binned by 0.1 mm.
             std::map<long, long> bins;
             long covered = 0;
             for (int j = 1; j + 1 < F.n; ++j)
                 for (int i = 1; i + 1 < F.n; ++i) {
                     const size_t ix = size_t(j) * size_t(F.n) + size_t(i);
                     if (!faceCell(F, ix) || !F.inReach(i, j, A.radius)) continue;
                     ++covered;
                     if (F.roles[size_t(F.role[ix])] == "gem") continue;
                     bool flat = true;
                     for (int dj = -1; dj <= 1 && flat; ++dj)
                         for (int di = -1; di <= 1 && flat; ++di) {
                             const size_t jx = size_t(j + dj) * size_t(F.n) + size_t(i + di);
                             flat = F.role[jx] >= 0 && std::fabs(F.top[jx] - F.top[ix]) < 0.02f;
                         }
                     if (flat) ++bins[long(std::floor(F.top[ix] / 0.1))];
                 }
             if (!covered) return why = "nothing seen from the front", false;
             // Neighbouring bins are one level (a level that falls on a bin's edge).
             int n = 0;
             long last = -1000000;
             for (const auto& [b, count] : bins) {
                 if (count < 0.02 * covered) continue;
                 if (b - last > 1) ++n;
                 last = b;
             }
             v = n;
             return true;
         }},
        {"bead_share", "the front's share that is beads (granules, milgrain)", "share",
         [](Analysis& A, double& v, std::string& why) { return frontShare(A, {"bead"}, v, why); }},
        {"wire_share", "the front's share that is fine wire (filigree)", "share",
         [](Analysis& A, double& v, std::string& why) { return frontShare(A, {"wire"}, v, why); }},
        {"relief_share", "the front's share that is raised relief (domes and leaves pushed up from the sheet)", "share",
         [](Analysis& A, double& v, std::string& why) { return frontShare(A, {"relief"}, v, why); }},
        {"scroll_share", "the front's share that is thick rolled scrolls and ribbons", "share",
         [](Analysis& A, double& v, std::string& why) { return frontShare(A, {"scroll"}, v, why); }},
        {"inlay_share", "the front's share that is fine lines set level in the face (inlay)", "share",
         [](Analysis& A, double& v, std::string& why) { return frontShare(A, {"inlay"}, v, why); }},
        {"gem_share", "the front's share that is stones", "share",
         [](Analysis& A, double& v, std::string& why) { return frontShare(A, {"gem"}, v, why); }},
        {"open_share", "how much of the face's outline is open (seen through), a share of it", "share",
         [](Analysis& A, double& v, std::string& why) {
             const Front& F = A.getFront();
             // The covered cells' convex hull (within reach).
             std::vector<ON_2dPoint> pts;
             long covered = 0;
             for (int j = 0; j < F.n; ++j)
                 for (int i = 0; i < F.n; ++i) {
                     const size_t ix = size_t(j) * size_t(F.n) + size_t(i);
                     if (!faceCell(F, ix) || !F.inReach(i, j, A.radius)) continue;
                     ++covered;
                     pts.push_back(ON_2dPoint(i, j));
                 }
             if (pts.size() < 3) return why = "nothing seen from the front", false;
             std::sort(pts.begin(), pts.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
             auto cross = [](const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
             std::vector<ON_2dPoint> h(2 * pts.size());
             size_t k = 0;
             for (size_t i = 0; i < pts.size(); ++i) {
                 while (k >= 2 && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
                 h[k++] = pts[i];
             }
             for (size_t i = pts.size() - 1, t = k + 1; i-- > 0;) {
                 while (k >= t && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
                 h[k++] = pts[i];
             }
             h.resize(k - 1);
             double area = 0;
             for (size_t i = 0; i < h.size(); ++i) area += h[i].x * h[(i + 1) % h.size()].y - h[(i + 1) % h.size()].x * h[i].y;
             area = 0.5 * std::fabs(area) + 0.5 * double(h.size());  // cells on the hull count whole
             if (area <= 0) return why = "nothing seen from the front", false;
             v = std::clamp(1.0 - double(covered) / area, 0.0, 1.0);
             return true;
         }},
        {"mirror", "how alike the front is to its mirror image (the better of its two axes; 1: mirror symmetric)", "ratio",
         [](Analysis& A, double& v, std::string& why) {
             const Front& F = A.getFront();
             auto on = [&](int i, int j) {
                 if (i < 0 || j < 0 || i >= F.n || j >= F.n) return false;
                 return F.role[size_t(j) * size_t(F.n) + size_t(i)] >= 0 && F.inReach(i, j, A.radius);
             };
             double best = 0;
             for (int axis = 0; axis < 2; ++axis) {
                 long both = 0, any = 0;
                 for (int j = 0; j < F.n; ++j)
                     for (int i = 0; i < F.n; ++i) {
                         const bool a = on(i, j), b = axis == 0 ? on(F.n - 1 - i, j) : on(i, F.n - 1 - j);
                         both += a && b;
                         any += a || b;
                     }
                 if (any) best = std::max(best, double(both) / double(any));
             }
             if (best <= 0) return why = "nothing seen from the front", false;
             v = best;
             return true;
         }},
        {"fancy_share", "the stones that are not round brilliants (baguettes, step cuts, pears ...), a share of them", "share",
         [](Analysis& A, double& v, std::string& why) {
             if (A.gems.empty()) return why = "no stone", false;
             int n = 0;
             for (const GemRow& g : A.gems) n += g.spec.cut != GemCut::Round;
             v = double(n) / double(A.gems.size());
             return true;
         }},
        {"depth", "how thick the metal looks from the front: its mean height from back to top over the face (mm)", "mm",
         [](Analysis& A, double& v, std::string& why) {
             const Front& F = A.getFront();
             double sum = 0;
             long n = 0;
             for (int j = 0; j < F.n; ++j)
                 for (int i = 0; i < F.n; ++i) {
                     const size_t ix = size_t(j) * size_t(F.n) + size_t(i);
                     if (F.bottom[ix] > 1e8 || !F.inReach(i, j, A.radius)) continue;
                     // The band below a ring's head is not the decoration's depth.
                     const double t = F.top[ix], b = std::max(double(F.bottom[ix]), -3.5);
                     sum += t - b;
                     ++n;
                 }
             if (!n) return why = "no metal seen from the front", false;
             v = sum / double(n);
             return true;
         }},
        {"units", "how many units the piece is (a pair of earrings: 2)", "count",
         [](Analysis& A, double& v, std::string&) {
             v = double(std::max<size_t>(1, A.piece->units.size()));
             return true;
         }},
        {"inner_diameter", "a ring's or bangle's inside diameter (mm)", "mm",
         [](Analysis& A, double& v, std::string& why) {
             if (!A.piece->hasBand || !(A.piece->innerRadius > 0)) return why = "no band (a ring or a bangle)", false;
             v = 2 * A.piece->innerRadius;
             return true;
         }},
        {"front_ratio", "the front's longer side over its shorter (a drop hangs long)", "ratio",
         [](Analysis& A, double& v, std::string& why) {
             const Front& F = A.getFront();
             int i0 = F.n, i1 = -1, j0 = F.n, j1 = -1;
             for (int j = 0; j < F.n; ++j)
                 for (int i = 0; i < F.n; ++i)
                     if (F.role[size_t(j) * size_t(F.n) + size_t(i)] >= 0) i0 = std::min(i0, i), i1 = std::max(i1, i), j0 = std::min(j0, j), j1 = std::max(j1, j);
             if (i1 < 0) return why = "nothing seen from the front", false;
             const double w = i1 - i0 + 1, h = j1 - j0 + 1;
             v = std::max(w, h) / std::min(w, h);
             return true;
         }},
    };
    return t;
}

std::once_flag g_registered;

}  // namespace

void registerMeasures()
{
    std::call_once(g_registered, [] {
        for (const JMeasure& m : table()) {
            auto fn = m.fn;
            dn::form::registerMeasure({m.name, std::string(m.what) + " [jewelry]", m.unit, [fn](const FitShape& s, double& v, std::string& why) {
                                           Analysis* A = analysisOf(s, why);
                                           return A ? fn(*A, v, why) : false;
                                       }});
        }
    });
}

namespace {
[[maybe_unused]] const bool kRegistered = (registerMeasures(), true);
}  // namespace

std::vector<std::string> measureNames()
{
    std::vector<std::string> out;
    for (const JMeasure& m : table()) out.push_back(m.name);
    return out;
}

dn::form::FitResult fit(const Piece& p, const Json& entry)
{
    registerMeasures();
    const ON_Geometry* g = nullptr;
    for (const Part& part : p.parts)
        if (part.geometry) {
            g = part.geometry.get();
            break;
        }
    if (!g) {
        dn::form::FitResult r;
        r.style = entry.str("id", "own");
        r.error = "no piece to measure";
        return r;
    }
    // Card 77N: a type (three-stone: exactly three) is judged on its own stones: a style over it adds lines of small ones.
    const bool ownOnly = dn::style::text(entry, "about", "kind") != "style";
    int theirs = 0;
    for (const Part& part : p.parts) theirs += ownOnly && part.unit == 0 && part.fromStyle && part.role == "gem";
    dn::form::FitResult r = dn::form::styleFit(*g, entry, 0.001 * (p.scale > 0 ? p.scale : 1), [&](const FitShape& s) {
        auto a = std::make_shared<Analysis>();
        read(p, *a, ownOnly);
        s.slot(kSlot) = a;
    });
    if (theirs > 0) r.note = "the type's own stones counted; the style's " + std::to_string(theirs) + " small stones left out";
    return r;
}

std::vector<std::pair<std::string, double>> measureAll(const Piece& p)
{
    std::vector<std::pair<std::string, double>> out;
    if (p.parts.empty()) return out;
    Analysis A;
    read(p, A);
    for (const JMeasure& m : table()) {
        double v = 0;
        std::string why;
        if (m.fn(A, v, why)) out.push_back({m.name, v});
    }
    return out;
}

std::string faceText(const ON_Plane& f, double radius)
{
    char buf[400];
    std::snprintf(buf, sizeof buf, "%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g", f.origin.x, f.origin.y, f.origin.z, f.xaxis.x, f.xaxis.y, f.xaxis.z,
                  f.yaxis.x, f.yaxis.y, f.yaxis.z, radius);
    return buf;
}

std::string bandText(const ON_Line& a, double innerRadius)
{
    char buf[300];
    std::snprintf(buf, sizeof buf, "%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g", a.from.x, a.from.y, a.from.z, a.to.x, a.to.y, a.to.z, innerRadius);
    return buf;
}

namespace {

std::vector<double> numbers(const std::string& s)
{
    std::vector<double> v;
    std::stringstream ss(s);
    std::string t;
    while (std::getline(ss, t, ',')) {
        try {
            v.push_back(std::stod(t));
        } catch (...) {
            return {};
        }
    }
    return v;
}

std::string userText(const Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

}  // namespace

Piece fromDocument(const Document& doc, const std::vector<const Object*>& objs)
{
    Piece p;
    p.piece = "model";
    p.scale = mmToDoc(doc);
    std::map<int, Unit> units;
    std::map<std::string, int> metals;  // card 66G
    ON_BoundingBox all;
    for (const Object* o : objs) {
        if (!o || !o->geometry) continue;
        Part part;
        part.geometry = o->geometry;
        if (gemOf(*o->geometry)) {
            part.role = "gem";
        } else if (std::string r = userText(*o, kRoleKey); !r.empty()) {
            part.role = r;
        } else {
            std::string last = o->name;
            if (const size_t s = last.rfind('/'); s != std::string::npos) last = last.substr(s + 1);
            while (!last.empty() && last.front() == ' ') last.erase(last.begin());
            while (!last.empty() && last.back() == ' ') last.pop_back();
            static const std::set<std::string> known = {"prong", "bezel", "head", "shank", "band", "plate", "step", "bead", "wire", "scroll",
                                                        "relief", "inlay", "bail", "post", "hoop", "drop", "rim", "table"};
            part.role = known.count(last) ? last : "metal";
            // A small sphere is a bead.
            if (part.role == "metal")
                if (const ON_Brep* b = ON_Brep::Cast(o->geometry.get()); b && b->m_F.Count() == 1) {
                    ON_Sphere sp;
                    const ON_Surface* s = b->m_F[0].SurfaceOf();
                    if (s && s->IsSphere(&sp, 1e-3 * p.scale) && sp.Radius() <= 0.8 * p.scale) part.role = "bead";
                }
        }
        if (const std::string from = userText(*o, "Jewelry.Part"); from == "style base" || from == "decoration") part.fromStyle = true;  // card 77N
        if (std::string u = userText(*o, kUnitKey); !u.empty()) part.unit = std::max(0, std::atoi(u.c_str()));
        if (std::string f = userText(*o, kFaceKey); !f.empty()) {
            const auto v = numbers(f);
            if (v.size() == 10) {
                Unit un;
                un.face = ON_Plane(ON_3dPoint(v[0], v[1], v[2]), ON_3dVector(v[3], v[4], v[5]), ON_3dVector(v[6], v[7], v[8]));
                un.radius = v[9] / p.scale;
                units[part.unit] = un;
            }
        }
        if (std::string b = userText(*o, kBandKey); !b.empty()) {
            const auto v = numbers(b);
            if (v.size() == 7) {
                p.hasBand = true;
                p.axis = ON_Line(ON_3dPoint(v[0], v[1], v[2]), ON_3dPoint(v[3], v[4], v[5]));
                p.innerRadius = v[6] / p.scale;
            }
        }
        if (std::string e = userText(*o, kPieceKey); !e.empty() && p.entry.empty()) p.entry = e;
        if (userText(*o, kFabricationKey) == "hand") p.fabrication = "hand";  // card 66G
        // Card 66G: the piece's metal as JewelryStyle / JewelryPiece wrote it on its parts (the most common one; a
        // two-tone part's own metal is the rarer).
        if (std::string mt = userText(*o, "Jewelry.Metal"); !mt.empty() && part.role != "gem") ++metals[mt];
        all.Union(o->geometry->BoundingBox());
        p.parts.push_back(std::move(part));
    }
    if (!metals.empty())
        p.metal = std::max_element(metals.begin(), metals.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
    if (units.empty() && all.IsValid()) {
        Unit un;
        un.face = ON_Plane(ON_3dPoint(all.Center().x, all.Center().y, all.m_max.z), ON_3dVector::XAxis, ON_3dVector::YAxis);
        un.radius = 0.5 * std::max(all.Diagonal().x, all.Diagonal().y) / p.scale;
        units[0] = un;
        for (Part& part : p.parts) part.unit = 0;
    }
    for (const auto& [i, u] : units) {
        while (int(p.units.size()) < i) p.units.push_back(u);
        p.units.push_back(u);
    }
    return p;
}

}  // namespace dn::jewelry::fit
