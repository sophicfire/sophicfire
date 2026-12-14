// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 43C (docs/commands/nodes_loops.md): For Each (by item, branch, connected piece, group, count), feedback through
// the Loop until a condition holds, a Branch that computes one side only, nesting, where an error happened (which
// iteration, which node), Stop and the time limit, keeping one iteration's inside to look at, timing summed over
// iterations, op=build and the file.
#include <atomic>
#include <cmath>
#include <fstream>
#include <sstream>

#include "core/Document.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/LoopBlocks.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/Limits.h"
#include "core/nodes/NodeFile.h"
#include "testing.h"

using namespace dn::nodes;
namespace at = dn::nodes::attr;

namespace {

struct Run {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    Run() { ctx.model = &model; }
    void run()
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    std::vector<double> numbers(NodeId id, size_t o = 0) const
    {
        std::vector<double> v;
        const NodeState* s = g.state(id);
        if (!s || o >= s->outputs.size()) return v;
        for (const Value& x : s->outputs[o])
            if (const auto c = convert(x, Type::Number)) v.push_back(*c->asNumber());
        return v;
    }
    std::string shape(NodeId id, size_t o = 0) const
    {
        const NodeState* s = g.state(id);
        std::string out;
        if (!s || o >= s->trees.size()) return out;
        for (const Branch& b : s->trees[o].branches) out += (out.empty() ? "" : " ") + pathText(b.path) + ":" + std::to_string(b.items.size());
        return out;
    }
    std::string error(NodeId id) const
    {
        const NodeState* s = g.state(id);
        return s ? s->error : "no state";
    }
    std::string warnings(NodeId id) const
    {
        const NodeState* s = g.state(id);
        std::string w;
        if (s)
            for (const std::string& x : s->warnings) w += x + "\n";
        return w;
    }
    size_t output(NodeId id, const char* name) const
    {
        const NodeKind* k = g.kindOf(id);
        const int i = k ? k->outputIndex(name) : -1;
        CHECK(i >= 0);
        return size_t(std::max(i, 0));
    }
};

bool same(const std::vector<double>& a, std::initializer_list<double> b)
{
    if (a.size() != b.size()) return false;
    size_t i = 0;
    for (double x : b)
        if (std::abs(a[i++] - x) > 1e-9) return false;
    return true;
}

dn::json::Value parsed(const std::string& text) { return *dn::json::parse(text); }

NodeId io(Graph& inner, bool input, const std::string& name, double y, const char* type = "Any")
{
    Node n;
    n.kind = input ? kSubnetInput : kSubnetOutput;
    n.x = input ? 0 : 600;
    n.y = y;
    n.props["name"] = name;
    n.props["type"] = type;
    return inner.insert(std::move(n));
}

NodeId block(Graph& g, const char* kind, Graph& inner, const std::string& name)
{
    const NodeId id = g.add(kind, 400, 0);
    g.setProp(id, "name", name);
    CHECK(setInnerGraph(g, id, inner));
    return id;
}

NodeId expr(Graph& g, const char* text, double y = 0)
{
    const NodeId e = g.add("expression", 300, y);
    g.setValue(e, "Expression", {Value::text(text)});
    return e;
}

// Two quads apart (faces 0 and 1 join at points 1 and 4: one piece; face 2 is on its own), with a face attribute "f"
// (10, 20, 30) and two face groups: "left" (faces 0, 1) and "right" (face 2).
std::shared_ptr<const ON_Geometry> twoPieces()
{
    auto m = std::make_shared<ON_Mesh>();
    for (int i = 0; i < 3; ++i) {
        m->m_V.Append(ON_3fPoint(float(i), 0, 0));
        m->m_V.Append(ON_3fPoint(float(i), 1, 0));
    }
    auto quad = [&](int a, int b, int c, int d) {
        ON_MeshFace f;
        f.vi[0] = a, f.vi[1] = b, f.vi[2] = c, f.vi[3] = d;
        m->m_F.Append(f);
    };
    quad(0, 2, 3, 1);
    quad(2, 4, 5, 3);
    const int b = m->m_V.Count();
    m->m_V.Append(ON_3fPoint(10, 0, 0));
    m->m_V.Append(ON_3fPoint(11, 0, 0));
    m->m_V.Append(ON_3fPoint(11, 1, 0));
    m->m_V.Append(ON_3fPoint(10, 1, 0));
    quad(b, b + 1, b + 2, b + 3);
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    auto f = at::makeColumn("f", at::Domain::Face, at::AType::Number, 3);
    f->num = {10, 20, 30};
    auto left = at::makeColumn("left", at::Domain::Face, at::AType::Flag, 3);
    left->flag = {1, 1, 0};
    auto right = at::makeColumn("right", at::Domain::Face, at::AType::Flag, 3);
    right->flag = {0, 0, 1};
    auto a = std::make_shared<at::Attributes>();
    std::shared_ptr<const ON_Geometry> plain = m;
    return at::withAttributes(plain, a->with(f)->with(left)->with(right));
}

// A For Each whose inside gives Piece through "Out" and Piece's Index, Count and Name.
NodeId pieceEcho(Graph& g, const std::string& name)
{
    Graph inner;
    const NodeId piece = inner.add(kLoopPiece, 0, 0);
    const NodeId out = io(inner, false, "Out", 0);
    const NodeId idx = io(inner, false, "Index", 100, "Integer");
    const NodeId nm = io(inner, false, "Name", 200, "Text");
    CHECK(inner.connect(piece, "Piece", out, "Value"));
    CHECK(inner.connect(piece, "Index", idx, "Value"));
    CHECK(inner.connect(piece, "Name", nm, "Value"));
    return block(g, kForEachKind, inner, name);
}

}  // namespace

