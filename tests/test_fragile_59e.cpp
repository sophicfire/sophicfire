// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59E-1 (docs/commands/batch59_curved_architecture.md): the fragile base operations the batch 59 survey found,
// each test first reproducing the scoring round's failure (data/mcp/eval/results/batch33, batch36).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/CurveCorners.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/FilletEdge.h"
#include "core/HardSurface.h"
#include "core/Loft.h"
#include "core/Measure.h"
#include "core/ModelCheck.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SubDShape.h"
#include "core/SurfaceQuality.h"
#include "core/SurfaceTools.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    dn::ObjectId lastId() const { return doc.objects().back().id; }
    const dn::Object& last() const { return doc.objects().back(); }
    std::string all() const
    {
        std::string s;
        for (const auto& m : said) s += m + " | ";
        return s;
    }
};

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

int facesOf(const dn::Object& o)
{
    const auto* b = ON_Brep::Cast(o.geometry.get());
    return b ? b->m_F.Count() : -1;
}

int g_lastControlPoints = 0;  // of the last loftFaces' result

// Loft the given section objects with the command as typed (options after the name), Enter; the made object's faces.
int loftFaces(Session& s, const std::vector<dn::ObjectId>& ids, const std::string& cmd = "Loft")
{
    s.doc.setSelection(ids);
    const size_t before = s.doc.objects().size();
    s.line(cmd);
    if (s.run.active()) s.run.input(dn::Input::enter());
    if (s.doc.objects().size() != before + 1) return -1;
    int cvs = 0;
    if (const auto* b = ON_Brep::Cast(s.last().geometry.get()))
        for (int f = 0; f < b->m_F.Count(); ++f) {
            ON_NurbsSurface n;
            if (b->m_F[f].SurfaceOf() && b->m_F[f].SurfaceOf()->GetNurbForm(n)) cvs += n.CVCount(0) * n.CVCount(1);
        }
    g_lastControlPoints = cvs;
    std::fprintf(stderr, "    %s: %s [%d control points]\n", cmd.c_str(), s.all().c_str(), cvs);
    return facesOf(s.last());
}

}  // namespace

// --------------------------------------------------------------------------------------------- 1. Loft, one structure
namespace {
// The sections of the scoring tasks: a_fluid_01's four ellipses (drawn with Deformable=Yes, as its reference, or not),
// a_fluid_05's six, a_fluid_15's G2 rounded rectangles (and G1 ones), a circle + rounded rectangle + ellipse, open waves.
std::vector<dn::ObjectId> sectionsOf(Session& s, const std::string& which)
{
    std::vector<dn::ObjectId> ids;
    auto add = [&](const std::string& line) {
        CHECK(s.line(line));
        ids.push_back(s.lastId());
    };
    auto rounded = [&](double x, double y, double z, double r, const char* cont) {
        char buf[256];
        std::snprintf(buf, sizeof buf, "Rectangle %g,%g,%g %g,%g,%g", -x, -y, z, x, y, z);
        CHECK(s.line(buf));
        s.doc.setSelection({s.lastId()});
        std::snprintf(buf, sizeof buf, "FilletCorners Continuity=%s %g", cont, r);
        add(buf);
    };
    if (which == "a_fluid_01" || which == "a_fluid_01 deformable")
        for (const char* e : {"0,0,0 9000,0,0 0,6000,0", "0,0,20000 8660.25,5000,20000 -3250,5629.17,20000",
                              "0,0,40000 4000,6928.2,40000 -4763.1,2750,40000", "0,0,60000 0,6000,60000 -4000,0,60000"})
            add(std::string("Ellipse ") + (which == "a_fluid_01" ? "" : "Deformable=Yes ") + e);
    if (which == "a_fluid_05")
        for (const char* e : {"0,0,0 11000,0,0 -0,7000,0", "0,0,16000 11276.3114,4104.2417,16000 -2736.1611,7517.541,16000",
                              "0,0,30000 7660.4444,6427.8761,30000 -5463.6947,6511.3778,30000", "0,0,36000 5785.0885,6894.4,36000 -5745.3333,4820.9071,36000",
                              "0,0,39000 4015.0351,5734.0643,39000 -4505.3362,3154.6704,39000", "0,0,40000 2384.6367,3816.2164,40000 -2968.1683,1854.7174,40000"})
            add(std::string("Ellipse ") + e);
    if (which == "a_fluid_15 G2" || which == "rounded G1") {
        const char* cont = which == "a_fluid_15 G2" ? "Curvature" : "Tangency";
        rounded(15000, 10000, 0, 5000, cont);
        rounded(13000, 9000, 14000, 4500, cont);
        rounded(11000, 8000, 28000, 4000, cont);
        rounded(8000, 6000, 42000, 3000, cont);
    }
    if (which == "mixed") {
        add("Circle 0,0,0 10000");
        rounded(9000, 7000, 15000, 3000, "Tangency");
        add("Ellipse 0,0,30000 6000,3000,30000 -1500,3000,30000");
    }
    if (which == "circles") {
        add("Circle 0,0,0 10000");
        add("Circle 0,0,15000 7000");
        add("Circle 0,0,30000 9000");
    }
    return ids;
}
// The farthest any section lies from the surface (64 points each).
double farthestSection(const Session& s, const std::vector<dn::ObjectId>& ids, const ON_Brep& b)
{
    double worst = 0;
    for (dn::ObjectId id : ids) {
        const auto* c = ON_Curve::Cast(s.doc.find(id)->geometry.get());
        for (int i = 0; i < 64; ++i) {
            const ON_3dPoint p = c->PointAt(c->Domain().ParameterAt((i + 0.5) / 64));
            double best = ON_DBL_MAX;
            for (int f = 0; f < b.m_F.Count(); ++f) {
                double u = 0, v = 0;
                best = std::min(best, dn::nearestOnSurface(*b.m_F[f].SurfaceOf(), p, u, v));
            }
            worst = std::max(worst, best);
        }
    }
    return worst;
}
}  // namespace

