// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 53 (docs/commands/batch53_plan.md): the second step's architecture objects. 53A columns and beams: on grid
// lines and levels, following them, beams joined to columns, the file, undo, millimetre and metre models, the commands.
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/ObjectInfo.h"
#include "core/arch/ArchObject.h"
#include "testing.h"

namespace {

using dn::arch::Kind;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

bool near(double a, double b, double rel = 2e-3) { return std::abs(a - b) <= rel * std::max(1.0, std::abs(b)); }
double fact(const dn::Document& doc, dn::ObjectId id, const char* k)
{
    const dn::Object* o = doc.find(id);
    const auto d = o ? dn::arch::dataOf(*o) : std::nullopt;
    return d ? d->facts.num(k, -1) : -1;
}
std::string param(const dn::Document& doc, dn::ObjectId id, const char* k)
{
    const dn::Object* o = doc.find(id);
    const auto d = o ? dn::arch::dataOf(*o) : std::nullopt;
    return d ? d->params.str(k) : std::string("?");
}
dn::json::Value J(const std::string& text)
{
    auto v = dn::json::parse(text);
    return v ? *v : dn::json::Value::object();
}
std::vector<dn::ObjectId> ofKind(const dn::Document& doc, Kind k)
{
    std::vector<dn::ObjectId> out;
    for (const auto& o : doc.objects())
        if (dn::arch::kindOf(o) == k) out.push_back(o.id);
    return out;
}
dn::ObjectId named(const dn::Document& doc, const std::string& name)
{
    for (const auto& o : doc.objects())
        if (o.name == name) return o.id;
    return 0;
}
ON_BoundingBox box(const dn::Document& doc, dn::ObjectId id) { return dn::objectBox(doc, *doc.find(id)); }
void moveBy(dn::Document& doc, dn::ObjectId id, const ON_3dVector& v)
{
    doc.beginUndo("Move");
    const dn::Object* o = doc.find(id);
    std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
    ON_Xform xf = ON_Xform::TranslationTransformation(v);
    g->Transform(xf);
    doc.replace(id, *g, &xf);
    doc.endUndo();
}
bool solid(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    return b && b->IsValid() && b->m_F.Count() > 0;
}

// Runs a command as typed: options held, then the inputs ("Enter" presses Enter).
struct Runner {
    dn::Document& doc;
    dn::CommandRunner run;
    std::vector<std::string> said;
    explicit Runner(dn::Document& d) : doc(d), run(d)
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
    }
    bool line(const std::string& name, std::vector<std::string> inputs)
    {
        std::vector<std::pair<std::string, std::string>> held;
        for (const auto& w : inputs)
            if (auto nv = dn::CommandRunner::optionAssignment(w)) held.push_back(*nv);
        run.holdOptions(held);
        run.start(name, "");
        for (const auto& w : inputs) {
            if (dn::CommandRunner::optionAssignment(w)) continue;
            if (w == "Enter") run.input(dn::Input::enter());
            else run.typed(w);
        }
        if (run.active()) run.input(dn::Input::enter());
        return !run.active();
    }
};

// A frame: three levels `storey` apart, grid lines A-D (x, `bay` apart) and 1-3 (y, `span` apart), a column at every
// crossing on Level 1 (by the command, on the grid lines), beams between neighbours (by the command).
struct Frame {
    dn::Document doc;
    double s = 1;  // model units per millimetre
    std::vector<dn::ObjectId> grids;
    explicit Frame(bool metres = false)
    {
        if (metres) doc.setUnits(ON::LengthUnitSystem::Meters), s = 0.001;
        doc.beginUndo("setup");
        dn::arch::addLevels(doc, 3, 0, 3000 * s);
        const char* xs[] = {"A", "B", "C", "D"};
        for (int i = 0; i < 4; ++i)
            grids.push_back(dn::arch::create(doc, Kind::Grid, J(std::string("{\"name\": \"") + xs[i] + "\"}"), {P(i * 6000 * s, -1000 * s), P(i * 6000 * s, 11000 * s)}));
        for (int j = 0; j < 3; ++j)
            grids.push_back(dn::arch::create(doc, Kind::Grid, J("{\"name\": \"" + std::to_string(j + 1) + "\"}"), {P(-1000 * s, j * 5000 * s), P(19000 * s, j * 5000 * s)}));
        doc.endUndo();
    }
};

}  // namespace

