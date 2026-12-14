// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "NamedPanels.h"

#include <algorithm>

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "LinetypeLook.h"
#include "Language.h"
#include "core/NamedItems.h"

namespace {
QLabel* titleLabel(const QString& text, QWidget* parent)
{
    auto* title = new QLabel(text, parent);
    QFont f = title->font();
    f.setBold(true);
    title->setFont(f);
    return title;
}

QToolButton* button(QHBoxLayout* row, QWidget* parent, const QString& text, const QString& tip, std::function<void()> act)
{
    auto* b = new QToolButton(parent);
    b->setText(text);
    b->setToolTip(tip);
    QObject::connect(b, &QToolButton::clicked, parent, [act] { act(); });
    row->addWidget(b);
    return b;
}

QString str(const std::string& s) { return QString::fromStdString(s); }
std::string str(const QString& s) { return s.toStdString(); }
}  // namespace

// ================================================================ Named Selections / Positions / Snapshots

NamedItemsPanel::NamedItemsPanel(dn::Document& doc, Kind kind, Hooks hooks, QWidget* parent)
    : QWidget(parent), m_doc(doc), m_kind(kind), m_hooks(std::move(hooks))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    const QString titles[] = {qtr("Named Selections"), qtr("Named Positions"), qtr("Snapshots")};
    layout->addWidget(titleLabel(titles[int(kind)], this));
    auto* row = new QHBoxLayout;
    const bool sel = kind == Kind::Selections;
    button(row, this, qtr("Save"),
           sel ? qtr("Save the selected objects under a name")
               : kind == Kind::Positions ? qtr("Save where the selected objects stand, under a name")
                                         : qtr("Save a snapshot of the parts ticked below"),
           [this] { save(); });
    button(row, this, sel ? qtr("Select") : qtr("Restore"),
           sel ? qtr("Select the objects of the one picked") : qtr("Put the one picked back"),
           [this] { restore(m_list->currentRow()); });
    if (sel)
        button(row, this, qtr("Add"), qtr("Add its objects to the selection"), [this] { restore(m_list->currentRow(), true); });
    button(row, this, qtr("Update"), qtr("Save the current state in the one picked"), [this] { update(m_list->currentRow()); });
    button(row, this, qtr("Delete"), qtr("Delete the one picked"), [this] { remove(m_list->currentRow()); });
    row->addStretch(1);
    layout->addLayout(row);
    if (kind == Kind::Snapshots) {
        // What a new snapshot keeps (layers, views, positions and display modes by default).
        auto* parts = new QHBoxLayout;
        const QString names[] = {qtr("Layers"), qtr("Views"), qtr("Positions"), qtr("Display"), qtr("Selection")};
        for (int i = 0; i < 5; ++i) {
            m_part[i] = new QCheckBox(names[i], this);
            parts->addWidget(m_part[i]);
        }
        parts->addStretch(1);
        layout->addLayout(parts);
        setParts(dn::SnapshotParts());
    }
    m_list = new QListWidget(this);
    m_list->setEditTriggers(QAbstractItemView::EditKeyPressed);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    layout->addWidget(m_list, 1);
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) { restore(m_list->row(item)); });
    connect(m_list, &QWidget::customContextMenuRequested, this, &NamedItemsPanel::menuAt);
    connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (m_building) return;
        const int i = m_list->row(item);
        if (!rename(i, item->text().trimmed())) {
            const QSignalBlocker block(m_list);
            item->setText(nameAt(i));
        }
    });
    rebuild();
}

dn::SnapshotParts NamedItemsPanel::parts() const
{
    dn::SnapshotParts p;
    if (!m_part[0]) return p;
    p.layers = m_part[0]->isChecked();
    p.views = m_part[1]->isChecked();
    p.positions = m_part[2]->isChecked();
    p.display = m_part[3]->isChecked();
    p.selection = m_part[4]->isChecked();
    return p;
}

void NamedItemsPanel::setParts(const dn::SnapshotParts& p)
{
    if (!m_part[0]) return;
    m_part[0]->setChecked(p.layers);
    m_part[1]->setChecked(p.views);
    m_part[2]->setChecked(p.positions);
    m_part[3]->setChecked(p.display);
    m_part[4]->setChecked(p.selection);
}

