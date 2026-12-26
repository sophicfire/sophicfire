// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 21, nodes card (docs/commands/nodes.md): the NodeEditor window. A canvas of nodes and links (add, move,
// connect, disconnect, box-select, zoom, pan, group), a search box to add nodes by English or Chinese name, a side panel
// to edit the selected node's inputs, and the graph's own undo. The graph lives in core/nodes. Batch 23: the graph is
// computed on a thread of its own (a copy of it), so the window stays responsive and Stop works; results come back to
// this thread node by node, nodes that need the model run on this thread; subnets are entered with a path bar above
// the canvas.

#include <QPointer>
#include <QIcon>
#include <QPointF>
#include <QTransform>
#include <QMainWindow>
#include <QStringList>
#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <thread>
#include <unordered_map>

#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/Subnet.h"  // card 44F: a saved node's parameters
#include "core/Assets.h"  // card 71E: node group assets

class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QScrollArea;
class QTimer;
class QAction;
class NodeCanvas;
class NodePointPickController;
class NodeAttributeTable;
class NodeInspector;
class NodeLibrary;
class QDockWidget;

class NodeEditorWindow : public QMainWindow {
    Q_OBJECT
public:
    struct Hooks {
        std::function<const dn::Document&()> model;
        std::function<std::vector<dn::ObjectId>()> modelSelection;
        // Card 37A: selects these objects in the model (Select in Model on a Pick from Model node). May be empty.
        std::function<void(const std::vector<dn::ObjectId>&)> selectInModel;
        std::function<void(const std::string& json)> graphChanged;  // the graph's text, to keep in the document
        // Card NODEDRAG: the graph changed but its text waits (a value being dragged): `flush` brings it up to date (it
        // calls graphChanged) and is to be called before the document's text is read; a null `flush`: nothing waits.
        std::function<void(std::function<void()> flush)> graphTextPending;
        std::function<void()> previewChanged;                       // results or the selection changed
        // Card NODEOPT (docs/commands/node_benchmark.md, 2026-12-23): called on the computing thread, not the window's,
        // with the geometry a previewed node has just given, before the window is told of the result: whoever draws
        // the preview makes there what takes long (the display meshes), so the window's thread finds it made. Must be
        // safe to call from any thread. May be empty.
        std::function<void(const std::vector<std::shared_ptr<const ON_Geometry>>& results)> warmPreview;
        std::function<void(const QString&)> say;                    // a line for the command history
        // Card 71D: after an edit made with an undo step (its name), for the "All actions" recorder. May be empty.
        std::function<void(const QString& step)> edited;
        std::function<int(const std::vector<dn::nodes::NodeId>&)> bake;
        // Card 38B: a bake onto a layer (a full name, made when missing; empty: the current one) in a colour (none: by
        // layer). May be empty.
        std::function<int(const std::vector<dn::nodes::NodeId>&, const std::string& layer, std::optional<ON_Color> colour)> bakeTo;
        // Card 51C: geometry baked into the model as design options of a group (one option a name, its note, its
        // geometry), one undo step; how many options were made. May be empty.
        struct OptionBake {
            std::string name, note;
            std::vector<std::shared_ptr<const ON_Geometry>> geometry;
        };
        std::function<int(const std::string& group, const std::vector<OptionBake>& options)> saveOptions;
        // The words a menu shows for a command ("Extrude Curve"), translated by the interface's language when shown.
        std::function<QString(const std::string& registryId)> commandLabel;
        // A command's toolbar icon (the node library's rows).
        std::function<QIcon(const std::string& registryId)> commandIcon;
        // The menus leading to a command, top first, in English ({"Surface", "Extrude Curve", "Straight"}).
        std::function<QStringList(const std::string& registryId)> commandMenuPath;
        // Card 71F: the toolbar's Save as Tool... (the graph made a command of its own: the window asks how). May be empty.
        std::function<void()> saveAsTool;
        // Card 72A: the toolbar's Window... (the graph's own window, core/NodeUi.h). May be empty.
        std::function<void()> openUi;
    };
    explicit NodeEditorWindow(Hooks hooks, QWidget* parent = nullptr);
    ~NodeEditorWindow() override;