TEST(arch53_columns_and_beams_on_a_grid)
{
    Frame f;
    auto& doc = f.doc;
    Runner r(doc);
    doc.setSelection(f.grids);
    CHECK(r.line("ArchColumn", {"Width=400", "Depth=400"}));
    const auto cols = ofKind(doc, Kind::Column);
    CHECK(cols.size() == 12);
    const dn::ObjectId b2 = named(doc, "Column B-2");
    CHECK(b2 != 0);
    if (!b2) return;
    // On the crossing, from Level 1 up to Level 2 (3000 high), 400 x 400.
    ON_BoundingBox bb = box(doc, b2);
    CHECK(near(bb.Center().x, 6000) && near(bb.Center().y, 5000) && near(bb.m_min.z, 0) && near(bb.m_max.z, 3000));
    CHECK(near(bb.m_max.x - bb.m_min.x, 400) && near(fact(doc, b2, "height"), 3000));
    for (auto id : cols) CHECK(solid(doc, id));
    // Beams between neighbours: 3 x 3 along x, 4 x 2 along y; on Level 2 (the columns' top), top at 3000, between the
    // columns' faces.
    doc.setSelection(cols);
    CHECK(r.line("ArchBeam", {"Width=300", "Depth=600"}));
    const auto beams = ofKind(doc, Kind::Beam);
    CHECK(beams.size() == 17);
    int x6 = 0, y5 = 0;
    for (auto id : beams) {
        CHECK(solid(doc, id));
        const double span = fact(doc, id, "span");
        if (near(span, 6000)) {
            ++x6;
            CHECK(near(fact(doc, id, "clear_span"), 5600));
        }
        if (near(span, 5000)) {
            ++y5;
            CHECK(near(fact(doc, id, "clear_span"), 4600));
        }
        CHECK(near(box(doc, id).m_max.z, 3000) && near(box(doc, id).m_min.z, 2400));
        CHECK(!param(doc, id, "start_column").empty() && !param(doc, id, "end_column").empty());
    }
    CHECK(x6 == 9 && y5 == 8);
    // get_object: a column knows its beams, grid lines and level; a beam its columns.
    const dn::Info cd = dn::arch::details(doc, *doc.find(b2));
    CHECK(cd.get("beams") && cd.get("beams")->list.size() == 4);
    CHECK(cd.get("grid") && cd.get("grid")->list.size() == 2 && cd.get("grid")->list[0].text == "B");
    CHECK(cd.get("top_level") && cd.get("top_level")->text == "Level 2");
    const dn::Info bd = dn::arch::details(doc, *doc.find(beams[0]));
    CHECK(bd.get("columns") && bd.get("columns")->get("start") && bd.get("columns")->get("start")->get("name"));
    // Level 1's storey 3000 -> 3600: the columns reach up, the beams go up with Level 2, in one undo step.
    const size_t steps = doc.undoCount();
    doc.beginUndo("ArchSet");
    dn::arch::Report rep;
    std::string why;
    CHECK(dn::arch::setParams(doc, ofKind(doc, Kind::Level)[0], J("{\"storey_height\": 3600}"), &why, &rep));
    doc.endUndo();
    CHECK(doc.undoCount() == steps + 1);
    CHECK(near(fact(doc, b2, "height"), 3600) && near(box(doc, beams[0]).m_max.z, 3600));
    doc.undo();
    CHECK(near(fact(doc, b2, "height"), 3000) && near(box(doc, beams[0]).m_max.z, 3000));
    // Grid line B moves 1000 east: its columns follow, and the beams joined to them.
    moveBy(doc, f.grids[1], ON_3dVector(1000, 0, 0));
    CHECK(near(box(doc, b2).Center().x, 7000));
    int x7 = 0, x5 = 0;
    for (auto id : beams) {
        if (near(fact(doc, id, "span"), 7000)) ++x7;
        if (near(fact(doc, id, "span"), 5000) && near(std::abs(box(doc, id).m_max.y - box(doc, id).m_min.y), 300)) ++x5;
    }
    CHECK(x7 == 3 && x5 == 3);
    // A column moved on its own leaves its grid lines; the beams still follow it.
    const dn::ObjectId c3 = named(doc, "Column C-3");
    moveBy(doc, c3, ON_3dVector(0, 500, 0));
    CHECK(dn::arch::dataOf(*doc.find(c3))->params.get("grid_at") == nullptr);
    CHECK(near(box(doc, c3).Center().y, 10500));
    // Delete column A-1: its beams stay where they were, let go of it and say so.
    const dn::ObjectId a1 = named(doc, "Column A-1");
    std::vector<dn::ObjectId> onA1;
    const dn::Info a1d = dn::arch::details(doc, *doc.find(a1));
    for (const auto& b : a1d.get("beams")->list) onA1.push_back(dn::ObjectId(b.get("id")->number));
    CHECK(onA1.size() == 2);
    if (onA1.size() != 2) return;
    const ON_BoundingBox before = box(doc, onA1[0]);
    doc.beginUndo("Delete");
    doc.remove(a1);
    doc.endUndo();
    CHECK(doc.find(onA1[0]) && doc.find(onA1[1]));
    CHECK(near(box(doc, onA1[0]).m_min.x, before.m_min.x - 200) || near(box(doc, onA1[0]).m_min.y, before.m_min.y - 200));  // now to the point
    CHECK(param(doc, onA1[0], "start_column").empty() || param(doc, onA1[0], "end_column").empty());
    doc.undo();
    CHECK(doc.find(a1) != nullptr);
    // The same crossing on Level 2: its name says the level.
    doc.setSelection(f.grids);
    CHECK(r.line("ArchColumn", {"Level=Level_2"}));
    CHECK(named(doc, "Column B-2 Level 2") != 0 && ofKind(doc, Kind::Column).size() == 24);
}

