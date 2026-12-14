// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48B (docs/commands/proportions.md): the window's side of Proportions: its diagram (core/Proportion.h, drawn in the
// diagram grammar) shown in a window of its own with Export SVG / PDF / PNG, or written to the file Diagram= names.
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include "DiagramPaint.h"
#include "Language.h"
#include "MainWindow.h"
#include "core/Diagram.h"

void MainWindow::setUpProportionsDiagram()
{
    m_runner.setDiagramOut([this](const dn::DiagramSheet& sheet, const std::string& title, const std::string& path) -> std::string {
        if (!path.empty()) {
            QString why;
            if (!writeDiagramFile(sheet, QString::fromStdString(path), &why)) return why.isEmpty() ? std::string("could not write it") : why.toStdString();
            return {};
        }
        auto* w = new QWidget(this, Qt::Window);
        w->setAttribute(Qt::WA_DeleteOnClose);
        w->setObjectName(QStringLiteral("proportionsDiagram"));
        w->setWindowTitle(QString::fromStdString(title));
        auto* lay = new QVBoxLayout(w);
        auto* scroll = new QScrollArea(w);
        auto* picture = new QLabel;
        picture->setAlignment(Qt::AlignCenter);
        picture->setPixmap(QPixmap::fromImage(diagramImage(sheet, 1.25)));
        scroll->setWidget(picture);
        scroll->setWidgetResizable(true);
        lay->addWidget(scroll, 1);
        auto* row = new QHBoxLayout;
        auto* status = new QLabel(w);
        row->addWidget(status, 1);
        auto kept = std::make_shared<dn::DiagramSheet>(sheet);
        for (const char* ext : {"SVG", "PDF", "PNG"}) {
            auto* b = new QPushButton(qtr("Export %1", QString::fromLatin1(ext)), w);
            const QString e = QString::fromLatin1(ext).toLower();
            connect(b, &QPushButton::clicked, w, [w, kept, e, status] {
                const QString file = QFileDialog::getSaveFileName(w, qtr("Export"), QStringLiteral("proportions.") + e, QStringLiteral("*.") + e);
                if (file.isEmpty()) return;
                QString why;
                status->setText(writeDiagramFile(*kept, file, &why) ? qtr("Written to %1", file) : why);
            });
            row->addWidget(b);
        }
        lay->addLayout(row);
        w->resize(1000, 860);
        w->show();
        return {};
    });
}
