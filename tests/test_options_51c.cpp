// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51C (docs/commands/batch51_light_bim.md, "51C 设计选项"): design options. Objects go into the options of a group
// (each option a sublayer of "Design Options::<group>"), only the primary option is shown and counted, switching hides
// the others and keeps them; taking objects out sends them back to the layers they came from with their colours; accepting
// keeps one option as ordinary objects and deletes the others (one undo step, asked first on the command line); mass
// floors (51A) follow their masses into the option and only the primary option's floors are counted; the comparison
// table and sheet have a column and a tile an option; the file keeps it all; a Wedge's variants bake into options.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/DesignOptions.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/History.h"
#include "core/LayerNames.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchObject.h"
#include "core/arch/Floors.h"
#include "core/arch/Schedule.h"
#include "testing.h"

namespace {

namespace op = dn::options;
namespace fl = dn::arch::floors;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool near(double a, double b, double t) { return std::abs(a - b) <= t; }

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
        player.play(dn::commandFileLines("FloorsFromMass First=4500 Typical=3600 Cut=1200 Headroom=2200 Thickness=200 Escape"), "reset");
        said.clear();
    }
    ~Session() { dn::setHistoryMessages(nullptr); }
    std::string line(const std::string& text)
    {
        const size_t from = said.size();
        player.play(dn::commandFileLines(text), "test");
        std::string out;
        for (size_t i = from; i < said.size(); ++i) out += said[i] + "\n";
        if (std::getenv("DN51C_VERBOSE")) std::printf("> %s\n%s", text.c_str(), out.c_str()), std::fflush(stdout);
        return out;
    }
    dn::ObjectId box(double x0, double y0, double z0, double x1, double y1, double z1, int layer = -1)
    {
        const ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        doc.beginUndo("add");
        const dn::ObjectId id = doc.add(*b, layer);
        doc.endUndo();
        return id;
    }
    // An edit in its own undo step.
    template <class F>
    void step(const char* name, F f)
    {
        doc.beginUndo(name);
        f();
        doc.endUndo();
    }
    std::string layerOf(dn::ObjectId id) const { return dn::layerFullName(doc, doc.find(id)->layer); }
    bool shown(dn::ObjectId id) const { return doc.isVisible(*doc.find(id)); }
};

int layerNamed(const dn::Document& doc, const std::string& full)
{
    for (int i = 0; i < int(doc.layers().size()); ++i)
        if (dn::layerFullName(doc, i) == full) return i;
    return -1;
}

}  // namespace

TEST(options_51c_put_primary_and_layers)
{
    Session s;
    const int site = s.doc.addLayer([&] {
        dn::Layer l = s.doc.newLayer();
        l.name = "Site";
        return l;
    }());
    const dn::ObjectId podium = s.box(0, 0, 0, 40000, 30000, 6000, site);
    const dn::ObjectId a1 = s.box(5000, 5000, 6000, 20000, 20000, 60000);
    const dn::ObjectId a2 = s.box(22000, 5000, 6000, 35000, 20000, 30000);
    const dn::ObjectId b1 = s.box(5000, 5000, 6000, 35000, 25000, 40000);
    const ON_Color before = s.doc.displayColor(*s.doc.find(a1));
    std::string why;
    s.step("options", [&] {
        CHECK(op::createGroup(s.doc, "Tower mass", {"A", "B", "C"}, &why));
        CHECK(op::put(s.doc, "Tower mass", "A", {a1, a2}) == 2);
        CHECK(op::put(s.doc, "Tower mass", "B", {b1}) == 1);
    });
    // Layers Rhino sees: Design Options::Tower mass::Tower mass A ...
    CHECK(s.layerOf(a1) == "Design Options::Tower mass::Tower mass A");
    CHECK(s.layerOf(b1) == "Design Options::Tower mass::Tower mass B");
    CHECK(layerNamed(s.doc, "Design Options::Tower mass::Tower mass C") >= 0);
    CHECK(s.layerOf(podium) == "Site");
    // A is primary (the first): shown; B and C hidden; the podium shared and shown.
    const op::Set set = op::read(s.doc);
    CHECK(set.groups.size() == 1 && set.groups[0].primary == "A" && set.groups[0].options.size() == 3);
    CHECK(s.shown(a1) && s.shown(a2) && !s.shown(b1) && s.shown(podium));
    CHECK(op::inModel(s.doc, *s.doc.find(a1)) && !op::inModel(s.doc, *s.doc.find(b1)) && op::inModel(s.doc, *s.doc.find(podium)));
    // Colours kept: drawn by its old layer's colour before, given that colour now.
    CHECK(s.doc.displayColor(*s.doc.find(a1)) == before);
    CHECK(op::members(s.doc, "Tower mass", "A").size() == 2);
    CHECK(op::members(s.doc, "tower MASS", "b") == std::vector<dn::ObjectId>{b1});
    CHECK(has(op::summary(s.doc), "Tower mass: A (primary, 2), B (1), C (0)"));
    // Undo takes the whole step back.
    CHECK(s.doc.undo());
    CHECK(op::read(s.doc).groups.empty());
    CHECK(s.layerOf(a1) == "Default" || s.layerOf(a1) == dn::layerFullName(s.doc, 0));
    CHECK(s.doc.find(a1)->color == ON_Color::UnsetColor);
    CHECK(s.doc.redo());
    CHECK(s.layerOf(b1) == "Design Options::Tower mass::Tower mass B");
}

