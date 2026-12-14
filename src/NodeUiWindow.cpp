// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72A: a node graph's own window (NodeUiWindow.h, core/NodeUi.h).
#include "FloatAboveMain.h"
#include "NodeUiWindow.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QElapsedTimer>
#include <QPointer>
#include <thread>
#include <algorithm>
#include <cmath>
#include <functional>

#include "Language.h"
#include "core/Assets.h"
#include "core/SceneExport.h"
#include "core/Interrupt.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Limits.h"
#include "core/nodes/Subnet.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/Player.h"

namespace ui = dn::nodeui;
using dn::nodes::NodeId;

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }

// A small chart: numbers as bars or a line, with the lowest and highest written at the side.
class ChartView : public QWidget {
public:
    ChartView(bool line, int height, QWidget* parent) : QWidget(parent), m_line(line)
    {
        setMinimumHeight(height);
        setMinimumWidth(160);
    }
    void setNumbers(std::vector<double> v)
    {
        m_v = std::move(v);
        update();
    }
    const std::vector<double>& numbers() const { return m_v; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(4, 4, -4, -16);
        p.fillRect(rect(), palette().base());
        p.setPen(palette().mid().color());
        p.drawRect(r);
        if (m_v.empty()) {
            p.setPen(palette().placeholderText().color());
            p.drawText(rect(), Qt::AlignCenter, qtr("No numbers"));
            return;
        }
        const auto [mn, mx] = std::minmax_element(m_v.begin(), m_v.end());
        const double lo = std::min(0.0, *mn), hi = std::max(*mx, lo + 1e-12);
        auto yOf = [&](double v) { return r.bottom() - (v - lo) / (hi - lo) * r.height(); };
        const QColor ink = palette().highlight().color();
        const double w = r.width() / double(m_v.size());
        if (m_line) {
            QPainterPath path;
            for (size_t i = 0; i < m_v.size(); ++i) {
                const QPointF pt(r.left() + (double(i) + 0.5) * w, yOf(m_v[i]));
                if (i == 0) path.moveTo(pt);
                else path.lineTo(pt);
            }
            p.setPen(QPen(ink, 2));
            p.drawPath(path);
        } else {
            for (size_t i = 0; i < m_v.size(); ++i) {
                const double y0 = yOf(std::max(0.0, lo)), y1 = yOf(m_v[i]);
                p.fillRect(QRectF(r.left() + double(i) * w + w * 0.12, std::min(y0, y1), w * 0.76, std::abs(y1 - y0)), ink);
            }
        }
        p.setPen(palette().text().color());
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 0.85);
        p.setFont(f);
        p.drawText(QRectF(4, height() - 15, width() - 8, 14), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("%1 … %2  (%3)").arg(*mn, 0, 'g', 5).arg(*mx, 0, 'g', 5).arg(m_v.size()));
    }

private:
    bool m_line = false;
    std::vector<double> m_v;
};

// A folding group: a title button and the box under it.
class FoldGroup : public QWidget {
public:
    FoldGroup(const QString& title, bool collapsed, QWidget* parent) : QWidget(parent)
    {
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(2);
        m_button = new QToolButton(this);
        m_button->setObjectName(QStringLiteral("uiGroupTitle"));
        m_button->setText(title);
        m_button->setCheckable(true);
        m_button->setChecked(!collapsed);
        m_button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        m_button->setArrowType(collapsed ? Qt::RightArrow : Qt::DownArrow);
        m_button->setAutoRaise(true);
        QFont f = m_button->font();
        f.setBold(true);
        m_button->setFont(f);
        v->addWidget(m_button);
        m_box = new QWidget(this);
        m_box->setObjectName(QStringLiteral("uiGroupBox"));
        m_inner = new QVBoxLayout(m_box);
        m_inner->setContentsMargins(14, 0, 0, 4);
        v->addWidget(m_box);
        m_box->setVisible(!collapsed);
        QObject::connect(m_button, &QToolButton::toggled, this, [this](bool open) { setOpen(open); });
    }
    QVBoxLayout* inner() const { return m_inner; }
    void setOpen(bool open)
    {
        m_button->setChecked(open);
        m_button->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        m_box->setVisible(open);
    }
    bool open() const { return m_button->isChecked(); }

private:
    QToolButton* m_button = nullptr;
    QWidget* m_box = nullptr;
    QVBoxLayout* m_inner = nullptr;
};

QString typeWord(const std::string& type)
{
    static const std::map<std::string, const char*> words = {
        {"column", QT_TRANSLATE_NOOP("DNURBS", "Column")},     {"columns", QT_TRANSLATE_NOOP("DNURBS", "Columns")},
        {"tabs", QT_TRANSLATE_NOOP("DNURBS", "Tabs")},         {"tab", QT_TRANSLATE_NOOP("DNURBS", "Tab")},
        {"group", QT_TRANSLATE_NOOP("DNURBS", "Group")},       {"slider", QT_TRANSLATE_NOOP("DNURBS", "Slider")},
        {"number", QT_TRANSLATE_NOOP("DNURBS", "Number box")}, {"dropdown", QT_TRANSLATE_NOOP("DNURBS", "Drop-down")},
        {"toggle", QT_TRANSLATE_NOOP("DNURBS", "Toggle")},     {"colour", QT_TRANSLATE_NOOP("DNURBS", "Colour")},
        {"file", QT_TRANSLATE_NOOP("DNURBS", "File")},         {"pick", QT_TRANSLATE_NOOP("DNURBS", "Pick in model")},
        {"button", QT_TRANSLATE_NOOP("DNURBS", "Button")},     {"value", QT_TRANSLATE_NOOP("DNURBS", "Number shown")},
        {"text", QT_TRANSLATE_NOOP("DNURBS", "Text shown")},   {"table", QT_TRANSLATE_NOOP("DNURBS", "Table")},
        {"chart", QT_TRANSLATE_NOOP("DNURBS", "Chart")},       {"view3d", QT_TRANSLATE_NOOP("DNURBS", "3-D view")}};
    const auto it = words.find(type);
    return it == words.end() ? q(type) : qtr(it->second);
}

