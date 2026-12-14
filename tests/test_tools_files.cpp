// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Repeat, Purge, SaveACopy, ReadCommandFile, Rescue3dmFile (docs/commands/tools_files.md, section 5: rows 2 to 6).
// Rows 1 (CommandHistory's window) and 7 (Reset) are in test_layers_panel.cpp.
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::filesystem::path scratch(const char* name)
{
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_tools_files";
    std::filesystem::create_directories(dir);
    return dir / name;
}

int countKind(const dn::Document& doc, bool (*is)(const ON_Geometry*))
{
    int n = 0;
    for (const dn::Object& o : doc.objects())
        if (is(o.geometry.get())) ++n;
    return n;
}
bool isPoint(const ON_Geometry* g) { return ON_Point::Cast(g) != nullptr; }
bool isCurve(const ON_Geometry* g) { return ON_Curve::Cast(g) != nullptr; }

struct Run {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::vector<std::string> said;
    Run()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
    }
    bool saidAny(const std::string& part) const
    {
        for (const auto& s : said)
            if (s.find(part) != std::string::npos) return true;
        return false;
    }
};
}  // namespace

TEST(tools_files_2_repeat)
{
    Run r;
    CHECK(!r.run.autoRepeat());  // off at each launch
    r.run.typed("Repeat");
    CHECK(r.run.autoRepeat() && !r.run.active());
    CHECK(r.saidAny("Repeat on"));
    r.run.typed("Point");
    r.run.typed("1,2,3");
    CHECK(countKind(r.doc, isPoint) == 1);
    CHECK(r.run.active() && r.run.runningName() == "Point");  // started again by itself
    r.run.typed("4,5,6");
    CHECK(countKind(r.doc, isPoint) == 2);
    CHECK(r.run.active());
    r.run.input(dn::Input::escape());  // Esc ends the repeating
    CHECK(!r.run.active());
    CHECK(countKind(r.doc, isPoint) == 2);
    // Each point is its own undo step.
    CHECK(r.doc.undo());
    CHECK(countKind(r.doc, isPoint) == 1);
    // A command that ends without input does not loop.
    r.run.typed("SelAll");
    CHECK(!r.run.active());
    // Enter repeats the last command, not Repeat itself.
    r.run.typed("Repeat");
    CHECK(!r.run.autoRepeat());
    CHECK(r.saidAny("Repeat off"));
    r.run.typed("Point");
    r.run.typed("7,7,0");
    CHECK(!r.run.active());  // off: not started again
    r.run.typed("");
    CHECK(r.run.active() && r.run.runningName() == "Point");
    r.run.input(dn::Input::escape());
    r.run.start("Repeat", "On");
    CHECK(r.run.autoRepeat());
    r.run.start("Repeat", "Off");
    CHECK(!r.run.autoRepeat());
}

TEST(tools_files_3_purge)
{
    Run r;
    dn::Document& doc = r.doc;
    dn::Layer base;
    base.name = "Used";
    doc.reset({base}, 0);
    dn::Layer e1 = doc.newLayer();
    e1.name = "Empty1";
    dn::Layer e2 = doc.newLayer();
    e2.name = "Empty2";
    dn::Layer kept = doc.newLayer();
    kept.name = "HasLine";
    doc.addLayer(e1);
    doc.addLayer(e2);
    const int keptLayer = doc.addLayer(kept);
    doc.add(ON_LineCurve(P(0, 0), P(5, 0)), keptLayer);
    // One block definition no instance uses, one an instance uses.
    auto def = [&](const char* name) {
        dn::BlockDefinition d;
        ON_CreateUuid(d.id);
        d.name = name;
        dn::BlockMember m;
        m.object.geometry = std::make_shared<ON_LineCurve>(P(0, 0), P(1, 1));
        m.object.layer = 0;
        d.members.push_back(m);
        return d;
    };
    const dn::BlockDefinition unused = def("Unused"), used = def("Used");
    doc.setBlocks({unused, used});
    ON_InstanceRef ref;
    ref.m_instance_definition_uuid = used.id;
    doc.add(ref, 0);
    doc.clearUndo();
    const size_t layers = doc.layers().size(), linetypes = doc.linetypes().size(), styles = doc.dimStyles().size();
    CHECK(layers == 4);

    r.run.typed("Purge");
    CHECK(r.run.active());
    CHECK(r.run.prompt().options.size() == 5);
    for (const auto& o : r.run.prompt().options) CHECK(o.value == "Yes");  // all Yes to begin
    r.run.typed("");  // Enter purges
    CHECK(!r.run.active());
    CHECK(doc.layers().size() == 2);
    CHECK(doc.blocks().size() == 1 && doc.blocks()[0].name == "Used");
    CHECK(r.saidAny("Purged 2 layers, 1 block definition"));
    CHECK(doc.layerShown(0));
    // The line kept its layer (now one place up).
    for (const dn::Object& o : doc.objects())
        if (ON_LineCurve::Cast(o.geometry.get())) CHECK(doc.layers()[size_t(o.layer)].name == "HasLine");
    // One undo step puts it all back.
    CHECK(doc.undo());
    CHECK(doc.layers().size() == layers);
    CHECK(doc.blocks().size() == 2);
    CHECK(doc.linetypes().size() == linetypes);
    CHECK(doc.dimStyles().size() == styles);
    CHECK(!doc.canUndo());

    // Options: Layers=No leaves the layers; the current layer, even empty, is never purged.
    doc.setCurrentLayer(1);
    r.run.typed("Purge");
    r.run.typed("Layers");
    CHECK(r.run.prompt().options[0].value == "No");
    r.run.typed("BlockDefinitions=No");
    r.run.typed("");
    CHECK(doc.layers().size() == layers && doc.blocks().size() == 2);
    r.run.typed("Purge");
    r.run.typed("");
    CHECK(doc.layers().size() == 3);  // Empty1 (current) stays
    CHECK(doc.layers()[size_t(doc.currentLayer())].name == "Empty1");
}

