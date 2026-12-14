// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62A (docs/commands/batch62_live_modeling.md): the Properties panel's "from objects" line and modifier list. Called
// from the panel tests' main (tests/test_layers_panel.cpp).
#include <QCoreApplication>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QSlider>
#include <QToolButton>
#include <algorithm>
#include <cstdio>

#include "PropertiesPanel.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Modifiers.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_modifiers_panel_62a.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)
}  // namespace

void modifiersPanelChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    QString said;
    PropertiesPanel panel(doc, [&](const QString& s) { said = s; });
    using P = ON_3dPoint;
    ON_3dPoint corners[8] = {P(0, 0, 0), P(2, 0, 0), P(2, 2, 0), P(0, 2, 0), P(0, 0, 10), P(2, 0, 10), P(2, 2, 10), P(0, 2, 10)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(corners));
    const dn::ObjectId id = doc.add(*box);
    doc.setSelection({id});
    panel.refresh();
    // One object: where it came from, and an empty stack.
    CHECK(panel.fromLabel()->text().contains(QStringLiteral("From objects")));
    CHECK(panel.modifierList()->count() == 0);
    // Added from the panel: one row each, one undo step each.
    const size_t steps = doc.undoCount();
    CHECK(panel.addModifier(int(dn::ModKind::Twist)));
    CHECK(panel.addModifier(int(dn::ModKind::Taper)));
    CHECK(panel.addModifier(int(dn::ModKind::Bend)));
    CHECK(doc.undoCount() == steps + 3);
    CHECK(panel.modifierList()->count() == 3 && panel.modifierList()->item(0)->text().startsWith(QStringLiteral("m1")));
    // The chosen layer's values: the bend's (the last added) with a slider for Degrees.
    CHECK(panel.currentModifier() == 2 && panel.modifierValues()->findChild<QSlider*>(QStringLiteral("Slider_Degrees")) != nullptr);
    // The eye: off, then on again.
    CHECK(panel.toggleModifier(0) && !doc.find(id)->modifiers->layers[0].enabled);
    CHECK(panel.toggleModifier(0) && doc.find(id)->modifiers->layers[0].enabled);
    // Dragging the twist's degrees: shown live, nothing recorded; let go: one step, the value kept.
    panel.chooseModifier(0);
    const size_t before = doc.undoCount();
    const auto shapeBefore = doc.find(id)->geometry;
    CHECK(panel.dragModifierValue(0, QStringLiteral("Degrees"), 120, false));
    CHECK(doc.undoCount() == before && doc.find(id)->geometry != shapeBefore);
    CHECK(panel.dragModifierValue(0, QStringLiteral("Degrees"), 150, false));
    CHECK(panel.dragModifierValue(0, QStringLiteral("Degrees"), 160, true));
    CHECK(doc.undoCount() == before + 1 && doc.find(id)->modifiers->layers[0].number("Degrees") == 160);
    // Undo goes back to the shape before the drag.
    CHECK(doc.undo() && doc.find(id)->geometry == shapeBefore && doc.find(id)->modifiers->layers[0].number("Degrees") == 90);
    CHECK(doc.redo());
    // Reordered: the bend to the top.
    CHECK(panel.moveModifier(2, 0) && doc.find(id)->modifiers->layers[0].kind == dn::ModKind::Bend);
    panel.refresh();
    CHECK(panel.modifierList()->item(0)->text().contains(QStringLiteral("m3")));
    // A value typed; removed; collapsed: the whole stack baked.
    CHECK(panel.setModifierValue(1, QStringLiteral("Degrees"), QStringLiteral("45")));
    CHECK(panel.removeModifier(2) && doc.find(id)->modifiers->layers.size() == 2);
    CHECK(panel.setEditingBase(true) && doc.find(id)->modifiers->editingBase);
    CHECK(panel.setEditingBase(false) && !doc.find(id)->modifiers->editingBase);
    CHECK(panel.collapseModifiers(-1) && !doc.find(id)->modifiers);
    panel.refresh();
    CHECK(panel.modifierList()->count() == 0);

    // Card 62B: a reference copy's panel says what it shares and marks the shared rows; its own layer is not marked, and
    // cannot be dragged among the shared ones.
    CHECK(panel.addModifier(int(dn::ModKind::Twist)));
    CHECK(panel.addModifier(int(dn::ModKind::Taper)));
    doc.beginUndo("reference copy");
    const dn::ObjectId ref = dn::addReferenceCopy(doc, id, ON_Xform::TranslationTransformation(10, 0, 0));
    doc.endUndo();
    CHECK(ref != 0);
    doc.setSelection({ref});
    panel.refresh();
    CHECK(panel.addModifier(int(dn::ModKind::Bend)));
    panel.refresh();
    CHECK(panel.fromLabel()->text().contains(QStringLiteral("Reference copy: shares its base and first 2 layers with objects %1").arg(qulonglong(id))));
    CHECK(panel.modifierList()->count() == 3);
    CHECK(panel.modifierList()->item(0)->text().contains(QStringLiteral("shared")) && panel.modifierList()->item(1)->text().contains(QStringLiteral("shared")));
    CHECK(!panel.modifierList()->item(2)->text().contains(QStringLiteral("shared")));
    CHECK(!panel.moveModifier(2, 0) && doc.find(ref)->modifiers->layers[2].kind == dn::ModKind::Bend);

    // Card MOD-EDGES: a Fillet's edges picked in the view, not typed. With no edges the panel says what to do (no ⚠) and
    // offers Pick...; the pick (the ModifierParts command, as the window starts it) keeps the edges' names, one undo step.
    {
        dn::Document d;
        dn::CommandRunner run(d);
        PropertiesPanel p(d, [&](const QString& s) { said = s; });
        p.setPartsPicker([&](dn::ObjectId obj, const QString& layer, const QString& param) {
            run.start("ModifierParts", QStringLiteral("%1 %2 %3").arg(qulonglong(obj)).arg(layer, param).toStdString());
            return run.active();
        });
        std::unique_ptr<ON_Brep> cube(ON_BrepBox(corners));
        const dn::ObjectId c = d.add(*cube);
        d.setSelection({c});
        p.refresh();
        CHECK(p.addModifier(int(dn::ModKind::Fillet)));
        p.refresh();
        CHECK(p.modifierList()->item(0)->text().contains(QStringLiteral("(pick edges)")) && !p.modifierList()->item(0)->text().contains(QStringLiteral("⚠")));
        auto* hint = p.modifierValues()->findChild<QLabel*>(QStringLiteral("PickHint"));
        CHECK(hint && hint->text().contains(QStringLiteral("click Pick…")) && !hint->text().contains(QStringLiteral("list_edges")));
        auto* pick = p.modifierValues()->findChild<QToolButton*>(QStringLiteral("Pick_Edges"));
        CHECK(pick && pick->isEnabled());
        // Clicked: the pick runs on the cube; two edges of its top clicked, Enter.
        const size_t steps0 = d.undoCount();
        if (pick) pick->click();
        CHECK(run.active());
        const ON_Brep* shown = ON_Brep::Cast(d.find(c)->geometry.get());
        std::vector<int> top;
        for (int e = 0; shown && e < shown->m_E.Count(); ++e)
            if (shown->m_E[e].PointAt(shown->m_E[e].Domain().Mid()).z > 9.99) top.push_back(e);
        CHECK(top.size() == 4);
        for (size_t k = 0; k < 2 && k < top.size(); ++k)
            run.input(dn::Input::pickedEdge(c, top[k], shown->m_E[top[k]].PointAt(shown->m_E[top[k]].Domain().Mid())));
        run.input(dn::Input::enter());
        CHECK(!run.active() && d.undoCount() == steps0 + 1);
        p.refresh();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);  // the rows the refresh replaced
        const dn::Modifier& f = d.find(c)->modifiers->layers[0];
        CHECK(!dn::layerNeedsParts(f) && f.param("Edges")->text.find("top") != std::string::npos);
        CHECK(d.find(c)->modifiers->cache[0].problem.empty());
        const ON_Brep* rounded = ON_Brep::Cast(d.find(c)->geometry.get());
        CHECK(rounded && rounded->m_F.Count() > 6);
        auto* field = p.modifierValues()->findChild<QLineEdit*>(QStringLiteral("Value_Edges"));
        CHECK(field && field->toolTip().startsWith(QStringLiteral("2 edges")) && field->text().contains(QStringLiteral("top")));
        CHECK(!p.modifierValues()->findChild<QLabel*>(QStringLiteral("PickHint")));
        // Picked again with the panel's API: the two start picked; a third added.
        CHECK(p.pickModifierParts(0, QStringLiteral("Edges")) && run.preview(ON_3dPoint::Origin).readout == "2 edges");
        const ON_Brep* again = ON_Brep::Cast(d.find(c)->geometry.get());  // the cube again (the fillet's input)
        CHECK(again && again->m_F.Count() == 6);
        if (top.size() == 4) run.input(dn::Input::pickedEdge(c, top[2], ON_3dPoint::Origin));
        run.input(dn::Input::typed("Done"));
        CHECK(!run.active() && std::count(d.find(c)->modifiers->layers[0].param("Edges")->text.begin(),
                                          d.find(c)->modifiers->layers[0].param("Edges")->text.end(), ',') == 2);
        // Undo: two edges again.
        CHECK(d.undo() && std::count(d.find(c)->modifiers->layers[0].param("Edges")->text.begin(),
                                     d.find(c)->modifiers->layers[0].param("Edges")->text.end(), ',') == 1);
        // Edges picked on their own (Ctrl+Shift click) before a Chamfer is added are its edges.
        std::unique_ptr<ON_Brep> cube2(ON_BrepBox(corners));
        const dn::ObjectId c2 = d.add(*cube2);
        d.setSelection({c2});
        d.setEdgeParts({{c2, top.empty() ? 0 : top[0]}});
        p.refresh();
        CHECK(p.addModifier(int(dn::ModKind::Chamfer)));
        CHECK(!dn::layerNeedsParts(d.find(c2)->modifiers->layers[0]) && d.find(c2)->modifiers->cache[0].problem.empty());
    }
}
