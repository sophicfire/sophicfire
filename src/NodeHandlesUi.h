// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 44D (docs/commands/nodes_handles.md): the node handles shown in the viewports and dragged there. This part knows
// the node editor and a view (rays, a projector, the construction plane, snaps) but not the viewport widget, so the
// panel tests drive it without one; MainWindowNodeHandles.cpp hooks it to the viewports.

#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <functional>
#include <optional>
#include <vector>

#include "core/Picking.h"
#include "core/nodes/Handles.h"

class NodeEditorWindow;
class QMenu;
class QPainter;

// The node's right-click menu: Viewport Handles (pin them; an arrow along X, Y or Z for each number input). Each change is
// one undo step; nothing computes again for it.
void addNodeHandleActions(QMenu& menu, NodeEditorWindow* editor, dn::nodes::NodeId id);
class QTimer;

class NodeHandleController : public QObject {
    Q_OBJECT
public:
    // One viewport as the handles need it.
    struct View {
        dn::Projector project;                                     // world to widget pixels
        std::function<ON_Line(const QPointF&)> ray;                // widget pixels to a view ray
        ON_Plane cplane = ON_Plane::World_xy;
        double gridStep = 0;                                       // Grid Snap on: its step (0: off)
        std::function<std::optional<ON_3dPoint>(const QPointF&)> snap;  // an object snap under the cursor
    };
    explicit NodeHandleController(NodeEditorWindow* editor);

    // The handles of the selected (and pinned) nodes, read again from the graph; not while a drag is under way.
    void refresh();
    const std::vector<dn::nodes::handles::Handle>& handles() const { return m_handles; }
    bool shown() const;  // the editor's Preview is on and there are handles
    int hovered() const { return m_hover; }
    bool dragging() const { return m_drag.has_value(); }
    // The dragged handle's value now (what the viewports draw), else the handle's own.
    dn::nodes::handles::HandleValue shownValue(int index) const;

    // ---- the mouse (widget pixels). Each returns true when it took the event.
    bool hover(const View& v, const QPointF& at);  // true when the hovered handle changed
    bool press(const View& v, const QPointF& at, Qt::KeyboardModifiers mods);
    bool move(const View& v, const QPointF& at, Qt::KeyboardModifiers mods);
    bool release(const View& v, const QPointF& at, Qt::KeyboardModifiers mods);
    void cancel();  // Esc: back to the value before the drag (its undo step taken back)

    // A value typed for a handle (one undo step). False when it does not read or the handle cannot change.
    bool typeValue(int index, const QString& text);
    // A click on a handle without dragging asks for a value: the text typed, or nothing (cancelled). Unset: no asking.
    std::function<std::optional<QString>(const dn::nodes::handles::Handle&, const QString& current)> ask;

    // Draws the handles over a viewport (after everything else).
    // `view`: which viewport this is; the value label is written only in the one the mouse is in (setMouseView), or in
    // every one when none is set.
    void paint(QPainter& p, const dn::Projector& project, const void* view = nullptr) const;
    void setMouseView(const void* view) { m_mouseView = view; }

    // While dragging: the values are written to the graph at most once a frame and only when the graph is not computing
    // (a pass under way is not thrown away); the last value is written on release.
    struct Stats {
        int moves = 0;    // mouse moves in the latest drag
        int writes = 0;   // values written to the graph in it
        int passes = 0;   // computing passes that ended during it
        double dragMs = 0;
    };
    const Stats& stats() const { return m_stats; }

signals:
    void changed();  // redraw the viewports

private:
    void writePending(bool final);
    void tick();
    QPointer<NodeEditorWindow> m_editor;
    std::vector<dn::nodes::handles::Handle> m_handles;
    int m_hover = -1, m_pressed = -1;
    std::optional<dn::nodes::handles::Drag> m_drag;
    QPointF m_pressAt;
    bool m_recorded = false;  // the drag's undo step is made
    std::optional<dn::nodes::handles::HandleValue> m_pending;
    QElapsedTimer m_sinceWrite, m_dragClock;
    QTimer* m_timer = nullptr;
    Stats m_stats;
    bool m_refreshWanted = false;
    const void* m_mouseView = nullptr;
};