    // The graph shown on the canvas: the document's graph, or (batch 23) the inside of the subnet the editor is in.
    dn::nodes::Graph& graph() { return m_levels.empty() ? m_graph : *m_levels.back().graph; }
    const dn::nodes::Graph& graph() const { return m_levels.empty() ? m_graph : *m_levels.back().graph; }
    // The document's graph (the top level), whatever subnet is shown.
    dn::nodes::Graph& rootGraph() { return m_graph; }

    // ---- batch 23: subnets (docs/commands/nodes.md, 子网)
    // Goes inside a subnet (or, read only, a saved node) of the graph shown; false when it is neither.
    bool enterSubnet(dn::nodes::NodeId id);
    // Back out: `levels` up (all the way with a large number). The canvas shows that graph again.
    void exitSubnet(int levels = 1);
    int subnetDepth() const { return int(m_levels.size()); }
    // The titles from the top ("Graph", "Subnet", ...), as the bar above the canvas shows them.
    QStringList subnetPath() const;
    bool viewReadOnly() const { return !m_levels.empty() && m_levels.back().readOnly; }
    // Packs these nodes (the selection when none given) into a subnet: one undo step; its id, 0 when nothing selected.
    dn::nodes::NodeId makeSubnet(std::vector<dn::nodes::NodeId> ids = {}, const QString& name = {});
    // Unpacks a subnet (the selected one when 0): one undo step; the nodes put back.
    std::vector<dn::nodes::NodeId> explodeSubnet(dn::nodes::NodeId id = 0);
    bool renameSubnetPort(dn::nodes::NodeId id, bool output, const QString& from, const QString& to);
    bool renameSubnet(dn::nodes::NodeId id, const QString& name);
    // Card 77H: any node's own title on the canvas (a subnet's name for subnets); empty gives the kind's title back.
    bool renameNode(dn::nodes::NodeId id, const QString& title);
    // Inside a subnet: a Subnet Input / Output's name (the subnet's port; links outside follow) and type.
    bool renameSubnetIo(dn::nodes::NodeId id, const QString& name);
    bool setSubnetIoType(dn::nodes::NodeId id, dn::nodes::Type type);
    // Saves a subnet as a node in My Nodes (the user nodes folder); with `useHere` the subnet becomes a node of that
    // kind. Every node of that kind in the graph follows. The key, or empty and `error`.
    struct AssetInfo {
        QString name, category, description;
        unsigned colour = 0;
        int version = 0;  // 0: one more than the saved one (1 for a new one)
        // Card 44F: the inner inputs shown as its parameters (in order); not given: the ones it had (a saved node saved
        // again, or one unlocked and saved under its name), else none.
        std::vector<dn::nodes::AssetParam> params;
        bool paramsGiven = false;
    };
    QString saveAsAsset(dn::nodes::NodeId id, const AssetInfo& info, bool useHere = true, QString* error = nullptr);
    // A saved node made into a subnet of its own, to change it here.
    bool unlockAsset(dn::nodes::NodeId id);
    // Card 44F: saved nodes on an earlier version made the latest one (one undo step); how many. Said in the status line.
    int updateAssetNodes(const std::vector<dn::nodes::NodeId>& ids);
    // Card 44F: after a graph is opened: when saved nodes in it are on earlier versions, the status line says so.
    void offerAssetUpdates();
    // Card 44F: nodes whose results are drawn see-through as a reference (prop display.template), not baked; `on` unset
    // flips them (on when any is off).
    void setTemplateDisplay(const std::vector<dn::nodes::NodeId>& ids, std::optional<bool> on = std::nullopt);
    // The saved kinds changed (node packs read again): nodes of user kinds compute again.
    void userKindsChanged();