// For Each by item: the inside once per value, Piece and Index inside, each output a branch per piece; Count.
TEST(node_43c_foreach_by_item)
{
    Run r;
    Graph inner;
    const NodeId piece = inner.add(kLoopPiece, 0, 0);
    const NodeId k = io(inner, true, "K", 100, "Number");
    const NodeId e = expr(inner, "x * a + y");
    CHECK(inner.connect(piece, "Piece", e, "x"));
    CHECK(inner.connect(piece, "Index", e, "y"));
    CHECK(inner.connect(k, "Value", e, "a"));
    const NodeId out = io(inner, false, "R", 0, "Number");
    CHECK(inner.connect(e, "Result", out, "Value"));
    const NodeId fe = block(r.g, kForEachKind, inner, "Each");
    const NodeKind* kind = r.g.kindOf(fe);
    CHECK(kind && isForEachNode(*r.g.node(fe)) && isSubnetNode(*r.g.node(fe)) && blockOf(*r.g.node(fe)) == Block::ForEach);
    CHECK(kind && kind->inputs.size() == 3 && kind->inputs[0].name == kForEachPieces && kind->inputs[1].name == kForEachBy && kind->inputs[2].name == "K");
    CHECK(kind && kind->outputs.size() == 2 && kind->outputs[1].name == kForEachCount);
    r.g.setValue(fe, kForEachPieces, {Value::number(1), Value::number(2), Value::number(3)});
    r.g.setValue(fe, "K", {Value::number(10)});
    r.run();
    CHECK(r.error(fe).empty());
    CHECK(same(r.numbers(fe, 0), {10, 21, 32}));
    CHECK(r.shape(fe, 0) == "{0;0}:1 {1;0}:1 {2;0}:1");
    CHECK(same(r.numbers(fe, 1), {3}));
    // The inside kept is the last piece's; each inner node's runs and time are summed over the pieces.
    const NodeState* s = r.g.state(fe);
    CHECK(s && s->inner && s->inner->state(e) && s->inner->state(e)->runs == 3);
    // Same values again: nothing but the same.
    r.g.markDirty(fe);
    r.run();
    CHECK(same(r.numbers(fe, 0), {10, 21, 32}));
    // No pieces: empty outputs, Count 0, said.
    r.g.setValue(fe, kForEachPieces, {});
    r.run();
    CHECK(r.numbers(fe, 0).empty() && same(r.numbers(fe, 1), {0}));
    CHECK(r.warnings(fe).find("no pieces") != std::string::npos);
}

