// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41D (docs/commands/diagram.md, section 10): Diagram Source=Analysis. The node graph's analysis layers (what the
// Environment pack's Sun / Field / Wind / Sight Diagram nodes output) drawn in the diagram grammar over the model's
// shown objects, a sheet each; the preview redraws whenever the graph has computed again, so a changed parameter (the
// hour, the wind direction ...) changes the drawing.
//   Diagram Source=Analysis [View=Axon|Plan] [HeatMap=Yes] [Export=path.svg|pdf|png]
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include "DiagramPaint.h"
#include "Language.h"
#include "MainWindow.h"
#include "NodeEditor.h"
#include "core/AnalysisSetup.h"
#include "core/DiagramAnalysis.h"

namespace {

struct AnalysisChoice {
    int view = -1;  // -1: each kind's own (sun and radiation axonometric, wind and sight plan); 0 axonometric, 1 plan
    bool heat = false;
};

}  // namespace

// The sheets from what the node graph holds now (empty, with why, when it has no analysis layers or is computing).
dn::DiagramSheet MainWindow::diagramAnalysisSheet(int view, bool heat, QString* why, dn::DiagramCheck* check)
{
    dn::DiagramSheet sheet;
    NodeEditorWindow* ed = nodeEditor(false);
    if (!ed) {
        *why = qtr("Diagram: open NodeEditor and add a Sun, Field, Wind or Sight Diagram node (Environment) first.");
        return sheet;
    }
    if (ed->computing()) {
        *why = qtr("Diagram: the node graph is still computing.");
        return sheet;
    }
    const auto layers = dn::analysisLayersFromGraph(ed->rootGraph());
    if (layers.empty()) {
        *why = qtr("Diagram: the node graph has no analysis layers. Connect an analysis node to a Sun, Field, Wind or Sight Diagram node.");
        return sheet;
    }
    dn::AnalysisRequest rq;
    rq.masses = dn::diagramStepFromDocument(m_doc, {}, {}, {}).objects;
    rq.metersPerUnit = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
    // Card 41F: the Environment pack works in metres. In a model in other units, a layer whose size matches the masses'
    // in metres (the Analysis graph scales the buildings to metres first) is scaled back to model units; one already
    // the masses' size (geometry fed in as it is) is left alone.
    ON_BoundingBox massBox;
    for (const auto& o : rq.masses)
        if (o.geometry) o.geometry->GetBoundingBox(massBox, true);
    auto inModelUnits = [&](dn::AnalysisLayer l) {
        const double mpu = rq.metersPerUnit;
        if (mpu == 1 || !(mpu > 0) || !massBox.IsValid()) return l;
        ON_BoundingBox b;
        for (const auto& p : l.points) b.Set(p, b.IsValid());
        for (const auto* ls : {&l.lines, &l.lines2})
            for (const auto& line : *ls)
                for (const auto& p : line) b.Set(p, b.IsValid());
        const double L = b.IsValid() ? b.Diagonal().Length() : 0, D = massBox.Diagonal().Length();
        if (L > 0 && D > 0 && std::abs(std::log(L / (D * mpu))) < std::abs(std::log(L / D))) dn::scaleAnalysisLayer(l, 1 / mpu);
        return l;
    };
    for (const auto& l : layers) {
        dn::AnalysisSheet s;
        s.layers = {inModelUnits(l.layer)};
        s.kind = l.layer.type == "field" ? (l.layer.quantity == "hours" ? "hours" : "radiation") : l.layer.type;
        const bool planByDefault = s.kind == "wind" || s.kind == "sight";
        s.view = (view == 1 || (view < 0 && planByDefault)) ? dn::DiagramViewKind::Plan : dn::DiagramViewKind::Axon;
        s.heatMap = heat;
        rq.sheets.push_back(std::move(s));
    }
    sheet = dn::buildAnalysisDiagram(rq);
    if (check) *check = dn::checkAnalysisDiagram(sheet, rq);
    return sheet;
}

