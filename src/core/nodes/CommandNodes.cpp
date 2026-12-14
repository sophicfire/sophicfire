// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Command nodes: the catalog, the recipes and the adapter that runs a command in a scratch document
// (docs/commands/nodes.md, section 4 items 1-4).
#include "core/nodes/CommandNodes.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Tr.h"
#include "core/nodes/Json.h"

namespace dn::nodes {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::vector<std::string> lines(const std::string& text)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : text) {
        if (c == '\n') {
            out.push_back(cur);
            cur.clear();
        } else if (c != '\r') cur += c;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

Port port(const char* name, Type t, Data d = {})
{
    Port p;
    p.name = name;
    p.type = t;
    p.defaults = std::move(d);
    return p;
}
Port geometryList(const char* name)
{
    Port p = port(name, Type::Geometry);
    p.wholeList = true;
    return p;
}
Data pt(double x, double y, double z) { return {Value::point(ON_3dPoint(x, y, z))}; }
Data num(double v) { return {Value::number(v)}; }
Data yesNo(bool b) { return {Value::boolean(b)}; }

}  // namespace

// ---------------------------------------------------------------- registry and catalog

std::vector<RegistryEntry> readRegistry(const std::string& text)
{
    std::vector<RegistryEntry> out;
    const auto v = json::parse(text);
    const json::Value* list = v ? v->get("commands") : nullptr;
    if (!list || !list->isArray()) return out;
    for (const json::Value& c : list->items) out.push_back({c.str("id"), c.str("name"), c.str("status")});
    return out;
}

std::vector<CatalogEntry> commandCatalog(const std::vector<RegistryEntry>& registry)
{
    // Whole registry categories that only work on the window or on the user's document as such.
    static const std::map<std::string, const char*> categories = {
        {"view", "Changes a view, not geometry."},
        {"window", "Opens or arranges windows and panels."},
        {"display", "Changes how the viewports draw, not geometry."},
        {"select", "Only changes the selection."},
        {"cplane", "Changes a viewport's construction plane."},
        {"help", "Shows help."},
        {"file", "Works on files and the document as a whole."},
        {"tools", "Program settings, files and windows."},
        {"render", "Changes a view, not geometry."},
        {"sketch", "Sketch tools work on the sketch model with the mouse (inference, push and pull)."},
        {"sculpt", "Brushes and masks are used with the mouse in a viewport."},
    };
    // Editing commands that make or change geometry (the rest of edit.* work on the document: selection, layers,
    // blocks, visibility, draw order, undo, the clipboard).
    static const std::set<std::string> editKept = {"ChangeDegree", "EndBulge",  "Explode", "InsertKink", "InsertKnot", "Join",
                                                    "JoinCopy",     "MakePeriodic", "Rebuild", "Split",     "Trim"};
    // Single commands left out, by reason.
    static const std::map<std::string, const char*> named = {
        {"TerrainSculpt", "Brushes are used with the mouse in a viewport."},
        {"TerrainPaint", "Brushes are used with the mouse in a viewport."},
        {"VoxelEdit", "Blocks are placed with the mouse in a viewport."},
        {"BalloonLab", "Works live with the mouse in a viewport."},
        {"FoldedShell", "Works live in its own panel."},
        {"EqualDistance", "Use the Equal Distance node (gen.equal_distance)."},
        {"Membrane", "Use the Membrane node (gen.membrane)."},
        {"FlatPanels", "Use the Flat Panels node (gen.flat_panels)."},
        {"DiffGrowth", "Grows live, paused and resumed by hand."},
        {"Sketch", "Drawn freehand with the mouse."},
        {"SketchOnSurface", "Drawn freehand with the mouse."},
        {"SketchOnPolygonMesh", "Drawn freehand with the mouse."},
        {"History", "Changes how the document records history."},
        {"HistoryPurge", "Changes how the document records history."},
        {"HistoryUpdate", "Changes how the document records history."},
        {"Make2D", "Draws what a viewport sees: it needs the window's view."},
        {"VoxelFromImage", "Reads a picture through the window."},
        {"TerrainFromHeightmap", "Reads a picture through the window."},
        {"Heightfield", "Reads a picture through the window."},
        {"Picture", "Reads a picture through the window."},
        {"CurvatureAnalysis", "Shows analysis colours in the viewports only."},
        {"CurvatureGraph", "Shows analysis in the viewports only."},
        {"CurvatureGraphOff", "Shows analysis in the viewports only."},
        {"DraftAngleAnalysis", "Shows analysis colours in the viewports only."},
        {"DraftAngleAnalysisOff", "Shows analysis colours in the viewports only."},
        {"EMap", "Shows analysis colours in the viewports only."},
        {"EMapOff", "Shows analysis colours in the viewports only."},
        {"Zebra", "Shows analysis colours in the viewports only."},
        {"ZebraOff", "Shows analysis colours in the viewports only."},
        {"ThicknessAnalysis", "Shows analysis colours in the viewports only."},
        {"ThicknessAnalysisOff", "Shows analysis colours in the viewports only."},
        {"ClearAnalysisMeshes", "Shows analysis colours in the viewports only."},
        {"ShowEdges", "Shows marks in the viewports only."},
        {"ShowEnds", "Shows marks in the viewports only."},
        {"EdgeContinuity", "Shows marks in the viewports only."},
        {"Dir", "Shows marks in the viewports only."},
        {"CheckNewObjects", "A switch of the program."},
        {"SelBadObjects", "Only changes the selection."},
        {"SelMirroredBlocks", "Only changes the selection."},
        {"InvertandHide", "Changes what the document shows."},
        {"Audit3dmFile", "Works on files and the document as a whole."},
        {"NodeEditor", "The node editor itself."},
        {"NodePlayer", "The node editor itself."},
    };
    std::vector<CatalogEntry> out;
    for (const RegistryEntry& r : registry) {
        CatalogEntry e{r.id, r.name, false, {}};
        const std::string cat = r.id.substr(0, r.id.find('.'));
        if (r.status != "done") e.reason = r.status == "skip" ? "Not part of Sophicfire (skipped in the registry)." : "Not built yet.";
        else if (const auto it = named.find(r.name); it != named.end()) e.reason = it->second;
        else if (const auto c = categories.find(cat); c != categories.end()) e.reason = c->second;
        else if (cat == "edit" && !editKept.count(r.name))
            e.reason = "Works on the document itself (selection, layers, blocks, visibility, undo, clipboard).";
        else if (!createCommand(r.name)) e.reason = "Runs in the window, not in the core.";
        else e.included = true;
        out.push_back(std::move(e));
    }
    return out;
}