// A label as shown: the core's English words for its own labels translated; the user's own labels as they are.
QString shownLabel(const dn::nodes::Graph& g, const ui::Item& it)
{
    const std::string l = ui::labelOf(g, it);
    return it.label.empty() ? qtr(q(l)) : q(l);
}

}  // namespace

NodeUiWindow::NodeUiWindow(const dn::nodes::Graph& graph, Hooks hooks, QWidget* parent)
    : QWidget(parent, kFloatAboveMain), m_graph(std::make_unique<dn::nodes::Graph>(graph)), m_hooks(std::move(hooks))
{
    floatAboveMain(this);  // stays above the main window (FloatAboveMain.h)
    setObjectName(QStringLiteral("nodeUiWindow"));
    setAttribute(Qt::WA_DeleteOnClose, false);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(8, 8, 8, 6);
    auto* top = new QHBoxLayout;
    m_editButton = new QPushButton(qtr("Edit Layout"), this);
    m_editButton->setObjectName(QStringLiteral("uiEditLayout"));
    m_editButton->setCheckable(true);
    m_editButton->setToolTip(qtr("Add, remove and move the window's controls and results"));
    top->addStretch(1);
    top->addWidget(m_editButton);
    outer->addLayout(top);
    auto* split = new QSplitter(Qt::Horizontal, this);
    m_scroll = new QScrollArea(split);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    split->addWidget(m_scroll);

    // ---- the layout editor (hidden until Edit Layout)
    m_editor = new QWidget(split);
    m_editor->setObjectName(QStringLiteral("uiLayoutEditor"));
    auto* ev = new QVBoxLayout(m_editor);
    ev->setContentsMargins(6, 0, 0, 0);
    m_tree = new QTreeWidget(m_editor);
    m_tree->setObjectName(QStringLiteral("uiLayoutTree"));
    m_tree->setHeaderLabels({qtr("Item"), qtr("Label")});
    m_tree->header()->setStretchLastSection(true);
    ev->addWidget(m_tree, 1);
    auto* addRow = new QHBoxLayout;
    auto addMenuButton = [&](const QString& text, const char* name, std::function<void(QMenu*)> fill) {
        auto* b = new QPushButton(text, m_editor);
        b->setObjectName(QLatin1String(name));
        auto* m = new QMenu(b);
        QObject::connect(m, &QMenu::aboutToShow, b, [m, fill] {
            m->clear();
            fill(m);
        });
        b->setMenu(m);
        addRow->addWidget(b);
    };
    addMenuButton(qtr("Add Input"), "uiAddInput", [this](QMenu* m) {
        for (const ui::Item& it : ui::bindableInputs(*m_graph)) {
            const QString text = QStringLiteral("%1 (%2)").arg(shownLabel(*m_graph, it), typeWord(it.type));
            m->addAction(text, this, [this, it] { editorAdd(it); });
        }
        if (m->isEmpty()) m->addAction(qtr("The graph has no inputs to add"))->setEnabled(false);
    });
    addMenuButton(qtr("Add Result"), "uiAddResult", [this](QMenu* m) {
        for (const ui::Item& it : ui::bindableOutputs(*m_graph)) {
            std::vector<std::string> kinds = {it.type};
            if (it.type == "value" || it.type == "chart") kinds = {"value", "chart", "table"};
            if (it.type == "text" || it.type == "table") kinds = {"text", "table"};
            for (const std::string& k : kinds) {
                ui::Item x = it;
                x.type = k;
                m->addAction(QStringLiteral("%1 (%2)").arg(shownLabel(*m_graph, x), typeWord(k)), this, [this, x] { editorAdd(x); });
            }
        }
        ui::Item bake;
        bake.type = "button";
        bake.action = "bake";
        m->addSeparator();
        m->addAction(qtr("Add to model (button)"), this, [this, bake] { editorAdd(bake); });
    });
    addMenuButton(qtr("Add Container"), "uiAddContainer", [this](QMenu* m) {
        for (const char* t : {"column", "columns", "tabs", "tab", "group"}) {
            ui::Item x;
            x.type = t;
            if (x.type == "tab" || x.type == "group") x.label = qtr(x.type == "tab" ? "Tab" : "Group").toStdString();
            m->addAction(typeWord(t), this, [this, x] { editorAdd(x); });
        }
    });
    ev->addLayout(addRow);
    auto* moveRow = new QHBoxLayout;
    auto addButton = [&](const QString& text, const char* name, std::function<void()> f) {
        auto* b = new QPushButton(text, m_editor);
        b->setObjectName(QLatin1String(name));
        QObject::connect(b, &QPushButton::clicked, this, f);
        moveRow->addWidget(b);
    };
    addButton(qtr("Remove"), "uiRemove", [this] { editorRemove(); });
    addButton(qtr("Up"), "uiUp", [this] { editorMove(-1); });
    addButton(qtr("Down"), "uiDown", [this] { editorMove(1); });
    addButton(qtr("Auto Layout"), "uiAuto", [this] { autoLayout(); });
    ev->addLayout(moveRow);
    m_label = new QLineEdit(m_editor);
    m_label->setObjectName(QStringLiteral("uiItemLabel"));
    m_label->setPlaceholderText(qtr("Label (empty: the node's name)"));
    ev->addWidget(m_label);
    m_fields = new QPlainTextEdit(m_editor);
    m_fields->setObjectName(QStringLiteral("uiItemFields"));
    m_fields->setToolTip(qtr("The item's other fields as JSON: min, max, step, decimals, collapsed, action, filter, save, style, height, node, port"));
    m_fields->setFixedHeight(90);
    ev->addWidget(m_fields);
    auto* apply = new QPushButton(qtr("Apply"), m_editor);
    apply->setObjectName(QStringLiteral("uiApply"));
    ev->addWidget(apply);
    QObject::connect(apply, &QPushButton::clicked, this, [this] { editorApplyFields(); });
    QObject::connect(m_label, &QLineEdit::returnPressed, this, [this] { editorApplyFields(); });
    QObject::connect(m_tree, &QTreeWidget::currentItemChanged, this, [this] {
        const ui::Item* it = ui::find(m_layout, selectedId().toStdString());
        m_label->setText(it ? q(it->label) : QString());
        if (it) {
            dn::json::Value o = ui::toJson(*it);
            o.fields.erase(std::remove_if(o.fields.begin(), o.fields.end(),
                                          [](const auto& f) { return f.first == "items" || f.first == "id" || f.first == "label" || f.first == "type"; }),
                           o.fields.end());
            m_fields->setPlainText(q(dn::json::write(o)));
        } else
            m_fields->clear();
    });
    split->addWidget(m_editor);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    m_editor->hide();
    outer->addWidget(split, 1);
    QObject::connect(m_editButton, &QPushButton::toggled, this, [this](bool on) { setEditing(on); });

    auto* bottom = new QHBoxLayout;
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("uiStatus"));
    m_status->setWordWrap(true);
    bottom->addWidget(m_status, 1);
    // Card 77J: stops a long computation (the nodes done are kept).
    m_stopButton = new QPushButton(qtr("Stop"), this);
    m_stopButton->setObjectName(QStringLiteral("uiStop"));
    m_stopButton->setEnabled(false);
    m_stopButton->setToolTip(qtr("Stop computing (the nodes already done keep their results)"));
    QObject::connect(m_stopButton, &QPushButton::clicked, this, [this] { stop(); });
    bottom->addWidget(m_stopButton);
    m_runButton = new QPushButton(this);
    m_runButton->setObjectName(QStringLiteral("uiRunTool"));
    m_runButton->hide();
    QObject::connect(m_runButton, &QPushButton::clicked, this, [this] {
        ui::Item bake;
        bake.type = "button";
        bake.action = "bake";
        runButton(bake);
    });
    bottom->addWidget(m_runButton);
    outer->addLayout(bottom);

    std::string why;
    if (auto l = ui::layoutOf(*m_graph, &why)) {
        m_layout = *l;
        m_stored = true;
    } else {
        m_layout = ui::autoLayout(*m_graph);
        if (!why.empty()) status(qtr("The graph's window could not be read (%1); an automatic one is shown.").arg(q(why)));
    }
    setWindowTitle(m_layout.title.empty() ? qtr("Node Graph Window") : q(m_layout.title));
    resize(m_layout.width > 0 ? m_layout.width : 720, m_layout.height > 0 ? m_layout.height : 480);
    compute();
    build();
}

