// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 21, nodes card (docs/commands/nodes.md): the window's side of the node editor. NodeEditor opens it; the graph
// is kept in the document (and so in the 3dm); its results are drawn in the viewports as a layer of their own; Bake
// adds them to the model; the control channel's `nodes` request works the graph for scripts and tests.

#include "core/PausedDomains.h"  // card PAUSEAI
#include "MainWindow.h"
#include "Language.h"

#include <QApplication>
#include <QClipboard>
#include <QColor>
#include <QCoreApplication>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QTimer>

#include "NodeCanvas.h"
#include "NodeImageExport.h"  // card NODEIMG
#include "NodeAttributeTable.h"  // card 43A
#include "NodeEditor.h"
#include "NodeExtras.h"  // batch 22: NodePlayer, NodeEditorHelp, NodePluginList, script node
#include "NodePhysicsUi.h"  // batch 23 card B: Live Solver
#include "NodeHandlesUi.h"  // card 44D: node handles in the viewports
#include "NodeSubnetUi.h"  // batch 23: subnets, saved subnet nodes
#include "NodeInputsUi.h"  // batch 24 card N: special inputs, the solver
#include "NodeWatch.h"     // card 40K: watched values, a whole output read
#include "McpNodesExplain.h"  // card 40E: the node examples
#include <QMenu>
#include <QToolButton>
#include "PlaceholderIcon.h"
#include "TextOutlines.h"  // batch 24 card L
#include "ViewportWidget.h"
#include "core/DesignOptions.h"  // card 51C
#include "core/Meshing.h"
#include "core/Picking.h"  // card 77I: a previewed mesh's creases
#include "core/nodes/DisplayTags.h"
#include "core/nodes/Bake.h"
#include "core/nodes/CommandNodes.h"
#include "core/nodes/KindsMathsSets.h"  // batch 24 card L: Text Curves' outlines
#include "core/nodes/ModelContent.h"  // batch 24 card N
#include "core/nodes/ModelRefs.h"     // card 37A
#include "core/nodes/GraphBuild.h"    // card 37A: findNamedNode
#include "core/nodes/NodeAi.h"  // card NODEAI: ports in any case, link types, near names
#include "core/nodes/WireDots.h"      // card 44F
#include "core/nodes/PanelShapes.h"  // batch 23 card C: points coloured by cluster
#include "core/nodes/Scatter.h"      // card 44A: block instances in the preview
#include "core/nodes/ScriptNode.h"
#include "core/nodes/NodeRefs.h"  // card 38C: nodes by name, script ports checked
#include "core/nodes/SpecialInputs.h"  // card N-C: Graph Mapper over MCP
#include "core/nodes/LoopBlocks.h"
#include "core/nodes/Subnet.h"

#include <QElapsedTimer>
#include <QLineEdit>
#include <QThread>
#include <QMouseEvent>

using namespace dn::nodes;


// MainWindowMcp.cpp: the command structure built into the app.
const dn::CommandSchema* builtCommandSchema(const std::string& name);
namespace {

QJsonObject nodesFail(const QString& why) { return {{"ok", false}, {"error", why}}; }
QJsonObject nodesDone(QJsonObject o = {})
{
    o["ok"] = true;
    return o;
}

// The command nodes, made once for the program from the registry it runs with.
void registerCommandNodesOnce(const Registry& reg)
{
    static bool done = false;
    if (done) return;
    done = true;
    std::vector<RegistryEntry> entries;
    for (const Command& c : reg.commands()) {
        const char* status = c.status == CommandStatus::Done ? "done" : c.status == CommandStatus::Skip ? "skip" : "planned";
        entries.push_back({c.id.toStdString(), c.name.toStdString(), status});
    }
    std::sort(entries.begin(), entries.end(), [](const RegistryEntry& a, const RegistryEntry& b) { return a.id < b.id; });
    registerCommandNodes(entries);
}

// N-B: the settings nodes keep (Node::props): whole keys, and families ending in '.' ("script." takes script.code ...).
constexpr const char* kNodePropKeys[] = {"name", "title", "runs", "type", "watch", "bake", "script.", "player.", "subnet.", "valuelist.", "number.", "slider.",
                                         "gradient.", "timeline.", "md.", "graph.", "genes.", "evolve.", "colour.", "asset.", "dam.",
                                         "ref.", "wire.", "handles.", "display."};  // card 44F: display.template  // card 37A: Pick from Model by name / layer / type; 41A: wire.<input>: Pick from Model by name / layer / type
bool knownNodeProp(const Node& n, const std::string& key)
{
    if (n.props.count(key)) return true;
    for (const char* k : kNodePropKeys) {
        const std::string s = k;
        if (s.back() == '.' ? key.size() > s.size() && key.compare(0, s.size(), s) == 0 : key == s) return true;
    }
    return false;
}

}  // namespace

// Card N-C: the curve a graph mapper uses (its type, parameters, handle points and domain), as the editor's `nodes`
// request and MCP's node rows (card N-G1, MainWindowMcpNodes.cpp) show it.
QJsonObject graphMapperJson(const dn::nodes::Node& n)
{
    namespace sp = dn::nodes::special;
    const std::string type = n.prop("graph.type", "bezier");
    const std::vector<double> params = sp::readParams(type, n.prop("graph.params"));
    QJsonArray types, ps, names;
    for (const std::string& t : sp::graphTypes()) types.append(QString::fromStdString(t));
    for (double p : params) ps.append(p);
    for (const std::string& nm : sp::graphParamNames(type)) names.append(QString::fromStdString(nm));
    QStringList pts;
    for (const auto& [x, y] : sp::graphHandles(type, params)) pts << QStringLiteral("%1,%2").arg(x, 0, 'g', 6).arg(y, 0, 'g', 6);
    return QJsonObject{{"type", QString::fromStdString(type)}, {"types", types}, {"params", ps}, {"param_names", names},
                       {"points", pts.join(u';')}, {"domain", QString::fromStdString(n.prop("graph.domain", "0,1,0,1"))},
                       {"set", QStringLiteral("op=prop key=graph.type|graph.params|graph.points|graph.domain")}};
}

namespace {

// Card 46C (45G: the node previews, orange when selected, drew over what was baked from them): after a bake the baked
// nodes' previews are turned off (one undo step in the node editor). What it says, or empty when none was on.
QString previewsOffAfterBake(NodeEditorWindow* ed, const std::vector<NodeId>& baked)
{
    if (!ed || !ed->canvas()) return {};
    std::vector<NodeId> on;
    for (NodeId id : baked)
        if (const Node* n = ed->graph().node(id); n && n->preview) on.push_back(id);
    if (on.empty()) return {};
    ed->canvas()->setPreview(on, false);
    QStringList l;
    for (NodeId x : on) l << QString::number(qulonglong(x));
    return QStringLiteral("the preview of node%1 %2 turned off, so it does not draw over the baked objects (nodes op=preview ids=[%2] on=true shows it again)")
        .arg(on.size() == 1 ? QString() : QStringLiteral("s"), l.join(u','));
}

// A value typed in a request: the port's type decides how it reads; ';' separates several.
std::optional<Data> parseValues(const QString& text, Type type, bool wholeText = false)
{
    Data d;
    if (wholeText) return Data{Value::text(text.toStdString())};  // card 46D: Element Code's Code, as typed (';' may be in a comment)
    for (const std::string& typed : type == Type::Text ? splitTextValues(text.toStdString()) : splitValues(text.toStdString())) {  // N-B: ';' inside {} or [] does not split; 77H: " " stays
        const auto v = type == Type::Any ? std::optional<Value>(readInput(typed)) : convert(Value::text(typed), type);
        if (!v) return std::nullopt;
        d.push_back(*v);
    }
    return d;
}

}  // namespace

void MainWindow::installNodesHooks()
{
    registerCommandNodesOnce(m_reg);
    // Batch 22 (docs/commands/nodes.md, 第二步): the script node's python3 (the Script Editor's), the node packs in the
    // user nodes folder, NodePlayer's Browse, and the help links of the node help window.
    setPythonExecutable(pythonExecutable().toStdString());
    reloadNodePacks();
    m_runner.setFileOpenAsker([this](const std::string& title, const std::string& ext) -> std::optional<std::string> {
        // Card 58A (batch46 L75): every file was offered as "Node graphs" (ReadMusic's scores, ImportOSM's maps too):
        // that name only for node files, the others by their extensions alone.
        const QString filter = dn::CommandContext::fileIsNodeGraph(ext) ? qtr("Node graphs (*%1)", QString::fromStdString(ext))
                                                                        : QString::fromStdString(dn::CommandContext::fileOpenPattern(ext));
        const QString f = QFileDialog::getOpenFileName(this, QString::fromStdString(title), QString(), filter);
        if (f.isEmpty()) return std::nullopt;
        return f.toStdString();
    });
    installNodeInputsHooks();  // batch 24 card N
    setNodeCommandRunner([this](const QString& text) {
        if (!runNodesCommand(text)) runViewsWindowsCommand(text);
        raise();
        activateWindow();
    });    // Batch 24 card L: Text Curves draws its letters with the fonts the TextObject command uses (it runs on this thread).
    setTextCurveMaker([](const std::string& text, const std::string& font, double height) {
        TextSettings t;
        t.text = QString::fromStdString(text);
        t.family = QString::fromStdString(font);
        t.height = height;
        // Card N-C (docs/commands/node_editor_gh.md): no font named (or one this computer lacks that gives nothing): the
        // system's own font, so Text Curves always draws something.
        if (t.family.trimmed().isEmpty()) t.family = QFontDatabase::systemFont(QFontDatabase::GeneralFont).family();
        auto out = textOutlines(t);
        if (out.empty() && !t.text.trimmed().isEmpty()) {
            t.family = QStringLiteral("Helvetica");  // i18n: not shown
            out = textOutlines(t);
        }
        return out;
    });
}

// Batch 24 card N (docs/commands/model_inputs_nodes.md): what the model-access and input nodes need from the window:
// pictures read by Qt, the installed fonts, the viewports' names, Zoom Extents and Model Viewport.
void MainWindow::installNodeInputsHooks()
{
    auto& h = dn::nodes::model::modelHooks();
    h.readImage = [](const std::string& path, int& w, int& hgt, std::vector<unsigned>& argb) {
        QImage img(QString::fromStdString(path));
        if (img.isNull()) return false;
        img = img.convertToFormat(QImage::Format_ARGB32);
        w = img.width();
        hgt = img.height();
        argb.resize(size_t(w) * size_t(hgt));
        for (int y = 0; y < hgt; ++y) std::memcpy(&argb[size_t(y) * size_t(w)], img.constScanLine(y), size_t(w) * 4);
        return true;
    };
    h.fonts = [] {
        std::vector<std::string> out;
        for (const QString& f : QFontDatabase::families()) out.push_back(f.toStdString());
        return out;
    };
    h.viewports = [this] {
        std::vector<std::string> out;
        for (ViewportWidget* v : m_viewports) out.push_back(v->title().toStdString());
        return out;
    };
    auto find = [this](const std::string& name) -> ViewportWidget* {
        if (name.empty()) return activeViewport();
        for (ViewportWidget* v : m_viewports)
            if (v->title().compare(QString::fromStdString(name), Qt::CaseInsensitive) == 0) return v;
        return nullptr;
    };
    h.zoom = [this, find](const std::string& name, const ON_BoundingBox& given, double border) {
        ViewportWidget* v = find(name);
        if (!v) return false;
        ON_BoundingBox box = given;
        if (!box.IsValid())
            for (const dn::Object& o : m_doc.objects())
                if (o.geometry && m_doc.isVisible(o)) o.geometry->GetBoundingBox(box, true);
        if (!box.IsValid()) return true;
        const ON_3dVector grow = box.Diagonal() * (border / 2);
        box.m_min -= grow;
        box.m_max += grow;
        v->zoomTo(box);
        return true;
    };
    h.setView = [find](const std::string& name, const ON_3dPoint& eye, const ON_3dPoint& target, bool perspective, double lens) {
        ViewportWidget* v = find(name);
        if (!v) return false;
        ON_3dVector dir = target - eye;
        const double dist = dir.Length();
        if (!dir.Unitize()) return false;
        // The viewport keeps its camera as yaw and pitch about the target: the pair whose camera looks along `dir`.
        ViewportWidget::ViewState st = v->viewState();
        st.target = target;
        st.distance = dist;
        if (perspective) st.lens = lens;
        const double yaw0 = std::atan2(dir.y, dir.x) * 180 / ON_PI, pitch0 = std::asin(std::clamp(dir.z, -1.0, 1.0)) * 180 / ON_PI;
        double bestDot = -2;
        ViewportWidget::ViewState best = st;
        for (double sy : {1.0, -1.0})
            for (double off : {0.0, 90.0, -90.0, 180.0})
                for (double sp : {1.0, -1.0}) {
                    ViewportWidget::ViewState t = st;
                    t.yaw = sy * yaw0 + off;
                    t.pitch = sp * pitch0;
                    v->setViewState(t);
                    ON_3dPoint e;
                    ON_3dVector f, up;
                    double focal = 0;
                    v->cameraFrame(e, f, up, focal);
                    if (f * dir > bestDot) bestDot = f * dir, best = t;
                }
        v->setViewState(best);
        return true;
    };
    setNodeInputsModel([this]() -> const dn::Document* { return &m_doc; });
    setNodeCommandSchemas(builtCommandSchema);  // the user, 2026-12-07: Options and Steps explained
}