    // ---- batch 23: background computing
    // Stops the computing thread and waits for it (while the window keeps working); false when a node is running on
    // this thread right now (try again later). Every editor's, before node kinds are replaced.
    bool pauseComputing();
    static void pauseAllComputing();
    static void userKindsChangedEverywhere();
    // A node running on the window's thread for the computing thread (a command node) is under way.
    bool runningOnWindowThread() const { return m_inMainRun; }
    // The node of the graph shown that is being computed now (0: none, or it is inside a subnet being computed).
    dn::nodes::NodeId computingNode() const { return m_busy && m_levels.empty() ? m_workNode.load() : 0; }
    // A document was opened: its graph replaces this one (nothing kept from before; the undo history starts again).
    void loadDocumentGraph(const std::string& json);
    // The model changed: Pick from Model nodes whose objects changed compute again.
    void modelChanged();
    std::vector<dn::nodes::NodeId> selectedNodes() const;
    void selectNodes(const std::vector<dn::nodes::NodeId>& ids);
    // Card 43A (docs/commands/nodes_attributes.md): the attribute table of the selected node's geometry (made when
    // `create`; null otherwise until then). It follows the selection and each recompute while it is open; the element
    // chosen in it is marked in the viewports (the main window's preview reads attributeTable()->highlight()).
    NodeAttributeTable* attributeTable(bool create = false);
    void showAttributeTable();
    bool computing() const;
    double computeProgress() const;
    // Card 41D: the analysis diagram window redraws when a pass of computing has ended.
Q_SIGNALS:
    void passDone();
    // Card NODEDRAG: every pass that ran to its end, also when another starts at once after it (a value being dragged).
    void passFinished();

public:
    // Makes a change to the graph as one step of its undo (no step when `name` is empty: a slider being dragged), then
    // computes and saves. False (nothing done) while a node's run is under way.
    // Card NODEDRAG: an edit without a name is taken as one tick of a drag: it does not stop a pass under way (the pass
    // ends, its results show, then one pass runs with the latest value), only the nodes it changed are laid out again,
    // and the document's copy of the graph's text waits (liveEditDone, a short pause, or the document being read).
    bool edit(const QString& name, const std::function<void()>& change);
    // Card NODEDRAG: a drag of a value ended (the mouse let go): the document gets the graph's text now, and a pass still
    // computing an older value gives way at once to one with the final value.
    void liveEditDone();
    // Card NODEDRAG: the document's copy of the graph's text brought up to date now, if it waits.
    void flushDocumentText();
    bool undo();
    bool redo();
    // Undo, Redo, Cut, Copy and Paste from DNURBS's menu bar (Cmd+Z ...) while this window is in front: on the Mac the
    // menu bar takes these keys before the window does, so the main window passes them here. A text field with the focus
    // gets them as text editing; otherwise the graph does. False when this window is not in front.
    bool menuEdit(const QString& what);
    void bake();
    // Card 38B: asks for a layer and a colour, then bakes as bake() does onto them.
    void bakeToLayer();
    // Card 51C: the Wedge's "Save as Design Options" (Hooks::saveOptions); -1 when the window offers none.
    int saveDesignOptions(const std::string& group, const std::vector<Hooks::OptionBake>& options)
    {
        return m_hooks.saveOptions ? m_hooks.saveOptions(group, options) : -1;
    }
    void stopComputing();
    // Card N-A (docs/commands/node_editor_gh.md): the run limits (core/nodes/Limits.h), kept in the settings: read at
    // start-up; stored and put in use (values at or below zero keep the one in use); the window to change them.
    static void loadRunLimits();
    static dn::nodes::RunLimits storeRunLimits(const dn::nodes::RunLimits& limits);
    void showRunLimits();
    // Adds a node of this kind in the middle of the view (or at `at`, in canvas coordinates); 0 when the kind is unknown.
    // Card NODEAI: `name` (not empty) names the node in the same undo step (its "name" setting, as op=build names nodes).
    dn::nodes::NodeId addNode(const std::string& kind, const QPointF* at = nullptr, const std::string& name = {});
    // Card 71E: a node group asset added as a subnet node holding its graph (at `at`, else the middle of the view), one
    // undo step; 0 and `why` when it holds none. assetLookup: the asset a key dragged from the Asset Library stands for
    // (set by the main window; empty: none).
    dn::nodes::NodeId addAssetNode(const dn::assets::Asset& asset, const QPointF* at = nullptr, QString* why = nullptr);
    static std::function<std::optional<dn::assets::Asset>(const QString& key)>& assetLookup();
    bool saveTo(const QString& path, QString* error = nullptr);
    bool loadFrom(const QString& path, QString* error = nullptr);
    // The name of a node kind as shown (translated; command names stay English) and the words searched for it.
    QString kindTitle(const dn::nodes::NodeKind& k) const;
    // A node's, port's or value type's English word in the interface's language (one table, NodeEditor.cpp).
    static QString nodeWord(const std::string& english);
    static QString portWord(const dn::nodes::NodeKind& kind, const std::string& port);  // a port name, by the kind it is on
    QString kindSearchText(const dn::nodes::NodeKind& k) const;
    QString commandLabel(const std::string& registryId) const;
    QIcon commandIcon(const std::string& registryId) const;
    QStringList commandMenuPath(const std::string& registryId) const;
    // An English name's Chinese (the registry's names, then our translations; ours first for a basic node's name),
    // whatever the interface's language.
    static QString chineseOf(const QString& english, bool ownWordsFirst = false);
    // The way a person adds a node (the library, the search box): added (at `at`, else the middle of the view), selected,
    // counted for the library's Frequent group.
    dn::nodes::NodeId placeNode(const std::string& kind, const QPointF* at);
    NodeLibrary* library() const { return m_library; }
    // Pick from Model: the model's selected objects become the node's.
    void useModelSelection(dn::nodes::NodeId id);
    // ---- card 37A (docs/commands/batch37_plan.md): model objects into the graph in one action
    // The model's selected objects added to, or taken from, a Pick from Model node (one undo step each).
    void addModelSelection(dn::nodes::NodeId id);
    void removeModelSelection(dn::nodes::NodeId id);
    // A new Pick from Model node holding the model's selected objects, at `at` (canvas coordinates; else the middle of
    // the view), selected: one undo step. 0 (and a message) when nothing is selected in the model.
    dn::nodes::NodeId referenceSelected(const QPointF* at = nullptr);
    // The node's objects selected in the model; how many.
    int selectReferencedInModel(dn::nodes::NodeId id);
    // The picked objects no longer in the model taken off the node; how many.
    int removeDeletedRefs(dn::nodes::NodeId id);
    // Takes objects by name / layer / type patterns (empty: all three empty is back to by pick).
    void setReferenceQuery(dn::nodes::NodeId id, const QString& name, const QString& layer, const QString& type);
    // What a Pick from Model node holds, in the interface's words ("3 objects: 2 curves, 1 surface · 1 deleted").
    QString referenceSummary(dn::nodes::NodeId id) const;
    const dn::Document& model() const { return m_hooks.model(); }
    // Card 37A: loads a template (data/mcp/node_templates.json) the way MCP's nodes op=template does (the same build
    // request), right of the graph: one undo step. False and `error` when it fails.
    bool loadTemplate(const QString& name, QString* error = nullptr);
    // The floating search box over the canvas at `scenePos` (Tab, a Space tap, a double click on empty canvas).
    void showSearchAt(const QPointF& scenePos);
    // Node kinds matching `text` (English, Chinese, id, menu words), best first, at most `limit`; `keep` narrows them (a
    // wire dropped on empty canvas: only kinds with a port that fits). Empty text lists every kind kept (the basic
    // kinds when there is no `keep`). Reroute points are never listed.
    struct KindHit {
        QString shown, key;
    };
    std::vector<KindHit> searchKinds(const QString& text, const std::function<bool(const dn::nodes::NodeKind&)>& keep = {},
                                     size_t limit = 40) const;
    NodeCanvas* canvas() const { return m_canvas; }
    void say(const QString& s) const;
    // Card NPICK (docs/commands/node_point_pick.md): starts a Pick Points node's viewport pick mode (set by the main window,
    // which owns the viewports; unset: there are none). NodePointPickUi.h's startNodePointPick calls it.
    std::function<void(dn::nodes::NodeId)> pointPickStarter;
    // Card NPICK-2: the pick mode of the viewports (set by NodePointPickController itself), for Done / Cancel on the canvas
    // and in the panel while a Pick Points node is picking.
    QPointer<NodePointPickController> pointPick;
    // Called by the canvas and the panel when the selection changed.
    void selectionChanged();
    // The toolbar's Preview switch: results shown in the viewports at all. Off too while the user has closed the window
    // (the user, 2026-11-29: closed without Bake, the results stayed in the views); shown again when it opens or a graph
    // is loaded. The switch itself is not changed.
    bool previewShown() const;
    bool closedByUser() const { return m_closedByUser; }
    // Card 40L (docs/commands/batch40_plan.md): the toolbar's Selected Only switch (kept in the settings:
    // nodeEditor/previewSelectedOnly): only the selected nodes' results are drawn; each node's own preview is not changed.
    bool previewSelectedOnly() const;
    void setPreviewSelectedOnly(bool on);
    // The nodes of the graph shown whose results the viewports draw (Preview on, the node's own preview on, selected when
    // Selected Only is on).
    std::vector<dn::nodes::NodeId> previewedNodes() const;
    QAction* previewSelectedAction() const { return m_previewSelectedAct; }

