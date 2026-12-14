// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72A (docs/commands/batch72_node_ecosystem.md, "72A 用节点图做界面"): a node graph's own window (NodeUiWindow).
// Built from a layout with every container, control and output kind; its widgets worked as a person works them (the
// slider dragged, the toggle clicked, a choice picked, a colour and a file chosen, the model's selection used, a button
// held, "Add to model"); the read-outs follow each change; the layout editor removes, moves, relabels and adds items and
// hands the graph back with them; as a tool's panel "Add to model" runs the tool's command line. Called from the panel
// tests' main (tests/test_layers_panel.cpp).
#include <QApplication>
#include <QElapsedTimer>
#include <QTimer>
#include <chrono>
#include <thread>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSlider>
#include <QTabWidget>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>

#include "NodeUiWindow.h"
#include "core/NodeTools.h"
#include "core/NodeUi.h"
#include "core/nodes/ModelRefs.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_node_ui_window_72a.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

namespace ui = dn::nodeui;
namespace dnn = dn::nodes;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

void registerLabelKind()
{
    if (dnn::findKind("test72a.label")) return;
    dnn::NodeKind k;
    k.key = "test72a.label";
    k.name = "Test Label";
    k.category = "Text";
    dnn::Port kindPort{"Kind", dnn::Type::Text, {dnn::Value::text("box")}};
    kindPort.choices = [] { return std::vector<std::pair<std::string, std::string>>{{"box", "Box"}, {"round", "Round"}, {"tall", "Tall"}}; };
    k.inputs = {kindPort, dnn::Port{"Path", dnn::Type::Text, {dnn::Value::text("")}}, dnn::Port{"Tint", dnn::Type::Text, {dnn::Value::text("#000000")}},
                dnn::Port{"Go", dnn::Type::Boolean, {dnn::Value::boolean(false)}}};
    k.outputs = {dnn::Port{"Label", dnn::Type::Text, {}}, dnn::Port{"Length", dnn::Type::Number, {}}};
    k.run = [](dnn::RunArgs& a, std::string&) {
        auto text = [&](size_t i) { return a.in[i].empty() ? std::string() : dnn::toText(a.in[i][0]); };
        const bool go = !a.in[3].empty() && a.in[3][0].asBoolean() && *a.in[3][0].asBoolean();
        a.out[0].push_back(dnn::Value::text(text(0) + "|" + text(1) + "|" + text(2) + "|" + (go ? "down" : "up")));
        a.out[1].push_back(dnn::Value::number(double(text(1).size())));
        return true;
    };
    dnn::registerKind(std::move(k));
}

// Card 77J: a node that takes a while (it asks the progress callback every 5 ms, up to 5 s) and one that gives a curve.
void register77jKinds()
{
    if (!dnn::findKind("test77j.slow")) {
        dnn::NodeKind k;
        k.key = "test77j.slow";
        k.name = "Test Slow";
        k.category = "Maths";
        k.inputs = {dnn::Port{"X", dnn::Type::Number, {dnn::Value::number(1)}}};
        k.outputs = {dnn::Port{"Y", dnn::Type::Number, {}}};
        k.run = [](dnn::RunArgs& a, std::string& error) {
            const auto t0 = std::chrono::steady_clock::now();
            while (std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5)) {
                if (a.ctx.progress && !a.ctx.progress("slow", 0.5)) {
                    error = "Stopped.";
                    return false;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            a.out[0].push_back(dnn::Value::number(2));
            return true;
        };
        dnn::registerKind(std::move(k));
    }
    if (!dnn::findKind("test77j.curve")) {
        dnn::NodeKind k;
        k.key = "test77j.curve";
        k.name = "Test Curve";
        k.category = "Curve";
        k.inputs = {dnn::Port{"Length", dnn::Type::Number, {dnn::Value::number(10)}}};
        k.outputs = {dnn::Port{"Curve", dnn::Type::Geometry, {}}};
        k.run = [](dnn::RunArgs& a, std::string&) {
            const double L = a.in[0].empty() || !a.in[0][0].asNumber() ? 10 : *a.in[0][0].asNumber();
            a.out[0].push_back(dnn::Value::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(L, L / 2, L / 3))));
            return true;
        };
        dnn::registerKind(std::move(k));
    }
}

struct Ids {
    dnn::NodeId pick = 0, height = 0, count = 0, flip = 0, size = 0, tint = 0, go = 0, label = 0, expr = 0, vec = 0, scale = 0, move = 0, twice = 0, fib = 0;
};

