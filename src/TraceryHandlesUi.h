// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 47B (docs/commands/tracery.md §13): a tracery arc's grips in the viewports. With one tracery curve selected its
// grips show (they depend on how the arc is held); dragging one changes the graph's free quantities and the graph is
// worked out again at every move (the curves follow at once, copies too, nothing recorded); the release keeps the
// result as one undo step. Right-click on a grip switches what the arc holds (it does not move); Alt at the press lets
// go of the relation nearest the grab; Shift turns snapping off; Esc puts everything back. This part knows the document
// and a view (rays, a projector) but not the viewport widget; MainWindowTraceryHandles.cpp hooks it up.

#include <QObject>
#include <QPointF>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Picking.h"
#include "core/TraceryDrag.h"

namespace dn {
class Document;
}
class QPainter;

class TraceryHandleController : public QObject {
    Q_OBJECT
public:
    struct View {
        dn::Projector project;                       // world to widget pixels
        std::function<ON_Line(const QPointF&)> ray;  // widget pixels to a view ray
    };
    explicit TraceryHandleController(dn::Document& doc, QObject* parent = nullptr);
    ~TraceryHandleController() override;

    // The grips of the selected tracery curve, read again (not while dragging).
    void refresh();
    bool shown() const { return !m_handles.empty(); }
    bool dragging() const { return m_drag != nullptr; }
    const std::vector<dn::tracery::Handle>& handles() const { return m_handles; }
    const std::string& graphName() const { return m_name; }
    const std::string& curveKey() const { return m_key; }
    int hovered() const { return m_hover; }

    // ---- the mouse (widget pixels); each true when it took the event
    bool hover(const View& v, const QPointF& at);
    bool press(const View& v, const QPointF& at, Qt::MouseButton button, Qt::KeyboardModifiers mods);
    bool move(const View& v, const QPointF& at, Qt::KeyboardModifiers mods);
    bool release(const View& v, const QPointF& at, Qt::KeyboardModifiers mods);
    void cancel();  // Esc: the curves as before the drag, nothing kept

    void paint(QPainter& p, const dn::Projector& project) const;

    struct Stats {
        int moves = 0;
        double meanMs = 0, maxMs = 0;  // a move: the graph worked out and the curves swapped in
        double graphUs = 0;            // the last move's working out alone
    };
    const Stats& stats() const { return m_stats; }
    const std::string& lastNote() const { return m_note; }
    std::vector<dn::tracery::Marker> markers() const;

signals:
    void changed();                  // redraw the viewports
    void message(const QString& s);  // a line for the command history

private:
    std::optional<ON_3dPoint> onPlane(const View& v, const QPointF& at) const;
    dn::tracery::Vec2 planeXY(const ON_3dPoint& p) const;
    ON_3dPoint world(dn::tracery::Vec2 p) const;
    int pick(const View& v, const QPointF& at) const;
    void swapIn(const dn::tracery::Evaluation& e);
    void restore();

    dn::Document& m_doc;
    std::optional<dn::tracery::Graph> m_graph;
    dn::tracery::Evaluation m_eval;
    std::string m_name, m_key;
    std::vector<dn::tracery::Handle> m_handles;
    std::unique_ptr<dn::tracery::Drag> m_drag;
    std::map<std::string, std::uint64_t> m_ids;  // curve key -> object
    std::map<std::uint64_t, std::shared_ptr<const ON_Geometry>> m_saved;
    int m_hover = -1;
    bool m_rightPressed = false;
    Stats m_stats;
    std::string m_note;
};
