// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card DCUT-LIST: the DrawCut panel's Cutters list (CutterList.h).
#include "CutterList.h"

#include <QEvent>
#include <QHash>
#include <QPixmap>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <chrono>
#include <set>

#include "Language.h"
#include "PlaceholderIcon.h"
#include "core/Document.h"

namespace {

constexpr int kCutterRole = Qt::UserRole;      // the cutter's id (0 on a group row)
constexpr int kTargetRole = Qt::UserRole + 1;  // the target's id

// The same picture on a selected row (Qt would tint it), made once.
QIcon icon(const char* id, const QString& tip)
{
    static QHash<QString, QIcon> made;
    const QString key = QString::fromLatin1(id);
    if (auto it = made.constFind(key); it != made.constEnd()) return *it;
    const QIcon base = PlaceholderIcon::forCommand(key, tip, true);
    QIcon out;
    for (const QSize s : {QSize(16, 16), QSize(32, 32)}) {
        const QPixmap pm = base.pixmap(s);
        out.addPixmap(pm, QIcon::Normal);
        out.addPixmap(pm, QIcon::Selected);
    }
    made.insert(key, out);
    return out;
}

QString kindText(const dn::CutterRow& r)
{
    if (r.shape.empty() && r.mode.empty()) return qtr("no recipe");
    return QString::fromStdString(r.shape) + QStringLiteral(" · ") + QString::fromStdString(r.mode);
}

// The name shown: without the target's name in front ("box.cutter2" under "box" is "cutter2").
QString shortName(const dn::CutterRow& r)
{
    const std::string prefix = r.targetName + ".";
    if (!r.targetName.empty() && r.name.size() > prefix.size() && r.name.compare(0, prefix.size(), prefix) == 0)
        return QString::fromStdString(r.name.substr(prefix.size()));
    return QString::fromStdString(r.name);
}

bool sameLook(const dn::CutterRow& a, const dn::CutterRow& b)
{
    return a.name == b.name && a.targetName == b.targetName && a.mode == b.mode && a.shape == b.shape && a.shown == b.shown && a.cutOn == b.cutOn;
}

}  // namespace

CutterListWidget::CutterListWidget(dn::Document& doc, Hooks hooks, QWidget* parent) : QWidget(parent), m_doc(doc), m_hooks(std::move(hooks))
{
    setObjectName(QStringLiteral("cutterList"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 4, 8, 6);
    v->setSpacing(3);
    m_title = new QLabel(this);
    m_title->setObjectName(QStringLiteral("cutterListTitle"));
    m_title->setStyleSheet(QStringLiteral("color: #555; font-weight: 600;"));
    v->addWidget(m_title);
    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("cutterListTree"));
    m_tree->setColumnCount(4);
    m_tree->setHeaderHidden(true);
    m_tree->setRootIsDecorated(false);
    m_tree->setIndentation(10);
    m_tree->setUniformRowHeights(true);
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tree->setIconSize(QSize(16, 16));
    m_tree->setFocusPolicy(Qt::NoFocus);
    m_tree->setStyleSheet(QStringLiteral("QTreeWidget { border: 1px solid #D3D6D2; border-radius: 3px; }"
                                         "QTreeWidget::item { height: 22px; }"
                                         "QTreeWidget::item:selected { background: #FBE3DC; color: #17191C; }"));
    QHeaderView* h = m_tree->header();
    h->setStretchLastSection(false);
    h->setSectionResizeMode(Name, QHeaderView::Stretch);
    h->setSectionResizeMode(Kind, QHeaderView::ResizeToContents);
    h->setSectionResizeMode(Eye, QHeaderView::Fixed);
    h->setSectionResizeMode(Cut, QHeaderView::Fixed);
    h->resizeSection(Eye, 26);
    h->resizeSection(Cut, 26);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->viewport()->installEventFilter(this);
    v->addWidget(m_tree, 1);
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, [this] { userSelectionChanged(); });
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& p) { showMenu(p); });
    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it, int column) {
        if (m_filling || column != Name || !m_renaming || it->data(Name, kCutterRole).toULongLong() != m_renaming) return;
        const dn::ObjectId id = m_renaming;
        m_renaming = 0;
        menuAction(QStringLiteral("Rename"), {id}, it->text(Name).trimmed());
    });
}

