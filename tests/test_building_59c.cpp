// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59C (docs/commands/batch59_curved_architecture.md, "59C 曲面体块变成建筑"): Building Rules on the mass itself:
// walls are the mass's own surface per storey (a leaning block's sloped walls, a twisted tower's twisted ones, a round
// plan's curved ones), the roof its own top (a ramp, a dome), SubD and mesh masses, flat panels on curved walls, ramped
// slabs; the node's new inputs; BuildingFromMass and its live redo; schedule and structure on it.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <unistd.h>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/SubD.h"
#include "core/ToolsFiles.h"
#include "core/arch/BuildingForm.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/MassBuilding.h"
#include "core/arch/MassForm.h"
#include "core/arch/Schedule.h"
#include "core/DesignOptions.h"
#include "core/FlowForms.h"
#include "core/nodes/Evaluator.h"
#include "testing.h"

namespace {

namespace ms = dn::arch::mass;
namespace bld = dn::arch::building;
namespace fm = dn::arch::building::form;
using bld::Pt;
using bld::Region;

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
Region rect(double x0, double y0, double x1, double y1) { return Region{{Pt(x0, y0), Pt(x1, y0), Pt(x1, y1), Pt(x0, y1)}, {}}; }
bool verbose() { return std::getenv("DN59C_VERBOSE") != nullptr; }

std::shared_ptr<ms::Form> form(const std::string& ops, Region plan, double H, int storeys, double m = 1)
{
    ms::Request rq;
    rq.m = m, rq.tol = 1e-3 * m;
    for (Pt& p : plan.outer) p = Pt(p.x * m, p.y * m);
    rq.plan = plan, rq.height = H * m, rq.storeys = storeys;
    std::string why;
    auto F = std::make_shared<ms::Form>();
    if (!ms::parseOps(ops, m, rq.ops, why)) {
        F->why = why;
        return F;
    }
    *F = ms::makeForm(rq);
    return F;
}

bld::Input inputOf(const std::shared_ptr<ms::Form>& F, const Region& foot)
{
    bld::Input in;
    in.footprint = foot;
    in.height = F->height;
    for (const auto& p : F->pieces) in.masses.push_back(std::shared_ptr<const ON_Geometry>(F, p.brep.get()));
    return in;
}

int facesOf(const bld::Building& B, bld::Part part, const char* kind = nullptr)
{
    int n = 0;
    for (const auto& p : B.pieces)
        if (p.part == part && p.brep && (!kind || p.kind == kind)) n += p.brep->m_F.Count();
    return n;
}

int facesAll(const bld::Building& B)
{
    int n = 0;
    for (const auto& p : B.pieces)
        if (p.brep) n += p.brep->m_F.Count();
    return n;
}

void say(const bld::Building& B, const char* what)
{
    if (!verbose()) return;
    std::printf("  %s: ok %d why '%s' storeys %zu onMass %d formFacades %d faces %d walls %d glass %d roof %d slope %.3f walkable %d height %.2f\n", what, B.ok, B.why.c_str(),
                B.storeys.size(), B.onMass, B.formFacades, facesAll(B), facesOf(B, bld::Part::Wall), facesOf(B, bld::Part::Glass), facesOf(B, bld::Part::Roof), B.roofSlope, B.walkable,
                B.height);
    for (const auto& w : B.warnings) std::printf("    note: %s\n", w.c_str());
}

// The farthest any vertex of a part stands outside the mass, measured level in its section (~0: inside its surface).
double outside(const bld::Building& B, const std::vector<const ON_Geometry*>& mass, bld::Part part, const char* kind = nullptr)
{
    double worst = 0;
    // The masses cut as meshes (fine), each height once (to 1 mm).
    std::vector<std::shared_ptr<const ON_Geometry>> hold;
    std::vector<const ON_Geometry*> cut;
    for (const ON_Geometry* g : mass) {
        auto c = fm::cutMesh(*g, 1);
        hold.push_back(c);
        cut.push_back(c ? c.get() : g);
    }
    std::map<long long, std::vector<Region>> cache;
    for (const auto& p : B.pieces) {
        if (p.part != part || !p.brep || (kind && p.kind != kind)) continue;
        for (int v = 0; v < p.brep->m_V.Count(); v += 5) {
            const ON_3dPoint q = p.brep->m_V[v].point;
            const long long zk = std::llround(q.z * 1000);
            auto it = cache.find(zk);
            if (it == cache.end()) it = cache.emplace(zk, fm::sections(cut, zk / 1000.0, 1e-4)).first;
            const auto& rs = it->second;
            if (rs.empty()) continue;  // above or below the mass (the lid, the foot)
            if (fm::sections(cut, zk / 1000.0 + 0.005, 1e-4).empty()) continue;  // on the mass's very top: a cut there is unsure
            const Pt c(q.x, q.y);
            bool in = false;
            double d = 1e300;
            for (const Region& g : rs) {
                in = in || g.contains(c);
                d = std::min(d, dn::urban::distToRing(g.outer, c));
            }
            if (!in && d > worst && std::getenv("DN59C_DEBUG")) std::printf("    outside %.4f at %.3f %.3f %.3f storey %d kind %s\n", d, q.x, q.y, q.z, p.storey, p.kind.c_str());
            if (!in) worst = std::max(worst, d);
        }
    }
    return worst;
}

}  // namespace

