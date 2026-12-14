// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51D: see DiagramViewsWindow.h.
#include "FloatAboveMain.h"
#include "DiagramViewsWindow.h"

#include <QComboBox>
#include <QDateTime>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShowEvent>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "DiagramPaint.h"
#include "DiagramWindow.h"
#include "Language.h"
#include "core/DesignOptions.h"
#include "core/Document.h"

namespace dv = dn::dviews;

namespace {

QString kindLabel(dv::Kind k)
{
    switch (k) {
    case dv::Kind::Plan: return qtr("Plan (cut at a floor)");
    case dv::Kind::Section: return qtr("Section (a cut line)");
    case dv::Kind::Axon: return qtr("Axonometric");
    case dv::Kind::Elevation: return qtr("Elevation");
    case dv::Kind::Steps: return qtr("Step massing (storyboard)");
    case dv::Kind::Analysis: return qtr("Analysis (node graph)");
    case dv::Kind::Schedule: return qtr("Schedule card");
    case dv::Kind::Structure: return qtr("Structure card");
    case dv::Kind::Options: return qtr("Design option comparison");
    }
    return {};
}

const std::vector<dv::Kind>& allKinds()
{
    static const std::vector<dv::Kind> k{dv::Kind::Plan, dv::Kind::Section, dv::Kind::Axon, dv::Kind::Elevation, dv::Kind::Steps,
                                         dv::Kind::Analysis, dv::Kind::Schedule, dv::Kind::Structure, dv::Kind::Options};
    return k;
}

QString qs(const std::string& s) { return QString::fromStdString(s); }

}  // namespace

