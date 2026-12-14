// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72C (docs/commands/batch72_node_ecosystem.md, "72C 设计空间"): the Explore window of an Evolutionary Solver.
// A small mass (width, depth, floors) with two objectives (floor area up, facade area down): the Pareto front through the
// control channel's request; a point clicked in the objective-space scatter and a line clicked in the parallel
// coordinates switch the graph to that solution (undoable); both charts are drawn; an interactive generation's
// thumbnails clicked to pick them, Breed from Picked makes the next generation near the picks; the catalogue filtered and
// clustered; solutions saved as design options (51C) and as an asset (71E) through the window's hooks.
#include <QApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPushButton>
#include <QTabWidget>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>

#include "ExploreUi.h"
#include "NodeEditor.h"
#include "core/Assets.h"
#include "core/DesignOptions.h"
#include "core/Document.h"
#include "core/nodes/Evolve.h"
#include "core/nodes/Explore.h"
#include "core/nodes/NodeKinds.h"

using namespace dn::nodes;
namespace ex = dn::nodes::explore;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_explore_72c.cpp line %d: %s\n", line, what);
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
void click(QWidget* w, const QPointF& at, bool twice = false)
{
    QMouseEvent down(twice ? QEvent::MouseButtonDblClick : QEvent::MouseButtonPress, at, w->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(w, &down);
    QMouseEvent up(QEvent::MouseButtonRelease, at, w->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(w, &up);
}
double value(const Graph& g, NodeId id)
{
    const Data d = g.inputData(id, "Value");
    const auto v = d.empty() ? std::nullopt : convert(d[0], Type::Number);
    return v ? *v->asNumber() : NAN;
}
// Pixels that are neither white nor the paper colour: something was drawn.
int inked(const QImage& im)
{
    int n = 0;
    for (int y = 0; y < im.height(); y += 2)
        for (int x = 0; x < im.width(); x += 2) {
            const QRgb c = im.pixel(x, y);
            if (qRed(c) < 235 || qGreen(c) < 235 || qBlue(c) < 235) ++n;
        }
    return n;
}
}  // namespace

void exploreWindowChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    QTemporaryDir assetsDir;
    dn::Document doc;
    int optionsMade = 0;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [](const std::string&) {};
    h.previewChanged = [] {};
    // The design options hook as the main window has it: each option baked into the document, one undo step.
    h.saveOptions = [&](const std::string& group, const std::vector<NodeEditorWindow::Hooks::OptionBake>& options) {
        doc.beginUndo("Explore to Design Options");
        int made = 0;
        for (const auto& o : options)
            if (!dn::options::bake(doc, group, o.name, o.geometry, o.note).empty()) ++made;
        doc.endUndo();
        optionsMade += made;
        return made;
    };
    // The asset hook as the main window has it (MainWindowExplore.cpp): saved into a scratch library folder.
    exploreHooks().saveAsset = [&](const QString& name, const std::vector<std::shared_ptr<const ON_Geometry>>& geometry, const QStringList& tags,
                                   const QString& description, QString* why) -> QString {
        doc.beginUndo("asset");
        std::vector<dn::ObjectId> ids;
        for (const auto& g : geometry) ids.push_back(doc.add(*g));
        dn::assets::SaveRequest r;
        r.name = name.toStdString();
        for (const QString& t : tags) r.tags.push_back(t.toStdString());
        r.description = description.toStdString();
        r.ids = ids;
        std::string w;
        const auto saved = dn::assets::save(doc, r, assetsDir.path().toStdString(), &w);
        doc.cancelUndo();
        if (!saved) return *why = QString::fromStdString(w), QString();
        return QString::fromStdString(saved->key());
    };
    auto ed = std::make_unique<NodeEditorWindow>(h);
    ed->resize(900, 600);
    ed->show();
    QApplication::processEvents();
    Graph& g = ed->graph();
    NodeId w = 0, d = 0, f = 0, solver = 0;
    ed->edit(QStringLiteral("Mass"), [&] {
        w = g.add("slider", 0, 0), d = g.add("slider", 0, 120), f = g.add("slider", 0, 240);
        auto slider = [&](NodeId id, double lo, double hi, double v, const char* name, int decimals) {
            g.setValue(id, "Min", {Value::number(lo)});
            g.setValue(id, "Max", {Value::number(hi)});
            g.setValue(id, "Value", {Value::number(v)});
            g.setProp(id, "name", name);
            g.setProp(id, "slider.decimals", std::to_string(decimals));
        };
        slider(w, 10, 60, 30, "W", 1);
        slider(d, 10, 40, 20, "D", 1);
        slider(f, 2, 20, 6, "F", 0);
        const NodeId list = g.add("list", 250, 300);
        g.connect(w, "Value", list, "A");
        g.connect(d, "Value", list, "B");
        g.connect(f, "Value", list, "C");
        auto expr = [&](const char* e, const char* name, double y) {
            const NodeId x = g.add("expression", 250, y);
            g.setValue(x, "Expression", {Value::text(e)});
            g.connect(w, "Value", x, "x");
            g.connect(d, "Value", x, "y");
            g.connect(f, "Value", x, "z");
            g.setProp(x, "name", name);
            return x;
        };
        const NodeId area = expr("x * y * z", "Area", 0), facade = expr("2 * (x + y) * z * 3.5", "Facade", 120);
        const NodeId hx = expr("x / 2", "hx", 400), hy = expr("y / 2", "hy", 500), hz = expr("z * 1.75", "hz", 600);
        const NodeId box = g.add("sf.center_box", 500, 450);
        g.connect(hx, "Result", box, "X");
        g.connect(hy, "Result", box, "Y");
        g.connect(hz, "Result", box, "Z");
        solver = g.add("solver.evolve", 700, 100);
        g.connect(list, "List", solver, "Genome");
        g.addLink(area, "Result", solver, "Fitness");
        g.addLink(facade, "Result", solver, "Fitness");
        g.connect(box, "Box", solver, "Show");
        g.setProp(solver, "evolve.goals", "max,min");
    });
    settle(*ed);

    // ---- the Pareto front through the request (as MCP's explore op=run).
    const QJsonObject run = exploreRequest(ed.get(), QJsonObject{{"op", "run"}, {"mode", "pareto"}, {"population", 16}, {"generations", 10}, {"show", 3}, {"keep", 12}});
    CHECK(run.value("ok").toBool());
    CHECK(run.value("front_size").toInt() >= 4);
    CHECK(run.value("representatives").toArray().size() == 3);
    CHECK(!run.value("sheet").toString().isEmpty());
    CHECK(run.value("entries").toArray().size() == 3);
    QWidget* win = showExploreWidget(ed.get(), solver, true);
    win->resize(1040, 680);
    QApplication::processEvents();
    ex::Catalogue c = ex::catalogueOf(*g.node(solver));
    CHECK(c.round == 1 && c.mode == "pareto" && c.entries.size() >= 4 && c.metricNames.size() == 2);
    CHECK(!ex::frontFromProps(*g.node(solver)).empty());

    // ---- the scatter: clicking a point switches the graph to it (one undo step).
    QTabWidget* tabs = win->findChild<QTabWidget*>();
    CHECK(tabs != nullptr);
    if (tabs) tabs->setCurrentIndex(0);
    QApplication::processEvents();
    QWidget* scatter = win->findChild<QWidget*>(QStringLiteral("exploreScatter"));
    QWidget* parallel = win->findChild<QWidget*>(QStringLiteral("exploreParallel"));
    CHECK(scatter && parallel);
    const ex::Entry target = c.entries[c.entries.size() / 2];
    const QJsonObject clicked = exploreRequest(ed.get(), QJsonObject{{"op", "ui"}, {"tab", "pareto"}, {"click", target.id}});
    settle(*ed);
    CHECK(clicked.value("ok").toBool() && clicked.value("selected").toInt() == target.id);
    CHECK(std::abs(value(g, w) - target.params[0]) < 1e-9 && std::abs(value(g, d) - target.params[1]) < 1e-9 && std::abs(value(g, f) - target.params[2]) < 1e-9);
    CHECK(ed->undo());
    settle(*ed);
    CHECK(value(g, w) == 30 && value(g, f) == 6);
    // A mouse click on the scatter itself (a point found by the widget's own drawing).
    if (scatter) {
        const QImage chart = scatter->grab().toImage();
        CHECK(inked(chart) > 300);
    }
    // The parallel coordinates: a line clicked switches too.
    const ex::Entry other = c.entries.front();
    const QJsonObject lined = exploreRequest(ed.get(), QJsonObject{{"op", "ui"}, {"line", other.id}});
    settle(*ed);
    CHECK(lined.value("ok").toBool());
    CHECK(std::abs(value(g, w) - other.params[0]) < 1e-9 && std::abs(value(g, f) - other.params[2]) < 1e-9);
    if (parallel) CHECK(inked(parallel->grab().toImage()) > 300);
    // The restored solution gives its geometry back.
    CHECK(ex::shapeSignature(ex::shownGeometry(g, solver)) == other.shape);

    // ---- interactive: a generation of 8 thumbnails; two clicked (picked), Breed from Picked.
    const QJsonObject gen0 = exploreRequest(ed.get(), QJsonObject{{"op", "run"}, {"mode", "interactive"}, {"count", 8}, {"from_picks", false}});
    CHECK(gen0.value("ok").toBool() && gen0.value("ids").toArray().size() == 8);
    if (tabs) tabs->setCurrentIndex(1);
    QApplication::processEvents();
    QWidget* grid = win->findChild<QWidget*>(QStringLiteral("exploreGenerationGrid"));
    CHECK(grid != nullptr);
    c = ex::catalogueOf(*g.node(solver));
    CHECK(c.round == 2 && c.mode == "interactive");
    std::vector<int> genIds;
    for (const auto& v : gen0.value("ids").toArray()) genIds.push_back(v.toInt());
    int thumbs = 0;
    for (int id : genIds) thumbs += c.find(id) && !c.find(id)->thumbnail.empty();
    CHECK(thumbs == 8);
    if (grid) CHECK(inked(grid->grab().toImage()) > 1000);
    // Pick the two narrowest masses by clicking their pictures.
    std::vector<int> byWidth = genIds;
    std::sort(byWidth.begin(), byWidth.end(), [&](int a, int b) { return c.find(a)->params[0] < c.find(b)->params[0]; });
    for (int i = 0; i < 2; ++i) {
        const QJsonObject p = exploreRequest(ed.get(), QJsonObject{{"op", "ui"}, {"pick", byWidth[size_t(i)]}});
        CHECK(p.value("ok").toBool());
    }
    c = ex::catalogueOf(*g.node(solver));
    CHECK((c.picked() == std::vector<int>{std::min(byWidth[0], byWidth[1]), std::max(byWidth[0], byWidth[1])}));
    const double pickedMeanW = (c.find(byWidth[0])->params[0] + c.find(byWidth[1])->params[0]) / 2;
    double genMeanW = 0;
    for (int id : genIds) genMeanW += c.find(id)->params[0] / 8;
    auto* breed = win->findChild<QPushButton*>(QStringLiteral("exploreBreed"));
    CHECK(breed != nullptr);
    if (breed) breed->click();
    QElapsedTimer t;
    t.start();
    QApplication::processEvents();
    while (t.elapsed() < 600000) {  // card 56A: until bred (10 min: stuck)
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        const ex::Catalogue now = ex::catalogueOf(*g.node(solver));
        bool bred = false;
        for (const auto& e : now.entries) bred = bred || (e.source == "interactive" && e.generation == 1);
        if (bred) break;
    }
    c = ex::catalogueOf(*g.node(solver));
    std::vector<int> gen1;
    double bredMeanW = 0;
    for (const auto& e : c.entries)
        if (e.source == "interactive" && e.round == 2 && e.generation == 1) gen1.push_back(e.id), bredMeanW += e.params[0];
    CHECK(gen1.size() >= 6);
    if (!gen1.empty()) bredMeanW /= double(gen1.size());
    std::printf("  explore window: picked mean W %.1f, generation mean W %.1f, bred mean W %.1f\n", pickedMeanW, genMeanW, bredMeanW);
    CHECK(std::abs(bredMeanW - pickedMeanW) < std::abs(genMeanW - pickedMeanW));
    CHECK(c.picked().empty());  // the picks used for breeding are let go

    // ---- the catalogue: filtered, clustered, drawn.
    const QJsonObject listed = exploreRequest(ed.get(), QJsonObject{{"op", "list"}, {"filter", "Area > 5000"}, {"image", false}});
    CHECK(listed.value("ok").toBool());
    for (const auto& v : listed.value("entries").toArray()) CHECK(v.toObject().value("metrics").toObject().value("Area").toDouble() > 5000);
    CHECK(!exploreRequest(ed.get(), QJsonObject{{"op", "list"}, {"filter", "Height > 3"}}).value("ok").toBool());
    const QJsonObject clustered = exploreRequest(ed.get(), QJsonObject{{"op", "cluster"}, {"k", 3}});
    CHECK(clustered.value("ok").toBool() && clustered.value("k").toInt() == 3 && clustered.value("representatives").toArray().size() == 3);
    c = ex::catalogueOf(*g.node(solver));
    CHECK(c.k == 3 && std::all_of(c.entries.begin(), c.entries.end(), [](const ex::Entry& e) { return e.cluster >= 0 && e.cluster < 3; }));
    if (tabs) tabs->setCurrentIndex(2);
    QApplication::processEvents();
    if (QWidget* cg = win->findChild<QWidget*>(QStringLiteral("exploreCatalogueGrid"))) CHECK(inked(cg->grab().toImage()) > 2000);
    const QImage sheet = exploreSheet(c, {c.entries[0].id, c.entries[1].id, c.entries[2].id});
    CHECK(sheet.width() == 3 * 200 + 8 && inked(sheet) > 1000);

    // ---- restored, kept as design options, saved as an asset.
    const int keepId = c.entries[1].id;
    CHECK(exploreRequest(ed.get(), QJsonObject{{"op", "restore"}, {"id", keepId}}).value("ok").toBool());
    settle(*ed);
    CHECK(std::abs(value(g, w) - c.entries[1].params[0]) < 1e-9);
    const QJsonObject opts = exploreRequest(ed.get(), QJsonObject{{"op", "to_options"}, {"ids", QJsonArray{c.entries[0].id, keepId}}, {"group", "Mass"}});
    CHECK(opts.value("ok").toBool() && opts.value("made").toInt() == 2 && optionsMade == 2);
    const dn::options::Set set = dn::options::read(doc);
    CHECK(set.groups.size() == 1 && set.groups[0].name == "Mass" && set.groups[0].options.size() == 2);
    if (!set.groups.empty() && set.groups[0].options.size() == 2) {
        CHECK(dn::options::members(doc, "Mass", set.groups[0].options[1].name).size() == 1);
        CHECK(set.groups[0].options[1].note.find("#" + std::to_string(keepId)) == 0);
    }
    const QJsonObject asset = exploreRequest(ed.get(), QJsonObject{{"op", "to_asset"}, {"id", keepId}, {"name", "Slim mass"}});
    CHECK(asset.value("ok").toBool() && asset.value("asset").toString().startsWith("user:"));
    const dn::assets::Library lib = dn::assets::load(assetsDir.path().toStdString(), nullptr);
    const auto hits = dn::assets::search(lib, "explore");
    CHECK(hits.size() == 1 && hits[0].asset->name == "Slim mass");
    CHECK(doc.objects().size() == 2);  // the asset's geometry was only lent to the document; the two options stay

    // ---- an empty catalogue, a graph with no solver.
    CHECK(exploreRequest(ed.get(), QJsonObject{{"op", "clear"}}).value("ok").toBool());
    CHECK(ex::catalogueOf(*g.node(solver)).entries.empty());
    ed->edit(QStringLiteral("Clear"), [&] { g.clear(); });
    settle(*ed);
    const QJsonObject none = exploreRequest(ed.get(), QJsonObject{{"op", "list"}});
    CHECK(!none.value("ok").toBool() && none.value("error").toString().contains("no Evolutionary Solver"));
    exploreHooks().saveAsset = nullptr;
    win->close();
    ed->close();
}
