// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "TraceryPanel.h"

#include <algorithm>
#include <cmath>
#include <set>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "GenerativePanel.h"
#include "PlaceholderIcon.h"
#include "Language.h"
#include "core/Document.h"
#include "core/TraceryDesign.h"
#include "core/History.h"
#include "core/TraceryDoc.h"
#include "core/TraceryPanels.h"
#include "core/TraceryPattern.h"
#include "core/Framing.h"
#include "core/TracerySolid.h"

namespace tr = dn::tracery;

namespace {

const QColor kOk(58, 150, 92);
const QColor kFailed(210, 60, 42);
const QColor kBlocked(138, 133, 120);
const QColor kAmbiguous(214, 150, 30);
const QColor kInk(29, 27, 24);
const QColor kPaper(251, 250, 246);

QIcon dot(const QColor& c)
{
    QPixmap pm(24, 24);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawEllipse(QRectF(6, 6, 12, 12));
    return QIcon(pm);
}

QColor statusColour(tr::Status s, bool ambiguous)
{
    if (s == tr::Status::Failed || s == tr::Status::Error) return kFailed;
    if (s == tr::Status::Blocked) return kBlocked;
    return ambiguous ? kAmbiguous : kOk;
}

QString q(const std::string& s) { return QString::fromStdString(s); }

QLabel* heading(const QString& text, QWidget* parent)
{
    auto* l = new QLabel(text, parent);
    QFont f = l->font();
    f.setBold(true);
    l->setFont(f);
    return l;
}

// A heading that folds what is under it (a design has fifteen values: folded, the steps come up).
QToolButton* foldHeading(const QString& text, const char* name, QWidget* parent, QWidget* section)
{
    auto* b = new QToolButton(parent);
    b->setObjectName(QString::fromLatin1(name));
    b->setText(text);
    b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    b->setArrowType(Qt::DownArrow);
    b->setAutoRaise(true);
    b->setCheckable(true);
    b->setChecked(true);
    b->setStyleSheet(QStringLiteral("QToolButton { border: none; padding: 2px 0px; }"));
    QFont f = b->font();
    f.setBold(true);
    b->setFont(f);
    b->setToolTip(qtr("Click to fold or unfold this part"));
    QObject::connect(b, &QToolButton::toggled, section, [b, section](bool open) {
        b->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        section->setVisible(open);
    });
    return b;
}

// A list that takes the width it is given (its longest entry does not widen the panel).
void narrow(QComboBox* c)
{
    c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    c->setMinimumContentsLength(5);
}

QString kindWord(const std::string& kind)
{
    if (kind == "design") return qtr("Design");
    if (kind == "graph") return qtr("Step graph");
    if (kind == "pattern") return qtr("Tracery pattern");
    if (kind == "solid") return qtr("Tracery solid");
    return q(kind);
}

// The first name of this stem no graph has: Trefoil1, Trefoil2 ...
std::string freeName(const dn::Document& doc, const std::string& stem)
{
    const auto names = tr::graphNames(doc);
    for (int k = 1;; ++k) {
        const std::string n = stem + std::to_string(k);
        if (std::find(names.begin(), names.end(), n) == names.end()) return n;
    }
}

bool finite(const QPointF& s) { return std::isfinite(s.x()) && std::isfinite(s.y()); }

}  // namespace

TraceryPanel::TraceryPanel(dn::Document& doc, Hooks hooks, QWidget* parent) : QWidget(parent), m_doc(doc), m_hooks(std::move(hooks))
{
    setObjectName(QStringLiteral("traceryPanel"));
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);
    m_scroll = scroll;
    auto* page = new QWidget(scroll);
    m_page = page;
    scroll->setWidget(page);
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(6);

    // ---- what there is
    {
        auto* row = new QHBoxLayout;
        row->addWidget(heading(qtr("Tracery"), page), 1);
        m_new = new QToolButton(page);
        m_new->setObjectName(QStringLiteral("New"));
        m_new->setText(qtr("New"));
        m_new->setCheckable(true);
        m_new->setToolTip(qtr("Shows the examples a new tracery starts from: click one and it is made"));
        connect(m_new, &QToolButton::toggled, this, [this](bool) { showParts(); });
        row->addWidget(m_new);
        m_edit = new QPushButton(qtr("Edit ..."), page);
        m_edit->setObjectName(QStringLiteral("Edit"));
        m_edit->setToolTip(qtr("Opens the command that made this pattern or solid again, with its own pictures and sliders"));
        connect(m_edit, &QPushButton::clicked, this, [this] {
            const tr::Entry* e = entry();
            if (!e || !m_hooks.run) return;
            if (e->kind == "pattern") m_hooks.run(QStringLiteral("TraceryField"), QStringLiteral("Edit=") + q(e->name));
            else if (e->kind == "solid") m_hooks.run(QStringLiteral("TracerySolid"), QStringLiteral("Solid=") + q(e->name));
        });
        row->addWidget(m_edit);
        m_delete = new QPushButton(qtr("Delete"), page);
        m_delete->setObjectName(QStringLiteral("Delete"));
        m_delete->setToolTip(qtr("Deletes the tracery chosen in the list from the model, with what is made from it. Asks first"));
        connect(m_delete, &QPushButton::clicked, this, [this] { askDelete(current()); });
        row->addWidget(m_delete);
        v->addLayout(row);
    }
    m_notice = new QLabel(page);
    m_notice->setObjectName(QStringLiteral("traceryNotice"));
    m_notice->setWordWrap(true);
    m_notice->setStyleSheet(QStringLiteral("QLabel { background: #FFF4D6; border: 1px solid #E5C76B; border-radius: 4px; padding: 4px; color: #5A4500; }"));
    m_notice->setVisible(false);
    v->addWidget(m_notice);
    buildStart(v);
    m_list = new QTreeWidget(page);
    m_list->setObjectName(QStringLiteral("traceryList"));
    m_list->setColumnCount(2);
    m_list->setHeaderLabels({qtr("Name"), qtr("What")});
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->setIconSize(QSize(28, 28));
    m_list->header()->setStretchLastSection(true);
    m_list->setToolTip(qtr("The tracery in this model. Click one to change it below"));
    connect(m_list, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) {
        if (m_filling || !item) return;
        const QString name = item->data(0, Qt::UserRole).toString();
        choose(name);
        if (const tr::Entry* e = entry(); e && e->object && !(m_hooks.busy && m_hooks.busy())) {
            m_doc.clearSelection();
            m_doc.select(e->object);
        }
    });
    v->addWidget(m_list);
    // the question before a tracery goes
    m_deleteBox = new QFrame(page);
    m_deleteBox->setObjectName(QStringLiteral("traceryDelete"));
    m_deleteBox->setFrameShape(QFrame::StyledPanel);
    {
        auto* dv = new QVBoxLayout(m_deleteBox);
        dv->setContentsMargins(6, 6, 6, 6);
        dv->setSpacing(4);
        m_deleteText = new QLabel(m_deleteBox);
        m_deleteText->setObjectName(QStringLiteral("deleteText"));
        m_deleteText->setWordWrap(true);
        dv->addWidget(m_deleteText);
        auto* row = new QHBoxLayout;
        auto* yes = new QPushButton(qtr("Delete"), m_deleteBox);
        yes->setObjectName(QStringLiteral("deleteYes"));
        yes->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        auto* no = new QPushButton(qtr("Keep"), m_deleteBox);
        no->setObjectName(QStringLiteral("deleteNo"));
        no->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        row->addWidget(yes, 1);
        row->addWidget(no, 1);
        dv->addLayout(row);
        connect(yes, &QPushButton::clicked, this, [this] { answerDelete(true); });
        connect(no, &QPushButton::clicked, this, [this] { answerDelete(false); });
    }
    m_deleteBox->setVisible(false);
    v->addWidget(m_deleteBox);
    m_summary = new QLabel(page);
    m_summary->setObjectName(QStringLiteral("tracerySummary"));
    m_summary->setWordWrap(true);
    v->addWidget(m_summary);
    m_goto = new QPushButton(page);
    m_goto->setObjectName(QStringLiteral("GoTo"));
    m_goto->setVisible(false);
    connect(m_goto, &QPushButton::clicked, this, [this] {
        if (const tr::Entry* e = entry(); e && !e->of.empty()) choose(q(e->of));
    });
    v->addWidget(m_goto);

    // ---- a design: the Tracery command's own rows (pictures for the frame and the motif, sliders by their names)
    m_designBox = new QWidget(page);
    m_designBox->setObjectName(QStringLiteral("traceryDesign"));
    {
        auto* dv = new QVBoxLayout(m_designBox);
        dv->setContentsMargins(0, 0, 0, 0);
        m_designBody = new QWidget(m_designBox);
        dv->addWidget(m_designBody);
    }
    v->addWidget(m_designBox);

    // ---- a step graph: its free values
    m_valuesPart = new QWidget(page);
    m_valuesPart->setObjectName(QStringLiteral("traceryValues"));
    {
        auto* pv = new QVBoxLayout(m_valuesPart);
        pv->setContentsMargins(0, 0, 0, 0);
        pv->setSpacing(6);
        m_rootsBox = new QWidget(m_valuesPart);
        m_rootsLayout = new QVBoxLayout(m_rootsBox);
        m_rootsLayout->setContentsMargins(0, 0, 0, 0);
        m_rootsLayout->setSpacing(6);
        pv->addWidget(foldHeading(qtr("Values"), "foldValues", m_valuesPart, m_rootsBox));
        pv->addWidget(m_rootsBox);
    }
    v->addWidget(m_valuesPart);

    // ---- the steps
    m_stepsPart = new QWidget(page);
    m_stepsPart->setObjectName(QStringLiteral("tracerySteps_part"));
    auto* stepsPartLayout = new QVBoxLayout(m_stepsPart);
    stepsPartLayout->setContentsMargins(0, 0, 0, 0);
    stepsPartLayout->setSpacing(6);
    auto* stepsBox = new QWidget(m_stepsPart);
    m_stepsBox = stepsBox;
    auto* stepsLayout = new QVBoxLayout(stepsBox);
    stepsLayout->setContentsMargins(0, 0, 0, 0);
    stepsLayout->setSpacing(6);
    m_foldSteps = foldHeading(qtr("How it is constructed"), "foldSteps", m_stepsPart, stepsBox);
    m_foldSteps->setToolTip(qtr("The construction step by step: every circle, line and point it is made of, a replay, and steps added, changed or removed"));
    // Folded: what it drew over the model goes with it (the replay's veil, the construction, a step being written).
    connect(m_foldSteps, &QToolButton::toggled, this, [this](bool open) {
        if (open || m_filling) return;
        if (m_play->isChecked()) m_play->setChecked(false);
        if (m_edOpen) closeEditor();
        if (!m_removing.empty()) answerRemove(false);
        m_construction = false;
        if (m_showConstruction) m_showConstruction->setChecked(false);
        m_focus.clear();
        m_hover.clear();
        setStage(-1);
    });
    stepsPartLayout->addWidget(m_foldSteps);
    stepsPartLayout->addWidget(stepsBox);
    v->addWidget(m_stepsPart);
    m_steps = new QTreeWidget(stepsBox);
    m_steps->setObjectName(QStringLiteral("tracerySteps"));
    m_steps->setColumnCount(3);
    m_steps->setHeaderLabels({qtr("Name"), qtr("Step"), qtr("Is")});
    m_steps->setRootIsDecorated(false);
    m_steps->setMinimumHeight(250);
    m_steps->setIconSize(QSize(12, 12));
    m_steps->setTextElideMode(Qt::ElideRight);
    m_steps->header()->setStretchLastSection(true);
    m_steps->setToolTip(qtr("Click a step: it is shown strong in the views with what it is built on. Double-click: change it. Right-click: more."));
    m_steps->setContextMenuPolicy(Qt::CustomContextMenu);
    auto rowName = [](QTreeWidgetItem* item) { return item ? item->data(0, Qt::UserRole + 1).toString() : QString(); };
    connect(m_steps, &QTreeWidget::itemClicked, this, [this, rowName](QTreeWidgetItem* item) {
        if (m_filling || !item || m_edOpen) return;
        const QString name = rowName(item);
        if (name.isEmpty()) return;
        setFocus(name == focus() ? QString() : name);  // again: let go
    });
    connect(m_steps, &QTreeWidget::itemDoubleClicked, this, [this, rowName](QTreeWidgetItem* item) {
        if (!m_filling && !rowName(item).isEmpty()) openEditor(rowName(item));
    });
    connect(m_steps, &QTreeWidget::customContextMenuRequested, this, [this, rowName](const QPoint& at) {
        QTreeWidgetItem* item = m_steps->itemAt(at);
        const QString name = rowName(item);
        QMenu menu(m_steps);
        if (!name.isEmpty()) {
            menu.addAction(qtr("Change %1 ...", name), this, [this, name] { openEditor(name); });
            menu.addAction(qtr("Remove %1 ...", name), this, [this, name] { askRemove(name); });
            const int stage = item->data(0, Qt::UserRole).toInt();
            if (stage >= 0) menu.addAction(qtr("Replay up to %1", name), this, [this, stage] { setStage(stage); });
            menu.addSeparator();
        }
        menu.addAction(qtr("Add step ..."), this, [this] { openEditor(); });
        menu.exec(m_steps->viewport()->mapToGlobal(at));
    });
    stepsLayout->addWidget(m_steps, 1);
    buildStepTools(stepsLayout);

    // ---- the replay
    {
        auto* v = stepsLayout;  // the replay belongs to the steps: folded with them
        auto* row = new QHBoxLayout;
        m_play = new QPushButton(qtr("Play"), page);
        m_play->setObjectName(QStringLiteral("Play"));
        m_play->setCheckable(true);
        m_play->setToolTip(qtr("Replays the construction step by step in the views"));
        m_replay = new QSlider(Qt::Horizontal, page);
        m_replay->setObjectName(QStringLiteral("traceryReplay"));
        m_replay->setToolTip(qtr("The construction up to this step, drawn in the views (right end: all of it, nothing drawn over the model)"));
        row->addWidget(m_play);
        row->addWidget(m_replay, 1);
        v->addLayout(row);
        m_caption = new QLabel(page);
        m_caption->setWordWrap(true);
        m_caption->setMinimumHeight(34);
        m_caption->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        v->addWidget(m_caption);
        m_whole = new QPushButton(qtr("Show it finished again"), page);
        m_whole->setObjectName(QStringLiteral("Whole"));
        m_whole->setToolTip(qtr("Ends the replay: the finished tracery is shown as it is, nothing drawn over it"));
        m_whole->setVisible(false);
        connect(m_whole, &QPushButton::clicked, this, [this] {
            if (m_play->isChecked()) m_play->setChecked(false);
            setStage(-1);
        });
        v->addWidget(m_whole);
        m_timer = new QTimer(this);
        m_timer->setInterval(650);
        connect(m_replay, &QSlider::valueChanged, this, [this](int s) {
            if (!m_filling) setStage(s);
        });
        connect(m_play, &QPushButton::toggled, this, [this](bool on) {
            m_play->setText(on ? qtr("Stop") : qtr("Play"));
            if (!on) return m_timer->stop();
            if (m_stage < 0 || m_stage + 1 >= int(m_stages.size())) setStage(0);
            m_timer->start();
        });
        connect(m_timer, &QTimer::timeout, this, [this] {
            if (m_stage < 0 || m_stage + 1 >= int(m_stages.size())) return m_play->setChecked(false);
            setStage(m_stage + 1);
        });
    }

    // ---- going on from it, and the making check: one part, shown when there is something chosen
    m_makePart = new QWidget(page);
    m_makePart->setObjectName(QStringLiteral("traceryMake"));
    auto* outerV = v;
    v = new QVBoxLayout(m_makePart);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    outerV->addWidget(m_makePart);
    v->addWidget(heading(qtr("Make from it"), page));
    {
        auto* grid = new QGridLayout;
        grid->setSpacing(4);
        struct B {
            const char* name;
            QString label, tip;
        };
        const B buttons[] = {
            {"Field", qtr("Field ..."), qtr("TraceryField: the design repeated by a symmetry into a pattern")},
            {"Cut", qtr("Cut ..."), qtr("TraceryCut: a pattern cut by a closed curve")},
            {"Map", qtr("Map ..."), qtr("TraceryMap: a pattern put on a surface or round a ring")},
            {"Solid", qtr("Solid ..."), qtr("TracerySolid: grown into a solid (stepped, a section along the bars, or rounded)")},
            {"Drawing", qtr("Drawing ..."), qtr("TraceryDrawing: the construction drawn as a plate beside the finished tracery, with its own replay; SVG and PNG")},
        };
        int k = 0;
        for (const B& b : buttons) {
            auto* btn = new QPushButton(b.label, page);
            btn->setObjectName(QString::fromLatin1(b.name));
            btn->setToolTip(b.tip);
            btn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);  // they share the panel's width:
            if (k < 3) grid->addWidget(btn, 0, 2 * k, 1, 2);               // three in the first row,
            else grid->addWidget(btn, 1, 3 * (k - 3), 1, 3);               // two in the second
            ++k;
            m_buttons.push_back(btn);
            connect(btn, &QPushButton::clicked, this, [this, name = std::string(b.name)] {
                const tr::Entry* e = entry();
                if (!e || !m_hooks.run) return;
                const QString n = q(e->name);
                if (name == "Field") m_hooks.run(QStringLiteral("TraceryField"), e->kind == "pattern" ? QStringLiteral("Edit=") + n : QStringLiteral("Cell=") + q(e->graph));
                else if (name == "Cut") m_hooks.run(QStringLiteral("TraceryCut"), e->kind == "pattern" ? QStringLiteral("Pattern=") + n : QString());
                else if (name == "Map") m_hooks.run(QStringLiteral("TraceryMap"), e->kind == "pattern" ? QStringLiteral("Pattern=") + n : QString());
                else if (name == "Solid") m_hooks.run(QStringLiteral("TracerySolid"), e->kind == "solid" ? QStringLiteral("Solid=") + n : QStringLiteral("Source=") + n);
                else if (name == "Drawing") m_hooks.run(QStringLiteral("TraceryDrawing"), QStringLiteral("Target=") + n);
            });
        }
        v->addLayout(grid);
    }

    // ---- the making check
    auto* checkBox = new QWidget(page);
    QToolButton* foldCheck = foldHeading(qtr("Check for making"), "foldCheck", page, checkBox);
    v->addWidget(foldCheck);
    v->addWidget(checkBox);
    {
        auto* v = new QVBoxLayout(checkBox);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(6);
        auto* row = new QHBoxLayout;
        m_use = new QComboBox(page);
        narrow(m_use);
        m_use->setObjectName(QStringLiteral("traceryUse"));
        m_use->addItem(qtr("Jewellery (cast)"), QStringLiteral("jewellery"));
        m_use->addItem(qtr("Panel (cut)"), QStringLiteral("panel"));
        m_metal = new QComboBox(page);
        narrow(m_metal);
        m_metal->setObjectName(QStringLiteral("traceryMetal"));
        for (const std::string& m : tr::metalNames()) {
            QString label = q(m);
            if (!label.isEmpty()) label[0] = label[0].toUpper();
            m_metal->addItem(label, q(m));
        }
        auto* check = new QPushButton(qtr("Check it"), page);
        check->setObjectName(QStringLiteral("Check"));
        check->setToolTip(qtr("TraceryCheck's numbers: the narrowest bar, the smallest opening, sharp points, pieces, weight"));
        m_buttons.push_back(check);
        row->addWidget(m_use, 1);
        row->addWidget(m_metal, 1);
        v->addLayout(row);
        auto* cut = new QPushButton(qtr("Cut lines ..."), page);
        cut->setObjectName(QStringLiteral("CutLines"));
        cut->setToolTip(qtr("The outlines as cut lines for a laser or a router: an SVG or DXF file"));
        m_buttons.push_back(cut);
        auto* rowB = new QHBoxLayout;
        rowB->addWidget(check, 1);
        rowB->addWidget(cut, 1);
        v->addLayout(rowB);
        connect(check, &QPushButton::clicked, this, [this] { runCheck(); });
        connect(m_use, &QComboBox::currentIndexChanged, this, [this](int) { m_metal->setEnabled(m_use->currentData().toString() != QStringLiteral("panel")); });
        m_checkTable = new QTreeWidget(page);
        m_checkTable->setObjectName(QStringLiteral("traceryCheck"));
        m_checkTable->setColumnCount(3);
        m_checkTable->setHeaderLabels({qtr("Measured"), qtr("Value"), qtr("Needs")});
        m_checkTable->setIconSize(QSize(12, 12));
        m_checkTable->setMinimumHeight(120);
        m_checkTable->setVisible(false);
        connect(m_checkTable, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) {
            if (!item) return;
            const int k = item->data(0, Qt::UserRole).toInt();
            m_mark = (k >= 1 && k <= int(m_marks.size())) ? (m_mark == k - 1 ? -1 : k - 1) : -1;
            if (m_hooks.redraw) m_hooks.redraw();
        });
        v->addWidget(m_checkTable);
        m_checkNote = new QLabel(page);
        m_checkNote->setObjectName(QStringLiteral("traceryCheckNote"));
        m_checkNote->setWordWrap(true);
        v->addWidget(m_checkNote);
        connect(cut, &QPushButton::clicked, this, [this] {
            const tr::Entry* e = entry();
            if (!e || !m_hooks.askSaveFile) return;
            std::string source = e->name;
            if (auto ld = tr::loadSolid(m_doc, e->name)) source = ld->first;
            const tr::SolidSource src = tr::solidSource(m_doc, source);
            if (!src.ok()) {
                m_checkNote->setText(q(src.why));
                return;
            }
            const QString path = m_hooks.askSaveFile(qtr("Cut lines"), qtr("SVG (*.svg);;DXF (*.dxf)"));
            if (path.isEmpty()) return;
            const bool dxf = path.endsWith(QStringLiteral(".dxf"), Qt::CaseInsensitive);
            const std::string text = dxf ? tr::cutLinesDxf(src) : tr::cutLinesSvg(src, ON::UnitScale(ON::LengthUnitSystem::Millimeters, m_doc.units()));
            QFile f(path);
            const bool ok = f.open(QIODevice::WriteOnly) && f.write(QByteArray::fromStdString(text)) >= 0;
            const QString line = ok ? qtr("Cut lines written to %1.", path) : qtr("Could not write %1.", path);
            m_checkNote->setText(line);
            if (m_hooks.say) m_hooks.say(line);
        });
    }
    v = outerV;
    v->addStretch(1);
    foldCheck->setChecked(false);  // asked for when wanted: the page starts short
    // A command started or ended changes nothing in the model: looked at a few times a second while the page shows.
    m_busyTimer = new QTimer(this);
    m_busyTimer->setInterval(350);
    connect(m_busyTimer, &QTimer::timeout, this, [this] { updateBusy(); });
    refresh();
}

