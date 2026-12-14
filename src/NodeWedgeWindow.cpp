// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44E (docs/commands/nodes_wedge.md): the Wedge window and MCP's `nodes op=wedge` (NodeWedgeWindow.h).
#include "NodeWedgeWindow.h"

#include <cstdio>

#include <QItemSelectionModel>

#include <QInputDialog>

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLayout>
#include <QPainter>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QThread>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>

#include "DiagramPaint.h"
#include "Language.h"
#include "NodeEditor.h"
#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeRefs.h"

using namespace dn::nodes;
namespace wg = dn::nodes::wedge;

namespace {

constexpr int kThumbW = 168;

QString num(double v) { return QString::fromStdString(wg::numberText(v)); }

// A number item that sorts as a number.
QTableWidgetItem* numberItem(double v, const QString& shown = {})
{
    auto* it = new QTableWidgetItem;
    it->setData(Qt::DisplayRole, std::isfinite(v) ? QVariant(v) : QVariant());
    if (!shown.isEmpty()) it->setData(Qt::ToolTipRole, shown);
    it->setFlags(it->flags() & ~Qt::ItemIsEditable);
    it->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return it;
}

QString msText(double ms)
{
    if (ms <= 0) return QStringLiteral("-");
    if (ms >= 60000) return qtr("%1 min", QString::number(ms / 60000, 'f', 1));
    if (ms >= 1000) return qtr("%1 s", QString::number(ms / 1000, 'f', 1));
    return qtr("%1 ms", QString::number(ms, 'f', 0));
}

std::map<std::pair<NodeEditorWindow*, NodeId>, QPointer<WedgeWindow>>& windows()
{
    static std::map<std::pair<NodeEditorWindow*, NodeId>, QPointer<WedgeWindow>> w;
    return w;
}

}  // namespace

WedgeWindow::WedgeWindow(NodeEditorWindow* editor, NodeId wedge) : QDialog(editor), m_editor(editor), m_id(wedge)
{
    setWindowTitle(qtr("Wedge"));
    setAttribute(Qt::WA_DeleteOnClose, false);
    buildUi();
    reload();
    resize(1180, 760);
}

WedgeWindow::~WedgeWindow()
{
    m_stop = true;
    if (m_thread.joinable()) m_thread.join();
}

void WedgeWindow::buildUi()
{
    auto* top = new QVBoxLayout(this);
    m_head = new QLabel;
    m_head->setWordWrap(true);
    top->addWidget(m_head);
    auto* split = new QSplitter(Qt::Vertical);
    auto* upper = new QWidget;
    auto* up = new QHBoxLayout(upper);
    up->setContentsMargins(0, 0, 0, 0);
    m_params = new QTableWidget(0, 4);
    m_params->setHorizontalHeaderLabels({qtr("Parameter"), qtr("Kind"), qtr("Now"), qtr("Values (10, 20, 30 or 10..30:5)")});
    m_params->horizontalHeader()->setStretchLastSection(true);
    m_params->verticalHeader()->hide();
    m_metrics = new QTableWidget(0, 3);
    m_metrics->setHorizontalHeaderLabels({qtr("Metric"), qtr("Summary"), qtr("Best")});
    m_metrics->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_metrics->verticalHeader()->hide();
    up->addWidget(m_params, 3);
    up->addWidget(m_metrics, 2);
    split->addWidget(upper);
    m_results_table = new QTableWidget(0, 0);
    m_results_table->setSortingEnabled(true);
    m_results_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_results_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_results_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_results_table->verticalHeader()->hide();
    m_results_table->sortByColumn(0, Qt::AscendingOrder);  // by the variant's number to begin with
    m_results_table->verticalHeader()->setDefaultSectionSize(kThumbW * 3 / 4 + 6);
    m_results_table->setIconSize(QSize(kThumbW, kThumbW * 3 / 4));
    split->addWidget(m_results_table);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 3);
    top->addWidget(split, 1);

    auto* runRow = new QHBoxLayout;
    m_mode = new QComboBox;
    m_mode->addItem(qtr("All combinations"), QStringLiteral("all"));
    m_mode->addItem(qtr("Random sample"), QStringLiteral("random"));
    m_sample = new QSpinBox;
    m_sample->setRange(1, 100000);
    m_seed = new QSpinBox;
    m_seed->setRange(0, 1000000000);
    m_cap = new QSpinBox;
    m_cap->setRange(1, 100000);
    runRow->addWidget(m_mode);
    runRow->addWidget(new QLabel(qtr("Sample")));
    runRow->addWidget(m_sample);
    runRow->addWidget(new QLabel(qtr("Seed")));
    runRow->addWidget(m_seed);
    runRow->addWidget(new QLabel(qtr("At most")));
    runRow->addWidget(m_cap);
    m_estimate = new QLabel;
    runRow->addWidget(m_estimate, 1);
    m_run = new QPushButton(qtr("Run"));
    m_stopBtn = new QPushButton(qtr("Stop"));
    m_stopBtn->setEnabled(false);
    runRow->addWidget(m_run);
    runRow->addWidget(m_stopBtn);
    top->addLayout(runRow);
    m_progress = new QProgressBar;
    m_progress->setRange(0, 1);
    m_progress->setValue(0);
    top->addWidget(m_progress);
    m_status = new QLabel;
    m_status->setWordWrap(true);
    top->addWidget(m_status);
    auto* buttons = new QHBoxLayout;
    m_apply = new QPushButton(qtr("Apply Variant"));
    auto* sheetBtn = new QPushButton(qtr("Export Sheet..."));
    auto* csvBtn = new QPushButton(qtr("Export CSV..."));
    auto* clear = new QPushButton(qtr("Clear Cache"));
    auto* close = new QPushButton(qtr("Close"));
    auto* optionsBtn = new QPushButton(qtr("Save as Design Options..."));  // card 51C
    optionsBtn->setObjectName(QStringLiteral("wedgeSaveOptions"));
    optionsBtn->setToolTip(qtr("Bake the chosen variants (all when none is chosen) into the model as the options of a design option group, to compare with schemes made by hand"));
    for (QPushButton* b : {m_apply, optionsBtn, sheetBtn, csvBtn, clear}) buttons->addWidget(b);
    connect(optionsBtn, &QPushButton::clicked, this, [this] {
        if (m_results.empty()) return say(qtr("Run the wedge first: there are no variants to save."));
        std::vector<int> picked;
        for (const QModelIndex& ix : m_results_table->selectionModel()->selectedRows())
            if (auto* it = m_results_table->item(ix.row(), 0)) picked.push_back(it->data(Qt::UserRole).toInt());
        if (picked.empty())
            for (int i = 0; i < int(m_results.size()); ++i) picked.push_back(i);
        bool ok = false;
        const QString g = QInputDialog::getText(this, qtr("Save as Design Options"), qtr("%1 variants become options of the group:", int(picked.size())),
                                                QLineEdit::Normal, qtr("Wedge"), &ok);
        if (ok && !g.trimmed().isEmpty()) saveAsOptions(picked, g.trimmed());
    });
    buttons->addStretch(1);
    buttons->addWidget(close);
    top->addLayout(buttons);

    connect(m_run, &QPushButton::clicked, this, [this] { start(); });
    connect(m_stopBtn, &QPushButton::clicked, this, [this] { stop(); });
    connect(m_apply, &QPushButton::clicked, this, [this] {
        const int row = m_results_table->currentRow();
        if (row < 0) return say(qtr("Choose a variant in the table first."));
        applyResult(m_results_table->item(row, 0)->data(Qt::UserRole).toInt());
    });
    connect(m_results_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (auto* it = m_results_table->item(row, 0)) applyResult(it->data(Qt::UserRole).toInt());
    });
    connect(sheetBtn, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getSaveFileName(this, qtr("Export Sheet"), QStringLiteral("wedge.png"), qtr("Pictures (*.png *.svg *.pdf)"));
        QString why;
        if (!f.isEmpty() && !exportSheet(f, &why)) say(why);
    });
    connect(csvBtn, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getSaveFileName(this, qtr("Export CSV"), QStringLiteral("wedge.csv"), qtr("CSV (*.csv)"));
        QString why;
        if (!f.isEmpty() && !exportCsv(f, &why)) say(why);
    });
    connect(clear, &QPushButton::clicked, this, [this] { clearCache(); });
    connect(close, &QPushButton::clicked, this, &QDialog::hide);
    auto changed = [this] {
        if (!m_filling) updateEstimate();
    };
    connect(m_params, &QTableWidget::itemChanged, this, changed);
    connect(m_mode, &QComboBox::currentIndexChanged, this, changed);
    connect(m_sample, &QSpinBox::valueChanged, this, changed);
    connect(m_seed, &QSpinBox::valueChanged, this, changed);
    connect(m_cap, &QSpinBox::valueChanged, this, changed);
}

