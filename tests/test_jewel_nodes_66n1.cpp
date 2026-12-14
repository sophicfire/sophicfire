// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-1 (docs/commands/batch66_jewelry_language.md, "66N" items 1-7 and 14): the jewelry and placing nodes. The
// library's groups and sub-groups, place.along's modes, points on outlines, prongs, bezels, galleries, baskets, grooves,
// holes, rope, beads, chain and flow onto - each at a jewelry scale and at an architecture (or sculpture) scale with only
// the scale changed - and the nodes packaged as card 71F's tools (examples/node_tools_66n/*.sftool), run as commands.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <unistd.h>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/Jewelry.h"
#include "core/JewelNodes.h"
#include "core/Measure.h"
#include "core/NodeTools.h"
#include "core/ScaleTools.h"
#include "core/Scales.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/ModelRefs.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeGraph.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

namespace fs = std::filesystem;
namespace jw = dn::jewelnodes;
namespace st = dn::scaletools;
namespace sc = dn::scales;
namespace nt = dn::nodetools;
using dn::nodes::Value;

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::shared_ptr<const ON_Geometry> G(ON_Geometry* g) { return std::shared_ptr<const ON_Geometry>(g); }

std::unique_ptr<ON_Brep> boxB(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

ON_PolylineCurve* rect(double x0, double y0, double x1, double y1, double z = 0)
{
    ON_Polyline pl;
    pl.Append(P(x0, y0, z)), pl.Append(P(x1, y0, z)), pl.Append(P(x1, y1, z)), pl.Append(P(x0, y1, z)), pl.Append(P(x0, y0, z));
    return new ON_PolylineCurve(pl);
}

// A graph and what it computed.
struct Run {
    dn::Document doc;
    dn::nodes::Graph g;
    explicit Run(ON::LengthUnitSystem u = ON::LengthUnitSystem::Millimeters) { doc.setUnits(u); }
    dn::nodes::NodeId add(const char* kind) { return g.add(kind); }
    void set(dn::nodes::NodeId n, const char* port, dn::nodes::Data d) { g.setValue(n, port, std::move(d)); }
    void go()
    {
        dn::nodes::EvalContext ec;
        ec.model = &doc;
        dn::nodes::Evaluator ev(g);
        ev.runAll(ec);
    }
    const dn::nodes::NodeState* state(dn::nodes::NodeId n) const { return g.state(n); }
    std::string error(dn::nodes::NodeId n) const
    {
        const auto* s = g.state(n);
        return s ? s->error : "no state";
    }
    const dn::nodes::Data& out(dn::nodes::NodeId n, size_t i) const
    {
        static const dn::nodes::Data none;
        const auto* s = g.state(n);
        return s && i < s->outputs.size() ? s->outputs[i] : none;
    }
    std::vector<std::shared_ptr<const ON_Geometry>> geo(dn::nodes::NodeId n, size_t i) const
    {
        std::vector<std::shared_ptr<const ON_Geometry>> v;
        for (const Value& x : out(n, i))
            if (auto p = std::get_if<Value::Geometry>(&x.v)) v.push_back(*p);
        return v;
    }
};

bool allSolids(const std::vector<std::shared_ptr<const ON_Geometry>>& gs)
{
    if (gs.empty()) return false;
    for (const auto& g : gs) {
        const auto* b = ON_Brep::Cast(g.get());
        if (!b || !b->IsSolid()) return false;
    }
    return true;
}

ON_BoundingBox boxOfAll(const std::vector<std::shared_ptr<const ON_Geometry>>& gs)
{
    ON_BoundingBox box;
    for (const auto& g : gs) {
        ON_BoundingBox b;
        if (g && g->GetTightBoundingBox(b)) box.Union(b);
    }
    return box;
}

double volumeOf(const std::vector<std::shared_ptr<const ON_Geometry>>& gs)
{
    double v = 0;
    for (const auto& g : gs)
        if (const auto* b = ON_Brep::Cast(g.get())) v += std::abs(dn::brepVolume(*b).value);
    return v;
}

ON_3dPoint pointAt(const dn::nodes::Data& d, size_t i)
{
    if (i >= d.size()) return ON_3dPoint::UnsetPoint;
    if (auto p = std::get_if<ON_3dPoint>(&d[i].v)) return *p;
    return ON_3dPoint::UnsetPoint;
}

double numAt(const dn::nodes::Data& d, size_t i)
{
    if (i >= d.size()) return ON_UNSET_VALUE;
    if (auto p = std::get_if<double>(&d[i].v)) return *p;
    if (auto p = std::get_if<long long>(&d[i].v)) return double(*p);
    return ON_UNSET_VALUE;
}

// A 6.5 mm round gem standing at the origin.
std::shared_ptr<const ON_Geometry> gem65()
{
    return G(dn::gemBrep(dn::standardGem(dn::GemCut::Round, 6.5), ON_xy_plane).release());
}

}  // namespace

// ---------------------------------------------------------------- item 1: the library's groups

TEST(jewel66n1_groups_and_scale_inputs)
{
    using dn::nodes::findKind;
    const std::map<std::string, std::pair<std::string, std::string>> want = {
        {"hold.prongs", {"Jewelry", "Stone Settings"}},  {"hold.bezel", {"Jewelry", "Stone Settings"}},
        {"hold.gallery", {"Jewelry", "Stone Settings"}}, {"hold.basket", {"Jewelry", "Stone Settings"}},
        {"cut.groove", {"Jewelry", "Seats and Grooves"}}, {"cut.hole", {"Jewelry", "Seats and Grooves"}},
        {"rope", {"Jewelry", "Line Parts"}},             {"beads.along", {"Jewelry", "Line Parts"}},
        {"chain", {"Jewelry", "Line Parts"}},            {"outline.points", {"Placing", "Place Pieces"}},
        {"wrap.onto", {"Placing", "Flow and Wrap"}},     {"place.along", {"Placing", "Place Pieces"}},
        {"pack", {"Placing", "Place Pieces"}},           {"hold", {"Placing", "Hold and Cut"}},
        {"cut.for", {"Placing", "Hold and Cut"}},        {"ornament", {"Placing", "Ornament and Surface"}},
        {"scale.keep", {"Placing", "Size and Balance"}}, {"jewelry.piece", {"Jewelry", "Whole Pieces"}},
        {"jewelry.gem", {"Jewelry", "Gem Tools"}},       {"jewelry.prongs", {"Jewelry", "Stone Settings"}},
        {"jewelry.gem_cutter", {"Jewelry", "Seats and Grooves"}}, {"jewelry.metal_weight", {"Jewelry", "Weights and Reports"}},
    };
    for (const auto& [key, cg] : want) {
        const auto* k = findKind(key);
        CHECK(k && k->category == cg.first && k->group == cg.second);
        if (k && (k->category != cg.first || k->group != cg.second)) std::printf("  %s: %s / %s\n", key.c_str(), k->category.c_str(), k->group.c_str());
    }
    // Every kind in the two categories has a sub-group; both categories are in the library's list.
    int jewelry = 0, placing = 0;
    for (const auto& k : dn::nodes::nodeKinds()) {
        if (k.category != "Jewelry" && k.category != "Placing") continue;
        (k.category == "Jewelry" ? jewelry : placing)++;
        CHECK(!k.group.empty());
        if (k.group.empty()) std::printf("  no group: %s\n", k.key.c_str());
    }
    CHECK(jewelry >= 21 && placing >= 15);
    const auto& cats = dn::nodes::basicCategories();
    CHECK(std::find(cats.begin(), cats.end(), "Jewelry") != cats.end() && std::find(cats.begin(), cats.end(), "Placing") != cats.end());
    // Every 66S tool's node has a Scale input with the four scales to pick from; the new nodes that take defaults too.
    for (const char* key : {"place.along", "pack", "hold", "cut.for", "scale.keep", "balance", "scale.to", "ornament", "relief", "lattice", "text_on",
                            "dome", "hinge", "hold.prongs", "hold.bezel", "hold.gallery", "hold.basket", "cut.groove", "cut.hole", "rope",
                            "beads.along", "chain"}) {
        const auto* k = findKind(key);
        const auto* p = k ? k->input("Scale") : nullptr;
        CHECK(p && p->hasChoices());
        if (p && p->choices) CHECK(p->choices().size() == 5);
    }
    // place.along's Mode: one dropdown of every mode (not a dozen nodes).
    const auto* pa = findKind("place.along");
    const auto* mode = pa ? pa->input("Mode") : nullptr;
    CHECK(mode && mode->choices);
    if (mode && mode->choices) {
        std::set<std::string> got;
        for (const auto& c : mode->choices()) got.insert(c.first);
        for (const char* m : {"Auto", "Fixed", "Gradient", "Specified", "Between", "Crossings", "Anchors", "Rectangle", "Staggered", "Range", "Carats"})
            CHECK(got.count(m) == 1);
    }
}

