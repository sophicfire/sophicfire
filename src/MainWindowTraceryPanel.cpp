// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The Tracery panel in the window (docs/commands/tracery.md section 19; TraceryPanel.h): a page of the right-hand
// column with its icon in the strip, the command TraceryPanel that shows it (again: back to Layers), its refresh when
// the model changes, and tracery_panel_ui on the control channel (tests and pictures only: what the panel shows, a
// value set as its slider sets it with every move timed, the replay moved, the check run).
// Batch 2: clicks and moves of the mouse in the views reach the panel through one event filter on the application (only
// while the panel draws its construction there; a press it does not take goes on to the view as before).
#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QSlider>
#include <QStackedWidget>
#include <QToolBar>
#include <QTreeWidget>
#include <algorithm>

#include "Language.h"
#include "MainWindow.h"
#include "PlaceholderIcon.h"
#include "TraceryPanel.h"
#include "ViewportWidget.h"
#include "core/Framing.h"
#include "core/TraceryDoc.h"

namespace tr = dn::tracery;

namespace {

dn::Projector panelProjector(const ViewportWidget* vp)
{
    return [vp](const ON_3dPoint& p) {
        if (!vp->inFrontOfCamera(p) || vp->clippedAway(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        const QPointF s = vp->worldToScreen(p);
        return ON_2dPoint(s.x(), s.y());
    };
}

// A left click in a view on a construction circle, line or point the panel shows there is the panel's (its row chosen,
// or its name put into the field that waits for it): the press and its release stop here. Everything else goes on.
class TraceryPanelFilter : public QObject {
public:
    TraceryPanelFilter(TraceryPanel* panel, std::function<bool()> allowed) : QObject(panel), m_panel(panel), m_allowed(std::move(allowed))
    {
        setObjectName(QStringLiteral("traceryPanelFilter"));
    }

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        const QEvent::Type t = e->type();
        if (t != QEvent::MouseButtonPress && t != QEvent::MouseMove && t != QEvent::MouseButtonRelease) return false;
        if (!m_panel || (!m_taken && !m_panel->takesClicks())) return false;
        auto* vp = qobject_cast<ViewportWidget*>(o);
        if (!vp) return false;
        auto* me = static_cast<QMouseEvent*>(e);
        if (t == QEvent::MouseButtonPress) {
            if (me->button() != Qt::LeftButton || me->modifiers() != Qt::NoModifier || !m_allowed()) return false;
            if (!m_panel->viewPress(panelProjector(vp), me->position())) return false;
            m_taken = vp;
            return true;
        }
        if (t == QEvent::MouseMove) {
            if (m_taken) return vp == m_taken;  // between the press taken and its release nothing is dragged
            if (!me->buttons() && m_allowed()) m_panel->viewHover(panelProjector(vp), me->position());
            return false;
        }
        if (m_taken && vp == m_taken && me->button() == Qt::LeftButton) {
            m_taken = nullptr;
            return true;
        }
        return false;
    }

private:
    QPointer<TraceryPanel> m_panel;
    std::function<bool()> m_allowed;
    QPointer<ViewportWidget> m_taken;
};

}  // namespace

void MainWindow::addTraceryPanel(QStackedWidget* stack, QToolBar* strip, QActionGroup* group)
{
    TraceryPanel::Hooks h;
    h.run = [this](const QString& command, const QString& args) {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        m_runner.start(command.toStdString(), args.toStdString());
        m_prompt->setFocus();
    };
    h.say = [this](const QString& s) { say(s); };
    h.redraw = [this] {
        for (ViewportWidget* v : m_viewports) v->update();
    };
    h.busy = [this] { return m_runner.active(); };
    h.frameAll = [this] {
        const ON_BoundingBox box = dn::zoomBox(m_doc, false);
        if (!box.IsValid()) return;
        for (ViewportWidget* v : m_viewports) v->zoomTo(box);
    };
    h.askSaveFile = [this](const QString& title, const QString& filter) { return QFileDialog::getSaveFileName(this, title, QString(), filter); };
    m_traceryPanel = new TraceryPanel(m_doc, h, stack);
    // Before installTraceryHandles: its filter is asked first, so a grip of a selected arc under the cursor stays a grip.
    qApp->installEventFilter(new TraceryPanelFilter(m_traceryPanel, [this] { return !m_runner.active(); }));
    const int index = stack->addWidget(m_traceryPanel);
    const QString art = QStringLiteral("curve.tracery_panel");
    QAction* a = strip->addAction(PlaceholderIcon::hasArtwork(art) ? PlaceholderIcon::forCommand(art, QStringLiteral("Tracery"), true)
                                                                   : PlaceholderIcon::make(QStringLiteral("Tracery"), false),
                                  qtr("Tracery"));
    a->setToolTip(qtr("Tracery (TraceryPanel): make a tracery from an example's picture, change it with pictures and sliders, delete it, see how it is constructed"));
    a->setCheckable(true);
    group->addAction(a);
    connect(a, &QAction::triggered, this, [this, index] {
        showPanel(index);
        m_traceryPanel->refresh();
    });
}

bool MainWindow::runTraceryPanelCommand(const QString& name)
{
    if (name.trimmed().compare(QStringLiteral("TraceryPanel"), Qt::CaseInsensitive) != 0) return false;
    if (!m_traceryPanel || !m_panels) return true;
    showPanel(m_panels->currentWidget() == m_traceryPanel ? 0 : m_panels->indexOf(m_traceryPanel));
    if (m_panels->currentWidget() == m_traceryPanel) m_traceryPanel->refresh();
    for (ViewportWidget* v : m_viewports) v->update();  // what it drew over the model goes with it
    return true;
}

void MainWindow::traceryPanelDocChanged()
{
    if (m_traceryPanel && m_panels && m_panels->currentWidget() == m_traceryPanel) m_traceryPanel->refreshSoon();
}

// tracery_panel_ui (the control channel only): op=show, op=state, op=choose name=, op=set name= value= (kept: one undo
// step), op=drag name= from= to= steps= (the value moved as the slider moves it, every move with the views painted and
// timed, then released), op=stage stage= (the replay, timed with the views painted), op=play (every stage once),
// op=check use= metal=, op=mark index=, op=press button=.
// Batch 2: op=focus name= (a row chosen; empty: none), op=construction on=, op=click viewport= at=[x,y] (a point of the
// graph's plane: a real left click sent to that view there; hover=true: only moved over it), op=edit name= (empty: a
// new step) with form=, fields={"0": "O", "extra": "near:A", "name": ..., "note": ..., "text": ...}, arm=, then
// op=fields (the same keys, an editor that is open), op=commit, op=cancel; op=remove name= then op=answer yes=.
QJsonObject MainWindow::traceryPanelUi(const QJsonObject& req)
{
    auto fail = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };
    TraceryPanel* p = m_traceryPanel;
    if (!p || !m_panels) return fail(QStringLiteral("No Tracery panel."));
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("state"));
    auto repaintAll = [this] {
        for (ViewportWidget* v : m_viewports)
            if (v->isVisible()) v->repaint();
    };
    auto treeRows = [](QTreeWidget* t) {
        QJsonArray a;
        for (int i = 0; i < t->topLevelItemCount(); ++i) {
            QTreeWidgetItem* it = t->topLevelItem(i);
            QJsonArray cols;
            for (int c = 0; c < t->columnCount(); ++c) cols.append(it->text(c));
            QJsonObject o{{"cells", cols}};
            QJsonArray kids;
            for (int k = 0; k < it->childCount(); ++k) kids.append(it->child(k)->text(0));
            if (!kids.isEmpty()) o["under"] = kids;
            a.append(o);
        }
        return a;
    };
    auto state = [&]() {
        const tr::Table& t = p->table();
        QJsonArray roots;
        for (const tr::RootRow& r : t.roots) {
            QJsonObject o{{"name", QString::fromStdString(r.name)}, {"text", QString::fromStdString(r.text)}, {"note", QString::fromStdString(r.note)}};
            o["kind"] = r.kind == tr::RootRow::Kind::Choice ? "choice" : r.kind == tr::RootRow::Kind::Whole ? "whole" : r.kind == tr::RootRow::Kind::Point ? "point" : "number";
            if (r.kind == tr::RootRow::Kind::Number || r.kind == tr::RootRow::Kind::Whole) o["lo"] = r.lo, o["hi"] = r.hi;
            if (QComboBox* c = p->rootChoice(QString::fromStdString(r.name))) o["shown"] = c->currentText();
            else if (QDoubleSpinBox* b = p->rootBox(QString::fromStdString(r.name))) o["shown"] = b->value();
            roots.append(o);
        }
        QJsonArray list;
        for (int i = 0; i < p->list()->topLevelItemCount(); ++i)
            list.append(QJsonObject{{"name", p->list()->topLevelItem(i)->text(0)}, {"what", p->list()->topLevelItem(i)->text(1)}});
        QJsonObject editor{{"open", p->editorOpen()}};
        if (p->editorOpen()) {
            editor["form"] = p->editorForm();
            editor["line"] = p->editorLine();
            editor["status"] = p->editorStatus();
            editor["reads"] = p->editorReads();
            editor["armed"] = p->armedSlot();
            if (auto* ok = p->findChild<QPushButton*>(QStringLiteral("edOk"))) editor["ok_in_view"] = !ok->visibleRegion().isEmpty();
            if (auto* box = p->findChild<QComboBox*>(QStringLiteral("edForm"))) editor["form_in_view"] = !box->visibleRegion().isEmpty();
            QJsonArray forms;
            if (auto* box = p->findChild<QComboBox*>(QStringLiteral("edForm")))
                for (int i = 0; i < box->count(); ++i) forms.append(box->itemText(i));
            editor["forms"] = forms;
            QJsonArray slots_;
            for (int i = 0;; ++i) {
                auto* e = p->findChild<QLineEdit*>(QStringLiteral("edSlot%1").arg(i));
                if (!e) break;
                slots_.append(e->text());
            }
            editor["fields"] = slots_;
        }
        QJsonObject tools;
        for (const char* name : {"AddStep", "ChangeStep", "RemoveStep", "Construction"})
            if (QPushButton* b = p->button(QString::fromLatin1(name))) tools[QString::fromLatin1(name)] = b->isEnabled();
        QString currentRow;
        if (QTreeWidgetItem* it = p->steps()->currentItem()) currentRow = it->data(0, Qt::UserRole + 1).toString();
        auto* removeText = p->findChild<QLabel*>(QStringLiteral("removeText"));
        if (auto* yes = p->findChild<QPushButton*>(QStringLiteral("removeYes")); yes && !p->removing().isEmpty()) tools["remove_in_view"] = !yes->visibleRegion().isEmpty();
        QJsonArray options;
        for (const QString& o : p->optionsShown()) options.append(QJsonObject{{"name", o}, {"value", p->optionValue(o)}});
        auto partShown = [&](const char* name) {
            const QWidget* w = p->findChild<QWidget*>(QString::fromLatin1(name));
            return w && !w->isHidden();
        };
        QJsonArray pictures;
        for (int i = 0; i < p->list()->topLevelItemCount(); ++i) pictures.append(!p->list()->topLevelItem(i)->icon(0).isNull());
        auto* deleteText = p->findChild<QLabel*>(QStringLiteral("deleteText"));
        int curves = 0;
        if (!p->current().isEmpty())
            for (const tr::Entry& e : tr::entries(m_doc))
                if (e.name == p->current().toStdString()) curves = int(tr::productObjects(m_doc, e.graph).size());
        return QJsonObject{{"ok", true},
                           {"options", options},
                           {"parts", QJsonObject{{"start", p->startShown()}, {"design", partShown("traceryDesign")}, {"values", partShown("traceryValues")},
                                                 {"steps", partShown("tracerySteps_part")}, {"steps_open", p->stepsOpen()}, {"list", !p->list()->isHidden()}}},
                           {"notice", p->notice()},
                           {"deleting", p->deleting()},
                           {"delete_text", deleteText && !p->deleting().isEmpty() ? deleteText->text() : QString()},
                           {"pictures", pictures},
                           {"curves", curves},
                           {"objects", int(m_doc.objects().size())},
                           {"focus", p->focus()},
                           {"row", currentRow},
                           {"hover", p->hover()},
                           {"construction", p->constructionShown()},
                           {"takes_clicks", p->takesClicks()},
                           {"editor", editor},
                           {"removing", p->removing()},
                           {"remove_text", removeText && !p->removing().isEmpty() ? removeText->text() : QString()},
                           {"tools", tools},
                           {"shown", m_panels->currentWidget() == p},
                           {"current", p->current()},
                           {"list", list},
                           {"summary", p->summary()->text()},
                           {"roots", roots},
                           {"rows", treeRows(p->steps())},
                           {"steps", int(t.steps.size())},
                           {"products", int(t.products.size())},
                           {"failed", t.failed},
                           {"blocked", t.blocked},
                           {"stages", p->stageCount()},
                           {"stage", p->replay()->value()},
                           {"caption", p->caption()->text()},
                           {"overlay", p->overlayShown()},
                           {"fit_width", p->fitWidth()},
                           {"width", p->width()},
                           {"check", treeRows(p->checkTable())},
                           {"undo_steps", int(m_doc.undoNames().size())}};
    };
    if (op == u"show") {
        showPanel(m_panels->indexOf(p));
        p->refresh();
        return state();
    }
    if (op == u"state") {
        if (req.value(QStringLiteral("refresh")).toBool(true)) p->refresh();  // refresh=false: what it shows now, as it followed by itself
        return state();
    }
    if (op == u"choose") {
        if (!p->choose(req.value(QStringLiteral("name")).toString())) return fail(QStringLiteral("No tracery of that name."));
        return state();
    }
    if (op == u"set") {
        const QJsonValue v = req.value(QStringLiteral("value"));
        const QString text = v.isString() ? v.toString() : QString::number(v.toDouble(), 'g', 12);
        const bool ok = p->setRoot(req.value(QStringLiteral("name")).toString(), text);
        QJsonObject o = state();
        o["ok"] = ok;
        return o;
    }
    if (op == u"drag") {
        const QString name = req.value(QStringLiteral("name")).toString();
        const double from = req.value(QStringLiteral("from")).toDouble(), to = req.value(QStringLiteral("to")).toDouble();
        const int steps = std::clamp(req.value(QStringLiteral("steps")).toInt(30), 1, 2000);
        const size_t undoBefore = m_doc.undoNames().size();
        double sum = 0, worst = 0, coreSum = 0, coreWorst = 0;
        QElapsedTimer all;
        all.start();
        for (int i = 0; i <= steps; ++i) {
            QElapsedTimer t;
            t.start();
            if (!p->setRootLive(name, from + (to - from) * i / steps)) {
                p->endLive(false);
                return fail(QStringLiteral("%1 is not a value of this tracery (or a command is running).").arg(name));
            }
            repaintAll();
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            const double ms = t.nsecsElapsed() / 1e6;
            sum += ms, worst = std::max(worst, ms);
            coreSum += p->lastLiveMs(), coreWorst = std::max(coreWorst, p->lastLiveMs());
        }
        const double wall = all.nsecsElapsed() / 1e6;
        QElapsedTimer rel;
        rel.start();
        const int held = int(tr::productObjects(m_doc, p->current().toStdString()).size());  // what the model holds before the release
        if (!req.value(QStringLiteral("hold")).toBool(false)) p->endLive(req.value(QStringLiteral("keep")).toBool(true));
        const double releaseMs = rel.nsecsElapsed() / 1e6;
        QJsonObject o = state();
        o["curves_before_release"] = held;
        o["frames"] = QJsonObject{{"moves", steps + 1}, {"mean_ms", sum / (steps + 1)}, {"max_ms", worst}, {"core_mean_ms", coreSum / (steps + 1)},
                                  {"core_max_ms", coreWorst}, {"wall_ms", wall}, {"release_ms", releaseMs}};
        o["undo_added"] = int(m_doc.undoNames().size() - undoBefore);
        return o;
    }
    if (op == u"release") {  // a drag held (hold=true) let go
        p->endLive(req.value(QStringLiteral("keep")).toBool(true));
        return state();
    }
    if (op == u"option") {  // a design's option: kept (value=), or dragged as its slider drags it (from=, to=, steps=)
        const QString name = req.value(QStringLiteral("name")).toString();
        const size_t undoBefore = m_doc.undoNames().size();
        if (req.contains(QStringLiteral("value"))) {
            const QJsonValue v = req.value(QStringLiteral("value"));
            QElapsedTimer t;
            t.start();
            const bool ok = p->setOption(name, v.isString() ? v.toString() : QString::number(v.toDouble(), 'g', 12));
            repaintAll();
            QJsonObject o = state();
            o["ok"] = ok;
            o["ms"] = t.nsecsElapsed() / 1e6;
            o["undo_added"] = int(m_doc.undoNames().size() - undoBefore);
            return o;
        }
        const double from = req.value(QStringLiteral("from")).toDouble(), to = req.value(QStringLiteral("to")).toDouble();
        const int steps = std::clamp(req.value(QStringLiteral("steps")).toInt(30), 1, 2000);
        double sum = 0, worst = 0, core = 0, coreWorst = 0;
        QJsonArray curves;
        for (int i = 0; i <= steps; ++i) {
            QElapsedTimer t;
            t.start();
            p->setOptionLive(name, from + (to - from) * i / steps);
            core += p->lastLiveMs(), coreWorst = std::max(coreWorst, p->lastLiveMs());
            repaintAll();
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            const double ms = t.nsecsElapsed() / 1e6;
            sum += ms, worst = std::max(worst, ms);
            curves.append(int(tr::productObjects(m_doc, p->current().toStdString()).size()));
        }
        QElapsedTimer rel;
        rel.start();
        if (!req.value(QStringLiteral("hold")).toBool(false)) p->endLive(req.value(QStringLiteral("keep")).toBool(true));
        const double releaseMs = rel.nsecsElapsed() / 1e6;
        QJsonObject o = state();
        o["frames"] = QJsonObject{{"moves", steps + 1}, {"mean_ms", sum / (steps + 1)}, {"max_ms", worst}, {"core_mean_ms", core / (steps + 1)},
                                  {"core_max_ms", coreWorst}, {"release_ms", releaseMs}};
        o["curves_while"] = curves;
        o["undo_added"] = int(m_doc.undoNames().size() - undoBefore);
        return o;
    }
    if (op == u"new") {
        const size_t undoBefore = m_doc.undoNames().size();
        QElapsedTimer t;
        t.start();
        const bool ok = p->newDesign(req.value(QStringLiteral("example")).toString());
        repaintAll();
        QJsonObject o = state();
        o["ok"] = ok;
        o["ms"] = t.nsecsElapsed() / 1e6;
        o["undo_added"] = int(m_doc.undoNames().size() - undoBefore);
        return o;
    }
    if (op == u"delete") {
        const QStringList with = p->askDelete(req.value(QStringLiteral("name")).toString());
        QCoreApplication::processEvents();
        QJsonObject o = state();
        o["with"] = QJsonArray::fromStringList(with);
        return o;
    }
    if (op == u"answer_delete") {
        const size_t undoBefore = m_doc.undoNames().size();
        const bool done = p->answerDelete(req.value(QStringLiteral("yes")).toBool(false));
        repaintAll();
        QJsonObject o = state();
        o["done"] = done;
        o["undo_added"] = int(m_doc.undoNames().size() - undoBefore);
        return o;
    }
    if (op == u"steps") {
        p->openSteps(req.value(QStringLiteral("open")).toBool(true));
        QCoreApplication::processEvents();
        return state();
    }
    if (op == u"stage" || op == u"play") {
        const int n = p->stageCount();
        const int first = op == u"play" ? 0 : req.value(QStringLiteral("stage")).toInt(n), last = op == u"play" ? n : first;
        double sum = 0, worst = 0;
        int count = 0;
        for (int s = first; s <= last; ++s) {
            QElapsedTimer t;
            t.start();
            p->replay()->setValue(std::clamp(s, 0, n));
            repaintAll();
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            const double ms = t.nsecsElapsed() / 1e6;
            sum += ms, worst = std::max(worst, ms), ++count;
        }
        QJsonObject o = state();
        o["frames"] = QJsonObject{{"stages", count}, {"mean_ms", count ? sum / count : 0}, {"max_ms", worst}};
        return o;
    }
    if (op == u"check") {
        if (req.contains(QStringLiteral("use"))) {
            auto* use = p->findChild<QComboBox*>(QStringLiteral("traceryUse"));
            const int i = use ? use->findData(req.value(QStringLiteral("use")).toString().toLower()) : -1;
            if (i < 0) return fail(QStringLiteral("use is jewellery or panel."));
            use->setCurrentIndex(i);
        }
        if (req.contains(QStringLiteral("metal"))) {
            auto* metal = p->findChild<QComboBox*>(QStringLiteral("traceryMetal"));
            const int i = metal ? metal->findData(req.value(QStringLiteral("metal")).toString().toLower()) : -1;
            if (i < 0) return fail(QStringLiteral("No such metal."));
            metal->setCurrentIndex(i);
        }
        QElapsedTimer t;
        t.start();
        p->runCheck();
        QJsonObject o = state();
        o["check_ms"] = t.nsecsElapsed() / 1e6;
        o["note"] = p->findChild<QLabel*>(QStringLiteral("traceryCheckNote")) ? p->findChild<QLabel*>(QStringLiteral("traceryCheckNote"))->text() : QString();
        return o;
    }
    if (op == u"mark") {
        // the n-th problem row (counted over the whole table) clicked
        int want = req.value(QStringLiteral("index")).toInt(0), seen = 0;
        QTreeWidget* t = p->checkTable();
        for (int i = 0; i < t->topLevelItemCount(); ++i)
            for (int k = 0; k < t->topLevelItem(i)->childCount(); ++k)
                if (seen++ == want) {
                    emit t->itemClicked(t->topLevelItem(i)->child(k), 0);
                    repaintAll();
                    QJsonObject o = state();
                    o["mark"] = t->topLevelItem(i)->child(k)->text(0);
                    return o;
                }
        return fail(QStringLiteral("The check lists %1 places.").arg(seen));
    }
    if (op == u"press") {
        QPushButton* b = p->button(req.value(QStringLiteral("button")).toString());
        if (!b) return fail(QStringLiteral("No such button."));
        if (!b->isEnabled()) return fail(QStringLiteral("That button is off now."));
        b->click();
        return state();
    }
    if (op == u"focus") {
        if (!p->setFocus(req.value(QStringLiteral("name")).toString())) return fail(QStringLiteral("No step or product of that name."));
        repaintAll();
        return state();
    }
    if (op == u"construction") {
        p->showConstruction(req.value(QStringLiteral("on")).toBool(true));
        repaintAll();
        return state();
    }
    if (op == u"click") {
        const QString title = req.value(QStringLiteral("viewport")).toString(QStringLiteral("Top"));
        ViewportWidget* vp = nullptr;
        for (ViewportWidget* v : m_viewports)
            if (!vp && v->isVisible() && v->title().compare(title, Qt::CaseInsensitive) == 0) vp = v;
        if (!vp) return fail(QStringLiteral("No viewport %1.").arg(title));
        auto g = tr::loadGraph(m_doc, [&] {
            for (const tr::Entry& e : tr::entries(m_doc))
                if (QString::fromStdString(e.name) == p->current()) return e.graph;
            return std::string();
        }());
        if (!g) return fail(QStringLiteral("No tracery is shown."));
        const QJsonArray at = req.value(QStringLiteral("at")).toArray();
        const QPointF pos = vp->worldToScreen(g->plane.PointAt(at.at(0).toDouble(), at.at(1).toDouble()));
        auto send = [&](QEvent::Type type, Qt::MouseButton button, Qt::MouseButtons buttons) {
            QMouseEvent e(type, pos, vp->mapToGlobal(pos), button, buttons, Qt::NoModifier);
            QApplication::sendEvent(vp, &e);
        };
        QElapsedTimer t;
        t.start();
        send(QEvent::MouseMove, Qt::NoButton, Qt::NoButton);
        const double hoverMs = t.nsecsElapsed() / 1e6;
        if (!req.value(QStringLiteral("hover")).toBool(false)) {
            send(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton);
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        repaintAll();
        QJsonObject o = state();
        o["screen"] = QJsonArray{pos.x(), pos.y()};
        o["hover_ms"] = hoverMs;
        return o;
    }
    auto setFields = [&](const QJsonObject& fields) {
        QStringList refused;
        for (auto it = fields.begin(); it != fields.end(); ++it)
            if (!p->setEditorField(it.key(), it.value().isString() ? it.value().toString() : QString::number(it.value().toDouble(), 'g', 12))) refused << it.key();
        return refused;
    };
    if (op == u"edit" || op == u"fields") {
        if (op == u"edit" && !p->openEditor(req.value(QStringLiteral("name")).toString())) return fail(QStringLiteral("No step or product of that name."));
        if (!p->editorOpen()) return fail(QStringLiteral("No step is being written."));
        if (req.contains(QStringLiteral("form")) && !p->setEditorForm(req.value(QStringLiteral("form")).toString())) return fail(QStringLiteral("No such form."));
        const QStringList refused = setFields(req.value(QStringLiteral("fields")).toObject());
        if (req.contains(QStringLiteral("arm"))) p->armEditorSlot(req.value(QStringLiteral("arm")).toInt(-1));
        QElapsedTimer t;
        t.start();
        repaintAll();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QJsonObject o = state();
        o["paint_ms"] = t.nsecsElapsed() / 1e6;
        if (!refused.isEmpty()) o["refused"] = QJsonArray::fromStringList(refused);
        return o;
    }
    if (op == u"commit" || op == u"cancel") {
        if (!p->editorOpen()) return fail(QStringLiteral("No step is being written."));
        const size_t undoBefore = m_doc.undoNames().size();
        QElapsedTimer t;
        t.start();
        bool done = true;
        if (op == u"commit") done = p->commitEditor();
        else p->closeEditor();
        const double ms = t.nsecsElapsed() / 1e6;
        repaintAll();
        QJsonObject o = state();
        o["done"] = done;
        o["ms"] = ms;
        o["undo_added"] = int(m_doc.undoNames().size() - undoBefore);
        return o;
    }
    if (op == u"remove") {
        const QStringList with = p->askRemove(req.value(QStringLiteral("name")).toString());
        if (p->removing().isEmpty()) return fail(QStringLiteral("No step or product of that name."));
        repaintAll();
        QJsonObject o = state();
        o["with"] = QJsonArray::fromStringList(with);
        return o;
    }
    if (op == u"answer") {
        if (p->removing().isEmpty()) return fail(QStringLiteral("Nothing waits to be removed."));
        const size_t undoBefore = m_doc.undoNames().size();
        QElapsedTimer t;
        t.start();
        const bool done = p->answerRemove(req.value(QStringLiteral("yes")).toBool(false));
        const double ms = t.nsecsElapsed() / 1e6;
        repaintAll();
        QJsonObject o = state();
        o["done"] = done;
        o["ms"] = ms;
        o["undo_added"] = int(m_doc.undoNames().size() - undoBefore);
        return o;
    }
    return fail(QStringLiteral("tracery_panel_ui op is show, state, choose, set, drag, stage, play, check, mark, press, focus, construction, click, edit, fields, "
                               "commit, cancel, remove or answer."));
}
