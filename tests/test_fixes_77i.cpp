// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 77I: geometry kernels, display modes, intent and architecture geometry (docs/commands/batch58_plan.md,
// batch58_scores.md, batch77_plan.md): the regression tests for the items fixed.
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/FormMoves.h"
#include "core/Measure.h"
#include "core/FormStyle.h"
#include "core/MeshPrimitives.h"
#include "core/OffsetSrf.h"
#include "core/Picking.h"
#include "core/Sdf.h"
#include "core/Sketch1001.h"
#include "core/SketchModel.h"
#include "core/SubDNet.h"
#include "core/Terrain.h"
#include "core/SubDPicking.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchIntent.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeGraph.h"
#include "testing.h"

namespace {

using Answer = dn::arch::intent::Answer;

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

dn::json::Value J(const std::string& text)
{
    auto v = dn::json::parse(text);
    CHECK(v.has_value());
    return v ? *v : dn::json::Value::object();
}

Answer intent(dn::Document& doc, const std::string& op, const std::string& args)
{
    doc.beginUndo("intent");
    Answer a = dn::arch::intent::run(doc, op, J(args));
    doc.endUndo();
    return a;
}

// A ring band twisting `turns` times round its circle (radius R, width w): a ruled surface, degree 1 across.
std::shared_ptr<const ON_Brep> twistedRing(double R, double w, int turns)
{
    const int n = 96;
    // The rulings' ends as the control points of two closed cubics, ruled together.
    ON_3dPointArray inner, outer;
    for (int i = 0; i < n; ++i) {
        const double t = 2 * ON_PI * i / n;
        const ON_3dPoint c(R * std::cos(t), R * std::sin(t), 0);
        const ON_3dVector radial(std::cos(t), std::sin(t), 0), up(0, 0, 1);
        const double a = turns * t;
        const ON_3dVector dir = std::cos(a) * radial + std::sin(a) * up;
        inner.Append(c - 0.5 * w * dir);
        outer.Append(c + 0.5 * w * dir);
    }
    ON_NurbsCurve ci, co;
    ci.CreatePeriodicUniformNurbs(3, 4, inner.Count(), inner.Array());
    co.CreatePeriodicUniformNurbs(3, 4, outer.Count(), outer.Array());
    auto* srf = new ON_NurbsSurface();
    CHECK(srf->CreateRuledSurface(ci, co));
    auto b = std::make_shared<ON_Brep>();
    CHECK(b->Create(srf));
    return b;
}

}  // namespace

// ---------------------------------------------------------------- Pen

// batch58_plan (Pen): the 15 % rule dropped a genuine short crease on a big dense mesh (a spike on a sculpt): a run
// whose faces turn by 60 degrees or more is kept whatever its reach; mild kinks still go.
TEST(fixes_77i_pen_keeps_short_genuine_crease)
{
    auto ball = dn::meshEllipsoid(ON_xy_plane, 10, 10, 10, 64, 96);
    CHECK(ball && ball->FaceCount() > 4000);
    std::shared_ptr<const ON_Geometry> smooth(dn::meshEllipsoid(ON_xy_plane, 10, 10, 10, 64, 96).release());
    const auto plain = dn::cachedEdges(smooth);
    // One spike: a point near the equator pulled out to half the radius again.
    int at = -1;
    for (int i = 0; i < ball->VertexCount() && at < 0; ++i)
        if (std::abs(ball->m_V[i].z) < 0.3 && ball->m_V[i].x > 9) at = i;
    CHECK(at >= 0);
    if (at < 0) return;
    // Every copy of that point (the seam's) moved together.
    const ON_3fPoint was = ball->m_V[at];
    for (int i = 0; i < ball->VertexCount(); ++i)
        if (ON_3dPoint(ball->m_V[i]).DistanceTo(ON_3dPoint(was)) < 1e-6) ball->m_V[i] = ON_3fPoint(ON_3dPoint(was) * 1.5);
    ball->m_N.Destroy();
    ball->ComputeVertexNormals();
    std::shared_ptr<const ON_Geometry> spiked(ball.release());
    const auto drawn = dn::cachedEdges(spiked);
    std::printf("  pen: smooth ball %zu lines, with a spike %zu\n", plain ? plain->size() : 0, drawn ? drawn->size() : 0);
    CHECK(drawn && plain && drawn->size() > plain->size());
}