// ---------------------------------------------------------------- recipes

const std::vector<CommandRecipe>& commandRecipes()
{
    static const std::vector<CommandRecipe> r = [] {
        std::vector<CommandRecipe> v;
        v.push_back({"Point", {port("Point", Type::Point, pt(0, 0, 0))}, {}, {"{Point}"}});
        v.push_back({"Line", {port("Start", Type::Point, pt(0, 0, 0)), port("End", Type::Point, pt(10, 0, 0))}, {}, {"{Start}", "{End}"}});
        v.push_back({"Circle", {port("Center", Type::Point, pt(0, 0, 0)), port("Radius", Type::Number, num(5))}, {}, {"{Center}", "{Radius}"}});
        v.push_back({"Rectangle",
                     {port("Corner", Type::Point, pt(0, 0, 0)), port("Other Corner", Type::Point, pt(10, 5, 0))},
                     {},
                     {"{Corner}", "{Other Corner}"}});
        v.push_back({"Sphere", {port("Center", Type::Point, pt(0, 0, 0)), port("Radius", Type::Number, num(5))}, {}, {"{Center}", "{Radius}"}});
        v.push_back({"Box",
                     {port("Corner", Type::Point, pt(0, 0, 0)), port("Other Corner", Type::Point, pt(10, 10, 0)),
                      port("Height", Type::Number, num(10))},
                     {},
                     {"{Corner}", "{Other Corner}", "{Height}"}});
        v.push_back({"Cylinder",
                     {port("Center", Type::Point, pt(0, 0, 0)), port("Radius", Type::Number, num(5)), port("Height", Type::Number, num(10))},
                     {},
                     {"{Center}", "{Radius}", "{Height}"}});
        v.push_back({"ExtrudeCrv",
                     {geometryList("Curve"), port("Distance", Type::Number, num(10)), port("Solid", Type::Boolean, yesNo(false)),
                      port("Both Sides", Type::Boolean, yesNo(false))},
                     {"Curve"},
                     {"Solid={Solid}", "BothSides={Both Sides}", "{Distance}"}});
        v.push_back({"Move", {geometryList("Geometry"), port("Motion", Type::Vector, {Value::vector(ON_3dVector(10, 0, 0))})},
                     {"Geometry"},
                     {"0,0,0", "{Motion}"}});
        v.push_back({"Rotate", {geometryList("Geometry"), port("Center", Type::Point, pt(0, 0, 0)), port("Angle", Type::Number, num(90))},
                     {"Geometry"},
                     {"{Center}", "{Angle}"}});
        v.push_back({"Scale", {geometryList("Geometry"), port("Origin", Type::Point, pt(0, 0, 0)), port("Factor", Type::Number, num(2))},
                     {"Geometry"},
                     {"{Origin}", "{Factor}"}});
        v.push_back({"Offset",
                     {geometryList("Curve"), port("Distance", Type::Number, num(1)), port("Side Point", Type::Point, pt(0, 1000, 0))},
                     {"Curve"},
                     {"{Distance}", "{Side Point}"}});
        v.push_back({"Loft", {geometryList("Curves")}, {"Curves"}, {}});
        v.push_back({"Pipe", {geometryList("Curve"), port("Radius", Type::Number, num(1))}, {"Curve"}, {"{Radius}", "", ""}});
        return v;
    }();
    return r;
}

