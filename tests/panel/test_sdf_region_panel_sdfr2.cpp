// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SDFR-2 (docs/commands/batch54_plan.md, "SDFR-2 完成"): SDFRegion's options panel with a real SDFRegion running
// behind it. What the panel changes reaches the command as its options; what is typed on the command line shows on the
// panel; Apply makes the layer, Cancel leaves the object as it was. Called from the panel tests' main
// (tests/test_layers_panel.cpp).
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>

#include "SdfRegionOptionsPanel.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Modifiers.h"
#include "core/Sdf.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_sdf_region_panel_sdfr2.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

std::string option(const dn::CommandRunner& run, const char* name)
{
    for (const auto& o : run.prompt().options)
        if (o.name == name) return o.value;
    return "?";
}
}  // namespace

void sdfRegionPanelChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    std::unique_ptr<ON_Brep> slab(ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(0, 0, 0), ON_3dPoint(40, 0, 0), ON_3dPoint(40, 40, 0),
                                                                    ON_3dPoint(0, 40, 0), ON_3dPoint(0, 0, 10), ON_3dPoint(40, 0, 10),
                                                                    ON_3dPoint(40, 40, 10), ON_3dPoint(0, 40, 10)}
                                              .data()));
    const dn::ObjectId box = doc.add(*slab);
    dn::SdfObject ball;
    dn::SdfNode n;
    n.shape = dn::SdfShape::Sphere;
    n.size = ON_3dVector(6, 6, 6);
    ball.tree.root.children.push_back(n);
    ball.toWorld = ON_Xform::TranslationTransformation(ON_3dVector(20, 20, 10));
    const dn::ObjectId sdf = doc.add(dn::sdfObjectMesh(ball.tree, ball.toWorld));
    CHECK(box && sdf);

    dn::CommandRunner run(doc);
    SdfRegionOptionsPanel* panel = nullptr;
    std::vector<QString> typed;
    bool applied = false, cancelled = false;
    panel = new SdfRegionOptionsPanel(
        [&](const QString& t) {
            typed.push_back(t);
            run.input(dn::Input::typed(t.toStdString()));
            panel->refresh(run.prompt().options);
        },
        [&] {
            applied = true;
            run.input(dn::Input::enter());
        },
        [&] {
            cancelled = true;
            run.input(dn::Input::escape());
        });
    CHECK(panel->opButton(QStringLiteral("Union")) && panel->opButton(QStringLiteral("Subtract")) && panel->opButton(QStringLiteral("Intersect")));
    CHECK(panel->modeButton(QStringLiteral("Auto")) && panel->modeButton(QStringLiteral("Displace")) && panel->modeButton(QStringLiteral("Replace")));
    CHECK(!panel->opButton(QStringLiteral("Union"))->icon().isNull());

    // Cancel: the object stays as it was.
    doc.setSelection({box, sdf});
    CHECK(run.start("SDFRegion"));
    panel->refresh(run.prompt().options);
    CHECK(panel->opButton(QStringLiteral("Union"))->isChecked() && panel->modeButton(QStringLiteral("Auto"))->isChecked());
    CHECK(panel->resolutionBox()->value() == 64);
    panel->cancelButton()->click();
    CHECK(cancelled && !run.active() && !doc.find(box)->modifiers);

    // Again: each control types its option; the command line's values show on the panel.
    doc.setSelection({box, sdf});
    CHECK(run.start("SDFRegion"));
    panel->refresh(run.prompt().options);
    panel->opButton(QStringLiteral("Subtract"))->click();
    CHECK(option(run, "Op") == "Subtract" && panel->opButton(QStringLiteral("Subtract"))->isChecked() &&
          !panel->opButton(QStringLiteral("Union"))->isChecked());
    panel->modeButton(QStringLiteral("Replace"))->click();
    CHECK(option(run, "Mode") == "Replace");
    // The slider: a page step (sent at once), then let go.
    panel->blendSlider()->setValue(100);  // a tenth of the range (20): 2
    emit panel->blendSlider()->sliderReleased();
    CHECK(option(run, "Blend") == "2");
    CHECK(!typed.empty() && typed.back() == QStringLiteral("Blend=2"));
    // Typed on the command line: shown on the panel (the box and the slider; a larger value widens the slider's range).
    run.input(dn::Input::typed("Blend=30"));
    panel->refresh(run.prompt().options);
    CHECK(std::abs(panel->blendBox()->value() - 30) < 1e-9 && panel->blendRange() >= 60);
    CHECK(std::abs(panel->blendSlider()->value() / 1000.0 * panel->blendRange() - 30) < 0.1);
    // Clicked on the command line (the option's own value prompt) and a value typed: on the panel too.
    for (size_t i = 0; i < run.prompt().options.size(); ++i)
        if (run.prompt().options[i].name == "Blend") run.chooseOption(i);
    CHECK(run.askingValue());
    panel->refresh(run.prompt().options);  // the short prompt: the panel keeps its values
    CHECK(std::abs(panel->blendBox()->value() - 30) < 1e-9);
    run.input(dn::Input::typed("1.5"));
    panel->refresh(run.prompt().options);
    CHECK(!run.askingValue() && option(run, "Blend") == "1.5" && std::abs(panel->blendBox()->value() - 1.5) < 1e-9);
    // MaxDepth and Resolution boxes.
    panel->maxDepthBox()->setValue(8);
    emit panel->maxDepthBox()->editingFinished();
    CHECK(option(run, "MaxDepth") == "8");
    panel->resolutionBox()->setValue(48);
    emit panel->resolutionBox()->editingFinished();
    CHECK(option(run, "Resolution") == "48");
    panel->setStatus(QStringLiteral("Preview"));
    CHECK(panel->statusLabel()->text() == QStringLiteral("Preview"));

    // Apply: the layer is put on with the panel's values.
    panel->applyButton()->click();
    CHECK(applied && !run.active());
    const dn::Object* o = doc.find(box);
    CHECK(o && o->modifiers && !o->modifiers->layers.empty());
    if (o && o->modifiers && !o->modifiers->layers.empty()) {
        const dn::Modifier& m = o->modifiers->layers.back();
        CHECK(m.kind == dn::ModKind::SdfRegion && m.param("Op")->text == "Subtract" && m.param("Mode")->text == "Replace");
        CHECK(std::abs(m.number("Blend") - 1.5) < 1e-9 && std::abs(m.number("MaxDepth") - 8) < 1e-9 && std::abs(m.number("Resolution") - 48) < 1e-9);
    }
    delete panel;
}