TEST(options_51c_switch_and_work_in)
{
    Session s;
    const dn::ObjectId a = s.box(0, 0, 0, 10000, 10000, 30000);
    const dn::ObjectId b = s.box(0, 0, 0, 12000, 12000, 20000);
    s.step("options", [&] {
        op::put(s.doc, "Mass", "A", {a});
        op::put(s.doc, "Mass", "B", {b});
    });
    CHECK(s.shown(a) && !s.shown(b));
    // Work in A: its layer current; switching to B moves the current layer to B's (A is hidden).
    s.step("work", [&] { CHECK(op::workIn(s.doc, "Mass", "A")); });
    CHECK(dn::layerFullName(s.doc, s.doc.currentLayer()) == "Design Options::Mass::Mass A");
    const std::string said = s.line("SwitchOption B");
    CHECK(has(said, "SwitchOption: B is primary in Mass"));
    CHECK(!s.shown(a) && s.shown(b));
    CHECK(dn::layerFullName(s.doc, s.doc.currentLayer()) == "Design Options::Mass::Mass B");
    // A new object made now lands in B.
    const dn::ObjectId c = s.box(20000, 0, 0, 25000, 5000, 5000);
    CHECK(op::whereIs(s.doc, op::read(s.doc), *s.doc.find(c)).option == 1);
    CHECK(s.doc.undo());  // the box
    CHECK(s.doc.undo());  // the switch
    CHECK(s.shown(a) && !s.shown(b));
    // A wrong name is said, nothing changes.
    CHECK(has(s.line("SwitchOption Z Escape"), "Mass has no option Z"));
}

TEST(options_51c_take_out_and_command)
{
    Session s;
    const dn::ObjectId a = s.box(0, 0, 0, 10000, 10000, 30000);
    const dn::ObjectId b = s.box(0, 0, 0, 12000, 12000, 20000);
    // AddToOption runs at once on a selection; the group made when missing; Primary=Yes shows the option added to.
    s.doc.setSelection({a});
    std::string said = s.line("AddToOption Group=Massing Option=A Enter");
    CHECK(has(said, "AddToOption: 1 objects into Massing A"));
    s.doc.setSelection({b});
    said = s.line("AddToOption Option=B Enter");
    CHECK(has(said, "into Massing B") && has(said, "primary B"));
    CHECK(!s.shown(a) && s.shown(b));
    // Take b out: back on the default layer, its colour by layer again, shared and shown whatever the options.
    s.doc.setSelection({b});
    said = s.line("TakeOutOfOption");
    CHECK(has(said, "1 objects are shared again"));
    CHECK(s.doc.find(b)->layer == 0);
    CHECK(s.doc.find(b)->color == ON_Color::UnsetColor);
    bool keyLeft = false;
    for (const auto& kv : s.doc.find(b)->userStrings) keyLeft = keyLeft || kv.first.rfind("DNURBS.Option", 0) == 0;
    CHECK(!keyLeft);
    CHECK(op::whereIs(s.doc, op::read(s.doc), *s.doc.find(b)).shared());
    s.line("SwitchOption A");
    CHECK(s.shown(a) && s.shown(b));
}

