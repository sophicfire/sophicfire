// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41F (docs/commands/diagram.md, section 11): the Analysis command. One window: pick the buildings (and what stands
// round them), tick sun / sun hours or radiation / wind / sight, a few parameters with good defaults, Run. A node graph
// of the Environment pack's nodes and its diagram kinds is made and computed apart from the user's node editor (a
// worker thread, with progress and Stop); the four sheets show in the window in the diagram grammar (41D) and export as
// SVG, PDF or PNG; "Open in Node Editor" puts the same graph (with Pick from Model nodes) in the editor to tune.
//   Analysis                                   the window (the selection is taken as the buildings)
//   Analysis Export=/path/analysis.png         no window: the selection, the last settings, written to the file
//   Analysis HeatMap=Yes Export=...            the plain heat maps instead (the window: "Drawn as")
// MCP: diagram op=analysis (MainWindowMcpDiagram.cpp calls mcpAnalysisRequest).
#include <optional>

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <mutex>
#include <thread>

#include "AnalysisWindow.h"
#include "DiagramPaint.h"
#include "Language.h"
#include "MainWindow.h"
#include "NodeEditor.h"
#include "core/AnalysisSetup.h"
#include "core/Terrain.h"
#include "core/Units.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/ModelRefs.h"
#include "core/nodes/NodeFile.h"

namespace {

bool isMass(const ON_Geometry* g)
{
    if (!g) return false;
    const ON::object_type t = g->ObjectType();
    return t == ON::brep_object || t == ON::extrusion_object || t == ON::mesh_object || t == ON::subd_object;
}

}  // namespace

// ---------------------------------------------------------------- the setup from the model

// Card 46B: the ground under the buildings: the largest terrain (45D) or open mesh / surface seen from above whose
// plan covers most of the buildings' (a terrain first); 0 when there is none.
dn::ObjectId MainWindow::analysisTerrainFor(const std::vector<dn::ObjectId>& buildings) const
{
    ON_BoundingBox bb;
    for (const dn::ObjectId id : buildings)
        if (const dn::Object* o = m_doc.find(id); o && o->geometry) o->geometry->GetBoundingBox(bb, true);
    if (!bb.IsValid()) return 0;
    const double barea = std::max(1e-12, (bb.m_max.x - bb.m_min.x) * (bb.m_max.y - bb.m_min.y));
    dn::ObjectId best = 0;
    double bestScore = 0;
    for (const auto& o : m_doc.objects()) {
        if (!o.geometry || !m_doc.isVisible(o) || std::find(buildings.begin(), buildings.end(), o.id) != buildings.end()) continue;
        const ON_Geometry* g = o.geometry.get();
        const bool terrain = dn::isTerrain(*g);
        bool open = false;
        if (const auto* m = ON_Mesh::Cast(g)) open = !m->IsClosed();
        else if (const auto* b = ON_Brep::Cast(g)) open = !b->IsSolid();
        else if (ON_Surface::Cast(g)) open = true;
        if (!terrain && !open) continue;
        const ON_BoundingBox ob = g->BoundingBox();
        if (!ob.IsValid()) continue;
        const double ox = std::min(ob.m_max.x, bb.m_max.x) - std::max(ob.m_min.x, bb.m_min.x), oy = std::min(ob.m_max.y, bb.m_max.y) - std::max(ob.m_min.y, bb.m_min.y);
        if (ox <= 0 || oy <= 0 || ox * oy < 0.5 * barea) continue;
        const double area = (ob.m_max.x - ob.m_min.x) * (ob.m_max.y - ob.m_min.y);
        // Thin in plan (a wall, a facade panel) is not a ground, nor is something as tall as it is wide (an open shell).
        if (area < barea) continue;
        if (!terrain && ob.m_max.z - ob.m_min.z > 0.6 * std::min(ob.m_max.x - ob.m_min.x, ob.m_max.y - ob.m_min.y)) continue;
        const double score = area * (terrain ? 1e3 : 1);
        if (score > bestScore) bestScore = score, best = o.id;
    }
    return best;
}