void WedgeWindow::reload()
{
    if (m_running) return;
    std::vector<std::string> problems;
    m_spec = wg::readSpec(m_editor->graph(), m_id, &problems);
    fillTables();
    QStringList p;
    for (const auto& s : problems) p << QString::fromStdString(s);
    if (!p.isEmpty()) say(p.join(QLatin1Char('\n')));
    updateEstimate();
}

void WedgeWindow::fillTables()
{
    m_filling = true;
    // Emptied first: rows of an earlier definition (and their summary and goal boxes) go.
    for (QTableWidget* t : {m_params, m_metrics}) {
        for (int r = 0; r < t->rowCount(); ++r)
            for (int c = 0; c < t->columnCount(); ++c)
                if (QWidget* w = t->cellWidget(r, c)) {
                    w->hide();  // gone from view now (removeCellWidget deletes it later)
                    t->removeCellWidget(r, c);
                }
        t->clearContents();
        t->setRowCount(0);
    }
    m_params->setRowCount(int(m_spec.params.size()));
    for (int i = 0; i < int(m_spec.params.size()); ++i) {
        const auto& p = m_spec.params[size_t(i)];
        auto fixed = [](const QString& t) {
            auto* it = new QTableWidgetItem(t);
            it->setFlags(it->flags() & ~Qt::ItemIsEditable);
            return it;
        };
        m_params->setItem(i, 0, fixed(QString::fromStdString(p.label)));
        m_params->setItem(i, 1, fixed(qtr(p.kind == "boolean" ? "Toggle" : p.kind == "integer" ? "Integer" : p.kind == "slider" ? "Slider" : "Number")));
        m_params->setItem(i, 2, fixed(p.kind == "boolean" ? (p.current > 0.5 ? qtr("yes") : qtr("no")) : num(p.current)));
        m_params->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(p.text)));
    }
    m_params->resizeColumnsToContents();
    m_metrics->setRowCount(int(m_spec.metrics.size()));
    for (int i = 0; i < int(m_spec.metrics.size()); ++i) {
        const auto& m = m_spec.metrics[size_t(i)];
        auto* name = new QTableWidgetItem(QString::fromStdString(m.label));
        m_metrics->setItem(i, 0, name);
        auto* su = new QComboBox;
        for (const char* s : {"first", "sum", "mean", "min", "max", "count"}) su->addItem(qtr(s), QString::fromLatin1(s));
        su->setCurrentIndex(su->findData(QString::fromStdString(wg::summaryName(m.summary))));
        m_metrics->setCellWidget(i, 1, su);
        auto* goal = new QComboBox;
        goal->addItem(qtr("largest"), QStringLiteral("max"));
        goal->addItem(qtr("smallest"), QStringLiteral("min"));
        goal->setCurrentIndex(m.maximize ? 0 : 1);
        m_metrics->setCellWidget(i, 2, goal);
        connect(su, &QComboBox::currentIndexChanged, this, [this] {
            if (m_filling) return;
            m_spec = specFromUi();
            for (auto& v : m_results) wg::summarizeAll(m_spec, v);
            rebuildResults();
        });
        connect(goal, &QComboBox::currentIndexChanged, this, [this] {
            if (m_filling) return;
            m_spec = specFromUi();
            rebuildResults();
        });
    }
    m_mode->setCurrentIndex(m_spec.random ? 1 : 0);
    m_sample->setValue(m_spec.sample);
    m_seed->setValue(int(m_spec.seed));
    m_cap->setValue(m_spec.cap);
    m_head->setText(qtr("%1 parameters, %2 metrics. Values as a list (10, 20, 30), a range with a count (10..30:5) or a step (10..30 step 5); toggles: yes, no.",
                        int(m_spec.params.size()), int(m_spec.metrics.size())));
    m_filling = false;
}

