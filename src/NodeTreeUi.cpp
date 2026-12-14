// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 22 card C, data trees (docs/commands/nodes.md, 数据): what the node editor shows of trees.
#include "NodeTreeUi.h"

#include <QAction>
#include <QApplication>
#include <QCursor>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsSceneWheelEvent>
#include <QMenu>
#include <QPainter>
#include <algorithm>
#include <map>

#include "Language.h"
#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "core/nodes/NodeKinds.h"

using namespace dn::nodes;

namespace {

// The words of the tree nodes and their ports, written out here so the translation tools find them (the window looks
// them up through NodeEditorWindow::nodeWord, which falls back to the translation of the English word).
[[maybe_unused]] QStringList treeWordsForTranslators()
{
    return {
    qtr("Tree"),          qtr("Graft Tree"),  qtr("Flatten Tree"), qtr("Simplify Tree"),   qtr("Path Mapper"),
    qtr("Explode Tree"),  qtr("Entwine"),     qtr("Merge"),        qtr("Tree Branch"),     qtr("Tree Statistics"),
    qtr("Trim Tree"),     qtr("Flip Matrix"), qtr("Panel"),        qtr("Path"),            qtr("Source"),
    qtr("Target"),        qtr("Branch"),      qtr("Paths"),        qtr("Lengths"),         qtr("Depth"),
    qtr("Data"),          qtr("Branch 0"),    qtr("Branch 1"),     qtr("Branch 2"),        qtr("Branch 3"),
    qtr("Branch 4"),      qtr("Branch 5"),    qtr("Branch 6"),     qtr("Branch 7"),
    };
}

QColor markColour(Modifier m)
{
    switch (m) {
    case ModFlatten: return QColor(52, 112, 196);
    case ModGraft: return QColor(46, 146, 84);
    case ModSimplify: return QColor(140, 84, 184);
    case ModReverse: return QColor(212, 118, 30);
    }
    return QColor(100, 100, 100);
}

QString modifierTitle(Modifier m)
{
    switch (m) {
    case ModFlatten: return qtr("Flatten");
    case ModGraft: return qtr("Graft");
    case ModSimplify: return qtr("Simplify");
    case ModReverse: return qtr("Reverse");
    }
    return {};
}

QString modifierHint(Modifier m)
{
    switch (m) {
    case ModFlatten: return qtr("Every item in one branch {0}");
    case ModGraft: return qtr("Every item in a branch of its own");
    case ModSimplify: return qtr("Drop the path parts every branch shares");
    case ModReverse: return qtr("The items of each branch in the opposite order");
    }
    return {};
}

constexpr Modifier kModifiers[] = {ModFlatten, ModGraft, ModSimplify, ModReverse};

QString itemText(const Value& v)
{
    QString s = QString::fromStdString(toText(v));
    s.replace(u'\n', u' ');
    return s;
}

// The lines a Panel shows: a branch's path and count, then its items with their index. A plain list: just the items.
QStringList panelLines(const Tree& t, int limit)
{
    QStringList lines;
    const bool plain = t.isList();
    for (const Branch& b : t.branches) {
        if (!plain) lines << QStringLiteral("%1  (%2)").arg(QString::fromStdString(pathText(b.path))).arg(b.items.size());
        for (size_t i = 0; i < b.items.size(); ++i) {
            lines << QStringLiteral("%1%2  %3").arg(plain ? QString() : QStringLiteral("  "), QString::number(i), itemText(b.items[i]));
            if (lines.size() > limit) return lines;
        }
        if (lines.size() > limit) return lines;
    }
    return lines;
}

// The sheet under a Panel node: its input as a tree. Resized from its lower right corner; the wheel scrolls it.
class TreePanelItem : public QGraphicsObject {
public:
    TreePanelItem(NodeEditorWindow* editor, NodeId id, QGraphicsItem* parent) : QGraphicsObject(parent), m_editor(editor), m_id(id)
    {
        setAcceptHoverEvents(true);
    }
    static constexpr double kDefaultH = 150, kMinW = 120, kMinH = 60, kFooter = 24;
    void setSize(double w, double h)
    {
        if (m_resizing || (w == m_w && h == m_h)) return;
        prepareGeometryChange();
        m_w = w;
        m_h = h;
    }
    QRectF boundingRect() const override { return QRectF(-1, -1, m_w + 2, m_h + 2); }
    void paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) override
    {
        p->setRenderHint(QPainter::Antialiasing);
        const QRectF box(0, 0, m_w, m_h);
        p->setPen(QPen(QColor(150, 140, 100), 1.1));
        p->setBrush(QColor(255, 252, 236));
        p->drawRoundedRect(box, 6, 6);
        if (nodeDetail(p) != NodeDetail::Full) return;  // card 40H: zoomed out, the sheet without its lines
        const NodeState* s = m_editor->graph().state(m_id);
        Tree t = s && !s->trees.empty() ? s->trees[0] : Tree{};
        QFont f = p->font();
        f.setFamilies({QStringLiteral("Menlo"), QStringLiteral("Consolas")});
        f.setStyleHint(QFont::Monospace);
        f.setPointSizeF(9.5);
        p->setFont(f);
        const QFontMetricsF fm(f);
        const double lineH = fm.height() + 1;
        const int fit = std::max(1, int((m_h - kFooter - 10) / lineH));  // the footer below keeps its own room
        const QStringList lines = panelLines(t, m_scroll + fit + 1);
        m_scroll = std::clamp(m_scroll, 0, std::max(0, int(lines.size()) - fit));
        p->save();
        p->setClipRect(box.adjusted(4, 4, -4, -kFooter - 2));
        double y = 5;
        const bool plain = t.isList();
        for (int i = m_scroll; i < lines.size() && i < m_scroll + fit; ++i) {
            const bool head = !plain && !lines[i].startsWith(u' ');
            p->setPen(head ? QColor(120, 90, 20) : QColor(40, 44, 52));
            p->drawText(QRectF(8, y, m_w - 16, lineH), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(lines[i], Qt::ElideRight, m_w - 16));
            y += lineH;
        }
        if (lines.isEmpty()) {
            p->setPen(QColor(150, 150, 150));
            p->drawText(box, Qt::AlignCenter, s && s->dirty ? qtr("Waiting") : qtr("(nothing)"));
        }
        p->restore();
        // The footer (batch 23: a band of its own with room around the text): branches and items.
        const QRectF foot(0, m_h - kFooter, m_w, kFooter);
        p->setPen(QPen(QColor(220, 210, 170), 1));
        p->drawLine(QPointF(6, foot.top()), QPointF(m_w - 6, foot.top()));
        // The interface's own font (the lines above are monospaced; emptying that font's family left a font whose
        // spaces were far too wide: the "cramped", gappy footer).
        QFont ff = QApplication::font();
        ff.setPointSizeF(9);
        p->setFont(ff);
        p->setPen(QColor(120, 110, 80));
        p->drawText(foot.adjusted(10, 1, -22, 0), Qt::AlignLeft | Qt::AlignVCenter,
                    QFontMetricsF(ff).elidedText(qtr("%1 branches · %2 items", int(t.branches.size()), int(t.count())), Qt::ElideRight, foot.width() - 32));
        // The corner to resize from.
        p->setPen(QPen(QColor(150, 140, 100), 1.2));
        for (int k = 0; k < 3; ++k) p->drawLine(QPointF(m_w - 4 - 4 * k, m_h - 3), QPointF(m_w - 3, m_h - 4 - 4 * k));
    }

protected:
    QRectF grip() const { return QRectF(m_w - 16, m_h - 16, 16, 16); }
    void hoverMoveEvent(QGraphicsSceneHoverEvent* e) override
    {
        setCursor(grip().contains(e->pos()) ? Qt::SizeFDiagCursor : Qt::ArrowCursor);
    }
    void mousePressEvent(QGraphicsSceneMouseEvent* e) override
    {
        if (e->button() == Qt::LeftButton && grip().contains(e->pos())) {
            m_resizing = true;
            e->accept();
            return;
        }
        e->ignore();  // the node under it takes the press (select, drag)
    }
    void mouseMoveEvent(QGraphicsSceneMouseEvent* e) override
    {
        if (!m_resizing) return;
        prepareGeometryChange();
        m_w = std::clamp(e->pos().x(), kMinW, 1600.0);
        m_h = std::clamp(e->pos().y(), kMinH, 1600.0);
        update();
    }
    void mouseReleaseEvent(QGraphicsSceneMouseEvent*) override
    {
        if (!m_resizing) return;
        m_resizing = false;
        const double w = std::round(m_w), h = std::round(m_h);
        m_editor->edit(qtr("Resize Panel"), [&] { m_editor->graph().setSize(m_id, w, h); });
    }
    void wheelEvent(QGraphicsSceneWheelEvent* e) override
    {
        m_scroll = std::max(0, m_scroll - e->delta() / 40);
        update();
        e->accept();
    }

private:
    NodeEditorWindow* m_editor;
    NodeId m_id;
    double m_w = NodeItem::kWidth, m_h = kDefaultH;
    mutable int m_scroll = 0;
    bool m_resizing = false;
};

