// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// NodePlayer (docs/commands/nodes.md, 第二步; batch 22): runs a node graph without the NodeEditor. The graph is a
// .dnnodes file (its path typed, given after the command in a macro: -NodePlayer "path", or Browse) or the model's own
// (Enter). Each input marked "ask in NodePlayer" is asked for on the command line in reading order: a number for a
// slider (between its Min and Max), number or integer, Yes/No for a boolean, text, objects to select for Pick from Model;
// Enter keeps the value it has. Then the graph is computed and its results added to the model on the current layer, as
// one undo step, and selected.
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "core/Command.h"
#include "core/Tr.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/Player.h"

namespace dn {

namespace {

using namespace dn::nodes;

Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// The typed text without surrounding quotes; "~/" is the home folder.
std::string pathOf(std::string t)
{
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.pop_back();
    size_t a = 0;
    while (a < t.size() && std::isspace(static_cast<unsigned char>(t[a]))) ++a;
    t = t.substr(a);
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"') t = t.substr(1, t.size() - 2);
    if (t.rfind("~/", 0) == 0)
        if (const char* home = std::getenv("HOME")) t = std::string(home) + t.substr(1);
    return t;
}

class NodePlayerCommand : public Command {
public:
    const char* name() const override { return "NodePlayer"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        const std::string a = pathOf(args);
        if (a.empty()) return cont(filePrompt(ctx));
        return chooseGraph(ctx, a);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_stage == Stage::File) {
            if (in.kind == Input::Kind::Enter) return chooseGraph(ctx, "Document");
            if (in.kind == Input::Kind::Text) return chooseGraph(ctx, pathOf(in.text));
            return cont(filePrompt(ctx));
        }
        // Asking for the inputs.
        const Node* n = m_graph.node(m_inputs[m_at]);
        if (!n) return next(ctx);
        if (n->kind == "model.pick") {
            if (in.kind == Input::Kind::Enter) {
                std::vector<std::string> uuids;
                for (ObjectId id : ctx.doc.selected())
                    if (const Object* o = ctx.doc.find(id)) {
                        char buf[64];
                        ON_UuidToString(o->uuid, buf);
                        uuids.push_back(buf);
                    }
                if (!uuids.empty()) m_graph.setRefs(n->id, uuids);
                else if (n->refs.empty()) return cont(askPrompt(ctx), tr("Select at least one object, then press Enter."));
                ctx.doc.setSelection({});
                ++m_at;
                return next(ctx);
            }
            return cont(askPrompt(ctx), tr("Select objects in a viewport, then press Enter."));
        }
        if (in.kind == Input::Kind::Enter) {
            ++m_at;
            return next(ctx);
        }
        if (in.kind != Input::Kind::Text) return cont(askPrompt(ctx));
        std::string why;
        if (!setAnswer(*n, in.text, why)) return cont(askPrompt(ctx), why);
        ++m_at;
        return next(ctx);
    }

private:
    enum class Stage { File, Ask };

    Prompt filePrompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.text = ctx.doc.nodeGraph().empty() ? tr("Node graph file (.dnnodes) to play")
                                              : tr("Node graph file (.dnnodes) to play; Enter plays this model's graph");
        p.options.push_back({"Browse", {}});
        if (!ctx.doc.nodeGraph().empty()) p.options.push_back({"Document", {}});
        return p;
    }

    Step chooseGraph(CommandContext& ctx, const std::string& what)
    {
        m_stage = Stage::File;
        std::string text;
        const std::string l = lower(what);
        if (l == "browse") {
            if (!ctx.askFileToOpen || !ctx.windows()) return cont(filePrompt(ctx), tr("Type the file's path."));
            const auto f = ctx.askFileToOpen(tr("Play a node graph"), kFileExtension);
            if (!f) return cont(filePrompt(ctx));
            return chooseGraph(ctx, *f);
        }
        if (l == "document" || l == "model") {
            text = ctx.doc.nodeGraph();
            if (text.empty()) return cont(filePrompt(ctx), tr("This model has no node graph: give a .dnnodes file."));
            m_source = tr("this model's graph");
        } else {
            std::ifstream f(what, std::ios::binary);
            if (!f) return cont(filePrompt(ctx), tr("Cannot open %1.", what));
            std::stringstream s;
            s << f.rdbuf();
            text = s.str();
            m_source = what;
        }
        std::string why;
        if (!readGraph(text, m_graph, &why)) return cont(filePrompt(ctx), why);
        if (m_graph.nodes().empty()) return cancelled(tr("The node graph is empty."));
        m_inputs = playerInputs(m_graph);
        m_at = 0;
        m_stage = Stage::Ask;
        return next(ctx);
    }

