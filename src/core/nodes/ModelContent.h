// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 24 card N (docs/commands/model_inputs_nodes.md): what the model-access nodes pass along and what Bake does with
// it. Two things travel on the links besides plain geometry:
//
//   Object attributes   a geometry value may carry its layer, name, colour, linetype, print colour and width, hidden and
//                       locked, display mode, annotation style and user text, as user strings on the geometry
//                       ("dnurbs.layer" ...). Query Model Objects gives objects so; Model Object and the attribute nodes
//                       read and set them; transforms keep them (a copied geometry keeps its user strings); Bake puts them
//                       on the new object and takes the strings off the geometry.
//   Content             a definition for the model (a layer, a block definition, a linetype, a hatch pattern, an
//                       annotation style, a named view, the earth location, the drafting scales), as a ContentObject: a
//                       value of geometry type that is neither drawn nor baked as an object. Bake adds or updates the
//                       definition in the model, in the same undo step as the objects (definitions first).
//
// Colours travel as text "#rrggbb" (what the Bricks and clustering nodes already give).

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/nodes/NodeValue.h"

namespace dn::nodes::model {

// ---- colours
// "#rrggbb", "#rgb", "r,g,b" (0-255), "r,g,b,a" or a few names (red, green, blue, black, white, grey ...); none otherwise.
std::optional<ON_Color> readColour(const std::string& text);
std::string colourText(const ON_Color& c);  // "#rrggbb"

// ---- object attributes
struct Attrs {
    std::optional<std::string> name, layer, linetype, displayMode, style, uuid, hatchPattern;
    std::optional<ON_Color> colour, printColour;
    std::optional<double> printWidth;
    std::optional<bool> hidden, locked;
    std::optional<std::vector<std::pair<std::string, std::string>>> userText;
};
Attrs attrsOf(const ON_Geometry& g);
// `g` (copied) with the attributes `a` gives set over its own.
std::shared_ptr<ON_Geometry> withAttrs(const ON_Geometry& g, const Attrs& a);
// Writes the given attributes onto `g` / takes every attribute string off it.
void putAttrs(ON_Geometry& g, const Attrs& a);
void stripAttrs(ON_Geometry& g);

// A layer's full name ("Parent::Child"); the index of the layer with that full name, else (when only one has it) that
// plain name, any case; -1 when none.
std::string layerPath(const Document& doc, int index);
int findLayer(const Document& doc, const std::string& path);
// The layer with that full name, made (with its parents) when missing. -1 for an empty name.
int ensureLayer(Document& doc, const std::string& path);
// The object's geometry carrying its attributes (layer path, name, colour, linetype ... user text, id).
Value objectValue(const Document& doc, const Object& o);
// The model object a value came from (its "dnurbs.uuid"), if it is still there.
const Object* sourceObject(const Document& doc, const ON_Geometry& g);

// Wildcard match as a person types it: '*' any run, '?' one character, any case; an empty pattern matches all.
bool wildcard(const std::string& pattern, const std::string& text);

// ---- content
class ContentObject : public ON_Geometry {
    ON_OBJECT_DECLARE(ContentObject);

public:
    ContentObject() = default;
    std::string kind;                                       // "layer", "block", "linetype", "hatchpattern", "style", "view", "location", "drafting"
    std::map<std::string, std::string> fields;              // its settings, as text
    std::vector<std::shared_ptr<const ON_Geometry>> members;  // a block's objects (with their attributes)
    std::shared_ptr<const ON_Object> payload;               // a linetype, hatch pattern or dimension style as openNURBS keeps it
    std::string field(const std::string& k, const std::string& fallback = {}) const
    {
        const auto it = fields.find(k);
        return it == fields.end() ? fallback : it->second;
    }
    int Dimension() const override { return 3; }
    bool GetBBox(double*, double*, bool = false) const override { return false; }
    bool Transform(const ON_Xform&) override { return true; }
    bool IsValid(ON_TextLog* = nullptr) const override { return !kind.empty(); }
};
Value content(std::shared_ptr<ContentObject> c);
const ContentObject* contentOf(const Value& v);
// What a content value says in words ("Layer Walls").
std::string contentText(const ContentObject& c);

// ---- baking (core/nodes/Bake.cpp calls these inside its undo step)
// Puts a definition into the model (adds or updates). False with `why` when it cannot.
bool applyContent(Document& doc, const ContentObject& c, std::string* why = nullptr);
// Adds `g` with the attributes it carries (layer made when missing; the strings taken off). 0 when it is not added.
ObjectId addWithAttrs(Document& doc, const ON_Geometry& g);

// ---- what only the window can do (it sets these at start-up; the tests may too). Each may be empty.
struct ModelHooks {
    // Zoom Extents: shows `box` (empty: every object) in the viewport named so (empty: the active one), `border` round it
    // as a fraction. Model Viewport: puts a viewport's camera there. False when there is no such viewport.
    std::function<bool(const std::string& viewport, const ON_BoundingBox& box, double border)> zoom;
    std::function<bool(const std::string& viewport, const ON_3dPoint& eye, const ON_3dPoint& target, bool perspective, double lens)> setView;
    // The viewports' titles ("Top", "Perspective" ...).
    std::function<std::vector<std::string>()> viewports;
    // The font families installed on this computer.
    std::function<std::vector<std::string>()> fonts;
    // Reads a picture file (PNG, JPEG, BMP ...): its size and pixels as 0xAARRGGBB, rows from the top. Without it only
    // uncompressed BMP and PPM files are read (ImportImage.cpp).
    std::function<bool(const std::string& path, int& width, int& height, std::vector<unsigned>& argb)> readImage;
};
ModelHooks& modelHooks();

}  // namespace dn::nodes::model
