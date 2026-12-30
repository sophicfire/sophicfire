// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "LayersPanel.h"

#include <QActionGroup>
#include <QColorDialog>
#include <QCursor>
#include <QEvent>
#include <QKeyEvent>
#include <QWidgetAction>
#include <functional>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QShortcut>
#include <QPainter>
#include <QSettings>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "PlaceholderIcon.h"
#include "LinetypeLook.h"
#include "Language.h"
#include "core/LayerTools.h"
#include "core/LayerNames.h"
#include "core/Linetypes.h"

#include <QTreeWidgetItemIterator>
#include <algorithm>
#include <iterator>

namespace {

QIcon swatch(const ON_Color& c)
{
    QPixmap pm(12, 12);
    pm.fill(QColor(c.Red(), c.Green(), c.Blue()));
    QPainter p(&pm);
    p.setPen(QColor(60, 60, 60));
    p.drawRect(0, 0, 11, 11);
    return QIcon(pm);
}

QString text(const std::string& s) { return QString::fromStdString(s); }

QIcon linetypeIcon(const ON_Linetype* lt) { return QIcon(LinetypeLook::pixmap(lt, 28, 0.5)); }
QString linetypeName(const ON_Linetype* lt) { return LinetypeLook::name(lt); }

// A padlock: closed and dark when locked, its shackle open and light grey when not (easier to tell apart
// at list size than the two padlock emoji).
QIcon padlock(bool locked)
{
    const qreal r = 2;  // drawn at twice the size for sharp edges on retina screens
    QPixmap pm(int(14 * r), int(14 * r));
    pm.setDevicePixelRatio(r);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor ink = locked ? QColor(60, 62, 68) : QColor(175, 178, 184);
    p.setPen(QPen(ink, 1.6));
    p.setBrush(Qt::NoBrush);
    // Shackle: closed sits on the body; open is lifted and swung to the right.
    if (locked) p.drawArc(QRectF(3.5, 1.5, 7, 8), 0, 180 * 16);
    else p.drawArc(QRectF(6.5, 0.5, 7, 8), 0, 180 * 16);
    if (locked) {
        p.drawLine(QPointF(3.5, 5.5), QPointF(3.5, 7));
        p.drawLine(QPointF(10.5, 5.5), QPointF(10.5, 7));
    } else {
        p.drawLine(QPointF(13.5, 4.5), QPointF(13.5, 5.5));
        p.drawLine(QPointF(6.5, 4.5), QPointF(6.5, 7));
    }
    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    p.drawRoundedRect(QRectF(2, 7, 10, 6.5), 1.5, 1.5);
    return QIcon(pm);
}

// The On column's bulb: the system's emoji on the Mac and Windows. On Linux the emoji font may be missing, or be one
// that is not drawn here (the column was then empty), so the bulb is drawn.
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
constexpr bool kDrawnBulb = false;
#else
constexpr bool kDrawnBulb = true;
#endif
QIcon bulb(bool on)
{
    const qreal r = 2;
    QPixmap pm(int(14 * r), int(14 * r));
    pm.setDevicePixelRatio(r);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(on ? QColor(150, 105, 10) : QColor(175, 178, 184), 1.1));
    p.setBrush(on ? QBrush(QColor(255, 205, 60)) : QBrush(Qt::NoBrush));
    p.drawEllipse(QRectF(2.5, 0.8, 9, 9));
    p.setPen(QPen(on ? QColor(90, 92, 98) : QColor(175, 178, 184), 1.3));
    p.drawLine(QPointF(5, 11.2), QPointF(9, 11.2));
    p.drawLine(QPointF(5.7, 13), QPointF(8.3, 13));
    return QIcon(pm);
}

}  // namespace

