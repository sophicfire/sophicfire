// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71F: a node graph saved as a tool, a command of its own (NodeTools.h).
#include "core/NodeTools.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>

#include "core/Assets.h"
#include "core/Command.h"
#include "core/History.h"
#include "core/Tr.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/ModelRefs.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NativePacks.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/NodeRefs.h"
#include "core/nodes/Player.h"
#include "core/nodes/SpecialInputs.h"
#include "core/nodes/Subnet.h"
#include "core/Provenance.h"  // card PROV

namespace fs = std::filesystem;

namespace dn::nodetools {

using namespace dn::nodes;

namespace {

std::string lower(std::string s)
{
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool sameName(const std::string& a, const std::string& b) { return lower(a) == lower(b); }

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// "height of box" -> "HeightOfBox"; letters and digits only (other characters, Chinese among them, end a word); starts
// with a letter.
std::string camel(const std::string& label)
{
    std::string out;
    bool up = true;
    for (unsigned char c : label) {
        if (c >= 128 || !std::isalnum(c)) {
            up = true;
            continue;
        }
        out += up ? char(std::toupper(c)) : char(c);
        up = false;
    }
    if (out.empty()) return "Value";
    if (!std::isalpha(static_cast<unsigned char>(out[0]))) out = "N" + out;
    return out;
}

// A choice as it is typed: spaces as '_'.
std::string token(const std::string& v)
{
    std::string t = trim(v);
    for (char& c : t)
        if (c == ' ') c = '_';
    return t;
}

std::string numberText(double d)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.12g", d);
    return buf;
}

std::optional<bool> yesNo(const std::string& t)
{
    const std::string l = lower(trim(t));
    if (l == "yes" || l == "y" || l == "true" || l == "on" || l == "1") return true;
    if (l == "no" || l == "n" || l == "false" || l == "off" || l == "0") return false;
    return std::nullopt;
}

// Reading order on the canvas, as NodePlayer asks (rows of about a node's height, each left to right).
std::vector<const Node*> readingOrder(const Graph& g)
{
    std::vector<const Node*> v;
    for (const Node& n : g.nodes()) v.push_back(&n);
    std::stable_sort(v.begin(), v.end(), [](const Node* a, const Node* b) {
        const long ra = long(a->y / 40), rb = long(b->y / 40);
        return ra != rb ? ra < rb : a->x < b->x;
    });
    return v;
}

std::string firstText(const Data& d) { return d.empty() ? std::string() : toText(d[0]); }

double firstNumber(const Data& d)
{
    if (d.empty()) return 0;
    const auto c = convert(d[0], Type::Number);
    return c && c->asNumber() ? *c->asNumber() : 0;
}

// Card TOOL-IF: what an output holds, as a tool says it: one value as it is typed, several counted with the first six
// (numbers with the least, the most and the sum).
std::string readoutText(const Data& d)
{
    if (d.empty()) return "(nothing)";
    if (d.size() == 1) return toText(d[0]);
    std::string s = std::to_string(d.size()) + " values: ";
    for (size_t i = 0; i < d.size() && i < 6; ++i) s += (i ? ", " : "") + toText(d[i]);
    if (d.size() > 6) s += ", ...";
    bool numbers = true;
    double lo = 0, hi = 0, sum = 0;
    for (size_t i = 0; i < d.size() && numbers; ++i) {
        double x = 0;
        if (d[i].asNumber()) x = *d[i].asNumber();
        else if (d[i].asInteger()) x = double(*d[i].asInteger());
        else numbers = false;
        lo = i ? std::min(lo, x) : x;
        hi = i ? std::max(hi, x) : x;
        sum += x;
    }
    if (numbers) s += " (least " + numberText(lo) + ", most " + numberText(hi) + ", sum " + numberText(sum) + ")";
    return s;
}

// How a live result's record keeps an option's value: colours and points as points, the rest as numbers (a toggle 1 or
// 0, a choice its place in the list).
ON_3dPoint historyPoint(const ToolInput& o, const std::string& v)
{
    if (o.kind == ToolInput::Kind::Colour) {
        const auto c = model::readColour(v);
        return c ? ON_3dPoint(c->Red(), c->Green(), c->Blue()) : ON_3dPoint::Origin;
    }
    std::vector<double> xyz;
    std::string part;
    std::istringstream ss(v);
    while (std::getline(ss, part, ',')) xyz.push_back(readNumber(trim(part)).value_or(0));
    xyz.resize(3, 0);
    return ON_3dPoint(xyz[0], xyz[1], xyz[2]);
}

double historyNumber(const ToolInput& o, const std::string& v)
{
    if (o.kind == ToolInput::Kind::Toggle) return v == "Yes" ? 1 : 0;
    if (o.kind == ToolInput::Kind::Choice) {
        for (size_t i = 0; i < o.choices.size(); ++i)
            if (o.choices[i] == v) return double(i);
        return 0;
    }
    return readNumber(v).value_or(0);
}

// ---- the tools known now
struct Store {
    std::vector<NodeTool> list;
    std::function<void()> changed;
    std::function<bool(const std::string&)> taken;
    std::string folder;
};
Store& store()
{
    static Store s;
    return s;
}

void changed()
{
    if (store().changed) store().changed();
}

std::string assetId(const std::string& command) { return "tool-" + lower(command); }

std::string slurp(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

bool spill(const fs::path& p, const std::string& text)
{
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << text;
    return bool(f);
}

// ---- the command

Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

HistoryBuild historyBuild(const std::string& command);

class NodeToolCommand : public Command {
public:
    explicit NodeToolCommand(NodeTool t) : m_tool(std::move(t)) {}
    const char* name() const override { return m_tool.command.c_str(); }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        for (const ToolInput* o : m_tool.options()) m_values[o->name] = o->def;
        // Card 77J (71F): the last run's values (this session), each still a value it takes.
        if (const Values* last = lastValues(m_tool.command))
            for (const ToolInput* o : m_tool.options())
                if (const auto it = last->find(o->name); it != last->end())
                    if (const auto v = readValue(*o, it->second)) m_values[o->name] = *v;
        m_live = m_tool.live;
        m_geo = m_tool.geometryInputs();
        m_picks.assign(m_geo.size(), {});
        // Options given after the name by a menu item or a macro line ("StackedBoxes Height=5").
        std::string said;
        std::istringstream words(args);
        for (std::string w; words >> w;)
            if (w.find('=') != std::string::npos) said += assign(w);
        // Objects selected before it starts are the first geometry input.
        if (!m_geo.empty()) {
            const std::vector<ObjectId> sel = ctx.doc.selected();
            if (!sel.empty()) {
                m_picks[0] = sel;
                m_at = 1;
            }
        }
        return next(ctx, said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_asking >= 0) {
            const ToolInput& o = *m_tool.options()[size_t(m_asking)];
            if (in.kind == Input::Kind::Enter) {
                m_asking = -1;
                return cont(prompt(ctx));
            }
            if (in.kind != Input::Kind::Text) return cont(prompt(ctx));
            std::string why;
            const auto v = readValue(o, in.text, &why);
            if (!v) return cont(prompt(ctx), why);
            m_values[o.name] = *v;
            m_asking = -1;
            return cont(prompt(ctx));
        }
        if (in.kind == Input::Kind::Text) {
            const std::string t = trim(in.text);
            if (t.find('=') != std::string::npos) {
                const std::string why = assign(t);
                return cont(prompt(ctx), why);
            }
            if (sameName(t, kLiveOption)) {
                m_live = !m_live;
                return cont(prompt(ctx));
            }
            const auto opts = m_tool.options();
            for (size_t i = 0; i < opts.size(); ++i)
                if (sameName(t, opts[i]->name)) {
                    if (opts[i]->kind == ToolInput::Kind::Toggle) {
                        m_values[opts[i]->name] = m_values[opts[i]->name] == "Yes" ? "No" : "Yes";
                        return cont(prompt(ctx));
                    }
                    m_asking = int(i);
                    return cont(prompt(ctx));
                }
            return cont(prompt(ctx), tr("Unknown option \"%1\" (%2's options: %3).", t, m_tool.command, optionList()));
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_at < m_geo.size()) {
                const std::vector<ObjectId> sel = ctx.doc.selected();
                if (sel.empty()) return cont(prompt(ctx), tr("Select at least one object for %1, then press Enter.", m_geo[m_at]->label));
                m_picks[m_at] = sel;
                ++m_at;
                if (m_at < m_geo.size()) ctx.doc.setSelection({});
                return next(ctx, {});
            }
            return run(ctx);
        }
        return cont(prompt(ctx));
    }

    std::vector<OptionState> valuesUsed() const override { return m_ran ? optionStates() : std::vector<OptionState>{}; }

private:
    // "Height=5": the option set; an empty string, or why not.
    std::string assign(const std::string& text)
    {
        const size_t eq = text.find('=');
        const std::string n = trim(text.substr(0, eq)), v = trim(text.substr(eq + 1));
        if (sameName(n, kLiveOption)) {
            const auto b = yesNo(v);
            if (!b) return m_refused[lower(kLiveOption)] = tr("%1 is Yes or No.", std::string(kLiveOption));
            m_refused.erase(lower(kLiveOption));
            m_live = *b;
            return {};
        }
        const ToolInput* o = m_tool.option(n);
        if (!o) return tr("Unknown option \"%1\" (%2's options: %3).", n, m_tool.command, optionList());
        std::string why;
        const auto val = readValue(*o, v, &why);
        // Card TOOL-IF: a value that was refused (outside its range, not one of its words) stops the run until the option
        // is given a value it takes: the tool never runs with another value than the one asked for without saying so.
        if (!val) return m_refused[lower(o->name)] = why;
        m_refused.erase(lower(o->name));
        m_values[o->name] = *val;
        return {};
    }

    std::string optionList() const
    {
        std::string s;
        for (const ToolInput* o : m_tool.options()) s += (s.empty() ? "" : ", ") + o->name;
        return s + (s.empty() ? "" : ", ") + kLiveOption;
    }

    std::vector<OptionState> optionStates() const
    {
        std::vector<OptionState> out;
        for (const ToolInput* o : m_tool.options()) {
            OptionState s;
            s.name = o->name;
            const auto it = m_values.find(o->name);
            s.value = it == m_values.end() ? o->def : it->second;
            if (o->kind == ToolInput::Kind::Choice) s.choices = o->choices;
            out.push_back(s);
        }
        out.push_back({kLiveOption, m_live ? "Yes" : "No", {}});
        return out;
    }