// ---------------------------------------------------------------- B10: delete takes a building's hidden floor areas

TEST(fixes_77i_delete_all_takes_building_floor_areas)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&said](const std::string& m) { said += m + "\n"; });
    const Answer a = intent(doc, "mass", R"({"say": "an office block twisted 20 degrees, 24 x 16 m, 3 storeys", "building": true})");
    CHECK(a.ok());
    if (!a.ok()) std::printf("  intent: %s\n", a.error.c_str());
    size_t offLayer = 0;
    for (const auto& o : doc.objects()) offLayer += doc.layerShown(o.layer) ? 0 : 1;
    std::printf("  building: %zu objects, %zu on layers turned off\n", doc.objects().size(), offLayer);
    CHECK(offLayer > 0);
    run.typed("SelAll");
    CHECK(has(said, "on layers turned off"));
    run.typed("Delete");
    size_t left = 0, leftOff = 0;
    for (const auto& o : doc.objects()) {
        if (o.hidden) continue;  // the mass the building hid
        ++left;
        leftOff += doc.layerShown(o.layer) ? 0 : 1;
    }
    std::printf("  after SelAll, Delete: %zu shown objects left (%zu on layers off): %s", left, leftOff, said.c_str());
    CHECK(leftOff == 0);
    CHECK(has(said, "of the deleted building on its layer turned off"));
    // Undo brings them all back.
    CHECK(doc.undo());
    size_t back = 0;
    for (const auto& o : doc.objects()) back += doc.layerShown(o.layer) ? 0 : 1;
    CHECK(back == offLayer);
}

// ---------------------------------------------------------------- the wd-5 fin ring: a band twisting tighter than the thickness

TEST(fixes_77i_offset_twisted_band)
{
    using namespace dn::nodes;
    const auto band = twistedRing(10, 2, 6);  // twist rate 6/10 per unit: bend radius about 1.7 at the middle line
    CHECK(band && band->IsValid());
    std::string why;
    auto exact = dn::offsetFace(*band, 2.5, 0.001, why);
    std::printf("  exact offset by 2.5: %s\n", exact ? "made" : why.c_str());
    CHECK(!exact);  // folds: the refusal is right
    auto loose = dn::offsetFaceLoose(*band, 2.5, 0.001, why);
    CHECK(loose && loose->IsValid());
    auto solid = dn::offsetSolidLoose(*band, 0, 2.5, 0.001, why);
    // 77L: the loose solid too (the offset of a closed band closes at its seam, so the walls join).
    std::printf("  loose solid: %s\n", solid ? "made" : why.c_str());
    CHECK(solid && solid->IsSolid() && solid->IsValid());
    if (solid) {
        // As thick as asked in the middle of the band, all the way round: its volume about the band's area x 2.5.
        const double v = dn::brepVolume(*solid).value, want = dn::brepArea(*band).value * 2.5;
        std::printf("  loose solid: volume %.1f, area x thickness %.1f\n", v, want);
        CHECK(std::abs(v - want) < 0.25 * want);
    }
    // The node: refused without Fit Distance (saying how), made with it, the warning saying it was loose.
    dn::Document model;
    Graph g;
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    const NodeId src = g.add("geometry");
    g.setValue(src, "Geometry", {Value::geometry(band)});
    const NodeId off = g.add("sf.offset");
    CHECK(g.connect(src, "Geometry", off, "Surface"));
    g.setValue(off, "Distance", {Value::number(2.5)});
    g.setValue(off, "Solid", {Value::boolean(true)});
    ev.runAll(ctx);
    CHECK(has(g.state(off)->error, "Fit Distance"));
    g.setValue(off, "Fit Distance", {Value::boolean(true)});
    ev.runAll(ctx);
    const NodeState* st = g.state(off);
    CHECK(st && st->error.empty() && st->outputs[0].size() == 1);
    bool looseSaid = false;
    for (const auto& w : st->warnings) {
        std::printf("  node warning: %s\n", w.c_str());
        looseSaid = looseSaid || has(w, "offset loosely");
    }
    CHECK(looseSaid);
    if (st && !st->error.empty()) std::printf("  node: %s\n", st->error.c_str());
}

