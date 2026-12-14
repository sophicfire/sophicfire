// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66A: jewelry types and styles as data and the four test pieces (JewelryStyle.h).
#include "core/JewelryStyle.h"
#include "SameRandom.h"
#include "core/JewelryCraft.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <random>
#include <set>

#include "core/Jewelry.h"
#include "core/JewelryFit.h"
#include "core/JewelryStyleLibrary.h"
#include "core/JewelryPave.h"
#include "core/Boolean.h"
#include "core/CurveMath.h"
#include "core/Measure.h"
#include "core/Pipe.h"
#include "core/ProductionMesh.h"

namespace dn::jewelry {

namespace {

struct EntryText {
    const char* name;
    const char* text;
};
const EntryText kTexts[] = {
#include "core/JewelryStylesData.inc"
};

dn::style::Library& lib()
{
    static dn::style::Library L([] {
        dn::style::LibrarySpec s;
        s.kind = "jewelry";
        s.thing = "jewelry type or style";
        s.things = "jewelry types and styles";
        s.layers = {{"about", "说明"}, {"piece", "件和骨架"}, {"build", "做法"}, {"recognition", "判据"}};
        for (const EntryText& t : kTexts) s.texts.push_back({t.name, t.text});
        s.peopleFields = {"references"};
        s.schemaHint = "describe_style kind=jewelry name=schema";
        s.userFolder = "jewelry_styles";
        s.layerNotSet = " not set";
        s.defaultId = "solitaire";
        fit::registerMeasures();
        return s;
    }());
    return L;
}

// Card 66G: the whole style library (66A's seed and 66D's entries) is the one registered as kind "jewelry": describe_style,
// find_styles and check style_fit kind=jewelry see all 45 entries.
[[maybe_unused]] const bool kRegistered = (dn::style::registerLibrary("jewelry", &styleLibrary), true);

}  // namespace

namespace craft {

// ---------------------------------------------------------------- small geometry


// A smooth closed curve through (about) these points: a periodic cubic with them as its control points, pushed out a
// little so the curve passes near them.
std::unique_ptr<ON_Curve> smoothClosed(const std::vector<ON_3dPoint>& pts)
{
    const int n = int(pts.size());
    if (n < 4) return nullptr;
    // A periodic cubic B-spline's curve point is (p[i-1] + 4 p[i] + p[i+1]) / 6: the control points are moved until those
    // land on the points (a few rounds of pushing each by what is still missing).
    std::vector<ON_3dPoint> cv(pts);
    for (int round = 0; round < 12; ++round)
        for (int i = 0; i < n; ++i) {
            const ON_3dPoint& a = cv[size_t((i + n - 1) % n)];
            const ON_3dPoint& c = cv[size_t((i + 1) % n)];
            const ON_3dPoint onCurve = (a + 4 * cv[size_t(i)] + c) / 6.0;
            cv[size_t(i)] = cv[size_t(i)] + (pts[size_t(i)] - onCurve);
        }
    auto c = std::make_unique<ON_NurbsCurve>();
    if (!c->CreatePeriodicUniformNurbs(3, 4, n, cv.data())) return nullptr;
    return c;
}

std::unique_ptr<ON_Curve> smoothOpen(const std::vector<ON_3dPoint>& pts)
{
    if (pts.size() < 2) return nullptr;
    if (pts.size() < 4) {
        ON_Polyline pl;
        for (const auto& p : pts) pl.Append(p);
        return std::make_unique<ON_PolylineCurve>(pl);
    }
    const int n = int(pts.size());
    auto c = std::make_unique<ON_NurbsCurve>(3, false, 4, n);
    for (int i = 0; i < n; ++i) c->SetCV(i, pts[size_t(i)]);
    if (!ON_MakeClampedUniformKnotVector(4, n, c->m_knot, 1.0)) return nullptr;
    return c;
}

std::unique_ptr<ON_Curve> polyClosed(const std::vector<ON_3dPoint>& pts)
{
    ON_Polyline pl;
    for (const auto& p : pts) pl.Append(p);
    pl.Append(pts.front());
    return std::make_unique<ON_PolylineCurve>(pl);
}

// A solid plate: the outer curve (and holes) in the xy plane, from z0 up to z1.
std::unique_ptr<ON_Brep> plateBrep(const ON_Curve& outer, const std::vector<const ON_Curve*>& holes, double z0, double z1)
{
    if (!(z1 > z0)) return nullptr;
    ON_Extrusion e;
    if (!e.SetPathAndUp(ON_3dPoint(0, 0, z0), ON_3dPoint(0, 0, z1), ON_3dVector(0, 1, 0))) return nullptr;
    if (!e.SetOuterProfile(outer.DuplicateCurve(), true)) return nullptr;
    for (const ON_Curve* h : holes)
        if (h) e.AddInnerProfile(h->DuplicateCurve());
    std::unique_ptr<ON_Brep> b(e.BrepForm());
    return b;
}

std::unique_ptr<ON_Brep> sphereBrep(const ON_3dPoint& c, double r)
{
    return std::unique_ptr<ON_Brep>(ON_BrepSphere(ON_Sphere(c, r)));
}

// A flattened ellipsoid (a dome when its lower half is sunk in a plate): radii a (along x of `frame`), b, c (up).
std::unique_ptr<ON_Brep> ellipsoidBrep(const ON_Plane& frame, double a, double b, double c)
{
    ON_NurbsSurface ns;
    if (!ON_Sphere(ON_3dPoint::Origin, 1.0).GetNurbForm(ns)) return nullptr;
    ON_Xform s = ON_Xform::DiagonalTransformation(a, b, c);
    ns.Transform(s);
    ON_Xform toFrame;
    toFrame.ChangeBasis(frame, ON_Plane::World_xy);
    ns.Transform(toFrame);
    auto br = std::make_unique<ON_Brep>();
    ON_NurbsSurface* dup = ns.Duplicate();
    if (!br->Create(dup)) {
        delete dup;
        return nullptr;
    }
    return br;
}

std::unique_ptr<ON_Brep> pipeAlong(const ON_Curve& path, double r)
{
    PipeResult pr = makePipe(path, {{path.PointAtStart(), r}, {path.PointAtEnd(), r}}, PipeCap::Round, 0.001);
    return std::move(pr.brep);
}

std::unique_ptr<ON_Brep> torusBrep(const ON_Plane& plane, double major, double minor)
{
    return std::unique_ptr<ON_Brep>(ON_BrepTorus(ON_Torus(plane, major, minor)));
}

std::unique_ptr<ON_Brep> cylinderBrep(const ON_3dPoint& base, const ON_3dVector& axis, double r, double h)
{
    ON_3dVector z = axis;
    z.Unitize();
    ON_Plane pl(base, z);
    ON_Cylinder cyl(ON_Circle(pl, r), h);
    return std::unique_ptr<ON_Brep>(ON_BrepCylinder(cyl, true, true));
}

std::unique_ptr<ON_Brep> boxBrep(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                             ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}



double num(const Json& op, const char* key, double fallback) { return op.num(key, fallback); }
std::string str(const Json& op, const char* key, const std::string& fallback) { return op.str(key, fallback); }

GemCut cutOf(const Json& op, GemCut fallback)
{
    const std::string c = op.str("cut", "");
    if (c.empty()) return fallback;
    if (auto g = gemCutNamed(c)) return *g;
    return fallback;
}

bool metalTopAt(const Piece& p, int unit, double x0, double& y, double& z)
{
    bool found = false;
    y = -1e300, z = 0;
    for (const Part& q : p.parts) {
        if (q.unit != unit || !q.geometry || q.role == "gem") continue;
        const ON_BoundingBox bb = q.geometry->BoundingBox();
        if (bb.m_min.x > x0 + 1e-6 || bb.m_max.x < x0 - 1e-6 || bb.m_max.y <= y) continue;
        const dn::production::SolidMesh m = dn::production::SolidMesh::of(*q.geometry, 1);
        if (m.empty()) continue;
        // Down along -y onto the part at a few heights through it: the first surface met.
        const int n = 15;
        for (int i = 0; i <= n; ++i) {
            const double zi = bb.m_min.z + (bb.m_max.z - bb.m_min.z) * (0.02 + 0.96 * i / n);
            const ON_3dPoint from(x0, bb.m_max.y + 1, zi);
            const auto hits = m.crossings(from, -ON_3dVector::YAxis);
            if (hits.empty()) continue;
            const double yy = from.y - hits.front().t;
            if (yy > y) y = yy, z = zi, found = true;
        }
    }
    return found;
}

int cutSeats(Piece& p, std::vector<std::string>* notes)
{
    static const std::set<std::string> hosts = {"shank", "band", "plate", "frame", "hoop", "table", "link", "relief", "sheet", "shard", "cast", "scroll", "wire", "mass"};
    // Which stones sit in which metal, worked out on the parts as made (one mesh a part), then cut one by one.
    std::map<size_t, dn::production::SolidMesh> meshes;
    std::vector<std::pair<size_t, size_t>> pairs;  // (gem part, host part)
    {
        // Card 75C: the metal parts some stone's box meets, meshed side by side first (the loop below found them one
        // by one).
        std::vector<size_t> hostIdx;
        std::vector<const ON_Geometry*> hostGeo;
        std::vector<char> wanted(p.parts.size(), 0);
        for (size_t i = 0; i < p.parts.size(); ++i) {
            const Part& g = p.parts[i];
            if (g.role != "gem" || !g.geometry) continue;
            const auto gi = gemOf(*g.geometry);
            if (!gi) continue;
            const double k = gi->scale > 0 ? gi->scale : 1;
            if (-gemCuletBottom(gi->spec) * k < 0.3 * k) continue;
            const ON_BoundingBox gb = g.geometry->BoundingBox();
            for (size_t j = 0; j < p.parts.size(); ++j) {
                const Part& h = p.parts[j];
                if (j == i || wanted[j] || !h.geometry || !hosts.count(h.role) || h.unit != g.unit) continue;
                ON_BoundingBox meet;
                if (!meet.Intersection(gb, h.geometry->BoundingBox())) continue;
                wanted[j] = 1;
                hostIdx.push_back(j);
                hostGeo.push_back(h.geometry.get());
            }
        }
        std::vector<dn::production::SolidMesh> made = dn::production::SolidMesh::ofAll(hostGeo, 1);
        for (size_t k = 0; k < hostIdx.size(); ++k) meshes.emplace(hostIdx[k], std::move(made[k]));
    }
    for (size_t i = 0; i < p.parts.size(); ++i) {
        const Part& g = p.parts[i];
        if (g.role != "gem" || !g.geometry) continue;
        const auto gi = gemOf(*g.geometry);
        if (!gi) continue;
        const double k = gi->scale > 0 ? gi->scale : 1;
        const double culet = gemCuletBottom(gi->spec) * k;
        // A flat stone (a table cut, a slice, a rose) only rests on the metal: no seat to cut (and a kundan bed of
        // thirty of them took minutes).
        if (-culet < 0.3 * k) continue;
        // Points down the pavilion: a third, two thirds of the way to the culet, and off the axis halfway out.
        std::vector<ON_3dPoint> probe = {gi->frame.origin + gi->frame.zaxis * (0.35 * culet), gi->frame.origin + gi->frame.zaxis * (0.7 * culet),
                                         gi->frame.origin + gi->frame.zaxis * (0.92 * culet)};
        for (int a = 0; a < 4; ++a) {
            const double th = 0.5 * kPi * a + 0.3;
            probe.push_back(gi->frame.origin + gi->frame.zaxis * (0.4 * culet) +
                            (std::cos(th) * gi->frame.xaxis + std::sin(th) * gi->frame.yaxis) * (0.22 * gi->spec.width * k));
            // ... and over the crown, inside the girdle (a ribbon or a twig lying over the stone buries it).
            probe.push_back(gi->frame.origin + gi->frame.zaxis * ((gemGirdleTop(gi->spec) + 0.4 * gi->spec.crown * gi->spec.width) * k) +
                            (std::cos(th) * gi->frame.xaxis + std::sin(th) * gi->frame.yaxis) * (0.3 * gi->spec.width * k));
        }
        const ON_BoundingBox gb = g.geometry->BoundingBox();
        for (size_t j = 0; j < p.parts.size(); ++j) {
            const Part& h = p.parts[j];
            if (j == i || !h.geometry || !hosts.count(h.role) || h.unit != g.unit) continue;
            ON_BoundingBox meet;
            if (!meet.Intersection(gb, h.geometry->BoundingBox())) continue;
            auto it = meshes.find(j);
            if (it == meshes.end()) it = meshes.emplace(j, dn::production::SolidMesh::of(*h.geometry, 1)).first;
            if (it->second.empty()) continue;
            // Which probes are in it: the pavilion's (the first seven but the crown ones), the crown's, the culet's.
            auto in = [&](const ON_3dPoint& q) { return it->second.box().IsPointIn(q) && it->second.inside(q); };
            bool pav = false, crown = false;
            for (size_t q = 0; q < probe.size(); ++q) {
                const bool c = q >= 3 && (q - 3) % 2 == 1;
                (c ? crown : pav) = (c ? crown : pav) || in(probe[q]);
            }
            const ON_3dPoint tip = gi->frame.origin + gi->frame.zaxis * culet;
            const bool bandLike = h.role == "shank" || h.role == "band" || h.role == "hoop" || h.role == "link" || h.role == "frame";
            // A seat where the stone would otherwise be wrong: set into a band (pave, channel, eternity), buried over its
            // crown, or its pavilion going in and its culet coming out the back. A pavilion simply resting in a plate
            // keeps the plate whole ("seat not cut" stays a warning): bored, a channel's plate lost its flat steps.
            if ((bandLike && pav) || crown || (pav && !in(tip))) pairs.emplace_back(i, j);
        }
    }
    int cut = 0, failed = 0;
    std::set<size_t> changed;
    for (const auto& [i, j] : pairs) {
        const auto gi = gemOf(*p.parts[i].geometry);
        const ON_Brep* host = ON_Brep::Cast(p.parts[j].geometry.get());
        if (!gi || !host) continue;
        const double k = gi->scale > 0 ? gi->scale : 1;
        // A cut that meets the metal's own faces edge on can fail: tried again a hair wider and taller.
        BooleanResult r;
        int attempt = 0;
        for (const double grow : {0.0, 0.013, 0.007}) {
            CutterSpec cs;
            // A band (and a closed-back cup) keeps its inside whole: the seat only, no hole through to the finger.
            const bool closedBack = p.parts[j].role == "head" || p.parts[j].role == "shank" || p.parts[j].role == "band" || p.parts[j].role == "hoop";
            cs.clearance = 0.02 + grow, cs.above = 0.6 + 3 * grow, cs.holeRatio = closedBack ? 0.0 : 0.55, cs.throughDepth = closedBack ? 0.0 : 4.0 + grow;
            auto cutter = gemCutter(*gi, cs);
            if (!cutter) continue;
            // ... and turned about the stone's axis, so its seam does not lie along a neighbour's.
            if (attempt++ > 0) {
                ON_Xform turn;
                turn.Rotation(0.37 * attempt, gi->frame.zaxis, gi->frame.origin);
                cutter->Transform(turn);
            }
            r = booleanSolids(*host, *cutter, BooleanOp::Difference, 0.001 * k);
            if (r.breps.size() == 1 && r.breps.front() && r.breps.front()->IsSolid()) break;
        }
        if (r.breps.empty()) {
            ++failed;
            continue;
        }
        // Normally one solid back; when the seat parts it (a thin band), the largest stays and the rest are added.
        size_t big = 0;
        double best = -1;
        for (size_t q = 0; q < r.breps.size(); ++q) {
            const double d = r.breps[q]->BoundingBox().Diagonal().Length();
            if (d > best) best = d, big = q;
        }
        const std::string role = p.parts[j].role;
        const int unit = p.parts[j].unit;
        p.parts[j].geometry = std::shared_ptr<const ON_Geometry>(r.breps[big].release());
        for (size_t q = 0; q < r.breps.size(); ++q)
            if (q != big && r.breps[q]) {
                Part extra;
                extra.geometry = std::shared_ptr<const ON_Geometry>(r.breps[q].release());
                extra.role = role, extra.unit = unit;
                p.parts.push_back(std::move(extra));
            }
        ++cut;
        changed.insert(j);
    }
    if (failed && notes) notes->push_back(std::to_string(failed) + " stone seat(s) could not be cut (GemCutter, CutFor cut them by hand)");
    return int(changed.size());
}

int joinFloating(Piece& p, double most, std::vector<std::string>* notes)
{
    static const std::set<std::string> apart = {"gem", "enamel", "pearl", "link", "back", "clasp", "chain"};
    std::set<int> units;
    for (const Part& q : p.parts) units.insert(q.unit);
    int bars = 0, far = 0;
    for (int u : units) {
        std::vector<size_t> idx;
        std::vector<dn::production::SolidMesh> meshes;
        {
            // Card 75C: meshed side by side (one after another, a hand-made piece's hundreds of parts took minutes).
            std::vector<size_t> want;
            std::vector<const ON_Geometry*> gs;
            for (size_t i = 0; i < p.parts.size(); ++i) {
                const Part& q = p.parts[i];
                if (q.unit != u || !q.geometry || apart.count(q.role) || gemOf(*q.geometry)) continue;
                want.push_back(i);
                gs.push_back(q.geometry.get());
            }
            std::vector<dn::production::SolidMesh> all = dn::production::SolidMesh::ofAll(gs, 1);
            for (size_t k = 0; k < want.size(); ++k) {
                if (all[k].empty()) continue;
                idx.push_back(want[k]);
                meshes.push_back(std::move(all[k]));
            }
        }
        if (meshes.size() < 2) continue;
        std::vector<const ON_Geometry*> gemGeometry;
        for (const Part& q : p.parts)
            if (q.unit == u && q.geometry && (q.role == "gem" || gemOf(*q.geometry))) gemGeometry.push_back(q.geometry.get());
        const std::vector<dn::production::SolidMesh> gems = dn::production::SolidMesh::ofAll(gemGeometry, 0);
        std::vector<const dn::production::SolidMesh*> ptrs;
        for (const auto& m : meshes) ptrs.push_back(&m);
        const auto groups = dn::production::touchingGroups(ptrs, 0.02);
        if (groups.size() < 2) continue;
        std::vector<int> body = groups[0];
        for (size_t g = 1; g < groups.size(); ++g) {
            // The nearest point of this group to the body (its points, a few hundred a part).
            double best = INFINITY, fallback = INFINITY;
            ON_3dPoint from, to, fFrom, fTo;
            for (int a : groups[g]) {
                const auto& pts = meshes[size_t(a)].points();
                const size_t step = std::max<size_t>(1, pts.size() / 400);
                for (size_t k = 0; k < pts.size(); k += step)
                    for (int b : body) {
                        const ON_BoundingBox bb = meshes[size_t(b)].box();
                        ON_BoundingBox grown = bb;
                        const double pad = std::isfinite(best) ? best : most;
                        grown.m_min -= ON_3dVector(pad, pad, pad), grown.m_max += ON_3dVector(pad, pad, pad);
                        if (!grown.IsPointIn(pts[k])) continue;
                        ON_3dPoint n;
                        // Card 75C: no further than could still matter (the nearest so far, else `most`).
                        const double d = meshes[size_t(b)].distance(pts[k], &n, nullptr, std::isfinite(best) ? best : most);
                        if (d >= best) continue;
                        // Not through a stone (a bar under a culet would be a stone poking through it).
                        bool clear = true;
                        for (const auto& gm : gems)
                            for (double f : {0.25, 0.5, 0.75}) {
                                const ON_3dPoint q = pts[k] + (n - pts[k]) * f;
                                if (clear && gm.box().IsPointIn(q) && gm.inside(q)) clear = false;
                            }
                        if (clear) best = d, from = pts[k], to = n;
                        else if (d < fallback) fallback = d, fFrom = pts[k], fTo = n;
                    }
            }
            // Every way to it past a stone: the nearest anyway (a bar beside a stone beats a part that falls off).
            if (!std::isfinite(best) && fallback <= most) best = fallback, from = fFrom, to = fTo;
            if (!(best <= most)) {
                ++far;
                continue;
            }
            ON_3dVector dir = to - from;
            if (!dir.Unitize()) dir = ON_3dVector::ZAxis;
            // Card 66G: on a hand-made piece a 0.3 mm wire soldered in (a 0.7 bar covered the fine work it joins).
            const double r = (p.fabrication == "hand" ? 0.15 : 0.35) * (p.scale > 0 ? p.scale : 1);
            ON_LineCurve bar(from - dir * (r + 0.1), to + dir * (r + 0.1));
            if (auto b = pipeAlong(bar, r)) {
                Part part;
                part.geometry = std::shared_ptr<const ON_Geometry>(b.release());
                part.role = "bridge", part.unit = u;
                p.parts.push_back(std::move(part));
                ++bars;
            }
            body.insert(body.end(), groups[g].begin(), groups[g].end());
        }
    }
    if (far && notes) notes->push_back(std::to_string(far) + " part group(s) stand more than " + std::to_string(int(most)) + " mm from the rest: not bridged");
    return bars;
}

// Card 66E-2: a claw thick enough to cast (66E's production.json: 0.45 on a stone under 2.5 mm, 0.6 on a larger one),
// a tenth of a large stone or more.
double clawDiameter(const GemSpec& g) { return std::clamp(0.12 * g.width, g.width < 2.5 ? 0.45 : 0.6, 1.1); }

// The prongs of one gem (in the piece's coordinates), reaching down to `baseZ` in the panel frame. Their feet (in the
// piece), for a basket to join them.
std::vector<ON_3dPoint> prongsFor(Ctx& c, const GemSpec& g, const ON_Plane& frameInPiece, int count, double baseZPanel, const std::string& shape)
{
    GemInfo gi;
    gi.spec = g;
    gi.frame = frameInPiece;
    gi.scale = 1;
    ProngSettings ps;
    ps.count = count;
    ps.diameter = clawDiameter(g);
    if (auto sh = prongShapeNamed(shape)) ps.shape = *sh;
    // The culet's height in the panel frame: the frame's origin height there plus the culet's depth.
    const double girdleZ = c.face.DistanceTo(frameInPiece.origin);
    const double culetZ = girdleZ + gemCuletBottom(g);
    ps.below = std::max(0.0, culetZ - baseZPanel);
    std::vector<ON_3dPoint> feet;
    for (Prong p : prongLayout({gi}, ps)) {
        // Card 66E-2: a V (thicker now) eased out a tenth of its width, so its notch takes the corner and no more
        // (it bit 0.43 into a step-cut's corner; 0.35 is the notch allowed).
        if (ps.shape == ProngShape::V) p.base = p.base + p.outward * (0.12 * ps.diameter);
        if (auto b = prongSolid(p, ps, 1)) {
            c.add(std::move(b), "prong", false);
            feet.push_back(p.base);
        }
    }
    return feet;
}

// A basket under a raised stone: a ring round the claws under the girdle, a post from the support up to just under the
// girdle, and (card 66E-2) a leg from each claw's foot down and in to the post's foot, so the claws and their ring stand
// on the band (or on the post behind a pendant) rather than in the air beside it.
void headFor(Ctx& c, const GemSpec& g, double u, double v, double girdleZ, double baseZPanel, const std::vector<ON_3dPoint>& feet)
{
    const double r = 0.36 * g.width;
    const double zTop = girdleZ - 0.45 * g.width * g.pavilion;
    if (zTop - baseZPanel < 0.3) return;
    auto ring = torusBrep(c.frameAt(u, v, baseZPanel + 0.55 * (zTop - baseZPanel)), r + 0.12 * g.width, std::clamp(0.06 * g.width, 0.3, 0.45));
    c.add(std::move(ring), "head", false);
    const double postR = std::max(0.4, 0.14 * g.width);
    // The post stops under the culet (card 66E-2: it went up into the pavilion, where a stone needs a seat cut).
    // On a band its foot goes 0.9 in (at 0.4 the edge of its foot stood out past a rounded band's shoulder).
    const double postTop = std::min(zTop - 0.2, girdleZ + gemCuletBottom(g) - 0.1);
    const double postFoot = baseZPanel - (c.bandRadius > 0 ? 0.9 : 0.4);
    if (postTop - (baseZPanel - 0.4) > 0.2) {
        auto post = cylinderBrep(c.at(u, v, postFoot), c.face.zaxis, postR, postTop - postFoot);
        c.add(std::move(post), "head", false);
    }
    const double legR = 0.5 * std::max(0.6, clawDiameter(g));
    // Where the legs meet: the post's foot, or under the culet when the stone sits low (a stud), with a knot of metal
    // there for them (and an earring's post) to join when there is no post.
    const double zj = std::min(baseZPanel - 0.1, girdleZ + gemCuletBottom(g) - legR - 0.15);
    if (!feet.empty() && (postTop - (baseZPanel - 0.4) <= 0.2 || zj < baseZPanel - 0.4))
        c.add(sphereBrep(c.at(u, v, zj), legR + 0.2), "head", false);
    for (const ON_3dPoint& f : feet) {
        double fu = 0, fv = 0;
        c.face.ClosestPointTo(f, &fu, &fv);
        ON_2dVector d(fu - u, fv - v);
        if (!d.Unitize()) continue;
        const ON_3dPoint to = c.at(u + 0.5 * postR * d.x, v + 0.5 * postR * d.y, zj);
        if (f.DistanceTo(to) < 0.3) continue;
        ON_LineCurve leg(f, to);
        c.add(pipeAlong(leg, legR), "head", false);
    }
}

// ---- the moves

void mPlate(Ctx& c, const Json& op)
{
    Outline& o = c.outline;
    o.shape = str(op, "outline", "oval");
    const double s = num(op, "size", 1);
    o.a *= s, o.b *= s;
    const double t = std::max(c.least(0.65, 0.3), num(op, "thickness", 0.9));  // card 66E-2: a plate casts from 0.6 (66G: by hand, as drawn)
    const std::string holes = str(op, "holes", "none");
    auto outer = o.curve();
    std::vector<std::unique_ptr<ON_Curve>> hs;
    const double keep = c.hasCentre ? 0.5 * c.centre.width + 0.6 : num(op, "keep", 0.35) * std::min(o.a, o.b);  // the middle kept whole
    auto addHole = [&](std::vector<ON_3dPoint> pts, bool smooth) {
        for (const auto& p : pts)
            if (!o.inside(p.x, p.y, 1, 0.55)) return;
        hs.push_back(smooth ? smoothClosed(pts) : polyClosed(pts));
    };
    auto ellipse = [](double cx, double cy, double ra, double rb, double rot, int n = 24) {
        std::vector<ON_3dPoint> p;
        for (int i = 0; i < n; ++i) {
            const double th = 2 * kPi * i / n;
            const double x = ra * std::cos(th), y = rb * std::sin(th);
            p.push_back(ON_3dPoint(cx + x * std::cos(rot) - y * std::sin(rot), cy + x * std::sin(rot) + y * std::cos(rot), 0));
        }
        return p;
    };
    const double m = std::min(o.a, o.b);
    if (holes == "open") {
        // Only a rim: the outline less a thin inset (filigree and the like fill it).
        if (auto in = o.curve(1, std::max(c.least(0.65, 0.3), num(op, "width", 0.7)))) hs.push_back(std::move(in));
    } else if (holes == "garland" || holes == "lace") {
        // A garland: a ring of round holes and between them small drops, round the middle.
        const double R = 0.5 * (keep + 0.92 * m);
        const int n = std::max(8, int(2 * kPi * R / (0.2 * m + 0.9)));
        for (int i = 0; i < n; ++i) {
            const double th = 2 * kPi * (i + 0.5) / n;
            const double sx = o.a / m, sy = o.b / m;
            const double r = std::min(0.38 * (2 * kPi * R / n), 0.46 * (0.92 * m - keep));
            if (i % 2 == 0)
                addHole(ellipse(R * sx * std::cos(th), R * sy * std::sin(th), r, r, 0), true);
            else
                addHole(ellipse(R * sx * std::cos(th), R * sy * std::sin(th), 0.55 * r, 1.05 * r, th), true);
        }
        if (holes == "lace") {
            const double R2 = 0.5 * (keep + R) + 0.05 * m;
            const int n2 = std::max(6, n / 2 + 2);
            for (int i = 0; i < n2; ++i) {
                const double th = 2 * kPi * i / n2;
                const double r = std::min(0.22 * (2 * kPi * R2 / n2), 0.22 * (R - keep));
                if (r > 0.2) addHole(ellipse(R2 * o.a / m * std::cos(th), R2 * o.b / m * std::sin(th), r, r, 0), true);
            }
        }
    } else if (holes == "fret") {
        // Pierced work: petals round the middle and a ring of small round holes outside them.
        const double R = 0.5 * (keep + 0.86 * m);
        const int n = int(num(op, "count", 8));
        const double len = 0.45 * (0.86 * m - keep);
        for (int i = 0; i < n; ++i) {
            const double th = 2 * kPi * i / n;
            addHole(ellipse(R * o.a / m * std::cos(th), R * o.b / m * std::sin(th), len, std::min(len * 0.55, 0.32 * 2 * kPi * R / n), th), true);
        }
        const double R2 = std::min(0.5 * (R + len + 0.95 * m), 0.95 * m - 0.07 * m - 0.75);
        for (int i = 0; i < 2 * n; ++i) {
            const double th = 2 * kPi * (i + 0.5) / (2 * n);
            addHole(ellipse(R2 * o.a / m * std::cos(th), R2 * o.b / m * std::sin(th), 0.07 * m + 0.1, 0.07 * m + 0.1, 0), true);
        }
    }
    std::vector<const ON_Curve*> hp;
    for (auto& h : hs) hp.push_back(h.get());
    auto plate = plateBrep(*outer, hp, -t, 0);
    if (!plate) {
        c.note("plate: the outline with its holes could not be made; plain plate");
        plate = plateBrep(*outer, {}, -t, 0);
    }
    c.add(std::move(plate), "plate");
    c.hasPlate = true;
    c.top = 0;
    c.plateBottom = -t;
    c.reach = std::max(o.a, o.b);
    // On a band: an open gallery (the outline's wall, hollow) from the plate down into the band.
    if (c.bandRadius > 0) {
        const double z0 = std::min(c.baseZ(0.85 * o.a), c.baseZ(0.85 * o.b)) - 0.4;
        if (-t - z0 > 0.2) {
            auto wallOut = o.curve(0.85);
            auto wallIn = o.curve(0.85, c.least(0.75, 0.6));  // card 66E-2: 0.75 (round an uneven outline 0.6 thinned to 0.3)
            if (wallOut && wallIn) c.add(plateBrep(*wallOut, {wallIn.get()}, z0, -t + 0.05), "rim");
        }
    }
}

void mSteps(Ctx& c, const Json& op)
{
    const int n = int(num(op, "count", 3));
    const double inset = num(op, "inset", 0.9), h = std::max(0.62, num(op, "height", 0.45)), start = num(op, "start", 0);  // card 66E-2: a tier 0.62 at least (casting)
    Outline o = c.outline;
    if (!c.hasPlate) o.shape = str(op, "outline", "stepped");
    for (int k = 1; k <= n; ++k) {
        auto cur = o.curve(1, (start > 0 ? start - inset : 0) + k * inset);
        if (!cur) break;
        const ON_BoundingBox bb = cur->BoundingBox();
        if (bb.Diagonal().x < 1.2 || bb.Diagonal().y < 1.2) break;
        c.add(plateBrep(*cur, {}, c.top + (k - 1) * h - 0.02, c.top + k * h), "step");
    }
    c.top += n * h;
}

void mCentre(Ctx& c, const Json& op)
{
    const GemCut cut = cutOf(op);
    double w = num(op, "size", 0);
    if (!(w > 0)) w = num(op, "share", 0.55) * 2 * std::min(c.outline.a, c.outline.b);
    double len = num(op, "length", 0);
    GemSpec g = standardGem(cut, w, len);
    g.material = str(op, "stone", "Diamond");
    const double rise = num(op, "rise", 0.3);
    const std::string setting = str(op, "setting", "prongs");
    // The girdle at `rise` of the width above the support (a raised stone); a flush stone's crown just over the face.
    double z = c.top + rise * g.width;
    if (setting == "flush") z = c.top - 0.5 * g.crown * g.width;
    const ON_Plane fr = c.frameAt(0, 0, z);
    c.addGem(g, fr);
    c.hasCentre = true;
    c.centre = g;
    c.centreGirdle = z;
    const double base = c.hasPlate ? c.top : c.baseZ(0);
    if (setting == "prongs") {
        const auto feet = prongsFor(c, g, fr, int(num(op, "prongs", 4)), c.hasPlate ? std::min(base, -0.1) : base, str(op, "prong_shape", "Round"));  // card 66E-2: on a plate, down to the plate (over steps they hung off their edges)
        // Card 66E-2: off a plate, the claws' feet join the basket's post (on a plate they stand on it).
        if (str(op, "head", "basket") == "basket") headFor(c, g, 0, 0, z, base, c.hasPlate ? std::vector<ON_3dPoint>{} : feet);
    } else if (setting == "bezel" || setting == "collet") {
        GemInfo gi{g, fr, 1};
        BezelSettings bs;
        bs.thickness = std::clamp(0.08 * g.width, c.least(0.5, 0.4), 0.9);  // card 66E-2: a bezel casts from 0.45 (0.5: a margin over it)
        bs.height = setting == "collet" ? g.width * (g.pavilion + 0.05) : 0;
        if (auto b = bezelSolid(gi, bs)) c.add(std::move(b), "bezel", false);
        const double bottom = z + bezelBottom(g, bs) - 0.05;
        if (bottom - base > 0.25) {
            // The bezel's foot: its outline grown a little, from the support up to the bezel.
            std::vector<ON_3dPoint> ring;
            for (const ON_2dPoint& p : gemOutline(g)) ring.push_back(ON_3dPoint(p.x * (1 + 0.2), p.y * (1 + 0.2), 0));
            if (auto cv = smoothClosed(ring)) {
                auto foot = plateBrep(*cv, {}, base - 0.3, bottom + 0.1);
                c.add(std::move(foot), "head");
            }
        }
    } else if (setting == "flush") {
        // Set into the metal: a thin rim round the girdle, level with the face.
        std::vector<ON_3dPoint> out, in;
        for (const ON_2dPoint& p : gemOutline(g)) {
            out.push_back(ON_3dPoint(p.x * 1.18 + (p.x > 0 ? 0.25 : -0.25), p.y * 1.18 + (p.y > 0 ? 0.25 : -0.25), 0));
            in.push_back(ON_3dPoint(p.x * 1.0, p.y * 1.0, 0));
        }
        auto co = smoothClosed(out), ci = smoothClosed(in);
        if (co && ci) c.add(plateBrep(*co, {ci.get()}, c.top - 0.05, c.top + 0.25), "bezel");
    }
    c.reach = std::max(c.reach, 0.5 * std::max(g.width, g.length) + 0.5);
}

void mHalo(Ctx& c, const Json& op)
{
    if (!c.hasCentre) return c.note("halo: no centre stone to ring");
    const double ratio = num(op, "ratio", 0.2), gap = std::max(0.14, num(op, "gap", 0.12));  // card 66E-2: 0.1 clear at least
    const double s = std::max(0.8, ratio * c.centre.width);
    const double R = 0.5 * std::max(c.centre.width, c.centre.length) + 0.25 + 0.5 * s;
    const int n = std::max(8, int(std::floor(2 * kPi * R / (s + gap))));
    const double z = std::max(c.top + 0.3 * s, c.centreGirdle - 0.35 * c.centre.width);
    const double base = c.hasPlate ? c.top : c.baseZ(0);
    GemSpec g = standardGem(GemCut::Round, s);
    for (int i = 0; i < n; ++i) {
        const double th = 2 * kPi * i / n;
        const double u = R * std::cos(th), v = R * std::sin(th);
        c.addGem(g, c.frameAt(u, v, z));
        // Small beads between the stones hold them (shared claws).
        const double tb = 2 * kPi * (i + 0.5) / n;
        // Card 66E-2: a little further in and fuller, so each bead presses past both girdles (66E: 0.08 on a 1.3 stone).
        c.add(sphereBrep(c.at((R + 0.12 * s) * std::cos(tb), (R + 0.12 * s) * std::sin(tb), z + 0.12 * s), std::max(0.27, 0.18 * s + 0.06)), "prong", false);
    }
    // The halo's frame: a flat ring under the stones and a skirt down to the support.
    std::vector<ON_3dPoint> out, in;
    for (int i = 0; i < 64; ++i) {
        const double th = 2 * kPi * i / 64;
        out.push_back(ON_3dPoint((R + 0.5 * s + 0.2) * std::cos(th), (R + 0.5 * s + 0.2) * std::sin(th), 0));
        in.push_back(ON_3dPoint((R - 0.5 * s - 0.05) * std::cos(th), (R - 0.5 * s - 0.05) * std::sin(th), 0));
    }
    auto co = smoothClosed(out), ci = smoothClosed(in);
    const double zr = z + gemCuletBottom(g) * 0.6;
    // Card 66E-2: the ring under the stones half a millimetre deep (it was 0.25, under the 0.45 a rail needs to cast).
    const double zRim = std::min(zr, z - 0.55);
    if (co && ci) c.add(plateBrep(*co, {ci.get()}, zRim, z - 0.05), "rim");
    if (zr - base > 0.4 && co && ci) {
        std::vector<ON_3dPoint> in2;
        for (int i = 0; i < 64; ++i) {
            const double th = 2 * kPi * i / 64;
            in2.push_back(ON_3dPoint((R + 0.5 * s - 0.35) * std::cos(th), (R + 0.5 * s - 0.35) * std::sin(th), 0));
        }
        auto ci2 = smoothClosed(in2);
        if (ci2) c.add(plateBrep(*co, {ci2.get()}, base - (c.bandRadius > 0 ? 1.2 : 0.2), zRim + 0.02), "rim");
    }
    c.reach = std::max(c.reach, R + s);
}

void mSideStones(Ctx& c, const Json& op)
{
    if (!c.hasCentre) return c.note("side_stones: no centre stone");
    const double ratio = num(op, "ratio", 0.65), gap = num(op, "gap", 0.35);
    const int per = int(num(op, "count", 1));
    const GemCut cut = cutOf(op, c.centre.cut);
    double u = 0.5 * c.centre.width;
    for (int k = 0; k < per; ++k) {
        GemSpec g = standardGem(cut, ratio * c.centre.width * std::pow(0.8, k));
        if (cut == GemCut::Baguette || cut == GemCut::Trillion) g = standardGem(cut, ratio * c.centre.width * std::pow(0.8, k));
        u += gap + 0.5 * g.width;
        for (int side : {-1, 1}) {
            const double uu = side * u;
            const double base = c.hasPlate ? c.top : c.baseZ(uu);
            const double z = std::max(base + 0.35 * g.width, c.centreGirdle - 0.18 * c.centre.width);
            ON_Plane fr = c.frameAt(uu, 0, z);
            c.addGem(g, fr);
            const auto feet = prongsFor(c, g, fr, cut == GemCut::Trillion ? 3 : 4, base);
            headFor(c, g, uu, 0, z, base, c.hasPlate ? std::vector<ON_3dPoint>{} : feet);
        }
        u += 0.5 * g.width;
        c.reach = std::max(c.reach, u + 0.5);
    }
}

void mBandStones(Ctx& c, const Json& op)
{
    if (!(c.bandRadius > 0)) return c.note("band_stones: only on a ring or bangle band");
    Piece& P = *c.out;
    const double s = num(op, "size", 2.0), gap = num(op, "gap", 0.15);
    const std::string cover = str(op, "cover", "full");
    const double R = c.bandRadius;  // the band's outer radius
    const double span = cover == "full" ? 2 * kPi : cover == "half" ? kPi : 0.55 * kPi;
    const double len = span * R;
    const CurveLayout lay = layoutOnCurve(len, cover == "full", s, s, gap, 0, 1);
    // The band's circle: in the plane through the axis' middle, its top along the face's z.
    const ON_3dPoint centre = P.axis.PointAt(0.5);
    const ON_3dVector up = c.face.zaxis, side = c.face.xaxis;  // up and along the band at the top
    GemSpec g = standardGem(GemCut::Round, s);
    const double startAng = cover == "full" ? 0 : -0.5 * span;
    const std::string setting = str(op, "setting", "shared");
    for (size_t i = 0; i < lay.at.size(); ++i) {
        const double ang = startAng + lay.at[i] / R;
        ON_3dVector radial = std::cos(ang) * up + std::sin(ang) * side;
        ON_3dVector tang = -std::sin(ang) * up + std::cos(ang) * side;
        ON_Plane fr(centre + radial * (R - 0.08 * s), tang, ON_CrossProduct(radial, tang));
        // z out (radial): the plane's normal is tang x (radial x tang) = radial.
        // Card 66E-2: the girdle on the band's surface (it was 0.05 of a stone under it), so the seat cut for it leaves
        // the band's edges whole above the girdle rather than a sliver beside each stone.
        fr = ON_Plane(centre + radial * R, tang, ON_CrossProduct(radial, tang));
        c.addGem(g, fr);
        if (setting == "shared") {
            const double angB = ang + 0.5 * (s + gap) / R;
            ON_3dVector rb = std::cos(angB) * up + std::sin(angB) * side;
            // Card 66E-2: the shared beads closer in and fuller (0.36 of a stone out from the row, 0.2 of it round),
            // so each reaches past the girdles of both its stones; at 0.42 and 0.16 some stopped short of them.
            for (int e : {-1, 1}) {
                const ON_3dPoint q = centre + rb * (R + 0.05) + c.face.yaxis * (e * 0.36 * s);
                c.add(sphereBrep(q, 0.2 * s + 0.04), "prong", false);
            }
        }
    }
    if (setting == "channel") {
        // Two walls along the band's edges.
        for (int e : {-1, 1}) {
            ON_Plane pl(centre + c.face.yaxis * (e * (0.5 * s + 0.2)), up, side);
            c.add(torusBrep(pl, R + 0.1, 0.22), "rim", false);
        }
    }
}

void mCalibre(Ctx& c, const Json& op)
{
    // Lines of small square-cut stones set level in channels (step-cut tiles).
    const double s = num(op, "size", 1.2);
    const std::string where = str(op, "where", "sides");
    const double gap = 0.12;  // card 66E-2: 0.12 between stones (66E: 0.1 at least; 0.08 was too close)
    GemSpec g = standardGem(GemCut::Baguette, s, 2 * s);
    const double z = c.top - 0.45 * gemGirdleTop(g) - 0.05;
    const Outline& o = c.outline;
    auto row = [&](double u0, double v0, double u1, double v1) {
        const double L = std::hypot(u1 - u0, v1 - v0);
        const int n = int(std::floor((L + gap) / (s + gap)));
        if (n < 1) return;
        const double du = (u1 - u0) / L, dv = (v1 - v0) / L;
        const double used = n * s + (n - 1) * gap, start = 0.5 * (L - used) + 0.5 * s;
        for (int i = 0; i < n; ++i) {
            const double t = start + i * (s + gap);
            const double u = u0 + du * t, v = v0 + dv * t;
            ON_Plane fr = c.frameAt(u, v, z);
            // The stone's width along the row, its length across.
            fr.Rotate(std::atan2(dv, du), fr.zaxis);
            c.addGem(g, fr);
        }
        // The channel: two low straight walls.
        const double half = s + 0.305;  // card 66E-2: the wall widened outwards (its inner face where it was, 0.07 off the stones)
        for (int e : {-1, 1}) {
            const double nu = -dv * e * half, nv = du * e * half;
            ON_3dPoint a = ON_3dPoint(u0 + nu, v0 + nv, 0), b = ON_3dPoint(u1 + nu, v1 + nv, 0);
            ON_3dVector d = b - a;
            ON_3dVector n2(-d.y, d.x, 0);
            n2.Unitize();
            n2 *= 0.235;  // card 66E-2: a channel wall 0.47 wide (it was 0.22; a rail casts from 0.45)
            std::vector<ON_3dPoint> q = {a - n2, b - n2, b + n2, a + n2};
            auto cv = polyClosed(q);
            c.add(plateBrep(*cv, {}, c.top - 0.3, c.top + 0.22), "rim");  // sunk into the plate, the same height over it
        }
    };
    const double margin = s + 0.45;
    const double inU = o.a - margin, inV = o.b - margin;
    const double keep = c.hasCentre ? 0.5 * c.centre.width + 0.6 : 0.8;
    if (where == "sides" || where == "frame") {
        row(-inU, inV, inU, inV);
        row(-inU, -inV, inU, -inV);
    }
    if (where == "frame") {
        row(inU, -inV + s + 0.4, inU, inV - s - 0.4);
        row(-inU, -inV + s + 0.4, -inU, inV - s - 0.4);
    }
    if (where == "cross") {
        row(keep, 0, inU, 0);
        row(-inU, 0, -keep, 0);
        row(0, keep, 0, inV);
        row(0, -inV, 0, -keep);
    }
    c.top += 0.22;
}

// Points evenly along a closed curve, about `step` apart (at least `minN`).
std::vector<ON_3dPoint> evenPoints(const ON_Curve& path, double step, int minN)
{
    const ON_Interval dom = path.Domain();
    const double L = arcLength(path, dom.Min(), dom.Max());
    const int n = std::max(minN, int(std::floor(L / step)));
    std::vector<double> at;
    for (int i = 0; i < n; ++i) at.push_back(L * i / n);
    std::vector<ON_3dPoint> out;
    for (double t : parametersAtLengths(path, at)) out.push_back(path.PointAt(t));
    return out;
}

// Beads along a closed curve in the panel (its points in u, v), on the face at z.
void beadsAlong(Ctx& c, const ON_Curve& path, double d, double z, const std::string& role, double spacing)
{
    for (const ON_3dPoint& p : evenPoints(path, spacing * d))
        c.add(sphereBrep(c.at(p.x, p.y, z + 0.18 * d), std::max(0.5 * d, c.least(0.225, 0.1))), role, false);  // card 66E-2: 0.45 across at least
}

void mMilgrain(Ctx& c, const Json& op)
{
    const double d = num(op, "bead", 0.4);  // card 66E-2: the beads laid out as drawn; each bead 0.45 across at least (beadsAlong / the bead itself)
    const std::string where = str(op, "where", "edge");
    if (c.hasPlate && (where == "edge" || where == "both")) {
        auto cv = c.outline.curve(1, 0.55 * d);
        if (cv) beadsAlong(c, *cv, d, c.top, "bead");
        if (num(op, "rows", 1) >= 2)
            if (auto cv2 = c.outline.curve(1, 1.6 * d + 0.25)) beadsAlong(c, *cv2, d, c.top, "bead");
    }
    if (c.hasCentre && (where == "centre" || where == "both")) {
        const double R = 0.5 * std::max(c.centre.width, c.centre.length) + 0.4 + 0.5 * d;
        std::vector<ON_3dPoint> ring;
        for (int i = 0; i < 48; ++i) ring.push_back(ON_3dPoint(R * std::cos(2 * kPi * i / 48), R * std::sin(2 * kPi * i / 48), 0));
        if (auto cv = smoothClosed(ring)) beadsAlong(c, *cv, d, c.top, "bead");
    }
}

void mGranules(Ctx& c, const Json& op)
{
    const double d = num(op, "bead", 0.55);  // card 66E-2: the beads laid out as drawn; each bead 0.45 across at least (beadsAlong / the bead itself)
    const std::string pattern = str(op, "pattern", "triangles");
    const Outline& o = c.outline;
    const double keep = c.hasCentre ? 0.5 * std::max(c.centre.width, c.centre.length) + 0.45 : num(op, "keep", 0.0) * std::min(o.a, o.b);
    // Card 66E-2: on the surface the beads sit on (a second granules move right after the first: the same plate).
    const double on = std::fabs(c.top - c.granulesTop) < 1e-9 ? c.granulesOn : c.top;
    const double z = on + 0.15 * d;
    auto bead = [&](double u, double v) {
        if (!o.inside(u, v, 1, 0.55 * d + 0.15) || std::hypot(u, v) < keep + 0.5 * d) return;
        c.add(sphereBrep(c.at(u, v, z), std::max(0.5 * d, c.least(0.225, 0.1))), "bead", false);
    };
    if (pattern == "rosette") {
        // A rosette in the middle: beads packed in rings round one bead.
        const double r = num(op, "size", 0.3) * std::min(o.a, o.b);
        c.add(sphereBrep(c.at(0, 0, z), std::max(0.5 * d, c.least(0.225, 0.1))), "bead", false);
        for (int ring = 1; ring * d * 1.02 <= r; ++ring) {
            const int n = 6 * ring;
            for (int i = 0; i < n; ++i) {
                const double th = 2 * kPi * i / n;
                c.add(sphereBrep(c.at(ring * d * 1.02 * std::cos(th), ring * d * 1.02 * std::sin(th), z), std::max(0.5 * d, c.least(0.225, 0.1))), "bead", false);
            }
        }
    } else if (pattern == "triangles") {
        // Triangles of beads (three rows: 3, 2, 1) pointing out, in a ring round the middle, and a row of beads along
        // the edge.
        const double m = std::min(o.a, o.b);
        // Two rings of triangles: the inner pointing out, the outer pointing in between them (the teeth of a band).
        const double inner = std::max(keep + 1.2 * d, 0.36 * m), outerR = m - 2.4 * d;
        for (int band = 0; band < 2; ++band) {
            const double R = band == 0 ? inner + 1.0 * d : outerR - 0.9 * d;
            const int dir = band == 0 ? 1 : -1;
            if (band == 1 && R - inner < 2.6 * d) break;
            const int n = std::max(6, int(2 * kPi * R / (3.4 * d)));
            for (int i = 0; i < n; ++i) {
                const double th = 2 * kPi * (i + 0.5 * band) / n;
                const ON_2dVector out(std::cos(th) * o.a / m, std::sin(th) * o.b / m), along(-std::sin(th), std::cos(th));
                for (int r = 0; r < 3; ++r)
                    for (int k = 0; k <= 2 - r; ++k) {
                        const double t = (k - 0.5 * (2 - r)) * d;
                        const double rr = R - dir * d + dir * r * 0.87 * d;
                        bead(out.x * rr + along.x * t, out.y * rr + along.y * t);
                    }
            }
        }
        if (auto cv = o.curve(1, 0.6 * d)) beadsAlong(c, *cv, d * 0.85, on, "bead");
    } else {
        // A field: beads packed in a hexagonal grid over the face (rows: following the outline in rings).
        const double step = d * 1.04;
        if (pattern == "rows") {
            for (double s = 1.0; s > 0.2; s -= 1.15 * d / std::min(o.a, o.b)) {
                auto cv = o.curve(s, 0.6 * d);
                if (!cv) break;
                for (const ON_3dPoint& p : evenPoints(*cv, step)) bead(p.x, p.y);
            }
        } else {
            for (int j = -40; j <= 40; ++j)
                for (int i = -40; i <= 40; ++i) {
                    const double u = (i + 0.5 * (j & 1)) * step, v = j * step * 0.866;
                    if (std::fabs(u) > o.a || std::fabs(v) > o.b) continue;
                    bead(u, v);
                }
        }
    }
    c.top = std::max(c.top, on + 0.6 * d);
    c.granulesOn = on, c.granulesTop = c.top;
}

// An Archimedean spiral in the panel: centre, start radius, end radius, turns, starting angle, direction.
std::vector<ON_3dPoint> spiral(double cu, double cv, double r0, double r1, double turns, double a0, int dir, double z)
{
    std::vector<ON_3dPoint> p;
    const int n = std::max(12, int(turns * 24));
    for (int i = 0; i <= n; ++i) {
        const double t = double(i) / n;
        const double r = r0 + (r1 - r0) * t, a = a0 + dir * 2 * kPi * turns * t;
        p.push_back(ON_3dPoint(cu + r * std::cos(a), cv + r * std::sin(a), z));
    }
    return p;
}

void mWireScrolls(Ctx& c, const Json& op)
{
    // Card 66E-2: the scrolls laid out for the wire as drawn (as before); the wire itself 0.55 across at least.
    const double rw = 0.5 * num(op, "wire", 0.36), tube = std::max(rw, c.least(0.275, 0.1));  // card 66G: by hand, as drawn
    const Outline& o = c.outline;
    // Card 66E-2: on the plate (sunk 30 % its wires read as 0.4 mm ones).
    const double z = c.hasPlate ? c.top + 0.95 * tube : c.top - tube;
    // The frame: the outline in two parallel wires.
    c.wireRings.clear(), c.frameInset = 0, c.scrollCentres.clear();  // card 66G
    if (str(op, "frame", "double") != "none") {
        c.frameInset = 3.2 * rw;
        for (double inset : {rw, 3.2 * rw}) {
            auto cv = o.curve(1, inset);
            if (!cv) continue;
            cv->Translate(ON_3dVector(0, 0, z));
            ON_Xform x = c.toPiece();
            cv->Transform(x);
            c.add(pipeAlong(*cv, tube), "wire", false);
        }
    }
    // Scrolls: C-spirals filling the field in rings round the middle, each touching its neighbours, the rings parted by
    // a plain wire (as filigree is built: frame wire, then the fill soldered where the wires touch).
    const double m = std::min(o.a, o.b);
    const double keep = c.hasCentre ? 0.5 * std::max(c.centre.width, c.centre.length) + 0.25 : 0.0;
    const double inner = keep, outer = 0.92 * m - 3.6 * rw;
    auto ringWire = [&](double R) {
        c.wireRings.push_back(R);  // card 66G
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i < 64; ++i) {
            const double th = 2 * kPi * i / 64;
            pts.push_back(ON_3dPoint(R * std::cos(th) * o.a / m, R * std::sin(th) * o.b / m, z));
        }
        if (auto cv = smoothClosed(pts)) {
            cv->Transform(c.toPiece());
            c.add(pipeAlong(*cv, tube), "wire", false);
        }
    };
    if (keep > 0) ringWire(keep + rw);
    const int rings = outer - inner > 2.6 ? 2 : 1;
    const double band = (outer - inner) / rings;
    for (int ring = 0; ring < rings; ++ring) {
        const double R = inner + (ring + 0.5) * band;
        const double rs = 0.5 * band - 0.2 * rw;
        if (rs < 2.2 * rw) continue;
        const int n = std::max(3, int(2 * kPi * R / (2.0 * rs + 0.3 * rw)));
        for (int i = 0; i < n; ++i) {
            const double th = 2 * kPi * (i + 0.5 * ring) / n;
            const double cu = R * std::cos(th) * o.a / m, cv = R * std::sin(th) * o.b / m;
            c.scrollCentres.push_back({cu, cv});  // card 66G
            auto pts = spiral(cu, cv, 1.2 * rw, rs - 0.8 * rw, 2.0, th + kPi, (i & 1) ? 1 : -1, z);
            auto curve = smoothOpen(pts);
            if (!curve) continue;
            curve->Transform(c.toPiece());
            c.add(pipeAlong(*curve, tube), "wire", false);
        }
        if (ring + 1 < rings) ringWire(inner + (ring + 1) * band);
    }
    if (keep <= 0) {
        // A rosette of four S-scrolls in the middle when there is no stone.
        for (int k = 0; k < 4; ++k) {
            const double th = kPi / 2 * k;
            auto pts = spiral(0.3 * inner * std::cos(th), 0.3 * inner * std::sin(th), 1.2 * rw, std::max(4 * rw, 0.16 * m), 1.6, th, 1, z);
            if (auto curve = smoothOpen(pts)) {
                curve->Transform(c.toPiece());
                c.add(pipeAlong(*curve, tube), "wire", false);
            }
        }
    }
    c.top = z + tube;
    c.wireTop = tube;  // card 66G: what the wires stand over their middle (granules laid on them sit down among them)
}

void mTendrils(Ctx& c, const Json& op)
{
    const double rw = num(op, "radius", 0.55);
    const int n = int(num(op, "count", 3));
    const Outline& o = c.outline;
    const double z = c.top + 0.4 * rw;
    const double R = std::max(o.a, o.b);
    dn::UniformReal jit(-0.12, 0.12);
    for (int k = 0; k < n; ++k) {
        // A whiplash: it leaves the middle almost straight, sweeps out past the edge in a long easy bend and ends in a
        // tight curl (its bend growing as the fourth power of the way along), each one turning its own way and length.
        const int sign = (k % 2) ? -1 : 1;
        const double L = (1.05 + 0.25 * k + jit(c.rng)) * R;
        double th = 0.6 + 2.35 * k + jit(c.rng);
        const double r0 = c.hasCentre ? 0.5 * std::max(c.centre.width, c.centre.length) + 0.5 : 0.25 * R;
        double x = r0 * std::cos(th), y = r0 * std::sin(th);  // actual position; the steps are squeezed to the outline
        std::vector<ON_3dPoint> pts{ON_3dPoint(x, y, z)};
        const int steps = 60;
        const double ds = L / steps;
        for (int i = 1; i <= steps; ++i) {
            const double t = double(i) / steps;
            th += sign * ds * (0.25 + 7.5 * t * t * t * t) / R * 1.6;
            x += ds * std::cos(th) * o.a / R, y += ds * std::sin(th) * o.b / R;
            pts.push_back(ON_3dPoint(x, y, z));
        }
        auto curve = smoothOpen(pts);
        if (!curve) continue;
        curve->Transform(c.toPiece());
        // Thick where it leaves the middle, thin at the curl.
        const double w0 = rw * (k == 0 ? 1.25 : 1.0), w1 = 0.55 * rw;
        PipeResult pr = makePipe(*curve, {{curve->PointAtStart(), w0}, {curve->PointAtEnd(), w1}}, PipeCap::Round, 0.001);
        if (pr.brep) c.add(std::move(pr.brep), "scroll", false);
        else c.note("tendrils: a line could not be made: " + pr.error);
    }
    c.reach = std::max(c.reach, 1.3 * R);
}

void mRibbons(Ctx& c, const Json& op)
{
    const double rw = num(op, "radius", 1.3);
    const std::string pattern = str(op, "pattern", "bow");
    const Outline& o = c.outline;
    const double z = c.top + 0.3 * rw;
    if (pattern == "bow" || pattern == "both") {
        // Two rolled loops, the left larger, crossing at a knot, and a tail.
        for (int side : {-1, 1}) {
            const double L = (side < 0 ? 1.0 : 0.82) * o.a;
            std::vector<ON_3dPoint> pts;
            for (int i = 0; i < 40; ++i) {
                const double t = 2 * kPi * i / 40;
                pts.push_back(ON_3dPoint(side * (0.15 * L + 0.42 * L * (1 - std::cos(t))), 0.55 * o.b * std::sin(t) * (side < 0 ? 1 : 0.85), z + 0.5 * rw * (1 - std::cos(t))));
            }
            if (auto cv = smoothClosed(pts)) {
                cv->Transform(c.toPiece());
                c.add(pipeAlong(*cv, rw), "scroll", false);
            }
        }
        if (!c.hasCentre) c.add(ellipsoidBrep(c.frameAt(0, 0, z + 0.4 * rw), 1.3 * rw, 1.6 * rw, 1.2 * rw), "scroll", false);
    }
    if (pattern == "fan" || pattern == "both") {
        // Pleats: thick rolls fanning out on one side of the middle.
        for (int k = 0; k < 5; ++k) {
            const double a = -0.9 + 0.45 * k;
            std::vector<ON_3dPoint> pts;
            for (int i = 0; i <= 10; ++i) {
                const double r = (0.2 + 0.7 * i / 10.0) * o.b * 0.95;
                pts.push_back(ON_3dPoint(-0.25 * o.a + r * std::sin(a) * 0.8, -r * std::cos(a), z + 0.1 * i / 10.0));
            }
            if (auto cv = smoothOpen(pts)) {
                cv->Transform(c.toPiece());
                c.add(pipeAlong(*cv, 0.62 * rw), "scroll", false);
            }
        }
    }
    if (pattern == "scroll") {
        auto pts = spiral(0.35 * o.a, 0.1 * o.b, 0.6, 0.8 * o.b, 1.25, 0, 1, z);
        if (auto cv = smoothOpen(pts)) {
            cv->Transform(c.toPiece());
            c.add(pipeAlong(*cv, rw), "scroll", false);
        }
    }
    c.top = z + rw;
}

void mDomes(Ctx& c, const Json& op)
{
    const std::string pattern = str(op, "pattern", "flower");
    const double h = num(op, "height", 0.9);
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const double keep = c.hasCentre ? 0.5 * std::max(c.centre.width, c.centre.length) + 0.4 : 0;
    auto dome = [&](double u, double v, double ra, double rb, double rot, double hh) {
        ON_Plane fr = c.frameAt(u, v, c.top - 0.15);
        fr.Rotate(rot, fr.zaxis);
        c.add(ellipsoidBrep(fr, ra, rb, hh), "relief", false);
    };
    if (pattern == "single") {
        dome(0, 0, 0.72 * o.a, 0.72 * o.b, 0, h);
    } else {
        // Petals: raised leaves round the middle (or a boss in it), and small bosses between them near the edge.
        const int n = int(num(op, "count", 6));
        const double R = keep > 0 ? 0.5 * (keep + 0.85 * m) : 0.48 * m;
        const double len = keep > 0 ? 0.5 * (0.85 * m - keep) : 0.44 * m;
        for (int i = 0; i < n; ++i) {
            const double th = 2 * kPi * i / n;
            dome(R * std::cos(th) * o.a / m, R * std::sin(th) * o.b / m, len, std::min(0.55 * len, 0.36 * 2 * kPi * R / n), th, h);
        }
        if (keep <= 0) dome(0, 0, 0.22 * m, 0.22 * m, 0, 1.1 * h);
        for (int i = 0; i < n; ++i) {
            const double th = 2 * kPi * (i + 0.5) / n;
            const double R2 = 0.86 * m;
            if (o.inside(R2 * std::cos(th) * o.a / m, R2 * std::sin(th) * o.b / m, 1, 0.5))
                dome(R2 * std::cos(th) * o.a / m, R2 * std::sin(th) * o.b / m, 0.1 * m + 0.2, 0.1 * m + 0.2, 0, 0.6 * h);
        }
    }
    c.top += 0.6 * h;
}

void mInlay(Ctx& c, const Json& op)
{
    const double rw = 0.5 * num(op, "width", 0.28);
    const Outline& o = c.outline;
    const double z = c.top - 0.5 * rw;  // sunk: only a sliver above the face
    const std::string pattern = str(op, "pattern", "meander");
    auto line = [&](std::vector<ON_3dPoint> pts, bool smooth) {
        for (auto& p : pts) p.z = z;
        std::unique_ptr<ON_Curve> cv;
        if (smooth)
            cv = smoothOpen(pts);
        else {
            ON_Polyline pl;
            for (const auto& p : pts) pl.Append(p);
            cv = std::make_unique<ON_PolylineCurve>(pl);
        }
        if (!cv) return;
        cv->Transform(c.toPiece());
        c.add(pipeAlong(*cv, rw), "inlay", false);
    };
    // A border line just inside the edge.
    if (auto cv = o.curve(1, 0.7)) {
        cv->Translate(ON_3dVector(0, 0, z));
        cv->Transform(c.toPiece());
        c.add(pipeAlong(*cv, rw), "inlay", false);
    }
    const double m = std::min(o.a, o.b);
    if (pattern == "meander") {
        // A key band round the middle: square hooks in a ring.
        const double R = 0.62 * m;
        const int n = std::max(6, int(2 * kPi * R / (0.3 * m + 0.8)));
        const double k = 0.42 * (2 * kPi * R / n);
        for (int i = 0; i < n; ++i) {
            const double th = 2 * kPi * i / n;
            const ON_2dVector out(std::cos(th), std::sin(th)), al(-std::sin(th), std::cos(th));
            auto P = [&](double a, double r) { return ON_3dPoint((R + r) * out.x * o.a / m + a * al.x, (R + r) * out.y * o.b / m + a * al.y, 0); };
            line({P(-k, -0.5 * k), P(k, -0.5 * k), P(k, 0.5 * k), P(-0.4 * k, 0.5 * k), P(-0.4 * k, -0.05 * k), P(0.45 * k, -0.05 * k)}, false);
        }
    }
    // Cloud scrolls: pairs of spirals.
    const int n = pattern == "meander" ? 2 : 4;
    for (int i = 0; i < n; ++i) {
        const double th = 2 * kPi * i / n + 0.4;
        const double R = pattern == "meander" ? 0.22 * m : 0.5 * m;
        const double cu = R * std::cos(th), cv = R * std::sin(th);
        line(spiral(cu, cv, 0.15, 0.2 * m, 1.4, th, 1, 0), true);
        line(spiral(-cu * 0.6 + 0.3 * m * std::cos(th + 1), -cv * 0.6, 0.15, 0.14 * m, 1.2, th + kPi, -1, 0), true);
    }
}

void mCluster(Ctx& c, const Json& op)
{
    if (!c.hasCentre) return c.note("cluster: no centre stone");
    const int n = int(num(op, "count", 8));
    const double ratio = num(op, "ratio", 0.5);
    GemSpec g = standardGem(cutOf(op, GemCut::Round), ratio * c.centre.width);
    g.material = c.centre.material;
    const double R = 0.5 * c.centre.width + 0.5 * g.width + 0.55;
    const double base = c.hasPlate ? c.top : c.baseZ(0);
    for (int i = 0; i < n; ++i) {
        const double th = 2 * kPi * i / n;
        const double u = R * std::cos(th), v = R * std::sin(th);
        const double z = std::max(base + 0.3 * g.width, c.centreGirdle - 0.25 * c.centre.width);
        ON_Plane fr = c.frameAt(u, v, z);
        c.addGem(g, fr);
        GemInfo gi{g, fr, 1};
        BezelSettings bs;
        bs.thickness = c.least(0.5, 0.3);  // card 66E-2: 0.5, over the 0.45 a cup needs to cast (66E)
        bs.height = g.width * (g.pavilion + 0.05);
        if (auto b = bezelSolid(gi, bs)) c.add(std::move(b), "bezel", false);
    }
    c.reach = std::max(c.reach, R + 0.5 * g.width + 0.4);
}

void mTable(Ctx& c, const Json& op)
{
    // A signet's flat table: a thick plate whose top is one plane, with a bevelled step round it.
    Outline& o = c.outline;
    o.shape = str(op, "outline", "oval");
    o.a = num(op, "length", 7), o.b = num(op, "width", 5.5);
    const double t = num(op, "thickness", 1.6);
    const double z0 = c.baseZ(0.9 * o.a) - 0.5;
    if (auto cv = o.curve()) c.add(plateBrep(*cv, {}, z0, -0.35), "plate");
    if (auto cv = o.curve(1, 0.45)) c.add(plateBrep(*cv, {}, -0.4, 0), "plate");
    (void)t;
    c.hasPlate = true;
    c.top = 0;
    c.reach = std::max(o.a, o.b);
}

void mHoop(Ctx& c, const Json& op)
{
    // A hoop: a ring shank round a small inner circle (RingShank's own function), lying in the face.
    const double d = num(op, "diameter", 12), w = num(op, "width", 2.0), t = num(op, "thickness", 1.5);
    ShankSpec sp;
    sp.profile = shankProfileNamed(str(op, "profile", "Round")).value_or(ShankProfile::Round);
    sp.width = w, sp.thickness = t;
    std::string why;
    // The inner circle in the face (its normal out of the face), so the hoop lies flat as seen.
    ON_Plane pl = c.frameAt(0, 0, -0.5 * w);
    auto sh = ringShank(ON_Circle(pl, 0.5 * d - t), sp, 1, nullptr, nullptr, why);
    if (sh) c.add(std::move(sh), "hoop", false);
    else c.note("hoop: " + why);
    // The post through its top.
    c.add(cylinderBrep(c.at(0, 0.5 * d - 0.5 * t, -0.5 * w), -c.face.zaxis, 0.4, 6), "post", false);
    c.reach = 0.5 * d + 0.5;
    c.top = 0.5 * w;
}

void mDrop(Ctx& c, const Json& op)
{
    // A drop: a small stone in a bezel at the top, a jump ring, a pear in a bezel hanging below it.
    const double topSize = num(op, "top", 3.5), dropW = num(op, "size", 6), dropL = num(op, "length", 9);
    GemSpec t = standardGem(GemCut::Round, topSize);
    ON_Plane ft = c.frameAt(0, 0, 0.3 * topSize);
    c.addGem(t, ft);
    BezelSettings bs;
    bs.thickness = c.least(0.5, 0.3);  // card 66E-2: over the 0.45 a bezel casts from
    if (auto b = bezelSolid(GemInfo{t, ft, 1}, bs)) c.add(std::move(b), "bezel", false);
    // The jump ring (standing across the face) and the pear below it: "below" is down the face's u axis (a hanging piece's up is +u, where a pendant's bail is).
    const double y1 = -(0.5 * topSize + 1.4);
    ON_Plane rp(c.at(y1, 0, 0.3 * topSize), c.face.xaxis, c.face.zaxis);
    c.add(torusBrep(rp, 1.0, 0.3), "drop", false);
    GemSpec p = standardGem(GemCut::Pear, dropW, dropL);
    ON_Plane fp = c.frameAt(y1 - 1.0 - 0.5 * dropL, 0, 0.3 * dropW);
    fp.Rotate(-0.5 * kPi, fp.zaxis);  // the pear's point up, toward the ring
    c.addGem(p, fp);
    if (auto b = bezelSolid(GemInfo{p, fp, 1}, bs)) c.add(std::move(b), "bezel", false);
    c.reach = 0.5 * dropL + 1.2 + std::fabs(y1) + 0.5;
}

const std::vector<std::pair<std::string, MoveFn>>& moveTable()
{
    static const std::vector<std::pair<std::string, MoveFn>> t = [] {
        std::vector<std::pair<std::string, MoveFn>> v = {
            {"plate", mPlate},           {"steps", mSteps},        {"centre", mCentre},    {"halo", mHalo},         {"side_stones", mSideStones},
            {"band_stones", mBandStones}, {"calibre", mCalibre},    {"milgrain", mMilgrain}, {"granules", mGranules}, {"wire_scrolls", mWireScrolls},
            {"tendrils", mTendrils},     {"ribbons", mRibbons},    {"domes", mDomes},      {"inlay_lines", mInlay}, {"cluster", mCluster},
            {"table", mTable},           {"hoop", mHoop},          {"drop", mDrop},
        };
        addCraftMoves(v);  // card 66C: the craft moves (core/JewelryMoves.cpp)
        return v;
    }();
    return t;
}

// The panel's size on each test piece (half sizes along u and v).
void panelSize(const std::string& piece, double& a, double& b)
{
    if (piece == "ring") a = 7, b = 5;
    else if (piece == "pendant") a = 10, b = 7.5;
    else if (piece == "earrings") a = 6, b = 6;
    else a = 12, b = 7.5;  // bangle: the plaque on its top
}

}  // namespace craft

