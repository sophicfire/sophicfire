// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// TileFaces' tile picker (TilePicker.h; card TILE-LIB): categories on the left, a search box, each unit shown tiled on
// a 3 x 3 patch, welded and smoothed (TilePaint.h), so what joins and how shows in the picture.
#include "TilePicker.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <vector>

#include "Language.h"
#include "TilePaint.h"
#include "core/TileFaces.h"

namespace dn {

QImage tileThumbnail(const ON_Mesh& unit, int size)
{
    // A unit on its own (a person's unit before it is tiled): the same painter as the patches.
    return tilePaintMesh(unit, size, size);
}

namespace {

// The pictures, made once per run (a unit's picture takes a few milliseconds; the person's own units by name and
// face count, so a re-saved one is drawn again).
QPixmap cachedPicture(const std::string& name, int size)
{
    static std::map<std::string, QPixmap> made;
    const auto unit = tileUnit(name);
    const std::string key = name + "#" + std::to_string(unit ? unit->m_F.Count() : 0) + "#" + std::to_string(size);
    if (auto it = made.find(key); it != made.end()) return it->second;
    QPixmap px = QPixmap::fromImage(tilePatchPicture(name, size));
    made[key] = px;
    return px;
}

}  // namespace

namespace {

// Every unit once, its category and words to search.
struct Entry {
    std::string name;
    QString title, category, words, note;
};

}  // namespace

QDialog* makeTilePicker(QWidget* parent, const std::string& current)
{
    auto* dlg = new QDialog(parent);
    dlg->setWindowTitle(qtr("Tile Units"));
    auto* lay = new QVBoxLayout(dlg);
    lay->addWidget(new QLabel(qtr("Pick the unit each face gets. Tiles weld into one surface and are smoothed together; units of your own are made with SaveTile."), dlg));
    auto* search = new QLineEdit(dlg);
    search->setObjectName(QStringLiteral("tileSearch"));
    search->setPlaceholderText(qtr("Search units"));
    search->setClearButtonEnabled(true);
    lay->addWidget(search);
    auto* row = new QHBoxLayout;
    auto* cats = new QListWidget(dlg);
    cats->setObjectName(QStringLiteral("tileCategories"));
    cats->setMaximumWidth(150);
    auto* allItem = new QListWidgetItem(qtr("All"), cats);
    allItem->setData(Qt::UserRole, QString());
    for (const std::string& c : tileCategories()) new QListWidgetItem(qtr(QString::fromStdString(c)), cats);
    for (int i = 1; i < cats->count(); ++i) cats->item(i)->setData(Qt::UserRole, QString::fromStdString(tileCategories()[size_t(i - 1)]));
    const auto own = tileUserNames();
    if (!own.empty()) new QListWidgetItem(qtr("Your Own"), cats);
    if (!own.empty()) cats->item(cats->count() - 1)->setData(Qt::UserRole, QStringLiteral("#own"));
    row->addWidget(cats);
    auto* list = new QListWidget(dlg);
    list->setObjectName(QStringLiteral("tileList"));
    list->setViewMode(QListView::IconMode);
    const int px = 112;
    list->setIconSize(QSize(px, px));
    list->setGridSize(QSize(px + 28, px + 40));
    list->setResizeMode(QListView::Adjust);
    list->setMovement(QListView::Static);
    list->setWordWrap(true);
    list->setMinimumSize(720, 520);
    row->addWidget(list, 1);
    lay->addLayout(row, 1);
    auto* note = new QLabel(dlg);
    note->setWordWrap(true);
    lay->addWidget(note);

    auto entries = std::make_shared<std::vector<Entry>>();
    for (const auto& i : tileBuiltInInfo())
        entries->push_back({i.name, qtr(QString::fromStdString(i.title)), QString::fromStdString(i.category),
                            (QString::fromStdString(i.name + " " + i.title + " " + i.category) + " " + qtr(QString::fromStdString(i.title)) + " " +
                             qtr(QString::fromStdString(i.category)))
                                .toLower(),
                            qtr(QString::fromStdString(i.note))});
    for (const std::string& n : own)
        entries->push_back({n, QString::fromStdString(n), QStringLiteral("#own"), QString::fromStdString(n).toLower(), qtr("Your own tile: %1", QString::fromStdString(n))});

    const QString first = QString::fromStdString(current);
    auto refill = [cats, search, list, entries, first, px] {
        const QString want = cats->currentItem() ? cats->currentItem()->data(Qt::UserRole).toString() : QString();
        const QString text = search->text().trimmed().toLower();
        const QString keep = list->currentItem() ? list->currentItem()->data(Qt::UserRole).toString() : first;
        list->clear();
        QApplication::setOverrideCursor(Qt::WaitCursor);
        for (const Entry& e : *entries) {
            if (!want.isEmpty() && e.category != want) continue;
            if (!text.isEmpty() && !e.words.contains(text)) continue;
            auto* item = new QListWidgetItem(QIcon(cachedPicture(e.name, px)), e.title, list);
            item->setData(Qt::UserRole, QString::fromStdString(e.name));
            item->setToolTip(e.note);
            if (QString::fromStdString(e.name) == keep) list->setCurrentItem(item);
        }
        QApplication::restoreOverrideCursor();
    };
    QObject::connect(cats, &QListWidget::currentRowChanged, dlg, refill);
    QObject::connect(search, &QLineEdit::textChanged, dlg, refill);
    QObject::connect(list, &QListWidget::currentItemChanged, dlg, [note](QListWidgetItem* it) { note->setText(it ? it->toolTip() : QString()); });
    // Opened on the current unit's category.
    int startRow = 0;
    if (const TileUnitInfo* info = tileBuiltInInfoOf(current)) {
        const auto& cs = tileCategories();
        const auto it = std::find(cs.begin(), cs.end(), info->category);
        if (it != cs.end()) startRow = int(it - cs.begin()) + 1;
    }
    cats->setCurrentRow(startRow);  // fills the list

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dlg);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dlg, &QDialog::reject);
    QObject::connect(list, &QListWidget::itemDoubleClicked, dlg, &QDialog::accept);
    lay->addWidget(buttons);
    return dlg;
}

std::optional<std::string> pickTile(QWidget* parent, const std::string& current)
{
    std::unique_ptr<QDialog> dlg(makeTilePicker(parent, current));
    auto* list = dlg->findChild<QListWidget*>(QStringLiteral("tileList"));
    if (dlg->exec() != QDialog::Accepted || !list || !list->currentItem()) return std::nullopt;
    return list->currentItem()->data(Qt::UserRole).toString().toStdString();
}

}  // namespace dn
