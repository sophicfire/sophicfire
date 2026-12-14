// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The Expression node's own small parser (docs/commands/nodes.md, 节点): numbers, + - * / % ^, brackets, comparisons
// (true is 1), and / or / not, if(c, a, b), the functions sin cos tan asin acos atan atan2 sqrt abs min max pow floor
// ceil round log log10 exp rad deg, the constants pi and euler (2.718...), and named variables. Angles are in radians.
// Card 38B: e is a variable like any other when one of that name is given (Evaluate makes an input e for it); without
// one it still reads as the constant, so older expressions keep their value.

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace dn::nodes {

// The expression's value with these variables; nothing (and `why`, in English with the place) when it cannot be read
// or a name is unknown. Division by zero gives infinity or NaN, as the numbers do; the node reports a non-finite result.
std::optional<double> evaluateExpression(const std::string& text, const std::map<std::string, double>& variables,
                                         std::string* why = nullptr);

// Card 62C: the variable names an expression reads, in the order first met (functions, and / or / not, pi and euler
// left out; e is listed, since a variable of that name is read when one is given). Names may hold UTF-8 letters
// ("层高 * 3").
std::vector<std::string> expressionNames(const std::string& text);

}  // namespace dn::nodes