TraceryPanel::~TraceryPanel() = default;

// Shown again (a command's own panel had the column while it ran: no change of the model says it has gone): read anew.
void TraceryPanel::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    if (m_busyTimer) m_busyTimer->start();
    refresh();
    if (m_hooks.redraw) m_hooks.redraw();
}

// Hidden: what it drew over the model goes with it, and a replay under way stops.
void TraceryPanel::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
    if (m_busyTimer) m_busyTimer->stop();
    if (m_play && m_play->isChecked()) m_play->setChecked(false);
    if (m_live) endLive(false);
    if (m_hooks.redraw) m_hooks.redraw();
}

int TraceryPanel::fitWidth() const { return m_page ? m_page->minimumSizeHint().width() : 0; }

void TraceryPanel::refreshSoon()
{
    if (m_live) return;
    if (!m_soon) {
        m_soon = new QTimer(this);
        m_soon->setSingleShot(true);
        m_soon->setInterval(30);
        connect(m_soon, &QTimer::timeout, this, [this] { refresh(); });
    }
    m_soon->start();
}

const tr::Entry* TraceryPanel::entry() const
{
    for (const tr::Entry& e : m_entries)
        if (e.name == m_current) return &e;
    return nullptr;
}

bool TraceryPanel::choose(const QString& name)
{
    const std::string n = name.toStdString();
    m_entries = tr::entries(m_doc);
    if (std::none_of(m_entries.begin(), m_entries.end(), [&](const tr::Entry& e) { return e.name == n; })) return false;
    if (n != m_current) {
        m_current = n;
        m_stage = -1;
        m_mark = -1;
        m_marks.clear();
        m_checkTable->clear();
        m_checkTable->setVisible(false);
        m_checkNote->clear();
        m_rootsSig.clear();
        m_play->setChecked(false);
        dropEdits();
        m_new->setChecked(false);
    }
    refresh();
    return true;
}

QString TraceryPanel::rootsSignature() const
{
    QString s = q(m_current) + QLatin1Char('|');
    if (!valuesShown()) return s;  // a design has the Tracery command's rows; a pattern or solid none
    for (const tr::RootRow& r : m_table.roots) {
        s += q(r.name) + QLatin1Char(':') + QString::number(int(r.kind));
        for (const auto& c : r.choices) s += QLatin1Char(',') + q(c.second);
        s += QLatin1Char(';');
    }
    return s;
}

void TraceryPanel::refresh()
{
    if (m_live) return;  // a value is being dragged: the model is ours until the release
    m_filling = true;
    m_entries = tr::entries(m_doc);
    // The selection in the model leads when it changes: a tracery object picked there is the one shown. (Not at every
    // refresh: with a solid still selected, a click on another row of the list would be undone at once.)
    std::vector<std::uint64_t> sel;
    for (dn::ObjectId id : m_doc.selected()) sel.push_back(id);
    std::sort(sel.begin(), sel.end());
    const bool selectionChanged = sel != m_seenSelection;
    m_seenSelection = sel;
    for (dn::ObjectId id : sel) {
        if (!selectionChanged) break;
        const std::string n = tr::entryOf(m_doc, id);
        if (n.empty()) continue;
        if (n != m_current && std::any_of(m_entries.begin(), m_entries.end(), [&](const tr::Entry& e) { return e.name == n; })) {
            m_current = n;
            m_stage = -1;
            m_mark = -1;
            m_marks.clear();
            m_checkTable->clear();
            m_checkTable->setVisible(false);
            m_checkNote->clear();
            dropEdits();
        }
        break;
    }
    if (!entry()) m_current = m_entries.empty() ? std::string() : m_entries.front().name;

    m_list->clear();
    for (const tr::Entry& e : m_entries) {
        auto* item = new QTreeWidgetItem(m_list);
        item->setText(0, q(e.name));
        item->setText(1, e.of.empty() ? kindWord(e.kind) : e.kind == "solid" ? qtr("Solid of %1", q(e.of)) : qtr("Pattern of %1", q(e.of)));
        item->setData(0, Qt::UserRole, q(e.name));
        item->setIcon(0, thumb(e));
        if (e.name == m_current) m_list->setCurrentItem(item);
    }
    m_list->resizeColumnToContents(0);
    const int rowHeight = std::max(30, m_entries.empty() ? 30 : m_list->sizeHintForRow(0));
    m_list->setFixedHeight(m_list->header()->sizeHint().height() + rowHeight * std::clamp(int(m_entries.size()), 2, 6) + 6);
    m_list->setVisible(!m_entries.empty());

    const tr::Entry* e = entry();
    const std::string before = m_graph ? tr::toText(*m_graph) : std::string();
    const std::string beforeName = m_graph ? m_graph->name : std::string();
    m_graph.reset();
    if (e && !e->graph.empty()) m_graph = tr::loadGraph(m_doc, e->graph);
    if (m_graph) {
        m_eval = tr::evaluate(*m_graph);
        m_table = tr::tableOf(*m_graph, m_eval);
        if (m_graph->name != beforeName || tr::toText(*m_graph) != before || m_stages.empty()) {
            const int was = int(m_stages.size());
            m_stages = tr::plateStages(tr::plateSource(*m_graph));
            if (int(m_stages.size()) != was || m_graph->name != beforeName) m_stage = -1;
        }
    } else {
        m_eval = {};
        m_table = {};
        m_stages.clear();
        m_stage = -1;
    }
    // A product's curve picked in the model: its row (the views lead the table).
    if (selectionChanged && m_graph && !sel.empty() && !m_edOpen && m_removing.empty())
        for (const auto& [id, key] : tr::productObjects(m_doc, m_graph->name))
            if (std::binary_search(sel.begin(), sel.end(), std::uint64_t(id))) {
                const std::string product = key.substr(0, key.find_first_of("#/~"));
                if (m_graph->product(product)) m_focus = product;
                break;
            }
    const bool any = m_graph.has_value();
    for (QPushButton* b : m_buttons) b->setEnabled(e != nullptr);
    m_play->setEnabled(any);
    m_replay->setEnabled(any);
    m_use->setEnabled(e != nullptr);
    m_metal->setEnabled(e != nullptr && m_use->currentData().toString() != QStringLiteral("panel"));
    // What the chosen one is, in a line: a design or a step graph says only what went wrong (its controls say the rest);
    // a pattern or a solid says what it is made from and leads there.
    const bool wrong = any && (m_table.failed || m_table.blocked);
    if (!e) m_summary->setText(qtr("No tracery in this model yet. Click one of the pictures above: it is made, and you change it here."));
    else if (!any) m_summary->setText(qtr("%1: its step graph %2 is not in the model.", q(e->name), q(e->graph)));
    else if (e->kind == "pattern") m_summary->setText(qtr("%1 is a pattern: %2 repeated. Change %2 and the pattern follows; Edit ... changes how it is repeated.", q(e->name), q(e->of)));
    else if (e->kind == "solid") m_summary->setText(qtr("%1 is a solid grown from %2. Change %2 and the solid follows; Edit ... changes how it is grown.", q(e->name), q(e->of)));
    else if (wrong) m_summary->setText(q(e->name) + QStringLiteral(": ") + q(m_table.summary) + QStringLiteral(". ") + qtr("Open \"How it is constructed\" to see which step and why."));
    else if (e->kind == "graph") m_summary->setText(q(e->name) + QStringLiteral(": ") + q(m_table.summary));
    else m_summary->setText(QString());
    m_summary->setVisible(!m_summary->text().isEmpty());
    QPalette pal = m_summary->palette();
    pal.setColor(QPalette::WindowText, wrong ? kFailed : palette().color(QPalette::WindowText));
    m_summary->setPalette(pal);
    m_goto->setVisible(e && !e->of.empty() && (e->kind == "pattern" || e->kind == "solid"));
    if (e && !e->of.empty()) m_goto->setText(qtr("Go to %1", q(e->of)));

    // Another one chosen: its parts as its kind has them (a design's steps folded away until asked for).
    m_spec.reset();
    if (e && e->kind == "design" && m_graph) m_spec = tr::specOf(*m_graph);
    if (m_current != m_shownFor) {
        m_shownFor = m_current;
        m_designFor.clear();
        const bool open = valuesShown();
        if (m_foldSteps->isChecked() != open) m_foldSteps->setChecked(open);
        if (!m_deleting.empty()) answerDelete(false);
    }
    showParts();
    if (m_spec && m_designFor != m_current) buildDesign();
    fillDesign();
    const QString sig = rootsSignature();
    if (sig != m_rootsSig) {
        m_rootsSig = sig;
        buildRoots();
    }
    fillRoots();
    fillSteps();
    {
        QSignalBlocker block(m_replay);
        m_replay->setRange(0, int(m_stages.size()));
        m_replay->setValue(m_stage < 0 ? int(m_stages.size()) : m_stage);
    }
    updateCaption();
    m_filling = false;
    afterRefresh();
}