QString CutterListWidget::idWords(const std::vector<dn::ObjectId>& ids)
{
    QStringList w;
    for (dn::ObjectId id : ids) w << QStringLiteral("#%1").arg(qulonglong(id));
    return w.join(u',');
}

void CutterListWidget::refresh()
{
    const auto t0 = std::chrono::steady_clock::now();
    // What it lists: the selection's cutters (all of them with nothing selected). A selection of cutters only, each of an
    // object listed already (a click on a row, a cutter duplicated or dragged), keeps the list as it is rather than
    // narrowing it to their group.
    const std::vector<dn::ObjectId> sel = m_doc.selected();
    std::vector<dn::CutterRow> rows = dn::cutterRows(m_doc, sel);
    bool keep = !sel.empty() && m_hasScope;
    if (keep) {
        std::set<dn::ObjectId> listedTargets, listedCutters;
        for (const auto& k : m_keys) listedTargets.insert(k.first), listedCutters.insert(k.second);
        for (dn::ObjectId id : sel) {
            const dn::CutterRow* r = nullptr;
            for (const auto& x : rows)
                if (x.cutter == id) r = &x;
            if (!r || !(m_all || listedCutters.count(id) || (r->target && listedTargets.count(r->target)))) {
                keep = false;
                break;
            }
        }
    }
    if (keep) rows = dn::cutterRows(m_doc, m_scope);
    else m_scope = sel, m_all = sel.empty();
    m_hasScope = true;
    std::vector<std::pair<dn::ObjectId, dn::ObjectId>> keys;
    keys.reserve(rows.size());
    for (const auto& r : rows) keys.emplace_back(r.target, r.cutter);
    const bool same = keys == m_keys && m_tree->topLevelItemCount() > 0;
    std::vector<dn::CutterRow> old = std::move(m_rows);
    m_rows = std::move(rows);
    if (!same) {
        m_keys = std::move(keys);
        rebuild();
    } else {
        m_filling = true;
        // The rows that changed, and the group rows (a target renamed); the items are in the rows' order.
        size_t i = 0;
        for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
            QTreeWidgetItem* top = m_tree->topLevelItem(g);
            if (i < m_rows.size() && m_rows[i].targetName != old[i].targetName) fillGroup(top, m_rows[i], top->childCount());
            for (int k = 0; k < top->childCount() && i < m_rows.size(); ++k, ++i)
                if (!sameLook(m_rows[i], old[i])) fillRow(top->child(k), m_rows[i]);
        }
        m_filling = false;
    }
    syncSelection();
    const int n = int(m_rows.size());
    if (n == 0) m_title->setText(m_all ? qtr("Cutters: none yet (DrawCut makes them)") : qtr("Cutters: the selected objects have none"));
    else m_title->setText(m_all ? qtr("Cutters in the scene: %1", n) : qtr("Cutters of the selected objects: %1", n));
    m_lastMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

void CutterListWidget::rebuild()
{
    ++m_rebuilds;
    m_filling = true;
    m_tree->setUpdatesEnabled(false);
    m_tree->clear();
    QTreeWidgetItem* group = nullptr;
    dn::ObjectId groupTarget = ~dn::ObjectId(0);
    QList<QTreeWidgetItem*> top;
    for (size_t i = 0; i < m_rows.size(); ++i) {
        const dn::CutterRow& r = m_rows[i];
        if (r.target != groupTarget) {
            groupTarget = r.target;
            int count = 0;
            for (size_t k = i; k < m_rows.size() && m_rows[k].target == r.target; ++k) ++count;
            group = new QTreeWidgetItem;
            fillGroup(group, r, count);
            top << group;
        }
        auto* it = new QTreeWidgetItem(group);
        fillRow(it, r);
    }
    m_tree->addTopLevelItems(top);
    for (QTreeWidgetItem* g : top) {
        g->setFirstColumnSpanned(true);
        g->setExpanded(true);
    }
    m_tree->setUpdatesEnabled(true);
    m_filling = false;
}

