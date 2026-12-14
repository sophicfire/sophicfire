// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 47B (docs/commands/batch47_tracery.md, docs/commands/tracery.md §13): dragging the arcs and circles of a
// construction step graph directly. A drag never moves a curve: it changes the graph's free quantities (a root point, a
// radius, a rise, an angle) and the graph is worked out again, so arcs stay exact arcs, tangents stay tangent, copies
// follow and everything downstream follows.
//
// What an arc's handles are depends on how its circle is made (its "hold", what stays put while an end is dragged):
//   centre   circle O r, ends polar on it         centre, rim (radius), ends slide on the circle
//   points   circle3 A B C, arc via:B             the ends and the third point (kept while an end moves)
//   rise     circle3 P H Q, H = apex P Q h        the ends and the rise grip (h kept): r = (c^2/4 + h^2) / 2h
//   radius   circle3 P H Q, H = apexr P Q r       the ends and the rise grip (r kept)
//   tangent  arcto P L Q, arc along:L             the end and the start direction (kept): a chain stays G1
// switchHold rewrites the steps from one hold to another without moving the arc. A circle made from relations drags with
// what they leave free: tangent to three things nothing (it names them), to two and a radius one (its centre runs along
// a locus), touching one thing about a free centre two. A drag can let go of one relation (released); it comes back when
// the circle touches that thing again at the end. An end dropped on a meeting or touching point becomes a meet or touch
// step there (with a rule that keeps that branch). Plain C++ and openNURBS only; nothing here knows the document.

#include <optional>
#include <string>
#include <vector>

#include "core/Tracery.h"