// By count, by branch; a word By does not know is an error naming the words it knows.
TEST(node_43c_foreach_count_and_branch)
{
    Run r;
    const NodeId fe = pieceEcho(r.g, "Each");
    r.g.setValue(fe, kForEachPieces, {Value::integer(4)});
    r.g.setValue(fe, kForEachBy, {Value::text("count")});
    r.run();
    CHECK(r.error(fe).empty());
    CHECK(same(r.numbers(fe, r.output(fe, "Out")), {0, 1, 2, 3}));
    CHECK(same(r.numbers(fe, r.output(fe, "Index")), {0, 1, 2, 3}));
    CHECK(same(r.numbers(fe, r.output(fe, kForEachCount)), {4}));
    // By branch: a tree of two branches (2 and 3 items), each branch a piece.
    Tree t;
    t.branches.push_back({{0, 0}, {Value::number(1), Value::number(2)}});
    t.branches.push_back({{0, 1}, {Value::number(3), Value::number(4), Value::number(5)}});
    std::string error;
    const auto pieces = forEachPieces(t, "branch", error);
    CHECK(error.empty() && pieces.size() == 2);
    CHECK(pieces.size() == 2 && pieces[1].branches.size() == 1 && pieces[1].branches[0].items.size() == 3 && pieces[1].branches[0].path == Path({0, 1}));
    CHECK(forEachPieces(t, "item", error).size() == 5);
    CHECK(forEachPieces(t, "sideways", error).empty() && error.find("item, branch, connected, group") != std::string::npos);
    r.g.setValue(fe, kForEachBy, {Value::text("sideways")});
    r.run();
    CHECK(r.error(fe).find("not \"sideways\"") != std::string::npos);
    // Count past the node limits is refused before anything runs.
    error.clear();
    CHECK(forEachPieces(Tree::list({Value::integer(100000000)}), "count", error).empty() && !error.empty());
}

// By connected piece and by group: geometry cut into parts that keep their attributes; the group's name inside.
TEST(node_43c_foreach_connected_and_groups)
{
    Run r;
    const NodeId fe = pieceEcho(r.g, "Each");
    r.g.setValue(fe, kForEachPieces, {Value::geometry(twoPieces())});
    r.g.setValue(fe, kForEachBy, {Value::text("connected")});
    r.run();
    CHECK(r.error(fe).empty());
    const size_t o = r.output(fe, "Out");
    const NodeState* s = r.g.state(fe);
    CHECK(s && s->outputs[o].size() == 2);
    std::vector<int> faces;
    std::vector<double> firstF;
    if (s)
        for (const Value& v : s->outputs[o])
            if (const auto* gp = v.asGeometry(); gp && *gp) {
                const ON_Mesh* m = ON_Mesh::Cast(gp->get());
                faces.push_back(m ? m->FaceCount() : -1);
                const auto a = at::attributesOf(*gp);
                const at::Column* f = a ? a->find("f") : nullptr;
                firstF.push_back(f && !f->num.empty() ? f->num[0] : -1);
            }
    CHECK(faces == std::vector<int>({2, 1}));
    CHECK(firstF == std::vector<double>({10, 30}));  // the face attribute went with each part
    // By group: "left" (two faces) and "right" (one), the names from Piece.
    r.g.setValue(fe, kForEachBy, {Value::text("group")});
    r.run();
    CHECK(r.error(fe).empty());
    s = r.g.state(fe);
    CHECK(s && s->outputs[o].size() == 2);
    const size_t nameOut = r.output(fe, "Name");
    std::vector<std::string> names;
    if (s)
        for (const Value& v : s->outputs[nameOut])
            if (const auto* t = v.asText()) names.push_back(*t);
    CHECK(names == std::vector<std::string>({"left", "right"}));
    // A value that is not geometry is one piece by connected, and no piece by group.
    std::string error;
    CHECK(forEachPieces(Tree::list({Value::number(5)}), "connected", error).size() == 1);
    CHECK(forEachPieces(Tree::list({Value::number(5)}), "group", error).empty() && error.empty());
}

