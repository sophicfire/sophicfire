// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card DCUT-3 (docs/commands/draw_cut.md, "DCUT-3"): the DrawCut panel in the right panel column (CommandOptionsPanel).
// - While DrawCut runs the panel is brought forward and shows the prompt's options; a click is typed as Name=Value (the
//   command line and the preview follow at once), Apply is Enter and Cancel Escape. When the command ends the panel
//   shown before comes back.
// - With no DrawCut running and a cutter selected (or an object with live cuts), a click changes those cutters at once
//   (EditCutters Name=Value, one undo step each).
// - With nothing like that selected, a click sets the next cut's defaults (dn::setDrawCutDefault); Apply starts DrawCut.
// - The control channel's drawcut_ui (tests and pictures only): click, edit, action, and what the panel shows.
// - Card DCUT-LIST: below the panel (a splitter between), the Cutters list (CutterList.h): every cutter or the selection's,
//   each shown or hidden, its cut on or off, picked and framed, renamed, copied, deleted, baked; drawcut_ui's "list".
#include "MainWindow.h"

#include <QAction>
#include <QActionGroup>
#include <QJsonArray>
#include <QLineEdit>
#include <QSplitter>
#include <QStackedWidget>
#include <QToolBar>
#include <QVBoxLayout>

#include "CommandOptionsPanel.h"
#include "CutterList.h"
#include "Language.h"
#include "PlaceholderIcon.h"
#include "ViewportWidget.h"
#include "core/DrawCut.h"

namespace {
bool isDrawCut(const std::string& name) { return name == "DrawCut"; }
}  // namespace

// The cutters a click with no DrawCut running changes: the selected cutters, or those of the selected objects.
std::vector<dn::ObjectId> MainWindow::drawCutPanelCutters() const
{
    std::vector<dn::ObjectId> out;
    for (dn::ObjectId id : m_doc.selected()) {
        const dn::Object* o = m_doc.find(id);
        if (!o) continue;
        if (dn::cutSpecOf(*o)) {
            out.push_back(id);
            continue;
        }
        for (dn::ObjectId c : dn::cuttersOf(m_doc, id))
            if (std::find(out.begin(), out.end(), c) == out.end()) out.push_back(c);
    }
    return out;
}

void MainWindow::addDrawCutPanel(QStackedWidget* stack, QToolBar* strip, QActionGroup* group)
{
    const QJsonObject layout = CommandOptionsPanel::layoutFor(QStringLiteral("DrawCut"));
    if (layout.isEmpty()) return;
    CommandOptionsPanel::Hooks h;
    h.set = [this](const QString& option, const QString& value) { drawCutPanelSet(option, value); };
    h.action = [this](const QString& action) { drawCutPanelAction(action); };
    // Card DCUT-LIST: the panel above, the Cutters list below, a splitter between (the list always in sight).
    m_drawCutPage = new QWidget(stack);
    m_drawCutPage->setObjectName(QStringLiteral("drawCutPage"));
    auto* pv = new QVBoxLayout(m_drawCutPage);
    pv->setContentsMargins(0, 0, 0, 0);
    auto* split = new QSplitter(Qt::Vertical, m_drawCutPage);
    split->setObjectName(QStringLiteral("drawCutSplit"));
    split->setChildrenCollapsible(false);
    m_drawCutPanel = new CommandOptionsPanel(layout, h, split);
    m_drawCutPanel->setObjectName(QStringLiteral("drawCutPanel"));
    CutterListWidget::Hooks lh;
    lh.run = [this](const QString& command, const QString& args) {
        if (m_runner.active()) return;
        m_runner.start(command.toStdString(), args.toStdString());
        replayHover();
    };
    lh.pick = [this](const std::vector<dn::ObjectId>& ids) { cutterListPick(ids); };
    lh.selectObjects = [this](const std::vector<dn::ObjectId>& ids) {
        if (!m_runner.active()) m_doc.setSelection(ids);
    };
    m_cutterList = new CutterListWidget(m_doc, lh, split);
    m_cutterList->setMinimumHeight(110);
    split->addWidget(m_drawCutPanel);
    split->addWidget(m_cutterList);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    split->setSizes({560, 330});  // about ten rows of the list in sight at first
    pv->addWidget(split);
    stack->addWidget(m_drawCutPage);
    const QString art = QStringLiteral("panel.draw_cut");
    QAction* a = strip->addAction(PlaceholderIcon::hasArtwork(art) ? PlaceholderIcon::forCommand(art, QStringLiteral("DrawCut"), true)
                                                                   : PlaceholderIcon::make(QStringLiteral("DrawCut"), false),
                                  qtr("DrawCut panel"));
    a->setToolTip(qtr("DrawCut panel: the cut's mode, shape, depth and modifiers as buttons"));
    a->setCheckable(true);
    group->addAction(a);
    m_drawCutPanelAction = a;
    connect(a, &QAction::triggered, this, [this] { showDrawCutPanel(); });
}