NodeEditorWindow* MainWindow::nodeEditor(bool create)
{
    if (m_nodeEditor || !create) return m_nodeEditor;
    registerCommandNodesOnce(m_reg);
    NodeEditorWindow::Hooks h;
    h.model = [this]() -> const dn::Document& { return m_doc; };
    h.modelSelection = [this] { return m_doc.selected(); };
    h.selectInModel = [this](const std::vector<dn::ObjectId>& ids) { m_doc.setSelection(ids); };  // card 37A: Select in Model
    h.graphChanged = [this](const std::string& json) {
        if (json == m_doc.nodeGraph()) return;
        m_doc.setNodeGraph(json);
        if (!m_loading) m_doc.noteOutsideChanges();  // card 77K: a node graph edit (or its own undo) is a revision
        if (!m_loading) setWindowModified(true);
    };
    // Card NODEDRAG: a value being dragged: the text comes later (or when the document's text is read, as by Save).
    h.graphTextPending = [this](std::function<void()> flush) {
        if (flush && !m_loading) setWindowModified(true);
        m_doc.setNodeGraphPending(std::move(flush));
    };
    h.previewChanged = [this] {
        nodesPreviewChanged();
        if (m_nodeHandles) m_nodeHandles->refresh();  // card 44D
    };
    // Card NODEOPT (docs/commands/node_benchmark.md, 2026-12-23): what nodesPreviewChanged() asks of a result that can
    // take long, asked on the computing thread as soon as the node is done: a polysurface's or mesh's display mesh (the
    // one the preview draws: coarse, or the usual one for a result with a colour of its own) and a large mesh's edges.
    // Both are kept by the geometry under their own locks (core/Meshing.cpp, core/Picking.cpp), so the window's thread
    // finds them made. SubDs and whatever else the preview draws are left to the window's thread as before.
    h.warmPreview = [](const std::vector<std::shared_ptr<const ON_Geometry>>& results) {
        static const dn::DisplayPrecision coarse{dn::MeshPrecision::Coarse};
        for (const auto& geo : results) {
            if (!geo) continue;
            const ON_Mesh* mesh = ON_Mesh::Cast(geo.get());
            if (!mesh && !ON_Brep::Cast(geo.get())) continue;
            ON_Color own;
            const bool tagged = dn::nodes::display::colourOf(*geo, own);
            // A mesh with a colour at each vertex is drawn from its own vertices (displayPreview): no display mesh.
            const bool vertexColours = mesh && !tagged && mesh->m_C.Count() == mesh->m_V.Count() && mesh->m_V.Count() > 0;
            if (!vertexColours) tagged ? dn::cachedMesh(geo) : dn::cachedMesh(geo, &coarse);
            if (mesh && mesh->FaceCount() > 4000) dn::cachedEdges(geo);  // meshCreases: a smaller mesh's are not kept
        }
    };
    h.say = [this](const QString& s) { say(s); };
    h.edited = [this](const QString& step) { actionsNodeEdit(step); };  // card 71D
    h.saveAsTool = [this] { makeNodeToolDialog(); };                    // card 71F (MainWindowNodeTools.cpp)
    h.openUi = [this] { runNodeUiCommand(QStringLiteral("NodeUI")); };  // card 72A (MainWindowNodeUi.cpp)
    h.bake = [this](const std::vector<NodeId>& nodes) {
        if (m_runner.active()) {
            say(qtr("Bake waits until %1 is finished.", QString::fromStdString(m_runner.runningName())));
            return 0;
        }
        const int n = int(bake(m_nodeEditor->graph(), nodes, m_doc).size());
        if (n > 0) previewsOffAfterBake(m_nodeEditor, dn::nodes::bakeNodes(m_nodeEditor->graph(), nodes));  // card 46C
        return n;
    };
    h.bakeTo = [this](const std::vector<NodeId>& nodes, const std::string& layer, std::optional<ON_Color> colour) {  // card 38B
        if (m_runner.active()) {
            say(qtr("Bake waits until %1 is finished.", QString::fromStdString(m_runner.runningName())));
            return 0;
        }
        dn::nodes::BakePlace place;
        place.layer = layer;
        place.colour = colour;
        const int n = int(dn::nodes::bakeLinked(m_nodeEditor->graph(), nodes, m_doc, {}, false, place).ids.size());
        if (n > 0) previewsOffAfterBake(m_nodeEditor, dn::nodes::bakeNodes(m_nodeEditor->graph(), nodes));  // card 46C
        return n;
    };
    h.saveOptions = [this](const std::string& group, const std::vector<NodeEditorWindow::Hooks::OptionBake>& options) {  // card 51C
        if (m_runner.active()) {
            say(qtr("Saving design options waits until %1 is finished.", QString::fromStdString(m_runner.runningName())));
            return 0;
        }
        int made = 0;
        optionsEdit("Wedge to Design Options", [&](dn::Document& d) {
            for (const auto& o : options)
                if (!dn::options::bake(d, group, o.name, o.geometry, o.note).empty()) ++made;
        });
        say(qtr("Design options: %1 Wedge variants saved as options of %2 (the Design Options panel compares them).", made, QString::fromStdString(group)));
        return made;
    };
    h.commandLabel = [this](const std::string& id) { return m_reg.commandLabel(QString::fromStdString(id)); };
    h.commandMenuPath = [this](const std::string& id) { return m_reg.commandMenuPath(QString::fromStdString(id)); };
    h.commandIcon = [this](const std::string& id) {
        const QString qid = QString::fromStdString(id);
        const Command* c = m_reg.command(qid);
        return PlaceholderIcon::forCommand(m_reg.iconId(qid), c ? c->name : qid, true);
    };
    m_nodeEditor = new NodeEditorWindow(std::move(h), this);
    installPhysicsGrab(m_nodeEditor);  // batch 23 card B: drag a playing Live Solver's particles in the viewports
    installNodeHandles();              // card 44D: handles for the selected nodes' inputs in the viewports
    installNodePointPick();            // card NPICK: Pick Points nodes' pick mode in the viewports
    installExploreHooks();             // card 72C: a solution saved as an asset
    m_nodeEditor->loadDocumentGraph(m_doc.nodeGraph());
    actionsNodeLook(false, QString());  // card 77J: what is there now is not recorded as added by the first edit
    // Card 40E: the editor's Templates menu ends with the node examples (the menu is the editor's; the item is added here).
    if (auto* tb = m_nodeEditor->findChild<QToolButton*>(QStringLiteral("nodeTemplates")); tb && tb->menu()) {
        tb->menu()->addSeparator();
        QAction* a = tb->menu()->addAction(qtr("Node Examples..."), this, [this] { runNodesCommand(QStringLiteral("NodeExamples")); });
        a->setObjectName(QStringLiteral("nodeExamplesAction"));
    }
    return m_nodeEditor;
}

bool MainWindow::runNodesCommand(const QString& text)
{
    const QString name = text.section(u' ', 0, 0).trimmed();
    // Batch 22: our own help for the node editor, shown by CommandHelp's viewer (docs/commands/nodes.md).
    if (name.compare(QStringLiteral("NodeEditorHelp"), Qt::CaseInsensitive) == 0) {
        runViewsWindowsCommand(QStringLiteral("CommandHelp NodeEditor"));
        say(qtr("NodeEditorHelp: the node editor's card is in the Help panel. In the editor, F1 or right-click > Help on a node shows that node's help."));
        return true;
    }
    if (name.compare(QStringLiteral("NodePluginList"), Qt::CaseInsensitive) == 0) {
        showNodePluginList(m_nodeEditor ? static_cast<QWidget*>(m_nodeEditor) : this, m_nodeEditor);
        say(qtr("NodePluginList: %1", nodeSourcesSummary().first()));
        return true;
    }
    // Card 40E: the node example library; Open puts the example in the editor (in place of the graph, one undo step).
    if (name.compare(QStringLiteral("NodeExamples"), Qt::CaseInsensitive) == 0) {
        NodeEditorWindow* ed = nodeEditor(true);
        ed->show();
        ed->raise();
        showNodeExamples(ed, [this](const NodeExample& e) {
            NodeEditorWindow* w = nodeEditor(true);
            QString error;
            if (!w->loadFrom(e.file, &error)) say(qtr("NodeExamples: %1 could not be opened: %2", e.title, error));
            else say(qtr("NodeExamples: %1 (%2). Its comment frames say what it shows.", e.title, e.category));
        });
        say(qtr("NodeExamples: %1 examples. Pick one and press Open.", int(nodeExamples().size())));
        return true;
    }
    if (name.compare(QStringLiteral("NodeEditor"), Qt::CaseInsensitive) != 0) return false;
    NodeEditorWindow* ed = nodeEditor(true);
    ed->show();
    ed->raise();
    ed->activateWindow();
    say(qtr("NodeEditor: %1 nodes. Double-click the canvas or type in the search box to add nodes.", int(ed->graph().nodes().size())));
    return true;
}

void MainWindow::nodesFileOpened()
{
    actionsFileOpened(m_path);  // card 71D: lines before it were in another model
    // The opened file's graph replaces the editor's, shown or not (an editor not made yet reads it when it opens).
    if (m_nodeEditor) m_nodeEditor->loadDocumentGraph(m_doc.nodeGraph());
    else if (!m_doc.nodeGraph().empty()) say(qtr("This model has a node graph: NodeEditor shows it."));
}

// Card 71D (MainWindowActions.cpp): NodeSet <node> <input> <value>, as nodes op=set (one undo step in the node editor).
bool MainWindow::runNodeSet(const QString& node, const QString& input, const QString& value, QString* why)
{
    NodeEditorWindow* ed = nodeEditor(true);
    Graph& g = ed->rootGraph();
    const NodeId n = resolveNodeRef(g, node.toStdString(), nullptr);
    const NodeKind* k = g.kindOf(n);
    const Port* p = k ? k->input(input.toStdString()) : nullptr;
    if (!p) {
        *why = QStringLiteral("no node %1 with an input %2 (nodes op=describe lists them).").arg(node, input);
        return false;
    }
    const auto values = parseValues(value, p->type, p->type == Type::Text && p->multiline && p->wholeList);
    if (!values) {
        *why = QStringLiteral("%1 takes %2, not \"%3\".").arg(input, QString::fromLatin1(typeName(p->type)), value);
        return false;
    }
    if (!ed->edit(qtr("Set Value"), [&] { g.setValue(n, input.toStdString(), *values); })) {
        *why = QStringLiteral("the node graph is busy computing.");
        return false;
    }
    return true;
}

// Card 77J (71D): the node editor's other edits as NodeSet lines, so a recorded NodeSet session runs again on a fresh
// graph: nodes added (with the id they had, when it is free), linked, unlinked, removed; one undo step each.
int MainWindow::runNodeSetEdit(const std::vector<std::string>& words, QString* why)
{
    if (words.empty()) return -1;
    const QString verb = QString::fromStdString(words[0]);
    auto is = [&](const char* w) { return verb.compare(QLatin1String(w), Qt::CaseInsensitive) == 0; };
    const size_t n = words.size();
    const bool add = is("Add") && (n == 3 || n == 4), link = (is("Link") || is("Unlink")) && n == 5, remove = is("Remove") && n == 2;
    if (!add && !link && !remove) return -1;
    NodeEditorWindow* ed = nodeEditor(true);
    Graph& g = ed->rootGraph();
    auto nodeOf = [&](const std::string& ref, NodeId& out) {
        std::string w;
        out = resolveNodeRef(g, ref, &w);
        if (!out) *why = QStringLiteral("no node %1 (%2).").arg(QString::fromStdString(ref), QString::fromStdString(w));
        return out != 0;
    };
    bool ok = false;
    if (add) {
        if (!findKind(words[1])) return *why = QStringLiteral("no node kind %1 (nodes_kinds lists them).").arg(QString::fromStdString(words[1])), 0;
        const QStringList xy = QString::fromStdString(words[2]).split(u',');
        if (xy.size() != 2) return *why = QStringLiteral("Add takes the kind and a place x,y: NodeSet Add slider 0,0 Id=4"), 0;
        Node node;
        node.kind = words[1];
        node.x = xy[0].toDouble();
        node.y = xy[1].toDouble();
        if (n == 4) {
            const QString idw = QString::fromStdString(words[3]);
            if (!idw.startsWith(QStringLiteral("Id="), Qt::CaseInsensitive)) return *why = QStringLiteral("Add's last word is Id=<id>."), 0;
            node.id = NodeId(idw.mid(3).toULongLong());
        }
        NodeId made = 0;
        ok = ed->edit(qtr("Add Node"), [&] { made = g.insert(node); });
        if (ok && n == 4 && made != node.id)
            say(qtr("NodeSet Add: node %1 was taken; the new %2 is node %3.", QString::number(node.id), QString::fromStdString(words[1]), QString::number(made)));
    } else if (link) {
        NodeId from = 0, to = 0;
        if (!nodeOf(words[1], from) || !nodeOf(words[3], to)) return 0;
        std::string w;
        if (is("Link")) {
            Graph trial = g;
            if (!trial.connect(from, words[2], to, words[4], &w)) return *why = QString::fromStdString(w), 0;
            ok = ed->edit(qtr("Connect"), [&] { g.connect(from, words[2], to, words[4]); });
        } else {
            const Link l{from, words[2], to, words[4]};
            if (std::find(g.links().begin(), g.links().end(), l) == g.links().end()) return *why = QStringLiteral("there is no such link."), 0;
            ok = ed->edit(qtr("Disconnect"), [&] { g.disconnect(l); });
        }
    } else {
        NodeId id = 0;
        if (!nodeOf(words[1], id)) return 0;
        ok = ed->edit(qtr("Delete Nodes"), [&] { g.remove(id); });
    }
    if (!ok) *why = QStringLiteral("the node graph is busy computing.");
    return ok ? 1 : 0;
}

void MainWindow::nodesDocChanged()
{
    if (m_nodeEditor) m_nodeEditor->modelChanged();
}

namespace {
// Card 44F: a node's results drawn as a reference (template display): grey, see-through, thin; no colours or tags of their own.
void templatePreview(const std::vector<std::shared_ptr<const ON_Geometry>>& results, bool picked, dn::Preview& pv)
{
    // The colour's transparency byte (0 opaque) says see-through: lines at about half, faces at about a third.
    const ON_Color grey = picked ? ON_Color(200, 150, 110, 110) : ON_Color(128, 138, 152, 110);
    const ON_Color faces = picked ? ON_Color(200, 150, 110, 150) : ON_Color(150, 160, 175, 150);
    dn::PreviewMarks lines;
    lines.color = grey;
    lines.width = picked ? 1.8f : 1.2f;
    std::vector<std::shared_ptr<const dn::DisplayMesh>> meshes;
    static const dn::DisplayPrecision coarse{dn::MeshPrecision::Coarse};
    for (const auto& geo : results) {
        if (!geo) continue;
        if (const auto* c = ON_Curve::Cast(geo.get())) {
            lines.curves.push_back(std::shared_ptr<const ON_Curve>(geo, c));
            continue;
        }
        if (const auto* p = ON_Point::Cast(geo.get())) {
            lines.dots.push_back(p->point);
            continue;
        }
        if (const auto* pc = ON_PointCloud::Cast(geo.get())) {
            for (int i = 0; i < pc->m_P.Count(); ++i) lines.dots.push_back(pc->m_P[i]);
            continue;
        }
        if (auto mesh = dn::cachedMesh(geo, &coarse)) meshes.push_back(std::move(mesh));
        std::shared_ptr<const ON_Brep> b(geo, ON_Brep::Cast(geo.get()));
        if (!b)
            if (const auto* sf = ON_Surface::Cast(geo.get())) b.reset(sf->BrepForm());
        if (b)
            for (int i = 0; i < b->m_E.Count(); ++i) lines.curves.push_back(std::shared_ptr<const ON_Curve>(b, &b->m_E[i]));
    }
    for (auto& m : meshes) pv.meshes.push_back({std::move(m), faces});
    if (!lines.curves.empty() || !lines.dots.empty()) pv.marks.push_back(std::move(lines));
}
}  // namespace