const CommandRecipe* recipeFor(const std::string& command)
{
    for (const CommandRecipe& r : commandRecipes())
        if (lower(r.command) == lower(command)) return &r;
    return nullptr;
}

// ---------------------------------------------------------------- running a command

namespace {

bool needsMouse(const Prompt& p)
{
    return p.brushDrag || p.stroke != 0 || p.sculpt || p.balloonLab || p.foldedShell || p.sketchInfer;
}

const OptionState* findOption(const Prompt& p, const std::string& name)
{
    const std::string n = lower(name);
    for (const OptionState& o : p.options)
        if (lower(o.name) == n) return &o;
    return nullptr;
}

bool sameValue(const std::string& a, const std::string& b)
{
    if (lower(trim(a)) == lower(trim(b))) return true;
    const auto x = readNumber(a), y = readNumber(b);
    return x && y && std::abs(*x - *y) <= 1e-9 * std::max(1.0, std::abs(*y));
}

struct Runner {
    Document scratch;
    CommandRunner run{scratch};
    std::vector<std::string> said;
    bool cancelled = false;
    std::map<std::string, std::vector<ObjectId>> ids;  // geometry ports' objects in the scratch document
    std::string error;
    std::vector<std::string> warnings;

    bool mouse()
    {
        if (!run.active() || !needsMouse(run.prompt())) return false;
        error = tr("This command needs the mouse in a viewport (%1).", run.promptLine());
        run.input(Input::escape());
        return true;
    }
    // Sets option `name` to `want`.
    void setOption(const std::string& name, const std::string& want)
    {
        for (int tries = 0; tries < 8 && run.active(); ++tries) {
            const OptionState* o = findOption(run.prompt(), name);
            if (!o) {
                if (tries == 0) warnings.push_back(tr("The option %1 is not offered at this step (%2).", name, run.promptLine()));
                return;
            }
            if (sameValue(o->value, want)) return;
            const std::string before = run.prompt().text;
            run.typed(name);
            if (!run.active()) return;
            const OptionState* now = findOption(run.prompt(), name);
            if (now && sameValue(now->value, want)) return;
            if (run.prompt().text != before || !now) run.typed(want);  // it asks for the value
        }
        if (const OptionState* o = run.active() ? findOption(run.prompt(), name) : nullptr; o && !sameValue(o->value, want))
            warnings.push_back(tr("The option %1 could not be set to %2 (it is %3).", name, want, o->value));
    }
    // A geometry port's objects given where the prompt asks.
    bool giveObjects(const std::vector<ObjectId>& objs, const std::string& portName)
    {
        const Prompt& p = run.prompt();
        if (objs.empty()) {
            error = tr("%1 is empty.", portName);
            return false;
        }
        if (p.pickCurve) {
            for (ObjectId id : objs) {
                if (!run.active()) break;
                const Object* o = scratch.find(id);
                const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
                if (!c) {
                    error = tr("%1 must be curves here.", portName);
                    return false;
                }
                run.input(Input::pickedCurve(id, c->PointAtStart()));
            }
            return true;
        }
        if (p.selectObjects) {
            scratch.setSelection(objs);
            run.input(Input::enter());
            return true;
        }
        error = tr("The command asks for something a node cannot give here (%1).", run.promptLine());
        return false;
    }
};

std::string substitute(const std::string& line, const std::vector<Port>& specs, const std::vector<Data>& ports)
{
    std::string out;
    size_t i = 0;
    while (i < line.size()) {
        const size_t open = line.find('{', i);
        if (open == std::string::npos) break;
        const size_t close = line.find('}', open);
        if (close == std::string::npos) break;
        out += line.substr(i, open - i);
        const std::string name = line.substr(open + 1, close - open - 1);
        std::string text;
        for (size_t k = 0; k < specs.size(); ++k)
            if (specs[k].name == name && k < ports.size() && !ports[k].empty()) text = toText(ports[k][0]);
        out += text;
        i = close + 1;
    }
    return out + line.substr(i);
}

}  // namespace