void MainWindow::showDrawCutPanel()
{
    if (!m_panels || !m_drawCutPanel) return;
    if (m_balloonPanel && m_panels->currentWidget() == m_balloonPanel) m_balloonPanelPinned = false;
    m_panels->setCurrentWidget(m_drawCutPage);
    if (m_drawCutPanelAction) m_drawCutPanelAction->setChecked(true);
    m_drawCutPanelAuto = false;  // opened by hand: stays after a DrawCut ends
    refreshDrawCutPanel();
}

void MainWindow::refreshDrawCutPanel()
{
    if (!m_drawCutPanel) return;
    if (m_cutterList) {  // card DCUT-LIST: the list follows the document; nothing to click while a command runs
        m_cutterList->setEnabled(!m_runner.active());
        m_cutterList->refresh();
    }
    const bool running = m_runner.active() && isDrawCut(m_runner.runningName());
    if (running) {
        m_drawCutPanel->showOptions(m_runner.prompt().options, qtr("Drawing: %1", QString::fromStdString(m_runner.prompt().text)),
                                    {QStringLiteral("Apply"), QStringLiteral("Cancel")});
        return;
    }
    QStringList actions{QStringLiteral("Apply"), QStringLiteral("Repeat")};
    if (m_runner.active()) {  // another command: nothing to change here until it ends
        m_drawCutPanel->showOptions({}, qtr("Another command is running."), {});
        return;
    }
    const auto cutters = drawCutPanelCutters();
    if (!cutters.empty()) {
        actions << QStringLiteral("ApplyCutters") << QStringLiteral("ExtractCutter") << QStringLiteral("Rotate90");
        m_drawCutPanel->showOptions(dn::drawCutPanelOptions(m_doc, cutters.front()),
                                    cutters.size() == 1 ? qtr("Cutter %1 selected: a change remakes its cut at once.", qulonglong(cutters.front()))
                                                        : qtr("%1 cutters selected: a change remakes their cuts at once.", int(cutters.size())),
                                    actions);
        return;
    }
    m_drawCutPanel->showOptions(dn::drawCutPanelOptions(m_doc, 0), qtr("The next cut's settings. Apply starts drawing."), actions);
}

// Brought forward while DrawCut runs (and the panel before it back after), refreshed with the prompt.
void MainWindow::updateDrawCutPanel()
{
    if (!m_panels || !m_drawCutPanel) return;
    const bool running = m_runner.active() && isDrawCut(m_runner.runningName());
    if (running && m_panels->currentWidget() != m_drawCutPage) {
        m_drawCutPanelBefore = std::max(0, m_panels->currentIndex());
        if (m_balloonPanel && m_panels->currentWidget() == m_balloonPanel) m_balloonPanelPinned = false;
        m_panels->setCurrentWidget(m_drawCutPage);
        if (m_drawCutPanelAction) m_drawCutPanelAction->setChecked(true);
        m_drawCutPanelAuto = true;
    } else if (!running && m_drawCutPanelAuto && m_panels->currentWidget() == m_drawCutPage && !m_runner.active()) {
        m_drawCutPanelAuto = false;
        showPanel(m_drawCutPanelBefore);
        return;
    }
    if (m_panels->currentWidget() == m_drawCutPage) refreshDrawCutPanel();
}

