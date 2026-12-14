// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44E (docs/commands/nodes_wedge.md): the Wedge window. A graph of a block (height and width as parameters, its
// floor area and a pass list as metrics): the window lists them, estimates, runs every combination in the background
// (progress, results arriving), shows a thumbnail a variant (taller blocks look taller), highlights the best of each
// metric, sorts by a metric, applies a variant as one undo step, reads the cache the second time, stops a slow run,
// exports the sheet (PNG, SVG, PDF) and the CSV, clears its cache, and answers MCP's requests (define, state, run,
// results, apply best, export).
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHeaderView>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QTableWidget>
#include <QTemporaryDir>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

#include "NodeEditor.h"
#include "NodeWedgeWindow.h"
#include "core/Document.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/Wedge.h"

using namespace dn::nodes;
namespace wg = dn::nodes::wedge;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_node_wedge_44e.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

std::atomic<int> g_sleepMs{0};

void registerKind()
{
    static const bool done = [] {
        NodeKind k;
        k.key = "test44e.pblock";
        k.name = "Panel Block Test";
        k.category = "Test";
        k.inputs = {Port{"Height", Type::Number, {Value::number(9)}}, Port{"Width", Type::Number, {Value::number(10)}}};
        k.outputs = {Port{"Block", Type::Geometry}, Port{"Area", Type::Number}, Port{"Pass", Type::Boolean}};
        k.run = [](RunArgs& a, std::string&) {
            if (g_sleepMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(g_sleepMs.load()));
            const double h = *a.in[0][0].asNumber(), w = *a.in[1][0].asNumber();
            auto m = std::make_shared<ON_Mesh>();
            const double x[2] = {0, w}, y[2] = {0, 10}, z[2] = {0, h};
            for (int kz = 0; kz < 2; ++kz)
                for (int ky = 0; ky < 2; ++ky)
                    for (int kx = 0; kx < 2; ++kx) m->m_V.Append(ON_3fPoint(float(x[kx]), float(y[ky]), float(z[kz])));
            const int f[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
            for (const auto& q : f) m->SetQuad(m->FaceCount(), q[0], q[1], q[2], q[3]);
            m->ComputeVertexNormals();
            a.out[0].push_back(Value::geometry(m));
            const int floors = int(std::floor(h / 3 + 1e-9));
            a.out[1].push_back(Value::number(w * 10 * floors));
            for (int i = 0; i < floors; ++i) a.out[2].push_back(Value::boolean(i * 3.0 >= 5));
            return true;
        };
        addKindSource([k] { return std::vector<NodeKind>{k}; });
        return true;
    }();
    (void)done;
}

void settle(NodeEditorWindow& ed)
{
    QElapsedTimer t;
    t.start();
    while ((ed.computing() || t.elapsed() < 40) && t.elapsed() < 600000) QApplication::processEvents(QEventLoop::AllEvents, 10);  // card 56A: to the end of the computing (10 min: stuck)
    QApplication::processEvents();
}

bool waitRun(WedgeWindow* w, int ms = 30000)
{
    QElapsedTimer t;
    t.start();
    while (w->running() && t.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 10);
    QApplication::processEvents();
    return !w->running();
}

int column(QTableWidget* t, const QString& name)
{
    for (int c = 0; c < t->columnCount(); ++c)
        if (t->horizontalHeaderItem(c) && t->horizontalHeaderItem(c)->text() == name) return c;
    return -1;
}

}  // namespace

void nodeWedgeChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    registerKind();
    QTemporaryDir cacheDir;
    qputenv("DNURBS_NODE_CACHE_DIR", cacheDir.path().toUtf8());
    wg::clearMemoryCache();

    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [](const std::string&) {};
    h.previewChanged = [] {};
    auto ed = std::make_unique<NodeEditorWindow>(h);
    ed->resize(1000, 700);
    ed->show();
    QApplication::processEvents();
    Graph& g = ed->graph();
    const QPointF p0(0, 0), p1(0, 150), p2(300, 0), p3(600, 0);
    const NodeId H = ed->addNode("slider", &p0), W = ed->addNode("slider", &p1), B = ed->addNode("test44e.pblock", &p2), wedge = ed->addNode("wedge", &p3);
    CHECK(H && W && B && wedge);
    ed->edit(QStringLiteral("Set up"), [&] {
        g.setValue(H, "Max", {Value::number(60)});
        g.setValue(H, "Value", {Value::number(9)});
        g.setProp(H, "name", "Height");
        g.setValue(W, "Max", {Value::number(60)});
        g.setValue(W, "Value", {Value::number(10)});
        g.setProp(W, "name", "Width");
        g.connect(H, "Value", B, "Height");
        g.connect(W, "Value", B, "Width");
        g.connect(H, "Value", wedge, "Parameters");
        g.addLink(W, "Value", wedge, "Parameters");
        g.connect(B, "Area", wedge, "Metrics");
        g.addLink(B, "Pass", wedge, "Metrics");
        g.setProp(wedge, "wedge.values." + std::to_string(H), "9, 18, 30", false);
        g.setProp(wedge, "wedge.values." + std::to_string(W), "10, 20", false);
        g.setProp(wedge, "wedge.metric." + std::to_string(B) + ".Pass", "summary=mean;goal=max;label=Pass rate", false);
    });
    settle(*ed);

    WedgeWindow* w = showWedgeWindow(ed.get(), wedge);
    QApplication::processEvents();
    CHECK(w && w->isVisible());
    CHECK(w->spec().params.size() == 2 && w->spec().metrics.size() == 2);
    CHECK(w->estimateText().contains(QStringLiteral("6 of 6")) && w->estimateText().contains(QStringLiteral("6 to compute")));
    // A value that cannot be read is said at once.
    w->setValuesText(1, QStringLiteral("10, twenty"));
    CHECK(w->estimateText().contains(QStringLiteral("twenty")));
    w->setValuesText(1, QStringLiteral("10, 20"));

    CHECK(w->start());
    CHECK(w->running());
    CHECK(waitRun(w));
    CHECK(w->results().size() == 6 && w->lastStats().computed == 6 && w->lastStats().cached == 0);
    QTableWidget* t = w->table();
    CHECK(t->rowCount() == 6);
    const int areaCol = column(t, QStringLiteral("Panel Block Test %1.Area").arg(B));
    const int passCol = column(t, QStringLiteral("Pass rate"));
    CHECK(areaCol > 0 && passCol > 0);
    // Thumbnails: one a variant, the tall block taller than the low one (more ink rows).
    CHECK(!w->thumbnail(0).isNull() && w->thumbnail(0).width() == 168);
    auto inkRows = [](const QImage& im) {
        int rows = 0;
        for (int y = 0; y < im.height(); ++y) {
            bool ink = false;
            for (int x = 0; x < im.width() && !ink; ++x) ink = qGray(im.pixel(x, y)) < 200;
            rows += ink;
        }
        return rows;
    };
    int low = -1, high = -1;
    for (int i = 0; i < 6; ++i) {
        if (w->results()[size_t(i)].values == std::vector<double>{9, 10}) low = i;
        if (w->results()[size_t(i)].values == std::vector<double>{30, 10}) high = i;
    }
    CHECK(low >= 0 && high >= 0 && inkRows(w->thumbnail(high)) > inkRows(w->thumbnail(low)) + 10);
    // The best area (H 30, W 20 = 2000) highlighted, bold.
    const int br = w->bestRow(0);
    CHECK(br >= 0 && t->item(br, areaCol)->data(Qt::DisplayRole).toDouble() == 2000);
    CHECK(t->item(br, areaCol)->font().bold() && t->item(br, areaCol)->background().color() == QColor(255, 236, 150));
    // Sorted by the area, largest first.
    t->sortByColumn(areaCol, Qt::DescendingOrder);
    CHECK(t->item(0, areaCol)->data(Qt::DisplayRole).toDouble() == 2000 && t->item(5, areaCol)->data(Qt::DisplayRole).toDouble() == 300);
    CHECK(w->bestRow(0) == 0);

    // Apply the best: the sliders take its values in one undo step.
    CHECK(w->applyResult(t->item(0, 0)->data(Qt::UserRole).toInt()));
    settle(*ed);
    CHECK(*g.node(H)->values.at("Value")[0].asNumber() == 30 && *g.node(W)->values.at("Value")[0].asNumber() == 20);
    CHECK(*g.state(B)->outputs[1][0].asNumber() == 2000);
    CHECK(ed->undo());
    settle(*ed);
    CHECK(*g.node(H)->values.at("Value")[0].asNumber() == 9 && *g.node(W)->values.at("Value")[0].asNumber() == 10);

    // Again: all from the cache.
    CHECK(w->estimateText().contains(QStringLiteral("0 to compute")));
    CHECK(w->start() && waitRun(w));
    CHECK(w->lastStats().cached == 6 && w->lastStats().computed == 0 && w->results().size() == 6);

    // Exports.
    QTemporaryDir out;
    QString why;
    for (const char* ext : {"png", "svg", "pdf"}) {
        const QString f = out.filePath(QStringLiteral("sheet.") + QLatin1String(ext));
        CHECK(w->exportSheet(f, &why) && QFileInfo(f).size() > 500);
    }
    const QImage sheet(out.filePath(QStringLiteral("sheet.png")));
    CHECK(!sheet.isNull() && sheet.width() > 600);
    CHECK(w->exportCsv(out.filePath(QStringLiteral("t.csv")), &why) && QFileInfo(out.filePath(QStringLiteral("t.csv"))).size() > 100);
    QFile svg(out.filePath(QStringLiteral("sheet.svg")));
    CHECK(svg.open(QIODevice::ReadOnly) && svg.readAll().contains("HEIGHT 30"));

    // A slow run stopped part way.
    g_sleepMs = 60;
    w->setValuesText(0, QStringLiteral("3..60 step 3"));  // 20 heights x 2 widths, 4 cached
    CHECK(w->start());
    QElapsedTimer tt;
    tt.start();
    while (w->results().size() < 8 && tt.elapsed() < 600000) QApplication::processEvents(QEventLoop::AllEvents, 5);
    w->stop();
    CHECK(waitRun(w));
    CHECK(w->lastStats().stopped && w->results().size() < 40 && w->status().contains(QStringLiteral("Stopped")));
    g_sleepMs = 0;
    // Clear Cache: everything to compute again (one undo step for the new salt).
    w->setValuesText(0, QStringLiteral("9, 18, 30"));
    w->commitEdits();
    w->clearCache();
    CHECK(w->estimateText().contains(QStringLiteral("6 to compute")));

    // MCP's requests.
    QJsonObject r = wedgeRequest(ed.get(), QJsonObject{{"op", "wedge"}, {"action", "state"}}, out.path());
    CHECK(r.value("ok").toBool() && r.value("variants").toInt() == 6 && r.value("to_compute").toInt() == 6);
    r = wedgeRequest(ed.get(), QJsonObject{{"action", "define"}, {"id", qint64(wedge)},
                                          {"params", QJsonArray{QJsonObject{{"id", qint64(H)}, {"values", QJsonArray{12, 24}}}, QJsonObject{{"id", qint64(W)}, {"values", "10..30:3"}}}},
                                          {"metrics", QJsonArray{QJsonObject{{"id", qint64(B)}, {"out", "Area"}, {"label", "area"}, {"goal", "min"}}}},
                                          {"mode", "random"}, {"sample", 4}, {"seed", 5}},
                     out.path());
    CHECK(r.value("ok").toBool() && r.value("variants").toInt() == 4 && r.value("combinations").toString() == u"6");
    r = wedgeRequest(ed.get(), QJsonObject{{"action", "run"}}, out.path());
    CHECK(r.value("ok").toBool() && r.value("results").toInt() == 4 && r.value("rows").toArray().size() == 4);
    const qint64 bestV = r.value("best").toObject().value("area").toInteger();
    CHECK(bestV >= 1);
    const QJsonObject again = wedgeRequest(ed.get(), QJsonObject{{"action", "run"}}, out.path());
    auto bare = [](QJsonArray rows) {  // the rows without their cached flag
        for (int i = 0; i < rows.size(); ++i) {
            QJsonObject o = rows[i].toObject();
            o.remove(QStringLiteral("cached"));
            rows[i] = o;
        }
        return rows;
    };
    CHECK(again.value("from_cache").toInt() == 4 && bare(again.value("rows").toArray()) == bare(r.value("rows").toArray()));  // the seed: the same sample
    r = wedgeRequest(ed.get(), QJsonObject{{"action", "apply"}, {"best", "area"}}, out.path());
    CHECK(r.value("ok").toBool() && r.value("applied").toInteger() == bestV);
    settle(*ed);
    CHECK(*g.node(H)->values.at("Value")[0].asNumber() == 12 && *g.node(W)->values.at("Value")[0].asNumber() == 10);  // the smallest area sampled
    r = wedgeRequest(ed.get(), QJsonObject{{"action", "export"}, {"format", "png,csv"}}, out.path());
    CHECK(r.value("ok").toBool() && r.value("files").toArray().size() == 2 && QFileInfo(r.value("files").toArray()[0].toString()).size() > 500);
    r = wedgeRequest(ed.get(), QJsonObject{{"action", "apply"}, {"variant", 99}}, out.path());
    CHECK(!r.value("ok").toBool() && r.value("error").toString().contains(QStringLiteral("variant 99")));
    r = wedgeRequest(ed.get(), QJsonObject{{"action", "define"}, {"params", QJsonArray{QJsonObject{{"id", qint64(B)}}}}}, out.path());
    CHECK(!r.value("ok").toBool() && r.value("error").toString().contains(QStringLiteral("parameter is a slider")));

    if (const char* shot = std::getenv("DNURBS_WEDGE_SHOT"); shot && *shot) w->grab().save(QString::fromUtf8(shot));
    w->hide();
    ed->close();
    qunsetenv("DNURBS_NODE_CACHE_DIR");
}