// a_fluid_01 / a_fluid_05 (batch 33): Loft split smooth ellipses into 2 and 10 faces "citing corners" until the client
// rebuilt them (Simplify=Rebuild). Since then Loft kept them one face only by rebuilding them behind the scenes within
// half the tolerance, up to 512 points round: 1554 control points for a_fluid_01's four ellipses, 2072 for a_fluid_05's,
// 1554 and 3090 for a_fluid_15's rounded rectangles (G2 and G1 corners), 2575 for the mixed three. Now (Simplify=Auto,
// the default) smooth sections that do not share one structure are brought to one first, said in the answer: chains of
// as many pieces matched piece to piece, exactly (54, 72, 246 and 102 control points), others rebuilt within a
// hundred-thousandth of the longest section. Simplify=None lofts them as drawn; circles and cubic ellipses are kept.
TEST(loft_59e_sections_brought_to_one_structure)
{
    for (const std::string which : {"a_fluid_01", "a_fluid_01 deformable", "a_fluid_05", "a_fluid_15 G2", "rounded G1", "mixed", "circles"}) {
        Session s;
        const std::vector<dn::ObjectId> ids = sectionsOf(s, which);
        const int asDrawn = loftFaces(s, ids, "Loft Simplify=None");
        const int heavy = g_lastControlPoints;
        const int faces = loftFaces(s, ids);
        const int light = g_lastControlPoints;
        const std::string said = s.all();
        const auto* b = ON_Brep::Cast(s.last().geometry.get());
        CHECK(b != nullptr);
        if (!b) continue;
        std::vector<const ON_Curve*> cs;
        for (dn::ObjectId id : ids) cs.push_back(ON_Curve::Cast(s.doc.find(id)->geometry.get()));
        const double limit = dn::oneStructureDeviation(cs, s.doc.absoluteTolerance()), far = farthestSection(s, ids, *b);
        const dn::OneStructure os = dn::oneStructure(cs, limit);
        std::fprintf(stderr, "    oneStructure: %d points, %g off%s%s\n", os.points, os.deviation, os.kept.empty() ? "" : "; kept: ", os.kept.c_str());
        std::fprintf(stderr, "  %s: as drawn %d face(s) %d control points; Auto %d face(s) %d control points, %g off the sections (limit %g)\n",
                     which.c_str(), asDrawn, heavy, faces, light, far, limit);
        CHECK(faces == 1);
        if (which == "circles" || which == "a_fluid_01 deformable") {
            // One structure already (circles), or as drawn one light face (cubic ellipses): kept exactly.
            CHECK(!has(said, "one structure") && light == heavy && far < 0.01);
            continue;
        }
        CHECK(has(said, "brought to one structure first") && has(said, "Simplify=None lofts them as drawn"));
        CHECK(far <= 1.05 * limit + s.doc.absoluteTolerance());
        if (which == "mixed") {
            // Different kinds: rebuilt within the limit (no lighter than before, at 512 points round).
            CHECK(light <= heavy && has(said, "within"));
            continue;
        }
        // Chains of as many pieces (ellipses' quarter arcs, rounded rectangles' lines and corners): matched piece to
        // piece, exactly.
        CHECK(has(said, "matched piece to piece") && far < 0.01 && light <= 300 && light * 5 <= heavy);
    }
}

