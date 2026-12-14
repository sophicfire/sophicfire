// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51C: the Design Options panel and the comparison window (DesignOptionsPanel.h).
#include "DesignOptionsPanel.h"

#include <QComboBox>
#include <QEvent>
#include <QFileDialog>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "Language.h"
#include "core/DesignOptions.h"
#include "core/Document.h"

namespace op = dn::options;

namespace {

QColor mix(const QColor& a, const QColor& b, double t)
{
    return QColor::fromRgbF(float(a.redF() * (1 - t) + b.redF() * t), float(a.greenF() * (1 - t) + b.greenF() * t), float(a.blueF() * (1 - t) + b.blueF() * t));
}

struct Look {
    bool dark = false;
    QColor window, ink, soft, faint, line, fill, accent;
};
Look lookOf(const QWidget* w)
{
    Look l;
    const QPalette& p = w->palette();
    l.window = p.color(QPalette::Window);
    l.ink = p.color(QPalette::WindowText);
    l.dark = l.window.lightness() < 128;
    l.soft = mix(l.ink, l.window, 0.42);
    l.faint = mix(l.ink, l.window, 0.62);
    l.line = mix(l.ink, l.window, l.dark ? 0.78 : 0.84);
    l.fill = mix(l.ink, l.window, l.dark ? 0.9 : 0.94);
    l.accent = QColor(222, 0, 130);  // the diagram grammar's magenta: the primary option
    return l;
}

QString q(const std::string& s) { return QString::fromStdString(s); }

// A dot: filled (the primary option) or a ring.
QIcon dot(bool filled, const QColor& c, const QColor& ring)
{
    QPixmap pm(28, 28);
    pm.setDevicePixelRatio(2);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    if (filled) {
        p.setPen(Qt::NoPen);
        p.setBrush(c);
    } else {
        p.setPen(QPen(ring, 1.3));
        p.setBrush(Qt::NoBrush);
    }
    p.drawEllipse(QRectF(3, 3, 8, 8));
    return QIcon(pm);
}

QLabel* heading(const QString& text, QWidget* parent)
{
    auto* l = new QLabel(text.toUpper(), parent);
    QFont f = l->font();
    f.setPixelSize(10);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 1.2);
    f.setBold(true);
    l->setFont(f);
    l->setProperty("heading", true);
    return l;
}

}  // namespace

// ================================================================ panel

DesignOptionsPanel::DesignOptionsPanel(const dn::Document& doc, Hooks hooks, QWidget* parent) : QWidget(parent), m_doc(doc), m_h(std::move(hooks))
{
    setObjectName(QStringLiteral("designOptionsPanel"));
    build();
    refresh();
}