TEST(arch53_columns_kinds_file_and_metres)
{
    // Sections and forms are valid solids; a fixed height; the file keeps everything and nothing is made again.
    Frame f;
    auto& doc = f.doc;
    doc.beginUndo("columns");
    std::string why;
    const auto round = dn::arch::create(doc, Kind::Column, J("{\"section\": \"round\", \"width\": 500}"), {P(0, 0)}, &why);
    const auto ic = dn::arch::create(doc, Kind::Column, J("{\"section\": \"i\", \"width\": 300, \"depth\": 400, \"rotation\": 90}"), {P(6000, 0)}, &why);
    const auto fl = dn::arch::create(doc, Kind::Column, J("{\"form\": \"mushroom\", \"section\": \"round\", \"width\": 450}"), {P(12000, 0)}, &why);
    const auto um = dn::arch::create(doc, Kind::Column, J("{\"form\": \"umbrella\"}"), {P(18000, 0)}, &why);
    const auto br = dn::arch::create(doc, Kind::Column, J("{\"form\": \"tree\"}"), {P(0, 5000)}, &why);
    const auto fixed = dn::arch::create(doc, Kind::Column, J("{\"height\": 2000, \"level\": \"Level 2\"}"), {P(6000, 5000)}, &why);
    const auto tall = dn::arch::create(doc, Kind::Column, J("{\"to_level\": \"Level 3\"}"), {P(12000, 5000)}, &why);
    doc.endUndo();
    for (auto id : {round, ic, fl, um, br, fixed, tall}) {
        CHECK(id != 0);
        if (id) CHECK(solid(doc, id));
    }
    CHECK(param(doc, fl, "form") == "flared" && param(doc, br, "form") == "branching");
    CHECK(near(box(doc, ic).m_max.y - box(doc, ic).m_min.y, 300) && near(box(doc, ic).m_max.x - box(doc, ic).m_min.x, 400));  // turned 90
    CHECK(near(box(doc, fixed).m_min.z, 3000) && near(box(doc, fixed).m_max.z, 5000));
    CHECK(near(box(doc, tall).m_max.z, 6000));
    CHECK(box(doc, um).m_max.x - box(doc, um).m_min.x > 2000);  // its canopy
    // Refusals.
    CHECK(dn::arch::create(doc, Kind::Column, J("{\"section\": \"star\"}"), {P(0, 0)}, &why) == 0 && why.find("section") != std::string::npos);
    CHECK(dn::arch::create(doc, Kind::Beam, J("{}"), {P(0, 0)}, &why) == 0);
    CHECK(dn::arch::create(doc, Kind::Beam, J("{\"start_column\": " + std::to_string(round) + ", \"end_column\": " + std::to_string(round) + "}"), {}, &why) == 0);
    doc.beginUndo("beam");
    const auto bm = dn::arch::create(doc, Kind::Beam, J("{\"start_column\": " + std::to_string(round) + ", \"end_column\": " + std::to_string(ic) + ", \"section\": \"i\"}"), {}, &why);
    doc.endUndo();
    CHECK(bm != 0 && solid(doc, bm));
    // 6000 between a round 500 and an I turned 90 (400 along the beam): clear 6000 - 250 - 200.
    CHECK(near(fact(doc, bm, "clear_span"), 5550));
    // A span/depth past the common range is said.
    doc.beginUndo("long");
    const auto lng = dn::arch::create(doc, Kind::Beam, J("{\"depth\": 300}"), {P(0, 0, 3000), P(12000, 0, 3000)}, &why);
    doc.endUndo();
    CHECK(lng && dn::arch::dataOf(*doc.find(lng))->facts.str("note").find("span/depth") != std::string::npos);
    // The file.
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_arch53a.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(ofKind(back, Kind::Column).size() == ofKind(doc, Kind::Column).size() && ofKind(back, Kind::Beam).size() == 2);
    back.beginUndo("touch");
    const dn::arch::Report again = dn::arch::update(back);
    back.endUndo();
    CHECK(again.rebuilt.empty());
    std::filesystem::remove(path);
    // A metre model gives the same numbers (in metres).
    Frame fm(true);
    Runner r(fm.doc);
    fm.doc.setSelection(fm.grids);
    CHECK(r.line("ArchColumn", {"Width=0.4", "Depth=0.4"}));
    fm.doc.setSelection(ofKind(fm.doc, Kind::Column));
    CHECK(r.line("ArchBeam", {"Width=0.3", "Depth=0.6"}));
    const auto mb = ofKind(fm.doc, Kind::Beam);
    CHECK(ofKind(fm.doc, Kind::Column).size() == 12 && mb.size() == 17);
    if (!mb.empty()) CHECK(near(fact(fm.doc, mb[0], "depth"), 0.6) && (near(fact(fm.doc, mb[0], "clear_span"), 5.6) || near(fact(fm.doc, mb[0], "clear_span"), 4.6)));
}

