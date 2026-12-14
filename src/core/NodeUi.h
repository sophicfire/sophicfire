// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 72A (docs/commands/batch72_node_ecosystem.md, "72A 用节点图做界面"): a node graph that carries a window of its
// own. Some of the graph's inputs are laid out as controls, some of its results as read-outs, so the graph is used
// without the node editor; saved as a tool (card 71F, core/NodeTools.h) the window is the tool's panel.
//
// The idea of a window made from a graph comes from the public documentation of third-party Grasshopper add-ons (Human
// UI, Synapse): concepts only. Names, layout rules, code and look are our own.
//
// The layout is JSON kept in the graph (Graph::ui, the file's "ui"):
//
//   {"title": "Stacked box", "width": 720, "height": 480,
//    "root": {"id": "u1", "type": "column", "items": [
//       {"id": "u2", "type": "columns", "items": [
//          {"id": "u3", "type": "group", "label": "Size", "collapsed": false, "items": [
//             {"id": "u4", "type": "slider", "node": 2, "label": "Height", "min": 0, "max": 20, "step": 0.5},
//             {"id": "u5", "type": "dropdown", "node": 4}]},
//          {"id": "u6", "type": "view3d", "nodes": [8], "height": 220}]}]}}
//
// Item types:
//   containers  column (one under another), columns (side by side), tabs (its items are tab), tab, group (a titled
//               box that folds: "collapsed");
//   controls    slider, number, dropdown, toggle, colour, file, pick, button; bound to a node ("node") and one of its
//               inputs ("port"; none: the node's own value: a Number's Value, a Value List's choice, a Colour Swatch's
//               colour, a Pick from Model's objects);
//   outputs     value (numbers), text, table (the items with their branch), chart (numbers as bars or a line, "style"),
//               view3d (geometry of "nodes", none: what the graph previews at its ends).
// Every item has an id ("u7") that edits name. Plain C++, no Qt; answers in English.

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/NodeTools.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeGraph.h"

class ON_Geometry;