void TraceryPanel::buildRoots()
{
    m_roots.clear();
    while (QLayoutItem* it = m_rootsLayout->takeAt(0)) {
        if (QWidget* w = it->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete it;
    }
    if (!valuesShown()) return;
    for (const tr::RootRow& r : m_table.roots) {
        RootControls c;
        c.row = r;
        auto* w = new QWidget(m_rootsBox);
        auto* grid = new QGridLayout(w);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(6);
        grid->setVerticalSpacing(1);
        // What the value is, in its own words, with its letter after it: "Foils (n)". The control under it.
        QString words = q(r.note);
        if (!words.isEmpty()) words[0] = words[0].toUpper();
        auto* name = new QLabel(words.isEmpty() ? q(r.name) : QStringLiteral("%1 (%2)").arg(words, q(r.name)), w);
        name->setWordWrap(true);
        name->setToolTip(qtr("The value %1 of the construction: the steps that use it follow when it changes", q(r.name)));
        grid->addWidget(name, 0, 0, 1, 2);
        const QString key = q(r.name);
        if (r.kind == tr::RootRow::Kind::Choice) {
            c.choice = new QComboBox(w);
            narrow(c.choice);
            c.choice->setObjectName(QStringLiteral("rootChoice_") + key);
            for (const auto& [value, text] : r.choices) c.choice->addItem(q(text), value);
            grid->addWidget(c.choice, 1, 0, 1, 2);
            connect(c.choice, &QComboBox::activated, this, [this, key, box = c.choice](int) {
                if (!m_filling) setRoot(key, QString::number(box->currentData().toInt()));
            });
        } else if (r.kind == tr::RootRow::Kind::Point) {
            for (int k = 0; k < 2; ++k) {
                auto* b = new QDoubleSpinBox(w);
                b->setObjectName(QStringLiteral("rootBox%1_").arg(k) + key);
                b->setRange(-1e9, 1e9);
                b->setDecimals(3);
                b->setKeyboardTracking(false);
                b->setPrefix(k == 0 ? QStringLiteral("x ") : QStringLiteral("y "));
                b->setMinimumWidth(64);  // not the width of its longest possible number: two of them share the row
                grid->addWidget(b, 1, k);
                (k == 0 ? c.box : c.box2) = b;
            }
            auto apply = [this, key, bx = c.box, by = c.box2](double) {
                if (!m_filling) setRoot(key, QString::number(bx->value(), 'g', 12) + QLatin1Char(' ') + QString::number(by->value(), 'g', 12));
            };
            connect(c.box, &QDoubleSpinBox::valueChanged, this, apply);
            connect(c.box2, &QDoubleSpinBox::valueChanged, this, apply);
        } else {
            c.slider = new QSlider(Qt::Horizontal, w);
            c.slider->setObjectName(QStringLiteral("rootSlider_") + key);
            c.box = new QDoubleSpinBox(w);
            c.box->setObjectName(QStringLiteral("rootBox0_") + key);
            c.box->setRange(-1e9, 1e9);
            c.box->setKeyboardTracking(false);
            c.box->setFixedWidth(84);
            grid->addWidget(c.slider, 1, 0);
            grid->addWidget(c.box, 1, 1);
            auto valueOf = [this, key](int s) {
                const auto it = m_roots.find(key.toStdString());
                if (it == m_roots.end()) return 0.0;
                const tr::RootRow& row = it->second.row;
                return row.kind == tr::RootRow::Kind::Whole ? double(s) : row.lo + (row.hi - row.lo) * s / 1000.0;
            };
            connect(c.slider, &QSlider::sliderPressed, this, [this] { beginLive(); });
            connect(c.slider, &QSlider::valueChanged, this, [this, key, valueOf, s = c.slider, box = c.box](int at) {
                if (m_filling) return;
                const double value = valueOf(at);
                if (s->isSliderDown()) {
                    setRootLive(key, value);
                    QSignalBlocker block(box);
                    box->setValue(value);
                } else
                    setRoot(key, q(tr::shortNumber(value)));  // a key or the wheel: kept at once
            });
            connect(c.slider, &QSlider::sliderReleased, this, [this] { endLive(true); });
            connect(c.box, &QDoubleSpinBox::valueChanged, this, [this, key](double value) {
                if (!m_filling) setRoot(key, q(tr::shortNumber(value)));
            });
        }
        grid->setColumnStretch(0, 1);
        m_rootsLayout->addWidget(w);
        m_roots[r.name] = c;
    }
}

void TraceryPanel::fillRoots()
{
    for (const tr::RootRow& r : m_table.roots) {
        auto it = m_roots.find(r.name);
        if (it == m_roots.end()) continue;
        RootControls& c = it->second;
        c.row = r;
        if (c.choice) {
            QSignalBlocker block(c.choice);
            c.choice->setCurrentIndex(c.choice->findData(int(std::lround(r.value))));
        } else if (r.kind == tr::RootRow::Kind::Point) {
            QSignalBlocker b1(c.box), b2(c.box2);
            c.box->setValue(r.point.x);
            c.box2->setValue(r.point.y);
        } else {
            QSignalBlocker b1(c.box), b2(c.slider);
            const bool whole = r.kind == tr::RootRow::Kind::Whole;
            c.box->setDecimals(whole ? 0 : std::max(r.decimals, 3));
            c.box->setSingleStep(whole ? 1 : std::max(1e-3, (r.hi - r.lo) / 100));
            c.box->setValue(r.value);
            if (whole) {
                c.slider->setRange(int(std::lround(r.lo)), int(std::lround(r.hi)));
                c.slider->setPageStep(1);
                c.slider->setValue(int(std::lround(r.value)));
            } else {
                c.slider->setRange(0, 1000);
                c.slider->setValue(r.hi > r.lo ? int(std::lround((r.value - r.lo) / (r.hi - r.lo) * 1000)) : 0);
            }
        }
    }
}

void TraceryPanel::fillSteps()
{
    const bool was = m_filling;
    m_filling = true;
    m_steps->clear();
    auto stageOf = [&](const char* kind, const std::string& name) {
        for (size_t i = 0; i < m_stages.size(); ++i)
            if (m_stages[i].kind == kind && m_stages[i].name == name) return int(i);
        return -1;
    };
    QTreeWidgetItem* shown = nullptr;
    for (const tr::StepRow& r : m_table.steps) {
        auto* item = new QTreeWidgetItem(m_steps);
        const QColor col = statusColour(r.status, r.ambiguous);
        item->setIcon(0, dot(col));
        item->setText(0, q(r.name));
        item->setText(1, q(r.text));
        item->setText(2, q(r.value));
        const int stage = stageOf("step", r.name);
        item->setData(0, Qt::UserRole, stage);
        item->setData(0, Qt::UserRole + 1, q(r.name));
        QString tip = q(r.name) + QStringLiteral(" = ") + q(r.text);
        if (!r.note.empty()) tip += QStringLiteral("\n") + q(r.note);
        if (!r.value.empty()) tip += QStringLiteral("\n") + q(r.value);
        if (!r.choice.empty()) tip += QStringLiteral("\n") + qtr("Solution taken: %1", q(r.choice));
        QString under;
        if (r.status == tr::Status::Failed || r.status == tr::Status::Error) under = qtr("Failed: %1", q(r.why));
        else if (r.status == tr::Status::Blocked) under = qtr("Waits for %1, which failed", q(r.blockedBy));
        else if (r.ambiguous) under = qtr("More than one solution is left (%1): add a rule (in:, out:, near:, left: ...)", q(r.choice));
        if (!under.isEmpty()) {
            tip += QStringLiteral("\n") + under;
            auto* why = new QTreeWidgetItem(item);
            why->setFirstColumnSpanned(true);
            why->setText(0, under);
            why->setForeground(0, col);
            why->setData(0, Qt::UserRole, stage);
            why->setData(0, Qt::UserRole + 1, q(r.name));
            item->setExpanded(true);
            item->setForeground(0, col);
            item->setForeground(1, col);
        }
        for (int c = 0; c < 3; ++c) item->setToolTip(c, tip);
        if (stage >= 0 && stage == m_stage) shown = item;
    }
    for (const tr::ProductRow& r : m_table.products) {
        auto* item = new QTreeWidgetItem(m_steps);
        const QColor col = statusColour(r.status, false);
        item->setIcon(0, dot(col));
        item->setText(0, q(r.name));
        item->setText(1, q(r.text));
        item->setText(2, r.curves == 1 ? qtr("1 curve") : qtr("%1 curves", r.curves));
        QFont f = item->font(0);
        f.setItalic(true);
        item->setFont(0, f);
        const int stage = stageOf("product", r.name);
        item->setData(0, Qt::UserRole, stage);
        item->setData(0, Qt::UserRole + 1, q(r.name));
        QString tip = qtr("Drawn: %1: %2", q(r.name), q(r.text));
        if (r.status != tr::Status::Ok) {
            const QString under = r.status == tr::Status::Blocked ? qtr("Waits for %1, which failed", q(r.blockedBy)) : qtr("Failed: %1", q(r.why));
            tip += QStringLiteral("\n") + under;
            auto* why = new QTreeWidgetItem(item);
            why->setFirstColumnSpanned(true);
            why->setText(0, under);
            why->setForeground(0, col);
            why->setData(0, Qt::UserRole, stage);
            why->setData(0, Qt::UserRole + 1, q(r.name));
            item->setExpanded(true);
        }
        for (int c = 0; c < 3; ++c) item->setToolTip(c, tip);
        if (stage >= 0 && stage == m_stage) shown = item;
    }
    m_steps->resizeColumnToContents(0);
    m_steps->setColumnWidth(1, std::max(120, m_steps->viewport()->width() * 5 / 10));
    if (shown && m_focus.empty()) {
        m_steps->setCurrentItem(shown);
        m_steps->scrollToItem(shown);
    }
    m_filling = was;
    focusRow();
}

void TraceryPanel::updateCaption()
{
    if (!m_graph || m_stages.empty()) return m_caption->setText(QString());
    if (m_stage < 0 || m_stage >= int(m_stages.size()))
        return m_caption->setText(qtr("All %1 stages. Drag the slider or press Play to see how it is constructed.", int(m_stages.size())));
    const tr::PlateStage& s = m_stages[size_t(m_stage)];
    // The first stage is every given value at once: said as that, not as its line of fifteen numbers.
    QString text = qtr("Step %1 of %2", m_stage + 1, int(m_stages.size())) + QStringLiteral(": ") + (s.kind == "given" ? qtr("the given values, nothing drawn yet") : q(s.line));
    if (!s.note.empty() && s.kind != "given") text += QStringLiteral("  (") + q(s.note) + QStringLiteral(")");
    text += QStringLiteral("\n") + qtr("The finished tracery is faded while its steps are replayed.");
    m_caption->setText(text);
}

void TraceryPanel::setStage(int stage)
{
    const int n = int(m_stages.size());
    m_stage = stage >= n || stage < 0 ? -1 : stage;
    {
        QSignalBlocker block(m_replay);
        m_replay->setValue(m_stage < 0 ? n : m_stage);
    }
    updateCaption();
    if (m_whole) m_whole->setVisible(m_stage >= 0);
    // the row of the stage shown (a row chosen by hand stays the one marked)
    const bool was = m_filling;
    m_filling = true;
    if (m_focus.empty()) m_steps->setCurrentItem(nullptr);
    if (m_stage >= 0 && m_focus.empty())
        for (int i = 0; i < m_steps->topLevelItemCount(); ++i)
            if (QTreeWidgetItem* item = m_steps->topLevelItem(i); item->data(0, Qt::UserRole).toInt() == m_stage) {
                m_steps->setCurrentItem(item);
                m_steps->scrollToItem(item);
                break;
            }
    m_filling = was;
    if (m_hooks.redraw) m_hooks.redraw();
}

// ---- values

void TraceryPanel::beginLive()
{
    if (m_live || !m_graph) return;
    if (m_hooks.busy && m_hooks.busy()) return updateBusy();
    m_live = *m_graph;
    m_liveMark = m_doc.undoCount();
    collectLive();
}

// What the model holds for the graph shown: its curves by key and its bars, with the geometry to put back.
void TraceryPanel::collectLive()
{
    m_saved.clear();
    m_ids.clear();
    m_bars = 0;
    if (!m_graph) return;
    for (const auto& [id, key] : tr::productObjects(m_doc, m_graph->name)) {
        m_ids[key] = id;
        if (const dn::Object* o = m_doc.find(id)) m_saved[id] = o->geometry;
    }
    m_bars = tr::barsOf(m_doc, m_graph->name);
    if (const dn::Object* o = m_bars ? m_doc.find(m_bars) : nullptr) m_saved[m_bars] = o->geometry;
    else m_bars = 0;
}

void TraceryPanel::restoreLive()
{
    m_doc.holdNotify(true);
    for (const auto& [id, geo] : m_saved) m_doc.swapGeometry(id, geo);
    m_doc.holdNotify(false);
    m_saved.clear();
}

// Whether the graph as worked out draws the very curves the model holds (then their geometry is swapped, nothing kept).
// A count that changed draws more or fewer: those have to be made or removed for real.
bool TraceryPanel::sameKeys(const tr::Evaluation& e) const
{
    std::set<std::string> now, okProducts;
    for (const tr::ProductResult& pr : e.products) {
        if (pr.status != tr::Status::Ok) continue;
        okProducts.insert(pr.name);
        for (const tr::ProductCurve& c : pr.curves) now.insert(c.key);
    }
    for (const std::string& k : now)
        if (!m_ids.count(k)) return false;
    for (const auto& [k, id] : m_ids)
        if (!now.count(k) && okProducts.count(k.substr(0, k.find_first_of("#/~")))) return false;  // (a failed product's curves stay as they were)
    return true;
}

void TraceryPanel::swapIn(const tr::Graph& g, const tr::Evaluation& e)
{
    m_doc.holdNotify(true);
    for (const tr::ProductResult& pr : e.products) {
        if (pr.status != tr::Status::Ok) continue;
        for (const tr::ProductCurve& c : pr.curves)
            if (auto it = m_ids.find(c.key); it != m_ids.end()) m_doc.swapGeometry(it->second, std::make_shared<ON_NurbsCurve>(tr::toNurbs(g, c)));
    }
    if (m_bars && e.ok()) {
        std::string why;
        if (std::unique_ptr<ON_Brep> bars = tr::makeBars(g, e, m_doc.absoluteTolerance(), why))
            m_doc.swapGeometry(m_bars, std::shared_ptr<const ON_Geometry>(std::move(bars)));
    }
    m_doc.holdNotify(false);
}

bool TraceryPanel::liveStep(tr::Graph g, const std::function<bool(std::string&)>& commit)
{
    if (!m_live) return false;
    QElapsedTimer t;
    t.start();
    tr::Evaluation e = tr::evaluate(g);
    g.last = e.last;
    if (!commit && sameKeys(e)) {
        m_live = g;
        swapIn(g, e);
    } else {
        // Other curves than the model holds (a count went up or down), or a design written anew: kept for real now, as a
        // step of its own; the release merges the steps of one drag into one.
        const std::string name = g.name;
        restoreLive();
        std::string why;
        bool ok = true;
        if (commit) ok = commit(why);
        else tr::applyGraph(m_doc, g, "Tracery value");
        m_graph = tr::loadGraph(m_doc, name);
        if (!m_graph) {
            m_live.reset();
            return false;
        }
        m_live = *m_graph;
        collectLive();
        e = tr::evaluate(*m_live);
        if (!ok) showNotice(q(why));
    }
    m_liveMs = double(t.nsecsElapsed()) / 1e6;
    // the table follows: a step that fails as the value goes says so at once
    m_eval = std::move(e);
    m_table = tr::tableOf(*m_live, m_eval);
    const bool was = m_filling;
    m_filling = true;
    if (m_table.failed || m_table.blocked) {
        m_summary->setText(q(m_live->name) + QStringLiteral(": ") + q(m_table.summary));
        m_summary->setVisible(true);
    } else if (const tr::Entry* en = entry(); en && en->kind == "graph")
        m_summary->setText(q(m_live->name) + QStringLiteral(": ") + q(m_table.summary));
    else
        m_summary->setVisible(false);
    QPalette pal = m_summary->palette();
    pal.setColor(QPalette::WindowText, m_table.failed || m_table.blocked ? kFailed : palette().color(QPalette::WindowText));
    m_summary->setPalette(pal);
    if (stepsOpen()) fillSteps();
    m_filling = was;
    if (m_hooks.redraw) m_hooks.redraw();
    return true;
}

bool TraceryPanel::setRootLive(const QString& name, double v)
{
    if (!m_live) beginLive();
    if (!m_live) return false;
    tr::Graph g = *m_live;
    std::string why;
    if (!tr::setRoot(g, name.toStdString(), tr::shortNumber(v), &why)) return false;
    return liveStep(std::move(g), nullptr);
}

void TraceryPanel::endLive(bool keep)
{
    if (!m_live) return;
    restoreLive();
    const tr::Graph g = *m_live;
    m_live.reset();
    if (keep) {
        if (m_graph && tr::toText(g) != tr::toText(*m_graph)) {
            const tr::ApplyResult r = tr::applyGraph(m_doc, g, "Tracery value");
            if (!r.eval.ok() && m_hooks.say) m_hooks.say(q(r.summary));
        }
        m_doc.mergeUndoSince(m_liveMark, "Tracery value");  // the steps a count made on its way: one
    } else
        m_doc.rollbackUndoSince(m_liveMark);
    refresh();
    if (m_hooks.redraw) m_hooks.redraw();
}

bool TraceryPanel::setRoot(const QString& name, const QString& text)
{
    if (m_live) endLive(false);
    if (!m_graph) return false;
    if (m_hooks.busy && m_hooks.busy()) {
        if (m_hooks.say) m_hooks.say(qtr("Tracery: a command is running; finish or cancel it, then change the value."));
        updateBusy();
        refresh();
        return false;
    }
    tr::Graph g = *m_graph;
    std::string why;
    if (!tr::setRoot(g, name.toStdString(), text.toStdString(), &why)) {
        if (m_hooks.say) m_hooks.say(qtr("Tracery: %1", q(why)));
        showNotice(qtr("Not taken: %1", q(why)));
        refresh();
        return false;
    }
    showNotice(QString());
    if (tr::toText(g) == tr::toText(*m_graph)) return true;  // the same value
    const tr::ApplyResult r = tr::applyGraph(m_doc, g, "Tracery value " + name.toStdString());
    if (!r.eval.ok() && m_hooks.say) m_hooks.say(q(r.summary));
    refresh();
    if (m_hooks.redraw) m_hooks.redraw();
    return true;
}

// ---- the check

void TraceryPanel::runCheck()
{
    m_marks.clear();
    m_markSizes.clear();
    m_mark = -1;
    m_checkTable->clear();
    m_checkTable->setVisible(true);
    if (auto* fold = findChild<QToolButton*>(QStringLiteral("foldCheck"))) fold->setChecked(true);  // asked for: its part opens
    const tr::Entry* e = entry();
    if (!e) return;
    std::string source = e->name;
    const ON_Geometry* solid = nullptr;
    if (auto ld = tr::loadSolid(m_doc, e->name)) {
        source = ld->first;
        if (const dn::Object* o = m_doc.find(tr::solidObject(m_doc, e->name))) solid = o->geometry.get();
    }
    const tr::SolidSource src = tr::solidSource(m_doc, source);
    if (!src.ok()) {
        m_checkTable->setVisible(false);
        m_checkNote->setText(e->kind == "graph" ? qtr("A step graph alone has no bars to check: give it a bar width (a root w) or make a design with Tracery.")
                                                : q(src.why));
        return;
    }
    tr::CheckSpec cs;
    cs.use = m_use->currentData().toString().toStdString();
    cs.metal = m_metal->currentData().toString().toStdString();
    cs.unitsPerMm = ON::UnitScale(ON::LengthUnitSystem::Millimeters, m_doc.units());
    const tr::CheckResult C = tr::checkSource(src, cs, solid);
    const double mm = cs.unitsPerMm > 0 ? cs.unitsPerMm : 1;
    const bool jewel = cs.use != "panel";
    auto len = [&](double v) { return q(tr::shortNumber(std::round(v / mm * 1000) / 1000)) + QStringLiteral(" mm"); };
    auto row = [&](const QString& what, const QString& value, const QString& needs, bool ok, const char* marks) {
        auto* item = new QTreeWidgetItem(m_checkTable);
        item->setIcon(0, dot(ok ? kOk : kFailed));
        item->setText(0, what);
        item->setText(1, value);
        item->setText(2, needs);
        item->setData(0, Qt::UserRole, 0);
        if (!ok)
            for (int c = 0; c < 3; ++c) item->setForeground(c, kFailed);
        if (marks)
            for (const tr::CheckResult::Mark& m : C.marks)
                if (m.kind == marks) {
                    m_marks.push_back(m.at);
                    m_markSizes.push_back(m.size);
                    auto* child = new QTreeWidgetItem(item);
                    child->setFirstColumnSpanned(true);
                    child->setText(0, q(m.text));
                    child->setToolTip(0, qtr("Click to see where it is in the views"));
                    child->setData(0, Qt::UserRole, int(m_marks.size()));
                    item->setExpanded(true);
                }
        return item;
    };
    if (jewel) {
        const double minWire = cs.minWire > 0 ? cs.minWire : 0.4 * mm, minHole = cs.minHole > 0 ? cs.minHole : 0.4 * mm;
        row(qtr("Narrowest wire"), len(C.minWire), qtr("at least %1", len(minWire)), C.thinWires == 0, "wire");
        row(qtr("Smallest hole (of %1)", C.holes), C.holes ? len(C.minHole) : qtr("none"), qtr("at least %1", len(minHole)), C.smallHoles == 0, "hole");
        row(qtr("Sharp points"), QString::number(C.sharpCusps), qtr("cast as sharp as the mould allows"), true, "cusp");
        row(qtr("Pieces"), QString::number(C.pieces), qtr("one"), C.pieces == 1, nullptr);
        if (solid) {
            row(qtr("Volume"), q(tr::shortNumber(std::round(C.volume / (mm * mm * mm) * 10) / 10)) + QStringLiteral(" mm³"), QString(), true, nullptr);
            row(qtr("Weight in %1", m_metal->currentText()), QString::number(C.weight, 'f', 2) + QStringLiteral(" g"), QString(), true, nullptr);
        }
    } else {
        const double minRib = cs.minRib > 0 ? cs.minRib : 3 * mm, tool = cs.tool > 0 ? cs.tool : 3 * mm;
        row(qtr("Narrowest rib"), len(C.minWire), qtr("at least %1", len(minRib)), C.thinWires == 0, "wire");
        row(qtr("Smallest cut gap (of %1)", C.holes), C.holes ? len(C.minHole) : qtr("none"), qtr("a %1 cutter", len(tool)), C.smallHoles == 0, "hole");
        row(qtr("Inside corners a round cutter rounds"), QString::number(C.tightCorners), QString(), true, nullptr);
        row(qtr("Pieces"), QString::number(C.pieces), qtr("one"), C.pieces == 1, nullptr);
        row(qtr("Open area"), QString::number(C.openRatio * 100, 'f', 0) + QStringLiteral(" %"), QString(), true, nullptr);
        row(qtr("Cut length"), len(C.cutLength), QString(), true, nullptr);
    }
    m_checkTable->resizeColumnToContents(0);
    m_checkTable->resizeColumnToContents(1);
    m_checkNote->setText(C.problems.empty() ? qtr("%1: nothing against making it.", q(e->name)) : qtr("%1: %2 to put right.", q(e->name), int(C.problems.size())));
    if (m_hooks.say) m_hooks.say(q(e->name + " " + C.summary));
    if (m_hooks.redraw) m_hooks.redraw();
}

// ---- over the model

bool TraceryPanel::overlayShown() const
{
    return isVisible() && m_graph && (m_stage >= 0 || m_mark >= 0 || !m_focus.empty() || m_construction || m_edOpen || !m_removing.empty());
}

void TraceryPanel::paintOverlay(QPainter& p, const dn::Projector& project) const
{
    if (!overlayShown()) return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    if (m_mark >= 0 && m_mark < int(m_marks.size())) {
        const ON_2dPoint s = project(m_marks[size_t(m_mark)]);
        const QPointF at(s.x, s.y);
        if (finite(at)) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(kPaper.red(), kPaper.green(), kPaper.blue(), 230), 5));
            p.drawEllipse(at, 15, 15);
            p.setPen(QPen(kFailed, 2.2));
            p.drawEllipse(at, 15, 15);
            p.drawLine(at + QPointF(-22, 0), at + QPointF(-9, 0));
            p.drawLine(at + QPointF(9, 0), at + QPointF(22, 0));
            p.drawLine(at + QPointF(0, -22), at + QPointF(0, -9));
            p.drawLine(at + QPointF(0, 9), at + QPointF(0, 22));
        }
    }
    // What is drawn from: the graph as a value is dragged, as the editor's line makes it, or as it is.
    const bool draft = m_edOpen && m_draft && !m_live;
    const tr::Graph& g = m_live ? *m_live : draft ? *m_draft : *m_graph;
    const tr::Evaluation& ev = draft ? m_draftEval : m_eval;
    auto S = [&](tr::Vec2 x) {
        const ON_2dPoint s = project(g.plane.PointAt(x.x, x.y));
        return QPointF(s.x, s.y);
    };
    const tr::Extent ext = tr::extentOf(ev);  // a line is drawn across everything worked out
    auto circlePath = [&](tr::Vec2 c, double r) {
        QPainterPath path;
        bool pen = false;
        for (int i = 0; i <= 120; ++i) {
            const double a = 2 * M_PI * i / 120;
            const QPointF s = S({c.x + r * std::cos(a), c.y + r * std::sin(a)});
            if (!finite(s)) {
                pen = false;
                continue;
            }
            if (!pen) path.moveTo(s), pen = true;
            else path.lineTo(s);
        }
        return path;
    };
    // Faint: the construction (fine, dashed); Strong: the step shown; Input: what it is built on; Hover: under the cursor.
    enum class Look { Faint, Strong, Input, Hover };
    auto colourOf = [](Look l) { return l == Look::Input ? QColor(36, 104, 196) : l == Look::Hover ? QColor(214, 120, 20) : kFailed; };
    auto footOf = [&](const tr::Value& v) {  // the line's point nearest the middle of the figure
        const double t = (ext.mid.x - v.p.x) * v.dir.x + (ext.mid.y - v.p.y) * v.dir.y;
        return tr::Vec2{v.p.x + t * v.dir.x, v.p.y + t * v.dir.y};
    };
    auto drawValue = [&](const tr::Value& v, Look look) {
        const QColor c = colourOf(look);
        const bool faint = look == Look::Faint;
        QPen pen(QColor(c.red(), c.green(), c.blue(), faint ? 120 : 255), faint ? 1.0 : look == Look::Input ? 1.8 : 2.4, faint ? Qt::DashLine : Qt::SolidLine);
        if (faint) pen.setDashPattern({5, 4});
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        if (v.kind == tr::Value::Kind::Circle) p.drawPath(circlePath(v.p, v.r));
        else if (v.kind == tr::Value::Kind::Line) {
            const tr::Vec2 f = footOf(v);
            const QPointF a = S({f.x - ext.reach * v.dir.x, f.y - ext.reach * v.dir.y}), b = S({f.x + ext.reach * v.dir.x, f.y + ext.reach * v.dir.y});
            if (finite(a) && finite(b)) p.drawLine(a, b);
        } else if (v.kind == tr::Value::Kind::Point) {
            const QPointF s = S(v.p);
            if (!finite(s)) return;
            const double r = faint ? 2.6 : look == Look::Input ? 3.6 : 4.5;
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(c.red(), c.green(), c.blue(), faint ? 150 : 255));
            p.drawEllipse(s, r, r);
        }
    };
    auto label = [&](const tr::Value& v, const QString& text, const QColor& col) {
        if (v.kind == tr::Value::Kind::None || v.kind == tr::Value::Kind::Number) return;
        QPointF at = S(v.p);
        if (v.kind == tr::Value::Kind::Circle) at = S({v.p.x + v.r * 0.7071, v.p.y + v.r * 0.7071});
        else if (v.kind == tr::Value::Kind::Line) {
            const tr::Vec2 f = footOf(v);
            at = S({f.x + 0.4 * ext.reach * v.dir.x, f.y + 0.4 * ext.reach * v.dir.y});
        }
        if (!finite(at)) return;
        QFont f = p.font();
        f.setPointSizeF(10.5);
        f.setBold(true);
        p.setFont(f);
        const QRectF box = QFontMetricsF(f).boundingRect(text).adjusted(-5, -2, 5, 2).translated(at + QPointF(10, -10));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(kPaper.red(), kPaper.green(), kPaper.blue(), 232));
        p.drawRoundedRect(box, 3, 3);
        p.setPen(col);
        p.drawText(box, Qt::AlignCenter, text);
    };
    auto drawCurves = [&](const tr::ProductResult& pr, const QPen& pen) {
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        std::function<void(const tr::ProductCurve&)> draw = [&](const tr::ProductCurve& c) {
            if (!c.parts.empty()) {
                for (const tr::ProductCurve& part : c.parts) draw(part);
                return;
            }
            if (!c.isArc) {
                const QPointF a = S(c.p0), b = S(c.p1);
                if (finite(a) && finite(b)) p.drawLine(a, b);
                return;
            }
            QPainterPath path;
            bool pen = false;
            const double sweep = c.full ? 2 * M_PI : c.sweep;
            const int n = std::max(8, int(std::ceil(std::fabs(sweep) / (M_PI / 48))));
            for (int i = 0; i <= n; ++i) {
                const double a = c.a0 + sweep * i / n;
                const QPointF s = S({c.c.x + c.r * std::cos(a), c.c.y + c.r * std::sin(a)});
                if (!finite(s)) {
                    pen = false;
                    continue;
                }
                if (!pen) path.moveTo(s), pen = true;
                else path.lineTo(s);
            }
            p.drawPath(path);
        };
        for (const tr::ProductCurve& c : pr.curves) draw(c);
    };
    // The values a name stands for: "Fs.2" one entry of an array, "Fs" all of them.
    auto valuesOf = [&](const std::string& name) {
        std::vector<tr::Value> out;
        if (const tr::ItemResult* r = ev.item(name)) {
            if (r->entries.empty()) out.push_back(r->value);
            else out = r->entries;
            return out;
        }
        const std::string base = tr::baseName(name);
        if (base != name)
            if (const tr::ItemResult* r = ev.item(base)) {
                const size_t k = size_t(std::atoi(name.c_str() + base.size() + 1));
                if (k < r->entries.size()) out.push_back(r->entries[k]);
            }
        return out;
    };
    auto drawNamed = [&](const std::string& name, Look look, bool withLabel) {
        if (name.empty()) return;
        if (g.indexOf(tr::baseName(name)) < 0) {
            if (const tr::ProductResult* pr = ev.product(name)) drawCurves(*pr, QPen(colourOf(look), look == Look::Input ? 1.8 : 2.6));
            return;
        }
        const std::vector<tr::Value> vs = valuesOf(name);
        for (const tr::Value& v : vs) drawValue(v, look);
        if (withLabel && !vs.empty()) label(vs.front(), q(name), colourOf(look));
    };

    if (m_stage >= 0 && m_stage < int(m_stages.size())) {
        // The replay. The finished tracery steps back behind a veil: what has been drawn so far stands out.
        p.fillRect(p.window(), QColor(kPaper.red(), kPaper.green(), kPaper.blue(), 178));
        const tr::PlateStage& stage = m_stages[size_t(m_stage)];
        const int lastItem = std::min(stage.item, int(g.items.size()) - 1);
        const std::string strongName = stage.kind == "step" ? stage.name : std::string();
        for (int i = 0; i <= lastItem; ++i) {
            const tr::Item& it = g.items[size_t(i)];
            if (it.name == strongName) continue;
            for (const tr::Value& v : valuesOf(it.name)) drawValue(v, Look::Faint);
        }
        if (stage.product >= 0)  // the products made so far, in ink
            for (int k = 0; k <= stage.product && k < int(g.products.size()); ++k)
                if (const tr::ProductResult* pr = ev.product(g.products[size_t(k)].name)) {
                    const bool strong = stage.kind == "product" && k == stage.product;
                    drawCurves(*pr, QPen(strong ? kFailed : kInk, strong ? 2.6 : 1.6));
                }
        drawNamed(strongName, Look::Strong, true);  // the step just made, strong and named
    } else if (m_construction || m_edOpen) {
        // The whole construction, fine: asked for, or while a step is written (what it refers to is clicked here).
        for (const tr::Item& it : g.items)
            for (const tr::Value& v : valuesOf(it.name)) drawValue(v, Look::Faint);
    }
    if (!m_removing.empty()) {
        // what would go: the step and everything built on it
        for (const std::string& n : m_removingWith) drawNamed(n, Look::Strong, false);
        drawNamed(m_removing, Look::Strong, true);
    } else if (m_edOpen && !draft) {
        // a line that does not read yet: what it refers to so far
        for (const SlotControls& s : m_slots)
            if (s.pick) drawNamed(s.edit->text().trimmed().toStdString(), Look::Input, true);
        drawNamed(m_edChange, Look::Strong, true);
    } else if (const std::string name = m_edOpen ? m_draftName : m_focus; !name.empty()) {
        // the step chosen (or being written), with what it is built on
        for (const std::string& in : tr::inputsOf(g, name)) drawNamed(in, Look::Input, true);
        drawNamed(name, Look::Strong, true);
    }
    if (!m_hover.empty() && m_hover != m_focus) drawNamed(m_hover, Look::Hover, true);
    p.restore();
}