    Prompt prompt(const CommandContext&) const
    {
        Prompt p;
        if (m_asking >= 0) {
            const ToolInput& o = *m_tool.options()[size_t(m_asking)];
            const auto it = m_values.find(o.name);
            const std::string now = it == m_values.end() ? o.def : it->second;
            if (o.kind == ToolInput::Kind::Choice) {
                p.text = tr("%1 <%2>", o.label, now);
                for (const std::string& c : o.choices) p.options.push_back({c, {}, {}});
            } else if (std::isfinite(o.min) && std::isfinite(o.max)) {
                p.text = tr("%1, from %2 to %3 <%4>", o.label, numberText(o.min), numberText(o.max), now);
            } else {
                p.text = tr("%1 <%2>", o.label, now);
            }
            return p;
        }
        p.options = optionStates();
        if (m_at < m_geo.size()) {
            p.selectObjects = true;
            p.text = tr("Select objects for %1", m_geo[m_at]->label);
            return p;
        }
        p.text = tr("%1: press Enter to run", m_tool.command);
        return p;
    }

    Step next(CommandContext& ctx, const std::string& said)
    {
        if (m_at < m_geo.size()) return cont(prompt(ctx), said);
        // Everything given before any prompt (the objects selected first): options typed with the name come first, then the
        // runner presses Enter. A tool with no geometry input waits for Enter, so its options can be set.
        if (m_geo.empty() || ctx.optionsWaiting) {
            Prompt p = prompt(ctx);
            p.enterAfterOptions = ctx.optionsWaiting;
            return cont(p, said);
        }
        return run(ctx);
    }

    Step run(CommandContext& ctx)
    {
        std::vector<std::vector<std::string>> picks(m_geo.size());
        std::vector<ObjectId> parents;
        for (size_t i = 0; i < m_geo.size(); ++i)
            for (ObjectId id : m_picks[i])
                if (const Object* o = ctx.doc.find(id)) {
                    picks[i].push_back(objectUuidText(*o));
                    parents.push_back(id);
                }
        if (!m_refused.empty()) {  // card TOOL-IF
            std::string all;
            for (const auto& [name, why] : m_refused) all += (all.empty() ? "" : " ") + why;
            return cancelled(tr("%1: %2 Nothing was made.", m_tool.command, all));
        }
        std::string refused;
        if (!allowScripts(m_tool, "run", &refused)) return cancelled(refused);
        const RunResult res = compute(m_tool, ctx.doc, picks, m_values);
        if (!res.ok) return cancelled(tr("%1: %2", m_tool.command, res.why));
        int defs = 0;
        const std::vector<ObjectId> added = addResults(ctx.doc, res, &defs);
        if (added.empty() && defs == 0) return cancelled(tr("%1: the graph gave nothing to add.", m_tool.command));
        std::string msg = tr("%1: %2 objects added.", m_tool.command, int(added.size()));
        if (const std::string line = readoutLine(res.readouts); !line.empty()) msg += " " + line;  // card TOOL-IF
        if (m_live && !added.empty()) {
            HistoryRecord h;
            h.command = m_tool.command;
            for (const ToolInput* o : m_tool.options()) {
                // Card 77J: text, colour and point values kept as they are (a text in the key, colours and points as points).
                const std::string& v = m_values[o->name];
                if (o->kind == ToolInput::Kind::Text) h.values["_t:" + o->name + "=" + v] = 1;
                else if (o->kind == ToolInput::Kind::Colour || o->kind == ToolInput::Kind::Point) h.points[o->name] = historyPoint(*o, v);
                else h.values[o->name] = historyNumber(*o, v);
            }
            h.values["_units"] = double(int(ctx.doc.units()));
            for (size_t i = 0; i < m_geo.size(); ++i) h.numbers.push_back(double(picks[i].size()));
            // Card 77J (71F): which output each result is, so a live update matches them by output, not by order.
            if (added.size() == res.keys.size())
                for (size_t i = 0; i < res.keys.size(); ++i) h.values["_key" + std::to_string(i)] = res.keys[i];
            if (recordHistory(ctx.doc, added, parents, h, true)) msg += " " + tr("Kept live: the results follow their input objects.");
        }
        for (const std::string& n : res.notes) msg += "\n" + n;
        ctx.doc.setSelection(added);
        m_ran = true;
        rememberValues(m_tool.command, m_values);  // card 77J
        return done(msg);
    }

    NodeTool m_tool;
    Values m_values;
    std::map<std::string, std::string> m_refused;  // card TOOL-IF: by option (lower case): why its last value was refused
    bool m_live = false;
    std::vector<const ToolInput*> m_geo;
    std::vector<std::vector<ObjectId>> m_picks;
    size_t m_at = 0;
    int m_asking = -1;
    bool m_ran = false;
};

// Live results made again from their parents as they are now: the tool computed in a scratch model holding them (with
// their lasting ids, as Pick from Model finds them).
// Card 77J (71F): whether the tool's graph reads objects of the model besides its geometry inputs (a model.* node that is
// not one of them: Pick from Model by name, layer or type, a block or layer query).
bool readsOtherObjects(const NodeTool& t)
{
    Graph g;
    if (!readGraph(t.graph, g)) return false;
    std::set<nodes::NodeId> inputs;
    for (const ToolInput* in : t.geometryInputs()) inputs.insert(in->node);
    for (const Node& n : g.nodes())
        if (n.kind.rfind("model.", 0) == 0 && !inputs.count(n.id)) return true;
    return false;
}

std::string uuidText(const ON_UUID& u)
{
    char b[48];
    ON_UuidToString(u, b);
    return b;
}

// Card TOOL-IF: the option values a live result's record holds, as they are typed ("Large", "Yes", "12").
Values valuesOfRecord(const NodeTool& t, const HistoryRecord& r)
{
    Values values;
    for (const ToolInput* o : t.options()) {
        if (o->kind == ToolInput::Kind::Text) {  // card 77J
            const std::string prefix = "_t:" + o->name + "=";
            for (const auto& [k, d] : r.values)
                if (k.rfind(prefix, 0) == 0) values[o->name] = k.substr(prefix.size());
            continue;
        }
        if (o->kind == ToolInput::Kind::Colour || o->kind == ToolInput::Kind::Point) {
            const auto pt = r.points.find(o->name);
            if (pt == r.points.end()) continue;
            const ON_3dPoint p = pt->second;
            values[o->name] = o->kind == ToolInput::Kind::Colour
                                  ? model::colourText(ON_Color(int(std::lround(p.x)), int(std::lround(p.y)), int(std::lround(p.z))))
                                  : numberText(p.x) + "," + numberText(p.y) + "," + numberText(p.z);
            continue;
        }
        const auto it = r.values.find(o->name);
        if (it == r.values.end()) continue;
        const double d = it->second;
        switch (o->kind) {
        case ToolInput::Kind::Toggle: values[o->name] = d != 0 ? "Yes" : "No"; break;
        case ToolInput::Kind::Choice:
            if (!o->choices.empty()) values[o->name] = o->choices[size_t(std::clamp(int(std::lround(d)), 0, int(o->choices.size()) - 1))];
            break;
        case ToolInput::Kind::Integer: values[o->name] = numberText(double(std::llround(d))); break;
        default: values[o->name] = numberText(d); break;
        }
    }
    return values;
}

// Card TOOL-IF: what a live run reported, kept with what it was computed from (the tool, the record's values, the
// parents as they were), so asking for it again costs no computing while none of these changed.
struct LiveKept {
    std::string signature;
    std::vector<std::pair<std::string, std::string>> readouts;
};
std::mutex& liveMutex()
{
    static std::mutex m;
    return m;
}
std::map<std::string, LiveKept>& liveKept()
{
    static std::map<std::string, LiveKept> m;
    return m;
}

std::string liveSignature(const NodeTool& t, const HistoryRecord& r, const std::vector<const ON_Geometry*>& parents, const Document* model)
{
    char buf[96];
    std::string s = t.command + "#" + std::to_string(std::hash<std::string>()(t.graph)) + "#" + std::to_string(t.outputs.size());
    for (const auto& [k, v] : r.values) {
        std::snprintf(buf, sizeof buf, "=%.17g", v);
        s += "|" + k + buf;
    }
    for (const auto& [k, p] : r.points) {
        std::snprintf(buf, sizeof buf, "=%.17g,%.17g,%.17g", p.x, p.y, p.z);
        s += "|" + k + buf;
    }
    for (double n : r.numbers) s += "|" + numberText(n);
    bool weak = false;
    for (const ON_Geometry* g : parents) {
        if (!g) {
            s += "|gone";
            continue;
        }
        const ON_BoundingBox b = g->BoundingBox();
        const unsigned crc = unsigned(g->DataCRC(0));
        if (crc == 0) weak = true;  // a kind of geometry without a checksum of its own: only its box tells it apart
        std::snprintf(buf, sizeof buf, "|%u:%u:%.17g,%.17g,%.17g", unsigned(g->ObjectType()), crc, b.m_min.x, b.m_min.y, b.m_min.z);
        s += buf;
        std::snprintf(buf, sizeof buf, ":%.17g,%.17g,%.17g", b.m_max.x, b.m_max.y, b.m_max.z);
        s += buf;
    }
    // A graph that reads other objects of the model depends on all of it: any change of the model counts. So it does
    // when a parent has no checksum (its shape may change inside the same box).
    if (model && (weak || readsOtherObjects(t))) {
        std::snprintf(buf, sizeof buf, "|model %p rev %lu", static_cast<const void*>(model), model->revision());
        s += buf;
    }
    return s;
}

// The tool computed for a live result's record from its parents as given, in a scratch model holding them (with their
// lasting ids, as Pick from Model finds them). `model`: the model the result is in (its other objects, for a graph that
// reads them), may be null.
RunResult computeRecord(const NodeTool& t, const HistoryRecord& r, const std::vector<const ON_Geometry*>& parents, const Document* model)
{
    Document scratch;
    const auto units = ON::LengthUnitSystem(int(r.value("_units", double(int(ON::LengthUnitSystem::Millimeters)))));
    scratch.setUnits(units);
    std::vector<std::vector<std::string>> picks;
    size_t at = 0;
    for (double count : r.numbers) {
        picks.emplace_back();
        for (int k = 0; k < int(count) && at < parents.size() && at < r.parents.size(); ++k, ++at) {
            if (!parents[at]) continue;
            const ObjectId id = scratch.add(*parents[at], -1, nullptr, true);
            if (!id) continue;
            scratch.setObjectUuid(id, r.parents[at]);
            char u[48];
            ON_UuidToString(r.parents[at], u);
            picks.back().push_back(std::string("{") + u + "}");
        }
    }
    // Card 77J (71F): a graph reading other objects of the model (a Pick from Model by name, layer or type that is not
    // one of the tool's inputs) finds them: the model's other objects (with their layers, names and lasting ids) are
    // put in the scratch model too, except the tool's own results of this run.
    if (model && readsOtherObjects(t)) {
        std::map<int, int> layers;
        for (size_t i = 0; i < model->layers().size(); ++i) layers[int(i)] = scratch.addLayer(model->layers()[i]);
        std::set<std::string> have;
        for (const ON_UUID& u : r.parents) have.insert(uuidText(u));
        for (const Object& o : model->objects()) {
            if (!o.geometry || have.count(uuidText(o.uuid))) continue;
            if (const HistoryRecord* own = historyOf(o); own && own->run == r.run) continue;
            const auto l = layers.find(o.layer);
            const ObjectId id = scratch.add(*o.geometry, l == layers.end() ? -1 : l->second, nullptr, true);
            if (!id) continue;
            scratch.setObjectUuid(id, o.uuid);
            if (!o.name.empty()) scratch.setObjectName(id, o.name);
        }
    }
    RunResult res = compute(t, scratch, picks, valuesOfRecord(t, r));
    if (!t.outputs.empty()) {
        const std::lock_guard<std::mutex> lock(liveMutex());
        auto& kept = liveKept();
        if (kept.size() > 512) kept.clear();
        kept[uuidText(r.run)] = {liveSignature(t, r, parents, model), res.readouts};
    }
    return res;
}

HistoryBuild historyBuild(const std::string& command)
{
    return [command](const HistoryRecord& r, const std::vector<const ON_Geometry*>& parents, double tol,
                     std::string& why) -> std::vector<std::unique_ptr<ON_Geometry>> {
        const NodeTool* t = findTool(command);
        if (!t) {
            why = "the node tool " + command + " is not loaded";
            return {};
        }
        (void)tol;
        const RunResult res = computeRecord(*t, r, parents, historyModel());
        if (!res.ok) {
            why = res.why;
            return {};
        }
        std::vector<std::unique_ptr<ON_Geometry>> out;
        // Card 77J (71F): matched by output (the keys kept when it ran): each object gets the result of its own output; one
        // whose output gave nothing now cannot be made (said, kept as it was); new results have no object to go to.
        std::vector<double> kept;
        for (size_t i = 0;; ++i) {
            const auto it = r.values.find("_key" + std::to_string(i));
            if (it == r.values.end()) break;
            kept.push_back(it->second);
        }
        if (!kept.empty() && res.keys.size() == res.geometry.size()) {
            out.resize(kept.size());
            for (size_t j = 0; j < res.geometry.size(); ++j)
                for (size_t i = 0; i < kept.size(); ++i)
                    if (!out[i] && kept[i] == res.keys[j] && res.geometry[j]) {
                        out[i].reset(ON_Geometry::Cast(res.geometry[j]->Duplicate()));
                        break;
                    }
            return out;
        }
        for (const auto& g : res.geometry) out.emplace_back(g ? ON_Geometry::Cast(g->Duplicate()) : nullptr);
        return out;
    };
}

// Card 71F: the tools as commands (createCommand asks after the built-in ones).
const bool g_hooked = (setRuntimeCommands(
                           [](const std::string& name) -> std::unique_ptr<Command> {
                               if (const NodeTool* t = findTool(name)) return std::make_unique<NodeToolCommand>(*t);
                               return nullptr;
                           },
                           [] {
                               std::vector<std::string> out;
                               for (const NodeTool& t : store().list) out.push_back(t.command);
                               return out;
                           }),
                       true);

}  // namespace