// a_fluid_10: envelope style=loose (Loft Style=Loose) split the side into two faces with G1 seams, and what Loose gives was
// not said. Now one face, and the answer says it passes through the first and last sections only, and how far it lies
// off the inner ones (measured).
TEST(loft_59e_loose_says_what_it_gives)
{
    Session s;
    std::vector<dn::ObjectId> ids;
    for (int k = 0; k < 4; ++k) {
        const double a = k * 20.0 * ON_PI / 180, z = k * 12000.0;
        char line[256];
        std::snprintf(line, sizeof line, "Ellipse 0,0,%g %g,%g,%g %g,%g,%g", z, 15000 * std::cos(a), 15000 * std::sin(a), z, -9000 * std::sin(a),
                      9000 * std::cos(a), z);
        CHECK(s.line(line));
        ids.push_back(s.lastId());
    }
    CHECK(loftFaces(s, ids, "Loft Style=Loose") == 1);
    const std::string said = s.all();
    CHECK(has(said, "Loose: the surface passes through the first and last sections only") && has(said, "off them"));
    const auto* b = ON_Brep::Cast(s.last().geometry.get());
    CHECK(b && farthestSection(s, ids, *b) > 1);  // it does miss the inner ones
}

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
std::unique_ptr<ON_Brep> boxB(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                       P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
}  // namespace

// --------------------------------------------------------------------------------------------------- 7. Booleans
// dg_11 (batch 42) and the batch 46 leftovers: a sphere cut at its equator, "could not be joined into a closed solid".
// Not only the equator: any plane cut of a sphere of radius 1000 or more failed (radius 5 and 100 worked). The cut runs
// round the sphere's one face from its seam back to it; splitting the face took the cut's two ends (u 0 and 2 pi, one
// point in space) for one node, because "near in (u, v)" was 1 % of the u and v lengths added, and v (the arc length,
// 31416) dwarfed u (6.28): SplitBrep.cpp's nodeFor now measures each direction against its own length.
TEST(boolean_59e_sphere_cut_by_a_plane)
{
    dn::initOpenNurbs();
    for (double r : {10000.0, 9000.0, 1000.0, 5.0}) {
        Session s;
        char buf[128];
        std::snprintf(buf, sizeof buf, "Sphere 0,0,0 %g", r);
        CHECK(s.line(buf));
        const auto* sph = ON_Brep::Cast(s.last().geometry.get());
        CHECK(sph != nullptr);
        if (!sph) continue;
        for (double z : {0.0, 0.3 * r, -0.5 * r}) {
            auto cutter = boxB(P(-2 * r, -2 * r, -2 * r), P(2 * r, 2 * r, z));
            dn::BooleanResult d = dn::booleanSolids(*sph, *cutter, dn::BooleanOp::Difference, 0.001);
            dn::BooleanResult i = dn::booleanSolids(*sph, *cutter, dn::BooleanOp::Intersection, 0.001);
            const double h = r - z;  // the cap above z
            const double cap = ON_PI * h * h * (3 * r - h) / 3, all = 4 * ON_PI * r * r * r / 3;
            const double vd = d.breps.size() == 1 ? dn::brepVolume(*d.breps[0]).value : -1, vi = i.breps.size() == 1 ? dn::brepVolume(*i.breps[0]).value : -1;
            std::fprintf(stderr, "  sphere r %g cut at z %g: difference %zu (%s) volume %g of %g; intersection %zu volume %g of %g\n", r, z, d.breps.size(),
                         d.error.c_str(), vd, cap, i.breps.size(), vi, all - cap);
            CHECK(d.breps.size() == 1 && d.breps[0]->IsSolid() && d.breps[0]->IsValid() && std::abs(vd - cap) < 0.005 * cap);
            CHECK(i.breps.size() == 1 && i.breps[0]->IsSolid() && std::abs(vi - (all - cap)) < 0.005 * (all - cap));
        }
    }
}