// ---- for tests

QSlider* TraceryPanel::rootSlider(const QString& name) const
{
    const auto it = m_roots.find(name.toStdString());
    return it == m_roots.end() ? nullptr : it->second.slider;
}

QDoubleSpinBox* TraceryPanel::rootBox(const QString& name, int which) const
{
    const auto it = m_roots.find(name.toStdString());
    return it == m_roots.end() ? nullptr : (which == 1 ? it->second.box2 : it->second.box);
}

QComboBox* TraceryPanel::rootChoice(const QString& name) const
{
    const auto it = m_roots.find(name.toStdString());
    return it == m_roots.end() ? nullptr : it->second.choice;
}

QPushButton* TraceryPanel::button(const QString& name) const
{
    if (name == QStringLiteral("Play")) return m_play;
    if (name == QStringLiteral("Edit")) return m_edit;
    for (QPushButton* b : m_buttons)
        if (b->objectName() == name) return b;
    for (QPushButton* b : m_stepButtons)
        if (b->objectName() == name) return b;
    return nullptr;
}

// ---------------------------------------------------------------- batch 2 (section 19.2)
// The table and the views linked both ways; steps added, changed and removed.

namespace {

QLabel* smallNote(QWidget* parent)
{
    auto* l = new QLabel(parent);
    QFont f = l->font();
    f.setPointSizeF(f.pointSizeF() * 0.86);
    l->setFont(f);
    l->setWordWrap(true);
    return l;
}

void colourLabel(QLabel* l, const QColor& c)
{
    QPalette pal = l->palette();
    pal.setColor(QPalette::WindowText, c);
    l->setPalette(pal);
}

// "Fs, T and foil"; more than six: the first five and how many more.
QString nameList(const std::vector<std::string>& names)
{
    QStringList out;
    for (size_t i = 0; i < names.size() && i < (names.size() > 6 ? 5 : 6); ++i) out << q(names[i]);
    QString s = out.join(QStringLiteral(", "));
    if (names.size() > 6) s += QStringLiteral(" ") + qtr("and %1 more", int(names.size()) - 5);
    return s;
}

}  // namespace