TEST(tools_files_3_purge_linetypes)
{
    dn::Document doc;
    const size_t n = doc.linetypes().size();
    CHECK(n >= 3);
    // An object on the last linetype keeps it (moved up to the new place); the others go.
    const dn::ObjectId id = doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    const ON_wString name = doc.linetypes()[n - 1].Name();
    doc.setObjectLinetype(id, int(n - 1));
    doc.beginUndo("Purge");
    dn::PurgeOptions o;
    o.layers = o.blocks = o.dimStyles = false;
    const dn::PurgeReport rep = dn::purgeUnused(doc, o);
    doc.endUndo();
    CHECK(rep.linetypes == int(n - 1));
    CHECK(doc.linetypes().size() == 1);
    CHECK(doc.find(id)->linetype == 0);
    CHECK(doc.linetypes()[0].Name() == name);
    CHECK(doc.undo());
    CHECK(doc.linetypes().size() == n);
    CHECK(doc.find(id)->linetype == int(n - 1));
}

TEST(tools_files_4_save_a_copy)
{
    dn::Document doc;
    doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    doc.add(ON_LineCurve(P(0, 1), P(5, 1)));
    const auto path = scratch("copy.3dm");
    std::filesystem::remove(path);
    const size_t steps = doc.undoCount();
    std::string report;
    CHECK(dn::saveACopy(doc, path.string(), report));
    CHECK(std::filesystem::exists(path));
    CHECK(report.find("copy.3dm") != std::string::npos);
    CHECK(doc.undoCount() == steps);
    dn::Document back;
    CHECK(dn::read3dm(back, path.string()));
    CHECK(back.objects().size() == 2);
    CHECK(!dn::saveACopy(doc, "/no/such/folder/x.3dm", report));
}