TEST(options_51c_accept_asks_then_deletes_others)
{
    Session s;
    const dn::ObjectId shared = s.box(-5000, -5000, -100, 30000, 30000, 0);
    const dn::ObjectId a = s.box(0, 0, 0, 10000, 10000, 30000);
    const dn::ObjectId b1 = s.box(0, 0, 0, 12000, 12000, 20000);
    const dn::ObjectId b2 = s.box(14000, 0, 0, 20000, 6000, 10000);
    s.step("options", [&] {
        op::put(s.doc, "Tower", "A", {a});
        op::put(s.doc, "Tower", "B", {b1, b2});
    });
    const size_t layersBefore = s.doc.layers().size();
    // Asked first: No keeps everything.
    std::string said = s.line("AcceptOption A No");
    CHECK(s.doc.find(b1) && s.doc.find(b2));
    // Yes: B's objects deleted; A ordinary again on its old layer; the option layers and the root layer gone.
    const size_t undoBefore = s.doc.undoCount();
    said = s.line("AcceptOption A Yes");
    CHECK(has(said, "A of Tower kept (1 objects") && has(said, "2 objects of the other options deleted"));
    CHECK(!s.doc.find(b1) && !s.doc.find(b2) && s.doc.find(a) && s.doc.find(shared));
    CHECK(s.doc.find(a)->layer == 0 && s.shown(a));
    CHECK(op::read(s.doc).groups.empty());
    CHECK(layerNamed(s.doc, "Design Options") < 0);
    CHECK(s.doc.layers().size() == layersBefore - 4);  // root, group, A, B
    CHECK(s.doc.undoCount() == undoBefore + 1);  // one step
    // Undo brings it all back.
    CHECK(s.doc.undo());
    CHECK(s.doc.find(b1) && s.doc.find(b2));
    CHECK(op::read(s.doc).groups.size() == 1 && s.layerOf(b1) == "Design Options::Tower::Tower B");
    // Deleting one option (the window asks first) keeps the group.
    s.step("delete", [&] { CHECK(op::deleteOption(s.doc, "Tower", "A")); });
    CHECK(!s.doc.find(a) && op::read(s.doc).groups[0].options.size() == 1 && op::read(s.doc).groups[0].primary == "B" && s.shown(b1));
}

TEST(options_51c_compare_table)
{
    Session s;
    const dn::ObjectId a = s.box(0, 0, 0, 10000, 10000, 30000);            // 3000 m3, 30 m
    const dn::ObjectId b1 = s.box(0, 0, 0, 20000, 10000, 20000);           // 4000 m3
    const dn::ObjectId b2 = s.box(30000, 0, 0, 40000, 10000, 45000);       // 4500 m3, 45 m high
    s.step("options", [&] {
        op::put(s.doc, "Tower", "A", {a});
        op::put(s.doc, "Tower", "B", {b1, b2});
    });
    const op::Table t = op::compare(s.doc, "Tower");
    CHECK(t.columns.size() == 2);
    CHECK(t.columns[0].primary && !t.columns[1].primary);
    CHECK(near(t.columns[0].volume, 3000, 1) && near(t.columns[1].volume, 8500, 1));
    CHECK(near(t.columns[0].height, 30, 0.01) && near(t.columns[1].height, 45, 0.01));
    CHECK(t.columns[1].objects == 2);
    const std::string text = op::tableText(t);
    CHECK(has(text, "Volume (m3):  A 3 000  B 8 500 (+5 500)"));
    CHECK(has(op::tableCsv(t), "Volume (m3),3000.00,8500.00"));
    const auto j = op::tableJson(t);
    CHECK(j.str("primary") == "A");
    CHECK(op::numberText(12480) == "12 480" && op::numberText(-3.5) == "-3.50" && op::deltaText(10, 10) == "");
}

