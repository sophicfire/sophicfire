// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59F (docs/commands/batch59_curved_architecture.md, "59F 幕墙"): curtain walls as the default facade of tall,
// large, public and curved buildings: the Auto rule, mullions at a module along the true surface, transoms at the slab
// and mid-storey, spandrels, the panels counted by 52D's flatness rule, the curvature grid and planarize, the stick
// look, fins and the double skin, a lighter display than 59C2's curved ribbon frames; BuildingFromMass, the schedule's
// curtain wall row, the 52D card's panels and the component record; cores and stairs that stay inside a tapering mass
// and the check that says what stands out.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FlowForms.h"
#include "core/History.h"
#include "core/Meshing.h"
#include "core/StructureLayoutDoc.h"
#include "core/StructureQuick.h"
#include "core/SubD.h"
#include "core/ToolsFiles.h"
#include "core/arch/BuildingForm.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/CurtainWall.h"
#include "core/arch/MassBuilding.h"
#include "core/arch/MassForm.h"
#include "core/arch/Schedule.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

namespace ms = dn::arch::mass;
namespace bld = dn::arch::building;
namespace fm = dn::arch::building::form;
using bld::Pt;
using bld::Region;

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
Region rect(double x0, double y0, double x1, double y1) { return Region{{Pt(x0, y0), Pt(x1, y0), Pt(x1, y1), Pt(x0, y1)}, {}}; }
bool verbose() { return std::getenv("DN59F_VERBOSE") != nullptr; }