LayersPanel::LayersPanel(dn::Document& doc, std::function<void(const QString&)> say, QWidget* parent)
    : QWidget(parent), m_doc(doc), m_say(std::move(say))
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 4, 4, 4);
    auto* title = new QLabel(qtr("Layers"), this);
    title->setStyleSheet(QStringLiteral("color: #555; font-size: 14px;"));
    v->addWidget(title);

    auto* tools = new QHBoxLayout;
    // Every button has DNURBS's own icon (docs/图标规范.md); card B-B (docs/commands/buttons_finish.md) made the last seven
    // work: New Sublayer, Move Up, Move Down, Move To Parent (commands too), and the Filter, Columns and Options menus.
    struct ButtonDef {
        const char* name;
        const char* icon;
        QString tip;
        std::function<void()> click;
        std::function<void(QMenu*)> menu;  // a button that opens a menu (filled each time it opens)
    };
    const std::vector<ButtonDef> defs = {
        {"NewLayer", "layer.new", qtr("New layer"), [this] { newLayer(); }, {}},
        {"NewSublayer", "edit.new_sublayer", qtr("New sublayer (NewSublayer: a new layer inside the picked layer)"),
         [this] { newSublayer(); }, {}},
        {"DeleteLayer", "layer.delete", qtr("Delete the selected layers and their sublayers (asks first when objects are on them)"),
         [this] { deleteSelectedLayers(); }, {}},
        {"DuplicateLayer", "edit.dup_layer", qtr("Duplicate layer (DupLayer: with its sublayers and objects)"),
         [this] {
             if (m_run && selectedLayer() >= 0) m_run(QStringLiteral("DupLayer"), fullName(selectedLayer()));
         },
         {}},
        {"MoveUp", "edit.move_layer_up", qtr("Move the layer up (MoveLayerUp: one place among the layers beside it)"),
         [this] { moveSelected(-1); }, {}},
        {"MoveDown", "edit.move_layer_down", qtr("Move the layer down (MoveLayerDown: one place among the layers beside it)"),
         [this] { moveSelected(1); }, {}},
        {"MoveToParent", "edit.move_layer_to_parent",
         qtr("Move the layer out of its parent (MoveLayerToParent: one level up, right after the parent)"),
         [this] { moveSelectedToParent(); }, {}},
        {"Filter", "panel.layers_filter", qtr("Filter: show only some layers (on, off, locked, with objects ...)"), {},
         [this](QMenu* m) { fillFilterMenu(m); }},
        {"Columns", "panel.layers_columns", qtr("Columns: show or hide the list's columns"), {},
         [this](QMenu* m) { fillColumnsMenu(m); }},
        {"Options", "panel.layers_options", qtr("Options: expand or fold the layers, go to the current layer, layer states"), {},
         [this](QMenu* m) { fillOptionsMenu(m); }},
    };
    for (const ButtonDef& d : defs) {
        const QString n = QString::fromLatin1(d.name);
        auto* b = new QToolButton(this);
        b->setObjectName(n);
        b->setIcon(PlaceholderIcon::forCommand(QString::fromLatin1(d.icon), n, true));
        b->setIconSize(QSize(18, 18));
        b->setAutoRaise(true);
        b->setToolTip(d.tip);
        if (d.click) connect(b, &QToolButton::clicked, this, d.click);
        if (d.menu) {
            auto* menu = new QMenu(b);
            const auto fill = d.menu;
            connect(menu, &QMenu::aboutToShow, this, [menu, fill] {
                menu->clear();
                fill(menu);
            });
            b->setMenu(menu);
            b->setPopupMode(QToolButton::InstantPopup);
            b->setStyleSheet(QStringLiteral("QToolButton::menu-indicator { image: none; width: 0; }"));
        }
        m_buttons.push_back(b);
        tools->addWidget(b);
    }
    tools->addStretch(1);
    v->addLayout(tools);

    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(qtr("Search"));
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::textChanged, this, [this] { filter(); });
    v->addWidget(m_search);

    m_tree = new QTreeWidget(this);
    m_tree->setColumnCount(6);
    m_tree->setHeaderLabels({qtr("Layer"), QString(), QString(), QString(), QString(), QString()});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 6; ++c) m_tree->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    m_tree->setIconSize(QSize(28, 12));
    m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);  // HighlightObjectLayers picks several
    // Folded layers stay folded when the list is built again (card B-B: Options > Fold All).
    connect(m_tree, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem* it) {
        if (!m_building) m_folded.insert(it->text(Name).toStdString());
    });
    connect(m_tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* it) {
        if (!m_building) m_folded.erase(it->text(Name).toStdString());
    });
    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it, int col) {
        if (col != Name) clicked(layerOf(it), col);
    });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int col) {
        if (col == Name) m_tree->editItem(it, Name);
        else clicked(layerOf(it), Current);  // double-click elsewhere in the row: make it current
    });
    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it, int col) {
        if (m_building || col != Name) return;
        const int i = layerOf(it);
        if (i < 0) return;
        dn::Layer l = m_doc.layers()[size_t(i)];
        l.name = it->text(Name).trimmed().toStdString();
        std::string why;
        bool ok = true;
        edit([&] { ok = m_doc.setLayer(i, l, &why); });
        if (!ok) {
            m_say(QString::fromStdString(why));
            m_shown.clear();  // put the old name back
            refresh();
        }
    });
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        auto* it = m_tree->itemAt(at);
        if (!it) return;
        const int i = layerOf(it);
        QMenu menu(this);
        menu.addAction(qtr("Select Objects"), this, [this, i] { selectObjectsOn(i); });
        menu.addAction(qtr("Change Object Layer"), this, [this, i] {
            const auto sel = m_doc.selected();
            if (sel.empty()) {
                m_say(qtr("Select the objects first, then change their layer."));
                return;
            }
            edit([&] {
                for (dn::ObjectId id : sel) m_doc.setObjectLayer(id, i);
            });
            m_say(qtr("%1 objects moved to %2.", sel.size(), text(m_doc.layers()[size_t(i)].name)));
        });
        // The row clicked joins the selection if it was not in it; then the selected layers go (修正 2026-11-19).
        menu.addAction(qtr("Delete Layers"), this, [this, it] {
            if (!it->isSelected()) {
                m_tree->clearSelection();
                it->setSelected(true);
            }
            deleteSelectedLayers();
        });
        if (m_run) {
            // docs/commands/layer_tools.md: the layer tools on this row's layer.
            menu.addSeparator();
            const QString name = fullName(i);
            menu.addAction(qtr("Duplicate Layer"), this, [this, name] { m_run(QStringLiteral("DupLayer"), name); });
            menu.addAction(qtr("One Layer On"), this, [this, name] { m_run(QStringLiteral("OneLayerOn"), name); });
            menu.addAction(qtr("One Layer Off"), this, [this, name] { m_run(QStringLiteral("OneLayerOff"), name); });
            menu.addSeparator();
            menu.addAction(qtr("Layer States…"), this, [this] { m_run(QStringLiteral("LayerStateManager"), {}); });
        }
        menu.exec(m_tree->viewport()->mapToGlobal(at));
    });
    // Delete or Backspace while the list has the keys: the selected layers (修正 2026-11-19). Taken in eventFilter, not
    // as a shortcut: a shortcut of the list beside the window's Delete shortcut made the key ambiguous, and Qt then ran
    // neither (修正 2026-11-23: after Select Objects, Delete did nothing).
    m_tree->installEventFilter(this);
    v->addWidget(m_tree, 1);
    refresh();
}