// ---------------------------------------------------------------- intent op=form_style with a mix (batch77_plan 77E)

TEST(fixes_77i_form_style_mix_time)
{
    const dn::style::Library& lib = dn::style::forms();
    dn::json::Value style;
    std::string why;
    CHECK(lib.resolve("streamline", style, why));
    dn::style::Mix m;
    dn::json::Value mixed;
    CHECK(lib.readMix("biomechanical 0.3", m, why) && lib.mix(style, m, mixed, why));
    dn::json::Value ops;
    CHECK(dn::form::opsOf(mixed, dn::json::Value::object(), ops, why));
    const ON_3dPoint k[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(80, 0, 0), ON_3dPoint(80, 56, 0), ON_3dPoint(0, 56, 0),
                             ON_3dPoint(0, 0, 44), ON_3dPoint(80, 0, 44), ON_3dPoint(80, 56, 44), ON_3dPoint(0, 56, 44)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(k));
    for (const dn::json::Value* s : {&style, &mixed}) {
        dn::json::Value o;
        CHECK(dn::form::opsOf(*s, dn::json::Value::object(), o, why));
        dn::form::RunOptions opt;
        opt.tol = 0.001;
        const auto t0 = std::chrono::steady_clock::now();
        const dn::form::MovesRun run = dn::form::runMoves(*box, o, *s, opt);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("  %s: %.1f s, %d of %zu steps\n%s", s == &style ? "streamline" : "mixed", secs, run.done(), run.steps.size(),
                    run.report(true).c_str());
        CHECK(secs < 75);  // the run's own limit (70 s) kept, so MCP answers inside its 90 s
    }
}

// ---------------------------------------------------------------- intent op=mass: the same sentence in mm and in m (77E)

namespace {
std::map<std::string, int> massBuilding(ON::LengthUnitSystem units, bool scaledToMm)
{
    dn::Document doc;
    doc.setUnits(units);
    dn::CommandRunner run(doc);
    if (scaledToMm) run.typed("Units Scale=Yes Millimeters");
    const Answer a = intent(doc, "mass", R"({"say": "an office block twisted 20 degrees and tapering to 0.8, 36 x 18 m, 8 storeys", "building": true})");
    CHECK(a.ok());
    if (!a.ok()) std::printf("  intent: %s\n", a.error.c_str());
    std::map<std::string, int> kinds;
    for (const auto& o : doc.objects()) {
        std::string n = o.name;
        // "B1 3F / wall 12" -> "wall": the kind of piece, not its number.
        if (auto s = n.rfind(" / "); s != std::string::npos) n = n.substr(s + 3);
        while (!n.empty() && (std::isdigit(static_cast<unsigned char>(n.back())) || n.back() == ' ')) n.pop_back();
        ++kinds[n];
    }
    int total = 0;
    for (const auto& [k, c] : kinds) total += c;
    kinds["(all)"] = total;
    return kinds;
}
}  // namespace

TEST(fixes_77i_intent_mass_same_in_mm_and_m)
{
    const auto mm = massBuilding(ON::LengthUnitSystem::Millimeters, false);
    const auto m = massBuilding(ON::LengthUnitSystem::Meters, false);
    const auto m2mm = massBuilding(ON::LengthUnitSystem::Meters, true);
    std::set<std::string> keys;
    for (const auto* k : {&mm, &m, &m2mm})
        for (const auto& [n, c] : *k) keys.insert(n);
    for (const auto& n : keys) {
        auto get = [&n](const std::map<std::string, int>& k) { auto it = k.find(n); return it == k.end() ? 0 : it->second; };
        if (get(mm) != get(m) || get(mm) != get(m2mm)) std::printf("  %-30s mm %d  m %d  m->mm %d\n", n.c_str(), get(mm), get(m), get(m2mm));
    }
    // 77L: the same in every unit (the metre model's mass meshed open, so it was cut another way; and the rules' tolerance
    // was the model's).
    const auto cm = massBuilding(ON::LengthUnitSystem::Centimeters, false);
    CHECK(mm == m);
    CHECK(mm == cm);
    CHECK(mm == m2mm);
    CHECK(mm.count("stair") && mm.at("stair") == m.at("stair"));
}

