// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// docs/commands/batch61_form_styles.md "2026-12-23 现状和修正": what the measuring of every form language through MCP
// found and fixed. `body` can follow the sections of the shape it is made on (`follow` yes: a bent bar stays bent, a
// blob keeps its outline) instead of the shape's box alone, which stays the default (following by default made the
// languages' own masses on a bent bar thin wavy walls); concave_share leaves out the walls of holes right through, so a language's
// "a bowl" or "dents" criterion is not passed by its through hole alone; a hole goes through the body where the body is;
// proportion keeps the shape standing where it stood; a fillet run as a step works under the step's time limit;
// hard_edge_share counts the rim of a scooped hollow; a step that leaves the shape not valid says so; symmetry_planes
// does not run the slow check on a plane the shape is plainly not mirrored about; bosses the box's width puts beside
// the body are laid across the body's own width; a deformed solid's edges carry the gap the deformation left as their
// tolerance (core/Deform.cpp).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/BoundingBox.h"
#include "core/Check.h"
#include "core/FormBase.h"
#include "core/FormMoves.h"
#include "core/FormSheet.h"
#include "core/FormStyle.h"
#include "core/Interrupt.h"
#include "core/Measure.h"
#include "core/ModelCheck.h"
#include "core/StyleFit.h"
#include "core/commands/FilletEdgeCommand.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace fm = dn::form;
using Json = dn::json::Value;

namespace {

std::shared_ptr<const ON_Geometry> box(double x, double y, double z)
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(x, 0, 0), ON_3dPoint(x, y, 0), ON_3dPoint(0, y, 0),
                       ON_3dPoint(0, 0, z), ON_3dPoint(x, 0, z), ON_3dPoint(x, y, z), ON_3dPoint(0, y, z)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

fm::MovesRun runOps(const ON_Geometry& g, const std::string& opsJson)
{
    const auto style = dn::json::parse("{\"id\": \"topt\", \"sequence\": {\"ops\": " + opsJson + "}}");
    Json ops;
    std::string why;
    fm::opsOf(*style, Json::object(), ops, why);
    fm::RunOptions o;
    o.stepSeconds = 120, o.totalSeconds = 240;
    return fm::runMoves(g, ops, *style, o);
}

// The same with a whole language (its massing too).
fm::MovesRun runStyle(const ON_Geometry& g, const std::string& styleJson)
{
    const auto style = dn::json::parse(styleJson);
    Json ops;
    std::string why;
    fm::opsOf(*style, Json::object(), ops, why);
    fm::RunOptions o;
    o.stepSeconds = 120, o.totalSeconds = 240;
    return fm::runMoves(g, ops, *style, o);
}

double measure(const ON_Geometry& g, const std::string& name)
{
    for (const auto& [k, v] : fm::measureAll(g, 0.001))
        if (k == name) return v;
    return -1;
}

bool allDone(const fm::MovesRun& r)
{
    for (const auto& s : r.steps)
        if (s.status != "done") {
            std::printf("  step %d %s: %s %s\n", s.index, s.op.c_str(), s.status.c_str(), s.why.c_str());
            return false;
        }
    return r.result != nullptr;
}

double volumeOf(const ON_Geometry& g)
{
    const ON_Brep* b = ON_Brep::Cast(&g);
    return b && b->IsSolid() ? dn::brepVolume(*b).value : 0;
}

}  // namespace

