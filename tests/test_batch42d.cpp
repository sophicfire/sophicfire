// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 42D (docs/commands/batch42_plan.md): what 42C's scoring got stuck on.
//   1. Booleans whose cutter has a face in the plane of a face of the solid (the courtyard and south-wing cuts of a six-step
//      diagram): made (the cutter moved a hair here, where OCCT is not installed), said in the result's note; the error,
//      when it still fails, names the faces.
#include <cmath>
#include <cstdio>

#include "core/Boolean.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double kTol = 0.001;

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z0)}) pl.Append(p);
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, z1 - z0), true, kTol, why);
}

double volumeOf(const dn::BooleanResult& r)
{
    double v = 0;
    for (const auto& b : r.breps) {
        double vol = 0;
        vol = std::abs(dn::brepVolumeProperties(*b).size);
        v += vol;
    }
    return v;
}

bool closedAll(const dn::BooleanResult& r)
{
    if (!r.error.empty() || r.breps.empty()) return false;
    for (const auto& b : r.breps)
        if (!b->IsSolid() || !b->IsValid()) return false;
    return true;
}

// 60 x 40 x 18 m block (mm) with a 28 x 16 m courtyard through it.
std::unique_ptr<ON_Brep> courtyardBlock()
{
    auto mass = box(0, 0, 0, 60000, 40000, 18000);
    auto yard = box(16000, 12000, -1000, 44000, 28000, 20000);
    auto r = dn::booleanSolids(*mass, *yard, dn::BooleanOp::Difference, kTol);
    if (r.breps.size() != 1) return nullptr;
    return std::move(r.breps[0]);
}
}  // namespace

TEST(batch42d_coplanar_south_wing_lowered)
{
    auto block = courtyardBlock();
    CHECK(block != nullptr);
    if (!block) return;
    const double full = 60000.0 * 40000 * 18000 - 28000.0 * 16000 * 18000;
    // The south wing lowered to 6 m: the cutter's back face at y = 12000 is the courtyard's south wall.
    auto cutter = box(-1000, -1000, 6000, 61000, 12000, 20000);
    auto r = dn::booleanSolids(*block, *cutter, dn::BooleanOp::Difference, kTol);
    std::fprintf(stderr, "  south wing: error '%s', note '%s', %zu solids\n", r.error.c_str(), r.note.c_str(), r.breps.size());
    CHECK(closedAll(r));
    CHECK(r.breps.size() == 1);
    const double removed = 60000.0 * 12000 * 12000;
    CHECK(std::abs(volumeOf(r) - (full - removed)) < 2e-4 * full);  // within the hair the cutter may have moved
    // Through the sets too (what BooleanDifference runs), with the note handed on.
    auto s = dn::booleanSets({block.get()}, {cutter.get()}, dn::BooleanOp::Difference, kTol);
    CHECK(s.error.empty() && s.breps.size() == 1);
    CHECK(s.note == r.note);
}

TEST(batch42d_coplanar_split_at_opening_head)
{
    auto block = courtyardBlock();
    CHECK(block != nullptr);
    if (!block) return;
    // An entrance cut through the south side, 4.5 m high, then the block split by a box whose top is the entrance's head.
    auto gate = box(26000, -1000, -1000, 34000, 12000, 4500);
    auto cut = dn::booleanSolids(*block, *gate, dn::BooleanOp::Difference, kTol);
    CHECK(closedAll(cut));
    if (cut.breps.size() != 1) return;
    auto low = box(-2000, -2000, -2000, 62000, 42000, 4500);
    auto r = dn::booleanSplit(*cut.breps[0], *low, kTol);
    std::fprintf(stderr, "  split: error '%s', note '%s', %zu pieces\n", r.error.c_str(), r.note.c_str(), r.breps.size());
    CHECK(closedAll(r));
    CHECK(r.breps.size() >= 2);
    // The pieces fill the solid: no slab lost or doubled between them.
    const double whole = volumeOf(cut);
    CHECK(std::abs(volumeOf(r) - whole) < 1e-4 * whole);
}

