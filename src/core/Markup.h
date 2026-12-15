// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Markup (docs/commands/markup.md): marks drawn on a picture of the viewports, worked out back into the model (which
// objects, where on them), and saved with the model, the views and what was done lately, so a problem can be found
// and seen again exactly.

#include <functional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/Picking.h"

namespace dn {

// One viewport as it was when the picture was taken. Positions on it are in its own pixels.
struct MarkupView {
    std::string name;
    int x = 0, y = 0, width = 0, height = 0;  // where it is in the picture
    Projector project;                        // world point -> its pixels
    std::function<double(const ON_3dPoint&)> distance;  // from the viewer (larger is farther)
    std::function<ON_Line(const ON_2dPoint&)> ray;      // the line into the scene through a pixel
    ON_Plane cplane = ON_Plane::World_xy;
    bool shaded = false;
    // The camera, kept to see the view again: name, and value as JSON text.
    std::vector<std::pair<std::string, std::string>> camera;
};

struct MarkupStroke {
    enum class Kind { Pen, Arrow, Text };
    Kind kind = Kind::Pen;
    std::string color;              // "#rrggbb"
    int view = -1;                  // index into the views; -1 when on none
    // In the view's pixels: a pen's path, an arrow's tail and tip; a text's place (baseline start), then the top-left and
    // bottom-right of the box it takes up when known.
    std::vector<ON_2dPoint> points;
    std::string text;               // Text
    int number = 0;     // the mark it belongs to (1, 2, ...): a ring drawn in several strokes shares one; 0: its own
    std::string shape;  // "ellipse" or "rect" when drawn with those tools (closed); "" freehand
};

// A point of a mark worked out in the model.
struct MarkupPoint {
    ON_2dPoint screen;
    ON_3dPoint world = ON_3dPoint::UnsetPoint;
    ObjectId object = 0;  // what it lies on (0: on the construction plane)
    int face = -1;        // the face of a surface or polysurface
    double u = ON_UNSET_VALUE, v = ON_UNSET_VALUE;  // on that face's surface; a curve's parameter in u
};

// An object a mark points at or goes round.
struct MarkupTarget {
    ObjectId id = 0;
    std::string type, name, layer;
    int face = -1;         // the face nearest the mark's middle, for surfaces and polysurfaces
    MarkupPoint nearest;   // the object's point nearest the mark's middle (or the arrow's tip, the text's place)
    double inside = 0;     // a closed mark: the share of the object's drawn points inside it
};

struct MarkupResolved {
    bool closed = false;  // a pen mark that comes back to where it started: it goes round something
    std::vector<MarkupPoint> path;      // up to 40 points along it
    std::vector<MarkupTarget> targets;  // first the one it is most about
};

// A numbered mark: one or more strokes, worked out, and how it relates to the others.
struct MarkupMark {
    int number = 0;
    MarkupStroke stroke;       // its strokes as one (a ring drawn in pieces: its points in order round its middle)
    int strokes = 0;           // how many strokes it was drawn with
    MarkupResolved resolved;
    int pointsAt = 0;          // an arrow: the mark its tip touches or is inside
    int about = 0;             // a text: the arrow whose tail it is beside, otherwise the mark it is beside
    std::vector<MarkupTarget> meant;  // what it is about in the end: its own targets, else through pointsAt / about
    std::vector<std::vector<ON_2dPoint>> parts;  // its strokes as drawn

    // A pen mark drawn as an arrow (a short stroke by one end, or a hook back at the end): its path from tail to tip.
    bool drawnArrow = false;
    std::vector<ON_2dPoint> arrowPath;
    // A straight pen line drawn along one of an object's own axes (through its middle, along its x, y or z).
    ObjectId axisOf = 0;
    char axisName = 0;  // 'x', 'y', 'z' of the object's frame
    ON_Line axis;
    // An arrow (drawn or with the arrow tool) that bends round: the axis it turns about (another mark's axis, or the
    // object's own one it winds round most), and how far: positive turns by the right-hand rule about the axis
    // direction, which is counterclockwise seen from the axis's end looking back.
    ObjectId turnOf = 0;
    char turnAxisName = 0;
    int turnAxisMark = 0;  // the mark whose axis it is, 0 for the object's own
    ON_Line turnAxis;
    double turnDegrees = 0;
};

// The model point under a pixel of a view: on the nearest face (shaded views) or a curve or edge within a few pixels,
// otherwise on the construction plane.
MarkupPoint markupPointAt(const Document& doc, const MarkupView& view, const ON_2dPoint& at);
MarkupResolved resolveMarkup(const Document& doc, const MarkupView& view, const MarkupStroke& stroke);

struct MarkupRecord {
    std::string note;     // what the problem is, as typed
    std::string created;  // "2026-11-10 14:03:05"
    std::string version;  // the build (git commit)
    std::string modelPath;  // the open file, if any
    std::vector<MarkupView> views;
    std::vector<MarkupStroke> strokes;
    std::vector<std::string> log;  // recent commands (CommandRunner::recentLog)
    std::string running;           // a command running when the picture was taken, and its prompt
};

// 说明.json and 说明.md for a record (each mark worked out against `doc`).
std::vector<MarkupMark> resolveMarks(const Document& doc, const MarkupRecord& r);
// `resolved`: the marks already worked out (writeMarkup works them out once for both files); null: worked out here.
std::string markupJson(const Document& doc, const MarkupRecord& r, const std::vector<MarkupMark>* resolved = nullptr);
std::string markupText(const Document& doc, const MarkupRecord& r, const std::vector<MarkupMark>* resolved = nullptr);
// Writes 模型.3dm, 说明.json and 说明.md into `dir` (made if needed); "" when all went well, otherwise why not.
// `withModel` false: 说明.json and 说明.md only (the window writes 模型.3dm itself, off the main thread).
std::string writeMarkup(const Document& doc, const MarkupRecord& r, const std::string& dirUtf8, bool withModel = true);

}  // namespace dn
