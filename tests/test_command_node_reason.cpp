// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// A command node that cannot finish says why (2026-12-06, the user's Live Solver graph): a MultiPipe node fed curves
// two of which meet at about 7 degrees failed with only "The command still asks: ..." and an empty Message, while MultiPipe itself
// had said "The pipes cannot be joined at 0,0,0: the curves there meet at too small an angle ...". Now the node's error
// carries what the command said, and its Message output still gives it.
#include <cstdio>
#include <fstream>
#include <sstream>

#include "core/Document.h"
#include "core/nodes/CommandNodes.h"
#include "core/nodes/Evaluator.h"
#include "testing.h"

using namespace dn;
using namespace dn::nodes;

namespace {

void ensureCommandsReason()
{
    static const bool done = [] {
        std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/registry/commands.json");
        std::stringstream s;
        s << f.rdbuf();
        return registerCommandNodes(readRegistry(s.str())) > 100;
    }();
    CHECK(done);
}

std::string ref(const Document& model, ObjectId id)
{
    char uuid[64];
    ON_UuidToString(model.find(id)->uuid, uuid);
    return uuid;
}

std::string text(const Graph& g, NodeId id, size_t output)
{
    const NodeState* s = g.state(id);
    if (!s || output >= s->outputs.size() || s->outputs[output].empty()) return {};
    const std::string* t = s->outputs[output][0].asText();
    return t ? *t : std::string();
}

}  // namespace

TEST(command_node_reason_multipipe_small_angle)
{
    ensureCommandsReason();
    Document model;
    // Three lines from one point, each far too short for Radius 10: no piece can be made, so MultiPipe fails. (Since
    // 2026-12-07 one joint too tight is left unjoined and the rest made: only a pipe with nothing to make fails.)
    const ON_LineCurve sa(ON_3dPoint(0, 0, 0), ON_3dPoint(3, 0, 0)), sb(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 3, 0)),
        sup(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0, 3));
    const std::vector<std::string> refs = {ref(model, model.add(sa)), ref(model, model.add(sb)), ref(model, model.add(sup))};
    Graph g;
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    const NodeId pick = g.add("model.pick"), pipe = g.add("cmd:subd.multi_pipe");
    CHECK(pick && pipe);
    if (!pick || !pipe) return;
    g.setRefs(pick, refs);
    g.setValue(pipe, "Options", {Value::text("Radius=10")});
    CHECK(g.connect(pick, "Geometry", pipe, "Geometry"));
    g.modelChanged(model);
    ev.runAll(ctx);
    const std::string err = g.state(pipe)->error;
    const std::string msg = text(g, pipe, 1);
    std::printf("  multipipe error: %s\n  message: %s\n", err.c_str(), msg.c_str());
    // The reason, not only the prompt.
    CHECK(err.find("could not be made") != std::string::npos);
    CHECK(err.find("too short") != std::string::npos);
    CHECK(err.find("still asks") != std::string::npos);
    // What it said is given on Message although the node failed; Result stays empty.
    CHECK(msg.find("could not be made") != std::string::npos);
    CHECK(g.state(pipe)->outputs.size() == 2 && g.state(pipe)->outputs[0].empty());

    // Long lines, two of them ~6.8 degrees apart, and an upright: a tight joint in 3D, made (no error).
    const ON_LineCurve a(ON_3dPoint(0, 0, 0), ON_3dPoint(100, 0, 0)), b(ON_3dPoint(0, 0, 0), ON_3dPoint(100, 12, 0)),
        up(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0, 100));
    Document tight;
    ctx.model = &tight;
    const std::vector<std::string> tr = {ref(tight, tight.add(a)), ref(tight, tight.add(b)), ref(tight, tight.add(up))};
    g.setRefs(pick, tr);
    g.modelChanged(tight);
    ev.runAll(ctx);
    CHECK(g.state(pipe)->error.empty());
    CHECK(!g.state(pipe)->outputs[0].empty());

    // Wider apart (90 degrees): it is made, no error. Radius 1, the default: MultiPipe keeps the options of a pipe it
    // made for its next run (the tests after this one start from the defaults).
    g.setValue(pipe, "Options", {Value::text("Radius=1")});
    const ON_LineCurve c(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 100, 0));
    Document wide;
    ctx.model = &wide;
    const std::vector<std::string> ok = {ref(wide, wide.add(a)), ref(wide, wide.add(c)), ref(wide, wide.add(up))};
    g.setRefs(pick, ok);
    g.modelChanged(wide);
    ev.runAll(ctx);
    CHECK(g.state(pipe)->error.empty());
    CHECK(!g.state(pipe)->outputs[0].empty());
}

// The user, 2026-12-07: Options written from the side panel's fields, one Name=Value line each.
TEST(command_node_option_lines)
{
    using dn::nodes::optionLines;
    using dn::nodes::withOptionLine;
    const auto got = optionLines("Degree=3\n  closed = Yes\nnot an option\n");
    CHECK(got.size() == 2 && got[0].first == "Degree" && got[1].first == "closed" && got[1].second == "Yes");
    CHECK(withOptionLine("", "Closed", "Yes") == "Closed=Yes");
    CHECK(withOptionLine("Degree=3\nclosed=No", "Closed", "Yes") == "Degree=3\nClosed=Yes");  // replaced in place
    CHECK(withOptionLine("Degree=3\nClosed=No\n", "Closed", "") == "Degree=3");               // blank: the default
    CHECK(withOptionLine("Degree=3", "Type", "ControlPoints") == "Degree=3\nType=ControlPoints");
    CHECK(withOptionLine("hello\nDegree=3", "Degree", "5") == "hello\nDegree=5");  // other lines kept
}