void CutterListWidget::fillGroup(QTreeWidgetItem* it, const dn::CutterRow& first, int count)
{
    it->setData(Name, kCutterRole, qulonglong(0));
    it->setData(Name, kTargetRole, qulonglong(first.target));
    it->setFlags(Qt::ItemIsEnabled);
    const QString what = count == 1 ? qtr("1 cut") : qtr("%1 cuts", count);
    it->setText(Name, first.target ? QString::fromStdString(first.targetName) + QStringLiteral("  ·  ") + what : qtr("Cutting nothing") + QStringLiteral("  ·  ") + QString::number(count));
    QFont f = it->font(Name);
    f.setBold(true);
    it->setFont(Name, f);
    it->setForeground(Name, QColor(0x55, 0x55, 0x55));
    it->setToolTip(Name, first.target ? qtr("Object %1: click to select it", qulonglong(first.target)) : qtr("Cutters that cut nothing (their cut baked or never made)"));
}

void CutterListWidget::fillRow(QTreeWidgetItem* it, const dn::CutterRow& r)
{
    it->setData(Name, kCutterRole, qulonglong(r.cutter));
    it->setData(Name, kTargetRole, qulonglong(r.target));
    it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
    it->setText(Name, shortName(r));
    it->setText(Kind, kindText(r));
    QFont f = it->font(Name);
    f.setStrikeOut(!r.cutOn);  // the cut switched off: the name struck through
    it->setFont(Name, f);
    const QColor ink(0x17, 0x19, 0x1C), dim(0xA0, 0xA4, 0xA8);
    it->setForeground(Name, r.shown ? ink : dim);  // the frame hidden: the name dimmed
    it->setForeground(Kind, r.cutOn && r.shown ? QColor(0x66, 0x66, 0x66) : dim);
    it->setIcon(Eye, r.shown ? icon("drawcut.list_shown", qtr("Frame shown")) : icon("drawcut.list_hidden", qtr("Frame hidden")));
    it->setIcon(Cut, r.target ? (r.cutOn ? icon("drawcut.list_cut_on", qtr("Cut on")) : icon("drawcut.list_cut_off", qtr("Cut off"))) : QIcon());
    it->setToolTip(Name, qtr("Cutter %1: click to select it and frame it in the view; right click for more", qulonglong(r.cutter)));
    it->setToolTip(Kind, qtr("Its shape and mode"));
    it->setToolTip(Eye, r.shown ? qtr("Frame shown (click to hide it; the cut stays)") : qtr("Frame hidden (click to show it)"));
    it->setToolTip(Cut, !r.target ? qtr("It cuts nothing") : r.cutOn ? qtr("Cut on (click to turn it off: the object as if not cut)") : qtr("Cut off (click to turn it on again)"));
}

QTreeWidgetItem* CutterListWidget::itemOf(dn::ObjectId cutter) const
{
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem* top = m_tree->topLevelItem(g);
        for (int k = 0; k < top->childCount(); ++k)
            if (top->child(k)->data(Name, kCutterRole).toULongLong() == cutter) return top->child(k);
    }
    return nullptr;
}

void CutterListWidget::syncSelection()
{
    m_filling = true;
    std::set<dn::ObjectId> sel;
    for (const auto& r : m_rows)
        if (r.selected) sel.insert(r.cutter);
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem* top = m_tree->topLevelItem(g);
        for (int k = 0; k < top->childCount(); ++k) {
            QTreeWidgetItem* it = top->child(k);
            const bool want = sel.count(it->data(Name, kCutterRole).toULongLong()) != 0;
            if (it->isSelected() != want) it->setSelected(want);
        }
    }
    m_filling = false;
}

std::vector<dn::ObjectId> CutterListWidget::selectedRows() const
{
    std::vector<dn::ObjectId> out;
    for (QTreeWidgetItem* it : m_tree->selectedItems())
        if (const dn::ObjectId id = it->data(Name, kCutterRole).toULongLong()) out.push_back(id);
    return out;
}