void MainWindow::drawCutPanelDocChanged()
{
    if (m_drawCutPanel && m_panels && m_panels->currentWidget() == m_drawCutPage && !m_runner.active()) refreshDrawCutPanel();
}

// Card DCUT-LIST: rows clicked in the Cutters list: those cutters selected (the shown ones; a hidden frame cannot be) and
// framed in the active view with room round them, the view's direction kept (as ZoomSelected).
void MainWindow::cutterListPick(const std::vector<dn::ObjectId>& cutters)
{
    if (m_runner.active()) return;
    m_doc.setSelection(cutters);
    ON_BoundingBox box;
    for (dn::ObjectId id : cutters)
        if (const dn::Object* o = m_doc.find(id); o && o->geometry) box.Union(o->geometry->BoundingBox());
    if (!box.IsValid()) return;
    const double d = box.Diagonal().Length();
    box.m_min -= ON_3dVector(d, d, d);
    box.m_max += ON_3dVector(d, d, d);
    if (ViewportWidget* v = activeViewport()) v->zoomTo(box);
}

void MainWindow::drawCutPanelSet(const QString& option, const QString& value)
{
    const QString word = value.isEmpty() ? option : option + u'=' + value;
    if (m_runner.active() && isDrawCut(m_runner.runningName())) {
        m_runner.typed(word.toStdString());  // as typed: the command line and the preview follow
        replayHover();
        refreshDrawCutPanel();
        return;
    }
    if (m_runner.active()) return;
    if (!drawCutPanelCutters().empty()) {
        // The selected cutters changed at once (EditCutters, one undo step).
        m_runner.start("EditCutters", word.toStdString());
        refreshDrawCutPanel();
        return;
    }
    const std::string why = dn::setDrawCutDefault(m_doc, option.toStdString(), value.toStdString());
    if (!why.empty()) say(QString::fromStdString(why));
    else say(qtr("Next DrawCut: %1", word));
    refreshDrawCutPanel();
}

void MainWindow::drawCutPanelAction(const QString& action)
{
    const bool running = m_runner.active() && isDrawCut(m_runner.runningName());
    if (action.startsWith(u"Preset ")) {
        // Card DCUT-4: a common cut: its options typed into the running DrawCut (the drawing goes on with them), else a
        // DrawCut started with them (a selected cutter is let go first, so it is not taken for the object to cut).
        const QStringList words = action.mid(7).split(u' ', Qt::SkipEmptyParts);
        if (running) {
            for (const QString& w : words) m_runner.typed(w.toStdString());
        } else if (!m_runner.active()) {
            for (dn::ObjectId id : m_doc.selected())
                if (const dn::Object* o = m_doc.find(id); o && dn::cutSpecOf(*o)) {
                    m_doc.clearSelection();
                    break;
                }
            m_runner.start("DrawCut", words.join(u' ').toStdString());
        }
        if (ViewportWidget* v = activeViewport()) v->setFocus();
        replayHover();
        refreshDrawCutPanel();
        return;
    }
    if (action == u"Apply") {
        if (running) m_runner.input(dn::Input::enter());
        else if (!m_runner.active()) m_runner.start("DrawCut", "");
        if (ViewportWidget* v = activeViewport()) v->setFocus();
    } else if (action == u"Cancel") {
        if (running) m_runner.input(dn::Input::escape());
    } else if (action == u"Repeat") {
        if (running) m_runner.typed("Repeat");
        else if (!m_runner.active()) m_runner.start("DrawCut", "Repeat");
    } else if (action == u"Rotate90") {
        if (running) m_runner.typed("Rotate90");
        else if (!m_runner.active() && !drawCutPanelCutters().empty()) m_runner.start("EditCutters", "Rotate90");
    } else if (action == u"ApplyCutters" || action == u"ExtractCutter") {
        if (running) m_runner.input(dn::Input::escape());
        if (!m_runner.active()) m_runner.start(action.toStdString(), "");
    }
    replayHover();
    refreshDrawCutPanel();
}

