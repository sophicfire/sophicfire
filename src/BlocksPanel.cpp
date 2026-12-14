// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "BlocksPanel.h"

#include <map>
#include "Language.h"

#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>

#include "core/Blocks.h"
#include "core/Picking.h"

BlocksPanel::BlocksPanel(dn::Document& doc, Hooks hooks, QWidget* parent) : QWidget(parent), m_doc(doc), m_hooks(std::move(hooks))
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(4);
    auto* title = new QLabel(qtr("Blocks"), this);
    title->setStyleSheet(QStringLiteral("font-weight: bold;"));
    v->addWidget(title);
    m_list = new QTreeWidget(this);
    m_list->setColumnCount(2);
    m_list->setHeaderLabels({qtr("Name"), qtr("Instances")});
    m_list->setRootIsDecorated(false);
    m_list->setIconSize(QSize(40, 40));
    m_list->header()->setStretchLastSection(false);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_list->setToolTip(qtr("Double-click a block to select its instances"));
    v->addWidget(m_list, 1);
    connect(m_list, &QTreeWidget::itemDoubleClicked, this, [this] { selectInstances(); });

    auto* row1 = new QHBoxLayout;
    auto* row2 = new QHBoxLayout;
    auto button = [this](QHBoxLayout* row, const QString& text, const QString& tip, void (BlocksPanel::*f)()) {
        auto* b = new QPushButton(text, this);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, [this, f] { (this->*f)(); });
        row->addWidget(b);
    };
    button(row1, qtr("Insert"), qtr("Place an instance of the block (Insert)"), &BlocksPanel::insertChosen);
    button(row1, qtr("Select"), qtr("Select the block's instances (BlockInstances)"), &BlocksPanel::selectInstances);
    button(row1, qtr("Edit"), qtr("Edit the block in place (BlockEdit)"), &BlocksPanel::editChosen);
    button(row2, qtr("Rename"), qtr("Give the block another name"), &BlocksPanel::renameChosen);
    button(row2, qtr("Delete"), qtr("Delete the block and its instances"), &BlocksPanel::deleteChosen);
    row2->addStretch(1);
    v->addLayout(row1);
    v->addLayout(row2);
    refresh();
}

void BlocksPanel::refresh()
{
    // The list only changes with the block table or the objects (instances counted).
    if (m_shownVersion == m_doc.blocksVersion() && m_shownObjects == m_doc.objects().size()) return;
    // Card PERF-DWG: the same blocks, only objects added or deleted: the counts in the rows changed, the list is kept
    // (rebuilding a list of hundreds of blocks at every delete or undo took a second).
    const bool sameBlocks = m_shownVersion == m_doc.blocksVersion() && m_list->topLevelItemCount() == int(m_doc.blocks().size());
    m_shownVersion = m_doc.blocksVersion();
    m_shownObjects = m_doc.objects().size();
    const QString was = m_list->currentItem() ? m_list->currentItem()->text(0) : QString();
    if (!sameBlocks) m_list->clear();
    // Card PERF-DWG: every block's instances and uses inside other blocks counted in one pass (not one per block).
    auto less = [](const ON_UUID& a, const ON_UUID& b) { return ON_UuidCompare(a, b) < 0; };
    std::map<ON_UUID, int, decltype(less)> instances(less), nestedUses(less);
    for (const dn::Object& o : m_doc.objects())
        if (const auto* r = ON_InstanceRef::Cast(o.geometry.get())) ++instances[r->m_instance_definition_uuid];
    for (const dn::BlockDefinition& b : m_doc.blocks())
        for (const dn::BlockMember& m : b.members)
            if (const auto* r = ON_InstanceRef::Cast(m.object.geometry.get())) ++nestedUses[r->m_instance_definition_uuid];
    int row = 0;
    for (const dn::BlockDefinition& b : m_doc.blocks()) {
        QTreeWidgetItem* item = sameBlocks ? m_list->topLevelItem(row) : new QTreeWidgetItem(m_list);
        ++row;
        const QString name = QString::fromStdString(b.name);
        const auto in = instances.find(b.id);
        const auto ne = nestedUses.find(b.id);
        const int n = in == instances.end() ? 0 : in->second, nested = ne == nestedUses.end() ? 0 : ne->second;
        QString tip = qtr("%1: %2 objects, %3 instances", name, b.members.size(), n);
        if (nested) tip += qtr(", used %1 times inside other blocks", nested);
        if (!b.linkedFile.empty()) tip += qtr("\nLinked to %1", QString::fromStdString(b.linkedFile));
        if (sameBlocks) {
            if (item->text(1) != QString::number(n)) item->setText(1, QString::number(n));
            if (item->toolTip(0) != tip) item->setToolTip(0, tip);
            continue;
        }
        item->setText(0, name);
        item->setText(1, QString::number(n));
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        item->setToolTip(0, tip);
        item->setIcon(0, QIcon(thumbnail(m_doc, b.id, 80)));
        if (name == was) m_list->setCurrentItem(item);
    }
    if (!m_list->currentItem() && m_list->topLevelItemCount()) m_list->setCurrentItem(m_list->topLevelItem(0));
}

int BlocksPanel::rowCount() const { return m_list->topLevelItemCount(); }
QString BlocksPanel::rowName(int row) const { return m_list->topLevelItem(row) ? m_list->topLevelItem(row)->text(0) : QString(); }
QString BlocksPanel::rowCountText(int row) const { return m_list->topLevelItem(row) ? m_list->topLevelItem(row)->text(1) : QString(); }
void BlocksPanel::selectRow(int row)
{
    if (auto* it = m_list->topLevelItem(row)) m_list->setCurrentItem(it);
}

