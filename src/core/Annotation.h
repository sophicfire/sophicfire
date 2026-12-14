// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Text, Leader and Dot (docs/commands/text_leader_dot.md): annotation text that stays text. Kept as openNURBS text,
// leader and text dot objects, so they go to and from 3dm files as objects Rhino can edit.
//
// Text and leaders are laid out like dimensions (Dimension.h's DimDrawing: lines, arrows and the words lying in their
// plane, model units high). A dot is a label of fixed size on the screen, drawn by the viewport round its point.

#include <functional>
#include <memory>
#include <string>

#include "core/Dimension.h"
#include "opennurbs.h"

namespace dn {

// Text with its lower left corner at `plane`'s origin, reading along its x. `text` (UTF-8) may have several lines
// ('\n'); `height` is the letters' height (0: the style's). Null for empty text.
std::unique_ptr<ON_Text> makeText(const std::string& text, const ON_Plane& plane, double height = 0);
// A leader: an arrow at points[0], through the others, the text after the last (with a short level landing). The
// points are taken onto `cplane`. Null with fewer than two different points or empty text.
std::unique_ptr<ON_Leader> makeLeader(const std::vector<ON_3dPoint>& points, const ON_Plane& cplane, const std::string& text);
// A dot labelled `text` at `at`. Null for empty text.
std::unique_ptr<ON_TextDot> makeDot(const ON_3dPoint& at, const std::string& text);

// Whether `g` is one of these three.
bool isTextAnnotation(const ON_Geometry& g);
// Its words (UTF-8, lines separated by '\n'); empty for anything else.
std::string annotationText(const ON_Geometry& g);
// A copy of a text, leader or dot with other words (and, for text, another letter height when `height` > 0). Null for
// empty text or anything else.
std::unique_ptr<ON_Geometry> withText(const ON_Geometry& g, const std::string& text, double height = 0);
// A text's letter height (its own, or its style's).
double textHeight(const ON_Annotation& a, const ON_DimStyle& style);

// A text or leader laid out for drawing (the words in DimDrawing::text with its lines separated by '\n').
DimDrawing textDrawing(const ON_Text& t, const ON_DimStyle& style, double scale = 1);
DimDrawing leaderDrawing(const ON_Leader& l, const ON_DimStyle& style, double scale = 1);

// A dot's box on the screen, in pixels round its point: half its width and height (the viewport draws it this size).
ON_2dVector dotHalfSize(const ON_TextDot& dot);

// How the program's font sets text, in letter (capital) heights: a line's width, and the step from one line to the
// next. The window installs its font's (so the boxes text is picked by match the words as drawn); without it, a sans
// serif font's are estimated.
struct TextMetrics {
    std::function<double(const std::string&)> width;
    double lineStep = 1.6;
};
void setTextMetrics(TextMetrics m);
// A line's width in letter heights (the installed metrics, or the estimate).
double roughTextWidth(const std::string& line);

}  // namespace dn