    // ---- card 40I (docs/commands/batch40_plan.md): how long the nodes took. Read from NodeState::ms only (the evaluator
    // is not changed). A pass is one start of the computing thread to its end; a node not computed again in it keeps its
    // last time, marked as from an earlier pass.
    struct ProfileRow {
        std::vector<dn::nodes::NodeId> path;  // the subnets it is in, from the top graph (empty: the top graph)
        dn::nodes::NodeId id = 0;
        std::string kind;
        QString name;   // the kind's English name ("Fit Curve"), or a subnet's title
        QString shown;  // as the window shows it (translated; a node's own name when it has one)
        QString where;  // the subnets' titles, " / " between (empty: the top graph)
        double ms = 0, share = 0;  // share: of the whole graph's latest times (0..1)
        size_t items = 0;
        bool fresh = true;  // computed in the latest pass
    };
    struct Profile {
        bool any = false;        // some node has a time
        bool computing = false;  // the pass is still under way
        int passNodes = 0;       // nodes computed in the latest pass (inside subnets too; the subnets themselves not counted)
        double passMs = 0;       // their times together (the top graph's nodes: a subnet's time covers its inside)
        double wallMs = 0;       // the latest pass by the clock, start to end (the evaluator's own work is the difference)
        double graphMs = 0;      // every top-graph node's latest time together (what shares are of)
        int nodes = 0;           // nodes with a time, all passes
        std::vector<ProfileRow> rows;  // slowest first (subnets left out: their insides are listed)
    };
    // The profile with at most `top` rows (0: all).
    Profile profile(size_t top = 20) const;
    // How a node of the graph shown is drawn with timing on: its time (a subnet's: everything inside it), its share of
    // the graph's time, whether it was computed in the latest pass.
    struct NodeTiming {
        bool known = false, fresh = false, container = false;
        double ms = 0, share = 0;
    };
    NodeTiming nodeTiming(dn::nodes::NodeId id) const;
    // The toolbar's Timing switch (kept in the settings: nodeEditor/timing) and the time below which a node is not marked
    // (nodeEditor/timingThreshold, default 1 ms).
    bool timingShown() const { return m_timing; }
    void setTimingShown(bool on);
    double timingThreshold() const { return m_timingThreshold; }
    void setTimingThreshold(double ms);
    // "0.42 ms", "12 ms", "1.30 s".
    static QString timeText(double ms);
    // The status line's timing text ("This pass: 12 nodes in 340 ms, slowest Fit Curve (290 ms)"); empty before a pass.
    QString timingSummary() const;
    // Goes into the subnets on `path` (from the top graph), selects the node and frames it. False when it is not there.
    bool goToNode(const std::vector<dn::nodes::NodeId>& path, dn::nodes::NodeId id);
    bool goToSlowest();
    class QToolButton* timingButton() const { return m_timingButton; }
    class QMenu* timingMenu() const { return m_timingMenu; }
    void fillTimingMenu();  // the slowest 20 (when the menu opens)