TreePanelItem* panelOf(NodeItem* item)
{
    for (QGraphicsItem* c : item->childItems())
        if (auto* p = dynamic_cast<TreePanelItem*>(c)) return p;
    return nullptr;
}

}  // namespace

double paintPortMarks(QPainter* p, unsigned mods, const QPointF& anchor, bool input)
{
    if (!mods) return 0;
    const double d = 11, gap = 1.5;
    double x = input ? anchor.x() : anchor.x() - d;
    double used = 0;
    QFont f = p->font();
    const QFont old = f;
    f.setPointSizeF(7.5);
    f.setBold(true);
    p->save();
    p->setFont(f);
    for (Modifier m : kModifiers) {
        if (!(mods & m)) continue;
        const QRectF r(x, anchor.y() - d / 2, d, d);
        p->setPen(Qt::NoPen);
        p->setBrush(markColour(m));
        p->drawEllipse(r);
        p->setPen(Qt::white);
        p->drawText(r, Qt::AlignCenter, QString::fromStdString(modifierLetters(m)));
        x += input ? d + gap : -(d + gap);
        used += d + gap;
    }
    p->restore();
    return used + 2;
}

void addPortModifierActions(QMenu& menu, NodeEditorWindow* editor, NodeId id, bool input, int port)
{
    const NodeKind* k = editor->graph().kindOf(id);
    if (!k || port < 0 || size_t(port) >= (input ? k->inputs.size() : k->outputs.size())) return;
    const std::string name = (input ? k->inputs : k->outputs)[size_t(port)].name;
    const unsigned now = editor->graph().modifiers(id, !input, name);
    menu.addSection(input ? qtr("Input %1", NodeEditorWindow::nodeWord(name)) : qtr("Output %1", NodeEditorWindow::nodeWord(name)));
    for (Modifier m : kModifiers) {
        QAction* a = menu.addAction(modifierTitle(m));
        a->setCheckable(true);
        a->setChecked(now & m);
        a->setToolTip(modifierHint(m));
        a->setStatusTip(modifierHint(m));
        QObject::connect(a, &QAction::triggered, editor, [editor, id, input, name, m](bool on) {
            unsigned mods = editor->graph().modifiers(id, !input, name);
            mods = on ? mods | m : mods & ~unsigned(m);
            if (on && m == ModFlatten) mods &= ~unsigned(ModGraft);  // one or the other
            if (on && m == ModGraft) mods &= ~unsigned(ModFlatten);
            editor->edit(qtr("%1 %2", modifierTitle(m), NodeEditorWindow::nodeWord(name)),
                         [&] { editor->graph().setModifiers(id, !input, name, mods); });
        });
    }
    if (now) {
        menu.addAction(qtr("Clear Modifiers"), editor, [editor, id, input, name] {
            editor->edit(qtr("Clear Modifiers"), [&] { editor->graph().setModifiers(id, !input, name, 0); });
        });
    }
}