// a_hard_05 (batch 36, fixed by card 37B): a bevelled tower's cutters running past the bevels failed. Checked again over
// cutters of other depths and heights: none fails.
TEST(boolean_59e_cutters_past_bevels)
{
    dn::initOpenNurbs();
    ON_Polyline pl;
    for (const ON_3dPoint& p : {P(1500, 0), P(16500, 0), P(18000, 1500), P(18000, 10500), P(16500, 12000), P(1500, 12000), P(0, 10500), P(0, 1500), P(1500, 0)})
        pl.Append(p);
    std::string why;
    auto tower = dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, 30000), true, 0.001, why);
    CHECK(tower && tower->IsSolid());
    if (!tower) return;
    int tried = 0, failed = 0;
    for (double x0 : {-100.0, -1.0, -3000.0})
        for (double y1 : {25.0, 1499.0, 1500.0, 2000.0})
            for (double y0 : {-10.0, 0.0}) {
                auto c = boxB(P(x0, y0, 9000), P(18000 - x0, y1, 9040));
                dn::BooleanResult r = dn::booleanSolids(*tower, *c, dn::BooleanOp::Difference, 0.001);
                ++tried;
                if (r.breps.size() != 1 || !r.breps[0]->IsSolid() || !r.breps[0]->IsValid()) {
                    ++failed;
                    std::fprintf(stderr, "    bevel cutter x0 %g y %g..%g: %zu (%s)\n", x0, y0, y1, r.breps.size(), r.error.c_str());
                }
            }
    std::fprintf(stderr, "  bevelled tower cutters: %d of %d failed\n", failed, tried);
    CHECK(failed == 0);
}

namespace {
// The footprint rim of a SubD box standing on z = z0: edges with both ends at z0 between a face looking down and one not.
void creaseFootprint(dn::SubDNet& net, double z0)
{
    for (const auto& [e, n] : net.edges()) {
        if (std::abs(net.pts[size_t(e.first)].z - z0) > 1e-6 || std::abs(net.pts[size_t(e.second)].z - z0) > 1e-6) continue;
        const auto fs = net.facesOf(e.first, e.second);
        if (fs.size() != 2) continue;
        const bool down0 = net.normal(fs[0].first).z < -0.9, down1 = net.normal(fs[1].first).z < -0.9;
        if (down0 != down1) net.creases.insert(e);
    }
}
dn::WallResult wallOf(const ON_SubD& s, double t, dn::OffsetMeasure* m = nullptr)
{
    std::string why;
    dn::OffsetMeasure mm;
    auto made = dn::subdOffsetTrue(s, -t, true, m ? m : &mm, &why, true);
    if (!made) {
        std::fprintf(stderr, "    offset failed: %s\n", why.c_str());
        return {};
    }
    std::shared_ptr<const ON_Geometry> g(made.release());
    return dn::thinnestWall(g, 0);
}
ON_BoundingBox limitBox(const ON_SubD& s)
{
    ON_BoundingBox b;
    const ON_Mesh m = dn::subdSurfaceMesh(s, 3);
    for (int i = 0; i < m.VertexCount(); ++i) b.Set(ON_3dPoint(m.m_V[i]), b.IsValid());
    return b;
}
}  // namespace