CommandRunResult runCommand(const std::string& command, const std::vector<Port>& specs, const std::vector<Data>& ports,
                            const std::vector<std::string>& preselect, const std::vector<std::string>& steps, EvalContext& ctx)
{
    CommandRunResult res;
    Runner r;
    if (ctx.model) {
        r.scratch.setUnits(ctx.model->units());
        r.scratch.setAbsoluteTolerance(ctx.model->absoluteTolerance());
    }
    r.run.onMessage([&](const std::string& s) { r.said.push_back(s); });
    r.run.onCancelled([&](const std::string&) { r.cancelled = true; });
    r.run.setProgress([&](const std::string& what, double f) { return ctx.progress ? ctx.progress(what, f) : true; });

    // Geometry ports' objects go into the scratch document.
    for (size_t k = 0; k < specs.size() && k < ports.size(); ++k) {
        if (specs[k].type != Type::Geometry) continue;
        for (const Value& v : ports[k]) {
            const auto* g = v.asGeometry();
            if (!g || !*g) continue;
            const ObjectId id = r.scratch.add(**g);
            if (id) r.ids[specs[k].name].push_back(id);
            else res.warnings.push_back(tr("%1: an object is not valid and was left out.", specs[k].name));
        }
    }
    std::map<ObjectId, const ON_Geometry*> before;
    for (const Object& o : r.scratch.objects()) before[o.id] = o.geometry.get();
    std::vector<ObjectId> pre;
    for (const std::string& p : preselect) {
        const auto it = r.ids.find(p);
        if (it == r.ids.end() || it->second.empty()) {
            res.error = tr("%1 is empty: give it some objects.", p);
            return res;
        }
        pre.insert(pre.end(), it->second.begin(), it->second.end());
    }
    r.scratch.setSelection(pre);
    r.scratch.clearUndo();

    if (!r.run.start(command)) {
        res.error = tr("%1 is not a command of this Sophicfire.", command);
        return res;
    }
    for (const std::string& raw : steps) {
        if (!r.run.active() || r.mouse()) break;
        const std::string line = trim(raw);
        if (line.size() > 2 && line.front() == '{' && line.back() == '}' && line.find('{', 1) == std::string::npos) {
            const std::string name = line.substr(1, line.size() - 2);
            size_t k = 0;
            while (k < specs.size() && specs[k].name != name) ++k;
            if (k < specs.size() && specs[k].type == Type::Geometry) {
                if (!r.giveObjects(r.ids[name], name)) break;
                continue;
            }
        }
        if (const size_t eq = line.find('='); eq != std::string::npos && eq > 0 && line.find('{') != 0) {
            const std::string name = trim(line.substr(0, eq));
            const bool word = std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; });
            if (word) {
                r.setOption(name, trim(substitute(line.substr(eq + 1), specs, ports)));
                continue;
            }
        }
        r.run.typed(substitute(line, specs, ports));
    }
    for (int i = 0; i < 3 && r.run.active() && r.error.empty(); ++i) {
        if (r.mouse()) break;
        r.run.input(Input::enter());
    }
    std::string stillAsks;
    if (r.run.active()) {
        if (r.error.empty()) stillAsks = r.run.promptLine();
        r.run.input(Input::escape());
    }
    // What it said, without the "Command: X" line and the cancel line.
    for (const std::string& s : r.said)
        if (s.rfind("Command: ", 0) != 0 && s != tr("%1: cancelled", r.run.runningName().empty() ? command : r.run.runningName()))
            res.messages.push_back(s);
    if (!stillAsks.empty()) {
        // The reason it would not finish is in what it said (MultiPipe: "The pipes cannot be joined at x,y,z: the curves
        // there meet at too small an angle ..."); the prompt alone does not say it. Each thing said once, in order.
        std::vector<std::string> told;
        for (const std::string& m : res.messages)
            if (!trim(m).empty() && std::find(told.begin(), told.end(), m) == told.end()) told.push_back(m);
        if (told.size() > 3) told.erase(told.begin(), told.end() - 3);
        std::string why;
        for (const std::string& m : told) why += (why.empty() ? "" : " ") + m;
        r.error = why.empty() ? tr("The command still asks: %1", stillAsks) : tr("%1 (The command still asks: %2)", why, stillAsks);
    }
    res.warnings.insert(res.warnings.end(), r.warnings.begin(), r.warnings.end());
    if (!r.error.empty() || r.cancelled) {
        res.error = !r.error.empty() ? r.error : res.messages.empty() ? tr("The command was cancelled.") : res.messages.back();
        return res;
    }
    for (const Object& o : r.scratch.objects()) {
        const auto it = before.find(o.id);
        if (it != before.end() && it->second == o.geometry.get()) continue;
        res.made.push_back(o.geometry);
    }
    res.ok = true;
    return res;
}