bool MainWindow::runDiagramAnalysis(const QStringList& words)
{
    AnalysisChoice choice;
    QString exportPath;
    for (int i = 1; i < words.size(); ++i) {
        const QString key = words[i].section(u'=', 0, 0), value = words[i].section(u'=', 1);
        if (key.compare(QStringLiteral("View"), Qt::CaseInsensitive) == 0) {
            if (value.compare(QStringLiteral("Axon"), Qt::CaseInsensitive) == 0) choice.view = 0;
            else if (value.compare(QStringLiteral("Plan"), Qt::CaseInsensitive) == 0) choice.view = 1;
        } else if (key.compare(QStringLiteral("HeatMap"), Qt::CaseInsensitive) == 0) {
            choice.heat = value.compare(QStringLiteral("Yes"), Qt::CaseInsensitive) == 0;
        } else if (key.compare(QStringLiteral("Export"), Qt::CaseInsensitive) == 0) {
            exportPath = words.mid(i).join(u' ').section(u'=', 1);
            break;
        }
    }
    // The sheets from what the graph holds now (empty when it has no analysis layers or is computing).
    auto checks = std::make_shared<dn::DiagramCheck>();
    auto build = [this, choice, checks](QString* why) { return diagramAnalysisSheet(choice.view, choice.heat, why, checks.get()); };
    if (!exportPath.isEmpty()) {
        QString why;
        const dn::DiagramSheet sh = build(&why);
        if (sh.tiles.empty()) {
            say(why);
            return true;
        }
        if (!writeDiagramFile(sh, exportPath, &why)) {
            say(qtr("Diagram: %1 was not written: %2", QFileInfo(exportPath).fileName(), why));
            return true;
        }
        const dn::DiagramCheck& c = *checks;
        say(qtr("Diagram: %1 analysis sheets written to %2; checks: %3", int(sh.tiles.size()), exportPath,
                c.ok() ? qtr("all good") : QString::fromStdString(c.problems.front())));
        return true;
    }
    // The preview: the sheets as a picture, drawn again after every pass of the graph.
    if (m_analysisWindow) m_analysisWindow->close(), m_analysisWindow->deleteLater();
    auto* w = new QWidget(this, Qt::Window);
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->setObjectName(QStringLiteral("diagramAnalysisWindow"));
    w->setWindowTitle(qtr("Analysis Diagram"));
    auto* lay = new QVBoxLayout(w);
    auto* scroll = new QScrollArea(w);
    auto* picture = new QLabel;
    picture->setAlignment(Qt::AlignCenter);
    scroll->setWidget(picture);
    scroll->setWidgetResizable(true);
    lay->addWidget(scroll, 1);
    auto* row = new QHBoxLayout;
    auto* status = new QLabel(w);
    status->setWordWrap(true);
    row->addWidget(status, 1);
    auto sheet = std::make_shared<dn::DiagramSheet>();
    auto redraw = [build, picture, status, sheet, checks] {
        QString why;
        *sheet = build(&why);
        if (sheet->tiles.empty()) {
            if (!why.isEmpty()) status->setText(why);
            return;
        }
        const QImage img = diagramImage(*sheet, 1.5);
        picture->setPixmap(QPixmap::fromImage(img));
        const dn::DiagramCheck& c = *checks;
        status->setText(qtr("%1 analysis sheets; checks: %2", int(sheet->tiles.size()), c.ok() ? qtr("all good") : QString::fromStdString(c.problems.front())));
    };
    for (const char* ext : {"SVG", "PDF", "PNG"}) {
        auto* b = new QPushButton(qtr("Export %1", QString::fromLatin1(ext)), w);
        const QString e = QString::fromLatin1(ext).toLower();
        connect(b, &QPushButton::clicked, w, [w, sheet, e, status] {
            if (sheet->tiles.empty()) return;
            const QString path = QFileDialog::getSaveFileName(w, qtr("Export"), QStringLiteral("analysis.") + e, QStringLiteral("*.") + e);
            if (path.isEmpty()) return;
            QString why;
            status->setText(writeDiagramFile(*sheet, path, &why) ? qtr("Written to %1", path) : why);
        });
        row->addWidget(b);
    }
    lay->addLayout(row);
    if (NodeEditorWindow* ed = nodeEditor(false)) connect(ed, &NodeEditorWindow::passDone, w, redraw);
    m_analysisWindow = w;
    w->resize(1000, 900);
    w->show();
    redraw();
    say(qtr("Diagram: %1 analysis sheets; the drawing follows the node graph.", int(sheet->tiles.size())));
    return true;
}