// 34F / batch 36 (fixed by card 36B): BlendEdge round a tower top whose plan corners are G2 left 8 G1 seams where two
// blends meet. Checked again at two sizes: all G2 (the 8 G0 are the bottom's sharp edges). A plan with arc corners (G1:
// the curvature jumps where line meets arc) leaves G1 seams where the blends meet over those joins: 16, as the plan
// itself is only G1 there; that is the plan, not a fault of the blend.
TEST(blend_59e_tower_top_seams)
{
    struct Case {
        double r, blend;
        bool g2;
    };
    for (const Case c : {Case{5000, 1500, true}, Case{5000, 1500, false}, Case{8000, 4000, true}}) {
        Session s;
        ON_Polyline pl;
        for (const ON_3dPoint& p : {P(0, 0), P(30000, 0), P(30000, 20000), P(0, 20000), P(0, 0)}) pl.Append(p);
        ON_PolylineCurve rect(pl);
        const dn::CornersResult plan = dn::filletCorners(rect, c.r, 0.001, ON_PI / 180, c.g2);
        if (!plan.curve) continue;
        s.doc.clearSelection();
        s.doc.select(s.doc.add(*plan.curve));
        CHECK(s.line("ExtrudeCrv Solid=Yes DeleteInput=Yes 40000"));
        const ON_Brep* b = ON_Brep::Cast(s.last().geometry.get());
        if (!b) continue;
        std::vector<int> top;
        for (int e = 0; e < b->m_E.Count(); ++e)
            if (std::abs(b->m_E[e].PointAt(b->m_E[e].Domain().Mid()).z - 40000) < 1e-6) top.push_back(e);
        const dn::FilletResult r = dn::blendEdges(*b, top, c.blend, 0.001);
        if (!r.brep) {
            std::fprintf(stderr, "  blend r %g d %g g2 %d: failed\n", c.r, c.blend, int(c.g2));
            continue;
        }
        dn::QualityLimits lim;
        lim.distance = 0.01;
        lim.size = r.brep->BoundingBox().Diagonal().Length();
        int g2 = 0, g1 = 0, g0 = 0;
        for (const auto& q : dn::polysurfaceSeams(*r.brep, lim)) {
            if (q.open || !q.measured) continue;
            (q.level == "G2" ? g2 : q.level == "G1" ? g1 : g0)++;
        }
        std::fprintf(stderr, "  blend: plan corners r %g (%s), blend %g: %d G2, %d G1, %d G0, solid %d\n", c.r, c.g2 ? "G2" : "arcs", c.blend, g2, g1, g0,
                     int(r.brep->IsSolid()));
        CHECK(r.brep->IsSolid() && g0 == 8);
        CHECK(c.g2 ? (g1 == 0 && g2 >= 32) : g1 <= 16);
    }
}

// ---------------------------------------------------------------------------------------------------------- 2. Sweep1

// a_fluid_07: the canopy's S path (the task's setup), then its arc section drawn and moved into place: the arc is still
// selected when Sweep1 starts. It took the arc for the rail and skipped the prompt (the canopy came out 62228 x 14000, swept along the arc).
// Now the rail is asked for, the arc stays selected as the cross-section, and the canopy runs the path's 60000.
// SubDSweep1 took it for its path the same way (card 59E-1: one rule, core/commands/LeftSelection.h).
TEST(sweep_59e_leftover_curve_is_not_the_rail)
{
    for (const std::string cmd : {"Sweep1", "SubDSweep1"}) {
        Session s;
        CHECK(s.line("InterpCrv 0,0,6000 15000,4000,6000 30000,0,6000 45000,-4000,6000 60000,0,6000 Enter"));
        const dn::ObjectId path = s.lastId();
        CHECK(s.line("InterpCrv 0,-3000,6000 0,0,6200 0,3000,6000 Enter"));
        const dn::ObjectId arc = s.lastId();
        // Turned or moved into place (as the client did): Move leaves it selected, the last command's result.
        s.doc.setSelection({arc});
        CHECK(s.line("Move 0,0,0 0,0,0.5"));
        CHECK(arc != path && s.doc.isSelected(arc) && !s.doc.isSelected(path) && s.doc.selectionLeftByLastCommand());
        s.said.clear();
        s.run.typed(cmd);
        std::fprintf(stderr, "  %s: %s / %s\n", cmd.c_str(), s.all().c_str(), s.run.prompt().text.c_str());
        CHECK(s.run.active() && has(s.all(), "still selected from the last command"));
        CHECK(has(s.run.prompt().text, cmd == "Sweep1" ? "rail" : "path"));
        CHECK(s.doc.isSelected(arc));
        s.run.input(dn::Input::pickedCurve(path, P(0, 0, 6000)));
        CHECK(s.doc.isSelected(arc));
        s.run.input(dn::Input::enter());                      // the arc as the cross-section
        if (s.run.active()) s.run.input(dn::Input::enter());  // make it
        CHECK(!s.run.active());
        const ON_BoundingBox bb = s.last().geometry->BoundingBox();
        std::fprintf(stderr, "  %s canopy: %g x %g x %g\n", cmd.c_str(), bb.Diagonal().x, bb.Diagonal().y, bb.Diagonal().z);
        CHECK(s.last().id != arc && std::abs(bb.Diagonal().x - 60000) < 600 && bb.Diagonal().y < 16000 && bb.Diagonal().z < 400);
        // A curve selected on purpose is the rail (the path), as before.
        Session t;
        CHECK(t.line("InterpCrv 0,0,0 15000,4000,0 30000,0,0 Enter"));
        const dn::ObjectId p2 = t.lastId();
        t.doc.setSelection({p2});
        t.said.clear();
        t.run.typed(cmd);
        CHECK(t.run.active() && !has(t.all(), "still selected") && has(t.run.prompt().text, "ross-section"));
    }
}