TEST(building_59c_leaning_block)
{
    // 59A's leaning block: from the 5th storey up it leans 14 degrees east; its east and west walls lean with it.
    auto F = form("lean 14 toward=E from=4", rect(0, 0, 30, 18), 42, 12);
    CHECK(F->ok);
    if (!F->ok) return;
    bld::Rules r;
    r.facade = "windows";  // card 59F: 59C's walls and windows on the mass (the curtain wall: test_curtainwall_59f)
    r.storeys = 12, r.typicalHeight = 3.5, r.groundHeight = 3.5, r.topHeight = 3.5;
    r.detail = "full";
    const auto t0 = std::chrono::steady_clock::now();
    const bld::Building B = bld::build(inputOf(F, rect(0, 0, 30, 18)), r, 0.001);
    const double ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    say(B, "leaning");
    if (verbose()) std::printf("  %.0f ms\n", ms_);
    CHECK(B.ok && B.onMass);
    CHECK(B.storeys.size() == 12);
    CHECK(B.formFacades > 0);
    // The walls follow the lean: none of them stands out of the mass (a vertical prism would).
    std::vector<const ON_Geometry*> mass;
    for (const auto& p : F->pieces) mass.push_back(p.brep.get());
    const double out = outside(B, mass, bld::Part::Wall);
    if (verbose()) std::printf("  walls outside the mass by %.4f\n", out);
    CHECK(out < 0.02);
    // Upright: the old way (each storey an upright prism) pokes out.
    bld::Rules u = r;
    u.walls = "upright";
    bld::Input iu = inputOf(F, rect(0, 0, 30, 18));
    const auto Fp = F;
    iu.planAt = [Fp](double z, Region& o) { return Fp->planAt(z, o); };
    const bld::Building U = bld::build(iu, u, 0.001);
    CHECK(U.ok && !U.onMass);
    CHECK(outside(U, mass, bld::Part::Wall) > 0.3);
}

namespace {

// A closed mesh: an upright round wall 12 m tall (radius 15) with a half-sphere cap: a dome house.
std::shared_ptr<ON_Mesh> domeHouse(int around = 48)
{
    auto m = std::make_shared<ON_Mesh>();
    std::vector<std::pair<double, double>> rings{{15, 0}, {15, 12}};  // radius, height
    for (int k = 1; k < 9; ++k) {
        const double a = k * 10.0 * ON_PI / 180;
        rings.push_back({15 * std::cos(a), 12 + 15 * std::sin(a)});
    }
    for (const auto& [r, z] : rings)
        for (int i = 0; i < around; ++i) {
            const double t = 2 * ON_PI * i / around;
            m->SetVertex(m->VertexCount(), ON_3dPoint(r * std::cos(t), r * std::sin(t), z));
        }
    const int bottom = m->VertexCount(), top = bottom + 1;
    m->SetVertex(bottom, ON_3dPoint(0, 0, 0));
    m->SetVertex(top, ON_3dPoint(0, 0, 27));
    auto at = [&](size_t k, int i) { return int(k) * around + (i % around); };
    for (size_t k = 0; k + 1 < rings.size(); ++k)
        for (int i = 0; i < around; ++i) m->SetQuad(m->FaceCount(), at(k, i), at(k, i + 1), at(k + 1, i + 1), at(k + 1, i));
    for (int i = 0; i < around; ++i) {
        m->SetTriangle(m->FaceCount(), bottom, at(0, i + 1), at(0, i));
        m->SetTriangle(m->FaceCount(), at(rings.size() - 1, i), at(rings.size() - 1, i + 1), top);
    }
    m->ComputeVertexNormals();
    m->Compact();
    return m;
}

bool planar(const ON_Brep& b, int face, double tol)
{
    const ON_BrepFace& f = b.m_F[face];
    const ON_Interval u = f.Domain(0), v = f.Domain(1);
    const ON_3dPoint p0 = f.PointAt(u[0], v[0]), p1 = f.PointAt(u[1], v[0]), p2 = f.PointAt(u[0], v[1]), pm = f.PointAt(u.Mid(), v.Mid());
    ON_Plane pl(p0, p1, p2);
    if (!pl.IsValid()) return true;
    return std::fabs(pl.DistanceTo(pm)) < tol && std::fabs(pl.DistanceTo(f.PointAt(u[1], v[1]))) < tol;
}

// Card 59C2: pieces the document would refuse (not valid breps): a wall left out of the picture.
int invalidPieces(const bld::Building& B)
{
    int n = 0;
    for (const auto& p : B.pieces)
        if (p.brep && !p.brep->IsValid()) {
            if (verbose()) std::printf("  not valid: %s storey %d %s\n", bld::partName(p.part), p.storey, p.kind.c_str());
            ++n;
        }
    return n;
}

// Faces looking up (a roof) larger than `area`.
int upFaces(const bld::Building& B, double area)
{
    int n = 0;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Roof && p.kind == "roof" && p.brep)
            for (int f = 0; f < p.brep->m_F.Count(); ++f) {
                const ON_BrepFace& F = p.brep->m_F[f];
                ON_3dVector N = F.NormalAt(F.Domain(0).Mid(), F.Domain(1).Mid());
                if (F.m_bRev) N = -N;
                const ON_BoundingBox fb = F.BoundingBox();  // its plan's box: enough to tell a roof from a sliver
                if (N.z > 0.6 && (fb.m_max.x - fb.m_min.x) * (fb.m_max.y - fb.m_min.y) > area) ++n;
            }
    return n;
}