dn::AnalysisSetup MainWindow::analysisSetupFor(const std::vector<dn::ObjectId>& buildings, const std::vector<dn::ObjectId>& contextIn,
                                               std::vector<dn::DiagramObject>* masses, const QString& groundIn)
{
    // Card 46B: the ground (auto: the largest terrain under the buildings); it is not one of the surroundings.
    const QString ground = groundIn.isEmpty() ? QSettings().value(QStringLiteral("analysis/ground"), QStringLiteral("auto")).toString() : groundIn;
    dn::ObjectId terrainId = 0;
    if (ground == u"auto") terrainId = analysisTerrainFor(buildings);
    else if (ground != u"none") terrainId = dn::ObjectId(ground.toDouble());
    std::vector<dn::ObjectId> context;
    for (const dn::ObjectId id : contextIn)
        if (id != terrainId) context.push_back(id);
    dn::AnalysisSetup s;
    s.metersPerUnit = ON::UnitScale(m_doc.units(), ON::LengthUnitSystem::Meters);
    // Where: the document's place on earth when it has one, else the last used (Shanghai the first time).
    QSettings q;
    s.latitude = q.value(QStringLiteral("analysis/latitude"), s.latitude).toDouble();
    s.longitude = q.value(QStringLiteral("analysis/longitude"), s.longitude).toDouble();
    s.timeZone = q.value(QStringLiteral("analysis/timeZone"), s.timeZone).toDouble();
    const dn::EarthLocation& loc = m_doc.docExtras().location;
    if (loc.set) {
        s.latitude = loc.latitude, s.longitude = loc.longitude;
        s.timeZone = std::round(loc.longitude / 15);
        s.north = loc.north - 90;  // the pack's North: from +y, anticlockwise
    }
    s.month = q.value(QStringLiteral("analysis/month"), s.month).toInt();
    s.day = q.value(QStringLiteral("analysis/day"), s.day).toInt();
    s.hour = q.value(QStringLiteral("analysis/hour"), s.hour).toDouble();
    s.windDirection = q.value(QStringLiteral("analysis/windDirection"), s.windDirection).toDouble();
    s.windSpeed = q.value(QStringLiteral("analysis/windSpeed"), s.windSpeed).toDouble();
    s.quality = q.value(QStringLiteral("analysis/quality"), s.quality).toInt();
    s.heatMap = q.value(QStringLiteral("analysis/heat_map"), s.heatMap).toBool();
    s.radiation = q.value(QStringLiteral("analysis/radiation"), false).toBool();
    s.sun = q.value(QStringLiteral("analysis/sun"), true).toBool();
    s.field = q.value(QStringLiteral("analysis/field"), true).toBool();
    s.wind = q.value(QStringLiteral("analysis/wind"), true).toBool();
    s.sight = q.value(QStringLiteral("analysis/sight"), true).toBool();
    s.epw = q.value(QStringLiteral("analysis/epw")).toString().toStdString();
    // Card 42A.
    s.sunlightCode = q.value(QStringLiteral("analysis/sunlightCode"), false).toBool();
    s.facadeRadiation = q.value(QStringLiteral("analysis/facadeRadiation"), false).toBool();
    s.annualWind = q.value(QStringLiteral("analysis/annualWind"), false).toBool();
    s.sunlightDay = q.value(QStringLiteral("analysis/sunlightDay"), QString::fromStdString(s.sunlightDay)).toString().toStdString();
    s.sunlightHours = q.value(QStringLiteral("analysis/sunlightHours"), s.sunlightHours).toDouble();
    s.sill = q.value(QStringLiteral("analysis/sill"), s.sill).toDouble();
    s.floorHeight = q.value(QStringLiteral("analysis/floorHeight"), s.floorHeight).toDouble();
    s.sampleSpacing = q.value(QStringLiteral("analysis/sampleSpacing"), s.sampleSpacing).toDouble();
    s.windDirections = q.value(QStringLiteral("analysis/windDirections"), s.windDirections).toInt();
    s.windSeed = q.value(QStringLiteral("analysis/windSeed"), s.windSeed).toInt();
    for (const QString& f : q.value(QStringLiteral("analysis/windFrequencies")).toString().split(u',', Qt::SkipEmptyParts)) s.windFrequencies.push_back(f.trimmed().toDouble());
    // The buildings and the context: only masses (polysurfaces, extrusions, meshes, SubDs).
    std::vector<dn::ObjectId> b, c;
    for (const dn::ObjectId id : buildings)
        if (const dn::Object* o = m_doc.find(id); o && isMass(o->geometry.get())) b.push_back(id), s.buildings.push_back(o->geometry);
    for (const dn::ObjectId id : context)
        if (const dn::Object* o = m_doc.find(id); o && isMass(o->geometry.get()) && std::find(b.begin(), b.end(), id) == b.end())
            c.push_back(id), s.context.push_back(o->geometry);
    s.buildingRefs = dn::nodes::uuidsOf(m_doc, b);
    s.contextRefs = dn::nodes::uuidsOf(m_doc, c);
    if (terrainId && std::find(b.begin(), b.end(), terrainId) == b.end())
        if (const dn::Object* o = m_doc.find(terrainId); o && o->geometry) {
            s.terrain = o->geometry;
            const auto refs = dn::nodes::uuidsOf(m_doc, {terrainId});
            if (!refs.empty()) s.terrainRef = refs.front();
        }
    if (masses) {
        masses->clear();
        if (!b.empty()) *masses = dn::diagramStepFromDocument(m_doc, b, {}, {}).objects;
        if (!c.empty())
            for (dn::DiagramObject o : dn::diagramStepFromDocument(m_doc, c, {}, {}).objects) {
                o.role = "context";
                masses->push_back(std::move(o));
            }
    }
    return s;
}

std::vector<dn::ObjectId> MainWindow::analysisContextFor(int choice, const std::vector<dn::ObjectId>& buildings) const
{
    // choice: 0 nothing; 1 every other mass shown; 2 + k: the masses on layer k (and its sublayers).
    std::vector<dn::ObjectId> out;
    if (choice <= 0) return out;
    auto under = [&](int layer, int top) {
        for (int l = layer; l >= 0; l = l < int(m_doc.layers().size()) ? m_doc.layers()[size_t(l)].parent : -1)
            if (l == top) return true;
        return false;
    };
    for (const auto& o : m_doc.objects()) {
        if (!isMass(o.geometry.get()) || std::find(buildings.begin(), buildings.end(), o.id) != buildings.end()) continue;
        if (choice == 1 ? m_doc.isVisible(o) : under(o.layer, choice - 2)) out.push_back(o.id);
    }
    return out;
}