TEST(arch53_beam_command_by_points_and_archset)
{
    Frame f;
    auto& doc = f.doc;
    Runner r(doc);
    CHECK(r.line("ArchColumn", {"Width=400", "Depth=400", "Section=Rect", "0,0", "6000,0", "6000,5000", "Enter"}));
    CHECK(ofKind(doc, Kind::Column).size() == 3);
    // Points on the columns join the beam to them; a chain: the second starts where the first ended.
    CHECK(r.line("ArchBeam", {"Width=300", "Depth=600", "0,0", "6000,0", "6000,5000", "Enter"}));
    const auto beams = ofKind(doc, Kind::Beam);
    CHECK(beams.size() == 2);
    for (auto id : beams) CHECK(!param(doc, id, "start_column").empty() && !param(doc, id, "end_column").empty());
    // ArchSet on a column: wider, round; the beams' clear spans follow.
    doc.setSelection({ofKind(doc, Kind::Column)[1]});
    CHECK(r.line("ArchSet", {"Width=600", "Section=round"}));
    CHECK(param(doc, ofKind(doc, Kind::Column)[1], "section") == "round");
    CHECK(near(fact(doc, beams[0], "clear_span"), 6000 - 200 - 300));
    // A column's height to Storey and back to a number.
    doc.setSelection({ofKind(doc, Kind::Column)[0]});
    CHECK(r.line("ArchSet", {"Height=2500"}));
    CHECK(near(fact(doc, ofKind(doc, Kind::Column)[0], "height"), 2500));
    CHECK(r.line("ArchSet", {"Height=storey"}));
    CHECK(near(fact(doc, ofKind(doc, Kind::Column)[0], "height"), 3000));
    // get_object carries the arch entry.
    const dn::Info info = dn::objectDetails(doc, *doc.find(beams[0]));
    CHECK(info.get("arch") && info.get("arch")->get("kind")->text == "beam");
    // ArchRelease: plain geometry.
    doc.setSelection({beams[1]});
    CHECK(r.line("ArchRelease", {}));
    CHECK(ofKind(doc, Kind::Beam).size() == 1);
}