int NamedItemsPanel::count() const
{
    const dn::NamedItems& n = m_doc.named();
    return m_kind == Kind::Selections ? int(n.selections.size()) : m_kind == Kind::Positions ? int(n.positions.size()) : int(n.snapshots.size());
}

QString NamedItemsPanel::nameAt(int i) const
{
    if (i < 0 || i >= count()) return {};
    const dn::NamedItems& n = m_doc.named();
    return str(m_kind == Kind::Selections ? n.selections[size_t(i)].name
               : m_kind == Kind::Positions ? n.positions[size_t(i)].name
                                           : n.snapshots[size_t(i)].name);
}

int NamedItemsPanel::indexOf(const QString& name) const
{
    const std::string n = str(name);
    return m_kind == Kind::Selections ? dn::namedSelectionIndex(m_doc, n)
           : m_kind == Kind::Positions ? dn::namedPositionIndex(m_doc, n)
                                       : dn::snapshotIndex(m_doc, n);
}

void NamedItemsPanel::refresh()
{
    QStringList names;
    for (int i = 0; i < count(); ++i) names << nameAt(i);
    if (names != m_shown) rebuild();
}

void NamedItemsPanel::rebuild()
{
    m_building = true;
    const int row = m_list->currentRow();
    m_list->clear();
    m_shown.clear();
    for (int i = 0; i < count(); ++i) {
        auto* item = new QListWidgetItem(nameAt(i), m_list);
        item->setFlags(item->flags() | Qt::ItemIsEditable);
        if (m_kind == Kind::Selections)
            item->setToolTip(qtr("%1 objects", m_doc.named().selections[size_t(i)].objects.size()));
        else if (m_kind == Kind::Positions)
            item->setToolTip(qtr("%1 objects", m_doc.named().positions[size_t(i)].places.size()));
        m_shown << nameAt(i);
    }
    if (row >= 0 && row < m_list->count()) m_list->setCurrentRow(row);
    m_building = false;
}

bool NamedItemsPanel::save(const QString& given)
{
    static const char* const stems[] = {"Selection", "Position", "Snapshot"};
    std::vector<std::string> used;
    for (int i = 0; i < count(); ++i) used.push_back(str(nameAt(i)));
    QString name = given.trimmed();
    if (name.isEmpty()) {
        const QString suggested = str(dn::nextFreeName(used, stems[int(m_kind)]));
        if (!m_hooks.askName) name = suggested;
        else name = m_hooks.askName(m_kind == Kind::Selections ? qtr("Save selection") : m_kind == Kind::Positions ? qtr("Save position") : qtr("Save snapshot"), suggested).trimmed();
        if (name.isEmpty()) return false;
    }
    std::string why;
    bool ok = true;
    if (m_kind == Kind::Selections) {
        ok = dn::saveNamedSelection(m_doc, str(name), m_doc.selected(), &why);
    } else if (m_kind == Kind::Positions) {
        ok = dn::saveNamedPosition(m_doc, str(name), m_doc.selected(), &why);
    } else {
        dn::Snapshot s = dn::captureSnapshot(m_doc, str(name), parts());
        if (m_hooks.captureWindow) m_hooks.captureWindow(s);
        auto& list = m_doc.named().snapshots;
        if (const int i = dn::snapshotIndex(m_doc, s.name); i >= 0) list[size_t(i)] = std::move(s);
        else list.push_back(std::move(s));
    }
    if (!ok) {
        say(str(why));
        return false;
    }
    refresh();
    m_list->setCurrentRow(indexOf(name));
    if (m_hooks.changed) m_hooks.changed();
    say(qtr("\"%1\" saved.", name));
    return true;
}