DiagramViewsWindow::DiagramViewsWindow(QWidget* parent, dn::Document& doc, Hooks hooks, const QString& only)
    : QWidget(parent, kFloatAboveMain), m_doc(doc), m_hooks(std::move(hooks)), m_only(only)
{
    floatAboveMain(this);  // stays above the main window (FloatAboveMain.h)
    setObjectName(only.isEmpty() ? QStringLiteral("DiagramViewsWindow") : QStringLiteral("DiagramViewsPopOut"));
    setWindowTitle(only.isEmpty() ? qtr("Diagram Views") : qtr("Diagram View: %1", only));
    resize(only.isEmpty() ? 1240 : 900, only.isEmpty() ? 820 : 700);
    m_idle = new QTimer(this);
    m_idle->setSingleShot(true);
    m_idle->setInterval(kIdleMs);
    connect(m_idle, &QTimer::timeout, this, &DiagramViewsWindow::idle);

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(10);

    if (only.isEmpty()) {
        auto* left = new QVBoxLayout;
        left->setSpacing(6);
        m_list = new QListWidget(this);
        m_list->setObjectName(QStringLiteral("diagramViewsList"));
        m_list->setMinimumWidth(270);
        left->addWidget(m_list, 2);
        auto* buttons = new QHBoxLayout;
        auto* add = new QToolButton(this);
        add->setObjectName(QStringLiteral("diagramViewsNew"));
        add->setText(qtr("New View"));
        add->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(add);
        for (dv::Kind k : allKinds()) menu->addAction(kindLabel(k), this, [this, k] { newView(k); });
        add->setMenu(menu);
        auto* sheet = new QPushButton(qtr("New Sheet"), this);
        sheet->setObjectName(QStringLiteral("diagramViewsNewSheet"));
        sheet->setToolTip(qtr("A sheet of the views in the list, in a grid under a title band"));
        auto* del = new QPushButton(qtr("Delete"), this);
        del->setObjectName(QStringLiteral("diagramViewsDelete"));
        buttons->addWidget(add);
        buttons->addWidget(sheet);
        buttons->addWidget(del);
        left->addLayout(buttons);
        connect(sheet, &QPushButton::clicked, this, [this] { newSheet(); });
        connect(del, &QPushButton::clicked, this, [this] { removeCurrent(); });
        connect(m_list, &QListWidget::currentRowChanged, this, [this](int) {
            if (m_filling) return;
            QListWidgetItem* it = m_list->currentItem();
            if (!it || it->data(Qt::UserRole).toString().isEmpty()) return;
            m_current = it->data(Qt::UserRole).toString();
            fillForm();
            redraw();
        });

        // The view's form.
        m_viewForm = new QWidget(this);
        auto* f = new QFormLayout(m_viewForm);
        f->setContentsMargins(0, 0, 0, 0);
        m_name = new QLineEdit(m_viewForm);
        m_kind = new QComboBox(m_viewForm);
        for (dv::Kind k : allKinds()) m_kind->addItem(kindLabel(k), qs(dv::kindName(k)));
        m_style = new QComboBox(m_viewForm);
        m_title = new QLineEdit(m_viewForm);
        m_title->setPlaceholderText(qtr("From the kind and the name"));
        m_caption = new QLineEdit(m_viewForm);
        m_caption->setPlaceholderText(qtr("From the numbers"));
        m_layers = new QLineEdit(m_viewForm);
        m_layers->setPlaceholderText(qtr("All shown (or: Massing, Site)"));
        m_option = new QComboBox(m_viewForm);
        m_level = new QComboBox(m_viewForm);
        m_level->setEditable(true);
        m_cut = new QDoubleSpinBox(m_viewForm);
        m_cut->setRange(0, 20);
        m_cut->setDecimals(2);
        m_cut->setSingleStep(0.1);
        m_cut->setSuffix(QStringLiteral(" m"));
        m_facing = new QComboBox(m_viewForm);
        m_facing->addItem(qtr("South"), QStringLiteral("south"));
        m_facing->addItem(qtr("North"), QStringLiteral("north"));
        m_facing->addItem(qtr("East"), QStringLiteral("east"));
        m_facing->addItem(qtr("West"), QStringLiteral("west"));
        m_hidden = new QComboBox(m_viewForm);
        m_hidden->addItem(qtr("Not drawn"), QStringLiteral("none"));
        m_hidden->addItem(qtr("Very light grey"), QStringLiteral("light"));
        m_hidden->addItem(qtr("As the style draws them"), QStringLiteral("style"));
        m_hidden->setToolTip(qtr("Black dashes mean the step before in the diagram grammar, so hidden edges are not drawn by default"));
        m_look = new QComboBox(m_viewForm);
        m_look->addItem(qtr("Axonometric"), QString());
        m_look->addItem(qtr("Plan"), QStringLiteral("plan"));
        auto* eye = new QPushButton(qtr("Eye from the Viewport"), m_viewForm);
        eye->setObjectName(QStringLiteral("diagramViewsEye"));
        eye->setToolTip(qtr("The axonometric looks the way the active viewport does"));
        auto* line = new QPushButton(qtr("Cut Line from Selected Line"), m_viewForm);
        line->setObjectName(QStringLiteral("diagramViewsLine"));
        line->setToolTip(qtr("The section cuts along the selected line and looks to its left"));
        f->addRow(qtr("Name"), m_name);
        f->addRow(qtr("Kind"), m_kind);
        f->addRow(qtr("Style"), m_style);
        f->addRow(qtr("Title"), m_title);
        f->addRow(qtr("Caption"), m_caption);
        f->addRow(qtr("Layers"), m_layers);
        f->addRow(qtr("Design option"), m_option);
        f->addRow(qtr("Floor"), m_level);
        f->addRow(qtr("Cut above floor"), m_cut);
        f->addRow(qtr("Side"), m_facing);
        f->addRow(qtr("Hidden edges"), m_hidden);
        f->addRow(qtr("Look"), m_look);
        auto* row = new QHBoxLayout;
        row->addWidget(eye);
        row->addWidget(line);
        f->addRow(row);
        left->addWidget(m_viewForm, 3);
        for (QLineEdit* e : {m_name, m_title, m_caption, m_layers}) connect(e, &QLineEdit::editingFinished, this, &DiagramViewsWindow::formChanged);
        for (QComboBox* c : {m_kind, m_style, m_option, m_facing, m_hidden, m_look})
            connect(c, &QComboBox::currentIndexChanged, this, &DiagramViewsWindow::formChanged);
        connect(m_level, &QComboBox::currentTextChanged, this, [this] {
            if (!m_level->hasFocus()) formChanged();
        });
        connect(m_level->lineEdit(), &QLineEdit::editingFinished, this, &DiagramViewsWindow::formChanged);
        connect(m_cut, &QDoubleSpinBox::editingFinished, this, &DiagramViewsWindow::formChanged);
        connect(eye, &QPushButton::clicked, this, [this] {
            const int i = m_set.findView(m_current.toStdString());
            if (i < 0 || !m_hooks.viewportFrom) return;
            const ON_3dVector from = m_hooks.viewportFrom();
            if (!from.IsValid()) return;
            m_set.views[size_t(i)].from = from;
            if (m_set.views[size_t(i)].kind != dv::Kind::Steps && m_set.views[size_t(i)].kind != dv::Kind::Options)
                m_set.views[size_t(i)].kind = dv::Kind::Axon;
            dv::store(m_doc, m_set, "Diagram view eye");
            fillForm();
            redraw();
        });
        connect(line, &QPushButton::clicked, this, [this] {
            const int i = m_set.findView(m_current.toStdString());
            if (i < 0 || !m_hooks.selectedLine) return;
            const auto l = m_hooks.selectedLine();
            if (!l) {
                if (m_hooks.say) m_hooks.say(qtr("Diagram Views: select a line (two points) to cut along first."));
                return;
            }
            m_set.views[size_t(i)].line = *l;
            m_set.views[size_t(i)].kind = dv::Kind::Section;
            dv::store(m_doc, m_set, "Diagram view cut line");
            fillForm();
            redraw();
        });

        // The sheet's form.
        m_sheetForm = new QWidget(this);
        auto* g = new QFormLayout(m_sheetForm);
        g->setContentsMargins(0, 0, 0, 0);
        m_sheetName = new QLineEdit(m_sheetForm);
        m_sheetTitle = new QLineEdit(m_sheetForm);
        m_sheetTitle->setPlaceholderText(qtr("SCHEME B  方案 B"));
        m_sheetCaption = new QLineEdit(m_sheetForm);
        m_columns = new QSpinBox(m_sheetForm);
        m_columns->setRange(1, 8);
        m_sheetViews = new QListWidget(m_sheetForm);
        m_sheetViews->setObjectName(QStringLiteral("diagramViewsSheetViews"));
        m_sheetViews->setDragDropMode(QAbstractItemView::InternalMove);
        g->addRow(qtr("Name"), m_sheetName);
        g->addRow(qtr("Title"), m_sheetTitle);
        g->addRow(qtr("Caption"), m_sheetCaption);
        g->addRow(qtr("Columns"), m_columns);
        g->addRow(qtr("Views (tick, drag to order)"), m_sheetViews);
        left->addWidget(m_sheetForm, 3);
        for (QLineEdit* e : {m_sheetName, m_sheetTitle, m_sheetCaption}) connect(e, &QLineEdit::editingFinished, this, &DiagramViewsWindow::sheetFormChanged);
        connect(m_columns, &QSpinBox::editingFinished, this, &DiagramViewsWindow::sheetFormChanged);
        connect(m_sheetViews, &QListWidget::itemChanged, this, [this] { sheetFormChanged(); });
        connect(m_sheetViews->model(), &QAbstractItemModel::rowsMoved, this, [this] { sheetFormChanged(); });
        m_sheetForm->hide();
        auto* leftBox = new QWidget(this);
        leftBox->setLayout(left);
        leftBox->setMaximumWidth(380);
        root->addWidget(leftBox);
    }

    auto* right = new QVBoxLayout;
    m_scroll = new QScrollArea(this);
    m_scroll->setAlignment(Qt::AlignCenter);
    m_scroll->setStyleSheet(QStringLiteral("QScrollArea { background: #f4f4f2; border: none; }"));
    m_picture = new QLabel(m_scroll);
    m_picture->setObjectName(QStringLiteral("diagramViewsPicture"));
    m_picture->setAlignment(Qt::AlignCenter);
    m_scroll->setWidget(m_picture);
    m_scroll->setWidgetResizable(true);
    right->addWidget(m_scroll, 1);
    auto* foot = new QHBoxLayout;
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("diagramViewsStatus"));
    m_status->setWordWrap(true);
    foot->addWidget(m_status, 1);
    if (only.isEmpty()) {
        auto* pop = new QPushButton(qtr("Pop Out"), this);
        pop->setObjectName(QStringLiteral("diagramViewsPopOut"));
        pop->setToolTip(qtr("This view or sheet in a window of its own, live as well"));
        connect(pop, &QPushButton::clicked, this, [this] { popOut(); });
        foot->addWidget(pop);
    }
    for (const auto& [ext, label] : {std::pair<QString, QString>{QStringLiteral("svg"), qtr("Export SVG...")},
                                     {QStringLiteral("pdf"), qtr("Export PDF...")},
                                     {QStringLiteral("png"), qtr("Export PNG (2x)...")}}) {
        auto* b = new QPushButton(label, this);
        b->setObjectName(QStringLiteral("diagramViewsExport_") + ext);
        connect(b, &QPushButton::clicked, this, [this, ext = ext] { exportAs(ext); });
        foot->addWidget(b);
    }
    right->addLayout(foot);
    root->addLayout(right, 1);

    m_current = only;
    refreshList();
}