TEST(tools_files_5_command_file)
{
    // Lines: blank and # lines skipped, numbers kept.
    const auto lines = dn::commandFileLines("# a macro\n\nCircle 0,0,0 5\r\n  SelAll\n# move it\nMove 0,0,0 10,0,0\n");
    CHECK(lines.size() == 3);
    CHECK(lines[0].number == 3 && lines[0].text == "Circle 0,0,0 5");
    CHECK(lines[1].number == 4 && lines[1].text == "SelAll");
    CHECK(lines[2].number == 6);
    CHECK((dn::macroWords("Import \"/a b/c.3dm\"  x") == std::vector<std::string>{"Import", "/a b/c.3dm", "x"}));

    // Played: the same as typing it by hand.
    Run byHand;
    for (const char* t : {"Circle", "0,0,0", "5", "SelAll", "Move", "0,0,0", "10,0,0"}) byHand.run.typed(t);
    Run played;
    dn::CommandFilePlayer player(played.run);
    played.run.onFinished([&](const std::string&) { player.commandEnded(true); });
    played.run.onCancelled([&](const std::string&) { player.commandEnded(false); });
    player.onMessage([&](const std::string& m) { played.said.push_back(m); });
    player.play(lines, "macro.txt");
    CHECK(!player.playing() && player.stoppedAt() == -1);
    CHECK(!played.run.active());
    CHECK(played.doc.objects().size() == 1 && byHand.doc.objects().size() == 1);
    const auto* a = ON_Curve::Cast(played.doc.objects()[0].geometry.get());
    const auto* b = ON_Curve::Cast(byHand.doc.objects()[0].geometry.get());
    CHECK(a && b);
    if (a && b) {
        ON_Arc ca, cb;
        CHECK(a->IsArc(nullptr, &ca) && b->IsArc(nullptr, &cb) && ca.IsCircle());
        CHECK(ca.Center().DistanceTo(P(10, 0, 0)) < 1e-9 && std::abs(ca.Radius() - 5) < 1e-9);
        CHECK(ca.Center().DistanceTo(cb.Center()) < 1e-9);
    }
    CHECK(played.saidAny("done, 3 lines run"));
    // Each command its own undo step, as by hand.
    CHECK(played.doc.undoCount() == byHand.doc.undoCount());

    // An unknown command stops the file and says the line.
    Run bad;
    dn::CommandFilePlayer p2(bad.run);
    p2.onMessage([&](const std::string& m) { bad.said.push_back(m); });
    p2.play(dn::commandFileLines("Point 1,1,0\nNoSuchCommand\nPoint 2,2,0\n"), "bad.txt");
    CHECK(p2.stoppedAt() == 2);
    CHECK(bad.saidAny("stopped at line 2"));
    CHECK(countKind(bad.doc, isPoint) == 1);

    // A line that leaves its command waiting waits for the user, then goes on.
    Run wait;
    dn::CommandFilePlayer p3(wait.run);
    wait.run.onFinished([&](const std::string&) { p3.commandEnded(true); });
    wait.run.onCancelled([&](const std::string&) { p3.commandEnded(false); });
    p3.play(dn::commandFileLines("Line 0,0,0\nPoint 3,3,0\n"), "wait.txt");
    CHECK(p3.playing() && p3.waiting() && wait.run.runningName() == "Line");
    wait.run.input(dn::Input::picked(P(4, 0)));  // the user clicks the end
    CHECK(!p3.playing() && p3.stoppedAt() == -1);
    CHECK(countKind(wait.doc, isCurve) == 1 && countKind(wait.doc, isPoint) == 1);

    // Cancelled while waiting: stops, saying the line.
    Run esc;
    dn::CommandFilePlayer p4(esc.run);
    esc.run.onCancelled([&](const std::string&) { p4.commandEnded(false); });
    esc.run.onFinished([&](const std::string&) { p4.commandEnded(true); });
    p4.onMessage([&](const std::string& m) { esc.said.push_back(m); });
    p4.play(dn::commandFileLines("Line\nPoint 3,3,0\n"), "esc.txt");
    esc.run.input(dn::Input::escape());
    CHECK(p4.stoppedAt() == 1 && esc.saidAny("line 1 was cancelled"));
    CHECK(countKind(esc.doc, isPoint) == 0);

    // Repeat is held off while a file plays.
    Run rep;
    rep.run.setAutoRepeat(true);
    dn::CommandFilePlayer p5(rep.run);
    rep.run.onFinished([&](const std::string&) { p5.commandEnded(true); });
    p5.play(dn::commandFileLines("Point 1,0,0\nPoint 2,0,0"), "rep.txt");
    CHECK(!rep.run.active() && countKind(rep.doc, isPoint) == 2);
}

TEST(tools_files_6_rescue)
{
    dn::Document doc;
    for (int i = 0; i < 10; ++i) doc.add(ON_LineCurve(P(0, i), P(5, i)));
    const auto whole = scratch("whole.3dm"), cut = scratch("cut.3dm");
    CHECK(dn::write3dm(doc, whole.string()));
    std::string bytes;
    {
        std::ifstream in(whole, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    // Cut in the middle of the 7th object record.
    std::vector<size_t> marks;
    const unsigned int code = TCODE_OBJECT_RECORD;
    for (size_t i = 0; i + 4 <= bytes.size(); ++i)
        if (std::memcmp(bytes.data() + i, &code, 4) == 0) marks.push_back(i);
    CHECK(marks.size() == 10);
    if (marks.size() < 8) return;
    {
        std::ofstream out(cut, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), std::streamsize((marks[6] + marks[7]) / 2));
    }
    dn::Document plain;
    CHECK(!dn::read3dm(plain, cut.string()));  // Open refuses it

    dn::Document into;
    into.add(ON_LineCurve(P(0, -5), P(5, -5)));
    into.clearUndo();
    std::vector<dn::ObjectId> ids;
    int lost = -1;
    std::string report;
    into.beginUndo("Rescue3dmFile");
    CHECK(dn::rescue3dmFile(into, cut.string(), ids, lost, report));
    into.endUndo();
    std::printf("  rescue: %s\n", report.c_str());
    CHECK(ids.size() == 6);
    CHECK(lost == 1);
    CHECK(report.find("rescued 6 objects, 1 lost") != std::string::npos);
    CHECK(into.objects().size() == 7);
    CHECK(into.undo());  // one undo step
    CHECK(into.objects().size() == 1);

    // Through the command: the rescued objects selected.
    dn::Document d2;
    dn::CommandRunner run(d2);
    run.start("Rescue3dmFile", "\"" + cut.string() + "\"");
    CHECK(!run.active() && d2.objects().size() == 6 && d2.selected().size() == 6);
    CHECK(d2.undo() && d2.objects().empty());
    // A clean file reads whole.
    std::vector<dn::ObjectId> ids2;
    dn::Document d3;
    CHECK(dn::rescue3dmFile(d3, whole.string(), ids2, lost, report) && ids2.size() == 10 && lost == 0);
}