TEST(formopt_body_follows_the_shape)
{
    // Asked for with `follow` yes; without it the body is sized by the shape's box, as it always was.
    const std::string teardrop = R"("op": "body", "round": 0.85, "nose": 0.3, "tail": 0.05, "scale": 0.25, "flat": 0.5)";
    // A box (a prism: every section alike): as before, to the last digit.
    {
        const auto b = box(120, 40, 24);
        const auto own = runOps(*b, "[{" + teardrop + ", \"follow\": \"yes\"}]"), boxed = runOps(*b, "[{" + teardrop + "}]");
        CHECK(allDone(own) && allDone(boxed));
        if (own.result && boxed.result) {
            const double v0 = volumeOf(*boxed.result), v1 = volumeOf(*own.result);
            std::printf("  formopt body on the box: volume %.6f (its box) %.6f (its sections)\n", v0, v1);
            CHECK(v0 > 0 && v0 == v1);
        }
    }
    // A plain round body (no taper, no swell): sized by the shape's box the S-bent bar came out one straight fat body and
    // the bend was gone; following its sections the body lies along the bar and is about the bar's size. A blob, which its
    // box already describes, stays as like itself as before and nearer its own volume.
    const std::string plain = R"("op": "body", "round": 0.7)";
    for (const char* which : {"tube", "blob"}) {
        const auto g = fm::testShape(which);
        CHECK(g != nullptr);
        if (!g) continue;
        const auto own = runOps(*g, "[{" + plain + ", \"follow\": \"yes\"}]"), boxed = runOps(*g, "[{" + plain + "}]");
        CHECK(allDone(own) && allDone(boxed));
        if (!own.result || !boxed.result) continue;
        const ON_Brep* br = ON_Brep::Cast(own.result.get());
        CHECK(br && br->IsSolid() && br->IsValid());
        const fm::BaseLikeness l0 = fm::likenessToBase(*g, *boxed.result), l1 = fm::likenessToBase(*g, *own.result);
        const double v = volumeOf(*g), v0 = volumeOf(*boxed.result), v1 = volumeOf(*own.result);
        std::printf("  formopt plain body on the %s: likeness to the shape, lowest view %.3f (its box, %s) -> %.3f (its sections, %s); hard edges %.3f; volume %.0f -> %.0f of %.0f\n",
                    which, l0.lowest, l0.view.c_str(), l1.lowest, l1.view.c_str(), measure(*own.result, "hard_edge_share"), v0, v1, v);
        CHECK(measure(*own.result, "hard_edge_share") < 0.1);
        CHECK(own.steps[0].summary.find("following the shape's own sections") != std::string::npos);
        CHECK(boxed.steps[0].summary.find("sized by the shape's box") != std::string::npos);
        CHECK(std::fabs(v1 - v) < std::fabs(v0 - v));  // nearer the shape's own volume than its box's body was
        CHECK(v1 > 0.75 * v && v1 < 1.25 * v);
        if (std::string(which) == "tube") CHECK(l1.lowest > 0.85 && l1.lowest > l0.lowest + 0.3);
        else CHECK(l1.lowest > l0.lowest - 0.02);
    }
    // The language's contour (a teardrop: the far end a quarter of the near one, a flat underside) on the bent bar: the
    // bar's sections cut down to the contour, still along the bar.
    {
        const auto g = fm::testShape("tube");
        CHECK(g != nullptr);
        if (g) {
            const auto own = runOps(*g, "[{" + teardrop + ", \"follow\": \"yes\"}]"), boxed = runOps(*g, "[{" + teardrop + "}]");
            CHECK(allDone(own) && allDone(boxed));
            if (own.result && boxed.result) {
                const fm::BaseLikeness l0 = fm::likenessToBase(*g, *boxed.result), l1 = fm::likenessToBase(*g, *own.result);
                std::printf("  formopt teardrop body on the tube: likeness to the shape, lowest view %.3f (its box, %s) -> %.3f (its sections, %s); volume %.0f -> %.0f of %.0f\n", l0.lowest,
                            l0.view.c_str(), l1.lowest, l1.view.c_str(), volumeOf(*boxed.result), volumeOf(*own.result), volumeOf(*g));
                CHECK(l1.lowest > l0.lowest + 0.15);
                CHECK(volumeOf(*own.result) < volumeOf(*g));  // cut down to the contour, never fuller than the bar
            }
        }
    }
}

