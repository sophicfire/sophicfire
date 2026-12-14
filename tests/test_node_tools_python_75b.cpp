// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 75B (docs/commands/batch75_leftover_fixes.md, L67): a node tool whose graph has a Python script node runs that
// Python with the person's rights, so it runs only after a yes to that exact code (core/NodeTools.h, ScriptTrust):
// imported from a file it is asked about first (a no leaves it out), and a tool not yet allowed asks before it runs and
// is not computed without the yes (not by the command, not by compute() for a live update). A changed script is asked
// about again; a tool with no Python never asks. All files go to a scratch folder.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <unistd.h>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/NodeTools.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/ScriptNode.h"
#include "testing.h"

namespace fs = std::filesystem;
namespace nt = dn::nodetools;
namespace dnn = dn::nodes;

namespace {

std::unique_ptr<ON_Brep> unitBox()
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0), ON_3dPoint(0, 0, 10), ON_3dPoint(10, 0, 10), ON_3dPoint(10, 10, 10), ON_3dPoint(0, 10, 10)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

// Pick (Shape) -> Move by (0, 0, a), a from a Python script node: a = <code with x = Height>.
std::string pythonGraph(const std::string& code, bool python = true)
{
    dnn::Graph g;
    const dnn::NodeId pick = g.add("model.pick", 0, 0);
    const dnn::NodeId height = g.add("number", 0, 80);
    const dnn::NodeId vec = g.add("vector", 600, 100);
    const dnn::NodeId move = g.add("xf.move", 900, 0);
    g.setProp(pick, "name", "Shape");
    g.setProp(height, "name", "Height");
    g.setValue(height, "Value", {dnn::Value::number(5)});
    if (python) {
        const dnn::NodeId script = g.add("script", 300, 100);
        dnn::ScriptSpec spec;
        spec.inputs = {{"x", dnn::Type::Number, false}};
        spec.outputs = {{"a", dnn::Type::Number, false}};
        spec.code = code;
        std::string why;
        if (!dnn::setScriptSpec(g, script, spec, &why)) std::printf("    setScriptSpec: %s\n", why.c_str());
        g.connect(height, "Value", script, "x");
        g.connect(script, "a", vec, "Z");
        g.setPreview(script, false);
    } else {
        g.connect(height, "Value", vec, "Z");
    }
    g.connect(pick, "Geometry", move, "Geometry");
    g.connect(vec, "Vector", move, "Motion");
    for (dnn::NodeId n : {pick, height, vec}) g.setPreview(n, false);
    return dnn::writeGraph(g);
}

std::string scratchFolder()
{
    char tmpl[] = "/tmp/dn75b-test-XXXXXX";
    const char* d = mkdtemp(tmpl);
    return d ? std::string(d) : std::string("/tmp/dn75b-test");
}

std::optional<nt::NodeTool> make(const std::string& command, const std::string& graph)
{
    nt::MakeRequest r;
    r.graph = graph;
    r.command = command;
    r.name = command;
    std::string why;
    auto t = nt::makeTool(r, &why);
    if (!t) std::printf("    makeTool: %s\n", why.c_str());
    return t;
}

struct Asked {
    int count = 0;
    std::string when;
    std::vector<std::string> scripts, remembered;
};

nt::ScriptTrust hooks(Asked& a, bool answer)
{
    nt::ScriptTrust t;
    t.known = [&a](const std::string& d) {
        for (const std::string& r : a.remembered)
            if (r == d) return true;
        return false;
    };
    t.remember = [&a](const std::string& d) { a.remembered.push_back(d); };
    t.ask = [&a, answer](const nt::NodeTool&, const std::vector<std::string>& scripts, const std::string& when) {
        ++a.count;
        a.when = when;
        a.scripts = scripts;
        return answer;
    };
    return t;
}

int added(const dn::Document& doc) { return int(doc.objects().size()) - 1; }

}  // namespace

TEST(node_tools_75b_python_tool_is_named)
{
    const auto py = make("PyLift", pythonGraph("a = x * 2  # 75b named"));
    const auto plain = make("PlainLift", pythonGraph("", false));
    CHECK(py && plain);
    if (!py || !plain) return;
    CHECK(nt::hasPython(*py) && !nt::hasPython(*plain));
    CHECK(nt::pythonScripts(*py).size() == 1 && nt::pythonScripts(*py)[0].find("Python") != std::string::npos);
    CHECK(nt::scriptDigest(*py).size() == 64 && nt::scriptDigest(*plain).empty());
    // The digest follows the code only: the same code elsewhere on the canvas is the same; other code is not.
    const auto moved = make("PyLift", pythonGraph("a = x * 2  # 75b named"));
    const auto other = make("PyLift", pythonGraph("a = x * 3  # 75b named"));
    CHECK(moved && other && nt::scriptDigest(*moved) == nt::scriptDigest(*py) && nt::scriptDigest(*other) != nt::scriptDigest(*py));
    CHECK(nt::scriptsAllowed(*plain));
}