int curvedGlass(const bld::Building& B)
{
    int n = 0;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Glass && p.brep)
            for (int f = 0; f < p.brep->m_F.Count(); ++f) n += planar(*p.brep, f, 1e-4) ? 0 : 1;
    return n;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& s) { said.push_back(s); });
        player.onMessage([this](const std::string& s) { said.push_back(s); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        dn::setHistoryMessages([this](const std::string& s) { said.push_back(s); });
    }
    ~Session() { dn::setHistoryMessages(nullptr); }
    std::string line(const std::string& text)
    {
        const size_t from = said.size();
        player.play(dn::commandFileLines(text), "test");
        std::string out;
        for (size_t i = from; i < said.size(); ++i) out += said[i] + "\n";
        if (verbose()) std::printf("> %s\n%s", text.c_str(), out.c_str()), std::fflush(stdout);
        return out;
    }
};

}  // namespace

TEST(building_59c_twisted_tower)
{
    // 59A's twisted tower: a 26 m square with 3 m rounded corners, 90 degrees over its height, tapering to 0.8.
    auto F = form("round 3; twist 90; taper 0.8", rect(0, 0, 26, 26), 60, 16);
    CHECK(F->ok);
    if (!F->ok) return;
    bld::Rules r;
    r.facade = "windows";  // card 59F: 59C's walls and windows on the mass (the curtain wall: test_curtainwall_59f)
    r.storeys = 16, r.groundHeight = r.typicalHeight = r.topHeight = 3.75;
    r.detail = "full";
    const auto t0 = std::chrono::steady_clock::now();
    const bld::Building B = bld::build(inputOf(F, rect(0, 0, 26, 26)), r, 0.001);
    const double ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    say(B, "twisted");
    if (verbose()) std::printf("  %.0f ms\n", ms_);
    CHECK(B.ok && B.onMass && B.storeys.size() == 16);
    // Every facade is twisted or curved: none built upright. Card 59C2: its 3 m rounds are no corners: each storey one
    // facade wrapped all the way round (not one every 45 degrees), calm by default (ribbons, no balconies).
    CHECK(B.formFacades >= 16 && B.formFacades <= 16 * 2);
    CHECK(facesOf(B, bld::Part::Balcony) == 0);
    CHECK(invalidPieces(B) == 0);
    std::vector<const ON_Geometry*> mass;
    for (const auto& p : F->pieces) mass.push_back(p.brep.get());
    const double out = outside(B, mass, bld::Part::Wall);
    if (verbose()) std::printf("  walls outside by %.4f\n", out);
    CHECK(out < 0.03);
    CHECK(outside(B, mass, bld::Part::Glass) < 0.03);
    // Light enough to turn.
    CHECK(facesAll(B) < 120000);
}