TEST(formopt_concave_share_leaves_out_ways_through)
{
    const auto b = box(120, 40, 24);
    // One hole right through: its wall bends inward all round, and is no dish.
    {
        const auto r = runOps(*b, R"([{"op": "hole", "axis": "short", "size": 0.5}])");
        CHECK(allDone(r));
        if (r.result) {
            std::printf("  formopt concave: a box with one through hole: concave_share %.4f, through_holes %.0f\n", measure(*r.result, "concave_share"),
                        measure(*r.result, "through_holes"));
            CHECK(measure(*r.result, "through_holes") == 1);
            CHECK(measure(*r.result, "concave_share") < 1e-6);
        }
    }
    // A dish scooped into the top: counted, as before.
    double dish = 0;
    {
        const auto r = runOps(*b, R"([{"op": "carve", "on": "top", "size": 0.5, "depth": 0.45}])");
        CHECK(allDone(r));
        if (r.result) {
            dish = measure(*r.result, "concave_share");
            std::printf("  formopt concave: a box with one dish: concave_share %.4f\n", dish);
            CHECK(dish > 0.01);
        }
    }
    // The hole and the dish together: the dish's share alone (a little less of a larger surface), not the hole's wall.
    {
        const auto r = runOps(*b, R"([{"op": "hole", "axis": "short", "at": 0.3, "size": 0.5}, {"op": "carve", "on": "top", "at": 0.7, "size": 0.5, "depth": 0.45}])");
        CHECK(allDone(r));
        if (r.result) {
            const double both = measure(*r.result, "concave_share");
            std::printf("  formopt concave: a box with a through hole and a dish: concave_share %.4f\n", both);
            CHECK(both > 0.01 && both < dish * 1.05);
        }
    }
    // Blind holes (their line meets the floor): hollows, as before.
    {
        const auto r = runOps(*b, R"([{"op": "perforate", "on": "top", "pattern": "grid", "count": 3, "rows": 2, "size": 0.3, "depth": 0.3}])");
        CHECK(allDone(r));
        if (r.result) {
            std::printf("  formopt concave: a box with six blind holes: concave_share %.4f, pits %.0f\n", measure(*r.result, "concave_share"), measure(*r.result, "pits"));
            CHECK(measure(*r.result, "concave_share") > 0.005);
            CHECK(measure(*r.result, "through_holes") == 0);
        }
    }
}

TEST(formopt_hole_goes_through_the_body)
{
    // On a box the holes are where they were: on its middle line, the size asked.
    {
        const auto b = box(120, 40, 24);
        const auto r = runOps(*b, R"([{"op": "hole", "axis": "z", "count": 3, "size": 0.3}])");
        CHECK(allDone(r));
        if (r.result) {
            const double want = 120.0 * 40 * 24 - 3 * ON_PI * 6 * 6 * 24;
            std::printf("  formopt hole on the box: volume %.2f (three D12 holes: %.2f), through_holes %.0f\n", volumeOf(*r.result), want, measure(*r.result, "through_holes"));
            CHECK(std::fabs(volumeOf(*r.result) - want) < 1e-3 * want);
            CHECK(measure(*r.result, "through_holes") == 3);
            CHECK(r.steps[0].notes.empty());
        }
    }
    // The S-bent bar: the box's middle line runs beside the bar at two of the three stations (the holes came out notches in
    // its side), and a hole 0.3 of the box's width is nearly the bar's own width. Each hole now goes through the middle of
    // the bar where it is, no wider than most of it: three holes right through, one piece.
    {
        const auto g = fm::testShape("tube");
        CHECK(g != nullptr);
        if (g) {
            const auto r = runOps(*g, R"([{"op": "hole", "axis": "z", "count": 3, "size": 0.3}])");
            CHECK(allDone(r));
            if (r.result) {
                std::printf("  formopt hole on the bent bar: through_holes %.0f, pieces %d; %s\n", measure(*r.result, "through_holes"), fm::pieceCount(*r.result),
                            r.steps[0].summary.c_str());
                for (const auto& n : r.steps[0].notes) std::printf("    note: %s\n", n.c_str());
                CHECK(measure(*r.result, "through_holes") == 3);
                CHECK(fm::pieceCount(*r.result) == 1);
                const ON_Brep* br = ON_Brep::Cast(r.result.get());
                CHECK(br && br->IsSolid() && br->IsValid());
            }
        }
    }
    // The bar made a slab and stood upright, one opening through its thin side (0.55 of the smaller side across): where
    // the bar runs aslant, a level cut reads it wider than it is thick, and a hole sized by that cut the bar in two
    // ("it cut the shape into 2 pieces"). The hole is sized by the room around it seen along the hole.
    {
        const auto g = fm::testShape("tube");
        if (g) {
            const auto r = runStyle(*g, R"({"id": "topt", "massing": {"proportion": [1.6, 1.15, 0.42]}, "sequence": {"ops": [
                {"op": "proportion"}, {"op": "stand"}, {"op": "hole", "axis": "short", "size": 0.55}]}})");
            for (const auto& st : r.steps) {
                std::printf("  formopt opening in the upright bar: %s: %s %s %s\n", st.op.c_str(), st.status.c_str(), st.summary.c_str(), st.why.c_str());
                for (const auto& n : st.notes) std::printf("    note: %s\n", n.c_str());
            }
            CHECK(allDone(r));
            if (r.result) {
                CHECK(measure(*r.result, "through_holes") == 1);
                CHECK(fm::pieceCount(*r.result) == 1);
            }
        }
    }
}