void MainWindow::keepAnalysisSettings(const dn::AnalysisSetup& s)
{
    QSettings q;
    q.setValue(QStringLiteral("analysis/latitude"), s.latitude);
    q.setValue(QStringLiteral("analysis/longitude"), s.longitude);
    q.setValue(QStringLiteral("analysis/timeZone"), s.timeZone);
    q.setValue(QStringLiteral("analysis/month"), s.month);
    q.setValue(QStringLiteral("analysis/day"), s.day);
    q.setValue(QStringLiteral("analysis/hour"), s.hour);
    q.setValue(QStringLiteral("analysis/windDirection"), s.windDirection);
    q.setValue(QStringLiteral("analysis/windSpeed"), s.windSpeed);
    q.setValue(QStringLiteral("analysis/quality"), s.quality);
    q.setValue(QStringLiteral("analysis/heat_map"), s.heatMap);
    q.setValue(QStringLiteral("analysis/radiation"), s.radiation);
    q.setValue(QStringLiteral("analysis/sun"), s.sun);
    q.setValue(QStringLiteral("analysis/field"), s.field);
    q.setValue(QStringLiteral("analysis/wind"), s.wind);
    q.setValue(QStringLiteral("analysis/sight"), s.sight);
    q.setValue(QStringLiteral("analysis/epw"), QString::fromStdString(s.epw));
    q.setValue(QStringLiteral("analysis/sunlightCode"), s.sunlightCode);
    q.setValue(QStringLiteral("analysis/facadeRadiation"), s.facadeRadiation);
    q.setValue(QStringLiteral("analysis/annualWind"), s.annualWind);
    q.setValue(QStringLiteral("analysis/sunlightDay"), QString::fromStdString(s.sunlightDay));
    q.setValue(QStringLiteral("analysis/sunlightHours"), s.sunlightHours);
    q.setValue(QStringLiteral("analysis/sill"), s.sill);
    q.setValue(QStringLiteral("analysis/floorHeight"), s.floorHeight);
    q.setValue(QStringLiteral("analysis/sampleSpacing"), s.sampleSpacing);
    q.setValue(QStringLiteral("analysis/windDirections"), s.windDirections);
    q.setValue(QStringLiteral("analysis/windSeed"), s.windSeed);
    QStringList f;
    for (double x : s.windFrequencies) f << QString::number(x);
    q.setValue(QStringLiteral("analysis/windFrequencies"), f.join(u','));
}

// Runs the setup to the end on a worker thread while the window stays live (MCP, Export=); the sheet, or empty and why.
dn::DiagramSheet MainWindow::analysisRunNow(const dn::AnalysisSetup& setup, const std::vector<dn::DiagramObject>& masses, double limitSeconds,
                                            QString* why, dn::DiagramCheck* check, double* seconds, std::shared_ptr<dn::AnalysisExtras>* extras)
{
    // Card 46C (44G's fresh agent: the heat-map version of the same analysis computed it all again, 34 s): the last
    // finished run is kept with its graph's text (the buildings' geometry, the place and time, the settings); a run whose
    // graph is the same (the heat maps, other titles or another view) draws from its results instead of computing again.
    struct LastRun {
        const MainWindow* owner = nullptr;
        std::string key;
        std::unique_ptr<AnalysisJob> job;
    };
    static LastRun last;
    auto job = std::make_unique<AnalysisJob>();
    job->setup = setup;
    job->ag = dn::buildAnalysisGraph(setup, job->graph);
    if (!job->ag.ok) {
        *why = QString::fromStdString(job->ag.error);
        return {};
    }
    // The graph's text, and what is worked out beside it (sunlight to the code, facade radiation, the year's wind).
    std::string key = dn::nodes::writeGraph(job->graph, 0);
    {
        char b[512];
        std::snprintf(b, sizeof b, "|%d %s %.9g %.9g %.9g %.9g %.9g %.9g|%d %.9g|%d %d %d|%s|%.12g",
                      int(setup.sunlightCode), setup.sunlightDay.c_str(), setup.sunlightHours, setup.sunlightStart, setup.sunlightEnd,
                      setup.sill, setup.floorHeight, setup.sampleSpacing, int(setup.facadeRadiation), setup.patchSize,
                      int(setup.annualWind), setup.windDirections, setup.windSeed, setup.epw.c_str(), setup.metersPerUnit);
        key += b;
        for (double f : setup.windFrequencies) key += " " + std::to_string(f);
        key += "|" + std::to_string(setup.buildings.size()) + "/" + std::to_string(setup.context.size());
        // The graph's file leaves geometry out: each building's and surrounding's own checksum and box.
        for (const auto* list : {&setup.buildings, &setup.context})
            for (const auto& g : *list) {
                if (!g) continue;
                const ON_BoundingBox bb = g->BoundingBox();
                std::snprintf(b, sizeof b, " %u:%.9g,%.9g,%.9g,%.9g,%.9g,%.9g", unsigned(g->DataCRC(0)), bb.m_min.x, bb.m_min.y, bb.m_min.z, bb.m_max.x,
                              bb.m_max.y, bb.m_max.z);
                key += b;
            }
    }

    if (last.owner == this && last.job && last.key == key) {
        if (seconds) *seconds = 0;
        const dn::AnalysisRequest rq = dn::analysisRequestFor(setup, last.job->graph, last.job->ag, masses);
        if (extras) *extras = last.job->ag.extras;
        if (rq.sheets.empty()) {
            *why = qtr("Analysis: nothing came out of the graph: %1", QString::fromStdString(last.job->why));
            return {};
        }
        dn::DiagramSheet sheet = dn::buildAnalysisDiagram(rq);
        if (check && !setup.heatMap) *check = dn::checkAnalysisDiagram(sheet, rq);
        sheet.notes.push_back("the results of the last run were drawn again (the same buildings and settings): nothing was computed again");
        if (!last.job->why.empty()) *why = QString::fromStdString(last.job->why);
        return sheet;
    }
    last = {};  // a new run: the old results let go before it (memory)
    job->start();
    QElapsedTimer t;
    t.start();
    while (!job->done) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
        if (t.elapsed() > qint64(limitSeconds * 1000)) {
            job->cancel = true;
            *why = qtr("Analysis: stopped after %1 s (the time limit).", int(limitSeconds));
            return {};
        }
    }
    if (seconds) *seconds = job->seconds;
    if (!job->ok) {
        *why = QString::fromStdString(job->why);
        return {};
    }
    const dn::AnalysisRequest rq = dn::analysisRequestFor(setup, job->graph, job->ag, masses);
    if (extras) *extras = job->ag.extras;
    if (rq.sheets.empty()) {
        *why = qtr("Analysis: nothing came out of the graph: %1", QString::fromStdString(job->why));
        return {};
    }
    const dn::DiagramSheet sheet = dn::buildAnalysisDiagram(rq);
    if (check && !setup.heatMap) *check = dn::checkAnalysisDiagram(sheet, rq);  // heat maps are not the grammar
    if (!job->why.empty()) *why = QString::fromStdString(job->why);  // node warnings, the sheets drawn anyway
    last.owner = this;  // card 46C: kept for a run with the same graph
    last.key = key;
    last.job = std::move(job);
    return sheet;
}

