// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 21, nodes card (docs/commands/nodes.md): the node editor's canvas and its side panel. Our own drawing: rounded
// boxes with a band in the category's colour, round ports, curved links (no other program's look or icons).

#include <QColor>
#include <QFrame>
#include <QGraphicsObject>
#include <QGraphicsView>
#include <QPixmap>
#include <QStringList>
#include <QWidget>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/nodes/NodeGraph.h"

class NodeEditorWindow;
class QFormLayout;
class QVBoxLayout;
class QLabel;

// A kind's colour: the band on its nodes, the dot in the node library.
QColor nodeBandColour(const dn::nodes::NodeKind& k);

// Card 40H (docs/commands/batch40_plan.md): how much of a node is drawn at a zoom. Full from 60 % up; Medium (the band,
// the name, the port dots, a problem's border) from 30 %; below that a Block in the category's colour. The thresholds
// are kept in the settings (nodeEditor/detailFull, nodeEditor/detailBlock); switching only changes how items draw.
enum class NodeDetail { Full, Medium, Block };
NodeDetail nodeDetail(double levelOfDetail);
NodeDetail nodeDetail(const class QPainter* p);  // from the painter's transform (QStyleOptionGraphicsItem's level of detail)
void setNodeDetailThresholds(double full, double block);
// 2026-12-25: the canvas benchmark's switch (DNURBS_CANVAS_LEAN=off): false works out and draws everything as before
// the far-out savings (a block's full look, every far-out wire as its curve), to measure what they save.
void setNodeCanvasLean(bool on);
std::pair<double, double> nodeDetailThresholds();  // {full, block}
// Card NODEIMG (docs/commands/node_image_export.md): while a picture of the graph is drawn, every item draws in full
// whatever the zoom (port names and values, slider values, panel text, frame notes) and wires as plainly as they can.
// Set and cleared by NodeCanvas::paintImage; nodeImageMode() says whether one is being drawn.
void setNodeImageMode(bool on);
bool nodeImageMode();

// Card NODEIMG: a comment frame's header, laid out once and drawn as laid out: the title on its own line, the note's
// lines under it (wrapped to the frame's width), nothing overlapping. Rectangles from the frame's top-left corner.
struct FrameHeader {
    QRectF title, note;
    QStringList noteLines;
    double lineHeight = 0;
    double height = 0;  // the whole header band
};
FrameHeader frameHeaderLayout(const dn::nodes::Group& g, double width);

// Card 40I: the timing band's colour for a node's share of the graph's time (0..1): our own ramp, pale amber through
// orange to deep red; one shade lighter for a time from an earlier pass.
QColor nodeTimingColour(double share, bool fresh);