TEST(formopt_proportion_keeps_the_footing)
{
    // Scaled about its own middle, a shape standing on the ground sank into it by half the change in its height (a 24 high
    // box made 45.8 high: its underside at -10.9). It is scaled about the middle of its footing: the underside stays.
    const std::string golden = R"({"id": "topt", "massing": {"proportion": [2.618, 1.618, 1]}, "sequence": {"ops": [{"op": "proportion"}]}})";
    for (double lift : {0.0, 10.0}) {
        ON_3dPoint c[8] = {ON_3dPoint(0, 0, lift),      ON_3dPoint(120, 0, lift),      ON_3dPoint(120, 40, lift),      ON_3dPoint(0, 40, lift),
                           ON_3dPoint(0, 0, lift + 24), ON_3dPoint(120, 0, lift + 24), ON_3dPoint(120, 40, lift + 24), ON_3dPoint(0, 40, lift + 24)};
        const std::shared_ptr<const ON_Geometry> b(ON_BrepBox(c));
        const auto r = runStyle(*b, golden);
        CHECK(allDone(r));
        if (!r.result) continue;
        const ON_BoundingBox bb = r.result->BoundingBox();
        std::printf("  formopt proportion: a box standing at z %g: after, z %.4f..%.4f, y %.4f..%.4f\n", lift, bb.m_min.z, bb.m_max.z, bb.m_min.y, bb.m_max.y);
        CHECK(std::fabs(bb.m_min.z - lift) < 1e-6);                  // its underside where it was
        CHECK(bb.m_max.z - bb.m_min.z > 24 * 1.5);                   // and it did change
        CHECK(std::fabs(0.5 * (bb.m_min.y + bb.m_max.y) - 20) < 1e-6 && std::fabs(0.5 * (bb.m_min.x + bb.m_max.x) - 60) < 1e-6);  // in plan about its middle, as before
    }
}

TEST(formopt_fillet_under_the_steps_time_limit)
{
    // A scope is open on the thread whose step it is, and nowhere else.
    CHECK(!dn::interruptScopeOpen());
    {
        dn::InterruptScope scope(dn::InterruptScope::Clock::time_point::max(), nullptr);
        CHECK(dn::interruptScopeOpen());
    }
    CHECK(!dn::interruptScopeOpen());
    // The app computes a fillet in the background for a person dragging its radius. A language's fillet step is run under
    // the step's time limit, which the kernels look at on the step's own thread: with the background on, the step still
    // gives its result (computed here), as with it off.
    const auto b = box(120, 40, 24);
    double shares[2] = {0, 0};
    for (int on = 0; on < 2; ++on) {
        dn::FilletEdgeCommand::setBackground(on == 1);
        const auto r = runOps(*b, R"([{"op": "fillet", "on": "vertical", "size": 0.3}])");
        CHECK(allDone(r));
        if (r.result) shares[on] = measure(*r.result, "fillet_share");
    }
    dn::FilletEdgeCommand::setBackground(false);
    std::printf("  formopt fillet step: fillet_share %.4f (computed in place), %.4f (the background on)\n", shares[0], shares[1]);
    CHECK(shares[0] > 0.01 && shares[0] == shares[1]);
}