NodeUiWindow::~NodeUiWindow()
{
    if (m_cancel) *m_cancel = true;  // card 77J: a pass running stops (compute() is waiting on it further up the stack)
}

void NodeUiWindow::stop()
{
    if (m_cancel && m_computing) *m_cancel = true;
}

void NodeUiWindow::setTool(const dn::nodetools::NodeTool& tool)
{
    m_tool = tool;
    if (m_layout.title.empty() || m_layout.title == "Node graph") m_layout.title = tool.name.empty() ? tool.command : tool.name;
    setWindowTitle(q(m_layout.title));
    build();
}

void NodeUiWindow::setLayout(const ui::Layout& l)
{
    m_layout = l;
    ui::normalise(m_layout);
    storeLayout();
    build();
}

void NodeUiWindow::autoLayout()
{
    ui::Layout l = ui::autoLayout(*m_graph, m_layout.title);
    l.width = m_layout.width;
    l.height = m_layout.height;
    setLayout(l);
}

void NodeUiWindow::storeLayout()
{
    ui::setLayout(*m_graph, &m_layout);
    m_stored = true;
    if (m_hooks.layoutEdited) m_hooks.layoutEdited(dn::nodes::writeGraph(*m_graph));
}

void NodeUiWindow::status(const QString& s)
{
    if (m_status) m_status->setText(s);
}