wg::Spec WedgeWindow::specFromUi() const
{
    wg::Spec s = m_spec;
    for (int i = 0; i < int(s.params.size()) && i < m_params->rowCount(); ++i) {
        auto& p = s.params[size_t(i)];
        if (auto* it = m_params->item(i, 3)) p.text = it->text().trimmed().toStdString();
        p.values = p.text.empty() ? std::vector<double>{} : wg::parseValues(p.text, p.kind);
    }
    for (int i = 0; i < int(s.metrics.size()) && i < m_metrics->rowCount(); ++i) {
        auto& m = s.metrics[size_t(i)];
        if (auto* it = m_metrics->item(i, 0); it && !it->text().trimmed().isEmpty()) m.label = it->text().trimmed().toStdString();
        if (auto* c = qobject_cast<QComboBox*>(m_metrics->cellWidget(i, 1)))
            if (auto su = wg::summaryFromName(c->currentData().toString().toStdString())) m.summary = *su;
        if (auto* c = qobject_cast<QComboBox*>(m_metrics->cellWidget(i, 2))) m.maximize = c->currentData().toString() == u"max";
    }
    s.random = m_mode->currentIndex() == 1;
    s.sample = m_sample->value();
    s.seed = unsigned(m_seed->value());
    s.cap = m_cap->value();
    return s;
}

void WedgeWindow::setMode(bool random, int sample, unsigned seed, int cap)
{
    m_mode->setCurrentIndex(random ? 1 : 0);
    if (sample > 0) m_sample->setValue(sample);
    m_seed->setValue(int(seed));
    if (cap > 0) m_cap->setValue(cap);
}

void WedgeWindow::setValuesText(int param, const QString& text)
{
    if (auto* it = m_params->item(param, 3)) it->setText(text);
}

void WedgeWindow::setMetric(int metric, const QString& summary, const QString& goal)
{
    if (auto* c = qobject_cast<QComboBox*>(m_metrics->cellWidget(metric, 1)); c && !summary.isEmpty()) {
        const int i = c->findData(QString::fromStdString(wg::summaryName(wg::summaryFromName(summary.toStdString()).value_or(wg::Summary::First))));
        if (i >= 0) c->setCurrentIndex(i);
    }
    if (auto* c = qobject_cast<QComboBox*>(m_metrics->cellWidget(metric, 2)); c && !goal.isEmpty()) c->setCurrentIndex(goal == u"min" ? 1 : 0);
}

bool WedgeWindow::commitEdits()
{
    const wg::Spec s = specFromUi();
    Graph& g = m_editor->graph();
    const Node* n = g.node(m_id);
    if (!n) return false;
    const auto before = n->props;
    Graph probe;
    // What the props would be: written to a scratch copy of the node first, so an unchanged window makes no undo step.
    Node copy = *n;
    probe.insert(copy);
    wg::Spec ps = s;
    ps.wedge = copy.id;
    wg::writeSpecProps(probe, ps);
    if (probe.node(copy.id)->props == before) return false;
    m_editor->edit(qtr("Wedge Settings"), [&] { wg::writeSpecProps(m_editor->graph(), s); });
    m_spec = s;
    return true;
}

QString WedgeWindow::estimateText() const { return m_estimate->text(); }

void WedgeWindow::updateEstimate()
{
    const wg::Spec s = specFromUi();
    QStringList bad;
    for (const auto& p : s.params)
        if (!p.text.empty() && p.values.empty()) {
            std::string why;
            wg::parseValues(p.text, p.kind, &why);
            bad << QString::fromStdString(p.label + ": " + why);
        }
    if (!bad.isEmpty()) {
        m_estimate->setText(bad.join(QStringLiteral("; ")));
        return;
    }
    bool capped = false;
    const auto idx = wg::variantIndices(s, &capped);
    double per = 0;
    int todo = 0;
    const double ms = wg::estimateMs(m_editor->graph(), s, idx, &per, &todo);
    QString t = qtr("%1 of %2 combinations", int(idx.size()), QString::number(wg::combinationCount(s)));
    if (capped) t += QStringLiteral(" ") + qtr("(capped)");
    t += QStringLiteral(" · ") + qtr("%1 to compute, %2 cached", todo, int(idx.size()) - todo);
    if (todo > 0) t += QStringLiteral(" · ") + (per > 0 ? qtr("about %1", msText(ms)) : qtr("time unknown (compute the graph once)"));
    m_estimate->setText(t);
}

void WedgeWindow::say(const QString& s)
{
    m_status->setText(s);
    m_editor->say(s);
}

QString WedgeWindow::status() const { return m_status->text(); }

