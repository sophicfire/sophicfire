// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 77K (docs/commands/batch77_features.md, 77K): the leftovers of 62E (the push effector by the clones' real
// extents, colours inside instances), 52D (sourced quick-check ranges with their basis, a hypar on two low supports
// is no cantilever, a diagrid's angle, a frame's bracket), 60C (changes outside the undo history counted as revisions,
// who made a change by the request's source), 71E (the user's own assets renamed and removed; the thumbnail key
// carries the drawing's version) and 71F (node tool options remembered).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "core/ActionLog.h"
#include "core/Assets.h"
#include "core/Blocks.h"
#include "core/Cloner.h"
#include "core/Command.h"
#include "core/Document.h"
#include "core/StructureLayout.h"
#include "core/StructureQuick.h"
#include "testing.h"

namespace fs = std::filesystem;
namespace st = dn::structure;

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::shared_ptr<const ON_Geometry> brepOf(ON_Surface* s)
{
    ON_Brep* b = ON_Brep::New();
    b->Create(s);
    return std::shared_ptr<const ON_Geometry>(b);
}

// A hyperbolic paraboloid over a square of side 2a: two opposite corners on the ground, the other two `h` up.
std::shared_ptr<const ON_Geometry> saddle(double a, double h)
{
    auto* s = new ON_NurbsSurface(3, false, 2, 2, 2, 2);
    s->MakeClampedUniformKnotVector(0, 1);
    s->MakeClampedUniformKnotVector(1, 1);
    s->SetCV(0, 0, P(-a, -a, h));
    s->SetCV(1, 0, P(a, -a, 0));
    s->SetCV(0, 1, P(-a, a, 0));
    s->SetCV(1, 1, P(a, a, h));
    return brepOf(s);
}

std::shared_ptr<const ON_Geometry> box(double x, double y, double z)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(x, 0, 0), P(x, y, 0), P(0, y, 0), P(0, 0, z), P(x, 0, z), P(x, y, z), P(0, y, z)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

st::LayoutResult lay(std::shared_ptr<const ON_Geometry> form, const std::string& system, st::Grid grid = st::Grid::Auto)
{
    st::LayoutRequest rq;
    rq.forms = {std::move(form)};
    rq.system = system;
    rq.grid = grid;
    rq.metersPerUnit = 1;
    return st::layout(rq);
}

const st::QuickCheck* checkOf(const st::Quick& q, const std::string& id)
{
    for (const auto& c : q.checks)
        if (c.id == id) return &c;
    return nullptr;
}

void show(const char* what, const st::Quick& q)
{
    std::printf("  %s: %s\n", what, st::quickLine(q, false).c_str());
    for (const auto& c : q.checks) std::printf("    %s %s [%s]\n", c.ok ? "ok " : "OUT", c.text.c_str(), c.basis.c_str());
}

dn::ClonerDef cloner(dn::ClonerMode m, std::vector<std::pair<std::string, std::string>> values)
{
    dn::ClonerDef d = dn::defaultCloner(m);
    for (const auto& [n, v] : values) {
        std::string why;
        if (!dn::setClonerParam(d, n, v, nullptr, why)) std::printf("    setClonerParam %s=%s: %s\n", n.c_str(), v.c_str(), why.c_str());
    }
    return d;
}

void addPush(dn::ClonerDef& d)
{
    dn::Effector e = dn::defaultEffector(dn::EffectorKind::Push);
    e.id = "e" + std::to_string(d.nextId++);
    std::string why;
    dn::setEffectorParam(e, "Iterations", "60", nullptr, why);
    d.effectors.push_back(e);
}

}  // namespace

// ---- 62E: the push effector by the clones' boxes ------------------------------------------------------------------------

