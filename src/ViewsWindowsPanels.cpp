// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 19, views_windows card (docs/commands/views_windows.md): see ViewsWindowsPanels.h.
#include "ViewsWindowsPanels.h"

#include <QCheckBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextBrowser>
#include <QToolButton>
#include <QTreeView>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "Language.h"

namespace {
QVBoxLayout* column(QWidget* w)
{
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(4);
    return v;
}
QLabel* heading(const QString& text, QWidget* parent)
{
    auto* l = new QLabel(QStringLiteral("<b>%1</b>").arg(text.toHtmlEscaped()), parent);
    return l;
}
}  // namespace

// ---------------------------------------------------------------- Commands

CommandsPanel::CommandsPanel(std::vector<Entry> entries, std::function<void(const QString&)> run, QWidget* parent)
    : QWidget(parent), m_entries(std::move(entries)), m_run(std::move(run))
{
    auto* v = column(this);
    v->addWidget(heading(qtr("Commands"), this));
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(qtr("Search commands"));
    m_search->setClearButtonEnabled(true);
    v->addWidget(m_search);
    m_list = new QTreeWidget(this);
    m_list->setColumnCount(3);
    m_list->setHeaderLabels({qtr("Command"), qtr("Name"), qtr("State")});
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    v->addWidget(m_list, 1);
    for (const Entry& e : m_entries) {
        auto* item = new QTreeWidgetItem(m_list, {e.name, e.label, e.status});
        item->setToolTip(0, e.id);
        if (!e.runs)
            for (int c = 0; c < 3; ++c) item->setForeground(c, QColor(150, 150, 150));
    }
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& t) { setFilter(t); });
    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        if (shownCount() > 0) runRow(0);
    });
    connect(m_list, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        if (m_run) m_run(item->text(0));
    });
}

void CommandsPanel::setFilter(const QString& text)
{
    if (m_search->text() != text) m_search->setText(text);
    const QString t = text.trimmed();
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = m_list->topLevelItem(i);
        const Entry& e = m_entries[size_t(i)];
        const bool hit = t.isEmpty() || e.name.contains(t, Qt::CaseInsensitive) || e.label.contains(t, Qt::CaseInsensitive) ||
                         e.id.contains(t, Qt::CaseInsensitive);
        item->setHidden(!hit);
    }
}

int CommandsPanel::shownCount() const
{
    int n = 0;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) n += m_list->topLevelItem(i)->isHidden() ? 0 : 1;
    return n;
}

QString CommandsPanel::shownName(int row) const
{
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        if (m_list->topLevelItem(i)->isHidden()) continue;
        if (row-- == 0) return m_list->topLevelItem(i)->text(0);
    }
    return {};
}

void CommandsPanel::runRow(int row)
{
    const QString n = shownName(row);
    if (!n.isEmpty() && m_run) m_run(n);
}

// ---------------------------------------------------------------- CommandHelp

CommandHelpPanel::CommandHelpPanel(std::vector<dn::HelpCard> cards, std::function<QString(const QString&)> text, QWidget* parent)
    : QWidget(parent), m_cards(std::move(cards)), m_text(std::move(text))
{
    auto* v = column(this);
    auto* top = new QHBoxLayout;
    auto* back = new QToolButton(this);
    back->setText(QStringLiteral("☰"));
    back->setToolTip(qtr("All help cards"));
    top->addWidget(back);
    m_title = new QLabel(this);
    m_title->setWordWrap(true);
    top->addWidget(m_title, 1);
    m_pin = new QCheckBox(qtr("Pin"), this);
    m_pin->setToolTip(qtr("Keep this card while other commands run"));
    top->addWidget(m_pin);
    v->addLayout(top);
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(qtr("Search help"));
    m_search->setClearButtonEnabled(true);
    v->addWidget(m_search);
    m_index = new QListWidget(this);
    v->addWidget(m_index, 1);
    m_view = new QTextBrowser(this);
    m_view->setOpenLinks(false);
    v->addWidget(m_view, 1);
    connect(back, &QToolButton::clicked, this, [this] { showIndex(m_search->text()); });
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& t) { showIndex(t); });
    connect(m_index, &QListWidget::itemActivated, this, [this](QListWidgetItem* it) { showCard(it->data(Qt::UserRole).toString()); });
    // A link to another card (folded_shell.md, ../commands/x.md) opens it here.
    connect(m_view, &QTextBrowser::anchorClicked, this, [this](const QUrl& url) {
        const QString f = QFileInfo(url.path()).fileName();
        if (f.endsWith(QStringLiteral(".md"))) showCard(f);
    });
    showIndex();
}