bool DiagramViewsWindow::currentIsSheet() const
{
    return m_set.findView(m_current.toStdString()) < 0 && m_set.findSheet(m_current.toStdString()) >= 0;
}

void DiagramViewsWindow::refreshList()
{
    m_set = dv::read(m_doc);
    if (m_current.isEmpty() || (m_set.findView(m_current.toStdString()) < 0 && m_set.findSheet(m_current.toStdString()) < 0)) {
        if (!m_only.isEmpty()) {
            // A popped-out window whose view went: it says so.
        } else if (!m_set.views.empty()) m_current = qs(m_set.views.front().name);
        else if (!m_set.sheets.empty()) m_current = qs(m_set.sheets.front().name);
        else m_current.clear();
    }
    if (!m_list) return;
    m_filling = true;
    m_list->clear();
    auto header = [&](const QString& t) {
        auto* it = new QListWidgetItem(t, m_list);
        it->setFlags(Qt::NoItemFlags);
        QFont f = it->font();
        f.setBold(true);
        it->setFont(f);
    };
    header(qtr("VIEWS"));
    for (const auto& v : m_set.views) {
        auto* it = new QListWidgetItem(QStringLiteral("  ") + qs(v.name) + QStringLiteral("  ·  ") + kindLabel(v.kind), m_list);
        it->setData(Qt::UserRole, qs(v.name));
        it->setToolTip(qs(dv::describe(v)));
        if (qs(v.name) == m_current) m_list->setCurrentItem(it);
    }
    header(qtr("SHEETS"));
    for (const auto& s : m_set.sheets) {
        auto* it = new QListWidgetItem(QStringLiteral("  ▦ ") + qs(s.name), m_list);  // i18n: as is
        it->setData(Qt::UserRole, qs(s.name));
        it->setToolTip(qs(dv::describe(s)));
        if (qs(s.name) == m_current) m_list->setCurrentItem(it);
    }
    m_filling = false;
    fillForm();
}