void MainWindow::nodesPreviewChanged()
{
    dn::Preview pv;
    dn::nodes::display::DisplayOverlay overlay;  // batch 24 card M: display nodes' screen marks
    // Card N-A (docs/commands/node_editor_gh.md): the results' surfaces gathered by colour and drawn as one mesh each, not
    // a mesh (and its buffers on the graphics card, in every view) per result: 1,886 previewed boxes held 15,000 buffers.
    std::vector<std::shared_ptr<const dn::DisplayMesh>> shaded[2];
    const ON_Color normalFace(120, 200, 192), chosenFace(250, 182, 110);
    // Our own colours: teal for results, orange for the selected node's (their lines; in ink modes their outlines too).
    const ON_Color normal(24, 160, 150), chosen(240, 136, 26);
    if (m_nodeEditor && m_nodeEditor->previewShown()) {
        const Graph& g = m_nodeEditor->graph();
        const std::vector<NodeId> sel = m_nodeEditor->selectedNodes();
        // Card 40L: the editor says which (each node's preview; only the selected ones with Selected Only on).
        for (const NodeId nid : m_nodeEditor->previewedNodes()) {
            const Node& n = *g.node(nid);
            const bool picked = std::find(sel.begin(), sel.end(), n.id) != sel.end();
            if (n.prop("display.template") == "1") {  // card 44F: a reference, drawn see-through
                templatePreview(g.geometryOf(n.id), picked, pv);
                continue;
            }
            dn::PreviewMarks marks;
            marks.color = picked ? chosen : normal;
            marks.width = picked ? 2.6f : 1.8f;
            dn::PreviewMarks edges = marks;
            edges.width = picked ? 1.8f : 1.2f;
            dn::PreviewMarks seams;
            std::map<unsigned, std::vector<ON_3dPoint>> coloured;
            std::map<unsigned, std::vector<std::shared_ptr<const ON_Curve>>> colouredCurves;  // batch 24 card K: field displays
            const auto results = g.geometryOf(n.id);
            // Card 44A: block instances (Copy to Points as instances) drawn from the definitions the node gives or the model's.
            std::vector<dn::nodes::scatter::InstanceDraw> instances;
            auto withDefs = results;  // the block definitions the node gives are not in geometryOf (not drawn themselves)
            if (const dn::nodes::NodeState* st = g.state(n.id))
                for (const dn::nodes::Data& d : st->outputs)
                    for (const dn::nodes::Value& v : d)
                        if (dn::nodes::model::contentOf(v)) withDefs.push_back(*v.asGeometry());
            if (dn::nodes::scatter::instancePreview(withDefs, &m_doc, instances))
                for (auto& d : instances) {
                    if (d.coloured && !picked) {
                        if (!d.mesh->faces.empty()) pv.meshes.push_back({d.mesh, d.colour});
                        auto& cc = colouredCurves[unsigned(d.colour)];
                        cc.insert(cc.end(), d.curves.begin(), d.curves.end());
                    } else {
                        if (!d.mesh->faces.empty()) shaded[picked ? 1 : 0].push_back(d.mesh);
                        marks.curves.insert(marks.curves.end(), d.curves.begin(), d.curves.end());
                    }
                }
            for (const auto& geo : results) {
                if (ON_InstanceRef::Cast(geo.get())) continue;  // card 44A: drawn above
                // Batch 24 card M: coloured, tagged, annotation and hatch results drawn their own way.
                if (dn::nodes::display::displayPreview(geo, picked, chosen, pv, overlay)) continue;
                if (const auto* c = ON_Curve::Cast(geo.get())) {
                    ON_Color own;
                    if (dn::nodes::psl::displayColour(*c, own)) colouredCurves[unsigned(own)].push_back(std::shared_ptr<const ON_Curve>(geo, c));
                    else marks.curves.push_back(std::shared_ptr<const ON_Curve>(geo, c));
                    continue;
                }
                // Batch 24 card K: text tags (a text dot, or text in a plane) shown as labels at their place.
                if (const auto* dot = ON_TextDot::Cast(geo.get())) {
                    pv.labels.push_back({dot->CenterPoint(), ON_String(dot->PrimaryText()).Array()});
                    continue;
                }
                if (const auto* text = ON_Text::Cast(geo.get())) {
                    pv.labels.push_back({text->Plane().origin, ON_String(text->PlainText()).Array()});
                    continue;
                }
                if (const auto* p = ON_Point::Cast(geo.get())) {
                    ON_Color own;  // batch 23 card C: a point carrying its own colour (a cluster's) is drawn in it
                    if (dn::nodes::psl::displayColour(*p, own)) coloured[unsigned(own)].push_back(p->point);
                    else marks.dots.push_back(p->point);
                    continue;
                }
                if (const auto* pc = ON_PointCloud::Cast(geo.get())) {
                    for (int i = 0; i < pc->m_P.Count(); ++i) marks.dots.push_back(pc->m_P[i]);
                    continue;
                }
                // Card N-A (docs/commands/node_editor_gh.md): a preview's surfaces meshed coarsely (a preview, not the model's
                // finish), each made once while the result exists.
                static const dn::DisplayPrecision coarse{dn::MeshPrecision::Coarse};
                if (auto mesh = dn::cachedMesh(geo, &coarse)) shaded[picked ? 1 : 0].push_back(std::move(mesh));
                // Edges of surfaces and polysurfaces, so they read in a wireframe view too. Card N-A: the brep's own edges
                // (sharing its life), not copies made again at every change of the preview.
                std::shared_ptr<const ON_Brep> b(geo, ON_Brep::Cast(geo.get()));
                if (!b)
                    if (const auto* sf = ON_Surface::Cast(geo.get())) b.reset(sf->BrepForm());
                if (b)
                    for (int i = 0; i < b->m_E.Count(); ++i)
                        (dn::smoothSeam(b->m_E[i]) ? seams : edges).curves.push_back(std::shared_ptr<const ON_Curve>(b, &b->m_E[i]));
                // Card 77I (batch58_plan 58K/58L, Pen): a mesh result showed its faces alone, so a faceted or spiked mesh
                // (a stellated solid, small facets) read as one blur, worst in Pen and the other ink modes. Its open and
                // sharp edges (the creases Pen draws for a model mesh, dn::cachedEdges) go with the surfaces' edges.
                for (auto& c : dn::meshCreases(geo)) edges.curves.push_back(std::move(c));
            }
            if (!seams.curves.empty()) {  // card 77M: apart, so the ink modes can leave them out
                seams.color = edges.color, seams.width = edges.width, seams.seams = true;
                pv.marks.push_back(std::move(seams));
            }
            if (!edges.curves.empty()) pv.marks.push_back(std::move(edges));
            if (!marks.curves.empty() || !marks.dots.empty()) pv.marks.push_back(std::move(marks));
            for (auto& [c, curves] : colouredCurves) {
                dn::PreviewMarks m;
                m.curves = std::move(curves);
                m.color = picked ? chosen : ON_Color(c);
                m.width = picked ? 2.6f : 1.8f;
                pv.marks.push_back(std::move(m));
            }
            for (auto& [c, dots] : coloured) {
                dn::PreviewMarks m;
                m.dots = std::move(dots);
                m.color = picked ? chosen : ON_Color(c);
                m.width = picked ? 3.2f : 2.8f;
                pv.marks.push_back(std::move(m));
            }
        }
    }
    for (int k = 0; k < 2; ++k) {
        if (shaded[k].empty()) continue;
        const ON_Color colour = k ? chosenFace : normalFace, line = k ? chosen : normal;
        if (shaded[k].size() == 1) {
            pv.meshes.push_back({shaded[k][0], colour, line});
            continue;
        }
        auto all = std::make_shared<dn::DisplayMesh>();
        size_t nv = 0, nf = 0;
        for (const auto& m : shaded[k]) nv += m->vertices.size(), nf += m->faces.size();
        all->vertices.reserve(nv), all->normals.reserve(nv), all->faces.reserve(nf);
        for (const auto& m : shaded[k]) {
            const int base = int(all->vertices.size());
            all->vertices.insert(all->vertices.end(), m->vertices.begin(), m->vertices.end());
            all->normals.insert(all->normals.end(), m->normals.begin(), m->normals.end());
            for (const auto& f : m->faces) all->faces.push_back({f[0] + base, f[1] + base, f[2] + base, f[3] + base});
            for (const auto& f : m->poleFlats) all->poleFlats.push_back({f[0] + base, f[1] + base, f[2] + base});
        }
        pv.meshes.push_back({std::move(all), colour, line});
    }
    // Card 43A: the element chosen in the attribute table, in magenta over everything.
    if (m_nodeEditor && m_nodeEditor->previewShown())
        if (NodeAttributeTable* t = m_nodeEditor->attributeTable(); t && t->isVisible()) {
            std::vector<ON_Polyline> lines;
            dn::PreviewMarks hl;
            NodeAttributeTable::highlightShape(t->highlight(), lines, hl.dots);
            for (const ON_Polyline& l : lines) hl.curves.push_back(std::make_shared<ON_PolylineCurve>(l));
            hl.color = ON_Color(230, 0, 140);
            hl.width = 4.0f;
            if (!hl.curves.empty() || !hl.dots.empty()) pv.marks.push_back(std::move(hl));
        }
    const ViewportWidget::NodeWires wires = ViewportWidget::nodePreviewWires(pv);  // card N-A: made once for every view
    for (ViewportWidget* v : m_viewports) {
        v->setNodePreview(pv, wires);
        v->setNodeOverlay(overlay);
    }
    // 2026-12-23 (docs/commands/node_benchmark.md, "大网格的内存"): the results this preview replaced are gone, but their
    // display meshes, edges and the views' buffers stayed: those are let go when the model changes (card MEM1), and a
    // graph computed again changes no object. A graph of large meshes grew 0.4 to 0.8 GB each time a value was changed
    // (4.1 GB built, 6.0 GB three changes later). The same release, a moment after the last preview of a pass.
    memoryDocChanged();
}

// Card 37A: op=pick / op=reference (above). The node's id and what it holds, or nothing and `why`.
std::optional<QJsonObject> MainWindow::referenceRequest(const QJsonObject& req, bool create, QString* why)
{
    using namespace dn::nodes;
    NodeEditorWindow* ed = nodeEditor(true);
    Graph& g = ed->graph();
    if (ed->viewReadOnly()) return *why = QStringLiteral("The editor shows the inside of a saved node (read only): nodes op=exit first."), std::nullopt;
    const QString mode = req.value(QStringLiteral("mode")).toString(QStringLiteral("replace")).trimmed().toLower();
    if (mode != u"replace" && mode != u"add" && mode != u"remove")
        return *why = QStringLiteral("mode is replace (the default), add or remove."), std::nullopt;
    const RefEdit how = mode == u"add" ? RefEdit::Add : mode == u"remove" ? RefEdit::Remove : RefEdit::Replace;
    // The node: id= (a number or a node's name); op=reference without one makes a new node.
    NodeId target = 0;
    if (const QJsonValue v = req.value(QStringLiteral("id")); !v.isUndefined() && !v.isNull()) {
        std::string w;
        target = findNamedNode(g, v.isString() ? v.toString().toStdString() : std::to_string(v.toVariant().toLongLong()), &w);
        if (!target) return *why = w.empty() ? QStringLiteral("No node %1.").arg(v.toVariant().toString()) : QString::fromStdString(w), std::nullopt;
        if (g.node(target)->kind != kPickKind)
            return *why = QStringLiteral("Node %1 is a %2, not Pick from Model (model.pick).").arg(qint64(target)).arg(QString::fromStdString(g.node(target)->kind)),
                   std::nullopt;
    } else if (!create) {
        return *why = QStringLiteral("pick takes id= (the Pick from Model node); nodes op=reference object_ids=[...] makes one."), std::nullopt;
    }
    const std::string byName = req.value(QStringLiteral("object_name")).toString().trimmed().toStdString();
    const std::string byLayer = req.value(QStringLiteral("layer")).toString().trimmed().toStdString();
    const std::string byType = req.value(QStringLiteral("type")).toString().trimmed().toStdString();
    const bool query = !byName.empty() || !byLayer.empty() || !byType.empty();
    // object_ids=[...] (objects=[...] read the same; `objects` alone is op=limits' number).
    const QJsonValue ov = req.value(QStringLiteral("object_ids")).isUndefined() && req.value(QStringLiteral("objects")).isArray()
                              ? req.value(QStringLiteral("objects")) : req.value(QStringLiteral("object_ids"));
    const bool hasObjects = ov.isArray() || ov.isDouble() || ov.isString();
    if (query && hasObjects) return *why = QStringLiteral("Give object_ids=[ids] or object_name= / layer= / type=, not both."), std::nullopt;
    if (query && how != RefEdit::Replace) return *why = QStringLiteral("mode=add / remove go with objects (or the selection), not with name / layer / type."), std::nullopt;
    std::vector<std::string> given;
    if (!query) {
        std::vector<dn::ObjectId> ids;
        if (hasObjects) {
            const QJsonArray a = ov.isArray() ? ov.toArray() : QJsonArray{ov};
            QStringList unknown;
            for (const auto& x : a) {
                const dn::ObjectId oid = dn::ObjectId(x.toVariant().toULongLong());
                if (!m_doc.find(oid)) unknown << x.toVariant().toString();
                else ids.push_back(oid);
            }
            if (!unknown.isEmpty())
                return *why = QStringLiteral("No object %1 in the model (get_scene lists the ids); nothing was changed.").arg(unknown.join(QStringLiteral(", "))),
                       std::nullopt;
        } else {
            ids = m_doc.selected();
        }
        if (ids.empty())
            return *why = QStringLiteral("Nothing to reference: give object_ids=[ids], object_name=, layer= or type=, or select objects first."), std::nullopt;
        given = uuidsOf(m_doc, ids);
    }
    const QString label = create && !target ? qtr("Reference Selected") : qtr("Pick from Model");
    NodeId made = target;
    ed->edit(label, [&] {
        if (!made) {
            double right = 0, top = 0;
            bool any = false;
            for (const Node& n : g.nodes()) right = any ? std::max(right, n.x) : n.x, top = any ? std::min(top, n.y) : n.y, any = true;
            const double x = req.contains(QStringLiteral("x")) ? req.value(QStringLiteral("x")).toDouble() : (any ? right + 320 : 0);
            const double y = req.contains(QStringLiteral("y")) ? req.value(QStringLiteral("y")).toDouble() : top;
            made = g.add(kPickKind, x, y);
        }
        if (const QString nm = req.value(QStringLiteral("name")).toString().trimmed(); !nm.isEmpty()) g.setProp(made, "name", nm.toStdString(), false);
        g.setProp(made, kRefName, byName, false);
        g.setProp(made, kRefLayer, byLayer, false);
        g.setProp(made, kRefType, byType, false);
        if (query) g.setRefs(made, {});
        else {
            const Node* n = g.node(made);
            g.setRefs(made, editRefs(n ? n->refs : std::vector<std::string>{}, given, how));
        }
    });
    g.modelChanged(m_doc);
    std::vector<dn::ObjectId> held;
    const RefSummary s = summarizeRefs(*g.node(made), m_doc, &held);
    QJsonArray heldIds;
    for (size_t i = 0; i < held.size() && i < 50; ++i) heldIds.append(qint64(held[i]));
    QJsonObject out{{"id", qint64(made)}, {"holds", QString::fromStdString(s.text)}, {"object_ids", heldIds}};
    if (held.size() > 50) out["object_count"] = int(held.size());
    out["next"] = QStringLiteral("connect %1.Geometry to a node's geometry input (Names, Layers, Types beside it); it follows the objects when they "
                                 "change in the model. mode=add / remove changes the list.").arg(qint64(made));
    return out;
}