void DesignOptionsPanel::build()
{
    const Look l = lookOf(this);
    auto* box = new QVBoxLayout(this);
    box->setContentsMargins(12, 10, 12, 10);
    box->setSpacing(8);

    // ---- title and the group
    auto* title = new QLabel(qtr("Design Options"), this);
    QFont tf = title->font();
    tf.setPixelSize(14);
    tf.setBold(true);
    title->setFont(tf);
    box->addWidget(title);
    {
        auto* row = new QHBoxLayout;
        row->setSpacing(6);
        m_group = new QComboBox(this);
        m_group->setObjectName(QStringLiteral("optionsGroup"));
        m_group->setToolTip(qtr("The option group: its options are schemes of the same part (a tower's mass, a roof)"));
        row->addWidget(m_group, 1);
        auto* plus = new QToolButton(this);
        plus->setText(QStringLiteral("+"));
        plus->setObjectName(QStringLiteral("optionsNewGroup"));
        plus->setToolTip(qtr("New option group with the selected objects as its option A"));
        connect(plus, &QToolButton::clicked, this, [this] { newGroup(); });
        row->addWidget(plus);
        box->addLayout(row);
    }
    connect(m_group, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_filling) {
            m_shownKey.clear();
            refresh();
        }
    });

    m_empty = new QLabel(qtr("No design options yet. Select the objects of one scheme and press + to start a group with them as option A; "
                             "objects in no group are shared by every scheme (the site, the context, a podium)."),
                         this);
    m_empty->setWordWrap(true);
    m_empty->setStyleSheet(QStringLiteral("color: %1;").arg(l.soft.name()));
    box->addWidget(m_empty);

    m_body = new QWidget(this);
    auto* body = new QVBoxLayout(m_body);
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(8);
    box->addWidget(m_body, 1);

    // ---- options
    body->addWidget(heading(qtr("Options"), m_body));
    m_options = new QListWidget(m_body);
    m_options->setObjectName(QStringLiteral("optionsList"));
    m_options->setFrameShape(QFrame::NoFrame);
    m_options->setIconSize(QSize(14, 14));
    m_options->setSelectionMode(QAbstractItemView::SingleSelection);
    m_options->setToolTip(qtr("Click an option to make it primary: shown and counted; the others are hidden and kept"));
    m_options->setStyleSheet(QStringLiteral("QListWidget { background: transparent; } QListWidget::item { padding: 4px 2px; border-bottom: 1px solid %1; }"
                                            "QListWidget::item:selected { background: %2; color: %3; }")
                                 .arg(l.line.name(), l.fill.name(), l.ink.name()));
    connect(m_options, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) {
        const QString o = it->data(Qt::UserRole).toString(), g = group();
        if (o.isEmpty() || g.isEmpty() || it->data(Qt::UserRole + 1).toBool()) return;
        m_h.edit(qtr("Switch Option"), [g, o](dn::Document& d) { op::setPrimary(d, g.toStdString(), o.toStdString()); });
        if (m_h.say) m_h.say(qtr("Design options: %1 is primary in %2.", o, g));
    });
    body->addWidget(m_options);
    {
        auto* row = new QHBoxLayout;
        row->setSpacing(4);
        auto button = [&](const QString& text, const QString& tip, const char* name, auto slot) {
            auto* b = new QPushButton(text, m_body);
            b->setToolTip(tip);
            b->setObjectName(QString::fromLatin1(name));
            connect(b, &QPushButton::clicked, this, slot);
            row->addWidget(b);
            return b;
        };
        button(qtr("Add Selected"), qtr("Put the selected objects into the picked option"), "optionsAdd", [this] { addSelected(); });
        button(qtr("Take Out"), qtr("Take the selected objects out of their options: shared by every scheme again, back on their own layers"), "optionsTakeOut", [this] { takeOut(); });
        row->addStretch(1);
        body->addLayout(row);
        auto* row2 = new QHBoxLayout;
        row2->setSpacing(4);
        auto button2 = [&](const QString& text, const QString& tip, const char* name, auto slot) {
            auto* b = new QPushButton(text, m_body);
            b->setToolTip(tip);
            b->setObjectName(QString::fromLatin1(name));
            connect(b, &QPushButton::clicked, this, slot);
            row2->addWidget(b);
            return b;
        };
        button2(qtr("New Option"), qtr("A new, empty option in the group"), "optionsNew", [this] { newOption(); });
        button2(qtr("Work In"), qtr("Make the picked option primary and its layer current: what you model next goes into it"), "optionsWorkIn", [this] { workIn(); });
        row2->addStretch(1);
        body->addLayout(row2);
    }

    // ---- comparison
    body->addWidget(heading(qtr("Comparison"), m_body));
    m_table = new QTableWidget(m_body);
    m_table->setObjectName(QStringLiteral("optionsTable"));
    m_table->setFrameShape(QFrame::NoFrame);
    m_table->setShowGrid(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionMode(QAbstractItemView::NoSelection);
    m_table->setFocusPolicy(Qt::NoFocus);
    m_table->verticalHeader()->setDefaultSectionSize(34);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_table->setStyleSheet(QStringLiteral("QTableWidget { background: transparent; } QHeaderView::section { background: transparent; border: none; "
                                          "border-bottom: 1px solid %1; padding: 2px 4px; color: %2; font-size: 11px; }")
                               .arg(l.line.name(), l.soft.name()));
    body->addWidget(m_table);
    m_hint = new QLabel(m_body);
    m_hint->setWordWrap(true);
    m_hint->setStyleSheet(QStringLiteral("color: %1; font-size: 11px;").arg(l.faint.name()));
    body->addWidget(m_hint);
    {
        auto* row = new QHBoxLayout;
        row->setSpacing(4);
        auto* side = new QPushButton(qtr("Side by Side"), m_body);
        side->setObjectName(QStringLiteral("optionsSideBySide"));
        side->setToolTip(qtr("The options next to each other, drawn as the active viewport shows them"));
        connect(side, &QPushButton::clicked, this, [this] {
            if (m_h.compare && !group().isEmpty()) m_h.compare(group(), 0);
        });
        row->addWidget(side);
        auto* sheet = new QPushButton(qtr("Image"), m_body);
        sheet->setObjectName(QStringLiteral("optionsSheet"));
        sheet->setToolTip(qtr("One tile an option in the same view and diagram style, the key numbers under each; export PNG, SVG or PDF"));
        connect(sheet, &QPushButton::clicked, this, [this] {
            if (m_h.compare && !group().isEmpty()) m_h.compare(group(), 1);
        });
        row->addWidget(sheet);
        auto* csv = new QPushButton(qtr("CSV"), m_body);
        csv->setObjectName(QStringLiteral("optionsCsv"));
        csv->setToolTip(qtr("Export the comparison table as CSV"));
        connect(csv, &QPushButton::clicked, this, [this] { exportCsv(); });
        row->addWidget(csv);
        row->addStretch(1);
        body->addLayout(row);
    }
    // ---- decide
    body->addWidget(heading(qtr("Decide"), m_body));
    {
        auto* row = new QHBoxLayout;
        row->setSpacing(4);
        auto* acc = new QPushButton(qtr("Accept..."), m_body);
        acc->setObjectName(QStringLiteral("optionsAccept"));
        acc->setToolTip(qtr("Keep the picked option as ordinary objects and delete the other options (asked first; one undo step)"));
        connect(acc, &QPushButton::clicked, this, [this] { acceptPicked(); });
        row->addWidget(acc);
        auto* del = new QPushButton(qtr("Delete Option..."), m_body);
        del->setObjectName(QStringLiteral("optionsDelete"));
        del->setToolTip(qtr("Delete the picked option and its objects (asked first)"));
        connect(del, &QPushButton::clicked, this, [this] { deletePicked(); });
        row->addWidget(del);
        row->addStretch(1);
        body->addLayout(row);
    }
    body->addStretch(1);
    const QString button = QStringLiteral(
                               "QPushButton { border: 1px solid %1; border-radius: 6px; padding: 3px 9px; background: transparent; color: %2; font-size: 12px; }"
                               "QPushButton:hover { background: %3; }")
                               .arg(l.line.name(), l.ink.name(), l.fill.name());
    for (QPushButton* b : findChildren<QPushButton*>()) b->setStyleSheet(button);
    for (QLabel* h : findChildren<QLabel*>())
        if (h->property("heading").toBool()) h->setStyleSheet(QStringLiteral("color: %1; margin-top: 6px;").arg(l.soft.name()));
}