// ---------------------------------------------------------------- item 4: points on outlines

TEST(jewel66n1_outline_points)
{
    const ON_ArcCurve circle(ON_Circle(ON_xy_plane, 5));
    auto pts = [](const ON_Curve& c, jw::PointRule rule, int count = 6, double angle = 0, std::vector<double> at = {}, double inset = 0) {
        jw::OutlinePointSettings s;
        s.rule = rule, s.count = count, s.angle = angle, s.at = std::move(at), s.inset = inset;
        std::vector<ON_3dPoint> v;
        for (const auto& p : jw::outlinePoints(c, s)) v.push_back(p.p);
        return v;
    };
    auto near = [](const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-3) { return a.DistanceTo(b) < tol; };
    // Six: every 60 degrees from the top, clockwise.
    auto six = pts(circle, jw::PointRule::Six);
    CHECK(six.size() == 6);
    if (six.size() == 6) {
        CHECK(near(six[0], P(0, 5)));
        CHECK(near(six[1], P(5 * std::sin(ON_PI / 3), 5 * std::cos(ON_PI / 3))));
        for (const auto& p : six) CHECK(std::abs(p.DistanceTo(ON_3dPoint::Origin) - 5) < 1e-6);
    }
    // Cross: top, right, bottom, left.
    auto cross = pts(circle, jw::PointRule::Cross);
    CHECK(cross.size() == 4 && near(cross[0], P(0, 5)) && near(cross[1], P(5, 0)) && near(cross[2], P(0, -5)) && near(cross[3], P(-5, 0)));
    // Diagonal on a rectangle: exactly its corners.
    std::unique_ptr<ON_Curve> r(rect(-5, -3, 5, 3));
    auto diag = pts(*r, jw::PointRule::Diagonal);
    CHECK(diag.size() == 4);
    if (diag.size() == 4) CHECK(near(diag[0], P(5, 3), 1e-9) && near(diag[1], P(5, -3), 1e-9) && near(diag[2], P(-5, -3), 1e-9) && near(diag[3], P(-5, 3), 1e-9));
    // Symmetric on an oval: mirrored left and right about the up axis.
    const ON_Ellipse el(ON_xy_plane, 6, 4);
    ON_NurbsCurve oval;
    el.GetNurbForm(oval);
    for (int n : {4, 5}) {
        auto sym = pts(oval, jw::PointRule::Symmetric, n);
        CHECK(int(sym.size()) == n);
        for (const auto& p : sym) {
            bool mirrored = false;
            for (const auto& q : sym) mirrored = mirrored || near(q, P(-p.x, p.y), 1e-3);
            CHECK(mirrored);
        }
    }
    // Count: evenly by length (the outline divided in equal arcs).
    auto five = pts(oval, jw::PointRule::Count, 5);
    CHECK(five.size() == 5);
    if (five.size() == 5) {
        std::vector<double> ts;
        for (const auto& p : five) ts.push_back(dn::closestParameter(oval, p));
        std::sort(ts.begin(), ts.end());
        const double total = dn::arcLength(oval, oval.Domain().Min(), oval.Domain().Max());
        for (size_t i = 0; i + 1 < ts.size(); ++i) CHECK(std::abs(dn::arcLength(oval, ts[i], ts[i + 1]) - total / 5) < 0.01 * total);
    }
    // Free: at angles; Inset moves them in.
    auto free = pts(circle, jw::PointRule::Free, 0, 0, {0, 90}, 1);
    CHECK(free.size() == 2 && near(free[0], P(0, 4)) && near(free[1], P(4, 0)));
    // Turned by Angle.
    auto turned = pts(circle, jw::PointRule::Cross, 4, 45);
    CHECK(turned.size() == 4 && near(turned[0], P(5 * std::sqrt(0.5), 5 * std::sqrt(0.5))));
    // An open curve is refused.
    const ON_LineCurve line(P(0, 0), P(10, 0));
    jw::OutlinePointSettings s;
    std::string why;
    CHECK(jw::outlinePoints(line, s, nullptr, &why).empty() && why.find("closed") != std::string::npos);
    // The node: points, tangents, outward normals and the plane; a curve standing up (a facade panel's outline) works too.
    Run run;
    const auto n = run.add("outline.points");
    run.set(n, "Outline", {Value::geometry(G(rect(0, 0, 1500, 1500)))});
    run.set(n, "Rule", {Value::text("Diagonal")});
    run.set(n, "Inset", {Value::number(60)});
    run.go();
    CHECK(run.error(n).empty() && run.out(n, 0).size() == 4 && run.out(n, 2).size() == 4 && run.out(n, 3).size() == 1);
    CHECK(near(pointAt(run.out(n, 0), 0), P(1500 - 60 * std::sqrt(0.5), 1500 - 60 * std::sqrt(0.5))));
}

// ---------------------------------------------------------------- item 2: place.along's modes