void TraceryPanel::buildStepTools(QVBoxLayout* v)
{
    QWidget* page = m_page;
    auto* grid = new QGridLayout;
    grid->setSpacing(4);
    auto make = [&](const char* name, const QString& label, const QString& tip, int row, int col) {
        auto* b = new QPushButton(label, page);
        b->setObjectName(QString::fromLatin1(name));
        b->setToolTip(tip);
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);  // two in a row share the panel's width
        grid->addWidget(b, row, col);
        m_stepButtons.push_back(b);
        return b;
    };
    QPushButton* add = make("AddStep", qtr("Add step ..."), qtr("A new construction step or a new curve to draw: a form to fill in, tried and shown in the views before it is kept"), 0, 0);
    QPushButton* change = make("ChangeStep", qtr("Change ..."), qtr("Changes the step chosen in the table: how it is made, what it is built on, its rules"), 0, 1);
    QPushButton* remove = make("RemoveStep", qtr("Remove ..."), qtr("Removes the step chosen in the table; says first what is built on it and goes with it"), 1, 0);
    m_showConstruction = make("Construction", qtr("Construction"),
                              qtr("Shows every construction circle, line and point in the views. A click on one there chooses its row in the table"), 1, 1);
    m_showConstruction->setCheckable(true);
    v->addLayout(grid);
    connect(add, &QPushButton::clicked, this, [this] { openEditor(); });
    connect(change, &QPushButton::clicked, this, [this] {
        if (!m_focus.empty()) openEditor(focus());
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        if (!m_focus.empty()) askRemove(focus());
    });
    connect(m_showConstruction, &QPushButton::toggled, this, [this](bool on) { showConstruction(on); });

    // ---- the form a step is written in
    m_editor = new QFrame(page);
    m_editor->setObjectName(QStringLiteral("traceryEditor"));
    m_editor->setFrameShape(QFrame::StyledPanel);
    {
        auto* ev = new QVBoxLayout(m_editor);
        ev->setContentsMargins(6, 6, 6, 6);
        ev->setSpacing(4);
        m_edTitle = heading(QString(), m_editor);
        ev->addWidget(m_edTitle);
        m_edForm = new QComboBox(m_editor);
        narrow(m_edForm);
        m_edForm->setObjectName(QStringLiteral("edForm"));
        m_edForm->setMaxVisibleItems(24);
        const std::vector<tr::OpForm>& forms = tr::opForms();
        for (size_t i = 0; i < forms.size(); ++i) {
            m_edForm->addItem(q(forms[i].form), int(i));
            m_edForm->setItemData(int(i), q(forms[i].summary), Qt::ToolTipRole);
        }
        m_edForm->addItem(qtr("As text (the whole line)"), -1);
        ev->addWidget(m_edForm);
        m_edHelp = smallNote(m_editor);
        m_edHelp->setEnabled(false);
        ev->addWidget(m_edHelp);
        auto* top = new QGridLayout;
        top->setContentsMargins(0, 0, 0, 0);
        top->setSpacing(4);
        m_edNameLabel = new QLabel(qtr("Name"), m_editor);
        m_edName = new QLineEdit(m_editor);
        m_edName->setObjectName(QStringLiteral("edName"));
        top->addWidget(m_edNameLabel, 0, 0);
        top->addWidget(m_edName, 0, 1);
        top->setColumnStretch(1, 1);
        ev->addLayout(top);
        m_edSlotsBox = new QWidget(m_editor);
        m_edSlots = new QGridLayout(m_edSlotsBox);
        m_edSlots->setContentsMargins(0, 0, 0, 0);
        m_edSlots->setSpacing(4);
        m_edSlots->setColumnStretch(1, 1);
        ev->addWidget(m_edSlotsBox);
        auto* tail = new QGridLayout;
        tail->setContentsMargins(0, 0, 0, 0);
        tail->setSpacing(4);
        m_edExtraLabel = new QLabel(m_editor);
        m_edExtra = new QLineEdit(m_editor);
        m_edExtra->setObjectName(QStringLiteral("edExtra"));
        m_edNoteLabel = new QLabel(qtr("Note"), m_editor);
        m_edNote = new QLineEdit(m_editor);
        m_edNote->setObjectName(QStringLiteral("edNote"));
        m_edNote->setPlaceholderText(qtr("what this step is for"));
        tail->addWidget(m_edExtraLabel, 0, 0);
        tail->addWidget(m_edExtra, 0, 1);
        tail->addWidget(m_edNoteLabel, 1, 0);
        tail->addWidget(m_edNote, 1, 1);
        tail->setColumnStretch(1, 1);
        ev->addLayout(tail);
        m_edText = new QLineEdit(m_editor);
        m_edText->setObjectName(QStringLiteral("edText"));
        m_edText->setPlaceholderText(QStringLiteral("F = tangent A B C in:A    |    foil: arc F from P to Q"));  // i18n: as is (the graph's own text form)
        ev->addWidget(m_edText);
        m_edStatus = new QLabel(m_editor);
        m_edStatus->setObjectName(QStringLiteral("edStatus"));
        m_edStatus->setWordWrap(true);
        ev->addWidget(m_edStatus);
        m_edHint = smallNote(m_editor);
        m_edHint->setEnabled(false);
        ev->addWidget(m_edHint);
        auto* row = new QHBoxLayout;
        m_edOk = new QPushButton(qtr("Add"), m_editor);
        m_edOk->setObjectName(QStringLiteral("edOk"));
        m_edOk->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        auto* cancel = new QPushButton(qtr("Cancel"), m_editor);
        cancel->setObjectName(QStringLiteral("edCancel"));
        cancel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        row->addWidget(m_edOk, 1);
        row->addWidget(cancel, 1);
        ev->addLayout(row);
        connect(m_edOk, &QPushButton::clicked, this, [this] { commitEditor(); });
        connect(cancel, &QPushButton::clicked, this, [this] { closeEditor(); });
        connect(m_edForm, &QComboBox::currentIndexChanged, this, [this](int) {
            if (m_filling || !m_edOpen) return;
            // the values typed so far stay in the fields that are still there
            std::vector<std::string> keep;
            for (const SlotControls& s : m_slots) keep.push_back(s.edit->text().toStdString());
            rebuildSlots(keep);
            int first = -1;  // the first field that waits for an item takes the next click in a view
            for (size_t i = 0; i < m_slots.size() && first < 0; ++i)
                if (m_slots[i].pick && m_slots[i].edit->text().trimmed().isEmpty()) first = int(i);
            armEditorSlot(first);
            editorChanged();
        });
        for (QLineEdit* e : {m_edName, m_edExtra, m_edNote, m_edText}) {
            connect(e, &QLineEdit::textChanged, this, [this](const QString&) {
                if (!m_filling && m_edOpen) editorChanged();
            });
            connect(e, &QLineEdit::returnPressed, this, [this] { commitEditor(); });
        }
        // Escape in one of its fields gives the form up. Not a shortcut: the window has Escape as its own (it cancels a
        // command from anywhere), and two shortcuts on one key cancel each other out.
        for (QWidget* w : {static_cast<QWidget*>(m_edName), static_cast<QWidget*>(m_edExtra), static_cast<QWidget*>(m_edNote), static_cast<QWidget*>(m_edText),
                           static_cast<QWidget*>(m_edForm)})
            w->installEventFilter(this);
    }
    m_editor->setVisible(false);
    v->addWidget(m_editor);

    // ---- the question before a step goes
    m_removeBox = new QFrame(page);
    m_removeBox->setObjectName(QStringLiteral("traceryRemove"));
    m_removeBox->setFrameShape(QFrame::StyledPanel);
    {
        auto* rv = new QVBoxLayout(m_removeBox);
        rv->setContentsMargins(6, 6, 6, 6);
        rv->setSpacing(4);
        m_removeText = new QLabel(m_removeBox);
        m_removeText->setObjectName(QStringLiteral("removeText"));
        m_removeText->setWordWrap(true);
        rv->addWidget(m_removeText);
        auto* row = new QHBoxLayout;
        auto* yes = new QPushButton(qtr("Remove"), m_removeBox);
        yes->setObjectName(QStringLiteral("removeYes"));
        yes->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        auto* no = new QPushButton(qtr("Keep"), m_removeBox);
        no->setObjectName(QStringLiteral("removeNo"));
        no->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        row->addWidget(yes, 1);
        row->addWidget(no, 1);
        rv->addLayout(row);
        connect(yes, &QPushButton::clicked, this, [this] { answerRemove(true); });
        connect(no, &QPushButton::clicked, this, [this] { answerRemove(false); });
    }
    m_removeBox->setVisible(false);
    v->addWidget(m_removeBox);
}

bool TraceryPanel::eventFilter(QObject* o, QEvent* e)
{
    if (m_edOpen && (e->type() == QEvent::ShortcutOverride || e->type() == QEvent::KeyPress)) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (k->key() == Qt::Key_Escape && k->modifiers() == Qt::NoModifier) {
            // ShortcutOverride taken: the window's Escape shortcut stays out of it and the key press comes here.
            if (e->type() == QEvent::KeyPress) closeEditor();
            e->accept();
            return true;
        }
    }
    return QWidget::eventFilter(o, e);
}

// The form and the question open under the table, which may be below what the column shows: scrolled to, once laid out.
void TraceryPanel::bringIntoView(QWidget* w)
{
    // A moment later: the column learns the page's new height only when its own layout request has been handled.
    QTimer::singleShot(40, this, [this, w] {
        if (!m_scroll || !w || !w->isVisible()) return;
        const int top = w->mapTo(m_page, QPoint(0, 0)).y();  // in the page (it sits inside the steps' part)
        m_scroll->ensureVisible(0, top + w->height() + 8, 0, 0);     // its end first,
        m_scroll->ensureVisible(0, std::max(0, top - 8), 0, 0);      // then its beginning, when it is taller than the column
    });
}

bool TraceryPanel::named(const std::string& name) const
{
    return m_graph && !name.empty() && (m_graph->indexOf(name) >= 0 || m_graph->product(name) != nullptr);
}

void TraceryPanel::updateStepTools()
{
    const bool any = m_graph.has_value();
    const bool free = any && !m_edOpen && m_removing.empty();
    for (QPushButton* b : m_stepButtons) {
        const QString n = b->objectName();
        if (n == u"AddStep") b->setEnabled(free);
        else if (n == u"Construction") b->setEnabled(any);
        else b->setEnabled(free && !m_focus.empty());  // Change, Remove: a row is chosen
    }
}

// The chosen step's row marked in the table.
void TraceryPanel::focusRow()
{
    if (!m_steps || m_focus.empty()) return;
    const bool was = m_filling;
    m_filling = true;
    const QString name = q(m_focus);
    for (int i = 0; i < m_steps->topLevelItemCount(); ++i)
        if (QTreeWidgetItem* item = m_steps->topLevelItem(i); item->data(0, Qt::UserRole + 1).toString() == name) {
            m_steps->setCurrentItem(item);
            m_steps->scrollToItem(item);
            break;
        }
    m_filling = was;
}

