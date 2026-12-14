// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NODEAI (docs/commands/nodes_for_ai.md): the node editor's side of the `nodes` tool's names. A node added with a
// name (op=add name=) has it in the same undo step as the add: undo takes the node away, redo brings it back named; the
// name then finds it (as every op reads id, from, to and ids). Called from the panel tests' main (tests/test_layers_panel.cpp).
#include <QApplication>

#include <cstdio>
#include <string>

#include "NodeEditor.h"
#include "core/Document.h"
#include "core/nodes/NodeAi.h"
#include "core/nodes/NodeRefs.h"

using namespace dn::nodes;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_node_ai_nodeai.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)
}  // namespace

void nodeAiChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [&](const std::string& json) { doc.setNodeGraph(json); };
    h.graphTextPending = [&](std::function<void()> flush) { doc.setNodeGraphPending(std::move(flush)); };
    h.previewChanged = [] {};
    NodeEditorWindow ed(h);
    ed.resize(800, 600);
    QApplication::processEvents();

    const QPointF p0(0, 0), p1(300, 0);
    const NodeId ring = ed.addNode("crv.circle", &p0, "ring");
    const NodeId plain = ed.addNode("crv.divide", &p1);
    CHECK(ring != 0 && plain != 0);
    CHECK(ed.graph().node(ring) && ed.graph().node(ring)->prop("name") == "ring");
    CHECK(ed.graph().node(plain) && ed.graph().node(plain)->prop("name").empty());
    std::string why;
    CHECK(resolveNodeRef(ed.graph(), "Ring", &why) == ring);
    CHECK(resolveNodeRef(ed.graph(), "Divide Curve", &why) == plain);  // its kind's name: the one node of that kind

    // One undo step each: undoing the plain add, then the named one, leaves an empty graph; redo brings it back named.
    CHECK(ed.undo());
    CHECK(ed.graph().node(plain) == nullptr && ed.graph().node(ring) != nullptr);
    CHECK(ed.undo());
    CHECK(ed.graph().nodes().empty());
    CHECK(ed.redo());
    CHECK(ed.graph().node(ring) && ed.graph().node(ring)->prop("name") == "ring");
    why.clear();
    CHECK(resolveNodeRef(ed.graph(), "rign", &why) == 0 && why.find("did you mean ring") != std::string::npos);

    // An unknown kind adds nothing (the bridge names the nearest kinds).
    CHECK(ed.addNode("crv.cirle", &p1, "x") == 0);
    CHECK(ed.graph().nodes().size() == 1);
}