using namespace craft;

const dn::style::Library& library() { return lib(); }
const Json& schema() { return lib().schema(); }

std::vector<std::string> idsOfKind(const std::string& kind)
{
    std::vector<std::string> out;
    for (const std::string& id : lib().libraryIds())
        if (const Json* w = lib().written(id))
            if (const Json* a = w->get("about"); a && a->str("kind") == kind) out.push_back(id);
    return out;
}

std::string kindOfEntry(const std::string& id)
{
    Json st;
    std::string why;
    if (!styleLibrary().resolve(id, st, why)) return {};  // card 66D: the whole style library
    return dn::style::text(st, "about", "kind");
}

std::vector<std::string> groups()
{
    std::vector<std::string> out;
    for (const std::string& id : lib().libraryIds())
        if (const Json* w = lib().written(id))
            if (const Json* a = w->get("about"))
                if (const std::string g = a->str("group"); !g.empty() && std::find(out.begin(), out.end(), g) == out.end()) out.push_back(g);
    // The seeded groups first, types before styles; any later group after them in the order met.
    static const std::vector<std::string> first = {"ring-types", "other-types", "periods", "techniques"};
    std::stable_sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        const auto ia = std::find(first.begin(), first.end(), a) - first.begin(), ib = std::find(first.begin(), first.end(), b) - first.begin();
        return ia < ib;
    });
    return out;
}