void CutterListWidget::userSelectionChanged()
{
    if (m_filling) return;
    // After the click is done with: the pick changes the document, and the list may be made again.
    const auto ids = selectedRows();
    if (!ids.empty() && m_hooks.pick) QTimer::singleShot(0, this, [this, ids] { m_hooks.pick(ids); });
}

bool CutterListWidget::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != m_tree->viewport()) return QWidget::eventFilter(watched, event);
    const QEvent::Type t = event->type();
    if (t != QEvent::MouseButtonPress && t != QEvent::MouseButtonDblClick && t != QEvent::MouseButtonRelease) return false;
    const auto* me = static_cast<QMouseEvent*>(event);
    if (me->button() != Qt::LeftButton) return false;
    QTreeWidgetItem* it = m_tree->itemAt(me->position().toPoint());
    if (!it) return false;
    const dn::ObjectId cutter = it->data(Name, kCutterRole).toULongLong();
    const int column = m_tree->columnAt(int(me->position().x()));
    const bool button = !cutter || column == Eye || column == Cut;
    if (t == QEvent::MouseButtonRelease) return button;  // the press did it
    if (!cutter) {
        if (t == QEvent::MouseButtonPress) {
            const dn::ObjectId target = it->data(Name, kTargetRole).toULongLong();
            QTimer::singleShot(0, this, [this, target] { clickGroup(target); });
        }
        return true;
    }
    if (column == Eye) {
        if (t == QEvent::MouseButtonPress) QTimer::singleShot(0, this, [this, cutter] { clickEye(cutter); });
        return true;
    }
    if (column == Cut) {
        if (t == QEvent::MouseButtonPress) QTimer::singleShot(0, this, [this, cutter] { clickCut(cutter); });
        return true;
    }
    if (t == QEvent::MouseButtonDblClick && column == Name) {  // the name edited in place
        menuAction(QStringLiteral("Rename"), {cutter});
        return true;
    }
    return false;
}

bool CutterListWidget::clickRow(dn::ObjectId cutter, bool extend)
{
    QTreeWidgetItem* it = itemOf(cutter);
    if (!it) return false;
    if (!extend) {
        m_filling = true;
        m_tree->clearSelection();
        m_filling = false;
    }
    m_filling = true;
    it->setSelected(true);
    m_filling = false;
    if (m_hooks.pick) m_hooks.pick(selectedRows());
    return true;
}

bool CutterListWidget::clickGroup(dn::ObjectId target)
{
    if (!target || !m_hooks.selectObjects) return false;
    m_hooks.selectObjects({target});
    return true;
}

bool CutterListWidget::clickEye(dn::ObjectId cutter)
{
    for (const auto& r : m_rows)
        if (r.cutter == cutter) {
            if (m_hooks.run) m_hooks.run(QStringLiteral("EditCutters"), QStringLiteral("Cutters=#%1 Frame=%2").arg(qulonglong(cutter)).arg(r.shown ? QStringLiteral("Hide") : QStringLiteral("Show")));
            return true;
        }
    return false;
}

bool CutterListWidget::clickCut(dn::ObjectId cutter)
{
    for (const auto& r : m_rows)
        if (r.cutter == cutter) {
            if (!r.target) return false;
            if (m_hooks.run) m_hooks.run(QStringLiteral("EditCutters"), QStringLiteral("Cutters=#%1 Cut=%2").arg(qulonglong(cutter)).arg(r.cutOn ? QStringLiteral("Off") : QStringLiteral("On")));
            return true;
        }
    return false;
}