bool NamedItemsPanel::restore(int i, bool add)
{
    if (i < 0 || i >= count()) return false;
    int missing = 0;
    if (m_kind == Kind::Selections) {
        const int n = dn::selectNamedSelection(m_doc, i, add, &missing);
        say(missing ? qtr("\"%1\": %2 selected; %3 of its objects are gone.", nameAt(i), n, missing)
                    : qtr("\"%1\": %2 selected.", nameAt(i), n));
    } else if (m_kind == Kind::Positions) {
        const int n = dn::restoreNamedPosition(m_doc, i, &missing);
        say(missing ? qtr("\"%1\" restored: %2 moved; %3 of its objects are gone.", nameAt(i), n, missing)
                    : qtr("\"%1\" restored: %2 moved.", nameAt(i), n));
    } else {
        const dn::Snapshot s = m_doc.named().snapshots[size_t(i)];
        dn::restoreSnapshotModel(m_doc, s, &missing);
        if (m_hooks.applyWindow) m_hooks.applyWindow(s);
        say(missing ? qtr("Snapshot \"%1\" restored; %2 of its objects are gone.", nameAt(i), missing)
                    : qtr("Snapshot \"%1\" restored.", nameAt(i)));
    }
    return true;
}

bool NamedItemsPanel::update(int i)
{
    if (i < 0 || i >= count()) return false;
    const QString name = nameAt(i);
    if (m_kind == Kind::Snapshots) {
        const dn::SnapshotParts keep = parts();
        setParts(m_doc.named().snapshots[size_t(i)].parts);  // updated with the parts it had
        const bool ok = save(name);
        setParts(keep);
        return ok;
    }
    return save(name);
}

bool NamedItemsPanel::rename(int i, const QString& name)
{
    std::string why;
    if (i >= 0 && i < count() && nameAt(i) == name.trimmed()) return true;
    if (!dn::renameNamedItem(m_doc, int(m_kind), i, str(name), &why)) {
        say(str(why));
        return false;
    }
    refresh();
    if (m_hooks.changed) m_hooks.changed();
    return true;
}

bool NamedItemsPanel::remove(int i)
{
    if (!dn::deleteNamedItem(m_doc, int(m_kind), i)) return false;
    refresh();
    if (m_hooks.changed) m_hooks.changed();
    return true;
}

void NamedItemsPanel::menuAt(const QPoint& at)
{
    QListWidgetItem* item = m_list->itemAt(at);
    if (!item) return;
    const int i = m_list->row(item);
    QMenu menu(this);
    if (m_kind == Kind::Selections) {
        menu.addAction(qtr("Select"), this, [this, i] { restore(i); });
        menu.addAction(qtr("Add to selection"), this, [this, i] { restore(i, true); });
    } else {
        menu.addAction(qtr("Restore"), this, [this, i] { restore(i); });
    }
    menu.addAction(qtr("Update"), this, [this, i] { update(i); });
    menu.addAction(qtr("Rename"), this, [this, item] { m_list->editItem(item); });
    menu.addAction(qtr("Delete"), this, [this, i] { remove(i); });
    menu.exec(m_list->viewport()->mapToGlobal(at));
}

// ================================================================ Notes

NotesPanel::NotesPanel(dn::Document& doc, std::function<void()> changed, QWidget* parent)
    : QWidget(parent), m_doc(doc), m_changed(std::move(changed))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->addWidget(titleLabel(qtr("Notes"), this));
    m_edit = new QPlainTextEdit(this);
    m_edit->setPlaceholderText(qtr("Notes kept in the file (Rhino shows them in its Notes panel)"));
    layout->addWidget(m_edit, 1);
    m_show = new QCheckBox(qtr("Show when opening"), this);
    m_show->setToolTip(qtr("Open this panel when the file is opened"));
    layout->addWidget(m_show);
    connect(m_edit, &QPlainTextEdit::textChanged, this, [this] {
        if (m_loading) return;
        m_doc.named().notes.text = str(m_edit->toPlainText());
        if (m_changed) m_changed();
    });
    connect(m_show, &QCheckBox::toggled, this, [this](bool on) {
        if (m_loading) return;
        m_doc.named().notes.showOnOpen = on;
        if (m_changed) m_changed();
    });
    refresh();
}

void NotesPanel::refresh()
{
    const QString text = str(m_doc.named().notes.text);
    m_loading = true;
    if (m_edit->toPlainText() != text) m_edit->setPlainText(text);
    m_show->setChecked(m_doc.named().notes.showOnOpen);
    m_loading = false;
}