TEST(fixes_77k_push_uses_the_clones_extents)
{
    // A row of 12 bars crowded 0.1 apart, each 1 wide along the row and 10 long across it: pushed apart to about their
    // width (1), not their half-length as a sphere (5 each, 10 apart).
    dn::ClonerDef probe = cloner(dn::ClonerMode::Linear, {{"Count", "2"}, {"Spacing", "1"}, {"Origin", "0,0,0"}});
    const auto two = dn::computeClones(probe, {ON_BoundingBox(P(-0.5, -0.5, -0.5), P(0.5, 0.5, 0.5))});
    CHECK(two.size() == 2);
    if (two.size() != 2) return;
    ON_3dVector along = two[1].p - two[0].p;
    along.Unitize();
    const bool alongX = std::abs(along.x) > 0.9;
    const ON_BoundingBox bar = alongX ? ON_BoundingBox(P(-0.5, -5, -0.5), P(0.5, 5, 0.5)) : ON_BoundingBox(P(-5, -0.5, -0.5), P(5, 0.5, 0.5));
    dn::ClonerDef row = cloner(dn::ClonerMode::Linear, {{"Count", "12"}, {"Spacing", "0.1"}, {"Origin", "0,0,0"}});
    addPush(row);
    const auto pushed = dn::computeClones(row, {bar});
    double closest = 1e9, span = 0;
    for (size_t i = 0; i < pushed.size(); ++i)
        for (size_t j = i + 1; j < pushed.size(); ++j) {
            const double d = pushed[i].p.DistanceTo(pushed[j].p);
            closest = std::min(closest, d);
            span = std::max(span, d);
        }
    std::printf("  12 bars (1 x 10) 0.1 apart -> closest %.3g, row %.3g long (a sphere push: about 110)\n", closest, span);
    CHECK(closest > 0.7);
    CHECK(span < 30);
    // Cubes still end about their size apart.
    dn::ClonerDef cubes = cloner(dn::ClonerMode::Linear, {{"Count", "20"}, {"Spacing", "0.1"}, {"Origin", "0,0,0"}});
    addPush(cubes);
    const auto pc = dn::computeClones(cubes, {ON_BoundingBox(P(-1, -1, -1), P(1, 1, 1))});
    double c2 = 1e9;
    for (size_t i = 0; i < pc.size(); ++i)
        for (size_t j = i + 1; j < pc.size(); ++j) c2 = std::min(c2, pc[i].p.DistanceTo(pc[j].p));
    CHECK(c2 > 1.5);
}

// ---- 62E / 71E: an instance's pieces say where their colour came from -----------------------------------------------

TEST(fixes_77k_block_pieces_know_their_colour)
{
    dn::Document doc;
    const dn::ObjectId a = doc.add(*box(1, 1, 1));
    doc.setObjectColor(a, ON_Color(200, 30, 30));
    const dn::ObjectId b = doc.add(*box(2, 2, 2));  // no colour of its own: its layer's
    std::string why;
    const dn::ObjectId inst = dn::makeBlock(doc, {a, b}, P(0, 0, 0), "Two", &why);
    CHECK(inst != 0);
    const dn::Object* o = doc.find(inst);
    CHECK(o != nullptr);
    if (!o) return;
    const auto pieces = dn::blockPieces(doc, *o);
    CHECK(pieces.size() == 2);
    int own = 0, layer = 0;
    for (const auto& p : pieces) {
        CHECK(p.colorDepth == 0);
        if (p.colorFromLayer) ++layer;
        else if (p.color == ON_Color(200, 30, 30)) ++own;
    }
    CHECK(own == 1 && layer == 1);
}

// ---- 52D: sourced ranges, their basis, the hypar, the diagrid, cold-bent glass ---------------------------------------

TEST(fixes_77k_structure_checks_carry_their_basis)
{
    const auto lr = lay(box(36, 24, 12), "regular_skin");
    const st::Quick q = st::quick(lr);
    show("regular frame + skin", q);
    CHECK(!q.checks.empty());
    for (const auto& c : q.checks) CHECK(!c.basis.empty() && !c.basisZh.empty());
    // The frame's column bay reads as a bay (not "grid") and its bracket stays within 3 m in a 36 x 24 box.
    const st::QuickCheck* bay = checkOf(q, "panel_m");
    if (bay) CHECK(bay->text.find("Column bay") != std::string::npos);
    const st::QuickCheck* bracket = checkOf(q, "bracket_m");
    CHECK(bracket == nullptr || bracket->ok);
    // The report prints the basis under each check, in both languages.
    CHECK(st::quickReport(q, false).find("basis:") != std::string::npos);
    CHECK(st::quickReport(q, true).find("依据") != std::string::npos);
    // Written out and read back with it.
    const auto back = st::quickFromJson(st::quickJson(q));
    CHECK(back && back->checks.size() == q.checks.size() && (back->checks.empty() || back->checks[0].basis == q.checks[0].basis));
}

