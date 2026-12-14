// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45F (docs/commands/procedural_architecture.md, "45F 一键配方"): ExplodedAssembly, the exploded assembly drawing
// of the selected objects in one go: each object (each piece of an object made of several) a part, pulled apart up the
// z axis with alignment dashes and the parts' names on the left (card 42B's exploded axon, by part, every piece drawn).
//   ExplodedAssembly [Gap=<times a part's height>] [Style=<id>] [Export=path.svg|pdf|png]
// Without Export it opens its own preview window (export from there).
#include <QFileInfo>
#include <QPointer>

#include "DiagramPaint.h"
#include "DiagramWindow.h"
#include "Language.h"
#include "MainWindow.h"
#include "core/Diagram.h"
#include "core/ExplodedAssembly.h"

bool MainWindow::runRecipeCommand(const QString& text)
{
    const QStringList words = text.split(u' ', Qt::SkipEmptyParts);
    if (words.isEmpty() || words.first().compare(QStringLiteral("ExplodedAssembly"), Qt::CaseInsensitive) != 0) return false;
    const std::vector<dn::ObjectId> selection = m_doc.selected();
    if (selection.empty()) {
        say(qtr("ExplodedAssembly: select the parts (or one object made of several pieces) first."));
        return true;
    }
    const QString styleProblems = reloadDiagramUserStyles();
    double gap = -1;
    QString style, exportPath;
    for (int i = 1; i < words.size(); ++i) {
        const QString key = words[i].section(u'=', 0, 0), value = words[i].section(u'=', 1);
        if (key.compare(QStringLiteral("Gap"), Qt::CaseInsensitive) == 0) {
            gap = std::max(0.0, value.toDouble());
        } else if (key.compare(QStringLiteral("Style"), Qt::CaseInsensitive) == 0) {
            if (!dn::findDiagramStyle(value.toStdString())) {
                say(qtr("ExplodedAssembly: no style %1.", value) + (styleProblems.isEmpty() ? QString() : QStringLiteral(" ") + styleProblems));
                return true;
            }
            style = QString::fromStdString(dn::findDiagramStyle(value.toStdString())->id);
        } else if (key.compare(QStringLiteral("Export"), Qt::CaseInsensitive) == 0) {
            exportPath = words.mid(i).join(u' ').section(u'=', 1);
            break;
        }
    }
    dn::DiagramRequest rq = dn::explodedAssemblyRequest(m_doc, selection, gap);
    if (!style.isEmpty()) rq.style = &dn::diagramStyle(style.toStdString());
    if (rq.steps.empty() || rq.steps.front().objects.empty()) {
        say(qtr("ExplodedAssembly: nothing to draw in the selection."));
        return true;
    }
    if (!exportPath.isEmpty()) {
        const dn::DiagramSheet sh = dn::buildDiagram(rq);
        QString why;
        if (!writeDiagramFile(sh, exportPath, &why)) {
            say(qtr("ExplodedAssembly: %1 was not written: %2", QFileInfo(exportPath).fileName(), why));
            return true;
        }
        say(qtr("ExplodedAssembly: %1 parts drawn to %2.", int(sh.partNames.size()), exportPath));
        return true;
    }
    // Its own window: whatever is chosen there, the parts stay these (the view choice is honoured).
    static QPointer<DiagramWindow> window;
    static dn::DiagramRequest kept;
    kept = rq;
    if (!window)
        window = new DiagramWindow(this, [](int, int view, const QString&, const QString&) {
            dn::DiagramRequest r = kept;
            if (view == 1) r.view.kind = dn::DiagramViewKind::Plan;
            return r;
        });
    window->setChoice(0, 0);
    window->setKind(1, 2, style);
    window->show();
    window->raise();
    window->activateWindow();
    window->refresh();
    say(qtr("ExplodedAssembly: %1 parts; export from the window.", int(window->sheet().partNames.size())));
    return true;
}
