// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-2: the general making tools (MakeTools66n.h). Our own code; the core's Boolean, Shell, Pipe and Sweep do the
// solid work.
#include "core/MakeTools66n.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <numeric>

#include "core/Boolean.h"
#include "core/FlowForms.h"
#include "core/GeometryEval.h"
#include "core/JewelNodes.h"
#include "core/Jewelry.h"
#include "core/MakeReady.h"
#include "core/Measure.h"
#include "core/Pipe.h"
#include "core/MoveFace.h"
#include "core/ShellCurved.h"
#include "core/SurfaceTools.h"
#include "core/Sweep.h"

namespace dn::maketools {

namespace {

constexpr double kPi = ON_PI;

std::string lowered(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

ON_BoundingBox boxOf(const ON_Geometry& g)
{
    ON_BoundingBox b;
    if (!g.GetTightBoundingBox(b)) g.GetBoundingBox(b);
    return b;
}

std::unique_ptr<ON_Geometry> copyOf(const ON_Geometry& g) { return std::unique_ptr<ON_Geometry>(static_cast<ON_Geometry*>(g.Duplicate())); }

double volumeOf(const ON_Brep& b) { return std::abs(brepVolume(b).value); }

std::unique_ptr<ON_Brep> cylinderBetween(const ON_3dPoint& a, const ON_3dPoint& b, double r)
{
    ON_3dVector d = b - a;
    const double h = d.Length();
    if (!(h > 1e-12) || !(r > 0)) return nullptr;
    ON_Plane pl(a, d);
    ON_Cylinder cyl(ON_Circle(pl, r), h);
    return std::unique_ptr<ON_Brep>(ON_BrepCylinder(cyl, true, true));
}

}  // namespace

// ---------------------------------------------------------------- pieces and gems

PieceInfo pieceInfo(const ON_Geometry& g)
{
    PieceInfo p;
    if (auto gi = gemOf(g)) {
        p.gem = true;
        p.cut = gemCutName(gi->spec.cut);
        p.size = gi->spec.width * gi->scale;
        p.length = gi->spec.length * gi->scale;
        p.frame = gi->frame;
        return p;
    }
    const ON_BoundingBox b = boxOf(g);
    p.cut = "Piece";
    p.size = std::max(b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y);
    p.length = std::min(b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y);
    p.frame = ON_Plane(b.Center(), ON_3dVector::ZAxis);
    p.frame.xaxis = ON_3dVector::XAxis, p.frame.yaxis = ON_3dVector::YAxis;
    p.frame.UpdateEquation();
    return p;
}

std::unique_ptr<ON_Geometry> flipped(const ON_Geometry& g)
{
    const PieceInfo p = pieceInfo(g);
    auto c = copyOf(g);
    ON_Xform x;
    x.Rotation(kPi, p.frame.xaxis, p.frame.origin);
    c->Transform(x);
    if (p.gem)
        if (auto gi = gemOf(g)) {
            GemInfo n = *gi;
            n.frame.Transform(x);
            setGemData(*c, n);
        }
    return c;
}

std::unique_ptr<ON_Geometry> raised(const ON_Geometry& g, double by)
{
    const PieceInfo p = pieceInfo(g);
    auto c = copyOf(g);
    const ON_Xform x = ON_Xform::TranslationTransformation(p.frame.zaxis * by);
    c->Transform(x);
    if (p.gem)
        if (auto gi = gemOf(g)) {
            GemInfo n = *gi;
            n.frame.Transform(x);
            setGemData(*c, n);
        }
    return c;
}

std::unique_ptr<ON_Geometry> resized(const ON_Geometry& g, double by)
{
    const PieceInfo p = pieceInfo(g);
    if (!(p.size + by > 1e-9)) return nullptr;
    if (p.gem)
        if (auto gi = gemOf(g)) {
            GemSpec s = gi->spec;
            const double k = (p.size + by) / p.size;
            s.width *= k, s.length *= k;
            return gemBrep(s, gi->frame, gi->scale);
        }
    auto c = copyOf(g);
    c->Transform(ON_Xform::ScaleTransformation(p.frame.origin, (p.size + by) / p.size));
    return c;
}

std::unique_ptr<ON_Brep> bead(const ON_Geometry& g)
{
    const PieceInfo p = pieceInfo(g);
    if (!(p.size > 0)) return nullptr;
    return std::unique_ptr<ON_Brep>(ON_BrepSphere(ON_Sphere(p.frame.origin, p.size / 2)));
}

ON_Color sizeColour(double t)
{
    t = std::clamp(t, 0.0, 1.0);
    // blue -> cyan -> green -> yellow -> red
    const double r = std::clamp(t < 0.5 ? 0.0 : (t - 0.5) * 4, 0.0, 1.0), gg = std::clamp(t < 0.25 ? t * 4 : t > 0.75 ? (1 - t) * 4 : 1.0, 0.0, 1.0),
                 b = std::clamp(t > 0.5 ? 0.0 : (0.5 - t) * 4, 0.0, 1.0);
    return ON_Color(int(std::lround(40 + 215 * r)), int(std::lround(40 + 200 * gg)), int(std::lround(40 + 215 * b)));
}

std::string countText(const std::vector<PieceInfo>& pieces, double mmPerUnit)
{
    std::map<std::pair<std::string, long long>, int> n;
    for (const auto& p : pieces) ++n[{p.cut, (long long)std::llround(p.size * mmPerUnit * 100)}];
    std::string t;
    char b[160];
    for (const auto& [k, c] : n) {
        std::snprintf(b, sizeof b, "%s %.2f mm x %d\n", k.first.c_str(), k.second / 100.0, c);
        t += b;
    }
    std::snprintf(b, sizeof b, "%zu in all", pieces.size());
    return t + b;
}

FancyGem gemFromOutline(const ON_Curve& outline, double crown, double pavilion, double table, double girdle, int facets, double tol)
{
    FancyGem r;
    ON_Plane pl;
    if (!outline.IsClosed() || !outline.IsPlanar(&pl, std::max(tol, 1e-6))) { r.why = "the outline must be a closed planar curve"; return r; }
    if (pl.zaxis * ON_3dVector::ZAxis < 0 || (std::abs(pl.zaxis.z) < 1e-9 && pl.zaxis * ON_3dVector::YAxis > 0)) pl.Flip();
    facets = std::clamp(facets, 6, 128);
    std::vector<ON_3dPoint> pts = flow::evenPoints(outline, facets, true);
    if (int(pts.size()) < 6) { r.why = "could not walk round the outline"; return r; }
    // counter-clockwise seen from the plane's z
    std::vector<ON_2dPoint> uv;
    for (const auto& p : pts) {
        double u, v;
        pl.ClosestPointTo(p, &u, &v);
        uv.push_back(ON_2dPoint(u, v));
    }
    double area = 0;
    for (size_t i = 0; i < uv.size(); ++i) area += uv[i].x * uv[(i + 1) % uv.size()].y - uv[(i + 1) % uv.size()].x * uv[i].y;
    if (area < 0) {
        std::reverse(pts.begin(), pts.end());
        std::reverse(uv.begin(), uv.end());
    }
    ON_2dPoint m(0, 0);
    for (const auto& q : uv) m += q;
    m /= double(uv.size());
    double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
    for (const auto& q : uv) u0 = std::min(u0, q.x), u1 = std::max(u1, q.x), v0 = std::min(v0, q.y), v1 = std::max(v1, q.y);
    const double w = std::min(u1 - u0, v1 - v0);
    if (!(w > tol)) { r.why = "the outline is too thin"; return r; }
    const double g = std::max(girdle, 0.005) * w, ch = crown * w, ph = pavilion * w;
    const int n = int(pts.size());
    std::vector<ON_3dPoint> P;
    auto at = [&](ON_2dPoint q, double z) { return pl.PointAt(q.x, q.y, z); };
    for (const auto& q : uv) P.push_back(at(q, -g / 2));                                 // girdle bottom 0..n-1
    for (const auto& q : uv) P.push_back(at(q, g / 2));                                  // girdle top n..2n-1
    for (const auto& q : uv) P.push_back(at(m + (q - m) * std::clamp(table, 0.1, 0.95), g / 2 + ch));  // table 2n..3n-1
    P.push_back(at(m, -g / 2 - ph));                                                     // culet 3n
    std::vector<std::vector<int>> F;
    std::vector<int> top;
    for (int k = 0; k < n; ++k) top.push_back(2 * n + k);
    F.push_back(top);
    for (int k = 0; k < n; ++k) {
        const int k1 = (k + 1) % n;
        F.push_back({n + k, n + k1, 2 * n + k1, 2 * n + k});
        F.push_back({k, k1, n + k1, n + k});
        F.push_back({3 * n, k1, k});
    }
    r.brep = polyhedronBrep(P, F, std::max(tol, 1e-9) * 10);
    if (!r.brep) { r.why = "the facets do not close (an outline curving in too much?)"; return r; }
    r.volume = volumeOf(*r.brep);
    return r;
}

// ---------------------------------------------------------------- two views

namespace {

// The region a view's curves enclose, as a solid `depth` long along `dir` (starting `back` behind the curves' plane).
std::unique_ptr<ON_Brep> viewSolid(const std::vector<const ON_Curve*>& curves, const ON_3dVector& dir, double back, double depth, double tol, std::string& why)
{
    std::vector<std::pair<double, const ON_Curve*>> loops;
    for (const ON_Curve* c : curves) {
        if (!c || !c->IsClosed()) continue;
        ON_BoundingBox b = boxOf(*c);
        loops.push_back({b.Diagonal().Length(), c});
    }
    if (loops.empty()) return why = "a view needs a closed curve", nullptr;
    std::sort(loops.begin(), loops.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    auto solidOf = [&](const ON_Curve* c) -> std::unique_ptr<ON_Brep> {
        std::unique_ptr<ON_Curve> moved(c->DuplicateCurve());
        moved->Transform(ON_Xform::TranslationTransformation(-dir * back));
        auto b = extrudeCurve(*moved, dir * depth, true, tol, why);
        if (b && b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
        return b;
    };
    auto outer = solidOf(loops[0].second);
    if (!outer) return nullptr;
    for (size_t i = 1; i < loops.size(); ++i) {
        auto hole = solidOf(loops[i].second);
        if (!hole) continue;
        auto r = booleanSolids(*outer, *hole, BooleanOp::Difference, tol);
        if (r.breps.empty()) return why = r.error.empty() ? "a hole could not be cut" : r.error, nullptr;
        outer = std::move(r.breps[0]);
    }
    return outer;
}

}  // namespace

Made twoViews(const std::vector<const ON_Curve*>& front, const std::vector<const ON_Curve*>& side, const std::vector<const ON_Curve*>& top, double tol)
{
    Made m;
    ON_BoundingBox all;
    for (const auto* v : {&front, &side, &top})
        for (const ON_Curve* c : *v)
            if (c) all.Union(boxOf(*c));
    if (!all.IsValid()) { m.why = "give a front and a side view (closed curves)"; return m; }
    const double span = all.Diagonal().Length() * 2 + 1;
    std::vector<std::unique_ptr<ON_Brep>> views;
    struct V {
        const std::vector<const ON_Curve*>* curves;
        ON_3dVector dir;
        const char* name;
    };
    for (const V& v : {V{&front, ON_3dVector::YAxis, "front"}, V{&side, ON_3dVector::XAxis, "side"}, V{&top, ON_3dVector::ZAxis, "top"}}) {
        if (v.curves->empty()) continue;
        std::string why;
        auto s = viewSolid(*v.curves, v.dir, span / 2, span, tol, why);
        if (!s) { m.why = std::string(v.name) + ": " + why; return m; }
        views.push_back(std::move(s));
    }
    if (views.size() < 2) { m.why = "give at least two views (front and side)"; return m; }
    std::unique_ptr<ON_Brep> cur = std::move(views[0]);
    for (size_t i = 1; i < views.size(); ++i) {
        auto r = booleanSolids(*cur, *views[i], BooleanOp::Intersection, tol);
        if (r.breps.empty()) { m.why = r.error.empty() ? "the views do not overlap" : r.error; return m; }
        cur = std::move(r.breps[0]);
        for (size_t k = 1; k < r.breps.size(); ++k) m.breps.push_back(std::move(r.breps[k]));
    }
    m.breps.insert(m.breps.begin(), std::move(cur));
    m.after = 0;
    for (const auto& b : m.breps) m.after += volumeOf(*b);
    return m;
}

// ---------------------------------------------------------------- hollow

Made hollow(const ON_Brep& solid, double thickness, const std::string& opening, int vents, double ventDiameter, double tol)
{
    Made m;
    if (!solid.IsSolid()) { m.why = "a closed solid is needed"; return m; }
    if (!(thickness > 0)) { m.why = "the wall must be thicker than 0"; return m; }
    m.before = volumeOf(solid);
    std::vector<int> open;
    const std::string o = lowered(opening);
    ON_3dVector want = ON_3dVector::ZeroVector;
    if (o == "bottom") want = -ON_3dVector::ZAxis;
    else if (o == "top") want = ON_3dVector::ZAxis;
    else if (o == "front") want = -ON_3dVector::YAxis;
    else if (o == "back") want = ON_3dVector::YAxis;
    else if (o == "left") want = -ON_3dVector::XAxis;
    else if (o == "right") want = ON_3dVector::XAxis;
    else if (o != "none" && !o.empty()) { m.why = "Opening is None, Bottom, Top, Front, Back, Left or Right"; return m; }
    if (!want.IsZero()) {
        int best = -1;
        double bestDot = 0.7;
        for (int fi = 0; fi < solid.m_F.Count(); ++fi) {
            const ON_BrepFace& f = solid.m_F[fi];
            ON_Plane pl;
            if (!f.IsPlanar(&pl, std::max(tol, 1e-6))) continue;
            ON_3dVector n = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
            if (f.m_bRev) n = -n;
            if (solid.SolidOrientation() < 0) n = -n;
            if (n * want > bestDot) bestDot = n * want, best = fi;
        }
        if (best < 0) { m.why = "no flat face faces " + o + ": choose None and give vents"; return m; }
        open.push_back(best);
    }
    auto shelled = shellSolid(solid, open, thickness, tol);
    if (!shelled.brep) { m.why = shelled.why.empty() ? "the walls could not be made" : shelled.why; return m; }
    std::unique_ptr<ON_Brep> cur = std::move(shelled.brep);
    if (vents > 0 && ventDiameter > 0) {
        const ON_BoundingBox b = boxOf(solid);
        const double rr = 0.22 * std::min(b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y);
        int made = 0;
        for (int k = 0; k < vents; ++k) {
            const double a = 2 * kPi * k / vents + kPi / 4;
            const ON_3dPoint c(b.Center().x + (vents > 1 ? rr * std::cos(a) : 0), b.Center().y + (vents > 1 ? rr * std::sin(a) : 0), b.m_min.z - thickness);
            auto cyl = cylinderBetween(c, c + ON_3dVector(0, 0, thickness * 3.5), ventDiameter / 2);
            if (!cyl) continue;
            auto r = booleanSolids(*cur, *cyl, BooleanOp::Difference, tol);
            if (!r.breps.empty()) {
                cur = std::move(r.breps[0]);
                ++made;
            }
        }
        if (made < vents) m.note = std::to_string(vents - made) + " vent(s) could not be cut";
    }
    m.after = volumeOf(*cur);
    m.breps.push_back(std::move(cur));
    return m;
}

// ---------------------------------------------------------------- filigree

Made filigree(const std::vector<const ON_Curve*>& paths, const std::string& section, double wire, double tol)
{
    Made m;
    if (!(wire > 0)) { m.why = "the wire must be thicker than 0"; return m; }
    const std::string s = lowered(section.empty() ? std::string("round") : section);
    if (s != "round" && s != "flat" && s != "twisted") { m.why = "Section is Round, Flat or Twisted"; return m; }
    int failed = 0;
    for (const ON_Curve* c : paths) {
        if (!c) continue;
        const bool closed = c->IsClosed();
        if (s == "round") {
            auto p = makePipe(*c, {{c->PointAtStart(), wire / 2}, {c->PointAtEnd(), wire / 2}}, PipeCap::Round, tol);
            if (p.brep) m.breps.push_back(std::move(p.brep));
            else ++failed;
            continue;
        }
        if (s == "flat") {
            ON_Plane cpl;
            ON_3dVector up = c->IsPlanar(&cpl, tol) ? cpl.zaxis : ON_3dVector::ZAxis;
            if (up.z < 0) up = -up;
            const ON_3dPoint o = c->PointAtStart();
            ON_3dVector t = c->TangentAt(c->Domain().Min());
            ON_3dVector side = ON_CrossProduct(up, t);
            if (!side.Unitize()) side = ON_3dVector::XAxis;
            const double hw = wire * 0.8, hh = wire * 0.3;
            ON_3dPointArray rect;
            for (auto [a, b] : {std::pair{-hw, -hh}, std::pair{hw, -hh}, std::pair{hw, hh}, std::pair{-hw, hh}, std::pair{-hw, -hh}}) rect.Append(o + side * a + up * b);
            ON_PolylineCurve prof(rect);
            auto sw = sweep1(*c, {&prof}, SweepFrame::Roadlike, closed, up, tol);
            if (!sw.brep) {
                ++failed;
                continue;
            }
            if (!closed) {
                auto cap = capPlanarHoles(*sw.brep, tol);
                if (cap.brep) sw.brep = std::move(cap.brep);
            }
            m.breps.push_back(std::move(sw.brep));
            continue;
        }
        // twisted: two strands wound round each other (card 66E-2: card 66N-1's rope, two strands, each a NURBS tube)
        jewelnodes::RopeSet rs;
        rs.kind = jewelnodes::RopeKind::Plain;
        rs.size = wire, rs.strands = 2, rs.lay = 3 * wire, rs.tol = tol;  // a turn every three wires
        ON_Plane cpl;
        ON_3dVector up = c->IsPlanar(&cpl, tol) && !c->IsLinear(tol) ? cpl.zaxis : ON_3dVector::ZAxis;
        if (up.z < 0) up = -up;
        auto rope = jewelnodes::rope(*c, rs, &up);
        int got = 0;
        for (auto& b : rope.parts)
            if (b) {
                m.breps.push_back(std::move(b));
                ++got;
            }
        if (!got) ++failed;
    }
    if (m.breps.empty()) m.why = "no wire could be made along the paths";
    else if (failed) m.note = std::to_string(failed) + " path(s) could not be followed";
    return m;
}

// ---------------------------------------------------------------- casting tree

TreeResult castingTree(const std::vector<ON_BoundingBox>& parts, const ON_3dPoint& base, const TreeSettings& s)
{
    // Card 66E-2: card 66E's tree (core/MakeReady.h's castingTree) does the work; this keeps the node's sizes (the
    // button from the trunk, six round a level) and gives solids back.
    TreeResult r;
    if (parts.empty()) { r.why = "no parts"; return r; }
    if (!(s.trunk > 0) || !(s.sprue > 0) || !(s.angle > 5 && s.angle < 89)) { r.why = "trunk and sprue above 0, the angle between 5 and 89 degrees"; return r; }
    // Each part as its box, its sprue at the middle of its bottom, leaving downwards.
    std::vector<production::TreePiece> pieces;
    for (const ON_BoundingBox& b : parts) {
        production::TreePiece tp;
        tp.mesh = production::boxMesh(b);
        tp.sprueAt = ON_3dPoint(b.Center().x, b.Center().y, b.m_min.z);
        tp.sprueOut = -ON_3dVector::ZAxis;
        tp.sprueDiameter = s.sprue;
        pieces.push_back(std::move(tp));
    }
    production::TreeSettings ts;
    ts.base = base;
    ts.trunk = s.trunk, ts.button = 3.2 * s.trunk, ts.buttonHeight = 1.2 * s.trunk;
    ts.sprueLength = std::max(s.gap, s.trunk) * 1.2, ts.angleDeg = s.angle, ts.gap = s.gap;
    ts.perTier = std::max(1, s.around);
    const production::CastingTree t = production::castingTree(pieces, ts);
    if (t.placed.size() != parts.size()) { r.why = "the tree could not be made"; return r; }
    r.moves = t.placed;
    for (size_t i = 0; i < parts.size(); ++i) {
        ON_3dPoint at = pieces[i].sprueAt;
        at.Transform(t.placed[i]);
        r.attach.push_back(at);
    }
    r.height = t.height, r.levels = t.tiers;
    // The solids: the button, the trunk and a sprue for each part.
    if (auto button = cylinderBetween(base, base + ON_3dVector(0, 0, ts.buttonHeight), 0.5 * ts.button)) r.tree.push_back(std::move(button));
    if (auto trunk = cylinderBetween(t.trunkLine.from, t.trunkLine.to, 0.5 * s.trunk)) r.tree.push_back(std::move(trunk));
    for (size_t i = 0; i < t.sprueLines.size(); ++i)
        if (auto sp = cylinderBetween(t.sprueLines[i].from, t.sprueLines[i].to, 0.5 * s.sprue)) r.tree.push_back(std::move(sp));
    return r;
}

LayoutResult plateLayout(const std::vector<ON_BoundingBox>& parts, double W, double D, double gap, bool turn, const ON_3dPoint& origin)
{
    // Card 66E-2: card 66E's rows (core/MakeReady.h's plateLayout) on the one plate; what goes on a second plate there is
    // set out beside this one.
    LayoutResult r;
    r.moves.assign(parts.size(), ON_Xform::IdentityTransformation);
    r.placed.assign(parts.size(), false);
    std::vector<production::PlateItem> items;
    for (const ON_BoundingBox& b : parts) items.push_back({b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y, 1});
    production::PlateSettings ps;
    ps.bedX = W, ps.bedY = D, ps.gap = gap, ps.margin = gap, ps.turn = turn;
    const production::PlateLayout lay = production::plateLayout(items, ps);
    double used = 0, sideX = W + 2 * gap;
    std::vector<const production::PlatePlace*> placeOf(parts.size(), nullptr);
    for (const auto& pl : lay.places)
        if (pl.plate == 0 && pl.item >= 0 && size_t(pl.item) < parts.size()) placeOf[size_t(pl.item)] = &pl;
    for (size_t i = 0; i < parts.size(); ++i) {
        const ON_BoundingBox& b = parts[i];
        const production::PlatePlace* pl = placeOf[i];
        ON_Xform spin = ON_Xform::IdentityTransformation;
        if (pl && pl->turned) spin.Rotation(kPi / 2, ON_3dVector::ZAxis, b.Center());
        ON_BoundingBox sb = b;
        if (pl && pl->turned) sb.Transform(spin);
        ON_3dPoint target;
        if (pl) {
            target = origin + ON_3dVector(pl->x, pl->y, 0);
            r.placed[i] = true;
            ++r.count;
            used += items[i].w * items[i].h;
        } else {
            target = origin + ON_3dVector(sideX, 0, 0);
            sideX += items[i].w + gap;
        }
        r.moves[i] = ON_Xform::TranslationTransformation(target - sb.m_min) * spin;
    }
    r.used = W * D > 0 ? used / (W * D) : 0;
    return r;
}

// ---------------------------------------------------------------- human reference

namespace {

// An ellipsoid: semi-axes a (along the frame's x), b (y), c (z) round `frame`'s origin.
std::unique_ptr<ON_Brep> ellipsoid(const ON_Plane& frame, double a, double b, double c)
{
    ON_Sphere sp(ON_3dPoint::Origin, 1);
    std::unique_ptr<ON_Brep> br(ON_BrepSphere(sp));
    if (!br) return nullptr;
    ON_NurbsSurface ns;
    if (!br->m_F[0].GetNurbForm(ns)) return br;
    ON_Xform s = ON_Xform::DiagonalTransformation(a, b, c), toFrame;
    toFrame.ChangeBasis(frame, ON_xy_plane);
    ns.Transform(toFrame * s);
    ON_Brep* nb = ON_Brep::New();
    ON_Surface* srf = new ON_NurbsSurface(ns);
    const bool made = nb->Create(srf);
    if (!made) delete srf;
    if (!made || !nb->IsValid()) {
        delete nb;
        br->Transform(toFrame * ON_Xform::DiagonalTransformation(std::cbrt(a * b * c)));
        return br;
    }
    return std::unique_ptr<ON_Brep>(nb);
}

// A rounded spindle from p to q, `r` across at its widest (an ellipsoid along the segment).
std::unique_ptr<ON_Brep> spindle(const ON_3dPoint& p, const ON_3dPoint& q, double r, double flat = 1)
{
    ON_3dVector d = q - p;
    const double L = d.Length();
    if (!(L > 1e-9)) return nullptr;
    if (flat == 1 && L > 2.2 * r) {
        // a limb or a finger bone: a capsule tapering a little towards its end (its round ends overlap the next one)
        ON_LineCurve line(p + d * (0.6 * r / L), q - d * (0.5 * r / L));
        auto pipe = makePipe(line, {{line.PointAtStart(), r}, {line.PointAtEnd(), 0.88 * r}}, PipeCap::Round, 1e-6 * L);
        if (pipe.brep) return std::move(pipe.brep);
    }
    ON_Plane f((p + q) * 0.5, d);
    // the frame's z along the segment; its x as level as it can be
    ON_3dVector x = ON_CrossProduct(ON_3dVector::ZAxis, d);
    if (!x.Unitize()) x = ON_3dVector::XAxis;
    ON_3dVector y = ON_CrossProduct(d / L, x);
    f = ON_Plane((p + q) * 0.5, x, y);
    return ellipsoid(f, r, r * flat, L / 2);
}

ON_Plane at(double x, double y, double z) { return ON_Plane(ON_3dPoint(x, y, z), ON_3dVector::XAxis, ON_3dVector::YAxis); }

void person(std::vector<std::unique_ptr<ON_Brep>>& out, bool seated)
{
    const double drop = seated ? 450 : 0;
    auto P = [](double x, double y, double z) { return ON_3dPoint(x, y, z); };
    out.push_back(ellipsoid(at(0, 0, 1630 - drop), 75, 95, 115));                 // head
    out.push_back(spindle(P(0, 0, 1440 - drop), P(0, 0, 1550 - drop), 55));       // neck
    out.push_back(ellipsoid(at(0, 0, 1250 - drop), 170, 110, 260));               // chest and belly
    out.push_back(ellipsoid(at(0, 0, 960 - drop), 165, 110, 120));                // hips
    for (double sx : {-1.0, 1.0}) {
        out.push_back(spindle(P(sx * 205, 0, 1450 - drop), P(sx * 230, 0, 1140 - drop), 45));  // upper arm
        out.push_back(spindle(P(sx * 230, 0, 1140 - drop), P(sx * 240, seated ? -120 : 0, 880 - drop), 38));  // forearm
        out.push_back(ellipsoid(at(sx * 242, seated ? -150 : 0, 800 - drop), 25, 45, 85));  // hand
        if (!seated) {
            out.push_back(spindle(P(sx * 95, 0, 930), P(sx * 95, 0, 480), 78));   // thigh
            out.push_back(spindle(P(sx * 95, 0, 480), P(sx * 95, 0, 70), 56));    // shin
        } else {
            out.push_back(spindle(P(sx * 95, 0, 470), P(sx * 95, -450, 470), 78));  // thigh, level
            out.push_back(spindle(P(sx * 95, -450, 470), P(sx * 95, -450, 70), 56));  // shin
        }
        const double fy = seated ? -450 - 50 : -50;
        out.push_back(ellipsoid(at(sx * 95, fy, 40), 50, 125, 40));  // foot
    }
}

}  // namespace

const std::vector<std::string>& humanParts()
{
    static const std::vector<std::string> n = {"Hand", "Finger", "Wrist", "Ear", "Bust", "Person", "Seated", "Child"};
    return n;
}

std::vector<std::unique_ptr<ON_Brep>> humanReference(const std::string& part, double size, const ON_Plane& plane, double mmToModel, double* overall)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    std::string which;
    for (const auto& n : humanParts())
        if (lowered(n) == lowered(part)) which = n;
    if (which.empty()) return out;
    auto P = [](double x, double y, double z) { return ON_3dPoint(x, y, z); };
    double standard = 0;
    if (which == "Hand" || which == "Finger") {
        // the wrist at the origin, the fingers along +y, the palm facing -z
        struct F {
            double x, y, k, r;
        };
        const double ph[3] = {45, 27, 20};
        std::vector<F> fingers = which == "Hand" ? std::vector<F>{{-27, 95, 0.93, 8.6}, {-9, 98, 1.0, 9.0}, {9, 96, 0.96, 8.7}, {26, 90, 0.78, 7.6}}
                                                 : std::vector<F>{{0, 0, 0.96, 8.3}};  // a ring finger 16.6 mm at its widest: a US 7 ring (17.3) slips over it
        if (which == "Hand") out.push_back(ellipsoid(at(0, 50, 0), 44, 52, 15));
        for (const F& f : fingers) {
            double y = f.y, r = f.r;
            for (int k = 0; k < 3; ++k) {
                const double L = ph[k] * f.k;
                out.push_back(spindle(P(f.x, y - (k == 0 ? 4 : 2), 0), P(f.x, y + L + 2, 0), r));
                y += L, r *= 0.88;
            }
        }
        if (which == "Hand") {
            const ON_3dVector d(0.62, 0.78, -0.1);
            ON_3dPoint p = P(30, 28, -4);
            double r = 11;
            for (double L : {44.0, 32.0, 26.0}) {
                out.push_back(spindle(p, p + d * L, r));
                p = p + d * L, r *= 0.88;
            }
        }
        standard = which == "Hand" ? 185 : 92 * 0.96 + 0;
    } else if (which == "Wrist") {
        out.push_back(spindle(P(0, -100, 0), P(0, 160, 0), 31, 0.72));  // forearm and wrist, 165 mm round at the wrist
        standard = 260;
    } else if (which == "Ear") {
        out.push_back(ellipsoid(at(0, 0, 0), 8, 18, 31));     // the outer ear, upright
        out.push_back(ellipsoid(at(-1, 2, -30), 5, 8, 9));    // the lobe
        out.push_back(ellipsoid(at(-6, -6, 4), 4, 7, 12));    // the bowl's rim
        standard = 62;
    } else if (which == "Bust") {
        out.push_back(ellipsoid(at(0, 0, 230), 75, 95, 115));       // head
        out.push_back(spindle(P(0, 0, 10), P(0, 0, 150), 56));     // neck
        out.push_back(ellipsoid(at(0, 0, -40), 205, 100, 75));     // shoulders
        out.push_back(ellipsoid(at(0, 8, -230), 165, 105, 200));   // chest
        standard = 230 + 115 + 430;
    } else {
        person(out, which == "Seated");
        standard = which == "Seated" ? 1300 : 1750;
        if (which == "Child") standard = 1750;
    }
    out.erase(std::remove(out.begin(), out.end(), nullptr), out.end());
    const double target = size > 0 ? size : (which == "Child" ? 1100 : standard);
    const double k = target / std::max(1.0, standard) * mmToModel;
    ON_Xform toPlane;
    toPlane.ChangeBasis(plane, ON_xy_plane);
    const ON_Xform x = toPlane * ON_Xform::DiagonalTransformation(k);
    for (auto& b : out) b->Transform(x);
    if (overall) *overall = target;
    return out;
}

}  // namespace dn::maketools