void syncTreePanel(NodeItem* item, NodeEditorWindow* editor)
{
    const Node* n = editor->graph().node(item->id());
    TreePanelItem* panel = panelOf(item);
    if (!n || n->kind != "panel") {
        delete panel;
        return;
    }
    if (!panel) panel = new TreePanelItem(editor, item->id(), item);
    panel->setSize(n->w > 0 ? n->w : NodeItem::kWidth, n->h > 0 ? n->h : TreePanelItem::kDefaultH);
    panel->setPos(0, item->size().height() + 6);
    panel->update();
}

namespace {
QString valuesHtml(const Data& d, size_t most, int places = -1)
{
    QStringList v;
    for (size_t i = 0; i < d.size() && i < most; ++i)
        v << (places >= 0 && d[i].asNumber() ? QString::number(*d[i].asNumber(), 'f', places) : QString::fromStdString(toText(d[i]))).toHtmlEscaped().replace(u'\n', QStringLiteral("<br>"));
    if (d.size() > most) v << qtr("… %1 in all", int(d.size()));
    return v.join(QStringLiteral(", "));
}
}  // namespace

QString branchesHtml(const Tree& t, size_t values, size_t branches)
{
    QStringList lines;
    lines << qtr("%1 branches, %2 in all", int(t.branches.size()), int(t.count()));
    for (size_t b = 0; b < t.branches.size() && b < branches; ++b)
        lines << QStringLiteral("&nbsp;&nbsp;<span style='color:#7a5a10'>%1</span> (%2): %3")
                     .arg(QString::fromStdString(pathText(t.branches[b].path)), QString::number(t.branches[b].items.size()),
                          valuesHtml(t.branches[b].items, values));
    if (t.branches.size() > branches) lines << QStringLiteral("&nbsp;&nbsp;") + qtr("… and %1 more branches", int(t.branches.size() - branches));
    return lines.join(QStringLiteral("<br>"));
}

