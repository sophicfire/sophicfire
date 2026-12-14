// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 18, jewelry card (docs/commands/jewelry.md): the Properties panel's Gem row. Shown for one gem only; its words
// typed over make the gem again in place, as one undo step. Called from the panel tests' main (tests/test_layers_panel.cpp).
#include <QFormLayout>
#include <QLineEdit>
#include <cstdio>

#include "PropertiesPanel.h"
#include "core/Document.h"
#include "core/Jewelry.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_gem_properties.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)
}  // namespace

void gemPropertiesChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    QString said;
    PropertiesPanel panel(doc, [&](const QString& s) { said = s; });
    auto gem = dn::gemBrep(dn::standardGem(dn::GemCut::Round, 5), ON_xy_plane);
    const dn::ObjectId id = doc.add(*gem);
    using P = ON_3dPoint;
    ON_3dPoint corners[8] = {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(0, 0, 1), P(1, 0, 1), P(1, 1, 1), P(0, 1, 1)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(corners));
    const dn::ObjectId boxId = doc.add(*box);
    // Not a gem: no Gem row.
    doc.setSelection({boxId});
    panel.refresh();
    auto* form = panel.findChild<QFormLayout*>();
    CHECK(form && !form->isRowVisible(panel.gemField()));
    // One gem: its words.
    doc.setSelection({id});
    panel.refresh();
    CHECK(form && form->isRowVisible(panel.gemField()));
    CHECK(panel.gemField()->text().startsWith(QStringLiteral("Round 5 x 5 mm, table 56%")));
    // Typed over: made again in place, one undo step.
    const size_t steps = doc.undoCount();
    CHECK(panel.setGem(QStringLiteral("Size=6")));
    CHECK(doc.undoCount() == steps + 1);
    const auto info = dn::gemOf(*doc.find(id)->geometry);
    CHECK(info && info->spec.width == 6 && info->spec.length == 6);
    CHECK(panel.gemField()->text().startsWith(QStringLiteral("Round 6 x 6 mm")));
    CHECK(panel.setGem(QStringLiteral("Cut=Princess")));
    CHECK(dn::gemOf(*doc.find(id)->geometry)->spec.cut == dn::GemCut::Princess);
    // Words it does not understand: said, the gem unchanged.
    CHECK(!panel.setGem(QStringLiteral("Size=nothing")));
    CHECK(!said.isEmpty());
    CHECK(dn::gemOf(*doc.find(id)->geometry)->spec.cut == dn::GemCut::Princess);
    CHECK(doc.undo());
    CHECK(dn::gemOf(*doc.find(id)->geometry)->spec.cut == dn::GemCut::Round);
    // Two objects: no Gem row.
    doc.setSelection({id, boxId});
    panel.refresh();
    CHECK(form && !form->isRowVisible(panel.gemField()));
}
