// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The Tracery panel on a real document (docs/commands/tracery.md section 19, TraceryPanel.h): the list, the values'
// controls by kind, a value kept as one undo step, a value dragged live (the curves and bars follow at every move,
// nothing recorded until the release, the release one undo step, a drag given up leaves the model as it was), the steps
// table with a failed step's reason, the replay, the buttons' commands, the making check with its places. Called from
// the panel tests' main (tests/test_layers_panel.cpp).
#include <QAbstractButton>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QToolButton>
#include <QTreeWidget>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include "TraceryPanel.h"
#include "core/Document.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryMotifs.h"
#include "core/TraceryPattern.h"

#include <QKeyEvent>
#include <QLineEdit>
#include <QShortcut>

namespace tr = dn::tracery;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_tracery_panel.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

ON_BoundingBox boxOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? o->geometry->BoundingBox() : ON_BoundingBox();
}
double rootNow(const dn::Document& doc, const std::string& graph, const std::string& root)
{
    auto g = tr::loadGraph(doc, graph);
    if (!g) return -1;
    const tr::Evaluation e = tr::evaluate(*g);
    const tr::ItemResult* r = e.item(root);
    return r ? r->value.number : -1;
}
QTreeWidgetItem* rowNamed(QTreeWidget* t, const QString& name)
{
    for (int i = 0; i < t->topLevelItemCount(); ++i)
        if (t->topLevelItem(i)->text(0) == name) return t->topLevelItem(i);
    return nullptr;
}
}  // namespace

void traceryPanelChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    QStringList said, ran;
    int redraws = 0;
    bool busy = false;
    TraceryPanel::Hooks h;
    h.run = [&](const QString& c, const QString& a) { ran << (a.isEmpty() ? c : c + QLatin1Char(' ') + a); };
    h.say = [&](const QString& s) { said << s; };
    h.redraw = [&] { ++redraws; };
    h.busy = [&] { return busy; };
    TraceryPanel panel(doc, h);
    panel.resize(340, 900);
    panel.show();
    QCoreApplication::processEvents();

    // ---- an empty model: the examples to start from, and nothing that has nothing to work on (batch 3)
    auto shown = [&](const char* name) {
        const QWidget* w = panel.findChild<QWidget*>(QString::fromLatin1(name));
        return w && !w->isHidden();
    };
    CHECK(panel.list()->topLevelItemCount() == 0);
    CHECK(panel.current().isEmpty());
    CHECK(panel.summary()->text().contains(QStringLiteral("No tracery")) && panel.summary()->text().contains(QStringLiteral("pictures")));
    CHECK(panel.startShown() && shown("traceryStart") && !shown("traceryList"));
    CHECK(!shown("traceryDesign") && !shown("traceryValues") && !shown("tracerySteps_part") && !shown("traceryMake"));
    CHECK(panel.startPicture(QStringLiteral("rosette")) && !panel.startPicture(QStringLiteral("rosette"))->icon().isNull());
    CHECK(panel.startPicture(QStringLiteral("window")) && !panel.startPicture(QStringLiteral("nothing")));
    CHECK(!panel.overlayShown());
    CHECK(panel.fitWidth() > 0 && panel.fitWidth() <= 270);  // the panel column is narrow
    {
        // a click on a picture: that design is made, chosen, and its rows are there
        size_t u0 = doc.undoNames().size();
        said.clear();
        panel.startPicture(QStringLiteral("rosette"))->click();
        CHECK(doc.undoNames().size() == u0 + 1 && !said.isEmpty());
        CHECK(panel.list()->topLevelItemCount() == 1 && panel.current() == QStringLiteral("Tracery1"));
        CHECK(!panel.list()->topLevelItem(0)->icon(0).isNull());  // its small picture in the list
        CHECK(!panel.startShown() && shown("traceryDesign") && shown("traceryMake") && !shown("traceryValues"));
        CHECK(panel.optionValue(QStringLiteral("Motif")) == QStringLiteral("Petals") && panel.optionValue(QStringLiteral("Count")) == QStringLiteral("12"));
        CHECK(doc.selected().empty());  // not selected: the sliders' effect is seen
        const dn::ObjectId b1 = tr::barsOf(doc, "Tracery1");
        CHECK(b1 != 0);
        // New opens the examples again; the second one goes beside the first, never on top
        auto* newButton = panel.findChild<QAbstractButton*>(QStringLiteral("New"));
        CHECK(newButton && newButton->isCheckable());
        if (newButton) newButton->click();
        CHECK(panel.startShown());
        CHECK(panel.newDesign(QStringLiteral("Window")));
        CHECK(!panel.startShown() && panel.current() == QStringLiteral("Tracery2") && panel.list()->topLevelItemCount() == 2);
        const dn::ObjectId b2 = tr::barsOf(doc, "Tracery2");
        CHECK(b2 != 0 && b1 != 0 && boxOf(doc, b2).m_min.x > boxOf(doc, b1).m_max.x);
        CHECK(!panel.newDesign(QStringLiteral("NoSuchExample")));
        // while a command runs nothing is made, and the page says so
        busy = true;
        CHECK(!panel.newDesign(QStringLiteral("rosette")) && panel.list()->topLevelItemCount() == 2);
        CHECK(panel.notice().contains(QStringLiteral("command is running")));
        busy = false;
        panel.refresh();
        CHECK(panel.notice().isEmpty());
        // a pattern of the first one, then the first one deleted: it asks, names the pattern, and takes it along
        tr::PatternSpec ps;
        ps.cell = "Tracery1";
        const bool patterned = tr::applyPattern(doc, "Field1", ps, "TraceryField").ok;
        CHECK(patterned);
        panel.refresh();
        CHECK(panel.list()->topLevelItemCount() == (patterned ? 3 : 2));
        if (patterned) {
            CHECK(panel.choose(QStringLiteral("Field1")));
            CHECK(panel.summary()->text().contains(QStringLiteral("is a pattern")) && panel.summary()->text().contains(QStringLiteral("Tracery1")));
            CHECK(!shown("traceryDesign") && !shown("traceryValues") && !shown("tracerySteps_part"));  // none of its cell's values here
            auto* go = panel.findChild<QAbstractButton*>(QStringLiteral("GoTo"));
            CHECK(go && !go->isHidden());
            if (go) go->click();
            CHECK(panel.current() == QStringLiteral("Tracery1"));
        }
        u0 = doc.undoNames().size();
        const size_t objects0 = doc.objects().size();
        const QStringList with = panel.askDelete(QStringLiteral("Tracery1"));
        CHECK(with == (patterned ? QStringList({QStringLiteral("Field1")}) : QStringList()));
        CHECK(panel.deleting() == QStringLiteral("Tracery1") && shown("traceryDelete"));
        if (patterned) CHECK(panel.findChild<QLabel*>(QStringLiteral("deleteText"))->text().contains(QStringLiteral("Field1")));
        CHECK(!panel.answerDelete(false));  // Keep: nothing
        CHECK(panel.deleting().isEmpty() && !shown("traceryDelete") && doc.undoNames().size() == u0 && doc.objects().size() == objects0);
        panel.askDelete(QStringLiteral("Tracery1"));
        CHECK(panel.answerDelete(true));
        CHECK(doc.undoNames().size() == u0 + 1);  // one step
        CHECK(panel.list()->topLevelItemCount() == 1 && panel.current() == QStringLiteral("Tracery2"));
        CHECK(tr::barsOf(doc, "Tracery1") == 0 && tr::productObjects(doc, "Tracery1").empty() && tr::patternNames(doc).empty());
        doc.undo();
        panel.refresh();
        CHECK(panel.list()->topLevelItemCount() == (patterned ? 3 : 2) && tr::barsOf(doc, "Tracery1") != 0);
        CHECK(panel.askDelete(QStringLiteral("NoSuchTracery")).isEmpty() && panel.deleting().isEmpty());
        // the Delete button asks about the chosen one
        CHECK(panel.choose(QStringLiteral("Tracery2")));
        auto* del = panel.findChild<QAbstractButton*>(QStringLiteral("Delete"));
        CHECK(del && del->isEnabled());
        if (del) del->click();
        CHECK(panel.deleting() == QStringLiteral("Tracery2"));
        CHECK(panel.answerDelete(true));
        panel.askDelete(QStringLiteral("Tracery1"));
        CHECK(panel.answerDelete(true));
        CHECK(panel.list()->topLevelItemCount() == 0 && panel.startShown() && doc.objects().empty());
    }

    // ---- a design and a plain step graph
    tr::MotifSpec spec;
    auto mg = tr::motifGraph(spec, "Tracery1");
    CHECK(mg.has_value());
    if (!mg) return;
    doc.beginUndo("Tracery");
    tr::addDesign(doc, *mg, "Tracery", false);
    doc.endUndo();
    auto tre = tr::example("trefoil");
    CHECK(tre.has_value());
    if (!tre) return;
    tre->name = "Rose";
    tr::applyGraph(doc, *tre, "Tracery graph Rose");
    panel.refresh();
    CHECK(panel.list()->topLevelItemCount() == 2);
    CHECK(panel.current() == QStringLiteral("Tracery1"));  // the first one, when nothing is selected
    CHECK(panel.list()->topLevelItem(0)->text(1) == QStringLiteral("Design") && panel.list()->topLevelItem(1)->text(1) == QStringLiteral("Step graph"));
    CHECK(panel.summary()->text().isEmpty());  // a design that works: nothing to say
    CHECK(!panel.button(QStringLiteral("Edit"))->isVisible());  // a design is changed right here
    const tr::Table& t = panel.table();
    CHECK(!t.steps.empty() && t.failed == 0);
    // (batch 3) a design: the Tracery command's own rows, only those that apply; its steps folded away
    CHECK(shown("traceryDesign") && !shown("traceryValues") && shown("tracerySteps_part") && !panel.stepsOpen());
    CHECK(!panel.rootSlider(QStringLiteral("S")) && !panel.rootChoice(QStringLiteral("frame")));  // no raw construction values
    CHECK(panel.optionsShown() == QStringList({QStringLiteral("Frame"), QStringLiteral("Motif"), QStringLiteral("Count"), QStringLiteral("Size"),
                                               QStringLiteral("BarWidth"), QStringLiteral("Layers"), QStringLiteral("Cusps"), QStringLiteral("Depth")}));
    QCoreApplication::processEvents();
    CHECK(panel.optionPicture(QStringLiteral("Frame"), QStringLiteral("Circle")) && panel.optionPicture(QStringLiteral("Frame"), QStringLiteral("Circle"))->isChecked());
    CHECK(panel.optionPicture(QStringLiteral("Frame"), QStringLiteral("Arch")) && !panel.optionPicture(QStringLiteral("Frame"), QStringLiteral("Arch"))->isChecked());
    CHECK(panel.optionPicture(QStringLiteral("Motif"), QStringLiteral("Foils")) && panel.optionPicture(QStringLiteral("Motif"), QStringLiteral("Foils"))->isChecked());
    CHECK(!panel.optionPicture(QStringLiteral("Motif"), QStringLiteral("Foils"))->icon().isNull());
    CHECK(panel.optionSlider(QStringLiteral("Count")) && panel.optionSlider(QStringLiteral("Count"))->value() == 4 && panel.optionSlider(QStringLiteral("Count"))->minimum() == 3);
    CHECK(panel.optionSlider(QStringLiteral("Size")) && shown("optionSlider_Size") && shown("optionBox_Size"));
    CHECK(panel.optionValue(QStringLiteral("Size")) == QStringLiteral("100") && panel.optionValue(QStringLiteral("Levels")).isEmpty());
    CHECK(!shown("optionChoice_Arch") && !shown("optionChoice_Lights") && !shown("optionSlider_Jambs") && !shown("optionSlider_Height") &&
          !shown("optionSlider_Levels") && !shown("optionSlider_Hub"));  // nothing that would change nothing
    CHECK(panel.fitWidth() <= 270);
    panel.openSteps(true);
    CHECK(panel.stepsOpen() && panel.steps()->topLevelItemCount() == int(t.steps.size() + t.products.size()));
    panel.openSteps(false);

    // ---- an option kept: one undo step, curves and bars follow
    const dn::ObjectId bars = tr::barsOf(doc, "Tracery1");
    CHECK(bars != 0);
    const double w0 = boxOf(doc, bars).Diagonal().x;
    size_t undo0 = doc.undoNames().size();
    panel.findChild<QDoubleSpinBox*>(QStringLiteral("optionBox_Size"))->setValue(150);
    CHECK(rootNow(doc, "Tracery1", "S") == 150);
    CHECK(doc.undoNames().size() == undo0 + 1);
    const double w1 = boxOf(doc, tr::barsOf(doc, "Tracery1")).Diagonal().x;
    CHECK(std::fabs(w1 / w0 - 1.5) < 0.05);
    CHECK(panel.optionValue(QStringLiteral("Size")) == QStringLiteral("150"));
    doc.undo();
    panel.refresh();
    CHECK(rootNow(doc, "Tracery1", "S") == 100 && panel.optionValue(QStringLiteral("Size")) == QStringLiteral("100"));
    CHECK(std::fabs(boxOf(doc, tr::barsOf(doc, "Tracery1")).Diagonal().x - w0) < 1e-6);
    // a whole number by its slider's key step (not held down): kept at once, and the model holds more curves
    undo0 = doc.undoNames().size();
    const size_t curves4 = tr::productObjects(doc, "Tracery1").size();
    panel.optionSlider(QStringLiteral("Count"))->setValue(6);
    CHECK(rootNow(doc, "Tracery1", "n") == 6 && doc.undoNames().size() == undo0 + 1);
    CHECK(tr::productObjects(doc, "Tracery1").size() > curves4);
    doc.undo();
    panel.refresh();
    CHECK(rootNow(doc, "Tracery1", "n") == 4 && tr::productObjects(doc, "Tracery1").size() == curves4);
    // a picture: another frame; the steps are written again for it, and the rows that now apply appear
    undo0 = doc.undoNames().size();
    panel.optionPicture(QStringLiteral("Frame"), QStringLiteral("Arch"))->click();
    CHECK(rootNow(doc, "Tracery1", "frame") == 1);
    CHECK(doc.undoNames().size() == undo0 + 1);
    CHECK(panel.optionPicture(QStringLiteral("Frame"), QStringLiteral("Arch"))->isChecked() && !panel.optionPicture(QStringLiteral("Frame"), QStringLiteral("Circle"))->isChecked());
    CHECK(shown("optionChoice_Arch") && shown("optionChoice_Lights") && shown("optionSlider_Jambs") && !shown("optionSlider_Height"));
    CHECK(panel.table().failed == 0);
    doc.undo();
    panel.refresh();
    CHECK(rootNow(doc, "Tracery1", "frame") == 0 && panel.optionPicture(QStringLiteral("Frame"), QStringLiteral("Circle"))->isChecked() && !shown("optionChoice_Arch"));
    // a value it does not take: said at the top of the page, nothing changed; gone with the next change that is taken
    undo0 = doc.undoNames().size();
    CHECK(!panel.setOption(QStringLiteral("Count"), QStringLiteral("99")));
    CHECK(panel.notice().startsWith(QStringLiteral("Not taken")) && doc.undoNames().size() == undo0 && rootNow(doc, "Tracery1", "n") == 4);
    CHECK(panel.setOption(QStringLiteral("Count"), QStringLiteral("5")) && panel.notice().isEmpty());
    doc.undo();
    panel.refresh();

    // ---- a size dragged live: the same curves swapped, nothing recorded until the release
    undo0 = doc.undoNames().size();
    const dn::ObjectId barsId = tr::barsOf(doc, "Tracery1");
    const auto geo0 = doc.find(barsId)->geometry;
    redraws = 0;
    double worst = 0;
    for (int i = 1; i <= 20; ++i) {
        CHECK(panel.setOptionLive(QStringLiteral("Size"), 100 + 2.5 * i));
        worst = std::max(worst, panel.lastLiveMs());
    }
    std::printf("  [tracery panel] a live move of Size: at most %.2f ms (graph, %zu curves and the bars)\n", worst, tr::productObjects(doc, "Tracery1").size());
    CHECK(redraws == 20);
    CHECK(doc.undoNames().size() == undo0);                       // nothing recorded while it goes
    CHECK(rootNow(doc, "Tracery1", "S") == 100);                  // the stored graph is still the old one
    CHECK(std::fabs(boxOf(doc, barsId).Diagonal().x / w0 - 1.5) < 0.05);  // but the bars are drawn at 150
    panel.refresh();                                              // a refresh in between does not disturb the drag
    CHECK(std::fabs(boxOf(doc, barsId).Diagonal().x / w0 - 1.5) < 0.05);
    panel.endLive(true);
    CHECK(doc.undoNames().size() == undo0 + 1);                   // the release: one step
    CHECK(rootNow(doc, "Tracery1", "S") == 150);
    CHECK(panel.optionValue(QStringLiteral("Size")) == QStringLiteral("150"));
    doc.undo();
    panel.refresh();
    CHECK(rootNow(doc, "Tracery1", "S") == 100);
    CHECK(std::fabs(boxOf(doc, tr::barsOf(doc, "Tracery1")).Diagonal().x - w0) < 1e-6);
    // given up: as it was, nothing recorded
    undo0 = doc.undoNames().size();
    CHECK(panel.setOptionLive(QStringLiteral("Size"), 180));
    panel.endLive(false);
    CHECK(doc.undoNames().size() == undo0 && rootNow(doc, "Tracery1", "S") == 100);
    CHECK(std::fabs(boxOf(doc, tr::barsOf(doc, "Tracery1")).Diagonal().x - w0) < 1e-6);
    CHECK(doc.find(barsId) && doc.find(barsId)->geometry == geo0);

    // ---- (batch 3) the count dragged live: more and fewer curves at every move, the release still one undo step
    {
        undo0 = doc.undoNames().size();
        const size_t before = tr::productObjects(doc, "Tracery1").size();
        std::vector<size_t> held;
        double slow = 0;
        for (int n = 5; n <= 9; ++n) {
            CHECK(panel.setOptionLive(QStringLiteral("Count"), n));
            slow = std::max(slow, panel.lastLiveMs());
            held.push_back(tr::productObjects(doc, "Tracery1").size());
            CHECK(rootNow(doc, "Tracery1", "n") == n);  // the model holds it while the slider is still down
        }
        std::printf("  [tracery panel] a live move of Count (curves added): at most %.2f ms\n", slow);
        CHECK(held.size() == 5 && held.front() > before && std::is_sorted(held.begin(), held.end()) && held.back() > held.front());
        CHECK(tr::barsOf(doc, "Tracery1") != 0);
        panel.endLive(true);
        CHECK(doc.undoNames().size() == undo0 + 1);  // the whole drag: one step
        CHECK(rootNow(doc, "Tracery1", "n") == 9 && panel.optionValue(QStringLiteral("Count")) == QStringLiteral("9"));
        doc.undo();
        panel.refresh();
        CHECK(rootNow(doc, "Tracery1", "n") == 4 && tr::productObjects(doc, "Tracery1").size() == before);
        CHECK(std::fabs(boxOf(doc, tr::barsOf(doc, "Tracery1")).Diagonal().x - w0) < 1e-6);
        // given up after curves were added: all of it back, nothing recorded
        undo0 = doc.undoNames().size();
        CHECK(panel.setOptionLive(QStringLiteral("Count"), 8));
        CHECK(tr::productObjects(doc, "Tracery1").size() > before);
        panel.endLive(false);
        CHECK(doc.undoNames().size() == undo0 && rootNow(doc, "Tracery1", "n") == 4 && tr::productObjects(doc, "Tracery1").size() == before);
        // the slider itself held down and moved, as the mouse does it: the same slider stays under the hand all the way
        QSlider* cs = panel.optionSlider(QStringLiteral("Count"));
        undo0 = doc.undoNames().size();
        cs->setSliderDown(true);
        cs->setValue(6);
        cs->setValue(7);
        CHECK(rootNow(doc, "Tracery1", "n") == 7 && tr::productObjects(doc, "Tracery1").size() > before);
        CHECK(panel.optionSlider(QStringLiteral("Count")) == cs && cs->isSliderDown());
        CHECK(panel.findChild<QDoubleSpinBox*>(QStringLiteral("optionBox_Count"))->value() == 7);
        cs->setSliderDown(false);
        CHECK(doc.undoNames().size() == undo0 + 1 && rootNow(doc, "Tracery1", "n") == 7 && cs->value() == 7);
        doc.undo();
        panel.refresh();
        CHECK(rootNow(doc, "Tracery1", "n") == 4 && panel.optionSlider(QStringLiteral("Count"))->value() == 4);
        // out of what it takes: it stays where it was
        CHECK(!panel.setOptionLive(QStringLiteral("Count"), 99));
        panel.endLive(false);
        CHECK(rootNow(doc, "Tracery1", "n") == 4);
    }
    // while a command runs an option waits, and the page says what to do
    busy = true;
    CHECK(!panel.setOption(QStringLiteral("Size"), QStringLiteral("140")));
    CHECK(rootNow(doc, "Tracery1", "S") == 100 && panel.notice().contains(QStringLiteral("Enter")) && panel.notice().contains(QStringLiteral("Esc")));
    CHECK(!panel.findChild<QWidget*>(QStringLiteral("traceryDesign"))->isEnabled());
    CHECK(!panel.setOptionLive(QStringLiteral("Size"), 140));
    panel.endLive(false);
    busy = false;
    panel.refresh();
    CHECK(panel.notice().isEmpty() && panel.findChild<QWidget*>(QStringLiteral("traceryDesign"))->isEnabled());

    // ---- the plain graph: a failed step shows its reason under its row
    CHECK(panel.choose(QStringLiteral("Rose")));
    CHECK(panel.current() == QStringLiteral("Rose"));
    CHECK(!panel.button(QStringLiteral("Edit"))->isVisible());
    CHECK(shown("traceryValues") && !shown("traceryDesign") && panel.stepsOpen());  // a step graph: its values and its steps
    CHECK(panel.summary()->text().contains(QStringLiteral("all worked out")));
    CHECK(panel.rootSlider(QStringLiteral("R")) != nullptr && panel.rootBox(QStringLiteral("R")) && panel.rootBox(QStringLiteral("R"))->value() == 100);
    CHECK(panel.rootSlider(QStringLiteral("n")) && panel.rootSlider(QStringLiteral("n"))->minimum() == 1 && panel.rootBox(QStringLiteral("n"))->decimals() == 0);
    CHECK(panel.rootBox(QStringLiteral("O"), 0) && panel.rootBox(QStringLiteral("O"), 1) && !panel.rootSlider(QStringLiteral("O")));
    {
        // (batch 3) n dragged: the foils are in the model at every move, one undo step at the release
        const size_t u0 = doc.undoNames().size(), c0 = tr::productObjects(doc, "Rose").size();
        CHECK(panel.setRootLive(QStringLiteral("n"), 5));
        const size_t c5 = tr::productObjects(doc, "Rose").size();
        CHECK(c5 > c0 && rootNow(doc, "Rose", "n") == 5);
        CHECK(panel.setRootLive(QStringLiteral("n"), 6));
        CHECK(tr::productObjects(doc, "Rose").size() > c5);
        panel.endLive(true);
        CHECK(doc.undoNames().size() == u0 + 1 && rootNow(doc, "Rose", "n") == 6);
        doc.undo();
        panel.refresh();
        CHECK(rootNow(doc, "Rose", "n") == 3 && tr::productObjects(doc, "Rose").size() == c0);
        // a value kept by its box, and refused while a command runs
        panel.rootBox(QStringLiteral("R"))->setValue(150);
        CHECK(rootNow(doc, "Rose", "R") == 150 && doc.undoNames().size() == u0 + 1);
        doc.undo();
        panel.refresh();
        busy = true;
        CHECK(!panel.setRoot(QStringLiteral("R"), QStringLiteral("140")) && rootNow(doc, "Rose", "R") == 100);
        CHECK(panel.notice().contains(QStringLiteral("command is running")));
        CHECK(!panel.setRootLive(QStringLiteral("R"), 140));
        panel.endLive(false);
        busy = false;
        panel.refresh();
        CHECK(!panel.setRootLive(QStringLiteral("NoSuchRoot"), 3));
        panel.endLive(false);
    }
    CHECK(panel.setRootLive(QStringLiteral("R"), -5));
    CHECK(panel.table().failed >= 1);
    CHECK(panel.summary()->text().contains(QStringLiteral("failed")));
    bool reasonShown = false;
    for (int i = 0; i < panel.steps()->topLevelItemCount(); ++i)
        if (panel.steps()->topLevelItem(i)->childCount() && panel.steps()->topLevelItem(i)->child(0)->text(0).startsWith(QStringLiteral("Failed: "))) reasonShown = true;
    CHECK(reasonShown);
    panel.endLive(false);
    CHECK(panel.table().failed == 0);
    CHECK(!panel.choose(QStringLiteral("Nothing")));

    // the selection in the model leads
    doc.clearSelection();
    doc.select(barsId);
    panel.refresh();
    CHECK(panel.current() == QStringLiteral("Tracery1"));
    // ... when it changes: with the bars still selected, another row chosen in the list stays chosen
    CHECK(panel.choose(QStringLiteral("Rose")));
    panel.refresh();
    CHECK(panel.current() == QStringLiteral("Rose"));
    doc.clearSelection();
    panel.refresh();
    CHECK(panel.current() == QStringLiteral("Rose"));  // nothing selected: as it was
    CHECK(panel.choose(QStringLiteral("Tracery1")));

    CHECK(panel.fitWidth() <= 270);  // with a design's pictures and sliders in it too
    // a part folded: its controls out of the way, the rest as it was
    CHECK(panel.choose(QStringLiteral("Rose")));
    auto* fold = panel.findChild<QToolButton*>(QStringLiteral("foldValues"));
    QCoreApplication::processEvents();  // controls made after the panel was shown are shown at the next turn of the loop
    CHECK(fold && panel.rootSlider(QStringLiteral("R")) && panel.rootSlider(QStringLiteral("R"))->isVisible());
    if (fold) {
        fold->setChecked(false);
        CHECK(!panel.rootSlider(QStringLiteral("R"))->isVisible() && panel.steps()->isVisible());
        fold->setChecked(true);
        CHECK(panel.rootSlider(QStringLiteral("R"))->isVisible());
    }
    CHECK(panel.choose(QStringLiteral("Tracery1")));
    // hidden and shown again (a command's own panel had the column): read anew, with what was made meanwhile
    panel.hide();
    auto quat = tr::example("foils");
    CHECK(quat.has_value());
    if (quat) {
        quat->name = "Later";
        tr::applyGraph(doc, *quat, "Tracery graph Later");
    }
    panel.show();
    CHECK(panel.list()->topLevelItemCount() == 3);
    tr::deleteGraph(doc, "Later", "Tracery graph deleted");
    panel.refresh();
    CHECK(panel.list()->topLevelItemCount() == 2 && panel.current() == QStringLiteral("Tracery1"));

    // ---- the replay (a design's steps are folded: opened to look at them; folded again, the replay is over)
    panel.openSteps(true);
    panel.replay()->setValue(2);
    CHECK(panel.overlayShown() && shown("Whole"));
    panel.findChild<QAbstractButton*>(QStringLiteral("Whole"))->click();  // "Show it finished again"
    CHECK(!panel.overlayShown() && !shown("Whole") && panel.replay()->value() == panel.stageCount());
    panel.replay()->setValue(2);
    panel.openSteps(false);
    CHECK(!panel.overlayShown() && panel.replay()->value() == panel.stageCount());  // the veil never stays behind a folded part
    panel.openSteps(true);
    const int n = panel.stageCount();
    CHECK(n > 3 && panel.replay()->maximum() == n && panel.replay()->value() == n && !panel.overlayShown());
    redraws = 0;
    panel.replay()->setValue(2);
    CHECK(panel.overlayShown() && redraws == 1);
    CHECK(panel.caption()->text().startsWith(QStringLiteral("Step 3 of %1").arg(n)));
    CHECK(panel.caption()->text().contains(QStringLiteral("faded")));  // why the model looks pale
    panel.replay()->setValue(0);
    CHECK(panel.caption()->text().contains(QStringLiteral("given values")) && !panel.caption()->text().contains(QStringLiteral("frame = ")));
    panel.replay()->setValue(2);
    // drawn over a view: something red, nothing when the replay is at its end
    auto inked = [&] {
        QImage img(400, 400, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::white);
        QPainter p(&img);
        panel.paintOverlay(p, [](const ON_3dPoint& x) { return ON_2dPoint(200 + x.x * 1.2, 200 - x.y * 1.2); });
        p.end();
        int marks = 0;
        for (int y = 0; y < 400; ++y)
            for (int x = 0; x < 400; ++x)
                if (qGreen(img.pixel(x, y)) < 200) ++marks;  // red or ink, not the veil's paper
        return marks;
    };
    const int early = inked();
    CHECK(early > 0);
    panel.replay()->setValue(n - 1);
    const int late = inked();
    CHECK(late > early);  // more of the construction is there
    // (batch 2) a click on a step's row chooses it: the replay stays where it is, the step is drawn strong in the views
    // with what it is built on; again: let go
    panel.replay()->setValue(n);
    QTreeWidgetItem* row = rowNamed(panel.steps(), QStringLiteral("F"));
    CHECK(row != nullptr);
    if (row) {
        emit panel.steps()->itemClicked(row, 0);
        CHECK(panel.focus() == QStringLiteral("F") && panel.overlayShown() && panel.replay()->value() == n);
        CHECK(panel.steps()->currentItem() == row && inked() > 0);
        emit panel.steps()->itemClicked(row, 0);
        CHECK(panel.focus().isEmpty() && !panel.overlayShown() && panel.replay()->value() == n);
    }
    panel.replay()->setValue(n);
    CHECK(!panel.overlayShown() && inked() == 0);
    // Play walks the stages by its timer
    panel.button(QStringLiteral("Play"))->setChecked(true);
    CHECK(panel.overlayShown() && panel.replay()->value() == 0);
    panel.button(QStringLiteral("Play"))->setChecked(false);
    panel.replay()->setValue(n);

    // ---- the buttons run the commands that go on from it
    ran.clear();
    panel.button(QStringLiteral("Field"))->click();
    panel.button(QStringLiteral("Solid"))->click();
    panel.button(QStringLiteral("Drawing"))->click();
    CHECK(ran == QStringList({QStringLiteral("TraceryField Cell=Tracery1"), QStringLiteral("TracerySolid Source=Tracery1"),
                              QStringLiteral("TraceryDrawing Target=Tracery1")}));

    // ---- the making check
    said.clear();
    panel.runCheck();
    CHECK(panel.checkTable()->isVisible() && panel.checkTable()->topLevelItemCount() >= 4);
    CHECK(!said.isEmpty());
    CHECK(panel.checkTable()->topLevelItem(0)->text(0) == QStringLiteral("Narrowest wire") && panel.checkTable()->topLevelItem(0)->text(1) == QStringLiteral("6 mm"));
    CHECK(panel.checkTable()->topLevelItem(0)->childCount() == 0);  // 6 mm bars: nothing against it
    // a panel to be cut with bars of 2 mm: every rib under 3 mm is a place, a click shows it
    CHECK(panel.setOption(QStringLiteral("BarWidth"), QStringLiteral("2")));
    auto* use = panel.findChild<QComboBox*>(QStringLiteral("traceryUse"));
    CHECK(use != nullptr);
    if (use) use->setCurrentIndex(1);
    panel.runCheck();
    QTreeWidgetItem* rib = panel.checkTable()->topLevelItem(0);
    CHECK(rib && rib->text(0) == QStringLiteral("Narrowest rib") && rib->childCount() > 0);
    if (rib && rib->childCount()) {
        CHECK(rib->child(0)->text(0).contains(QStringLiteral("under 3 mm")));
        redraws = 0;
        emit panel.checkTable()->itemClicked(rib->child(0), 0);
        CHECK(panel.overlayShown() && redraws == 1 && inked() > 0);
        emit panel.checkTable()->itemClicked(rib->child(0), 0);
        CHECK(!panel.overlayShown());
    }
    // a plain step graph has no bars to check, and says so
    CHECK(panel.choose(QStringLiteral("Rose")));
    panel.runCheck();
    CHECK(!panel.checkTable()->isVisible());
    CHECK(panel.findChild<QLabel*>(QStringLiteral("traceryCheckNote"))->text().contains(QStringLiteral("no bars")));

    // ---- batch 2 on the trefoil (R 100 about the origin; F the top foil, Fs its three copies, T where two touch)
    {
        auto view = [](const ON_3dPoint& x) { return ON_2dPoint(200 + x.x * 1.2, 200 - x.y * 1.2); };
        auto at = [](double x, double y) { return QPointF(200 + x * 1.2, 200 - y * 1.2); };
        auto graphNow = [&] { return tr::loadGraph(doc, "Rose"); };
        auto tool = [&](const char* name) { return panel.button(QString::fromLatin1(name)); };
        CHECK(panel.current() == QStringLiteral("Rose") && panel.focus().isEmpty());
        CHECK(tool("AddStep") && tool("AddStep")->isEnabled() && !tool("ChangeStep")->isEnabled() && !tool("RemoveStep")->isEnabled());
        // nothing of the construction is in the views: a click there is the view's
        CHECK(!panel.takesClicks() && !panel.viewPress(view, at(0, 0)) && !panel.overlayShown());
        // the construction shown: a click on a circle, a point, an array's copy chooses the row
        tool("Construction")->setChecked(true);
        CHECK(panel.constructionShown() && panel.takesClicks() && panel.overlayShown() && inked() > 0);
        const int faint = inked();
        CHECK(panel.viewPress(view, at(70.7, 70.7)) && panel.focus() == QStringLiteral("Outer"));
        CHECK(panel.steps()->currentItem() && panel.steps()->currentItem()->text(0) == QStringLiteral("Outer"));
        CHECK(tool("ChangeStep")->isEnabled() && tool("RemoveStep")->isEnabled());
        CHECK(inked() > faint);  // the chosen one strong over the fine construction
        CHECK(panel.viewPress(view, at(0, 0)) && panel.focus() == QStringLiteral("O"));          // the point, not the lines through it
        CHECK(panel.viewPress(view, at(-23.2, -66.98)) && panel.focus() == QStringLiteral("Fs"));  // the second copy of the foil
        CHECK(!panel.viewPress(view, at(150, 150)) && panel.focus() == QStringLiteral("Fs"));      // nothing there: not taken
        panel.viewHover(view, at(0, 100));
        CHECK(panel.hover() == QStringLiteral("A"));
        panel.viewHover(view, at(150, 150));
        CHECK(panel.hover().isEmpty());
        // not during the replay
        panel.replay()->setValue(2);
        CHECK(!panel.takesClicks() && !panel.viewPress(view, at(0, 0)));
        panel.replay()->setValue(panel.stageCount());
        tool("Construction")->setChecked(false);
        CHECK(!panel.takesClicks());
        CHECK(panel.setFocus(QString()) && !panel.overlayShown());
        CHECK(!panel.setFocus(QStringLiteral("no such step")));
        // a product's curve selected in the model: its row
        dn::ObjectId foilCurve = 0;
        for (const auto& [id, key] : tr::productObjects(doc, "Rose"))
            if (!foilCurve && key.rfind("foil", 0) == 0) foilCurve = id;
        CHECK(foilCurve != 0);
        doc.setSelection({foilCurve});
        panel.refresh();
        CHECK(panel.focus() == QStringLiteral("foil") && panel.steps()->currentItem() && panel.steps()->currentItem()->text(0) == QStringLiteral("foil"));
        doc.clearSelection();
        panel.refresh();
        CHECK(panel.focus() == QStringLiteral("foil"));  // kept until another is chosen
        panel.setFocus(QString());

        // ---- a step added: the form, a click in the view for what it refers to, tried before it is kept
        const size_t steps0 = graphNow()->items.size();
        size_t undo0 = doc.undoNames().size();
        CHECK(panel.openEditor() && panel.editorOpen());
        QCoreApplication::processEvents();
        CHECK(panel.editorForm() == QStringLiteral("circle C RADIUS") && panel.armedSlot() == 0 && panel.takesClicks());
        CHECK(!panel.editorReads() && panel.editorStatus().contains(QStringLiteral("C, RADIUS")));
        CHECK(panel.findChild<QPushButton*>(QStringLiteral("edOk")) && !panel.findChild<QPushButton*>(QStringLiteral("edOk"))->isEnabled());
        CHECK(!tool("AddStep")->isEnabled());
        CHECK(panel.fitWidth() <= 270);  // the form fits the column too
        CHECK(panel.viewPress(view, at(0, 0)));  // O clicked in the view
        CHECK(panel.findChild<QLineEdit*>(QStringLiteral("edSlot0"))->text() == QStringLiteral("O") && panel.armedSlot() == -1);
        CHECK(!panel.takesClicks());  // no field waits for an item
        CHECK(panel.setEditorField(QStringLiteral("1"), QStringLiteral("R/4")));
        CHECK(panel.editorReads() && panel.editorLine() == QStringLiteral("C1 = circle O R/4"));
        CHECK(panel.editorStatus().contains(QStringLiteral("radius 25")));
        CHECK(doc.undoNames().size() == undo0 && graphNow()->items.size() == steps0);  // nothing kept yet
        const int preview = inked();
        CHECK(preview > 0);  // drawn in the views already
        // a name there already, a name that is not there, a field emptied
        CHECK(panel.setEditorField(QStringLiteral("name"), QStringLiteral("F")));
        CHECK(!panel.editorReads() && panel.editorStatus().contains(QStringLiteral("there already")) && !panel.commitEditor());
        CHECK(panel.setEditorField(QStringLiteral("name"), QStringLiteral("C1")) && panel.editorReads());
        CHECK(panel.setEditorField(QStringLiteral("0"), QStringLiteral("Zz")));
        CHECK(!panel.editorReads() && panel.editorStatus().startsWith(QStringLiteral("Does not read")));
        CHECK(panel.setEditorField(QStringLiteral("0"), QStringLiteral("O")) && panel.editorReads());
        // a command runs: not kept, and said
        busy = true;
        said.clear();
        CHECK(!panel.commitEditor() && panel.editorOpen() && !said.isEmpty() && said.last().contains(QStringLiteral("a command is running")));
        busy = false;
        said.clear();
        CHECK(panel.commitEditor() && !panel.editorOpen());
        CHECK(doc.undoNames().size() == undo0 + 1 && graphNow()->items.size() == steps0 + 1 && graphNow()->item("C1"));
        CHECK(panel.focus() == QStringLiteral("C1") && rowNamed(panel.steps(), QStringLiteral("C1")) != nullptr);
        CHECK(!said.isEmpty() && said.last().contains(QStringLiteral("C1 added")));
        // a curve drawn on it: two offsets, two curves in the model
        const size_t curves0 = tr::productObjects(doc, "Rose").size();
        CHECK(panel.openEditor());
        CHECK(panel.setEditorForm(QStringLiteral("draw circle CIRCLE")) && panel.armedSlot() == 0);
        CHECK(panel.editorLine().startsWith(QStringLiteral("d1: circle")));
        CHECK(panel.viewPress(view, at(25 * 0.7071, 25 * 0.7071)));  // the new circle, clicked
        CHECK(panel.findChild<QLineEdit*>(QStringLiteral("edSlot0"))->text() == QStringLiteral("C1"));
        CHECK(panel.setEditorField(QStringLiteral("extra"), QStringLiteral("offsets -1,1 nocentre")));
        CHECK(panel.editorReads() && panel.editorStatus().contains(QStringLiteral("2 curves")));
        CHECK(panel.commitEditor());
        CHECK(tr::productObjects(doc, "Rose").size() == curves0 + 2 && graphNow()->product("d1"));

        // ---- a step changed
        undo0 = doc.undoNames().size();
        CHECK(panel.openEditor(QStringLiteral("C1")));
        CHECK(panel.editorForm() == QStringLiteral("circle C RADIUS") && panel.editorLine() == QStringLiteral("C1 = circle O R/4"));
        CHECK(!panel.setEditorField(QStringLiteral("name"), QStringLiteral("C9")));  // the name stays
        CHECK(panel.armedSlot() == -1);                                             // nothing waits: every field is filled
        CHECK(panel.setEditorField(QStringLiteral("1"), QStringLiteral("R/2")) && panel.editorReads());
        CHECK(panel.commitEditor() && doc.undoNames().size() == undo0 + 1);
        {
            const tr::Evaluation e = tr::evaluate(*graphNow());
            CHECK(e.item("C1") && std::fabs(e.item("C1")->value.r - 50) < 1e-9);
        }
        // only what comes before it can be clicked for it
        CHECK(panel.openEditor(QStringLiteral("Outer")));
        panel.armEditorSlot(0);
        CHECK(panel.takesClicks() && !panel.viewPress(view, at(0, 100)));  // A is made after Outer
        CHECK(panel.viewPress(view, at(0, 0)));                            // O before it
        panel.closeEditor();
        CHECK(!panel.editorOpen() && doc.undoNames().size() == undo0 + 1);
        // a change that breaks what is built on it is said before it is kept
        CHECK(panel.openEditor(QStringLiteral("R")) && panel.editorForm() == QStringLiteral("number VALUE"));
        CHECK(panel.setEditorField(QStringLiteral("0"), QStringLiteral("-5")));
        CHECK(panel.editorReads() && panel.editorStatus().contains(QStringLiteral("no longer work")) && panel.editorStatus().contains(QStringLiteral("Outer")));
        panel.closeEditor();
        CHECK(rootNow(doc, "Rose", "R") == 100);
        // the same as its own line of text
        CHECK(panel.openEditor(QStringLiteral("T'")) && panel.setEditorForm(QStringLiteral("text")));
        CHECK(panel.editorLine() == QStringLiteral("T' = mirror T Axis") && panel.editorReads());
        CHECK(panel.setEditorField(QStringLiteral("text"), QStringLiteral("T2 = mirror T Axis")));
        CHECK(!panel.editorReads() && panel.editorStatus().contains(QStringLiteral("The name stays")));
        CHECK(panel.setEditorField(QStringLiteral("text"), QStringLiteral("T' = mirror T Axis")) && panel.commitEditor());
        CHECK(doc.undoNames().size() == undo0 + 1);  // nothing changed: nothing recorded
        // Escape in a field gives the form up, and is kept from the window's own Escape shortcut
        CHECK(panel.openEditor(QStringLiteral("C1")));
        {
            auto* field = panel.findChild<QLineEdit*>(QStringLiteral("edSlot1"));
            CHECK(field != nullptr);
            if (field) {
                QKeyEvent over(QEvent::ShortcutOverride, Qt::Key_Escape, Qt::NoModifier);
                over.ignore();
                QCoreApplication::sendEvent(field, &over);
                CHECK(over.isAccepted() && panel.editorOpen());
                QKeyEvent press(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
                QCoreApplication::sendEvent(field, &press);
                CHECK(!panel.editorOpen());
            }
        }
        CHECK(panel.findChildren<QShortcut*>().isEmpty());  // no shortcut of its own: the window's keys stay the window's
        // a product as its form
        CHECK(panel.openEditor(QStringLiteral("foil")));
        CHECK(panel.editorForm() == QStringLiteral("draw arc CIRCLE from P to Q") && panel.editorLine() == QStringLiteral("foil: arc Fs.0 from T' to T long array O n offsets -w/2,w/2"));
        panel.closeEditor();

        // ---- a step removed: what goes with it is said first
        undo0 = doc.undoNames().size();
        const size_t curves1 = tr::productObjects(doc, "Rose").size();
        const QStringList with = panel.askRemove(QStringLiteral("F"));
        CHECK(with == QStringList({QStringLiteral("Fs"), QStringLiteral("T"), QStringLiteral("T'"), QStringLiteral("foil")}));
        auto* removeText = panel.findChild<QLabel*>(QStringLiteral("removeText"));
        CHECK(removeText && removeText->text().contains(QStringLiteral("removed with it: Fs, T, T', foil.")));
        CHECK(panel.removing() == QStringLiteral("F") && panel.overlayShown() && inked() > 0 && !tool("AddStep")->isEnabled());
        CHECK(!panel.answerRemove(false) && panel.removing().isEmpty());
        CHECK(graphNow()->item("F") && doc.undoNames().size() == undo0);
        panel.askRemove(QStringLiteral("F"));
        said.clear();
        CHECK(panel.answerRemove(true));
        CHECK(!graphNow()->item("F") && !graphNow()->item("Fs") && !graphNow()->item("T'") && !graphNow()->product("foil") && graphNow()->item("C1"));
        CHECK(doc.undoNames().size() == undo0 + 1 && tr::productObjects(doc, "Rose").size() < curves1);
        CHECK(!said.isEmpty() && said.last().contains(QStringLiteral("removed F, Fs, T, T', foil")));
        CHECK(panel.focus().isEmpty() && rowNamed(panel.steps(), QStringLiteral("F")) == nullptr);
        doc.undo();
        panel.refresh();
        CHECK(graphNow()->item("F") && graphNow()->product("foil") && tr::productObjects(doc, "Rose").size() == curves1);
        CHECK(rowNamed(panel.steps(), QStringLiteral("F")) != nullptr);
        // a curve drawn has nothing built on it
        CHECK(panel.askRemove(QStringLiteral("d1")).isEmpty() && removeText->text().contains(QStringLiteral("Nothing else")));
        CHECK(panel.answerRemove(true) && !graphNow()->product("d1"));
        CHECK(panel.askRemove(QStringLiteral("no such")).isEmpty() && panel.removing().isEmpty());
        // another tracery chosen while a step is written: the form goes with the one it was for
        CHECK(panel.openEditor(QStringLiteral("F")));
        CHECK(panel.choose(QStringLiteral("Tracery1")) && !panel.editorOpen() && panel.focus().isEmpty());
        // a design says its steps are written anew by its command
        CHECK(panel.openEditor());
        QCoreApplication::processEvents();
        bool warned = false;
        for (QLabel* l : panel.findChildren<QLabel*>()) warned = warned || (l->isVisible() && l->text().contains(QStringLiteral("written anew")));
        CHECK(warned);
        panel.closeEditor();
        CHECK(panel.choose(QStringLiteral("Rose")));
    }

    // ---- deleted from the model: the panel follows
    tr::deleteGraph(doc, "Rose", "Tracery graph deleted");
    panel.refresh();
    CHECK(panel.list()->topLevelItemCount() == 1 && panel.current() == QStringLiteral("Tracery1"));
}