TEST(building_59c_ramp_roof_house)
{
    // A ramp-roofed house: 16 x 30, rising north at 1:12 from 4 m: its own top is the roof, walkable, with railings
    // along it; the side walls stand upright with their tops following the slope.
    auto F = form("ramp 1:12 toward=N low=4", rect(0, 0, 16, 30), 6.5, 2);
    CHECK(F->ok);
    if (!F->ok) return std::printf("    %s\n", F->why.c_str()), void();
    bld::Rules r;
    r.facade = "windows";  // card 59F: 59C's walls and windows on the mass (the curtain wall: test_curtainwall_59f)
    r.groundHeight = r.typicalHeight = r.topHeight = 3.0;
    r.detail = "full";
    const bld::Building B = bld::build(inputOf(F, rect(0, 0, 16, 30)), r, 0.001);
    say(B, "ramp house");
    CHECK(B.ok && B.onMass);
    CHECK(B.roofSlope > 0.07 && B.roofSlope < 0.095);
    CHECK(B.walkable);
    CHECK(facesOf(B, bld::Part::Roof, "railing") > 0);
    CHECK(facesOf(B, bld::Part::Roof, "roof") > 0);
    // Card 59C2: the walkable roof is one surface (its top face as one slab), not bands 3 m apart.
    if (verbose()) std::printf("  up faces %d\n", upFaces(B, 30.0));
    CHECK(upFaces(B, 30.0) == 1);
    CHECK(invalidPieces(B) == 0);
    std::vector<const ON_Geometry*> mass;
    for (const auto& p : F->pieces) mass.push_back(p.brep.get());
    CHECK(outside(B, mass, bld::Part::Wall) < 0.03);
    CHECK(outside(B, mass, bld::Part::Roof, "roof") < 0.03);
    // Card 59G: railings along the whole open edge (the sides and both ends), standing over the roof: in plan inside
    // the footprint (a railing over the low end stands above the mass there, so the cut test does not apply).
    double worstOut = 0;
    int railFaces = 0;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Roof && p.kind == "railing" && p.brep)
            for (int v = 0; v < p.brep->m_V.Count(); ++v) {
                const ON_3dPoint q = p.brep->m_V[v].point;
                worstOut = std::max({worstOut, -q.x, q.x - 16, -q.y, q.y - 30});
                ++railFaces;
            }
    CHECK(railFaces > 0 && worstOut < 0.05);
    CHECK(outside(B, mass, bld::Part::Slab) < 0.03);
}

TEST(building_59c_pixel_cells_one_building)
{
    // A pixel block's cells (one box each) given together: one building, terraces where cells are taken out.
    auto F = form("pixel 6 rule=random share=0.2 seed=5", rect(0, 0, 36, 12), 18, 6);
    CHECK(F->ok && F->pieces.size() > 20);
    if (!F->ok) return;
    bld::Rules r;
    r.facade = "windows";  // card 59F: 59C's walls and windows on the mass (the curtain wall: test_curtainwall_59f)
    r.groundHeight = r.typicalHeight = r.topHeight = 3.0;
    r.detail = "simple";
    const bld::Building B = bld::build(inputOf(F, rect(0, 0, 36, 12)), r, 0.001);
    say(B, "pixel");
    CHECK(B.ok && B.onMass && B.storeys.size() >= 5);
    CHECK(B.formFacades == 0);  // cells are boxes: every wall upright
    CHECK(facesOf(B, bld::Part::Roof, "parapet") > 0);  // round the terraces where cells are taken out
    std::vector<const ON_Geometry*> mass;
    for (const auto& p : F->pieces) mass.push_back(p.brep.get());
    CHECK(outside(B, mass, bld::Part::Wall) < 0.03);
}