bool WedgeWindow::start()
{
    if (m_running) return false;
    Graph& g = m_editor->graph();
    if (!g.node(m_id)) return say(qtr("The Wedge node is gone.")), false;
    if (m_editor->computing()) return say(qtr("The graph is still computing: run the wedge when it is done.")), false;
    commitEdits();
    std::vector<std::string> problems;
    m_spec = wg::readSpec(g, m_id, &problems);
    if (m_spec.params.empty() || m_spec.metrics.empty()) {
        QStringList p;
        for (const auto& s : problems) p << QString::fromStdString(s);
        return say(p.join(QLatin1Char('\n'))), false;
    }
    for (const auto& p : m_spec.params)
        if (!p.text.empty() && p.values.empty()) return say(qtr("%1: its values cannot be read.", QString::fromStdString(p.label))), false;
    bool capped = false;
    const auto indices = wg::variantIndices(m_spec, &capped);
    m_results.clear();
    m_thumbs.clear();
    m_stats = {};
    rebuildResults();
    m_stop = false;
    m_running = true;
    m_run->setEnabled(false);
    m_stopBtn->setEnabled(true);
    m_progress->setRange(0, int(indices.size()));
    m_progress->setValue(0);
    say(qtr("Computing %1 variants ...", int(indices.size())) + (capped ? QStringLiteral(" ") + qtr("(capped at %1)", m_spec.cap) : QString()));
    auto copy = std::make_shared<Graph>(g);
    auto scratch = std::make_shared<dn::Document>();
    scratch->setUnits(m_editor->model().units());
    scratch->setAbsoluteTolerance(m_editor->model().absoluteTolerance());
    const wg::Spec spec = m_spec;
    const int total = int(indices.size());
    m_lastThumbs = QDateTime::currentMSecsSinceEpoch();
    m_thread = std::thread([this, copy, scratch, spec, indices, total] {
        EvalContext ctx;
        ctx.model = scratch.get();
        ctx.progress = [this](const std::string&, double) { return !m_stop.load(); };
        ctx.runOnMain = [this](const NodeKind& k, RunArgs& a, std::string& error) {
            bool ok = false;
            auto run = [&] {
                EvalContext here;
                here.model = &m_editor->model();
                here.subnetInputs = a.ctx.subnetInputs;
                here.depth = a.ctx.depth;
                RunArgs b{a.node, a.in, a.out, a.warnings, here, a.item, a.items, a.inTrees, a.outTrees, a.inner};
                ok = k.run(b, error);
            };
            if (QThread::currentThread() == thread()) run();
            else QMetaObject::invokeMethod(this, run, Qt::BlockingQueuedConnection);
            return ok;
        };
        std::vector<wg::Variant> out;
        const wg::RunStats st = wg::run(*copy, spec, indices, ctx, out, [this, total](size_t k, const wg::Variant& v) {
            QMetaObject::invokeMethod(this, [this, v, k, total] { variantDone(v, int(k) + 1, total); }, Qt::QueuedConnection);
        }, &m_stop);
        QMetaObject::invokeMethod(this, [this, st] { finished(st); }, Qt::QueuedConnection);
    });
    return true;
}

void WedgeWindow::variantDone(const wg::Variant& v, int done, int total)
{
    m_results.push_back(v);
    m_progress->setValue(done);
    m_status->setText(qtr("Variant %1 of %2%3", done, total, v.cached ? QStringLiteral(" ") + qtr("(cached)") : QStringLiteral(" (%1)").arg(msText(v.ms))));
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastThumbs > 1500 || done == total) {
        m_lastThumbs = now;
        rebuildThumbs();
        rebuildResults();
    }
}

void WedgeWindow::finished(const wg::RunStats& st)
{
    if (m_thread.joinable()) m_thread.join();
    m_running = false;
    m_stats = st;
    m_run->setEnabled(true);
    m_stopBtn->setEnabled(false);
    rebuildThumbs();
    rebuildResults();
    updateEstimate();
    QString s = qtr("%1: %2 variants (%3 computed, %4 from the cache, %5 failed) in %6.", st.stopped ? qtr("Stopped") : qtr("Done"),
                    int(m_results.size()), st.computed, st.cached, st.failed, msText(st.ms));
    const auto best = wg::bestPerMetric(m_spec, m_results);
    for (size_t m = 0; m < best.size(); ++m)
        if (best[m] >= 0)
            s += QStringLiteral(" ") + qtr("Best %1: V%2 (%3).", QString::fromStdString(m_spec.metrics[m].label), int(m_results[size_t(best[m])].index + 1),
                                           num(*m_results[size_t(best[m])].metrics[m]));
    say(s);
}

void WedgeWindow::rebuildThumbs()
{
    m_thumbs.clear();
    if (m_results.empty()) return;
    wg::SheetOptions o;
    o.columns = 6;
    o.metersPerUnit = ON::UnitScale(m_editor->model().units(), ON::LengthUnitSystem::Meters);
    const dn::DiagramSheet sh = wg::sheet(m_spec, m_results, o);
    if (sh.tiles.empty()) return;
    const double scale = double(kThumbW) / std::max(1.0, sh.tiles[0].w);
    const QImage all = diagramImage(sh, scale);
    for (const auto& t : sh.tiles) {
        const QRect r(int(t.x * scale), int(t.y * scale), int(t.w * scale), int((t.drawingBottom - t.y) * scale));
        m_thumbs.push_back(all.copy(r));
    }
}

void WedgeWindow::rebuildResults()
{
    const bool sorting = m_results_table->isSortingEnabled();
    const int sortCol = m_results_table->horizontalHeader()->sortIndicatorSection();
    const Qt::SortOrder order = m_results_table->horizontalHeader()->sortIndicatorOrder();
    m_results_table->setSortingEnabled(false);
    QStringList head{qtr("Variant"), qtr("Thumbnail")};
    for (const auto& p : m_spec.params) head << QString::fromStdString(p.label);
    for (const auto& m : m_spec.metrics) head << QString::fromStdString(m.label);
    head << qtr("Time");
    m_results_table->clear();
    m_results_table->setColumnCount(head.size());
    m_results_table->setHorizontalHeaderLabels(head);
    m_results_table->setRowCount(int(m_results.size()));
    const auto best = wg::bestPerMetric(m_spec, m_results);
    const int mc = 2 + int(m_spec.params.size());
    for (int i = 0; i < int(m_results.size()); ++i) {
        const auto& v = m_results[size_t(i)];
        auto* id = numberItem(double(v.index + 1));
        id->setData(Qt::UserRole, i);
        if (!v.error.empty()) id->setToolTip(QString::fromStdString(v.error));
        m_results_table->setItem(i, 0, id);
        auto* th = new QTableWidgetItem;
        th->setFlags(th->flags() & ~Qt::ItemIsEditable);
        if (i < int(m_thumbs.size())) th->setData(Qt::DecorationRole, QPixmap::fromImage(m_thumbs[size_t(i)]));
        m_results_table->setItem(i, 1, th);
        for (int p = 0; p < int(m_spec.params.size()); ++p) {
            const double x = p < int(v.values.size()) ? v.values[size_t(p)] : 0;
            auto* it = numberItem(x);
            if (m_spec.params[size_t(p)].kind == "boolean") it->setData(Qt::DisplayRole, x > 0.5 ? qtr("yes") : qtr("no"));
            m_results_table->setItem(i, 2 + p, it);
        }
        for (int m = 0; m < int(m_spec.metrics.size()); ++m) {
            const auto x = m < int(v.metrics.size()) ? v.metrics[size_t(m)] : std::nullopt;
            auto* it = numberItem(x ? *x : NAN);
            if (m < int(best.size()) && best[size_t(m)] >= 0 && x && v.error.empty() && *x == *m_results[size_t(best[size_t(m)])].metrics[size_t(m)]) {  // ties too
                it->setBackground(QColor(255, 236, 150));
                QFont f = it->font();
                f.setBold(true);
                it->setFont(f);
                it->setToolTip(qtr("The best %1", QString::fromStdString(m_spec.metrics[size_t(m)].label)));
            }
            m_results_table->setItem(i, mc + m, it);
        }
        auto* t = new QTableWidgetItem(v.cached ? qtr("cached") : msText(v.ms));
        t->setFlags(t->flags() & ~Qt::ItemIsEditable);
        m_results_table->setItem(i, mc + int(m_spec.metrics.size()), t);
        if (!v.error.empty())
            for (int c = 0; c < head.size(); ++c)
                if (auto* it = m_results_table->item(i, c)) it->setForeground(QColor(170, 40, 40));
    }
    m_results_table->setColumnWidth(1, kThumbW + 8);
    for (int c = 0; c < head.size(); ++c)
        if (c != 1) m_results_table->resizeColumnToContents(c);
    m_results_table->setSortingEnabled(sorting);
    if (sortCol >= 0 && sortCol < head.size()) m_results_table->sortByColumn(sortCol, order);
}