// ================================================================ Linetypes

LinetypesPanel::LinetypesPanel(dn::Document& doc, Hooks hooks, QWidget* parent) : QWidget(parent), m_doc(doc), m_hooks(std::move(hooks))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->addWidget(titleLabel(qtr("Linetypes"), this));
    auto* row = new QHBoxLayout;
    button(row, this, qtr("New"), qtr("A new linetype from dash and gap lengths"), [this] { create(); });
    button(row, this, qtr("Rename"), qtr("Rename the one picked"), [this] { rename(m_tree->currentIndex().row()); });
    button(row, this, qtr("Pattern"), qtr("Change the dash and gap lengths of the one picked"),
           [this] { setPattern(m_tree->currentIndex().row()); });
    button(row, this, qtr("Delete"), qtr("Delete the one picked (not when in use)"), [this] { remove(m_tree->currentIndex().row()); });
    row->addStretch(1);
    layout->addLayout(row);
    m_tree = new QTreeWidget(this);
    m_tree->setRootIsDecorated(false);
    m_tree->setColumnCount(4);
    m_tree->setHeaderLabels({qtr("Look"), qtr("Name"), qtr("Pattern"), qtr("Uses")});
    m_tree->setIconSize(QSize(56, 12));
    m_tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    layout->addWidget(m_tree, 1);
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int column) {
        const int i = m_tree->indexOfTopLevelItem(item);
        if (column == 2) setPattern(i);
        else rename(i);
    });
    auto* scaleRow = new QHBoxLayout;
    scaleRow->addWidget(new QLabel(qtr("Scale"), this));
    m_scale = new QDoubleSpinBox(this);
    m_scale->setRange(0.01, 1000);
    m_scale->setDecimals(2);
    m_scale->setSingleStep(0.25);
    m_scale->setToolTip(qtr("The dashes on the screen, times this"));
    scaleRow->addWidget(m_scale);
    scaleRow->addStretch(1);
    layout->addLayout(scaleRow);
    connect(m_scale, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (m_building || v == m_doc.named().linetypeScale) return;
        m_doc.named().linetypeScale = v;
        if (m_hooks.changed) m_hooks.changed();
    });
    rebuild();
}

void LinetypesPanel::refresh()
{
    QString key;
    const std::vector<int> uses = dn::linetypeUseCounts(m_doc);  // card PERF-DWG: one pass, not one per linetype
    for (int i = 0; i < int(m_doc.linetypes().size()); ++i)
        key += LinetypeLook::name(&m_doc.linetypes()[size_t(i)]) + u'|' + str(dn::linetypeSegmentsText(m_doc.linetypes()[size_t(i)])) + u'|' +
               QString::number(uses[size_t(i)]) + u';';
    key += QString::number(m_doc.named().linetypeScale);
    if (key != m_shownKey) rebuild();
}

void LinetypesPanel::rebuild()
{
    m_building = true;
    const int row = m_tree->currentIndex().row();
    m_tree->clear();
    m_shownKey.clear();
    const std::vector<int> useCounts = dn::linetypeUseCounts(m_doc);
    for (int i = 0; i < int(m_doc.linetypes().size()); ++i) {
        const ON_Linetype& lt = m_doc.linetypes()[size_t(i)];
        auto* item = new QTreeWidgetItem(m_tree);
        item->setIcon(0, QIcon(LinetypeLook::pixmap(&lt, 56, 1.0)));
        item->setText(1, LinetypeLook::name(&lt));
        const QString pattern = str(dn::linetypeSegmentsText(lt));
        item->setText(2, pattern.isEmpty() ? qtr("(solid)") : pattern);
        const int uses = useCounts[size_t(i)];
        item->setText(3, QString::number(uses));
        m_shownKey += LinetypeLook::name(&lt) + u'|' + pattern + u'|' + QString::number(uses) + u';';
    }
    m_shownKey += QString::number(m_doc.named().linetypeScale);
    m_scale->setValue(m_doc.named().linetypeScale);
    if (row >= 0 && row < m_tree->topLevelItemCount()) m_tree->setCurrentItem(m_tree->topLevelItem(row));
    m_building = false;
}