void CommandHelpPanel::showIndex(const QString& filter)
{
    m_file.clear();
    m_index->clear();
    for (const dn::HelpCard* c : dn::searchCards(m_cards, filter.trimmed().toStdString())) {
        QStringList names;
        for (const auto& n : c->commands) names << QString::fromStdString(n);
        auto* it = new QListWidgetItem(QString::fromStdString(c->title) + (names.isEmpty() ? QString() : QStringLiteral("  —  ") + names.join(QStringLiteral(", "))),
                                       m_index);
        it->setData(Qt::UserRole, QString::fromStdString(c->file));
    }
    m_title->setText(qtr("%1 help cards", m_index->count()));
    m_index->show();
    m_view->hide();
}

void CommandHelpPanel::showCard(const QString& file)
{
    const QString text = m_text ? m_text(file) : QString();
    if (text.isEmpty()) return;
    m_file = file;
    for (const dn::HelpCard& c : m_cards)
        if (QString::fromStdString(c.file) == file) m_title->setText(QStringLiteral("<b>%1</b>").arg(QString::fromStdString(c.title).toHtmlEscaped()));
    m_view->setMarkdown(text);
    m_index->hide();
    m_view->show();
}

bool CommandHelpPanel::showCommand(const QString& nameOrId)
{
    if (const dn::HelpCard* c = dn::cardForCommand(m_cards, nameOrId.trimmed().toStdString())) {
        showCard(QString::fromStdString(c->file));
        return true;
    }
    m_search->blockSignals(true);
    m_search->setText(nameOrId.trimmed());
    m_search->blockSignals(false);
    showIndex(nameOrId);
    m_title->setText(qtr("No help card for %1 yet; cards that mention it:", nameOrId.trimmed()));
    return false;
}

int CommandHelpPanel::listedCount() const
{
    return m_index->isVisibleTo(this) || m_file.isEmpty() ? m_index->count() : 0;
}

void CommandHelpPanel::follow(const QString& name)
{
    if (pinned() || name.isEmpty() || name == m_followed) return;
    m_followed = name;
    if (dn::cardForCommand(m_cards, name.toStdString())) showCommand(name);
}

bool CommandHelpPanel::pinned() const
{
    return m_pin->isChecked();
}

// ---------------------------------------------------------------- Macros

MacrosPanel::MacrosPanel(std::function<void(const QString&, const QString&)> run, std::function<void(const std::vector<Macro>&)> changed,
                         QWidget* parent)
    : QWidget(parent), m_run(std::move(run)), m_changed(std::move(changed))
{
    auto* v = column(this);
    v->addWidget(heading(qtr("Macros"), this));
    m_list = new QListWidget(this);
    v->addWidget(m_list, 1);
    auto* form = new QFormLayout;
    m_name = new QLineEdit(this);
    form->addRow(qtr("Name:"), m_name);
    v->addLayout(form);
    m_text = new QPlainTextEdit(this);
    m_text->setPlaceholderText(qtr("One command per line, as in a command file (; starts a comment)"));
    v->addWidget(m_text, 1);
    auto* buttons = new QHBoxLayout;
    auto* runB = new QPushButton(qtr("Run"), this);
    auto* saveB = new QPushButton(qtr("Save"), this);
    auto* delB = new QPushButton(qtr("Delete"), this);
    buttons->addWidget(runB);
    buttons->addStretch(1);
    buttons->addWidget(saveB);
    buttons->addWidget(delB);
    v->addLayout(buttons);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) { select(row); });
    connect(m_list, &QListWidget::itemActivated, this, [this](QListWidgetItem* it) { this->run(it->text()); });
    connect(saveB, &QPushButton::clicked, this, [this] { save(m_name->text(), m_text->toPlainText()); });
    connect(delB, &QPushButton::clicked, this, [this] { remove(m_name->text()); });
    connect(runB, &QPushButton::clicked, this, [this] {
        if (m_run && !m_text->toPlainText().trimmed().isEmpty()) m_run(m_text->toPlainText(), m_name->text());
    });
}

void MacrosPanel::setMacros(std::vector<Macro> list)
{
    m_macros = std::move(list);
    refresh();
}

void MacrosPanel::refresh()
{
    m_list->blockSignals(true);
    m_list->clear();
    for (const Macro& m : m_macros) m_list->addItem(m.name);
    m_list->blockSignals(false);
}