void LayersPanel::edit(const std::function<void()>& change)
{
    // Inside a running command the change is part of its step; otherwise it is a step of its own.
    const bool own = !m_doc.recording();
    if (own) m_doc.beginUndo("Layer");
    change();
    if (own) m_doc.endUndo();
}

int LayersPanel::layerOf(const QTreeWidgetItem* item) const
{
    return item ? item->data(Name, Qt::UserRole).toInt() : -1;
}

void LayersPanel::clicked(int i, int column)
{
    if (i < 0 || i >= int(m_doc.layers().size())) return;
    dn::Layer l = m_doc.layers()[size_t(i)];
    std::string why;
    bool ok = true;
    switch (column) {
    case Current:
        edit([&] { m_doc.setCurrentLayer(i); });
        return;
    case On:
        l.visible = !l.visible;
        edit([&] { ok = m_doc.setLayer(i, l, &why); });
        break;
    case Lock:
        l.locked = !l.locked;
        edit([&] { ok = m_doc.setLayer(i, l, &why); });
        break;
    case Colour: {
        const QColor c = QColorDialog::getColor(QColor(l.color.Red(), l.color.Green(), l.color.Blue()), this,
                                                qtr("Layer colour"));
        if (!c.isValid()) return;
        l.color = ON_Color(c.red(), c.green(), c.blue());
        edit([&] { ok = m_doc.setLayer(i, l, &why); });
        break;
    }
    case Linetype: {
        // The document's linetypes to choose from (docs/commands/linetypes.md, item 3); -1 (no linetype) draws solid.
        const auto& table = m_doc.linetypes();
        std::vector<LinetypeLook::Choice> choices{{QStringLiteral("Continuous"), -1, nullptr}};
        for (int k = 0; k < int(table.size()); ++k)
            if (!ON_wString::EqualOrdinal(table[size_t(k)].Name(), ON_wString(L"Continuous"), true))
                choices.push_back({linetypeName(&table[size_t(k)]), k, &table[size_t(k)]});
        const bool solid = l.linetype < 0 || linetypeName(&table[size_t(l.linetype)]) == QStringLiteral("Continuous");
        const auto picked = LinetypeLook::choose(this, choices, solid ? -1 : l.linetype);
        const int chosen = picked ? *picked : -2;
        if (chosen == -2 || chosen == l.linetype) return;
        l.linetype = chosen;
        edit([&] { ok = m_doc.setLayer(i, l, &why); });
        break;
    }
    default:
        return;
    }
    if (!ok) m_say(QString::fromStdString(why));
}