QString DesignOptionsPanel::group() const { return m_group ? m_group->currentText() : QString(); }

void DesignOptionsPanel::setGroup(const QString& g)
{
    const int i = m_group->findText(g, Qt::MatchFixedString);
    if (i >= 0) m_group->setCurrentIndex(i);
}

QString DesignOptionsPanel::pickedOption() const
{
    const QListWidgetItem* it = m_options->currentItem();
    if (!it) {
        // None picked: the primary one.
        for (int i = 0; i < m_options->count(); ++i)
            if (m_options->item(i)->data(Qt::UserRole + 1).toBool()) return m_options->item(i)->data(Qt::UserRole).toString();
        return {};
    }
    return it->data(Qt::UserRole).toString();
}

void DesignOptionsPanel::refresh()
{
    const op::Set s = op::read(m_doc);
    // Cheap key: the set and every option's member count.
    std::string key = op::write(s) + "|" + std::to_string(m_doc.changeCount());
    if (key == m_shownKey) return;
    m_shownKey = key;
    m_filling = true;
    const QString was = group();
    m_group->clear();
    for (const op::Group& g : s.groups) m_group->addItem(q(g.name));
    if (!was.isEmpty() && m_group->findText(was) >= 0) m_group->setCurrentIndex(m_group->findText(was));
    m_filling = false;
    m_empty->setVisible(s.groups.empty());
    m_body->setVisible(!s.groups.empty());
    const QString picked = m_options->currentItem() ? m_options->currentItem()->data(Qt::UserRole).toString() : QString();
    m_options->clear();
    const int gi = s.find(group().toStdString());
    if (gi < 0) {
        fillTable();
        return;
    }
    const Look l = lookOf(this);
    const op::Group& G = s.groups[size_t(gi)];
    const op::Table t = op::compare(m_doc, G.name);
    for (int i = 0; i < int(G.options.size()); ++i) {
        const op::Option& o = G.options[size_t(i)];
        const bool primary = QString::fromStdString(o.name).compare(q(G.primary), Qt::CaseInsensitive) == 0;
        const op::Column* c = i < int(t.columns.size()) ? &t.columns[size_t(i)] : nullptr;
        QString line = q(o.name);
        QString detail = c ? qtr("%1 objects", c->objects) : QString();
        if (c && c->hasFloors) detail += QStringLiteral("  ·  ") + q(op::numberText(c->floorArea)) + QStringLiteral(" m²");
        else if (c && c->volume > 0) detail += QStringLiteral("  ·  ") + q(op::numberText(c->volume)) + QStringLiteral(" m³");
        auto* it = new QListWidgetItem(dot(primary, l.accent, l.faint), line + QStringLiteral("    ") + detail, m_options);
        it->setData(Qt::UserRole, q(o.name));
        it->setData(Qt::UserRole + 1, primary);
        QString tip = primary ? qtr("Primary: shown and counted") : qtr("Hidden and kept: click to make it primary");
        if (!o.note.empty()) tip += QStringLiteral("\n") + q(o.note);
        it->setToolTip(tip);
        if (primary) {
            QFont f = it->font();
            f.setBold(true);
            it->setFont(f);
        } else {
            it->setForeground(l.soft);
        }
        if (q(o.name) == picked) m_options->setCurrentItem(it);
    }
    m_options->setFixedHeight(std::min(8, std::max(2, m_options->count())) * 26 + 4);
    fillTable();
}