// Another tracery is shown: what was chosen and what was being written belong to the one before.
void TraceryPanel::dropEdits()
{
    m_focus.clear();
    m_hover.clear();
    m_removing.clear();
    m_removingWith.clear();
    m_edOpen = false;
    m_edChange.clear();
    m_draft.reset();
    m_draftOk = false;
    m_armed = -1;
    if (m_editor) m_editor->setVisible(false);
    if (m_removeBox) m_removeBox->setVisible(false);
}

// After the model was read again: what was chosen may be gone, what is being written is tried on the graph as it is now.
void TraceryPanel::afterRefresh()
{
    if (!named(m_focus)) m_focus.clear();
    if (!m_graph) m_hover.clear();
    if (!m_removing.empty()) {
        if (!named(m_removing)) answerRemove(false);
        else m_removingWith = tr::dependents(*m_graph, m_removing);
    }
    if (m_edOpen) {
        if (!m_graph || (!m_edChange.empty() && !named(m_edChange))) closeEditor();
        else {
            m_pickEval = m_eval;
            if (const int at = m_edChange.empty() ? -1 : m_graph->indexOf(m_edChange); at >= 0 && size_t(at) < m_pickEval.items.size())
                m_pickEval.items.resize(size_t(at));
            editorChanged();
        }
    }
    if (m_focus.empty() && m_steps && m_stage < 0) {
        const bool was = m_filling;
        m_filling = true;
        m_steps->setCurrentItem(nullptr);
        m_filling = was;
    }
    focusRow();
    updateStepTools();
}

bool TraceryPanel::setFocus(const QString& name)
{
    const std::string n = name.toStdString();
    if (!n.empty() && !named(n)) return false;
    m_focus = n;
    if (n.empty() && m_steps) {
        const bool was = m_filling;
        m_filling = true;
        m_steps->setCurrentItem(nullptr);
        m_filling = was;
    }
    focusRow();
    updateStepTools();
    if (m_hooks.redraw) m_hooks.redraw();
    return true;
}

void TraceryPanel::showConstruction(bool on)
{
    m_construction = on;
    if (!on) m_hover.clear();
    if (m_showConstruction && m_showConstruction->isChecked() != on) {
        QSignalBlocker block(m_showConstruction);
        m_showConstruction->setChecked(on);
    }
    if (m_hooks.redraw) m_hooks.redraw();
}

// A click in a view is the panel's when the construction is drawn there: shown by its button, or while a step is
// written and one of its fields waits for an item. Never during the replay (the slider's picture is not the model's),
// while a value is dragged or while a removal waits for its answer.
bool TraceryPanel::takesClicks() const
{
    if (!isVisible() || !m_graph || m_live || m_stage >= 0 || !m_removing.empty()) return false;
    return m_edOpen ? m_armed >= 0 : m_construction;
}

std::string TraceryPanel::hitAt(const dn::Projector& project, const QPointF& at) const
{
    if (!m_graph) return {};
    const ON_Plane& plane = m_graph->plane;
    auto toScreen = [&](tr::Vec2 v, double& x, double& y) {
        const ON_2dPoint s = project(plane.PointAt(v.x, v.y));
        if (!std::isfinite(s.x) || !std::isfinite(s.y)) return false;
        x = s.x, y = s.y;
        return true;
    };
    return tr::hitItem(m_edOpen ? m_pickEval : m_eval, toScreen, at.x(), at.y(), 7.0);
}

bool TraceryPanel::viewPress(const dn::Projector& project, const QPointF& at)
{
    if (!takesClicks()) return false;
    const std::string hit = hitAt(project, at);
    if (hit.empty()) return false;  // nothing of the construction there: the view's own click
    if (m_edOpen) {
        if (m_armed < 0 || m_armed >= int(m_slots.size())) return false;
        const int filled = m_armed;
        m_slots[size_t(filled)].edit->setText(q(hit));  // tries the line again
        // the next field that still waits for an item
        int next = -1;
        for (int k = 1; k <= int(m_slots.size()) && next < 0; ++k) {
            const int i = (filled + k) % int(m_slots.size());
            if (m_slots[size_t(i)].pick && m_slots[size_t(i)].edit->text().trimmed().isEmpty()) next = i;
        }
        armEditorSlot(next);
        return true;
    }
    setFocus(q(tr::baseName(hit)));
    return true;
}

void TraceryPanel::viewHover(const dn::Projector& project, const QPointF& at)
{
    const std::string hit = takesClicks() ? hitAt(project, at) : std::string();
    if (hit == m_hover) return;
    m_hover = hit;
    if (m_hooks.redraw) m_hooks.redraw();
}

// ---- a step written

bool TraceryPanel::openEditor(const QString& name)
{
    if (!m_graph) return false;
    if (m_live) endLive(false);
    const std::string n = name.toStdString();
    const tr::Product* product = n.empty() ? nullptr : m_graph->product(n);
    const tr::Item* item = n.empty() || product ? nullptr : m_graph->item(n);
    if (!n.empty() && !product && !item) return false;
    if (!stepsOpen()) openSteps(true);  // the form is in the steps' part
    if (!m_removing.empty()) answerRemove(false);
    if (m_play->isChecked()) m_play->setChecked(false);
    if (m_stage >= 0) setStage(int(m_stages.size()));  // the replay's veil would hide what is written
    m_edOpen = true;
    m_edChange = n;
    m_armed = -1;
    m_hover.clear();
    m_draft.reset();
    m_draftOk = false;
    if (!n.empty()) m_focus = n;
    // what the step may refer to: everything before it
    m_pickEval = m_eval;
    if (const int at = item ? m_graph->indexOf(n) : -1; at >= 0 && size_t(at) < m_pickEval.items.size()) m_pickEval.items.resize(size_t(at));

    const std::vector<tr::OpForm>& forms = tr::opForms();
    int form = -1;
    std::vector<std::string> values;
    std::string extra, note, text;
    if (item) {
        form = tr::formOf(*m_graph, m_eval, n, values, extra);
        note = item->note;
        text = tr::itemLine(*item);
    } else if (product) {
        text = tr::productLine(*product);
        for (size_t i = 0; i < forms.size() && form < 0; ++i) {
            if (!forms[i].product || forms[i].op != product->kind) continue;
            std::vector<std::string> v = product->kind == "arc" ? std::vector<std::string>{product->on, product->from, product->to}
                                         : product->kind == "circle" ? std::vector<std::string>{product->on}
                                                                     : std::vector<std::string>{product->from, product->to};
            const std::string head = tr::composeLine(forms[i], n, v, "", "");
            if (text.rfind(head, 0) != 0) continue;  // written another way: as text
            form = int(i);
            values = v;
            extra = text.substr(head.size());
        }
    } else {
        for (size_t i = 0; i < forms.size(); ++i)
            if (forms[i].form == "circle C RADIUS") form = int(i);
    }
    m_filling = true;
    m_edForm->setCurrentIndex(std::max(0, m_edForm->findData(form)));
    m_edAutoName = n.empty() && form >= 0 ? tr::freeStepName(*m_graph, forms[size_t(form)].makes, forms[size_t(form)].product) : std::string();
    m_edName->setText(n.empty() ? q(m_edAutoName) : name);
    m_edName->setReadOnly(!n.empty());
    m_edExtra->setText(q(extra).trimmed());
    m_edNote->setText(q(note));
    m_edText->setText(q(text));
    m_filling = false;
    rebuildSlots(values);
    m_edTitle->setText(n.empty() ? qtr("A new step") : qtr("Change %1", name));
    m_edOk->setText(n.empty() ? qtr("Add") : qtr("Apply"));
    const auto designs = tr::designNames(m_doc);
    m_edHint->setText(std::find(designs.begin(), designs.end(), m_graph->name) != designs.end()
                          ? qtr("%1 was made by the Tracery command: when its frame, its motif or one of its counts changes, its steps are written anew and "
                                "what is changed here goes.",
                                q(m_graph->name))
                          : QString());
    m_edHint->setVisible(!m_edHint->text().isEmpty());
    m_editor->setVisible(true);
    // the first field that waits for an item takes the next click in a view
    for (size_t i = 0; i < m_slots.size() && m_armed < 0; ++i)
        if (m_slots[i].pick && m_slots[i].edit->text().trimmed().isEmpty()) m_armed = int(i);
    armEditorSlot(m_armed);
    editorChanged();
    focusRow();
    updateStepTools();
    bringIntoView(m_editor);
    return true;
}

void TraceryPanel::closeEditor()
{
    if (!m_edOpen) return;
    m_edOpen = false;
    m_edChange.clear();
    m_draft.reset();
    m_draftOk = false;
    m_armed = -1;
    m_hover.clear();
    m_editor->setVisible(false);
    updateStepTools();
    if (m_hooks.redraw) m_hooks.redraw();
}

// The fields of the form chosen, one for each thing the step is made from.
void TraceryPanel::rebuildSlots(const std::vector<std::string>& values)
{
    const bool was = m_filling;
    m_filling = true;
    for (const SlotControls& s : m_slots)
        for (QWidget* w : {static_cast<QWidget*>(s.label), static_cast<QWidget*>(s.edit), static_cast<QWidget*>(s.pick)})
            if (w) {
                w->setObjectName(QString());  // gone at the next turn of the event loop: not found by name until then
                w->hide();
                w->deleteLater();
            }
    m_slots.clear();
    m_armed = -1;
    const int index = m_edForm->currentData().toInt();
    const std::vector<tr::OpForm>& forms = tr::opForms();
    const tr::OpForm* f = index >= 0 && index < int(forms.size()) ? &forms[size_t(index)] : nullptr;
    if (f) {
        for (size_t i = 0; i < f->fields.size(); ++i) {
            const tr::Slot& slot = f->fields[i];
            SlotControls c;
            c.label = new QLabel(q(slot.name), m_edSlotsBox);
            c.edit = new QLineEdit(m_edSlotsBox);
            c.edit->setObjectName(QStringLiteral("edSlot%1").arg(i));
            c.edit->setPlaceholderText(slot.item ? (slot.optional ? qtr("a name (may stay empty)") : qtr("a name, or click it in a view"))
                                                 : (slot.optional ? qtr("a number (may stay empty)") : qtr("a number or an expression")));
            if (i < values.size()) c.edit->setText(q(values[i]));
            m_edSlots->addWidget(c.label, int(i), 0);
            m_edSlots->addWidget(c.edit, int(i), 1);
            if (slot.item) {
                c.pick = new QToolButton(m_edSlotsBox);
                c.pick->setObjectName(QStringLiteral("edPick%1").arg(i));
                c.pick->setText(qtr("Pick"));
                c.pick->setCheckable(true);
                c.pick->setToolTip(qtr("The next click on a construction circle, line or point in a view puts its name here"));
                m_edSlots->addWidget(c.pick, int(i), 2);
                connect(c.pick, &QToolButton::toggled, this, [this, i](bool on) {
                    if (!m_filling) armEditorSlot(on ? int(i) : -1);
                });
            }
            connect(c.edit, &QLineEdit::textChanged, this, [this](const QString&) {
                if (!m_filling && m_edOpen) editorChanged();
            });
            connect(c.edit, &QLineEdit::returnPressed, this, [this] { commitEditor(); });
            c.edit->installEventFilter(this);  // Escape gives the form up
            // made under a parent that is already on screen: shown here, not at the next turn of the event loop
            c.label->show();
            c.edit->show();
            if (c.pick) c.pick->show();
            m_slots.push_back(c);
        }
        m_edHelp->setText(q(f->summary));
        m_edExtraLabel->setText(f->product ? qtr("Options") : qtr("Rules"));
        m_edExtra->setPlaceholderText(f->product ? QStringLiteral("long   array O n   offsets -w/2,w/2")  // i18n: as is (the graph's own words)
                                                 : QStringLiteral("near:X  in:F  out:F  small ..."));     // i18n: as is (the graph's own words)
        // a new step's suggested name follows what the form makes, unless one was typed
        if (m_edChange.empty() && m_graph && m_edName->text().toStdString() == m_edAutoName) {
            m_edAutoName = tr::freeStepName(*m_graph, f->makes, f->product);
            m_edName->setText(q(m_edAutoName));
        }
    } else
        m_edHelp->setText(qtr("The whole line as TraceryGraph reads it: NAME = step ... for a step, NAME: arc ... for a curve to draw."));
    m_edSlotsBox->setVisible(f && !f->fields.empty());
    const bool extra = f && (f->rules || f->product);
    m_edExtraLabel->setVisible(extra);
    m_edExtra->setVisible(extra);
    m_edNoteLabel->setVisible(f && !f->product);
    m_edNote->setVisible(f && !f->product);
    m_edNameLabel->setVisible(f != nullptr);
    m_edName->setVisible(f != nullptr);
    m_edText->setVisible(!f);
    m_filling = was;
}

bool TraceryPanel::setEditorForm(const QString& form)
{
    if (!m_edOpen) return false;
    const int i = form == u"text" ? m_edForm->findData(-1) : m_edForm->findText(form);
    if (i < 0) return false;
    m_edForm->setCurrentIndex(i);
    return true;
}

bool TraceryPanel::setEditorField(const QString& field, const QString& text)
{
    if (!m_edOpen) return false;
    QLineEdit* e = field == u"name" ? m_edName : field == u"extra" ? m_edExtra : field == u"note" ? m_edNote : field == u"text" ? m_edText : nullptr;
    bool number = false;
    const int slot = field.toInt(&number);
    if (!e && number && slot >= 0 && slot < int(m_slots.size())) e = m_slots[size_t(slot)].edit;
    if (!e || e->isHidden() || e->isReadOnly()) return false;
    e->setText(text);
    return true;
}

void TraceryPanel::armEditorSlot(int slot)
{
    m_armed = slot >= 0 && slot < int(m_slots.size()) && m_slots[size_t(slot)].pick ? slot : -1;
    const bool was = m_filling;
    m_filling = true;
    for (size_t i = 0; i < m_slots.size(); ++i)
        if (m_slots[i].pick) m_slots[i].pick->setChecked(int(i) == m_armed);
    m_filling = was;
    if (m_armed < 0) m_hover.clear();
    if (m_hooks.redraw) m_hooks.redraw();
}

QString TraceryPanel::editorForm() const
{
    if (!m_edOpen) return {};
    return m_edForm->currentData().toInt() < 0 ? QStringLiteral("text") : m_edForm->currentText();
}

QString TraceryPanel::editorLine() const
{
    if (!m_edOpen) return {};
    const int index = m_edForm->currentData().toInt();
    const std::vector<tr::OpForm>& forms = tr::opForms();
    if (index < 0 || index >= int(forms.size())) return m_edText->text().trimmed();
    std::vector<std::string> values;
    for (const SlotControls& s : m_slots) values.push_back(s.edit->text().toStdString());
    return q(tr::composeLine(forms[size_t(index)], m_edName->text().toStdString(), values, m_edExtra->text().toStdString(), m_edNote->text().toStdString()));
}

QString TraceryPanel::editorStatus() const { return m_edOpen ? m_edStatus->text() : QString(); }