void MacrosPanel::select(int row)
{
    if (row < 0 || row >= int(m_macros.size())) return;
    m_list->blockSignals(true);
    m_list->setCurrentRow(row);
    m_list->blockSignals(false);
    m_name->setText(m_macros[size_t(row)].name);
    m_text->setPlainText(m_macros[size_t(row)].text);
}

void MacrosPanel::save(const QString& nameIn, const QString& text)
{
    QString name = nameIn.trimmed();
    if (name.isEmpty()) {
        for (int i = 1;; ++i) {
            name = QStringLiteral("Macro %1").arg(i, 2, 10, QLatin1Char('0'));
            if (std::none_of(m_macros.begin(), m_macros.end(), [&](const Macro& m) { return m.name.compare(name, Qt::CaseInsensitive) == 0; })) break;
        }
    }
    int row = -1;
    for (size_t i = 0; i < m_macros.size(); ++i)
        if (m_macros[i].name.compare(name, Qt::CaseInsensitive) == 0) row = int(i);
    if (row < 0) {
        m_macros.push_back({name, text});
        row = int(m_macros.size()) - 1;
    } else {
        m_macros[size_t(row)] = {name, text};
    }
    refresh();
    select(row);
    if (m_changed) m_changed(m_macros);
}

bool MacrosPanel::remove(const QString& name)
{
    for (size_t i = 0; i < m_macros.size(); ++i)
        if (m_macros[i].name.compare(name.trimmed(), Qt::CaseInsensitive) == 0) {
            m_macros.erase(m_macros.begin() + long(i));
            refresh();
            m_name->clear();
            m_text->clear();
            if (m_changed) m_changed(m_macros);
            return true;
        }
    return false;
}

bool MacrosPanel::run(const QString& name)
{
    for (const Macro& m : m_macros)
        if (m.name.compare(name.trimmed(), Qt::CaseInsensitive) == 0) {
            if (m_run) m_run(m.text, m.name);
            return true;
        }
    return false;
}

MacroEditorPanel::MacroEditorPanel(std::function<void(const QString&)> run, std::function<void(const QString&, const QString&)> keep, QWidget* parent)
    : QWidget(parent), m_run(std::move(run)), m_keep(std::move(keep))
{
    auto* v = column(this);
    v->addWidget(heading(qtr("Macro Editor"), this));
    m_text = new QPlainTextEdit(this);
    m_text->setPlaceholderText(qtr("One command per line, as in a command file (; starts a comment)"));
    QFont mono(QStringLiteral("Menlo"));
    mono.setStyleHint(QFont::Monospace);
    m_text->setFont(mono);
    v->addWidget(m_text, 1);
    auto* buttons = new QHBoxLayout;
    auto* runB = new QPushButton(qtr("Run"), this);
    auto* keepB = new QPushButton(qtr("Save to Macros"), this);
    buttons->addWidget(runB);
    buttons->addStretch(1);
    buttons->addWidget(keepB);
    v->addLayout(buttons);
    connect(runB, &QPushButton::clicked, this, [this] { runText(); });
    connect(keepB, &QPushButton::clicked, this, [this] {
        if (m_keep && !m_text->toPlainText().trimmed().isEmpty()) m_keep(QString(), m_text->toPlainText());
    });
}

void MacroEditorPanel::runText()
{
    if (m_run && !m_text->toPlainText().trimmed().isEmpty()) m_run(m_text->toPlainText());
}

// ---------------------------------------------------------------- FileExplorer

FileExplorerPanel::FileExplorerPanel(std::function<void(const QString&)> open, QWidget* parent) : QWidget(parent), m_open(std::move(open))
{
    auto* v = column(this);
    v->addWidget(heading(qtr("File Explorer"), this));
    auto* top = new QHBoxLayout;
    auto* upB = new QToolButton(this);
    upB->setText(QStringLiteral("↑"));
    upB->setToolTip(qtr("Up one folder"));
    top->addWidget(upB);
    m_path = new QLineEdit(this);
    top->addWidget(m_path, 1);
    v->addLayout(top);
    m_model = new QFileSystemModel(this);
    m_model->setFilter(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot);
    m_tree = new QTreeView(this);
    m_tree->setModel(m_model);
    for (int c = 1; c < m_model->columnCount(); ++c) m_tree->hideColumn(c);
    m_tree->setHeaderHidden(true);
    v->addWidget(m_tree, 1);
    connect(upB, &QToolButton::clicked, this, [this] { up(); });
    connect(m_path, &QLineEdit::returnPressed, this, [this] { setFolder(m_path->text()); });
    connect(m_tree, &QTreeView::activated, this, [this](const QModelIndex& i) { activate(m_model->filePath(i)); });
    setFolder(QDir::homePath());
}