namespace {
std::map<std::string, Values>& remembered()
{
    static std::map<std::string, Values> m;
    return m;
}
}  // namespace

const Values* lastValues(const std::string& command)
{
    const auto it = remembered().find(lower(command));
    return it == remembered().end() ? nullptr : &it->second;
}
void rememberValues(const std::string& command, const Values& v) { remembered()[lower(command)] = v; }
void forgetValues(const std::string& command)
{
    if (command.empty()) remembered().clear();
    else remembered().erase(lower(command));
}

const char* kindWord(ToolInput::Kind k)
{
    switch (k) {
    case ToolInput::Kind::Geometry: return "geometry";
    case ToolInput::Kind::Number: return "number";
    case ToolInput::Kind::Integer: return "integer";
    case ToolInput::Kind::Toggle: return "toggle";
    case ToolInput::Kind::Choice: return "choice";
    case ToolInput::Kind::Text: return "text";
    case ToolInput::Kind::Colour: return "colour";
    case ToolInput::Kind::Point: return "point";
    }
    return "number";
}

std::string ToolInput::where() const
{
    std::string s = "node ";
    for (NodeId id : inside) s += std::to_string(id) + "/";
    s += std::to_string(node);
    if (!port.empty()) s += " " + port;
    return s;
}

std::vector<const ToolInput*> NodeTool::geometryInputs() const
{
    std::vector<const ToolInput*> v;
    for (const ToolInput& i : inputs)
        if (i.kind == ToolInput::Kind::Geometry) v.push_back(&i);
    return v;
}

std::vector<const ToolInput*> NodeTool::options() const
{
    std::vector<const ToolInput*> v;
    for (const ToolInput& i : inputs)
        if (i.isOption()) v.push_back(&i);
    return v;
}

const ToolInput* NodeTool::option(const std::string& n) const
{
    for (const ToolInput& i : inputs)
        if (i.isOption() && sameName(i.name, n)) return &i;
    return nullptr;
}

// ---------------------------------------------------------------- making a tool

std::vector<ToolInput> candidateInputs(const Graph& g)
{
    std::vector<ToolInput> geo, opts;
    auto linked = [&](NodeId id, const std::string& port) { return g.linkInto(id, port).has_value(); };
    for (const Node* n : readingOrder(g)) {
        ToolInput in;
        in.node = n->id;
        in.label = playerName(g, *n);
        if (n->kind == kPickKind) {
            in.kind = ToolInput::Kind::Geometry;
            geo.push_back(in);
            continue;
        }
        if (n->kind == "number" || n->kind == "integer" || n->kind == "slider") {
            if (linked(n->id, "Value")) continue;
            const Data d = g.inputData(n->id, "Value");
            const bool whole = n->kind == "integer" || n->prop("number.type") == "integer";
            in.kind = whole ? ToolInput::Kind::Integer : ToolInput::Kind::Number;
            in.def = whole ? numberText(double(std::llround(firstNumber(d)))) : numberText(firstNumber(d));
            if (n->kind == "slider" && !linked(n->id, "Min") && !linked(n->id, "Max")) {
                in.min = firstNumber(g.inputData(n->id, "Min"));
                in.max = firstNumber(g.inputData(n->id, "Max"));
                if (in.min > in.max) std::swap(in.min, in.max);
            }
            opts.push_back(in);
            continue;
        }
        if (n->kind == "boolean") {
            if (linked(n->id, "Value")) continue;
            const Data d = g.inputData(n->id, "Value");
            const auto c = d.empty() ? std::nullopt : convert(d[0], Type::Boolean);
            in.kind = ToolInput::Kind::Toggle;
            in.def = c && c->asBoolean() && *c->asBoolean() ? "Yes" : "No";
            opts.push_back(in);
            continue;
        }
        // Card 77J (71F): text, colour, point and Graph Mapper inputs as options.
        if (n->kind == "text") {
            if (linked(n->id, "Value")) continue;
            in.kind = ToolInput::Kind::Text;
            in.def = firstText(g.inputData(n->id, "Value"));
            opts.push_back(in);
            continue;
        }
        if (n->kind == "input.colour") {
            const auto c = model::readColour(n->prop("colour.value", "#2080e0"));
            in.kind = ToolInput::Kind::Colour;
            in.def = c ? model::colourText(*c) : std::string("#2080e0");
            opts.push_back(in);
            continue;
        }
        if (n->kind == "point") {
            if (linked(n->id, "X") || linked(n->id, "Y") || linked(n->id, "Z")) continue;
            in.kind = ToolInput::Kind::Point;
            in.def = numberText(firstNumber(g.inputData(n->id, "X"))) + "," + numberText(firstNumber(g.inputData(n->id, "Y"))) + "," +
                     numberText(firstNumber(g.inputData(n->id, "Z")));
            opts.push_back(in);
            continue;
        }
        if (n->kind == "input.graphmapper") {
            in.kind = ToolInput::Kind::Choice;
            in.port = "prop:graph.type";
            for (const std::string& t : special::graphTypes()) {
                in.choices.push_back(token(t));
                in.values.push_back(t);
            }
            if (in.choices.empty()) continue;
            const std::string now = n->prop("graph.type", "bezier");
            const auto it = std::find(in.values.begin(), in.values.end(), now);
            in.def = it == in.values.end() ? in.choices.front() : in.choices[size_t(it - in.values.begin())];
            opts.push_back(in);
            // Its node still offers its other inputs (Values) when unlinked: nothing more here.
            continue;
        }
        if (n->kind == "input.valuelist") {
            const auto items = special::readListItems(n->prop("valuelist.items", "Circle=0\nSquare=1\nTriangle=2"));
            if (items.empty()) continue;
            in.kind = ToolInput::Kind::Choice;
            for (size_t i = 0; i < items.size(); ++i) {
                in.choices.push_back(token(items[i].name));
                in.values.push_back(std::to_string(i));
            }
            const auto sel = special::readSelection(n->prop("valuelist.selected", "0"), items.size());
            in.def = in.choices[sel.empty() ? 0 : size_t(sel.front())];
            opts.push_back(in);
            continue;
        }
        // Inputs with a list of values (Port::choices), not linked.
        if (const NodeKind* k = findKind(n->kind))
            for (const Port& p : k->inputs) {
                if (!p.choices || linked(n->id, p.name)) continue;
                ToolInput c;
                c.kind = ToolInput::Kind::Choice;
                c.node = n->id;
                c.port = p.name;
                c.label = p.name;
                for (const auto& [value, label] : p.choices()) {
                    if (value.empty() || label.rfind("## ", 0) == 0) continue;
                    const std::string t = token(value);
                    if (std::find(c.choices.begin(), c.choices.end(), t) != c.choices.end()) continue;
                    c.choices.push_back(t);
                    c.values.push_back(value);
                }
                if (c.choices.empty()) continue;
                const std::string now = firstText(g.inputData(n->id, p.name));
                const auto it = std::find(c.values.begin(), c.values.end(), now);
                if (it != c.values.end()) c.def = c.choices[size_t(it - c.values.begin())];
                else if (!now.empty()) {
                    c.choices.insert(c.choices.begin(), token(now));
                    c.values.insert(c.values.begin(), now);
                    c.def = c.choices.front();
                } else
                    c.def = c.choices.front();
                opts.push_back(c);
            }
    }
    std::vector<ToolInput> all = geo;
    all.insert(all.end(), opts.begin(), opts.end());
    // Names: from the labels, unique, never the tools' own Live.
    std::vector<std::string> used;
    for (ToolInput& in : all) {
        std::string base = camel(in.label);
        if (sameName(base, kLiveOption)) base += "Value";
        std::string n = base;
        for (int k = 2; std::any_of(used.begin(), used.end(), [&](const std::string& u) { return sameName(u, n); }); ++k) n = base + std::to_string(k);
        in.name = n;
        used.push_back(n);
    }
    return all;
}