void DesignOptionsPanel::fillTable()
{
    m_table->clear();
    const int gi = op::read(m_doc).find(group().toStdString());
    if (gi < 0) {
        m_table->setRowCount(0);
        m_table->setColumnCount(0);
        m_hint->clear();
        return;
    }
    const Look l = lookOf(this);
    const op::Table t = op::compare(m_doc, group().toStdString());
    m_table->setColumnCount(int(t.columns.size()));
    m_table->setRowCount(int(t.rows.size()));
    m_table->setFixedHeight(int(t.rows.size()) * 34 + m_table->horizontalHeader()->sizeHint().height() + 6);
    int primary = -1;
    QStringList head;
    for (int i = 0; i < int(t.columns.size()); ++i) {
        head << q(t.columns[size_t(i)].option) + (t.columns[size_t(i)].primary ? QStringLiteral(" ●") : QString());
        if (t.columns[size_t(i)].primary) primary = i;
    }
    m_table->setHorizontalHeaderLabels(head);
    QStringList rows;
    for (const auto& r : t.rows) rows << q(r.label) + (r.unit.empty() ? QString() : QStringLiteral("\n") + q(r.unit).replace(QStringLiteral("m2"), QStringLiteral("m²")).replace(QStringLiteral("m3"), QStringLiteral("m³")));
    m_table->setVerticalHeaderLabels(rows);
    for (int r = 0; r < int(t.rows.size()); ++r)
        for (int c = 0; c < int(t.columns.size()); ++c) {
            const auto& row = t.rows[size_t(r)];
            const double v = row.values[size_t(c)];
            QString html = QStringLiteral("<div style='text-align:right'><span style='%1'>%2</span>")
                               .arg(c == primary ? QStringLiteral("font-weight:600") : QString(), q(op::numberText(v, row.integer)));
            if (primary >= 0 && c != primary) {
                const std::string d = op::deltaText(v, row.values[size_t(primary)], row.integer);
                if (!d.empty())
                    html += QStringLiteral("<br><span style='color:%1;font-size:10px'>%2</span>").arg((d[0] == '+' ? l.soft : l.faint).name(), q(d));
            }
            html += QStringLiteral("</div>");
            auto* cell = new QLabel(html, m_table);
            cell->setTextFormat(Qt::RichText);
            cell->setContentsMargins(4, 0, 6, 0);
            cell->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            if (c == primary) cell->setStyleSheet(QStringLiteral("background: %1;").arg(l.fill.name()));
            m_table->setCellWidget(r, c, cell);
            auto* item = new QTableWidgetItem(q(op::numberText(v, row.integer)));  // the text (tests, accessibility)
            item->setForeground(Qt::transparent);
            m_table->setItem(r, c, item);
        }
    m_table->verticalHeader()->setStyleSheet(QStringLiteral("QHeaderView::section { background: transparent; border: none; color: %1; font-size: 11px; padding: 0 6px 0 0; }")
                                                 .arg(l.soft.name()));
    bool floors = false;
    for (const auto& c : t.columns) floors = floors || c.hasFloors;
    m_hint->setText(floors ? qtr("Floor areas from the mass floors (FloorsFromMass); the numbers under each are the change from the primary option.")
                           : qtr("The numbers under each are the change from the primary option. FloorsFromMass on an option's masses adds its floor areas."));
}