// The line as it stands is tried on a copy of the graph: what it would make is said and drawn before anything is kept.
void TraceryPanel::editorChanged()
{
    if (!m_edOpen || !m_graph) return;
    m_draft.reset();
    m_draftOk = false;
    m_draftName.clear();
    auto say = [&](const QString& text, const QColor& colour) {
        m_edStatus->setText(text);
        colourLabel(m_edStatus, colour);
        m_edOk->setEnabled(m_draftOk);
        if (m_hooks.redraw) m_hooks.redraw();
    };
    const QColor plain = palette().color(QPalette::WindowText);
    const int index = m_edForm->currentData().toInt();
    const std::vector<tr::OpForm>& forms = tr::opForms();
    const tr::OpForm* f = index >= 0 && index < int(forms.size()) ? &forms[size_t(index)] : nullptr;
    const std::string line = editorLine().toStdString();
    // the name the line gives
    std::string name;
    bool asProduct = false;
    if (f) name = m_edName->text().trimmed().toStdString(), asProduct = f->product;
    else {
        const size_t eq = line.find('='), colon = line.find(':');
        asProduct = colon != std::string::npos && (eq == std::string::npos || colon < eq) && line.find_first_of(" \t") > colon;
        const size_t cut = asProduct ? colon : eq;
        if (cut != std::string::npos) name = QString::fromStdString(line.substr(0, cut)).trimmed().toStdString();
    }
    if (name.empty()) return say(f ? qtr("Give it a name.") : qtr("Write NAME = step ... or NAME: arc ..."), plain);
    if (m_edChange.empty() && (m_graph->indexOf(name) >= 0 || m_graph->product(name)))
        return say(qtr("%1 is there already: take another name, or change that step.", q(name)), kFailed);
    if (!m_edChange.empty() && name != m_edChange) return say(qtr("The name stays %1: with another name it would be a new step.", q(m_edChange)), kFailed);
    if (!m_edChange.empty() && asProduct != (m_graph->product(m_edChange) != nullptr))
        return say(asProduct ? qtr("%1 is a step, not a curve drawn.", q(m_edChange)) : qtr("%1 is a curve drawn, not a step.", q(m_edChange)), kFailed);
    if (f) {
        QStringList missing;
        for (size_t i = 0; i < f->fields.size() && i < m_slots.size(); ++i)
            if (!f->fields[i].optional && m_slots[i].edit->text().trimmed().isEmpty()) missing << q(f->fields[i].name);
        if (!missing.isEmpty()) return say(qtr("Still to fill in: %1", missing.join(QStringLiteral(", "))), plain);
    }
    tr::Graph draft = *m_graph;
    std::string why;
    if (!tr::putLine(draft, line, &why)) return say(qtr("Does not read: %1", q(why)), kFailed);
    m_draftEval = tr::evaluate(draft);
    m_draft = std::move(draft);
    m_draftName = name;
    m_draftOk = true;
    // what it makes, and what the steps after it say to the change
    QString text;
    QColor colour = kOk;
    if (asProduct) {
        const tr::ProductResult* r = m_draftEval.product(name);
        if (r && r->status == tr::Status::Ok) {
            int curves = 0;
            std::function<void(const tr::ProductCurve&)> count = [&](const tr::ProductCurve& c) {
                if (c.parts.empty()) ++curves;
                for (const tr::ProductCurve& part : c.parts) count(part);
            };
            for (const tr::ProductCurve& c : r->curves) count(c);
            text = curves == 1 ? qtr("Reads: draws 1 curve.") : qtr("Reads: draws %1 curves.", curves);
        } else {
            text = r && r->status == tr::Status::Blocked ? qtr("Reads, but waits for %1, which failed.", q(r->blockedBy)) : qtr("Reads, but cannot be drawn: %1", q(r ? r->why : std::string()));
            colour = kFailed;
        }
    } else {
        const tr::ItemResult* r = m_draftEval.item(name);
        if (r && r->status == tr::Status::Ok) {
            text = qtr("Reads: %1", q(tr::valueText(r->value)));
            if (!r->entries.empty()) text = qtr("Reads: %1 times, the first %2", int(r->entries.size()), q(tr::valueText(r->entries.front())));
            if (r->ambiguous) {
                text += QStringLiteral(" ") + qtr("More than one solution is left (%1): add a rule (in:, out:, near:, left: ...)", q(r->choice));
                colour = kAmbiguous;
            } else if (!r->choice.empty())
                text += QStringLiteral(" ") + qtr("Solution taken: %1", q(r->choice));
        } else {
            text = r && r->status == tr::Status::Blocked ? qtr("Reads, but waits for %1, which failed.", q(r->blockedBy)) : qtr("Reads, but cannot be made: %1", q(r ? r->why : std::string()));
            colour = kFailed;
        }
    }
    if (!m_edChange.empty()) {
        // steps and curves that worked before and do not with this change
        std::vector<std::string> broken;
        for (const auto& [n, r] : m_draftEval.items)
            if (n != name && r.status != tr::Status::Ok)
                if (const tr::ItemResult* before = m_eval.item(n); before && before->status == tr::Status::Ok) broken.push_back(n);
        for (const tr::ProductResult& pr : m_draftEval.products)
            if (pr.name != name && pr.status != tr::Status::Ok)
                if (const tr::ProductResult* before = m_eval.product(pr.name); before && before->status == tr::Status::Ok) broken.push_back(pr.name);
        if (!broken.empty()) {
            text += QStringLiteral(" ") + qtr("With this change %1 no longer work: %2.", int(broken.size()), nameList(broken));
            colour = kFailed;
        }
    }
    say(text, colour);
}

bool TraceryPanel::commitEditor()
{
    if (!m_edOpen || !m_draft || !m_draftOk) return false;
    if (m_hooks.busy && m_hooks.busy()) {
        if (m_hooks.say) m_hooks.say(qtr("Tracery: a command is running; finish or cancel it, then change the steps."));
        return false;
    }
    const std::string name = m_draftName;
    const bool fresh = m_edChange.empty();
    const tr::Graph g = *m_draft;
    if (!fresh && tr::toText(g) == tr::toText(*m_graph)) {  // nothing changed
        closeEditor();
        return true;
    }
    closeEditor();
    const tr::ApplyResult r = tr::applyGraph(m_doc, g, (fresh ? "Tracery step " : "Tracery change ") + name);
    if (m_hooks.say) m_hooks.say((fresh ? qtr("Tracery: %1 added.", q(name)) : qtr("Tracery: %1 changed.", q(name))) + QStringLiteral(" ") + q(r.summary));
    m_focus = name;
    refresh();
    if (m_hooks.redraw) m_hooks.redraw();
    return true;
}

// ---- a step removed

QStringList TraceryPanel::askRemove(const QString& name)
{
    QStringList out;
    const std::string n = name.toStdString();
    if (!named(n)) return out;
    if (m_edOpen) closeEditor();
    if (m_stage >= 0) setStage(int(m_stages.size()));
    m_removing = n;
    m_removingWith = tr::dependents(*m_graph, n);
    m_focus = n;
    for (const std::string& d : m_removingWith) out << q(d);
    QString text = m_removingWith.empty() ? qtr("Remove %1? Nothing else is built on it.", name)
                                          : qtr("Remove %1? Built on it, and removed with it: %2.", name, nameList(m_removingWith));
    const auto designs = tr::designNames(m_doc);
    if (std::find(designs.begin(), designs.end(), m_graph->name) != designs.end())
        text += QStringLiteral(" ") + qtr("%1 was made by the Tracery command: when its frame, its motif or one of its counts changes, its steps are written anew and "
                                          "what is changed here goes.",
                                          q(m_graph->name));
    m_removeText->setText(text);
    m_removeBox->setVisible(true);
    bringIntoView(m_removeBox);
    focusRow();
    updateStepTools();
    if (m_hooks.redraw) m_hooks.redraw();
    return out;
}

bool TraceryPanel::answerRemove(bool yes)
{
    if (m_removing.empty()) return false;
    const std::string name = m_removing;
    if (yes && m_hooks.busy && m_hooks.busy()) {
        if (m_hooks.say) m_hooks.say(qtr("Tracery: a command is running; finish or cancel it, then change the steps."));
        return false;
    }
    m_removing.clear();
    m_removingWith.clear();
    m_removeBox->setVisible(false);
    bool done = false;
    if (yes && m_graph) {
        tr::Graph g = *m_graph;
        std::vector<std::string> gone;
        tr::removeNamed(g, name, &gone);
        if (!gone.empty()) {
            const tr::ApplyResult r = tr::applyGraph(m_doc, g, "Tracery remove " + name);
            if (m_hooks.say) m_hooks.say(qtr("Tracery: removed %1.", nameList(gone)) + QStringLiteral(" ") + q(r.summary));
            m_focus.clear();
            done = true;
            refresh();
        }
    }
    updateStepTools();
    if (m_hooks.redraw) m_hooks.redraw();
    return done;
}

// ---------------------------------------------------------------- batch 3 (section 19.3)

// The free values are shown for a step graph (and for a design whose graph no longer says what motif it is).
bool TraceryPanel::valuesShown() const
{
    const tr::Entry* e = entry();
    return e && m_graph && (e->kind == "graph" || (e->kind == "design" && !m_spec));
}

bool TraceryPanel::stepsOpen() const { return m_foldSteps && m_foldSteps->isChecked(); }
void TraceryPanel::openSteps(bool open)
{
    if (m_foldSteps && m_foldSteps->isChecked() != open) m_foldSteps->setChecked(open);
    if (open) fillSteps();
}

bool TraceryPanel::startShown() const { return m_startBox && !m_startBox->isHidden(); }
QToolButton* TraceryPanel::startPicture(const QString& example) const
{
    const auto it = m_startPictures.find(example.toLower());
    return it == m_startPictures.end() ? nullptr : it->second;
}

QString TraceryPanel::notice() const { return m_notice && !m_notice->isHidden() ? m_notice->text() : QString(); }

// Something not taken, said at the top of the page until the next change that is (empty: nothing to say).
void TraceryPanel::showNotice(const QString& text)
{
    m_noticeText = text;
    updateBusy();
}

// A command is running: the page's values wait, and it says so (nothing in the model changes when a command starts or
// ends, so this is looked at by a timer while the page shows, and whenever a control is refused).
void TraceryPanel::updateBusy()
{
    const bool busy = m_hooks.busy && m_hooks.busy();
    m_wasBusy = busy;
    const QString text = busy ? qtr("A command is running: finish it (Enter) or cancel it (Esc), then change things here.") : m_noticeText;
    if (m_notice->text() != text) m_notice->setText(text);
    m_notice->setVisible(!text.isEmpty());
    for (QWidget* w : {static_cast<QWidget*>(m_designBox), static_cast<QWidget*>(m_rootsBox), static_cast<QWidget*>(m_startBox)})
        if (w && w->isEnabled() == busy) w->setEnabled(!busy);
    m_delete->setEnabled(!busy && entry() != nullptr && m_deleting.empty());
}

// Which parts the page shows for the chosen one: a design its pictures and sliders, a step graph its values and steps, a
// pattern or a solid neither (its line says what it is made from). An empty model: the examples to start from.
void TraceryPanel::showParts()
{
    const tr::Entry* e = entry();
    const bool design = e && e->kind == "design" && m_spec.has_value();
    m_startBox->setVisible(m_entries.empty() || m_new->isChecked());
    m_new->setVisible(!m_entries.empty());  // an empty model has the examples open already
    m_designBox->setVisible(design);
    m_valuesPart->setVisible(valuesShown());
    m_stepsPart->setVisible(m_graph.has_value() && e && (e->kind == "design" || e->kind == "graph"));
    m_edit->setVisible(e && (e->kind == "pattern" || e->kind == "solid"));
    m_delete->setVisible(!m_entries.empty());
    if (m_makePart) m_makePart->setVisible(e != nullptr);  // nothing to go on from, nothing to check: not shown
    updateBusy();
}

// The examples as pictures: a click makes one. Under them the two other ways to start.
void TraceryPanel::buildStart(QVBoxLayout* v)
{
    m_startBox = new QFrame(m_page);
    m_startBox->setObjectName(QStringLiteral("traceryStart"));
    m_startBox->setFrameShape(QFrame::StyledPanel);
    auto* sv = new QVBoxLayout(m_startBox);
    sv->setContentsMargins(4, 6, 4, 6);
    sv->setSpacing(4);
    sv->addWidget(heading(qtr("Start from an example"), m_startBox));
    auto* hint = new QLabel(qtr("Click a picture: that tracery is made in the model. Then change its frame, its pattern and its sizes right here."), m_startBox);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: #6B7078;"));
    sv->addWidget(hint);
    // Its first row: the examples, named as people read them. Roadmap 15, item 5: without the pictures here (this panel
    // is built with the window; working the examples out took 86 ms of every start): each is drawn when first shown.
    const std::vector<dn::PanelSpec::Row> rows = tr::designRows(100, true, false);
    const dn::PanelSpec::Row& ex = rows.front();
    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(3);
    constexpr int kAcross = 4;
    for (size_t i = 0; i < ex.choices.size(); ++i) {
        const QString value = q(ex.choices[i]).toLower();
        auto* b = new QToolButton(m_startBox);
        b->setObjectName(QStringLiteral("start_") + value);
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setIconSize(QSize(38, 38));
        b->setIcon(PlaceholderIcon::drawnLater([i](QPainter& p, int side) {
            const auto pictures = tr::panel::motifExamplePictures();
            if (!pictures || i >= pictures->size()) return;
            p.drawPixmap(QRect(0, 0, side, side), galleryPictureIcon((*pictures)[i], 38, side / 38.0).pixmap(QSize(side, side), 1.0));
        }));
        QFont small = b->font();
        small.setPointSizeF(small.pointSizeF() * 0.8);
        b->setFont(small);
        const QString word = qtr((i < ex.names.size() ? ex.names[i] : ex.choices[i]).c_str());
        b->setText(b->fontMetrics().elidedText(word, Qt::ElideRight, 53));
        b->setToolTip(word);
        b->setFixedSize(57, 60);  // four across in the narrow column, inside the box's frame
        b->setFocusPolicy(Qt::NoFocus);
        b->setStyleSheet(QString::fromLatin1(galleryButtonStyle()));
        grid->addWidget(b, int(i) / kAcross, int(i) % kAcross);
        connect(b, &QToolButton::clicked, this, [this, value] { newDesign(value); });
        m_startPictures[value] = b;
    }
    grid->setColumnStretch(kAcross, 1);
    sv->addLayout(grid);
    auto* row = new QHBoxLayout;
    auto* steps = new QToolButton(m_startBox);
    steps->setObjectName(QStringLiteral("StartSteps"));
    steps->setText(qtr("Drawn step by step"));
    steps->setPopupMode(QToolButton::InstantPopup);
    steps->setToolTip(qtr("A plain construction with compass and ruler: every circle and line is a step you read and change"));
    auto* menu = new QMenu(steps);
    const std::pair<const char*, QString> examples[] = {{"trefoil", qtr("Trefoil (three foils in a circle)")},
                                                        {"foils", qtr("Foils (the count is a value)")},
                                                        {"pointed", qtr("Pointed arch")}};
    for (const auto& [name, label] : examples)
        menu->addAction(label, this, [this, name = std::string(name)] {
            if (m_hooks.busy && m_hooks.busy()) return updateBusy();
            auto g = tr::example(name);
            if (!g) return;
            std::string stem = name;
            stem[0] = char(std::toupper(static_cast<unsigned char>(stem[0])));
            g->name = freeName(m_doc, stem);
            g->plane = ON_Plane(placeBeside(100), ON_3dVector::XAxis, ON_3dVector::YAxis);
            const tr::ApplyResult r = tr::applyGraph(m_doc, *g, "Tracery graph " + g->name);
            if (m_hooks.say) m_hooks.say(q(r.summary));
            m_new->setChecked(false);
            choose(q(g->name));
            if (m_hooks.frameAll) m_hooks.frameAll();
        });
    steps->setMenu(menu);
    steps->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);  // the two share the column's width
    row->addWidget(steps, 1);
    auto* place = new QPushButton(qtr("Place with a click ..."), m_startBox);
    place->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    place->setObjectName(QStringLiteral("StartPlace"));
    place->setToolTip(qtr("The Tracery command: the same pictures, and a click in a view says where it goes"));
    connect(place, &QPushButton::clicked, this, [this] {
        if (m_hooks.run) m_hooks.run(QStringLiteral("Tracery"), QString());
    });
    row->addWidget(place, 1);
    sv->addLayout(row);
    v->addWidget(m_startBox);
}