TEST(formopt_hard_edge_share_counts_a_hollows_rim)
{
    // A bowl scooped into one smooth lofted body: its rim is nearly the only sharp edge the shape has. Read as a pocket
    // (recesses 1), the rim was left out as a panel's detail: hard_edge_share 0.02, "no hard edges" passed with the rim sharp.
    {
        const auto b = box(120, 40, 24);
        const auto r = runOps(*b, R"([{"op": "body", "round": 0.9, "nose": 0.42, "tail": 0.42, "flat": 0.35}, {"op": "carve", "on": "top", "at": 0.7, "size": 0.5, "depth": 0.45}])");
        CHECK(allDone(r));
        if (r.result) {
            std::printf("  formopt hard edges: a smooth body with a bowl: hard_edge_share %.4f, recesses %.0f\n", measure(*r.result, "hard_edge_share"), measure(*r.result, "recesses"));
            CHECK(measure(*r.result, "recesses") == 1);  // read as a pocket: the case the old rule dropped
            CHECK(measure(*r.result, "hard_edge_share") > 0.2);
        }
    }
    // A recessed panel (a flat floor) is a detail, as before: its edges are not the shape's.
    {
        const auto b = box(120, 80, 24);
        const auto plain = runOps(*b, R"([{"op": "fillet", "on": "all", "size": 0.3}])");
        const auto panel = runOps(*b, R"([{"op": "fillet", "on": "all", "size": 0.3}, {"op": "recess", "on": "top", "depth": 0.1, "margin": 0.15}])");
        CHECK(allDone(plain) && allDone(panel));
        if (plain.result && panel.result) {
            std::printf("  formopt hard edges: a rounded box %.4f, with a recessed panel %.4f (recesses %.0f)\n", measure(*plain.result, "hard_edge_share"),
                        measure(*panel.result, "hard_edge_share"), measure(*panel.result, "recesses"));
            CHECK(measure(*panel.result, "recesses") == 1);
            CHECK(measure(*panel.result, "hard_edge_share") < measure(*plain.result, "hard_edge_share") + 0.02);
        }
    }
}

TEST(formopt_a_step_says_when_the_shape_is_not_valid)
{
    // A valid box: no step says anything about validity.
    {
        const auto b = box(120, 40, 24);
        const auto r = runOps(*b, R"([{"op": "taper", "scale": 0.7}, {"op": "hole", "size": 0.3}])");
        CHECK(allDone(r));
        for (const auto& st : r.steps)
            for (const auto& n : st.notes) CHECK(n.find("NOT valid") == std::string::npos);
    }
    // A box with one edge's curve off its faces (what a boolean on a bent, filleted bar left: five steps of five
    // "done" and check checks=["valid"] saying NOT valid). The first step done on it says so, once; the step is kept.
    {
        ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0),  ON_3dPoint(120, 0, 0),  ON_3dPoint(120, 40, 0),  ON_3dPoint(0, 40, 0),
                           ON_3dPoint(0, 0, 24), ON_3dPoint(120, 0, 24), ON_3dPoint(120, 40, 24), ON_3dPoint(0, 40, 24)};
        std::unique_ptr<ON_Brep> bad(ON_BrepBox(c));
        CHECK(bad != nullptr);
        if (!bad) return;
        CHECK(dn::checkGeometry(*bad, 0.001).valid);
        {
            // The same ends, the middle bowed 0.5 off the two faces: OpenNURBS still calls the box valid (as it did the bar).
            ON_BrepEdge& e = bad->m_E[0];
            const ON_Interval dom = e.Domain();
            const ON_3dPoint A = e.PointAtStart(), B = e.PointAtEnd();
            auto* bowed = new ON_NurbsCurve(3, false, 3, 3);
            bowed->SetCV(0, A), bowed->SetCV(1, 0.5 * (A + B) + ON_3dVector(1, 1, 1)), bowed->SetCV(2, B);
            bowed->MakeClampedUniformKnotVector();
            bowed->SetDomain(dom[0], dom[1]);
            delete bad->m_C3[e.m_c3i];
            bad->m_C3[e.m_c3i] = bowed;
            e.SetProxyCurve(bowed);
            CHECK(bad->IsValid());
        }
        CHECK(!dn::checkGeometry(*bad, 0.001).valid);
        // (Turned and moved only: a deformation measures the edges again and makes the gap the edge's own tolerance,
        // formopt_deformed_edges_carry_their_gap.)
        const auto r = runOps(*bad, R"([{"op": "stand"}])");
        int said = 0;
        for (const auto& st : r.steps) {
            std::printf("  formopt not valid: %s: %s %s\n", st.op.c_str(), st.status.c_str(), st.why.c_str());
            for (const auto& n : st.notes)
                if (n.find("NOT valid") != std::string::npos) ++said, std::printf("    note: %s\n", n.c_str());
        }
        CHECK(!r.steps.empty() && r.steps.front().status == "done");
        CHECK(said == 1);
        CHECK(r.report(false).find("NOT valid") != std::string::npos);  // and the report an AI reads carries it
    }
}