// ============================================================================================================ 53B

namespace {

int faces(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    return b ? b->m_F.Count() : -1;
}

}  // namespace

TEST(arch53_railing_on_stairs)
{
    Frame f;
    auto& doc = f.doc;
    Runner r(doc);
    doc.beginUndo("stairs");
    std::string why;
    // A straight stair from Level 1 to Level 2 going east from (1000, 1000), 1000 wide.
    const auto st = dn::arch::create(doc, Kind::Stair, J("{\"width\": 1000}"), {P(1000, 1000), P(5000, 1000)}, &why);
    // A U stair from Level 2 to Level 3.
    const auto su = dn::arch::create(doc, Kind::Stair, J("{\"width\": 1200, \"shape\": \"u\", \"from_level\": \"Level 2\"}"), {P(10000, 1000, 3000), P(14000, 1000, 3000)}, &why);
    doc.endUndo();
    CHECK(st && su);
    if (!st || !su) return;
    const int stairFaces = faces(doc, st);
    // The stair selected: a railing on both its sides; its own simple rails go.
    doc.setSelection({st});
    CHECK(r.line("ArchRailing", {"Infill=Bars", "Height=0"}));
    const auto rails = ofKind(doc, Kind::Railing);
    CHECK(rails.size() == 1);
    if (rails.empty()) return;
    const auto rl = rails[0];
    CHECK(solid(doc, rl) && faces(doc, st) < stairFaces);
    CHECK(near(fact(doc, rl, "height"), 900) && near(fact(doc, rl, "paths"), 2) && fact(doc, rl, "bars") > 20);
    // Up the pitch: from the floor (+ 900) to Level 2 (+ 900).
    ON_BoundingBox bb = box(doc, rl);
    CHECK(near(bb.m_max.z, 3900, 5e-3) && bb.m_min.z < 50);
    const dn::Info info = dn::arch::details(doc, *doc.find(rl));
    CHECK(info.get("host") && info.get("host")->get("kind") && info.get("host")->get("kind")->text == "stair");
    CHECK(info.get("level") && info.get("level")->text == "Level 1");
    // Level 1's storey 3000 -> 3300: the stair is made again and its railing follows.
    doc.beginUndo("ArchSet");
    CHECK(dn::arch::setParams(doc, ofKind(doc, Kind::Level)[0], J("{\"storey_height\": 3300}"), &why));
    doc.endUndo();
    CHECK(near(box(doc, rl).m_max.z, 4200, 5e-3));
    doc.undo();
    CHECK(near(box(doc, rl).m_max.z, 3900, 5e-3));
    // The U stair: the outer side only, round the landing (6 points), glass.
    doc.setSelection({su});
    CHECK(r.line("ArchRailing", {"Side=Left", "Infill=Glass", "Height=1000"}));
    const auto ru = ofKind(doc, Kind::Railing).back();
    CHECK(ru != rl && param(doc, ru, "side") == "left" && near(fact(doc, ru, "paths"), 1) && near(fact(doc, ru, "height"), 1000));
    CHECK(dn::arch::dataOf(*doc.find(ru))->pts.size() == 6);
    CHECK(near(box(doc, ru).m_max.z, 7000, 5e-3));
    // Deleting the railing gives the stair its own rails back.
    doc.beginUndo("Delete");
    doc.remove(rl);
    doc.endUndo();
    CHECK(faces(doc, st) == stairFaces);
}