// Puts the setup's graph, with Pick from Model nodes for the buildings, into the node editor (one undo step there).
bool MainWindow::openAnalysisInNodeEditor(const dn::AnalysisSetup& setup)
{
    using namespace dn::nodes;
    Graph made;
    const dn::AnalysisGraph ag = dn::buildAnalysisGraph(setup, made, true);
    if (!ag.ok) {
        say(qtr("Analysis: %1", QString::fromStdString(ag.error)));
        return false;
    }
    runNodesCommand(QStringLiteral("NodeEditor"));
    NodeEditorWindow* ed = nodeEditor(false);
    if (!ed) return false;
    double right = 0, top = 0;
    bool any = false;
    for (const Node& n : ed->graph().nodes()) right = any ? std::max(right, n.x) : n.x, top = any ? std::min(top, n.y) : n.y, any = true;
    const double dx = any ? right + 360 : 0, dy = any ? top : 0;
    std::map<NodeId, NodeId> to;
    ed->edit(qtr("Analysis graph"), [&] {
        Graph& g = ed->graph();
        for (const NodeId id : ag.nodes) {
            Node n = *made.node(id);
            n.x += dx, n.y += dy;
            to[id] = g.insert(std::move(n));
        }
        for (const Link& l : made.links())
            if (to.count(l.from) && to.count(l.to)) g.addLink(to[l.from], l.out, to[l.to], l.in);
        std::vector<NodeId> members;
        for (const auto& [a, b] : to) members.push_back(b);
        const int grp = g.addGroup(qtr("Analysis").toStdString(), members);
        std::string note = qtr("Made by the Analysis command. Diagram Source=Analysis draws the four diagram nodes; change a value and the drawing follows.").toStdString();
        if (setup.metersPerUnit != 1)
            note += " " + qtr("The Environment nodes work in metres: the Scale node takes the buildings there, and the Diagram command draws the results back in the model's units.").toStdString();
        g.setGroupLook(grp, qtr("Analysis").toStdString(), note, 0, 0);
    });
    ed->modelChanged();
    say(qtr("Analysis: %1 nodes put in the node editor; Diagram Source=Analysis draws them.", int(to.size())));
    return true;
}

// ---------------------------------------------------------------- the command and its window