QString treeResultsHtml(const NodeKind& k, const NodeState* s, int places)
{
    QStringList lines;
    for (size_t o = 0; o < k.outputs.size(); ++o) {
        const Tree t = s && o < s->trees.size() ? s->trees[o] : s && o < s->outputs.size() ? Tree::list(s->outputs[o]) : Tree{};
        const QString name = NodeEditorWindow::portWord(k, k.outputs[o].name);
        if (t.branches.size() <= 1) {
            // One branch: its items as before (its path too when it is not the plain list's {0}).
            const Data d = t.flatten();
            const QString path = t.branches.size() == 1 && !(t.branches[0].path == Path{0}) ? QStringLiteral(" ") + QString::fromStdString(pathText(t.branches[0].path)) : QString();
            lines << QStringLiteral("%1%2 (%3): %4").arg(name, path, QString::number(d.size()), valuesHtml(d, 12, places));
            continue;
        }
        // Batch 28 card D: several branches: "Tree: 2 branches, 22 in all", then a line per branch (the first 8).
        lines << QStringLiteral("%1: %2").arg(name, branchesHtml(t, 6, 8));
    }
    return lines.join(QStringLiteral("<br>"));
}


bool linkCarriesTree(const Graph& graph, const Link& link)
{
    const NodeKind* k = graph.kindOf(link.from);
    const NodeState* s = graph.state(link.from);
    const int o = k ? k->outputIndex(link.out) : -1;
    return s && o >= 0 && size_t(o) < s->trees.size() && s->trees[size_t(o)].branches.size() > 1;
}

QString treeKindLine(const std::string& key)
{
    static const std::map<std::string, QString> lines = {
        {"tree.graft", qtr("Every item in a branch of its own")},
        {"tree.flatten", qtr("Every item in one branch")},
        {"tree.simplify", qtr("Drops the path parts every branch shares")},
        {"tree.pathmapper", qtr("Moves branches by a rule such as {a;b} → {b;a}")},
        {"tree.explode", qtr("Each branch to an output of its own")},
        {"tree.entwine", qtr("Each input in a branch of its own: {0}, {1} …")},
        {"tree.merge", qtr("Joins trees; branches with the same path join")},
        {"tree.branch", qtr("One branch, by its path")},
        {"tree.stats", qtr("The paths, how long each branch is, how many branches")},
        {"tree.trim", qtr("Cuts the last parts off every path; branches that meet join")},
        {"tree.flip", qtr("Swaps rows and columns: item j of branch i goes to branch {j}")},
        {"panel", qtr("Shows what comes in, branch by branch, on the node")},
    };
    const auto it = lines.find(key);
    return it != lines.end() ? it->second : QString();
}
