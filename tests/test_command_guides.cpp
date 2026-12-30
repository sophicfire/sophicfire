// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 26B (docs/commands/mcp_knowledge.md): every command guide's example is run in a fresh document, as an MCP
// client would type it, and must finish and make what the guide says.
//
// While writing guides: DNURBS_COMMAND_GUIDES=<file> reads them from that file instead of the built-in ones, and
// DNURBS_GUIDE_ONLY=Box,Circle runs only those.
//
// Batch 27C (docs/commands/mcp_ai_modeling.md): the modeling guide's examples (data/mcp/modeling_guide.json) run here too,
// call by call as an MCP client makes them. DNURBS_MODELING_GUIDE=<file> reads another file; DNURBS_GUIDE_ONLY=solids,sdf
// runs only those topics.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>

#include "core/CommandGuides.h"
#include "core/CommandRunner.h"
#include "core/CommandSchema.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/BrepWhere.h"
#include "core/GuidePlay.h"
#include "core/History.h"
#include "core/MeshSubDParts.h"
#include "core/ModelingGuide.h"
#include "core/PartNames.h"  // card 60A
#include "core/PartsByIndex.h"
#include "core/PausedDomains.h"  // card PAUSEAI
#include "core/ObjectInfo.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
#include "core/SubDRegions.h"
#include "core/ToolsFiles.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"  // card 46D
#include "core/nodes/Json.h"
#include "core/nodes/ModelRefs.h"  // card 46D
#include "core/nodes/NodeKinds.h"
#include "testing.h"
#if defined(__APPLE__) || defined(__linux__)
#include <mach-o/dyld.h>
#endif
#ifdef DNURBS_GUIDES_WITH_OCCT
// Also built into dnurbs_occt_tests: there the OCCT operations are installed as the app does (src/main.cpp), and the
// guides that need OCCT run too.
#include "occt/OcctExchange.h"
#include "occt/OcctFaceOps.h"
#include "occt/OcctFillet.h"
#include "occt/OcctMoveFace.h"
#include "occt/OcctRemoveFeature.h"
#include "occt/OcctStretch.h"
#endif