TEST(options_51c_mass_floors_follow_and_count_primary_only)
{
    Session s;
    const dn::ObjectId a = s.box(0, 0, 0, 30000, 20000, 20000);   // 600 m2 a floor
    const dn::ObjectId b = s.box(0, 0, 0, 20000, 20000, 30000);   // 400 m2 a floor, taller
    s.step("options", [&] {
        op::put(s.doc, "Mass", "A", {a});
        op::put(s.doc, "Mass", "B", {b});
    });
    // Floors on A (shown, primary), worked in: the slabs follow A into its option at the step's end; the levels made in
    // A are shared by every scheme.
    s.step("work", [&] { op::workIn(s.doc, "Mass", "A"); });
    s.doc.setSelection({a});
    std::string said = s.line("FloorsFromMass Levels=New Ground=0 First=4500 Typical=3600 Count=4 Enter");
    CHECK(has(said, "FloorsFromMass:"));
    // Floors on B too (on the same levels).
    s.line("SwitchOption B");
    s.doc.setSelection({b});
    said = s.line("FloorsFromMass Levels=All Enter");
    CHECK(has(said, "FloorsFromMass:"));
    int slabsA = 0, slabsB = 0;
    const op::Set set = op::read(s.doc);
    for (const auto& o : s.doc.objects())
        if (dn::arch::kindOf(o) == dn::arch::Kind::Slab) {
            const op::Where w = op::whereIs(s.doc, set, o);
            slabsA += w.option == 0, slabsB += w.option == 1;
        }
    CHECK(slabsA == 4 && slabsB == 4);
    int levels = 0, sharedLevels = 0;
    for (const auto& o : s.doc.objects())
        if (dn::arch::kindOf(o) == dn::arch::Kind::Level) ++levels, sharedLevels += op::whereIs(s.doc, set, o).shared();
    CHECK(levels == 4 && sharedLevels == 4);
    // floorAreas (the schedule's numbers) counts only B now; A after switching back.
    double total = 0;
    for (const auto& f : fl::floorAreas(s.doc)) total += f.counted;
    CHECK(near(total, 4 * 400e6, 1e6));
    // The schedule (51B) counts only the primary option too; the comparison's column of B is the same number.
    namespace sc = dn::arch::schedule;
    const double gfaB = sc::compute(s.doc).gfa;
    CHECK(near(gfaB, 1600, 2));
    CHECK(near(op::compare(s.doc, "Mass").columns[1].floorArea, gfaB, 1e-6));
    s.line("SwitchOption A");
    CHECK(near(sc::compute(s.doc).gfa, 2400, 2));
    CHECK(near(op::compare(s.doc, "Mass").columns[0].floorArea, sc::compute(s.doc).gfa, 1e-6));
    total = 0;
    for (const auto& f : fl::floorAreas(s.doc)) total += f.counted;
    CHECK(near(total, 4 * 600e6, 1e6));
    // The table: floor areas a column.
    const op::Table t = op::compare(s.doc, "Mass");
    CHECK(t.columns.size() == 2 && t.columns[0].floors == 4 && t.columns[1].floors == 4);
    CHECK(near(t.columns[0].floorArea, 2400, 2) && near(t.columns[1].floorArea, 1600, 2));
    CHECK(near(t.columns[0].footprint, 600, 1) && near(t.columns[1].footprint, 400, 1));
    CHECK(has(op::tableText(t), "Floor area (m2):"));
}

TEST(options_51c_comparison_sheet_and_drawing_override)
{
    Session s;
    const dn::ObjectId ground = s.box(-20000, -20000, -200, 40000, 40000, 0);
    const dn::ObjectId a = s.box(0, 0, 0, 10000, 10000, 30000);
    const dn::ObjectId b = s.box(0, 0, 0, 20000, 10000, 20000);
    const dn::ObjectId c = s.box(0, 0, 0, 8000, 8000, 50000);
    s.step("options", [&] {
        op::put(s.doc, "Tower", "A", {a});
        op::put(s.doc, "Tower", "B", {b});
        op::put(s.doc, "Tower", "Slim", {c});
    });
    const dn::DiagramRequest rq = op::comparisonRequest(s.doc, "Tower");
    CHECK(rq.steps.size() == 3 && rq.columns == 3);
    CHECK(rq.steps[0].title == "OPTION A  方案 A" && rq.steps[2].title == "SLIM");
    CHECK(has(rq.steps[0].caption, "primary") && has(rq.steps[1].caption, "4 000 m3"));
    // Each tile: its own option and the shared ground (as context), not the other options.
    for (int i = 0; i < 3; ++i) {
        const auto& st = rq.steps[size_t(i)];
        CHECK(st.objects.size() == 2);
        bool groundAsContext = false, own = false;
        for (const auto& o : st.objects) {
            if (o.id == ground) groundAsContext = o.role == "context";
            if (o.id == (i == 0 ? a : i == 1 ? b : c)) own = o.role.empty();
        }
        CHECK(groundAsContext && own);
    }
    const dn::DiagramSheet sheet = dn::buildDiagram(rq);
    CHECK(sheet.tiles.size() == 3);
    // Drawn alone: option Slim shown, A and B not, whatever their layers' switches.
    s.doc.setDrawingLayerOverride(op::drawingOverride(s.doc, "Tower", "Slim"));
    CHECK(s.shown(c) && !s.shown(a) && !s.shown(b) && s.shown(ground));
    s.doc.setDrawingLayerOverride(std::nullopt);
    CHECK(!s.shown(c) && s.shown(a));
}