// ---------------------------------------------------------------- card TOOL-IF: any input as an option, outputs reported

namespace {

// The graph the subnets of `path` lead into, read (a copy handed to `fn`); false and `why` when one is not a subnet.
bool graphInside(const Graph& g, const std::vector<NodeId>& path, size_t at, const std::function<void(const Graph&)>& fn, std::string* why)
{
    if (at == path.size()) {
        fn(g);
        return true;
    }
    const Node* n = g.node(path[at]);
    if (!n || !isSubnetNode(*n)) {
        if (why) *why = "node " + std::to_string(path[at]) + (n ? " is not a subnet (a saved node's parameters are inputs of the node itself)" : " is not there");
        return false;
    }
    Graph inner;
    if (!innerGraphOf(g, path[at], inner, why)) return false;
    return graphInside(inner, path, at + 1, fn, why);
}

// The same, changed: `fn` changes the graph inside and every subnet on the way takes its changed inside.
bool changeInside(Graph& g, const std::vector<NodeId>& path, size_t at, const std::function<void(Graph&)>& fn)
{
    if (at == path.size()) {
        fn(g);
        return true;
    }
    const Node* n = g.node(path[at]);
    if (!n || !isSubnetNode(*n)) return false;
    Graph inner;
    if (!innerGraphOf(g, path[at], inner)) return false;
    if (!changeInside(inner, path, at + 1, fn)) return false;
    return setInnerGraph(g, path[at], inner, true);
}

bool ownValueKind(const std::string& kind)
{
    return kind == "number" || kind == "integer" || kind == "slider" || kind == "boolean" || kind == "text";
}

// One input of a node as an option: nothing when it is linked, holds nothing, or holds what an option cannot be (a
// point, a colour, geometry). `why` says which.
std::optional<ToolInput> portOption(const Graph& g, const Node& n, const Port& p, std::string* why = nullptr)
{
    auto no = [&](const char* w) -> std::optional<ToolInput> {
        if (why) *why = w;
        return std::nullopt;
    };
    if (g.linkInto(n.id, p.name).has_value()) return no("it is linked: only an input that is not linked can be an option");
    const NodeKind* k = g.kindOf(n.id);
    ToolInput in;
    in.node = n.id;
    in.port = p.name;
    in.exposed = true;
    const std::string own = n.prop("name");
    in.label = (own.empty() ? (k ? k->name : n.kind) : own) + ": " + p.name;
    const Data d = g.inputData(n.id, p.name);
    if (p.choices) {
        in.kind = ToolInput::Kind::Choice;
        for (const auto& [value, label] : p.choices()) {
            if (value.empty() || label.rfind("## ", 0) == 0) continue;
            const std::string tk = token(value);
            if (std::find(in.choices.begin(), in.choices.end(), tk) != in.choices.end()) continue;
            in.choices.push_back(tk);
            in.values.push_back(value);
        }
        if (!in.choices.empty()) {
            const std::string now = firstText(d);
            const auto it = std::find(in.values.begin(), in.values.end(), now);
            if (it != in.values.end()) in.def = in.choices[size_t(it - in.values.begin())];
            else if (!now.empty()) {
                in.choices.insert(in.choices.begin(), token(now));
                in.values.insert(in.values.begin(), now);
                in.def = in.choices.front();
            } else
                in.def = in.choices.front();
            return in;
        }
        in.choices.clear();
        in.values.clear();
    }
    if (p.multiline) return no("it is a text of several lines");
    Type type = p.type;
    if (type == Type::Any && !d.empty()) type = d[0].type();
    switch (type) {
    case Type::Number:
        if (d.empty()) return no("it holds nothing now");
        in.kind = ToolInput::Kind::Number;
        in.def = numberText(firstNumber(d));
        break;
    case Type::Integer:
        if (d.empty()) return no("it holds nothing now");
        in.kind = ToolInput::Kind::Integer;
        in.def = numberText(double(std::llround(firstNumber(d))));
        break;
    case Type::Boolean: {
        if (d.empty()) return no("it holds nothing now");
        const auto c = convert(d[0], Type::Boolean);
        in.kind = ToolInput::Kind::Toggle;
        in.def = c && c->asBoolean() && *c->asBoolean() ? "Yes" : "No";
        break;
    }
    case Type::Text:
        in.kind = ToolInput::Kind::Text;
        in.def = firstText(d);
        break;
    default:
        return no("it holds no number, whole number, yes / no or text (a point or a colour: put a Point or Colour node there, they are options by themselves)");
    }
    // A slider's own range.
    if (n.kind == "slider" && p.name == "Value" && !g.linkInto(n.id, "Min").has_value() && !g.linkInto(n.id, "Max").has_value()) {
        in.min = firstNumber(g.inputData(n.id, "Min"));
        in.max = firstNumber(g.inputData(n.id, "Max"));
        if (in.min > in.max) std::swap(in.min, in.max);
    }
    return in;
}

void collectExposable(const Graph& g, std::vector<NodeId>& path, std::vector<ToolInput>& out)
{
    const bool top = path.empty();
    for (const Node* n : readingOrder(g)) {
        if (isSubnetIo(*n) || n->kind == kPickKind) continue;
        const NodeKind* k = g.kindOf(n->id);
        if (!k) continue;
        // In the tool's own graph the value nodes (and inputs with a list of values) are options without being named.
        const bool automatic = top && (ownValueKind(n->kind) || n->kind == "input.colour" || n->kind == "point" || n->kind == "input.graphmapper" ||
                                       n->kind == "input.valuelist");
        if (!automatic)
            for (const Port& p : k->inputs) {
                if (top && p.choices) continue;
                if (ownValueKind(n->kind) && p.name != "Value") continue;
                if (auto in = portOption(g, *n, p)) {
                    in->inside = path;
                    out.push_back(std::move(*in));
                }
            }
        if (isSubnetNode(*n) && path.size() < 8) {
            Graph inner;
            if (innerGraphOf(g, n->id, inner)) {
                path.push_back(n->id);
                collectExposable(inner, path, out);
                path.pop_back();
            }
        }
    }
}

bool applyRange(ToolInput& in, const std::optional<double>& lo, const std::optional<double>& hi, std::string* why)
{
    if (!lo && !hi) return true;
    if (in.kind != ToolInput::Kind::Number && in.kind != ToolInput::Kind::Integer) {
        if (why) *why = in.name + " is not a number: a range is for numbers";
        return false;
    }
    if (lo) in.min = *lo;
    if (hi) in.max = *hi;
    if (!(in.min <= in.max)) {
        if (why) *why = in.name + ": the range's least (" + numberText(in.min) + ") is above its most (" + numberText(in.max) + ")";
        return false;
    }
    const double now = readNumber(in.def).value_or(0);
    if (now < in.min - 1e-12 || now > in.max + 1e-12) {
        if (why) *why = in.name + " is " + in.def + " in the graph now, outside the range " + numberText(in.min) + " to " + numberText(in.max);
        return false;
    }
    return true;
}

// The nodes whose results a tool adds. As NodePlayer chooses them (the nodes marked for baking, else the previewed ends
// of the graph), but a node that only feeds what the tool reports is still an end: a result measured by a Volume node
// is added, although its geometry goes on into that node. The measuring nodes: the reported ones and what feeds them,
// as far as they give no geometry themselves.
std::vector<NodeId> toolEnds(const Graph& g, const std::vector<ToolOutput>& reported)
{
    if (reported.empty()) return playerOutputs(g);
    auto givesGeometry = [&](NodeId id) {
        const NodeKind* k = g.kindOf(id);
        if (!k) return true;
        for (const Port& p : k->outputs)
            if (p.type == Type::Geometry || p.type == Type::Any) return true;
        return false;
    };
    std::set<NodeId> measuring;
    std::vector<NodeId> todo;
    for (const ToolOutput& o : reported) todo.push_back(o.node);
    while (!todo.empty()) {
        const NodeId id = todo.back();
        todo.pop_back();
        if (givesGeometry(id) || !measuring.insert(id).second) continue;
        for (const Link& l : g.links())
            if (l.to == id) todo.push_back(l.from);
    }
    std::vector<NodeId> chosen, previewed;
    for (const Node& n : g.nodes()) {
        if (playerBakes(n)) chosen.push_back(n.id);
        const bool feeds = std::any_of(g.links().begin(), g.links().end(), [&](const Link& l) { return l.from == n.id && !measuring.count(l.to); });
        if (n.preview && !feeds && n.kind != kPickKind && !measuring.count(n.id)) previewed.push_back(n.id);
    }
    return chosen.empty() ? previewed : chosen;
}

std::string rangeText(const ToolInput& i)
{
    const bool lo = std::isfinite(i.min), hi = std::isfinite(i.max);
    if (lo && hi) return numberText(i.min) + " to " + numberText(i.max);
    if (lo) return numberText(i.min) + " or more";
    if (hi) return numberText(i.max) + " or less";
    return {};
}

}  // namespace

std::vector<ToolInput> exposableInputs(const Graph& g)
{
    std::vector<ToolInput> out;
    std::vector<NodeId> path;
    collectExposable(g, path, out);
    return out;
}

std::vector<ToolOutput> reportableOutputs(const Graph& g)
{
    std::vector<ToolOutput> out;
    for (const Node* n : readingOrder(g)) {
        if (n->kind == kPickKind) continue;
        const NodeKind* k = g.kindOf(n->id);
        const NodeState* s = g.state(n->id);
        if (!k || !s) continue;
        for (size_t i = 0; i < k->outputs.size() && i < s->outputs.size(); ++i) {
            const Data& d = s->outputs[i];
            if (d.empty()) continue;
            const Type ty = d[0].type();
            if (ty != Type::Number && ty != Type::Integer && ty != Type::Boolean && ty != Type::Text && ty != Type::Point && ty != Type::Vector) continue;
            ToolOutput o;
            o.node = n->id;
            o.port = k->outputs[i].name;
            o.name = camel(o.port);
            o.help = readoutText(d);
            out.push_back(std::move(o));
        }
    }
    return out;
}

std::string readoutLine(const std::vector<std::pair<std::string, std::string>>& readouts)
{
    std::string s;
    for (const auto& [name, text] : readouts) s += (s.empty() ? "" : "; ") + name + " = " + text;
    return s.empty() ? s : s + ".";
}