// Feedback: a state halved until it is under 1 (Loop Stop), any iteration's inside kept to look at (subnet.show), the
// time and runs of each inner node summed over the iterations.
TEST(node_43c_feedback_until_condition)
{
    Run r;
    Graph inner;
    const NodeId vIn = io(inner, true, "V", 0, "Number");
    const NodeId vOut = io(inner, false, "V", 0, "Number");
    const NodeId half = expr(inner, "x / 2");
    CHECK(inner.connect(vIn, "Value", half, "x"));
    CHECK(inner.connect(half, "Result", vOut, "Value"));
    const NodeId small = expr(inner, "x < 1", 200);
    CHECK(inner.connect(half, "Result", small, "x"));
    const NodeId stop = inner.insert(Node{0, kLoopStop, 300, 300});
    inner.setValue(stop, "Keep", {Value::boolean(true)});
    CHECK(inner.connect(small, "Result", stop, "Stop"));
    const NodeId lp = block(r.g, kLoopKind, inner, "Halve");
    r.g.setValue(lp, "V", {Value::number(100)});
    r.run();
    CHECK(r.error(lp).empty());
    // 100 50 25 12.5 6.25 3.125 1.5625 0.78125: seven halvings, the seventh kept.
    CHECK(same(r.numbers(lp, r.output(lp, "V")), {0.78125}));
    CHECK(same(r.numbers(lp, r.output(lp, kLoopCount)), {7}));
    const NodeState* s = r.g.state(lp);
    CHECK(s && s->inner && s->inner->state(half) && s->inner->state(half)->runs == 7);
    // Iteration 2's inside kept: half gave 12.5 there.
    r.g.setProp(lp, kSubnetShowProp, "2");
    r.run();
    s = r.g.state(lp);
    const NodeState* h = s && s->inner ? s->inner->state(half) : nullptr;
    CHECK(h && !h->outputs.empty() && !h->outputs[0].empty() && std::abs(*convert(h->outputs[0][0], Type::Number)->asNumber() - 12.5) < 1e-9);
    CHECK(h && h->runs == 7);  // the times and runs are still every iteration's
    CHECK(same(r.numbers(lp, r.output(lp, "V")), {0.78125}));  // what comes out is unchanged
    // An iteration that never ran: said, the last inside kept.
    r.g.setProp(lp, kSubnetShowProp, "50");
    r.run();
    CHECK(r.warnings(lp).find("iteration 50") != std::string::npos);
}

// Nesting: a Loop inside a For Each sees the For Each's piece (Max Iterations = Piece); a For Each inside a Loop.
TEST(node_43c_nesting)
{
    Run r;
    Graph count;  // a Loop adding 1 to Sum each iteration
    const NodeId sIn = io(count, true, "Sum", 0, "Number");
    const NodeId sOut = io(count, false, "Sum", 0, "Number");
    const NodeId inc = expr(count, "x + 1");
    CHECK(count.connect(sIn, "Value", inc, "x"));
    CHECK(count.connect(inc, "Result", sOut, "Value"));
    Graph each;
    const NodeId piece = each.add(kLoopPiece, 0, 0);
    const NodeId lp = block(each, kLoopKind, count, "Count Up");
    each.setValue(lp, "Sum", {Value::number(0)});
    CHECK(each.connect(piece, "Piece", lp, kLoopMax));
    const NodeId out = io(each, false, "Sum", 0, "Number");
    CHECK(each.connect(lp, "Sum", out, "Value"));
    const NodeId fe = block(r.g, kForEachKind, each, "Each");
    r.g.setValue(fe, kForEachPieces, {Value::integer(2), Value::integer(5), Value::integer(3)});
    r.run();
    CHECK(r.error(fe).empty());
    CHECK(same(r.numbers(fe, r.output(fe, "Sum")), {2, 5, 3}));
    // A For Each inside a Loop: each iteration squares 1..3 and adds the loop's index; two iterations.
    Graph sq;
    const NodeId p2 = sq.add(kLoopPiece, 0, 0);
    const NodeId off = io(sq, true, "Off", 100, "Number");
    const NodeId e = expr(sq, "x * x + y");
    CHECK(sq.connect(p2, "Piece", e, "x"));
    CHECK(sq.connect(off, "Value", e, "y"));
    const NodeId so = io(sq, false, "Sq", 0, "Number");
    CHECK(sq.connect(e, "Result", so, "Value"));
    Graph outer;
    const NodeId li = outer.insert(Node{0, kLoopIndex, 0, 0});
    const NodeId inner = block(outer, kForEachKind, sq, "Squares");
    outer.setValue(inner, kForEachPieces, {Value::number(1), Value::number(2), Value::number(3)});
    CHECK(outer.connect(li, "Index", inner, "Off"));
    const NodeId all = io(outer, false, "All", 0, "Number");
    CHECK(outer.connect(inner, "Sq", all, "Value"));
    const NodeId loop = block(r.g, kLoopKind, outer, "Twice");
    r.g.setValue(loop, kLoopMax, {Value::integer(2)});
    r.run();
    CHECK(r.error(loop).empty());
    CHECK(same(r.numbers(loop, r.output(loop, "All")), {1, 4, 9, 2, 5, 10}));
    CHECK(r.shape(loop, r.output(loop, "All")) == "{0;0;0}:1 {0;1;0}:1 {0;2;0}:1 {1;0;0}:1 {1;1;0}:1 {1;2;0}:1");
}