std::vector<std::string> groupMembers(const std::string& group)
{
    std::vector<std::string> out;
    for (const std::string& id : lib().libraryIds())
        if (const Json* w = lib().written(id))
            if (const Json* a = w->get("about"); a && a->str("group") == group) out.push_back(id);
    return out;
}

const std::vector<std::string>& pieceNames()
{
    static const std::vector<std::string> n = {"ring", "pendant", "earrings", "bangle"};
    return n;
}

std::string pieceWhat(const std::string& name)
{
    if (name == "ring") return "ring, US 7 (17.35 mm inside), a 6.5 mm round centre position";
    if (name == "pendant") return "pendant, a 20 mm frame with a bail";
    if (name == "earrings") return "earrings, a pair of 12 mm studs";
    if (name == "bangle") return "bangle, 60 mm inside";
    return name;
}

std::vector<std::string> piecesOf(const Json& entry)
{
    const std::string on = dn::style::text(entry, "piece", "on");
    if (!on.empty()) return {on};
    return pieceNames();
}

const std::vector<std::string>& moveNames()
{
    static const std::vector<std::string> n = [] {
        std::vector<std::string> v;
        for (const auto& [name, fn] : moveTable()) v.push_back(name);
        return v;
    }();
    return n;
}

bool build(const Json& entry, const std::string& piece, Piece& out, std::string& why, const Where& where, const std::atomic<bool>* cancel)
{
    out = Piece();
    out.piece = piece;
    out.entry = entry.str("id", "own");
    const std::vector<std::string> on = piecesOf(entry);
    if (std::find(on.begin(), on.end(), piece) == on.end()) {
        why = out.entry + " is shown on the " + on.front() + ", not the " + piece;
        return false;
    }
    if (std::find(pieceNames().begin(), pieceNames().end(), piece) == pieceNames().end()) {
        why = "no test piece \"" + piece + "\" (ring, pendant, earrings, bangle)";
        return false;
    }
    const Json* pl = dn::style::layerOf(entry, "piece");
    auto pnum = [&](const char* k, double fb) { return pl ? pl->num(k, fb) : fb; };
    auto pstr = [&](const char* k, const std::string& fb) { return pl ? pl->str(k, fb) : fb; };
    out.metal = pstr("metal", "18KY");
    out.fabrication = fabricationOf(entry);  // card 66G
    const Json* bl = dn::style::layerOf(entry, "build");
    const Json* ops = bl ? bl->get("moves") : nullptr;
    // Moves may be limited to some pieces ("on": ["ring", "pendant"]).
    auto applies = [&](const Json& op) {
        const Json* only = op.get("on");
        if (!only || !only->isArray() || only->items.empty()) return true;
        for (const Json& x : only->items)
            if (x.s == piece) return true;
        return false;
    };

    const int unitsN = piece == "earrings" ? 2 : 1;
    for (int u = 0; u < unitsN; ++u) {
        Ctx c;
        c.piece = piece;
        c.out = &out;
        c.unit = u;
        c.notes = &out.notes;
        c.cancel = cancel;
        c.hand = out.fabrication == "hand";  // card 66G
        std::seed_seq seq(out.entry.begin(), out.entry.end());
        c.rng.seed(seq);
        double a = 5, b = 4;
        panelSize(piece, a, b);
        c.outline.a = a, c.outline.b = b;
        c.outline.shape = "oval";
        // The base piece.
        if (piece == "ring" || piece == "bangle") {
            const bool ring = piece == "ring";
            double rin = 30;
            if (ring) {
                const auto sz = ringSize("US", "7");
                rin = 0.5 * (sz ? sz->diameter : 17.35);
            }
            ShankSpec sp;
            sp.profile = shankProfileNamed(pstr("profile", "D")).value_or(ShankProfile::D);
            sp.width = pnum("width", ring ? 2.4 : 6);
            sp.thickness = pnum("thickness", ring ? 1.7 : 2.4);
            sp.topWidth = pnum("top_width", 0);
            sp.topThickness = pnum("top_thickness", 0);
            // The inner circle: the finger along x, the top up (+z).
            const ON_Plane ip(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis);
            std::string w2;
            if (auto sh = ringShank(ON_Circle(ip, rin), sp, 1, nullptr, nullptr, w2)) {
                Part p;
                p.geometry = std::shared_ptr<const ON_Geometry>(sh.release());
                p.role = ring ? "shank" : "band";
                out.parts.push_back(std::move(p));
            } else {
                why = "the band could not be made: " + w2;
                return false;
            }
            const double topT = sp.topThickness > 0 ? sp.topThickness : sp.thickness;
            out.hasBand = true;
            out.axis = ON_Line(ON_3dPoint(-0.5 * sp.width, 0, 0), ON_3dPoint(0.5 * sp.width, 0, 0));
            out.innerRadius = rin;
            c.bandRadius = rin + topT;
            c.shank = sp;  // card 66C: for the shank moves
            c.innerRadius = rin;
            c.face = ON_Plane(ON_3dPoint(0, 0, rin + topT), ON_3dVector::YAxis, -ON_3dVector::XAxis);
        } else if (piece == "pendant") {
            c.face = ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis, -ON_3dVector::XAxis);
        } else {
            c.face = ON_Plane(ON_3dPoint(u == 0 ? -8 : 8, 0, 0), ON_3dVector::YAxis, -ON_3dVector::XAxis);
        }
        bool hasHoop = false;
        // Card 66C: the moves run on the shared move executor (core/FormMoves.h), each as "jewelry:<name>".
        std::vector<Json> list;
        if (ops && ops->isArray())
            for (const Json& op : ops->items) {
                if (!applies(op)) continue;
                if (op.str("move") == "hoop") hasHoop = true;
                list.push_back(op);
            }
        if (cancel && cancel->load()) return why = "cancelled", false;
        if (!runOnExecutor(c, out, list, why)) return false;
        if (c.failed > 0) out.notes.push_back(std::to_string(c.failed) + " part(s) could not be made and were left out");
        // The piece's own fittings: a pendant's bail, an earring's post.
        if (piece == "pendant") {
            // The bail on the top edge straight above the middle: the highest point of the parts crossing x = 0 there
            // (the plate's outline, a stone's rim), not a line sweeping out to the side.
            double topY = c.hasPlate ? 0 : 0.5 * c.reach;
            if (c.hasPlate)
                for (const ON_3dPoint& q : c.outline.points())
                    if (std::fabs(q.y) < 0.12 * c.outline.b) topY = std::max(topY, q.x);
            for (const Part& p : out.parts) {
                if (p.role != "gem" && p.role != "bezel") continue;
                ON_BoundingBox bb = p.geometry->BoundingBox();
                if (bb.m_min.x <= 0 && bb.m_max.x >= 0) topY = std::max(topY, bb.m_max.y);
            }
            double bz = std::max(c.top, 0.0) * 0.5 - 0.35;
            // Card 66E-2: hung from metal. The bail at the height of the highest metal on the middle line (a plate's
            // edge, a bezel, a basket, a wire), and a bar up to it from there when a stone or a gap stands between
            // (with no plate behind, a style's wires or rods are what it hangs from).
            double mTop = 0, mz = 0;
            const bool metal = metalTopAt(out, u, 0, mTop, mz);
            if (metal) bz = mz;
            ON_Plane bp(ON_3dPoint(0, topY + 1.25, bz), ON_3dVector::YAxis, ON_3dVector::ZAxis);
            Part p;
            p.geometry = std::shared_ptr<const ON_Geometry>(torusBrep(bp, 1.7, 0.45).release());
            p.role = "bail";
            p.unit = u;
            out.parts.push_back(std::move(p));
            const double low = topY + 1.25 - 1.7;  // the bail's lowest middle
            if (metal && mTop < low - 0.3) {
                ON_LineCurve bar(ON_3dPoint(0, mTop - 0.4, mz), ON_3dPoint(0, low + 0.2, mz));
                Part q;
                q.geometry = std::shared_ptr<const ON_Geometry>(pipeAlong(bar, 0.45).release());
                q.role = "bail";
                q.unit = u;
                if (q.geometry) out.parts.push_back(std::move(q));
            }
        } else if (piece == "earrings" && !hasHoop) {
            const double zb = c.hasPlate ? c.plateBottom : -0.2;
            // Card 66E-2: on a plate, above the centre stone, clear of its seat (cut through behind it, the plate there
            // is gone): a post behind the stone stood in the hole.
            double pu = c.hasPlate && c.hasCentre ? std::min(0.5 * std::max(c.centre.width, c.centre.length) + 0.75, 0.8 * c.outline.a) : 0.0;
            double pv = 0, ztop = zb + 0.2;
            {
                // Into the first metal met from behind, as near that place as there is some (behind an open bezel or an
                // open plate the middle is a stone or a hole, and a post there stood free).
                const double pu0 = pu;
                std::vector<dn::production::SolidMesh> ms;
                for (const Part& q : out.parts)
                    if (q.unit == u && q.geometry && q.role != "gem" && !gemOf(*q.geometry)) ms.push_back(dn::production::SolidMesh::of(*q.geometry, 1));
                bool found = false;
                const double most = 0.6 * std::max(c.outline.a, c.reach);
                for (double r = 0; r <= most && !found; r += 0.25)
                    for (int k = 0; k < (r > 0 ? 16 : 1) && !found; ++k) {
                        const double a = 2 * kPi * k / 16, uu = pu0 + r * std::cos(a), vv = r * std::sin(a);
                        double best = INFINITY;
                        for (const auto& m : ms) {
                            if (m.empty()) continue;
                            const auto hits = m.crossings(c.at(uu, vv, -20), c.face.zaxis);
                            if (!hits.empty()) best = std::min(best, hits.front().t);
                        }
                        if (std::isfinite(best)) pu = uu, pv = vv, ztop = -20 + best + 0.3, found = true;
                    }
            }
            if (auto post = cylinderBrep(c.at(pu, pv, ztop), -c.face.zaxis, 0.4, 7)) c.add(std::move(post), "post", false);
        }
        Unit un;
        un.face = c.face;
        un.radius = std::max(c.reach, 1.0);
        out.units.push_back(un);
    }
    // Placed on the user's ring circle: the test ring's frame onto the circle's (its y axis the top), scaled to its size
    // and units. The band was made at US 7: made again at the circle's size first.
    if (where.ringCircle && piece == "ring") {
        const double rinWanted = where.circle.Radius() / where.scale;
        const double rin = out.innerRadius;
        if (rin > 0 && std::fabs(rinWanted - rin) > 1e-6) {
            // Only the band follows the size: the head stays as made (its stones keep their sizes).
            for (Part& p : out.parts)
                if (p.role == "shank") {
                    const Json* pl2 = pl;
                    ShankSpec sp;
                    sp.profile = shankProfileNamed(pl2 ? pl2->str("profile", "D") : "D").value_or(ShankProfile::D);
                    sp.width = pl2 ? pl2->num("width", 2.4) : 2.4;
                    sp.thickness = pl2 ? pl2->num("thickness", 1.7) : 1.7;
                    sp.topWidth = pl2 ? pl2->num("top_width", 0) : 0;
                    sp.topThickness = pl2 ? pl2->num("top_thickness", 0) : 0;
                    std::string w2;
                    const ON_Plane ip(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis);
                    if (auto sh = ringShank(ON_Circle(ip, rinWanted), sp, 1, nullptr, nullptr, w2)) p.geometry = std::shared_ptr<const ON_Geometry>(sh.release());
                }
            // The head moved up or down with the band's top.
            const double dz = rinWanted - rin;
            for (Part& p : out.parts)
                if (p.role != "shank") {
                    std::unique_ptr<ON_Geometry> g(p.geometry->Duplicate());
                    g->Translate(ON_3dVector(0, 0, dz));
                    p.geometry = std::shared_ptr<const ON_Geometry>(g.release());
                }
            for (Unit& un : out.units) un.face.origin.z += dz, un.face.UpdateEquation();
            out.innerRadius = rinWanted;
        }
        // The test frame (finger along x, top +z) onto the circle's (normal along the finger, y axis the top).
        const ON_Plane from(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis);
        ON_Plane to = where.circle.Plane();
        ON_Xform x;
        x.Rotation(from, to);
        ON_Xform s = ON_Xform::DiagonalTransformation(where.scale);
        const ON_Xform all = x * s;
        for (Part& p : out.parts) {
            std::unique_ptr<ON_Geometry> g(p.geometry->Duplicate());
            g->Transform(all);
            p.geometry = std::shared_ptr<const ON_Geometry>(g.release());
        }
        for (Unit& un : out.units) un.face.Transform(all);
        out.axis.Transform(all);
        out.scale = where.scale;
    }
    // Card 66E-2: the seats of stones sunk in the metal cut, one at a time.
    if (cancel && cancel->load()) return why = "cancelled", false;
    craft::cutSeats(out, &out.notes);
    craft::joinFloating(out, 5.0 * (out.scale > 0 ? out.scale : 1), &out.notes);
    return true;
}