void FileExplorerPanel::setFolder(const QString& path)
{
    const QFileInfo info(path);
    if (!info.isDir()) return;
    const QString p = info.absoluteFilePath();
    m_model->setRootPath(p);
    m_tree->setRootIndex(m_model->index(p));
    m_path->setText(QDir::toNativeSeparators(p));
}

QString FileExplorerPanel::folder() const
{
    return m_model->rootPath();
}

void FileExplorerPanel::up()
{
    QDir d(folder());
    if (d.cdUp()) setFolder(d.absolutePath());
}

void FileExplorerPanel::activate(const QString& path)
{
    const QFileInfo info(path);
    if (info.isDir()) setFolder(path);
    else if (info.isFile() && m_open) m_open(info.absoluteFilePath());
}

// ---------------------------------------------------------------- BoxEdit

BoxEditPanel::BoxEditPanel(std::function<std::optional<ON_BoundingBox>()> box, std::function<void(const ON_3dPoint&, const ON_3dVector&)> apply,
                           QWidget* parent)
    : QWidget(parent), m_getBox(std::move(box)), m_apply(std::move(apply))
{
    auto* v = column(this);
    v->addWidget(heading(qtr("Box Edit"), this));
    auto* form = new QFormLayout;
    const QString labels[6] = {qtr("Centre X:"), qtr("Centre Y:"), qtr("Centre Z:"), qtr("Size X:"), qtr("Size Y:"), qtr("Size Z:")};
    for (int i = 0; i < 6; ++i) {
        m_fields[i] = new QDoubleSpinBox(this);
        m_fields[i]->setDecimals(4);
        m_fields[i]->setRange(i < 3 ? -1e9 : 0, 1e9);
        m_fields[i]->setKeyboardTracking(false);
        form->addRow(labels[i], m_fields[i]);
        connect(m_fields[i], &QDoubleSpinBox::valueChanged, this, [this, i](double val) {
            if (!m_setting) setValue(i, val);
        });
    }
    v->addLayout(form);
    m_uniform = new QCheckBox(qtr("Uniform size"), this);
    v->addWidget(m_uniform);
    auto* buttons = new QHBoxLayout;
    auto* refreshB = new QPushButton(qtr("From Selection"), this);
    m_applyButton = new QPushButton(qtr("Apply"), this);
    buttons->addWidget(refreshB);
    buttons->addStretch(1);
    buttons->addWidget(m_applyButton);
    v->addLayout(buttons);
    v->addStretch(1);
    connect(refreshB, &QPushButton::clicked, this, [this] { refresh(); });
    connect(m_applyButton, &QPushButton::clicked, this, [this] { applyNow(); });
    refresh();
}

void BoxEditPanel::refresh()
{
    m_box = m_getBox ? m_getBox() : std::nullopt;
    if (m_box && !m_box->IsValid()) m_box.reset();
    m_setting = true;
    const ON_3dPoint c = m_box ? m_box->Center() : ON_3dPoint::Origin;
    const ON_3dVector d = m_box ? m_box->Diagonal() : ON_3dVector::ZeroVector;
    for (int i = 0; i < 3; ++i) {
        m_fields[i]->setValue(c[i]);
        m_fields[3 + i]->setValue(d[i]);
        // A flat direction stays flat (a size of 0 cannot be scaled).
        m_fields[3 + i]->setEnabled(m_box && d[i] > 1e-12);
        m_fields[i]->setEnabled(m_box.has_value());
    }
    m_setting = false;
    m_applyButton->setEnabled(m_box.has_value());
}

void BoxEditPanel::setValue(int field, double v)
{
    if (field < 0 || field > 5) return;
    m_setting = true;
    const double old = m_box ? m_box->Diagonal()[field - 3 < 0 ? 0 : field - 3] : 0;
    if (field >= 3 && m_uniform->isChecked() && m_box && old > 1e-12) {
        // Uniform: the other sizes scaled by the same factor, from the box as it is.
        const double k = v / old;
        for (int i = 0; i < 3; ++i) m_fields[3 + i]->setValue(m_box->Diagonal()[i] * k);
    } else {
        m_fields[field]->setValue(v);
    }
    m_setting = false;
}

double BoxEditPanel::value(int field) const
{
    return field >= 0 && field < 6 ? m_fields[field]->value() : 0;
}

void BoxEditPanel::setUniform(bool on)
{
    m_uniform->setChecked(on);
}