// An error inside says which piece (or iteration) and which node; the inside kept is that piece's, so the problems list
// goes to the node, whose error says the piece.
TEST(node_43c_error_location)
{
    Run r;
    Graph inner;
    const NodeId piece = inner.add(kLoopPiece, 0, 0);
    const NodeId circle = inner.add("crv.circle", 300, 0);
    CHECK(inner.connect(piece, "Piece", circle, "Radius"));
    const NodeId out = io(inner, false, "C", 0, "Geometry");
    CHECK(inner.connect(circle, "Circle", out, "Value"));
    const NodeId fe = block(r.g, kForEachKind, inner, "Rings");
    r.g.setValue(fe, kForEachPieces, {Value::number(1), Value::number(0), Value::number(2), Value::number(0)});
    r.run();
    CHECK(r.error(fe).empty());  // the block itself ran; the pieces that failed are warnings
    const std::string w = r.warnings(fe);
    CHECK(w.find("Piece 1: Inside, Circle on Plane: Radius must be more than zero.") != std::string::npos);
    CHECK(w.find("Piece 3") == std::string::npos);  // the same error is said once
    CHECK(r.shape(fe, 0) == "{0;0}:1 {1;0}:0 {2;0}:1 {3;0}:0");
    const NodeState* s = r.g.state(fe);
    const NodeState* c = s && s->inner ? s->inner->state(circle) : nullptr;
    CHECK(c && c->error == "Piece 1: Radius must be more than zero.");
    // In a Loop: "Iteration".
    Graph li;
    const NodeId idx = li.insert(Node{0, kLoopIndex, 0, 0});
    const NodeId r2 = expr(li, "x - 2");
    CHECK(li.connect(idx, "Index", r2, "x"));
    const NodeId c2 = li.add("crv.circle", 300, 0);
    CHECK(li.connect(r2, "Result", c2, "Radius"));
    const NodeId o2 = io(li, false, "C", 0);
    CHECK(li.connect(c2, "Circle", o2, "Value"));
    const NodeId lp = block(r.g, kLoopKind, li, "Grow");
    r.g.setValue(lp, kLoopMax, {Value::integer(5)});
    r.run();
    CHECK(r.warnings(lp).find("Iteration 0: Inside, Circle on Plane: Radius must be more than zero.") != std::string::npos);
    s = r.g.state(lp);
    c = s && s->inner ? s->inner->state(c2) : nullptr;
    CHECK(c && c->error.rfind("Iteration 0: ", 0) == 0);
}