TEST(options_51c_file_keeps_options)
{
    Session s;
    const dn::ObjectId a = s.box(0, 0, 0, 10000, 10000, 30000);
    const dn::ObjectId b = s.box(0, 0, 0, 20000, 10000, 20000);
    s.step("options", [&] {
        op::put(s.doc, "Tower", "A", {a});
        op::put(s.doc, "Tower", "B", {b});
        op::setPrimary(s.doc, "Tower", "B");
        dn::arch::schedule::Settings st;
        st.targets.far.hi = 2.5;
        dn::arch::schedule::setSettings(s.doc, st);
    });
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_options_51c.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const op::Set set = op::read(back);
    CHECK(set.groups.size() == 1 && set.groups[0].primary == "B" && set.groups[0].options.size() == 2);
    // The schedule's targets (51B, a DNURBS document text too) are kept as well.
    CHECK(dn::arch::schedule::settingsOf(back).targets.far.hi.value_or(0) == 2.5);
    CHECK(op::members(back, "Tower", "A").size() == 1 && op::members(back, "Tower", "B").size() == 1);
    // The layers as Rhino reads them: A's off, B's on.
    const int la = layerNamed(back, "Design Options::Tower::Tower A"), lb = layerNamed(back, "Design Options::Tower::Tower B");
    CHECK(la >= 0 && lb >= 0 && !back.layers()[size_t(la)].visible && back.layers()[size_t(lb)].visible);
    // Taking out after reading still finds the way home.
    back.beginUndo("out");
    CHECK(op::takeOut(back, op::members(back, "Tower", "A")) == 1);
    back.endUndo();
    std::filesystem::remove(path);
}

TEST(options_51c_bake_geometry_into_options)
{
    Session s;
    std::vector<std::vector<std::shared_ptr<const ON_Geometry>>> variants;
    for (int i = 0; i < 3; ++i) {
        const double h = 10000 + 5000 * i;
        const ON_3dPoint c[8] = {P(0, 0, 0), P(8000, 0, 0), P(8000, 8000, 0), P(0, 8000, 0), P(0, 0, h), P(8000, 0, h), P(8000, 8000, h), P(0, 8000, h)};
        variants.push_back({std::shared_ptr<const ON_Geometry>(ON_BrepBox(c))});
    }
    s.step("Wedge to Design Options", [&] {
        for (int i = 0; i < 3; ++i) {
            const auto ids = op::bake(s.doc, "Wedge heights", "V0" + std::to_string(i + 1), variants[size_t(i)], "H " + std::to_string(10 + 5 * i));
            CHECK(ids.size() == 1);
        }
    });
    const op::Set set = op::read(s.doc);
    CHECK(set.groups.size() == 1 && set.groups[0].options.size() == 3 && set.groups[0].primary == "V01");
    CHECK(set.groups[0].options[2].note == "H 20");
    const op::Table t = op::compare(s.doc, "Wedge heights");
    CHECK(near(t.columns[2].height, 20, 0.01) && near(t.columns[0].volume, 640, 1));
    // Accepting V02 leaves its box on the layer that was current when baked.
    s.step("accept", [&] { CHECK(op::accept(s.doc, "Wedge heights", "V02").ok); });
    CHECK(s.doc.objects().size() == 1 && s.doc.objects()[0].layer == 0);
}