const dn::BlockDefinition* BlocksPanel::chosen() const
{
    const QTreeWidgetItem* it = m_list->currentItem();
    return it ? m_doc.blockNamed(it->text(0).toStdString()) : nullptr;
}

void BlocksPanel::insertChosen()
{
    if (const dn::BlockDefinition* b = chosen(); b && m_hooks.run) m_hooks.run(QStringLiteral("Insert"), QString::fromStdString(b->name));
}

void BlocksPanel::selectInstances()
{
    if (const dn::BlockDefinition* b = chosen(); b && m_hooks.run)
        m_hooks.run(QStringLiteral("BlockInstances"), QStringLiteral("\"%1\"").arg(QString::fromStdString(b->name)));
}

void BlocksPanel::editChosen()
{
    const dn::BlockDefinition* b = chosen();
    if (!b || !m_hooks.run) return;
    const auto ids = dn::blockInstances(m_doc, b->id);
    if (ids.empty()) {
        if (m_hooks.say) m_hooks.say(qtr("Block \"%1\" has no instance to edit it at; insert one first.", QString::fromStdString(b->name)));
        return;
    }
    m_doc.setSelection({ids.front()});
    m_hooks.run(QStringLiteral("BlockEdit"), QString());
}

void BlocksPanel::renameChosen()
{
    const dn::BlockDefinition* b = chosen();
    if (!b || !m_hooks.askName) return;
    const ON_UUID id = b->id;
    const QString name = m_hooks.askName(QString::fromStdString(b->name)).trimmed();
    if (name.isEmpty() || name == QString::fromStdString(b->name)) return;
    std::string why;
    m_doc.beginUndo("Rename block");
    const bool ok = dn::renameBlock(m_doc, id, name.toStdString(), &why);
    m_doc.endUndo();
    if (!ok && m_hooks.say) m_hooks.say(QString::fromStdString(why));
    refresh();
}

void BlocksPanel::deleteChosen()
{
    const dn::BlockDefinition* b = chosen();
    if (!b) return;
    const ON_UUID id = b->id;
    const QString name = QString::fromStdString(b->name);
    const int n = int(dn::blockInstances(m_doc, id).size());
    if (m_hooks.confirmDelete && !m_hooks.confirmDelete(name, n)) return;
    std::string why;
    m_doc.beginUndo("Delete block");
    const bool ok = dn::deleteBlock(m_doc, id, &why);
    m_doc.endUndo();
    if (m_hooks.say) m_hooks.say(ok ? qtr("Block \"%1\" deleted, with %2 instances.", name, n) : QString::fromStdString(why));
    refresh();
}

QPixmap BlocksPanel::thumbnail(const dn::Document& doc, const ON_UUID& block, int size)
{
    dn::Object probe;
    auto ref = std::make_shared<ON_InstanceRef>();
    ref->m_instance_definition_uuid = block;
    probe.geometry = ref;
    probe.layer = doc.currentLayer();
    // Kept while the block's members are the same (an opened DWG has hundreds of blocks, redrawn on every refresh).
    static QHash<QString, QPixmap> cache;
    char idText[48] = {};
    ON_UuidToString(block, idText);
    const QString key = QStringLiteral("%1/%2/%3").arg(QString::fromLatin1(idText)).arg(qulonglong(dn::blockContentMark(doc, probe))).arg(size);
    if (auto it = cache.constFind(key); it != cache.constEnd()) return *it;
    if (cache.size() > 2000) cache.clear();
    QPixmap pm(size, size);
    pm.fill(QColor(250, 250, 250));
    // Seen from the south-west, above (the Perspective view's way round), flat.
    const ON_3dVector right(0.7071, -0.7071, 0), up(-0.4082, -0.4082, 0.8165);
    std::vector<std::pair<QColor, std::vector<QPointF>>> lines;
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    // A thumbnail needs no more than a few thousand pieces to read (huge nested blocks are cut short).
    int pieces = 0;
    for (const dn::BlockPiece& p : dn::blockPieces(doc, probe)) {
        if (++pieces > 3000) break;
        const auto wire = dn::cachedWire(p.geometry);
        if (!wire) continue;
        for (const auto& w : *wire) {
            std::vector<QPointF> pts;
            for (ON_3dPoint q : w.pts) {
                q.Transform(p.xf);
                const ON_3dVector v(q);
                const QPointF s(v * right, -(v * up));
                x0 = std::min(x0, s.x()), y0 = std::min(y0, s.y()), x1 = std::max(x1, s.x()), y1 = std::max(y1, s.y());
                pts.push_back(s);
            }
            lines.emplace_back(QColor(p.color.Red(), p.color.Green(), p.color.Blue()), std::move(pts));
        }
    }
    if (lines.empty()) {
        cache.insert(key, pm);
        return pm;
    }
    const double span = std::max({x1 - x0, y1 - y0, 1e-9});
    const double k = (size - 8) / span;
    const QPointF c((x0 + x1) / 2, (y0 + y1) / 2);
    QPainter painter(&pm);
    painter.setRenderHint(QPainter::Antialiasing);
    for (auto& [colour, pts] : lines) {
        QPainterPath path;
        for (size_t i = 0; i < pts.size(); ++i) {
            const QPointF s = (pts[i] - c) * k + QPointF(size / 2.0, size / 2.0);
            if (i == 0) path.moveTo(s);
            else path.lineTo(s);
        }
        painter.setPen(QPen(colour, 1.2));
        painter.drawPath(path);
    }
    painter.setPen(QColor(200, 200, 200));
    painter.drawRect(0, 0, size - 1, size - 1);
    painter.end();
    cache.insert(key, pm);
    return pm;
}