// Stop: from the progress callback, from the cancel flag, and at the node time limit.
TEST(node_43c_stop)
{
    Run r;
    Graph inner;
    const NodeId vIn = io(inner, true, "V", 0, "Number");
    const NodeId vOut = io(inner, false, "V", 0, "Number");
    const NodeId inc = expr(inner, "x + 1");
    CHECK(inner.connect(vIn, "Value", inc, "x"));
    CHECK(inner.connect(inc, "Result", vOut, "Value"));
    const NodeId lp = block(r.g, kLoopKind, inner, "Forever");
    r.g.setValue(lp, kLoopMax, {Value::integer(1000000)});
    r.g.setValue(lp, "V", {Value::number(0)});
    int calls = 0;
    r.ctx.progress = [&](const std::string&, double) { return ++calls < 50; };
    r.run();
    CHECK(r.error(lp) == "Stopped.");
    CHECK(calls == 50);
    // The cancel flag (another thread's Stop).
    std::atomic<bool> cancel{false};
    r.ctx.progress = [&](const std::string&, double) {
        if (++calls > 200) cancel = true;
        return true;
    };
    r.ctx.cancel = &cancel;
    r.g.markDirty(lp);
    r.run();
    CHECK(r.error(lp) == "Stopped." || r.g.state(lp)->stopped);
    r.ctx.cancel = nullptr;
    r.ctx.progress = nullptr;
    // The time limit for one node (here 0.2 s): a million iterations stop with the reason.
    const RunLimits was = runLimits();
    RunLimits quick = was;
    quick.seconds = 0.2;
    setRunLimits(quick);
    r.g.markDirty(lp);
    r.run();
    setRunLimits(was);
    CHECK(r.error(lp).find("longer than one node may") != std::string::npos || r.error(lp).find("time") != std::string::npos);
    // A For Each stops the same way.
    const NodeId fe = pieceEcho(r.g, "Each");
    r.g.setValue(fe, kForEachPieces, {Value::integer(100000)});
    r.g.setValue(fe, kForEachBy, {Value::text("count")});
    calls = 0;
    r.ctx.progress = [&](const std::string&, double) { return ++calls < 30; };
    r.run();
    CHECK(r.error(fe) == "Stopped.");
    r.ctx.progress = nullptr;
}

// Branch: only the side Condition takes is computed (and what both sides share); the other side's nodes, and a panel
// showing them, are not run and say so.
TEST(node_43c_branch_computes_one_side)
{
    Run r;
    Graph inner;
    const NodeId x = io(inner, true, "X", 0, "Number");
    const NodeId shared = expr(inner, "x + 1", 0);
    CHECK(inner.connect(x, "Value", shared, "x"));
    const NodeId yes = expr(inner, "x * 2", 100);
    const NodeId no = expr(inner, "x + 100", 200);
    const NodeId noMore = expr(inner, "x * 3", 300);
    CHECK(inner.connect(shared, "Result", yes, "x"));
    CHECK(inner.connect(shared, "Result", no, "x"));
    CHECK(inner.connect(no, "Result", noMore, "x"));
    const NodeId panel = inner.add("panel", 500, 400);
    CHECK(inner.connect(noMore, "Result", panel, "Data"));
    const NodeId choose = inner.add(kBranchChoose, 400, 100);
    CHECK(inner.connect(yes, "Result", choose, "If True"));
    CHECK(inner.connect(noMore, "Result", choose, "If False"));
    const NodeId out = io(inner, false, "Y", 0, "Number");
    CHECK(inner.connect(choose, "Value", out, "Value"));
    const NodeId br = block(r.g, kBranchKind, inner, "Big?");
    const NodeKind* k = r.g.kindOf(br);
    CHECK(k && isBranchNode(*r.g.node(br)) && k->inputs.size() == 2 && k->inputs[0].name == kBranchCondition);
    r.g.setValue(br, "X", {Value::number(4)});
    r.g.setValue(br, kBranchCondition, {Value::boolean(true)});
    r.run();
    CHECK(r.error(br).empty());
    CHECK(same(r.numbers(br, 0), {10}));  // (4 + 1) * 2
    const NodeState* s = r.g.state(br);
    auto ran = [&](NodeId id) {
        const NodeState* st = s && s->inner ? s->inner->state(id) : nullptr;
        return st && st->revision > 0;
    };
    auto note = [&](NodeId id) {
        const NodeState* st = s && s->inner ? s->inner->state(id) : nullptr;
        return st && !st->notes.empty() && st->notes[0].find("Not computed") != std::string::npos;
    };
    CHECK(ran(shared) && ran(yes) && ran(choose));
    CHECK(!ran(no) && !ran(noMore) && !ran(panel));
    CHECK(note(no) && note(noMore) && note(panel));
    // False: the other side.
    r.g.setValue(br, kBranchCondition, {Value::boolean(false)});
    r.run();
    s = r.g.state(br);
    CHECK(same(r.numbers(br, 0), {315}));  // (4 + 1 + 100) * 3
    CHECK(ran(shared) && ran(no) && ran(noMore) && ran(panel) && !ran(yes) && note(yes));
    // Choose outside a Branch passes If True on and says so.
    const NodeId lone = r.g.add(kBranchChoose, 0, 300);
    r.g.setValue(lone, "If True", {Value::number(1)});
    r.g.setValue(lone, "If False", {Value::number(2)});
    r.run();
    CHECK(same(r.numbers(lone), {1}) && !r.warnings(lone).empty());
}

