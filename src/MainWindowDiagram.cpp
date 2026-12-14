// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41B (docs/commands/diagram.md): the Diagram command. Diagram opens the preview window; typed options choose what
// is drawn and how, and Export= writes the file straight away (scripts, MCP's run_command):
//   Diagram [Source=Selection|Layers|All|Example|CurvedExample|Storyboard|Music] [Score=<kept score's name>] [View=Axon|Plan|Section|Viewport] [Export=path.svg|pdf|png]
// Card 77J (64D): Source=Music draws a score kept in the model (Score=<name>, or the only one) as the four-step sheet
// score -> rhythm -> grid -> mass (core/MusicDiagram.h), as MCP's diagram source=music.
//   Diagram Role=<role>|None, Diagram Outline=None|Dashed|Solid   (on the selected objects)
// Card 42B: Kind=Steps|Exploded|ProgramStack|SectionPerspective, By=Floor|Layer|Part (exploded), Gap=<times a part's
// height>, FloorHeight=<m>, Style=<id or name> (built in or one of the user's, settings folder/diagram_styles).
#include <QFileInfo>
#include <algorithm>

#include "DiagramPaint.h"
#include "DiagramWindow.h"
#include "Language.h"
#include "MainWindow.h"
#include "ViewportWidget.h"
#include "core/Diagram.h"
#include "core/DiagramStoryboard.h"
#include "core/Music.h"
#include "core/MusicDiagram.h"
#include "core/Storyboard.h"

// Card 41C: whether the storyboard has a built frame whose model was kept (a set of step diagrams can come from it).
bool MainWindow::diagramStoryboardReady() const
{
    const dn::board::Board b = storyboard();
    for (size_t i = 0; i < b.frames.size(); ++i)
        if (b.frames[i].built && m_doc.frameCheckpoints().count(int(i))) return true;
    return false;
}

