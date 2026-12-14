// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The user, 2026-11-29: (1) an input with choices (Port::choices, the Architectural Style node's Style) is picked from a
// list on the canvas and in the panel, not typed bare; (2) the node editor closed by the user takes its results out of
// the viewports, and they come back when it opens.
#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QLineEdit>

#include <cstdio>

#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "core/Document.h"
#include "core/nodes/NodeKinds.h"

using namespace dn::nodes;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_node_choices.cpp line %d: %s\n", line, what);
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

std::string textOf(const Graph& g, NodeId id, const std::string& input)
{
    const Data d = g.inputData(id, input);
    return d.empty() ? std::string() : toText(d[0]);
}
}  // namespace

void nodeChoicesChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [](const std::string&) {};
    int previewCalls = 0;
    h.previewChanged = [&] { ++previewCalls; };
    auto ed = std::make_unique<NodeEditorWindow>(h);
    ed->resize(1100, 760);
    ed->show();
    QApplication::processEvents();
    NodeCanvas* canvas = ed->canvas();
    Graph& g = ed->graph();

    // The kind's Style input has the styles to pick from: headings, the library's ids with both names.
    const NodeKind* k = g.kindOf(ed->addNode("arch.style"));
    CHECK(k && k->inputs[0].choices);
    if (!k || !k->inputs[0].choices) return;
    const auto list = k->inputs[0].choices();
    bool gehry = false, heading = false;
    for (const auto& [v, l] : list) {
        gehry = gehry || (v == "frank-gehry" && l.find("Frank Gehry") != std::string::npos);
        heading = heading || l == "## Architects";
    }
    CHECK(list.size() > 200 && gehry && heading);
    // Building Rules' Style input has them too, with "no style" first.
    if (const NodeKind* rules = findKind("arch.building"); rules && rules->inputIndex("Style") >= 0) {
        const Port& p = rules->inputs[size_t(rules->inputIndex("Style"))];
        CHECK(p.choices && p.choices().front().first.empty());
    }

    // Building Rules' fixed-value inputs list their words, "value — what it does".
    if (const NodeKind* rules = findKind("arch.building")) {
        int listed = 0;
        for (const char* in : {"Function", "Window", "Balconies", "Setback Sides", "Roof", "Detail", "Unit Plans", "Access", "Windows As",
                               "Walls", "Panels", "Ramp Toward", "Facade", "Curtain System", "Curtain Grid", "Division", "Dynamic Root", "Armature"})
            if (const int i = rules->inputIndex(in); i >= 0 && rules->inputs[size_t(i)].choices) ++listed;
        CHECK(listed == 18);
        const auto roofs = rules->inputs[size_t(rules->inputIndex("Roof"))].choices();
        CHECK(roofs.size() == 8 && roofs[4].first == "hip-and-gable" && roofs[4].second.rfind("hip-and-gable \u2014 ", 0) == 0);
    }

    // The canvas field opens as a list; picking an item sets its id.
    const NodeId id = g.nodes().back().id;
    settle(*ed);
    canvas->openInlineEditor(id, 0);
    QApplication::processEvents();
    QLineEdit* field = canvas->inlineEditor();
    auto* box = field ? qobject_cast<QComboBox*>(field->parentWidget()) : nullptr;
    CHECK(box != nullptr);
    if (box) {
        const int at = box->findData(QStringLiteral("frank-gehry"));
        CHECK(at > 0 && !(box->itemData(1).isValid() && box->itemText(1).isEmpty()));
        box->hidePopup();
        box->setCurrentIndex(at);
        emit box->activated(at);
        settle(*ed);
        CHECK(textOf(g, id, "Style") == "frank-gehry");
        CHECK(canvas->inlineEditor() == nullptr);  // closed once picked
    }
    // A text not in the list is kept as typed (a style written as JSON, a name in other words).
    canvas->openInlineEditor(id, 0);
    QApplication::processEvents();
    if (QLineEdit* f = canvas->inlineEditor()) {
        if (auto* b = qobject_cast<QComboBox*>(f->parentWidget())) b->hidePopup();
        f->setText(QStringLiteral("huizhou"));
        CHECK(canvas->commitInlineEditor());
        settle(*ed);
        CHECK(textOf(g, id, "Style") == "huizhou");
    }

    // Closed by the user: no results in the viewports (previewShown false, the viewports told); opened: back.
    CHECK(ed->previewShown() && !ed->previewedNodes().empty());
    const int before = previewCalls;
    ed->close();
    QApplication::processEvents();
    CHECK(!ed->previewShown() && ed->previewedNodes().empty() && previewCalls > before);
    ed->show();
    QApplication::processEvents();
    CHECK(ed->previewShown() && !ed->previewedNodes().empty());
}