void LayersPanel::newLayer()
{
    edit([&] {
        const int i = m_doc.addLayer(m_doc.newLayer());
        m_doc.setCurrentLayer(i);
    });
}

void LayersPanel::deleteLayer(int i)
{
    std::string why;
    bool ok = true;
    edit([&] { ok = m_doc.deleteLayer(i, &why); });
    if (!ok) m_say(QString::fromStdString(why));
}

static bool plainDeleteKey(const QEvent* event)
{
    if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) return false;
    const auto* ke = static_cast<const QKeyEvent*>(event);
    return (ke->key() == Qt::Key_Delete || ke->key() == Qt::Key_Backspace) && ke->modifiers() == Qt::NoModifier;
}

bool LayersPanel::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_tree && plainDeleteKey(event)) {
        event->accept();  // ShortcutOverride accepted: the key comes to the list, the window's shortcut stays out
        if (event->type() == QEvent::KeyPress) deleteSelectedLayers();
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

void LayersPanel::selectObjectsOn(int layer)
{
    std::vector<dn::ObjectId> ids;
    for (const auto& o : m_doc.objects())
        if (o.layer == layer && m_doc.isSelectable(o)) ids.push_back(o.id);
    m_doc.setSelection(ids);
    m_say(qtr("%1 objects selected.", ids.size()));
    if (m_objectsSelected) m_objectsSelected();
}

void LayersPanel::deleteSelectedLayers()
{
    std::vector<int> chosen;
    for (QTreeWidgetItem* it : m_tree->selectedItems())
        if (const int i = layerOf(it); i >= 0) chosen.push_back(i);
    if (chosen.empty())
        if (const int i = layerOf(m_tree->currentItem()); i >= 0) chosen.push_back(i);
    if (chosen.empty()) return;
    std::vector<std::string> kept;
    const std::vector<int> going = dn::layersToDelete(m_doc, chosen, &kept);
    if (going.empty()) {
        m_say(qtr("Not deleted: %1.").arg(QString::fromStdString(kept.empty() ? std::string() : kept.front())));
        return;
    }
    // Objects on them: deleted with them only when the user says so (one undo step brings all back).
    const int objects = dn::objectsOnLayers(m_doc, going);
    if (objects > 0) {
        const auto answer = QMessageBox::question(
            this, qtr("Delete Layers"),
            qtr("%1 layers (with their sublayers) hold %2 objects.\n\nDelete the objects with the layers? (Undo brings them back.)")
                .arg(going.size())
                .arg(objects),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes);
        if (answer != QMessageBox::Yes) return;
    }
    dn::DeletedLayers done;
    edit([&] { done = dn::deleteLayers(m_doc, chosen, objects > 0); });
    QString text = done.objects > 0 ? qtr("%1 layers deleted with %2 objects.").arg(done.layers).arg(done.objects)
                                    : qtr("%1 layers deleted.").arg(done.layers);
    for (const std::string& k : done.kept) text += QLatin1Char(' ') + qtr("Kept %1.").arg(QString::fromStdString(k));
    m_say(text);
}

QString LayersPanel::fullName(int i) const { return QString::fromStdString(dn::layerFullName(m_doc, i)); }

int LayersPanel::selectedLayer() const
{
    const int i = layerOf(m_tree->currentItem());
    return i >= 0 && i < int(m_doc.layers().size()) ? i : -1;
}

void LayersPanel::highlightLayers(const std::vector<int>& layers)
{
    refresh();
    std::vector<QTreeWidgetItem*> rows;
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if (std::find(layers.begin(), layers.end(), layerOf(*it)) != layers.end()) rows.push_back(*it);
    if (std::any_of(rows.begin(), rows.end(), [](QTreeWidgetItem* r) { return r->isHidden(); })) m_search->clear();
    m_tree->clearSelection();
    for (QTreeWidgetItem* r : rows) {
        for (QTreeWidgetItem* p = r->parent(); p; p = p->parent()) p->setExpanded(true);
        r->setSelected(true);
    }
    if (rows.empty()) return;
    m_tree->setCurrentItem(rows.front(), Name, QItemSelectionModel::NoUpdate);
    m_tree->scrollToItem(rows.front());
}

void LayersPanel::refresh()
{
    if (m_doc.layers() == m_shown && m_doc.currentLayer() == m_shownCurrent) {
        // Objects added or deleted change what these filters show.
        if (m_filter == Filter::WithObjects || m_filter == Filter::Empty) filter();
        return;
    }
    rebuild();
}

void LayersPanel::rebuild()
{
    m_building = true;
    // The picked row is kept by the layer's name (names are unique): moving a layer changes the indices.
    const int keepShown = layerOf(m_tree->currentItem());
    const std::string keepName = keepShown >= 0 && keepShown < int(m_shown.size()) ? m_shown[size_t(keepShown)].name : std::string();
    int keep = -1;
    for (int i = 0; i < int(m_doc.layers().size()); ++i)
        if (!keepName.empty() && m_doc.layers()[size_t(i)].name == keepName) keep = i;
    m_tree->clear();
    const auto& layers = m_doc.layers();
    std::vector<QTreeWidgetItem*> items(layers.size(), nullptr);
    // Parents before their sublayers (a parent may come later in the list).
    std::function<QTreeWidgetItem*(int)> itemFor = [&](int i) -> QTreeWidgetItem* {
        if (items[size_t(i)]) return items[size_t(i)];
        const dn::Layer& l = layers[size_t(i)];
        const int p = l.parent;
        QTreeWidgetItem* it = p >= 0 && p < int(layers.size()) && p != i ? new QTreeWidgetItem(itemFor(p)) : new QTreeWidgetItem(m_tree);
        items[size_t(i)] = it;
        it->setData(Name, Qt::UserRole, i);
        it->setText(Name, text(l.name));
        it->setFlags(it->flags() | Qt::ItemIsEditable);
        it->setText(Current, i == m_doc.currentLayer() ? QStringLiteral("✓") : QString());
        if (kDrawnBulb) it->setIcon(On, bulb(l.visible));
        else it->setText(On, l.visible ? QStringLiteral("💡") : QStringLiteral("○"));
        it->setData(On, Qt::UserRole, l.visible);
        it->setIcon(Lock, padlock(l.locked));
        it->setData(Lock, Qt::UserRole, l.locked);
        it->setIcon(Colour, swatch(l.color));
        it->setToolTip(On, l.visible ? qtr("On (click to turn off)") : qtr("Off (click to turn on)"));
        it->setToolTip(Lock, l.locked ? qtr("Locked (click to unlock)") : qtr("Unlocked (click to lock)"));
        it->setToolTip(Colour, qtr("Click to change the colour"));
        {
            const ON_Linetype* lt = l.linetype >= 0 && l.linetype < int(m_doc.linetypes().size()) ? &m_doc.linetypes()[size_t(l.linetype)] : nullptr;
            it->setIcon(Linetype, linetypeIcon(lt));
            it->setToolTip(Linetype, qtr("%1 (click to change the linetype)", linetypeName(lt)));
        }
        // Shown greyed when a parent turns it off.
        if (!m_doc.layerShown(i) && l.visible) it->setForeground(Name, QColor(150, 150, 150));
        if (i == m_doc.currentLayer()) {
            QFont f = it->font(Name);
            f.setBold(true);
            it->setFont(Name, f);
        }
        return it;
    };
    for (int i = 0; i < int(layers.size()); ++i) itemFor(i);
    m_tree->expandAll();
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if (m_folded.count((*it)->text(Name).toStdString())) (*it)->setExpanded(false);
    if (keep >= 0 && keep < int(items.size())) m_tree->setCurrentItem(items[size_t(keep)]);
    m_shown = layers;
    m_shownCurrent = m_doc.currentLayer();
    m_building = false;
    filter();
}

void LayersPanel::filter()
{
    const QString q = m_search->text().trimmed();
    // A row is shown when its name matches the search and it passes the filter, or one of its sublayers does.
    std::function<bool(QTreeWidgetItem*)> show = [&](QTreeWidgetItem* it) {
        bool any = (q.isEmpty() || it->text(Name).contains(q, Qt::CaseInsensitive)) && passesFilter(layerOf(it));
        for (int k = 0; k < it->childCount(); ++k) any = show(it->child(k)) || any;
        it->setHidden(!any);
        return any;
    };
    for (int k = 0; k < m_tree->topLevelItemCount(); ++k) show(m_tree->topLevelItem(k));
}

bool LayersPanel::passesFilter(int i) const
{
    if (i < 0 || i >= int(m_doc.layers().size())) return false;
    const dn::Layer& l = m_doc.layers()[size_t(i)];
    switch (m_filter) {
    case Filter::All: return true;
    case Filter::On: return l.visible;
    case Filter::Off: return !l.visible;
    case Filter::Locked: return l.locked;
    case Filter::Unlocked: return !l.locked;
    case Filter::WithObjects: return m_doc.objectsOnLayer(i) > 0;
    case Filter::Empty: return m_doc.objectsOnLayer(i) == 0;
    case Filter::Current: return i == m_doc.currentLayer();
    }
    return true;
}

void LayersPanel::setFilter(Filter f)
{
    m_filter = f;
    filter();
    // The button shows that a filter is on.
    for (QToolButton* b : m_buttons)
        if (b->objectName() == u"Filter") {
            b->setCheckable(true);
            b->setChecked(f != Filter::All);
        }
    if (m_choicesChanged) m_choicesChanged();
}

void LayersPanel::fillFilterMenu(QMenu* menu)
{
    const std::pair<Filter, QString> choices[] = {
        {Filter::All, qtr("All layers")},          {Filter::On, qtr("Layers that are on")},
        {Filter::Off, qtr("Layers that are off")}, {Filter::Locked, qtr("Locked layers")},
        {Filter::Unlocked, qtr("Unlocked layers")}, {Filter::WithObjects, qtr("Layers with objects")},
        {Filter::Empty, qtr("Empty layers")},       {Filter::Current, qtr("The current layer")},
    };
    auto* group = new QActionGroup(menu);
    for (const auto& [f, label] : choices) {
        QAction* a = menu->addAction(label, this, [this, f] { setFilter(f); });
        a->setCheckable(true);
        a->setChecked(f == m_filter);
        group->addAction(a);
        if (f == Filter::All) menu->addSeparator();
    }
}

void LayersPanel::setColumnShown(int column, bool shown)
{
    if (column <= Name || column > Linetype) return;  // the name always shows
    m_tree->setColumnHidden(column, !shown);
    if (m_choicesChanged) m_choicesChanged();
}

namespace {
// Card 36C: the names the choices are kept under in the settings (stable, not translated).
const char* const kFilterNames[] = {"All", "On", "Off", "Locked", "Unlocked", "WithObjects", "Empty", "Current"};
const char* const kColumnNames[] = {"Name", "Current", "On", "Lock", "Colour", "Linetype"};
}  // namespace

void LayersPanel::restoreChoices(const QSettings& s)
{
    // Set without telling the window (nothing new to write back).
    const auto changed = std::move(m_choicesChanged);
    m_choicesChanged = nullptr;
    const QString f = s.value(QStringLiteral("layers/filter")).toString();
    for (int i = 0; i < int(std::size(kFilterNames)); ++i)
        if (f == QLatin1String(kFilterNames[i])) setFilter(Filter(i));
    if (s.contains(QStringLiteral("layers/hiddenColumns"))) {
        const QStringList hidden = s.value(QStringLiteral("layers/hiddenColumns")).toStringList();
        for (int c = Current; c <= Linetype; ++c) setColumnShown(c, !hidden.contains(QLatin1String(kColumnNames[c])));
    }
    m_choicesChanged = changed;
}

void LayersPanel::saveChoices(QSettings& s) const
{
    s.setValue(QStringLiteral("layers/filter"), QLatin1String(kFilterNames[int(m_filter)]));
    QStringList hidden;
    for (int c = Current; c <= Linetype; ++c)
        if (!columnShown(c)) hidden << QLatin1String(kColumnNames[c]);
    s.setValue(QStringLiteral("layers/hiddenColumns"), hidden);
}

bool LayersPanel::columnShown(int column) const { return !m_tree->isColumnHidden(column); }

void LayersPanel::fillColumnsMenu(QMenu* menu)
{
    const std::pair<int, QString> columns[] = {{Current, qtr("Current (✓)")}, {On, qtr("On / Off")}, {Lock, qtr("Lock")},
                                               {Colour, qtr("Colour")},        {Linetype, qtr("Linetype")}};
    for (const auto& [c, label] : columns) {
        QAction* a = menu->addAction(label, this, [this, c = c](bool on) { setColumnShown(c, on); });
        a->setCheckable(true);
        a->setChecked(columnShown(c));
    }
    menu->addSeparator();
    menu->addAction(qtr("Show All Columns"), this, [this] {
        for (int c = Current; c <= Linetype; ++c) setColumnShown(c, true);
    });
}

void LayersPanel::expandAllLayers(bool expand)
{
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if ((*it)->childCount() > 0) (*it)->setExpanded(expand);
}

void LayersPanel::showCurrentLayer()
{
    const int cur = m_doc.currentLayer();
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if (layerOf(*it) == cur) {
            if ((*it)->isHidden()) {  // the search or the filter hid it: both cleared
                m_search->clear();
                setFilter(Filter::All);
            }
            for (QTreeWidgetItem* p = (*it)->parent(); p; p = p->parent()) p->setExpanded(true);
            m_tree->clearSelection();
            m_tree->setCurrentItem(*it, Name);
            m_tree->scrollToItem(*it);
            return;
        }
}

void LayersPanel::fillOptionsMenu(QMenu* menu)
{
    menu->addAction(qtr("Expand All Layers"), this, [this] { expandAllLayers(true); });
    menu->addAction(qtr("Fold All Layers"), this, [this] { expandAllLayers(false); });
    menu->addAction(qtr("Go to the Current Layer"), this, [this] { showCurrentLayer(); });
    menu->addSeparator();
    menu->addAction(qtr("Clear Search and Filter"), this, [this] {
        m_search->clear();
        setFilter(Filter::All);
    });
    if (m_run) {
        menu->addSeparator();
        menu->addAction(qtr("Layer States…"), this, [this] { m_run(QStringLiteral("LayerStateManager"), {}); });
    }
}

int LayersPanel::buttonsNotWorking() const
{
    return int(std::count_if(m_buttons.begin(), m_buttons.end(), [](const QToolButton* b) { return !b->isEnabled(); }));
}

namespace {
// The layer picked in the list, else the current one.
int targetLayer(const LayersPanel& p, const dn::Document& doc) { return p.selectedLayer() >= 0 ? p.selectedLayer() : doc.currentLayer(); }
}  // namespace

void LayersPanel::runOrDo(const QString& command, const std::function<void()>& here)
{
    const int i = targetLayer(*this, m_doc);
    if (i < 0) return;
    if (m_run) m_run(command, fullName(i));
    else here();
    refresh();
}

void LayersPanel::newSublayer()
{
    const int i = targetLayer(*this, m_doc);
    const size_t before = m_doc.layers().size();
    runOrDo(QStringLiteral("NewSublayer"), [this, i] { edit([&] { dn::newSublayer(m_doc, i); }); });
    if (m_doc.layers().size() > before) showCurrentLayer();  // the new layer is current: picked, its parent opened
}

void LayersPanel::moveSelected(int step)
{
    const int i = targetLayer(*this, m_doc);
    runOrDo(step < 0 ? QStringLiteral("MoveLayerUp") : QStringLiteral("MoveLayerDown"), [this, i, step] {
        std::string why;
        bool ok = true;
        edit([&] { ok = dn::moveLayerAmongSiblings(m_doc, i, step, &why); });
        if (!ok) m_say(QString::fromStdString(why));
    });
}

void LayersPanel::moveSelectedToParent()
{
    const int i = targetLayer(*this, m_doc);
    runOrDo(QStringLiteral("MoveLayerToParent"), [this, i] {
        std::string why;
        bool ok = true;
        edit([&] { ok = dn::moveLayerToParent(m_doc, i, &why); });
        if (!ok) m_say(QString::fromStdString(why));
    });
}