bool MainWindow::runAnalysisCommand(const QString& text)
{
    const QStringList words = text.split(u' ', Qt::SkipEmptyParts);
    if (words.isEmpty() || words.first().compare(QStringLiteral("Analysis"), Qt::CaseInsensitive) != 0) return false;
    const std::vector<dn::ObjectId> selection = m_doc.selected();
    QString exportPath;
    std::optional<bool> heatMap;  // HeatMap=Yes|No: the plain heat maps instead of the diagram grammar
    std::optional<bool> code, facade, annual;  // card 42A: SunlightCode=, FacadeRadiation=, AnnualWind=
    for (int i = 1; i < words.size(); ++i) {
        const QString key = words[i].section(u'=', 0, 0);
        const bool yes = words[i].section(u'=', 1).compare(QStringLiteral("Yes"), Qt::CaseInsensitive) == 0;
        if (key.compare(QStringLiteral("SunlightCode"), Qt::CaseInsensitive) == 0) { code = yes; continue; }
        if (key.compare(QStringLiteral("FacadeRadiation"), Qt::CaseInsensitive) == 0) { facade = yes; continue; }
        if (key.compare(QStringLiteral("AnnualWind"), Qt::CaseInsensitive) == 0) { annual = yes; continue; }
        if (words[i].section(u'=', 0, 0).compare(QStringLiteral("HeatMap"), Qt::CaseInsensitive) == 0) {
            heatMap = words[i].section(u'=', 1).compare(QStringLiteral("Yes"), Qt::CaseInsensitive) == 0;
            continue;
        }
        if (words[i].section(u'=', 0, 0).compare(QStringLiteral("Export"), Qt::CaseInsensitive) == 0) {
            exportPath = words.mid(i).join(u' ').section(u'=', 1);
            break;
        }
    }
    if (!exportPath.isEmpty()) {
        if (selection.empty()) {
            say(qtr("Analysis: select the buildings first."));
            return true;
        }
        std::vector<dn::DiagramObject> masses;
        dn::AnalysisSetup s = analysisSetupFor(selection, analysisContextFor(1, selection), &masses);
        if (heatMap) s.heatMap = *heatMap;
        if (code) s.sunlightCode = *code;
        if (facade) s.facadeRadiation = *facade;
        if (annual) s.annualWind = *annual;
        QString why;
        dn::DiagramCheck check;
        const dn::DiagramSheet sheet = analysisRunNow(s, masses, 300, &why, &check);
        if (sheet.tiles.empty()) {
            say(why);
            return true;
        }
        if (!writeDiagramFile(sheet, exportPath, &why)) say(qtr("Analysis: %1 was not written: %2", QFileInfo(exportPath).fileName(), why));
        else if (s.heatMap) say(qtr("Analysis: %1 heat maps written to %2", int(sheet.tiles.size()), exportPath));
        else say(qtr("Analysis: %1 sheets written to %2; checks: %3", int(sheet.tiles.size()), exportPath,
                     check.ok() ? qtr("all good") : QString::fromStdString(check.problems.front())));
        return true;
    }
    showAnalysisWindow();
    return true;
}

void MainWindow::showAnalysisWindow()
{
    if (m_analysisRunWindow) {
        m_analysisRunWindow->show();
        m_analysisRunWindow->raise();
        m_analysisRunWindow->activateWindow();
        return;
    }
    AnalysisWindow::Hooks h;
    h.setupFor = [this](const std::vector<dn::ObjectId>& b, int context, std::vector<dn::DiagramObject>* masses) {
        return analysisSetupFor(b, analysisContextFor(context, b), masses);
    };
    h.selection = [this] { return m_doc.selected(); };
    h.countBuildings = [this](const std::vector<dn::ObjectId>& ids) {
        int n = 0;
        for (const dn::ObjectId id : ids)
            if (const dn::Object* o = m_doc.find(id); o && isMass(o->geometry.get())) ++n;
        return n;
    };
    h.selectedPoints = [this] {
        std::vector<ON_3dPoint> pts;
        for (const dn::ObjectId id : m_doc.selected())
            if (const dn::Object* o = m_doc.find(id); o && o->geometry) {
                if (const auto* p = ON_Point::Cast(o->geometry.get())) pts.push_back(p->point);
                else {
                    const ON_BoundingBox b = o->geometry->BoundingBox();
                    pts.push_back(ON_3dPoint(b.Center().x, b.Center().y, b.m_max.z));
                }
            }
        return pts;
    };
    h.pickPoints = [this](const QString& what, std::function<void(const std::vector<ON_3dPoint>&, bool)> done) {
        startPointPick(what, std::move(done));  // card 44G: clicks in the views, Enter hands them back
    };
    h.keep = [this](const dn::AnalysisSetup& s) { keepAnalysisSettings(s); };
    h.openInNodeEditor = [this](const dn::AnalysisSetup& s) { openAnalysisInNodeEditor(s); };
    h.say = [this](const QString& t) { say(t); };
    QStringList layers;
    for (int i = 0; i < int(m_doc.layers().size()); ++i) layers << QString::fromStdString(dn::nodes::model::layerPath(m_doc, i));
    auto* w = new AnalysisWindow(this, layers, analysisSetupFor({}, {}, nullptr), m_doc.selected(), std::move(h));
    m_analysisRunWindow = w;
    w->show();
    say(qtr("Analysis: pick the buildings, tick what to analyse, then Run."));
}

// ---------------------------------------------------------------- MCP: diagram op=analysis