void NodeUiWindow::compute()
{
    // Card 77J: a pass already running (a control changed while it computes): it stops and the loop below computes again.
    if (m_computing) {
        m_again = true;
        if (m_cancel) *m_cancel = true;
        return;
    }
    QElapsedTimer t;
    t.start();
    QPointer<NodeUiWindow> self(this);
    m_computing = true;
    if (m_stopButton) m_stopButton->setEnabled(true);
    bool stopped = false;
    do {
        m_again = false;
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        m_cancel = cancel;
        const dn::Document* model = m_hooks.model ? m_hooks.model() : nullptr;
        if (model) m_graph->modelChanged(*model);
        dn::nodes::prepareInnerKinds(*m_graph);  // kinds the subnets' insides need, made on this thread
        auto work = std::make_shared<dn::nodes::Graph>(*m_graph);
        // A document of its own for the thread (units and tolerance); nodes that need the model run here (runOnMain).
        auto workDoc = std::make_shared<dn::Document>();
        if (model) {
            workDoc->setUnits(model->units());
            workDoc->setAbsoluteTolerance(model->absoluteTolerance());
        }
        auto done = std::make_shared<std::atomic<bool>>(false);
        std::thread th([work, workDoc, cancel, done, model] {
            dn::nodes::EvalContext ec;
            ec.model = model ? workDoc.get() : nullptr;
            ec.cancel = cancel.get();
            ec.progress = [cancel](const std::string&, double) { return !cancel->load(); };
            ec.runOnMain = [cancel, model](const dn::nodes::NodeKind& k, dn::nodes::RunArgs& a, std::string& error) {
                bool ok = false;
                if (cancel->load()) return error = qtr("Stopped.").toStdString(), false;
                QMetaObject::invokeMethod(
                    qApp,
                    [&] {
                        if (cancel->load()) {
                            error = qtr("Stopped.").toStdString();
                            return;
                        }
                        dn::nodes::EvalContext here = a.ctx;
                        here.model = model;
                        dn::InterruptScope scope(a.ctx.deadline, cancel.get(), dn::nodes::runLimits().memoryMB);
                        dn::nodes::RunArgs b{a.node, a.in, a.out, a.warnings, here, a.item, a.items, a.inTrees, a.outTrees, a.inner};
                        ok = k.run(b, error);
                    },
                    Qt::BlockingQueuedConnection);
                return ok;
            };
            dn::nodes::Evaluator ev(*work);
            while (!cancel->load() && ev.step(ec)) {
            }
            *done = true;
        });
        // The window stays responsive (it redraws; Stop and the controls work) while the thread computes.
        while (!done->load()) QCoreApplication::processEvents(QEventLoop::AllEvents, 15);
        th.join();
        if (!self) return;  // closed meanwhile
        stopped = cancel->load() && !m_again;
        if (m_again) continue;  // a control changed: computed again from the changed graph
        // The results (the nodes done; a stopped pass leaves the others dirty).
        for (const dn::nodes::Node& n : work->nodes())
            if (const dn::nodes::NodeState* from = work->state(n.id); from && !from->dirty)
                if (dn::nodes::NodeState* to = m_graph->state(n.id)) *to = *from;
    } while (m_again);
    m_cancel.reset();
    m_computing = false;
    m_lastStopped = stopped;
    if (m_stopButton) m_stopButton->setEnabled(false);
    ++m_computes;
    std::vector<std::string> errors;
    for (const dn::nodes::Node& n : m_graph->nodes())
        if (const auto* st = m_graph->state(n.id); st && !st->error.empty())
            errors.push_back(dn::nodes::playerName(*m_graph, n) + ": " + st->error);
    if (stopped) status(qtr("Stopped after %1 ms: the nodes not done yet keep their last results.").arg(t.elapsed()));
    else if (errors.empty()) status(qtr("Computed in %1 ms.").arg(t.elapsed()));
    else status(qtr("Computed; %1 node(s) failed: %2").arg(errors.size()).arg(q(errors.front())));
    refreshOutputs();
}

// ---------------------------------------------------------------- building

void NodeUiWindow::build()
{
    m_widgets.clear();
    m_viewImages.clear();
    m_filling = true;
    auto* body = new QWidget;
    body->setObjectName(QStringLiteral("uiBody"));
    auto* v = new QVBoxLayout(body);
    v->setContentsMargins(4, 4, 4, 4);
    for (const ui::Item& c : m_layout.root.items) v->addWidget(buildItem(c, body));
    v->addStretch(1);
    QWidget* old = m_scroll->takeWidget();
    m_scroll->setWidget(body);
    if (old) old->deleteLater();
    m_body = body;
    m_widgets[m_layout.root.id] = body;
    // A tool's panel: a Run button unless the layout has an "Add to model" of its own.
    bool hasBake = false;
    std::function<void(const ui::Item&)> walk = [&](const ui::Item& it) {
        if (it.type == "button" && it.action == "bake") hasBake = true;
        for (const ui::Item& c : it.items) walk(c);
    };
    walk(m_layout.root);
    m_runButton->setText(m_tool ? qtr("Run %1").arg(q(m_tool->command)) : QString());
    m_runButton->setVisible(m_tool && !hasBake);
    m_filling = false;
    refreshOutputs();
    fillTree();
}