void DesignOptionsPanel::newGroup()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, qtr("New Option Group"), qtr("Name of the option group (what the options are schemes of):"), QLineEdit::Normal,
                                               qtr("Tower mass"), &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    const std::string g = name.trimmed().toStdString();
    m_h.edit(qtr("New Option Group"), [g](dn::Document& d) {
        const auto sel = d.selected();
        if (sel.empty()) op::createGroup(d, g, {"A", "B"});
        else {
            op::put(d, g, "A", sel);
            op::addOption(d, g, "B");
        }
    });
    m_shownKey.clear();
    refresh();
    setGroup(name.trimmed());
    if (m_h.say)
        m_h.say(m_doc.selected().empty() ? qtr("Design options: group %1 with options A and B; select objects and Add Selected to fill them.", name.trimmed())
                                         : qtr("Design options: group %1, the selection is option A; B is empty: model it (Work In B) or Add Selected.", name.trimmed()));
}

void DesignOptionsPanel::addSelected()
{
    const QString g = group(), o = pickedOption();
    if (g.isEmpty() || o.isEmpty()) return;
    if (m_doc.selected().empty()) {
        if (m_h.say) m_h.say(qtr("Design options: select the objects to put into %1 first.", o));
        return;
    }
    int n = 0;
    m_h.edit(qtr("Add To Option"), [&](dn::Document& d) {
        n = op::put(d, g.toStdString(), o.toStdString(), d.selected());
        op::setPrimary(d, g.toStdString(), o.toStdString());
        d.clearSelection();
    });
    if (m_h.say) m_h.say(qtr("Design options: %1 objects into %2 %3 (primary now).", n, g, o));
}

void DesignOptionsPanel::takeOut()
{
    int n = 0;
    m_h.edit(qtr("Take Out Of Option"), [&](dn::Document& d) { n = op::takeOut(d, d.selected()); });
    if (m_h.say) m_h.say(n ? qtr("Design options: %1 objects shared again.", n) : qtr("Design options: none of the selected objects is in an option."));
}

void DesignOptionsPanel::newOption()
{
    const QString g = group();
    if (g.isEmpty()) return;
    std::string made;
    m_h.edit(qtr("New Option"), [&](dn::Document& d) { made = op::addOption(d, g.toStdString()); });
    m_shownKey.clear();
    refresh();
    for (int i = 0; i < m_options->count(); ++i)
        if (m_options->item(i)->data(Qt::UserRole).toString() == q(made)) m_options->setCurrentRow(i);
    if (m_h.say && !made.empty()) m_h.say(qtr("Design options: option %1 added to %2 (empty: Add Selected, or Work In it and model).", q(made), g));
}

void DesignOptionsPanel::workIn()
{
    const QString g = group(), o = pickedOption();
    if (g.isEmpty() || o.isEmpty()) return;
    m_h.edit(qtr("Work In Option"), [&](dn::Document& d) { op::workIn(d, g.toStdString(), o.toStdString()); });
    if (m_h.say) m_h.say(qtr("Design options: working in %1 %2: its layer is current, what you make goes into it.", g, o));
}

void DesignOptionsPanel::acceptPicked()
{
    const QString g = group(), o = pickedOption();
    if (g.isEmpty() || o.isEmpty()) return;
    const op::AcceptPlan p = op::planAccept(m_doc, g.toStdString(), o.toStdString());
    if (!p.ok) return;
    QStringList gone;
    for (const auto& [name, n] : p.drop) gone << qtr("%1 (%2 objects)", q(name), n);
    const QString text = p.dropCount() > 0
                             ? qtr("Keep %1 of %2 as ordinary objects, and delete the other options with their objects: %3?\n\nOne undo step takes it back.", o, g,
                                   gone.join(QStringLiteral(", ")))
                             : qtr("Keep %1 of %2 as ordinary objects? The other options are empty.", o, g);
    if (m_h.ask && !m_h.ask(qtr("Accept Option"), text)) return;
    op::AcceptPlan done;
    m_h.edit(qtr("Accept Option"), [&](dn::Document& d) { done = op::accept(d, g.toStdString(), o.toStdString()); });
    if (m_h.say) m_h.say(qtr("Design options: %1 of %2 kept (%3 objects); %4 objects of the other options deleted.", o, g, done.keep, done.dropCount()));
}