int WedgeWindow::bestRow(int metric) const
{
    const auto best = wg::bestPerMetric(m_spec, m_results);
    if (metric < 0 || metric >= int(best.size()) || best[size_t(metric)] < 0) return -1;
    for (int r = 0; r < m_results_table->rowCount(); ++r)
        if (auto* it = m_results_table->item(r, 0); it && it->data(Qt::UserRole).toInt() == best[size_t(metric)]) return r;
    return -1;
}

bool WedgeWindow::applyResult(int i)
{
    if (i < 0 || i >= int(m_results.size())) return false;
    std::string why;
    bool ok = false;
    const wg::Variant v = m_results[size_t(i)];
    m_editor->edit(qtr("Apply Wedge Variant"), [&] { ok = wg::apply(m_editor->graph(), m_spec, v, &why); });
    if (!ok) return say(QString::fromStdString(why)), false;
    say(qtr("Applied variant %1: %2.", int(v.index + 1), QString::fromStdString(wg::variantTitleFull(m_spec, v))));
    return true;
}

int WedgeWindow::saveAsOptions(const std::vector<int>& indices, const QString& group)
{
    std::vector<NodeEditorWindow::Hooks::OptionBake> options;
    for (int i : indices) {
        if (i < 0 || i >= int(m_results.size())) continue;
        const wg::Variant& v = m_results[size_t(i)];
        if (!v.error.empty() || v.shown.empty()) continue;
        char name[16];
        std::snprintf(name, sizeof name, "V%02llu", v.index + 1);
        options.push_back({name, wg::variantTitleFull(m_spec, v), v.shown});
    }
    if (options.empty()) return say(qtr("No variant with geometry to save.")), -1;
    const int n = m_editor->saveDesignOptions(group.toStdString(), options);
    if (n < 0) return say(qtr("This window cannot save design options.")), -1;
    say(qtr("%1 variants saved as design options of %2.", n, group));
    return n;
}

bool WedgeWindow::exportSheet(const QString& path, QString* why)
{
    if (m_results.empty()) {
        if (why) *why = qtr("Run the wedge first: there are no variants to show.");
        return false;
    }
    // In the order the table shows them.
    std::vector<wg::Variant> shown;
    for (int r = 0; r < m_results_table->rowCount(); ++r)
        if (auto* it = m_results_table->item(r, 0)) shown.push_back(m_results[size_t(it->data(Qt::UserRole).toInt())]);
    if (shown.size() != m_results.size()) shown = m_results;
    wg::SheetOptions o;
    o.metersPerUnit = ON::UnitScale(m_editor->model().units(), ON::LengthUnitSystem::Meters);
    const dn::DiagramSheet sh = wg::sheet(m_spec, shown, o);
    loadDiagramFonts();
    const bool ok = writeDiagramFile(sh, path, why);
    if (ok) say(qtr("The sheet of %1 variants is in %2.", int(shown.size()), path));
    return ok;
}

bool WedgeWindow::exportCsv(const QString& path, QString* why)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (why) *why = f.errorString();
        return false;
    }
    const std::string c = wg::csv(m_spec, m_results);
    f.write(c.data(), qint64(c.size()));
    say(qtr("The table of %1 variants is in %2.", int(m_results.size()), path));
    return true;
}

void WedgeWindow::clearCache()
{
    if (m_running) return;
    const std::string salt = std::to_string(QDateTime::currentMSecsSinceEpoch());
    m_editor->edit(qtr("Clear Cache"), [&] { m_editor->graph().setProp(m_id, "wedge.salt", salt, false); });
    m_spec.salt = salt;
    updateEstimate();
    say(qtr("The wedge's cache is cleared: the next run computes every variant."));
}

WedgeWindow* showWedgeWindow(NodeEditorWindow* editor, NodeId wedge, bool show)
{
    QPointer<WedgeWindow>& w = windows()[{editor, wedge}];
    if (!w) w = new WedgeWindow(editor, wedge);
    else if (!w->running()) w->reload();
    if (!show) return w;
    w->show();
    w->raise();
    w->activateWindow();
    return w;
}

// ---------------------------------------------------------------- MCP