void runMoves(const Json& moves, const Panel& panel, Piece& out, PanelState* state, const std::atomic<bool>* cancel,
              const std::function<void(size_t)>& after)
{
    Ctx c;
    c.piece = panel.piece;
    c.out = &out;
    c.unit = panel.unit;
    c.notes = &out.notes;
    c.cancel = cancel;
    c.hand = out.fabrication == "hand";  // card 66G: the style's way of making it (JewelryPiece sets it first)
    std::seed_seq seq(panel.seed.begin(), panel.seed.end());
    c.rng.seed(seq);
    c.outline.a = panel.a, c.outline.b = panel.b;
    c.outline.shape = panel.outline;
    c.face = panel.face;
    c.bandRadius = panel.bandRadius;
    c.reach = std::max(panel.a, panel.b);
    if (moves.isArray())
        for (size_t i = 0; i < moves.items.size(); ++i) {
            const Json& op = moves.items[i];
            if (cancel && cancel->load()) break;
            const std::string mv = op.str("move");
            auto it = std::find_if(moveTable().begin(), moveTable().end(), [&](const auto& e) { return e.first == mv; });
            if (it == moveTable().end()) out.notes.push_back("no move \"" + mv + "\" (skipped)");
            else it->second(c, op);
            if (after) after(i);
        }
    if (state) {
        state->top = c.top;
        state->hasCentre = c.hasCentre, state->hasPlate = c.hasPlate;
        state->centreWidth = c.hasCentre ? c.centre.width : 0;
        state->centreLength = c.hasCentre ? c.centre.length : 0;
        state->centreGirdle = c.centreGirdle;
        state->reach = c.reach;
        state->failed = c.failed;
    }
}