int LinetypesPanel::create(const QString& givenName, const QString& givenPattern)
{
    QString name = givenName.trimmed(), pattern = givenPattern.trimmed();
    if (name.isEmpty() && m_hooks.askText) name = m_hooks.askText(qtr("New linetype"), qtr("Name:"), QString()).trimmed();
    if (name.isEmpty()) return -1;
    if (pattern.isEmpty() && m_hooks.askText)
        pattern = m_hooks.askText(qtr("New linetype"), qtr("Dash and gap lengths (e.g. 5 2):"), QStringLiteral("5 2")).trimmed();
    std::vector<double> segs;
    if (!dn::parseLinetypeSegments(str(pattern), segs)) {
        if (m_hooks.say) m_hooks.say(qtr("Give the dash and gap lengths as positive numbers, e.g. 5 2."));
        return -1;
    }
    std::string why;
    const int i = dn::addLinetype(m_doc, str(name), segs, &why);
    if (i < 0) {
        if (m_hooks.say) m_hooks.say(str(why));
        return -1;
    }
    refresh();
    m_tree->setCurrentItem(m_tree->topLevelItem(i));
    if (m_hooks.say) m_hooks.say(qtr("Linetype \"%1\" added.", name));
    return i;
}

bool LinetypesPanel::rename(int i, const QString& given)
{
    if (i < 0 || i >= int(m_doc.linetypes().size())) return false;
    QString name = given.trimmed();
    if (name.isEmpty() && m_hooks.askText)
        name = m_hooks.askText(qtr("Rename linetype"), qtr("New name:"), LinetypeLook::name(&m_doc.linetypes()[size_t(i)])).trimmed();
    if (name.isEmpty()) return false;
    std::string why;
    if (!dn::renameLinetype(m_doc, i, str(name), &why)) {
        if (m_hooks.say) m_hooks.say(str(why));
        return false;
    }
    refresh();
    return true;
}

bool LinetypesPanel::setPattern(int i, const QString& given)
{
    if (i < 0 || i >= int(m_doc.linetypes().size())) return false;
    QString pattern = given.trimmed();
    if (pattern.isEmpty() && m_hooks.askText)
        pattern = m_hooks.askText(qtr("Linetype pattern"), qtr("Dash and gap lengths:"),
                                  str(dn::linetypeSegmentsText(m_doc.linetypes()[size_t(i)])).remove(u'-'))
                      .trimmed();
    if (pattern.isEmpty()) return false;
    std::vector<double> segs;
    std::string why;
    if (!dn::parseLinetypeSegments(str(pattern), segs) || !dn::setLinetypeSegments(m_doc, i, segs, &why)) {
        if (m_hooks.say) m_hooks.say(why.empty() ? qtr("Give the dash and gap lengths as positive numbers, e.g. 5 2.") : str(why));
        return false;
    }
    refresh();
    return true;
}

bool LinetypesPanel::remove(int i)
{
    std::string why;
    if (!dn::deleteLinetype(m_doc, i, &why)) {
        if (m_hooks.say && !why.empty()) m_hooks.say(str(why));
        return false;
    }
    refresh();
    return true;
}

// ================================================================ Document Text

DocumentTextPanel::DocumentTextPanel(dn::Document& doc, std::function<void()> changed, QWidget* parent)
    : QWidget(parent), m_doc(doc), m_changed(std::move(changed))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->addWidget(titleLabel(qtr("Document Text"), this));
    auto* row = new QHBoxLayout;
    button(row, this, qtr("Add"), qtr("A new text field"), [this] { addRow(); });
    button(row, this, qtr("Delete"), qtr("Delete the field picked"), [this] { removeRow(m_table->currentRow()); });
    row->addStretch(1);
    layout->addLayout(row);
    m_table = new QTableWidget(0, 2, this);
    m_table->setHorizontalHeaderLabels({qtr("Key"), qtr("Value")});
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->verticalHeader()->hide();
    layout->addWidget(m_table, 1);
    auto* hint = new QLabel(qtr("In text: %<DocumentText(\"key\")>%"), this);
    hint->setStyleSheet(QStringLiteral("color: #888;"));
    hint->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(hint);
    connect(m_table, &QTableWidget::itemChanged, this, [this] {
        if (!m_building) store();
    });
    refresh();
}