namespace {

QJsonObject fail(const QString& w) { return QJsonObject{{"ok", false}, {"error", w}}; }

NodeId refOf(const Graph& g, const QJsonValue& v, std::string* why)
{
    if (v.isDouble()) return NodeId(v.toVariant().toULongLong());
    return resolveNodeRef(g, v.toVariant().toString().toStdString(), why);
}

QJsonValue numberJson(double v) { return std::isfinite(v) ? QJsonValue(v) : QJsonValue(); }

QJsonObject describe(WedgeWindow* w, const Graph& g)
{
    const wg::Spec& s = w->spec();
    QJsonArray ps, ms;
    for (const auto& p : s.params) {
        QJsonArray vals;
        for (double v : p.values) vals.append(v);
        ps.append(QJsonObject{{"id", qint64(p.node)}, {"name", QString::fromStdString(p.label)}, {"kind", QString::fromStdString(p.kind)},
                              {"now", p.current}, {"values", vals}, {"typed", QString::fromStdString(p.text)}});
    }
    for (const auto& m : s.metrics)
        ms.append(QJsonObject{{"id", qint64(m.node)}, {"out", QString::fromStdString(m.output)}, {"label", QString::fromStdString(m.label)},
                              {"summary", QString::fromStdString(wg::summaryName(m.summary))}, {"goal", m.maximize ? "max" : "min"}});
    bool capped = false;
    const auto idx = wg::variantIndices(s, &capped);
    double per = 0;
    int todo = 0;
    const double ms_ = wg::estimateMs(g, s, idx, &per, &todo);
    std::vector<std::string> problems;
    wg::readSpec(g, w->wedge(), &problems);
    QJsonArray pr;
    for (const auto& p : problems) pr.append(QString::fromStdString(p));
    QJsonObject o{{"ok", true},
                  {"wedge", qint64(w->wedge())},
                  {"params", ps},
                  {"metrics", ms},
                  {"mode", s.random ? "random" : "all"},
                  {"sample", s.sample},
                  {"seed", qint64(s.seed)},
                  {"cap", s.cap},
                  {"combinations", QString::number(wg::combinationCount(s))},
                  {"variants", int(idx.size())},
                  {"capped", capped},
                  {"to_compute", todo},
                  {"cached", int(idx.size()) - todo},
                  {"estimate_s", per > 0 ? QJsonValue(std::round(ms_ / 100) / 10) : QJsonValue()}};
    if (!pr.isEmpty()) o["problems"] = pr;
    return o;
}

QJsonObject resultsJson(WedgeWindow* w, int limit, const QString& sortBy)
{
    const wg::Spec& s = w->spec();
    const auto& rs = w->results();
    const auto best = wg::bestPerMetric(s, rs);
    std::vector<int> order(rs.size());
    for (size_t i = 0; i < rs.size(); ++i) order[i] = int(i);
    int sortMetric = -1;
    for (int m = 0; m < int(s.metrics.size()); ++m)
        if (QString::fromStdString(s.metrics[size_t(m)].label).compare(sortBy, Qt::CaseInsensitive) == 0 || sortBy == QString::number(m)) sortMetric = m;
    if (sortMetric >= 0) {
        const bool mx = s.metrics[size_t(sortMetric)].maximize;
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            const auto x = rs[size_t(a)].metrics[size_t(sortMetric)], y = rs[size_t(b)].metrics[size_t(sortMetric)];
            if (!x || !y) return bool(x) && !y;
            return mx ? *x > *y : *x < *y;
        });
    }
    QJsonArray rows;
    for (int k = 0; k < int(order.size()) && k < limit; ++k) {
        const auto& v = rs[size_t(order[size_t(k)])];
        QJsonObject vals, mets;
        for (size_t p = 0; p < s.params.size() && p < v.values.size(); ++p)
            vals[QString::fromStdString(s.params[p].label)] = s.params[p].kind == "boolean" ? QJsonValue(v.values[p] > 0.5) : QJsonValue(v.values[p]);
        for (size_t m = 0; m < s.metrics.size() && m < v.metrics.size(); ++m)
            mets[QString::fromStdString(s.metrics[m].label)] = v.metrics[m] ? numberJson(*v.metrics[m]) : QJsonValue();
        QJsonObject row{{"variant", qint64(v.index + 1)}, {"values", vals}, {"metrics", mets}, {"cached", v.cached}};
        if (!v.error.empty()) row["error"] = QString::fromStdString(v.error);
        rows.append(row);
    }
    QJsonObject bestJson;
    for (size_t m = 0; m < best.size(); ++m)
        if (best[m] >= 0) bestJson[QString::fromStdString(s.metrics[m].label)] = qint64(rs[size_t(best[m])].index + 1);
    const auto& st = w->lastStats();
    return QJsonObject{{"ok", true},       {"rows", rows},          {"shown", int(std::min<size_t>(rs.size(), size_t(limit)))},
                       {"results", int(rs.size())}, {"best", bestJson}, {"computed", st.computed},
                       {"from_cache", st.cached}, {"failed", st.failed}, {"stopped", st.stopped},
                       {"seconds", std::round(st.ms / 100) / 10}, {"status", w->status()}};
}

}  // namespace