void DesignOptionsPanel::deletePicked()
{
    const QString g = group(), o = pickedOption();
    if (g.isEmpty() || o.isEmpty()) return;
    const op::AcceptPlan p = op::planDeleteOption(m_doc, g.toStdString(), o.toStdString());
    if (!p.ok) return;
    if (m_h.ask && !m_h.ask(qtr("Delete Option"), qtr("Delete option %1 of %2 and its %3 objects? One undo step takes it back.", o, g, p.dropCount()))) return;
    m_h.edit(qtr("Delete Option"), [&](dn::Document& d) { op::deleteOption(d, g.toStdString(), o.toStdString()); });
    if (m_h.say) m_h.say(qtr("Design options: option %1 deleted from %2.", o, g));
}

void DesignOptionsPanel::exportCsv()
{
    const QString g = group();
    if (g.isEmpty()) return;
    const QString f = QFileDialog::getSaveFileName(this, qtr("Export CSV"), g + QStringLiteral(".csv"), qtr("CSV (*.csv)"));
    if (f.isEmpty()) return;
    QFile file(f);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (m_h.say) m_h.say(file.errorString());
        return;
    }
    file.write(QByteArray::fromStdString(op::tableCsv(op::compare(m_doc, g.toStdString()))));
    if (m_h.say) m_h.say(qtr("Design options: the comparison of %1 is in %2.", g, f));
}

// ================================================================ comparison window