QWidget* NodeUiWindow::buildItem(const ui::Item& it, QWidget* parent)
{
    const QString id = q(it.id);
    const QString label = shownLabel(*m_graph, it);
    QWidget* w = nullptr;
    if (it.type == "column" || it.type == "tab") {
        w = new QWidget(parent);
        auto* v = new QVBoxLayout(w);
        v->setContentsMargins(0, 0, 0, 0);
        for (const ui::Item& c : it.items) v->addWidget(buildItem(c, w));
        v->addStretch(1);
    } else if (it.type == "columns") {
        w = new QWidget(parent);
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(14);
        for (const ui::Item& c : it.items) h->addWidget(buildItem(c, w), 1, Qt::AlignTop);
    } else if (it.type == "tabs") {
        auto* t = new QTabWidget(parent);
        for (const ui::Item& c : it.items) t->addTab(buildItem(c, t), shownLabel(*m_graph, c).isEmpty() ? typeWord("tab") : shownLabel(*m_graph, c));
        w = t;
    } else if (it.type == "group") {
        auto* g = new FoldGroup(it.label.empty() ? typeWord("group") : label, it.collapsed, parent);
        for (const ui::Item& c : it.items) g->inner()->addWidget(buildItem(c, g));
        w = g;
    } else if (ui::isControl(it.type)) {
        w = new QWidget(parent);
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(0, 1, 0, 1);
        if (it.type != "button" && it.type != "toggle") {
            auto* l = new QLabel(label, w);
            l->setMinimumWidth(90);
            h->addWidget(l);
        }
        const ui::Item item = it;  // kept by the lambdas
        if (it.type == "slider") {
            auto* s = new QSlider(Qt::Horizontal, w);
            s->setObjectName(QStringLiteral("uiSlider"));
            s->setRange(0, 1000);
            auto* box = new QDoubleSpinBox(w);
            box->setObjectName(QStringLiteral("uiValue"));
            box->setKeyboardTracking(false);
            const auto [lo, hi] = ui::rangeOf(*m_graph, it);
            box->setRange(lo, hi);
            box->setDecimals(it.decimals >= 0 ? it.decimals : 3);
            if (!std::isnan(it.step) && it.step > 0) box->setSingleStep(it.step);
            h->addWidget(s, 1);
            h->addWidget(box);
            QObject::connect(s, &QSlider::valueChanged, this, [this, item, s, box](int k) {
                if (m_filling) return;
                const auto [a, b] = ui::rangeOf(*m_graph, item);
                const double v = a + (b - a) * k / 1000.0;
                changed(item, QString::number(v, 'g', 12));
                (void)s;
                (void)box;
            });
            QObject::connect(box, &QDoubleSpinBox::valueChanged, this, [this, item](double v) {
                if (!m_filling) changed(item, QString::number(v, 'g', 12));
            });
        } else if (it.type == "number") {
            auto* box = new QDoubleSpinBox(w);
            box->setObjectName(QStringLiteral("uiValue"));
            box->setKeyboardTracking(false);
            const double lo = std::isnan(it.min) ? -1e12 : it.min, hi = std::isnan(it.max) ? 1e12 : it.max;
            box->setRange(lo, hi);
            const dn::nodes::Node* n = m_graph->node(it.node);
            const bool whole = n && (n->kind == "integer" || n->prop("number.type") == "integer");
            box->setDecimals(it.decimals >= 0 ? it.decimals : (whole ? 0 : 3));
            if (!std::isnan(it.step) && it.step > 0) box->setSingleStep(it.step);
            h->addWidget(box, 1);
            QObject::connect(box, &QDoubleSpinBox::valueChanged, this, [this, item](double v) {
                if (!m_filling) changed(item, QString::number(v, 'g', 12));
            });
        } else if (it.type == "dropdown") {
            auto* c = new QComboBox(w);
            c->setObjectName(QStringLiteral("uiChoice"));
            for (const std::string& s : ui::choicesOf(*m_graph, it)) c->addItem(q(s));
            h->addWidget(c, 1);
            QObject::connect(c, &QComboBox::currentTextChanged, this, [this, item](const QString& t) {
                if (!m_filling) changed(item, t);
            });
        } else if (it.type == "toggle") {
            auto* c = new QCheckBox(label, w);
            c->setObjectName(QStringLiteral("uiToggle"));
            h->addWidget(c, 1);
            QObject::connect(c, &QCheckBox::toggled, this, [this, item](bool on) {
                if (!m_filling) changed(item, on ? QStringLiteral("Yes") : QStringLiteral("No"));
            });
        } else if (it.type == "colour") {
            auto* b = new QPushButton(w);
            b->setObjectName(QStringLiteral("uiColour"));
            b->setFixedWidth(90);
            h->addWidget(b);
            h->addStretch(1);
            QObject::connect(b, &QPushButton::clicked, this, [this, item, b] {
                const QColor now(b->text());
                const QColor c = m_hooks.chooseColour ? m_hooks.chooseColour(now) : QColorDialog::getColor(now, this, qtr("Colour"));
                if (c.isValid()) changed(item, c.name());
            });
        } else if (it.type == "file") {
            auto* e = new QLineEdit(w);
            e->setObjectName(QStringLiteral("uiFile"));
            auto* b = new QPushButton(QStringLiteral("…"), w);
            b->setObjectName(QStringLiteral("uiBrowse"));
            b->setFixedWidth(32);
            h->addWidget(e, 1);
            h->addWidget(b);
            QObject::connect(e, &QLineEdit::editingFinished, this, [this, item, e] {
                if (!m_filling) changed(item, e->text());
            });
            QObject::connect(b, &QPushButton::clicked, this, [this, item, e] {
                const QString filter = item.filter.empty() ? qtr("All files (*)") : q(item.filter);
                QString path;
                if (m_hooks.chooseFile) path = m_hooks.chooseFile(filter, item.save, e->text());
                else if (item.save) path = QFileDialog::getSaveFileName(this, qtr("File"), e->text(), filter);
                else path = QFileDialog::getOpenFileName(this, qtr("File"), e->text(), filter);
                if (!path.isEmpty()) changed(item, path);
            });
        } else if (it.type == "pick") {
            auto* shown = new QLabel(w);
            shown->setObjectName(QStringLiteral("uiPicked"));
            auto* b = new QPushButton(qtr("Use Selected"), w);
            b->setObjectName(QStringLiteral("uiUseSelected"));
            b->setToolTip(qtr("The objects selected in the model become this input"));
            h->addWidget(shown, 1);
            h->addWidget(b);
            const QString sid = id;
            QObject::connect(b, &QPushButton::clicked, this, [this, sid] {
                QString why;
                if (!useSelected(sid, &why)) status(why);
            });
        } else if (it.type == "button") {
            auto* b = new QPushButton(label, w);
            b->setObjectName(QStringLiteral("uiButton"));
            if (it.action == "bake") b->setDefault(true);
            h->addWidget(b, 1);
            if (it.action.empty() || it.action == "press") {
                QObject::connect(b, &QPushButton::pressed, this, [this, item] {
                    ui::press(*m_graph, item, true);
                    compute();
                });
                QObject::connect(b, &QPushButton::released, this, [this, item] {
                    ui::press(*m_graph, item, false);
                    compute();
                });
            } else
                QObject::connect(b, &QPushButton::clicked, this, [this, item] { runButton(item); });
        }
    } else if (ui::isOutput(it.type)) {
        w = new QWidget(parent);
        auto* v = new QVBoxLayout(w);
        v->setContentsMargins(0, 2, 0, 2);
        v->setSpacing(2);
        if (it.type == "value" || it.type == "text") {
            auto* h = new QHBoxLayout;
            auto* l = new QLabel(label, w);
            l->setMinimumWidth(90);
            auto* shown = new QLabel(w);
            shown->setObjectName(QStringLiteral("uiShown"));
            shown->setTextInteractionFlags(Qt::TextSelectableByMouse);
            shown->setWordWrap(it.type == "text");
            QFont f = shown->font();
            f.setBold(true);
            if (it.type == "value") f.setPointSizeF(f.pointSizeF() * 1.25);
            shown->setFont(f);
            h->addWidget(l);
            h->addWidget(shown, 1);
            v->addLayout(h);
        } else {
            auto* l = new QLabel(label, w);
            v->addWidget(l);
            if (it.type == "table") {
                auto* t = new QTableWidget(w);
                t->setObjectName(QStringLiteral("uiTable"));
                t->setColumnCount(3);
                t->setHorizontalHeaderLabels({qtr("Branch"), QStringLiteral("#"), qtr("Value")});
                t->verticalHeader()->hide();
                t->horizontalHeader()->setStretchLastSection(true);
                t->setEditTriggers(QAbstractItemView::NoEditTriggers);
                t->setMinimumHeight(it.height > 0 ? it.height : 150);
                v->addWidget(t);
            } else if (it.type == "chart") {
                auto* c = new ChartView(it.style == "line", it.height > 0 ? it.height : 120, w);
                c->setObjectName(QStringLiteral("uiChart"));
                v->addWidget(c);
            } else if (it.type == "view3d") {
                auto* pic = new QLabel(w);
                pic->setObjectName(QStringLiteral("uiView"));
                const int s = it.height > 0 ? it.height : 240;
                pic->setFixedSize(s, s);
                pic->setAlignment(Qt::AlignCenter);
                pic->setStyleSheet(QStringLiteral("QLabel#uiView { background: palette(base); border: 1px solid palette(mid); }"));
                v->addWidget(pic);
            }
        }
    } else {
        w = new QLabel(qtr("Unknown item type %1").arg(q(it.type)), parent);
    }
    w->setObjectName(w->objectName().isEmpty() ? QStringLiteral("ui_") + id : w->objectName());
    w->setProperty("uiId", id);
    m_widgets[it.id] = w;
    return w;
}