QJsonObject wedgeRequest(NodeEditorWindow* ed, const QJsonObject& req, const QString& exportDir)
{
    Graph& g = ed->graph();
    const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("state"));
    std::string why;
    NodeId id = 0;
    if (req.contains(QStringLiteral("id"))) {
        id = refOf(g, req.value(QStringLiteral("id")), &why);
        const Node* n = g.node(id);
        if (!n || n->kind != wg::kWedgeKind) return fail(QStringLiteral("id=%1 is not a Wedge node (action=define without id adds one).").arg(req.value(QStringLiteral("id")).toVariant().toString()));
    } else {
        for (const Node& n : g.nodes())
            if (n.kind == wg::kWedgeKind) id = n.id;
        if (!id && action != u"define") return fail(QStringLiteral("There is no Wedge node: action=define params=[...] metrics=[...] makes one."));
    }
    // define: a new node (or this one) linked to the parameters and metrics given, their values and settings: one undo step.
    if (action == u"define") {
        struct P {
            NodeId node;
            QString values;
        };
        struct M {
            NodeId node;
            std::string out;
            QString summary, goal, label;
        };
        std::vector<P> ps;
        std::vector<M> ms;
        for (const auto& pv : req.value(QStringLiteral("params")).toArray()) {
            const QJsonObject po = pv.isObject() ? pv.toObject() : QJsonObject{{"id", pv}};
            const NodeId pid = refOf(g, po.value(QStringLiteral("id")).isUndefined() ? po.value(QStringLiteral("name")) : po.value(QStringLiteral("id")), &why);
            const Node* pn = g.node(pid);
            if (!pn) return fail(QStringLiteral("params: no node %1.").arg(po.value(QStringLiteral("id")).toVariant().toString()));
            if (!wg::isParameterKind(pn->kind)) return fail(QStringLiteral("params: node %1 is a %2; a parameter is a slider, number, integer or boolean node.").arg(pid).arg(QString::fromStdString(pn->kind)));
            QJsonValue vals = po.value(QStringLiteral("values"));
            QString text;
            if (vals.isArray()) {
                QStringList parts;
                for (const auto& x : vals.toArray()) parts << (x.isBool() ? (x.toBool() ? QStringLiteral("yes") : QStringLiteral("no")) : x.toVariant().toString());
                text = parts.join(QStringLiteral(", "));
            } else text = vals.toVariant().toString();
            if (!text.trimmed().isEmpty() && wg::parseValues(text.toStdString(), pn->kind, &why).empty())
                return fail(QStringLiteral("params: node %1: %2").arg(pid).arg(QString::fromStdString(why)));
            ps.push_back({pid, text});
        }
        for (const auto& mv : req.value(QStringLiteral("metrics")).toArray()) {
            const QJsonObject mo = mv.toObject();
            const NodeId mid = refOf(g, mo.value(QStringLiteral("id")), &why);
            const NodeKind* k = g.kindOf(mid);
            const std::string out = mo.value(QStringLiteral("out")).toString().toStdString();
            if (!k) return fail(QStringLiteral("metrics: no node %1.").arg(mo.value(QStringLiteral("id")).toVariant().toString()));
            if (k->outputIndex(out) < 0) {
                QStringList outs;
                for (const auto& o : k->outputs) outs << QString::fromStdString(o.name);
                return fail(QStringLiteral("metrics: node %1 has no output '%2' (it has %3).").arg(mid).arg(QString::fromStdString(out), outs.join(QStringLiteral(", "))));
            }
            const QString su = mo.value(QStringLiteral("summary")).toString();
            if (!su.isEmpty() && !wg::summaryFromName(su.toStdString())) return fail(QStringLiteral("metrics: summary is first, sum, mean, min, max or count."));
            ms.push_back({mid, out, su, mo.value(QStringLiteral("goal")).toString(), mo.value(QStringLiteral("label")).toString()});
        }
        bool ok = true;
        QString err;
        ed->edit(qtr("Define Wedge"), [&] {
            if (!id) {
                double x = 0, y = 0;
                for (const Node& n : g.nodes()) x = std::max(x, n.x + 300), y = std::min(y, n.y);
                id = g.add(wg::kWedgeKind, x, y);
            }
            if (!ps.empty()) {
                g.disconnect(id, "Parameters");
                for (const P& p : ps) {
                    std::string w2;
                    if (!g.addLink(p.node, "Value", id, "Parameters", &w2)) ok = false, err = QString::fromStdString(w2);
                    g.setProp(id, "wedge.values." + std::to_string(p.node), p.values.toStdString(), false);
                }
            }
            if (!ms.empty()) {
                g.disconnect(id, "Metrics");
                for (const M& m : ms) {
                    std::string w2;
                    if (!g.addLink(m.node, m.out, id, "Metrics", &w2)) ok = false, err = QString::fromStdString(w2);
                    std::string props = "summary=" + wg::summaryName(wg::summaryFromName(m.summary.toStdString()).value_or(wg::Summary::First)) +
                                        ";goal=" + (m.goal == u"min" ? "min" : "max");
                    if (!m.label.isEmpty()) props += ";label=" + m.label.toStdString();
                    g.setProp(id, "wedge.metric." + std::to_string(m.node) + "." + m.out, props, false);
                }
            }
            for (const char* k : {"show", "context"}) {
                const QJsonValue v = req.value(QLatin1String(k));
                if (v.isUndefined()) continue;
                const std::string port = std::string(k) == "show" ? "Show" : "Context";
                g.disconnect(id, port);
                for (const auto& x : v.toArray()) {
                    const QJsonObject xo = x.isObject() ? x.toObject() : QJsonObject{{"id", x}};
                    const NodeId from = refOf(g, xo.value(QStringLiteral("id")), &why);
                    const NodeKind* fk = g.kindOf(from);
                    std::string out = xo.value(QStringLiteral("out")).toString().toStdString();
                    // Not given: the output named Geometry, else the first giving geometry, else the first of any type.
                    if (out.empty() && fk) {
                        for (const auto& o : fk->outputs)
                            if (o.name == "Geometry") out = o.name;
                        for (const Type t : {Type::Geometry, Type::Any})
                            for (const auto& o : fk->outputs)
                                if (out.empty() && o.type == t) out = o.name;
                    }
                    std::string w2;
                    if (!g.addLink(from, out, id, port, &w2)) ok = false, err = QString::fromStdString(w2);
                }
            }
            if (req.contains(QStringLiteral("mode"))) g.setProp(id, "wedge.mode", req.value(QStringLiteral("mode")).toString() == u"random" ? "random" : "all", false);
            for (const char* k : {"sample", "seed", "cap"})
                if (req.contains(QLatin1String(k))) g.setProp(id, std::string("wedge.") + k, std::to_string(req.value(QLatin1String(k)).toVariant().toLongLong()), false);
        });
        if (!ok) return fail(QStringLiteral("define: a link could not be made: %1").arg(err));
        WedgeWindow* w = showWedgeWindow(ed, id, false);
        w->reload();
        return describe(w, g);
    }
    WedgeWindow* w = showWedgeWindow(ed, id, false);  // never shown during a request (it would answer it early)
    if (action == u"state" || action == u"estimate") {
        if (!w->running()) w->reload();
        QJsonObject o = describe(w, g);
        o["running"] = w->running();
        o["results"] = int(w->results().size());
        return o;
    }
    if (action == u"stop") {
        w->stop();
        return QJsonObject{{"ok", true}, {"running", w->running()}};
    }
    if (action == u"run") {
        if (w->running()) return fail(QStringLiteral("A run is under way: action=results reads it, action=stop stops it."));
        w->reload();
        if (req.contains(QStringLiteral("mode")) || req.contains(QStringLiteral("sample")) || req.contains(QStringLiteral("seed")) || req.contains(QStringLiteral("cap")))
            w->setMode(req.value(QStringLiteral("mode")).toString(w->spec().random ? QStringLiteral("random") : QStringLiteral("all")) == u"random",
                       req.value(QStringLiteral("sample")).toInt(w->spec().sample),
                       req.contains(QStringLiteral("seed")) ? unsigned(req.value(QStringLiteral("seed")).toVariant().toLongLong()) : w->spec().seed,
                       req.value(QStringLiteral("cap")).toInt(w->spec().cap));
        // Settle the editor's own compute first (the run copies the graph as it is).
        QElapsedTimer t;
        t.start();
        while (ed->computing() && t.elapsed() < 60000) QApplication::processEvents(QEventLoop::AllEvents, 20);
        if (!w->start()) return fail(w->status());
        const double waitS = req.contains(QStringLiteral("wait_s")) ? req.value(QStringLiteral("wait_s")).toDouble() : 300.0;
        t.restart();
        while (w->running() && t.elapsed() < qint64(waitS * 1000)) QApplication::processEvents(QEventLoop::AllEvents, 20);
        if (w->running()) return QJsonObject{{"ok", true}, {"running", true}, {"done", int(w->results().size())}, {"status", w->status()},
                                             {"next", QStringLiteral("action=results reads it as it goes; action=stop stops it.")}};
        return resultsJson(w, req.value(QStringLiteral("limit")).toInt(30), req.value(QStringLiteral("sort")).toString());
    }
    if (action == u"results") {
        QJsonObject o = resultsJson(w, req.value(QStringLiteral("limit")).toInt(30), req.value(QStringLiteral("sort")).toString());
        o["running"] = w->running();
        return o;
    }
    if (action == u"apply") {
        if (w->running()) return fail(QStringLiteral("A run is under way."));
        const auto& rs = w->results();
        int i = -1;
        if (req.contains(QStringLiteral("best"))) {
            const QString m = req.value(QStringLiteral("best")).toVariant().toString();
            const auto best = wg::bestPerMetric(w->spec(), rs);
            for (int k = 0; k < int(w->spec().metrics.size()); ++k)
                if (QString::fromStdString(w->spec().metrics[size_t(k)].label).compare(m, Qt::CaseInsensitive) == 0 || m == QString::number(k)) i = best[size_t(k)];
            if (i < 0) return fail(QStringLiteral("apply best=<metric label or index>: no such metric with results."));
        } else {
            const qint64 v = req.value(QStringLiteral("variant")).toVariant().toLongLong();
            for (int k = 0; k < int(rs.size()); ++k)
                if (qint64(rs[size_t(k)].index + 1) == v) i = k;
            if (i < 0) return fail(QStringLiteral("apply variant=<number from the results> (or best=<metric>): variant %1 is not among the %2 results.").arg(v).arg(rs.size()));
        }
        if (!w->applyResult(i)) return fail(w->status());
        return QJsonObject{{"ok", true}, {"applied", qint64(rs[size_t(i)].index + 1)}, {"status", w->status()}};
    }
    if (action == u"export" || action == u"window") {
        const QString dir = QDir(exportDir).filePath(QStringLiteral("wedge_%1").arg(id));
        QDir().mkpath(dir);
        if (action == u"window") {
            // Drawn without being shown: a window shown during a request answers it early (as "opened"). The user opens
            // it from the node (Open Wedge...).
            w->ensurePolished();
            if (QLayout* l = w->layout()) l->activate();
            const QString f = QDir(dir).filePath(QStringLiteral("window.png"));
            if (!w->grab().save(f)) return fail(QStringLiteral("Could not write %1.").arg(f));
            return QJsonObject{{"ok", true}, {"path", f}, {"shown", w->isVisible()}};
        }
        QJsonArray files;
        QString err;
        const QString fmt = req.value(QStringLiteral("format")).toString(QStringLiteral("png,svg,pdf,csv"));
        for (const QString& ext : fmt.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString e = ext.trimmed().toLower();
            const QString f = QDir(dir).filePath(QStringLiteral("wedge.") + e);
            const bool ok = e == u"csv" ? w->exportCsv(f, &err) : (e == u"png" || e == u"svg" || e == u"pdf") ? w->exportSheet(f, &err) : false;
            if (!ok) return fail(err.isEmpty() ? QStringLiteral("format is png, svg, pdf or csv (several with ',').") : err);
            files.append(f);
        }
        return QJsonObject{{"ok", true}, {"files", files}};
    }
    if (action == u"options") {  // card 51C: variants baked as design options
        if (w->running()) return fail(QStringLiteral("A run is under way."));
        const auto& rs = w->results();
        std::vector<int> picked;
        const QJsonArray vs = req.value(QStringLiteral("variants")).toArray();
        for (const auto& vv : vs)
            for (int k = 0; k < int(rs.size()); ++k)
                if (qint64(rs[size_t(k)].index + 1) == vv.toVariant().toLongLong()) picked.push_back(k);
        if (vs.isEmpty())
            for (int k = 0; k < int(rs.size()); ++k) picked.push_back(k);
        if (picked.empty()) return fail(QStringLiteral("options: no such variants among the %1 results (variants=[numbers from the results]).").arg(rs.size()));
        const int n = w->saveAsOptions(picked, req.value(QStringLiteral("group")).toString(QStringLiteral("Wedge")));
        if (n < 0) return fail(w->status());
        return QJsonObject{{"ok", true}, {"options", n}, {"group", req.value(QStringLiteral("group")).toString(QStringLiteral("Wedge"))}, {"status", w->status()}};
    }
    if (action == u"clear") {
        w->clearCache();
        return QJsonObject{{"ok", true}, {"status", w->status()}};
    }
    return fail(QStringLiteral("action: define, state, estimate, run, results, apply, options, export, window, clear, stop."));
}