TEST(building_59c_subd_blob_and_mesh_dome)
{
    // A SubD blob (a 40 x 28 x 20 box made smooth): the SubD itself is the mass; curved walls, its top a roof of bands
    // and a lid; the low part under the top counted apart.
    const ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(40, 0, 0), ON_3dPoint(40, 28, 0), ON_3dPoint(0, 28, 0),
                             ON_3dPoint(0, 0, 20), ON_3dPoint(40, 0, 20), ON_3dPoint(40, 28, 20), ON_3dPoint(0, 28, 20)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    std::shared_ptr<const ON_Geometry> blob(dn::subdFromBrep(*box, false).release());
    CHECK(blob != nullptr);
    if (!blob) return;
    const ON_BoundingBox bb = fm::cutBox(*blob);
    bld::Input in;
    auto foot = fm::sections({blob.get()}, bb.m_min.z + 0.5, 0.001);
    CHECK(!foot.empty());
    if (foot.empty()) return;
    in.footprint = foot[0], in.z0 = bb.m_min.z, in.height = bb.m_max.z - bb.m_min.z, in.masses = {blob};
    bld::Rules r;
    r.facade = "windows";  // card 59F: 59C's walls and windows on the mass (the curtain wall: test_curtainwall_59f)
    r.groundHeight = r.typicalHeight = r.topHeight = 4.0;
    r.detail = "full";
    r.function = "office";
    const bld::Building B = bld::build(in, r, 0.001);
    say(B, "subd blob");
    CHECK(B.ok && B.onMass && B.storeys.size() >= 2);
    CHECK(B.formFacades > 0);
    CHECK(facesOf(B, bld::Part::Roof, "roof") > 0);
    CHECK(outside(B, {blob.get()}, bld::Part::Wall) < 0.05);
    if (verbose())
        for (auto pt : {bld::Part::Slab, bld::Part::Roof, bld::Part::Glass, bld::Part::Frame, bld::Part::Canopy, bld::Part::Core})
            std::printf("  blob part %s outside by %.3f\n", bld::partName(pt), outside(B, {blob.get()}, pt));
    CHECK(outside(B, {blob.get()}, bld::Part::Slab) < 0.08);
    CHECK(outside(B, {blob.get()}, bld::Part::Roof) < 0.08);
    // Flat windows by default on the curved walls: every glass pane planar but those whose sag is over 5 cm (card 59C2:
    // they follow the wall, and the answer says how many); Follow bends them all with the wall.
    if (verbose()) std::printf("  curved glass %d follow panes %d\n", curvedGlass(B), B.followPanes);
    CHECK(curvedGlass(B) <= B.followPanes);
    CHECK(invalidPieces(B) == 0);
    bld::Rules f = r;
    f.panels = "follow";
    const bld::Building Bf = bld::build(in, f, 0.001);
    CHECK(Bf.ok && curvedGlass(Bf) > 0);
    // A closed mesh (a round wall under a half-sphere): its round walls curved, the dome its roof.
    auto dome = domeHouse();
    CHECK(dome->IsClosed());
    bld::Input im;
    auto mf = fm::sections({dome.get()}, 0.5, 0.001);
    CHECK(!mf.empty());
    if (mf.empty()) return;
    im.footprint = mf[0], im.z0 = 0, im.height = 27, im.masses = {dome};
    bld::Rules rm;
    rm.facade = "windows";  // card 59F: 59C's walls and windows on the mass (the curtain wall: test_curtainwall_59f)
    rm.groundHeight = rm.typicalHeight = rm.topHeight = 3.5;
    rm.detail = "full";
    const bld::Building M = bld::build(im, rm, 0.001);
    say(M, "mesh dome");
    CHECK(M.ok && M.onMass && M.storeys.size() >= 3);
    CHECK(facesOf(M, bld::Part::Roof, "roof") > 0);
    CHECK(outside(M, {dome.get()}, bld::Part::Wall) < 0.05);
    CHECK(curvedGlass(M) <= M.followPanes);
}

TEST(building_59c_rules_words_and_ramped_slabs)
{
    auto F = form("lean 10 toward=N", rect(0, 0, 20, 14), 21, 6);
    CHECK(F->ok);
    if (!F->ok) return;
    bld::Rules r;
    r.facade = "windows";  // card 59F: 59C's walls and windows on the mass (the curtain wall: test_curtainwall_59f)
    r.walls = "slanted";
    CHECK(has(bld::build(inputOf(F, rect(0, 0, 20, 14)), r, 0.001).why, "Walls must be true or upright"));
    r.walls = "true", r.panels = "bent";
    CHECK(has(bld::build(inputOf(F, rect(0, 0, 20, 14)), r, 0.001).why, "Panels must be flat or follow"));
    // Ramped slabs: each slab tilted 1:20 rising east.
    r.panels = "flat", r.ramp = 0.05, r.rampToward = "E", r.detail = "simple";
    const bld::Building B = bld::build(inputOf(F, rect(0, 0, 20, 14)), r, 0.001);
    CHECK(B.ok);
    bool tilted = false;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Slab && p.kind == "floor" && p.brep && p.storey == 2) {
            ON_BoundingBox b = p.brep->BoundingBox();
            tilted = b.m_max.z - b.m_min.z > 0.3 + 0.05 * 10;  // the slab's thickness and the rise over its width
        }
    CHECK(tilted);
    r.rampToward = "uphill";
    CHECK(has(bld::build(inputOf(F, rect(0, 0, 20, 14)), r, 0.001).why, "Ramp Toward"));
}