QJsonObject MainWindow::nodesControl(const QJsonObject& reqIn)
{
    const QString op = reqIn.value(QStringLiteral("op")).toString();
    NodeEditorWindow* ed = nodeEditor(true);
    Graph& g = ed->graph();
    const bool handlesOp = op == u"handles" || op == u"handledrag";  // card 44D (after the names below are read)
    // Card 38C (docs/commands/batch38_nodes_from_gh.md): every op takes a node by the name op=build gave it as well as by
    // its id (id, from, to, ids); the names stay when the graph is built again, the ids do not. An unknown name is refused
    // with the names there are, before anything is done.
    QJsonObject req = reqIn;
    {
        QString why;
        auto named = [&](const QJsonValue& v) -> std::optional<QJsonValue> {
            if (!v.isString()) return v;
            std::string w;
            const NodeId n = resolveNodeRef(g, v.toString().toStdString(), &w);
            if (!n) {
                why = QString::fromStdString(w);
                return std::nullopt;
            }
            return QJsonValue(qint64(n));
        };
        // op=rename's from / to are port names; op=group / comment's group is a frame's number.
        QStringList keys{QStringLiteral("id")};
        if (op != u"rename") keys << QStringLiteral("from") << QStringLiteral("to");
        for (const QString& k : keys) {
            if (!req.contains(k)) continue;
            const auto v = named(req.value(k));
            if (!v) return nodesFail(QStringLiteral("%1: %2.").arg(k, why));
            req[k] = *v;
        }
        if (req.value(QStringLiteral("ids")).isArray()) {
            QJsonArray ids;
            for (const auto& x : req.value(QStringLiteral("ids")).toArray()) {
                const auto v = named(x);
                if (!v) return nodesFail(QStringLiteral("ids: %1.").arg(why));
                ids.append(*v);
            }
            req[QStringLiteral("ids")] = ids;
        }
    }
    // Card NODEAI (docs/commands/nodes_for_ai.md): ports in any case ("points" is Points), a node's only output (or input)
    // when none is named in connect; a port that is not there is refused with the node's ports and the nearest ones.
    {
        auto nodeOf = [&](const char* key) { return NodeId(req.value(QLatin1String(key)).toVariant().toULongLong()); };
        auto fixPort = [&](const char* key, NodeId node, bool output, bool mayBeEmpty) -> std::optional<QJsonObject> {
            const NodeKind* k = g.kindOf(node);
            if (!k) return std::nullopt;  // the op says there is no such node
            const QJsonValue v = req.value(QLatin1String(key));
            if (!v.isUndefined() && !v.isString()) return std::nullopt;
            const std::string given = v.toString().trimmed().toStdString();
            if (given.empty() && !mayBeEmpty) return std::nullopt;
            std::string why;
            const std::string port = dn::nodes::resolvePort(*k, output, given, &why);
            if (port.empty())
                return nodesFail(QStringLiteral("%1 (node %2): %3. Nothing was changed.")
                                     .arg(QLatin1String(key), QString::number(qulonglong(node)), QString::fromStdString(why)));
            req[QLatin1String(key)] = QString::fromStdString(port);
            return std::nullopt;
        };
        std::optional<QJsonObject> bad;
        if (op == u"connect") {
            bad = fixPort("out", nodeOf("from"), true, true);
            if (!bad) bad = fixPort("in", nodeOf("to"), false, true);
        } else if (op == u"disconnect") {
            bad = fixPort("in", nodeOf("to"), false, false);
            if (!bad && req.contains(QStringLiteral("from"))) bad = fixPort("out", nodeOf("from"), true, false);
        } else if (op == u"set") {
            bad = fixPort("port", nodeOf("id"), false, true);  // a node with one input: that one
        } else if (op == u"modifier") {
            bad = fixPort("port", nodeOf("id"), req.value(QStringLiteral("side")).toString() == u"out", false);
        } else if (op == u"data" || op == u"watch") {
            bad = fixPort("port", nodeOf("id"), req.value(QStringLiteral("side")).toString(QStringLiteral("out")).trimmed().toLower() != u"in", false);
        }
        if (bad) return *bad;
    }
    if (handlesOp) return nodeHandlesControl(req);
    if (op == u"pickpoints" || op == u"pickmode") return nodePointPickControl(req);  // card NPICK
    auto id =[&](const char* key) { return NodeId(req.value(QLatin1String(key)).toVariant().toULongLong()); };
    // Card N-A (docs/commands/node_editor_gh.md): how long an answer waits for the compute (wait_s, default 60 s, at most
    // ten minutes); after that it answers that it is still computing, and the client asks progress or cancel.
    const qint64 waitMs = qint64(1000 * std::clamp(req.value(QStringLiteral("wait_s")).toDouble(60), 0.0, 600.0));
    bool waitedOut = false;
    auto settle = [&] {
        // Computes to the end before answering (a script wants the results), with the window drawn as it goes. Batch 23:
        // the computing happens on another thread, so this waits by the clock, not by turns.
        QElapsedTimer t;
        t.start();
        while (ed->computing() && t.elapsed() < waitMs) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QThread::msleep(2);
        }
        waitedOut = ed->computing();
    };
    auto describe = [&] {
        const Graph& g = ed->graph();  // batch 23: the level shown now (an op may have gone into or out of a subnet)
        // Card NODEOPT (docs/commands/node_benchmark.md, 2026-12-23): answer=brief leaves out the list of every node (with
        // up to 1000 values a port), link and group. The MCP `nodes` tool asks for it (MainWindowMcpNodes.cpp): it writes
        // its own rows from the graph, and this list was written on every call to be thrown away.
        const bool brief = req.value(QStringLiteral("answer")).toString() == u"brief";
        static const std::vector<Node> noNodes;
        static const std::vector<Link> noLinks;
        static const std::vector<Group> noGroups;
        QJsonArray nodes;
        for (const Node& n : brief ? noNodes : g.nodes()) {
            const NodeKind* k = findKind(n.kind);
            const NodeState* s = g.state(n.id);
            QJsonObject o{{"id", qint64(n.id)}, {"kind", QString::fromStdString(n.kind)}, {"x", n.x}, {"y", n.y}, {"preview", n.preview}};
            if (n.bypass) o["bypass"] = true;
            if (n.frozen) o["frozen"] = true;  // card 40L
            if (n.collapsed) o["collapsed"] = true;
            if (const std::string t = nodeOwnTitle(n, g.kindOf(n.id)); !t.empty()) o["title"] = QString::fromStdString(t);  // batch 23; card 77H
            if (isAssetKey(n.kind)) o["asset"] = true;
            if (!n.props.empty()) {  // batch 22
                QJsonObject props;
                for (const auto& [key, text] : n.props) props[QString::fromStdString(key)] = QString::fromStdString(text);
                o["props"] = props;
            }
            if (n.kind == "input.graphmapper") o["graph"] = graphMapperJson(n);  // card N-C: its curve, readable and settable (op=prop)
            if (k) {
                // Card N-A (docs/commands/node_editor_gh.md): at most kShown values of each input and output written out
                // (with how many there are when there are more): 2.4 million values written out took DNURBS past 3 GB.
                constexpr size_t kShown = 1000;
                QJsonObject ins;
                for (const Port& p : k->inputs) {
                    QStringList v;
                    const Data in = g.inputData(n.id, p.name);
                    for (size_t j = 0; j < in.size() && j < kShown; ++j) v << QString::fromStdString(toText(in[j]));
                    if (in.size() > kShown) v << QStringLiteral("... (%1 in all)").arg(qulonglong(in.size()));
                    ins[QString::fromStdString(p.name)] = v.join(QStringLiteral("; "));
                }
                o["inputs"] = ins;
                // Card 58F: inputs / outputs are JSON objects, read back sorted by name; the ports' order on the node.
                QJsonArray inOrder, outOrder;
                for (const Port& p : k->inputs) inOrder.append(QString::fromStdString(p.name));
                for (const Port& p : k->outputs) outOrder.append(QString::fromStdString(p.name));
                o["input_order"] = inOrder;
                o["output_order"] = outOrder;
                QJsonObject outs, counts;
                for (size_t i = 0; s && i < k->outputs.size() && i < s->outputs.size(); ++i) {
                    QJsonArray v;
                    const Data& d = s->outputs[i];
                    for (size_t j = 0; j < d.size() && j < kShown; ++j) v.append(QString::fromStdString(toText(d[j])));
                    outs[QString::fromStdString(k->outputs[i].name)] = v;
                    if (d.size() > kShown) counts[QString::fromStdString(k->outputs[i].name)] = qint64(d.size());
                }
                o["outputs"] = outs;
                if (!counts.isEmpty()) o["outputs_count"] = counts;  // the outputs listed only in part: how many each has
                // Data trees (batch 22 card C): each output's branches as "path": count, and the port modifiers.
                QJsonObject trees;
                for (size_t i = 0; s && i < k->outputs.size() && i < s->trees.size(); ++i) {
                    QJsonArray bs;
                    for (const Branch& b : s->trees[i].branches) {
                        if (size_t(bs.size()) >= 10 * kShown) {  // card N-A: the first 10,000 branches
                            bs.append(QJsonObject{{"path", QStringLiteral("...")}, {"count", qint64(s->trees[i].branches.size())}});
                            break;
                        }
                        bs.append(QJsonObject{{"path", QString::fromStdString(pathText(b.path))}, {"count", int(b.items.size())}});
                    }
                    trees[QString::fromStdString(k->outputs[i].name)] = bs;
                }
                o["trees"] = trees;
                QJsonObject mods;
                for (const auto& [side, m] : {std::pair{"in", &n.inputMods}, std::pair{"out", &n.outputMods}})
                    for (const auto& [port, bits] : *m)
                        mods[QString::fromLatin1(side) + u':' + QString::fromStdString(port)] = QString::fromStdString(modifierLetters(bits));
                if (!mods.isEmpty()) o["mods"] = mods;
            }
            if (s) {
                o["dirty"] = s->dirty;
                o["ms"] = s->ms;
                o["runs"] = s->runs;
                o["computed"] = int(s->revision);  // how many times it has been computed
                if (!s->error.empty()) o["error"] = QString::fromStdString(s->error);
                QJsonArray w;
                for (const std::string& x : s->warnings) w.append(QString::fromStdString(x));
                if (!w.isEmpty()) o["warnings"] = w;
                QJsonArray notes;  // card N-G1
                for (const std::string& x : s->notes) notes.append(QString::fromStdString(x));
                if (!notes.isEmpty()) o["notes"] = notes;
            }
            nodes.append(o);
        }
        QJsonArray links;
        for (const Link& l : brief ? noLinks : g.links())
            links.append(QJsonObject{{"from", qint64(l.from)}, {"out", QString::fromStdString(l.out)}, {"to", qint64(l.to)},
                                     {"in", QString::fromStdString(l.in)}});
        QJsonArray groups;
        for (const Group& gr : brief ? noGroups : g.groups()) {
            QJsonArray m;
            for (NodeId x : gr.members) m.append(qint64(x));
            QJsonObject go{{"id", gr.id}, {"name", QString::fromStdString(gr.name)}, {"members", m}};
            if (!gr.note.empty()) go["note"] = QString::fromStdString(gr.note);
            if (gr.colour) go["colour"] = QColor::fromRgb(QRgb(gr.colour)).name();
            if (gr.titleSize > 0) go["titleSize"] = gr.titleSize;
            groups.append(go);
        }
        QJsonArray sel;
        for (NodeId x : ed->selectedNodes()) sel.append(qint64(x));
        QJsonArray path;
        for (const QString& t : ed->subnetPath()) path.append(t);
        QJsonObject r{{"nodes", nodes}, {"links", links}, {"groups", groups}, {"selected", sel}, {"objects", int(m_doc.objects().size())},
                      {"computing", ed->computing()}, {"progress", ed->computeProgress()}, {"path", path}, {"depth", ed->subnetDepth()},
                      {"readOnly", ed->viewReadOnly()},
                      {"preview_mode", ed->previewSelectedOnly() ? QStringLiteral("selected") : QStringLiteral("all")},  // card 40L
                      {"previewed", int(ed->previewedNodes().size())}};
        if (waitedOut && ed->computing())
            r["still_computing"] = QStringLiteral("Still computing after %1 s (%2 %): the nodes not done show dirty. Ask nodes op=progress (it does "
                                                  "not wait), op=state wait_s=N to wait longer, or op=cancel to stop it.")
                                       .arg(waitMs / 1000)
                                       .arg(int(100 * ed->computeProgress()));
        return nodesDone(r);
    };

    if (op == u"open" || op.isEmpty()) {
        runNodesCommand(QStringLiteral("NodeEditor"));
        return describe();
    }
    if (op == u"state") {
        if (req.value(QStringLiteral("wait")).toBool(true)) settle();
        return describe();
    }
    if (op == u"kinds") {
        QJsonArray list;
        const QString filter = req.value(QStringLiteral("filter")).toString();
        for (const NodeKind& k : nodeKinds()) {
            if (kindPrivate(k.key) || kindHidden(k.key)) continue;
            const QString text = ed->kindSearchText(k);
            if (!filter.isEmpty() && !text.contains(filter, Qt::CaseInsensitive)) continue;
            list.append(QJsonObject{{"key", QString::fromStdString(k.key)}, {"title", ed->kindTitle(k)}});
        }
        return nodesDone({{"kinds", list}});
    }
    if (op == u"add") {
        const QPointF at(req.value(QStringLiteral("x")).toDouble(), req.value(QStringLiteral("y")).toDouble());
        const bool placed = req.contains(QStringLiteral("x"));
        // Card NODEAI: name= names the new node, so later calls take it by that name (as op=build's names); a name another
        // node has, or one that would read as an id, is refused before anything is added.
        const QString name = req.value(QStringLiteral("name")).toString().trimmed();
        if (!name.isEmpty()) {
            if (std::all_of(name.begin(), name.end(), [](QChar c) { return c.isDigit(); }))
                return nodesFail(QStringLiteral("name \"%1\" is all digits: it would read as an id. Nothing was added.").arg(name));
            for (const Node& other : g.nodes())
                if (QString::fromStdString(other.prop("name")).compare(name, Qt::CaseInsensitive) == 0)
                    return nodesFail(QStringLiteral("Node %1 is named \"%2\" already. Nothing was added.").arg(qulonglong(other.id)).arg(name));
        }
        const NodeId n = ed->addNode(req.value(QStringLiteral("kind")).toString().toStdString(), placed ? &at : nullptr, name.toStdString());
        if (!n) {
            std::vector<std::string> keys;
            for (const NodeKind& k : nodeKinds())
                if (!kindPrivate(k.key) && !kindHidden(k.key) && !(aiOrigin() && dn::paused::nodeKindDomain(k.key))) keys.push_back(k.key);  // PAUSEAI
            const std::string kind = req.value(QStringLiteral("kind")).toString().toStdString();
            return nodesFail(QStringLiteral("No node kind %1%2 (nodes_kinds query=... finds kinds by words).")
                                 .arg(QString::fromStdString(kind), QString::fromStdString(dn::nodes::didYouMean(kind, keys))));
        }
        settle();
        return nodesDone({{"id", qint64(n)}});
    }
    if (op == u"set") {
        const NodeId n = id("id");
        const NodeKind* k = g.kindOf(n);
        const std::string port = req.value(QStringLiteral("port")).toString().toStdString();
        const Port* p = k ? k->input(port) : nullptr;
        if (!p) return nodesFail(k ? QStringLiteral("set: name the input with port= (its inputs are listed by op=state).") : QStringLiteral("set: no node %1 (op=state lists them).").arg(qulonglong(n)));
        std::optional<Data> values;
        if (req.value(QStringLiteral("values")).isArray()) {  // N-B: a JSON list: each element one value, split no further
            values = Data{};
            for (const auto& x : req.value(QStringLiteral("values")).toArray()) {
                const std::string typed = x.toString().trimmed().toStdString();
                const auto v = p->type == Type::Any ? std::optional<Value>(readInput(typed)) : convert(Value::text(typed), p->type);
                if (!v) {
                    values.reset();
                    break;
                }
                values->push_back(*v);
            }
        } else values = parseValues(req.value(QStringLiteral("value")).toString(), p->type, p->type == Type::Text && p->multiline && p->wholeList);
        if (!values) return nodesFail(QStringLiteral("%1 takes %2.").arg(QString::fromStdString(port), QString::fromLatin1(typeName(p->type))));
        if (!ed->edit(qtr("Set Value"), [&] { g.setValue(n, port, *values); })) return nodesFail(QStringLiteral("Busy computing."));
        // Card NODEAI: a linked input computes with what its links bring; the value set waits until they are taken off.
        QJsonArray warnings;
        if (const auto wires = g.linksInto(n, port); !wires.empty()) {
            QStringList w;
            for (const Link& l : wires) w << QStringLiteral("%1.%2").arg(qulonglong(l.from)).arg(QString::fromStdString(l.out));
            warnings.append(QStringLiteral("%1.%2 is linked from %3: the link wins, so the value is kept but not used until the link is taken off "
                                           "(op=disconnect to=%1 in=%2); to change the result, set the value at the source.")
                                .arg(qulonglong(n))
                                .arg(QString::fromStdString(port), w.join(QStringLiteral(" + "))));
        }
        settle();
        QJsonObject r = describe();
        if (!warnings.isEmpty()) r["warnings"] = warnings;
        return r;
    }
    if (op == u"connect") {
        const NodeId from = id("from"), to = id("to");
        const std::string out = req.value(QStringLiteral("out")).toString().toStdString(), in = req.value(QStringLiteral("in")).toString().toStdString();
        // Tried on a copy first, so a refused link leaves no empty undo step.
        Graph trial = g;
        std::string why;
        // Card 38A: add=true keeps the links the input has and adds this one after them (they join in wiring order).
        const bool add = req.value(QStringLiteral("add")).toBool();
        if (!(add ? trial.addLink(from, out, to, in, &why) : trial.connect(from, out, to, in, &why))) return nodesFail(QString::fromStdString(why));
        // Card N-A: mods= sets the input's modifiers in the same step, so the pairing is never computed without them (a
        // cross product of two big trees computed between connect and modifier took twice the memory).
        const bool withMods = req.contains(QStringLiteral("mods"));
        std::vector<std::string> words;
        for (const QString& w : req.value(QStringLiteral("mods")).toString().split(u',', Qt::SkipEmptyParts)) words.push_back(w.trimmed().toLower().toStdString());
        const unsigned mods = modifiersFromWords(words);
        if (withMods && !words.empty() && mods == 0)
            return nodesFail(QStringLiteral("mods takes graft, flatten, simplify, reverse (comma between), not %1.").arg(req.value(QStringLiteral("mods")).toString()));
        // Card NODEAI: what the link took the place of (connect without add takes the input's links off), an own value
        // the link now overrides, and types that do not convert: said in the answer.
        QJsonArray warnings;
        QStringList replaced;
        const auto wiresBefore = g.linksInto(to, in);
        if (!add)
            for (const Link& l : wiresBefore)
                if (!(l.from == from && l.out == out))
                    replaced << QStringLiteral("%1.%2 -> %3.%4").arg(qulonglong(l.from)).arg(QString::fromStdString(l.out)).arg(qulonglong(to)).arg(QString::fromStdString(in));
        const Node* toNode = g.node(to);
        const bool hadValue = toNode && toNode->values.count(in) && wiresBefore.empty();
        const NodeKind* fk = g.kindOf(from);
        const NodeKind* tk = g.kindOf(to);
        if (fk && tk && fk->output(out) && tk->input(in)) {
            const std::string w = dn::nodes::linkTypeWarning(fk->output(out)->type, tk->input(in)->type, std::to_string(from) + "." + out,
                                                             std::to_string(to) + "." + in);
            if (!w.empty()) warnings.append(QString::fromStdString(w));
        }
        ed->edit(qtr("Connect"), [&] {
            if (add) g.addLink(from, out, to, in);
            else g.connect(from, out, to, in);
            if (withMods) g.setModifiers(to, false, in, mods);
        });
        settle();
        QJsonObject r = describe();
        if (!replaced.isEmpty())
            r["replaced"] = QStringLiteral("%1 (taken off: connect replaces an input's links; add=true keeps them)").arg(replaced.join(QStringLiteral(", ")));
        if (hadValue)
            r["value_unused"] = QStringLiteral("%1.%2 had its own value: the link wins now (the value is kept for when the link is taken off).")
                                    .arg(qulonglong(to))
                                    .arg(QString::fromStdString(in));
        if (!warnings.isEmpty()) r["warnings"] = warnings;
        return r;
    }
    if (op == u"disconnect") {
        bool ok = false;
        // Card 38A: from (and out) take off that one link of several; without them every link into the input goes.
        const std::string in = req.value(QStringLiteral("in")).toString().toStdString();
        const NodeId to = id("to");
        const bool one = req.contains(QStringLiteral("from"));
        ed->edit(qtr("Disconnect"), [&] {
            if (!one) {
                ok = g.disconnect(to, in);
                return;
            }
            const std::string out = req.value(QStringLiteral("out")).toString().toStdString();
            for (const Link& l : g.linksInto(to, in))
                if (l.from == id("from") && (out.empty() || l.out == out)) ok = g.disconnect(l) || ok;
        });
        settle();
        return ok ? describe() : nodesFail(QStringLiteral("No link into that input."));
    }
    if (op == u"remove") {
        // Batch 30C (docs/commands/ai_native_schema.md): ids (several, one undo step) as well as id.
        std::vector<NodeId> gone;
        if (req.contains(QStringLiteral("id"))) gone.push_back(id("id"));
        for (const auto& v : req.value(QStringLiteral("ids")).toArray()) gone.push_back(NodeId(v.toVariant().toULongLong()));
        if (gone.empty()) return nodesFail(QStringLiteral("remove takes id (one node) or ids (a list), from op=state."));
        QStringList missing;
        for (NodeId n : gone)
            if (!g.node(n)) missing << QString::number(qulonglong(n));
        if (!missing.isEmpty())
            return nodesFail(QStringLiteral("No such node: %1 (op=state lists them); nothing removed.").arg(missing.join(QStringLiteral(", "))));
        ed->edit(qtr("Delete"), [&] {
            for (NodeId n : gone) g.remove(n);
        });
        settle();
        return describe();
    }
    if (op == u"move") {
        ed->edit(qtr("Move"), [&] { g.move(id("id"), req.value(QStringLiteral("x")).toDouble(), req.value(QStringLiteral("y")).toDouble()); });
        return describe();
    }
    if (op == u"preview" || op == u"freeze") {
        // Card 40L (docs/commands/batch40_plan.md): ids=[...] (several, one undo step) as well as id; preview mode=all|selected
        // switches Selected Only (only the selected nodes' results drawn); freeze ids on= keeps their results.
        const QString mode = req.value(QStringLiteral("mode")).toString().trimmed().toLower();
        if (op == u"preview" && !mode.isEmpty()) {
            if (mode != u"all" && mode != u"selected")
                return nodesFail(QStringLiteral("preview mode is all (every node's own preview) or selected (only the selected nodes'), not %1.").arg(mode));
            ed->setPreviewSelectedOnly(mode == u"selected");
        }
        std::vector<NodeId> ids;
        for (const auto& v : req.value(QStringLiteral("ids")).toArray()) ids.push_back(NodeId(v.toVariant().toULongLong()));
        if (req.contains(QStringLiteral("id"))) ids.push_back(id("id"));
        if (ids.empty() && (op == u"freeze" || mode.isEmpty()))
            return nodesFail(op == u"freeze" ? QStringLiteral("freeze takes id= or ids= (names or ids from op=state), with on=true (default) or false.")
                                             : QStringLiteral("preview takes id= or ids= with on=, or mode=all|selected."));
        QStringList missing;
        for (NodeId n : ids)
            if (!g.node(n)) missing << QString::number(qulonglong(n));
        if (!missing.isEmpty())
            return nodesFail(QStringLiteral("No such node: %1 (op=state lists them); nothing changed.").arg(missing.join(QStringLiteral(", "))));
        const bool on = req.value(QStringLiteral("on")).toVariant().isValid() ? req.value(QStringLiteral("on")).toVariant().toBool() : true;
        if (!ids.empty()) {
            if (op == u"freeze") ed->canvas()->setFrozen(ids, on);
            else ed->canvas()->setPreview(ids, on);
        }
        settle();
        return describe();
    }
    if (op == u"select" || op == u"group") {
        std::vector<NodeId> ids;
        for (const auto& v : req.value(QStringLiteral("ids")).toArray()) ids.push_back(NodeId(v.toVariant().toULongLong()));
        if (op == u"group") {
            const std::string name = req.value(QStringLiteral("name")).toString().toStdString();
            ed->edit(qtr("Group"), [&] { g.addGroup(name, ids); });
        } else ed->selectNodes(ids);
        return describe();
    }
    if (op == u"modifier") {  // a port's tree modifiers: side=in|out port=X mods=graft,simplify (empty: none)
        const NodeId n = id("id");
        const bool output = req.value(QStringLiteral("side")).toString() == u"out";
        const std::string port = req.value(QStringLiteral("port")).toString().toStdString();
        std::vector<std::string> words;
        for (const QString& w : req.value(QStringLiteral("mods")).toString().split(u',', Qt::SkipEmptyParts)) {
            words.push_back(w.trimmed().toLower().toStdString());
            if (!isModifierWord(words.back()))  // N-B: an unknown word is refused, not dropped
                return nodesFail(QStringLiteral("No modifier \"%1\": mods takes flatten, graft, simplify, reverse, in the order they apply "
                                                "(flatten,graft puts every item in a branch of its own).").arg(w.trimmed()));
        }
        bool ok = false;
        ed->edit(qtr("Modifiers"), [&] { ok = g.setModifiers(n, output, port, modifiersFromWords(words)); });
        settle();
        return ok ? describe() : nodesFail(QStringLiteral("No such node or port."));
    }
    if (op == u"pick" || op == u"reference") {
        // Pick from Model takes the model's selection (op=pick id=N, as before). Card 37A (docs/commands/batch37_plan.md):
        // op=reference makes the node (or changes node id=, a number or a name) in one step: object_ids=[ids] (else the
        // selection) replaced, added or removed (mode=), or object_name= / layer= / type= patterns (objects that match,
        // also later ones). name= names the node. The answer says what it holds.
        QString why;
        const auto r = referenceRequest(req, op == u"reference", &why);
        if (!r) return nodesFail(why);
        settle();
        QJsonObject d = describe();
        d["reference"] = *r;
        return d;
    }
    if (op == u"undo" || op == u"redo") {
        const bool ok = op == u"undo" ? ed->undo() : ed->redo();
        settle();
        return ok ? describe() : nodesFail(QStringLiteral("Nothing to %1.").arg(op));
    }
    if (op == u"bake") {
        settle();
        std::vector<NodeId> ids;
        for (const auto& v : req.value(QStringLiteral("ids")).toArray()) ids.push_back(NodeId(v.toVariant().toULongLong()));
        if (!ids.empty()) ed->selectNodes(ids);
        // Batch 28A (docs/commands/mcp_ai_followups.md): "out" bakes one output only (a Grid's Cells, not its points);
        // the answer says how many each output has, and which were baked.
        const std::string out = req.value(QStringLiteral("out")).toString().trimmed().toStdString();
        const std::vector<NodeId> chosen = dn::nodes::bakeNodes(g, ids.empty() ? ed->selectedNodes() : ids);
        if (const std::string why = dn::nodes::checkBakeOutput(g, chosen, out); !why.empty()) return nodesFail(QString::fromStdString(why));
        QJsonArray each;
        for (const auto& c : dn::nodes::bakeCounts(g, chosen, out))
            each.append(QStringLiteral("%1.%2: %3%4").arg(qint64(c.node)).arg(QString::fromStdString(c.output)).arg(c.count)
                            .arg(c.baked ? QString() : QStringLiteral(" (not baked)")));
        const size_t before = m_doc.objects().size();
        // Card 34E (docs/commands/ai_freeform.md): a bake is tied to the graph (its objects carry the nodes, the bake's
        // number and the graph's version); replace=true takes out what the last bake of the same nodes left, in the same
        // undo step, so a parameter changed and baked again leaves only the new result.
        const bool replace = req.value(QStringLiteral("replace")).toBool(false);
        // Card 37A: offset=[x,y,z] moves what is baked; at=[x,y,z] puts its bottom centre there.
        dn::nodes::BakePlace place;
        auto triple = [&](const char* key, ON_3dPoint& p) -> std::optional<QString> {
            const QJsonValue v = req.value(QLatin1String(key));
            if (v.isUndefined() || v.isNull()) return std::nullopt;
            QStringList parts;
            if (v.isArray())
                for (const auto& x : v.toArray()) parts << QString::number(x.toDouble(), 'g', 17);
            else parts = v.toString().split(u',');
            if (parts.size() == 2) parts << QStringLiteral("0");
            bool ok = parts.size() == 3;
            double c[3] = {0, 0, 0};
            for (int i = 0; ok && i < 3; ++i) c[i] = parts[i].trimmed().toDouble(&ok);
            if (!ok) return QStringLiteral("%1 is a point: [x, y, z] or \"x,y,z\".").arg(QLatin1String(key));
            p = ON_3dPoint(c[0], c[1], c[2]);
            return QString();
        };
        ON_3dPoint off(0, 0, 0);
        if (const auto e = triple("offset", off)) {
            if (!e->isEmpty()) return nodesFail(*e);
            place.offset = ON_3dVector(off);
        }
        if (const auto e = triple("at", place.at)) {
            if (!e->isEmpty()) return nodesFail(*e);
            place.hasAt = true;
        }
        // Card 38B: layer= (a full name, made when missing) and color= (#rrggbb, r,g,b or a name) for what is baked.
        place.layer = req.value(QStringLiteral("layer")).toString().trimmed().toStdString();
        for (const char* key : {"color", "colour"}) {
            const QString c = req.value(QLatin1String(key)).toString().trimmed();
            if (c.isEmpty()) continue;
            place.colour = dn::nodes::model::readColour(c.toStdString());
            if (!place.colour) return nodesFail(QStringLiteral("%1 is a colour: #rrggbb, r,g,b (0 to 255) or a name (red, blue ...).").arg(QLatin1String(key)));
        }
        dn::nodes::LinkedBake linked;
        bool baked = false;
        if (m_runner.active()) {
            say(qtr("Bake waits until %1 is finished.", QString::fromStdString(m_runner.runningName())));
        } else if (ed->computing() || g.anyDirty()) {
            say(qtr("Still computing: bake again when it is done."));
        } else {
            linked = dn::nodes::bakeLinked(g, chosen, m_doc, out, replace, place);
            baked = true;
            const int n = int(linked.ids.size());
            say(n ? qtr("Baked %1 objects into the model (one undo step).", n) : qtr("Nothing to bake: no geometry in those nodes."));
        }
        QJsonObject o{{"baked", int(m_doc.objects().size() + linked.replaced.size() - before)}, {"objects", int(m_doc.objects().size())}, {"per_output", each}};
        if (!out.empty()) o["out"] = QString::fromStdString(out);
        if (baked && !linked.ids.empty() && place.moves()) {  // card 37A: where it went
            ON_BoundingBox box;
            for (dn::ObjectId x : linked.ids)
                if (const dn::Object* ob = m_doc.find(x)) ob->geometry->GetBoundingBox(box, true);
            if (box.IsValid()) {
                auto r = [](double v) { return QString::number(std::round(v * 1000) / 1000 + 0.0, 'g', 12); };  // no 9e-13
                o["placed"] = QStringLiteral("baked objects span %1,%2,%3 to %4,%5,%6 (bottom centre %7,%8,%9)")
                                  .arg(r(box.m_min.x), r(box.m_min.y), r(box.m_min.z), r(box.m_max.x), r(box.m_max.y), r(box.m_max.z),
                                       r(0.5 * (box.m_min.x + box.m_max.x)), r(0.5 * (box.m_min.y + box.m_max.y)), r(box.m_min.z));
            }
        }
        if (baked && !linked.ids.empty() && (!place.layer.empty() || place.colour))  // card 38B
            o["layer"] = QStringLiteral("baked onto layer %1%2")
                             .arg(QString::fromStdString(place.layer.empty() ? std::string("(current)") : place.layer))
                             .arg(place.colour ? QStringLiteral(", colour ") + QString::fromStdString(dn::nodes::model::colourText(*place.colour)) : QString());
        if (baked && !linked.ids.empty()) {
            o["bake"] = QStringLiteral("bake %1 of node%2 %3 (graph version %4)")
                            .arg(linked.version)
                            .arg(chosen.size() == 1 ? QString() : QStringLiteral("s"))
                            .arg([&] {
                                QStringList l;
                                for (NodeId x : chosen) l << QString::number(qulonglong(x));
                                return l.join(u',');
                            }())
                            .arg(linked.graphVersion);
            if (!linked.replaced.empty())
                o["replaced"] = QStringLiteral("%1 objects of bake %2 taken out (in the same undo step)").arg(linked.replaced.size()).arg(linked.earlierVersion);
            else if (!linked.earlier.empty())
                o["earlier_bake"] = QStringLiteral("%1 objects of bake %2 of the same nodes are still in the model; replace=true takes them out when baking").arg(linked.earlier.size()).arg(linked.earlierVersion);
            if (const QString p = previewsOffAfterBake(ed, chosen); !p.isEmpty()) o["preview"] = p;  // card 46C
        }
        return nodesDone(o);
    }
    if (op == u"save" || op == u"load") {
        const QString path = req.value(QStringLiteral("path")).toString();
        QString error;
        const bool ok = op == u"save" ? ed->saveTo(path, &error) : ed->loadFrom(path, &error);
        settle();
        return ok ? describe() : nodesFail(error);
    }
    if (op == u"stop" || op == u"cancel") {  // card N-A: cancel is the same; it waits a little for the computing to wind down
        ed->stopComputing();
        QElapsedTimer t;
        t.start();
        while (ed->computing() && t.elapsed() < 5000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QThread::msleep(2);
        }
        return describe();
    }
    if (op == u"limits") {  // card N-A: runs objects memory_mb seconds (any of them) sets; none: reads
        dn::nodes::RunLimits l{0, 0, 0, 0};
        l.runs = req.value(QStringLiteral("runs")).toVariant().toLongLong();
        l.objects = req.value(QStringLiteral("objects")).toVariant().toLongLong();
        l.memoryMB = req.value(QStringLiteral("memory_mb")).toDouble();
        l.seconds = req.value(QStringLiteral("seconds")).toDouble();
        const bool setting = l.runs > 0 || l.objects > 0 || l.memoryMB > 0 || l.seconds > 0;
        const dn::nodes::RunLimits used = setting ? NodeEditorWindow::storeRunLimits(l) : dn::nodes::runLimits();
        if (setting) say(qtr("[AI] node limits: %1 results per node, %2 objects per recompute, %3 MB, %4 s per node.", qlonglong(used.runs),
                             qlonglong(used.objects), int(used.memoryMB), int(used.seconds)));
        return nodesDone({{"runs", qint64(used.runs)}, {"objects", qint64(used.objects)}, {"memory_mb", used.memoryMB}, {"seconds", used.seconds}});
    }
    if (op == u"physics") {  // batch 23 card B: a Live Solver's action=play|pause|reset|status|grab|release
        if (QJsonObject r = physicsControl(ed, req); !r.isEmpty()) return r.contains(QStringLiteral("error")) ? nodesFail(r.value(QStringLiteral("error")).toString()) : nodesDone(r);
        return describe();
    }
    // ---- batch 22: a script node's ports and code, a node's settings, the kinds by source, a kind's help.
    if (op == u"script") {
        const NodeId n = id("id");
        const Node* node = g.node(n);
        if (!node || !isScriptNode(*node)) return nodesFail(QStringLiteral("Not a script node."));
        ScriptSpec s = scriptSpecOf(*node);
        if (req.contains(QStringLiteral("code"))) s.code = req.value(QStringLiteral("code")).toString().toStdString();
        // Card 38C: the ports as "P:Point:list;L:Number" or a list ["P:Point:list", {"name": "L", "type": "Number"}],
        // checked (an unknown type was made Any without a word).
        for (const auto& [key, ports] : {std::pair{"inputs", &s.inputs}, std::pair{"outputs", &s.outputs}}) {
            const QJsonValue v = req.value(QLatin1String(key));
            if (v.isUndefined() || v.isNull()) continue;
            QStringList parts;
            if (v.isArray()) {
                for (const auto& x : v.toArray()) {
                    if (x.isObject()) {
                        const QJsonObject o = x.toObject();
                        QString p = o.value(QStringLiteral("name")).toString() + u':' + o.value(QStringLiteral("type")).toString(QStringLiteral("Any"));
                        if (o.value(QStringLiteral("list")).toBool()) p += QStringLiteral(":list");
                        parts << p;
                    } else parts << x.toString();
                }
            } else parts << v.toString();
            std::string bad;
            const auto read = readPortsChecked(parts.join(u';').toStdString(), &bad);
            if (!read) return nodesFail(QStringLiteral("%1: %2. Nothing was changed.").arg(QLatin1String(key), QString::fromStdString(bad)));
            *ports = *read;
        }
        std::string why;
        Graph trial = g;
        if (!setScriptSpec(trial, n, s, &why)) return nodesFail(QString::fromStdString(why));
        ed->edit(qtr("Edit Script"), [&] { setScriptSpec(g, n, s); });
        settle();
        return describe();
    }
    if (op == u"prop") {
        const NodeId n = id("id");
        const std::string key = req.value(QStringLiteral("key")).toString().toStdString();
        const std::string value = req.value(QStringLiteral("value")).toString().toStdString();
        const Node* pn = g.node(n);
        if (!pn) return nodesFail(QStringLiteral("No such node."));
        // Card 41A: wire.<input> = normal | faint | hidden: how the wire into that input is drawn (card 40M's port menu,
        // one undo step, nothing computed again).
        if (key.rfind("wire.", 0) == 0) {
            const std::string input = key.substr(5);
            const NodeKind* k = g.kindOf(n);
            if (!k || k->inputIndex(input) < 0) {
                QStringList ins;
                if (k)
                    for (const Port& p : k->inputs) ins << QString::fromStdString(p.name);
                return nodesFail(QStringLiteral("No input \"%1\" on this node: wire.<input> takes one of %2.")
                                     .arg(QString::fromStdString(input), ins.isEmpty() ? QStringLiteral("(none)") : ins.join(QStringLiteral(", "))));
            }
            NodeCanvas::WireShow show;
            if (value == "normal" || value.empty()) show = NodeCanvas::WireShow::Normal;
            else if (value == "faint") show = NodeCanvas::WireShow::Faint;
            else if (value == "hidden") show = NodeCanvas::WireShow::Hidden;
            else return nodesFail(QStringLiteral("wire.%1 takes normal, faint or hidden.").arg(QString::fromStdString(input)));
            ed->canvas()->setWireShow({{n, input}}, show);
            return describe();
        }
        // N-B: a key no node uses is refused (it was kept silently and did nothing), with the keys there are.
        if (!knownNodeProp(*pn, key)) {
            QStringList known;
            for (const char* k : kNodePropKeys) known << QString::fromLatin1(k);
            for (const auto& [k, v] : pn->props) known << QString::fromStdString(k);
            known.removeDuplicates();
            return nodesFail(QStringLiteral("No setting \"%1\" on a node. Settings: %2 (a family ending in '.' takes any key after it).")
                                 .arg(QString::fromStdString(key), known.join(QStringLiteral(", "))));
        }
        // Card N-C: a graph mapper's type must be one there is; its control points (graph.points "x,y;x,y") are turned
        // into its parameters as if dragged.
        std::string setKey = key, setValue = value;
        if (pn->kind == "input.graphmapper") {
            namespace sp = dn::nodes::special;
            if (key == "graph.type" && std::find(sp::graphTypes().begin(), sp::graphTypes().end(), value) == sp::graphTypes().end()) {
                QStringList types;
                for (const std::string& t : sp::graphTypes()) types << QString::fromStdString(t);
                return nodesFail(QStringLiteral("No graph type \"%1\". Types: %2.").arg(QString::fromStdString(value), types.join(QStringLiteral(", "))));
            }
            if (key == "graph.points") {
                const std::string type = pn->prop("graph.type", "bezier");
                std::vector<double> params;
                std::string why;
                if (!sp::graphFromPoints(type, sp::readParams(type, pn->prop("graph.params")), value, params, why))
                    return nodesFail(QString::fromStdString(why));
                setKey = "graph.params", setValue = sp::paramsText(params);
            }
        }
        // Batch 24 card N: settings the node computes with (a graph mapper's curve, a value list's choice ...) compute
        // again; NodePlayer's marks and the name do not.
        const bool compute = key.rfind("player.", 0) != 0 && key != "name" && key.rfind("display.", 0) != 0;  // card 44F: display only
        ed->edit(qtr("Set Value"), [&] { g.setProp(n, setKey, setValue, compute); });
        if (compute) settle();
        return describe();
    }
    if (op == u"sources") {
        QJsonArray lines;
        for (const QString& l : nodeSourcesSummary()) lines.append(l);
        return nodesDone({{"sources", lines}});
    }
    if (op == u"help") {
        std::string kind = req.value(QStringLiteral("kind")).toString().toStdString();
        if (kind.empty())
            if (const Node* node = g.node(id("id"))) kind = node->kind;
        if (req.value(QStringLiteral("show")).toBool(true)) showNodeKindHelp(ed, kind);
        return nodesDone({{"html", nodeKindHelpHtml(ed, kind)}});
    }
    if (op == u"close") {
        ed->close();
        return nodesDone();
    }
    // ---- the canvas (batch 22, card B)
    NodeCanvas* canvas = ed->canvas();
    auto idList = [&] {
        std::vector<NodeId> ids;
        for (const auto& v : req.value(QStringLiteral("ids")).toArray()) ids.push_back(NodeId(v.toVariant().toULongLong()));
        if (req.contains(QStringLiteral("id"))) ids.push_back(id("id"));
        return ids;
    };
    auto onOff = [&]() -> std::optional<bool> {
        if (!req.contains(QStringLiteral("on"))) return std::nullopt;
        return req.value(QStringLiteral("on")).toVariant().toBool();
    };
    auto atXY = [&]() -> std::optional<QPointF> {
        if (!req.contains(QStringLiteral("x"))) return std::nullopt;
        return QPointF(req.value(QStringLiteral("x")).toVariant().toDouble(), req.value(QStringLiteral("y")).toVariant().toDouble());
    };
    if (op == u"copy" || op == u"cut") {
        if (const auto ids = idList(); !ids.empty()) ed->selectNodes(ids);
        const QString text = canvas->selectionText();
        if (text.isEmpty()) return nodesFail(QStringLiteral("Nothing selected to copy."));
        canvas->copySelected(op == u"cut");
        settle();
        return nodesDone({{"text", text}});
    }
    if (op == u"paste" || op == u"duplicate") {
        std::vector<NodeId> added;
        if (op == u"duplicate") {
            if (const auto ids = idList(); !ids.empty()) ed->selectNodes(ids);
            added = canvas->duplicateSelected();
        } else {
            const QString text = req.contains(QStringLiteral("text")) ? req.value(QStringLiteral("text")).toString() : QApplication::clipboard()->text();
            const auto at = atXY();
            added = canvas->paste(text, at ? &*at : nullptr);
        }
        if (added.empty()) return nodesFail(QStringLiteral("Nothing pasted (no nodes selected, or the text is not a node graph)."));
        settle();
        QJsonObject r = describe();
        QJsonArray a;
        for (NodeId x : added) a.append(qint64(x));
        r["added"] = a;
        return r;
    }
    if (op == u"align") {
        static const std::map<QString, NodeCanvas::Arrange> modes = {
            {QStringLiteral("left"), NodeCanvas::Arrange::Left},       {QStringLiteral("right"), NodeCanvas::Arrange::Right},
            {QStringLiteral("top"), NodeCanvas::Arrange::Top},         {QStringLiteral("bottom"), NodeCanvas::Arrange::Bottom},
            {QStringLiteral("hspread"), NodeCanvas::Arrange::SpreadH}, {QStringLiteral("vspread"), NodeCanvas::Arrange::SpreadV},
            {QStringLiteral("tidy"), NodeCanvas::Arrange::Tidy}};
        const auto m = modes.find(req.value(QStringLiteral("mode")).toString());
        if (m == modes.end()) return nodesFail(QStringLiteral("mode is one of left right top bottom hspread vspread tidy."));
        if (!canvas->arrange(m->second, idList())) return nodesFail(QStringLiteral("Select two or more nodes (tidy: one or more, or none for all)."));
        return describe();
    }
    if (op == u"bypass" || op == u"collapse") {
        const auto ids = idList();
        if (ids.empty() && ed->selectedNodes().empty()) return nodesFail(QStringLiteral("Give id= or ids=, or select nodes."));
        if (op == u"bypass") canvas->setBypass(ids, onOff());
        else canvas->setCollapsed(ids, onOff());
        settle();
        return describe();
    }
    if (op == u"reroute") {
        // The link into to/in gets a reroute point at x, y (else half way along it).
        auto l = g.linkInto(id("to"), req.value(QStringLiteral("in")).toString().toStdString());
        if (!l) return nodesFail(QStringLiteral("No link into that input (to=<id> in=<input>)."));
        if (req.contains(QStringLiteral("from")))  // card 44F: one of several links into the input
            for (const Link& x : g.linksInto(l->to, l->in))
                if (x.from == id("from")) l = x;
        if (req.value(QStringLiteral("points")).isArray()) {  // card 44F: points=[[x,y],...]: dots along it, from its source
            std::vector<std::pair<double, double>> at;
            for (const auto& p : req.value(QStringLiteral("points")).toArray()) {
                const QJsonArray xy = p.toArray();
                if (xy.size() >= 2) at.emplace_back(xy[0].toDouble() - NodeItem::kRerouteWidth / 2, xy[1].toDouble() - NodeItem::kRerouteHeight / 2);
            }
            std::vector<NodeId> made;
            ed->edit(qtr("Add Reroute"), [&] { made = addDots(g, *l, at); });
            if (made.empty()) return nodesFail(QStringLiteral("Could not add the reroute points (points=[[x, y], ...])."));
            settle();
            QJsonObject res = describe();
            QJsonArray ids;
            for (NodeId r : made) ids.append(qint64(r));
            res["reroutes"] = ids;
            return res;
        }
        const Node* a = g.node(l->from);
        const Node* b = g.node(l->to);
        const QPointF at = atXY().value_or(QPointF((a->x + NodeItem::kWidth + b->x) / 2, (a->y + b->y) / 2 + 40));
        const NodeId r = canvas->addReroute(*l, at);
        if (!r) return nodesFail(QStringLiteral("Could not add a reroute point."));
        settle();
        QJsonObject res = describe();
        res["reroute"] = qint64(r);
        return res;
    }
    if (op == u"dissolve") {  // card 44F: ids= reroute points taken away, their wires kept
        std::vector<NodeId> ids;
        for (const auto& x : req.value(QStringLiteral("ids")).toArray()) ids.push_back(NodeId(x.toVariant().toULongLong()));
        if (req.contains(QStringLiteral("id"))) ids.push_back(id("id"));
        int done = 0;
        ed->edit(qtr("Remove Reroute"), [&] { done = dissolveDots(g, ids); });
        if (!done) return nodesFail(QStringLiteral("No reroute points among those ids."));
        settle();
        QJsonObject res = describe();
        res["dissolved"] = done;
        return res;
    }
    if (op == u"comment") {
        // A comment frame around ids (or the selection), or group=<id> to change one.
        const QString hex = req.value(QStringLiteral("colour")).toString();
        const unsigned colour = hex.startsWith(u'#') ? hex.mid(1).toUInt(nullptr, 16) : 0u;
        const QString name = req.value(QStringLiteral("name")).toString(QStringLiteral("Comment"));
        const QString note = req.value(QStringLiteral("note")).toString().replace(QStringLiteral("\\n"), QStringLiteral("\n"));
        const double size = req.value(QStringLiteral("size")).toVariant().toDouble();
        if (req.contains(QStringLiteral("group"))) {
            const int gid = req.value(QStringLiteral("group")).toVariant().toInt();
            bool ok = false;
            ed->edit(qtr("Edit Frame"), [&] { ok = g.setGroupLook(gid, name.toStdString(), note.toStdString(), colour, size); });
            return ok ? describe() : nodesFail(QStringLiteral("No such group."));
        }
        std::vector<NodeId> ids = idList();
        if (ids.empty()) ids = ed->selectedNodes();
        if (ids.empty()) return nodesFail(QStringLiteral("Give ids= or select nodes."));
        const int gid = canvas->frameNodes(ids, name, note, colour, size);
        if (!gid) return nodesFail(QStringLiteral("No such nodes."));
        QJsonObject res = describe();
        res["group"] = gid;
        return res;
    }
    if (op == u"snap" || op == u"minimap") {
        const bool on = onOff().value_or(op == u"snap" ? !canvas->snap() : !canvas->minimapShown());
        if (op == u"snap") canvas->setSnap(on);
        else canvas->setMinimapShown(on);
        return nodesDone({{"snap", canvas->snap()}, {"minimap", canvas->minimapShown()}});
    }
    if (op == u"image") {
        // Card NODEIMG (docs/commands/node_image_export.md): the graph as a picture, in full detail whatever the zoom:
        // path (default a temporary file), format png|svg|pdf, scale or width (PNG), scope all|selected|group:NAME (or
        // ids=[...]), margin. Waits for the compute first, so the values drawn are the results.
        settle();
        const QString fmtWord = req.value(QStringLiteral("format")).toString(
            QFileInfo(req.value(QStringLiteral("path")).toString()).suffix().isEmpty() ? QStringLiteral("png") : QFileInfo(req.value(QStringLiteral("path")).toString()).suffix());
        const auto fmt = nodeimg::formatFrom(fmtWord);
        if (!fmt) return nodesFail(QStringLiteral("image: format is png, svg or pdf (not \"%1\").").arg(fmtWord));
        nodeimg::Options o;
        o.format = *fmt;
        if (req.contains(QStringLiteral("scale"))) {
            o.scale = req.value(QStringLiteral("scale")).toDouble();
            if (!(o.scale > 0 && o.scale <= 8)) return nodesFail(QStringLiteral("image: scale is from 0.25 to 8 (1, 2 or 4 usually)."));
            o.scale = std::max(0.25, o.scale);
        }
        if (req.contains(QStringLiteral("width"))) {
            o.width = req.value(QStringLiteral("width")).toInt();
            if (o.width < 100 || o.width > 16000) return nodesFail(QStringLiteral("image: width is the picture's width in pixels, 100 to 16000."));
        }
        if (req.contains(QStringLiteral("margin"))) o.margin = std::clamp(req.value(QStringLiteral("margin")).toDouble(), 0.0, 400.0);
        const QString scope = req.value(QStringLiteral("scope")).toString(req.value(QStringLiteral("ids")).isArray() ? QStringLiteral("ids") : QStringLiteral("all")).trimmed();
        if (scope == u"all") o.scope.kind = NodeCanvas::ImageScope::All;
        else if (scope == u"selected") o.scope.kind = NodeCanvas::ImageScope::Selected;
        else if (scope.startsWith(QStringLiteral("group:"))) {
            o.scope.kind = NodeCanvas::ImageScope::Group;
            o.scope.group = scope.mid(6);
        } else if (scope == u"ids") {
            o.scope.kind = NodeCanvas::ImageScope::Ids;
            for (const auto& x : req.value(QStringLiteral("ids")).toArray()) o.scope.ids.push_back(NodeId(x.toVariant().toULongLong()));
        } else
            return nodesFail(QStringLiteral("image: scope is all, selected, group:NAME (a comment frame's title or number) or ids (with ids=[...])."));
        canvas->sync();
        const nodeimg::Result r = nodeimg::write(canvas, o, req.value(QStringLiteral("path")).toString());
        if (!r.ok) return nodesFail(QStringLiteral("image: %1.").arg(r.error));
        QJsonObject out{{"path", r.path}, {"format", nodeimg::suffixOf(o.format)}, {"nodes", r.nodes}};
        // Card 77H: the canvas rectangle the picture shows (x, y, width, height in canvas units): a node at canvas (x, y) is at
        // pixel ((x - source x) * scale, (y - source y) * scale), frames or not.
        out["source"] = QJsonArray{r.source.x(), r.source.y(), r.source.width(), r.source.height()};
        if (o.format == nodeimg::Format::Png) {
            out["width"] = r.size.width();
            out["height"] = r.size.height();
            out["scale"] = r.scale;
            if (req.value(QStringLiteral("inline")).toBool(true)) {
                QFile f(r.path);
                if (f.open(QIODevice::ReadOnly)) out["png"] = QString::fromLatin1(f.readAll().toBase64());
            }
        } else {
            out["width_pt"] = r.size.width();
            out["height_pt"] = r.size.height();
        }
        if (!r.notes.isEmpty()) out["notes"] = QJsonArray::fromStringList(r.notes);
        if (waitedOut) out["still_computing"] = true;
        return nodesDone(out);
    }
    if (op == u"view") {  // mode=all|selection|home
        const QString mode = req.value(QStringLiteral("mode")).toString(QStringLiteral("all"));
        // Card 41A: zoom=<factor> (0.05 to 4) about the view's centre (as the levels of detail are looked at).
        if (req.contains(QStringLiteral("zoom"))) {
            const double z = req.value(QStringLiteral("zoom")).toDouble();
            if (!(z >= 0.05 && z <= 4)) return nodesFail(QStringLiteral("zoom is a factor from 0.05 to 4 (1 = 100%)."));
            const QPointF c = canvas->viewCentre();
            canvas->resetTransform();
            canvas->scale(z, z);
            canvas->centerOn(c);
            return nodesDone({{"zoom", canvas->transform().m11()}});
        }
        if (mode == u"selection") canvas->frameSelection();
        else if (mode == u"home") canvas->resetZoom();
        else canvas->fitAll();
        return nodesDone({{"zoom", canvas->transform().m11()}});
    }
    if (op == u"quickadd" || op == u"wiredrop") {
        // The floating search at x, y; wiredrop: as if a wire from from/out (or to/in) was let go there. text= types in
        // it; choose=<row> picks a row (else it stays open, for a screenshot).
        const QPointF at = atXY().value_or(canvas->viewCentre());
        std::optional<NodeCanvas::WireEnd> wire;
        if (op == u"wiredrop") {
            const bool fromInput = !req.contains(QStringLiteral("from"));
            const NodeId n = fromInput ? id("to") : id("from");
            const NodeKind* k = g.kindOf(n);
            const std::string port = req.value(fromInput ? QStringLiteral("in") : QStringLiteral("out")).toString().toStdString();
            const int i = !k ? -1 : fromInput ? k->inputIndex(port) : k->outputIndex(port);
            if (i < 0) return nodesFail(QStringLiteral("No such node or port (from=<id> out=<output>, or to=<id> in=<input>)."));
            wire = NodeCanvas::WireEnd{n, fromInput, i};
        }
        ed->show();
        ed->raise();
        canvas->showQuickAdd(at, wire);
        if (req.contains(QStringLiteral("text"))) canvas->quickAdd()->setText(req.value(QStringLiteral("text")).toString());
        QJsonArray rows;
        for (const QString& r : canvas->quickAdd()->rows()) rows.append(r);
        if (req.contains(QStringLiteral("choose"))) {
            const size_t before = g.nodes().size();
            canvas->quickAdd()->accept(req.value(QStringLiteral("choose")).toVariant().toInt());
            settle();
            if (g.nodes().size() == before) return nodesFail(QStringLiteral("Nothing added."));
        }
        QJsonObject r = describe();
        r["rows"] = rows;
        return r;
    }
    if (op == u"tip") {  // what hovering shows: the link into to/in, and that input port
        const NodeId n = id("to");
        const NodeKind* k = g.kindOf(n);
        const std::string in = req.value(QStringLiteral("in")).toString().toStdString();
        const int i = k ? k->inputIndex(in) : -1;
        if (i < 0) return nodesFail(QStringLiteral("No such node or input (to=<id> in=<input>)."));
        settle();
        QJsonObject r{{"port", canvas->portTip(n, true, i)}};
        if (const auto l = g.linkInto(n, in)) r["link"] = canvas->linkTip(*l);
        return nodesDone(r);
    }
    // ---- batch 23 (card G): subnets, saved subnet nodes, value fields on nodes, background computing
    if (op == u"subnet") {  // ids= (else the selection) name=: packs them into a subnet
        const auto ids = idList();
        const NodeId made = ed->makeSubnet(ids, req.value(QStringLiteral("name")).toString());
        if (!made) return nodesFail(QStringLiteral("Nothing to pack (ids=, or select nodes)."));
        // Card 38A: loop=true packs them into a Loop (computed again and again; same-named ports carry a state).
        if (req.value(QStringLiteral("loop")).toBool()) ed->edit(qtr("Make Loop"), [&] { setLoop(g, made, true); });
        // Card 43C: block=loop|foreach|branch (a For Each runs it once per piece, a Branch one side of it).
        if (req.contains(QStringLiteral("block"))) {
            const auto b = readBlock(req.value(QStringLiteral("block")).toString().toStdString());
            if (!b) return nodesFail(QStringLiteral("block= is subnet, loop, foreach or branch (the nodes were packed into a subnet %1).").arg(qint64(made)));
            if (*b != Block::Subnet) ed->edit(qtr("Make Into"), [&] { setBlock(g, made, *b); });
        }
        settle();
        QJsonObject r = describe();
        r["subnet"] = qint64(made);
        return r;
    }
    if (op == u"explode") {
        const auto added = ed->explodeSubnet(id("id"));
        if (added.empty()) return nodesFail(QStringLiteral("Not a subnet (a saved node is unlocked first)."));
        settle();
        QJsonObject r = describe();
        QJsonArray a;
        for (NodeId x : added) a.append(qint64(x));
        r["added"] = a;
        return r;
    }
    if (op == u"enter") {
        if (!ed->enterSubnet(id("id"))) return nodesFail(QStringLiteral("Not a subnet or saved node."));
        settle();
        return describe();
    }
    if (op == u"exit") {  // levels= (default 1; a large number: to the top)
        ed->exitSubnet(req.contains(QStringLiteral("levels")) ? req.value(QStringLiteral("levels")).toVariant().toInt() : 1);
        settle();
        return describe();
    }
    if (op == u"rename") {  // id= name= (the subnet), or id= side=in|out from= to= (a port), or id= to= on a Subnet Input/Output
        const NodeId n = id("id");
        bool ok;
        if (req.contains(QStringLiteral("from")))
            ok = ed->renameSubnetPort(n, req.value(QStringLiteral("side")).toString() == u"out", req.value(QStringLiteral("from")).toString(),
                                      req.value(QStringLiteral("to")).toString());
        else if (const Node* node = ed->graph().node(n); node && isSubnetIo(*node))
            ok = ed->renameSubnetIo(n, req.value(QStringLiteral("to")).toString());
        else ok = ed->renameNode(n, req.value(req.contains(QStringLiteral("name")) ? QStringLiteral("name") : QStringLiteral("title")).toString());  // card 77H: any node
        settle();
        return ok ? describe() : nodesFail(QStringLiteral("Could not rename (see the editor's status line)."));
    }
    if (op == u"asset") {  // id= name= category= description= colour=#rrggbb version= use=true: Save as My Node
        NodeEditorWindow::AssetInfo info;
        info.name = req.value(QStringLiteral("name")).toString();
        info.category = req.value(QStringLiteral("category")).toString();
        info.description = req.value(QStringLiteral("description")).toString();
        const QString hex = req.value(QStringLiteral("colour")).toString();
        info.colour = hex.startsWith(u'#') ? hex.mid(1).toUInt(nullptr, 16) : 0u;
        info.version = req.value(QStringLiteral("version")).toVariant().toInt();
        // Card 44F: expose=[{node, port, name, label, group, description, min, max, default, decimals}] (node: an id or a name
        // inside); expose=[] none; not given: the ones it had.
        if (req.contains(QStringLiteral("expose"))) {
            info.paramsGiven = true;
            Graph inner;
            std::string w;
            if (!innerGraphOf(g, id("id"), inner, &w)) return nodesFail(QString::fromStdString(w));
            for (const auto& x : req.value(QStringLiteral("expose")).toArray()) {
                const QJsonObject e = x.toObject();
                AssetParam p;
                const QJsonValue nv = e.value(QStringLiteral("node"));
                p.node = findNamedNode(inner, nv.isString() ? nv.toString().toStdString() : std::to_string(nv.toVariant().toLongLong()), &w);
                if (!p.node) return nodesFail(QStringLiteral("expose: no node %1 inside%2").arg(nv.toVariant().toString(), w.empty() ? QString() : QStringLiteral(" (") + QString::fromStdString(w) + u')'));
                p.port = e.value(QStringLiteral("port")).toString().toStdString();
                p.name = e.value(QStringLiteral("name")).toString().toStdString();
                p.label = e.value(QStringLiteral("label")).toString().toStdString();
                p.group = e.value(QStringLiteral("group")).toString().toStdString();
                p.description = e.value(QStringLiteral("description")).toString().toStdString();
                if (e.contains(QStringLiteral("min")) && e.contains(QStringLiteral("max"))) {
                    p.ranged = true;
                    p.min = e.value(QStringLiteral("min")).toDouble();
                    p.max = e.value(QStringLiteral("max")).toDouble();
                }
                p.decimals = e.value(QStringLiteral("decimals")).toInt(-1);
                const QJsonValue d = e.value(QStringLiteral("default"));
                QStringList texts;
                if (d.isArray())
                    for (const auto& v : d.toArray()) texts << v.toVariant().toString();
                else if (!d.isUndefined() && !d.isNull())
                    texts = d.toVariant().toString().split(u';', Qt::SkipEmptyParts);
                for (const QString& t : texts) p.defaults.push_back(readInput(t.trimmed().toStdString()));
                info.params.push_back(std::move(p));
            }
        }
        QString error;
        const QString key = ed->saveAsAsset(id("id"), info, req.value(QStringLiteral("use")).toVariant().toString() != u"false", &error);
        if (key.isEmpty()) return nodesFail(error);
        settle();
        QJsonObject r = describe();
        r["key"] = key;
        if (const auto a = assetOf(key.toStdString())) {
            r["version"] = a->version;
            QJsonArray ps;  // card 44F: its parameters, as describe_node gives them
            for (const AssetParam& p : a->params) ps.append(QString::fromStdString(p.name));
            if (!ps.isEmpty()) r["parameters"] = ps;
        }
        return r;
    }
    if (op == u"assetparams") {  // card 44F: id= (a subnet): the inputs inside that can be its parameters
        Graph inner;
        std::string w;
        if (!innerGraphOf(g, id("id"), inner, &w)) return nodesFail(QString::fromStdString(w));
        QJsonArray rows;
        for (const AssetParam& p : assetParamCandidates(inner)) {
            QJsonObject o{{"node", qint64(p.node)}, {"port", QString::fromStdString(p.port)}, {"name", QString::fromStdString(p.name)},
                          {"type", QString::fromLatin1(typeName(p.type))}};
            if (const Node* n = inner.node(p.node)) o["node_kind"] = QString::fromStdString(n->kind);
            QStringList d;
            for (const Value& v : p.defaults) d << QString::fromStdString(toText(v));
            o["default"] = d.join(QStringLiteral("; "));
            if (p.ranged) o["min"] = p.min, o["max"] = p.max;
            rows.append(o);
        }
        return {{"ok", true}, {"candidates", rows},
                {"note", QStringLiteral("Save with nodes op=asset id=<subnet> name=... expose=[{\"node\": <node>, \"port\": \"...\", \"label\": ..., "
                                        "\"group\": ..., \"description\": ..., \"min\": ..., \"max\": ..., \"default\": ...}] in the order the panel shows them.")}};
    }
    if (op == u"assetupdate") {  // card 44F: id= / ids= / none (every stale node here): to the latest version of its kind
        std::vector<NodeId> ids;
        for (const auto& x : req.value(QStringLiteral("ids")).toArray()) ids.push_back(NodeId(x.toVariant().toULongLong()));
        if (req.contains(QStringLiteral("id"))) ids.push_back(id("id"));
        if (ids.empty())
            for (const StaleAsset& s : staleAssetNodes(g)) ids.push_back(s.id);
        const int done = ed->updateAssetNodes(ids);
        settle();
        QJsonObject r = describe();
        r["updated"] = done;
        return r;
    }
    if (op == u"unlock") {
        if (!ed->unlockAsset(id("id"))) return nodesFail(QStringLiteral("Not a saved node."));
        settle();
        return describe();
    }
    if (op == u"field" || op == u"scrub") {
        // The value field on a node, used with the mouse: field types text= into it (as a click and typing, then Enter);
        // scrub drags it dx= pixels (shift=true: finer).
        const NodeId n = id("id");
        const NodeKind* k = ed->graph().kindOf(n);
        const int i = k ? k->inputIndex(req.value(QStringLiteral("in")).toString().toStdString()) : -1;
        NodeItem* item = canvas->item(n);
        const auto field = item && i >= 0 ? item->inlineField(i) : std::nullopt;
        if (!field) return nodesFail(QStringLiteral("No value field there (id=<node> in=<input not linked>)."));
        ed->show();
        ed->raise();
        QApplication::processEvents();
        const QPoint at = canvas->mapFromScene(item->mapToScene(field->center()));
        QWidget* vp = canvas->viewport();
        auto send = [&](QEvent::Type t, QPoint p, Qt::MouseButton b, Qt::MouseButtons held, Qt::KeyboardModifiers m) {
            QMouseEvent e(t, QPointF(p), QPointF(vp->mapToGlobal(p)), b, held, m);
            QApplication::sendEvent(vp, &e);
        };
        const Qt::KeyboardModifiers mods = req.value(QStringLiteral("shift")).toVariant().toBool() ? Qt::ShiftModifier : Qt::NoModifier;
        if (op == u"scrub") {
            const int dx = req.value(QStringLiteral("dx")).toVariant().toInt();
            send(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton, mods);
            for (int s = 1; s <= 8; ++s) send(QEvent::MouseMove, at + QPoint(dx * s / 8, 0), Qt::NoButton, Qt::LeftButton, mods);
            send(QEvent::MouseButtonRelease, at + QPoint(dx, 0), Qt::LeftButton, Qt::NoButton, mods);
        } else {
            send(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            send(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            for (int s = 0; s < 5 && !canvas->inlineEditor(); ++s) QApplication::processEvents();
            if (req.contains(QStringLiteral("text"))) {
                QLineEdit* e = canvas->inlineEditor();
                if (!e) return nodesFail(QStringLiteral("The field did not open (a yes/no is ticked by the click)."));
                e->setText(req.value(QStringLiteral("text")).toString());
                if (req.value(QStringLiteral("enter")).toBool(true)) emit e->returnPressed();
            }
        }
        settle();
        QJsonObject r = describe();
        r["editorOpen"] = canvas->inlineEditor() != nullptr;
        return r;
    }
    if (op == u"evolve" || op == u"live") {  // batch 24 card N: run the solver and wait; press, tick, release, play
        QJsonObject r = nodeInputsRequest(ed, op, req);
        if (!r.value(QStringLiteral("ok")).toBool()) return r;
        settle();
        QJsonObject d = describe();
        for (auto it = r.begin(); it != r.end(); ++it) d[it.key()] = it.value();
        return d;
    }
    if (op == u"profile") {
        // Card 40I (docs/commands/batch40_plan.md): how long the latest pass took and which nodes were slowest, read from
        // the nodes' own times (NodeState::ms). "node_ms" is the computed nodes' times together, "wall_ms" the pass by the
        // clock: much more by the clock means the time went between nodes (the evaluator), not into them.
        if (req.value(QStringLiteral("wait")).toBool(true)) settle();
        const int top = std::clamp(req.value(QStringLiteral("top")).toInt(20), 1, 500);
        const NodeEditorWindow::Profile p = ed->profile(size_t(top));
        auto round = [](double x, int places) {
            const double f = std::pow(10.0, places);
            return std::round(x * f) / f;
        };
        QJsonArray rows;
        for (const auto& r : p.rows) {
            QJsonObject o{{"id", qint64(r.id)},       {"kind", QString::fromStdString(r.kind)}, {"name", r.name},
                          {"ms", round(r.ms, r.ms < 10 ? 3 : 1)}, {"percent", round(100 * r.share, 1)}, {"items", qint64(r.items)}};
            if (!r.path.empty()) {
                QJsonArray ids;
                for (NodeId x : r.path) ids.append(qint64(x));
                o["subnet"] = r.where;
                o["subnet_ids"] = ids;
            }
            if (!r.fresh) o["earlier_pass"] = true;
            rows.append(o);
        }
        QJsonObject r{{"pass_nodes", p.passNodes},
                      {"node_ms", round(p.passMs, 1)},
                      {"wall_ms", round(p.wallMs, 1)},
                      {"between_nodes_ms", round(std::max(0.0, p.wallMs - p.passMs), 1)},
                      {"graph_ms", round(p.graphMs, 1)},
                      {"nodes_timed", p.nodes},
                      {"nodes", rows}};  // slowest first; "nodes" so MCP lists them one a line
        if (p.computing) r["computing"] = true;
        QString note;
        if (!p.any) note = QStringLiteral("Nothing computed yet.");
        else if (p.passNodes == 0) note = QStringLiteral("The latest pass computed no node: every time is from an earlier pass (earlier_pass).");
        else if (p.wallMs > 2 * p.passMs && p.wallMs - p.passMs > 200)
            note = QStringLiteral("Most of the pass went between nodes (the evaluator: ordering, matching, copying), not into them; "
                                  "a faster node will not help much.");
        else note = QStringLiteral("The time is in the nodes: start with the slowest (percent is of the whole graph's latest times).");
        r["note"] = note;
        return nodesDone(r);
    }
    if (op == u"find" || op == u"problems") {
        // Card 40J (docs/commands/batch40_plan.md): nodes found by words (inside subnets too, with their path), and every
        // node that failed or warns, upstream first, each with its reasons and the nodes feeding it.
        if (req.value(QStringLiteral("wait")).toBool(true)) settle();
        auto pathJson = [](const NodeEditorWindow::FoundNode& f, QJsonObject& o) {
            if (f.path.empty()) return;
            QJsonArray ids;
            for (NodeId x : f.path) ids.append(qint64(x));
            o["subnet"] = f.where;
            o["subnet_ids"] = ids;
        };
        auto idsJson = [](const std::vector<NodeId>& v) {
            QJsonArray a;
            for (NodeId x : v) a.append(qint64(x));
            return a;
        };
        if (op == u"find") {
            const QString q = req.value(QStringLiteral("query")).toString(req.value(QStringLiteral("filter")).toString()).trimmed();
            if (q.isEmpty()) return nodesFail(QStringLiteral("find needs query= (words to look for: a name, kind, value or id)."));
            const int limit = std::clamp(req.value(QStringLiteral("limit")).toInt(50), 1, 1000);
            const auto all = ed->findNodes(q, 0);
            QJsonArray rows;
            for (size_t i = 0; i < all.size() && int(i) < limit; ++i) {
                QJsonObject o{{"id", qint64(all[i].id)}, {"kind", QString::fromStdString(all[i].kind)}, {"name", all[i].name}};
                pathJson(all[i], o);
                rows.append(o);
            }
            QJsonObject r{{"query", q}, {"found", int(all.size())}, {"nodes", rows}};
            if (req.value(QStringLiteral("show")).toBool()) ed->showFind(q);  // card 41A: the find box over the canvas, as Cmd+F
            if (int(all.size()) > limit) r["more"] = int(all.size()) - limit;
            if (all.empty()) r["note"] = QStringLiteral("Nothing matches every word (names in English or Chinese, kind keys, ids, input values).");
            if (waitedOut) r["computing"] = true;
            return nodesDone(r);
        }
        const auto list = ed->problems(false);
        QJsonArray rows;
        for (const auto& p : list) {
            QJsonObject o{{"id", qint64(p.node.id)},
                          {"kind", QString::fromStdString(p.node.kind)},
                          {"name", p.node.name},
                          {"level", p.level == 2 ? QStringLiteral("error") : QStringLiteral("warning")}};
            QJsonArray why;
            for (const QString& w : p.reasons) why.append(w);
            o["reasons"] = why;
            o["upstream"] = idsJson(p.upstream);
            if (!p.upstreamProblems.empty()) o["upstream_problems"] = idsJson(p.upstreamProblems);
            pathJson(p.node, o);
            rows.append(o);
        }
        const auto c = ed->problemCount();
        QJsonObject r{{"errors", c.errors}, {"warnings", c.warnings}, {"nodes", rows}};
        if (list.empty()) r["note"] = QStringLiteral("No node failed or warns.");
        else
            r["note"] = QStringLiteral("Upstream first: a node comes after the nodes it takes input from (a subnet's inside before the "
                                       "subnet). Fix the first ones first: upstream_problems are problems feeding this one, often "
                                       "its cause.");
        if (waitedOut) r["computing"] = true;
        return nodesDone(r);
    }
    if (op == u"data" || op == u"watch") {
        // Card 40K (docs/commands/batch40_plan.md): a whole output (or what an input receives) read page by page, every
        // item as it is; and a watch's bubble put on a port (or taken off) so the user sees where the AI looks.
        const NodeId nid = id("id");
        const Node* n = g.node(nid);
        const NodeKind* k = g.kindOf(nid);
        if (!n || !k) return nodesFail(QStringLiteral("%1 needs id= (a node of the graph shown: state lists them).").arg(op));
        const QString side = req.value(QStringLiteral("side")).toString(QStringLiteral("out")).trimmed().toLower();
        if (side != u"out" && side != u"in") return nodesFail(QStringLiteral("side is out (an output, the default) or in (an input)."));
        const bool input = side == u"in";
        const std::vector<Port>& ports = input ? k->inputs : k->outputs;
        std::string port = req.value(QStringLiteral("port")).toString().toStdString();
        if (port.empty() && ports.size() == 1) port = ports[0].name;
        if (std::none_of(ports.begin(), ports.end(), [&](const Port& p) { return p.name == port; })) {
            QStringList names;
            for (const Port& p : ports) names << QString::fromStdString(p.name);
            return nodesFail(QStringLiteral("%1 (%2) has no %3 \"%4\"; its %3s: %5.")
                                 .arg(QString::fromStdString(k->name), QString::number(qint64(nid)), input ? QStringLiteral("input") : QStringLiteral("output"),
                                      QString::fromStdString(port), names.join(QStringLiteral(", "))));
        }
        if (op == u"watch") {
            const bool on = req.value(QStringLiteral("on")).toBool(true);
            QString why;
            if (!ed->setWatch(nid, input, port, on, &why)) return nodesFail(why);
            QJsonObject r{{"id", qint64(nid)}, {"port", QString::fromStdString(port)}, {"side", side}, {"watching", on},
                          {"watches", ed->watchCount()}, {"max", NodeEditorWindow::kMaxWatches}};
            r["note"] = on ? QStringLiteral("A bubble beside the port shows its value on the canvas; data id port reads all of it.")
                           : QStringLiteral("No longer watched.");
            return nodesDone(r);
        }
        if (req.value(QStringLiteral("wait")).toBool(true)) settle();
        const qint64 offset = std::max<qint64>(0, qint64(req.value(QStringLiteral("offset")).toDouble(0)));
        const qint64 count = std::clamp<qint64>(qint64(req.value(QStringLiteral("count")).toDouble(100)), 1, 500);
        Tree keep;
        const Tree* t = nodewatch::treeAt(g, nid, input, port, keep);
        QJsonObject r{{"id", qint64(nid)}, {"kind", QString::fromStdString(n->kind)}, {"port", QString::fromStdString(port)}, {"side", side}};
        if (!t) {
            const NodeState* st = g.state(nid);
            r["items"] = 0;
            r["computed"] = false;
            r["note"] = st && !st->error.empty() ? QStringLiteral("The node failed: %1").arg(QString::fromStdString(st->error))
                                                 : QStringLiteral("Not computed yet (or the node feeding it is not): ask again when it is.");
            if (waitedOut) r["computing"] = true;
            return nodesDone(r);
        }
        // Geometry that came from the model (Pick from Model ...) says the model object it is: its id as get_object takes it.
        std::unordered_map<const ON_Geometry*, dn::ObjectId> byGeometry;
        bool indexed = false;
        auto modelId = [&](const ON_Geometry& geo) -> std::optional<dn::ObjectId> {
            if (const auto a = dn::nodes::model::attrsOf(geo); a.uuid) {
                const ON_UUID u = ON_UuidFromString(a.uuid->c_str());
                if (u != ON_nil_uuid)
                    if (const dn::Object* o = m_doc.findUuid(u)) return o->id;
            }
            if (!indexed) {
                indexed = true;
                for (const dn::Object& o : m_doc.objects())
                    if (o.geometry) byGeometry[o.geometry.get()] = o.id;
            }
            const auto it = byGeometry.find(&geo);
            if (it != byGeometry.end()) return it->second;
            return std::nullopt;
        };
        auto xyz = [](const ON_3dPoint& p) { return QJsonArray{p.x, p.y, p.z}; };
        auto itemJson = [&](const Value& v) -> QJsonValue {
            if (const double* x = v.asNumber()) return *x;
            if (const long long* x = v.asInteger()) return qint64(*x);
            if (const bool* x = v.asBoolean()) return *x;
            if (const std::string* x = v.asText()) return QString::fromStdString(*x);
            if (const ON_3dPoint* x = v.asPoint()) return xyz(*x);
            if (const ON_3dVector* x = v.asVector()) return xyz(ON_3dPoint(*x));
            if (const ON_Plane* x = v.asPlane())
                return QJsonObject{{"plane", QJsonObject{{"origin", xyz(x->origin)}, {"x", xyz(ON_3dPoint(x->xaxis))}, {"y", xyz(ON_3dPoint(x->yaxis))},
                                                          {"z", xyz(ON_3dPoint(x->zaxis))}}}};
            if (const ON_Color* x = v.asColour()) return QString::fromStdString(colourText(*x));
            if (const auto* gp = v.asGeometry(); gp && *gp) {
                QJsonObject o{{"geometry", QString::fromStdString(geometryKind(**gp))}};
                const ON_BoundingBox b = (*gp)->BoundingBox();
                if (b.IsValid()) {
                    o["bbox"] = QJsonArray{xyz(b.m_min), xyz(b.m_max)};
                    const ON_3dVector d = b.Diagonal();
                    o["size"] = QJsonArray{d.x, d.y, d.z};
                }
                if (const auto oid = modelId(**gp)) o["id"] = qint64(*oid);
                else o["in_model"] = false;
                if (const auto at = dn::nodes::attr::attributesOf(*gp); at && !at->empty()) {  // card 43A: data attributes=true reads them
                    QJsonArray names;
                    for (const auto& c : at->columns) names.append(QString::fromStdString(c->name));
                    o["attributes"] = names;
                }
                return o;
            }
            return QJsonValue::Null;
        };
        // Card 43A (docs/commands/nodes_attributes.md): attributes=true (or domain=) reads the attributes of one geometry of
        // the output (item=, 0 first) page by page: one row per element of the domain, with every attribute of it.
        if (req.contains(QStringLiteral("attributes")) || req.contains(QStringLiteral("domain"))) {
            namespace at = dn::nodes::attr;
            const Data all = t->flatten();
            std::vector<std::shared_ptr<const ON_Geometry>> geoms;
            for (const Value& v : all)
                if (const auto* gp = v.asGeometry(); gp && *gp) geoms.push_back(*gp);
            const qint64 item = std::max<qint64>(0, qint64(req.value(QStringLiteral("item")).toDouble(0)));
            r["geometries"] = qint64(geoms.size());
            if (item >= qint64(geoms.size())) {
                r["note"] = geoms.empty() ? QStringLiteral("This port gives no geometry.") : QStringLiteral("item is 0 to %1.").arg(geoms.size() - 1);
                return nodesDone(r);
            }
            const auto geo = geoms[size_t(item)];
            const at::AttrPtr attrs = at::attributesOf(geo);
            r["item"] = item;
            r["geometry"] = QString::fromStdString(geometryKind(*geo));
            QJsonObject counts;
            for (at::Domain d : {at::Domain::Point, at::Domain::Vertex, at::Domain::Face, at::Domain::Edge, at::Domain::Detail})
                if (const size_t c = at::elementCount(*geo, d)) counts[QString::fromLatin1(at::domainWord(d))] = qint64(c);
            r["elements"] = counts;
            QJsonArray list;
            if (attrs)
                for (const at::ColumnPtr& c : attrs->columns) {
                    QJsonObject o{{"name", QString::fromStdString(c->name)}, {"domain", QString::fromLatin1(at::domainWord(c->domain))},
                                  {"type", QString::fromLatin1(at::typeWord(c->type))}};
                    if (c->isGroup()) o["members"] = qint64(std::count(c->flag.begin(), c->flag.end(), 1));
                    list.append(o);
                }
            r["attributes"] = list;
            std::optional<at::Domain> dom = at::readDomain(req.value(QStringLiteral("domain")).toString().toStdString());
            if (!dom && attrs && !attrs->columns.empty()) dom = attrs->columns.front()->domain;
            if (!dom) dom = at::Domain::Point;
            const QString groupName = req.value(QStringLiteral("in_group")).toString();
            const at::Column* grp = attrs && !groupName.isEmpty() ? attrs->find(groupName.toStdString()) : nullptr;
            if (!groupName.isEmpty() && (!grp || !grp->isGroup() || grp->domain != *dom))
                return nodesFail(QStringLiteral("There is no %1 group \"%2\" on this geometry (attributes lists its groups).").arg(QString::fromLatin1(at::domainWord(*dom)), groupName));
            const size_t n = at::elementCount(*geo, *dom);
            std::vector<const at::Column*> cols;
            if (attrs)
                for (const at::ColumnPtr& c : attrs->columns)
                    if (c->domain == *dom && c->size() == n) cols.push_back(c.get());
            QJsonArray rows;
            qint64 seen = 0, given = 0, next = -1;
            for (size_t e = 0; e < n; ++e) {
                if (grp && !grp->flag[e]) continue;
                if (seen++ < offset) continue;
                if (given >= count) {
                    next = seen - 1;
                    break;
                }
                QJsonObject row{{"index", qint64(e)}};
                for (const at::Column* c : cols) row[QString::fromStdString(c->name)] = itemJson(c->value(e));
                rows.append(row);
                ++given;
            }
            r["domain"] = QString::fromLatin1(at::domainWord(*dom));
            r["rows"] = rows;
            r["offset"] = offset;
            r["count"] = given;
            if (next >= 0) r["next_offset"] = next;
            else r["done"] = true;
            if (!attrs || attrs->empty()) r["note"] = QStringLiteral("This geometry carries no attributes (rows list its elements only).");
            if (waitedOut) r["computing"] = true;
            return nodesDone(r);
        }
        const qint64 total = qint64(t->count());
        QJsonArray branches;
        qint64 at = 0, given = 0;
        for (const Branch& b : t->branches) {
            const qint64 size = qint64(b.items.size());
            if (at + size > offset && given < count) {
                const qint64 from = std::max<qint64>(0, offset - at);
                QJsonArray values;
                for (qint64 i = from; i < size && given < count; ++i, ++given) values.append(itemJson(b.items[size_t(i)]));
                branches.append(QJsonObject{{"path", QString::fromStdString(pathText(b.path))}, {"items", size}, {"from", from}, {"values", values}});
            }
            at += size;
            if (given >= count) break;
        }
        Type type = input ? k->inputs[size_t(k->inputIndex(port))].type : k->outputs[size_t(k->outputIndex(port))].type;
        for (const Branch& b : t->branches)
            if (const auto it = std::find_if(b.items.begin(), b.items.end(), [](const Value& v) { return !v.empty(); }); it != b.items.end()) {
                type = it->type();
                break;
            }
        r["type"] = QString::fromLatin1(typeName(type));
        r["items"] = total;
        r["branch_count"] = int(t->branches.size());
        r["offset"] = offset;
        r["count"] = given;
        r["branches"] = branches;
        if (offset + given < total) r["next_offset"] = offset + given;
        else r["done"] = true;
        r["note"] = QStringLiteral("Items in order, branch after branch (offset counts across branches); each branch says its path, size and "
                                   "the place in it of its first item here. Geometry: kind, bbox [min, max], size, and id when it is a "
                                   "model object (get_object id). At most 500 a page: ask again with offset=next_offset.") +
                    (input ? QStringLiteral(" side=in: what the input receives, before its own modifiers.") : QString());
        if (waitedOut) r["computing"] = true;
        return nodesDone(r);
    }
    if (op == u"progress") {  // not waiting: whether it computes, how far, and how long this answer took the window
        QJsonObject r{{"computing", ed->computing()}, {"progress", ed->computeProgress()}, {"windowThread", ed->runningOnWindowThread()}};
        return nodesDone(r);
    }
    return nodesFail(QStringLiteral("Unknown op %1: open state kinds add set connect disconnect remove move preview select group modifier pick "
                                    "undo redo bake save load stop close copy cut paste duplicate align bypass collapse reroute comment "
                                    "snap minimap view quickadd wiredrop tip script prop sources help subnet explode enter exit rename asset "
                                    "unlock field scrub progress profile find problems data watch physics evolve live cancel limits.").arg(op));
}