TEST(fixes_77k_skin_brackets_stay_inside_the_skin)
{
    // Seen on a building made with its structure: slanting brackets ended on the skin with their middle, so their corners
    // came out of the walls.
    const auto lr = lay(box(34, 28, 15.3), "regular_skin");
    const ON_Mesh mesh = st::memberMesh(lr.members, {st::Role::Bracket});
    CHECK(mesh.m_V.Count() > 100);
    const ON_BoundingBox b = mesh.BoundingBox(), f = box(34, 28, 15.3)->BoundingBox();
    std::printf("  brackets %.3f %.3f .. %.3f %.3f in a form %.3f %.3f .. %.3f %.3f\n", b.m_min.x, b.m_min.y, b.m_max.x, b.m_max.y, f.m_min.x, f.m_min.y, f.m_max.x, f.m_max.y);
    CHECK(b.m_min.x > f.m_min.x + 0.05 && b.m_min.y > f.m_min.y + 0.05 && b.m_max.x < f.m_max.x - 0.05 && b.m_max.y < f.m_max.y - 0.05);
    CHECK(b.m_min.x < f.m_min.x + 0.3 && b.m_max.x > f.m_max.x - 0.3);  // and still reach it
}

TEST(fixes_77k_hypar_on_two_low_supports_is_no_cantilever)
{
    // A hypar shell standing on its two low corners: its high corners are free edges of a shell, not cantilevers, and two
    // supports are not "too far apart".
    const st::Quick q = st::quick(lay(saddle(10, 8), "hypar_shell"));
    show("hypar shell", q);
    const st::QuickCheck* ratio = checkOf(q, "cantilever_ratio");
    const st::QuickCheck* arm = checkOf(q, "cantilever_m");
    const st::QuickCheck* supports = checkOf(q, "support_spacing_m");
    CHECK(ratio == nullptr && arm == nullptr);
    CHECK(supports == nullptr || supports->ok);
}

TEST(fixes_77k_diagrid_angle_checked)
{
    const st::Quick q = st::quick(lay(box(30, 30, 80), "diagrid_exoskeleton"));
    show("diagrid tower", q);
    const st::QuickCheck* angle = checkOf(q, "diagonal_deg");
    CHECK(angle != nullptr);
    if (angle) {
        CHECK(angle->value > 10 && angle->value < 85);
        CHECK(angle->text.find("°") != std::string::npos);
        CHECK(!angle->basis.empty());
    }
}

TEST(fixes_77k_cold_bent_limit_by_panel_size)
{
    // The cold-bent limit follows the panel: the plate's twisting stress (thin plate, E 70 GPa, 10 MPa long-term) or the
    // share of the diagonal, whichever is less; never the old fixed 50 mm.
    const st::Flatness f = st::flatness();
    CHECK(std::abs(f.coldBentShare - 0.0125) < 1e-9 && f.stressMpa > 0 && f.modulusMpa > 0);
    const double small = st::coldBentLimitMm(1.2, f), mid = st::coldBentLimitMm(3, f), big = st::coldBentLimitMm(5, f);
    std::printf("  cold-bent limit: 1.2 m %.0f mm, 3 m %.0f mm, 5 m %.0f mm\n", small, mid, big);
    CHECK(small > 0 && small < mid && mid < big);
    CHECK(small <= f.coldBentShare * 1200 + 1e-6);
    CHECK(st::coldBentPlyMm(1.0) < st::coldBentPlyMm(4.0));
}

// ---- 60C: changes outside the undo history, who made them -------------------------------------------------------------