// ---------------------------------------------------------------- node kinds

NodeKind commandKind(const RegistryEntry& entry)
{
    NodeKind k;
    k.key = "cmd:" + entry.id;
    k.name = entry.name;
    k.category = "Command";
    k.group = entry.id.substr(0, entry.id.find('.'));
    k.command = entry.name;
    Port result;
    result.name = "Result";
    result.type = Type::Geometry;
    Port message;
    message.name = "Message";
    message.type = Type::Text;
    message.keptOnError = true;  // what the command said is given even when it fails: the reason is in it
    k.outputs = {result, message};
    std::vector<std::string> preselect, steps;
    bool generic = false;
    if (const CommandRecipe* r = recipeFor(entry.name)) {
        k.inputs = r->inputs;
        preselect = r->preselect;
        steps = r->steps;
    } else {
        generic = true;
        Port g = port("Geometry", Type::Geometry);
        g.wholeList = true;
        Port options = port("Options", Type::Text, {Value::text("")});
        options.multiline = true;
        options.optional = true;  // card N-G3: set to nothing, it is left out (it said "Options is empty: nothing to do")
        Port st = port("Steps", Type::Text, {Value::text("")});
        st.multiline = true;
        st.optional = true;
        k.inputs = {g, options, st};
        for (const char* n : {"A", "B", "C", "D"}) {
            Port p = port(n, Type::Any);
            p.optional = true;
            k.inputs.push_back(p);
        }
    }
    const std::string name = entry.name;
    k.run = [name, key = k.key, preselect, steps, generic, inputs = k.inputs](RunArgs& a, std::string& error) {
        std::vector<std::string> st = steps, pre = preselect;
        if (generic) {
            const std::string* opts = a.in[1].empty() ? nullptr : a.in[1][0].asText();
            const std::string* typed = a.in[2].empty() ? nullptr : a.in[2][0].asText();
            st.clear();
            if (opts)
                for (const std::string& l : lines(*opts))
                    if (!trim(l).empty()) st.push_back(l);
            if (typed)
                for (const std::string& l : lines(*typed)) st.push_back(l);
            if (!a.in[0].empty()) pre = {"Geometry"};
        }
        const CommandRunResult r = runCommand(name, inputs, a.in, pre, st, a.ctx);
        for (const std::string& w : r.warnings) a.warnings.push_back(w);
        // Card N-G3 (docs/commands/node_editor_gh.md): Options and Steps take one entry a line; several on one line,
        // separated by spaces ("XFaces=8 AroundFaces=32", "0,0,0 10"), are read as one and fail. Say so when it went wrong.
        std::string hint;
        if (generic) {
            bool crowded = false;
            for (const size_t port : {size_t(1), size_t(2)}) {
                const std::string* t = a.in[port].empty() ? nullptr : a.in[port][0].asText();
                if (t)
                    for (const std::string& l : lines(*t)) {
                        const std::string x = trim(l);
                        crowded = crowded || (x.find(' ') != std::string::npos && (port == 2 || x.find('=') != x.rfind('=')));
                    }
            }
            if (crowded)
                hint = tr("Options and Steps take one entry a line: a line here holds several, separated by spaces. Put each option "
                          "(Name=Value) and each input on a line of its own (describe_node %1 shows an example).",
                          key);
        }
        std::string msg;
        for (const std::string& m : r.messages) msg += (msg.empty() ? "" : "\n") + m;
        if (!r.ok) {
            a.out[1].push_back(Value::text(msg));
            error = hint.empty() ? r.error : r.error + " " + hint;
            return false;
        }
        if (!hint.empty() && !r.warnings.empty()) a.warnings.push_back(hint);
        for (const auto& g : r.made) a.out[0].push_back(Value::geometry(g));
        a.out[1].push_back(Value::text(msg));
        return true;
    };
    return k;
}