QJsonObject MainWindow::drawCutUiRequest(const QJsonObject& req)
{
    if (!m_drawCutPanel) return QJsonObject{{"ok", false}, {"error", QStringLiteral("no DrawCut panel")}};
    if (req.value(QStringLiteral("show")).toBool()) showDrawCutPanel();
    QString why;
    if (req.contains(QStringLiteral("click"))) {
        const QJsonObject c = req.value(QStringLiteral("click")).toObject();
        if (!m_drawCutPanel->click(c.value(QStringLiteral("option")).toString(), c.value(QStringLiteral("value")).toString()))
            why = QStringLiteral("no usable button %1 %2").arg(c.value(QStringLiteral("option")).toString(), c.value(QStringLiteral("value")).toString());
    }
    if (req.contains(QStringLiteral("edit"))) {
        const QJsonObject e = req.value(QStringLiteral("edit")).toObject();
        if (!m_drawCutPanel->edit(e.value(QStringLiteral("option")).toString(), e.value(QStringLiteral("field")).toString(),
                                  e.value(QStringLiteral("text")).toString()))
            why = QStringLiteral("no usable field %1 %2").arg(e.value(QStringLiteral("option")).toString(), e.value(QStringLiteral("field")).toString());
    }
    QJsonObject on;
    for (const auto& b : m_drawCutPanel->buttons())
        if (m_drawCutPanel->isOn(b.option, b.value)) on[b.option + (b.value.isEmpty() ? QString() : u'=' + b.value)] = true;
    // Card DCUT-LIST: the Cutters list: {"click": id, "extend": bool} a row, {"group": id}, {"eye": id}, {"cut": id},
    // {"menu": "Rename|Duplicate|Delete|Apply|SelectTarget", "ids": [...], "text": "..."}; the answer's "list" says what
    // it shows and how long its last refresh took.
    if (req.contains(QStringLiteral("list")) && m_cutterList) {
        const QJsonObject l = req.value(QStringLiteral("list")).toObject();
        m_cutterList->refresh();
        bool done = true;
        auto idOf = [&](const char* k) { return dn::ObjectId(l.value(QLatin1String(k)).toDouble()); };
        if (l.contains(QStringLiteral("click"))) done = m_cutterList->clickRow(idOf("click"), l.value(QStringLiteral("extend")).toBool());
        else if (l.contains(QStringLiteral("group"))) done = m_cutterList->clickGroup(idOf("group"));
        else if (l.contains(QStringLiteral("eye"))) done = m_cutterList->clickEye(idOf("eye"));
        else if (l.contains(QStringLiteral("cut"))) done = m_cutterList->clickCut(idOf("cut"));
        else if (l.contains(QStringLiteral("menu"))) {
            std::vector<dn::ObjectId> ids;
            for (const auto& v : l.value(QStringLiteral("ids")).toArray()) ids.push_back(dn::ObjectId(v.toDouble()));
            done = m_cutterList->menuAction(l.value(QStringLiteral("menu")).toString(), ids,
                                            l.contains(QStringLiteral("text")) ? l.value(QStringLiteral("text")).toString() : QString());
        }
        if (!done && why.isEmpty()) why = QStringLiteral("the list has no such row or entry");
        refreshDrawCutPanel();
    }
    QJsonObject out{{"ok", why.isEmpty()},
                    {"visible", m_panels && m_panels->currentWidget() == m_drawCutPage},
                    {"state", m_drawCutPanel->stateText()},
                    {"on", on}};
    if (m_cutterList) {
        QJsonArray rows, sel;
        for (const QString& t : m_cutterList->rowTexts()) rows.append(t);
        for (dn::ObjectId id : m_cutterList->selectedRows()) sel.append(qint64(id));
        out["list"] = QJsonObject{{"title", m_cutterList->titleText()}, {"rows", rows}, {"selected", sel},
                                  {"ms", m_cutterList->lastRefreshMs()}, {"rebuilds", m_cutterList->rebuilds()}};
    }
    if (!why.isEmpty()) out["error"] = why;
    return out;
}
