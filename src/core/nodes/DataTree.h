// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Data trees (docs/commands/nodes.md, 数据; batch 22 card C): what flows along a link is a list of branches, each with
// a path ({0;1}: a list of whole numbers) and a flat list of values. A plain list is the tree of one branch {0}. The
// Evaluator matches branches before it matches items (Evaluator.h), so a node kind's per-item run never sees a tree.
//
// Port modifiers change a tree on its way into an input or out of an output: Flatten, Graft, Simplify, Reverse.

#include <cstddef>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/nodes/NodeValue.h"

namespace dn::nodes {

using Path = std::vector<int>;

// Card 40F: a path's hash (for Tree's path index).
struct PathHash {
    size_t operator()(const Path& p) const noexcept
    {
        size_t h = 1469598103934665603ull;
        for (int v : p) h = (h ^ size_t(unsigned(v))) * 1099511628211ull;
        return h ^ p.size();
    }
};

struct Branch {
    Path path;
    Data items;
};

struct Tree {
    std::vector<Branch> branches;

    // A plain list: one branch (path {0} unless given).
    static Tree list(Data items, Path path = {0});
    bool empty() const;  // no items in any branch
    size_t count() const;  // items in every branch together
    // Every item, branch after branch.
    Data flatten() const;
    // The branch with this path (null when there is none).
    const Data* find(const Path& path) const;
    // The branch with this path, made (at the end) when there is none.
    Data& at(const Path& path);
    // One plain list (one branch {0}, or none).
    bool isList() const { return branches.size() <= 1 && (branches.empty() || branches[0].path == Path{0}); }

    // Card 40F: at()'s index of the branches by path, so a tree of 100 000 branches is built in linear time (at() looked
    // through every branch). Only at() makes and uses it, on a tree of more than a few branches; it belongs to this
    // object alone (a copy or a move starts without one). It takes in branches added at the end since it last looked and
    // is made again when branches are gone or not where it has them; branch order is never changed by it.
    struct PathIndex {
        std::unordered_map<Path, size_t, PathHash> where;  // the last branch with the path (at() looked from the end)
        size_t indexed = 0;                                // branches [0, indexed) are in `where`
        PathIndex() = default;
        PathIndex(const PathIndex&) {}
        PathIndex(PathIndex&&) noexcept {}
        PathIndex& operator=(const PathIndex&)
        {
            where.clear();
            indexed = 0;
            return *this;
        }
        PathIndex& operator=(PathIndex&&) noexcept
        {
            where.clear();
            indexed = 0;
            return *this;
        }
    };
    PathIndex pathIndex;
};

// "{0;1}" and back ("{0;1}", "0;1", "{ 0 ; 1 }"; "{}" is the empty path). Nothing when it is not a path.
std::string pathText(const Path& path);
std::optional<Path> readPath(const std::string& text);

// Port modifiers, as bits (more than one may be on; they apply as Reverse, Flatten, Graft, Simplify: Flatten and Graft
// together put every item in a branch {0;i} of its own, N-B).
enum Modifier : unsigned {
    ModFlatten = 1u << 0,   // every item into one branch {0}
    ModGraft = 1u << 1,     // every item into a branch of its own: {path;index}
    ModSimplify = 1u << 2,  // the leading path parts every branch shares dropped
    ModReverse = 1u << 3,   // the items of each branch in the opposite order
};
constexpr unsigned kAllModifiers = ModFlatten | ModGraft | ModSimplify | ModReverse;

Tree graftTree(const Tree& t);
Tree flattenTree(const Tree& t, const Path& to = {0});
Tree simplifyTree(const Tree& t);
Tree reverseTree(const Tree& t);
Tree applyModifiers(const Tree& t, unsigned mods);
// Every path cut short by `depth` parts from the end (at least one part kept); branches that then share a path join.
Tree trimTree(const Tree& t, int depth);
// Rows and columns swapped: item j of branch i goes to branch {j}, as its item i.
Tree flipTree(const Tree& t);
// The branches of several trees together; branches with the same path join (in the order given).
Tree mergeTrees(const std::vector<Tree>& trees);

// Path Mapper's rule: a source pattern such as "{a;b}" or "{a;b}(i)" (letters stand for any whole number, numbers must
// match) and a target such as "{b;a}" or "{a;i}" (letters from the source, numbers as they are). A branch the source does
// not match is kept as it is. False and `why` when a pattern cannot be read or the target names a letter the source
// does not have. Card N-G1: an item index in the target that falls outside the list (below 0, as "(i-1)" gives the first
// item) leaves that item out, and the rest are mapped; `leftOut` (when given) counts the ones past the list's far end
// (card NODEGAP: below 0 is the usual shift and is not counted).
bool mapPaths(const Tree& t, const std::string& source, const std::string& target, Tree& out, std::string* why = nullptr,
              int* leftOut = nullptr);

// "F", "G", "S", "R" for the modifiers that are on, in that order (marks on a port); English names for menus.
std::string modifierLetters(unsigned mods);
const char* modifierName(Modifier m);
// For the file: "flatten" "graft" "simplify" "reverse".
std::vector<std::string> modifierWords(unsigned mods);
// Words in the order they apply: "flatten,graft" keeps both; "graft,flatten" is Flatten alone (what it computes).
unsigned modifiersFromWords(const std::vector<std::string>& words);
bool isModifierWord(const std::string& word);

}  // namespace dn::nodes