int registerCommandNodes(const std::vector<RegistryEntry>& registry)
{
    int n = 0;
    for (const CatalogEntry& e : commandCatalog(registry))
        if (e.included) {
            registerKind(commandKind({e.id, e.name, "done"}));
            ++n;
        }
    return n;
}


namespace {
std::string trimmed(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
std::string lowered(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::vector<std::string> linesOf(const std::string& text)
{
    std::vector<std::string> out;
    size_t at = 0;
    while (at <= text.size()) {
        const size_t nl = text.find('\n', at);
        out.push_back(text.substr(at, nl == std::string::npos ? std::string::npos : nl - at));
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
    return out;
}
// "Name=Value" on a line of its own: the name (no spaces) and the value.
bool optionLine(const std::string& line, std::string& name, std::string& value)
{
    const std::string t = trimmed(line);
    const size_t eq = t.find('=');
    if (eq == std::string::npos || eq == 0) return false;
    name = trimmed(t.substr(0, eq));
    if (name.find_first_of(" \t") != std::string::npos) return false;
    value = trimmed(t.substr(eq + 1));
    return true;
}
}  // namespace

std::vector<std::pair<std::string, std::string>> optionLines(const std::string& text)
{
    std::vector<std::pair<std::string, std::string>> out;
    std::string n, v;
    for (const std::string& line : linesOf(text))
        if (optionLine(line, n, v)) out.emplace_back(n, v);
    return out;
}

std::string withOptionLine(const std::string& text, const std::string& name, const std::string& value)
{
    std::vector<std::string> kept;
    bool done = false;
    std::string n, v;
    for (const std::string& line : linesOf(text)) {
        if (optionLine(line, n, v) && lowered(n) == lowered(name)) {
            if (!done && !value.empty()) kept.push_back(name + "=" + value);
            done = true;
            continue;
        }
        kept.push_back(line);
    }
    while (!kept.empty() && trimmed(kept.back()).empty()) kept.pop_back();
    if (!done && !value.empty()) kept.push_back(name + "=" + value);
    std::string out;
    for (size_t i = 0; i < kept.size(); ++i) out += (i ? "\n" : "") + kept[i];
    return out;
}

}  // namespace dn::nodes
