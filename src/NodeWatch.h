// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 40K (docs/commands/batch40_plan.md, docs/commands/nodes.md): watching a port's value. Right-click a port, Watch
// This Value: a bubble pinned beside the port says the value's type, how many items and branches it has and its first
// items (a tree by branch, at most 3 branches x 4 items; geometry as its kind and box size), and follows every
// recompute; it can be dragged aside and closed with its x. At most 12 in a graph. A watch is kept in the node's props
// as "watch.out.<port>" / "watch.in.<port>" = "dx,dy" (where the bubble sits from the port), so it is saved with the
// graph (the file format's version unchanged) and undone like any change. Below full detail (card 40H) a bubble is a dot.
// Our own look: a pale card with a teal edge and a dashed leader to the port.

#include <QGraphicsObject>
#include <QPointF>
#include <QStringList>
#include <optional>
#include <string>
#include <vector>

#include "core/nodes/NodeGraph.h"

class NodeEditorWindow;

namespace nodewatch {

constexpr int kMax = 12;
// The props key of a watch: "watch.out.Points", "watch.in.Curve".
std::string key(bool input, const std::string& port);
bool isWatchKey(const std::string& key);

struct Spec {
    dn::nodes::NodeId node = 0;
    bool input = false;
    std::string port, key;
    int index = -1;   // the port's place among the kind's inputs (or outputs)
    QPointF offset;   // the bubble's top-left from the port, in canvas units
};
// The watches of a graph, ports the kinds still have only, in the nodes' order.
std::vector<Spec> all(const dn::nodes::Graph& g);
// The watches of one node.
std::vector<Spec> of(const dn::nodes::Graph& g, const dn::nodes::Node& n);
int count(const dn::nodes::Graph& g);
QPointF defaultOffset(bool input);
std::string offsetText(const QPointF& p);
QPointF readOffset(const std::string& text, bool input);

// The tree at a port: an output's as computed (null before that), an input's as it receives it (its links' trees, or
// its own value), before its own modifiers. Borrowed when it can be, else made in `keep`.
const dn::nodes::Tree* treeAt(const dn::nodes::Graph& g, dn::nodes::NodeId id, bool input, const std::string& port, dn::nodes::Tree& keep);
// One item, short: text and numbers as written; geometry its kind and box size ("Curve 10 x 5 x 0").
QString itemText(const dn::nodes::Value& v);

// What a bubble says.
struct Content {
    QString head;        // "Points · Point"
    QString summary;     // "24 items in 3 branches", "Not computed yet"
    QStringList lines;   // the first items (per branch for a tree)
    bool computed = false, failed = false;
    size_t items = 0, branches = 0;
};
Content content(const dn::nodes::Graph& g, const Spec& s);

}  // namespace nodewatch

// A watch's bubble on the canvas. Its position is the port's; the card sits at the spec's offset from it.
class WatchItem : public QGraphicsObject {
public:
    WatchItem(NodeEditorWindow* editor, const nodewatch::Spec& spec);
    const nodewatch::Spec& spec() const { return m_spec; }
    void setSpec(const nodewatch::Spec& s);
    const nodewatch::Content& content() const { return m_content; }
    void setContent(nodewatch::Content c);
    static constexpr double kWidth = 210;
    QRectF cardRect() const;   // item coordinates
    QRectF closeRect() const;  // the x
    QRectF boundingRect() const override;
    QPainterPath shape() const override;
    void paint(QPainter* p, const class QStyleOptionGraphicsItem*, QWidget*) override;
    static QColor colour();
    // Below the canvas's full detail: only a dot at the port.
    bool dotOnly() const;

protected:
    void mousePressEvent(class QGraphicsSceneMouseEvent* e) override;
    void mouseMoveEvent(class QGraphicsSceneMouseEvent* e) override;
    void mouseReleaseEvent(class QGraphicsSceneMouseEvent* e) override;

private:
    NodeEditorWindow* m_editor;
    nodewatch::Spec m_spec;
    nodewatch::Content m_content;
    double m_height = 40;
    bool m_dragging = false, m_moved = false, m_closing = false;
    QPointF m_pressScene, m_pressOffset;
};