// op=build makes For Each and Branch with "inside"; setBlock turns a subnet into each and back; the file keeps them.
TEST(node_43c_build_and_file)
{
    Graph g;
    const BuildResult b = buildGraph(g, parsed(R"({"nodes": [
        {"name": "each", "kind": "foreach", "set": {"Pieces": "1;2;3"}, "inside": {
            "nodes": [{"name": "p", "kind": "loop.piece"},
                      {"name": "sq", "kind": "maths.evaluate", "set": {"Expression": "v * v"}},
                      {"name": "out", "kind": "subnet.out", "port": "Sq"}],
            "links": ["p.Piece -> sq.v", "sq.Result -> out.Value"]}},
        {"name": "pick", "kind": "branch", "set": {"Condition": true}, "inside": {
            "nodes": [{"name": "in", "kind": "subnet.in", "port": "A"},
                      {"name": "dbl", "kind": "maths.evaluate", "set": {"Expression": "a * 2"}},
                      {"name": "neg", "kind": "maths.evaluate", "set": {"Expression": "-a"}},
                      {"name": "ch", "kind": "branch.choose"},
                      {"name": "out", "kind": "subnet.out", "port": "B"}],
            "links": ["in.Value -> dbl.a", "in.Value -> neg.a", "dbl.Result -> ch.If True", "neg.Result -> ch.If False", "ch.Value -> out.Value"]}}],
        "links": ["each.Sq -> pick.A"]})"));
    CHECK(b.ok);
    if (!b.ok) std::printf("    build: %s\n", b.error.c_str());
    Run r;
    r.g = g;
    r.run();
    const NodeId each = findNamedNode(r.g, "each"), pick = findNamedNode(r.g, "pick");
    CHECK(each && pick && isForEachNode(*r.g.node(each)) && isBranchNode(*r.g.node(pick)));
    CHECK(same(r.numbers(each, 0), {1, 4, 9}));
    CHECK(same(r.numbers(pick, 0), {2, 8, 18}));
    // The file: read back, the same kinds and results.
    Run back;
    CHECK(readGraph(writeGraph(r.g), back.g));
    back.run();
    CHECK(isForEachNode(*back.g.node(each)) && isBranchNode(*back.g.node(pick)));
    CHECK(same(back.numbers(pick, 0), {2, 8, 18}));
    // setBlock: the Branch into a subnet (Condition goes, the inside stays), then into a For Each and a Loop.
    CHECK(setBlock(back.g, pick, Block::Subnet));
    CHECK(blockOf(*back.g.node(pick)) == Block::Subnet && back.g.kindOf(pick)->inputs.size() == 1);
    CHECK(back.g.node(pick)->prop("name") == "pick");  // a name of its own is kept
    CHECK(setBlock(back.g, pick, Block::ForEach) && isForEachNode(*back.g.node(pick)));
    CHECK(setBlock(back.g, pick, Block::Loop) && isLoopNode(*back.g.node(pick)));
    CHECK(readBlock("for each") == Block::ForEach && readBlock("IF") == Block::Branch && !readBlock("sometimes"));
}