// One node on the canvas. A reroute point is a small dot; a collapsed node is its title bar, its ports stacked on the
// bar's two ends; a bypassed one is drawn faded and striped.
class NodeItem : public QGraphicsObject {
public:
    NodeItem(NodeEditorWindow* editor, dn::nodes::NodeId id);
    dn::nodes::NodeId id() const { return m_id; }
    QRectF boundingRect() const override;
    QPainterPath shape() const override;  // card 40I: the node itself (not the time written above it)
    // Card 40I: room above the node for its time (timing on).
    void setTimeRoom(bool on);
    static constexpr double kTimeLift = 16;
    void paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) override;
    // Where a port's dot is (scene coordinates); the port under a scene point (input: true), if any.
    QPointF portPos(bool input, int index) const;
    std::optional<std::pair<bool, int>> portAt(const QPointF& scenePos) const;
    void relayout();  // the kind or its ports changed size, or it was collapsed
    QSizeF size() const { return {m_width, m_height}; }
    bool isReroute() const { return m_reroute; }
    bool isCollapsed() const { return m_collapsed; }
    // The title bar's collapse arrow and preview eye (item coordinates).
    QPointF collapseButton() const { return {kWidth - 36, kHead / 2}; }
    QPointF eyeButton() const { return {kWidth - 16, kHead / 2}; }
    // Card NPICK (docs/commands/node_point_pick.md): a Pick Points node's Pick in View button in the band, and the small
    // pick button beside an Anchor's Point input (item coordinates; nothing when the node has none).
    QPointF pickButton() const { return {kWidth - 58, kHead / 2}; }
    bool hasBandPickButton() const;
    // Card NPICK-2: while this Pick Points node is picking in the viewports, its footer holds Done (N) and Cancel.
    bool picking() const;
    QRectF pickDoneRect() const { return {kWidth - 8 - 50 - 4 - 66, m_height - 20, 66, 17}; }
    QRectF pickCancelRect() const { return {kWidth - 8 - 50, m_height - 20, 50, 17}; }
    std::optional<std::pair<int, QPointF>> inputPickButton() const;
    static constexpr double kWidth = 190, kHead = 26, kRow = 20, kRerouteWidth = 30, kRerouteHeight = 14;
    // Batch 23: the value field drawn on an input that is not linked (number, integer, text, yes/no, point ...), item
    // coordinates; none for linked inputs and kinds of value edited only in the side panel.
    std::optional<QRectF> inlineField(int input) const;
    bool hasInlineField(int input) const { return inlineField(input).has_value(); }
    // The value a number dragged `dx` pixels from `start` takes (Shift: ten times finer), as the field does it.
    static dn::nodes::Value scrubbed(const dn::nodes::Value& start, dn::nodes::Type type, double dx, bool fine);
    // Batch 28 card D: the value one click on a number field's arrow gives (`dir` +1 the right arrow, -1 the left): a whole
    // number steps by 1; a number by a tenth of its size (0.1 for 0-9, 1 for 10-99 ...), with Shift a hundredth.
    static dn::nodes::Value stepped(const dn::nodes::Value& start, dn::nodes::Type type, int dir, bool fine);
    // Which arrow of an input's number field a point (item coordinates) is on: -1 the left one, +1 the right, 0 neither.
    int fieldArrowAt(int input, const QPointF& pos) const;
    // The type a field edits: a Number node set to Integer (side panel) edits whole numbers.
    dn::nodes::Type fieldValueType(int input) const;

    // Card 40H: what paint draws, worked out when the graph, a computed result or the canvas's refresh count changed
    // (not every frame): paint only reads it. Brought up to date first.
    struct InLook {
        QColor colour;      // the type's
        bool linked = false;
        unsigned mods = 0;
        QString text;       // the port's name, with " = value" for an input not linked and without a field
        std::optional<QRectF> field;
        bool boolean = false, on = false, number = false, arrows = false, file = false;
        QString value;      // the field's text
        double room = -1;   // card 77H: how wide its name may be drawn (-1: the usual share of the node)
    };
    struct OutLook {
        QColor colour;
        unsigned mods = 0;
        QString text;
        double from = 0;    // where its text starts
    };
    struct Look {
        bool valid = false, exists = false;
        // 2026-12-25: false when only what the far-out block draws was worked out (colours, the title, the flags; no
        // port texts, no widths, no footer): look(true) from paint() at that zoom. A full one serves both.
        bool full = true;
        const void* graph = nullptr;
        unsigned revision = 0, epoch = 0, stateRevision = 0;
        std::uint64_t data = 0;
        const void* state = nullptr;
        bool dirty = false, stopped = false;
        dn::nodes::NodeId computing = 0;
        const dn::nodes::NodeKind* kind = nullptr;
        QColor band, rerouteColour, footerPen;
        QString title, footer;
        bool secondCard = false, failed = false, warned = false, bypass = false, preview = true, anyIn = false;
        bool frozen = false;  // card 40L: drawn with blue-grey stripes, "Frozen" in the footer
        bool slider = false, hasFooterPen = false;
        // Card 40I: timing on and the node's time at or above the threshold: the band's colour, the time written.
        bool timed = false, timeFresh = true;
        QColor timeColour;
        QString timeText;
        double sliderT = 0;
        // Card NODEIMG: a Slider's or Number's value, shown beside the title when the node is collapsed and in the
        // block when zoomed far out ("Slider 0.35").
        QString badge;
        std::vector<InLook> ins;
        std::vector<OutLook> outs;
        // Texts shortened to their room (elidedText is slow), filled as paint first draws them in this font.
        // 2026-12-25: kept when the look is worked out again (results came in): a text is shortened again only when
        // it or its room changed (before, every text of every node in view after every pass).
        struct Short {
            QString from, to;
            double width = -1;
        };
        QFont shortFont;
        std::vector<Short> shortened;
    };
    const Look& look(bool blockOnly = false) const;

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent* e) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent* e) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent* e) override;
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* e) override;
    void hoverMoveEvent(QGraphicsSceneHoverEvent* e) override;
    bool sceneEvent(QEvent* e) override;

    QVariant itemChange(GraphicsItemChange change, const QVariant& value) override;