TEST(jewel66n1_place_along_modes)
{
    auto place = [](Run& run, const char* mode, std::vector<std::shared_ptr<const ON_Geometry>> curves, const std::map<std::string, dn::nodes::Data>& more,
                    const char* scale = "Jewelry") {
        const auto n = run.add("place.along");
        std::vector<Value> cv;
        for (auto& c : curves) cv.push_back(Value::geometry(c));
        run.set(n, "Curves", cv);
        run.set(n, "Mode", {Value::text(mode)});
        run.set(n, "Scale", {Value::text(scale)});
        for (const auto& [k, v] : more) run.set(n, k.c_str(), v);
        run.go();
        return n;
    };
    const auto ring = G(new ON_ArcCurve(ON_Circle(ON_xy_plane, 9)));
    // Fixed: as GemsOnCurve (the same count as before for the default).
    {
        Run run;
        const auto a = place(run, "Fixed", {ring}, {{"Size", {Value::number(1.5)}}});
        const auto b = place(run, "Auto", {ring}, {{"Size", {Value::number(1.5)}}});
        CHECK(run.error(a).empty() && run.out(a, 2).size() == run.out(b, 2).size() && run.out(a, 2).size() == size_t(2 * ON_PI * 9 / 1.7));
    }
    // Gradient: large at the middle (half way round), small at the ends, symmetric.
    {
        Run run;
        const auto line = G(new ON_LineCurve(P(0, 0), P(40, 0)));
        const auto n = place(run, "Gradient", {line}, {{"Size", {Value::number(3)}}, {"SizeTo", {Value::number(1)}}});
        const auto& sz = run.out(n, 2);
        CHECK(run.error(n).empty() && sz.size() >= 12);
        if (sz.size() >= 12) {
            const size_t m = sz.size();
            CHECK(numAt(sz, m / 2) > 2.6 && numAt(sz, 0) < 1.6 && std::abs(numAt(sz, 0) - numAt(sz, m - 1)) < 1e-6);
            CHECK(std::abs(numAt(sz, 1) - numAt(sz, m - 2)) < 1e-6);
        }
    }
    // Specified: at shares along, sizes graded over the list.
    {
        Run run;
        const auto line = G(new ON_LineCurve(P(0, 0), P(40, 0)));
        const auto n = place(run, "Specified", {line}, {{"Positions", {Value::number(0.1), Value::number(0.5), Value::number(0.9)}}, {"Size", {Value::number(2)}}, {"SizeTo", {Value::number(4)}}});
        const auto& fr = run.out(n, 1);
        CHECK(run.error(n).empty() && fr.size() == 3 && std::abs(numAt(run.out(n, 2), 2) - 4) < 1e-9);
        if (fr.size() == 3) CHECK(std::abs(std::get<ON_Plane>(fr[1].v).origin.x - 20) < 0.2);
    }
    // Range: only between the two shares.
    {
        Run run;
        const auto line = G(new ON_LineCurve(P(0, 0), P(40, 0)));
        const auto n = place(run, "Range", {line}, {{"Positions", {Value::number(0.25), Value::number(0.75)}}, {"Size", {Value::number(1.5)}}});
        const auto& fr = run.out(n, 1);
        CHECK(run.error(n).empty() && fr.size() >= 8);
        for (const auto& f : fr) {
            const double x = std::get<ON_Plane>(f.v).origin.x;
            CHECK(x > 10 - 1e-6 && x < 30 + 1e-6);
        }
    }
    // Between two curves: each piece fills the room less a gap each side; wider room, bigger pieces.
    {
        Run run;
        const auto a = G(new ON_LineCurve(P(0, 0), P(40, 0)));
        const auto b = G(new ON_LineCurve(P(0, 2), P(40, 4)));
        const auto n = place(run, "Between", {a}, {{"Second Curve", {Value::geometry(b)}}, {"Gap", {Value::number(0.2)}}});
        const auto& sz = run.out(n, 2);
        CHECK(run.error(n).empty() && sz.size() >= 8);
        if (sz.size() >= 8) {
            CHECK(numAt(sz, 0) > 1.5 && numAt(sz, 0) < 2.0 && numAt(sz, sz.size() - 1) > 3.0 && numAt(sz, sz.size() - 1) < 3.7);
            for (size_t i = 1; i < sz.size(); ++i) CHECK(numAt(sz, i) >= numAt(sz, i - 1) - 1e-9);
        }
        if (run.error(n).size()) std::printf("  between: %s\n", run.error(n).c_str());
    }
    // Anchors: one piece on each point (no curve needed).
    {
        Run run;
        const auto n = run.add("place.along");
        run.set(n, "Mode", {Value::text("Anchors")});
        run.set(n, "Anchors", {Value::point(P(0, 0)), Value::point(P(5, 0)), Value::point(P(9, 3))});
        run.set(n, "Scale", {Value::text("Jewelry")});
        run.go();
        CHECK(run.error(n).empty() && run.out(n, 1).size() == 3);
    }
    // Rectangle and Staggered: rows filling a closed curve, each piece inside it.
    {
        Run run;
        const auto r = G(rect(0, 0, 12, 7));
        const auto a = place(run, "Rectangle", {r}, {{"Size", {Value::number(1.5)}}, {"Gap", {Value::number(0.5)}}});
        const auto b = place(run, "Staggered", {r}, {{"Size", {Value::number(1.5)}}, {"Gap", {Value::number(0.5)}}});
        CHECK(run.error(a).empty() && run.out(a, 1).size() == 6 * 3);  // 12 -> 6 columns, 7 -> 3 rows at pitch 2
        CHECK(run.error(b).empty() && run.out(b, 1).size() > run.out(a, 1).size());
        for (const auto& f : run.out(b, 1)) {
            const ON_3dPoint o = std::get<ON_Plane>(f.v).origin;
            CHECK(o.x >= 0.75 - 1e-9 && o.x <= 11.25 + 1e-9 && o.y >= 0.75 - 1e-9 && o.y <= 6.25 + 1e-9);
        }
    }
    // Crossings: on the points where curves cross (a gridshell's nodes).
    {
        Run run;
        const auto n = place(run, "Crossings", {G(new ON_LineCurve(P(0, 5), P(10, 5))), G(new ON_LineCurve(P(5, 0), P(5, 10)))}, {});
        CHECK(run.error(n).empty() && run.out(n, 1).size() == 1);
    }
    // Carats: a 1 ct round brilliant is about 6.4 mm across.
    {
        Run run;
        const auto n = place(run, "Carats", {ring}, {{"Carats", {Value::number(1.0)}}});
        CHECK(run.error(n).empty() && run.out(n, 2).size() > 4);
        CHECK(std::abs(numAt(run.out(n, 2), 0) - 6.45) < 0.25);
        CHECK(std::abs(jw::gemWidthForCarats(dn::standardGem(dn::GemCut::Round, 1), 0.1) - 3.0) < 0.15);
    }
    // The same modes at the Architecture scale, in a model in metres: discs on a facade, their sizes the scale's.
    {
        Run run(ON::LengthUnitSystem::Meters);
        const auto facade = G(rect(0, 0, 12, 6));
        const auto n = place(run, "Staggered", {facade}, {}, "Architecture");
        CHECK(run.error(n).empty() && run.out(n, 2).size() > 40);
        CHECK(std::abs(numAt(run.out(n, 2), 0) - 0.9) < 1e-9);
        const auto g = place(run, "Gradient", {G(new ON_LineCurve(P(0, 0), P(30, 0)))}, {}, "Architecture");
        CHECK(run.error(g).empty() && run.out(g, 2).size() > 20);
    }
}