    // ---- card 40J (docs/commands/batch40_plan.md): finding nodes in the graph, the list of problems. Both look through
    // the whole graph from the top, inside subnets too (a computed subnet's inside as it was computed, else as saved).
    struct FoundNode {
        std::vector<dn::nodes::NodeId> path;  // the subnets it is in, from the top graph (empty: the top graph)
        dn::nodes::NodeId id = 0;
        std::string kind;
        QString name;   // the kind's English name, or the node's own name
        QString shown;  // as the window shows it
        QString where;  // the subnets' titles, " / " between
    };
    // Nodes whose own name, kind key, English or Chinese kind name, subnet title, id or an input's own value contains
    // every word of `query` (any case), in the graph's order, a subnet's inside after the subnet. At most `limit` (0: all).
    std::vector<FoundNode> findNodes(const QString& query, size_t limit = 0) const;
    struct Problem {
        FoundNode node;
        int level = 0;  // 2 failed (error), 1 warnings, 0 notes only
        QStringList reasons;  // the error, then the warnings (notes for level 0)
        std::vector<dn::nodes::NodeId> upstream;          // the nodes linked into it (same graph)
        std::vector<dn::nodes::NodeId> upstreamProblems;  // nodes with problems anywhere upstream of it (same graph)
    };
    // Every node with an error, warnings or (with `notes`) notes, upstream first: a node comes after every node it takes
    // input from, a subnet's inside before the subnet. Only computed states are read (nothing is parsed).
    std::vector<Problem> problems(bool notes = true) const;
    struct ProblemCount {
        int errors = 0, warnings = 0, notes = 0;
    };
    ProblemCount problemCount() const;
    // The graph a found node is in (the top graph, a computed subnet's inside, or one read from the subnet); null when
    // the path leads nowhere.
    std::shared_ptr<const dn::nodes::Graph> graphAt(const std::vector<dn::nodes::NodeId>& path) const;
    // The find box over the canvas (Cmd+F): opened with the view to come back to; Esc closes it and goes back.
    void showFind(const QString& text = {});
    void closeFind(bool restoreView = true);
    bool findShown() const;
    class QLineEdit* findEdit() const { return m_findEdit; }
    const std::vector<FoundNode>& findResults() const { return m_found; }
    int findCurrent() const { return m_foundAt; }
    // The next (or previous) match: into and out of subnets, selected and centred. False when there is none.
    bool findStep(bool back = false);
    // F8 / Shift+F8: the next (previous) error or warning, upstream first, wrapping round. False when there is none.
    bool stepProblem(bool back = false);
    class QToolButton* problemsButton() const { return m_problemsButton; }
    class QLabel* problemsBadge() const { return m_problemsBadge; }
    class QMenu* problemsMenu() const { return m_problemsMenu; }
    void fillProblemsMenu();
    void refreshProblemsButton();
    static QColor nodeProblemColour(int level);  // 2 error red, 1 warning orange, 0 note blue-grey

