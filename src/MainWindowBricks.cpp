// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of Bricks (docs/commands/bricks.md, batch 23): BricksParts' parts list shown as a table, each colour
// with a swatch, and a button that copies it as CSV (for a spreadsheet or an order list).
#include "MainWindow.h"

#include <QClipboard>
#include <QDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include "Language.h"

void MainWindow::setUpBricksTable()
{
    m_runner.setTableWindow([this](const std::string& title, const std::vector<std::string>& columns,
                                   const std::vector<std::vector<std::string>>& rows, const std::string& copyText) {
        auto* dlg = new QDialog(this);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        dlg->setObjectName(QStringLiteral("bricksParts"));
        dlg->setWindowTitle(QString::fromStdString(title));
        auto* layout = new QVBoxLayout(dlg);
        auto* table = new QTableWidget(int(rows.size()), int(columns.size()), dlg);
        QStringList heads;
        for (const auto& c : columns) heads << QString::fromStdString(c);
        table->setHorizontalHeaderLabels(heads);
        table->verticalHeader()->setVisible(false);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        for (int r = 0; r < int(rows.size()); ++r)
            for (int c = 0; c < int(rows[size_t(r)].size()) && c < int(columns.size()); ++c) {
                const QString text = QString::fromStdString(rows[size_t(r)][size_t(c)]);
                auto* item = new QTableWidgetItem(text);
                if (c == 0) item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
                // A "#rrggbb" cell gets a swatch of its colour.
                if (text.size() == 7 && text.startsWith(QLatin1Char('#'))) {
                    QPixmap swatch(14, 14);
                    swatch.fill(QColor(text));
                    item->setIcon(QIcon(swatch));
                }
                table->setItem(r, c, item);
            }
        table->resizeColumnsToContents();
        table->horizontalHeader()->setStretchLastSection(true);
        layout->addWidget(table);
        auto* buttons = new QHBoxLayout;
        auto* copy = new QPushButton(qtr("Copy as CSV"), dlg);
        copy->setObjectName(QStringLiteral("copyCsv"));
        auto* close = new QPushButton(qtr("Close"), dlg);
        close->setDefault(true);
        buttons->addStretch();
        buttons->addWidget(copy);
        buttons->addWidget(close);
        layout->addLayout(buttons);
        const QString csv = QString::fromStdString(copyText);
        connect(copy, &QPushButton::clicked, dlg, [csv] { QGuiApplication::clipboard()->setText(csv); });
        connect(close, &QPushButton::clicked, dlg, &QDialog::close);
        dlg->resize(540, 520);
        dlg->show();
    });
}