std::string checkCommandName(const std::string& name, const std::function<bool(const std::string&)>& taken, const std::string& replacing)
{
    if (name.empty()) return "give the tool a command name";
    if (!std::isalpha(static_cast<unsigned char>(name[0]))) return "a command name starts with a letter (" + name + ")";
    for (unsigned char c : name)
        if (c >= 128 || !(std::isalnum(c) || c == '_')) return "a command name has only letters, digits and _ (" + name + ")";
    if (name.size() > 40) return "a command name has at most 40 characters";
    if (sameName(name, kLiveOption)) return "Live is every tool's own option";
    const bool tool = findTool(name) != nullptr;
    if (!tool || (!replacing.empty() && !sameName(replacing, name))) {
        for (const std::string& c : implementedCommands())
            if (sameName(c, name) && !findTool(c)) return name + " is a command of Sophicfire already";
    }
    const auto& tk = taken ? taken : store().taken;
    if (tk && tk(name) && !tool) return name + " is a command of Sophicfire already";
    return {};
}

std::optional<NodeTool> makeTool(const MakeRequest& r, std::string* why, const std::function<bool(const std::string&)>& taken)
{
    auto fail = [&](const std::string& w) -> std::optional<NodeTool> {
        if (why) *why = w;
        return std::nullopt;
    };
    if (const std::string w = checkCommandName(r.command, taken, r.command); !w.empty()) return fail(w);
    Graph g;
    std::string err;
    if (!readGraph(r.graph, g, &err)) return fail("the node graph cannot be read: " + err);
    if (g.nodes().empty()) return fail("the node graph is empty");
    NodeTool t;
    t.command = r.command;
    t.name = r.name.empty() ? r.command : r.name;
    t.nameZh = r.nameZh;
    t.description = r.description;
    t.descriptionZh = r.descriptionZh;
    t.icon = r.icon.empty() ? "generated" : r.icon;
    t.menu = r.menu;
    t.toolbar = r.toolbar;
    t.live = r.live;
    t.author = r.author.empty() ? "me" : r.author;
    t.graph = r.graph;
    for (ToolInput& in : candidateInputs(g)) {
        const bool listed = std::find(r.inputs.begin(), r.inputs.end(), in.node) != r.inputs.end();
        if (r.inputs.empty() ? !r.autoInputs : !listed) continue;
        if (const auto it = r.names.find(in.node); it != r.names.end() && in.port.empty() && !trim(it->second).empty()) in.name = camel(it->second);
        t.inputs.push_back(in);
    }
    // Card TOOL-IF: inputs made options by naming them (any node's input, also inside a subnet).
    for (const MakeRequest::Expose& e : r.expose) {
        ToolInput at;
        at.inside = e.inside;
        at.node = e.node;
        at.port = e.port;
        std::optional<ToolInput> made;
        std::string w;
        const bool found = graphInside(g, e.inside, 0, [&](const Graph& in) {
            const Node* n = in.node(e.node);
            if (!n) {
                w = "there is no such node";
                return;
            }
            const NodeKind* k = in.kindOf(n->id);
            std::string port = e.port;
            if (port.empty() && k) port = ownValueKind(n->kind) ? "Value" : k->inputs.size() == 1 ? k->inputs.front().name : std::string();
            const Port* p = k && !port.empty() ? k->input(port) : nullptr;
            if (!p) {
                std::string has;
                if (k)
                    for (const Port& q : k->inputs) has += (has.empty() ? "" : ", ") + q.name;
                w = (port.empty() ? std::string("say which input (port)") : "it has no input \"" + port + "\"") + (has.empty() ? "" : ": it has " + has);
                return;
            }
            made = portOption(in, *n, *p, &w);
        }, &w);
        if (!found || !made) return fail("expose " + at.where() + ": " + w);
        made->inside = e.inside;
        // An input that is an option already (a value node's own value, an input with a list of values): that one.
        ToolInput* target = nullptr;
        if (e.inside.empty())
            for (ToolInput& have : t.inputs)
                if (have.isOption() && have.node == e.node && (have.port == made->port || (have.port.empty() && made->port == "Value"))) target = &have;
        if (!target) {
            std::string base = camel(trim(e.name).empty() ? made->port : e.name);
            if (sameName(base, kLiveOption)) base += "Value";
            std::string name = base;
            if (trim(e.name).empty())
                for (int k = 2; std::any_of(t.inputs.begin(), t.inputs.end(), [&](const ToolInput& u) { return sameName(u.name, name); }); ++k)
                    name = base + std::to_string(k);
            made->name = name;
            t.inputs.push_back(std::move(*made));
            target = &t.inputs.back();
        } else if (!trim(e.name).empty()) {
            target->name = camel(e.name);
            if (sameName(target->name, kLiveOption)) target->name += "Value";
        }
        if (!trim(e.help).empty()) target->help = trim(e.help);
        if (!applyRange(*target, e.min, e.max, &w)) return fail(w);
    }
    auto optionNamed = [&](const std::string& n) -> ToolInput* {
        for (ToolInput& in : t.inputs)
            if (in.isOption() && sameName(in.name, n)) return &in;
        return nullptr;
    };
    auto optionNames = [&] {
        std::string s;
        for (const ToolInput& in : t.inputs)
            if (in.isOption()) s += (s.empty() ? "" : ", ") + in.name;
        return s.empty() ? std::string("none") : s;
    };
    for (const auto& [n, text] : r.help) {
        ToolInput* in = optionNamed(n);
        if (!in) return fail("help: the tool has no option " + n + " (it has: " + optionNames() + ")");
        in->help = trim(text);
    }
    for (const auto& [n, range] : r.ranges) {
        ToolInput* in = optionNamed(n);
        if (!in) return fail("ranges: the tool has no option " + n + " (it has: " + optionNames() + ")");
        std::string w;
        if (!applyRange(*in, range.first, range.second, &w)) return fail(w);
    }
    // Card TOOL-IF: what the tool reports after each run.
    for (ToolOutput o : r.outputs) {
        const Node* n = g.node(o.node);
        if (!n) return fail("outputs: the graph has no node " + std::to_string(o.node) + " (an output inside a subnet: bring it out through a Subnet Output)");
        const NodeKind* k = g.kindOf(n->id);
        if (!k || k->outputs.empty()) return fail("outputs: node " + std::to_string(o.node) + " gives nothing");
        if (o.port.empty()) o.port = k->outputs.front().name;
        else if (const Port* p = k->output(o.port)) o.port = p->name;
        else {
            std::string has;
            for (const Port& q : k->outputs) has += (has.empty() ? "" : ", ") + q.name;
            return fail("outputs: node " + std::to_string(o.node) + " (" + k->name + ") has no output \"" + o.port + "\": it has " + has);
        }
        o.name = camel(trim(o.name).empty() ? o.port : o.name);
        o.help = trim(o.help);
        for (const ToolOutput& have : t.outputs)
            if (sameName(have.name, o.name)) return fail("two outputs are named " + o.name);
        t.outputs.push_back(std::move(o));
    }
    if (toolEnds(g, t.outputs).empty())
        return fail("the graph has nothing to add: switch on the preview of the nodes whose results the tool gives (or mark them for baking)");
    // Names unique again after own names.
    for (size_t i = 0; i < t.inputs.size(); ++i)
        for (size_t j = 0; j < i; ++j)
            if (sameName(t.inputs[i].name, t.inputs[j].name)) return fail("two inputs are named " + t.inputs[i].name);
    return t;
}

// ---------------------------------------------------------------- the record

json::Value toolJson(const NodeTool& t)
{
    using json::Value;
    Value o = Value::object();
    o.set("format", Value::string("sophicfire-node-tool"));
    // Version 2 (card TOOL-IF) only when the tool has what version 1 does not know: an input of any node as an option,
    // or outputs it reports.
    const bool two = !t.outputs.empty() || std::any_of(t.inputs.begin(), t.inputs.end(), [](const ToolInput& i) { return i.exposed; });
    o.set("version", Value::number(two ? 2 : 1));
    o.set("command", Value::string(t.command));
    o.set("name", Value::string(t.name));
    o.set("name_zh", Value::string(t.nameZh));
    o.set("description", Value::string(t.description));
    o.set("description_zh", Value::string(t.descriptionZh));
    o.set("icon", Value::string(t.icon));
    o.set("menu", Value::string(t.menu));
    o.set("toolbar", Value::boolean(t.toolbar));
    o.set("live", Value::boolean(t.live));
    o.set("author", Value::string(t.author));
    Value ins = Value::array();
    for (const ToolInput& i : t.inputs) {
        Value x = Value::object();
        x.set("kind", Value::string(kindWord(i.kind)));
        x.set("node", Value::number(double(i.node)));
        if (!i.port.empty()) x.set("port", Value::string(i.port));
        x.set("name", Value::string(i.name));
        x.set("label", Value::string(i.label));
        if (i.isOption()) x.set("default", Value::string(i.def));
        if (!i.choices.empty()) {
            Value c = Value::array(), v = Value::array();
            for (const auto& s : i.choices) c.push(Value::string(s));
            for (const auto& s : i.values) v.push(Value::string(s));
            x.set("choices", c);
            x.set("values", v);
        }
        if (std::isfinite(i.min)) x.set("min", Value::number(i.min));
        if (std::isfinite(i.max)) x.set("max", Value::number(i.max));
        if (i.exposed) x.set("exposed", Value::boolean(true));
        if (!i.inside.empty()) {
            Value path = Value::array();
            for (NodeId id : i.inside) path.push(Value::number(double(id)));
            x.set("inside", std::move(path));
        }
        if (!i.help.empty()) x.set("help", Value::string(i.help));
        ins.push(std::move(x));
    }
    o.set("inputs", std::move(ins));
    if (!t.outputs.empty()) {
        Value outs = Value::array();
        for (const ToolOutput& u : t.outputs) {
            Value x = Value::object();
            x.set("node", Value::number(double(u.node)));
            x.set("port", Value::string(u.port));
            x.set("name", Value::string(u.name));
            if (!u.help.empty()) x.set("help", Value::string(u.help));
            outs.push(std::move(x));
        }
        o.set("outputs", std::move(outs));
    }
    // The graph as JSON (not text in a string), so the record stays readable.
    if (auto g = json::parse(t.graph)) o.set("graph", std::move(*g));
    else o.set("graph", Value::string(t.graph));
    return o;
}