void DiagramViewsWindow::fillForm()
{
    if (!m_viewForm) return;
    m_filling = true;
    const int vi = m_set.findView(m_current.toStdString());
    const int si = m_set.findSheet(m_current.toStdString());
    m_viewForm->setVisible(vi >= 0);
    m_sheetForm->setVisible(vi < 0 && si >= 0);
    if (vi >= 0) {
        const dv::View& v = m_set.views[size_t(vi)];
        m_name->setText(qs(v.name));
        m_kind->setCurrentIndex(m_kind->findData(qs(dv::kindName(v.kind))));
        m_style->clear();
        reloadDiagramUserStyles();
        for (const dn::DiagramStyle* st : dn::allDiagramStyles())
            m_style->addItem(qs(st->name) + (st->nameZh.empty() ? QString() : QStringLiteral("  ") + qs(st->nameZh)), qs(st->id));
        const int sIdx = v.style.empty() ? 0 : m_style->findData(qs(dn::diagramStyle(v.style).id));
        m_style->setCurrentIndex(std::max(0, sIdx));
        m_title->setText(qs(v.title));
        m_caption->setText(qs(v.caption));
        QStringList layers;
        for (const auto& l : v.layers) layers << qs(l);
        m_layers->setText(layers.join(QStringLiteral(", ")));
        m_option->clear();
        m_option->addItem(qtr("As the model (primary options)"), QString());
        const dn::options::Set os = dn::options::read(m_doc);
        for (const auto& g : os.groups)
            for (const auto& o : g.options) m_option->addItem(qs(g.name) + QStringLiteral(" / ") + qs(o.name), qs(g.name) + QChar(0x1f) + qs(o.name));
        if (v.kind == dv::Kind::Options) {
            m_option->clear();
            m_option->addItem(qtr("The first group"), QString());
            for (const auto& g : os.groups) m_option->addItem(qs(g.name), qs(g.name) + QChar(0x1f));
        }
        const QString key = v.group.empty() ? QString() : qs(v.group) + QChar(0x1f) + qs(v.option);
        m_option->setCurrentIndex(std::max(0, m_option->findData(key)));
        m_level->clear();
        m_level->addItem(qtr("From above (no cut)"), QString());
        for (const auto& [label, z] : dv::floors(m_doc)) m_level->addItem(qs(label), qs(label));
        const int li = m_level->findData(qs(v.level));
        if (li >= 0) m_level->setCurrentIndex(li);
        else m_level->setEditText(qs(v.level));
        m_cut->setValue(v.cut);
        m_facing->setCurrentIndex(std::max(0, m_facing->findData(qs(v.facing))));
        m_hidden->setCurrentIndex(std::max(0, m_hidden->findData(qs(v.hidden))));
        m_look->setCurrentIndex(v.look == "plan" ? 1 : 0);
        const bool model = dv::drawsModel(v.kind);
        m_layers->setEnabled(model);
        m_option->setEnabled(model || v.kind == dv::Kind::Schedule || v.kind == dv::Kind::Options);
        m_level->setEnabled(v.kind == dv::Kind::Plan);
        m_cut->setEnabled(v.kind == dv::Kind::Plan);
        m_facing->setEnabled(v.kind == dv::Kind::Elevation);
        m_hidden->setEnabled(model || v.kind == dv::Kind::Steps || v.kind == dv::Kind::Options);
        m_look->setEnabled(v.kind == dv::Kind::Steps || v.kind == dv::Kind::Options || v.kind == dv::Kind::Analysis);
    } else if (si >= 0) {
        const dv::Sheet& s = m_set.sheets[size_t(si)];
        m_sheetName->setText(qs(s.name));
        m_sheetTitle->setText(qs(s.title));
        m_sheetCaption->setText(qs(s.caption));
        m_columns->setValue(s.columns);
        m_sheetViews->clear();
        // Its views first, in order, ticked; then the others.
        for (const auto& n : s.views)
            if (m_set.findView(n) >= 0) {
                auto* it = new QListWidgetItem(qs(n), m_sheetViews);
                it->setFlags(it->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled);
                it->setCheckState(Qt::Checked);
            }
        for (const auto& v : m_set.views)
            if (std::find(s.views.begin(), s.views.end(), v.name) == s.views.end()) {
                auto* it = new QListWidgetItem(qs(v.name), m_sheetViews);
                it->setFlags(it->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled);
                it->setCheckState(Qt::Unchecked);
            }
    }
    m_filling = false;
}