// ---------------------------------------------------------------- values

void NodeUiWindow::refreshControls()
{
    m_filling = true;
    std::function<void(const ui::Item&)> walk = [&](const ui::Item& it) {
        for (const ui::Item& c : it.items) walk(c);
        if (!ui::isControl(it.type)) return;
        QWidget* w = widgetOf(q(it.id));
        if (!w) return;
        const QString value = q(ui::controlValue(*m_graph, it));
        if (it.type == "slider") {
            const auto [lo, hi] = ui::rangeOf(*m_graph, it);
            const double v = value.toDouble();
            if (auto* box = w->findChild<QDoubleSpinBox*>(QStringLiteral("uiValue"))) {
                box->setRange(lo, hi);
                box->setValue(v);
            }
            if (auto* s = w->findChild<QSlider*>(QStringLiteral("uiSlider"))) s->setValue(hi > lo ? int(std::lround((v - lo) / (hi - lo) * 1000)) : 0);
        } else if (it.type == "number") {
            if (auto* box = w->findChild<QDoubleSpinBox*>(QStringLiteral("uiValue"))) box->setValue(value.toDouble());
        } else if (it.type == "dropdown") {
            if (auto* c = w->findChild<QComboBox*>(QStringLiteral("uiChoice"))) c->setCurrentText(value);
        } else if (it.type == "toggle") {
            if (auto* c = w->findChild<QCheckBox*>(QStringLiteral("uiToggle"))) c->setChecked(value == u"Yes");
        } else if (it.type == "colour") {
            if (auto* b = w->findChild<QPushButton*>(QStringLiteral("uiColour"))) {
                const QColor c(value);
                b->setText(value);
                b->setStyleSheet(QStringLiteral("QPushButton#uiColour { background: %1; color: %2; }")
                                     .arg(value, c.lightness() > 140 ? QStringLiteral("black") : QStringLiteral("white")));
            }
        } else if (it.type == "file") {
            if (auto* e = w->findChild<QLineEdit*>(QStringLiteral("uiFile"))) e->setText(value);
        } else if (it.type == "pick") {
            if (auto* l = w->findChild<QLabel*>(QStringLiteral("uiPicked"))) {
                const dn::nodes::Node* n = m_graph->node(it.node);
                const int k = n ? int(n->refs.size()) : 0;
                l->setText(k == 0 ? qtr("Nothing picked") : k == 1 ? qtr("1 object") : qtr("%1 objects").arg(k));
            }
        }
    };
    walk(m_layout.root);
    m_filling = false;
}

void NodeUiWindow::refreshOutputs()
{
    refreshControls();
    std::function<void(const ui::Item&)> walk = [&](const ui::Item& it) {
        for (const ui::Item& c : it.items) walk(c);
        if (!ui::isOutput(it.type)) return;
        QWidget* w = widgetOf(q(it.id));
        if (!w) return;
        const ui::Readout r = ui::readOutput(*m_graph, it);
        if (it.type == "value" || it.type == "text") {
            if (auto* l = w->findChild<QLabel*>(QStringLiteral("uiShown"))) {
                l->setText(q(ui::readoutText(*m_graph, it)));
                l->setToolTip(r.error.empty() ? QString() : q(r.error));
            }
        } else if (it.type == "table") {
            if (auto* t = w->findChild<QTableWidget*>(QStringLiteral("uiTable"))) {
                t->setRowCount(int(std::min<size_t>(r.rows.size(), 2000)));
                for (int i = 0; i < t->rowCount(); ++i)
                    for (int c = 0; c < 3; ++c) t->setItem(i, c, new QTableWidgetItem(q(r.rows[size_t(i)][size_t(c)])));
            }
        } else if (it.type == "chart") {
            if (auto* c = dynamic_cast<ChartView*>(w->findChild<QWidget*>(QStringLiteral("uiChart")))) c->setNumbers(r.numbers);
        } else if (it.type == "view3d") {
            if (auto* pic = w->findChild<QLabel*>(QStringLiteral("uiView"))) {
                const QImage im = drawView(it, pic->width());
                m_viewImages[it.id] = im;
                if (im.isNull()) pic->setText(r.error.empty() ? qtr("Nothing to show") : q(r.error));
                else pic->setPixmap(QPixmap::fromImage(im));
            }
        }
    };
    walk(m_layout.root);
}