namespace {

// The count as the symmetry check alone gives it (what the measure did for every plane).
int planesByTheCheck(const ON_Geometry& g)
{
    dn::Document doc;
    const dn::ObjectId id = doc.add(g);
    if (!id) return 0;
    const ON_BoundingBox box = dn::tightBoxIn({&g}, ON_Plane::World_xy);
    const double maxDim = std::max({box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y, box.m_max.z - box.m_min.z});
    int n = 0;
    for (const char* axis : {"x", "y", "z"}) {
        dn::CheckRequest req;
        req.ids = {id};
        req.checks = {"symmetry"};
        req.symmetry = dn::SymmetryPlane{axis, std::nullopt, std::nullopt};
        req.tol = 0.005 * maxDim;
        const dn::Info r = dn::runChecks(doc, req);
        if (const dn::Info* rows = r.get("results"))
            for (const dn::Info& row : rows->list)
                if (const dn::Info* p = row.get("pass"); p && p->flag) ++n;
    }
    return n;
}

double secondsSince(std::chrono::steady_clock::time_point t)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

}  // namespace

TEST(formopt_symmetry_planes_skips_the_plain_no)
{
    // The same counts as the check alone, on shapes with three, some and no mirror planes.
    struct Case {
        const char* what;
        std::shared_ptr<const ON_Geometry> g;
    };
    std::vector<Case> cases;
    cases.push_back({"a box", box(120, 40, 24)});
    cases.push_back({"the S-bent bar", fm::testShape("tube")});
    cases.push_back({"the blob", fm::testShape("blob")});
    if (const auto r = runOps(*box(120, 40, 24), R"([{"op": "taper", "scale": 0.6}, {"op": "hole", "axis": "z", "at": 0.3, "size": 0.3}])"); r.result)
        cases.push_back({"a tapered box with a hole off its middle", r.result});
    if (const auto r = runOps(*box(120, 40, 24), R"([{"op": "body", "round": 0.9, "nose": 0.3, "tail": 0.3}])"); r.result)
        cases.push_back({"a lofted body on the box", r.result});
    if (const auto r = runOps(*box(120, 40, 24), R"([{"op": "body", "round": 0.9, "nose": 0.4, "tail": 0.1, "scale": 0.5, "flat": 0.4}])"); r.result)
        cases.push_back({"a teardrop body with a flat underside", r.result});
    CHECK(cases.size() == 6);
    for (const Case& c : cases) {
        if (!c.g) continue;
        auto t = std::chrono::steady_clock::now();
        const int alone = planesByTheCheck(*c.g);
        const double tAlone = secondsSince(t);
        t = std::chrono::steady_clock::now();
        const double got = measure(*c.g, "symmetry_planes");
        std::printf("  formopt symmetry: %s: %d by the check alone (%.2f s), the measure %.0f (%.2f s with every other measure)\n", c.what, alone, tAlone, got,
                    secondsSince(t));
        CHECK(got == alone);
    }
    // The slow case: a lofted body following the bent bar, swayed and twisted. No plane; the check alone took 80 s on it.
    {
        const auto g = fm::testShape("tube");
        const auto r = runOps(*g, R"([{"op": "body", "follow": "yes", "round": 1, "nose": 0.4, "tail": 0.35, "scale": 0.5, "swell": 0.6, "lift": 0.3, "shift": 0.4}, {"op": "twist", "angle": 18}])");
        CHECK(allDone(r));
        if (r.result) {
            const auto* k = fm::measureKind("symmetry_planes");
            CHECK(k != nullptr);
            if (k) {
                const fm::FitShape fs(*r.result, 0.001);
                double v = -1;
                std::string why;
                const auto t = std::chrono::steady_clock::now();
                CHECK(k->fn(fs, v, why));
                const double secs = secondsSince(t);
                std::printf("  formopt symmetry: a body following the bent bar, twisted: %.0f planes in %.2f s\n", v, secs);
                CHECK(v == 0);
                CHECK(secs < 20);
            }
        }
    }
}