    // ---- card 40K (docs/commands/batch40_plan.md, src/NodeWatch.h): watching a port's value. A watch is a prop of the
    // node ("watch.out.<port>" / "watch.in.<port>" = where its bubble sits), so it is saved and undone with the graph;
    // the node is not computed again for it. At most kMaxWatches in a graph (the one shown).
    static constexpr int kMaxWatches = 12;
    // Watches (or stops watching) a port of a node of the graph shown: one undo step. False and `why` (English, for MCP)
    // when the node or port is unknown, the graph has kMaxWatches already, or it cannot be changed here.
    bool setWatch(dn::nodes::NodeId id, bool input, const std::string& port, bool on, QString* why = nullptr);
    // The bubble put elsewhere (its top-left from the port): one undo step.
    bool moveWatch(dn::nodes::NodeId id, bool input, const std::string& port, const QPointF& offset);
    bool watching(dn::nodes::NodeId id, bool input, const std::string& port) const;
    int watchCount() const;  // in the graph shown
    // Every watch from the top graph down, inside subnets too (as saved), for the list under the side panel.
    struct WatchRow {
        std::vector<dn::nodes::NodeId> path;  // the subnets it is in (empty: the top graph)
        QString where, shown;                 // the subnets' titles; the node as the window names it
        dn::nodes::NodeId id = 0;
        bool input = false;
        std::string port;
    };
    std::vector<WatchRow> watchList() const;
    bool goToWatch(const WatchRow& r);  // into its subnet, the node selected, the bubble centred
    class QListWidget* watchListWidget() const { return m_watchList; }
    class QWidget* watchPanel() const { return m_watchPanel; }
    void refreshWatchList();