private:
    QRectF sliderBar() const;
    void setSliderFrom(double x, bool fine = false);
    void paintMedium(QPainter* p, const Look& L);
    void paintBlock(QPainter* p, const Look& L, double lod);
    double paintBadge(QPainter* p, const Look& L, double right);  // card NODEIMG
    NodeEditorWindow* m_editor;
    mutable Look m_look;  // card 40H
    dn::nodes::NodeId m_id;
    double m_width = kWidth, m_height = 60;
    int m_rows = 1;
    bool m_sliding = false, m_reroute = false, m_collapsed = false, m_timeRoom = false;
    // Card 40L: the eye held down and dragged over other nodes: each set as the first was (one undo step).
    bool m_eyeDrag = false, m_eyeOn = true;
    void paintStripes(QPainter* p, const QRectF& box, const Look& L);
    void paintTime(QPainter* p, const Look& L, NodeDetail detail);
    // Batch 23: a slider dragged with Shift moves ten times slower from where the drag started.
    double m_slideFromX = 0, m_slideFromValue = 0;
    // Batch 23: a number field being dragged (scrubbed); a press that does not move opens the field to type in.
    struct Scrub {
        int input = -1;
        double fromX = 0;  // screen x at the press
        dn::nodes::Value start;
        bool moved = false;
    } m_scrub;
    // Batch 28 card D: a number field's arrow held down: one step at the press, then more while it is held (one undo
    // step for the press and its repeats).
    struct Step {
        int input = -1;
        int dir = 0;
        bool fine = false;
    } m_step;
    class QTimer* m_repeat = nullptr;
    void stepField(bool first);
    void stopStepping();
};

class NodeQuickAdd;

class NodeCanvas : public QGraphicsView {
    Q_OBJECT
public:
    explicit NodeCanvas(NodeEditorWindow* editor);
    ~NodeCanvas() override;
    // Brings the canvas in line with the graph: items for new nodes, gone for removed ones, positions, links, groups.
    void sync();
    // Card NODEDRAG: only these nodes' values changed: they are laid out again and their wires follow; the rest are
    // redrawn as they are (a drag's tick on a big graph was every node laid out and every wire made again).
    void syncNodes(const std::vector<dn::nodes::NodeId>& ids);
    // Repaints the nodes (their values, results, errors changed).
    void refreshNodes();
    NodeItem* item(dn::nodes::NodeId id) const;
    std::vector<dn::nodes::NodeId> selectedNodes() const;
    void selectNodes(const std::vector<dn::nodes::NodeId>& ids);
    QPointF viewCentre() const;
    // ---- card NODEIMG (docs/commands/node_image_export.md): the graph as a picture
    // What a picture shows: every node, the selected ones, one comment frame's (by its title or number), or these ids.
    struct ImageScope {
        enum Kind { All, Selected, Group, Ids } kind = All;
        QString group;
        std::vector<dn::nodes::NodeId> ids;
    };
    // The nodes a scope covers; empty with `why` when it covers none.
    std::vector<dn::nodes::NodeId> imageNodes(const ImageScope& scope, QString* why = nullptr) const;
    // The scene rectangle those nodes take, with the frames wholly around them (a margin added by the caller).
    QRectF imageRect(const std::vector<dn::nodes::NodeId>& nodes) const;
    // Draws those nodes, their links among themselves and their frames into `p`, whose coordinates are the scene's,
    // over a light background and without the dot grid: every item in full detail (nodeImageMode), nothing selected or
    // hovered, the wires' input ends marked over the nodes and every wire traced faintly over the bodies it passes behind.
    void paintImage(QPainter* p, const QRectF& source, const std::vector<dn::nodes::NodeId>& nodes);

