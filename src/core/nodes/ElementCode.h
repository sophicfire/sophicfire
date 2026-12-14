// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 43B (docs/commands/nodes_code.md, docs/commands/batch43_plan.md): a short program run once for every point (face,
// corner, edge, or once for the whole) of a geometry, reading and writing its attributes and groups (card 43A,
// Attributes.h), moving points, deleting elements and making new points and faces.
//
// The language is our own, grown from the Expression node's (Expression.h): the same numbers, operators, functions and
// precedence, plus local variables, vectors, if / elif / else, for and while loops, and @name for an attribute. A program
// is read and checked once (every error with its line and column), compiled to our own small stack bytecode, then run on
// every element, on all cores: each element reads the geometry as it came in and writes only its own values, and random
// numbers come from (seed, element), so any number of threads gives the same result as one, bit for bit.
//
// The same compiler runs card 43A's per-element expressions (Attribute Expression, Group by Expression), compiled once
// instead of read once per element.

#include <atomic>
#include <chrono>
#include <string>
#include <vector>

#include "core/nodes/Attributes.h"

namespace dn::nodes::code {

struct Options {
    int threads = 0;  // 0: every core; 1: one (the tests compare the two)
    std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max();
    const std::atomic<bool>* cancel = nullptr;  // Stop
    long long maxNewElements = 1000000;         // points and faces a run may make
    long long maxLoopRounds = 10000000;         // rounds of loops one element may run
    double params[3] = {0, 0, 0};               // A, B, C (the node's inputs)
    attr::GeomPtr other;                        // card 44C: a second geometry the code reads (@@name, nearest2() ...)
};

struct Result {
    bool ok = false;
    std::string error;     // "line 3, point 17: ..." (English; the node translates its frame)
    bool stopped = false;  // the time limit or Stop
    attr::GeomPtr geometry;
    std::vector<std::string> warnings;
    size_t removed = 0, added = 0;  // elements deleted, points and faces made
};

// Runs `code` on every element of domain `d` of `g` (which may carry attributes).
Result run(const attr::GeomPtr& g, attr::Domain d, const std::string& code, const Options& o = {});

// The Python variant's answer put on the geometry as run() puts the code's: `columns` (each replacing the attribute of its
// name), the points moved to `moved` (null: not moved), the elements of domain `d` marked in `removed` deleted.
Result apply(const attr::GeomPtr& g, attr::Domain d, const std::vector<std::shared_ptr<attr::Column>>& columns, const std::vector<ON_3dPoint>* moved,
             const std::vector<unsigned char>* removed);

// Only reads and checks it (against the attributes `g` carries): empty when it compiles, else the error.
std::string check(const attr::GeomPtr& g, attr::Domain d, const std::string& code, const attr::GeomPtr& other = nullptr);

// Card 43A's expressions (Attribute Expression, Group by Expression): `text` is one expression of the Expression node's
// language whose bare names are i, n, x y z, nx ny nz and the domain's (and the whole's) number attributes (a vector's as
// name_x, name_y, name_z); every element's value in `out`, computed in parallel. False and `error` ("Element 0: ...")
// when it cannot be read.
bool expressionPerElement(const attr::GeomPtr& g, attr::Domain d, const std::string& text, std::vector<double>& out, std::string& error,
                          const Options& o = {});

// A deterministic number in [0, 1) for (seed, element, k) (KindsAttributes' Random Attribute and the code's rand()).
double hash01(long long seed, size_t i, unsigned k);

// The language in a few lines (MCP describe_node, the node's help).
const char* languageSummary();

}  // namespace dn::nodes::code