// ---------------------------------------------------------------- items 3 and 5: holding pieces

TEST(jewel66n1_prongs_jewelry_and_architecture)
{
    // Jewelry: a 6.5 mm gem; Outline Points (six) into Prongs on Pieces.
    {
        Run run;
        const auto gem = gem65();
        const auto circle = G(new ON_ArcCurve(ON_Circle(ON_xy_plane, 3.25)));
        const auto op = run.add("outline.points");
        run.set(op, "Outline", {Value::geometry(circle)});
        const auto pr = run.add("hold.prongs");
        run.set(pr, "Placed", {Value::geometry(gem)});
        run.g.connect(op, "Points", pr, "Points");
        run.set(pr, "Scale", {Value::text("Jewelry")});
        run.go();
        CHECK(run.error(pr).empty() && run.out(pr, 0).size() == 6 && allSolids(run.geo(pr, 0)));
        // Every prong stands by the girdle, 0.7 mm across.
        for (const auto& g : run.geo(pr, 0)) {
            ON_BoundingBox b;
            g->GetTightBoundingBox(b);
            const double r = std::hypot(b.Center().x, b.Center().y);
            // Card 66E-2: a claw bends in over the crown, so its box reaches in past the girdle.
            CHECK(r > 3.25 - 0.45 && r < 3.25 + 0.7);
            CHECK(std::min(b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y) < 0.7 * 2.2);  // a turned surface's box is its control net's
        }
        // Round the gem without points: batch 18's four, where batch 18 puts them, each bent in over the crown (card 66E-2).
        Run r2;
        const auto p2 = r2.add("hold.prongs");
        r2.set(p2, "Placed", {Value::geometry(gem)});
        r2.go();
        st::HoldSettings hs;
        hs.diameter = 0.7;
        const auto ref = st::hold({st::shapeOfGem(*dn::gemOf(*gem))}, hs);
        CHECK(r2.error(p2).empty() && r2.out(p2, 0).size() == ref.size() && ref.size() == 4);
        if (r2.out(p2, 0).size() == 4)
            for (size_t i = 0; i < 4; ++i) {
                ON_BoundingBox a, b;
                r2.geo(p2, 0)[i]->GetTightBoundingBox(a);
                ref[i]->GetTightBoundingBox(b);
                CHECK(std::abs(a.m_min.z - b.m_min.z) < 0.4);  // the same foot
                CHECK(std::hypot(a.Center().x, a.Center().y) < std::hypot(b.Center().x, b.Center().y));  // leaning in
            }
        // Every prong type makes solids.
        for (const auto& t : jw::prongTypeNames()) {
            Run r3;
            const auto p3 = r3.add("hold.prongs");
            r3.set(p3, "Placed", {Value::geometry(gem)});
            r3.set(p3, "Type", {Value::text(t)});
            r3.go();
            CHECK(r3.error(p3).empty() && allSolids(r3.geo(p3, 0)));
            if (!r3.error(p3).empty()) std::printf("  prongs %s: %s\n", t.c_str(), r3.error(p3).c_str());
        }
    }
    // Architecture: a 1.5 m glass pane 20 mm thick, point fixings (Button) at its corners inset 100 mm: only the scale
    // changed (and the type), the same two nodes.
    {
        Run run(ON::LengthUnitSystem::Meters);
        const auto pane = G(boxB(0, 0, 0, 1.5, 1.5, 0.02).release());
        const auto op = run.add("outline.points");
        run.set(op, "Outline", {Value::geometry(G(rect(0, 0, 1.5, 1.5, 0.02)))});
        run.set(op, "Rule", {Value::text("Diagonal")});
        run.set(op, "Inset", {Value::number(0.1)});
        const auto pr = run.add("hold.prongs");
        run.set(pr, "Placed", {Value::geometry(pane)});
        run.g.connect(op, "Points", pr, "Points");
        run.set(pr, "Type", {Value::text("Button")});
        run.set(pr, "Scale", {Value::text("Architecture")});
        run.go();
        const auto parts = run.geo(pr, 0);
        CHECK(run.error(pr).empty() && parts.size() == 8 && allSolids(parts));
        // The discs: 2.6 x the scale's 60 mm across, on the glass's face; the arms 60 mm, reaching back 240 mm.
        int discs = 0;
        for (const auto& g : parts) {
            const ON_BoundingBox b = g->BoundingBox();
            const double w = b.m_max.x - b.m_min.x;
            if (std::abs(w - 0.156) < 1e-3) {
                ++discs;
                CHECK(std::abs(b.m_min.z - 0.02) < 1e-6);
            } else {
                CHECK(std::abs(w - 0.06) < 1e-3 && b.m_min.z < -0.2);
            }
        }
        CHECK(discs == 4);
    }
}