// ---------------------------------------------------------------- OffsetSrf on polysurfaces (58H): how heavy the results are

namespace {
int cvCount(const ON_Brep& b)
{
    int n = 0;
    for (int i = 0; i < b.m_S.Count(); ++i) {
        ON_NurbsSurface ns;
        if (b.m_S[i] && b.m_S[i]->GetNurbForm(ns)) n += ns.CVCount(0) * ns.CVCount(1);
    }
    return n;
}
}  // namespace

TEST(fixes_77i_offsetsrf_polysurface_weight)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&said](const std::string& m) { said += m + "\n"; });
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 10), 30);
    std::unique_ptr<ON_Brep> c(ON_BrepCylinder(cyl, true, true));
    const ON_3dPoint k[8] = {ON_3dPoint(40, 0, 0), ON_3dPoint(60, 0, 0), ON_3dPoint(60, 20, 0), ON_3dPoint(40, 20, 0),
                             ON_3dPoint(40, 0, 20), ON_3dPoint(60, 0, 20), ON_3dPoint(60, 20, 20), ON_3dPoint(40, 20, 20)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(k));
    for (ON_Brep* b : {c.get(), box.get()}) {
        const dn::ObjectId id = doc.add(*b);
        const size_t before = doc.objects().size();
        doc.setSelection({id});
        const auto t0 = std::chrono::steady_clock::now();
        run.typed("OffsetSrf");
        run.typed("2");
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(doc.objects().size() > before);
        if (doc.objects().size() <= before) continue;
        const ON_Brep* r = ON_Brep::Cast(doc.objects().back().geometry.get());
        CHECK(r && r->IsValid());
        if (!r) continue;
        std::printf("  OffsetSrf 2: %d faces, %d control points (the input %d), %.0f ms\n", r->m_F.Count(), cvCount(*r), cvCount(*b), ms);
        for (int f = 0; f < r->m_F.Count(); ++f) {
            ON_NurbsSurface ns;
            const ON_Surface* sf = r->m_F[f].SurfaceOf();
            if (sf && sf->GetNurbForm(ns)) std::printf("    face %d: %s %d x %d\n", f, sf->ClassId()->ClassName(), ns.CVCount(0), ns.CVCount(1));
        }
        // No heavier than the input by more than a few times (a cylinder's side stays a rational surface, not a fit).
        CHECK(cvCount(*r) <= 4 * cvCount(*b) + 64);
    }
    if (const char* out = std::getenv("DN77I_SAVE")) dn::write3dm(doc, out);  // for --bench-orbit
}

// ---------------------------------------------------------------- C18 ladder lines: a mass floor's facet seams

TEST(fixes_77i_faceted_slab_no_ladder)
{
    ON_Polyline pl;
    for (int i = 0; i <= 64; ++i) pl.Append(ON_3dPoint(10 * std::cos(2 * ON_PI * i / 64), 6 * std::sin(2 * ON_PI * i / 64), 0));
    ON_PolylineCurve outline(pl);
    std::unique_ptr<ON_Extrusion> ex(ON_Extrusion::CreateFrom3dCurve(outline, nullptr, 0.3, true));
    CHECK(ex != nullptr);
    if (!ex) return;
    std::unique_ptr<ON_Brep> b(ex->BrepForm(nullptr, true));  // a face a facet
    CHECK(b && b->m_F.Count() >= 64);
    std::shared_ptr<const ON_Geometry> plain(b->Duplicate());
    b->SetUserString(L"DNURBS.Facets", L"1");
    std::shared_ptr<const ON_Geometry> marked(b.release());
    const auto all = dn::cachedEdges(plain), folds = dn::cachedEdges(marked), wire = dn::cachedWire(marked), tech = dn::cachedCreaseEdges(marked);
    std::printf("  slab edges: %zu unmarked, %zu marked (Pen), %zu (wire), %zu (Technical)\n", all->size(), folds->size(), wire->size(), tech->size());
    CHECK(all->size() > 150 && folds->size() <= 2 * 64 + 4 && wire->size() <= 2 * 64 + 4 && tech->size() <= 2 * 64 + 4);
}