TEST(building_59c_command_live_schedule_structure)
{
    // BuildingFromMass on a leaning block made by MassForm, in metres: the building, 51A's floors (hidden) for the
    // schedule, a regular frame + skin; the mass changed: refresh makes it again with the same options.
    Session s;
    s.doc.setUnits(ON::LengthUnitSystem::Meters);
    s.line("Rectangle 0,0,0 30,18,0");
    s.line("SelLast");
    std::string said = s.line("MassForm Ops=lean=12,toward=E,from=3 Height=31.5 StoreyHeight=3.5 DeleteInput=Yes Enter");
    CHECK(has(said, "MassForm: 1 pieces"));
    dn::ObjectId mass = 0;
    for (const auto& o : s.doc.objects())
        if (ON_Brep::Cast(o.geometry.get())) mass = o.id;
    CHECK(mass != 0);
    s.doc.setSelection({mass});
    said = s.line("BuildingFromMass Enter");
    CHECK(has(said, "BuildingFromMass:") && has(said, "storeys") && has(said, "the walls are the mass's own surface"));
    CHECK(has(said, "Structure:"));
    int pieces = 0, floorsHidden = 0;
    for (const auto& o : s.doc.objects()) {
        for (const auto& [k, v] : o.userStrings)
            if (k == "mass.building.run") ++pieces;
        if (o.layer >= 0 && s.doc.layers()[size_t(o.layer)].name == "Floor areas") ++floorsHidden;
    }
    CHECK(pieces > 20);
    CHECK(floorsHidden > 0);
    // 51B's schedule reads the floors; 52C's structure is there.
    const auto T = dn::arch::schedule::compute(s.doc);
    CHECK(T.floors.size() >= 8);
    CHECK(T.gfa > 3000);
    CHECK(!T.structure.empty());
    CHECK(dn::arch::massbuilding::stale(s.doc).empty());
    // The mass made taller: stale, and made again (more storeys).
    const dn::Object* mo = s.doc.find(mass);
    std::unique_ptr<ON_Geometry> taller(mo->geometry->Duplicate());
    ON_Xform sc = ON_Xform::ScaleTransformation(ON_Plane::World_xy, 1, 1, 1.35);
    taller->Transform(sc);
    s.doc.beginUndo("taller");
    s.doc.replace(mass, *taller);
    s.doc.endUndo();
    CHECK(dn::arch::massbuilding::stale(s.doc).size() == 1);
    std::string r;
    s.doc.beginUndo("follow");
    CHECK(dn::arch::massbuilding::refresh(s.doc, &r) == 1);
    s.doc.endUndo();
    if (verbose()) std::printf("  refresh: %s\n", r.c_str());
    CHECK(has(r, "follows the mass"));
    CHECK(dn::arch::massbuilding::stale(s.doc).empty());
    const auto T2 = dn::arch::schedule::compute(s.doc);
    CHECK(T2.floors.size() > T.floors.size());
    // Wrong words are said.
    s.doc.setSelection({mass});
    said = s.line("BuildingFromMass Walls=Slanted Escape");
    CHECK(has(said, "Walls is one of: True, Upright"));
    s.doc.setSelection({});
    said = s.line("BuildingFromMass Enter Escape");
    CHECK(has(said, "select a mass"));
}

TEST(building_59c_design_options)
{
    // A mass in option A of a group: its building goes into option A; only the primary option is counted.
    Session s;
    s.doc.setUnits(ON::LengthUnitSystem::Meters);
    s.line("Box 0,0,0 24,16,0 21");
    dn::ObjectId mass = s.doc.objects().back().id;
    std::string why;
    s.doc.beginUndo("options");
    CHECK(dn::options::put(s.doc, "Tower", "A", {mass}, &why) == 1);
    s.doc.endUndo();
    s.doc.setSelection({mass});
    const std::string said = s.line("BuildingFromMass Structure=None Enter");
    CHECK(has(said, "in the design option Tower A"));
    const auto set = dn::options::read(s.doc);
    int inA = 0, shared = 0;
    for (const auto& o : s.doc.objects()) {
        if (o.name.rfind("Building /", 0) != 0) continue;  // the pieces (levels are shared by every scheme)
        (dn::options::whereIs(s.doc, set, o).shared() ? shared : inA)++;
    }
    CHECK(inA > 10 && shared == 0);
    const auto T = dn::arch::schedule::compute(s.doc);
    CHECK(T.floors.size() >= 5);
    // Option B primary: A's building is not counted.
    s.doc.beginUndo("B");
    dn::options::addOption(s.doc, "Tower", "B");
    CHECK(dn::options::setPrimary(s.doc, "Tower", "B", &why));
    s.doc.endUndo();
    CHECK(dn::arch::schedule::compute(s.doc).floors.empty());
}

