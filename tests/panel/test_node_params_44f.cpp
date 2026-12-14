// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44F (docs/commands/nodes.md, 我的节点的参数面板): the Save as My Node dialog's parameter table (tick, name, label, group,
// description, range, default, order), the side panel's parameter panel of a saved node (groups, slider + field, the value
// written, Reset), a graph saved with an earlier version opened as it was and updated from its panel, template display
// (the menu's switch, the footer, not baked) and reroute points that keep their wire when deleted.
#include <QApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QToolButton>

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "NodeSubnetUi.h"
#include "core/Document.h"
#include "core/nodes/Bake.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/Subnet.h"

using namespace dn::nodes;

namespace {
int* g_checks44f = nullptr;
int* g_failed44f = nullptr;
void check44f(bool ok, const char* what, int line)
{
    ++*g_checks44f;
    if (!ok) {
        ++*g_failed44f;
        std::printf("  FAIL test_node_params_44f.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check44f((x), #x, __LINE__)

void settle44f(NodeEditorWindow& ed)
{
    QElapsedTimer t;
    t.start();
    while ((ed.computing() || t.elapsed() < 30) && t.elapsed() < 600000) QApplication::processEvents(QEventLoop::AllEvents, 10);  // card 56A: to the end of the computing (10 min: stuck)
    QApplication::processEvents();
}

double out44f(const Graph& g, NodeId id)
{
    const NodeState* s = g.state(id);
    if (!s || s->outputs.empty() || s->outputs[0].empty()) return NAN;
    const auto c = convert(s->outputs[0][0], Type::Number);
    return c && c->asNumber() ? *c->asNumber() : NAN;
}

int rowOf(QTableWidget* t, const char* port)
{
    for (int r = 0; r < t->rowCount(); ++r)
        if (t->item(r, 0)->data(Qt::UserRole + 2).toString() == QLatin1String(port)) return r;
    return -1;
}

void shot(QWidget* w, const char* name)
{
    const QByteArray dir = qgetenv("DNURBS_SHOT_DIR");
    if (dir.isEmpty()) return;
    w->grab().save(QDir(QString::fromUtf8(dir)).filePath(QString::fromLatin1(name)));
}
}  // namespace

void nodeParams44fChecks(int& checks, int& failed)
{
    g_checks44f = &checks;
    g_failed44f = &failed;
    QTemporaryDir settings;
    const QByteArray before = qgetenv("DNURBS_SETTINGS_DIR");
    qputenv("DNURBS_SETTINGS_DIR", settings.path().toUtf8());
    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [](const std::string&) {};
    h.previewChanged = [] {};
    QStringList said;
    h.say = [&](const QString& s) { said << s; };
    auto ed = std::make_unique<NodeEditorWindow>(h);
    ed->resize(1280, 780);
    ed->show();
    QApplication::processEvents();
    Graph& g = ed->graph();

    // slider Size (1..10, 3) -> x*2 -> Addition (B 1) -> after "x"; the first three made a subnet.
    const QPointF p0(0, 0), p1(240, 0), p2(480, 0), p3(760, 0);
    const NodeId slider = ed->addNode("slider", &p0);
    const NodeId expr = ed->addNode("expression", &p1);
    const NodeId add = ed->addNode("math.add", &p2);
    const NodeId after = ed->addNode("expression", &p3);
    ed->edit(QStringLiteral("Setup"), [&] {
        g.setValue(slider, "Min", {Value::number(1)});
        g.setValue(slider, "Max", {Value::number(10)});
        g.setValue(slider, "Value", {Value::number(3)});
        g.setProp(slider, "name", "Size");
        g.setValue(expr, "Expression", {Value::text("x*2")});
        g.setValue(add, "B", {Value::number(1)});
        g.setValue(after, "Expression", {Value::text("x")});
        g.connect(slider, "Value", expr, "x");
        g.connect(expr, "Result", add, "A");
        g.connect(add, "Result", after, "x");
    });
    const NodeId sub = ed->makeSubnet({slider, expr, add}, QStringLiteral("Scaled Panel"));
    settle44f(*ed);
    CHECK(sub && out44f(g, after) == 7);

    // ---- the dialog's table: candidates, ticks, names, groups, ranges, order.
    Graph inner;
    CHECK(innerGraphOf(g, sub, inner));
    QTableWidget* t = assetParamTable(inner, {}, ed.get());
    CHECK(t->rowCount() >= 2);
    const int rs = rowOf(t, "Value"), rb = rowOf(t, "B");
    CHECK(rs == 0 && rb > 0);
    bool noneTicked = true;
    for (int r = 0; r < t->rowCount(); ++r) noneTicked = noneTicked && t->item(r, 0)->checkState() == Qt::Unchecked;
    CHECK(noneTicked);
    CHECK(t->item(rs, 5)->text() == u"1" && t->item(rs, 6)->text() == u"10" && t->item(rs, 7)->text() == u"3");
    t->item(rs, 0)->setCheckState(Qt::Checked);
    t->item(rs, 3)->setText(QStringLiteral("Shape"));
    t->item(rs, 4)->setText(QStringLiteral("How big, before the offset"));
    t->item(rb, 0)->setCheckState(Qt::Checked);
    t->item(rb, 1)->setText(QStringLiteral("Offset"));
    t->item(rb, 2)->setText(QStringLiteral("Offset (mm)"));
    t->item(rb, 3)->setText(QStringLiteral("Placement"));
    t->item(rb, 4)->setText(QStringLiteral("Added at the end"));
    t->item(rb, 5)->setText(QStringLiteral("-5"));
    t->item(rb, 6)->setText(QStringLiteral("5"));
    t->setCurrentCell(rb, 1);
    for (int i = rb; i > 0; --i) moveAssetParamRow(t, -1);  // Offset to the top
    std::vector<AssetParam> params = assetParamsFromTable(t);
    CHECK(params.size() == 2 && params[0].name == "Offset" && params[0].port == "B" && params[0].ranged && params[0].min == -5);
    CHECK(params.size() == 2 && params[1].port == "Value" && params[1].group == "Shape" && params[1].name == "Size");
    shot(t, "panel_param_table.png");
    delete t;

    // ---- saved with them: the side panel shows a parameter panel.
    NodeEditorWindow::AssetInfo info;
    info.name = QStringLiteral("Scaled Panel");
    info.description = QStringLiteral("scales and offsets");
    info.params = params;
    info.paramsGiven = true;
    QString error;
    const QString key = ed->saveAsAsset(sub, info, true, &error);
    CHECK(key == u"user:My Nodes/Scaled_Panel");
    settle44f(*ed);
    CHECK(out44f(g, after) == 7);
    const NodeKind* k = g.kindOf(sub);
    CHECK(k && k->inputs.size() == 2 && k->inputs[0].name == "Offset" && k->inputs[1].name == "Size");
    ed->selectNodes({sub});
    QApplication::processEvents();
    auto* offset = ed->findChild<QDoubleSpinBox*>(QStringLiteral("param:Offset"));
    auto* sizeSpin = ed->findChild<QDoubleSpinBox*>(QStringLiteral("param:Size"));
    auto* sizeSlider = ed->findChild<QSlider*>(QStringLiteral("param:Size:slider"));
    CHECK(offset && sizeSpin && sizeSlider);
    CHECK(offset && offset->minimum() == -5 && offset->maximum() == 5 && offset->value() == 1);
    CHECK(sizeSpin && sizeSpin->minimum() == 1 && sizeSpin->maximum() == 10 && sizeSpin->value() == 3);
    CHECK(ed->findChild<QLabel*>(QStringLiteral("paramGroup:Shape")) && ed->findChild<QLabel*>(QStringLiteral("paramGroup:Placement")));
    bool described = false, labelled = false;
    for (QLabel* l : ed->findChildren<QLabel*>()) {
        described = described || l->text() == u"Added at the end";
        labelled = labelled || l->text() == u"Offset (mm)";
    }
    CHECK(described && labelled);
    // The ports were not listed again as plain inputs.
    CHECK(!ed->findChild<QLineEdit*>(QStringLiteral("Offset")) && !ed->findChild<QLineEdit*>(QStringLiteral("Size")));
    shot(ed.get(), "window_param_panel.png");
    if (offset) offset->setValue(4);
    settle44f(*ed);
    CHECK(out44f(g, after) == 10);  // 3*2 + 4
    // Reset: back to the default (1).
    ed->selectNodes({sub});
    QApplication::processEvents();
    if (auto* reset = ed->findChild<QToolButton*>(QStringLiteral("param:Offset:reset"))) reset->click();
    settle44f(*ed);
    CHECK(out44f(g, after) == 7);
    // The slider moved and let go writes the value.
    ed->selectNodes({sub});
    QApplication::processEvents();
    if (auto* sl = ed->findChild<QSlider*>(QStringLiteral("param:Size:slider"))) {
        sl->setValue(1000);
        emit sl->sliderReleased();
    }
    settle44f(*ed);
    CHECK(out44f(g, after) == 21);  // 10*2 + 1

    // ---- versions: the graph saved now (version 1) opened after version 2 is saved.
    const QString v1File = QDir(settings.path()).filePath(QStringLiteral("v1.dnnodes"));
    CHECK(ed->saveTo(v1File));
    CHECK(ed->unlockAsset(sub));
    CHECK(ed->enterSubnet(sub));
    ed->edit(QStringLiteral("Set Value"), [&] { ed->graph().setValue(expr, "Expression", {Value::text("x*3")}); });
    ed->exitSubnet(1);
    NodeEditorWindow::AssetInfo info2 = info;
    info2.paramsGiven = false;  // the ones it had (it was unlocked from the saved node)
    info2.params.clear();
    CHECK(ed->saveAsAsset(sub, info2, true, &error) == key);
    CHECK(assetVersion(key.toStdString()) == 2 && assetOf(key.toStdString())->params.size() == 2);
    settle44f(*ed);
    said.clear();
    CHECK(ed->loadFrom(v1File, &error));
    settle44f(*ed);
    CHECK(g.node(sub) && g.node(sub)->kind == assetVersionKey(key.toStdString(), 1));
    CHECK(out44f(g, after) == 21);  // as it was: 10*2 + 1
    CHECK(said.join(u'\n').contains(QStringLiteral("earlier version")));
    NodeItem* item = ed->canvas()->item(sub);
    CHECK(item && item->look().footer.contains(QStringLiteral("Version 1 of 2")));
    ed->selectNodes({sub});
    QApplication::processEvents();
    auto* upd = ed->findChild<QPushButton*>(QStringLiteral("assetUpdate"));
    CHECK(upd != nullptr);
    shot(ed.get(), "window_version_offer.png");
    if (upd) upd->click();
    settle44f(*ed);
    CHECK(g.node(sub) && g.node(sub)->kind == key.toStdString());
    CHECK(out44f(g, after) == 31);  // 10*3 + 1, the Size kept
    ed->undo();
    settle44f(*ed);
    CHECK(g.node(sub) && g.node(sub)->kind == assetVersionKey(key.toStdString(), 1));

    // ---- template display: the switch, the footer, not baked.
    const QPointF p4(0, 300);
    const NodeId ref = ed->addNode("number", &p4);
    settle44f(*ed);
    ed->setTemplateDisplay({ref});
    CHECK(g.node(ref)->prop("display.template") == "1");
    QApplication::processEvents();
    NodeItem* refItem = ed->canvas()->item(ref);
    CHECK(refItem && refItem->look().footer.contains(QStringLiteral("Template")));
    const auto baked = bakeNodes(g, {});
    CHECK(std::find(baked.begin(), baked.end(), ref) == baked.end());
    const auto shown = ed->previewedNodes();
    CHECK(std::find(shown.begin(), shown.end(), ref) != shown.end());  // still drawn (as a reference)
    ed->setTemplateDisplay({ref});
    CHECK(g.node(ref)->prop("display.template").empty());

    // ---- reroute points: two on a wire; deleting one keeps the wire.
    const QPointF p5(0, 500), p6(500, 500);
    const NodeId a = ed->addNode("number", &p5);
    const NodeId b = ed->addNode("expression", &p6);
    ed->edit(QStringLiteral("Wire"), [&] {
        g.setValue(a, "Value", {Value::number(6)});
        g.setValue(b, "Expression", {Value::text("x+1")});
        g.connect(a, "Value", b, "x");
    });
    const NodeId d1 = ed->canvas()->addReroute(*g.linkInto(b, "x"), QPointF(200, 560));
    const NodeId d2 = ed->canvas()->addReroute(*g.linkInto(b, "x"), QPointF(350, 600));
    settle44f(*ed);
    CHECK(d1 && d2 && g.linkInto(b, "x")->from == d2 && g.linkInto(d2, "In")->from == d1);
    CHECK(out44f(g, b) == 7);
    shot(ed.get(), "window_reroute_dots.png");
    ed->canvas()->selectNodes({d1});
    ed->canvas()->deleteSelected();
    settle44f(*ed);
    CHECK(!g.node(d1) && g.linkInto(d2, "In") && g.linkInto(d2, "In")->from == a);
    CHECK(out44f(g, b) == 7);
    ed->canvas()->selectNodes({d2});
    ed->canvas()->deleteSelected();
    settle44f(*ed);
    CHECK(g.linkInto(b, "x") && g.linkInto(b, "x")->from == a && out44f(g, b) == 7);
    ed->undo();
    CHECK(g.node(d2) != nullptr);

    ed.reset();
    if (before.isEmpty()) qunsetenv("DNURBS_SETTINGS_DIR");
    else qputenv("DNURBS_SETTINGS_DIR", before);
}
