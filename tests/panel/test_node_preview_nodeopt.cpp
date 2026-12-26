// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NODEOPT (docs/commands/node_benchmark.md, 2026-12-23): what the preview needs of a previewed node's results is
// asked for on the computing thread (NodeEditorWindow::Hooks::warmPreview), before the window is told of the result, so
// the window's thread is not held making display meshes. Here: the hook is called once for a previewed node that gives
// geometry, on a thread that is not the window's, with that geometry, and before the window's own preview sees the
// result; a node whose preview is off, and a node that gives no geometry, are not passed; the results are the same.
// Called from the panel tests' main (tests/test_layers_panel.cpp).
#include <QAction>
#include <QApplication>
#include <QElapsedTimer>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "core/Document.h"
#include "core/nodes/NodeKinds.h"
#include "panel_wait.h"

using namespace dn::nodes;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_node_preview_nodeopt.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

void registerTestKinds()
{
    static bool done = false;
    if (done) return;
    done = true;
    Port in;
    in.name = "x";
    in.type = Type::Number;
    in.defaults = {Value::number(1)};
    Port out;
    out.name = "Mesh";
    out.type = Type::Geometry;
    // One triangle, x wide.
    NodeKind tri;
    tri.key = "test.nodeopt.triangle";
    tri.name = "Test Triangle";
    tri.category = "Mesh";
    tri.inputs = {in};
    tri.outputs = {out};
    tri.run = [](RunArgs& r, std::string&) {
        const double w = *r.in[0][0].asNumber();
        auto m = std::make_shared<ON_Mesh>();
        m->SetVertex(0, ON_3dPoint(0, 0, 0));
        m->SetVertex(1, ON_3dPoint(w, 0, 0));
        m->SetVertex(2, ON_3dPoint(0, w, 0));
        m->SetTriangle(0, 0, 1, 2);
        m->ComputeVertexNormals();
        r.out[0].push_back(Value::geometry(std::shared_ptr<const ON_Geometry>(std::move(m))));
        return true;
    };
    registerKind(tri);
}

void settle(NodeEditorWindow& ed)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 30) QApplication::processEvents(QEventLoop::AllEvents, 10);
    panelwait::until([&] { return !ed.computing(); });
    t.restart();
    while (t.elapsed() < 80) QApplication::processEvents(QEventLoop::AllEvents, 10);  // the window's own refresh (its timer)
}
}  // namespace

void nodePreviewWarmChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    registerTestKinds();
    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [&](const std::string& json) { doc.setNodeGraph(json); };
    h.graphTextPending = [&](std::function<void()> flush) { doc.setNodeGraphPending(std::move(flush)); };

    const std::thread::id windowThread = std::this_thread::get_id();
    std::mutex m;
    std::vector<std::vector<const ON_Geometry*>> warmed;  // what each call was given
    std::atomic<int> warmCalls{0}, offWindowThread{0};
    NodeEditorWindow* editor = nullptr;
    NodeId shownNode = 0;
    int previewsWithResult = 0, previewsBeforeWarm = 0;
    h.warmPreview = [&](const std::vector<std::shared_ptr<const ON_Geometry>>& results) {
        if (std::this_thread::get_id() != windowThread) ++offWindowThread;
        std::vector<const ON_Geometry*> got;
        for (const auto& g : results) got.push_back(g.get());
        {
            std::lock_guard<std::mutex> lock(m);
            warmed.push_back(std::move(got));
        }
        ++warmCalls;
    };
    // The window's own preview (its thread): by the time it sees the node's result, the hook has been called for it.
    h.previewChanged = [&] {
        if (!editor || !shownNode) return;
        const NodeState* s = editor->graph().state(shownNode);
        if (!s || s->revision == 0 || s->dirty) return;
        ++previewsWithResult;
        if (warmCalls == 0) ++previewsBeforeWarm;
    };
    NodeEditorWindow ed(h);
    editor = &ed;
    ed.resize(900, 600);
    ed.show();
    QApplication::processEvents();
    CHECK(ed.previewShown());

    // A Number feeding two triangles: one previewed, one with its preview off. Numbers give no geometry.
    const QPointF p0(0, 0), p1(300, 0), p2(300, 300);
    const NodeId num = ed.addNode("number", &p0), shown = ed.addNode("test.nodeopt.triangle", &p1), hidden = ed.addNode("test.nodeopt.triangle", &p2);
    shownNode = shown;
    settle(ed);
    {
        std::lock_guard<std::mutex> lock(m);
        warmed.clear();
    }
    warmCalls = 0, offWindowThread = 0, previewsWithResult = 0, previewsBeforeWarm = 0;
    ed.edit(QStringLiteral("Wire"), [&] {
        ed.graph().setValue(num, "Value", {Value::number(3)});
        ed.graph().connect(num, "Value", shown, "x");
        ed.graph().connect(num, "Value", hidden, "x");
        ed.graph().setPreview(hidden, false);
    });
    settle(ed);
    const std::vector<NodeId> previewed = ed.previewedNodes();
    CHECK(std::find(previewed.begin(), previewed.end(), shown) != previewed.end());
    CHECK(std::find(previewed.begin(), previewed.end(), hidden) == previewed.end());
    const auto shownGeo = ed.graph().geometryOf(shown), hiddenGeo = ed.graph().geometryOf(hidden);
    CHECK(shownGeo.size() == 1 && hiddenGeo.size() == 1);
    // Once, for the previewed triangle alone, with the very object the node gave, off the window's thread.
    CHECK(warmCalls == 1 && offWindowThread == 1);
    {
        std::lock_guard<std::mutex> lock(m);
        CHECK(warmed.size() == 1 && warmed[0].size() == 1 && !shownGeo.empty() && warmed[0][0] == shownGeo[0].get());
    }
    // The window's preview saw the result only after the hook had been called for it.
    CHECK(previewsWithResult >= 1 && previewsBeforeWarm == 0);
    // The result itself is what it was: a triangle 3 wide.
    if (!shownGeo.empty()) {
        const ON_Mesh* mesh = ON_Mesh::Cast(shownGeo[0].get());
        CHECK(mesh && mesh->VertexCount() == 3 && mesh->FaceCount() == 1 && mesh->BoundingBox().Diagonal().x == 3);
    }

    // The value changed: computed again, the hook called again for the previewed one (a new object), not the other.
    ed.edit(QStringLiteral("Value"), [&] { ed.graph().setValue(num, "Value", {Value::number(5)}); });
    settle(ed);
    CHECK(warmCalls == 2 && offWindowThread == 2);
    const auto again = ed.graph().geometryOf(shown);
    {
        std::lock_guard<std::mutex> lock(m);
        CHECK(warmed.size() == 2 && warmed[1].size() == 1 && again.size() == 1 && warmed[1][0] == again[0].get());
    }
    if (!again.empty()) CHECK(again[0]->BoundingBox().Diagonal().x == 5);

    // A preview switched on computes nothing again: the hook is not called (the window makes what it draws, as before).
    ed.edit(QStringLiteral("Preview"), [&] { ed.graph().setPreview(hidden, true); });
    settle(ed);
    CHECK(warmCalls == 2);
    // From then on that node is passed too.
    ed.edit(QStringLiteral("Value"), [&] { ed.graph().setValue(num, "Value", {Value::number(2)}); });
    settle(ed);
    CHECK(warmCalls == 4 && offWindowThread == 4);

    // The preview hidden as a whole (the toolbar's Preview): nothing is passed.
    QAction* previewAct = nullptr;
    for (QAction* a : ed.findChildren<QAction*>())
        if (a->isCheckable() && a->toolTip() == QStringLiteral("Show the results in the viewports")) previewAct = a;
    CHECK(previewAct != nullptr);
    if (previewAct) {
        previewAct->setChecked(false);
        CHECK(!ed.previewShown());
        ed.edit(QStringLiteral("Value"), [&] { ed.graph().setValue(num, "Value", {Value::number(4)}); });
        settle(ed);
        CHECK(warmCalls == 4);
        const auto last = ed.graph().geometryOf(shown);
        CHECK(last.size() == 1 && last[0]->BoundingBox().Diagonal().x == 4);
        previewAct->setChecked(true);
    }
    editor = nullptr;
}