    // Every node in view (a graph opened or loaded; Shift+F); the selected nodes in view (F; all when none); zoom 1 (Home).
    void fitAll();
    void frameSelection();
    void resetZoom();
    // A node or a group was dragged and let go: the graph learns the new places (one undo step).
    void itemsMoved();
    // A link is being drawn from a port (by a node item).
    void beginWire(dn::nodes::NodeId node, bool fromInput, int port, const QPointF& scenePos);
    bool wiring() const { return m_wire.active; }
    void deleteSelected();
    // Batch 23: every item dropped (the editor shows another graph: a subnet's inside or back out).
    void resetItems();
    // Batch 23: the field to type an input's value in, over the node (the value field clicked); Enter or leaving it
    // keeps the text, Esc drops it. The open one (tests, the control channel), and its input.
    void openInlineEditor(dn::nodes::NodeId node, int input);
    class QLineEdit* inlineEditor() const { return m_inline; }
    bool commitInlineEditor();
    void closeInlineEditor();
    // A comment frame behind the selected nodes: the dialog (Cmd+G), or as given (the control channel).
    void groupSelected();
    int frameNodes(const std::vector<dn::nodes::NodeId>& ids, const QString& title, const QString& note, unsigned colour, double titleSize);
    void editFrame(int groupId);

    // ---- the floating search box (Tab, a Space tap, a double click; a wire let go on empty canvas)
    struct WireEnd {
        dn::nodes::NodeId node = 0;
        bool fromInput = false;  // the wire hangs from an input: the new node gives it an output
        int port = 0;
    };
    void showQuickAdd(const QPointF& scenePos, std::optional<WireEnd> wire = std::nullopt);
    NodeQuickAdd* quickAdd() const { return m_quick; }
    // A kind chosen in it: added where it was opened and, for a wire, linked to its first port that fits. One undo step.
    dn::nodes::NodeId quickAddChosen(const std::string& kind);
    // Whether a value of type `from` can go into an input of type `to` (the conversion rules of core/nodes/NodeValue).
    static bool typesFit(dn::nodes::Type from, dn::nodes::Type to);
    // The type flowing out of an output (through reroute points to where it comes from); its data's own type once computed.
    dn::nodes::Type outputType(dn::nodes::NodeId node, const std::string& out) const;

    // ---- clipboard (the graph's text, so it pastes between windows and documents)
    QString selectionText() const;  // the selected nodes, their links among themselves, the frames wholly inside
    void followLinks(const NodeItem* moved);  // a node being dragged: its links follow it at once
    void copySelected(bool cut);
    // Pastes a graph's text with its top-left at `at` (else the mouse, else beside where it was); selected after. One step.
    std::vector<dn::nodes::NodeId> paste(const QString& text, const QPointF* at = nullptr, const QString& undoName = {});
    std::vector<dn::nodes::NodeId> duplicateSelected();
    // Where the mouse is over the canvas (scene coordinates), if it is.
    std::optional<QPointF> mouseScenePos() const;