void DocumentTextPanel::refresh()
{
    // Rebuilt only when the document's fields differ from the rows (rows still being typed, without a key, stay).
    std::vector<std::pair<std::string, std::string>> shown;
    for (int r = 0; r < m_table->rowCount(); ++r) {
        const QTableWidgetItem* k = m_table->item(r, 0);
        const QTableWidgetItem* v = m_table->item(r, 1);
        const std::string key = k ? str(k->text().trimmed()) : std::string();
        if (!key.empty() && v && !v->text().isEmpty()) shown.emplace_back(key, str(v->text()));
    }
    if (shown == m_doc.named().documentText) return;
    m_building = true;
    m_table->setRowCount(0);
    for (const auto& [k, v] : m_doc.named().documentText) {
        const int r = m_table->rowCount();
        m_table->insertRow(r);
        m_table->setItem(r, 0, new QTableWidgetItem(str(k)));
        m_table->setItem(r, 1, new QTableWidgetItem(str(v)));
    }
    m_building = false;
}

void DocumentTextPanel::addRow(const QString& key, const QString& value)
{
    m_building = true;
    const int r = m_table->rowCount();
    m_table->insertRow(r);
    m_table->setItem(r, 0, new QTableWidgetItem(key));
    m_table->setItem(r, 1, new QTableWidgetItem(value));
    m_building = false;
    m_table->setCurrentCell(r, 0);
    if (!key.isEmpty()) store();
    else m_table->editItem(m_table->item(r, 0));
}

void DocumentTextPanel::removeRow(int row)
{
    if (row < 0 || row >= m_table->rowCount()) return;
    m_table->removeRow(row);
    store();
}

void DocumentTextPanel::store()
{
    std::vector<std::pair<std::string, std::string>> list;
    for (int r = 0; r < m_table->rowCount(); ++r) {
        const QTableWidgetItem* k = m_table->item(r, 0);
        const QTableWidgetItem* v = m_table->item(r, 1);
        const std::string key = k ? str(k->text().trimmed()) : std::string();
        if (key.empty() || dn::isOwnDocumentKey(key) || !v || v->text().isEmpty()) continue;
        if (std::any_of(list.begin(), list.end(), [&](const auto& kv) { return kv.first == key; })) continue;
        list.emplace_back(key, str(v->text()));
    }
    if (list == m_doc.named().documentText) return;
    m_doc.named().documentText = std::move(list);
    if (m_changed) m_changed();
}

// ================================================================ Notifications

NotificationsPanel::NotificationsPanel(QWidget* parent) : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->addWidget(titleLabel(qtr("Notifications"), this));
    auto* row = new QHBoxLayout;
    button(row, this, qtr("Clear"), qtr("Clear the list"), [this] { clear(); });
    row->addStretch(1);
    layout->addLayout(row);
    m_empty = new QLabel(qtr("No notifications."), this);
    m_empty->setStyleSheet(QStringLiteral("color: #888;"));
    layout->addWidget(m_empty);
    m_list = new QListWidget(this);
    m_list->setWordWrap(true);
    layout->addWidget(m_list, 1);
}

void NotificationsPanel::add(const QString& text, const QDateTime& when)
{
    auto* item = new QListWidgetItem(QStringLiteral("%1  %2").arg(when.toString(QStringLiteral("HH:mm")), text));
    item->setData(Qt::UserRole, text);
    m_list->insertItem(0, item);
    while (m_list->count() > 200) delete m_list->takeItem(m_list->count() - 1);
    m_empty->setVisible(false);
}

void NotificationsPanel::clear()
{
    m_list->clear();
    m_empty->setVisible(true);
}

int NotificationsPanel::count() const { return m_list->count(); }

QString NotificationsPanel::textAt(int i) const
{
    const QListWidgetItem* item = m_list->item(i);
    return item ? item->data(Qt::UserRole).toString() : QString();
}