QImage NodeUiWindow::drawView(const ui::Item& it, int size) const
{
    const ui::Readout r = ui::readOutput(*m_graph, it);
    std::vector<dn::assets::detail::Shape> shapes;
    for (const auto& g : r.geometry)
        // Card 77J: curves and points drawn too (lines and dots), not only what meshes.
        if (auto s = dn::assets::detail::shapeOfGeometry(g, ON_Color(150, 172, 205), 1)) shapes.push_back(std::move(*s));
    if (shapes.empty()) return {};
    const dn::assets::Image im = dn::assets::drawMeshes(shapes, std::max(64, size));
    if (im.empty()) return {};
    QImage out(im.rgba.data(), im.width, im.height, im.width * 4, QImage::Format_RGBA8888);
    return out.copy();
}

void NodeUiWindow::changed(const ui::Item& it, const QString& value)
{
    std::string why;
    if (!ui::setControl(*m_graph, it, value.toStdString(), &why)) {
        status(q(why));
        refreshControls();
        return;
    }
    // Card 77J: the editor's graph takes the change too (a window opened from the editor).
    if (m_hooks.valueEdited)
        if (const dn::nodes::Node* n = m_graph->node(it.node)) m_hooks.valueEdited(*n);
    compute();
}

void NodeUiWindow::runButton(const ui::Item& it)
{
    if (it.action == "compute") {
        m_graph->markAllDirty();
        compute();
        return;
    }
    if (it.action != "bake") return;
    compute();
    if (m_tool && m_hooks.runTool) {
        const auto picks = ui::toolPicks(*m_tool, *m_graph);
        const QString line = q(ui::toolLine(*m_tool, *m_graph));
        m_hooks.runTool(line, picks.empty() ? std::vector<std::string>{} : picks.front());
        status(qtr("Ran %1").arg(line));
        return;
    }
    if (!m_hooks.bake) {
        status(qtr("This window cannot add to the model."));
        return;
    }
    const int n = m_hooks.bake(*m_graph, dn::nodes::playerOutputs(*m_graph));
    status(qtr("%1 object(s) added to the model.").arg(n));
}

bool NodeUiWindow::setValue(const QString& id, const QString& value, QString* why)
{
    const ui::Item* it = ui::find(m_layout, id.toStdString());
    if (!it || !ui::isControl(it->type) || it->type == "button") {
        if (why) *why = QStringLiteral("%1 is not a control of this window").arg(id);
        return false;
    }
    std::string w;
    const ui::Item item = *it;
    if (!ui::setControl(*m_graph, item, value.toStdString(), &w)) {
        if (why) *why = q(w);
        return false;
    }
    if (m_hooks.valueEdited)  // card 77J
        if (const dn::nodes::Node* n = m_graph->node(item.node)) m_hooks.valueEdited(*n);
    compute();
    return true;
}

QString NodeUiWindow::shownValue(const QString& id) const
{
    QWidget* w = widgetOf(id);
    const ui::Item* it = ui::find(m_layout, id.toStdString());
    if (!w || !it) return {};
    if (it->type == "slider" || it->type == "number")
        if (auto* b = w->findChild<QDoubleSpinBox*>(QStringLiteral("uiValue"))) return QString::number(b->value(), 'g', 12);
    if (auto* c = w->findChild<QComboBox*>(QStringLiteral("uiChoice"))) return c->currentText();
    if (auto* c = w->findChild<QCheckBox*>(QStringLiteral("uiToggle"))) return c->isChecked() ? QStringLiteral("Yes") : QStringLiteral("No");
    if (auto* b = w->findChild<QPushButton*>(QStringLiteral("uiColour"))) return b->text();
    if (auto* e = w->findChild<QLineEdit*>(QStringLiteral("uiFile"))) return e->text();
    if (auto* l = w->findChild<QLabel*>(QStringLiteral("uiPicked"))) return l->text();
    return {};
}

QString NodeUiWindow::shownOutput(const QString& id) const
{
    QWidget* w = widgetOf(id);
    const ui::Item* it = ui::find(m_layout, id.toStdString());
    if (!w || !it) return {};
    if (auto* l = w->findChild<QLabel*>(QStringLiteral("uiShown"))) return l->text();
    if (auto* t = w->findChild<QTableWidget*>(QStringLiteral("uiTable"))) return QStringLiteral("%1 rows").arg(t->rowCount());
    if (auto* c = dynamic_cast<ChartView*>(w->findChild<QWidget*>(QStringLiteral("uiChart")))) return QStringLiteral("%1 numbers").arg(c->numbers().size());
    if (it->type == "view3d") return q(ui::readoutText(*m_graph, *it));
    return {};
}

bool NodeUiWindow::useSelected(const QString& id, QString* why)
{
    const ui::Item* it = ui::find(m_layout, id.toStdString());
    if (!it || it->type != "pick") {
        if (why) *why = QStringLiteral("%1 is not a pick control").arg(id);
        return false;
    }
    const std::vector<std::string> sel = m_hooks.selectedObjects ? m_hooks.selectedObjects() : std::vector<std::string>{};
    if (sel.empty()) {
        if (why) *why = qtr("Select objects in the model first.");
        return false;
    }
    std::string joined;
    for (const std::string& s : sel) joined += (joined.empty() ? "" : ";") + s;
    return setValue(id, q(joined), why);
}