TEST(arch53_railing_on_slab_edges_and_points)
{
    Frame f;
    auto& doc = f.doc;
    Runner r(doc);
    std::string why;
    doc.beginUndo("slab");
    // An 8000 x 6000 slab on Level 2 with a 2000 x 2000 hole.
    const auto sl = dn::arch::create(doc, Kind::Slab, J("{\"level\": \"Level 2\", \"loops\": [4, 4]}"),
                                     {P(0, 0, 3000), P(8000, 0, 3000), P(8000, 6000, 3000), P(0, 6000, 3000), P(3000, 2000, 3000), P(3000, 4000, 3000),
                                      P(5000, 4000, 3000), P(5000, 2000, 3000)},
                                     &why);
    doc.endUndo();
    CHECK(sl != 0);
    if (!sl) return;
    doc.setSelection({sl});
    CHECK(r.line("ArchRailing", {"Infill=Glass", "Around=Both", "Height=0"}));
    auto rails = ofKind(doc, Kind::Railing);
    CHECK(rails.size() == 1);
    if (rails.empty()) return;
    const auto rs = rails[0];
    // Round the outline set in 50 (2 x 7900 + 2 x 5900) and round the hole set out 50 (4 x 2100), closed.
    CHECK(near(fact(doc, rs, "paths"), 2) && near(fact(doc, rs, "length"), 2 * 7900 + 2 * 5900 + 4 * 2100));
    CHECK(near(fact(doc, rs, "height"), 1100));
    const double top = box(doc, sl).m_max.z;
    CHECK(near(box(doc, rs).m_min.z, top) && near(box(doc, rs).m_max.z, top + 1100));
    // Only the south edge: an open path of two points.
    doc.beginUndo("ArchSet");
    CHECK(dn::arch::setParams(doc, rs, J("{\"edges\": [0], \"around\": \"outline\"}"), &why));
    doc.endUndo();
    CHECK(near(fact(doc, rs, "paths"), 1) && near(fact(doc, rs, "length"), 8000));
    CHECK(dn::arch::dataOf(*doc.find(rs))->pts.size() == 2);
    // Refusals.
    CHECK(!dn::arch::setParams(doc, rs, J("{\"infill\": \"lace\"}"), &why) && why.find("infill") != std::string::npos);
    CHECK(dn::arch::create(doc, Kind::Railing, J("{\"host\": " + std::to_string(f.grids[0]) + "}"), {}, &why) == 0);
    CHECK(dn::arch::create(doc, Kind::Railing, J("{}"), {P(0, 0)}, &why) == 0);
    // Moved on its own: it leaves the slab and stays where it was moved to.
    const ON_BoundingBox at = box(doc, rs);
    moveBy(doc, rs, ON_3dVector(0, -1000, 0));
    CHECK(param(doc, rs, "host").empty());
    CHECK(near(box(doc, rs).m_min.y, at.m_min.y - 1000, 1e-2));
    doc.undo();
    CHECK(!param(doc, rs, "host").empty());
    // The slab goes: the railing stays where it was.
    const ON_BoundingBox was = box(doc, rs);
    doc.beginUndo("Delete");
    doc.remove(sl);
    doc.endUndo();
    CHECK(doc.find(rs) && param(doc, rs, "host").empty() && near(box(doc, rs).m_min.x, was.m_min.x));
    doc.undo();
    // Along picked points on Level 2, closed, cables; then the file keeps it and makes nothing again.
    CHECK(r.line("ArchRailing", {"Infill=Cables", "Level=Level_2", "0,8000", "4000,8000", "4000,11000", "Close"}));
    const auto rp = ofKind(doc, Kind::Railing).back();
    CHECK(rp != rs && near(fact(doc, rp, "length"), 4000 + 3000 + 5000) && near(box(doc, rp).m_min.z, 3000));
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_arch53b.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(ofKind(back, Kind::Railing).size() == 2);
    back.beginUndo("touch");
    const dn::arch::Report again = dn::arch::update(back);
    back.endUndo();
    CHECK(again.rebuilt.empty());
    std::filesystem::remove(path);
}