TEST(jewel66n1_bezel_gallery_basket_each_scale)
{
    for (const char* scale : {"Jewelry", "Architecture"}) {
        const bool arch = std::string(scale) == "Architecture";
        const double k = arch ? 1 : 1;  // the model's unit: mm for Jewelry, m for Architecture
        Run run(arch ? ON::LengthUnitSystem::Meters : ON::LengthUnitSystem::Millimeters);
        // A piece: a gem at Jewelry; a 6 m disc-shaped skylight at Architecture.
        std::shared_ptr<const ON_Geometry> piece;
        if (arch) {
            ON_Cylinder cyl(ON_Circle(ON_xy_plane, 3.0 * k), 0.4);
            piece = G(ON_BrepCylinder(cyl, true, true));
        } else {
            piece = gem65();
        }
        for (const auto& t : jw::bezelKindNames()) {
            if (t == "Sweep") continue;
            const auto n = run.add("hold.bezel");
            run.set(n, "Placed", {Value::geometry(piece)});
            run.set(n, "Type", {Value::text(t)});
            run.set(n, "Scale", {Value::text(scale)});
            run.go();
            CHECK(run.error(n).empty() && allSolids(run.geo(n, 0)));
            if (!run.error(n).empty()) std::printf("  bezel %s %s: %s\n", scale, t.c_str(), run.error(n).c_str());
            if (t == "Double") CHECK(run.out(n, 0).size() == 2);
        }
        // Sweep along a free outline (a pear-like closed curve): one wall following it.
        {
            ON_3dPoint pts[] = {P(0, -4 * k), P(3 * k, -1 * k), P(2 * k, 3 * k), P(0, 5 * k), P(-2 * k, 3 * k), P(-3 * k, -1 * k), P(0, -4 * k)};
            ON_NurbsCurve* c = ON_NurbsCurve::New();
            ON_3dPointArray arr;
            for (const auto& p : pts) arr.Append(p);
            c->CreateClampedUniformNurbs(3, 4, arr.Count(), arr.Array());
            c->MakePeriodicUniformKnotVector();
            std::unique_ptr<ON_Curve> pear(c);
            ON_NurbsCurve closedPear;
            const ON_3dPoint cpts[] = {P(0, -4 * k), P(3 * k, -1 * k), P(2 * k, 3 * k), P(0, 5 * k), P(-2 * k, 3 * k), P(-3 * k, -1 * k)};
            closedPear.CreatePeriodicUniformNurbs(3, 4, 6, cpts);
            const auto n = run.add("hold.bezel");
            run.set(n, "Outline", {Value::geometry(G(closedPear.Duplicate()))});
            run.set(n, "Type", {Value::text("Sweep")});
            run.set(n, "Scale", {Value::text(scale)});
            run.go();
            CHECK(run.error(n).empty() && allSolids(run.geo(n, 0)) && run.out(n, 0).size() == 1);
            if (!run.error(n).empty()) std::printf("  sweep %s: %s\n", scale, run.error(n).c_str());
        }
        for (const auto& t : jw::galleryKindNames()) {
            const auto n = run.add("hold.gallery");
            run.set(n, "Placed", {Value::geometry(piece)});
            run.set(n, "Type", {Value::text(t)});
            run.set(n, "Scale", {Value::text(scale)});
            if (t == "Net" && arch) run.set(n, "Opening Size", {Value::number(0.8)});
            run.go();
            CHECK(run.error(n).empty() && allSolids(run.geo(n, 0)));
            if (!run.error(n).empty()) std::printf("  gallery %s %s: %s\n", scale, t.c_str(), run.error(n).c_str());
            // Everything is under the piece.
            const ON_BoundingBox b = boxOfAll(run.geo(n, 0));
            CHECK(b.m_max.z <= (arch ? piece->BoundingBox().m_min.z : 0.0) + 1e-6);
            if (t == "Posts") CHECK(run.out(n, 0).size() == 2 + 8);
            if (t == "Cross") CHECK(run.out(n, 0).size() == 2 + 8 * 3);
            if (t == "Arches") CHECK(run.out(n, 0).size() == 2 + 8 * 2);
        }
        for (const auto& t : jw::basketKindNames()) {
            const auto n = run.add("hold.basket");
            run.set(n, "Placed", {Value::geometry(piece)});
            run.set(n, "Type", {Value::text(t)});
            run.set(n, "Scale", {Value::text(scale)});
            run.go();
            // Four prongs with their tips, a foot ring and two rails.
            CHECK(run.error(n).empty() && allSolids(run.geo(n, 0)) && run.out(n, 0).size() == 4 * 2 + 3);
            if (!run.error(n).empty()) std::printf("  basket %s %s: %s\n", scale, t.c_str(), run.error(n).c_str());
        }
    }
    // The gallery's net with given cells (closed curves; a batch 47 tracery's cells wire in the same way).
    {
        Run run;
        std::vector<Value> cells;
        for (int i = 0; i < 6; ++i) {
            const double a = 2 * ON_PI * i / 6;
            cells.push_back(Value::geometry(G(new ON_ArcCurve(ON_Circle(ON_Plane(P(1.6 * std::cos(a), 1.6 * std::sin(a)), ON_3dVector::ZAxis), 0.7)))));
        }
        const auto n = run.add("hold.gallery");
        run.set(n, "Placed", {Value::geometry(gem65())});
        run.set(n, "Type", {Value::text("Net")});
        run.set(n, "Cell Curves", cells);
        run.go();
        CHECK(run.error(n).empty() && allSolids(run.geo(n, 0)) && run.out(n, 0).size() == 1);
        if (!run.error(n).empty()) std::printf("  net cells: %s\n", run.error(n).c_str());
    }
}

// ---------------------------------------------------------------- item 3: grooves and holes

TEST(jewel66n1_groove_and_holes)
{
    // Between two concentric circles (a channel round a band): the channel's volume is its width x depth x length.
    {
        Run run;
        const auto a = G(new ON_ArcCurve(ON_Circle(ON_xy_plane, 10)));
        const auto b = G(new ON_ArcCurve(ON_Circle(ON_xy_plane, 12)));
        std::map<std::string, double> vol;
        for (const auto& t : jw::grooveKindNames()) {
            const auto n = run.add("cut.groove");
            run.set(n, "Curve", {Value::geometry(a)});
            run.set(n, "Second Curve", {Value::geometry(b)});
            run.set(n, "Type", {Value::text(t)});
            run.set(n, "Depth", {Value::number(1.5)});
            run.set(n, "Scale", {Value::text("Jewelry")});
            run.go();
            CHECK(run.error(n).empty() && allSolids(run.geo(n, 0)));
            if (!run.error(n).empty()) std::printf("  groove %s: %s\n", t.c_str(), run.error(n).c_str());
            vol[t] = volumeOf(run.geo(n, 0));
            if (t == "Claw") CHECK(run.out(n, 0).size() > 20);
        }
        // Channel: 2 wide, 1.5 deep + 1 above, round the 11 mm middle circle.
        const double want = 2 * 2.5 * 2 * ON_PI * 11;
        CHECK(std::abs(vol["Channel"] - want) < 0.03 * want);
        CHECK(vol["BrightCut"] > vol["Channel"] && vol["Flow"] < vol["Channel"]);
    }
    // One curve and a Width, at the Architecture scale: a reveal along a facade line, its cutter standing on the scale's.
    {
        Run run(ON::LengthUnitSystem::Meters);
        const auto n = run.add("cut.groove");
        run.set(n, "Curve", {Value::geometry(G(new ON_LineCurve(P(0, 0), P(12, 0))))});
        run.set(n, "Width", {Value::number(0.03)});
        run.set(n, "Depth", {Value::number(0.02)});
        run.set(n, "Scale", {Value::text("Architecture")});
        run.go();
        CHECK(run.error(n).empty() && allSolids(run.geo(n, 0)));
        const ON_BoundingBox b = boxOfAll(run.geo(n, 0));
        CHECK(std::abs(b.m_max.y - b.m_min.y - 0.03) < 1e-6 && std::abs(b.m_min.z + 0.02) < 1e-6 && std::abs(b.m_max.z - 0.6) < 1e-6);
    }
    // Cut From: the groove taken from a plate (one solid, its volume less the channel's part inside it).
    {
        Run run;
        const auto plate = G(boxB(0, -5, -3, 30, 5, 0).release());
        const auto n = run.add("cut.groove");
        run.set(n, "Curve", {Value::geometry(G(new ON_LineCurve(P(2, 0), P(28, 0))))});
        run.set(n, "Width", {Value::number(1)});
        run.set(n, "Depth", {Value::number(1)});
        run.set(n, "Scale", {Value::text("Jewelry")});
        run.set(n, "Cut From", {Value::geometry(plate)});
        run.go();
        const auto cut = run.geo(n, 1);
        CHECK(run.error(n).empty() && cut.size() == 1 && allSolids(cut));
        if (cut.size() == 1) CHECK(std::abs(volumeOf(cut) - (900 - 26 * 1 * 1)) < 0.5);
    }
    // Holes: a gem's seat is GemCutter's; straight holes at points graded in size; a countersink.
    {
        Run run;
        const auto gem = gem65();
        const auto seat = run.add("cut.hole");
        run.set(seat, "Placed", {Value::geometry(gem)});
        run.set(seat, "Scale", {Value::text("Jewelry")});
        const auto straight = run.add("cut.hole");
        std::vector<Value> pts;
        for (int i = 0; i < 5; ++i) pts.push_back(Value::point(P(i * 5.0, 0)));
        run.set(straight, "Points", pts);
        run.set(straight, "Type", {Value::text("Straight")});
        run.set(straight, "Size", {Value::number(1)});
        run.set(straight, "SizeTo", {Value::number(2)});
        const auto taper = run.add("cut.hole");
        run.set(taper, "Points", {Value::point(P(0, 0))});
        run.set(taper, "Type", {Value::text("Taper")});
        run.set(taper, "Size", {Value::number(1)});
        run.go();
        CHECK(run.error(seat).empty() && run.out(seat, 0).size() == 1 && allSolids(run.geo(seat, 0)));
        dn::CutterSpec cs;
        const auto ref = dn::gemCutter(*dn::gemOf(*gem), cs);
        if (ref && run.out(seat, 0).size() == 1) CHECK(std::abs(volumeOf(run.geo(seat, 0)) - std::abs(dn::brepVolume(*ref).value)) < 1e-6);
        const auto hs = run.geo(straight, 0);
        CHECK(run.error(straight).empty() && hs.size() == 5 && allSolids(hs));
        if (hs.size() == 5) {
            const ON_BoundingBox b0 = hs[0]->BoundingBox(), b4 = hs[4]->BoundingBox();
            CHECK(std::abs(b0.m_max.x - b0.m_min.x - 1) < 1e-6 && std::abs(b4.m_max.x - b4.m_min.x - 2) < 1e-6);
        }
        CHECK(run.error(taper).empty() && allSolids(run.geo(taper, 0)));
        if (!run.error(taper).empty()) std::printf("  taper: %s\n", run.error(taper).c_str());
    }
}

