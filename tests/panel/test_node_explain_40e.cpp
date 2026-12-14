// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40E (docs/commands/batch40_plan.md): what MCP's nodes op=explain and op=savekind do in the editor (McpNodesExplain),
// and the Node Examples window. A small graph built in the editor: explain gives its inputs, stages, outputs, frames and
// the nodes in no frame; a part gives the links from outside it. savekind saves a JavaScript script as a saved node and a
// Python one as a kind file in a scratch user nodes folder, both found as kinds and computing; bad requests save nothing.
// The examples window lists the built-in examples by category and Open hands the chosen one over.
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTreeWidget>

#include <cstdio>

#include "McpNodesExplain.h"
#include "NodeEditor.h"
#include "NodeExtras.h"
#include "core/Document.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/Subnet.h"  // card 41A: a kind 40E saved as a subnet

using namespace dn::nodes;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_node_explain_40e.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

void settle(NodeEditorWindow& ed)
{
    QElapsedTimer t;
    t.start();
    while ((ed.computing() || t.elapsed() < 40) && t.elapsed() < 600000) QApplication::processEvents(QEventLoop::AllEvents, 10);  // card 56A: to the end of the computing (10 min: stuck)
    QApplication::processEvents();
}

QString text(const QJsonValue& v) { return QString::fromUtf8(QJsonDocument(QJsonObject{{"v", v}}).toJson(QJsonDocument::Compact)); }
}  // namespace

void nodeExplainChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [](const std::string&) {};
    h.previewChanged = [] {};
    auto ed = std::make_unique<NodeEditorWindow>(h);
    ed->resize(900, 600);

    // count -> series -> point -> box, one frame over the first two.
    const auto req = dn::json::parse(R"({"nodes": [
        {"name": "count", "kind": "slider", "set": {"Min": 1, "Max": 20, "Value": 5}},
        {"name": "xs", "kind": "list.series", "set": {"Step": 4}},
        {"name": "pt", "kind": "point"},
        {"name": "box", "kind": "sf.center_box", "set": {"X": 1, "Y": 1, "Z": 1}}],
      "links": ["count.Value -> xs.Count", "xs.Series -> pt.X", "pt.Point -> box.Base"]})");
    CHECK(req.has_value());
    BuildResult b;
    ed->edit(QStringLiteral("Build"), [&] { b = buildGraph(ed->graph(), *req); });
    CHECK(b.ok);
    std::map<std::string, NodeId> id;
    for (const auto& [n, x] : b.names) id[n] = x;
    ed->edit(QStringLiteral("Frame"), [&] {
        const int g = ed->graph().addGroup("Inputs", {id["count"], id["xs"]});
        ed->graph().setGroupLook(g, "Inputs", "How many and how far apart.", 0, 0);
    });
    settle(*ed);

    const QJsonObject all = nodesExplain(ed.get(), {});
    CHECK(all.value("ok").toBool());
    CHECK(all.value("inputs").toArray().size() == 1 && all.value("inputs").toArray()[0].toString().contains("count"));
    CHECK(all.value("flow").toArray().size() == 3);  // series, point, box
    CHECK(all.value("outputs").toArray().size() == 1 && all.value("outputs").toArray()[0].toString().contains("Box:Geometry x5"));
    CHECK(text(all.value("frames")).contains("How many and how far apart."));
    CHECK(all.value("not_in_a_frame").toArray().size() == 2);
    CHECK(all.value("summary").toString().contains("4 nodes") && all.value("summary").toString().contains("no problems"));
    CHECK(all.value("kinds").toObject().contains("sf.center_box"));
    const QJsonObject part = nodesExplain(ed.get(), {{"ids", QJsonArray{"pt", "box"}}});
    CHECK(part.value("ok").toBool() && text(part.value("from_outside")).contains("xs"));
    CHECK(!nodesExplain(ed.get(), {{"ids", QJsonArray{"nope"}}}).value("ok").toBool());
    CHECK(!nodesExplain(ed.get(), {{"subnet", "box"}}).value("ok").toBool());  // not a subnet

    // savekind into a scratch user nodes folder.
    QTemporaryDir settings;
    const QByteArray before = qgetenv("DNURBS_SETTINGS_DIR");
    qputenv("DNURBS_SETTINGS_DIR", settings.path().toUtf8());
    const QJsonObject js = nodesSaveKind(ed.get(), {{"name", "Ring Test"}, {"language", "javascript"}, {"inputs", "n:Integer"},
                                                    {"outputs", "pts:Point"}, {"description", "n points"},
                                                    {"code", "pts = []; for (let i = 0; i < n; i++) pts.push([i, 0, 0]);"}});
    CHECK(js.value("ok").toBool());
    const std::string jsKey = js.value("kind").toString().toStdString();
    const NodeKind* jk = findKind(jsKey);
    CHECK(jk && jk->inputs.size() == 1 && jk->inputs[0].name == "n" && jk->outputs.size() == 1 && jk->outputs[0].name == "pts");
    CHECK(QFileInfo::exists(QDir(userNodesFolder()).filePath("Ring_Test.dnnode")));
    // Card 41A: a real node kind file of JavaScript (not a saved subnet), run on the model's thread as script.js is.
    {
        QFile f(QDir(userNodesFolder()).filePath("Ring_Test.dnnode"));
        CHECK(f.open(QIODevice::ReadOnly));
        const QByteArray text = f.readAll();
        CHECK(text.contains("\"format\": \"dnurbs-node-kind\"") && text.contains("\"language\": \"javascript\"") && !text.contains("\"subnet\""));
        CHECK(jk && jk->mainThread && jk->category == "User");
        // A kind 40E saved as a subnet holding a script.js node still loads and keeps its ports.
        const std::string old = R"({"nodes": [{"name": "kind", "kind": "subnet", "inside": {"nodes": [
            {"name": "code", "kind": "script.js", "props": {"script.inputs": "n:Integer", "script.outputs": "k:Number", "script.code": "k = n + 1;"}},
            {"name": "in_n", "kind": "subnet.in", "port": "n", "type": "Integer"}, {"name": "out_k", "kind": "subnet.out", "port": "k", "type": "Number"}],
            "links": ["in_n.Value -> code.n", "code.k -> out_k.Value"]}}]})";
        Graph scratch;
        const auto req = dn::json::parse(old);
        const BuildResult b = req ? buildGraph(scratch, *req) : BuildResult{};
        CHECK(b.ok && !b.names.empty());
        if (b.ok && !b.names.empty()) {
            std::string why;
            auto asset = assetFromSubnet(scratch, b.names.front().second, &why);
            CHECK(asset.has_value());
            if (asset) {
                asset->name = "Old Saved";
                asset->category = "My Nodes";
                const std::string oldKey = saveAsset(userNodesFolder().toStdString(), *asset, &why);
                reloadNodePacks();
                const NodeKind* ok = findKind(oldKey);
                CHECK(!oldKey.empty() && ok && ok->inputs.size() == 1 && ok->inputs[0].name == "n" && ok->outputs.size() == 1);
                CHECK(findKind(jsKey) != nullptr);  // the new kind file is read beside it
            }
        }
    }
    QString code;
    CHECK(!saveKindIsPython(ed.get(), {{"name", "Ring Test"}, {"language", "javascript"}, {"outputs", "p:Point"}, {"code", "p=[0,0,0]"}}, &code));
    const QJsonObject py = nodesSaveKind(ed.get(), {{"name", "Twice Test"}, {"language", "python"}, {"inputs", "x:Number"}, {"outputs", "y:Number"}, {"code", "y = x * 2\n"}});
    CHECK(py.value("ok").toBool() && py.value("language").toString() == u"python");
    CHECK(saveKindIsPython(ed.get(), {{"name", "Twice Test"}, {"language", "python"}, {"outputs", "y:Number"}, {"code", "y = 1"}}, &code) && code == u"y = 1");
    CHECK(findKind(py.value("kind").toString().toStdString()) != nullptr);
    // Used: the Python kind computes in the editor (this test has no JavaScript engine; the live test runs that one).
    if (const std::string pyKey = py.value("kind").toString().toStdString(); findKind(pyKey)) {
        NodeId twice = 0;
        ed->edit(QStringLiteral("Add"), [&] {
            twice = ed->graph().add(pyKey, 0, 400);
            ed->graph().setValue(twice, "x", {Value::number(21)});
        });
        settle(*ed);
        const NodeState* s = ed->graph().state(twice);
        CHECK(s && s->error.empty() && !s->outputs.empty() && !s->outputs[0].empty() && s->outputs[0][0].asNumber() && *s->outputs[0][0].asNumber() == 42);
    }
    // Refused: no name, a bad port, no outputs, an unknown language.
    CHECK(!nodesSaveKind(ed.get(), {{"language", "javascript"}, {"outputs", "y:Number"}, {"code", "y=1"}}).value("ok").toBool());
    CHECK(nodesSaveKind(ed.get(), {{"name", "B"}, {"language", "javascript"}, {"inputs", "1x:Number"}, {"outputs", "y:Number"}, {"code", "y=1"}})
              .value("error").toString().contains("Nothing was saved"));
    CHECK(!nodesSaveKind(ed.get(), {{"name", "C"}, {"language", "javascript"}, {"code", "y=1"}}).value("ok").toBool());
    CHECK(!nodesSaveKind(ed.get(), {{"name", "D"}, {"language", "ruby"}, {"outputs", "y:Number"}, {"code", "y=1"}}).value("ok").toBool());
    // Taken off again, so later tests see no user kinds of ours.
    QDir(userNodesFolder()).removeRecursively();
    reloadNodePacks();
    if (before.isEmpty()) qunsetenv("DNURBS_SETTINGS_DIR");
    else qputenv("DNURBS_SETTINGS_DIR", before);

    // The examples (built into this test as into the app) and their window.
    CHECK(nodeExamples().size() >= 30);
    CHECK(findNodeExample("first_steps") && findNodeExample("FIRST_STEPS") && !findNodeExample("nope"));
    CHECK(nodeExamplesJson().value("examples").toArray().size() == int(nodeExamples().size()));
    QString opened;
    showNodeExamples(ed.get(), [&](const NodeExample& e) { opened = e.key; });
    QApplication::processEvents();
    QPointer<QDialog> dlg = ed->findChild<QDialog*>(QStringLiteral("nodeExamples"));  // Open closes it (deleted on close)
    CHECK(dlg != nullptr);
    if (dlg) {
        auto* list = dlg->findChild<QTreeWidget*>(QStringLiteral("nodeExamplesList"));
        auto* open = dlg->findChild<QPushButton*>(QStringLiteral("nodeExamplesOpen"));
        CHECK(list && open && list->topLevelItemCount() >= 30);
        CHECK(open && !open->isEnabled());
        if (list && list->topLevelItemCount() && list->topLevelItem(0)->childCount()) {
            list->setCurrentItem(list->topLevelItem(0)->child(0));
            CHECK(open->isEnabled());
            open->click();
            QApplication::processEvents();
            CHECK(!opened.isEmpty());
            QString error;
            if (const NodeExample* e = findNodeExample(opened)) {
                CHECK(ed->loadFrom(e->file, &error));
                settle(*ed);
                CHECK(!ed->graph().nodes().empty() && !ed->graph().groups().empty());
            }
        }
        if (dlg) dlg->close();
    }
}