    // ---- card 40M (docs/commands/batch40_plan.md): view bookmarks. Cmd+1-5 on the canvas keep the view (the subnet
    // level, the centre, the zoom), 1-5 go back to it. Kept in the graph's text beside "nodes" and "links" ("bookmarks",
    // written only when there are some); not a step of the undo.
    static constexpr int kBookmarks = 5;
    struct Bookmark {
        bool set = false;
        std::vector<dn::nodes::NodeId> path;  // the subnets, from the top graph
        QPointF centre;
        double zoom = 1;
    };
    const Bookmark& bookmark(int slot) const;  // 1..5
    bool setBookmark(int slot);
    bool goToBookmark(int slot);  // false when none is kept there or its subnet is gone
    // The graph's text as it is kept in the document and in files: writeGraph's, with the bookmarks.
    std::string graphText(int indent = 1) const;

protected:
    void closeEvent(class QCloseEvent* e) override;
    void showEvent(class QShowEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void schedule();  // computes on the next turn of the event loop
    QPointF freeSpot(const QPointF* at) const;  // where a new node goes (`at`, else the middle of the view; not on another)
    void tick();
    // `only`: the edit changed nothing but these nodes' values (the canvas lays out only them); `live`: a drag's tick
    // (the document's text waits).
    void afterChange(bool structural, const std::vector<dn::nodes::NodeId>* only = nullptr, bool live = false);
    // ---- batch 23
    struct Level {
        dn::nodes::NodeId node = 0;               // the subnet in the level above
        std::unique_ptr<dn::nodes::Graph> graph;  // its inside, as edited here
        bool readOnly = false;                    // a saved node's inside: looked at, not changed
        std::uint64_t committed = 0;              // the inside's data stamp last put back into the subnet
    };
    dn::nodes::Graph& levelParent(size_t i) { return i == 0 ? m_graph : *m_levels[i - 1].graph; }
    void commitLevels();        // the insides edited here go back into their subnets, up to the top
    void reloadLevels();        // the top graph was replaced (undo, a file): the insides are read again
    void refreshInnerStates();  // what the computed subnets found inside is shown in the levels
    void viewChanged(bool fit = true);  // the canvas shows another level
    void rebuildCrumbs();
    void startWorker();
    void takeResult(dn::nodes::NodeId id, const dn::nodes::NodeState& state, std::uint64_t stamp);
    void workerDone();
    void refreshUi();
    void shutdownWorker();
    std::vector<Level> m_levels;
    class QWidget* m_crumbs = nullptr;
    std::thread m_worker;
    std::atomic<bool> m_cancel{false}, m_threadRunning{false};
    std::atomic<double> m_workProgress{0};
    std::atomic<dn::nodes::NodeId> m_workNode{0};
    dn::nodes::NodeId m_shownWorkNode = 0;
    bool m_busy = false, m_stopped = false, m_inMainRun = false, m_pausing = false;
    std::uint64_t m_workStamp = 0;
    std::unique_ptr<dn::Document> m_workDoc;  // the model's units and tolerance, for the computing thread
    QTimer* m_uiTimer = nullptr;
    void refreshActions();
    void searchTextChanged(const QString& text);
    void searchAccept();
    Hooks m_hooks;
    bool m_closedByUser = false;  // see previewShown
    dn::nodes::Graph m_graph;
    dn::nodes::GraphUndo m_undo;
    dn::nodes::EvalContext m_ctx;  // for runs on this thread (command nodes, Pick from Model): the model itself
    NodeCanvas* m_canvas = nullptr;
    NodeInspector* m_inspector = nullptr;
    NodeLibrary* m_library = nullptr;
    QDockWidget* m_libraryDock = nullptr;
    QLineEdit* m_search = nullptr;
    QListWidget* m_matches = nullptr;
    QProgressBar* m_progress = nullptr;
    QLabel* m_status = nullptr;
    QAction *m_undoAct = nullptr, *m_redoAct = nullptr, *m_stopAct = nullptr, *m_previewAct = nullptr;
    QAction* m_previewSelectedAct = nullptr;  // card 40L
    NodeAttributeTable* m_attrTable = nullptr;  // card 43A
    void refreshAttributeTable();
    QTimer* m_timer = nullptr;
    bool m_stopRequested = false;
    unsigned m_savedRevision = ~0u;
    // ---- card NODEDRAG
    QTimer* m_textTimer = nullptr;  // the document's text after a drag's ticks stop for a moment
    bool m_textPending = false;
    // Results of passes begun before this stamp are dropped whole (the graph was replaced: undo, redo, a file); after
    // it, each node's result is checked against the node (NodeState::dirtiedAt).
    std::uint64_t m_acceptFrom = 0;
    void dropPassesBefore();
    unsigned m_shownStates = 0;  // the sum of the nodes' state revisions last shown
    // ---- card 40I
    bool m_timing = false;
    double m_timingThreshold = 1.0;
    class QToolButton* m_timingButton = nullptr;
    class QMenu* m_timingMenu = nullptr;
    class QPushButton* m_timingStatus = nullptr;
    std::unordered_map<dn::nodes::NodeId, unsigned> m_passRevisions;  // the top graph's state revisions when the pass began
    std::chrono::steady_clock::time_point m_passStart;
    double m_passWallMs = 0;
    bool m_passEnded = false;
    unsigned m_passCount = 0, m_resultsTaken = 0;
    struct TimingCache {  // the top graph's totals, worked out again when the graph or a result changed
        bool valid = false;
        unsigned revision = 0, pass = 0, results = 0;
        std::uint64_t data = 0;
        double graphMs = 0;
    };
    mutable TimingCache m_timingCache;
    bool freshTop(dn::nodes::NodeId id) const;
    double graphMs() const;
    void refreshTimingStatus();
    // ---- card 40J
    class QFrame* m_findBar = nullptr;
    class QLineEdit* m_findEdit = nullptr;
    class QLabel* m_findCount = nullptr;
    std::vector<FoundNode> m_found;
    int m_foundAt = -1;
    struct SavedView {
        bool valid = false;
        std::vector<dn::nodes::NodeId> path;
        QTransform transform;
        QPointF centre;
        std::vector<dn::nodes::NodeId> selection;
    } m_findFrom;
    QString m_findQuery;
    unsigned m_findRevision = ~0u;
    void runFind();
    void placeFindBar();
    void showFindHits();
    std::vector<dn::nodes::NodeId> levelPath() const;
    bool goToLevel(const std::vector<dn::nodes::NodeId>& path);
    bool goToFound(const FoundNode& f, bool frame);
    class QToolButton* m_problemsButton = nullptr;
    class QLabel* m_problemsBadge = nullptr;  // the red / orange counts in front of the Problems button
    class QMenu* m_problemsMenu = nullptr;
    std::vector<dn::nodes::NodeId> m_problemPath;  // the problem F8 went to last (path, then the node)
    dn::nodes::NodeId m_problemId = 0;
    // Visits every graph from the top: f(graph, path of subnets, their titles). Insides: computed, else (with `parse`)
    // read from the subnet.
    void visitGraphs(bool parse, const std::function<void(const dn::nodes::Graph&, const std::vector<dn::nodes::NodeId>&,
                                                           const QStringList&)>& f) const;
    QString nodeShown(const dn::nodes::Graph& g, const dn::nodes::Node& n) const;
    // ---- card 40K
    class QWidget* makeWatchPanel();
    class QWidget* m_watchPanel = nullptr;
    class QListWidget* m_watchList = nullptr;
    std::vector<WatchRow> m_watchRows;
    // ---- card 40M
    std::array<Bookmark, kBookmarks> m_bookmarks;
    void readBookmarks(const std::string& json);  // from a graph's text (none there: all cleared)
};