TEST(batch42d_coplanar_note_or_reason)
{
    // A plain case (no faces in one plane) has no note; a notch flush with the top still works as before.
    auto a = box(0, 0, 0, 10, 10, 10), b = box(-1, -1, 5, 11, 4, 11);
    auto r = dn::booleanSolids(*a, *b, dn::BooleanOp::Difference, kTol);
    CHECK(closedAll(r));
    CHECK(r.note.empty());
}

// ---- 2. A frame's change, and the frames after an edited one played again.
#include "core/Document.h"
#include "core/Storyboard.h"

TEST(batch42d_frame_change_and_cutter_warning)
{
    dn::Document doc;
    auto mass = box(0, 0, 0, 60000, 40000, 18000);
    const dn::ObjectId m = doc.add(*mass);
    const dn::Objects before = doc.objects();
    // A Boolean that failed leaves its cutter: a solid added overlapping the mass.
    auto cutter = box(-1000, -1000, 6000, 61000, 12000, 20000);
    const dn::ObjectId c = doc.add(*cutter);
    ON_Point pt(ON_3dPoint(5, 5, 0));
    const dn::ObjectId p = doc.add(pt);
    const auto ch = dn::board::frameChange(before, doc.objects(), doc.absoluteTolerance());
    CHECK(ch.added.size() == 2 && ch.changed.empty() && ch.removed.empty());
    CHECK(ch.warnings.size() == 1);
    if (!ch.warnings.empty()) CHECK(ch.warnings[0].find("solid " + std::to_string(c)) == 0);
    const std::string text = dn::board::frameChangeText(ch, doc.objects());
    std::fprintf(stderr, "  %s\n", text.c_str());
    CHECK(text.find("added 2") == 0);
    CHECK(text.find("62000 x 13000 x 14000") != std::string::npos);
    // A tower beside it (touching, not overlapping): no warning.
    doc.remove(c);
    doc.remove(p);
    auto tower = box(60000, 0, 0, 70000, 10000, 30000);
    doc.add(*tower);
    const auto ch2 = dn::board::frameChange(before, doc.objects(), doc.absoluteTolerance());
    CHECK(ch2.added.size() == 1 && ch2.warnings.empty());
    // A role set is a change.
    dn::Objects withTower = doc.objects();
    doc.setObjectUserStrings(m, {{"Diagram.Role", "program:res"}});
    const auto ch3 = dn::board::frameChange(withTower, doc.objects(), doc.absoluteTolerance());
    CHECK(ch3.changed.size() == 1 && ch3.changed[0] == m);
}

TEST(batch42d_replay_later_frame)
{
    dn::Document doc;
    auto a = box(0, 0, 0, 10, 10, 10);
    doc.add(*a);
    const dn::Objects f0 = doc.objects();  // frame 0
    ON_Point person(ON_3dPoint(5, 5, 4));             // frame 1: a person, floating
    const dn::ObjectId pid = doc.add(person);
    const dn::Objects f1 = doc.objects();
    auto t = box(20, 0, 0, 25, 5, 30);                  // frame 2: a tower
    const dn::ObjectId tid = doc.add(*t);
    const dn::Objects f2 = doc.objects();
    // Edit frame 1: back to it, the person moved to the ground.
    dn::board::rewindObjects(doc, f1);
    CHECK(!doc.find(tid));
    doc.remove(pid);
    ON_Point fixed(ON_3dPoint(5, -5, 0));
    doc.add(fixed);
    // Frame 2 played again on top: the tower comes back, the fix stays.
    std::string why;
    int n = 0;
    CHECK(dn::board::replayFrame(doc, f1, f2, &why, &n));
    CHECK(n == 1 && doc.find(tid) && !doc.find(pid));
    // A frame that changed an object the edit changed is refused, nothing changed.
    dn::Objects g1 = f0;
    dn::Document d2;
    const dn::ObjectId mid = d2.add(*a);
    const dn::Objects h0 = d2.objects();
    auto a2 = box(0, 0, 0, 10, 10, 6);
    d2.replace(mid, *a2);  // frame 1 lowers the mass
    const dn::Objects h1 = d2.objects();
    dn::board::rewindObjects(d2, h0);
    auto a3 = box(0, 0, 0, 12, 10, 10);
    d2.replace(mid, *a3);  // the edit of frame 0 widened it
    const size_t count = d2.objects().size();
    CHECK(!dn::board::replayFrame(d2, h0, h1, &why, &n));
    CHECK(why.find("object " + std::to_string(mid)) == 0);
    CHECK(d2.objects().size() == count);
    (void)g1;
}