void DiagramViewsWindow::formChanged()
{
    if (m_filling || !m_viewForm) return;
    const int vi = m_set.findView(m_current.toStdString());
    if (vi < 0) return;
    dv::View v = m_set.views[size_t(vi)];
    const std::string name = m_name->text().trimmed().toStdString();
    if (!name.empty() && name != v.name) {
        const int clash = m_set.findView(name);
        if ((clash >= 0 && clash != vi) || m_set.findSheet(name) >= 0) {
            if (m_hooks.say) m_hooks.say(qtr("Diagram Views: there is already a view or sheet named %1.", qs(name)));
            m_name->setText(qs(v.name));
        } else {
            for (auto& s : m_set.sheets)
                for (auto& n : s.views)
                    if (n == v.name) n = name;  // the sheets follow the new name
            v.name = name;
        }
    }
    if (auto k = dv::kindFromName(m_kind->currentData().toString().toStdString())) v.kind = *k;
    v.style = m_style->currentIndex() <= 0 ? std::string() : m_style->currentData().toString().toStdString();
    v.title = m_title->text().trimmed().toStdString();
    v.caption = m_caption->text().trimmed().toStdString();
    v.layers.clear();
    for (const QString& l : m_layers->text().split(u',', Qt::SkipEmptyParts))
        if (!l.trimmed().isEmpty()) v.layers.push_back(l.trimmed().toStdString());
    const QString opt = m_option->currentData().toString();
    v.group = opt.section(QChar(0x1f), 0, 0).toStdString();
    v.option = opt.section(QChar(0x1f), 1).toStdString();
    const QString lvl = m_level->currentIndex() > 0 && m_level->currentText() == m_level->itemText(m_level->currentIndex())
                            ? m_level->currentData().toString()
                            : (m_level->currentIndex() == 0 && m_level->currentText() == m_level->itemText(0) ? QString() : m_level->currentText().trimmed());
    v.level = lvl.toStdString();
    v.cut = m_cut->value();
    v.facing = m_facing->currentData().toString().toStdString();
    v.hidden = m_hidden->currentData().toString().toStdString();
    v.look = m_look->currentData().toString().toStdString();
    if (v == m_set.views[size_t(vi)]) return;
    m_set.views[size_t(vi)] = v;
    m_current = qs(v.name);
    dv::store(m_doc, m_set, "Diagram view");
    refreshList();
    redraw();
}