namespace {

std::string lowerCase(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<dn::CommandGuide> guidesUnderTest()
{
    std::string why;
    auto all = dn::parseCommandGuides(dn::commandGuidesText(), &why);
    if (!why.empty()) std::printf("  command guides: not valid JSON: %s\n", why.c_str());
    const char* only = std::getenv("DNURBS_GUIDE_ONLY");
    if (!only || !*only) return all;
    std::set<std::string> names;
    std::stringstream s(only);
    for (std::string n; std::getline(s, n, ',');) names.insert(lowerCase(n));
    std::vector<dn::CommandGuide> out;
    for (auto& g : all)
        if (names.count(lowerCase(g.name))) out.push_back(g);
    return out;
}

// Card 46D: the guides' ImportOSM examples read a copy of the 45E test map where an AI would write a full path.
void copyTestMap()
{
    std::ifstream in(std::string(DNURBS_SOURCE_DIR) + "/tests/data/osm_45e_site.osm", std::ios::binary);
    std::ofstream out("/tmp/dnurbs_guide_site.osm", std::ios::binary);
    out << in.rdbuf();
}

// One object as seen before and after: enough to tell it was changed.
struct Look {
    const ON_Geometry* geometry;
    bool hidden, locked;
    int layer;
    size_t groups;
    bool layerShown = true, layerLocked = false;  // card 39M2d: the layer's on / lock count as a change (OneLayerOff)
    bool operator==(const Look& o) const
    {
        return geometry == o.geometry && hidden == o.hidden && locked == o.locked && layer == o.layer && groups == o.groups &&
               layerShown == o.layerShown && layerLocked == o.layerLocked;
    }
};
std::map<dn::ObjectId, Look> looks(const dn::Document& doc)
{
    std::map<dn::ObjectId, Look> m;
    for (const auto& o : doc.objects())
        m[o.id] = {o.geometry.get(), o.hidden, o.locked, o.layer, o.groups.size(), doc.layerShown(o.layer), doc.layerLocked(o.layer)};
    return m;
}

// A click in the example's `then` (batch 30A: core/GuidePlay.h, shared with the command structure's walk).
dn::Input clickAt(const dn::Document& doc, const dn::Prompt& prompt, const ON_3dPoint& p) { return dn::guideClickAt(doc, prompt, p); }

struct Run {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    // Card 39M2d: the structure walk's stand-in viewport, so view and construction-plane examples run here as they
    // walk there (and as MCP drives them).
    std::shared_ptr<void> standIn = dn::installStandInViewport(run);
    Run()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    // Plays one line; true when it ran to its end (nothing left waiting).
    bool line(const std::string& text)
    {
        player.play(dn::commandFileLines(text), "guide");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    std::string lastSaid(size_t n = 3) const
    {
        std::string s;
        for (size_t i = said.size() > n ? said.size() - n : 0; i < said.size(); ++i) s += " | " + said[i];
        return s;
    }
};

// Batch 29C (docs/commands/mcp_ai_round3.md): select_parts (`many`) or send_input part= on object `id`, as the window
// does them (batch 30A: core/GuidePlay.h). "" when given.
std::string givePart(Run& r, dn::ObjectId id, bool many, std::string kind, const std::vector<int>& indices)
{
    std::string why = dn::guideGivePart(r.doc, r.run, id, many, std::move(kind), indices);
    if (why == "a part, but no command waits") why += ":" + r.lastSaid();
    return why;
}

// What went wrong with one guide ("" when it is right).
std::string tryGuide(const dn::CommandGuide& g)
{
    Run r;
    for (const auto& s : g.setup)
        if (!r.line(s)) return "setup line '" + s + "' did not finish:" + r.lastSaid();
    r.doc.clearSelection();
    if (g.select == "all") {
        for (const auto& o : r.doc.objects()) r.doc.select(o.id);
    } else if (!g.select.empty()) {
        std::stringstream s(g.select);
        for (int i; s >> i;) {
            if (i < 0 || i >= int(r.doc.objects().size())) return "select: no object " + std::to_string(i);
            r.doc.select(r.doc.objects()[size_t(i)].id);
        }
    }
    const auto before = looks(r.doc);
    const size_t layersBefore = r.doc.layers().size();
    const int currentBefore = r.doc.currentLayer();
    r.player.play(dn::commandFileLines(g.example), "guide");
    for (const auto& step : g.then) {
        if (!r.run.active()) return "the command ended before its 'then' inputs:" + r.lastSaid();
        if (!step.select.empty()) {
            // Objects selected while the command waits (MCP's select tool), as by clicking them in the window.
            r.doc.clearSelection();
            if (step.select == "all") {
                for (const auto& o : r.doc.objects()) r.doc.select(o.id);
            } else {
                std::stringstream s(step.select);
                for (int i; s >> i;) {
                    if (i < 0 || i >= int(r.doc.objects().size())) return "then select: no object " + std::to_string(i);
                    r.doc.select(r.doc.objects()[size_t(i)].id);
                }
            }
        } else if (step.partObject >= 0) {  // batch 29C: send_input part= (the object by its number in the order made)
            if (step.partObject >= int(r.doc.objects().size())) return "then part: no object " + std::to_string(step.partObject);
            if (const std::string why = givePart(r, r.doc.objects()[size_t(step.partObject)].id, false, step.partKind, {step.partIndex});
                !why.empty())
                return "then " + why;
        } else if (step.click) r.run.input(clickAt(r.doc, r.run.prompt(), *step.click));
        else if (lowerCase(step.text) == "enter") r.run.input(dn::Input::enter());
        else if (lowerCase(step.text) == "escape") r.run.input(dn::Input::escape());
        else r.run.typed(step.text);
    }
    if (r.run.active()) return "left waiting at '" + r.run.promptLine() + "'" + r.lastSaid();
    if (r.player.playing() || r.player.stoppedAt() != -1) return "the line stopped:" + r.lastSaid();
    const auto after = looks(r.doc);
    std::map<std::string, int> added;
    int removed = 0, changed = 0;
    for (const auto& o : r.doc.objects())
        if (!before.count(o.id)) ++added[dn::guideKindOf(*o.geometry)];
    for (const auto& [id, look] : before) {
        auto it = after.find(id);
        if (it == after.end()) ++removed;
        else if (!(it->second == look)) ++changed;
    }
    const bool docChanged = r.doc.layers().size() != layersBefore || r.doc.currentLayer() != currentBefore;
    std::string got;
    for (const auto& [k, n] : added) got += std::to_string(n) + " " + k + ", ";
    got += "removed " + std::to_string(removed) + ", changed " + std::to_string(changed);
    const auto want = dn::readGuideMakes(g.makes);
    switch (want.kind) {
    case dn::CommandGuideMakes::Kind::Unreadable: return "'makes' cannot be read: " + g.makes;
    case dn::CommandGuideMakes::Kind::Nothing:
        if (!added.empty() || removed || changed) return "makes nothing, but: " + got;
        return {};
    case dn::CommandGuideMakes::Kind::Changes:
        if (!added.empty() || removed || (!changed && !docChanged)) return "changes something, but: " + got + r.lastSaid();
        return {};
    case dn::CommandGuideMakes::Kind::Adds: {
        std::map<std::string, int> w;
        for (const auto& [k, n] : want.added) w[k] += n;
        if (w != added || removed != want.replaced) return "makes '" + g.makes + "', but: " + got + r.lastSaid();
        return {};
    }
    }
    return {};
}

// Batch 30D: one call of the MCP tool `nodes`, as the window does it (MainWindowNodes.cpp) on a graph of its own: add,
// set, connect, modifier, bake. Nodes are named by the order the example added them (#1 the first). "" when it went.
std::string nodesCall(dn::Document& doc, dn::nodes::Graph& graph, std::vector<dn::nodes::NodeId>& added, const dn::GuideCall& c)
{
    using namespace dn::nodes;
    auto arg = [&](const char* k) {
        for (const auto& [n, v] : c.args)
            if (n == k) return v;
        return std::string();
    };
    auto node = [&](const char* k) -> NodeId {
        for (const auto& [n, i] : c.nodeRefs)
            if (n == k) return i >= 1 && i <= int(added.size()) ? added[size_t(i - 1)] : 0;
        return 0;
    };
    auto settle = [&] {
        Evaluator ev(graph);
        EvalContext ctx;
        ctx.model = &doc;
        ev.runAll(ctx);
    };
    if (c.text == "add") {
        const NodeId id = graph.add(arg("kind"));
        if (!id) return "nodes add: no kind " + arg("kind");
        added.push_back(id);
        return {};
    }
    if (c.text == "set") {
        const NodeId id = node("id");
        const NodeKind* k = graph.kindOf(id);
        const Port* p = k ? k->input(arg("port")) : nullptr;
        if (!p) return "nodes set: no node or input " + arg("port");
        Data d;
        std::stringstream parts(arg("value"));
        for (std::string part; std::getline(parts, part, ';');) {
            const size_t a = part.find_first_not_of(' '), b = part.find_last_not_of(' ');
            if (a == std::string::npos) continue;
            part = part.substr(a, b - a + 1);
            const auto v = p->type == Type::Any ? std::optional<Value>(readTyped(part)) : convert(Value::text(part), p->type);
            if (!v) return "nodes set: " + arg("port") + " does not take " + part;
            d.push_back(*v);
        }
        return graph.setValue(id, arg("port"), std::move(d)) ? std::string() : "nodes set: refused";
    }
    if (c.text == "connect") {
        std::string why;
        return graph.connect(node("from"), arg("out"), node("to"), arg("in"), &why) ? std::string() : "nodes connect: " + why;
    }
    if (c.text == "modifier") {
        std::vector<std::string> words;
        std::stringstream in(arg("mods"));
        for (std::string w; std::getline(in, w, ',');) words.push_back(lowerCase(w));
        return graph.setModifiers(node("id"), arg("side") == "out", arg("port"), modifiersFromWords(words)) ? std::string()
                                                                                                         : "nodes modifier: no node or port";
    }
    if (c.text == "bake") {
        settle();
        for (const Node& n : graph.nodes())
            if (const NodeState* st = graph.state(n.id); st && !st->error.empty()) return "nodes: node " + n.kind + " failed: " + st->error;
        std::vector<NodeId> ids;
        for (int i : c.objects) {
            if (i < 1 || i > int(added.size())) return "nodes bake: no node #" + std::to_string(i);
            ids.push_back(added[size_t(i - 1)]);
        }
        const std::string out = arg("out");
        const auto chosen = bakeNodes(graph, ids);
        if (const std::string why = checkBakeOutput(graph, chosen, out); !why.empty()) return "nodes bake: " + why;
        if (arg("replace") == "true")  // card 35L-C: the last bake of the same nodes taken out first, as nodes bake replace=true
            for (dn::ObjectId old : bakedEarlier(doc, chosen, out)) doc.remove(old);
        if (bake(graph, chosen, doc, out).empty()) return "nodes bake: nothing baked";
        return {};
    }
    return "nodes: op " + c.text + " is not run by this test";
}

// Card 46D: the nodes tool written as an AI client calls it ({"tool": "nodes", "arguments": {...}}): op=build (with
// bake=[names] and clear=true) and op=bake (ids by name, out=), as the window does them (MainWindowMcpNodes.cpp), on the
// example's own graph. "#n" in the arguments is the example's n-th object (a Pick from Model's refs object_ids).
std::string nodesTool(dn::Document& doc, dn::nodes::Graph& graph, const std::vector<dn::ObjectId>& made, const std::string& text)
{
    using namespace dn::nodes;
    std::string why;
    auto req = dn::json::parse(text, &why);
    if (!req || !req->isObject()) return "nodes: the arguments do not read: " + why;
    std::function<bool(dn::json::Value&)> objects = [&](dn::json::Value& v) {
        if (v.isString() && v.s.size() > 1 && v.s[0] == '#' && v.s.find_first_not_of("0123456789", 1) == std::string::npos) {
            const size_t n = size_t(std::stoul(v.s.substr(1)));
            if (n < 1 || n > made.size()) return why = "no object " + v.s, false;
            v = dn::json::Value::number(double(made[n - 1]));
        }
        for (auto& i : v.items)
            if (!objects(i)) return false;
        for (auto& [k, f] : v.fields)
            if (!objects(f)) return false;
        return true;
    };
    if (!objects(*req)) return "nodes: " + why;
    auto settle = [&] {
        graph.modelChanged(doc);
        Evaluator ev(graph);
        EvalContext ctx;
        ctx.model = &doc;
        ev.runAll(ctx);
        for (const Node& n : graph.nodes())
            if (const NodeState* st = graph.state(n.id); st && !st->error.empty()) return "node " + n.kind + " failed: " + st->error;
        return std::string();
    };
    auto bakeNamed = [&](const dn::json::Value* ids, const std::string& out) -> std::string {
        std::vector<NodeId> chosen;
        if (ids)
            for (const auto& x : ids->items) {
                std::string w;
                const NodeId id = findNamedNode(graph, x.isString() ? x.s : std::to_string((long long)x.n), &w);
                if (!id) return "bake: no node " + (x.isString() ? x.s : std::to_string((long long)x.n)) + " " + w;
                chosen.push_back(id);
            }
        if (const std::string e = settle(); !e.empty()) return e;
        chosen = bakeNodes(graph, chosen);
        if (const std::string e = checkBakeOutput(graph, chosen, out); !e.empty()) return "bake: " + e;
        if (bake(graph, chosen, doc, out).empty()) return "bake: nothing baked";
        return {};
    };
    const std::string op = req->str("op");
    if (op == "build") {
        if (const auto* c = req->get("clear"); c && c->isBool() && c->b) graph = Graph();
        BuildOptions options;
        options.objectRefs = [&](const std::vector<long long>& ids, std::string& w) {
            std::vector<dn::ObjectId> o;
            for (long long i : ids) {
                if (!doc.find(dn::ObjectId(i))) return w = "no object " + std::to_string(i), std::vector<std::string>{};
                o.push_back(dn::ObjectId(i));
            }
            return uuidsOf(doc, o);
        };
        dn::json::Value graphPart = dn::json::Value::object();  // the request less the tool's own keys, as the window passes it
        for (const auto& [k, f] : req->fields)
            if (k != "op" && k != "bake" && k != "replace" && k != "clear") graphPart.fields.emplace_back(k, f);
        const BuildResult b = buildGraph(graph, graphPart, options);
        if (!b.ok) return "nodes build: " + b.error;
        if (const auto* bk = req->get("bake"); bk && bk->isArray()) return bakeNamed(bk, {});
        return settle();
    }
    if (op == "bake") return bakeNamed(req->get("ids"), req->str("out"));
    return "nodes: op " + op + " is not run by this test";
}

// Card 35L-C: select_parts where= in an example: the condition made into indices as the window does it (a mesh's or
// SubD's parts by core/SubDRegions, a polysurface's faces and edges by core/BrepWhere).
std::optional<std::vector<int>> partsByCondition(const dn::Document& doc, dn::ObjectId id, std::string kind, const std::string& whereText, std::string& why)
{
    const auto where = dn::json::parse(whereText, &why);
    const dn::Object* o = doc.find(id);
    if (!where || !o) return why = why.empty() ? "no object" : why, std::nullopt;
    if (!kind.empty() && kind.back() == 's') kind.pop_back();
    const dn::PartKind k = kind == "face" ? dn::PartKind::Face : kind == "edge" ? dn::PartKind::Edge : dn::PartKind::Vertex;
    if (const auto t = dn::partTopo(*o)) return dn::partsWhere(*t, k, *where, &why);
    std::unique_ptr<ON_Brep> holder;
    if (const ON_Brep* b = dn::polysurfaceOf(*o, holder); b && k != dn::PartKind::Vertex)
        return dn::brepPartsWhere(*b, k == dn::PartKind::Face, *where, doc.absoluteTolerance(), &why);
    why = "where= on an object that has no such parts";
    return std::nullopt;
}

// Batch 27C: one modeling guide example, from an empty model ("" when it is right). Run: the line(s) played as
// run_command plays them; Select: objects by the order the example made them (#1 the first); Click, Text, Key: send_input.
// Card 35L-C: then its ★ change, when it has one, and the model checked again.
struct GuideRun {
    Run r;
    dn::nodes::Graph graph;  // batch 30D: what the example's nodes calls build
    std::vector<dn::nodes::NodeId> nodesAdded;
    std::vector<dn::ObjectId> made;
};

std::string playCalls(GuideRun& g, const std::vector<dn::GuideCall>& calls, const std::string& prefix)
{
    Run& r = g.r;
    auto& graph = g.graph;
    auto& nodesAdded = g.nodesAdded;
    auto& made = g.made;
    auto noteMade = [&] {
        for (const auto& o : r.doc.objects())
            if (std::find(made.begin(), made.end(), o.id) == made.end()) made.push_back(o.id);
    };
    for (size_t i = 0; i < calls.size(); ++i) {
        const dn::GuideCall& c = calls[i];
        const std::string at = prefix + "call " + std::to_string(i + 1) + ": ";
        switch (c.kind) {
        case dn::GuideCall::Kind::Run:
            r.player.play(dn::commandFileLines(c.text), "guide");
            if (r.player.stoppedAt() > 0) return at + "'" + c.text + "' stopped:" + r.lastSaid();
            break;
        case dn::GuideCall::Kind::Select:
            r.doc.clearSelection();
            if (c.selectWord == "all") {
                for (const auto& o : r.doc.objects()) r.doc.select(o.id);
            } else if (c.selectWord != "none")
                for (int n : c.objects) {
                    if (n < 1 || n > int(made.size()) || !r.doc.find(made[size_t(n - 1)])) return at + "select: no object #" + std::to_string(n);
                    r.doc.select(made[size_t(n - 1)]);
                }
            break;
        case dn::GuideCall::Kind::Click:
            if (!r.run.active()) return at + "a click, but no command waits:" + r.lastSaid();
            r.run.input(clickAt(r.doc, r.run.prompt(), *c.click));
            break;
        case dn::GuideCall::Kind::Text:
            if (!r.run.active()) return at + "text, but no command waits:" + r.lastSaid();
            r.run.typed(c.text);
            break;
        case dn::GuideCall::Kind::Object: {  // batch 28A: send_input object=, as the window gives it
            if (!r.run.active()) return at + "an object, but no command waits:" + r.lastSaid();
            const int n = c.objects.empty() ? 0 : c.objects[0];
            if (n < 1 || n > int(made.size()) || !r.doc.find(made[size_t(n - 1)])) return at + "object: no object #" + std::to_string(n);
            const dn::ObjectGiven g = dn::objectInput(r.doc, r.run.prompt(), made[size_t(n - 1)], c.text);
            if (!g.why.empty()) return at + "object: " + g.why;
            if (g.select) r.doc.select(made[size_t(n - 1)], true);
            else r.run.input(*g.input);
            break;
        }
        case dn::GuideCall::Kind::SelectParts:  // batch 29C: select_parts, as the window does it
        case dn::GuideCall::Kind::Part: {        // batch 29C: send_input part=
            const int n = c.objects.empty() ? 0 : c.objects[0];
            if (n < 1 || n > int(made.size()) || !r.doc.find(made[size_t(n - 1)])) return at + "parts: no object #" + std::to_string(n);
            std::vector<int> parts = c.parts;
            if (!c.partNames.empty()) {  // card 60A: by name, as the window resolves them
                std::vector<dn::PartRef> refs;
                for (const std::string& s : c.partNames) refs.emplace_back(s);
                std::string why;
                const std::vector<int> named = dn::resolveParts(r.doc, *r.doc.find(made[size_t(n - 1)]), c.text.rfind("face", 0) == 0, refs, why);
                if (!why.empty()) return at + "names: " + why;
                parts.insert(parts.end(), named.begin(), named.end());
            }
            if (!c.where.empty()) {  // card 35L-C
                std::string why;
                const auto found = partsByCondition(r.doc, made[size_t(n - 1)], c.text, c.where, why);
                if (!found) return at + "where: " + why;
                if (found->empty()) return at + "where " + c.where + " found no " + c.text;
                parts = *found;
            }
            if (const std::string why = givePart(r, made[size_t(n - 1)], c.kind == dn::GuideCall::Kind::SelectParts, c.text, parts);
                !why.empty())
                return at + why;
            break;
        }
        case dn::GuideCall::Kind::SetHistory: {  // card 35L-C: set_history_value
            const int n = c.objects.empty() ? 0 : c.objects[0];
            if (n < 1 || n > int(made.size()) || !r.doc.find(made[size_t(n - 1)])) return at + "set_history_value: no object #" + std::to_string(n);
            std::string why;
            r.doc.beginUndo("set_history_value");
            const int again = dn::setHistoryValue(r.doc, made[size_t(n - 1)], c.text, c.value, &why);
            r.doc.endUndo();
            if (again <= 0) return at + "set_history_value: " + why;
            break;
        }
        case dn::GuideCall::Kind::Nodes:  // batch 30D
            if (const std::string why = nodesCall(r.doc, graph, nodesAdded, c); !why.empty()) return at + why;
            break;
        case dn::GuideCall::Kind::Key:
            if (!r.run.active()) return at + "a key, but no command waits:" + r.lastSaid();
            if (lowerCase(c.text) == "escape") r.run.input(dn::Input::escape());
            else r.run.input(dn::Input::enter());
            break;
        case dn::GuideCall::Kind::Tool:  // cards 35L-0 / 35L-A: MCP only (needs "MCP"; the live MCP test runs them)
            if (c.text == "nodes") {  // card 46D: the nodes tool's build and bake run here too
                if (const std::string why = nodesTool(r.doc, graph, made, c.json); !why.empty()) return at + why;
                break;
            }
            return at + "the tool " + c.text + " runs only through MCP: the example must say needs \"MCP\"";
        }
        if (r.player.stoppedAt() > 0) return at + "the line stopped:" + r.lastSaid();
        noteMade();
    }
    if (r.run.active()) return prefix + "left waiting at '" + r.run.promptLine() + "'" + r.lastSaid();
    if (r.player.playing() || r.player.stoppedAt() > 0) return prefix + "the line stopped:" + r.lastSaid();
    return {};
}

// The model against an example's `makes` and `size`.
std::string checkModel(Run& r, const std::string& makes, const std::optional<ON_3dVector>& size, const std::string& prefix)
{
    std::map<std::string, int> have;
    ON_BoundingBox box;
    for (const auto& o : r.doc.objects()) {
        ++have[dn::guideKindOf(*o.geometry)];
        box.Union(dn::objectBox(r.doc, o));
    }
    std::string got;
    for (const auto& [k, n] : have) got += std::to_string(n) + " " + k + ", ";
    const auto want = dn::readGuideMakes(makes);
    if (want.kind != dn::CommandGuideMakes::Kind::Adds || want.replaced) return prefix + "'makes' must list the objects: " + makes;
    std::map<std::string, int> w;
    for (const auto& [k, n] : want.added) w[k] += n;
    if (w != have) return prefix + "makes '" + makes + "', but: " + got + r.lastSaid();
    if (size) {
        const ON_3dVector d = box.IsValid() ? box.Diagonal() : ON_3dVector::ZeroVector;
        if ((d - *size).Length() > 1e-3 * std::max(1.0, size->Length()))
            return prefix + "size " + std::to_string(d.x) + " x " + std::to_string(d.y) + " x " + std::to_string(d.z) + ", not as said";
    }
    return {};
}

std::string tryExample(const dn::GuideExample& e)
{
    GuideRun g;
    if (std::string why = playCalls(g, e.calls, ""); !why.empty()) return why;
    if (std::string why = checkModel(g.r, e.makes, e.size, ""); !why.empty()) return why;
    if (!e.change) return {};
    // Card 35L-C: the ★ change: it must run, change the model (some object's geometry) and leave it as said.
    std::map<dn::ObjectId, const ON_Geometry*> before;
    for (const auto& o : g.r.doc.objects()) before[o.id] = o.geometry.get();
    if (std::string why = playCalls(g, e.change->calls, "change: "); !why.empty()) return why;
    bool changed = false;
    for (const auto& o : g.r.doc.objects()) changed = changed || !before.count(o.id) || before[o.id] != o.geometry.get();
    changed = changed || before.size() != g.r.doc.objects().size();
    if (!changed) return "change: the model did not change";
    for (const auto& o : g.r.doc.objects())
        if (o.geometry && !o.geometry->IsValid()) return "change: object " + std::to_string(o.id) + " is not valid afterwards";
    return checkModel(g.r, e.change->makes.empty() ? e.makes : e.change->makes, e.change->size, "change: ");
}

}  // namespace

TEST(command_guides_1_well_formed)
{
    std::string why;
    const auto all = dn::parseCommandGuides(dn::commandGuidesText(), &why);
    CHECK(why.empty());
    CHECK(all.size() >= 150);
    // Each one names a done command of the registry, once, and has what describe_command shows.
    std::map<std::string, std::string> status;
    {
        std::ifstream in(std::string(DNURBS_SOURCE_DIR) + "/registry/commands.json");
        std::stringstream s;
        s << in.rdbuf();
        const auto reg = dn::json::parse(s.str());
        CHECK(reg.has_value());
        if (reg)
            if (const auto* list = reg->get("commands"))
                for (const auto& c : list->items) status[lowerCase(c.str("name"))] = c.str("status");
    }
    std::set<std::string> seen;
    for (const auto& g : all) {
        const std::string n = lowerCase(g.name);
        // Batch 31C: a command the menus do not have (-Layer) counts when the core runs it.
        const auto st = status.find(n);
        const bool known = st != status.end() ? st->second == "done" : (!g.name.empty() && g.name[0] == '-' && dn::createCommand(g.name) != nullptr);
        bool ok = known && seen.insert(n).second && !g.what.empty() && !g.example.empty() && !g.makes.empty() &&
                  dn::readGuideMakes(g.makes).kind != dn::CommandGuideMakes::Kind::Unreadable;
        // The example starts with the command itself.
        ok = ok && lowerCase(g.example.substr(0, g.example.find(' '))) == n;
        if (!ok) std::printf("  guide %s: not a done command, twice, missing a field, or its example/makes is off\n", g.name.c_str());
        CHECK(ok);
    }
    CHECK(dn::findCommandGuide("box") || all.empty());
}

TEST(command_guides_2_examples_run)
{
#ifdef DNURBS_GUIDES_WITH_OCCT
    static const bool installed = [] {
        dn::occt::installEdgeRounding();
        dn::occt::installFaceOffsetting();
        dn::occt::installDirectEdit();
        dn::occt::installFaceOps();
        dn::occt::installFeatureRemoval();
        dn::occt::installCadExchange();
        return true;
    }();
    (void)installed;
    const bool occt = true;
#else
    const bool occt = false;
    // The examples change options commands remember (TriangulateMesh's, Weld's ...), which later tests in this program
    // rely on: they run in a fresh copy of this program instead (in dnurbs_occt_tests this test runs last).
    if (!std::getenv("DNURBS_GUIDES_CHILD")) {
        std::string exe;
#if defined(__APPLE__) || defined(__linux__)
        char path[4096];
        uint32_t size = sizeof(path);
        if (_NSGetExecutablePath(path, &size) == 0) exe = path;
#endif
        if (!exe.empty()) {
            std::fflush(stdout);
            const int status = std::system(("DNURBS_GUIDES_CHILD=1 '" + exe + "' command_guides_2_examples_run").c_str());
            CHECK(status == 0);
            return;
        }
    }
#endif
    int failed = 0, run = 0, skipped = 0;
    copyTestMap();
    for (const auto& g : guidesUnderTest()) {
        if ((g.needs == "OCCT" && !occt) || g.needs == "app") {  // card 46D: "app": a window or the view, not in the core
            ++skipped;
            continue;
        }
        ++run;
        const std::string why = tryGuide(g);
        if (!why.empty()) {
            ++failed;
            std::printf("  guide %s: %s\n", g.name.c_str(), why.c_str());
        }
    }
    std::printf("  command guides: %d run, %d failed, %d skipped (need OCCT, or the app: needs \"app\")\n", run, failed, skipped);
    CHECK(failed == 0);
}

TEST(command_guides_3_makes_read)
{
    using K = dn::CommandGuideMakes::Kind;
    auto m = dn::readGuideMakes("1 closed polysurface");
    CHECK(m.kind == K::Adds && m.added.size() == 1 && m.added[0].first == "closed polysurface" && m.added[0].second == 1);
    m = dn::readGuideMakes("2 curves and 1 point, replacing the 2 inputs. The rest is for people.");
    CHECK(m.kind == K::Adds && m.added.size() == 2 && m.added[0].first == "curve" && m.replaced == 2);
    m = dn::readGuideMakes("removes 2 objects (the selected ones)");
    CHECK(m.kind == K::Adds && m.added.empty() && m.replaced == 2);
    m = dn::readGuideMakes("4 closed meshes, replacing the input");
    CHECK(m.kind == K::Adds && m.added[0].first == "closed mesh" && m.replaced == 1);
    CHECK(dn::readGuideMakes("changes the selected objects: moved").kind == K::Changes);
    CHECK(dn::readGuideMakes("nothing; reports the length").kind == K::Nothing);
    CHECK(dn::readGuideMakes("a box").kind == K::Unreadable);
}

// Batch 27C: the modeling guide (docs/commands/mcp_ai_modeling.md). Every topic has a name, title, summary and steps;
// the commands it names have command guides or are done commands; the answers get_guide gives read well.
TEST(modeling_guide_1_well_formed)
{
    std::string why;
    const dn::ModelingGuide g = dn::parseModelingGuide(dn::modelingGuideText(), &why);
    CHECK(why.empty());
    CHECK(g.topics.size() >= 10);
    CHECK(!g.intro.empty());
    std::set<std::string> names;
    for (const auto& t : g.topics) {
        const bool ok = !t.name.empty() && names.insert(t.name).second && !t.title.empty() && !t.summary.empty() && t.steps.size() >= 3;
        if (!ok) std::printf("  topic %s: no name, twice, or missing its title, summary or steps\n", t.name.c_str());
        CHECK(ok);
        for (const dn::GuideExample* ep : dn::guideTopicExamples(t)) {  // sections' too (cards 35L-0 / 35L-A)
            const dn::GuideExample& e = *ep;
            const bool mcp = e.needs == "MCP";
            const bool exOk = !e.what.empty() && !e.calls.empty() &&
                              (e.calls.front().kind == dn::GuideCall::Kind::Run || e.calls.front().kind == dn::GuideCall::Kind::Nodes ||
                               (e.calls.front().kind == dn::GuideCall::Kind::Tool && (mcp || e.calls.front().text == "nodes"))) &&  // 46D: nodes runs here
                              dn::readGuideMakes(e.makes).kind == dn::CommandGuideMakes::Kind::Adds;
            if (!exOk) std::printf("  topic %s, example '%s': no calls, not starting with run_command (or nodes), or 'makes' unreadable\n", t.name.c_str(), e.what.c_str());
            CHECK(exOk);
        }
        const std::string text = dn::guideTopicText(t);
        CHECK(text.rfind("# " + t.title, 0) == 0);
        CHECK(dn::guideTopicForUri(dn::guideTopicUri(t)) == dn::findGuideTopic(t.name));
    }
    // The topics the card names, findable the way an AI might write them.
    for (const char* n : {"basics", "curves", "surfaces", "solids", "fillets", "mesh_subd", "sdf", "nodes", "organise", "drawings", "errors",
                          "architecture",  // card 35C
                          "logic",         // cards 35L-0 / 35L-A
                          "live_modeling",   // card 62F
                          "music_space",     // card 64D
                          "cloth"})          // card 63D
        CHECK(dn::findGuideTopic(n) != nullptr);
    // Card 62F: "想改结果，就改参数": the intent-to-tool lines and what to avoid.
    if (const auto* s = dn::findGuideTopic("live_modeling")) {
        const std::string text = dn::guideTopicText(*s);
        for (const char* w : {"想改结果，就改参数", "层高改了全楼跟着", "op=link (history=distance", "从左到右逐渐变大", "Field effector", "门的开合",
                              "op=drive", "relations op=keep", "Copy Reference=Yes", "MorphBlend", "op=edit_base", "cloners op=bake",
                              "EditModifiers Layer=m1 Degrees=45"}) {
            const bool has = text.find(w) != std::string::npos;
            if (!has) std::printf("  live_modeling: no '%s'\n", w);
            CHECK(has);
        }
    }
    // Card 71G: export and live sync, the asset library, node graphs saved as tools.
    for (const auto& [topic, words] : std::vector<std::pair<const char*, std::vector<const char*>>>{
             {"render_elsewhere", {"export op=live path=", "op=live_status", "USD Stage", "objects: N, triangles: N", "Read back with", "--files",
                                   // Card USD-IN: a USD file read in.
                                   "Import /whole/path/scene.usdz", "subdivisionScheme catmullClark", "scaled by 1000 into millimeters", "usd_material", "Not brought in: 1 x Camera",
                                   "binary, read through", "DNURBS_USDCAT", "animation is not read", "Images not kept:", "material.Map and so on"}},
             // Roadmap 15, item 2: a long command is seen computing and can be stopped.
             {"sculpt_from_reference", {"get_state has 'computing'", "send_input key=Escape", "other calls are refused meanwhile"}},
             // Card STEP-IGES: STEP and IGES to and from other CAD programs.
             {"cad_files", {"export op=step path=", "op=iges", "schema=AP242", "it matches", "it differs", "Import /whole/path/part.step", "Level 1", "1 inch = 25.4 millimeters",
                            "could not be brought in", "were not tried in testing"}},
             // Card IFC: a building's elements to and from BIM programs.
             {"ifc_files", {"Import /whole/path/house.ifc", "export op=ifc path=", "schema=IFC2X3", "'Level 1' > 'Wall'", "switched off", "ifc_class", "Pset_WallCommon.FireRating",
                            "IfcBuildingElementProxy", "SetUserText ifc_class IfcColumn", "ArchLevel", "it matches", "it differs", "Not brought in: 3 x IfcAdvancedBrep",
                            "1 meter = 1000 millimeters", "were not tried in testing"}},
             // Card THREE-RENDER: the render window's scenes.
             {"render_window", {"render_window op=set_scene code=", "sf.fitShadow", "three/addons/", "metres, Y up", "op=record path=/Users/me/", "sf.onFrame", "sf.material(match, material)", "op=material selection=selected", "op=materials", "transmission: 1", "anisotropy", "CanvasTexture", "sf.glassShadows = false", "user text material.Name", "Materials panel", "material=automatic", "texture=/Users/me/", "tile=[0.24, 0.12]", "op=environment path=", "sf.texture(path", "images not found", "Waterfront, Night", "sf.onRender", "op=play seconds=4", "sf.onKey((event, down)", "op=show action=add", "view=current", "action=export path=/Users/me/story.pdf", "command PresentationBoard", "render_window op=physics", "action=bake", "op=scene_geometry action=add", "sf.stage(obj)"}},
             {"assets", {"assets op=find query=", "assets op=place asset=builtin:tree-round", "lands on the slab's top", "on=<id>", "assets op=save", "one plan call"}},
             {"node_tools", {"nodes op=save_tool command=", "Pick from Model", "key=name value=Height", "run_command \"LiftBox Height=8 Size=Large\"",
                             "adjust_last options=", "describe_command LiftBox", "kind=actions",
                             // Card TOOL-IF: any input as an option, what a tool reports, live results in its words.
                             "nodes op=tool_inputs", "save_tool expose=[{\"node\": 7, \"port\": \"Factor\"", "\"9/3\"", "ranges={\"Height\": [0, 50]}",
                             "refused, never clamped", "save_tool outputs=[", "Area = 5400; Count = 12.", "made_by.history.tool", "reports_before",
                             "the last run's values"}},
             // Card 64D: from a score's structure to space, methods not recipes.
             {"music_space", {"read_music op=summary", "Relations before masses", "Which node for which intent", "music.map_form", "music.map_motif",
                              "A facade", "A plan sequence", "A pattern", "diagram source=music"}},
             // Card 63D: cloth by name; sim and screenshot; never the mesh; the typical intents.
             {"cloth", {"op=add_panel", "op=place", "reversed=true", "op=sim", "screenshot", "Never edit", "max and mean stretch",
                        "seams not closed", "op=bake", "op=patterns_out", "A cushion", "A tablecloth", "tensile membrane", "pleated shade",
                        "A lantern"}}}) {
        const auto* s = dn::findGuideTopic(topic);
        CHECK(s != nullptr);
        if (!s) continue;
        const std::string text = dn::guideTopicText(*s);
        for (const char* w : words) {
            const bool has = text.find(w) != std::string::npos;
            if (!has) std::printf("  %s: no '%s'\n", topic, w);
            CHECK(has);
        }
    }
    CHECK(dn::findGuideTopic("node tools") == dn::findGuideTopic("node_tools"));
    CHECK(dn::findGuideTopic("Mesh-SubD") == dn::findGuideTopic("mesh_subd"));
    CHECK(dn::findGuideTopic("no such") == nullptr);
    CHECK(dn::guideTopicForUri("dnurbs://guide/nothing") == nullptr);
    const std::string list = dn::guideTopicList();
    // Card PAUSEAI: a topic of a domain paused for AI clients (core/PausedDomains.h) is not listed; every other one is.
    for (const auto& t : g.topics) CHECK((list.find("- " + t.name + ": ") != std::string::npos) == !dn::paused::guideTopicDomain(t.name));
    // Row 10: get_guide solids gives steps and examples, written as tool calls.
    if (const auto* s = dn::findGuideTopic("solids")) {
        const std::string text = dn::guideTopicText(*s);
        CHECK(text.find("## Steps") != std::string::npos && text.find("## Examples") != std::string::npos);
        CHECK(text.find("run_command \"Box 0,0,0 40,20,0 6\"") != std::string::npos);
        CHECK(text.find("select ids=[#1]") != std::string::npos);
        CHECK(text.find("send_input key=Enter") != std::string::npos);
    }
}

TEST(modeling_guide_2_examples_run)
{
#ifdef DNURBS_GUIDES_WITH_OCCT
    static const bool installed = [] {
        dn::occt::installEdgeRounding();
        dn::occt::installFaceOffsetting();
        dn::occt::installDirectEdit();
        dn::occt::installFaceOps();
        dn::occt::installFeatureRemoval();
        dn::occt::installCadExchange();
        return true;
    }();
    (void)installed;
    const bool occt = true;
#else
    const bool occt = false;
#endif
    // As command_guides_2: in a fresh copy of this program (the examples change options commands remember).
    if (!std::getenv("DNURBS_GUIDES_CHILD")) {
        std::string exe;
#if defined(__APPLE__) || defined(__linux__)
        char path[4096];
        uint32_t size = sizeof(path);
        if (_NSGetExecutablePath(path, &size) == 0) exe = path;
#endif
        if (!exe.empty()) {
            std::fflush(stdout);
            const int status = std::system(("DNURBS_GUIDES_CHILD=1 '" + exe + "' modeling_guide_2_examples_run").c_str());
            CHECK(status == 0);
            return;
        }
    }
    std::set<std::string> only;
    if (const char* o = std::getenv("DNURBS_GUIDE_ONLY"); o && *o) {
        std::stringstream s(o);
        for (std::string n; std::getline(s, n, ',');) only.insert(lowerCase(n));
    }
    std::string why;
    const dn::ModelingGuide g = dn::parseModelingGuide(dn::modelingGuideText(), &why);
    int failed = 0, run = 0, skipped = 0;
    copyTestMap();  // card 46D
    for (const auto& t : g.topics) {
        if (!only.empty() && !only.count(lowerCase(t.name))) continue;
        for (const dn::GuideExample* ep : dn::guideTopicExamples(t)) {  // sections' too (cards 35L-0 / 35L-A)
            const dn::GuideExample& e = *ep;
            if (e.needs == "MCP") {  // the live MCP test runs these (tests/mcp/test_modeling_logic_live.py)
                ++skipped;
                continue;
            }
            if (e.needs == "OCCT" && !occt) {
                ++skipped;
                continue;
            }
            ++run;
            const std::string w = tryExample(e);
            if (!w.empty()) {
                ++failed;
                std::printf("  guide %s, '%s': %s\n", t.name.c_str(), e.what.c_str(), w.c_str());
            }
        }
    }
    std::printf("  modeling guide: %d examples run, %d failed, %d skipped (need OCCT or MCP)\n", run, failed, skipped);
    CHECK(run > 0 || !only.empty());
    CHECK(failed == 0);
}

// Batch 27C: how a played line ended, from the player itself (what MCP's run_command answers as "error: ...").
TEST(modeling_guide_3_run_outcome)
{
    {
        Run r;
        CHECK(r.line("Box 0,0,0 10,10,0 5"));
        CHECK(r.player.stoppedAt() == -1 && r.player.stopReason().empty());
        CHECK(!r.run.lastEnded().cancelled && r.run.lastEnded().name == "Box");
    }
    {
        Run r;
        CHECK(!r.line("NoSuchThing 1 2"));
        CHECK(r.player.stoppedAt() == 1 && r.player.stopReason().find("no command \"NoSuchThing\"") != std::string::npos);
    }
    {
        Run r;
        // A word after the command has finished: batch 31C, not a failure (the circle is made), told as a note.
        CHECK(r.line("Circle 0,0,0 5 7"));
        CHECK(r.player.stoppedAt() == -1 && r.player.note().find("had finished before \"7\"") != std::string::npos);
    }
    {
        Run r;
        r.player.play(dn::commandFileLines("Circle"), "guide");
        CHECK(r.player.playing() && r.player.stoppedAt() == 0);  // waiting: no outcome yet
        r.run.input(dn::Input::escape());
        CHECK(!r.player.playing() && r.player.stoppedAt() == 1);
        CHECK(r.player.stopReason().rfind("Circle was cancelled", 0) == 0);
        CHECK(r.run.lastEnded().cancelled && r.run.lastEnded().name == "Circle");
    }
}