bool CutterListWidget::menuAction(const QString& action, const std::vector<dn::ObjectId>& cutters, const QString& text)
{
    if (cutters.empty()) return false;
    const QString ids = idWords(cutters);
    if (action == u"Rename") {
        if (cutters.size() != 1) return false;
        if (text.isNull()) {  // edited in place; itemChanged runs it
            QTreeWidgetItem* it = itemOf(cutters.front());
            if (!it) return false;
            m_filling = true;
            for (const auto& r : m_rows)
                if (r.cutter == cutters.front()) it->setText(Name, QString::fromStdString(r.name));
            m_filling = false;
            m_renaming = cutters.front();
            m_tree->editItem(it, Name);
            return true;
        }
        QString name = text;
        name.remove(u'"');
        if (m_hooks.run) m_hooks.run(QStringLiteral("EditCutters"), QStringLiteral("Cutters=%1 Name=\"%2\"").arg(ids, name));
        return true;
    }
    if (action == u"Duplicate" || action == u"Delete") {
        if (m_hooks.run) m_hooks.run(QStringLiteral("EditCutters"), QStringLiteral("Cutters=%1 %2").arg(ids, action));
        return true;
    }
    if (action == u"Apply") {
        if (m_hooks.run) m_hooks.run(QStringLiteral("ApplyCutters"), QStringLiteral("Cutters=%1").arg(ids));
        return true;
    }
    if (action == u"SelectTarget") {
        std::vector<dn::ObjectId> targets;
        for (const auto& r : m_rows)
            if (r.target && std::find(cutters.begin(), cutters.end(), r.cutter) != cutters.end() &&
                std::find(targets.begin(), targets.end(), r.target) == targets.end())
                targets.push_back(r.target);
        if (targets.empty() || !m_hooks.selectObjects) return false;
        m_hooks.selectObjects(targets);
        return true;
    }
    return false;
}

void CutterListWidget::showMenu(const QPoint& at)
{
    QTreeWidgetItem* it = m_tree->itemAt(at);
    if (!it) return;
    const dn::ObjectId cutter = it->data(Name, kCutterRole).toULongLong();
    if (!cutter) return;
    // The rows selected when the one clicked is among them, else that row alone.
    std::vector<dn::ObjectId> ids = selectedRows();
    if (std::find(ids.begin(), ids.end(), cutter) == ids.end()) ids = {cutter};
    bool cuts = false;
    for (const auto& r : m_rows)
        if (std::find(ids.begin(), ids.end(), r.cutter) != ids.end() && r.target) cuts = true;
    QMenu menu(this);
    QAction* rename = menu.addAction(qtr("Rename"));
    rename->setEnabled(ids.size() == 1);
    QAction* dup = menu.addAction(qtr("Duplicate"));
    QAction* del = menu.addAction(qtr("Delete (the cutter and its cut)"));
    menu.addSeparator();
    QAction* apply = menu.addAction(ids.size() == 1 ? qtr("Apply this cut") : qtr("Apply these cuts"));
    apply->setEnabled(cuts);
    QAction* target = menu.addAction(qtr("Select the cut object"));
    target->setEnabled(cuts);
    QAction* chosen = menu.exec(m_tree->viewport()->mapToGlobal(at));
    if (chosen == rename) menuAction(QStringLiteral("Rename"), ids);
    else if (chosen == dup) menuAction(QStringLiteral("Duplicate"), ids);
    else if (chosen == del) menuAction(QStringLiteral("Delete"), ids);
    else if (chosen == apply) menuAction(QStringLiteral("Apply"), ids);
    else if (chosen == target) menuAction(QStringLiteral("SelectTarget"), ids);
}

QStringList CutterListWidget::rowTexts() const
{
    QStringList out;
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem* top = m_tree->topLevelItem(g);
        out << QStringLiteral("# ") + top->text(Name);
        for (int k = 0; k < top->childCount(); ++k) {
            QTreeWidgetItem* it = top->child(k);
            const dn::ObjectId id = it->data(Name, kCutterRole).toULongLong();
            bool shown = true, on = true;
            for (const auto& r : m_rows)
                if (r.cutter == id) shown = r.shown, on = r.cutOn;
            out << QStringLiteral("%1 | %2 | %3 | %4").arg(it->text(Name), it->text(Kind), shown ? QStringLiteral("shown") : QStringLiteral("hidden"),
                                                          on ? QStringLiteral("on") : QStringLiteral("off"));
        }
    }
    return out;
}

QString CutterListWidget::titleText() const { return m_title->text(); }