bool readTool(const json::Value& v, NodeTool& out, std::string* why)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    if (!v.isObject() || v.str("format") != "sophicfire-node-tool") return fail("not a node tool (format sophicfire-node-tool)");
    if (v.num("version", 1) > 2) return fail("a node tool of a later version");
    NodeTool t;
    t.command = v.str("command");
    t.name = v.str("name");
    t.nameZh = v.str("name_zh");
    t.description = v.str("description");
    t.descriptionZh = v.str("description_zh");
    t.icon = v.str("icon", "generated");
    t.menu = v.str("menu");
    t.toolbar = v.flag("toolbar", true);
    t.live = v.flag("live", false);
    t.author = v.str("author");
    const json::Value* g = v.get("graph");
    if (!g) return fail("the tool has no graph");
    t.graph = g->isString() ? g->s : json::write(*g, 1);
    Graph probe;
    std::string err;
    if (!readGraph(t.graph, probe, &err)) return fail("its graph cannot be read: " + err);
    if (const json::Value* ins = v.get("inputs"); ins && ins->isArray())
        for (const json::Value& x : ins->items) {
            ToolInput i;
            const std::string k = x.str("kind");
            if (k == "geometry") i.kind = ToolInput::Kind::Geometry;
            else if (k == "number") i.kind = ToolInput::Kind::Number;
            else if (k == "integer") i.kind = ToolInput::Kind::Integer;
            else if (k == "toggle") i.kind = ToolInput::Kind::Toggle;
            else if (k == "choice") i.kind = ToolInput::Kind::Choice;
            else if (k == "text") i.kind = ToolInput::Kind::Text;
            else if (k == "colour") i.kind = ToolInput::Kind::Colour;
            else if (k == "point") i.kind = ToolInput::Kind::Point;
            else return fail("an input of an unknown kind \"" + k + "\"");
            i.node = NodeId(x.num("node"));
            i.port = x.str("port");
            i.name = x.str("name");
            i.label = x.str("label", i.name);
            i.def = x.str("default");
            if (const json::Value* c = x.get("choices"))
                for (const auto& s : c->items) i.choices.push_back(s.s);
            if (const json::Value* c = x.get("values"))
                for (const auto& s : c->items) i.values.push_back(s.s);
            if (x.get("min")) i.min = x.num("min");
            if (x.get("max")) i.max = x.num("max");
            i.exposed = x.flag("exposed", false);
            i.help = x.str("help");
            if (const json::Value* path = x.get("inside"); path && path->isArray())
                for (const auto& id : path->items) i.inside.push_back(NodeId(id.n));
            bool there = false;
            std::string lost;
            if (!graphInside(probe, i.inside, 0, [&](const Graph& in) { there = in.node(i.node) != nullptr; }, &lost) || !there)
                return fail("input " + i.name + " names " + i.where() + ", which the graph does not have");
            if (i.kind == ToolInput::Kind::Choice && (i.choices.empty() || i.choices.size() != i.values.size()))
                return fail("choice " + i.name + " has no values");
            t.inputs.push_back(std::move(i));
        }
    if (const json::Value* outs = v.get("outputs"); outs && outs->isArray())
        for (const json::Value& x : outs->items) {
            ToolOutput u;
            u.node = NodeId(x.num("node"));
            u.port = x.str("port");
            u.name = x.str("name");
            u.help = x.str("help");
            if (u.name.empty()) return fail("an output without a name");
            if (!probe.node(u.node)) return fail("output " + u.name + " names node " + std::to_string(u.node) + ", which the graph does not have");
            t.outputs.push_back(std::move(u));
        }
    out = std::move(t);
    return true;
}

assets::Asset toolAsset(const NodeTool& t)
{
    assets::Asset a;
    a.kind = kAssetKind;
    a.id = assetId(t.command);
    a.name = t.name.empty() ? t.command : t.name;
    a.nameZh = t.nameZh;
    a.category = "Node tools";
    a.categoryZh = "节点工具";
    a.tags = {"tool", "工具", t.command};
    a.description = t.description.empty() ? "A node graph saved as the command " + t.command + "." : t.description;
    a.descriptionZh = t.descriptionZh;
    a.author = t.author;
    a.source = "saved from the node editor as a tool (card 71F)";
    a.payload = json::Value::object();
    a.payload.set("tool", toolJson(t));
    a.origin = assets::Source::User;
    return a;
}

std::optional<NodeTool> toolOfAsset(const assets::Asset& a, std::string* why)
{
    if (a.kind != kAssetKind) {
        if (why) *why = "not a node tool asset";
        return std::nullopt;
    }
    const json::Value* t = a.payload.get("tool");
    NodeTool out;
    if (!t || !readTool(*t, out, why)) {
        if (why && why->empty()) *why = "the asset holds no tool";
        return std::nullopt;
    }
    return out;
}

// ---------------------------------------------------------------- the tools known now

bool registerTool(const NodeTool& t, std::string* why, const std::function<bool(const std::string&)>& taken)
{
    if (const std::string w = checkCommandName(t.command, taken, t.command); !w.empty()) {
        if (why) *why = w;
        return false;
    }
    auto& list = store().list;
    bool replaced = false;
    for (NodeTool& o : list)
        if (sameName(o.command, t.command)) {
            o = t;
            replaced = true;
        }
    if (!replaced) list.push_back(t);
    registerHistoryBuild(t.command.c_str(), historyBuild(t.command));  // the first time only; it looks the tool up when run
    changed();
    return true;
}

bool unregisterTool(const std::string& command)
{
    auto& list = store().list;
    const auto it = std::find_if(list.begin(), list.end(), [&](const NodeTool& t) { return sameName(t.command, command); });
    if (it == list.end()) return false;
    list.erase(it);
    changed();
    return true;
}

const NodeTool* findTool(const std::string& command)
{
    std::string n = command;
    while (!n.empty() && (n[0] == '_' || n[0] == '-' || n[0] == '!')) n.erase(0, 1);
    for (const NodeTool& t : store().list)
        if (sameName(t.command, n)) return &t;
    return nullptr;
}

std::vector<NodeTool> tools() { return store().list; }

void setToolsChanged(std::function<void()> f) { store().changed = std::move(f); }
void setNameTaken(std::function<bool(const std::string&)> f) { store().taken = std::move(f); }

// ---------------------------------------------------------------- kept in the settings folder

void setFolder(const std::string& f) { store().folder = f; }
const std::string& folder() { return store().folder; }

bool saveTool(const NodeTool& t, std::string* why, const std::function<bool(const std::string&)>& taken)
{
    if (folder().empty()) {
        if (why) *why = "no folder for your own tools";
        return false;
    }
    if (const std::string w = checkCommandName(t.command, taken, t.command); !w.empty()) {
        if (why) *why = w;
        return false;
    }
    std::error_code ec;
    fs::create_directories(fs::u8path(folder()), ec);
    const fs::path file = fs::u8path(folder()) / fs::u8path(assetId(t.command) + ".json");
    if (!spill(file, provenance::stampJson(assets::writeAsset(toolAsset(t))))) {  // card PROV: the writer stamp
        if (why) *why = "could not write " + file.string();
        return false;
    }
    return registerTool(t, why, taken);
}

int loadFolder(std::vector<std::string>* problems, const std::function<bool(const std::string&)>& taken)
{
    int n = 0;
    std::error_code ec;
    if (folder().empty() || !fs::is_directory(fs::u8path(folder()), ec)) return 0;
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(fs::u8path(folder()), ec))
        if (e.path().extension() == ".json" && e.path().filename().string().rfind("tool-", 0) == 0) files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (const fs::path& p : files) {
        assets::Asset a;
        std::string why;
        if (!assets::readAsset(slurp(p), a, &why) || a.kind != kAssetKind) continue;
        const auto t = toolOfAsset(a, &why);
        if (!t) {
            if (problems) problems->push_back(p.filename().string() + ": " + why);
            continue;
        }
        if (!registerTool(*t, &why, taken)) {
            if (problems) problems->push_back(p.filename().string() + ": " + why);
            continue;
        }
        ++n;
    }
    return n;
}

bool deleteTool(const std::string& command, std::string* why)
{
    const NodeTool* t = findTool(command);
    if (!t) {
        if (why) *why = "no node tool named " + command;
        return false;
    }
    const std::string name = t->command;
    if (!folder().empty()) {
        std::error_code ec;
        fs::remove(fs::u8path(folder()) / fs::u8path(assetId(name) + ".json"), ec);
    }
    return unregisterTool(name);
}