    // The value a typed answer sets; false and `why` when it does not fit.
    bool setAnswer(const Node& n, const std::string& text, std::string& why)
    {
        if (n.kind == "text") {
            m_graph.setValue(n.id, "Value", {Value::text(text)});
            return true;
        }
        if (n.kind == "boolean") {
            const std::string t = lower(text);
            const bool yes = t == "yes" || t == "y" || t == "true" || t == "on" || t == "1";
            const bool no = t == "no" || t == "n" || t == "false" || t == "off" || t == "0";
            if (!yes && !no) return why = tr("Yes or No."), false;
            m_graph.setValue(n.id, "Value", {Value::boolean(yes)});
            return true;
        }
        const auto v = readNumber(text);
        if (!v) return why = tr("\"%1\" is not a number.", text), false;
        if (n.kind == "integer") {
            if (std::abs(*v - std::round(*v)) > 1e-9) return why = tr("A whole number."), false;
            m_graph.setValue(n.id, "Value", {Value::integer((long long)std::llround(*v))});
            return true;
        }
        if (n.kind == "slider") {
            double lo = number(m_graph.inputData(n.id, "Min")), hi = number(m_graph.inputData(n.id, "Max"));
            if (lo > hi) std::swap(lo, hi);
            if (*v < lo - 1e-12 || *v > hi + 1e-12) return why = tr("Give a number from %1 to %2.", toText(Value::number(lo)), toText(Value::number(hi))), false;
        }
        m_graph.setValue(n.id, "Value", {Value::number(*v)});
        return true;
    }

    static double number(const Data& d)
    {
        if (d.empty()) return 0;
        const auto c = convert(d[0], Type::Number);
        return c && c->asNumber() ? *c->asNumber() : 0;
    }

    Prompt askPrompt(CommandContext& ctx) const
    {
        Prompt p;
        const Node* n = m_graph.node(m_inputs[m_at]);
        const std::string nm = playerName(m_graph, *n);
        if (n->kind == "model.pick") {
            p.selectObjects = true;
            p.text = n->refs.empty() ? tr("Select objects for %1", nm) : tr("Select objects for %1 (Enter keeps the %2 picked before)", nm, int(n->refs.size()));
            (void)ctx;
            return p;
        }
        const Data d = m_graph.inputData(n->id, "Value");
        const std::string now = d.empty() ? std::string() : toText(d[0]);
        if (n->kind == "boolean") {
            p.text = tr("%1 <%2>", nm, now);
            p.options.push_back({"Yes", {}});
            p.options.push_back({"No", {}});
        } else if (n->kind == "slider") {
            double lo = number(m_graph.inputData(n->id, "Min")), hi = number(m_graph.inputData(n->id, "Max"));
            if (lo > hi) std::swap(lo, hi);
            p.text = tr("%1, from %2 to %3 <%4>", nm, toText(Value::number(lo)), toText(Value::number(hi)), now);
        } else if (n->kind == "text") {
            p.text = tr("%1 <%2>", nm, now.empty() ? tr("empty") : now);
        } else {
            p.text = tr("%1 <%2>", nm, now);
        }
        return p;
    }

    Step next(CommandContext& ctx)
    {
        while (m_at < m_inputs.size() && !m_graph.node(m_inputs[m_at])) ++m_at;
        if (m_at < m_inputs.size()) {
            const Node* n = m_graph.node(m_inputs[m_at]);
            if (n->kind == "model.pick") ctx.doc.setSelection({});
            return cont(askPrompt(ctx));
        }
        return play(ctx);
    }

    Step play(CommandContext& ctx)
    {
        EvalContext ec;
        ec.model = &ctx.doc;
        ec.progress = ctx.progress;
        Evaluator ev(m_graph);
        ev.runAll(ec);
        if (ev.stopped()) return cancelled(tr("NodePlayer: stopped."));
        std::vector<std::string> problems;
        for (const Node& n : m_graph.nodes())
            if (const NodeState* s = m_graph.state(n.id); s && !s->error.empty()) {
                const NodeKind* k = findKind(n.kind);
                problems.push_back((k ? k->name : n.kind) + ": " + s->error);
            }
        std::vector<ObjectId> added;
        int contents = 0;
        // Batch 24 card N: definitions (layers, blocks, styles ...) first, then objects with the attributes they carry.
        for (NodeId id : playerOutputs(m_graph))
            if (const NodeState* s = m_graph.state(id))
                for (const Data& d : s->outputs)
                    for (const Value& v : d)
                        if (const auto* c = nodes::model::contentOf(v)) contents += nodes::model::applyContent(ctx.doc, *c) ? 1 : 0;
        for (NodeId id : playerOutputs(m_graph)) {
            bool gives = false;  // a node giving a definition gives only that
            if (const NodeState* s = m_graph.state(id))
                for (const Data& d : s->outputs)
                    for (const Value& v : d) gives = gives || nodes::model::contentOf(v);
            if (!gives)
                for (const auto& g : m_graph.geometryOf(id))
                    if (const ObjectId o = nodes::model::addWithAttrs(ctx.doc, *g)) added.push_back(o);
        }
        std::string msg;
        for (const std::string& p : problems) msg += (msg.empty() ? "" : "\n") + p;
        // Batch 24 card N: Context Print nodes' text.
        for (const Node& n : m_graph.nodes())
            if (n.kind == "ctx.print")
                if (const NodeState* s = m_graph.state(n.id); s && !s->outputs.empty())
                    for (const Value& v : s->outputs[0]) msg += (msg.empty() ? "" : "\n") + toText(v);
        if (added.empty() && contents == 0) return cancelled(msg.empty() ? tr("NodePlayer: the graph gave nothing to add.") : msg);
        ctx.doc.setSelection(added);
        const std::string head = tr("NodePlayer: %1 objects added from %2.", int(added.size()), m_source);
        return done(msg.empty() ? head : head + "\n" + msg);
    }

    Stage m_stage = Stage::File;
    Graph m_graph;
    std::vector<NodeId> m_inputs;
    size_t m_at = 0;
    std::string m_source;
};

}  // namespace

}  // namespace dn

DN_COMMAND("NodePlayer", dn::NodePlayerCommand())