void DiagramViewsWindow::sheetFormChanged()
{
    if (m_filling || !m_sheetForm) return;
    const int si = m_set.findSheet(m_current.toStdString());
    if (si < 0) return;
    dv::Sheet s = m_set.sheets[size_t(si)];
    const std::string name = m_sheetName->text().trimmed().toStdString();
    if (!name.empty() && name != s.name && m_set.findView(name) < 0 && m_set.findSheet(name) < 0) s.name = name;
    s.title = m_sheetTitle->text().trimmed().toStdString();
    s.caption = m_sheetCaption->text().trimmed().toStdString();
    s.columns = m_columns->value();
    s.views.clear();
    for (int i = 0; i < m_sheetViews->count(); ++i)
        if (m_sheetViews->item(i)->checkState() == Qt::Checked) s.views.push_back(m_sheetViews->item(i)->text().toStdString());
    if (s == m_set.sheets[size_t(si)]) return;
    m_set.sheets[size_t(si)] = s;
    m_current = qs(s.name);
    dv::store(m_doc, m_set, "Diagram sheet");
    refreshList();
    redraw();
}

void DiagramViewsWindow::newView(dv::Kind k)
{
    dv::View v;
    v.kind = k;
    v.name = dv::freeName(m_set, dv::kindTitle(k).substr(dv::kindTitle(k).find("  ") + 2));
    if (k == dv::Kind::Plan) {
        const auto fl = dv::floors(m_doc);
        if (!fl.empty()) v.level = fl.front().first;
    }
    if (k == dv::Kind::Axon && m_hooks.viewportFrom) {
        const ON_3dVector from = m_hooks.viewportFrom();
        if (from.IsValid() && std::abs(from.z) > 0.05) v.from = from;
    }
    if (k == dv::Kind::Section && m_hooks.selectedLine)
        if (auto l = m_hooks.selectedLine()) v.line = *l;
    m_set.views.push_back(v);
    m_current = qs(v.name);
    dv::store(m_doc, m_set, "New diagram view");
    refreshList();
    redraw();
}

void DiagramViewsWindow::newSheet()
{
    dv::Sheet s;
    s.name = dv::freeName(m_set, qtr("Sheet").toStdString());
    for (const auto& v : m_set.views) s.views.push_back(v.name);
    m_set.sheets.push_back(s);
    m_current = qs(s.name);
    dv::store(m_doc, m_set, "New diagram sheet");
    refreshList();
    redraw();
}

void DiagramViewsWindow::removeCurrent()
{
    const int vi = m_set.findView(m_current.toStdString()), si = m_set.findSheet(m_current.toStdString());
    if (vi >= 0) m_set.views.erase(m_set.views.begin() + vi);
    else if (si >= 0) m_set.sheets.erase(m_set.sheets.begin() + si);
    else return;
    m_current.clear();
    dv::store(m_doc, m_set, "Delete diagram view");  // undoable
    refreshList();
    redraw();
}

void DiagramViewsWindow::popOut()
{
    if (m_current.isEmpty()) return;
    auto* w = new DiagramViewsWindow(parentWidget(), m_doc, m_hooks, m_current);
    w->setAttribute(Qt::WA_DeleteOnClose);
    m_popped.append(w);
    w->show();
    w->redraw();
}