TEST(building_59c_node_subd_and_walls_input)
{
    // The Building Rules node takes a SubD mass; Walls=upright makes upright storeys; a wrong word is said.
    const ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(30, 0, 0), ON_3dPoint(30, 22, 0), ON_3dPoint(0, 22, 0),
                             ON_3dPoint(0, 0, 16), ON_3dPoint(30, 0, 16), ON_3dPoint(30, 22, 16), ON_3dPoint(0, 22, 16)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    std::shared_ptr<const ON_Geometry> blob(dn::subdFromBrep(*box, false).release());
    dn::Document model;
    model.setUnits(ON::LengthUnitSystem::Meters);
    dn::nodes::Graph g;
    const dn::nodes::NodeId n = g.add("arch.building");
    CHECK(g.setValue(n, "Masses", dn::nodes::Data{dn::nodes::Value::geometry(blob)}));
    CHECK(g.setValue(n, "Detail", dn::nodes::Data{dn::nodes::Value::text("simple")}));
    dn::nodes::EvalContext ctx;
    ctx.model = &model;
    {
        dn::nodes::Evaluator ev(g);
        ev.runAll(ctx);
    }
    const auto* st = g.state(n);
    CHECK(st && st->error.empty());
    if (st && !st->error.empty()) std::printf("    %s\n", st->error.c_str());
    if (st && st->error.empty()) {
        CHECK(!st->outputs[1].empty());                                       // walls
        CHECK(st->outputs[12].size() == 1 && *st->outputs[12][0].asInteger() >= 3);  // storeys
    }
    CHECK(g.setValue(n, "Walls", dn::nodes::Data{dn::nodes::Value::text("sideways")}));
    {
        dn::nodes::Evaluator ev(g);
        ev.runAll(ctx);
    }
    st = g.state(n);
    CHECK(st && has(st->error, "Walls is true"));
    CHECK(g.setValue(n, "Walls", dn::nodes::Data{dn::nodes::Value::text("upright")}));
    {
        dn::nodes::Evaluator ev(g);
        ev.runAll(ctx);
    }
    st = g.state(n);
    CHECK(st && st->error.empty());
}

TEST(building_59c_flow_loft_mass)
{
    // 59B's FlowLoft (a rectangle, an ellipse 12 m up, a circle 26 m up): one smooth face; the walls follow it.
    ON_Polyline pl;
    for (const auto& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(30, 0, 0), ON_3dPoint(30, 18, 0), ON_3dPoint(0, 18, 0), ON_3dPoint(0, 0, 0)}) pl.Append(p);
    ON_PolylineCurve rc(pl);
    ON_Ellipse el(ON_Plane(ON_3dPoint(15, 9, 12), ON_3dVector::XAxis, ON_3dVector::YAxis), 14, 8);
    ON_NurbsCurve ec;
    el.GetNurbForm(ec);
    ON_ArcCurve cc(ON_Circle(ON_Plane(ON_3dPoint(16, 10, 26), ON_3dVector::XAxis, ON_3dVector::YAxis), 5));
    dn::flow::FlowLoftOptions fo;
    auto L = dn::flow::flowLoft({&rc, &ec, &cc}, fo, 0.001);
    CHECK(L.brep != nullptr);
    if (!L.brep) return std::printf("    %s\n", L.error.c_str()), void();
    std::shared_ptr<const ON_Geometry> g(L.brep.release());
    bld::Input in;
    const ON_BoundingBox gb = g->BoundingBox();
    auto cm0 = fm::cutMesh(*g, 1);
    auto foot = fm::sections({cm0 ? cm0.get() : g.get()}, gb.m_min.z + 0.5, 0.001);
    if (verbose()) std::printf("  loft box %.1f..%.1f solid %d mesh %d\n", gb.m_min.z, gb.m_max.z, ON_Brep::Cast(g.get())->IsSolid(), cm0 != nullptr);
    CHECK(!foot.empty());
    if (foot.empty()) return;
    in.footprint = foot[0], in.z0 = gb.m_min.z, in.height = gb.m_max.z - gb.m_min.z, in.masses = {g};
    bld::Rules r;
    r.facade = "windows";  // card 59F: 59C's walls and windows on the mass (the curtain wall: test_curtainwall_59f)
    r.groundHeight = r.typicalHeight = r.topHeight = 3.0;
    r.detail = "full";
    const bld::Building B = bld::build(in, r, 0.001);
    say(B, "flow loft");
    if (std::getenv("DN59C_DEBUG"))
        for (const auto& p : B.pieces)
            if (p.brep && (p.part == bld::Part::Wall || p.part == bld::Part::Frame || p.part == bld::Part::Glass)) {
                ON_wString log;
                ON_TextLog tl(log);
                const bool ok = p.brep->IsValid(&tl);
                double mt = 0;
                for (int k = 0; k < p.brep->m_E.Count(); ++k) mt = std::max(mt, p.brep->m_E[k].m_tolerance);
                std::printf("  piece %s storey %d faces %d valid %d tol %.4f %s\n", bld::partName(p.part), p.storey, p.brep->m_F.Count(), ok, mt, ok ? "" : ON_String(log).Array() ? std::string(ON_String(log).Array()).substr(0, 300).c_str() : "");
            }
    CHECK(B.ok && B.onMass && B.formFacades > 0);
    CHECK(outside(B, {g.get()}, bld::Part::Wall) < 0.05);
    CHECK(outside(B, {g.get()}, bld::Part::Slab) < 0.08);
    CHECK(outside(B, {g.get()}, bld::Part::Glass) < 0.08);
    CHECK(invalidPieces(B) == 0);
    {
        // Card 59C2: the ellipse-to-circle part is a smooth ring: one facade wrapped round, not one every 45 degrees.
        auto cm = fm::cutMesh(*g, 1);
        const fm::Band b = fm::band({cm.get()}, 15, 18, 0.001, 1);
        CHECK(b.rings.size() == 1);
        if (!b.rings.empty()) {
            CHECK(b.rings[0].facades.size() == 1);
            if (!b.rings[0].facades.empty()) CHECK(b.rings[0].facades[0].curved && b.rings[0].facades[0].L > 40);
        }
    }
    {
        // The same in millimetres (the app's default): the same building, a thousand times larger numbers.
        std::shared_ptr<ON_Geometry> gm(g->Duplicate());
        gm->Transform(ON_Xform::DiagonalTransformation(1000));
        bld::Input im = in;
        im.masses = {gm};
        for (Pt& p : im.footprint.outer) p = Pt(p.x * 1000, p.y * 1000);
        im.z0 *= 1000, im.height *= 1000;
        bld::Rules rm = r;
        rm.unit = 1000;
        const bld::Building M = bld::build(im, rm, 0.001);
        say(M, "flow loft mm");
        CHECK(M.ok && M.storeys.size() == B.storeys.size() && std::abs(M.formFacades - B.formFacades) <= 6);
        CHECK(outside(M, {gm.get()}, bld::Part::Wall) < 50);
    }
    if (std::getenv("DN59C_DEBUG")) {
        auto cm = fm::cutMesh(*g, 1);
        const fm::Band b = fm::band({cm.get()}, 9, 12, 0.001, 1);
        for (const auto& rb : b.rings) {
            std::printf("  ring corners %zu matched %d facades %zu\n", rb.corners.size(), rb.matched, rb.facades.size());
            for (const auto& f : rb.facades) std::printf("    kind %d curved %d roof %d L %.2f slope %.1f\n", int(f.kind), f.curved, f.roofLike, f.L, f.slope * 180 / ON_PI);
        }
    }
}