// Where a new one goes: at the origin of an empty model, else to the right of everything there (never on top of another).
ON_3dPoint TraceryPanel::placeBeside(double halfWidth) const
{
    const ON_BoundingBox box = dn::zoomBox(m_doc, false);
    if (!box.IsValid()) return ON_3dPoint(0, 0, 0);
    return ON_3dPoint(box.m_max.x + 2.4 * halfWidth, 0, 0);  // its own half and its construction circles, and room between
}

bool TraceryPanel::newDesign(const QString& example)
{
    if (m_live) endLive(false);
    if (m_hooks.busy && m_hooks.busy()) return updateBusy(), false;
    const auto spec = tr::motifExample(example.toLower().toStdString());
    if (!spec) return false;
    const std::string name = tr::nextDesignName(m_doc);
    std::string why;
    auto g = tr::motifGraph(*spec, name, &why);
    if (!g) return showNotice(qtr("Not made: %1", q(why))), false;
    g->plane = ON_Plane(placeBeside(spec->size), ON_3dVector::XAxis, ON_3dVector::YAxis);
    const tr::DesignResult r = tr::addDesign(m_doc, *g, "Tracery", dn::historyRecording());
    if (!r.ok) return showNotice(q(r.summary)), false;
    m_doc.clearSelection();  // not selected: the selection's colour and the gumball would hide what the sliders change
    if (m_hooks.say) m_hooks.say(q(r.summary));
    m_noticeText.clear();
    m_new->setChecked(false);
    choose(q(name));
    if (m_hooks.frameAll) m_hooks.frameAll();
    return true;
}

// ---- a design's rows: the Tracery command's own (core/TraceryPanels designRows), every one applied at once

void TraceryPanel::buildDesign()
{
    m_options.clear();
    m_designFor = m_current;
    auto* old = m_designBody;
    m_designBody = new QWidget(m_designBox);
    m_designBox->layout()->replaceWidget(old, m_designBody);
    old->hide();
    for (QWidget* w : old->findChildren<QWidget*>()) w->setObjectName(QString());  // still found by name until it is gone
    old->deleteLater();
    if (!m_spec) return;
    auto* form = new QGridLayout(m_designBody);
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(6);
    form->setColumnStretch(1, 1);
    using Kind = dn::PanelSpec::Row::Kind;
    int at = 0;
    for (const dn::PanelSpec::Row& s : tr::designRows(std::max(m_spec->size, 1e-3), false)) {
        const QString option = q(s.option);
        const QString label = qtr(s.label.c_str()), tip = qtr(s.tip.c_str());
        OptionRow row;
        row.lo = s.lo, row.hi = s.hi, row.whole = s.decimals == 0;
        if (s.kind == Kind::Slider || s.kind == Kind::Choice) {
            row.label = new QLabel(label, m_designBody);
            row.label->setToolTip(tip);
            form->addWidget(row.label, at, 0);
        }
        if (s.kind == Kind::Slider) {
            row.slider = new QSlider(Qt::Horizontal, m_designBody);
            row.slider->setObjectName(QStringLiteral("optionSlider_") + option);
            row.slider->setToolTip(tip);
            row.slider->setRange(row.whole ? int(std::lround(s.lo)) : 0, row.whole ? int(std::lround(s.hi)) : 1000);
            if (row.whole) row.slider->setPageStep(1);
            row.spin = new QDoubleSpinBox(m_designBody);
            row.spin->setObjectName(QStringLiteral("optionBox_") + option);
            row.spin->setToolTip(tip);
            row.spin->setKeyboardTracking(false);
            row.spin->setFixedWidth(84);
            row.spin->setRange(s.min, s.max);
            row.spin->setDecimals(s.decimals);
            if (!row.whole && s.hi > s.lo) row.spin->setSingleStep(std::pow(10.0, std::floor(std::log10((s.hi - s.lo) / 20))));
            if (!s.zero.empty()) row.spin->setSpecialValueText(qtr(s.zero.c_str()));
            form->addWidget(row.slider, at, 1);
            form->addWidget(row.spin, at, 2);
            QSlider* sl = row.slider;
            QDoubleSpinBox* sp = row.spin;
            const double lo = row.lo, hi = row.hi;
            const bool whole = row.whole;
            connect(sl, &QSlider::sliderPressed, this, [this] { beginLive(); });
            connect(sl, &QSlider::valueChanged, this, [this, option, sl, sp, lo, hi, whole](int v) {
                if (m_filling) return;
                const double value = whole ? v : lo + (hi - lo) * v / 1000.0;
                if (sl->isSliderDown()) {
                    setOptionLive(option, value);
                    QSignalBlocker block(sp);
                    sp->setValue(value);
                } else
                    setOption(option, QString::number(value, 'g', 10));  // a key, the wheel or a click beside the handle: kept at once
            });
            connect(sl, &QSlider::sliderReleased, this, [this] { endLive(true); });
            connect(sp, &QDoubleSpinBox::valueChanged, this, [this, option](double value) {
                if (!m_filling) setOption(option, QString::number(value, 'g', 10));
            });
        } else if (s.kind == Kind::Choice) {
            row.choice = new QComboBox(m_designBody);
            narrow(row.choice);
            row.choice->setObjectName(QStringLiteral("optionChoice_") + option);
            row.choice->setToolTip(tip);
            for (size_t i = 0; i < s.choices.size(); ++i) {
                const std::string& name = i < s.names.size() ? s.names[i] : s.choices[i];
                row.choice->addItem(qtr(name.c_str()), q(s.choices[i]));
            }
            form->addWidget(row.choice, at, 1, 1, 2);
            connect(row.choice, &QComboBox::activated, this, [this, option, box = row.choice](int) {
                if (!m_filling) setOption(option, box->currentData().toString());
            });
        } else if (s.kind == Kind::Toggle) {
            row.toggle = new QCheckBox(label, m_designBody);
            row.toggle->setObjectName(QStringLiteral("optionToggle_") + option);
            row.toggle->setToolTip(tip);
            form->addWidget(row.toggle, at, 0, 1, 3);
            connect(row.toggle, &QCheckBox::clicked, this, [this, option](bool on) { setOption(option, on ? QStringLiteral("Yes") : QStringLiteral("No")); });
        } else if (s.kind == Kind::Gallery) {
            row.label = new QLabel(label, m_designBody);
            row.label->setToolTip(tip);
            QFont f = row.label->font();
            f.setBold(true);
            row.label->setFont(f);
            form->addWidget(row.label, at++, 0, 1, 3);
            row.gallery = new QWidget(m_designBody);
            auto* grid = new QGridLayout(row.gallery);
            grid->setContentsMargins(0, 0, 0, 4);
            grid->setSpacing(3);
            constexpr int kAcross = 4;
            for (size_t i = 0; i < s.choices.size(); ++i) {
                const QString value = q(s.choices[i]);
                auto* b = new QToolButton(row.gallery);
                b->setObjectName(QStringLiteral("option_%1_%2").arg(option, value));
                b->setCheckable(true);
                b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
                b->setIconSize(QSize(38, 38));
                if (s.pictures && i < s.pictures->size()) b->setIcon(galleryPictureIcon((*s.pictures)[i], 38, devicePixelRatioF()));
                QFont small = b->font();
                small.setPointSizeF(small.pointSizeF() * 0.8);
                b->setFont(small);
                const QString word = qtr((i < s.names.size() ? s.names[i] : s.choices[i]).c_str());
                b->setText(b->fontMetrics().elidedText(word, Qt::ElideRight, 56));
                b->setToolTip(word);
                b->setFixedSize(60, 60);
                b->setFocusPolicy(Qt::NoFocus);
                b->setStyleSheet(QString::fromLatin1(galleryButtonStyle()));
                grid->addWidget(b, int(i) / kAcross, int(i) % kAcross);
                connect(b, &QToolButton::clicked, this, [this, option, value] {
                    setOption(option, value);
                    fillDesign();  // a picture not taken stays unpressed
                });
                row.pictures[value] = b;
            }
            grid->setColumnStretch(kAcross, 1);
            form->addWidget(row.gallery, at, 0, 1, 3);
        } else
            continue;
        m_options[s.option] = row;
        ++at;
    }
    for (QWidget* w : m_designBody->findChildren<QWidget*>()) w->show();  // made under a page already on screen
}

void TraceryPanel::fillDesign()
{
    if (!m_spec || m_designFor != m_current) return;
    const bool was = m_filling;
    m_filling = true;
    const std::vector<dn::OptionState> opts = tr::designOptions(*m_spec);
    for (auto& [name, r] : m_options) {
        const auto o = std::find_if(opts.begin(), opts.end(), [&](const dn::OptionState& x) { return x.name == name; });
        const bool shown = o != opts.end();  // only what applies to this frame and this pattern: nothing that changes nothing
        for (QWidget* w : {static_cast<QWidget*>(r.label), static_cast<QWidget*>(r.slider), static_cast<QWidget*>(r.spin), static_cast<QWidget*>(r.choice),
                           static_cast<QWidget*>(r.toggle), r.gallery})
            if (w) w->setVisible(shown);
        if (!shown) continue;
        const QString v = q(o->value);
        if (r.slider) {
            bool ok = false;
            double value = v.toDouble(&ok);
            if (!ok) value = r.spin->minimum();  // "Square": the left end
            r.slider->setValue(int(std::lround(r.whole ? value : (value - r.lo) / std::max(r.hi - r.lo, 1e-300) * 1000)));
            r.spin->setValue(value);
        } else if (r.choice) {
            r.choice->setCurrentIndex(std::max(0, r.choice->findData(v)));
        } else if (r.gallery) {
            for (auto& [value, b] : r.pictures) b->setChecked(value == v);
        } else if (r.toggle) {
            r.toggle->setChecked(v == QLatin1String("Yes"));
        }
    }
    m_filling = was;
}

QStringList TraceryPanel::optionsShown() const
{
    QStringList out;
    if (m_spec)
        for (const dn::OptionState& o : tr::designOptions(*m_spec)) out << q(o.name);
    return out;
}

QString TraceryPanel::optionValue(const QString& option) const
{
    if (m_spec)
        for (const dn::OptionState& o : tr::designOptions(*m_spec))
            if (q(o.name) == option) return q(o.value);
    return {};
}

QSlider* TraceryPanel::optionSlider(const QString& option) const
{
    const auto it = m_options.find(option.toStdString());
    return it == m_options.end() ? nullptr : it->second.slider;
}

QToolButton* TraceryPanel::optionPicture(const QString& option, const QString& choice) const
{
    const auto it = m_options.find(option.toStdString());
    if (it == m_options.end()) return nullptr;
    const auto p = it->second.pictures.find(choice);
    return p == it->second.pictures.end() ? nullptr : p->second;
}

bool TraceryPanel::setOption(const QString& option, const QString& value)
{
    if (m_live) endLive(false);
    const tr::Entry* e = entry();
    if (!e || e->kind != "design" || !m_spec) return false;
    if (m_hooks.busy && m_hooks.busy()) {
        updateBusy();
        refresh();
        return false;
    }
    tr::MotifSpec next = *m_spec;
    std::string why;
    if (!tr::setDesignOption(next, option.toStdString(), value.toStdString(), why)) {
        showNotice(qtr("Not taken: %1", q(why)));
        refresh();
        return false;
    }
    if (tr::motifText(next) == tr::motifText(*m_spec)) {  // the same value: taken, nothing to do
        showNotice(QString());
        return true;
    }
    const std::string name = e->name;
    if (!tr::changeDesign(m_doc, name, next, "Tracery " + option.toStdString(), why)) {
        showNotice(qtr("Not taken: %1", q(why)));
        refresh();
        return false;
    }
    m_noticeText.clear();
    refresh();
    if (m_hooks.redraw) m_hooks.redraw();
    return true;
}

bool TraceryPanel::setOptionLive(const QString& option, double value)
{
    if (!m_live) beginLive();
    if (!m_live) return false;
    const tr::Entry* e = entry();
    const auto spec = tr::specOf(*m_live);
    if (!e || e->kind != "design" || !spec) return false;
    tr::MotifSpec next = *spec;
    std::string why;
    if (!tr::setDesignOption(next, option.toStdString(), QString::number(value, 'g', 10).toStdString(), why)) return false;  // out of what it takes: it stays where it was
    if (tr::motifText(next) == tr::motifText(*spec)) return true;
    tr::Graph g = *m_live;
    if (tr::structureKey(next) == tr::structureKey(*spec)) {  // the same steps: its values, and the curves swapped
        for (const auto& [root, v] : tr::specRoots(next))
            if (!tr::setRoot(g, root, tr::shortNumber(v), &why)) return false;
        return liveStep(std::move(g), nullptr);
    }
    const std::string name = e->name;  // other steps (how often the gaps are filled): written anew
    return liveStep(std::move(g), [this, name, next](std::string& w) { return tr::changeDesign(m_doc, name, next, "Tracery value", w); });
}

// ---- the list's small pictures

QIcon TraceryPanel::thumb(const tr::Entry& e)
{
    const auto g = e.graph.empty() ? std::nullopt : tr::loadGraph(m_doc, e.graph);
    const std::string from = e.kind + "|" + (g ? tr::toText(*g) : std::string());
    if (const auto it = m_thumbs.find(e.name); it != m_thumbs.end() && it->second.first == from) return it->second.second;
    dn::PanelSpec::Row::Picture pic;
    if (g) pic = tr::thumbnail(*g);
    if (e.kind == "pattern" && !pic.lines.empty()) {  // a pattern: its cell four times
        ON_BoundingBox box;
        for (const auto& l : pic.lines)
            for (const auto& p : l) box.Set(ON_3dPoint(p), true);
        const double dx = box.m_max.x - box.m_min.x, dy = box.m_max.y - box.m_min.y;
        const auto one = pic.lines;
        for (int k = 1; k < 4; ++k)
            for (auto l : one) {
                for (auto& p : l) p.x += (k % 2) * dx, p.y += (k / 2) * dy;
                pic.lines.push_back(std::move(l));
            }
    }
    const QIcon icon = galleryPictureIcon(pic, 28, devicePixelRatioF());
    m_thumbs[e.name] = {from, icon};
    return icon;
}

// ---- a tracery deleted

QStringList TraceryPanel::askDelete(const QString& name)
{
    QStringList with;
    const std::string n = name.toStdString();
    m_entries = tr::entries(m_doc);
    if (std::none_of(m_entries.begin(), m_entries.end(), [&](const tr::Entry& e) { return e.name == n; })) return with;
    if (m_hooks.busy && m_hooks.busy()) return updateBusy(), with;
    if (m_live) endLive(false);
    if (n != m_current) choose(name);
    for (const std::string& w : tr::madeFrom(m_doc, n)) with << q(w);
    m_deleting = n;
    m_deleteText->setText(with.isEmpty() ? qtr("Delete %1 from the model?", name) : qtr("Delete %1 from the model? Made from it, and deleted with it: %2.", name, with.join(QStringLiteral(", "))));
    m_deleteBox->setVisible(true);
    m_delete->setEnabled(false);
    bringIntoView(m_deleteBox);
    return with;
}

bool TraceryPanel::answerDelete(bool yes)
{
    if (m_deleting.empty()) return false;
    const std::string n = m_deleting;
    m_deleting.clear();
    m_deleteBox->setVisible(false);
    bool done = false;
    if (yes) {
        if (m_hooks.busy && m_hooks.busy()) updateBusy();
        else {
            done = tr::deleteEntry(m_doc, n, "Tracery delete " + n);
            if (done && m_hooks.say) m_hooks.say(qtr("Tracery: %1 deleted.", q(n)));
        }
    }
    if (done) m_thumbs.erase(n);
    refresh();
    if (m_hooks.redraw) m_hooks.redraw();
    return done;
}