void BoxEditPanel::applyNow()
{
    if (!m_box || !m_apply) return;
    m_apply(ON_3dPoint(value(0), value(1), value(2)), ON_3dVector(value(3), value(4), value(5)));
    refresh();
}

// ---------------------------------------------------------------- MeshRepair

MeshRepairPanel::MeshRepairPanel(std::function<std::optional<std::pair<QString, dn::MeshRepairReport>>()> check,
                                 std::function<void(const QString&, const QString&)> run, QWidget* parent)
    : QWidget(parent), m_check(std::move(check)), m_run(std::move(run))
{
    auto* v = column(this);
    v->addWidget(heading(qtr("Mesh Repair"), this));
    m_summary = new QLabel(this);
    m_summary->setWordWrap(true);
    v->addWidget(m_summary);
    auto* checkB = new QPushButton(qtr("Check Selected Mesh"), this);
    v->addWidget(checkB);
    auto* rows = new QWidget(this);
    m_rows = new QVBoxLayout(rows);
    m_rows->setContentsMargins(0, 0, 0, 0);
    v->addWidget(rows);
    // The usual tools, whatever the check found.
    v->addWidget(heading(qtr("Tools"), this));
    auto* grid = new QGridLayout;
    static const char* const tools[][2] = {{"Weld", ""},           {"Unweld", ""},          {"RebuildMeshNormals", ""}, {"UnifyMeshNormals", ""},
                                           {"FillMeshHoles", ""},  {"FillMeshHole", ""},    {"CullDegenerateMeshFaces", ""},
                                           {"ExtractDuplicateMeshFaces", ""}, {"SplitDisjointMesh", ""}, {"MatchMeshEdge", ""},
                                           {"ExtractMeshEdges", "Type=Naked"}, {"Check", ""}};
    int k = 0;
    for (const auto& t : tools) {
        const QString cmd = QString::fromLatin1(t[0]), args = QString::fromLatin1(t[1]);
        auto* b = new QPushButton(args.isEmpty() ? cmd : cmd + QStringLiteral(" ") + args.section(u'=', 1), this);
        b->setToolTip(args.isEmpty() ? cmd : cmd + QStringLiteral(" ") + args);
        connect(b, &QPushButton::clicked, this, [this, cmd, args] {
            if (m_run) m_run(cmd, args);
        });
        grid->addWidget(b, k / 2, k % 2);
        ++k;
    }
    v->addLayout(grid);
    v->addStretch(1);
    connect(checkB, &QPushButton::clicked, this, [this] { recheck(); });
    recheck();
}

void MeshRepairPanel::recheck()
{
    while (QLayoutItem* it = m_rows->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    m_steps.clear();
    const auto found = m_check ? m_check() : std::nullopt;
    if (!found) {
        m_summary->setText(qtr("Select a mesh, then Check."));
        return;
    }
    const dn::MeshRepairReport& r = found->second;
    m_summary->setText(qtr("%1: %2 vertices, %3 faces, %4.", found->first, r.vertices, r.faces, r.closed ? qtr("closed") : qtr("open")));
    m_steps = dn::repairSteps(r);
    if (m_steps.empty()) {
        m_rows->addWidget(new QLabel(qtr("No problems found."), this));
        return;
    }
    for (size_t i = 0; i < m_steps.size(); ++i) {
        auto* row = new QWidget(this);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto* label = new QLabel(QString::fromStdString(m_steps[i].problem), row);
        label->setWordWrap(true);
        h->addWidget(label, 1);
        auto* b = new QPushButton(QString::fromStdString(m_steps[i].command), row);
        b->setToolTip(QString::fromStdString(m_steps[i].command + (m_steps[i].args.empty() ? "" : " " + m_steps[i].args)));
        connect(b, &QPushButton::clicked, this, [this, i] { fix(int(i)); });
        h->addWidget(b);
        m_rows->addWidget(row);
    }
}

QStringList MeshRepairPanel::problems() const
{
    QStringList out;
    for (const auto& s : m_steps) out << QString::fromStdString(s.problem);
    return out;
}

QStringList MeshRepairPanel::fixes() const
{
    QStringList out;
    for (const auto& s : m_steps) out << QString::fromStdString(s.command);
    return out;
}

bool MeshRepairPanel::fix(int row)
{
    if (row < 0 || row >= int(m_steps.size()) || !m_run) return false;
    m_run(QString::fromStdString(m_steps[size_t(row)].command), QString::fromStdString(m_steps[size_t(row)].args));
    return true;
}