std::string fabricationOf(const Json& resolvedEntry)
{
    const std::string f = dn::style::text(resolvedEntry, "about", "fabrication");
    return f == "hand" ? "hand" : "cast";
}

bool buildId(const std::string& idOrName, const std::string& piece, Piece& out, std::string& why, const Where& where, const std::atomic<bool>* cancel)
{
    Json st;
    if (!styleLibrary().resolve(idOrName, st, why)) return false;  // card 66D: the whole style library
    return build(st, piece, out, why, where, cancel);
}

Weights weights(const Piece& p)
{
    Weights w;
    const Density* metal = findDensity(metalDensities(), p.metal);
    w.metalName = metal ? metal->name : p.metal;
    std::vector<GemSpec> gems;
    std::map<std::string, double> otherMm3;
    const double k = p.scale > 0 ? p.scale : 1;
    for (const Part& part : p.parts) {
        if (!part.geometry) continue;
        if (part.role == "gem") {
            if (auto gi = gemOf(*part.geometry)) gems.push_back(gi->spec);
            continue;
        }
        if (!part.colour.empty()) continue;  // card 66D: enamel and pearls are not the metal
        if (const ON_Brep* b = ON_Brep::Cast(part.geometry.get())) {
            if (b->IsSolid()) {
                const double mm3 = std::fabs(brepVolume(*b).value) / (k * k * k);
                w.metalMm3 += mm3;
                otherMm3[part.metal] += part.metal.empty() ? 0 : mm3;  // card 66C: a two-tone part's own metal
            }
        }
    }
    w.grams = metal ? w.metalMm3 / 1000.0 * metal->density : 0;
    for (const auto& [id, mm3] : otherMm3)
        if (const Density* d = id.empty() ? nullptr : findDensity(metalDensities(), id); d && metal) w.grams += mm3 / 1000.0 * (d->density - metal->density);
    w.gems = int(gems.size());
    const auto rows = gemReport(gems);
    for (const auto& r : rows) w.carats += r.caratsTotal;
    w.gemLines = gemReportText(rows);
    return w;
}

}  // namespace dn::jewelry