std::shared_ptr<ms::Form> form(const std::string& ops, Region plan, double H, int storeys)
{
    ms::Request rq;
    rq.m = 1, rq.tol = 1e-3;
    rq.plan = plan, rq.height = H, rq.storeys = storeys;
    std::string why;
    auto F = std::make_shared<ms::Form>();
    if (!ms::parseOps(ops, 1, rq.ops, why)) {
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

int faces(const bld::Building& B, bld::Part part, const char* kind = nullptr)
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

int invalid(const bld::Building& B)
{
    int n = 0;
    for (const auto& p : B.pieces)
        if (p.brep && !p.brep->IsValid()) ++n;
    return n;
}

// The display mesh's triangles (the render mesh a view would make), over every piece.
long long meshFaces(const bld::Building& B)
{
    long long n = 0;
    for (const auto& p : B.pieces) {
        if (!p.brep) continue;
        const dn::DisplayMesh dm = dn::meshBrep(*p.brep, dn::displaySettings(*p.brep));
        n += (long long)dm.faces.size();
    }
    return n;
}

void say(const bld::Building& B, const char* what)
{
    if (!verbose()) return;
    std::printf("  %s: ok %d why '%s' storeys %zu facade %s (%s) panels %d flat %d bent %d curved %d grid %s glass %.0f m2 faces %d\n", what, B.ok, B.why.c_str(),
                B.storeys.size(), B.facade.c_str(), B.facadeWhy.c_str(), B.curtain.panels, B.curtain.flat, B.curtain.coldBent, B.curtain.curved, B.curtain.grid.c_str(),
                B.curtain.glassArea, facesAll(B));
    for (const auto& w : B.warnings) std::printf("    note: %s\n", w.c_str());
}

std::string digest(const bld::Building& B)
{
    // A cheap print of the geometry (vertex sums per piece).
    double s = 0;
    long long nv = 0;
    for (const auto& p : B.pieces)
        if (p.brep)
            for (int v = 0; v < p.brep->m_V.Count(); ++v) {
                const ON_3dPoint& q = p.brep->m_V[v].point;
                s += q.x * q.x * 1.3 + q.y * q.y * 1.7 + q.z * 2.1;
                ++nv;
            }
    char b[96];
    std::snprintf(b, sizeof b, "%zu/%lld/%.6f", B.pieces.size(), nv, s);
    return b;
}

// The farthest a curtain wall vertex stands from the mass's surface, level, in its section (inside or outside).
double offSurface(const bld::Building& B, const std::vector<const ON_Geometry*>& mass, const char* kind)
{
    std::vector<std::shared_ptr<const ON_Geometry>> hold;
    std::vector<const ON_Geometry*> cut;
    for (const ON_Geometry* g : mass) {
        auto c = fm::cutMesh(*g, 1);
        hold.push_back(c);
        cut.push_back(c ? c.get() : g);
    }
    std::map<long long, std::vector<Region>> cache;
    double worst = 0;
    for (const auto& p : B.pieces) {
        if (!p.brep || p.kind != kind) continue;
        for (int v = 0; v < p.brep->m_V.Count(); v += 3) {
            const ON_3dPoint q = p.brep->m_V[v].point;
            const long long zk = std::llround(q.z * 100);
            auto it = cache.find(zk);
            if (it == cache.end()) it = cache.emplace(zk, fm::sections(cut, zk / 100.0, 1e-4)).first;
            if (it->second.empty()) continue;
            double d = 1e300;
            for (const Region& g : it->second) d = std::min(d, dn::urban::distToRing(g.outer, Pt(q.x, q.y)));
            bool inside = false;
            for (const Region& g : it->second) inside = inside || g.contains(Pt(q.x, q.y));
            if (d > worst && verbose()) std::printf("    off %.3f %s at %.2f %.2f %.2f storey %d\n", d, inside ? "in" : "out", q.x, q.y, q.z, p.storey);
            worst = std::max(worst, d);
        }
    }
    return worst;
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

std::string userString(const dn::Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

}  // namespace

TEST(curtainwall_59f_auto_rule)
{
    auto run = [](int storeys, const std::string& fn, const std::string& facade = "auto", const std::string& window = "auto") {
        bld::Input in;
        in.footprint = rect(0, 0, 30, 16);
        in.storeys = storeys;
        bld::Rules r;
        r.function = fn, r.facade = facade, r.window = window;
        return bld::build(in, r, 1e-6);
    };
    // Small homes: windows, exactly as before 59F.
    const bld::Building small = run(6, "residential");
    CHECK(small.ok && small.facade == "windows" && small.curtain.panels == 0);
    CHECK(digest(small) == digest(run(6, "residential", "windows")));
    // Tall, offices, public buildings: a curtain wall.
    const bld::Building tall = run(12, "residential");
    CHECK(tall.ok && tall.facade == "curtainwall" && has(tall.facadeWhy, "12 storeys") && tall.curtain.panels > 0);
    const bld::Building office = run(4, "office");
    CHECK(office.ok && office.facade == "curtainwall" && office.facadeWhy == "offices");
    const bld::Building museum = run(3, "museum");
    CHECK(museum.ok && museum.facade == "curtainwall" && museum.facadeWhy == "a public building" && museum.function == "public");
    // A window type asked for keeps windows; Facade says otherwise either way.
    CHECK(run(12, "residential", "auto", "punched").facade == "windows");
    CHECK(run(12, "residential", "windows").facade == "windows");
    CHECK(run(3, "residential", "curtainwall").facade == "curtainwall");
    CHECK(run(3, "residential", "Curtain Wall").facade == "curtainwall");
    const bld::Building bad = run(3, "residential", "glassy");
    CHECK(!bad.ok && has(bad.why, "Facade must be auto, curtainwall or windows"));
    // A box on the old path: every panel flat.
    CHECK(tall.curtain.coldBent == 0 && tall.curtain.curved == 0 && tall.curtain.flat == tall.curtain.panels);
    say(tall, "12 storeys");
}

TEST(curtainwall_59f_office_tower_box)
{
    // A 30-storey office tower, 42 x 30 m: mullions 1.5 m apart (42 / 1.5 = 28 bays, 30 / 1.5 = 20), a spandrel at every
    // slab, transoms at the spandrel's top and mid-storey, the parapet as the curtain wall's top band.
    bld::Input in;
    in.footprint = rect(0, 0, 42, 30);
    in.storeys = 30;
    bld::Rules r;
    r.function = "office";
    r.detail = "full";
    const auto t0 = std::chrono::steady_clock::now();
    const bld::Building B = bld::build(in, r, 1e-6);
    const double ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    say(B, "office tower");
    CHECK(B.ok && B.facade == "curtainwall" && B.storeys.size() == 30);
    CHECK(B.curtain.facades == 30 * 4);
    CHECK(B.bays == 30 * (2 * 28 + 2 * 20));
    // Panels: storey 0 two rows (glass to the floor, a transom at door height), above a spandrel and two vision rows;
    // the parapet band one row of spandrels.
    const int perRow = 2 * 28 + 2 * 20;
    CHECK(B.curtain.panels == perRow * (2 + 29 * 3 + 1));
    CHECK(B.curtain.spandrels == perRow * (29 + 1));
    CHECK(B.curtain.flat == B.curtain.panels);
    CHECK(faces(B, bld::Part::Glass, "curtain-flat") == perRow * (2 + 29 * 2));
    CHECK(faces(B, bld::Part::Glass, "curtain-bent") == 0 && faces(B, bld::Part::Glass, "curtain-curved") == 0);
    CHECK(faces(B, bld::Part::Wall, "spandrel") == perRow * 30);
    CHECK(faces(B, bld::Part::Wall, "wall") == 0);  // no punched walls under a curtain wall
    CHECK(faces(B, bld::Part::Frame, "mullion") > 0);
    // The glass area: the whole perimeter's vision rows.
    const double per = 2 * (42 + 30);
    CHECK(std::abs(B.curtain.glassArea + B.curtain.spandrelArea - per * (B.height - 0.3 + 0.0)) < per * 2.0);
    CHECK(invalid(B) == 0);
    // The record in the component format's words.
    bool rec = false;
    for (const auto& p : B.pieces)
        if (p.kind == "spandrel" && p.storey == 3) {
            const auto v = dn::json::parse(p.record);
            rec = v && v->str("type") == "curtain-wall" && std::abs(v->num("module_mm") - 1500) < 1e-6 && v->get("facades") && v->get("facades")->items.size() == 4;
        }
    CHECK(rec);
    if (verbose()) std::printf("  %.0f ms, %d faces, %lld mesh faces\n", ms_, facesAll(B), meshFaces(B));
    // Districts (Detail simple): glass and spandrels only, a straight facade's columns one face.
    r.detail = "simple";
    const bld::Building S = bld::build(in, r, 1e-6);
    CHECK(S.ok && S.curtain.panels == B.curtain.panels && faces(S, bld::Part::Frame, "mullion") == 0);
    CHECK(faces(S, bld::Part::Glass) <= 4 * 30 * 2 && facesAll(S) < facesAll(B) / 8);
}

TEST(curtainwall_59f_twisted_tower_lighter)
{
    // 59C2's twisted tower (26 m, 3 m rounds, 90 degrees, tapering to 0.8, 16 storeys): its curved ribbon frames were
    // the heaviest part of its display. As a curtain wall: one face a panel, members of three faces.
    auto F = form("round 3; twist 90; taper 0.8", rect(0, 0, 26, 26), 60, 16);
    CHECK(F->ok);
    if (!F->ok) return;
    bld::Rules r;
    r.storeys = 16, r.groundHeight = r.typicalHeight = r.topHeight = 3.75;
    r.detail = "full";
    r.facade = "windows";
    const bld::Building W = bld::build(inputOf(F, rect(0, 0, 26, 26)), r, 0.001);
    r.facade = "auto";
    if (std::getenv("DN59F_GRID")) r.curtain.grid = std::getenv("DN59F_GRID");
    const bld::Building B = bld::build(inputOf(F, rect(0, 0, 26, 26)), r, 0.001);
    say(B, "twisted");
    CHECK(W.ok && B.ok && B.facade == "curtainwall" && has(B.facadeWhy, "16 storeys"));
    const long long mw = meshFaces(W), mb = meshFaces(B);
    std::printf("    twisted tower 16 storeys: windows %d brep faces / %lld mesh faces; curtain wall %d / %lld\n", facesAll(W), mw, facesAll(B), mb);
    CHECK(mb < mw / 2);
    // A twisted surface: panels warp; counted by kind, the counts add up; each kind's glass on its own piece.
    CHECK(B.curtain.panels == B.curtain.flat + B.curtain.coldBent + B.curtain.curved);
    CHECK(B.curtain.coldBent + B.curtain.curved > 0);
    CHECK(faces(B, bld::Part::Glass, "curtain-bent") + faces(B, bld::Part::Glass, "curtain-curved") > 0);
    CHECK(invalid(B) == 0);
    std::vector<const ON_Geometry*> mass;
    for (const auto& p : F->pieces) mass.push_back(p.brep.get());
    // The glass on the surface (2 cm out, the chord's sag in).
    const double off = offSurface(B, mass, "curtain-flat");
    if (verbose()) std::printf("  glass off the surface by %.3f m\n", off);
    CHECK(off < 0.06);
    CHECK(B.outside.empty());
    // Planarize (59B): every panel flat, the move said.
    r.curtain.planarize = true;
    const bld::Building P = bld::build(inputOf(F, rect(0, 0, 26, 26)), r, 0.001);
    say(P, "twisted planarized");
    CHECK(P.ok && P.curtain.coldBent + P.curtain.curved == 0 && P.curtain.planarMove > 0);
}

TEST(curtainwall_59f_options)
{
    bld::Input in;
    in.footprint = rect(0, 0, 24, 18);
    in.storeys = 6;
    bld::Rules r;
    r.function = "office";
    r.detail = "full";
    const bld::Building U = bld::build(in, r, 1e-6);
    r.curtain.system = "stick";
    const bld::Building S = bld::build(in, r, 1e-6);
    if (verbose()) std::printf("  unitized %s stick %s\n", digest(U).c_str(), digest(S).c_str());
    CHECK(U.ok && S.ok && digest(U) != digest(S) && faces(U, bld::Part::Frame, "mullion") == faces(S, bld::Part::Frame, "mullion"));
    r.curtain.system = "unitized";
    r.curtain.mullion = 0.2;  // the mullions' own width: as many members, the corner ones 100 mm past the glass line
    const bld::Building Wd = bld::build(in, r, 1e-6);
    CHECK(Wd.ok && digest(Wd) != digest(U) && faces(Wd, bld::Part::Frame, "mullion") == faces(U, bld::Part::Frame, "mullion"));
    CHECK(std::any_of(Wd.pieces.begin(), Wd.pieces.end(), [](const auto& p) { return has(p.record, "\"mullion_mm\": 200"); }));
    r.curtain.mullion = 0.8;
    CHECK(has(bld::build(in, r, 1e-6).why, "mullions are 0"));
    r.curtain.mullion = 0;
    r.curtain.fins = 0.45;
    const bld::Building Fn = bld::build(in, r, 1e-6);
    CHECK(Fn.ok && faces(Fn, bld::Part::Frame, "fin") > 0 && faces(U, bld::Part::Frame, "fin") == 0);
    r.curtain.fins = 0;
    r.curtain.doubleSkin = true;
    const bld::Building D = bld::build(in, r, 1e-6);
    CHECK(D.ok && faces(D, bld::Part::Glass, "skin") > 0 && faces(D, bld::Part::Balcony, "walkway") > 0);
    r.curtain.doubleSkin = false;
    r.curtain.module = 3.0;
    const bld::Building M = bld::build(in, r, 1e-6);
    CHECK(M.ok && M.bays * 2 == U.bays);
    r.curtain.module = 0.2;
    CHECK(!bld::build(in, r, 1e-6).ok);
    r.curtain.module = 1.5;
    r.curtain.grid = "diagonal";
    CHECK(has(bld::build(in, r, 1e-6).why, "grid must be auto, storey or curvature"));
    r.curtain.grid = "auto";
    r.curtain.system = "bolted";
    CHECK(has(bld::build(in, r, 1e-6).why, "system must be unitized or stick"));
}

TEST(curtainwall_59f_subd_museum_and_curvature_grid)
{
    // A SubD blob museum (a 60 x 40 x 24 box made smooth): curved both ways, a curtain wall by Auto (public).
    const ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(60, 0, 0), ON_3dPoint(60, 40, 0), ON_3dPoint(0, 40, 0),
                             ON_3dPoint(0, 0, 24), ON_3dPoint(60, 0, 24), ON_3dPoint(60, 40, 24), ON_3dPoint(0, 40, 24)};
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
    r.function = "public";
    r.detail = "full";
    r.curtain.grid = "storey";
    const bld::Building S = bld::build(in, r, 0.001);
    say(S, "museum storey grid");
    r.curtain.grid = "curvature";
    const bld::Building C = bld::build(in, r, 0.001);
    say(C, "museum curvature grid");
    r.curtain.grid = "auto";
    const bld::Building A = bld::build(in, r, 0.001);
    say(A, "museum auto grid");
    CHECK(S.ok && C.ok && A.ok && S.facade == "curtainwall" && C.curtain.grid == "curvature" && S.curtain.grid == "storey");
    CHECK(S.curtain.panels > 0 && C.curtain.panels > 0);
    // Auto takes the grid where more of the panels are flat.
    auto bad = [](const bld::Building& X) { return double(X.curtain.coldBent + X.curtain.curved) / std::max(1, X.curtain.panels); };
    CHECK((A.curtain.grid == "curvature") == (bad(C) < bad(S) - 0.01));
    CHECK(bad(A) <= std::min(bad(S), bad(C)) + 0.01 + 1e-9);
    std::printf("    SubD museum: storey grid %d flat / %d cold-bent / %d curved; curvature grid %d / %d / %d; auto %s\n", S.curtain.flat, S.curtain.coldBent,
                S.curtain.curved, C.curtain.flat, C.curtain.coldBent, C.curtain.curved, A.curtain.grid.c_str());
    CHECK(invalid(A) == 0);
    CHECK(A.outside.empty());
}

TEST(curtainwall_59f_tapering_mass_cores_inside)
{
    // 59B's FlowLoft (a rectangle, an ellipse 12 m up, a circle 26 m up): the top storeys get small. A core or a stair
    // standing on a storey's foot poked out of the sloping wall under the next slab (59C2, the small triangle); now the
    // cores stand inside every storey they pass through and stop where the storeys get too small.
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
    if (!L.brep) return;
    std::shared_ptr<const ON_Geometry> g(L.brep.release());
    const ON_BoundingBox gb = g->BoundingBox();
    auto cm = fm::cutMesh(*g, 1);
    auto foot = fm::sections({cm ? cm.get() : g.get()}, gb.m_min.z + 0.5, 0.001);
    CHECK(!foot.empty());
    if (foot.empty()) return;
    bld::Input in;
    in.footprint = foot[0], in.z0 = gb.m_min.z, in.height = gb.m_max.z - gb.m_min.z, in.masses = {g};
    for (const char* facade : {"windows", "curtainwall"}) {
        bld::Rules r;
        r.groundHeight = r.typicalHeight = r.topHeight = 3.0;
        r.detail = "full";
        r.facade = facade;
        const bld::Building B = bld::build(in, r, 0.001);
        say(B, facade);
        CHECK(B.ok && B.onMass);
        if (!B.outside.empty()) std::printf("    %s: %s\n", facade, B.outside.front().c_str());
        CHECK(B.outside.empty());
        CHECK(dn::arch::building::standOut(B, {cm ? cm.get() : g.get()}, 0.001, 1).empty());
        CHECK(invalid(B) == 0);
        // The check finds a core that does poke out: copies of the cores pushed east until their west side is 1 m short
        // of the mass's east end (wherever the cores stand, they then stick out).
        bld::Building T;
        T.storeys = B.storeys;
        for (const auto& p : B.pieces)
            if (p.part == bld::Part::Core && p.kind == "core" && p.brep && p.storey < int(B.storeys.size())) {
                bld::Piece q;
                q.part = p.part, q.storey = p.storey, q.kind = p.kind;
                q.brep.reset(p.brep->Duplicate());
                q.brep->Translate(ON_3dVector(gb.m_max.x - 1 - p.brep->BoundingBox().m_min.x, 0, 0));
                T.pieces.push_back(std::move(q));
            }
        if (!T.pieces.empty()) {
            const auto out = dn::arch::building::standOut(T, {cm ? cm.get() : g.get()}, 0.001, 1);
            CHECK(!out.empty() && has(out.front(), "core by"));
        }
    }
}

TEST(curtainwall_59f_command_schedule_and_card)
{
    // BuildingFromMass on a 59A twisted tower made in the document (metres): a curtain wall by Auto, its panels said;
    // the schedule (51B) has its glass and panel kinds, the structure's quick card (52D) its non-flat panels, every piece
    // its record. The options are each run's own.
    Session s;
    s.doc.setUnits(ON::LengthUnitSystem::Meters);
    s.line("Rectangle 0,0,0 26,26,0");
    s.line("SelLast");
    std::string said = s.line("MassForm Ops=round=3;twist=60 Height=45 StoreyHeight=3.75 DeleteInput=Yes Enter");
    dn::ObjectId mass = 0;
    for (const auto& o : s.doc.objects())
        if (ON_Brep::Cast(o.geometry.get())) mass = o.id;
    CHECK(mass != 0);
    if (!mass) return std::printf("    %s\n", said.c_str()), void();
    s.doc.setSelection({mass});
    said = s.line("BuildingFromMass Module=1.8 Enter");
    CHECK(has(said, "BuildingFromMass:") && has(said, "storeys): ") && has(said, "a curtain wall ("));
    const auto T = dn::arch::schedule::compute(s.doc);
    CHECK(T.curtain.has_value());
    if (T.curtain) {
        CHECK(T.curtain->buildings == 1 && T.curtain->glassM2 > 1000 && T.curtain->panels == T.curtain->flat + T.curtain->coldBent + T.curtain->curved);
        CHECK(has(dn::json::write(dn::arch::schedule::toJson(T)), "curtain_wall"));
        CHECK(has(dn::arch::schedule::csv(T), "curtain_wall,glass_m2"));
    }
    // 52D's card counts the curtain wall's panels.
    const auto qs = dn::structure::layoutQuicks(s.doc, "");
    CHECK(!qs.empty());
    if (!qs.empty() && T.curtain) CHECK(qs.front().panels.kind == "glass" && qs.front().panels.panels == T.curtain->panels && qs.front().panels.beyond == T.curtain->curved);
    int records = 0;
    for (const auto& o : s.doc.objects())
        if (has(userString(o, "building.component"), "\"type\": \"curtain-wall\"") && has(userString(o, "building.component"), "\"module_mm\": 1800")) ++records;
    CHECK(records > 10);
    // The next run starts from the defaults: windows asked for, a smaller module not kept.
    s.line("Show");
    s.doc.setSelection({mass});
    said = s.line("BuildingFromMass Facade=Windows Structure=None Enter");
    CHECK(has(said, "BuildingFromMass:") && !has(said, "a curtain wall ("));
}

TEST(curtainwall_59f_node_inputs)
{
    const char* request = R"({"nodes": [
        {"name": "plan", "kind": "curve.rect", "set": {"X Size": "30", "Y Size": "20"}},
        {"name": "srf", "kind": "sf.boundary"},
        {"name": "box", "kind": "sf.extrude", "set": {"Direction": "0,0,24"}},
        {"name": "a", "kind": "arch.building", "set": {"Function": "residential", "Facade": "curtainwall", "Curtain Module": "2", "Fins": "0.3", "Mullion Width": "0.12", "Curtain System": "stick"}},
        {"name": "b", "kind": "arch.building", "set": {"Function": "residential", "Facade": "glassy"}}],
      "links": ["plan.Rectangle -> srf.Curves", "srf.Surfaces -> box.Base", "box.Extrusion -> a.Masses", "box.Extrusion -> b.Masses"]})";
    dn::Document model;
    model.setUnits(ON::LengthUnitSystem::Meters);
    dn::nodes::Graph g;
    dn::nodes::EvalContext ctx;
    ctx.model = &model;
    std::string why;
    const auto req = dn::json::parse(request, &why);
    CHECK(req.has_value());
    if (!req) return;
    const auto built = dn::nodes::buildGraph(g, *req);
    CHECK(built.ok);
    if (!built.ok) return std::printf("    %s\n", built.error.c_str()), void();
    dn::nodes::Evaluator ev(g);
    ev.runAll(ctx);
    const auto ida = dn::nodes::findNamedNode(g, "a"), idb = dn::nodes::findNamedNode(g, "b");
    const auto* sa = g.state(ida);
    const auto* sb = g.state(idb);
    const auto* k = g.kindOf(ida);
    CHECK(sa && sb && k);
    if (!sa || !sb || !k) return;
    if (!sa->error.empty()) std::printf("    a: %s\n", sa->error.c_str());
    CHECK(sa->error.empty());
    CHECK(has(sb->error, "Facade must be auto, curtainwall or windows"));
    const int glass = k->outputIndex("Glass"), frames = k->outputIndex("Frames");
    CHECK(glass >= 0 && frames >= 0);
    if (glass < 0 || frames < 0) return;
    int curtainGlass = 0, fins = 0;
    for (const auto& v : sa->outputs[size_t(glass)]) {
        const auto at = dn::nodes::attr::attributesOf(v);
        const auto* kc = at ? at->find("kind") : nullptr;
        if (kc && !kc->txt.empty() && kc->txt[0].rfind("curtain-", 0) == 0) ++curtainGlass;
    }
    for (const auto& v : sa->outputs[size_t(frames)]) {
        const auto at = dn::nodes::attr::attributesOf(v);
        const auto* kc = at ? at->find("kind") : nullptr;
        if (kc && !kc->txt.empty() && kc->txt[0] == "fin") ++fins;
    }
    CHECK(curtainGlass > 0 && fins > 0);
}

