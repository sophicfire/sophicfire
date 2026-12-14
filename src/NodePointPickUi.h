// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card NPICK (docs/commands/node_point_pick.md): the viewport pick mode of a Pick Points node. While it is on, the
// node's input is shown as candidates over the viewports (its points; curve ends and kinks; vertices) and the picks as
// filled squares; nothing is added to the model. A click adds a candidate, a point on a curve or where a surface, mesh
// or SubD is hit (Shift adds too); Ctrl (Cmd on the Mac) takes the pick under the cursor off; a drag draws a box that
// adds (or with Ctrl takes off) every candidate in it. Enter keeps the picks (one undo step), Esc goes back to the ones
// it had. Card NPICK-2: Space, a right click in a viewport (without dragging) and the node's or panel's Done button keep
// them too; the picks are written to the node as they are made (no undo step), so its footer and Results follow; places
// where several inputs meet are offered once (the node's Merge Coincident). The controller knows the node editor and a view (a projector and rays), not the viewport widget, so the panel
// tests drive it without one; MainWindowNodePointPick.cpp hooks it to the viewports.

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QRectF>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/Picking.h"
#include "core/nodes/PointPick.h"

class NodeEditorWindow;
class QPainter;
class QWidget;

class NodePointPickController : public QObject {
    Q_OBJECT
public:
    struct View {
        dn::Projector project;                       // world to widget pixels
        std::function<ON_Line(const QPointF&)> ray;  // widget pixels to a view ray
    };
    explicit NodePointPickController(NodeEditorWindow* editor);

    // Starts picking on a Pick Points node of the graph shown; false (and the editor says why) when it is not one.
    bool start(dn::nodes::NodeId id);
    bool active() const { return m_node != 0; }
    dn::nodes::NodeId node() const { return m_node; }
    const std::vector<dn::nodes::pick::Pick>& picks() const { return m_picks; }
    // The picks' points on the input as it is.
    std::vector<ON_3dPoint> pickedPoints() const;
    const std::vector<dn::nodes::pick::Candidate>& candidates() const { return m_candidates; }

    // ---- the mouse (widget pixels); each returns true when it took the event (always while active).
    bool press(const View& v, const QPointF& at, Qt::KeyboardModifiers mods);
    bool move(const View& v, const QPointF& at, Qt::KeyboardModifiers mods);
    bool release(const View& v, const QPointF& at, Qt::KeyboardModifiers mods);
    // A drag under way: its rectangle (widget pixels), else nothing.
    std::optional<QRectF> box() const;

    // Enter: the picks written to the node (one undo step; none when nothing changed). Esc: back to the old ones.
    void finish();
    void cancel();
    // Card NPICK-2: how the last pick mode ended by a right click in a viewport: true once after that (the main window's
    // viewport then sends its Enter, which must not repeat the last command).
    void setEndedByRightClick() { m_rightClickEnd = true; }
    bool takeRightClickEnd()
    {
        const bool was = m_rightClickEnd;
        m_rightClickEnd = false;
        return was;
    }
    // The candidates' merge distance in use (0: none merged).
    double merge() const { return m_merge; }

    // The candidates and picks over a viewport.
    void paint(QPainter& p, const dn::Projector& project, const void* view = nullptr) const;
    void setMouseView(const void* view) { m_mouseView = view; }

signals:
    void changed();          // redraw the viewports
    void ended(bool kept);   // the mode is over
    void modeChanged();      // card NPICK-2: started, a pick added or taken off, ended (the canvas and panel show it)

private:
    void readInput();
    void end(bool kept);
    void writeLive();  // card NPICK-2: the picks so far on the node, no undo step
    QPointer<NodeEditorWindow> m_editor;
    dn::nodes::NodeId m_node = 0;
    dn::nodes::Tree m_input;
    std::vector<dn::nodes::pick::Candidate> m_candidates;
    std::vector<dn::nodes::pick::Pick> m_picks, m_before;
    std::optional<QPointF> m_pressAt, m_dragTo;
    Qt::KeyboardModifiers m_pressMods;
    const void* m_mouseView = nullptr;
    const void* m_boxView = nullptr;
    double m_merge = 0;
    bool m_rightClickEnd = false;
};

// Card NPICK-2: the keys and right click that end the pick mode wherever the keyboard is, and the left button in the
// viewports, as an event filter on the application (the main window installs it; the panel tests too). Enter (Return or
// the keypad's) and Space finish, Esc cancels, from any widget of any window (the command line, a viewport, the node
// editor), and the shortcuts and the command line never see them while picking (so they never repeat the last command);
// Space typed into a text field that holds text stays a space. A right button pressed and let go in a view without
// moving (4 pixels) finishes too; the release goes on to the view (which turns or pans as always), and the controller
// remembers it (takeRightClickEnd) so the view's own Enter for that click is not taken as one.
class NodePointPickFilter : public QObject {
public:
    NodePointPickFilter(NodePointPickController* c, std::function<bool(QObject*)> isView, std::function<NodePointPickController::View(QObject*)> viewOf);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    QPointer<NodePointPickController> m_c;
    std::function<bool(QObject*)> m_isView;
    std::function<NodePointPickController::View(QObject*)> m_viewOf;
    QPointer<QObject> m_leftView, m_rightView;
    QPointF m_rightAt;
    bool m_rightMoved = false;
};

// ---- the editor's side (the canvas's buttons, the panel, the node's menu)
// Starts the pick mode for a Pick Points node (through NodeEditorWindow::pointPickStarter; says so when there are no
// viewports to pick in).
void startNodePointPick(NodeEditorWindow* editor, dn::nodes::NodeId id);
// The Anchor shortcut: a Pick Points node put in front of `input` of node `target` (wired to `source`.`out`, or to what
// feeds the input now when source is 0), its Points into the input, then the pick mode started. One undo step. The new
// node's id, 0 when it could not be added.
dn::nodes::NodeId insertPointPick(NodeEditorWindow* editor, dn::nodes::NodeId target, const std::string& input, dn::nodes::NodeId source,
                                  const std::string& out);
// The outputs a Pick Points node could pick on for `target`'s input: geometry or point outputs of nodes that have
// results and do not depend on the target, nearest on the canvas first (at most `limit`).
struct PickSource {
    dn::nodes::NodeId node = 0;
    std::string out;
    QString label;
};
std::vector<PickSource> pointPickSources(NodeEditorWindow* editor, dn::nodes::NodeId target, size_t limit = 12);
// The small pick button next to an input (the canvas): asks which source when the input is not linked, then inserts.
void pickForInput(NodeEditorWindow* editor, dn::nodes::NodeId target, const std::string& input, QWidget* menuParent, const QPoint& globalPos);
// Whether a node's input gets that button: an Anchor's (or Anchor XYZ's) Point.
bool hasPickButton(const std::string& kind, const std::string& input);