bool DiagramViewsWindow::select(const QString& name)
{
    m_set = dv::read(m_doc);
    const int vi = m_set.findView(name.toStdString()), si = m_set.findSheet(name.toStdString());
    if (vi < 0 && si < 0) return false;
    m_current = vi >= 0 ? qs(m_set.views[size_t(vi)].name) : qs(m_set.sheets[size_t(si)].name);
    refreshList();
    redraw();
    return true;
}

void DiagramViewsWindow::documentChanged()
{
    for (const auto& p : m_popped)
        if (p) p->documentChanged();
    if (!isVisible()) {
        m_stale = true;  // drawn when it is shown again
        return;
    }
    m_idle->start();  // a second after the last change
}

void DiagramViewsWindow::idle()
{
    if (m_hooks.busy && m_hooks.busy()) {
        m_idle->start();
        return;
    }
    if (dv::signature(m_doc) == m_signature && !m_stale) return;
    const dv::Set before = m_set;
    m_set = dv::read(m_doc);
    if (!(m_set == before)) refreshList();
    redraw();
}

void DiagramViewsWindow::redraw()
{
    m_stale = false;
    m_signature = dv::signature(m_doc);
    m_set = dv::read(m_doc);
    const dv::Sources src = m_hooks.sources ? m_hooks.sources() : dv::Sources{};
    const int vi = m_set.findView(m_current.toStdString()), si = m_set.findSheet(m_current.toStdString());
    if (vi >= 0) m_drawn = dv::draw(m_doc, m_set.views[size_t(vi)], src);
    else if (si >= 0) m_drawn = dv::drawSheet(m_doc, m_set, m_set.sheets[size_t(si)], src);
    else m_drawn = {};
    ++m_redraws;
    showPicture();
    QStringList status;
    if (vi < 0 && si < 0)
        status << (m_current.isEmpty() ? qtr("No diagram views yet: New View makes one (a plan, a section, an axonometric, a card ...).")
                                       : qtr("%1 is not in the model any more.", m_current));
    else
        status << qtr("Drawn %1 · live: drawn again a second after the model stops changing.", QTime::currentTime().toString(QStringLiteral("HH:mm:ss")));
    for (const auto& n : m_drawn.numbers) status << qs(n);
    for (const auto& p : m_drawn.problems) status << qtr("check: %1", qs(p));
    for (const auto& n : m_drawn.notes) status << qtr("note: %1", qs(n));
    m_status->setText(status.join(QLatin1Char('\n')));
}

void DiagramViewsWindow::showPicture()
{
    if (m_drawn.sheet.width <= 0) {
        m_picture->setPixmap(QPixmap());
        return;
    }
    const double room = std::max(200, m_scroll->viewport()->width() - 24);
    const double dpr = devicePixelRatioF();
    const double scale = std::clamp(room / m_drawn.sheet.width, 0.3, 2.0);
    QImage img = diagramImage(m_drawn.sheet, scale * dpr);
    img.setDevicePixelRatio(dpr);
    m_picture->setPixmap(QPixmap::fromImage(img));
}

void DiagramViewsWindow::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    if (m_stale || dv::signature(m_doc) != m_signature) {
        refreshList();
        redraw();
    }
}

void DiagramViewsWindow::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    showPicture();
}

QString DiagramViewsWindow::exportTo(const QString& path)
{
    QString why;
    if (m_drawn.sheet.tiles.empty()) return qtr("Diagram Views: nothing drawn to export.");
    if (!writeDiagramFile(m_drawn.sheet, path, &why)) return qtr("Diagram Views: %1 was not written: %2", QFileInfo(path).fileName(), why);
    return qtr("Diagram Views: %1 written to %2.", m_current, path);
}

void DiagramViewsWindow::exportAs(const QString& ext)
{
    if (m_current.isEmpty()) return;
    const QString path = QFileDialog::getSaveFileName(this, qtr("Export %1", m_current), m_current + QLatin1Char('.') + ext,
                                                      QStringLiteral("*.") + ext);
    if (path.isEmpty()) return;
    const QString said = exportTo(path);
    if (m_hooks.say) m_hooks.say(said);
}