// The slabs of a mass building carry the mark.
TEST(fixes_77i_mass_slabs_marked_faceted)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    const Answer a = intent(doc, "mass", R"({"say": "an office block twisted 20 degrees, 24 x 16 m, 3 storeys", "building": true})");
    CHECK(a.ok());
    int slabs = 0, marked = 0;
    for (const auto& o : doc.objects()) {
        if (o.name.find("slab") == std::string::npos && o.name.find("Slab") == std::string::npos) continue;
        ON_wString v;
        ++slabs;
        marked += o.geometry && o.geometry->GetUserString(L"DNURBS.Facets", v) ? 1 : 0;
    }
    std::printf("  %d slabs, %d marked\n", slabs, marked);
    CHECK(slabs > 0 && marked > 0);
}

// ---------------------------------------------------------------- A7 (batch58_scores 27): a mug's looped handle on a SubD

namespace {
struct Player {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Player()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    bool line(const std::string& text)
    {
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    // The SubD's faces whose net normal is within ~30 degrees of `n`, nearest `near` first.
    std::vector<int> faces(dn::ObjectId id, const ON_3dVector& n, const ON_3dPoint& near)
    {
        const ON_SubD* sd = ON_SubD::Cast(doc.find(id)->geometry.get());
        const dn::SubDNet net = dn::subdNet(*sd);
        std::vector<std::pair<double, int>> v;
        for (size_t f = 0; f < net.faces.size(); ++f)
            if (net.normal(int(f)) * n > 0.85) v.push_back({net.center(int(f)).DistanceTo(near), int(f)});
        std::sort(v.begin(), v.end());
        std::vector<int> out;
        for (auto& p : v) out.push_back(p.second);
        return out;
    }
    void pick(dn::ObjectId id, const std::vector<int>& fs)
    {
        const ON_SubD* sd = ON_SubD::Cast(doc.find(id)->geometry.get());
        const dn::SubDIndex x = dn::subdIndex(*sd);
        doc.clearSelection();
        doc.setSubDParts({});
        for (int f : fs) doc.selectSubDPart({id, dn::SubDPartFace, x.faceIds[size_t(f)]});
    }
};
}  // namespace

TEST(fixes_77i_subd_mug_handle)
{
    Player p;
    // A cup 80 across and 100 tall, 6 rows up its side; its side faces turned so one faces +X.
    CHECK(p.line("SubDCylinder AroundFaces=8 VerticalFaces=6 0,0,0 40 100"));
    const dn::ObjectId id = p.doc.objects().back().id;
    p.doc.setSelection({id});
    CHECK(p.line("Rotate 0,0,0 22.5"));
    // Rows 1 and 4 (counted from 0 at the foot) facing +X: two lugs with two rows between them.
    auto lower = p.faces(id, ON_3dVector(1, 0, 0), ON_3dPoint(40, 0, 25));
    auto upper = p.faces(id, ON_3dVector(1, 0, 0), ON_3dPoint(40, 0, 75));
    CHECK(!lower.empty() && !upper.empty());
    if (lower.empty() || upper.empty()) return;
    p.pick(id, {lower[0], upper[0]});
    CHECK(p.line("ExtrudeSubD 15"));
    CHECK(p.line("ExtrudeSubD 15"));  // the lugs reach out in two segments
    // The outer segments' faces that face each other: the lower lug's top, the upper lug's underside.
    auto top = p.faces(id, ON_3dVector(0, 0, 1), ON_3dPoint(65, 0, 33));
    auto under = p.faces(id, ON_3dVector(0, 0, -1), ON_3dPoint(65, 0, 67));
    CHECK(!top.empty() && !under.empty());
    if (top.empty() || under.empty()) return;
    p.pick(id, {top[0], under[0]});
    const bool bridged = p.line("Bridge 3 Enter");
    std::printf("  handle: %s%s", bridged ? "bridged\n" : "not bridged: ", bridged ? "" : p.said.c_str());
    CHECK(bridged);
    const ON_SubD* sd = ON_SubD::Cast(p.doc.find(id)->geometry.get());
    CHECK(sd);
    if (!sd) return;
    // One closed piece with a loop: V - E + F = 0 (genus 1); the loop reaching well out from the cup (x past 60).
    const int chi = int(sd->VertexCount()) - int(sd->EdgeCount()) + int(sd->FaceCount());
    ON_BoundingBox bb = sd->BoundingBox();
    std::printf("  handle: V-E+F %d, box x %.1f .. %.1f\n", chi, bb.m_min.x, bb.m_max.x);
    CHECK(chi == 0);
    CHECK(bb.m_max.x > 60);
}

// ---------------------------------------------------------------- Pen on an SDF box: its corners (58D-3)

TEST(fixes_77i_sdf_box_corners_in_pen)
{
    for (double turn : {0.0, 30.0}) {
        dn::SdfTree t;
        dn::SdfNode box = dn::sdfDefaultPart(dn::SdfShape::Box, 10);
        box.xform.Rotation(turn * ON_PI / 180, ON_3dVector(0.3, 0.2, 1), ON_3dPoint::Origin);
        t.root.children.push_back(box);
        std::shared_ptr<const ON_Geometry> g(new ON_Mesh(dn::sdfObjectMesh(t, ON_Xform::IdentityTransformation)));
        const auto* m = ON_Mesh::Cast(g.get());
        std::vector<double> cosr;
        const auto runs = dn::meshEdgeRuns(*m, true, std::cos(30.0 * ON_PI / 180.0), &cosr);
        const auto drawn = dn::cachedEdges(g);
        // How many corner runs: those reaching most of a box side (its 12 edges ideally).
        const double diag = m->BoundingBox().Diagonal().Length();
        int longRuns = 0;
        for (const auto& r : runs) {
            ON_BoundingBox b;
            for (const auto& q : r) b.Set(q, b.IsValid());
            longRuns += b.Diagonal().Length() > 0.3 * diag;
        }
        for (size_t r = 0; r < runs.size() && turn > 0; ++r)
            if (runs[r].size() < 6) std::printf("    short run %zu points, mean turn %.0f deg\n", runs[r].size(), std::acos(std::clamp(cosr[r], -1.0, 1.0)) * 180 / ON_PI);
        std::printf("  SDF box turned %g: %d faces, %zu sharp runs (%d long), %zu drawn in Pen\n", turn, m->FaceCount(), runs.size(), longRuns,
                    drawn ? drawn->size() : 0);
        // The box's 12 edges are drawn as long runs (corners chain them).
        int shortDrawn = 0;
        double total = 0;
        if (drawn)
            for (const auto& c : *drawn) {
                ON_BoundingBox cb;
                for (const auto& q : c.pts) cb.Set(q, cb.IsValid());
                if (c.curve) cb.Union(c.curve->BoundingBox());
                const double len = cb.IsValid() ? cb.Diagonal().Length() : 0;
                shortDrawn += len < 0.15 * diag;
                total += len;
            }
        std::printf("    drawn: %d short, reach in all %.1f (edges %.1f)\n", shortDrawn, total, 12 * 20.0);
        CHECK(drawn && !drawn->empty());
        // 77L: no crumbs: the box's edges are whole lines, one each (SdfSharpen.h); turned off the grid too.
        CHECK(shortDrawn == 0);
        CHECK(runs.size() <= 12);
    }
}

// ---------------------------------------------------------------- the tutorial's sketch/hero.png: a gable roof's lines

// Coordinator (picture review, sketch/hero.png): a gable roof with an overhang drew a line inside its front slope (along
// the wall line, stopping short of the gables) and a doubled ridge. Every drawn edge of the roof must be a real fold or
// rim: between two faces that turn, or on one face only.
TEST(fixes_77i_gable_roof_no_seams)
{
    dn::SketchModel m(1.0);
    dn::s1001::RoofSpec p;
    p.type = dn::s1001::RoofType::Gable;
    p.pitch = 30, p.overhang = 500;
    dn::s1001::RoofMade made;
    std::string why;
    const std::vector<std::vector<ON_3dPoint>> loops{
        {ON_3dPoint(0, 0, 3000), ON_3dPoint(8000, 0, 3000), ON_3dPoint(8000, 6000, 3000), ON_3dPoint(0, 6000, 3000)}};
    CHECK(dn::s1001::buildRoof(m, loops, p, &made, &why));
    int seams = 0, drawn = 0, doubled = 0;
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> seen;
    for (int e = 0; e < int(m.edges().size()); ++e) {
        const auto& E = m.edges()[size_t(e)];
        if (!E.alive || E.soft || E.hidden) continue;
        ++drawn;
        const ON_3dPoint a = m.vertices()[size_t(E.v[0])].p, b = m.vertices()[size_t(E.v[1])].p;
        for (const auto& [c, d] : seen)
            if ((a.DistanceTo(c) < 1 && b.DistanceTo(d) < 1) || (a.DistanceTo(d) < 1 && b.DistanceTo(c) < 1)) ++doubled;
        seen.push_back({a, b});
        const auto fs = m.facesOfEdge(e);
        if (fs.size() == 2 && m.coplanar(fs[0], fs[1])) {
            ++seams;
            std::printf("    seam (%.0f %.0f %.0f)-(%.0f %.0f %.0f)\n", a.x, a.y, a.z, b.x, b.y, b.z);
        }
        if (fs.empty()) std::printf("    loose edge (%.0f %.0f %.0f)-(%.0f %.0f %.0f)\n", a.x, a.y, a.z, b.x, b.y, b.z);
    }
    std::printf("  gable roof: %d faces, %d drawn edges, %d seams, %d doubled\n", made.faces, drawn, seams, doubled);
    for (int f = 0; f < int(m.faces().size()); ++f) {
        const auto& F = m.faces()[size_t(f)];
        if (!F.alive) continue;
        std::printf("    face %d: %zu points, normal %.2f %.2f %.2f\n", f, F.outer.size(), F.normal.x, F.normal.y, F.normal.z);
    }
    CHECK(seams == 0);
    CHECK(doubled == 0);
}

// Coordinator (picture review, sf08/mesh_quad.png): the quad remesh of a reduced ball showed its quads crossing a
// triangle mesh's big triangles (two meshes on top of each other). The tutorial's steps leave one mesh.
TEST(fixes_77i_mesh_chapter_one_mesh_left)
{
    Player p;
    CHECK(p.line("Sphere 0,0,20 20"));
    CHECK(p.line("SelAll"));
    CHECK(p.line("Mesh Quality=Coarse DeleteInput=Yes Enter"));
    CHECK(p.line("SelAll"));
    CHECK(p.line("ReduceMesh Percent=25 Enter"));
    std::printf("  after ReduceMesh: %zu objects\n", p.doc.objects().size());
    CHECK(p.doc.objects().size() == 1);
    CHECK(p.line("SelAll"));
    CHECK(p.line("QuadRemesh TargetQuadCount=300 Output=Mesh DeleteInput=Yes Enter"));
    std::printf("  after QuadRemesh: %zu objects\n", p.doc.objects().size());
    CHECK(p.doc.objects().size() == 1);
    if (p.doc.objects().size() != 1) std::printf("%s", p.said.c_str());
}

// Coordinator (picture review, terrain/from_points.png): in Pen a terrain drew only its border (white faces on white
// paper): nothing showed the ground's shape. Hilly ground draws contour lines at ten even heights; flat ground none.
TEST(fixes_77i_terrain_contours_in_pen)
{
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i <= 10; ++i)
        for (int j = 0; j <= 10; ++j) pts.push_back(ON_3dPoint(i * 10.0, j * 10.0, 8 * std::exp(-((i - 5) * (i - 5) + (j - 5) * (j - 5)) / 8.0)));
    std::string why;
    auto hill = dn::terrainFromSamples(pts, 2.0, &why);
    CHECK(hill.has_value());
    if (!hill) return;
    std::shared_ptr<const ON_Geometry> g(new ON_Mesh(dn::terrainMesh(*hill)));
    const auto e = dn::cachedEdges(g);
    std::printf("  hill terrain: %zu lines in Pen\n", e ? e->size() : 0);
    CHECK(e && e->size() >= 6);  // the border and the contour rings
    auto grid = dn::terrainGrid(100, 100, 2.0);
    CHECK(grid.has_value());
    if (!grid) return;
    std::shared_ptr<const ON_Geometry> flat(new ON_Mesh(dn::terrainMesh(dn::flatTerrain(0, 0, *grid, 0))));
    const auto f = dn::cachedEdges(flat);
    CHECK(f && f->size() == 1);  // its border alone
}