QJsonObject MainWindow::mcpAnalysisRequest(const QJsonObject& req)
{
    auto fail = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };
    std::vector<dn::ObjectId> ids;
    for (const auto& v : req.value(QStringLiteral("ids")).toArray()) ids.push_back(dn::ObjectId(v.toDouble()));
    if (ids.empty()) ids = m_doc.selected();
    if (ids.empty()) return fail(QStringLiteral("analysis: give ids=[...] of the buildings (get_scene lists them), or select them."));
    std::vector<dn::ObjectId> context;
    if (req.contains(QStringLiteral("context_ids"))) {
        for (const auto& v : req.value(QStringLiteral("context_ids")).toArray()) context.push_back(dn::ObjectId(v.toDouble()));
    } else if (req.contains(QStringLiteral("context_layer"))) {
        const QString name = req.value(QStringLiteral("context_layer")).toString();
        int layer = -1;
        for (int i = 0; i < int(m_doc.layers().size()); ++i)
            if (QString::fromStdString(dn::nodes::model::layerPath(m_doc, i)).compare(name, Qt::CaseInsensitive) == 0 ||
                QString::fromStdString(m_doc.layers()[size_t(i)].name).compare(name, Qt::CaseInsensitive) == 0)
                layer = i;
        if (layer < 0) return fail(QStringLiteral("analysis: no layer %1.").arg(name));
        context = analysisContextFor(2 + layer, ids);
    } else {
        context = analysisContextFor(1, ids);  // every other mass shown
    }
    // Card 46B: the ground (auto, none or an id).
    QString ground = QStringLiteral("auto");
    if (req.contains(QStringLiteral("terrain"))) {
        const QJsonValue t = req.value(QStringLiteral("terrain"));
        if (t.isDouble()) {
            const dn::Object* o = m_doc.find(dn::ObjectId(t.toDouble()));
            if (!o || !o->geometry || !(ON_Mesh::Cast(o->geometry.get()) || ON_Brep::Cast(o->geometry.get()) || ON_Surface::Cast(o->geometry.get()) ||
                                        ON_Extrusion::Cast(o->geometry.get())))
                return fail(QStringLiteral("analysis: terrain %1 is not a mesh or surface in the model (terrain=auto finds the ground, none is flat).").arg(t.toDouble()));
            ground = QString::number(t.toDouble(), 'f', 0);
        } else if (t.isBool()) {
            ground = t.toBool() ? QStringLiteral("auto") : QStringLiteral("none");
        } else {
            ground = t.toString().toLower();
            if (ground == u"flat" || ground == u"false" || ground.isEmpty()) ground = QStringLiteral("none");
            if (ground != u"auto" && ground != u"none") return fail(QStringLiteral("analysis: terrain is auto, none or an object id."));
        }
    }
    std::vector<dn::DiagramObject> masses;
    dn::AnalysisSetup s = analysisSetupFor(ids, context, &masses, ground);
    if (s.buildings.empty()) return fail(QStringLiteral("analysis: none of ids is a mass (a polysurface, extrusion, mesh or SubD)."));
    if (req.contains(QStringLiteral("analyses"))) {
        s.sun = s.field = s.wind = s.sight = false;
        s.sunlightCode = s.facadeRadiation = s.annualWind = false;
        bool hours = false, radiation = false;
        for (const auto& v : req.value(QStringLiteral("analyses")).toArray()) {
            const QString a = v.toString().toLower();
            if (a == u"sun") s.sun = true;
            else if (a == u"hours") s.field = true, hours = true, s.radiation = radiation;
            else if (a == u"radiation") s.field = true, radiation = true, s.radiation = !hours;
            else if (a == u"wind") s.wind = true;
            else if (a == u"sight") s.sight = true;
            else if (a == u"sunlight_code") s.sunlightCode = true;
            else if (a == u"facade_radiation") s.facadeRadiation = true;
            else if (a == u"annual_wind") s.annualWind = true;
            else return fail(QStringLiteral("analysis: analyses are sun, hours, radiation, wind, sight, sunlight_code, facade_radiation, annual_wind."));
        }
        s.fieldBoth = hours && radiation;  // card 42D: both asked for, both drawn (a sheet each, in the order given)
    }
    // Card 42D: view=plan / axon for the sun, sun hours / radiation, wind and sight sheets (left out: each kind's own).
    if (req.contains(QStringLiteral("view"))) {
        const QString v = req.value(QStringLiteral("view")).toString().toLower();
        if (v != u"plan" && v != u"axon") return fail(QStringLiteral("analysis: view is plan or axon (left out: sun and field axonometric, wind and sight plan); section and viewport are for op=draw."));
        s.view = v.toStdString();
    }
    // Card 42D: what op=analysis does not use is said, not passed over in silence.
    QStringList ignored;
    {
        static const QStringList known{
            "cmd", "op", "ids", "context_ids", "context_layer", "analyses", "sunlight_day", "sunlight_hours", "sunlight_start", "sunlight_end", "sill",
            "floor_height", "spacing", "patch_size", "wind_directions", "wind_frequencies", "wind_seed", "titles_by_kind", "captions_by_kind",
            "latitude", "longitude", "time_zone", "month", "day", "hour", "wind_direction", "wind_speed", "quality", "north", "eyes", "targets",
            "epw", "open_nodes", "time_limit", "heat_map", "view", "export", "image", "image_scale", "svg", "source", "terrain",
            "bridge_tools", "client", "via"};  // the last three: what the MCP bridge adds
        for (auto it = req.begin(); it != req.end(); ++it)
            if (!known.contains(it.key())) ignored << it.key();
    }
    // Card 42A: the code sunlight's day and numbers, the year's wind, the sheets' words.
    if (req.contains(QStringLiteral("sunlight_day"))) {
        const QString d = req.value(QStringLiteral("sunlight_day")).toString().toLower();
        if (d != u"dahan" && d != u"dongzhi" && d != u"custom") return fail(QStringLiteral("analysis: sunlight_day is dahan (大寒日, 8-16), dongzhi (冬至日, 9-15) or custom (month, day, sunlight_start, sunlight_end)."));
        s.sunlightDay = d.toStdString();
    }
    {
        auto opt = [&](const char* key, double& v, double lo, double hi) {
            const QJsonValue j = req.value(QLatin1String(key));
            if (j.isUndefined()) return true;
            if (!j.isDouble() || !(j.toDouble() >= lo && j.toDouble() <= hi)) return false;
            v = j.toDouble();
            return true;
        };
        double dirs = s.windDirections, seed = s.windSeed;
        if (!opt("sunlight_hours", s.sunlightHours, 0, 12) || !opt("sunlight_start", s.sunlightStart, 0, 24) || !opt("sunlight_end", s.sunlightEnd, 0, 24) ||
            !opt("sill", s.sill, 0, 3) || !opt("floor_height", s.floorHeight, 2, 10) || !opt("spacing", s.sampleSpacing, 0.5, 30) ||
            !opt("wind_directions", dirs, 8, 16) || !opt("wind_seed", seed, 0, 2147483647) || !opt("patch_size", s.patchSize, 0, 50))
            return fail(QStringLiteral("analysis: a number is out of range (sunlight_hours 0-12, sunlight_start / sunlight_end 0-24, sill 0-3 m, "
                                       "floor_height 2-10 m, spacing 0.5-30 m, wind_directions 8 or 16, wind_seed 0 or more, patch_size 0-50 m)."));
        s.windDirections = dirs >= 12 ? 16 : 8;
        s.windSeed = int(seed);
        if (req.contains(QStringLiteral("wind_frequencies"))) {
            s.windFrequencies.clear();
            for (const auto& v : req.value(QStringLiteral("wind_frequencies")).toArray()) s.windFrequencies.push_back(v.toDouble());
            if (!s.windFrequencies.empty() && int(s.windFrequencies.size()) != s.windDirections)
                return fail(QStringLiteral("analysis: wind_frequencies needs one number a direction (%1, from north clockwise).").arg(s.windDirections));
        }
        const QJsonObject titles = req.value(QStringLiteral("titles_by_kind")).toObject(), captions = req.value(QStringLiteral("captions_by_kind")).toObject();
        for (auto it = titles.begin(); it != titles.end(); ++it) s.titles[it.key().toStdString()] = it.value().toString().toStdString();
        for (auto it = captions.begin(); it != captions.end(); ++it) s.captions[it.key().toStdString()] = it.value().toString().toStdString();
    }
    auto num = [&](const char* key, double& v, double lo, double hi) {
        const QJsonValue j = req.value(QLatin1String(key));
        if (j.isUndefined()) return true;
        if (!j.isDouble() || !(j.toDouble() >= lo && j.toDouble() <= hi)) return false;
        v = j.toDouble();
        return true;
    };
    double month = s.month, day = s.day, quality = s.quality;
    if (!num("latitude", s.latitude, -89.9, 89.9) || !num("longitude", s.longitude, -180, 180) || !num("time_zone", s.timeZone, -12, 14) ||
        !num("month", month, 1, 12) || !num("day", day, 1, 31) || !num("hour", s.hour, 0, 24) || !num("wind_direction", s.windDirection, 0, 360) ||
        !num("wind_speed", s.windSpeed, 0.5, 40) || !num("quality", quality, 1, 3) || !num("north", s.north, -360, 360))
        return fail(QStringLiteral("analysis: a number is out of range (latitude ±90, longitude ±180, time_zone -12..14, month 1-12, day 1-31, "
                                   "hour 0-24, wind_direction 0-360, wind_speed 0.5-40 m/s, quality 1-3)."));
    s.month = int(month), s.day = int(day), s.quality = int(quality);
    if (req.contains(QStringLiteral("heat_map"))) s.heatMap = req.value(QStringLiteral("heat_map")).toBool();
    if (req.contains(QStringLiteral("epw"))) s.epw = req.value(QStringLiteral("epw")).toString().toStdString();
    auto points = [&](const char* key, std::vector<ON_3dPoint>& out) {
        for (const auto& v : req.value(QLatin1String(key)).toArray()) {
            const QJsonArray a = v.toArray();
            if (a.size() >= 2) out.push_back(ON_3dPoint(a.at(0).toDouble(), a.at(1).toDouble(), a.size() > 2 ? a.at(2).toDouble() : 0));
        }
    };
    points("eyes", s.eyes), points("targets", s.targets);
    QString why;
    dn::DiagramCheck check;
    double secs = 0;
    std::shared_ptr<dn::AnalysisExtras> extras;
    const dn::DiagramSheet sheet =
        analysisRunNow(s, masses, std::clamp(req.value(QStringLiteral("time_limit")).toDouble(180), 5.0, 600.0), &why, &check, &secs, &extras);
    if (sheet.tiles.empty()) return fail(why);
    QJsonObject out{{"ok", true}, {"width", sheet.width}, {"height", sheet.height}, {"seconds", secs}};
    // Card 42A: the sunlight table (building, floor, worst point's hours, points, failing ones, pass).
    if (extras && extras->sunlightDone) {
        const dn::SunlightResult& r = extras->sunlight;
        QJsonArray rows;
        int failing = 0;
        for (const auto& row : r.rows) {
            rows.append(QJsonObject{{"building", QString::fromStdString(row.building < int(r.names.size()) ? r.names[size_t(row.building)] : std::to_string(row.building + 1))},
                                    {"floor", row.floor}, {"min_hours", std::round(row.minHours * 100) / 100}, {"points", row.samples},
                                    {"failing_points", row.failing}, {"pass", row.pass}});
            failing += !row.pass;
        }
        out["sunlight"] = QJsonObject{{"standard", QString::fromStdString(r.params.label)}, {"rows", rows}, {"floors_failing", failing},
                                      {"seconds", r.seconds},
                                      // card 46B: facades with no window points (against another building, blank walls)
                                      {"skipped", QJsonObject{{"party_walls", r.partyFacades}, {"blank_walls", r.blankFacades}, {"points_touching", r.partyPoints}}}};
    }
    if (extras && s.annualWind) out["wind_climate"] = QString::fromStdString(extras->climate.source);
    QJsonArray probs;
    for (const auto& p : check.problems) probs.append(QString::fromStdString(p));
    out["checks"] = QJsonObject{{"ok", check.ok()}, {"problems", probs}};
    if (s.heatMap) out["checks"] = QJsonObject{{"ok", true}, {"skipped", true}, {"problems", QJsonArray{}}};  // card 42D: heat maps are not the grammar
    QJsonArray tiles;
    for (const auto& t : sheet.tiles)
        tiles.append(QJsonObject{{"number", QString::fromStdString(t.number)}, {"title", QString::fromStdString(t.title)},
                                 {"caption", QString::fromStdString(t.caption)}, {"items", int(t.items.size())}});
    out["tiles"] = tiles;
    out["style"] = QString::fromStdString(sheet.style ? sheet.style->id : dn::diagramStyle().id);
    QJsonArray notes;
    if (!why.isEmpty()) notes.append(why);
    // Card 42D: the wind only when wind was worked out; what was not used said.
    QString said = QStringLiteral("buildings %1, surroundings %2; %3, %4, %5/%6 %7 h")
                       .arg(s.buildings.size())
                       .arg(s.context.size())
                       .arg(s.latitude)
                       .arg(s.longitude)
                       .arg(s.month)
                       .arg(s.day)
                       .arg(s.hour);
    if (s.wind || s.annualWind) said += QStringLiteral("; wind from %1° at %2 m/s").arg(s.windDirection).arg(s.windSpeed);
    if (!s.view.empty()) said += QStringLiteral("; view %1").arg(QString::fromStdString(s.view));
    // Card 46B: which ground.
    if (s.terrain) {
        dn::ObjectId tid = 0;
        for (const auto& o : m_doc.objects())
            if (o.geometry == s.terrain) tid = o.id;
        said += QStringLiteral("; on the terrain %1%2").arg(tid).arg(ground == u"auto" ? QStringLiteral(" (auto)") : QString());
    } else {
        said += QStringLiteral("; flat ground");
    }
    said += QStringLiteral("; scale bars in m (the model in %1)").arg(QString::fromStdString(dn::unitsName(m_doc.units())).toLower());
    notes.append(said);
    if (!ignored.isEmpty()) notes.append(QStringLiteral("not used by op=analysis (left out): %1").arg(ignored.join(QStringLiteral(", "))));
    for (const auto& n : sheet.notes) notes.append(QString::fromStdString(n));  // card 44G: a sheet drawn in plan after all, ...
    out["notes"] = notes;
    const QString path = req.value(QStringLiteral("export")).toString().trimmed();
    if (!path.isEmpty()) {
        const QString ext = QFileInfo(path).suffix().toLower();
        if (!QFileInfo(path).isAbsolute()) return fail(QStringLiteral("export: give the file's whole path (/folder/analysis.svg)."));
        if (ext != u"svg" && ext != u"pdf" && ext != u"png") return fail(QStringLiteral("export: the path ends in .svg, .pdf or .png."));
        if (!writeDiagramFile(sheet, path, &why)) return fail(QStringLiteral("export: %1 was not written: %2").arg(path, why));
        out["exported"] = path;
    }
    if (req.value(QStringLiteral("svg")).toBool()) out["svg"] = QString::fromStdString(dn::diagramSvg(sheet));
    if (req.value(QStringLiteral("image")).toBool(true)) {
        const QImage img = diagramImage(sheet, std::clamp(req.value(QStringLiteral("image_scale")).toDouble(1), 0.25, 2.0));
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        out["png"] = QString::fromLatin1(png.toBase64());
    }
    if (req.value(QStringLiteral("open_nodes")).toBool()) openAnalysisInNodeEditor(s);
    say(QStringLiteral("[AI] ") + qtr("Analysis: %1 sheets in %2 s.", int(sheet.tiles.size()), QString::number(secs, 'f', 1)));
    return out;
}