DesignOptionsCompare::DesignOptionsCompare(const dn::Document& doc, Hooks hooks, QWidget* parent)
    : QWidget(parent, Qt::Tool), m_doc(doc), m_h(std::move(hooks))
{
    setObjectName(QStringLiteral("designOptionsCompare"));
    setWindowTitle(qtr("Compare Design Options"));
    resize(1180, 560);
    const Look l = lookOf(this);
    auto* box = new QVBoxLayout(this);
    box->setContentsMargins(10, 8, 10, 8);
    auto* bar = new QHBoxLayout;
    m_mode = new QComboBox(this);
    m_mode->addItems({qtr("Side by side (the viewport)"), qtr("Comparison image (diagram)")});
    bar->addWidget(m_mode);
    m_style = new QComboBox(this);
    if (m_h.styles)
        for (const QString& s : m_h.styles()) m_style->addItem(s);
    m_style->setToolTip(qtr("Diagram style"));
    bar->addWidget(m_style);
    m_view = new QComboBox(this);
    m_view->addItems({qtr("Axonometric"), qtr("Plan"), qtr("Viewport direction")});
    bar->addWidget(m_view);
    bar->addStretch(1);
    auto* refreshButton = new QPushButton(qtr("Refresh"), this);
    connect(refreshButton, &QPushButton::clicked, this, [this] { refresh(); });
    bar->addWidget(refreshButton);
    m_export = new QPushButton(qtr("Export..."), this);
    connect(m_export, &QPushButton::clicked, this, [this] {
        const bool sheet = mode() == 1;
        const QString f = QFileDialog::getSaveFileName(this, qtr("Export"), m_groupName + (sheet ? QStringLiteral(".svg") : QStringLiteral(".png")),
                                                       sheet ? qtr("SVG (*.svg);;PDF (*.pdf);;PNG (*.png)") : qtr("PNG (*.png)"));
        if (!f.isEmpty()) m_status->setText(exportTo(f));
    });
    bar->addWidget(m_export);
    box->addLayout(bar);
    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(false);
    m_scroll->setAlignment(Qt::AlignCenter);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_picture = new QLabel(m_scroll);
    m_picture->setObjectName(QStringLiteral("compareImage"));
    m_picture->installEventFilter(this);
    m_picture->setCursor(Qt::PointingHandCursor);
    m_scroll->setWidget(m_picture);
    box->addWidget(m_scroll, 1);
    m_status = new QLabel(this);
    m_status->setStyleSheet(QStringLiteral("color: %1;").arg(l.soft.name()));
    box->addWidget(m_status);
    auto changed = [this] {
        m_style->setEnabled(mode() == 1);
        m_view->setEnabled(mode() == 1);
        refresh();
    };
    connect(m_mode, &QComboBox::currentIndexChanged, this, changed);
    connect(m_style, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
    connect(m_view, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
    m_later = new QTimer(this);
    m_later->setSingleShot(true);
    m_later->setInterval(350);
    connect(m_later, &QTimer::timeout, this, [this] { refresh(); });
    // Side by side follows the active viewport's camera.
    m_follow = new QTimer(this);
    m_follow->setInterval(500);
    connect(m_follow, &QTimer::timeout, this, [this] {
        if (!isVisible() || mode() != 0 || !m_h.cameraKey) return;
        const QString k = m_h.cameraKey();
        if (k != m_lastCamera) {
            m_lastCamera = k;
            refresh();
        }
    });
    m_follow->start();
    m_style->setEnabled(false);
    m_view->setEnabled(false);
}

int DesignOptionsCompare::mode() const { return m_mode->currentIndex(); }

void DesignOptionsCompare::showGroup(const QString& group, int mode)
{
    m_groupName = group;
    setWindowTitle(qtr("Compare Design Options: %1", group));
    {
        QSignalBlocker b(m_mode);
        m_mode->setCurrentIndex(mode);
    }
    m_style->setEnabled(mode == 1);
    m_view->setEnabled(mode == 1);
    if (m_h.cameraKey) m_lastCamera = m_h.cameraKey();
    refresh();
}

void DesignOptionsCompare::documentChanged()
{
    if (isVisible()) m_later->start();
}

void DesignOptionsCompare::refresh()
{
    if (m_groupName.isEmpty()) return;
    QString why;
    const int n = int([&] {
        const op::Set s = op::read(m_doc);
        const int g = s.find(m_groupName.toStdString());
        return g < 0 ? size_t(0) : s.groups[size_t(g)].options.size();
    }());
    m_tiles = n;
    if (n == 0) {
        m_image = QImage();
        m_picture->clear();
        m_status->setText(qtr("%1 has no options (accepted or deleted).", m_groupName));
        return;
    }
    if (mode() == 0) {
        const int avail = std::max(240, m_scroll->viewport()->width() - 8);
        m_tileWidth = std::clamp(avail / std::min(n, 4), 240, 520);
        m_image = m_h.sideBySide ? m_h.sideBySide(m_groupName, m_tileWidth, &why) : QImage();
    } else {
        m_image = m_h.sheet ? m_h.sheet(m_groupName, m_style->currentText(), m_view->currentIndex(), &why) : QImage();
    }
    if (m_image.isNull()) {
        m_picture->clear();
        m_status->setText(why);
        return;
    }
    QPixmap pm = QPixmap::fromImage(m_image);
    m_picture->setPixmap(pm);
    m_picture->resize(pm.deviceIndependentSize().toSize());
    m_status->setText(mode() == 0 ? qtr("%1 options as the active viewport shows them (it follows the view). Click one to make it primary.", n)
                                  : qtr("%1 options, one tile each, the shared objects drawn faint as context.", n));
}

QString DesignOptionsCompare::exportTo(const QString& path)
{
    QString why;
    if (mode() == 1) {
        if (!m_h.writeSheet || !m_h.writeSheet(m_groupName, m_style->currentText(), m_view->currentIndex(), path, &why)) return why;
        return qtr("Written to %1.", path);
    }
    if (m_image.isNull() || !m_image.save(path)) return qtr("Could not write %1.", path);
    return qtr("Written to %1.", path);
}

bool DesignOptionsCompare::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_picture && e->type() == QEvent::MouseButtonRelease && mode() == 0 && m_tiles > 0 && m_h.pick) {
        const auto* me = static_cast<QMouseEvent*>(e);
        const int perRow = std::min(m_tiles, 4);
        const double tileW = double(m_picture->width()) / perRow;
        const int rowsN = (m_tiles + perRow - 1) / perRow;
        const double tileH = double(m_picture->height()) / std::max(1, rowsN);
        const int i = int(me->position().y() / tileH) * perRow + int(me->position().x() / tileW);
        if (i >= 0 && i < m_tiles) m_h.pick(m_groupName, i);
        return true;
    }
    return QWidget::eventFilter(o, e);
}