namespace dn::nodeui {

constexpr double kUnset = std::numeric_limits<double>::quiet_NaN();

struct Item {
    std::string id;     // "u3": unique in its layout (normalise gives the missing ones)
    std::string type;   // see the top of this file
    std::string label;  // shown; empty: from the node (its name, else what it feeds, else its kind)
    nodes::NodeId node = 0;
    std::string port;   // a control's input, an output's output (empty: the node's own value / its first output)
    std::vector<nodes::NodeId> nodes;  // view3d: the nodes drawn (empty: the graph's previewed ends)
    double min = kUnset, max = kUnset, step = kUnset;  // slider, number (unset: a Slider node's own Min and Max)
    int decimals = -1;      // slider, number, value: shown decimals (-1: as needed)
    bool collapsed = false;  // group
    std::string action;     // button: "press" (a Button node), "compute", "bake" (the results added to the model)
    std::string filter;     // file: "*.csv *.txt"
    bool save = false;      // file: a file to write (a save dialog) instead of one to read
    std::string style;      // chart: "bars" (default) or "line"
    int height = 0;         // outputs: the height in pixels (0: the type's own)
    std::vector<Item> items;  // containers
};

struct Layout {
    std::string title;
    int width = 0, height = 0;  // the window's size (0: fitted)
    Item root;                  // type "column"
};

// ---- types
bool isContainer(const std::string& type);
bool isControl(const std::string& type);
bool isOutput(const std::string& type);
bool knownType(const std::string& type);
const std::vector<std::string>& allTypes();  // in the order above

// ---- JSON
json::Value toJson(const Item& it);
json::Value toJson(const Layout& l);
std::optional<Item> itemFromJson(const json::Value& v, std::string* why = nullptr);
std::optional<Layout> layoutFromJson(const json::Value& v, std::string* why = nullptr);
std::optional<Layout> layoutFromText(const std::string& text, std::string* why = nullptr);
std::string layoutText(const Layout& l, int indent = 0);

// ---- kept in the graph
// The graph's layout; nothing when it has none (or it cannot be read: `why`).
std::optional<Layout> layoutOf(const nodes::Graph& g, std::string* why = nullptr);
// Stores it in the graph (ids given first); null takes the window away.
void setLayout(nodes::Graph& g, const Layout* l);
// Whether a graph's text (.dnnodes, a tool's graph) has a window.
bool graphTextHasUi(const std::string& graphText);

// ---- making and editing
// A layout made from the graph: its inputs as controls (in reading order; the canvas's comment frames as groups, or as
// tabs when there are three or more), its results as read-outs beside them (one 3-D view for the geometry, a value or
// text for each other end), and an "Add to model" button.
Layout autoLayout(const nodes::Graph& g, const std::string& title = {});
// Gives every item without an id one ("u<n>"), and the root type column.
void normalise(Layout& l);
Item* find(Layout& l, const std::string& id);
const Item* find(const Layout& l, const std::string& id);
// The container holding `id` (null for the root or an unknown id).
Item* parentOf(Layout& l, const std::string& id);
// Adds an item (with any items in it) into a container (empty: the root) at `index` (-1 or past the end: last). Its id,
// or empty and `why` (not a container, a tab outside tabs, an unknown type ...).
std::string addItem(Layout& l, const std::string& parent, int index, Item item, std::string* why = nullptr);
bool removeItem(Layout& l, const std::string& id, std::string* why = nullptr);
bool moveItem(Layout& l, const std::string& id, const std::string& parent, int index, std::string* why = nullptr);
// Changes an item's fields (the keys of `fields`, as in the JSON; "items" left alone; an id never changes).
bool editItem(Layout& l, const std::string& id, const json::Value& fields, std::string* why = nullptr);
// What is wrong with the layout against this graph (a node gone, a port it lacks, a control that cannot set it ...).
std::vector<std::string> problems(const Layout& l, const nodes::Graph& g);

// Every input of the graph a control can be bound to, as items not yet placed (no id), in reading order.
std::vector<Item> bindableInputs(const nodes::Graph& g);
// Every result a read-out can show (non-geometry outputs as value or text, geometry as view3d).
std::vector<Item> bindableOutputs(const nodes::Graph& g);

// ---- using it
// The label shown for an item.
std::string labelOf(const nodes::Graph& g, const Item& it);
// A control's value now, as typed ("5", "Yes", "Large", "#2080e0", a path, "2 objects").
std::string controlValue(const nodes::Graph& g, const Item& it);
// A slider's or number's range: its own, else the Slider node's Min and Max, else around the value.
std::pair<double, double> rangeOf(const nodes::Graph& g, const Item& it);
// A dropdown's choices (as shown) and which is chosen now (-1: none of them).
std::vector<std::string> choicesOf(const nodes::Graph& g, const Item& it, int* chosen = nullptr);
// Sets a control's value as typed (pick: the objects' lasting ids "{...}" separated by ';' or spaces); the node and
// everything after it are dirty. False and `why` when the value does not suit it.
bool setControl(nodes::Graph& g, const Item& it, const std::string& value, std::string* why = nullptr);
// A button bound to a Button node held down (true) or let go.
bool press(nodes::Graph& g, const Item& it, bool down);

// What an output shows, read from the last computed results.
struct Readout {
    std::vector<double> numbers;
    std::vector<std::string> texts;
    std::vector<std::vector<std::string>> rows;  // table: path, index, value
    std::vector<std::shared_ptr<const ON_Geometry>> geometry;  // view3d
    std::string error;  // the node failed or was not computed
};
Readout readOutput(const nodes::Graph& g, const Item& it);
// One line for an output ("Area = 12.5", "3 objects").
std::string readoutText(const nodes::Graph& g, const Item& it);

// The layout as text, one item a line, indented: id, type, label, what it is bound to and its value now.
std::string describe(const Layout& l, const nodes::Graph& g);

// ---- a tool's panel (card 71F)
// The options of a tool as its panel's graph has them now (only the ones that differ from the default when `changed`).
nodetools::Values toolValues(const nodetools::NodeTool& t, const nodes::Graph& g, bool changedOnly = false);
// The objects each geometry input of the tool holds in the panel's graph (lasting ids).
std::vector<std::vector<std::string>> toolPicks(const nodetools::NodeTool& t, const nodes::Graph& g);
// The command line that runs the tool with those options ("StackedBox Height=8 Size=Large").
std::string toolLine(const nodetools::NodeTool& t, const nodes::Graph& g);

}  // namespace dn::nodeui