dnn::Graph testGraph(Ids& i)
{
    registerLabelKind();
    dnn::Graph g;
    i.pick = g.add("model.pick", 0, 0);
    i.height = g.add("slider", 0, 80);
    i.count = g.add("number", 0, 160);
    i.flip = g.add("boolean", 0, 240);
    i.size = g.add("input.valuelist", 0, 320);
    i.tint = g.add("input.colour", 0, 400);
    i.go = g.add("input.button", 0, 480);
    i.label = g.add("test72a.label", 300, 400);
    i.expr = g.add("expression", 300, 100);
    i.vec = g.add("vector", 600, 100);
    i.scale = g.add("xf.scale", 300, 0);
    i.move = g.add("xf.move", 900, 0);
    i.twice = g.add("expression", 300, 200);
    i.fib = g.add("sets.fibonacci", 300, 300);
    g.setProp(i.pick, "name", "Shape");
    g.setProp(i.height, "name", "Height");
    g.setValue(i.height, "Min", {dnn::Value::number(0)});
    g.setValue(i.height, "Max", {dnn::Value::number(20)});
    g.setValue(i.height, "Value", {dnn::Value::number(5)});
    g.setProp(i.count, "name", "Count");
    g.setProp(i.count, "number.type", "integer");
    g.setValue(i.count, "Value", {dnn::Value::number(6)});
    g.setProp(i.flip, "name", "Flip");
    g.setProp(i.size, "name", "Size");
    g.setProp(i.size, "valuelist.items", "Small=1\nLarge=3");
    g.setProp(i.size, "valuelist.selected", "0");
    g.setProp(i.tint, "name", "Tint");
    g.setProp(i.tint, "colour.value", "#2080e0");
    g.setProp(i.go, "name", "Go");
    g.setValue(i.expr, "Expression", {dnn::Value::text("x*(1-2*a)")});
    g.connect(i.height, "Value", i.expr, "x");
    g.connect(i.flip, "Value", i.expr, "a");
    g.connect(i.expr, "Result", i.vec, "Z");
    g.connect(i.pick, "Geometry", i.scale, "Geometry");
    g.connect(i.size, "Value", i.scale, "Factor");
    g.connect(i.scale, "Geometry", i.move, "Geometry");
    g.connect(i.vec, "Vector", i.move, "Motion");
    g.setProp(i.twice, "name", "Double");
    g.setValue(i.twice, "Expression", {dnn::Value::text("x*2")});
    g.connect(i.height, "Value", i.twice, "x");
    g.connect(i.count, "Value", i.fib, "Count");
    g.connect(i.tint, "Colour", i.label, "Tint");
    g.connect(i.go, "Pressed", i.label, "Go");
    for (dnn::NodeId n : {i.pick, i.height, i.count, i.flip, i.size, i.tint, i.go, i.expr, i.vec, i.scale}) g.setPreview(n, false);
    return g;
}

ui::Item item(const std::string& type, dnn::NodeId node = 0, const std::string& port = {})
{
    ui::Item it;
    it.type = type;
    it.node = node;
    it.port = port;
    return it;
}

ui::Layout fullLayout(const Ids& i)
{
    ui::Layout l;
    l.title = "Stacked UI";
    l.root.type = "column";
    ui::Item cols = item("columns"), left = item("column"), tabs = item("tabs"), shape = item("tab"), look = item("tab"), group = item("group");
    shape.label = "Shape";
    look.label = "Look";
    group.label = "Details";
    group.collapsed = true;
    shape.items = {item("pick", i.pick), item("slider", i.height), item("number", i.count), item("toggle", i.flip)};
    group.items = {item("dropdown", i.label, "Kind"), item("file", i.label, "Path")};
    look.items = {item("dropdown", i.size), item("colour", i.tint), group};
    tabs.items = {shape, look};
    ui::Item press = item("button", i.go), bake = item("button"), recompute = item("button");
    press.action = "press";
    bake.action = "bake";
    recompute.action = "compute";
    left.items = {tabs, press, bake, recompute};
    ui::Item right = item("column"), view = item("view3d");
    view.nodes = {i.move};
    view.height = 160;
    right.items = {view, item("value", i.twice), item("text", i.label, "Label"), item("table", i.fib), item("chart", i.fib)};
    cols.items = {left, right};
    l.root.items = {cols};
    ui::normalise(l);
    return l;
}