namespace dn::tracery {

// A plane map p -> M p + t: how a copy (an array entry, a mirrored or rotated item, a product's copy) sits relative to
// the item it is made from.
struct Map2 {
    double a = 1, b = 0, c = 0, d = 1;  // M = [a b; c d]
    Vec2 t;
    Vec2 apply(Vec2 p) const { return {a * p.x + b * p.y + t.x, c * p.x + d * p.y + t.y}; }
    Vec2 applyDir(Vec2 v) const { return {a * v.x + b * v.y, c * v.x + d * v.y}; }
    Map2 inverse() const;
    Map2 after(const Map2& first) const;  // this after `first`: p -> this(first(p))
    static Map2 rotation(Vec2 centre, double radians);
    static Map2 mirror(Vec2 through, Vec2 dir);
    static Map2 scaling(Vec2 centre, double k);
};

// One grip on an arc or circle. Positions are in the graph's plane, as shown for the copy the handles were asked for.
struct Handle {
    std::string id;    // "point:P", "slide:P", "centre:K", "radius:K", "rise:H", "turn:L", "fixed:T" (unique in a set)
    std::string role;  // point, slide (on a circle or a line), centre, radius, rise, turn (a direction), fixed (a marker)
    std::string item;  // the step it changes (a fixed one: the step that fixes it)
    std::string circle;  // centre and radius grips: the circle item they belong to
    std::string holds; // in words, what it sets ("where point P is (x, y)", "the angle of P on K", "R", "the rise h")
    Vec2 at;           // the grip
    Vec2 from;         // the other end of its stem (radius: the centre; rise: the chord's middle; turn: the start point)
    bool stem = false;
    bool editable = true;
    bool upstream = false;  // a grip of something the arc's circle is made from (one step up)
    std::string why;        // not editable: why (and what to do instead)
    double value = 0;       // the quantity now: radius, rise, angle (degrees), t on a segment
    bool hasValue = false;
    int dof = -1;                      // a circle's centre: the freedom its relations leave (0-3; -1: not a circle)
    std::vector<std::string> touches;  // the objects a derived circle is tangent to (or passes through)
    Map2 map;                          // the item's own frame to where it is shown
};

// How an arc (a product) is held, and the holds it can switch to without moving.
struct ArcHold {
    std::string product, circle;     // the product and the item its circle is
    std::string hold;                // centre, points, rise, radius, tangent; "derived" (made from relations), "" (not an arc)
    std::vector<std::string> holds;  // what switchHold can make of it now
    std::string why;                 // when it cannot switch, why
};
const std::vector<std::string>& holdNames();  // centre, points, rise, radius, tangent

// A curve key ("foil#2/o1"), a product's name ("foil"), or an item's name (a circle: its own handles) to what is shown.
std::vector<Handle> handlesFor(const Graph& g, const Evaluation& e, const std::string& key);
ArcHold holdOf(const Graph& g, const std::string& product);
// Rewrites the product's circle (and ends) to another hold; the arc does not move. False with why when it cannot.
bool switchHold(Graph& g, const std::string& product, const std::string& hold, std::string* why = nullptr);
// The next hold in holdNames() order that the arc can switch to (cycling), empty when none.
std::string nextHold(const Graph& g, const std::string& product);

// The freedom a circle's step leaves (3 free, 2 tangent to one thing, 1 to two, 0 to three; -1 not a circle) and the
// things it is tangent to.
int freedomOf(const Graph& g, const std::string& item, std::vector<std::string>* touches = nullptr);

struct DragOptions {
    bool snap = true;          // an end dropped near a meeting or touching point becomes a meet / touch step
    double snapRadius = 0;     // in model units (0: 1.5 % of the graph's size)
    std::string release;       // a derived circle: let go of this relation ("*": the one nearest the grab)
};

// Something to draw while dragging (graph plane, as shown).
struct Marker {
    std::string kind;  // touch (a kept tangent point), meet (an intersection the arc ends on), snap (where an end would
                       // join), released (a relation let go), locus (a centre's path), note (a message at a place)
    Vec2 at;
    std::string text;
    std::vector<std::vector<Vec2>> paths;  // locus: its pieces
};

class Drag {
public:
    // Starts dragging handle `handleId` of the curve or product `key`, grabbed at `grab` (graph plane, as shown).
    Drag(const Graph& g, const std::string& key, const std::string& handleId, Vec2 grab, DragOptions o = {});
    bool ok() const { return m_ok; }
    const std::string& why() const { return m_why; }
    // The cursor at `to` (graph plane, as shown): the graph changed and worked out again. False when nothing could move.
    bool move(Vec2 to);
    const Graph& graph() const { return m_graph; }
    const Evaluation& eval() const { return m_eval; }
    const Handle& handle() const { return m_h; }
    std::vector<Handle> handles() const;  // the curve's handles now
    std::vector<Marker> markers() const;
    const std::string& released() const { return m_released; }  // the relation let go, empty when none
    std::string snapLine() const { return m_snap ? m_snap->line : std::string(); }
    // Ends the drag: a snap becomes its step; a released relation comes back when it holds again. The graph to keep
    // (with `last` updated); `note` says what happened in words.
    Graph finish(std::string* note = nullptr);
    double evalMicros() const { return m_evalUs; }  // the last move's working out

private:
    struct Snap {
        Vec2 at;
        std::string line;  // "P = meet A B near:X"
        std::string text;  // "meet A, B"
    };
    struct Target {
        Vec2 at;
        std::string line, text;
    };
    void findTargets();
    bool place(Graph& g, Vec2 q);  // the handle's quantity set for its item-frame point q
    Graph m_start, m_graph, m_original;
    Evaluation m_eval;
    Handle m_h;
    std::string m_key;
    DragOptions m_o;
    Vec2 m_offset;  // grip minus grab
    bool m_ok = false;
    std::string m_why, m_released, m_releasedFrom;
    Item m_releasedItem;       // the step as it was before its relation was let go
    std::string m_helper;      // a point added when letting go (its centre)
    Vec2 m_releasedAt;
    std::vector<Target> m_targets;
    std::optional<Snap> m_snap;
    std::vector<std::vector<Vec2>> m_locus;  // item frame
    std::vector<std::pair<double, Vec2>> m_locusSamples;  // (log r, centre)
    double m_scale = 1, m_evalUs = 0;
};

// One drag start to end without a mouse (what dn.tracery.drag does): the graph after it, or nothing with why.
std::optional<Graph> dragTo(const Graph& g, const std::string& key, const std::string& handleId, Vec2 to, DragOptions o = {},
                            std::string* note = nullptr, std::string* why = nullptr);
// A handle's quantity typed: a radius, a rise, an angle (degrees), t; a point's x,y (both given). False with why.
bool setHandleValue(Graph& g, const std::string& key, const std::string& handleId, const std::vector<double>& value, std::string* why = nullptr);
// Lets go of one relation of a derived circle for good (tangent A B C -> tangent A B r -> touching O X -> circle O r);
// the circle does not move. False with why.
bool releaseRelation(Graph& g, const std::string& item, const std::string& object, std::string* why = nullptr);

// A tangent arc chain: points `ends` reached one after another from `start`, leaving it at `angleDeg`; each arc leaves
// along the direction the one before arrives in (G1). Items <prefix>_p0.., <prefix>_t0.., <prefix>_k0.., products
// <prefix>0... False with why (a name taken, two points the same).
bool addChain(Graph& g, const std::string& prefix, Vec2 start, double angleDeg, const std::vector<Vec2>& ends, std::string* why = nullptr);

// Orders the items so each comes after what it needs, keeping the order otherwise (a snap or a hold switch can make a
// step need a later one). False when the items need each other round in a circle.
bool reorderItems(Graph& g, std::string* why = nullptr);
// The items that need `name`, directly or not (base names, in order).
std::vector<std::string> downstreamOf(const Graph& g, const std::string& name);
// A value by name as worked out ("F", "Fs.2"; a failed step's last valid one), nothing when there is none.
std::optional<Value> valueIn(const Evaluation& e, const std::string& name);
// The handles of a curve or product as JSON (for run_code and MCP): {key, hold, holds, handles: [{id, role, item, at,
// world, editable, why, value, dof, touches, stem_from, upstream}]}.
json::Value handlesJson(const Graph& g, const Evaluation& e, const std::string& key);

}  // namespace dn::tracery