// ------------------------------------------------------------------------------------------------ 4. check fairness
// a_fluid_13: a waisted tower of revolution, each section with at most one inflection, more in all. max_inflections=2
// failed it on the total ("9 inflections summed over 54 sections"); a_fluid_10 the same way with 3. Now max_inflections is
// the most in one section (as documented) and the answer names both counts.
TEST(check_59e_fairness_total_and_per_section)
{
    dn::initOpenNurbs();
    ON_3dPointArray pts;
    for (const ON_3dPoint& p : {P(10000, 0, 0), P(8500, 0, 10000), P(6500, 0, 20000), P(7500, 0, 30000), P(10500, 0, 40000), P(11000, 0, 50000)})
        pts.Append(p);
    ON_NurbsCurve* profile = ON_NurbsCurve::New();
    ON_BezierCurve bz(pts);
    bz.GetNurbForm(*profile);  // one span: an S that bends one way, then the other
    auto* rev = ON_RevSurface::New();
    rev->m_curve = profile;
    rev->m_axis = ON_Line(P(0, 0, 0), P(0, 0, 1));
    rev->m_angle.Set(0, 2 * ON_PI);
    rev->m_t = rev->m_angle;
    std::unique_ptr<ON_Brep> b(ON_BrepRevSurface(rev, false, false));
    CHECK(b != nullptr);
    if (!b) return;
    dn::Document doc;
    const auto id = doc.add(*b);
    auto ask = [&](std::optional<int> most, std::optional<int> total) {
        dn::CheckRequest q;
        q.ids = {id};
        q.checks = {"fairness"};
        q.maxInflections = most;
        q.maxInflectionsTotal = total;
        return dn::runChecks(doc, q);
    };
    const dn::Info r = ask(2, std::nullopt);
    const dn::Info* row = r.get("results") && !r.get("results")->list.empty() ? &r.get("results")->list[0] : nullptr;
    CHECK(row != nullptr);
    if (!row) return;
    const double total = row->get("inflections_total") ? row->get("inflections_total")->number : -1;
    const double most = row->get("most_in_one_section") ? row->get("most_in_one_section")->number : -1;
    const std::string summary = row->get("summary") ? row->get("summary")->text : "";
    std::fprintf(stderr, "  waisted tower: %g in all, at most %g in one section: %s\n", total, most, summary.c_str());
    CHECK(total > 2 && most >= 1 && most <= 2);
    CHECK(row->get("inflections") && row->get("inflections")->number == total);  // the old name kept
    CHECK(row->get("limits") && has(row->get("limits")->text, "max_inflections limits most_in_one_section"));
    CHECK(has(summary, "in all over") && has(summary, "in one section") && has(summary, "within max_inflections 2 (per section"));
    CHECK(r.get("pass") && r.get("pass")->flag);
    const dn::Info r2 = ask(std::nullopt, 2);
    CHECK(r2.get("pass") && !r2.get("pass")->flag);  // more than 2 in all
    const dn::Info r3 = ask(0, std::nullopt);
    CHECK(r3.get("pass") && !r3.get("pass")->flag);  // a section has one
}