TEST(arch53_railing_round_a_stair_void)
{
    // A straight stair up to Level 2 inside a slab on Level 2: the slab's void round it gets a railing on three sides,
    // the side the stair arrives at stays open.
    Frame f;
    auto& doc = f.doc;
    std::string why;
    doc.beginUndo("setup");
    const auto st = dn::arch::create(doc, Kind::Stair, J("{\"width\": 1000}"), {P(2000, 3000), P(6000, 3000)}, &why);
    const auto sl = dn::arch::create(doc, Kind::Slab, J("{\"level\": \"Level 2\"}"), {P(0, 0, 3000), P(10000, 0, 3000), P(10000, 6000, 3000), P(0, 6000, 3000)}, &why);
    doc.endUndo();
    CHECK(st && sl);
    if (!st || !sl) return;
    doc.beginUndo("railing");
    const auto rv = dn::arch::create(doc, Kind::Railing, J("{\"host\": " + std::to_string(sl) + ", \"around\": \"holes\", \"infill\": \"none\"}"), {}, &why);
    doc.endUndo();
    CHECK(rv != 0);
    if (!rv) return;
    const auto d = dn::arch::dataOf(*doc.find(rv));
    CHECK(near(fact(doc, rv, "paths"), 1) && d->pts.size() == 4);  // three sides: open
    // Its open end is at the stair's top (x = 2000 + run), across the stair's width.
    const double run = dn::arch::dataOf(*doc.find(st))->facts.num("run", 0);
    CHECK(run > 0 && near(d->pts.front().x, 2000 + run, 0.02) && near(d->pts.back().x, 2000 + run, 0.02));
}

// ============================================================================================================ 53C

TEST(arch53_curtain_wall_frame_sizes)
{
    Frame f;
    auto& doc = f.doc;
    Runner r(doc);
    const std::vector<std::string> rest{"Height=0", "Level=Level_1", "ToLevel=Level_2", "0,0", "12000,0", "Enter"};
    auto with = [&](std::vector<std::string> o) {
        o.insert(o.end(), rest.begin(), rest.end());
        return r.line("ArchCurtainWall", o);
    };
    CHECK(with({"Module=1500", "Spandrel=900", "System=Unitized", "Fins=0", "Mullion=200", "MullionDepth=300", "Transom=120"}));
    CHECK(with({"Mullion=0", "MullionDepth=0", "Transom=0"}));  // (the options are remembered: the next tests start from the defaults)
    auto cws = ofKind(doc, Kind::CurtainWall);
    std::reverse(cws.begin(), cws.end());
    CHECK(cws.size() == 2);
    if (cws.size() != 2) return;
    // A mullion stands at both ends of an open wall (before: none at its end), centred on the line's ends.
    const ON_BoundingBox own = box(doc, cws[0]), wide = box(doc, cws[1]);
    CHECK(near(own.m_min.x, -27.5) && near(own.m_max.x, 12027.5));
    CHECK(near(wide.m_min.x, -100) && near(wide.m_max.x, 12100));
    CHECK(near(own.m_min.y - wide.m_min.y, 250));                             // 300 out from the glass, not 50
    CHECK(near(wide.m_min.z, -60) && near(wide.m_max.z, 3060));                  // transoms 120 high on the rows
    CHECK(near(fact(doc, cws[1], "bays"), 8) && faces(doc, cws[0]) == faces(doc, cws[1]));
    std::string why;
    doc.beginUndo("ArchSet");
    CHECK(dn::arch::setParams(doc, cws[0], J("{\"mullion\": 80}"), &why));
    CHECK(near(box(doc, cws[0]).m_max.x, 12040));
    CHECK(!dn::arch::setParams(doc, cws[0], J("{\"mullion\": 700}"), &why) && !why.empty());
    CHECK(!dn::arch::setParams(doc, cws[0], J("{\"mullion\": -5}"), &why));
    CHECK(!dn::arch::setParams(doc, cws[1], J("{\"module\": 350}"), &why));  // 200 wide mullions
    doc.endUndo();
}