// The request for a choice of what to draw (0 selection, 1 Diagram layers, 2 all shown, 3 six-step example, 4 curved
// example, 5 the storyboard's built frames) and view (0 axon, 1 plan, 2 section, 3 the active viewport's direction).
dn::DiagramRequest MainWindow::diagramRequestFor(int src, int v, const QString& title, const QString& caption, std::vector<std::string>* notes)
{
    dn::DiagramRequest rq;
    const std::string t = title.isEmpty() ? std::string("DIAGRAM  图解") : title.toStdString();
    switch (src) {
    case 0:
        if (!m_doc.selected().empty()) rq.steps.push_back(dn::diagramStepFromDocument(m_doc, m_doc.selected(), t, caption.toStdString()));
        break;
    case 1:
        rq.steps = dn::diagramStepsFromLayers(m_doc);
        break;
    case 2:
        rq.steps.push_back(dn::diagramStepFromDocument(m_doc, {}, t, caption.toStdString()));
        break;
    case 3:
        rq.steps = dn::diagramSixStepExample();
        break;
    case 4:
        rq.steps = dn::diagramCurvedRoofExample();
        break;
    case 6: {  // card 77J (64D): a kept score as the four-step music sheet
        dn::music::Score sc;
        dn::music::SpaceSheet ss;
        std::string why;
        if (!dn::music::keptScore(m_doc, m_diagramScore.toStdString(), sc, why) || !dn::music::spaceSheet(sc, ss, why)) {
            if (notes) notes->push_back("music: " + why);
            m_diagramMusicWhy = QString::fromStdString(why);
            break;
        }
        m_diagramMusicWhy.clear();
        rq = dn::music::spaceSheetRequest(ss);
        if (notes) notes->insert(notes->end(), ss.notes.begin(), ss.notes.end());
        if (v == 1) rq.view.kind = dn::DiagramViewKind::Plan;
        return rq;  // its own views (axon or plan) and sizes
    }
    default: {  // card 41C: the storyboard's frames
        dn::DiagramStoryboardSteps s = dn::diagramStepsFromStoryboard(m_doc, storyboard());
        rq.steps = std::move(s.steps);
        if (notes) notes->insert(notes->end(), s.notes.begin(), s.notes.end());
    }
    }
    // People and trees at true size: the document's unit in metres (the examples are in metres).
    const bool fromModel = src <= 2 || src == 5;
    if (fromModel) rq.metersPerUnit = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
    if (v == 1) {
        rq.view.kind = dn::DiagramViewKind::Plan;
    } else if (v == 2) {
        rq.view.kind = dn::DiagramViewKind::Section;
        ON_BoundingBox box;
        for (const auto& s : rq.steps)
            for (const auto& o : s.objects)
                if (o.geometry && o.role != "context" && o.role != "previous" && o.role != "removed") o.geometry->GetBoundingBox(box, true);
        rq.view.section = ON_Plane(box.IsValid() ? box.Center() : ON_3dPoint::Origin, -ON_3dVector::YAxis);
        // A clipping plane in the model (shown) is the cut: it keeps the side away from its normal, as in the viewports.
        if (fromModel)
            for (const dn::Object& o : m_doc.objects())
                if (const auto* cp = ON_ClippingPlaneSurface::Cast(o.geometry.get()); cp && !o.hidden && m_doc.layerShown(o.layer)) {
                    rq.view.section = cp->m_clipping_plane.m_plane;
                    if (notes) {  // card 44G: which side the section keeps, so an AI need not draw it to find out
                        const ON_3dVector n = cp->m_clipping_plane.m_plane.zaxis;
                        char b[300];
                        std::snprintf(b, sizeof b,
                                      "section: clipping plane %llu at (%.4g, %.4g, %.4g), normal (%.3g, %.3g, %.3g): it keeps the side its normal "
                                      "points away from and the drawing looks along the normal into it; Flip it to keep the other side",
                                      (unsigned long long)o.id, cp->m_clipping_plane.m_plane.origin.x, cp->m_clipping_plane.m_plane.origin.y,
                                      cp->m_clipping_plane.m_plane.origin.z, n.x, n.y, n.z);
                        notes->push_back(b);
                    }
                    break;
                }
    } else if (v == 3) {
        if (ViewportWidget* vp = activeViewport()) {
            rq.view.kind = dn::DiagramViewKind::Custom;
            rq.view.custom = vp->make2DView();
        }
    }
    return rq;
}