TEST(building_59c_debug_bands)
{
    if (!std::getenv("DN59C_DEBUG")) return;
    if (std::getenv("DN59C_LEAK")) {
        auto F = form("round 3; twist 90; taper 0.8", rect(0, 0, 26, 26), 90, 24);
        for (int k = 0; k < 8; ++k) {
            bld::Rules r;
            r.facade = "windows";  // card 59F: 59C's walls and windows on the mass (the curtain wall: test_curtainwall_59f)
            r.detail = "full";
            const bld::Building B = bld::build(inputOf(F, rect(0, 0, 26, 26)), r, 0.001);
            std::printf("round %d faces %d\n", k, facesAll(B));
            std::fflush(stdout);
            std::system(("ps -o rss= -p " + std::to_string(getpid())).c_str());
        }
        return;
    }
    for (const char* ops : {"round 3; twist 90; taper 0.8", "ramp 1:12 toward=N low=4"}) {
        auto F = std::string(ops).find("ramp") != std::string::npos ? form(ops, rect(0, 0, 16, 30), 6.5, 2) : form(ops, rect(0, 0, 26, 26), 60, 16);
        std::vector<const ON_Geometry*> mass;
        for (const auto& p : F->pieces) mass.push_back(p.brep.get());
        const double z0 = std::string(ops).find("ramp") != std::string::npos ? 3 : 30;
        const auto t0 = std::chrono::steady_clock::now();
        const fm::Band b = fm::band(mass, z0, z0 + 3, 0.001, 1);
        std::printf("%s: band %.0f ms, rings %zu\n", ops, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), b.rings.size());
        for (const auto& rb : b.rings) {
            std::printf("  ring hole %d matched %d corners %zu facades %zu\n", rb.hole, rb.matched, rb.corners.size(), rb.facades.size());
            for (const auto& f : rb.facades)
                std::printf("    kind %d curved %d roofLike %d L %.2f slope %.1f pts %zu levels %zu turn %.1f\n", int(f.kind), f.curved, f.roofLike, f.L, f.slope * 180 / ON_PI,
                            f.pts.empty() ? 0 : f.pts[0].size(), f.zs.size(), f.turn * 180 / ON_PI);
        }
        const auto foot = fm::sections(mass, z0 + 0.01, 0.001);
        for (const auto& g : foot) std::printf("  foot ring %zu pts\n", g.outer.size());
    }
}
