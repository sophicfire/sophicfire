// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 24 card L (docs/commands/maths_sets_nodes.md): more maths, time, list, set, text and tree nodes, close to what
// Grasshopper users know from its Maths and Sets tabs (only publicly described functions, our own names and code).
// The kinds register themselves with addKindSource (KindsMaths.cpp, KindsTime.cpp, KindsSets.cpp, KindsTrees.cpp);
// this header is what the rest of the program (and the tests) may use of them.

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/nodes/DataTree.h"
#include "opennurbs.h"

namespace dn::nodes {

// The English words (names, ports, categories) the card's kinds use, each also written in QT_TRANSLATE_NOOP so the
// window can translate them (KindsMathsSetsWords.cpp). The tests check every kind of the card is covered.
const std::vector<std::string>& mathsSetsWords();
// The key prefixes of the card's kinds ("maths.", "gate.", "time.", "sets.", "trees.").
const std::vector<std::string>& mathsSetsPrefixes();

// ---- Evaluate (a node whose inputs are the names its expression uses)
// The variable names in an expression, in the order they first appear: names that are not functions (a name before
// "(") and not constants or words of the language (pi, euler, and, or, not, if). Card 38B: e is a variable here.
std::vector<std::string> expressionVariables(const std::string& expression);
// The kind key of an Evaluate node with these variables ("maths.evaluate" for x and y; else "maths.evaluate:a,b").
std::string evaluateKey(const std::vector<std::string>& variables);

// ---- dates and times (Time nodes): a date is text "2026-11-18 09:30:00" (seconds with decimals when they have them),
// a time span text "hh:mm:ss" (hours may pass 24, a leading "-" for a negative span).
// Seconds since 1970-01-01 00:00:00 for a date ("2026-11-18", "2026-11-18 9:30", "2026-11-18T09:30:15.5").
std::optional<double> readDate(const std::string& text);
std::string dateText(double seconds);
// Seconds of a time span ("1:30", "26:00:00", "-0:00:10.5", or a plain number of seconds).
std::optional<double> readSpan(const std::string& text);
std::string spanText(double seconds);

// ---- tree paths
// Whether a path matches a mask such as {0;*}, {?;2}, {*;(0,2,4)}, {(1 to 3);*}: numbers must be equal, ? is any one part,
// * any number of parts (also none), (a,b,c) one of these numbers, (a to b) a number from a to b. Nothing (and `why`)
// when the mask cannot be read.
std::optional<bool> pathMatches(const Path& path, const std::string& mask, std::string* why = nullptr);

// ---- Text Curves: the outlines of some text, made by the window (fonts are Qt's, the core has none). The window sets
// it at start-up (MainWindowNodes.cpp); without it (tests, headless) our own monoline letters are outlined (card 77H).
using TextCurveMaker = std::function<std::vector<std::shared_ptr<const ON_Curve>>(const std::string& text,
                                                                               const std::string& font, double height)>;
void setTextCurveMaker(TextCurveMaker maker);
// Card N-C (docs/commands/node_editor_gh.md): the maker set now (empty without the window), for the other text nodes.
TextCurveMaker currentTextCurveMaker();

}  // namespace dn::nodes