TEST(formopt_bosses_follow_the_body)
{
    const char* rivets = R"([{"op": "boss", "pattern": "pairs", "count": 6, "size": 0.1, "depth": 0.05}])";
    // On a box every place is on it: as before, nothing said.
    {
        const auto r = runOps(*box(120, 40, 24), rivets);
        CHECK(allDone(r));
        if (r.result) {
            CHECK(measure(*r.result, "bosses") == 12);
            CHECK(r.steps[0].notes.empty());
        }
    }
    // The S-bent bar: laid across the box's width, places were beside the bar ("6 place(s) missed the surface and were
    // left out": six rivets of twelve). All twelve are laid across the bar's own width at their station.
    {
        const auto g = fm::testShape("tube");
        CHECK(g != nullptr);
        if (g) {
            const auto r = runOps(*g, rivets);
            for (const auto& st : r.steps) {
                std::printf("  formopt bosses on the bent bar: %s %s %s\n", st.status.c_str(), st.summary.c_str(), st.why.c_str());
                for (const auto& n : st.notes) std::printf("    note: %s\n", n.c_str());
            }
            CHECK(allDone(r));
            if (r.result) {
                std::printf("  formopt bosses on the bent bar: bosses %.0f\n", measure(*r.result, "bosses"));
                CHECK(measure(*r.result, "bosses") == 12);
                bool said = false, left = false;
                for (const auto& n : r.steps[0].notes) said = said || n.find("off the body") != std::string::npos, left = left || n.find("missed the surface") != std::string::npos;
                CHECK(said && !left);
            }
        }
    }
}

TEST(formopt_deformed_edges_carry_their_gap)
{
    // The bent bar made slender, stood up, its rims rounded, then tapered top-heavy (the first four steps of steel-rock):
    // the taper left a rim 0.06 to 0.09 off the fillet beside it with an edge tolerance of 0.001, and check valid said
    // NOT valid, "an edge does not lie on its face". The gap is the edge's own tolerance now: valid, the gap said.
    const auto g = fm::testShape("tube");
    CHECK(g != nullptr);
    if (!g) return;
    Json style, ops;
    std::string why;
    CHECK(dn::style::forms().resolve("steel-rock", style, why) && fm::opsOf(style, Json::object(), ops, why));
    fm::RunOptions o;
    o.stepSeconds = 120, o.totalSeconds = 240;
    o.upTo = 4;
    const auto r = fm::runMoves(*g, ops, style, o);
    for (const auto& st : r.steps) std::printf("  formopt deformed: %s %s %s %s\n", st.op.c_str(), st.status.c_str(), st.summary.c_str(), st.why.substr(0, 120).c_str());
    CHECK(r.steps.size() == 4 && r.steps[2].op == "fillet" && r.steps[2].status == "done" && r.steps[3].op == "taper" && r.steps[3].status == "done");
    const ON_Brep* b = ON_Brep::Cast(r.result.get());
    CHECK(b != nullptr);
    if (!b) return;
    double most = 0;
    for (int i = 0; i < b->m_E.Count(); ++i) most = std::max(most, b->m_E[i].m_tolerance);
    const auto cr = dn::checkGeometry(*b, 0.001);
    std::printf("  formopt deformed: %s; largest edge tolerance %.4f\n", cr.summary.c_str(), most);
    CHECK(cr.valid && b->IsSolid());
    CHECK(most > 0.01);                                                  // the gap the taper left, said
    CHECK(cr.summary.find("joined with a gap") != std::string::npos);    // and check valid says it too
    for (const auto& st : r.steps)
        for (const auto& n : st.notes) CHECK(n.find("NOT valid") == std::string::npos);
}
