// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47A (docs/commands/tracery.md): TraceryGraph, the plain way to make and edit a construction step graph by typing
// its lines (the Tracery command with motifs comes with 47C). Every edit is applied at once (the graph's text and its
// product curves); the whole run is one undo step. Card 47B adds what a drag does, typed: handles, drag, value, hold,
// release, chain, and explode (to plain NURBS, one way).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/TraceryDoc.h"
#include "core/TraceryDrag.h"
#include "core/Tr.h"

namespace dn {

namespace {

std::string trimmed(std::string s)
{
    const size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    s = s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
    if (s.size() > 1 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}

std::vector<std::string> splitWords(const std::string& s)
{
    std::istringstream in(s);
    std::vector<std::string> w;
    for (std::string t; in >> t;) w.push_back(t);
    return w;
}

std::string joinNames(const std::vector<std::string>& v)
{
    std::string s;
    for (const auto& n : v) s += (s.empty() ? "" : ", ") + n;
    return s.empty() ? std::string("none") : s;
}

class TraceryGraphCommand : public Command {
public:
    const char* name() const override { return "TraceryGraph"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        const auto names = tracery::graphNames(ctx.doc);
        if (names.size() == 1) open(ctx, names[0]);
        std::string msg;
        if (!trimmed(args).empty()) msg = line(ctx, trimmed(args));
        return {Step::State::Continue, prompt(ctx), msg};
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return {Step::State::Done, {}, m_graph ? m_last : std::string()};
        if (in.kind != Input::Kind::Text) return {Step::State::Continue, prompt(ctx), {}};
        const std::string msg = line(ctx, trimmed(in.text));
        return {Step::State::Continue, prompt(ctx), msg};
    }

private:
    std::optional<tracery::Graph> m_graph;
    std::string m_last;

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        if (!m_graph)
            p.text = trArgs("Tracery graph: new NAME [%1], or use NAME (%2). Press Enter when done",
                            {joinNames(tracery::exampleNames()), joinNames(tracery::graphNames(ctx.doc))});
        else
            p.text = trArgs("Graph %1: type a step (NAME = op ...) or product (NAME: arc ...), set ROOT VALUE, remove NAME, list, text, use NAME, "
                            "new NAME; handles KEY, drag KEY HANDLE x,y, value KEY HANDLE v, hold ARC MODE, release CIRCLE OBJECT, chain NAME x,y "
                            "ANGLE x,y ..., explode. Press Enter when done",
                            {m_graph->name});
        return p;
    }

    void open(CommandContext& ctx, const std::string& name)
    {
        std::string why;
        if (auto g = tracery::loadGraph(ctx.doc, name, &why)) m_graph = *g;
    }

    std::string apply(CommandContext& ctx)
    {
        const tracery::ApplyResult r = tracery::applyGraph(ctx.doc, *m_graph, "TraceryGraph");
        m_graph = r.graph;
        m_last = r.summary;
        return r.summary;
    }

    std::string line(CommandContext& ctx, const std::string& text)
    {
        const auto w = splitWords(text);
        if (w.empty()) return {};
        const std::string verb = w[0];
        if (verb == "new") {
            if (w.size() < 2) return "new NAME [EXAMPLE]";
            if (tracery::loadGraph(ctx.doc, w[1])) return trArgs("There is a graph %1 already: use it, or delete it first.", {w[1]});
            tracery::Graph g;
            if (w.size() > 2) {
                auto ex = tracery::example(w[2]);
                if (!ex) return trArgs("No example %1 (%2).", {w[2], joinNames(tracery::exampleNames())});
                g = *ex;
            }
            g.name = w[1];
            g.plane = ctx.cplane;
            tracery::Graph probe;
            probe.name = w[1];
            probe.items.push_back({w[1], "number", {"0"}, {}, {}});
            if (!tracery::validate(probe).empty()) return trArgs("'%1' is not a usable name (letters, digits, _).", {w[1]});
            m_graph = g;
            return apply(ctx);
        }
        if (verb == "use") {
            if (w.size() < 2) return "use NAME";
            std::string why;
            auto g = tracery::loadGraph(ctx.doc, w[1], &why);
            if (!g) return why + ".";
            m_graph = *g;
            return "Graph " + w[1] + ":\n" + tracery::report(*m_graph, tracery::evaluate(*m_graph));
        }
        if (verb == "delete") {
            const std::string n = w.size() > 1 ? w[1] : (m_graph ? m_graph->name : std::string());
            if (!tracery::deleteGraph(ctx.doc, n, "TraceryGraph")) return trArgs("No graph %1.", {n});
            if (m_graph && m_graph->name == n) m_graph.reset();
            return trArgs("Graph %1 and its curves deleted.", {n});
        }
        if (!m_graph) return tr("Make a graph first: new NAME, or use NAME.");
        if (verb == "handles" && w.size() == 2) {
            const tracery::Evaluation e = tracery::evaluate(*m_graph);
            const auto hs = tracery::handlesFor(*m_graph, e, w[1]);
            if (hs.empty()) return trArgs("%1 has no handles (a product's name, a curve key such as foil#2, or a circle's name).", {w[1]});
            std::string s = w[1] + ":";
            const tracery::ArcHold h = tracery::holdOf(*m_graph, w[1].substr(0, w[1].find_first_of("#/~")));
            if (!h.hold.empty()) s += " held by its " + h.hold + (h.holds.empty() ? std::string() : " (can switch to " + joinNames(h.holds) + ")");
            for (const auto& x : hs) {
                char at[64];
                std::snprintf(at, sizeof at, "%.4g,%.4g", x.at.x, x.at.y);
                s += "\n  " + x.id + " at " + at + (x.editable ? "  sets " + x.holds : "  (" + x.why + ")");
            }
            return s;
        }
        if (verb == "drag" && w.size() >= 4) {
            double x = 0, y = 0;
            if (std::sscanf(w[3].c_str(), "%lf,%lf", &x, &y) != 2) return tr("drag KEY HANDLE x,y [release=OBJECT] [nosnap]");
            tracery::DragOptions o;
            for (size_t i = 4; i < w.size(); ++i) {
                if (w[i] == "nosnap") o.snap = false;
                else if (w[i].rfind("release=", 0) == 0) o.release = w[i].substr(8);
            }
            std::string note, why;
            auto g = tracery::dragTo(*m_graph, w[1], w[2], {x, y}, o, &note, &why);
            if (!g) return why + ".";
            m_graph = *g;
            const std::string s = apply(ctx);
            return note.empty() ? s : note + ". " + s;
        }
        if (verb == "value" && w.size() >= 4) {
            std::vector<double> v;
            std::string t = w[3];
            for (size_t i = 4; i < w.size(); ++i) t += " " + w[i];
            std::replace(t.begin(), t.end(), ',', ' ');
            std::istringstream in(t);
            for (double d; in >> d;) v.push_back(d);
            std::string why;
            if (!tracery::setHandleValue(*m_graph, w[1], w[2], v, &why)) return why + ".";
            return apply(ctx);
        }
        if (verb == "hold" && w.size() == 3) {
            std::string why;
            const std::string mode = w[2] == "next" ? tracery::nextHold(*m_graph, w[1]) : w[2];
            if (mode.empty()) return trArgs("%1 cannot switch its hold.", {w[1]});
            if (!tracery::switchHold(*m_graph, w[1], mode, &why)) return why + ".";
            return trArgs("%1 is held by its %2 now (it did not move). %3", {w[1], mode, apply(ctx)});
        }
        if (verb == "release" && w.size() == 3) {
            std::string why;
            if (!tracery::releaseRelation(*m_graph, w[1], w[2], &why)) return why + ".";
            return trArgs("%1 let go of %2: %3. %4", {w[1], w[2], tracery::itemLine(*m_graph->item(w[1])), apply(ctx)});
        }
        if (verb == "chain" && w.size() >= 5) {
            double x = 0, y = 0;
            if (std::sscanf(w[2].c_str(), "%lf,%lf", &x, &y) != 2) return tr("chain NAME x,y ANGLE x,y x,y ...");
            const double ang = std::atof(w[3].c_str());
            std::vector<tracery::Vec2> ends;
            for (size_t i = 4; i < w.size(); ++i) {
                double a = 0, b = 0;
                if (std::sscanf(w[i].c_str(), "%lf,%lf", &a, &b) != 2) return tr("chain NAME x,y ANGLE x,y x,y ...");
                ends.push_back({a, b});
            }
            std::string why;
            if (!tracery::addChain(*m_graph, w[1], {x, y}, ang, ends, &why)) return why + ".";
            return apply(ctx);
        }
        if (verb == "explode" && w.size() <= 2) {
            const std::string n = w.size() == 2 ? w[1] : m_graph->name;
            const int k = tracery::explodeGraph(ctx.doc, n, "TraceryGraph");
            if (k < 0) return trArgs("No graph %1.", {n});
            if (m_graph && m_graph->name == n) m_graph.reset();
            return trArgs("Graph %1 exploded: its %2 curves are plain NURBS now, no longer worked out from rules.", {n, std::to_string(k)});
        }
        if (verb == "list") return "Graph " + m_graph->name + ":\n" + tracery::report(*m_graph, tracery::evaluate(*m_graph));
        if (verb == "text") return tracery::toText(*m_graph);
        if (verb == "set" && w.size() >= 3 && text.find('=') == std::string::npos) {
            std::string why;
            std::string value = w[2];
            for (size_t i = 3; i < w.size(); ++i) value += " " + w[i];
            if (!tracery::setRoot(*m_graph, w[1], value, &why)) return why + ".";
            return apply(ctx);
        }
        if (verb == "remove" && w.size() == 2) {
            std::vector<std::string> gone;
            if (!tracery::removeNamed(*m_graph, w[1], &gone)) return trArgs("No step or product %1.", {w[1]});
            const std::string s = apply(ctx);
            return trArgs("Removed %1. %2", {joinNames(gone), s});
        }
        std::string why;
        if (!tracery::putLine(*m_graph, text, &why)) return why + ".";
        return apply(ctx);
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("TraceryGraph", dn::TraceryGraphCommand())
