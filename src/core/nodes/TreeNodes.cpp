// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The tree nodes and the Panel (docs/commands/nodes.md, 数据; batch 22 card C). Each works on whole trees
// (NodeKind::wholeTree): it runs once and reads RunArgs::inTrees, fills RunArgs::outTrees.
#include <algorithm>

#include "core/Tr.h"
#include "core/nodes/NodeKinds.h"

namespace dn::nodes {

namespace {

Port treeIn(const char* name, Type t = Type::Any, Data d = {})
{
    Port p;
    p.name = name;
    p.type = t;
    p.defaults = std::move(d);
    p.optional = true;
    return p;
}
Port treeOut(const char* name, Type t = Type::Any)
{
    Port p;
    p.name = name;
    p.type = t;
    return p;
}

NodeKind treeKind(const char* key, const char* name)
{
    NodeKind k;
    k.key = key;
    k.name = name;
    k.category = "Tree";
    k.wholeTree = true;
    return k;
}

// The paths written in a text input (one per item; an item that is not a path: false and `error`).
bool pathsOf(const Data& d, std::vector<Path>& out, std::string& error)
{
    for (const Value& v : d) {
        const std::string* t = v.asText();
        const auto p = t ? readPath(*t) : std::nullopt;
        if (!p) {
            error = tr("\"%1\" is not a path; write it like {0;1}.", t ? *t : toText(v));
            return false;
        }
        out.push_back(*p);
    }
    return true;
}

}  // namespace

std::vector<NodeKind> treeKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = treeKind("tree.graft", "Graft Tree");
        k.inputs = {treeIn("Tree")};
        k.outputs = {treeOut("Tree")};
        k.run = [](RunArgs& a, std::string&) {
            (*a.outTrees)[0] = graftTree((*a.inTrees)[0]);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("tree.flatten", "Flatten Tree");
        k.inputs = {treeIn("Tree"), treeIn("Path", Type::Text, {Value::text("{0}")})};
        k.outputs = {treeOut("Tree")};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<Path> paths;
            if (!pathsOf(a.in[1], paths, error)) return false;
            (*a.outTrees)[0] = flattenTree((*a.inTrees)[0], paths.empty() ? Path{0} : paths[0]);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("tree.simplify", "Simplify Tree");
        k.inputs = {treeIn("Tree")};
        k.outputs = {treeOut("Tree")};
        k.run = [](RunArgs& a, std::string&) {
            (*a.outTrees)[0] = simplifyTree((*a.inTrees)[0]);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("tree.pathmapper", "Path Mapper");
        k.inputs = {treeIn("Tree"), treeIn("Source", Type::Text, {Value::text("{a;b}")}),
                    treeIn("Target", Type::Text, {Value::text("{b;a}")})};
        k.outputs = {treeOut("Tree")};
        k.run = [](RunArgs& a, std::string& error) {
            const std::string* src = a.in[1].empty() ? nullptr : a.in[1][0].asText();
            const std::string* dst = a.in[2].empty() ? nullptr : a.in[2][0].asText();
            if (!src || !dst) {
                error = tr("Source and Target are needed (such as {a;b} and {b;a}).");
                return false;
            }
            int leftOut = 0;
            if (!mapPaths((*a.inTrees)[0], *src, *dst, (*a.outTrees)[0], &error, &leftOut)) return false;
            if (leftOut > 0)
                a.warnings.push_back(tr("%1 items fell outside their list (an item index too big) and were left out.",
                                        std::to_string(leftOut)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("tree.explode", "Explode Tree");
        k.inputs = {treeIn("Tree")};
        static const char* names[] = {"Branch 0", "Branch 1", "Branch 2", "Branch 3", "Branch 4", "Branch 5", "Branch 6", "Branch 7"};
        for (const char* n : names) k.outputs.push_back(treeOut(n));
        k.run = [](RunArgs& a, std::string&) {
            const Tree& t = (*a.inTrees)[0];
            const size_t n = a.outTrees->size();
            for (size_t b = 0; b < t.branches.size() && b < n; ++b) (*a.outTrees)[b] = Tree::list(t.branches[b].items, t.branches[b].path);
            for (size_t b = t.branches.size(); b < n; ++b) (*a.outTrees)[b] = Tree::list({});
            if (t.branches.size() > n) a.warnings.push_back(tr("%1 branches: only the first %2 have an output.", int(t.branches.size()), int(n)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("tree.entwine", "Entwine");
        for (const char* n : {"A", "B", "C", "D", "E", "F"}) k.inputs.push_back(treeIn(n));
        k.outputs = {treeOut("Tree")};
        k.run = [](RunArgs& a, std::string&) {
            // Each input's items in a branch of its own, {0} for A ... {5} for F; inputs with nothing are left out.
            Tree out;
            for (size_t i = 0; i < a.inTrees->size(); ++i)
                if (!(*a.inTrees)[i].empty()) out.branches.push_back({{int(i)}, (*a.inTrees)[i].flatten()});
            (*a.outTrees)[0] = std::move(out);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("tree.merge", "Merge");
        for (const char* n : {"A", "B", "C", "D", "E", "F"}) k.inputs.push_back(treeIn(n));
        k.outputs = {treeOut("Tree")};
        k.run = [](RunArgs& a, std::string&) {
            std::vector<Tree> given;
            for (const Tree& t : *a.inTrees)
                if (!t.empty()) given.push_back(t);
            (*a.outTrees)[0] = mergeTrees(given);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("tree.branch", "Tree Branch");
        k.inputs = {treeIn("Tree"), treeIn("Path", Type::Text, {Value::text("{0}")})};
        k.outputs = {treeOut("Branch")};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<Path> paths;
            if (!pathsOf(a.in[1], paths, error)) return false;
            Tree out;
            for (const Path& p : paths) {
                const Data* d = (*a.inTrees)[0].find(p);
                if (!d) a.warnings.push_back(tr("There is no branch %1.", pathText(p)));
                out.branches.push_back({p, d ? *d : Data{}});
            }
            (*a.outTrees)[0] = std::move(out);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("tree.stats", "Tree Statistics");
        k.inputs = {treeIn("Tree")};
        k.outputs = {treeOut("Paths", Type::Text), treeOut("Lengths", Type::Integer), treeOut("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            const Tree& t = (*a.inTrees)[0];
            for (const Branch& b : t.branches) {
                a.out[0].push_back(Value::text(pathText(b.path)));
                a.out[1].push_back(Value::integer((long long)b.items.size()));
            }
            a.out[2].push_back(Value::integer((long long)t.branches.size()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("tree.trim", "Trim Tree");
        k.inputs = {treeIn("Tree"), treeIn("Depth", Type::Integer, {Value::integer(1)})};
        k.outputs = {treeOut("Tree")};
        k.run = [](RunArgs& a, std::string& error) {
            const long long* given = a.in[1].empty() ? nullptr : a.in[1][0].asInteger();  // card 40G: an empty item is the default
            const long long depth = given ? *given : 1;
            if (depth < 0) {
                error = tr("Depth cannot be below 0.");
                return false;
            }
            (*a.outTrees)[0] = trimTree((*a.inTrees)[0], int(std::min(depth, 1000LL)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("tree.flip", "Flip Matrix");
        k.inputs = {treeIn("Tree")};
        k.outputs = {treeOut("Tree")};
        k.run = [](RunArgs& a, std::string&) {
            const Tree& t = (*a.inTrees)[0];
            size_t lo = SIZE_MAX, hi = 0;
            for (const Branch& b : t.branches) lo = std::min(lo, b.items.size()), hi = std::max(hi, b.items.size());
            if (!t.branches.empty() && lo != hi) a.warnings.push_back(tr("The branches are not all as long: the short ones leave gaps."));
            (*a.outTrees)[0] = flipTree(t);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        // Shows what comes in, as a tree, on the node itself (the canvas draws it); passes it on unchanged.
        NodeKind k = treeKind("panel", "Panel");
        k.category = "Params";
        k.inputs = {treeIn("Data")};
        k.outputs = {treeOut("Data")};
        k.run = [](RunArgs& a, std::string&) {
            (*a.outTrees)[0] = (*a.inTrees)[0];
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

}  // namespace dn::nodes
