// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 23, plugins card (docs/commands/plugins.md): manifests, tiers, installing, and plugin commands run headless
// (the example plugin in examples/plugins/random-points, and small plugins written here).
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/PluginRun.h"
#include "core/Plugins.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/ScriptNode.h"
#include "testing.h"
#include "timing.h"

using namespace dn::plugins;
namespace fs = std::filesystem;

namespace {

fs::path scratch(const std::string& name)
{
    const fs::path p = fs::temp_directory_path() / ("dnurbs_plugins_" + name);
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p);
    return p;
}

void write(const fs::path& p, const std::string& text)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p) << text;
}

bool pythonThere()
{
    if (!dn::nodes::pythonExecutable().empty()) return true;
    std::printf("  (no python3 here: the plugin run checks are left out)\n");
    return false;
}

void setUp()
{
    setHelperFolder(std::string(DNURBS_SOURCE_DIR) + "/src/scripting");
    setDnurbsVersion("0.0.1");
}

// A plugin with one command whose script is `code`.
fs::path makePlugin(const fs::path& plugins, const std::string& id, const std::string& tier, const std::string& command,
                    const std::string& code)
{
    const fs::path dir = plugins / id;
    write(dir / "plugin.json", "{\"format\": \"dnurbs-plugin\", \"id\": \"" + id + "\", \"name\": \"" + id +
                                   "\", \"version\": \"1.0\", \"tier\": \"" + tier + "\", \"commands\": [{\"name\": \"" + command +
                                   "\", \"script\": \"main.py\"}]}");
    write(dir / "main.py", code);
    return dir;
}