bool MainWindow::runDiagramCommand(const QString& text)
{
    const QStringList words = text.split(u' ', Qt::SkipEmptyParts);
    if (words.isEmpty() || words.first().compare(QStringLiteral("Diagram"), Qt::CaseInsensitive) != 0) return false;
    const std::vector<dn::ObjectId> selection = m_doc.selected();
    bool hasDiagramLayer = false;
    for (const auto& l : m_doc.layers())
        if (l.parent < 0 && l.name == dn::kDiagramLayer) hasDiagramLayer = true;
    // Diagram Role=<role> (Role=None clears it) and Outline=None|Dashed|Solid: kept in the selected objects' user text, one
    // undo step.
    for (int i = 1; i < words.size(); ++i) {
        const QString key = words[i].section(u'=', 0, 0), value = words[i].section(u'=', 1);
        const bool role = key.compare(QStringLiteral("Role"), Qt::CaseInsensitive) == 0;
        if (!role && key.compare(QStringLiteral("Outline"), Qt::CaseInsensitive) != 0) continue;
        std::string v = value.toLower().toStdString();
        if (v == "none" && role) v.clear();
        if (role) {
            const auto names = dn::diagramRoleNames();
            if (std::find(names.begin(), names.end(), v) == names.end()) {
                QStringList all;
                for (const auto& n : names)
                    if (!n.empty()) all << QString::fromStdString(n);
                say(qtr("Diagram: no role %1. Roles: %2, or None.", value, all.join(QStringLiteral(", "))));
                return true;
            }
        } else if (v != "none" && v != "dashed" && v != "solid") {
            say(qtr("Diagram: Outline is None, Dashed or Solid."));
            return true;
        }
        if (selection.empty()) {
            say(qtr("Diagram: select the objects first, then Diagram %1=%2.", key, value));
            return true;
        }
        const std::string k = role ? dn::kDiagramRoleKey : dn::kDiagramOutlineKey;
        m_doc.beginUndo(role ? "Diagram role" : "Diagram outline");
        int changed = 0;
        for (dn::ObjectId id : selection) {
            const dn::Object* o = m_doc.find(id);
            if (!o) continue;
            auto strings = o->userStrings;
            strings.erase(std::remove_if(strings.begin(), strings.end(), [&](const auto& kv) { return kv.first == k; }), strings.end());
            if (!v.empty()) strings.emplace_back(k, v);
            changed += m_doc.setObjectUserStrings(id, strings) ? 1 : 0;
        }
        m_doc.endUndo();
        say(qtr("Diagram: %1 of %2 objects now %3.", changed, int(selection.size()), v.empty() ? qtr("plain masses") : QString::fromStdString(v)));
        if (m_diagramWindow && m_diagramWindow->isVisible()) m_diagramWindow->refresh();
        return true;
    }
    for (const QString& w : words)  // card 41D: the node graph's analysis layers (MainWindowDiagramAnalysis.cpp)
        if (w.compare(QStringLiteral("Source=Analysis"), Qt::CaseInsensitive) == 0) return runDiagramAnalysis(words);
    int source = !selection.empty() ? 0 : diagramStoryboardReady() ? 5 : hasDiagramLayer ? 1 : 2;
    int view = 0;
    QString exportPath;
    // Card 42B: the kind and its options, the style (the user's styles read again first).
    const QString styleProblems = reloadDiagramUserStyles();
    int kind = 0, explodeBy = 0;
    double gap = -1, floorHeight = 0;
    QString style;
    std::string detail = "simple";  // card 42D: Detail=Simple|Full (an exploded axon's floors)
    for (int i = 1; i < words.size(); ++i) {
        const QString w = words[i];
        const QString key = w.section(u'=', 0, 0), value = w.section(u'=', 1);
        if (key.compare(QStringLiteral("Source"), Qt::CaseInsensitive) == 0) {
            const QStringList names = {QStringLiteral("Selection"),     QStringLiteral("Layers"),     QStringLiteral("All"),  QStringLiteral("Example"),
                                       QStringLiteral("CurvedExample"), QStringLiteral("Storyboard"), QStringLiteral("Music")};
            for (int k = 0; k < names.size(); ++k)
                if (value.compare(names[k], Qt::CaseInsensitive) == 0) source = k;
        } else if (key.compare(QStringLiteral("Score"), Qt::CaseInsensitive) == 0) {  // card 77J: Source=Music's score
            m_diagramScore = value;
            source = 6;
        } else if (key.compare(QStringLiteral("View"), Qt::CaseInsensitive) == 0) {
            const QStringList names = {QStringLiteral("Axon"), QStringLiteral("Plan"), QStringLiteral("Section"), QStringLiteral("Viewport")};
            for (int k = 0; k < names.size(); ++k)
                if (value.compare(names[k], Qt::CaseInsensitive) == 0) view = k;
        } else if (key.compare(QStringLiteral("Kind"), Qt::CaseInsensitive) == 0) {
            const auto k = dn::diagramKindFromName(value.toStdString());
            if (!k) {
                say(qtr("Diagram: Kind is Steps, Exploded, ProgramStack or SectionPerspective."));
                return true;
            }
            kind = int(*k);
        } else if (key.compare(QStringLiteral("By"), Qt::CaseInsensitive) == 0) {
            const QStringList names = {QStringLiteral("Floor"), QStringLiteral("Layer"), QStringLiteral("Part")};
            for (int k = 0; k < names.size(); ++k)
                if (value.compare(names[k], Qt::CaseInsensitive) == 0) explodeBy = k;
        } else if (key.compare(QStringLiteral("Detail"), Qt::CaseInsensitive) == 0) {
            detail = value.compare(QStringLiteral("Full"), Qt::CaseInsensitive) == 0 ? "full" : "simple";
        } else if (key.compare(QStringLiteral("Gap"), Qt::CaseInsensitive) == 0) {
            gap = std::max(0.0, value.toDouble());
        } else if (key.compare(QStringLiteral("FloorHeight"), Qt::CaseInsensitive) == 0) {
            floorHeight = std::max(0.0, value.toDouble());
        } else if (key.compare(QStringLiteral("Style"), Qt::CaseInsensitive) == 0) {
            if (!dn::findDiagramStyle(value.toStdString())) {
                QStringList all;
                for (const dn::DiagramStyle* st : dn::allDiagramStyles()) all << QString::fromStdString(st->id);
                say(qtr("Diagram: no style %1. Styles: %2.", value, all.join(QStringLiteral(", "))) +
                    (styleProblems.isEmpty() ? QString() : QStringLiteral(" ") + styleProblems));
                return true;
            }
            style = QString::fromStdString(dn::findDiagramStyle(value.toStdString())->id);
        } else if (key.compare(QStringLiteral("Export"), Qt::CaseInsensitive) == 0) {
            exportPath = words.mid(i).join(u' ').section(u'=', 1);  // a path may hold spaces: the rest of the line
            break;
        }
    }
    // The request for a choice (the window asks again whenever a choice changes).
    auto provide = [this](int src, int v, const QString& title, const QString& caption) { return diagramRequestFor(src, v, title, caption); };
    if (!exportPath.isEmpty()) {
        dn::DiagramRequest rq = provide(source, view, QString(), QString());
        rq.kind = dn::DiagramKind(kind);
        rq.explodeBy = explodeBy == 1 ? "layer" : explodeBy == 2 ? "part" : "floor";
        rq.explodeGap = gap;
        rq.explodeDetail = detail;
        rq.floorHeight = floorHeight;
        if (!style.isEmpty()) rq.style = &dn::diagramStyle(style.toStdString());
        if (rq.steps.empty()) {
            if (source == 6) say(qtr("Diagram: no music to draw: %1.", m_diagramMusicWhy));
            else say(qtr("Diagram: nothing to draw. Select objects, or make a layer named Diagram with a sublayer per step."));
            return true;
        }
        if (source == 6 && view > 1) {
            say(qtr("Diagram: Source=Music is drawn as View=Axon or View=Plan."));
            return true;
        }
        const dn::DiagramSheet sh = dn::buildDiagram(rq);
        QString why;
        if (!writeDiagramFile(sh, exportPath, &why)) {
            say(qtr("Diagram: %1 was not written: %2", QFileInfo(exportPath).fileName(), why));
            return true;
        }
        const dn::DiagramCheck c = dn::checkDiagram(sh, &rq);
        say(qtr("Diagram: %1 tiles written to %2; checks: %3", int(sh.tiles.size()), exportPath,
                c.ok() ? qtr("all good") : QString::fromStdString(c.problems.front())));
        return true;
    }
    if (!m_diagramWindow) m_diagramWindow = new DiagramWindow(this, provide);
    m_diagramWindow->setChoice(source, view);
    m_diagramWindow->setKind(kind, explodeBy, style);
    m_diagramWindow->show();
    m_diagramWindow->raise();
    m_diagramWindow->activateWindow();
    m_diagramWindow->refresh();
    say(qtr("Diagram: %1 tiles. Roles come from each object's Diagram.Role user text; export from the window.",
            int(m_diagramWindow->sheet().tiles.size())));
    return true;
}