TEST(fixes_77k_outside_changes_are_revisions)
{
    dn::Document doc;
    bool ai = false;
    doc.setChangeByAi([&] { return ai; });
    doc.markOutsideState();
    const unsigned long r0 = doc.revision();
    CHECK(!doc.noteOutsideChanges());  // nothing changed
    doc.setGuides({ON_Line(P(0, 0), P(10, 0))});
    CHECK(doc.noteOutsideChanges());
    CHECK(doc.revision() == r0 + 1);
    CHECK(!doc.noteOutsideChanges());  // counted once
    ai = true;
    doc.setBalloonLab("{\"balloons\": []}");
    doc.setNodeGraph("{\"nodes\": []}");
    CHECK(doc.noteOutsideChanges());
    const auto log = doc.revisions().since(r0);
    CHECK(log.size() == 2);
    if (log.size() == 2) {
        CHECK(!log[0].byAi && log[0].what.find("guides") != std::string::npos);
        CHECK(log[1].byAi && log[1].what.find("BalloonLab") != std::string::npos && log[1].what.find("node graph") != std::string::npos);
    }
    // An undo step records its source at its end.
    ai = false;
    doc.beginUndo("Box");
    doc.add(*box(1, 1, 1));
    doc.endUndo();
    const auto last = doc.revisions().since(doc.revision() - 1);
    CHECK(last.size() == 1 && !last[0].byAi);
    // Put back with a restore: no change of its own.
    dn::Document copy;
    copy.restoreFrom(doc);
    CHECK(!copy.noteOutsideChanges());
}

// ---- 71E: the user's own assets renamed and removed ------------------------------------------------------------------

TEST(fixes_77k_user_assets_rename_and_remove)
{
    const fs::path folder = fs::temp_directory_path() / "dnurbs_77k_assets";
    std::error_code ec;
    fs::remove_all(folder, ec);
    fs::create_directories(folder, ec);
    dn::Document doc;
    const dn::ObjectId id = doc.add(*box(1, 1, 1));
    dn::assets::SaveRequest r;
    r.name = "Test Crate";
    r.ids = {id};
    std::string why;
    const auto saved = dn::assets::save(doc, r, folder.string(), &why);
    CHECK(saved.has_value());
    if (!saved) return;
    CHECK(dn::assets::renameUserAsset(folder.string(), saved->id, "Renamed Crate", "改名的箱子", &why));
    auto lib = dn::assets::load(folder.string(), nullptr);
    const dn::assets::Asset* a = lib.find("user:" + saved->id);
    CHECK(a && a->name == "Renamed Crate" && a->nameZh == "改名的箱子");
    CHECK(!dn::assets::renameUserAsset(folder.string(), "../nope", "x", "", &why));
    CHECK(!dn::assets::removeUserAsset(folder.string(), "no-such-asset", &why));
    CHECK(dn::assets::removeUserAsset(folder.string(), saved->id, &why));
    lib = dn::assets::load(folder.string(), nullptr);
    CHECK(lib.find("user:" + saved->id) == nullptr);
    CHECK(fs::exists(folder / "removed" / (saved->id + ".json")));  // kept, not deleted
    fs::remove_all(folder, ec);
}

// ---- 71C: an arrow dragged in FilletEdge recorded as its option -------------------------------------------------------

TEST(fixes_77k_fillet_drag_recorded_as_radius)
{
    dn::Document doc;
    dn::ActionRecorder rec{doc};
    rec.commandStarted("FilletEdge", "", {});
    dn::Prompt edges;
    edges.text = "Select edges to fillet";
    edges.options = {{"Radius", "1"}};
    rec.commandInput(dn::Input::pickedEdges({{1, 0}}), edges);
    dn::Input drag{dn::Input::Kind::Drag, P(0, 0), {}, 0};
    for (int part : {0, 1, 2}) {
        drag.part = part;
        rec.commandInput(drag, edges);  // the arrow dragged: no word of its own
    }
    dn::Prompt after = edges;
    after.options = {{"Radius", "2.5"}};  // the size it left
    rec.commandInput(dn::Input::enter(), after);
    rec.commandEnded("FilletEdge", true);
    std::string last;
    for (const auto& l : rec.lines()) last = l.text;
    std::printf("  recorded: %s\n", last.c_str());
    CHECK(last.find("Radius=2.5") != std::string::npos);
    CHECK(last.find("# note") == std::string::npos && last.find("dragged") == std::string::npos);
}