TEST(node_tools_75b_untrusted_python_does_not_run)
{
    nt::setScriptTrust({});  // nobody to ask (a test, headless)
    const std::string folder = scratchFolder();
    for (const nt::NodeTool& t : nt::tools()) nt::unregisterTool(t.command);
    nt::setFolder(folder);
    const auto py = make("PyRun75b", pythonGraph("a = x + 1  # 75b untrusted run"));
    CHECK(py.has_value());
    if (!py) return;
    std::string why;
    CHECK(nt::saveTool(*py, &why));
    CHECK(!nt::scriptsAllowed(*py));
    // The command refuses before computing, and says why.
    {
        dn::Document doc;
        dn::CommandRunner run{doc};
        std::string said;
        run.onMessage([&](const std::string& m) { said += m + "\n"; });
        const dn::ObjectId box = doc.add(*unitBox());
        doc.select(box);
        run.start("PyRun75b", "");
        if (run.active()) run.input(dn::Input::enter());
        CHECK(added(doc) == 0);
        CHECK(said.find("Python script nodes") != std::string::npos);
        if (said.find("Python script nodes") == std::string::npos) std::printf("    said: %s\n", said.c_str());
    }
    // compute() (a live update's way) does not run it either.
    {
        dn::Document doc;
        const nt::RunResult r = nt::compute(*py, doc, {{}}, {});
        CHECK(!r.ok && r.why.find("Python") != std::string::npos);
    }
    // Asked with a no: still nothing; with a yes it runs and the yes is kept.
    Asked a;
    nt::setScriptTrust(hooks(a, false));
    {
        dn::Document doc;
        dn::CommandRunner run{doc};
        doc.select(doc.add(*unitBox()));
        run.start("PyRun75b", "");
        if (run.active()) run.input(dn::Input::enter());
        CHECK(added(doc) == 0 && a.count == 1 && a.when == "run" && a.scripts.size() == 1);
    }
    nt::setScriptTrust(hooks(a, true));
    {
        dn::Document doc;
        dn::CommandRunner run{doc};
        std::string said;
        run.onMessage([&](const std::string& m) { said += m + "\n"; });
        doc.select(doc.add(*unitBox()));
        run.start("PyRun75b", "");
        if (run.active()) run.input(dn::Input::enter());
        CHECK(a.count == 2 && a.remembered.size() == 1 && a.remembered[0] == nt::scriptDigest(*py));
        CHECK(said.find("not allowed") == std::string::npos);
        CHECK(nt::scriptsAllowed(*py));
    }
    // Allowed now: asked no more.
    {
        dn::Document doc;
        dn::CommandRunner run{doc};
        doc.select(doc.add(*unitBox()));
        run.start("PyRun75b", "");
        if (run.active()) run.input(dn::Input::enter());
        CHECK(a.count == 2);
    }
    nt::setScriptTrust({});
    for (const nt::NodeTool& t : nt::tools()) nt::unregisterTool(t.command);
    fs::remove_all(folder);
}

TEST(node_tools_75b_import_asks_first)
{
    const std::string folder = scratchFolder();
    for (const nt::NodeTool& t : nt::tools()) nt::unregisterTool(t.command);
    nt::setFolder(folder);
    nt::setScriptTrust({});
    const auto py = make("PyGift75b", pythonGraph("a = x - 1  # 75b gift"));
    CHECK(py.has_value());
    if (!py) return;
    std::string why;
    CHECK(nt::saveTool(*py, &why));
    const std::string file = folder + "/gift.sftool";
    CHECK(nt::exportTool("PyGift75b", file, &why));
    CHECK(nt::deleteTool("PyGift75b", &why));
    const fs::path kept = fs::path(folder) / "tool-pygift75b.json";
    CHECK(!fs::exists(kept));
    // A no at import: not imported, nothing written.
    Asked a;
    nt::setScriptTrust(hooks(a, false));
    CHECK(!nt::importTool(file, &why));
    CHECK(a.count == 1 && a.when == "import" && !fs::exists(kept) && !nt::findTool("PyGift75b"));
    CHECK(why.find("Python") != std::string::npos);
    // ImportNodeTool says so too.
    {
        dn::Document doc;
        dn::CommandRunner run{doc};
        std::string said;
        run.onMessage([&](const std::string& m) { said += m + "\n"; });
        run.start("ImportNodeTool", file);
        CHECK(!nt::findTool("PyGift75b") && said.find("Python") != std::string::npos);
        if (run.active()) run.input(dn::Input::escape());
    }
    // A yes: imported and allowed (no question at its run).
    nt::setScriptTrust(hooks(a, true));
    a.count = 0;
    CHECK(nt::importTool(file, &why).has_value());
    CHECK(a.count == 1 && nt::findTool("PyGift75b") && nt::scriptsAllowed(*nt::findTool("PyGift75b")));
    // Nobody to ask: imported, the answer names the Python and says it asks before it runs.
    nt::deleteTool("PyGift75b", &why);
    const auto other = make("PyOther75b", pythonGraph("a = x - 2  # 75b other gift"));
    CHECK(other.has_value());
    if (other) {
        CHECK(nt::saveTool(*other, &why));
        const std::string f2 = folder + "/other.sftool";
        CHECK(nt::exportTool("PyOther75b", f2, &why));
        CHECK(nt::deleteTool("PyOther75b", &why));
        nt::setScriptTrust({});
        dn::Document doc;
        dn::CommandRunner run{doc};
        std::string said;
        run.onMessage([&](const std::string& m) { said += m + "\n"; });
        run.start("ImportNodeTool", f2);
        CHECK(nt::findTool("PyOther75b") != nullptr);
        CHECK(said.find("asks before it runs") != std::string::npos);
        if (said.find("asks before it runs") == std::string::npos) std::printf("    said: %s\n", said.c_str());
    }
    // A tool with no Python is never asked about.
    nt::setScriptTrust(hooks(a, false));
    a.count = 0;
    const auto plain = make("PlainGift75b", pythonGraph("", false));
    CHECK(plain && nt::saveTool(*plain, &why) && nt::exportTool("PlainGift75b", folder + "/plain.sftool", &why));
    nt::deleteTool("PlainGift75b", &why);
    CHECK(nt::importTool(folder + "/plain.sftool", &why).has_value() && a.count == 0);
    nt::setScriptTrust({});
    for (const nt::NodeTool& t : nt::tools()) nt::unregisterTool(t.command);
    fs::remove_all(folder);
}