TEST(curtainwall_59f_dynamic_division)
{
    // Card 48D as the curtain wall's division source: a phi rectangle with rebated squares over a 40 m office facade puts
    // stronger mullions on the armature's upright lines (rebated squares sit at the ends, not in the middle), the spans
    // between them near the module; a picked point places the entrance; the default stays the 1.5 m module.
    bld::Input in;
    in.footprint = rect(0, 0, 40, 16);
    in.storeys = 6;
    bld::Rules r;
    r.function = "office";
    r.detail = "full";
    const bld::Building M = bld::build(in, r, 1e-6);
    CHECK(M.ok && M.curtain.division == "module");
    r.curtain.division = "dynamic";
    r.curtain.root = "phi";
    r.curtain.armature = "rebated";
    const bld::Building D = bld::build(in, r, 1e-6);
    say(D, "dynamic phi rebated");
    CHECK(D.ok && D.curtain.division.rfind("dynamic", 0) == 0 && D.curtain.panels > 0);
    CHECK(digest(D) != digest(M));
    // The record says so; a stronger mullion stands out further than the others.
    bool rec = false;
    for (const auto& p : D.pieces)
        if (p.kind == "mullion" && p.storey == 2) {
            const auto v = dn::json::parse(p.record);
            rec = v && v->str("division").rfind("dynamic", 0) == 0;
        }
    CHECK(rec);
    auto reach = [](const bld::Building& B) {  // how far the mullions reach out of the south facade (y = 0)
        double lo = 0;
        for (const auto& p : B.pieces)
            if (p.kind == "mullion" && p.brep)
                for (int v = 0; v < p.brep->m_V.Count(); ++v) lo = std::min(lo, p.brep->m_V[v].point.y);
        return -lo;
    };
    if (verbose()) std::printf("  mullions reach %.3f (module) %.3f (dynamic)\n", reach(M), reach(D));
    CHECK(reach(D) > reach(M) + 0.08);
    // The entrance canopy at a picked point (the rest's eye), not in the middle.
    r.curtain.pick = "rebate_L,rest_L.eye_UR";
    const bld::Building P = bld::build(in, r, 1e-6);
    CHECK(P.ok);
    double cx = -1;
    for (const auto& p : P.pieces)
        if (p.part == bld::Part::Canopy && p.brep) {
            const ON_BoundingBox bb = p.brep->BoundingBox();
            cx = 0.5 * (bb.m_min.x + bb.m_max.x);
        }
    if (verbose()) std::printf("  canopy at x %.2f\n", cx);
    CHECK(cx > 0 && std::abs(cx - 20) > 1.0);
    // A word it does not know is said.
    r.curtain.armature = "spiralling";
    const bld::Building bad = bld::build(in, r, 1e-6);
    CHECK(!bad.ok && has(bad.why, "dynamic division") && has(bad.why, "armature"));
    r.curtain.armature = "basic";
    r.curtain.division = "golden";
    CHECK(has(bld::build(in, r, 1e-6).why, "division must be module or dynamic"));
}
