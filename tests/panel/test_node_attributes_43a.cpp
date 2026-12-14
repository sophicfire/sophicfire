// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 43A (docs/commands/nodes_attributes.md): the attribute table. A node making a grid mesh with a point attribute
// and a face group: the table lists its points (one row each, the attribute's column), switches to faces, filters by
// the group, sorts by a column, marks the chosen row's element (highlight), follows a recompute, and opens a big mesh
// (250 000 points) quickly because only the rows in view are drawn.
#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QHeaderView>
#include <QTableView>

#include <cstdio>
#include <cstdlib>

#include "NodeAttributeTable.h"
#include "NodeEditor.h"
#include "core/Document.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/NodeKinds.h"
#include "../timing.h"

using namespace dn::nodes;
namespace at = dn::nodes::attr;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_node_attributes_43a.cpp line %d: %s\n", line, what);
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

// A grid mesh of Size × Size quads.
void registerGridKind()
{
    static const bool done = [] {
        NodeKind k;
        k.key = "test43a.grid";
        k.name = "Grid Mesh Test";
        k.category = "Test";
        k.inputs = {Port{"Size", Type::Number, {Value::number(3)}}};
        k.outputs = {Port{"Mesh", Type::Geometry}};
        k.run = [](RunArgs& a, std::string&) {
            const int n = a.in[0].empty() || !a.in[0][0].asNumber() ? 1 : int(*a.in[0][0].asNumber());
            auto m = std::make_shared<ON_Mesh>();
            for (int j = 0; j <= n; ++j)
                for (int i = 0; i <= n; ++i) m->m_V.Append(ON_3fPoint(float(i), float(j), 0));
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i) {
                    ON_MeshFace f;
                    f.vi[0] = j * (n + 1) + i;
                    f.vi[1] = f.vi[0] + 1;
                    f.vi[2] = f.vi[1] + n + 1;
                    f.vi[3] = f.vi[0] + n + 1;
                    m->m_F.Append(f);
                }
            m->ComputeFaceNormals();
            a.out[0].push_back(Value::geometry(std::shared_ptr<const ON_Geometry>(m)));
            return true;
        };
        registerKind(k);
        return true;
    }();
    (void)done;
}

}  // namespace

void nodeAttributeTableChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    registerGridKind();

    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [](const std::string&) {};
    int previews = 0;
    h.previewChanged = [&] { ++previews; };
    auto ed = std::make_unique<NodeEditorWindow>(h);
    ed->resize(1100, 760);
    ed->show();
    QApplication::processEvents();
    Graph& g = ed->graph();

    const QPointF p0(0, 0), p1(300, 0), p2(600, 0);
    const NodeId grid = ed->addNode("test43a.grid", &p0);
    const NodeId expr = ed->addNode("attr.expr", &p1);
    const NodeId grp = ed->addNode("group.expr", &p2);
    CHECK(grid && expr && grp);
    ed->edit(QStringLiteral("Set up"), [&] {
        g.setValue(expr, "Name", {Value::text("h")});
        g.setValue(expr, "Expression", {Value::text("x + 10*y")});
        g.setValue(grp, "Group", {Value::text("low")});
        g.setValue(grp, "Domain", {Value::text("face")});
        g.setValue(grp, "Expression", {Value::text("y < 1")});
        CHECK(g.connect(grid, "Mesh", expr, "Geometry"));
        CHECK(g.connect(expr, "Geometry", grp, "Geometry"));
    });
    ed->selectNodes({grp});
    settle(*ed);

    CHECK(!ed->attributeTable());  // made when first opened
    ed->showAttributeTable();
    settle(*ed);
    NodeAttributeTable* t = ed->attributeTable();
    CHECK(t && t->isVisible());
    if (!t) return;
    CHECK(t->node() == grp);
    // Points: 16 rows; the columns: # and h.
    t->domainBox()->setCurrentIndex(t->domainBox()->findData(int(at::Domain::Point)));
    QApplication::processEvents();
    CHECK(t->rows() == 16);
    CHECK(t->columns() == 2);
    CHECK(t->header(1).startsWith(QStringLiteral("h")));
    CHECK(t->cell(5, 1) == QStringLiteral("11"));  // point (1, 1)
    // Sorted by h, largest first.
    t->view()->sortByColumn(1, Qt::DescendingOrder);
    QApplication::processEvents();
    CHECK(t->cell(0, 1) == QStringLiteral("33"));
    CHECK(t->cell(0, 0) == QStringLiteral("15"));
    // Choosing a row marks its element (and asks for a preview).
    const int before = previews;
    t->selectRow(0);
    QApplication::processEvents();
    CHECK(t->highlight().element == 15 && t->highlight().domain == at::Domain::Point);
    CHECK(previews > before);
    std::vector<ON_Polyline> lines;
    std::vector<ON_3dPoint> pts;
    NodeAttributeTable::highlightShape(t->highlight(), lines, pts);
    CHECK(pts.size() == 1 && pts[0].DistanceTo(ON_3dPoint(3, 3, 0)) < 1e-9);
    // Faces: the group filter shows only the low row of faces; a face's highlight is its outline.
    t->domainBox()->setCurrentIndex(t->domainBox()->findData(int(at::Domain::Face)));
    QApplication::processEvents();
    CHECK(t->rows() == 9);
    CHECK(t->groupBox()->count() == 2);  // All, low
    t->groupBox()->setCurrentIndex(1);
    QApplication::processEvents();
    CHECK(t->rows() == 3);
    t->selectRow(1);
    QApplication::processEvents();
    lines.clear(), pts.clear();
    NodeAttributeTable::highlightShape(t->highlight(), lines, pts);
    CHECK(lines.size() == 1 && lines[0].Count() == 5);
    // Pictures for the card's report when asked (not part of the checks).
    if (const char* dir = std::getenv("DNURBS_SHOT_DIR")) {
        t->grab().save(QString::fromUtf8(dir) + QStringLiteral("/attribute_table_faces.png"));
        ed->grab().save(QString::fromUtf8(dir) + QStringLiteral("/node_editor_attributes.png"));
    }
    // A recompute (a bigger grid) is followed, the filter kept.
    ed->edit(QStringLiteral("Size"), [&] { g.setValue(grid, "Size", {Value::number(4)}); });
    ed->selectNodes({grp});
    settle(*ed);
    CHECK(t->rows() == 4);
    t->groupBox()->setCurrentIndex(0);
    QApplication::processEvents();
    CHECK(t->rows() == 16);

    // A big mesh: 500 × 500 quads (251 001 points) opens fast.
    ed->edit(QStringLiteral("Size"), [&] { g.setValue(grid, "Size", {Value::number(500)}); });
    settle(*ed);
    const testing::Stopwatch timer;
    t->domainBox()->setCurrentIndex(t->domainBox()->findData(int(at::Domain::Point)));
    t->view()->sortByColumn(0, Qt::AscendingOrder);
    QApplication::processEvents();
    const qint64 ms = qint64(1000 * timer.wall());
    CHECK(t->rows() == 501 * 501);
    std::printf("    attribute table: %d rows shown in %lld ms\n", t->rows(), (long long)ms);
    CHECK(timer.within(3, "attribute table"));  // card 75D: 3 s on an idle machine, stretched by the load
    t->close();
    ed->close();
}