// Freezing inside a For Each: a frozen node keeps the result it had (41A's previousInner), each piece.
TEST(node_43c_freeze_inside)
{
    Run r;
    Graph inner;
    const NodeId piece = inner.add(kLoopPiece, 0, 0);
    const NodeId k = io(inner, true, "K", 100, "Number");
    const NodeId frozen = expr(inner, "x * 1", 100);
    CHECK(inner.connect(k, "Value", frozen, "x"));
    const NodeId e = expr(inner, "x + y", 0);
    CHECK(inner.connect(piece, "Piece", e, "x"));
    CHECK(inner.connect(frozen, "Result", e, "y"));
    const NodeId out = io(inner, false, "R", 0, "Number");
    CHECK(inner.connect(e, "Result", out, "Value"));
    const NodeId fe = block(r.g, kForEachKind, inner, "Each");
    r.g.setValue(fe, kForEachPieces, {Value::number(1), Value::number(2)});
    r.g.setValue(fe, "K", {Value::number(10)});
    r.run();
    CHECK(same(r.numbers(fe, 0), {11, 12}));
    Graph in2;
    CHECK(innerGraphOf(r.g, fe, in2));
    CHECK(in2.setFrozen(frozen, true));
    CHECK(setInnerGraph(r.g, fe, in2));
    r.run();
    r.g.setValue(fe, "K", {Value::number(1000)});
    r.run();
    CHECK(same(r.numbers(fe, 0), {11, 12}));  // the frozen node kept 10
}

// The three example graphs (data/node_examples, the examples window): what they make.
TEST(node_43c_examples)
{
    auto open = [](const char* key, Run& r) {
        std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/data/node_examples/" + key + ".dnnodes", std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        std::string why;
        const bool ok = readGraph(ss.str(), r.g, &why);
        CHECK(ok);
        prepareInnerKinds(r.g);
        r.run();
    };
    auto byName = [](const Graph& g, const char* name) {
        for (const Node& n : g.nodes())
            if (n.prop("name") == name) return n.id;
        return NodeId(0);
    };
    {
        Run r;
        open("loop_setback_tower", r);
        const NodeId floors = byName(r.g, "floors");
        CHECK(same(r.numbers(floors, r.output(floors, kLoopCount)), {20}));
        CHECK(same(r.numbers(floors, r.output(floors, "W")), {4}));  // the width that would come next
        const NodeState* s = r.g.state(floors);
        const size_t fo = r.output(floors, "Floors");
        CHECK(s && s->outputs[fo].size() == 20);
        if (s && s->outputs[fo].size() == 20) {  // the top floor: 8 wide, up to 70
            const ON_BoundingBox bb = (*s->outputs[fo].back().asGeometry())->BoundingBox();
            CHECK(std::abs(bb.m_max.x - bb.m_min.x - 8) < 1e-6 && std::abs(bb.m_max.z - 70) < 1e-6);
        }
    }
    {
        Run r;
        open("loop_facade_split", r);
        const NodeId split = byName(r.g, "split");
        const NodeState* s = r.g.state(split);
        const size_t po = r.output(split, "Panels");
        double area = 0;
        const size_t panels = s ? s->outputs[po].size() : 0;
        if (s)
            for (const Value& v : s->outputs[po])
                if (const auto* gp = v.asGeometry(); gp && *gp) {
                    const ON_BoundingBox bb = (*gp)->BoundingBox();  // flat rectangles on the XZ plane
                    area += (bb.m_max.x - bb.m_min.x) * (bb.m_max.z - bb.m_min.z);
                }
        std::printf("    facade: %zu panels, area %.3f\n", panels, area);
        CHECK(panels > 4 && panels < 64);
        CHECK(std::abs(area - 32 * 18) < 1e-3);  // split, never lost or doubled
    }
    {
        Run r;
        open("loop_growth", r);
        const NodeId tree = byName(r.g, "tree");
        const NodeState* s = r.g.state(tree);
        CHECK(s && s->outputs[0].size() == 127);  // the trunk and 2 + 4 + ... + 64 branches
    }
}
