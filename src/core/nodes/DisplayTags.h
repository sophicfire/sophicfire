// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// How display nodes (batch 24 card M, docs/commands/mesh_display_nodes.md) say how their results are drawn: tags on the
// geometry they hand on (user strings "dnurbs.display_*": colour, opacity, line width, point size, symbol style ...).
// The viewport preview reads the tags (displayPreview), Bake gives the objects their colour and drops the tags
// (bakeCopy). Nothing here knows Qt; the window draws the screen-space part (DisplayOverlay) itself.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {
struct Preview;
}

namespace dn::nodes::display {

// ---- tags
// The colour drawn (and baked) for this geometry; opacity (ON_Color's own alpha is transparency) is kept beside it.
void setColour(ON_Geometry& g, const ON_Color& c);
bool colourOf(const ON_Geometry& g, ON_Color& c);
// A number tag (width, size, style, rotation ...); `fallback` when it is not there.
void setNumber(ON_Geometry& g, const wchar_t* key, double v);
double numberOf(const ON_Geometry& g, const wchar_t* key, double fallback);
// A second colour (a symbol's edge, a gradient's far end).
void setColour2(ON_Geometry& g, const ON_Color& c);
bool colour2Of(const ON_Geometry& g, ON_Color& c);
// What it is drawn as: "symbol" (a point drawn as a marker: style, size, rotation, fill, edge, width), "tag" (a text dot
// drawn as plain coloured words beside its point), "legend" (a text dot that is a row of the screen legend, never baked),
// "gradient" (a hatch filled from colour to colour 2 between its gradient end points). Empty: drawn as itself.
void setRole(ON_Geometry& g, const char* role);
std::string roleOf(const ON_Geometry& g);

extern const wchar_t* const kWidth;     // a curve's line width in pixels
extern const wchar_t* const kSize;      // a point's size in pixels; a tag's text size in points
extern const wchar_t* const kStyle;     // a symbol's style (SymbolStyle)
extern const wchar_t* const kRotation;  // a symbol's turn, degrees

enum class SymbolStyle { Dot = 0, Square, Triangle, Diamond, Cross, Plus, Star, Ring, Blob };
const char* symbolStyleName(int style);  // "Dot", "Square" ... (English)

// The geometry with no display tags, ready to put in a model; its colour (if it had one) in `colour`. Null for what is
// never baked (legend rows).
std::unique_ptr<ON_Geometry> bakeCopy(const ON_Geometry& g, ON_Color& colour, bool& coloured);

// ---- drawing
// What the viewport draws over the picture, at a fixed size on the screen.
struct DisplayOverlay {
    struct Symbol {
        ON_3dPoint at;
        int style = 0;
        float size = 6;        // pixels across
        float rotation = 0;    // degrees
        ON_Color fill = ON_Color(0, 0, 0), edge = ON_Color(0, 0, 0);
        float width = 1;       // edge width, pixels
        bool hasEdge = false;
    };
    struct Tag {
        ON_3dPoint at;
        std::string text;
        ON_Color colour = ON_Color(0, 0, 0);
        float size = 10;  // points
        bool boxed = false;  // a dot: the words in a box of the colour
    };
    struct Row {
        ON_Color colour;
        std::string text;
    };
    std::vector<Symbol> symbols;
    std::vector<Tag> tags;
    std::vector<Row> legend;
    bool empty() const { return symbols.empty() && tags.empty() && legend.empty(); }
};

// Adds `g` to the node preview when it is drawn its own way: tagged geometry, a mesh with vertex colours, a dimension or
// text, a hatch, a text dot. False (nothing added) for anything else, which the caller draws as usual. `picked`: the
// node is selected (drawn in `pickColour`).
bool displayPreview(const std::shared_ptr<const ON_Geometry>& g, bool picked, const ON_Color& pickColour, Preview& pv,
                    DisplayOverlay& overlay);

}  // namespace dn::nodes::display