    // ---- reroute, bypass, collapse
    dn::nodes::NodeId addReroute(const dn::nodes::Link& link, const QPointF& scenePos);
    void setBypass(const std::vector<dn::nodes::NodeId>& ids, std::optional<bool> on = std::nullopt);  // none: toggles
    void setCollapsed(const std::vector<dn::nodes::NodeId>& ids, std::optional<bool> on = std::nullopt);
    // Card 40L (docs/commands/batch40_plan.md): several nodes' preview (P, the menu) and freezing (Shift+B, the menu), one
    // undo step each; no ids: the selection; none: toggles (all on: off, else on).
    void setPreview(const std::vector<dn::nodes::NodeId>& ids, std::optional<bool> on = std::nullopt);
    void setFrozen(const std::vector<dn::nodes::NodeId>& ids, std::optional<bool> on = std::nullopt);

    // ---- arranging the selection (one undo step each)
    enum class Arrange { Left, Right, Top, Bottom, SpreadH, SpreadV, Tidy };
    // No ids: the selection (Tidy: all when none). Card 58F: ownStep false moves them without an undo step of their own
    // (nodes op=build tidies what it made with its frames, inside the build's step). Tidy keeps comment frames apart.
    bool arrange(Arrange how, std::vector<dn::nodes::NodeId> ids = {}, bool ownStep = true);
    // Card 58F: a comment frame's rectangle round its members' rectangle (its header above them, a margin round them).
    static QRectF frameRectAround(const dn::nodes::Group& g, const QRectF& members);
    static QRectF withParts(const QGraphicsItem* item);  // card 58F: with its visible child items (a Panel's text box)
    bool snap() const { return m_snap; }
    void setSnap(bool on);
    QPointF snapped(const QPointF& p) const;
    static constexpr double kGrid = 24;
    bool minimapShown() const { return m_minimap; }
    void setMinimapShown(bool on);
    QRectF minimapRect() const;  // viewport coordinates

    // ---- what is shown on hover, and the wire colours
    QString linkTip(const dn::nodes::Link& l) const;
    QString portTip(dn::nodes::NodeId node, bool input, int index) const;
    static QColor typeColour(dn::nodes::Type t);
    static QString legendHtml();  // the wire colours and the canvas keys

    // ---- card 40H: the graph looked up by node, kept until the graph changes (drawing asks per node and per port)
    struct Index {
        const dn::nodes::Graph* graph = nullptr;
        std::uint64_t shape = 0;  // card NODEDRAG: the graph's shape (a value changed keeps the index)
        const void* nodeData = nullptr;
        const void* linkData = nullptr;
        size_t nodeCount = 0, linkCount = 0;
        bool valid = false;
        std::unordered_map<dn::nodes::NodeId, const dn::nodes::Node*> node;
        std::unordered_map<dn::nodes::NodeId, const dn::nodes::NodeKind*> kind;
        std::unordered_map<dn::nodes::NodeId, std::vector<const dn::nodes::Link*>> into;  // links into a node, wiring order
        mutable std::unordered_map<const dn::nodes::NodeKind*, QColor> band;
        const dn::nodes::Node* nodeOf(dn::nodes::NodeId id) const;
        const dn::nodes::NodeKind* kindOf(dn::nodes::NodeId id) const;
        std::vector<const dn::nodes::Link*> linksInto(dn::nodes::NodeId id, const std::string& in) const;
        const dn::nodes::Link* linkInto(dn::nodes::NodeId id, const std::string& in) const;
        QColor bandOf(dn::nodes::NodeId id) const;
    };
    const Index& index() const;
    // Goes up whenever the nodes are to be drawn anew (sync, refreshNodes: computed results came in).
    unsigned epoch() const { return m_epoch; }

    // ---- card 40J: the find (Cmd+F): the matching nodes of the graph shown ringed, the rest faded; `current` ringed
    // thicker. No hits (nullopt): nothing faded.
    void setFindHits(std::optional<std::unordered_set<dn::nodes::NodeId>> hits, dn::nodes::NodeId current = 0);
    bool findOn() const { return m_findOn; }
    const std::unordered_set<dn::nodes::NodeId>& findHits() const { return m_findHits; }
    dn::nodes::NodeId findCurrent() const { return m_findCurrent; }
    static QColor findColour();