// ---------------------------------------------------------------- item 7: rope, beads, chain

TEST(jewel66n1_rope_beads_chain_each_scale)
{
    for (const char* scale : {"Jewelry", "Architecture"}) {
        const bool arch = std::string(scale) == "Architecture";
        Run run(arch ? ON::LengthUnitSystem::Meters : ON::LengthUnitSystem::Millimeters);
        const double R = arch ? 6 : 9;  // a ring's 18 mm round; a 12 m round plaza edge
        const auto circle = G(new ON_ArcCurve(ON_Circle(ON_xy_plane, R)));
        const auto line = G(new ON_LineCurve(P(0, 0), P(arch ? 10 : 30, 0)));
        const double bead = sc::find(scale)->bead;
        for (const auto& t : jw::ropeKindNames()) {
            const auto n = run.add("rope");
            run.set(n, "Curve", {Value::geometry(t == "Graded" ? line : circle)});
            run.set(n, "Type", {Value::text(t)});
            run.set(n, "Scale", {Value::text(scale)});
            run.go();
            CHECK(run.error(n).empty() && allSolids(run.geo(n, 0)));
            if (!run.error(n).empty()) std::printf("  rope %s %s: %s\n", scale, t.c_str(), run.error(n).c_str());
            // As wide as the scale's size across (2 beads), on the ring.
            if (t == "Plain") {
                const ON_BoundingBox b = boxOfAll(run.geo(n, 0));
                CHECK(std::abs((b.m_max.z - b.m_min.z) - 2 * bead) < 0.05 * bead);
                CHECK(run.out(n, 0).size() == 3);
            }
            if (t == "Double") CHECK(run.out(n, 0).size() == 6);
        }
        for (const auto& t : jw::beadKindNames()) {
            const auto n = run.add("beads.along");
            run.set(n, "Curve", {Value::geometry(line)});
            run.set(n, "Type", {Value::text(t)});
            run.set(n, "Scale", {Value::text(scale)});
            run.set(n, "Wire", {Value::number(bead * 0.4)});
            run.go();
            CHECK(run.error(n).empty() && allSolids(run.geo(n, 0)) && run.out(n, 1).size() == 1);
            const auto& sz = run.out(n, 3);
            if (t == "Round") {
                CHECK(sz.size() > 5 && std::abs(numAt(sz, 0) - 3 * bead) < 1e-9);
            }
            if (t == "Graded" && sz.size() > 4) CHECK(numAt(sz, sz.size() / 2) > 1.5 * numAt(sz, 0));
        }
        for (const auto& t : jw::linkKindNames()) {
            const auto n = run.add("chain");
            run.set(n, "Curve", {Value::geometry(circle)});
            run.set(n, "Link", {Value::text(t)});
            run.set(n, "Scale", {Value::text(scale)});
            run.go();
            CHECK(run.error(n).empty() && allSolids(run.geo(n, 0)));
            if (!run.error(n).empty()) std::printf("  chain %s %s: %s\n", scale, t.c_str(), run.error(n).c_str());
            const long long links = (long long)numAt(run.out(n, 1), 0);
            CHECK(links == (long long)run.out(n, 0).size());
            if (t == "Cable") {
                CHECK(links % 2 == 0);
                // The pitch is a link's inside length (3.2 wires), evened out to close round.
                CHECK(std::abs(numAt(run.out(n, 2), 0) - 3.2 * 1.6 * bead) < 0.06 * 3.2 * 1.6 * bead);
            }
            if (t == "Figaro") CHECK(links % 4 == 0);
        }
    }
    // An open chain of a set total length: the links stop there.
    {
        Run run;
        const auto n = run.add("chain");
        run.set(n, "Curve", {Value::geometry(G(new ON_LineCurve(P(0, 0), P(100, 0))))});
        run.set(n, "Chain Length", {Value::number(40)});
        run.set(n, "Wire", {Value::number(1)});
        run.go();
        const ON_BoundingBox b = boxOfAll(run.geo(n, 0));
        CHECK(run.error(n).empty() && b.m_max.x <= 40 + 1e-6 && b.m_max.x > 36);
    }
    // A faceted bead: planar facets, closed.
    {
        auto b = jw::facetedBead(ON_xy_plane, 4, 12);
        CHECK(b && b->IsSolid() && b->m_F.Count() == 12 * 2 + 12 * 6);
    }
}

// ---------------------------------------------------------------- item 6: flow onto

