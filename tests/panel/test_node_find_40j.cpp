// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40J (docs/commands/batch40_plan.md): finding nodes in the graph (Cmd+F, inside subnets too) and the list of
// problems (the toolbar's Problems button, F8 / Shift+F8). A test kind that fails, warns or passes as told: the
// problems upstream first, the counts following a recompute, the find by English and Chinese names, kinds, values and
// ids, the matches ringed and the rest faded, stepping into and out of a subnet, Esc going back to the view before.
#include <QAction>
#include <QApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QShortcut>
#include <QToolButton>

#include <algorithm>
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
        std::printf("  FAIL test_node_find_40j.cpp line %d: %s\n", line, what);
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

// A test kind: Mode 0 passes In on, 1 passes it on with a warning, 2 fails.
void registerTroubleKind()
{
    static const bool done = [] {
        NodeKind k;
        k.key = "test40j.trouble";
        k.name = "Trouble Test";
        k.category = "Test";
        k.inputs = {Port{"In", Type::Number, {Value::number(1)}}, Port{"Mode", Type::Number, {Value::number(0)}}};
        k.outputs = {Port{"Out", Type::Number}};
        k.run = [](RunArgs& a, std::string& error) {
            const double mode = a.in[1].empty() || !a.in[1][0].asNumber() ? 0 : *a.in[1][0].asNumber();
            if (mode >= 2) {
                error = "told to fail";
                return false;
            }
            if (mode >= 1) a.warnings.push_back("told to warn");
            a.out[0].push_back(a.in[0].empty() ? Value::number(0) : a.in[0][0]);
            return true;
        };
        registerKind(k);
        return true;
    }();
    (void)done;
}

int indexOf(const std::vector<NodeEditorWindow::Problem>& list, NodeId id)
{
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].node.id == id && list[i].node.path.empty()) return int(i);
    return -1;
}

bool hasShortcut(QWidget* w, const QKeySequence& k)
{
    for (QShortcut* s : w->findChildren<QShortcut*>())
        if (s->key() == k) return true;
    return false;
}
}  // namespace

void nodeFindChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    registerTroubleKind();

    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [](const std::string&) {};
    h.previewChanged = [] {};
    auto ed = std::make_unique<NodeEditorWindow>(h);
    ed->resize(1100, 760);
    ed->show();
    QApplication::processEvents();
    NodeCanvas* canvas = ed->canvas();
    canvas->setMinimapShown(false);

    // The keys are there: Cmd+F, F8, Shift+F8; the Problems button with nothing to report.
    CHECK(hasShortcut(ed.get(), QKeySequence::Find));
    CHECK(hasShortcut(ed.get(), QKeySequence(Qt::Key_F8)));
    CHECK(hasShortcut(ed.get(), QKeySequence(Qt::SHIFT | Qt::Key_F8)));
    CHECK(ed->problemsButton() && ed->problemsButton()->property("dnErrors").toInt() == 0);

    // a -> b -> c, and d on its own; then a fails and c and d warn.
    Graph& g = ed->graph();
    std::vector<NodeId> ids;
    for (int i = 0; i < 4; ++i) {
        const QPointF at(260.0 * i, i == 3 ? 300.0 : 0.0);
        ids.push_back(ed->addNode("test40j.trouble", &at));
    }
    const NodeId a = ids[0], b = ids[1], c = ids[2], d = ids[3];
    ed->edit(QStringLiteral("Wire"), [&] {
        g.connect(a, "Out", b, "In");
        g.connect(b, "Out", c, "In");
        g.setValue(d, "In", {Value::number(12.5)});
        g.setProp(a, "name", "Brick Source");
        g.setProp(d, "name", "\xe7\xa0\x96\xe5\xa2\x99");  // 砖墙
    });
    settle(*ed);
    CHECK(ed->problemCount().errors == 0 && ed->problemCount().warnings == 0);
    CHECK(ed->problems().empty());
    CHECK(!ed->stepProblem());

    ed->edit(QStringLiteral("Trouble"), [&] {
        g.setValue(a, "Mode", {Value::number(2)});
        g.setValue(c, "Mode", {Value::number(1)});
        g.setValue(d, "Mode", {Value::number(1)});
    });
    settle(*ed);
    {
        const auto count = ed->problemCount();
        CHECK(count.errors >= 1 && count.warnings >= 1);
        // The button follows the recompute.
        CHECK(ed->problemsButton()->property("dnErrors").toInt() == count.errors);
        CHECK(ed->problemsButton()->property("dnWarnings").toInt() == count.warnings);
        CHECK(ed->problemsBadge() && !ed->problemsBadge()->pixmap().isNull());
        // Split and text only like Timing (the same small arrow beside the text; an icon made macOS draw a bigger one further
        // off); the button itself is the next problem.
        CHECK(ed->problemsButton()->popupMode() == QToolButton::MenuButtonPopup);
        CHECK(ed->problemsButton()->icon().isNull());
        CHECK(ed->problemsButton()->defaultAction() && ed->problemsButton()->text() == ed->problemsButton()->defaultAction()->text());
        const auto list = ed->problems(false);
        const int ia = indexOf(list, a), ic = indexOf(list, c), id = indexOf(list, d);
        CHECK(ia >= 0 && id >= 0);
        CHECK(ia >= 0 && list[size_t(ia)].level == 2 && list[size_t(ia)].reasons.value(0).contains(u"told to fail"));
        CHECK(id >= 0 && list[size_t(id)].level == 1 && list[size_t(id)].reasons.value(0).contains(u"told to warn"));
        // c (downstream of a through b) comes after a, says b feeds it and a is the problem upstream of it.
        if (ic >= 0) {
            CHECK(ia < ic);
            CHECK(list[size_t(ic)].upstream == std::vector<NodeId>{b});
            CHECK(std::count(list[size_t(ic)].upstreamProblems.begin(), list[size_t(ic)].upstreamProblems.end(), a) == 1);
        }
        // Every problem comes after the problems upstream of it.
        for (size_t i = 0; i < list.size(); ++i)
            for (NodeId u : list[i].upstreamProblems) CHECK(indexOf(list, u) >= 0 && indexOf(list, u) < int(i));
        // The menu lists them all, the first one first; a row goes to the node.
        ed->fillProblemsMenu();
        std::vector<QAction*> rows;
        for (QAction* x : ed->problemsMenu()->actions())
            if (x->data().isValid()) rows.push_back(x);
        CHECK(rows.size() == ed->problems(true).size());
        CHECK(!rows.empty() && rows[0]->data().toLongLong() == qint64(list.front().node.id));
        canvas->selectNodes({});
        if (rows.size() > 1) {
            rows[1]->trigger();
            CHECK(ed->selectedNodes() == std::vector<NodeId>{NodeId(rows[1]->data().toLongLong())});
        }

        // F8 steps through them in the same order and wraps round; Shift+F8 goes back.
        std::vector<NodeId> seen;
        for (size_t i = 0; i < list.size() + 1; ++i) {
            CHECK(ed->stepProblem(false));
            const auto sel = ed->selectedNodes();
            seen.push_back(sel.size() == 1 ? sel[0] : 0);
        }
        // Started after the row clicked: the one after it, round to the start.
        const size_t from = rows.size() > 1 ? 2 : 0;
        for (size_t i = 0; i < list.size() + 1; ++i) CHECK(seen[i] == list[(from + i) % list.size()].node.id);
        const NodeId at = ed->selectedNodes().front();
        CHECK(ed->stepProblem(true));
        CHECK(ed->stepProblem(false));
        CHECK(ed->selectedNodes() == std::vector<NodeId>{at});
    }

    // Fixed: the counts go down after the recompute.
    {
        const int before = ed->problemCount().errors;
        ed->edit(QStringLiteral("Fix"), [&] { g.setValue(a, "Mode", {Value::number(0)}); });
        settle(*ed);
        CHECK(ed->problemCount().errors < before);
        CHECK(ed->problemsButton()->property("dnErrors").toInt() == ed->problemCount().errors);
        CHECK(indexOf(ed->problems(), a) < 0);
    }

    // ---- find: English name, own name, Chinese name, kind key, a value, an id; every word must match.
    auto ids40j = [&](const QString& q) {
        std::vector<NodeId> out;
        for (const auto& f : ed->findNodes(q)) out.push_back(f.id);
        std::sort(out.begin(), out.end());
        return out;
    };
    CHECK(ids40j(QStringLiteral("trouble test")).size() == 4);
    CHECK(ids40j(QStringLiteral("brick")) == std::vector<NodeId>{a});
    CHECK(ids40j(QString::fromUtf8("\xe7\xa0\x96")) == std::vector<NodeId>{d});  // 砖
    CHECK(ids40j(QStringLiteral("test40j.trouble")).size() == 4);
    CHECK(ids40j(QStringLiteral("12.5")) == std::vector<NodeId>{d});
    CHECK(ids40j(QStringLiteral("#%1").arg(qint64(c))) == std::vector<NodeId>{c});
    CHECK(ids40j(QStringLiteral("brick nothing-like-this")).empty());
    CHECK(ed->findNodes(QStringLiteral("trouble"), 2).size() == 2);

    // Pack b and c into a subnet: they are found inside it, with its path.
    const NodeId sub = ed->makeSubnet({b, c}, QString::fromUtf8("\xe5\xad\x90\xe7\xbd\x91 Part"));  // 子网 Part
    settle(*ed);
    CHECK(sub && ed->subnetDepth() == 0);
    {
        const auto found = ed->findNodes(QStringLiteral("trouble test"));
        int inside = 0;
        for (const auto& f : found)
            if (f.path == std::vector<NodeId>{sub}) {
                ++inside;
                CHECK(f.where.contains(u"Part"));
            }
        CHECK(found.size() == 4 && inside == 2);
        // The subnet by its title, in Chinese.
        const auto bySub = ed->findNodes(QString::fromUtf8("\xe5\xad\x90\xe7\xbd\x91"));
        CHECK(!bySub.empty() && bySub.front().id == sub && bySub.front().path.empty());
        // Its inside's graph is reachable for the rows.
        const auto in = ed->graphAt({sub});
        CHECK(in && std::count_if(in->nodes().begin(), in->nodes().end(), [](const Node& n) { return n.kind == "test40j.trouble"; }) == 2);
        CHECK(ed->graphAt({}) && ed->graphAt({})->node(a));
        CHECK(!ed->graphAt({a}));  // not a subnet
    }

    // The box: Cmd+F opens it, the matches ringed, the rest faded; Enter steps into the subnet and out; Esc goes back.
    canvas->selectNodes({d});
    const QTransform viewBefore = canvas->transform();
    const QPointF centreBefore = canvas->viewCentre();
    ed->showFind(QStringLiteral("trouble test"));
    QApplication::processEvents();
    CHECK(ed->findShown() && ed->findEdit()->hasFocus());
    CHECK(ed->findResults().size() == 4 && ed->findCurrent() == -1);
    CHECK(canvas->findOn());
    // Top level: a and d match, and the subnet (it has two inside); nothing is faded among them.
    CHECK(canvas->findHits().count(a) && canvas->findHits().count(d) && canvas->findHits().count(sub));
    CHECK(canvas->item(a) && canvas->item(a)->opacity() == 1.0);
    CHECK(canvas->item(sub) && canvas->item(sub)->opacity() == 1.0);
    // Something that does not match is faded.
    {
        const QPointF at(0, 700);
        const NodeId other = ed->addNode("number", &at);
        settle(*ed);
        CHECK(other && canvas->item(other) && canvas->item(other)->opacity() < 0.5);
    }
    std::vector<std::pair<size_t, NodeId>> visits;  // depth, selected
    for (size_t i = 0; i < 5; ++i) {
        // Enter in the box
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(ed->findEdit(), &enter);
        const auto sel = ed->selectedNodes();
        visits.emplace_back(size_t(ed->subnetDepth()), sel.size() == 1 ? sel[0] : 0);
        CHECK(sel.size() == 1 && canvas->findCurrent() == sel[0]);
        CHECK(ed->findShown());
    }
    // Four matches, then round to the first: two of them inside the subnet (depth 1), two at the top.
    CHECK(std::count_if(visits.begin(), visits.begin() + 4, [](const auto& v) { return v.first == 1; }) == 2);
    CHECK(visits[4] == visits[0]);
    // Shift+Enter goes back one.
    {
        QKeyEvent back(QEvent::KeyPress, Qt::Key_Return, Qt::ShiftModifier);
        QApplication::sendEvent(ed->findEdit(), &back);
        const auto sel = ed->selectedNodes();
        CHECK(sel.size() == 1 && sel[0] == visits[3].second && size_t(ed->subnetDepth()) == visits[3].first);
    }
    // Inside the subnet the matches inside are ringed.
    if (ed->subnetDepth() == 1) CHECK(canvas->findHits().size() == 2);
    // Esc: closed, nothing faded, back at the top with the view and selection from before.
    {
        QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(ed->findEdit(), &esc);
    }
    CHECK(!ed->findShown() && !canvas->findOn());
    CHECK(ed->subnetDepth() == 0);
    CHECK(canvas->transform() == viewBefore);
    CHECK((canvas->mapFromScene(centreBefore) - canvas->viewport()->rect().center()).manhattanLength() <= 3);  // in pixels
    CHECK(ed->selectedNodes() == std::vector<NodeId>{d});
    for (NodeId x : {a, d, sub}) CHECK(canvas->item(x) && canvas->item(x)->opacity() == 1.0);
    // The find does not change the graph or its undo.
    {
        const unsigned rev = ed->graph().revision();
        ed->showFind(QStringLiteral("brick"));
        CHECK(ed->findStep(false) && ed->selectedNodes() == std::vector<NodeId>{a});
        ed->closeFind(true);
        CHECK(ed->graph().revision() == rev);
    }
    // An empty box fades nothing.
    ed->showFind(QString(""));
    CHECK(ed->findShown() && !canvas->findOn() && ed->findResults().empty());
    ed->closeFind(false);

    // Problems inside a subnet: listed with its path, before the subnet; F8 goes inside.
    {
        std::shared_ptr<const Graph> in = ed->graphAt({sub});
        NodeId innerC = 0;
        for (const Node& n : in->nodes())
            if (n.kind == "test40j.trouble" && in->state(n.id) && !in->state(n.id)->warnings.empty()) innerC = n.id;
        CHECK(innerC != 0);
        const auto list = ed->problems(false);
        int at = -1, subAt = -1;
        for (size_t i = 0; i < list.size(); ++i) {
            if (list[i].node.id == innerC && list[i].node.path == std::vector<NodeId>{sub}) at = int(i);
            if (list[i].node.id == sub && list[i].node.path.empty()) subAt = int(i);
        }
        CHECK(at >= 0 && list[size_t(at)].node.where.contains(u"Part"));
        if (subAt >= 0) CHECK(at < subAt);
        bool inside = false;
        for (size_t i = 0; i < list.size() && !inside; ++i) {
            ed->stepProblem(false);
            inside = ed->subnetDepth() == 1 && ed->selectedNodes() == std::vector<NodeId>{innerC};
        }
        CHECK(inside);
        ed->exitSubnet(9);
    }
}
