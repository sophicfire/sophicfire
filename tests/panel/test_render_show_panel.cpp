// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-SHOW (docs/commands/render_window.md): the render window's Presentation list on a real document. Its rows
// follow the document's show; Add View makes a stop of the view the hook gives; the fields write the chosen stop (one
// undo step each); Remove; a missing named view is marked; Play gives the stop it starts from. Called from the panel
// tests' main (tests/test_layers_panel.cpp); with DNURBS_PANEL_PICTURES set, a picture of the panel goes there.
#include <QCheckBox>
#include <QDir>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <cstdio>

#include "RenderShowPanel.h"
#include "core/Document.h"
#include "core/NamedViews.h"


namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_render_show_panel.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)
}  // namespace

void renderShowPanelChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    using namespace dn::render;
    dn::Document doc;
    for (const char* n : {"Aerial", "Street"}) {
        dn::NamedView v;
        v.name = n;
        doc.setNamedViews(dn::withNamedView(doc.namedViews(), v));
    }
    int played = -1, changes = 0;
    RenderShowPanel::Hooks h;
    h.setShow = [&](const Show& s, const QString& undo) {
        ++changes;
        doc.changeDocumentText(kShowKey, showJson(s), undo.toStdString());
    };
    h.addView = [] { return QStringLiteral("Street"); };
    h.play = [&](int from) { played = from; };
    h.scenes = [] { return QStringList{QStringLiteral("Studio"), QStringLiteral("Night")}; };
    RenderShowPanel p(doc, h);
    p.resize(320, 640);
    p.show();
    auto* list = p.findChild<QListWidget*>(QStringLiteral("renderShowList"));
    auto* add = p.findChild<QPushButton*>(QStringLiteral("renderShowAdd"));
    auto* remove = p.findChild<QPushButton*>(QStringLiteral("renderShowRemove"));
    auto* play = p.findChild<QPushButton*>(QStringLiteral("renderShowPlay"));
    CHECK(list && add && remove && play);
    if (!list || !add || !remove || !play) return;
    CHECK(list->count() == 0 && !play->isEnabled());

    // a show from the document (as MCP would write it), then one added from the window
    Show s;
    ShowStop a;
    a.view = "Aerial";
    a.title = "The block";
    s.stops = {a};
    doc.changeDocumentText(kShowKey, showJson(s), "Presentation: add a stop");
    p.refresh();
    CHECK(list->count() == 1 && list->item(0)->text().contains(QStringLiteral("Aerial")) && list->item(0)->text().contains(QStringLiteral("The block")));
    add->click();
    CHECK(changes == 1 && documentShow(doc).stops.size() == 2 && documentShow(doc).stops[1].view == "Street");
    CHECK(list->count() == 2 && p.current() == 1);

    // the fields write the chosen stop
    auto* title = p.findChildren<QLineEdit*>().value(0);
    CHECK(title != nullptr);
    if (title) {
        title->setText(QStringLiteral("From the street"));
        emit title->editingFinished();
    }
    CHECK(documentShow(doc).stops[1].title == "From the street");
    auto* hold = p.findChildren<QDoubleSpinBox*>().value(0);
    if (hold) {
        hold->setValue(6);
        emit hold->editingFinished();
    }
    CHECK(documentShow(doc).stops[1].hold == 6);
    for (QCheckBox* c : p.findChildren<QCheckBox*>())
        if (c->text().contains(QStringLiteral("Walk"))) c->setChecked(true);
    CHECK(documentShow(doc).stops[1].walk);
    for (QComboBox* c : p.findChildren<QComboBox*>()) {
        const int i = c->findData(QStringLiteral("Night"));
        if (i >= 0) {
            c->setCurrentIndex(i);
            emit c->activated(i);
        }
    }
    CHECK(documentShow(doc).stops[1].scene == "Night");
    // each change one undo step
    CHECK(doc.undo());
    CHECK(documentShow(doc).stops[1].scene.empty());
    p.refresh();

    // a stop whose view is gone is marked
    doc.setNamedViews({doc.namedViews()[0]});
    p.refresh();
    CHECK(list->item(1)->text().contains(QStringLiteral("no such view")));

    // From Here plays from the chosen stop; Remove takes it out
    p.setCurrent(1);
    if (auto* from = p.findChild<QPushButton*>(QStringLiteral("renderShowFromHere"))) from->click();
    CHECK(played == 1);
    // DNURBS_PANEL_PICTURES=<folder>: a picture of the panel kept there to look at
    const QString folder = qEnvironmentVariable("DNURBS_PANEL_PICTURES");
    const QString pic = folder.isEmpty() ? QString() : QDir(folder).filePath(QStringLiteral("render_show_panel.png"));
    if (!pic.isEmpty()) p.grab().save(pic);
    remove->click();
    CHECK(documentShow(doc).stops.size() == 1 && list->count() == 1);
    std::printf("  render show panel: %d rows, a picture in %s\n", list->count(), pic.toUtf8().constData());
}