TEST(jewel66n1_flow_onto)
{
    // A straight design: a strip of ten blocks, 50 x 4 x 1, along x.
    auto design = [](double unit) {
        std::vector<Value> v;
        for (int i = 0; i < 10; ++i) v.push_back(Value::geometry(G(boxB(i * 5 * unit, -2 * unit, 0, (i * 5 + 3) * unit, 2 * unit, unit).release())));
        return v;
    };
    // Onto a ring of 17.35 mm inside: out to 17.35 + 2 mm, 4 mm along the finger (y).
    {
        Run run;
        const auto n = run.add("wrap.onto");
        run.set(n, "Design", design(1));
        run.set(n, "Onto", {Value::text("Ring")});
        run.set(n, "Diameter", {Value::number(17.35)});
        run.go();
        CHECK(run.error(n).empty() && run.out(n, 0).size() == 10 && allSolids(run.geo(n, 0)));
        const ON_BoundingBox b = boxOfAll(run.geo(n, 0));
        CHECK(std::abs(b.m_max.y - b.m_min.y - 4) < 0.01 && b.m_max.z < 17.35 / 2 + 1 + 0.01 && b.m_max.z > 17.35 / 2 + 0.9);
        CHECK(std::abs(numAt(run.out(n, 1), 0) - 1) < 1e-9);
    }
    // Repeat 0: as many copies as fit round a bangle at the design's own length; Grade thins the back.
    {
        Run run;
        const auto n = run.add("wrap.onto");
        run.set(n, "Design", design(1));
        run.set(n, "Onto", {Value::text("Bangle")});
        run.set(n, "Diameter", {Value::number(60)});
        run.set(n, "Modules", {Value::integer(0)});
        run.set(n, "End Scale", {Value::number(0.5)});
        run.go();
        const long long copies = (long long)numAt(run.out(n, 1), 0);
        CHECK(run.error(n).empty() && copies >= 3 && copies <= 4 && run.out(n, 0).size() == size_t(10 * copies));
    }
    // A Moebius band, two layers.
    {
        Run run;
        const auto n = run.add("wrap.onto");
        run.set(n, "Design", design(1));
        run.set(n, "Onto", {Value::text("Mobius")});
        run.set(n, "Layers Across", {Value::integer(2)});
        run.set(n, "Layer Gap", {Value::number(0.5)});
        run.go();
        CHECK(run.error(n).empty() && run.out(n, 0).size() == 20 && allSolids(run.geo(n, 0)));
    }
    // The same design in metres along a curved facade (an arc in plan, 30 m long): the band stands up (across = z).
    {
        Run run(ON::LengthUnitSystem::Meters);
        const ON_Arc arc(P(0, 0), P(15, 4), P(30, 0));
        const auto n = run.add("wrap.onto");
        run.set(n, "Design", design(0.1));
        run.set(n, "Path or Surface", {Value::geometry(G(new ON_ArcCurve(arc)))});
        run.set(n, "Onto", {Value::text("Curve")});
        run.set(n, "Modules", {Value::integer(6)});
        run.go();
        CHECK(run.error(n).empty() && run.out(n, 0).size() == 60);
        const ON_BoundingBox b = boxOfAll(run.geo(n, 0));
        CHECK(std::abs(b.m_max.z - b.m_min.z - 0.4) < 0.01 && b.m_max.x > 29.5 && b.m_min.x < 0.5);
    }
    // Onto a surface (a cylinder's side): along its first parameter, out along its normal.
    {
        Run run;
        ON_Cylinder cyl(ON_Circle(ON_xy_plane, 30), 20);
        const auto n = run.add("wrap.onto");
        run.set(n, "Design", design(1));
        run.set(n, "Path or Surface", {Value::geometry(G(ON_BrepCylinder(cyl, false, false)))});
        run.set(n, "Onto", {Value::text("Surface")});
        run.set(n, "Modules", {Value::integer(0)});
        run.go();
        CHECK(run.error(n).empty() && run.out(n, 0).size() >= 30);
        const ON_BoundingBox b = boxOfAll(run.geo(n, 0));
        CHECK(b.m_max.x > 30.5 && b.m_max.x < 31.2);
        if (!run.error(n).empty()) std::printf("  flow surface: %s\n", run.error(n).c_str());
    }
}

// ---------------------------------------------------------------- packaged as card 71F's tools

namespace {

// The tools shipped in examples/node_tools_66n/: each a small graph, Pick from Model into the node, its dropdowns left
// unlinked (so they are the command's options).
struct ToolSpec {
    std::string command, name, nameZh, description;
    std::function<std::string()> graph;
};

std::string oneNodeGraph(const char* kind, std::vector<std::pair<const char*, const char*>> picks, std::vector<std::pair<const char*, double>> numbers = {})
{
    dn::nodes::Graph g;
    const auto n = g.add(kind, 600, 0);
    double y = 0;
    for (const auto& [port, name] : picks) {
        const auto p = g.add("model.pick", 0, y);
        g.setProp(p, "name", name);
        g.connect(p, "Geometry", n, port);
        g.setPreview(p, false);
        y += 100;
    }
    for (const auto& [port, value] : numbers) {
        const auto v = g.add("number", 0, y);
        g.setProp(v, "name", port);
        g.setValue(v, "Value", {Value::number(value)});
        g.connect(v, "Value", n, port);
        g.setPreview(v, false);
        y += 100;
    }
    return dn::nodes::writeGraph(g);
}

std::string prongsOnOutlineGraph()
{
    dn::nodes::Graph g;
    const auto piece = g.add("model.pick", 0, 0), outline = g.add("model.pick", 0, 100);
    g.setProp(piece, "name", "Piece");
    g.setProp(outline, "name", "Outline");
    const auto op = g.add("outline.points", 300, 100);
    const auto pr = g.add("hold.prongs", 600, 0);
    g.connect(outline, "Geometry", op, "Outline");
    g.connect(op, "Points", pr, "Points");
    g.connect(piece, "Geometry", pr, "Placed");
    for (auto n : {piece, outline, op}) g.setPreview(n, false);
    return dn::nodes::writeGraph(g);
}

const std::vector<ToolSpec>& toolSpecs()
{
    static const std::vector<ToolSpec> t = {
        {"PlaceByMode", "Place by mode", "按排法排件", "Places pieces along the picked curves by a mode (fixed, gradient, between, rows ...).",
         [] { return oneNodeGraph("place.along", {{"Curves", "Curves"}}); }},
        {"ProngsOnOutline", "Prongs on an outline", "轮廓取点放爪", "Prongs (or point fixings) at points taken from an outline by a rule.", prongsOnOutlineGraph},
        {"BezelOnPieces", "Bezel on pieces", "镶口", "Bezels round the picked pieces: single, double, outer ring.", [] { return oneNodeGraph("hold.bezel", {{"Placed", "Pieces"}}); }},
        {"GalleryUnder", "Gallery under pieces", "底托", "A gallery under the picked pieces: posts, crosses, arches or a net.", [] { return oneNodeGraph("hold.gallery", {{"Placed", "Pieces"}}); }},
        {"BasketUnder", "Basket under pieces", "篮式托", "A basket or lantern setting under the picked pieces.", [] { return oneNodeGraph("hold.basket", {{"Placed", "Pieces"}}); }},
        {"GrooveBetween", "Groove between curves", "双线开槽", "A groove's cutter between two picked curves.", [] { return oneNodeGraph("cut.groove", {{"Curve", "First"}, {"Second Curve", "Second"}}); }},
        {"HolesFor", "Holes for pieces", "石孔和直孔", "Seats or straight holes for the picked pieces.", [] { return oneNodeGraph("cut.hole", {{"Placed", "Pieces"}}); }},
        {"RopeAlong", "Rope along a curve", "扭绳", "Twisted rope along the picked curve.", [] { return oneNodeGraph("rope", {{"Curve", "Curve"}}, {{"Size", 0}}); }},
        {"BeadsOnCurve", "Beads along a curve", "沿线排珠", "Beads along the picked curve.", [] { return oneNodeGraph("beads.along", {{"Curve", "Curve"}}, {{"Size", 0}}); }},
        {"ChainAlong", "Chain along a curve", "链条", "A chain along the picked curve.", [] { return oneNodeGraph("chain", {{"Curve", "Curve"}}, {{"Wire", 0}}); }},
        {"FlowOntoBand", "Flow onto a band", "流动到环上", "Flows the picked straight design onto a ring, bangle or Moebius band.",
         [] { return oneNodeGraph("wrap.onto", {{"Design", "Design"}}, {{"Diameter", 0}}); }},
    };
    return t;
}

std::string scratch()
{
    char tmpl[] = "/tmp/dn66n1-XXXXXX";
    const char* d = mkdtemp(tmpl);
    return d ? std::string(d) : std::string("/tmp/dn66n1");
}

}  // namespace