// ---- 3. Programme bands: one mass cut by height.
TEST(batch42d_split_at_heights)
{
    auto block = courtyardBlock();
    CHECK(block != nullptr);
    if (!block) return;
    std::string why, note;
    auto pieces = dn::splitAtHeights(*block, {4500, 12000}, kTol, why, &note);
    CHECK(why.empty());
    CHECK(pieces.size() == 3);
    double total = 0;
    for (size_t i = 0; i < pieces.size(); ++i) {
        CHECK(pieces[i].band == int(i));
        CHECK(pieces[i].brep->IsSolid());
        total += std::abs(dn::brepVolumeProperties(*pieces[i].brep).size);
    }
    const double full = 60000.0 * 40000 * 18000 - 28000.0 * 16000 * 18000;
    CHECK(std::abs(total - full) < 1e-4 * full);
    // A height outside the solid is left out; none inside: the solid whole, band 0.
    auto one = dn::splitAtHeights(*block, {30000}, kTol, why);
    CHECK(one.size() == 1 && one[0].band == 0);
}

// A mass only divided into bands is not a changed mass: no ghost of the step before (42C's B8).
#include "core/DiagramStoryboard.h"

TEST(batch42d_division_draws_no_ghost)
{
    auto block = courtyardBlock();
    if (!block) return;
    dn::Document doc;
    const dn::ObjectId m = doc.add(*block);
    dn::FrameCheckpoint before;
    before.objects = doc.objects();
    std::string why;
    auto pieces = dn::splitAtHeights(*block, {4500}, kTol, why);
    CHECK(pieces.size() == 2);
    doc.remove(m);
    const char* roles[] = {"program:com", "program:res"};
    for (auto& p : pieces) {
        const dn::ObjectId id = doc.add(*p.brep);
        doc.setObjectUserStrings(id, {{"Diagram.Role", roles[std::min(p.band, 1)]}});
    }
    dn::FrameCheckpoint after;
    after.objects = doc.objects();
    dn::DiagramFrame f;
    f.title = "PROGRAM";
    f.before = &before, f.after = &after;
    const auto steps = dn::diagramStepsFromFrames({f}, kTol);
    CHECK(steps.size() == 1);
    if (steps.empty()) return;
    int ghosts = 0, coloured = 0;
    for (const auto& o : steps[0].objects) {
        std::fprintf(stderr, "  role '%s'\n", o.role.c_str());
        ghosts += o.role == "previous" || o.role == "removed" || o.role == "operated";
        coloured += o.role.rfind("program:", 0) == 0;
    }
    CHECK(ghosts == 0 && coloured == 2);
    CHECK(!steps[0].changed);
}

// ---- 5. Units from the command line; a layer name with spaces; the Boolean command says how it was made.
#include "core/CommandRunner.h"
#include "core/ToolsFiles.h"

namespace {
// One line played as a script line (MCP's run_command), words split as typed.
struct Player {
    dn::Document& doc;
    dn::CommandRunner& run;
    dn::CommandFilePlayer player{run};
    std::string said;
    Player(dn::Document& d, dn::CommandRunner& r) : doc(d), run(r)
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    void line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
    }
};
}  // namespace