// Polls the runner as the window does until its command ends (or 15 s pass).
void runOut(dn::CommandRunner& run)
{
    const auto t0 = std::chrono::steady_clock::now();
    while (run.active() && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(15)) {
        run.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

// Polls until the command asks something other than that it is running.
void waitForQuestion(dn::CommandRunner& run)
{
    const auto t0 = std::chrono::steady_clock::now();
    while (run.active() && run.prompt().text.find("running") != std::string::npos &&
           std::chrono::steady_clock::now() - t0 < std::chrono::seconds(15)) {
        run.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

}  // namespace

TEST(plugins_1_manifest)
{
    Manifest m;
    std::vector<std::string> problems;
    CHECK(parseManifest(R"({"format": "dnurbs-plugin", "id": "my-tools", "name": "My Tools", "version": "1.2.0",
        "author": "A", "description": "D", "min_dnurbs": "0.0.1", "tier": "full",
        "commands": [{"name": "MyThing", "script": "thing.py", "label": "My Thing", "icon": "i.svg", "toolbar": false}],
        "nodes": "nodes"})",
                        m, problems));
    CHECK(problems.empty());
    CHECK(m.id == "my-tools" && m.name == "My Tools" && m.version == "1.2.0" && m.tier == Tier::Full);
    CHECK(m.commands.size() == 1 && m.commands[0].label == "My Thing" && !m.commands[0].toolbar && m.commands[0].menu);
    CHECK(m.commands[0].icon == "i.svg" && m.nodes == "nodes");
    // No tier: modeling, the default.
    problems.clear();
    CHECK(parseManifest(R"({"id": "a", "name": "A", "version": "1"})", m, problems) && m.tier == Tier::Modeling);
    // Fatal problems: a bad id, a tier that is not one, a script outside the folder, a bad command name, not JSON.
    for (const char* bad : {R"({"id": "Bad Id", "name": "A", "version": "1"})", R"({"id": "a", "name": "A", "version": "1", "tier": "root"})",
                            R"({"id": "a", "name": "A", "version": "1", "commands": [{"name": "X", "script": "../x.py"}]})",
                            R"({"id": "a", "name": "A", "version": "1", "commands": [{"name": "2X", "script": "x.py"}]})",
                            R"({"id": "a", "name": "A", "version": "x"})", "[1, 2]", "{nope"}) {
        problems.clear();
        CHECK(!parseManifest(bad, m, problems));
        CHECK(!problems.empty());
    }
    // A bad icon only loses the icon.
    problems.clear();
    CHECK(parseManifest(R"({"id": "a", "name": "A", "version": "1", "commands": [{"name": "X", "script": "x.py", "icon": "x.gif"}]})", m, problems));
    CHECK(problems.size() == 1 && m.commands[0].icon.empty());
    CHECK(compareVersions("0.10", "0.9") > 0 && compareVersions("1.0", "1") == 0 && compareVersions("0.0.1", "0.1") < 0);
}

TEST(plugins_2_tiers)
{
    std::string why;
    CHECK(callAllowed(Tier::Read, "scene") && callAllowed(Tier::Read, "ask_point") && callAllowed(Tier::Read, "print"));
    CHECK(!callAllowed(Tier::Read, "add", &why) && why.find("Modeling") != std::string::npos);
    CHECK(callAllowed(Tier::Modeling, "add") && callAllowed(Tier::Modeling, "command"));
    CHECK(!callAllowed(Tier::Modeling, "read_file") && !callAllowed(Tier::Modeling, "write_file"));
    CHECK(callAllowed(Tier::Full, "write_file"));
    CHECK(!callAllowed(Tier::Modeling, "something_new"));  // unknown calls need Full
    CHECK(commandTouchesFiles("Export") && commandTouchesFiles("-SaveAs") && !commandTouchesFiles("Circle"));
    addFileCommands({"MyFileThing"});
    CHECK(commandTouchesFiles("myfilething"));
    CHECK(tierFromKey("Read") == Tier::Read && !tierFromKey("root"));
}

TEST(plugins_3_scan_and_install)
{
    const fs::path plugins = scratch("scan");
    const fs::path src = std::string(DNURBS_SOURCE_DIR) + "/examples/plugins/random-points";
    std::string why;
    CHECK(installPlugin(src.string(), plugins.string(), false, &why) == "random-points");
    CHECK(fs::exists(plugins / "random-points" / "plugin.json") && fs::exists(plugins / "random-points" / "nodes"));
    CHECK(installPlugin(src.string(), plugins.string(), false, &why).empty() && why.find("installed already") != std::string::npos);
    CHECK(installPlugin(src.string(), plugins.string(), true, &why) == "random-points");
    // A folder holding the plugin's folder (a zip unpacked) is taken too.
    const fs::path wrap = scratch("wrap");
    fs::copy(src, wrap / "random-points", fs::copy_options::recursive);
    CHECK(pluginRoot(wrap.string()) == (wrap / "random-points").string());
    // A broken plugin, one needing a newer DNURBS, and one whose command takes a DNURBS command's name.
    write(plugins / "broken" / "plugin.json", "{\"id\": \"broken\"}");
    write(plugins / "future" / "plugin.json", R"({"id": "future", "name": "Future", "version": "1", "min_dnurbs": "99.0"})");
    makePlugin(plugins, "clash", "read", "Circle", "pass\n");
    const auto list = scanPlugins(plugins.string(), {"clash"}, "0.0.1");
    CHECK(list.size() == 4);
    const Plugin* rp = findPlugin("random-points");
    CHECK(rp && rp->loaded && rp->enabled && rp->commands.size() == 1 && rp->nodePack == "Plugin: Random Points");
    CHECK(findPlugin("broken") && !findPlugin("broken")->loaded && !findPlugin("broken")->problems.empty());
    CHECK(findPlugin("future") && !findPlugin("future")->loaded);
    const Plugin* clash = findPlugin("clash");
    CHECK(clash && clash->loaded && !clash->enabled && clash->commands.empty() && !clash->problems.empty());
    CHECK(pluginOfCommand("randompointsinbox") == rp);
    CHECK(dn::createCommand("RandomPointsInBox") != nullptr);
    // Its node kinds: a node pack read with the user's, hidden while the plugin is off.
    const std::string key = "user:Plugin: Random Points/Random_Points_in_Box";
    dn::nodes::setPluginNodePacks({{rp->nodePack, (plugins / "random-points" / "nodes").string(), true}});
    dn::nodes::loadNodePacks((plugins / "no-user-nodes").string(), {});
    const dn::nodes::NodeKind* kind = dn::nodes::findKind(key);
    CHECK(kind && kind->name == "Random Points in Box" && kind->inputs.size() == 4 && !dn::nodes::kindHidden(key));
    dn::nodes::setPluginNodePacks({{rp->nodePack, (plugins / "random-points" / "nodes").string(), false}});
    dn::nodes::loadNodePacks((plugins / "no-user-nodes").string(), {});
    CHECK(dn::nodes::kindHidden(key));
    dn::nodes::setPluginNodePacks({});
    dn::nodes::loadNodePacks((plugins / "no-user-nodes").string(), {});
}

TEST(plugins_4_example_runs_headless)
{
    if (!pythonThere()) return;
    setUp();
    const fs::path plugins = scratch("run");
    installPlugin(std::string(DNURBS_SOURCE_DIR) + "/examples/plugins/random-points", plugins.string(), false);
    scanPlugins(plugins.string(), {}, "0.0.1");
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::vector<std::string> said;
    run.onMessage([&](const std::string& s) { said.push_back(s); });
    CHECK(run.start("RandomPointsInBox", "7"));
    waitForQuestion(run);
    CHECK(run.prompt().text.find("First corner") != std::string::npos);
    run.input(dn::Input::picked(ON_3dPoint(0, 0, 0)));
    waitForQuestion(run);
    CHECK(run.prompt().text.find("Opposite corner") != std::string::npos);
    run.typed("10,20,30");
    waitForQuestion(run);
    CHECK(run.prompt().text.find("How many") != std::string::npos);
    run.typed("0");  // below the minimum: asked again
    CHECK(run.active() && run.prompt().text.find("How many") != std::string::npos);
    run.typed("25");
    runOut(run);
    CHECK(!run.active());
    CHECK(doc.objects().size() == 25);
    bool inside = true;
    for (const dn::Object& o : doc.objects()) {
        const ON_Point* p = ON_Point::Cast(o.geometry.get());
        inside = inside && p && p->point.x >= 0 && p->point.x <= 10 && p->point.y >= 0 && p->point.y <= 20 && p->point.z <= 30;
    }
    CHECK(inside);
    CHECK(doc.selected().size() == 25);
    bool printed = false;
    for (const std::string& s : said) printed = printed || s.find("25 points added") != std::string::npos;
    CHECK(printed);
    // One undo step for the whole run.
    CHECK(doc.undoName() == "RandomPointsInBox");
    CHECK(doc.undo() && doc.objects().empty());
    // Typed ahead (a macro's words): the answers are taken as the script asks.
    CHECK(run.start("RandomPointsInBox"));
    run.typed("0,0,0");
    run.typed("1,1,1");
    run.typed("5");
    runOut(run);
    CHECK(doc.objects().size() == 5);
    // Turned off: the command says so and does nothing.
    setEnabled("random-points", false);
    said.clear();
    run.start("RandomPointsInBox");
    CHECK(!run.active() && doc.objects().size() == 5);
    bool off = false;
    for (const std::string& s : said) off = off || s.find("turned off") != std::string::npos;
    CHECK(off);
    setEnabled("random-points", true);
}

TEST(plugins_5_tier_refusal_stop_and_commands)
{
    if (!pythonThere()) return;
    setUp();
    const fs::path plugins = scratch("tiers");
    makePlugin(plugins, "reader", "read", "PlugTestReadAdds",
               "import dnurbs_plugin as dn\nprint('objects:', len(dn.scene()))\ndn.add_point((1, 2, 3))\n");
    makePlugin(plugins, "polite", "read", "PlugTestReadAsks",
               "import dnurbs_plugin as dn\ntry:\n    dn.add_point((1, 2, 3))\nexcept dn.RefusedError as e:\n    print('refused ok')\n");
    makePlugin(plugins, "sleeper", "modeling", "PlugTestSleeps",
               "import time\nimport dnurbs_plugin as dn\ndn.add_point((0, 0, 0))\ntime.sleep(30)\n");
    makePlugin(plugins, "builder", "modeling", "PlugTestBuilds",
               "import dnurbs_plugin as dn\n"
               "r = dn.command('Circle 0,0,0 5')\n"
               "assert len(r['added']) == 1, r\n"
               "c = dn.get(r['added'][0])\n"
               "assert c['kind'] == 'curve', c\n"
               "dn.add_line((0, 0, 0), (1, 0, 0), name='edge', color=(255, 0, 0))\n"
               "m = dn.add_mesh([(0, 0, 0), (1, 0, 0), (1, 1, 0)], [(0, 1, 2)])\n"
               "s = dn.add_surface([[(0, 0, 0), (0, 1, 0)], [(1, 0, 0), (1, 1, 1)]], degree=(1, 1))\n"
               "assert dn.get(s)['geometry']['type'] == 'surface'\n"
               "try:\n    dn.command('Export /tmp/x.obj')\nexcept dn.RefusedError:\n    print('export refused')\n"
               "try:\n    dn.read_file('/etc/hosts')\nexcept dn.RefusedError:\n    print('read refused')\n");
    makePlugin(plugins, "filer", "full", "PlugTestReadsFile",
               "import dnurbs_plugin as dn\nprint('read', len(dn.read_file('" + (plugins / "filer" / "plugin.json").string() + "')))\n");
    makePlugin(plugins, "quitter", "modeling", "PlugTestCancels",
               "import dnurbs_plugin as dn\ndn.add_point((0, 0, 0))\ndn.cancel('changed my mind')\n");
    scanPlugins(plugins.string(), {}, "0.0.1");
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::vector<std::string> said;
    run.onMessage([&](const std::string& s) { said.push_back(s); });
    auto saw = [&](const std::string& what) {
        for (const std::string& s : said)
            if (s.find(what) != std::string::npos) return true;
        return false;
    };
    // A read plugin that adds: refused, the script ends with the error, nothing kept.
    run.start("PlugTestReadAdds");
    runOut(run);
    CHECK(doc.objects().empty() && saw("refused") && saw("Modeling") && saw("objects: 0") && saw("RefusedError"));
    CHECK(!doc.canUndo());
    // One that catches the refusal goes on and ends well.
    said.clear();
    run.start("PlugTestReadAsks");
    runOut(run);
    CHECK(saw("refused ok") && !saw("ended with an error"));
    // Escape stops a run at once; what it did is undone.
    said.clear();
    run.start("PlugTestSleeps");
    const auto t0 = std::chrono::steady_clock::now();
    while (doc.objects().empty() && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(10)) {
        run.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(doc.objects().size() == 1);
    run.input(dn::Input::escape());
    CHECK(!run.active() && doc.objects().empty() && saw("stopped"));
    CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < testing::loadScaled(10));
    // A DNURBS command, lines, meshes and surfaces in one run: one undo step. Export and files refused in modeling.
    said.clear();
    run.start("PlugTestBuilds");
    runOut(run);
    CHECK(doc.objects().size() == 4);
    CHECK(saw("export refused") && saw("read refused"));
    CHECK(doc.undoName() == "PlugTestBuilds");
    bool named = false;
    for (const dn::Object& o : doc.objects()) named = named || (o.name == "edge" && o.color == ON_Color(255, 0, 0));
    CHECK(named);
    CHECK(doc.undo() && doc.objects().empty());
    // Full: a file read asks the user; no gives a refusal (the script fails), yes reads it.
    setConfirm([](const std::string&, const std::string&) { return false; });
    said.clear();
    run.start("PlugTestReadsFile");
    runOut(run);
    CHECK(saw("did not allow") && !saw("read 1"));
    setConfirm([](const std::string&, const std::string&) { return true; });
    said.clear();
    run.start("PlugTestReadsFile");
    runOut(run);
    CHECK(saw("read ") && !saw("ended with an error"));
    setConfirm({});
    // cancel(): nothing kept, the reason shown.
    said.clear();
    run.start("PlugTestCancels");
    runOut(run);
    CHECK(doc.objects().empty() && saw("changed my mind"));
}

TEST(plugins_6_geometry_json)
{
    std::string why;
    auto roundTrip = [&](const char* text) -> std::string {
        const auto v = dn::json::parse(text);
        if (!v) return "not json";
        auto g = geometryFromJson(*v, &why);
        if (!g) return "failed: " + why;
        return dn::json::write(geometryToJson(*g));
    };
    CHECK(roundTrip(R"({"type": "point", "point": [1, 2, 3]})").find("\"point\"") != std::string::npos);
    CHECK(roundTrip(R"({"type": "circle", "center": [0, 0, 0], "radius": 2})").find("\"circle\"") != std::string::npos);
    const std::string c = roundTrip(R"({"type": "curve", "degree": 2, "points": [[0,0,0],[1,1,0],[2,0,0]], "weights": [1, 0.5, 1]})");
    CHECK(c.find("\"curve\"") != std::string::npos && c.find("weights") != std::string::npos);
    CHECK(roundTrip(R"({"type": "curve", "degree": 3, "points": [[0,0,0],[1,1,0]]})").rfind("failed", 0) == 0);
    CHECK(roundTrip(R"({"type": "mesh", "vertices": [[0,0,0],[1,0,0],[1,1,0]], "faces": [[0, 1, 5]]})").rfind("failed", 0) == 0);
    CHECK(roundTrip(R"({"type": "nope"})").rfind("failed", 0) == 0);
    // Anything else goes as 3dm bytes and comes back.
    ON_Sphere sphere(ON_3dPoint::Origin, 2);
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(sphere));
    const dn::json::Value j = geometryToJson(*b);
    CHECK(j.str("type") == "3dm" || j.str("type") == "surface");
    auto back = geometryFromJson(j, &why);
    CHECK(back && ON_Brep::Cast(back.get()));
    // A polysurface (a box) is 3dm.
    ON_3dPoint corners[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0),
                             ON_3dPoint(0, 0, 1), ON_3dPoint(1, 0, 1), ON_3dPoint(1, 1, 1), ON_3dPoint(0, 1, 1)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(corners));
    const dn::json::Value jb = geometryToJson(*box);
    CHECK(jb.str("type") == "3dm" && jb.str("kind") == "polysurface");
    auto boxBack = geometryFromJson(jb, &why);
    CHECK(boxBack && ON_Brep::Cast(boxBack.get()) && ON_Brep::Cast(boxBack.get())->m_F.Count() == 6);
}