TEST(jewel66n1_nodes_as_tools)
{
    for (const nt::NodeTool& t : nt::tools()) nt::unregisterTool(t.command);
    const std::string folder = scratch();
    nt::setFolder(folder);
    // Made from their graphs: every dropdown left unlinked is an option with its values.
    for (const ToolSpec& spec : toolSpecs()) {
        nt::MakeRequest r;
        r.graph = spec.graph();
        r.command = spec.command, r.name = spec.name, r.nameZh = spec.nameZh, r.description = spec.description;
        r.menu = "", r.toolbar = false, r.author = "Sophicfire (card 66N-1)";
        std::string why;
        const auto t = nt::makeTool(r, &why);
        CHECK(t.has_value());
        if (!t) {
            std::printf("  %s: %s\n", spec.command.c_str(), why.c_str());
            continue;
        }
        CHECK(!t->geometryInputs().empty() && t->option(spec.command == "FlowOntoBand" ? "Onto" : "Scale") != nullptr);
        CHECK(nt::saveTool(*t, &why));
        // Written for the examples folder when asked (DNURBS_66N1_WRITE_TOOLS=<folder>).
        if (const char* out = std::getenv("DNURBS_66N1_WRITE_TOOLS")) {
            fs::create_directories(out);
            CHECK(nt::exportTool(spec.command, (fs::path(out) / (spec.command + nt::kFileExtension)).string(), &why));
        }
    }
    // The shipped files import and run as commands (each a run, one undo step).
    const fs::path shipped = fs::path(DNURBS_SOURCE_DIR) / "examples" / "node_tools_66n";
    int imported = 0;
    for (const ToolSpec& spec : toolSpecs()) {
        const fs::path file = shipped / (spec.command + nt::kFileExtension);
        CHECK(fs::exists(file));
        std::string why;
        nt::unregisterTool(spec.command);
        if (nt::importTool(file.string(), &why)) ++imported;
        else std::printf("  import %s: %s\n", spec.command.c_str(), why.c_str());
    }
    CHECK(imported == int(toolSpecs().size()));
    auto runTool = [](const std::string& command, const std::string& options, const std::vector<std::shared_ptr<ON_Geometry>>& inputs) {
        dn::Document doc;
        dn::CommandRunner run{doc};
        std::string said;
        run.onMessage([&](const std::string& m) { said += m + "\n"; });
        std::vector<dn::ObjectId> ids;
        for (const auto& g : inputs) ids.push_back(doc.add(*g));
        doc.select(ids[0]);
        const size_t before = doc.objects().size(), undo = doc.undoCount();
        run.start(command, options);
        for (size_t i = 1; i < ids.size() && run.active(); ++i) {
            doc.clearSelection();
            doc.select(ids[i]);
            run.typed("");
        }
        if (run.active()) run.typed("");
        const size_t made = doc.objects().size() - before;
        if (made == 0) std::printf("  %s made nothing:\n%s\n", command.c_str(), said.c_str());
        return std::make_pair(made, doc.undoCount() - undo);
    };
    std::shared_ptr<ON_Geometry> gem(dn::gemBrep(dn::standardGem(dn::GemCut::Round, 6.5), ON_xy_plane).release());
    std::shared_ptr<ON_Geometry> ring(new ON_ArcCurve(ON_Circle(ON_xy_plane, 9)));
    std::shared_ptr<ON_Geometry> ring2(new ON_ArcCurve(ON_Circle(ON_xy_plane, 11)));
    std::shared_ptr<ON_Geometry> girdle(new ON_ArcCurve(ON_Circle(ON_xy_plane, 3.25)));
    std::shared_ptr<ON_Geometry> strip(boxB(0, -2, 0, 50, 2, 1).release());
    const std::vector<std::tuple<std::string, std::string, std::vector<std::shared_ptr<ON_Geometry>>>> runs = {
        {"PlaceByMode", "Mode=Gradient Scale=Jewelry", {ring}},
        {"ProngsOnOutline", "Rule=Six Type=Claw Scale=Jewelry", {gem, girdle}},
        {"BezelOnPieces", "Type=Double", {gem}},
        {"GalleryUnder", "Type=Arches", {gem}},
        {"BasketUnder", "Type=Lantern", {gem}},
        {"GrooveBetween", "Type=Claw", {ring, ring2}},
        {"HolesFor", "Type=Seat", {gem}},
        {"RopeAlong", "Type=Double Scale=Jewelry", {ring}},
        {"BeadsOnCurve", "Type=GradedFaceted Scale=Jewelry", {ring}},
        {"ChainAlong", "Link=Curb Scale=Jewelry", {ring}},
        {"FlowOntoBand", "Onto=Mobius Diameter=20", {strip}},
    };
    for (const auto& [command, options, inputs] : runs) {
        const auto [made, steps] = runTool(command, options, inputs);
        CHECK(made > 0 && steps == 1);
    }
    for (const ToolSpec& spec : toolSpecs()) nt::unregisterTool(spec.command);
    fs::remove_all(folder);
}