TEST(batch42d_units_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    Player p{doc, run};
    auto typed = [&](const std::string& l) { p.line(l); };
    auto b = box(0, 0, 0, 100, 100, 100);
    const dn::ObjectId id = doc.add(*b);
    typed("Units Meters");
    CHECK(!run.active() && doc.units() == ON::LengthUnitSystem::Meters);
    CHECK(std::abs(doc.find(id)->geometry->BoundingBox().m_max.x - 0.1) < 1e-9);
    typed("Undo");
    CHECK(doc.units() == ON::LengthUnitSystem::Millimeters && std::abs(doc.find(id)->geometry->BoundingBox().m_max.x - 100) < 1e-9);
    typed("Units Scale=No cm");  // options right after the name, as every command takes them
    CHECK(doc.units() == ON::LengthUnitSystem::Centimeters && std::abs(doc.find(id)->geometry->BoundingBox().m_max.x - 100) < 1e-9);
    typed("Units Parsecs");
    std::fprintf(stderr, "  %s", p.said.c_str());
    CHECK(p.said.find("Unknown units") != std::string::npos);
}

TEST(batch42d_change_layer_spaces_hint)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    Player p{doc, run};
    auto b = box(0, 0, 0, 1, 1, 1);
    doc.setSelection({doc.add(*b)});
    p.line("ChangeLayer New Option A");
    std::fprintf(stderr, "  %s note '%s'\n", p.said.c_str(), p.player.note().c_str());
    std::fprintf(stderr, "  ended %s: '%s'\n", run.lastEnded().name.c_str(), run.lastEnded().wordsAfterEnd.c_str());
    CHECK(run.lastEnded().wordsAfterEnd.find("quotes") != std::string::npos);
}

TEST(batch42d_boolean_command_note)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) {
        if (m.find(": cancelled") == std::string::npos) said = m;
    });
    auto block = courtyardBlock();
    if (!block) return;
    const dn::ObjectId m = doc.add(*block);
    auto cutter = box(-1000, -1000, 6000, 61000, 12000, 20000);
    const dn::ObjectId c = doc.add(*cutter);
    doc.setSelection({m});
    run.typed("BooleanDifference");
    doc.setSelection({c});
    run.input(dn::Input::enter());
    std::fprintf(stderr, "  %s\n", said.c_str());
    CHECK(!doc.find(m) && !doc.find(c) && doc.objects().size() == 1);
    // Card 77L: faces in one plane are cut along each other's edges now, so this one is exact and needs no note; were it
    // moved a hair instead, the message would have to say so.
    const double full = 60000.0 * 40000 * 18000 - 28000.0 * 16000 * 18000, left = full - 60000.0 * 12000 * 12000;
    const auto* made = doc.objects().size() == 1 ? ON_Brep::Cast(doc.objects().front().geometry.get()) : nullptr;
    const double v = made ? std::abs(dn::brepVolumeProperties(*made).size) : 0;
    std::fprintf(stderr, "  volume %.6g of %.6g\n", v, left);
    CHECK(std::abs(v - left) < 1e-9 * full || said.find("Faces lay in one plane") != std::string::npos);
}

// ---- Taste: an exploded axon of a detailed building, each floor simple by default (slab, outer walls, large parts).
#include "core/Diagram.h"

TEST(batch42d_exploded_simple_floors)
{
    dn::DiagramRequest rq;
    rq.kind = dn::DiagramKind::Exploded;
    rq.steps = {dn::diagramTowerExample("structure")};
    const dn::DiagramSheet simple = dn::buildDiagram(rq);
    rq.explodeDetail = "full";
    const dn::DiagramSheet full = dn::buildDiagram(rq);
    CHECK(simple.partNames == full.partNames);
    CHECK(simple.partNames == std::vector<std::string>({"1F", "2F", "3F", "4F", "5F", "6F", "RF"}));
    const size_t a = simple.tiles.empty() ? 0 : simple.tiles[0].items.size(), b = full.tiles.empty() ? 0 : full.tiles[0].items.size();
    std::fprintf(stderr, "  items: simple %zu, full %zu\n", a, b);
    CHECK(a > 0 && a < b * 3 / 4);  // much lighter
    rq.explodeDetail = "simple";
    CHECK(dn::checkDiagram(simple, &rq).ok());
}