    // ---- card 40K (src/NodeWatch.h): the watched values' bubbles of the graph shown, kept in step by sync() and
    // refreshNodes() (their text follows every recompute) and moved with their nodes.
    class WatchItem* watchItem(dn::nodes::NodeId id, const std::string& key) const;
    std::vector<class WatchItem*> watchItems() const;
    // A port's right-click menu: Watch This Value (greyed at the limit) or Stop Watching.
    void addWatchActions(class QMenu& menu, dn::nodes::NodeId id, bool input, int index);

    // ---- card 40M (docs/commands/batch40_plan.md): how wires are drawn. Each input's own setting is a prop of its node
    // ("wire.<input>" = "faint" or "hidden"; normal is no prop), so it is saved and undone with the graph. Faint: thin and
    // see-through, back to normal while a node at either end is selected. Hidden: a short stub at each end with the other
    // node's name beside it; the whole wire shows while the mouse is on a stub.
    enum class WireShow { Normal, Faint, Hidden };
    static WireShow wireShow(const dn::nodes::Node& n, const std::string& input);
    static std::string wireKey(const std::string& input) { return "wire." + input; }
    // Sets these inputs' wires ({node, input}; an empty input: every input of that node), one undo step.
    void setWireShow(const std::vector<std::pair<dn::nodes::NodeId, std::string>>& inputs, WireShow show);
    // The toolbar's Wires menu (kept in the settings: nodeEditor/wireMode): each input as set; every wire faint but those
    // of the selected nodes; long wires (longer than half the view) faded in their middle.
    enum class WireMode { AsSet, AllFaint, FadeLong };
    WireMode wireMode() const { return m_wireMode; }
    void setWireMode(WireMode mode);
    // How a link is drawn right now, for tests: "normal", "faint", "hidden", "shown" (a hidden one under the mouse),
    // "fading" (long, faded in its middle), "none" (not drawn at this zoom); empty when there is no such link.
    QString linkLook(const dn::nodes::Link& l) const;
    // Where a hidden link's stubs end (scene coordinates: the output's, the input's), for tests and hover.
    std::optional<std::pair<QPointF, QPointF>> linkStubs(const dn::nodes::Link& l) const;
    // A port's right-click menu: the input's wire (Normal / Faint / Hidden).
    void addWireActions(class QMenu& menu, dn::nodes::NodeId id, int input);

signals:
    void optionsChanged();  // snap or minimap switched (the toolbar follows)

protected:
    bool event(QEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void keyReleaseEvent(QKeyEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void drawBackground(QPainter* p, const QRectF& rect) override;
    void drawLoopFrames(QPainter* p);  // card 77J
    void drawForeground(QPainter* p, const QRectF& rect) override;
    // A row of the node library dropped here: that node where it is let go.
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    void rebuildLinks();
    void rebuildGroups();
    void updateWire(const QPointF& scenePos);
    void endWire(const QPointF& scenePos);
    void minimapGo(const QPoint& viewportPos);
    QRectF contentRect() const;
    void addArrangeMenu(class QMenu* menu);
    NodeEditorWindow* m_editor;
    QGraphicsScene* m_scene;
    std::map<dn::nodes::NodeId, NodeItem*> m_items;
    std::vector<QGraphicsItem*> m_linkItems, m_groupItems;
    struct Wire {
        bool active = false;
        bool pickedUp = false;       // a link pulled off its input (let go on empty canvas: just gone)
        dn::nodes::NodeId node = 0;  // the end being held fast
        bool fromInput = false;      // the fixed end is an input (dragging towards an output)
        int port = 0;
        QGraphicsPathItem* path = nullptr;
        bool add = false;            // card 38A: let go with Shift: added to the input's links, not in their place
    } m_wire;
    bool m_panning = false, m_space = false, m_spaceUsed = false, m_minimapDrag = false;
    bool m_snap = false, m_minimap = true;
    // 2026-12-25: the minimap's picture (the box, the frames, a rectangle a node), kept until a node's place, size or
    // colour, a frame or the box changes (m_minimapKey: a number worked out of all of them every frame, far cheaper
    // than drawing thousands of small rectangles again).
    QPixmap m_minimapPicture;
    std::uint64_t m_minimapKey = 0;
    QPoint m_panFrom;
    unsigned m_syncedRevision = ~0u;
    mutable Index m_index;  // card 40H
    unsigned m_epoch = 1;
    // Card 40J
    bool m_findOn = false;
    std::unordered_set<dn::nodes::NodeId> m_findHits;
    dn::nodes::NodeId m_findCurrent = 0;
    void applyFindLook();
    void drawFindRings(class QPainter* p);
    // Card 40K
    std::map<std::pair<dn::nodes::NodeId, std::string>, class WatchItem*> m_watches;
    void syncWatches();
    void placeWatches(const NodeItem* moved);
    // Card 40M
    WireMode m_wireMode = WireMode::AsSet;
    QGraphicsItem* linkItemOf(const dn::nodes::Link& l) const;
    NodeQuickAdd* m_quick = nullptr;
    QPointF m_quickAt;
    std::optional<WireEnd> m_quickWire;
    class QLineEdit* m_inline = nullptr;  // batch 23
    class QComboBox* m_inlineBox = nullptr;  // an input with choices: m_inline is its text field
    dn::nodes::NodeId m_inlineNode = 0;
    int m_inlineInput = -1;
};

// Batch 23: values typed for an input (the side panel and the field on the node): ';' between several; Any reads
// numbers as numbers. False and `bad` (the part that is not of the type) when one cannot be read.
bool readInputText(const QString& text, dn::nodes::Type type, dn::nodes::Data& out, QString* bad = nullptr);
QString inputText(const dn::nodes::Data& d);

// The floating search box over the canvas: a line to type in and the kinds that match below it.
class NodeQuickAdd : public QFrame {
    Q_OBJECT
public:
    NodeQuickAdd(NodeEditorWindow* editor, NodeCanvas* canvas);
    // Opens at `viewportPos`; `keep` narrows the kinds (a wire's type), `hint` says so above the line.
    void open(const QPoint& viewportPos, std::function<bool(const dn::nodes::NodeKind&)> keep, const QString& hint);
    void setText(const QString& t);
    QStringList rows() const;  // the kinds listed now (their keys)
    bool accept(int row = -1);  // adds the current row's (or that row's) kind
    void dismiss();

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void refill();
    NodeEditorWindow* m_editor;
    NodeCanvas* m_canvas;
    class QLabel* m_hint;
    class QLineEdit* m_edit;
    class QListWidget* m_list;
    std::function<bool(const dn::nodes::NodeKind&)> m_keep;
};

// The side panel: the selected node's inputs (editable when not linked), its results, errors and warnings.
class NodeInspector : public QWidget {
    Q_OBJECT
public:
    explicit NodeInspector(NodeEditorWindow* editor);
    // Shows this node (0: none); rebuilt when the node or its links change, values refreshed otherwise.
    void show(dn::nodes::NodeId id, bool rebuild);

private:
    // Batch 28 card D: a Number node's Type (Decimal / Integer) and Decimal places; a Slider's Decimal places.
    void addNumberFormatRows(dn::nodes::NodeId id, const dn::nodes::Node& node, class QFormLayout* form);
    NodeEditorWindow* m_editor;
    dn::nodes::NodeId m_id = 0;
    QString m_shape;
  // batch 23: what the panel was built for (kind, links in, settings); values alone refresh in place
    QVBoxLayout* m_layout;
    QWidget* m_body = nullptr;
    QLabel* m_results = nullptr;
    QLabel* m_messages = nullptr;
};