bool NodeUiWindow::click(const QString& id, QString* why)
{
    const ui::Item* it = ui::find(m_layout, id.toStdString());
    if (!it || it->type != "button") {
        if (why) *why = QStringLiteral("%1 is not a button").arg(id);
        return false;
    }
    const ui::Item item = *it;
    if (item.action.empty() || item.action == "press") {
        if (!ui::press(*m_graph, item, true)) {
            if (why) *why = QStringLiteral("%1 is bound to no Button node").arg(id);
            return false;
        }
        compute();
        ui::press(*m_graph, item, false);
        compute();
        return true;
    }
    runButton(item);
    return true;
}

QWidget* NodeUiWindow::widgetOf(const QString& id) const
{
    const auto it = m_widgets.find(id.toStdString());
    return it == m_widgets.end() ? nullptr : it->second.data();
}

bool NodeUiWindow::showTab(const QString& id)
{
    QWidget* page = widgetOf(id);
    for (QWidget* p = page ? page->parentWidget() : nullptr; p; p = p->parentWidget())
        if (auto* t = qobject_cast<QTabWidget*>(p)) {
            const int i = t->indexOf(page);
            if (i < 0) return false;
            t->setCurrentIndex(i);
            return true;
        }
    return false;
}

bool NodeUiWindow::foldGroup(const QString& id, bool collapsed)
{
    auto* g = dynamic_cast<FoldGroup*>(widgetOf(id));
    if (!g) return false;
    g->setOpen(!collapsed);
    if (ui::Item* it = ui::find(m_layout, id.toStdString())) it->collapsed = collapsed;
    return true;
}

QImage NodeUiWindow::viewImage(const QString& id) const
{
    const auto it = m_viewImages.find(id.toStdString());
    return it == m_viewImages.end() ? QImage() : it->second;
}

// ---------------------------------------------------------------- the layout editor

void NodeUiWindow::setEditing(bool on)
{
    if (m_editButton->isChecked() != on) m_editButton->setChecked(on);
    m_editor->setVisible(on);
    if (on) fillTree();
}

bool NodeUiWindow::editing() const { return m_editor && !m_editor->isHidden(); }

void NodeUiWindow::fillTree()
{
    if (!m_tree) return;
    const QString keep = selectedId();
    m_tree->clear();
    QTreeWidgetItem* again = nullptr;
    std::function<void(const ui::Item&, QTreeWidgetItem*)> add = [&](const ui::Item& it, QTreeWidgetItem* parent) {
        auto* row = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_tree);
        row->setText(0, QStringLiteral("%1  %2").arg(q(it.id), typeWord(it.type)));
        row->setText(1, ui::isContainer(it.type) && it.label.empty() ? QString() : shownLabel(*m_graph, it));
        row->setData(0, Qt::UserRole, q(it.id));
        if (q(it.id) == keep) again = row;
        for (const ui::Item& c : it.items) add(c, row);
    };
    add(m_layout.root, nullptr);
    m_tree->expandAll();
    m_tree->resizeColumnToContents(0);
    if (again) m_tree->setCurrentItem(again);
}

QString NodeUiWindow::selectedId() const
{
    const QTreeWidgetItem* row = m_tree ? m_tree->currentItem() : nullptr;
    return row ? row->data(0, Qt::UserRole).toString() : QString();
}

void NodeUiWindow::editorAdd(const ui::Item& item)
{
    // Into the selected container when it can hold it, else after the selected item, else at the end.
    std::string parent, why;
    int index = -1;
    const std::string sel = selectedId().toStdString();
    if (const ui::Item* s = ui::find(m_layout, sel)) {
        const bool tabOk = item.type == "tab" ? s->type == "tabs" : s->type != "tabs";
        if (ui::isContainer(s->type) && tabOk) parent = s->id;
        else if (ui::Item* p = ui::parentOf(m_layout, sel)) {
            parent = p->id;
            for (size_t i = 0; i < p->items.size(); ++i)
                if (p->items[i].id == sel) index = int(i) + 1;
        }
    }
    ui::Layout l = m_layout;
    const std::string id = ui::addItem(l, parent, index, item, &why);
    if (id.empty()) {
        status(q(why));
        return;
    }
    setLayout(l);
    for (QTreeWidgetItemIterator i(m_tree); *i; ++i)
        if ((*i)->data(0, Qt::UserRole).toString() == q(id)) m_tree->setCurrentItem(*i);
}

void NodeUiWindow::editorRemove()
{
    ui::Layout l = m_layout;
    std::string why;
    if (!ui::removeItem(l, selectedId().toStdString(), &why)) {
        status(q(why));
        return;
    }
    setLayout(l);
}

void NodeUiWindow::editorMove(int by)
{
    const std::string id = selectedId().toStdString();
    ui::Layout l = m_layout;
    ui::Item* p = ui::parentOf(l, id);
    if (!p) return;
    int at = -1;
    for (size_t i = 0; i < p->items.size(); ++i)
        if (p->items[i].id == id) at = int(i);
    const int to = at + by;
    if (at < 0 || to < 0 || to >= int(p->items.size())) return;
    std::swap(p->items[size_t(at)], p->items[size_t(to)]);
    setLayout(l);
}

void NodeUiWindow::editorApplyFields()
{
    const std::string id = selectedId().toStdString();
    if (id.empty()) return;
    std::string err;
    auto fields = dn::json::parse(m_fields->toPlainText().trimmed().isEmpty() ? std::string("{}") : m_fields->toPlainText().toStdString(), &err);
    if (!fields || !fields->isObject()) {
        status(qtr("The fields are not a JSON object: %1").arg(q(err)));
        return;
    }
    fields->set("label", dn::json::Value::string(m_label->text().toStdString()));
    ui::Layout l = m_layout;
    if (!ui::editItem(l, id, *fields, &err)) {
        status(q(err));
        return;
    }
    setLayout(l);
}
