// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card TILE-LIB (docs/commands/subd_nodes_tiles.md, "选择窗口"): the Tile Units window's categories, search and pictures.
// Called from the panel tests' main (tests/test_layers_panel.cpp). With DNURBS_TILE_PICKER_SHOT=<file.png> the window is
// also saved as a picture (for looking at it), and <file>-search.png after typing "chain".
#include <QApplication>
#include <QDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmap>
#include <cstdio>
#include <cstdlib>
#include <memory>

#include "TilePicker.h"
#include "core/TileFaces.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_tile_picker.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)
}  // namespace

void tilePickerChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    std::unique_ptr<QDialog> dlg(dn::makeTilePicker(nullptr, "weave_plain"));
    auto* list = dlg->findChild<QListWidget*>(QStringLiteral("tileList"));
    auto* cats = dlg->findChild<QListWidget*>(QStringLiteral("tileCategories"));
    auto* search = dlg->findChild<QLineEdit*>(QStringLiteral("tileSearch"));
    CHECK(list && cats && search);
    if (!list || !cats || !search) return;
    // Opened on the current unit's category (Weave), the unit chosen, each with a picture.
    CHECK(cats->currentRow() == 1);
    CHECK(list->count() == 4);
    CHECK(list->currentItem() && list->currentItem()->data(Qt::UserRole).toString() == QStringLiteral("weave_plain"));
    CHECK(!list->item(0)->icon().isNull());
    // All: every built-in unit.
    cats->setCurrentRow(0);
    CHECK(list->count() == int(dn::tileBuiltInNames().size()));
    dlg->resize(1000, 760);
    dlg->show();
    QApplication::processEvents();
    const char* shot = std::getenv("DNURBS_TILE_PICKER_SHOT");
    if (shot && *shot) dlg->grab().save(QString::fromLocal8Bit(shot));
    // Search: "chain" finds the chain units, in any category.
    search->setText(QStringLiteral("chain"));
    QApplication::processEvents();
    CHECK(list->count() == 3);
    if (shot && *shot) dlg->grab().save(QString::fromLocal8Bit(shot).replace(QStringLiteral(".png"), QStringLiteral("-search.png")));
    search->setText(QStringLiteral("no such unit"));
    CHECK(list->count() == 0);
    dlg->hide();
}