// ------------------------------------------------------------------------------------------ 5. SubD thicken, even
// a_org_03: a coarse SubD box 12000 x 9000 x 5000 with only its footprint rim creased, thickened 300 inward as intent
// thicken does (subdOffsetTrue, may subdivide once): the wall was about 120 at the rim corners (asked 260 to 270). The
// rule now: within 5 % of the thickness everywhere (rays along the normals, check wall's measure). An L from blocks
// (a_org_14: 210 thinnest for 300) too.
TEST(subd_59e_thicken_even_on_a_coarse_cage)
{
    for (const char* faces : {"XFaces=1 YFaces=1 ZFaces=1 ", "XFaces=2 YFaces=2 ZFaces=2 "}) {  // the last puts SubDBox's remembered faces back to 2
        Session s;
        CHECK(s.line(std::string("SubDBox ") + faces + "0,0,0 12000,9000,0 5000"));
        const auto* box = ON_SubD::Cast(s.last().geometry.get());
        CHECK(box != nullptr);
        if (!box) continue;
        dn::SubDNet net = dn::subdNet(*box);
        creaseFootprint(net, 0);
        CHECK(net.creases.size() >= 4);
        auto creased = dn::subdOfNet(net, box);
        CHECK(creased != nullptr);
        if (!creased) continue;
        dn::OffsetMeasure m;
        const dn::WallResult w = wallOf(*creased, 300, &m);
        std::fprintf(stderr, "  a_org_03 box %s: wall %g to %g, mean %g (its own measure %s)\n", faces, w.thinnest, w.thickest, w.mean, m.text().c_str());
        CHECK(w.measured && w.thinnest >= 0.95 * 300 && w.thickest <= 1.05 * 300);
    }
    std::vector<dn::Block> L(2);
    L[0].box = ON_BoundingBox(P(0, 0, 0), P(16000, 6000, 5000));
    L[1].box = ON_BoundingBox(P(0, 6000, 0), P(6000, 14000, 5000));
    std::string why;
    dn::SubDNet net = dn::blocksNet(L, 2, &why);
    dn::fitNetToBlocks(net, L, true, &why);
    auto s = dn::subdOfNet(net, nullptr, &why);
    CHECK(s != nullptr);
    if (!s) return;
    const dn::WallResult w = wallOf(*s, 300);
    std::fprintf(stderr, "  a_org_14 L: wall %g to %g, mean %g\n", w.thinnest, w.thickest, w.mean);
    CHECK(w.measured && w.thinnest >= 0.95 * 300 && w.thickest <= 1.05 * 300);
}

// --------------------------------------------------------------------------------------- 6. subd_from_blocks fits
// a_org_12: one block, segments=1, came out at 84 % of it (10074 x 6716 x 4198 of 12000 x 8000 x 5000) and the client
// scaled it by 1.19. The rule now (intent subd_from_blocks, fill by default): the smooth surface spans the blocks' box
// and never lies past the blocks. a_org_14's L: inside at its concave corner (it bulged 330 past it).
TEST(subd_59e_blocks_fit_the_blocks)
{
    for (int seg : {1, 2}) {
        dn::Block b;
        b.box = ON_BoundingBox(P(0, 0, 0), P(12000, 8000, 5000));
        std::string why;
        dn::SubDNet loose = dn::blocksNet({b}, seg, &why);
        dn::SubDNet net = loose;
        const dn::BlocksFit f = dn::fitNetToBlocks(net, {b}, true, &why);
        auto s0 = dn::subdOfNet(loose), s = dn::subdOfNet(net);
        CHECK(s0 && s);
        if (!s0 || !s) continue;
        const ON_BoundingBox b0 = limitBox(*s0), b1 = limitBox(*s);
        std::fprintf(stderr, "  one block, segments %d: unfitted %g x %g x %g, fitted %g x %g x %g (past it %g)\n", seg, b0.Diagonal().x, b0.Diagonal().y,
                     b0.Diagonal().z, b1.Diagonal().x, b1.Diagonal().y, b1.Diagonal().z, f.outsideAfter);
        CHECK(std::abs(b1.Diagonal().x - 12000) < 12 && std::abs(b1.Diagonal().y - 8000) < 8 && std::abs(b1.Diagonal().z - 5000) < 5);
        CHECK(f.outsideAfter < 0.001 * 12000);
    }
    std::vector<dn::Block> L(2);
    L[0].box = ON_BoundingBox(P(0, 0, 0), P(16000, 6000, 5000));
    L[1].box = ON_BoundingBox(P(0, 6000, 0), P(6000, 14000, 5000));
    std::string why;
    dn::SubDNet net = dn::blocksNet(L, 2, &why);
    const dn::BlocksFit f = dn::fitNetToBlocks(net, L, true, &why);
    auto s = dn::subdOfNet(net);
    CHECK(s != nullptr);
    if (!s) return;
    const ON_BoundingBox bb = limitBox(*s);
    std::fprintf(stderr, "  a_org_14 L: past the blocks %g -> %g, box %g x %g x %g\n", f.outsideBefore, f.outsideAfter, bb.Diagonal().x, bb.Diagonal().y,
                 bb.Diagonal().z);
    CHECK(f.outsideAfter < 0.001 * 16000);
    CHECK(std::abs(bb.Diagonal().x - 16000) < 16 && std::abs(bb.Diagonal().y - 14000) < 14 && std::abs(bb.Diagonal().z - 5000) < 5);
}