bool exportTool(const std::string& command, const std::string& path, std::string* why)
{
    const NodeTool* t = findTool(command);
    if (!t) {
        if (why) *why = "no node tool named " + command;
        return false;
    }
    if (!spill(fs::u8path(path), provenance::stampJson(assets::writeAsset(toolAsset(*t))))) {
        if (why) *why = "could not write " + path;
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- Python script nodes (card 75B)

namespace {

struct TrustState {
    ScriptTrust hooks;
    std::set<std::string> allowed;  // this session
};
TrustState& trust()
{
    static TrustState s;
    return s;
}

GraphRisks risksOf(const NodeTool& t)
{
    Graph g;
    if (!readGraph(t.graph, g)) return {};
    return graphRisks(g, {});
}

}  // namespace

std::vector<std::string> pythonScripts(const NodeTool& t) { return risksOf(t).scripts; }
bool hasPython(const NodeTool& t) { return !risksOf(t).scripts.empty(); }

std::string scriptDigest(const NodeTool& t)
{
    const GraphRisks r = risksOf(t);
    if (r.scripts.empty()) return {};
    return sha256Hex(r.pythonCode.data(), r.pythonCode.size());
}

void setScriptTrust(ScriptTrust t) { trust().hooks = std::move(t); }

bool scriptsAllowed(const NodeTool& t)
{
    const std::string d = scriptDigest(t);
    if (d.empty()) return true;
    if (trust().allowed.count(d)) return true;
    bool kept = false;
    try {
        kept = trust().hooks.known && trust().hooks.known(d);
    } catch (...) {
        kept = false;
    }
    if (kept) trust().allowed.insert(d);
    return kept;
}

void trustScripts(const NodeTool& t)
{
    const std::string d = scriptDigest(t);
    if (d.empty()) return;
    trust().allowed.insert(d);
    if (trust().hooks.remember) trust().hooks.remember(d);
}

bool allowScripts(const NodeTool& t, const std::string& when, std::string* why)
{
    if (scriptsAllowed(t)) return true;
    const std::vector<std::string> scripts = pythonScripts(t);
    bool yes = false;
    try {
        yes = trust().hooks.ask && trust().hooks.ask(t, scripts, when);
    } catch (...) {
        yes = false;
    }
    if (yes) {
        trustScripts(t);
        return true;
    }
    if (why)
        *why = tr("%1 has %2 Python script nodes; their code runs with your rights, and it was not allowed (it runs once you say yes "
                  "to it; a changed script is asked about again).",
                  t.command, int(scripts.size()));
    return false;
}

std::optional<NodeTool> importTool(const std::string& path, std::string* why, const std::function<bool(const std::string&)>& taken)
{
    std::error_code ec;
    if (!fs::is_regular_file(fs::u8path(path), ec)) {
        if (why) *why = "no file " + path;
        return std::nullopt;
    }
    assets::Asset a;
    if (!assets::readAsset(slurp(fs::u8path(path)), a, why)) return std::nullopt;
    const auto t = toolOfAsset(a, why);
    if (!t) return std::nullopt;
    // Card 75B: Python in it is asked about before anything is written. Nobody to ask: imported, asked before it runs.
    if (hasPython(*t) && !scriptsAllowed(*t) && trust().hooks.ask) {
        std::string no;
        if (!allowScripts(*t, "import", &no)) {
            if (why) *why = tr("not imported: %1 has Python script nodes and you did not allow them.", t->command);
            return std::nullopt;
        }
    }
    if (!saveTool(*t, why, taken)) return std::nullopt;
    return t;
}

// ---------------------------------------------------------------- running

std::optional<std::string> readValue(const ToolInput& in, const std::string& typedIn, std::string* why)
{
    auto fail = [&](const std::string& w) -> std::optional<std::string> {
        if (why) *why = w;
        return std::nullopt;
    };
    std::string typed = trim(typedIn);
    if (typed.size() >= 2 && typed.front() == '"' && typed.back() == '"') typed = typed.substr(1, typed.size() - 2);
    switch (in.kind) {
    case ToolInput::Kind::Geometry: return fail(in.name + " is objects to select");
    case ToolInput::Kind::Toggle: {
        const auto b = yesNo(typed);
        if (!b) return fail(tr("%1 is Yes or No (given \"%2\").", in.name, typed));
        return std::string(*b ? "Yes" : "No");
    }
    case ToolInput::Kind::Choice: {
        for (const std::string& c : in.choices)
            if (sameName(c, typed) || sameName(c, token(typed))) return c;
        std::string list;
        for (const std::string& c : in.choices) list += (list.empty() ? "" : ", ") + c;
        return fail(tr("%1 is one of %2 (given \"%3\").", in.name, list, typed));
    }
    case ToolInput::Kind::Text: return typed;
    case ToolInput::Kind::Colour: {
        const auto c = model::readColour(typed);
        if (!c) return fail(tr("%1 is a colour: #rrggbb or r,g,b (given \"%2\").", in.name, typed));
        return model::colourText(*c);
    }
    case ToolInput::Kind::Point: {
        std::vector<double> xyz;
        std::string part;
        std::istringstream ss(typed);
        while (std::getline(ss, part, ',')) {
            const auto v = readNumber(trim(part));
            if (!v || !std::isfinite(*v)) return fail(tr("%1 is a point x,y,z (given \"%2\").", in.name, typed));
            xyz.push_back(*v);
        }
        if (xyz.size() == 2) xyz.push_back(0);
        if (xyz.size() != 3) return fail(tr("%1 is a point x,y,z (given \"%2\").", in.name, typed));
        return numberText(xyz[0]) + "," + numberText(xyz[1]) + "," + numberText(xyz[2]);
    }
    case ToolInput::Kind::Number:
    case ToolInput::Kind::Integer: {
        const auto v = readNumber(typed);
        if (!v || !std::isfinite(*v)) return fail(tr("%1 is a number (given \"%2\").", in.name, typed));
        if (in.kind == ToolInput::Kind::Integer && std::abs(*v - std::round(*v)) > 1e-9) return fail(tr("%1 is a whole number.", in.name));
        if (*v < in.min - 1e-12 || *v > in.max + 1e-12) return fail(tr("%1 is from %2 to %3.", in.name, numberText(in.min), numberText(in.max)));
        return in.kind == ToolInput::Kind::Integer ? numberText(double(std::llround(*v))) : numberText(*v);
    }
    }
    return fail("?");
}

double outputKey(const nodes::Graph& g, nodes::NodeId node, size_t item)
{
    // The output's name (FNV-1a, 32 bits) when the node has one, else its id; times 65536 plus the item (exact in a double).
    const Node* n = g.node(node);
    const std::string name = n ? n->prop("name") : std::string();
    double base = double(node);
    if (!name.empty()) {
        std::uint32_t h = 2166136261u;
        for (unsigned char c : "name:" + name) h = (h ^ c) * 16777619u;
        base = double(h) + 4294967296.0;  // apart from the ids
    }
    return base * 65536.0 + double(std::min<size_t>(item, 65535));
}

RunResult compute(const NodeTool& t, const Document& model, const std::vector<std::vector<std::string>>& picks, const Values& values)
{
    RunResult r;
    r.graph = std::make_shared<Graph>();
    // Card 75B: Python not allowed yet is never computed here (the command asks first; a live update does not ask).
    if (!scriptsAllowed(t)) {
        r.why = tr("it has Python script nodes not allowed yet: run %1 to be asked (its code runs with your rights).", t.command);
        return r;
    }
    Graph& g = *r.graph;
    std::string err;
    if (!readGraph(t.graph, g, &err)) {
        r.why = "the tool's graph cannot be read: " + err;
        return r;
    }
    const auto geo = t.geometryInputs();
    for (size_t i = 0; i < geo.size(); ++i) {
        const Node* n = g.node(geo[i]->node);
        if (!n) continue;
        // The objects given, never a query by name or layer the graph had.
        for (const char* k : {kRefName, kRefLayer, kRefType}) g.setProp(n->id, k, "", false);
        g.setRefs(n->id, i < picks.size() ? picks[i] : std::vector<std::string>{});
    }
    for (const ToolInput* o : t.options()) {
        const auto it = values.find(o->name);
        const std::string v = it == values.end() ? o->def : it->second;
        if (o->exposed) {
            // Card TOOL-IF: an input of any node, set where it is (inside its subnets, which take the changed inside).
            bool set = false;
            const bool reached = changeInside(g, o->inside, 0, [&](Graph& at) {
                if (!at.node(o->node)) return;
                set = true;
                switch (o->kind) {
                case ToolInput::Kind::Number: at.setValue(o->node, o->port, {Value::number(readNumber(v).value_or(0))}); break;
                case ToolInput::Kind::Integer: at.setValue(o->node, o->port, {Value::integer(std::llround(readNumber(v).value_or(0)))}); break;
                case ToolInput::Kind::Toggle: at.setValue(o->node, o->port, {Value::boolean(v == "Yes")}); break;
                case ToolInput::Kind::Text: at.setValue(o->node, o->port, {Value::text(v)}); break;
                case ToolInput::Kind::Choice:
                    for (size_t k = 0; k < o->choices.size() && k < o->values.size(); ++k)
                        if (o->choices[k] == v) at.setValue(o->node, o->port, {Value::text(o->values[k])});
                    break;
                default: break;
                }
            });
            if (!reached || !set) r.notes.push_back(o->name + ": " + o->where() + " is not in the graph");
            continue;
        }
        const Node* n = g.node(o->node);
        if (!n) continue;
        switch (o->kind) {
        case ToolInput::Kind::Number:
            g.setValue(n->id, "Value", {Value::number(readNumber(v).value_or(0))});
            break;
        case ToolInput::Kind::Integer:
            if (n->kind == "integer") g.setValue(n->id, "Value", {Value::integer(std::llround(readNumber(v).value_or(0)))});
            else g.setValue(n->id, "Value", {Value::number(double(std::llround(readNumber(v).value_or(0))))});
            break;
        case ToolInput::Kind::Toggle: g.setValue(n->id, "Value", {Value::boolean(v == "Yes")}); break;
        case ToolInput::Kind::Choice: {
            size_t idx = 0;
            for (size_t k = 0; k < o->choices.size(); ++k)
                if (o->choices[k] == v) idx = k;
            if (idx >= o->values.size()) break;
            if (o->port.empty()) g.setProp(n->id, "valuelist.selected", o->values[idx]);
            else if (o->port.rfind("prop:", 0) == 0) g.setProp(n->id, o->port.substr(5), o->values[idx]);  // card 77J: Graph Mapper
            else g.setValue(n->id, o->port, {Value::text(o->values[idx])});
            break;
        }
        case ToolInput::Kind::Text: g.setValue(n->id, "Value", {Value::text(v)}); break;  // card 77J
        case ToolInput::Kind::Colour: g.setProp(n->id, "colour.value", v); break;
        case ToolInput::Kind::Point: {
            std::vector<double> xyz;
            std::string part;
            std::istringstream ss(v);
            while (std::getline(ss, part, ',')) xyz.push_back(readNumber(trim(part)).value_or(0));
            xyz.resize(3, 0);
            g.setValue(n->id, "X", {Value::number(xyz[0])});
            g.setValue(n->id, "Y", {Value::number(xyz[1])});
            g.setValue(n->id, "Z", {Value::number(xyz[2])});
            break;
        }
        case ToolInput::Kind::Geometry: break;
        }
    }
    EvalContext ec;
    ec.model = &model;
    Evaluator ev(g);
    ev.runAll(ec);
    if (ev.stopped()) {
        r.why = "stopped";
        return r;
    }
    for (const Node& n : g.nodes())
        if (const NodeState* s = g.state(n.id); s && !s->error.empty()) {
            const NodeKind* k = findKind(n.kind);
            r.notes.push_back((k ? k->name : n.kind) + ": " + s->error);
        }
    for (const Node& n : g.nodes())
        if (n.kind == "ctx.print")
            if (const NodeState* s = g.state(n.id); s && !s->outputs.empty())
                for (const Value& v : s->outputs[0]) r.notes.push_back(toText(v));
    // Card TOOL-IF: what the tool reports.
    for (const ToolOutput& o : t.outputs) {
        std::string text = "(nothing)";
        const NodeKind* k = g.kindOf(o.node);
        const NodeState* s = g.state(o.node);
        const int idx = !k ? -1 : o.port.empty() ? 0 : k->outputIndex(o.port);
        if (s && idx >= 0 && size_t(idx) < s->outputs.size()) text = readoutText(s->outputs[size_t(idx)]);
        r.readouts.emplace_back(o.name, text);
    }
    r.outputs = toolEnds(g, t.outputs);
    bool contents = false;
    for (NodeId id : r.outputs) {
        bool gives = false;  // a node giving a definition gives only that
        if (const NodeState* s = g.state(id))
            for (const Data& d : s->outputs)
                for (const Value& v : d) gives = gives || model::contentOf(v);
        contents = contents || gives;
        if (!gives) {
            size_t item = 0;
            for (const auto& geom : g.geometryOf(id)) {
                if (geom) {
                    r.geometry.push_back(geom);
                    r.keys.push_back(outputKey(g, id, item));
                }
                ++item;
            }
        }
    }
    r.ok = !r.geometry.empty() || contents;
    if (!r.ok) {
        r.why = "the graph gave nothing to add";
        for (const std::string& n : r.notes) r.why += "; " + n;
    }
    return r;
}

std::vector<ObjectId> addResults(Document& doc, const RunResult& r, int* definitions)
{
    std::vector<ObjectId> added;
    int defs = 0;
    if (r.graph)
        for (NodeId id : r.outputs)
            if (const NodeState* s = r.graph->state(id))
                for (const Data& d : s->outputs)
                    for (const Value& v : d)
                        if (const auto* c = model::contentOf(v)) defs += model::applyContent(doc, *c) ? 1 : 0;
    for (const auto& g : r.geometry)
        if (const ObjectId o = model::addWithAttrs(doc, *g)) added.push_back(o);
    if (definitions) *definitions = defs;
    return added;
}

// ---------------------------------------------------------------- live results (card TOOL-IF)

namespace {
const NodeTool* toolOfResult(const Object& o, const HistoryRecord** record = nullptr)
{
    const HistoryRecord* r = historyOf(o);
    if (record) *record = r;
    return r ? findTool(r->command) : nullptr;
}
}  // namespace

bool isLiveResult(const Object& o) { return toolOfResult(o) != nullptr; }

std::map<std::string, std::string> liveOptions(const Object& o)
{
    const HistoryRecord* r = nullptr;
    const NodeTool* t = toolOfResult(o, &r);
    if (!t) return {};
    std::map<std::string, std::string> out = valuesOfRecord(*t, *r);
    for (const ToolInput* in : t->options())
        if (!out.count(in->name)) out[in->name] = in->def;  // an option the tool got after this result was made
    return out;
}

std::vector<std::pair<std::string, std::string>> liveReadouts(const Document& doc, const Object& o)
{
    const HistoryRecord* r = nullptr;
    const NodeTool* t = toolOfResult(o, &r);
    if (!t || t->outputs.empty()) return {};
    std::vector<const ON_Geometry*> parents;
    for (const ON_UUID& u : r->parents) {
        const Object* p = doc.findUuid(u);
        parents.push_back(p ? p->geometry.get() : nullptr);
    }
    const std::string signature = liveSignature(*t, *r, parents, &doc);
    {
        const std::lock_guard<std::mutex> lock(liveMutex());
        const auto it = liveKept().find(uuidText(r->run));
        if (it != liveKept().end() && it->second.signature == signature) return it->second.readouts;
    }
    return computeRecord(*t, *r, parents, &doc).readouts;
}

int setLiveOption(Document& doc, ObjectId id, const std::string& key, const std::string& typed, std::string* why)
{
    auto fail = [&](std::string w) {
        while (!w.empty() && w.back() == '.') w.pop_back();
        if (why) *why = std::move(w);
        return 0;
    };
    const Object* o = doc.find(id);
    if (!o) return fail("no object with id " + std::to_string(id));
    const HistoryRecord* r = nullptr;
    const NodeTool* t = toolOfResult(*o, &r);
    if (!t) return fail("object " + std::to_string(id) + " is not a live result of a node tool");
    const ToolInput* opt = t->option(key);
    if (!opt) {
        std::string names;
        for (const ToolInput* in : t->options()) names += (names.empty() ? "" : ", ") + in->name;
        return fail(t->command + " has no option '" + key + "' (it has: " + (names.empty() ? std::string("none") : names) + ")");
    }
    std::string w;
    auto v = readValue(*opt, typed, &w);
    // A choice by its place in the list (0, 1 ...), as the record keeps it and set_history_value took it before this card.
    if (!v && opt->kind == ToolInput::Kind::Choice)
        if (const auto place = readNumber(trim(typed)); place && *place >= 0 && *place < double(opt->choices.size()) && *place == std::floor(*place))
            v = opt->choices[size_t(*place)];
    if (!v) return fail(w);
    const ToolInput in = *opt;  // the tools' list may change while results are made again
    const std::string value = *v;
    std::string reason;
    const int n = editHistory(doc, id, [&](HistoryRecord& rec, std::string&) {
        if (in.kind == ToolInput::Kind::Text) {
            const std::string prefix = "_t:" + in.name + "=";
            for (auto it = rec.values.begin(); it != rec.values.end();)
                it = it->first.rfind(prefix, 0) == 0 ? rec.values.erase(it) : std::next(it);
            rec.values[prefix + value] = 1;
        } else if (in.kind == ToolInput::Kind::Colour || in.kind == ToolInput::Kind::Point)
            rec.points[in.name] = historyPoint(in, value);
        else
            rec.values[in.name] = historyNumber(in, value);
        return true;
    }, &reason);
    if (n == 0) return fail(reason.empty() ? std::string("nothing could be made with that value") : reason);
    if (why) *why = reason;  // a result that could not be made, while others were
    return n;
}

// ---------------------------------------------------------------- for AI clients and the help

void forgetLastValues() { forgetValues(); }  // card 77K's name for the same store (card 77J)

std::string exampleLine(const NodeTool& t)
{
    std::string s = t.command;
    for (const ToolInput* o : t.options()) s += " " + o->name + "=" + o->def;
    return s;
}

CommandSchema schemaOf(const NodeTool& t)
{
    CommandSchema s;
    s.name = t.command;
    s.id = "nodetool." + lower(t.command);
    s.runs = "command";
    const auto geo = t.geometryInputs();
    s.selection = geo.empty() ? "none" : "selection or asks";
    s.permission = "modeling";
    std::vector<std::string> names;
    for (const ToolInput* o : t.options()) names.push_back(o->name);
    names.push_back(kLiveOption);
    for (const ToolInput* g : geo) {
        SchemaStep st;
        st.prompt = "Select objects for " + g->label;
        st.wants = {"objects", "Enter"};
        st.options = names;
        st.given = "the selection, then Enter";
        s.steps.push_back(st);
    }
    if (geo.empty()) {
        SchemaStep st;
        st.prompt = t.command + ": press Enter to run";
        st.wants = {"Enter"};
        st.options = names;
        st.given = "Enter";
        s.steps.push_back(st);
    }
    for (const ToolInput* o : t.options()) {
        SchemaOption op;
        op.name = o->name;
        op.def = o->def;
        op.remembered = "yes (the last run's value, this session)";  // card 77J
        if (o->kind == ToolInput::Kind::Toggle) op.kind = "toggle", op.values = {"Yes", "No"};
        else if (o->kind == ToolInput::Kind::Choice) op.kind = "choice", op.values = o->choices;
        else if (o->kind == ToolInput::Kind::Text) op.kind = "text";
        else if (o->kind == ToolInput::Kind::Colour) op.kind = "colour", op.values = {"#rrggbb", "r,g,b"};
        else if (o->kind == ToolInput::Kind::Point) op.kind = "point", op.values = {"x,y,z"};
        else op.kind = "number";
        if (o->kind == ToolInput::Kind::Number || o->kind == ToolInput::Kind::Integer) op.range = rangeText(*o);  // card TOOL-IF
        op.help = o->help;
        s.options.push_back(op);
    }
    SchemaOption live;
    live.name = kLiveOption;
    live.kind = "toggle";
    live.values = {"Yes", "No"};
    live.def = t.live ? "Yes" : "No";
    live.remembered = "this run";
    s.options.push_back(live);
    s.walkedFrom = "node tool (card 71F): from the tool's inputs";
    s.walkedToEnd = true;
    s.makes = "what the node graph gives (its baked or previewed ends), added to the model as one undo step";
    if (!t.outputs.empty()) {  // card TOOL-IF
        std::string names;
        for (const ToolOutput& u : t.outputs) names += (names.empty() ? "" : ", ") + u.name + (u.help.empty() ? "" : " (" + u.help + ")");
        s.makes += "; its answer reports " + names;
    }
    s.note = "A node graph saved as a tool (" + t.name + "). Live=Yes keeps the results live: they are computed again when an input object changes.";
    return s;
}

CommandGuide guideOf(const NodeTool& t)
{
    CommandGuide g;
    g.name = t.command;
    g.what = t.description.empty() ? "A node graph saved as a tool (" + t.name + (t.nameZh.empty() ? "" : " / " + t.nameZh) + ")." : t.description;
    const auto geo = t.geometryInputs();
    g.selectFirst = !geo.empty();
    for (const ToolInput* in : geo) g.inputs.push_back("objects for " + in->label + " (selected first, or selected at its prompt, then Enter)");
    for (const ToolInput* o : t.options()) {
        CommandGuideOption op;
        op.name = o->name;
        op.def = o->def;
        if (o->kind == ToolInput::Kind::Toggle) op.values = {"Yes", "No"};
        else if (o->kind == ToolInput::Kind::Choice) op.values = o->choices;
        else if (o->kind == ToolInput::Kind::Text) op.values = {"text (in quotes when it has spaces)"};
        else if (o->kind == ToolInput::Kind::Colour) op.values = {"colour #rrggbb or r,g,b"};
        else if (o->kind == ToolInput::Kind::Point) op.values = {"point x,y,z"};
        else if (const std::string range = rangeText(*o); !range.empty())
            op.values = {std::string(o->kind == ToolInput::Kind::Integer ? "whole number, " : "number, ") + range};
        else op.values = {o->kind == ToolInput::Kind::Integer ? "whole number" : "number"};
        g.options.push_back(op);
    }
    // Card TOOL-IF: what each option does, and what the tool reports.
    std::string helps, reports;
    for (const ToolInput* o : t.options())
        if (!o->help.empty()) helps += (helps.empty() ? "" : "; ") + o->name + ": " + o->help;
    for (const ToolOutput& u : t.outputs) reports += (reports.empty() ? "" : ", ") + u.name + (u.help.empty() ? "" : " (" + u.help + ")");
    g.options.push_back({kLiveOption, {"Yes", "No"}, t.live ? "Yes" : "No"});
    g.example = exampleLine(t);
    g.makes = "what its node graph gives, added as one undo step";
    g.notes = "A node tool (card 71F): its options start from the last run's values (this session; the defaults the first time); type them with the name (" + exampleLine(t) +
              "). Live=Yes keeps the results live (construction history): they follow when an input object changes. adjust_last "
              "changes the options of the run just done.";
    if (!helps.empty()) g.notes += " Options: " + helps + ".";
    if (!reports.empty()) {
        g.makes += "; the answer reports " + reports;
        g.notes += " After each run its answer says " + reports + " (as Name = value). A live result keeps them current: get_object shows them under "
                   "made_by.history.tool.reports, and set_history_value (key: an option's name, value: as typed, \"Large\", \"Yes\", 12) answers "
                   "with the new ones.";
    }
    return g;
}

std::string describe(const NodeTool& t)
{
    std::string s = t.command + ": " + t.name + (t.nameZh.empty() ? "" : " / " + t.nameZh) + "\n";
    for (const ToolInput& i : t.inputs) {
        s += "  " + std::string(kindWord(i.kind)) + " " + i.name;
        if (i.isOption()) s += " = " + i.def;
        if (!i.choices.empty()) {
            s += " (";
            for (size_t k = 0; k < i.choices.size(); ++k) s += (k ? "|" : "") + i.choices[k];
            s += ")";
        }
        if (const std::string range = rangeText(i); !range.empty()) s += " [" + range + "]";
        s += "  (" + i.where() + ", \"" + i.label + "\")";
        if (!i.help.empty()) s += "  " + i.help;
        s += "\n";
    }
    for (const ToolOutput& u : t.outputs)  // card TOOL-IF
        s += "  reports " + u.name + "  (node " + std::to_string(u.node) + " " + u.port + ")" + (u.help.empty() ? "" : "  " + u.help) + "\n";
    return s;
}

}  // namespace dn::nodetools