QString idOf(const ui::Layout& l, const std::string& type, dnn::NodeId node = 0)
{
    std::string found;
    std::function<void(const ui::Item&)> walk = [&](const ui::Item& it) {
        if (found.empty() && it.type == type && (!node || it.node == node)) found = it.id;
        for (const ui::Item& c : it.items) walk(c);
    };
    walk(l.root);
    return QString::fromStdString(found);
}

int treeRows(QTreeWidget* t)
{
    int n = 0;
    for (QTreeWidgetItemIterator i(t); *i; ++i) ++n;
    return n;
}

void selectRow(QTreeWidget* t, const QString& id)
{
    for (QTreeWidgetItemIterator i(t); *i; ++i)
        if ((*i)->data(0, Qt::UserRole).toString() == id) t->setCurrentItem(*i);
}

}  // namespace

void nodeUiWindowChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    Ids i;
    dnn::Graph g = testGraph(i);
    const ui::Layout full = fullLayout(i);
    ui::setLayout(g, &full);
    dn::Document doc;
    const dn::ObjectId box = doc.add(*std::unique_ptr<ON_Brep>([] {
        ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
        return ON_BrepBox(c);
    }()));
    int bakes = 0;
    std::vector<dnn::NodeId> baked;
    std::string edited;
    QString ranLine;
    std::vector<std::string> ranOn;
    NodeUiWindow::Hooks h;
    h.model = [&]() -> const dn::Document* { return &doc; };
    h.selectedObjects = [&] { return dnn::uuidsOf(doc, {box}); };
    h.bake = [&](const dnn::Graph&, const std::vector<dnn::NodeId>& nodes) {
        ++bakes;
        baked = nodes;
        return 1;
    };
    h.layoutEdited = [&](const std::string& text) { edited = text; };
    h.chooseColour = [](const QColor&) { return QColor(255, 0, 0); };
    h.chooseFile = [](const QString& filter, bool save, const QString&) { return filter == u"*.csv" || !save ? QStringLiteral("/tmp/data 72a.csv") : QString(); };

    NodeUiWindow w(g, h);
    CHECK(w.layoutStored());
    CHECK(w.windowTitle() == u"Stacked UI");
    CHECK(w.computeCount() == 1);
    // A widget for every item.
    std::function<void(const ui::Item&)> each = [&](const ui::Item& it) {
        CHECK(w.widgetOf(QString::fromStdString(it.id)) != nullptr);
        for (const ui::Item& c : it.items) each(c);
    };
    each(w.layout().root);
    const QString slider = idOf(full, "slider"), value = idOf(full, "value"), view = idOf(full, "view3d"), text = idOf(full, "text");
    const QString toggle = idOf(full, "toggle"), size = idOf(full, "dropdown", i.size), kind = idOf(full, "dropdown", i.label);
    const QString colour = idOf(full, "colour"), file = idOf(full, "file"), pick = idOf(full, "pick"), group = idOf(full, "group");
    const QString number = idOf(full, "number"), chart = idOf(full, "chart"), table = idOf(full, "table");
    // The controls show the graph's values; the read-outs its results.
    CHECK(w.shownValue(slider) == u"5" && w.shownValue(size) == u"Small" && w.shownValue(toggle) == u"No");
    CHECK(w.shownValue(colour) == u"#2080e0" && w.shownValue(pick) == u"Nothing picked" && w.shownValue(number) == u"6");
    CHECK(w.shownOutput(value) == u"10");
    CHECK(w.shownOutput(chart) == u"6 numbers" && w.shownOutput(table) == u"6 rows");
    CHECK(w.viewImage(view).isNull());  // nothing picked yet: nothing to draw
    // The tabs and the folded group.
    auto* tabWidget = w.widgetOf(idOf(full, "tabs")) ? qobject_cast<QTabWidget*>(w.widgetOf(idOf(full, "tabs"))) : nullptr;
    CHECK(tabWidget && tabWidget->count() == 2 && tabWidget->tabText(1) == u"Look");
    CHECK(w.showTab(QString::fromStdString(full.root.items[0].items[0].items[0].items[1].id)));  // columns > column > tabs > Look
    CHECK(tabWidget && tabWidget->currentIndex() == 1);
    QWidget* box2 = w.widgetOf(group) ? w.widgetOf(group)->findChild<QWidget*>(QStringLiteral("uiGroupBox")) : nullptr;
    CHECK(box2 && box2->isHidden());
    CHECK(w.foldGroup(group, false) && box2 && !box2->isHidden());

    // Pick in model: Use Selected takes the selected box; the 3-D view draws it.
    auto* use = w.widgetOf(pick)->findChild<QPushButton*>(QStringLiteral("uiUseSelected"));
    CHECK(use != nullptr);
    if (use) use->click();
    CHECK(w.shownValue(pick) == u"1 object");
    CHECK(w.shownOutput(view) == u"1 object");
    const QImage first = w.viewImage(view);
    CHECK(!first.isNull() && first.width() == 160);
    // The slider dragged to its end: Height 20, Double 40; the box moved, so the picture changed.
    const int before = w.computeCount();
    auto* s = w.widgetOf(slider)->findChild<QSlider*>(QStringLiteral("uiSlider"));
    CHECK(s != nullptr);
    if (s) s->setValue(1000);
    CHECK(w.computeCount() > before);
    CHECK(w.shownOutput(value) == u"40" && w.shownValue(slider) == u"20");
    // The number box typed.
    CHECK(w.setValue(slider, QStringLiteral("8")) && w.shownOutput(value) == u"16");
    QString why;
    CHECK(!w.setValue(slider, QStringLiteral("high"), &why) && why.contains(u"number"));
    auto* nbox = w.widgetOf(number)->findChild<QDoubleSpinBox*>(QStringLiteral("uiValue"));
    if (nbox) nbox->setValue(9);
    CHECK(w.shownOutput(chart) == u"9 numbers" && w.shownOutput(table) == u"9 rows");
    // The toggle clicked, a choice picked: the graph follows.
    auto* t = w.widgetOf(toggle)->findChild<QCheckBox*>(QStringLiteral("uiToggle"));
    if (t) t->click();
    CHECK(w.shownValue(toggle) == u"Yes" && ui::controlValue(w.graph(), *ui::find(w.layout(), toggle.toStdString())) == "Yes");
    auto* c = w.widgetOf(size)->findChild<QComboBox*>(QStringLiteral("uiChoice"));
    CHECK(c && c->count() == 2);
    if (c) c->setCurrentText(QStringLiteral("Large"));
    CHECK(ui::controlValue(w.graph(), *ui::find(w.layout(), size.toStdString())) == "Large");
    {
        const auto geo = ui::readOutput(w.graph(), *ui::find(w.layout(), view.toStdString())).geometry;
        ON_BoundingBox b;
        for (const auto& x : geo) b.Union(x->BoundingBox());
        CHECK(geo.size() == 1 && std::abs(b.m_max.x - 30) < 1e-9 && std::abs(b.m_min.z + 8) < 1e-9);
    }
    CHECK(!w.viewImage(view).isNull());  // drawn again (fitted to the view, so a box moved and scaled looks the same)
    auto* kc = w.widgetOf(kind)->findChild<QComboBox*>(QStringLiteral("uiChoice"));
    if (kc) kc->setCurrentText(QStringLiteral("Tall"));
    // The colour and the file chosen through their buttons.
    if (auto* b = w.widgetOf(colour)->findChild<QPushButton*>(QStringLiteral("uiColour"))) b->click();
    if (auto* b = w.widgetOf(file)->findChild<QPushButton*>(QStringLiteral("uiBrowse"))) b->click();
    CHECK(w.shownValue(colour) == u"#ff0000" && w.shownValue(file) == u"/tmp/data 72a.csv");
    CHECK(w.shownOutput(text) == u"tall|/tmp/data 72a.csv|#ff0000|up");
    // The file typed in its box.
    if (auto* e = w.widgetOf(file)->findChild<QLineEdit*>(QStringLiteral("uiFile"))) {
        e->setText(QStringLiteral("/tmp/b.csv"));
        Q_EMIT e->editingFinished();
    }
    CHECK(w.shownOutput(text).contains(u"/tmp/b.csv"));
    // The button held down, then let go; click() does both.
    auto* press = w.widgetOf(idOf(full, "button", i.go))->findChild<QPushButton*>(QStringLiteral("uiButton"));
    CHECK(press != nullptr);
    if (press) {
        Q_EMIT press->pressed();
        CHECK(w.shownOutput(text).endsWith(u"|down"));
        Q_EMIT press->released();
        CHECK(w.shownOutput(text).endsWith(u"|up"));
    }
    CHECK(w.click(idOf(full, "button", i.go)) && w.shownOutput(text).endsWith(u"|up"));
    // Add to model: the window's results handed to the model once; Compute computes again.
    QString bakeId, computeId;
    std::function<void(const ui::Item&)> buttons = [&](const ui::Item& it) {
        if (it.type == "button" && it.action == "bake") bakeId = QString::fromStdString(it.id);
        if (it.type == "button" && it.action == "compute") computeId = QString::fromStdString(it.id);
        for (const ui::Item& x : it.items) buttons(x);
    };
    buttons(w.layout().root);
    if (auto* b = w.widgetOf(bakeId)->findChild<QPushButton*>(QStringLiteral("uiButton"))) b->click();
    CHECK(bakes == 1 && std::find(baked.begin(), baked.end(), i.move) != baked.end());
    const int n0 = w.computeCount();
    CHECK(w.click(computeId) && w.computeCount() == n0 + 1);
    CHECK(edited.empty());  // using the window never edits its layout

    // ---- the layout editor
    w.setEditing(true);
    CHECK(w.editing());
    QTreeWidget* tree = w.editorTree();
    int items = 0;
    std::function<void(const ui::Item&)> count = [&](const ui::Item& it) {
        ++items;
        for (const ui::Item& x : it.items) count(x);
    };
    count(w.layout().root);
    CHECK(treeRows(tree) == items);
    // Remove the chart.
    selectRow(tree, chart);
    w.findChild<QPushButton*>(QStringLiteral("uiRemove"))->click();
    CHECK(!ui::find(w.layout(), chart.toStdString()) && w.widgetOf(chart) == nullptr && treeRows(tree) == items - 1);
    CHECK(!edited.empty());
    {
        dnn::Graph back;
        CHECK(dnn::readGraph(edited, back));
        const auto l = ui::layoutOf(back);
        CHECK(l && !ui::find(*l, chart.toStdString()) && ui::find(*l, table.toStdString()));
    }
    // Move the text up (before the value).
    selectRow(tree, text);
    w.findChild<QPushButton*>(QStringLiteral("uiUp"))->click();
    {
        const ui::Item* p = ui::parentOf(const_cast<ui::Layout&>(w.layout()), text.toStdString());
        CHECK(p && p->items.size() >= 3 && p->items[1].id == text.toStdString() && p->items[2].id == value.toStdString());
    }
    // A label and a range given to the slider.
    selectRow(tree, slider);
    w.findChild<QLineEdit*>(QStringLiteral("uiItemLabel"))->setText(QStringLiteral("Lift"));
    w.findChild<QPlainTextEdit*>(QStringLiteral("uiItemFields"))->setPlainText(QStringLiteral("{\"node\": %1, \"min\": 2, \"max\": 12}").arg(i.height));
    w.findChild<QPushButton*>(QStringLiteral("uiApply"))->click();
    const ui::Item* sl = ui::find(w.layout(), slider.toStdString());
    CHECK(sl && sl->label == "Lift" && sl->min == 2 && sl->max == 12);
    CHECK(ui::rangeOf(w.graph(), *sl).second == 12);
    // A result added from the menu (into the selected container: the slider's tab, after the slider).
    auto* addResult = w.findChild<QPushButton*>(QStringLiteral("uiAddResult"));
    QMenu* m = addResult ? addResult->menu() : nullptr;
    CHECK(m != nullptr);
    if (m) {
        Q_EMIT m->aboutToShow();
        QAction* chartOfFib = nullptr;
        for (QAction* a : m->actions())
            if (a->text().contains(u"Chart") && a->text().contains(u"Fibonacci")) chartOfFib = a;
        CHECK(chartOfFib != nullptr);
        if (chartOfFib) chartOfFib->trigger();
        CHECK(!idOf(w.layout(), "chart").isEmpty());
        const ui::Item* p = ui::parentOf(const_cast<ui::Layout&>(w.layout()), idOf(w.layout(), "chart").toStdString());
        CHECK(p && p->type == "tab");
    }
    // Auto Layout: the graph's own inputs and results again.
    w.findChild<QPushButton*>(QStringLiteral("uiAuto"))->click();
    CHECK(!idOf(w.layout(), "view3d").isEmpty() && !idOf(w.layout(), "pick").isEmpty() && w.layoutStored());
    w.setEditing(false);
    CHECK(!w.editing());

    // ---- a graph without a window: the automatic one, not stored until edited
    {
        Ids j;
        dnn::Graph plain = testGraph(j);
        NodeUiWindow a(plain, h);
        CHECK(!a.layoutStored() && !idOf(a.layout(), "slider", j.height).isEmpty());
    }

    // ---- as a tool's panel: Add to model runs the tool's command line on the picked object
    {
        Ids j;
        dnn::Graph tg = testGraph(j);
        dn::nodetools::MakeRequest r;
        r.graph = dnn::writeGraph(tg);
        r.command = "PanelTool72a";
        r.inputs = {j.pick, j.height, j.size};
        const auto tool = dn::nodetools::makeTool(r);
        CHECK(tool.has_value());
        NodeUiWindow::Hooks th = h;
        th.runTool = [&](const QString& line, const std::vector<std::string>& objects) {
            ranLine = line;
            ranOn = objects;
        };
        NodeUiWindow p(tg, th);
        if (tool) p.setTool(*tool);
        CHECK(p.tool() != nullptr);
        CHECK(p.setValue(idOf(p.layout(), "slider", j.height), QStringLiteral("3")));
        CHECK(p.setValue(idOf(p.layout(), "dropdown", j.size), QStringLiteral("Large")));
        CHECK(p.useSelected(idOf(p.layout(), "pick", j.pick)));
        QString bake;
        std::function<void(const ui::Item&)> findBake = [&](const ui::Item& it) {
            if (it.type == "button" && it.action == "bake") bake = QString::fromStdString(it.id);
            for (const ui::Item& x : it.items) findBake(x);
        };
        findBake(p.layout().root);
        CHECK(!bake.isEmpty() && p.click(bake));
        CHECK(ranLine == u"PanelTool72a Height=3 Size=Large");
        CHECK(ranOn.size() == 1 && ranOn[0] == dnn::uuidsOf(doc, {box})[0]);
        if (const char* dir = std::getenv("DNURBS_72A_SHOTS"); dir && *dir) {  // pictures for the card (not committed)
            p.resize(760, 460);
            p.grab().save(QString::fromLocal8Bit(dir) + QStringLiteral("/panel72a_tool.png"));
            w.resize(820, 520);
            w.grab().save(QString::fromLocal8Bit(dir) + QStringLiteral("/panel72a_window.png"));
        }
    }

    // ---- card 77J: computing on a thread of its own with Stop; changes written back; curves in the 3-D view.
    {
        register77jKinds();
        dnn::Graph sg;
        const dnn::NodeId num = sg.add("slider", 0, 0);
        sg.setValue(num, "Min", {dnn::Value::number(0)});
        sg.setValue(num, "Max", {dnn::Value::number(20)});
        sg.setValue(num, "Value", {dnn::Value::number(4)});
        const dnn::NodeId curve = sg.add("test77j.curve", 300, 0);
        sg.connect(num, "Value", curve, "Length");
        ui::Layout sl;
        sl.title = "77J";
        sl.root.type = "column";
        ui::Item v3 = item("view3d");
        v3.nodes = {curve};
        v3.height = 120;
        sl.root.items = {item("slider", num), v3};
        ui::normalise(sl);
        ui::setLayout(sg, &sl);
        std::vector<dnn::NodeId> written;
        NodeUiWindow::Hooks wh = h;
        wh.valueEdited = [&](const dnn::Node& n) { written.push_back(n.id); };
        NodeUiWindow cw(sg, wh);
        // The 3-D view draws the curve (it used to draw only what meshes).
        const QImage pic = cw.viewImage(idOf(sl, "view3d"));
        CHECK(!pic.isNull());
        int ink = 0;
        for (int y = 0; y < pic.height(); ++y)
            for (int x = 0; x < pic.width(); ++x) ink += qAlpha(pic.pixel(x, y)) > 0;
        CHECK(ink > 40);
        // A control changed: the hook hands the node back (the editor's graph takes it).
        CHECK(cw.setValue(idOf(sl, "slider"), QStringLiteral("9")));
        CHECK(written.size() == 1 && written[0] == num);
        // A slow node: the window keeps handling events while it computes, and Stop ends it early.
        const dnn::NodeId slow = cw.graph().add("test77j.slow", 0, 200);
        cw.graph().connect(num, "Value", slow, "X");
        int ticks = 0;
        QTimer tick;
        QObject::connect(&tick, &QTimer::timeout, [&] { ++ticks; });
        tick.start(10);
        QTimer::singleShot(300, [&] { cw.stop(); });
        QElapsedTimer took;
        took.start();
        cw.compute();
        tick.stop();
        std::printf("  77j window: stopped after %lld ms, %d timer ticks meanwhile\n", (long long)took.elapsed(), ticks);
        CHECK(cw.lastStopped());
        CHECK(took.elapsed() < 3000);
        CHECK(ticks >= 5);
        CHECK(!cw.computing());
        // Computed again without Stop: it finishes.
        cw.graph().remove(slow);
        cw.compute();
        CHECK(!cw.lastStopped());
    }
}