TEST(options_51c_work_in_three_schemes)
{
    // As the AI does it: work in each option and model into it; levels made in A are shared; the floors follow.
    Session s;
    s.line("Box -10000,-5000,0 50000,25000,0 6000");
    s.step("group", [&] { op::createGroup(s.doc, "Tower", {"A", "B", "C"}); });
    s.step("work", [&] { op::workIn(s.doc, "Tower", "A"); });
    s.line("Box 0,0,6000 40000,16000,6000 42000");
    const dn::ObjectId a = s.doc.objects().back().id;
    s.doc.setSelection({a});
    s.line("FloorsFromMass Levels=New Ground=6000 First=4500 Typical=3600 Count=22 Enter");
    s.step("work", [&] { op::workIn(s.doc, "Tower", "B"); });
    s.line("Cylinder 20000,10000,6000 13000 66000");
    const dn::ObjectId b = s.doc.objects().back().id;
    s.doc.setSelection({b});
    s.line("FloorsFromMass Levels=All Enter");
    if (std::getenv("DN51C_VERBOSE")) std::printf("%s\n", op::summary(s.doc).c_str());
    CHECK(op::members(s.doc, "Tower", "A").size() > 5 && op::members(s.doc, "Tower", "B").size() > 5);
    const op::Table t = op::compare(s.doc, "Tower");
    CHECK(t.columns[0].floorArea > 1000 && t.columns[1].floorArea > 1000);
    CHECK(std::abs(dn::arch::schedule::compute(s.doc).gfa - t.columns[1].floorArea) < 1e-6);
}

TEST(options_51c_structure_candidates_as_options)
{
    // Card 52C's StructureLayout Generate=Candidates: each system an option of "Structure" on the form, the first primary;
    // the comparison table gives 52C's numbers a column; the schedule counts only the primary option's structure.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    const double R = 15, a = 70 * ON_PI / 180, zRim = R * std::cos(a);
    ON_Arc arc;
    arc.Create(ON_Circle(ON_Plane(ON_3dPoint(0, 0, -zRim), ON_3dVector::XAxis, ON_3dVector::ZAxis), R), ON_Interval(ON_PI / 2 - a, ON_PI / 2));
    ON_RevSurface* rev = new ON_RevSurface();
    rev->m_curve = new ON_ArcCurve(arc);
    rev->m_axis = ON_Line(ON_3dPoint(0, 0, -zRim), ON_3dPoint(0, 0, 1 - zRim));
    rev->m_angle = ON_Interval(0, 2 * ON_PI);
    rev->m_t = rev->m_angle;
    ON_Brep brep;
    brep.Create(rev);
    const dn::ObjectId form = doc.add(brep);
    doc.setSelection({form});
    dn::CommandRunner runner(doc);
    std::string said;
    runner.onMessage([&](const std::string& m) { said += m + "\n"; });
    runner.typed("StructureLayout");
    runner.typed("Generate=Candidates");
    runner.input(dn::Input::enter());
    CHECK(has(said, "design options of Structure") || has(said, "option of the design option group Structure"));
    const op::Set set = op::read(doc);
    const int g = set.find("Structure");
    CHECK(g >= 0 && set.groups[size_t(g)].options.size() >= 3);
    if (g < 0) return;
    const op::Table t = op::compare(doc, "Structure");
    bool lengthRow = false, panelsRow = false;
    for (const auto& r : t.rows) lengthRow |= r.key == "member_length", panelsRow |= r.key == "panels_not_flat";
    CHECK(lengthRow && panelsRow);
    if (std::getenv("DN51C_VERBOSE")) std::printf("%s", op::tableText(t).c_str());
    for (const auto& c : t.columns) CHECK(c.hasStructure);  // (a shell has no members: its length is 0)
    CHECK(t.columns[0].memberLength > 10 || t.columns[1].memberLength > 10);
    // The schedule reads only the primary option's structure, the same numbers as its column.
    namespace sc = dn::arch::schedule;
    CHECK(sc::compute(doc).structure.size() == 1 && near(sc::compute(doc).structure[0].lengthM, t.columns[0].memberLength, 1e-6));
    // Switching shows another system; accepting keeps it and deletes the others' members.
    doc.beginUndo("switch");
    op::setPrimary(doc, "Structure", t.columns[1].option);
    doc.endUndo();
    CHECK(sc::compute(doc).structure.size() == 1 && near(sc::compute(doc).structure[0].lengthM, t.columns[1].memberLength, 1e-6));
    doc.beginUndo("accept");
    CHECK(op::accept(doc, "Structure", t.columns[1].option).ok);
    doc.endUndo();
    CHECK(op::read(doc).groups.empty() && sc::compute(doc).structure.size() == 1 && doc.find(form));
}