TEST(arch53_curtain_wall_over_storeys)
{
    Frame f;
    auto& doc = f.doc;
    Runner r(doc);
    // Level 1 to Level 3 along 12 m: mullions 1500 apart (8 bays), a spandrel 900 over Level 2's floor.
    CHECK(r.line("ArchCurtainWall", {"Module=1500", "Spandrel=900", "System=Unitized", "Fins=0", "Height=0", "Level=Level_1", "ToLevel=Level_3", "0,0", "12000,0", "Enter"}));
    auto cws = ofKind(doc, Kind::CurtainWall);
    CHECK(cws.size() == 1);
    if (cws.empty()) return;
    const auto c = cws[0];
    CHECK(solid(doc, c) || faces(doc, c) > 0);
    CHECK(near(fact(doc, c, "length"), 12000) && near(fact(doc, c, "height"), 6000) && near(fact(doc, c, "storeys"), 2));
    CHECK(near(fact(doc, c, "bays"), 8) && near(fact(doc, c, "panels"), 24) && near(fact(doc, c, "spandrels"), 8) && near(fact(doc, c, "vision"), 16));
    CHECK(fact(doc, c, "glass_share") > 0.6 && fact(doc, c, "glass_share") < 0.95);
    CHECK(faces(doc, c) < 600);  // light: a face a panel, three a member
    ON_BoundingBox bb = box(doc, c);
    CHECK(std::abs(bb.m_min.z) < 50 && std::abs(bb.m_max.z - 6000) < 50 && bb.m_max.x - bb.m_min.x < 12200);  // frames centred on the rows
    const dn::Info info = dn::arch::details(doc, *doc.find(c));
    CHECK(info.get("top_level") && info.get("top_level")->text == "Level 3" && info.get("level")->text == "Level 1");
    // Level 1's storey 3000 -> 3400: it reaches up with Level 3, its spandrel moves with Level 2.
    std::string why;
    doc.beginUndo("ArchSet");
    CHECK(dn::arch::setParams(doc, ofKind(doc, Kind::Level)[0], J("{\"storey_height\": 3400}"), &why));
    doc.endUndo();
    CHECK(near(fact(doc, c, "height"), 6400));
    doc.undo();
    CHECK(near(fact(doc, c, "height"), 6000));
    // A finer module, the stick system and fins 300 out (on its right: -y).
    doc.beginUndo("ArchSet");
    CHECK(dn::arch::setParams(doc, c, J("{\"module\": 1200, \"system\": \"stick\", \"fins\": 300}"), &why));
    doc.endUndo();
    CHECK(near(fact(doc, c, "bays"), 10) && box(doc, c).m_min.y < -250 && box(doc, c).m_max.y < 200);
    CHECK(!dn::arch::setParams(doc, c, J("{\"system\": \"woven\"}"), &why));
    // Closed round a rectangle (picked clockwise: the outside still outward), one storey.
    CHECK(r.line("ArchCurtainWall", {"Module=2000", "Fins=200", "ToLevel=", "Level=Level_2", "0,8000", "0,14000", "8000,14000", "8000,8000", "Close"}));
    const auto cr = ofKind(doc, Kind::CurtainWall).back();
    CHECK(cr != c && near(fact(doc, cr, "length"), 28000) && near(fact(doc, cr, "height"), 3000) && near(fact(doc, cr, "spandrels"), 0));
    const ON_BoundingBox rb = box(doc, cr);
    CHECK(rb.m_min.x < -150 && rb.m_max.x > 8150 && rb.m_min.y < 7850 && std::abs(rb.m_min.z - 3000) < 50);
    // The file keeps both and makes nothing again.
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_arch53c.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(ofKind(back, Kind::CurtainWall).size() == 2);
    back.beginUndo("touch");
    const dn::arch::Report again = dn::arch::update(back);
    back.endUndo();
    CHECK(again.rebuilt.empty());
    std::filesystem::remove(path);
}

// Card 56C (fuzz, docs/commands/batch56_plan.md): a railing to a point typed far off asked for billions of bars and
// ran out of memory. Now it says so and makes nothing; a long but sane one is still made.
TEST(arch53_railing_too_long_56c)
{
    dn::Document doc;
    Runner r(doc);
    const size_t before = doc.objects().size();
    CHECK(r.line("ArchRailing", {"Infill=Bars", "0,0", "1000000000000,-1000000000000", "Enter"}));
    CHECK(doc.objects().size() == before);
    CHECK(r.line("ArchRailing", {"Infill=Bars", "0,0", "20000,0", "Enter"}));
    CHECK(ofKind(doc, Kind::Railing).size() == 1);
}
