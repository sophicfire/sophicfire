// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Cards 35L-0 / 35L-A (docs/commands/ai_modeling_logic.md): plan with modeling levels.
#include "core/PlanLevels.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s)
{
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

std::string numText(double d)
{
    if (std::fabs(d - std::round(d)) < 1e-9 && std::fabs(d) < 1e15) return std::to_string(static_cast<long long>(std::llround(d)));
    std::ostringstream s;
    s.precision(6);
    s << d;
    return s.str();
}

// A value as one short text (a parameter's value, an input).
std::string shortText(const json::Value& v)
{
    if (v.isString()) return v.s;
    if (v.isNumber()) return numText(v.n);
    if (v.isBool()) return v.b ? "true" : "false";
    return json::write(v);
}

std::vector<std::string> textList(const json::Value* v)
{
    std::vector<std::string> out;
    if (!v) return out;
    if (v->isArray()) {
        for (const auto& i : v->items) out.push_back(shortText(i));
    } else if (!v->isNull()) {
        out.push_back(shortText(*v));
    }
    return out;
}

// "★height", "height ★", "*height": often changed.
bool starred(std::string& name)
{
    bool star = false;
    static const std::string full = "\xE2\x98\x85";  // ★
    for (;;) {
        name = trim(name);
        if (name.rfind(full, 0) == 0) name.erase(0, full.size()), star = true;
        else if (name.size() >= full.size() && name.compare(name.size() - full.size(), full.size(), full) == 0) name.erase(name.size() - full.size()), star = true;
        else if (!name.empty() && name.front() == '*') name.erase(0, 1), star = true;
        else break;
    }
    return star;
}

bool readParams(const json::Value* v, std::vector<PlanParam>& out, std::string* why)
{
    if (!v || v->isNull()) return true;
    if (v->isObject()) {
        for (const auto& [k, val] : v->fields) {
            PlanParam p;
            p.name = k;
            p.often = starred(p.name);
            p.value = shortText(val);
            out.push_back(std::move(p));
        }
        return true;
    }
    if (!v->isArray()) {
        if (why) *why = "params is an object ({\"\xE2\x98\x85height\": 90, \"wall\": 3}) or a list";
        return false;
    }
    for (const auto& i : v->items) {
        PlanParam p;
        if (i.isObject()) {
            p.name = i.str("name");
            p.often = starred(p.name) || i.flag("often");
            if (const auto* val = i.get("value")) p.value = shortText(*val);
        } else if (i.isString()) {
            std::string s = i.s;
            const auto eq = s.find('=');
            p.name = eq == std::string::npos ? s : s.substr(0, eq);
            p.value = eq == std::string::npos ? std::string() : trim(s.substr(eq + 1));
            p.often = starred(p.name);
        } else {
            if (why) *why = "a parameter is a string (\"\xE2\x98\x85height=90\") or {name, value, often}";
            return false;
        }
        out.push_back(std::move(p));
    }
    return true;
}

bool readRatios(const json::Value* v, std::vector<std::pair<std::string, double>>& out, std::string* why)
{
    if (!v || v->isNull()) return true;
    if (!v->isObject()) {
        if (why) *why = "ratios is an object of expressions and numbers ({\"whole.w/whole.h\": 0.6})";
        return false;
    }
    for (const auto& [k, val] : v->fields) {
        if (!val.isNumber()) {
            if (why) *why = "ratio '" + k + "' is not a number";
            return false;
        }
        out.emplace_back(k, val.n);
    }
    return true;
}

// The fields a step carries (in `steps`, and on a call of `calls`, where the product's name is "product").
const std::vector<std::string>& stepFields()
{
    static const std::vector<std::string> f = {"level", "what", "why", "inputs", "params", "depends", "ratios", "unsure", "product"};
    return f;
}

bool readStep(const json::Value& o, PlanStep& s, bool fromCall, std::string* why)
{
    if (const auto* l = o.get("level"); l && !l->isNull()) {
        const auto lv = modelingLevelNamed(shortText(*l));
        if (!lv) {
            if (why) *why = "level '" + shortText(*l) + "' is none of relations, masses, details, commands";
            return false;
        }
        s.level = lv;
    }
    s.name = trim(o.str(fromCall ? "product" : "name", fromCall ? std::string() : o.str("product")));
    s.what = o.str("what");
    s.why = o.str("why");
    s.inputs = textList(o.get("inputs"));
    s.depends = textList(o.get("depends"));
    s.unsure = textList(o.get("unsure"));
    if (!readParams(o.get("params"), s.params, why)) return false;
    if (!readRatios(o.get("ratios"), s.ratios, why)) return false;
    return true;
}

bool isFilletCall(const json::Value& c)
{
    const std::string tool = c.str("tool", c.str("name"));
    std::string text;
    if (tool == "run_command") text = c.get("arguments") ? c.get("arguments")->str("command") : c.str("command");
    if (tool == "intent") {
        const std::string op = c.get("arguments") ? c.get("arguments")->str("op") : c.str("op");
        return op == "fillet" || op == "chamfer" || op == "round";
    }
    std::string first = trim(text).substr(0, trim(text).find(' '));
    while (!first.empty() && (first[0] == '_' || first[0] == '-')) first.erase(0, 1);
    static const char* const rounds[] = {"FilletEdge", "ChamferEdge", "FilletChain", "FilletSrf", "ChamferSrf", "VariableFilletEdge",
                                         "BlendEdge", "FilletCorners"};
    for (const char* r : rounds)
        if (first == r) return true;
    return false;
}

void addNotes(LayeredPlan& p)
{
    int maxLevel = -1, lastMasses = -1;
    for (size_t i = 0; i < p.steps.size(); ++i)
        if (levelOf(p, i) == ModelingLevel::Masses) lastMasses = int(i);
    bool anyRelations = false;
    for (size_t i = 0; i < p.steps.size(); ++i) {
        const PlanStep& s = p.steps[i];
        const int lv = int(levelOf(p, i));
        anyRelations = anyRelations || lv == int(ModelingLevel::Relations);
        if (lv < maxLevel && lv != int(ModelingLevel::Commands))
            p.notes.push_back("step " + std::to_string(s.number) + " (" + modelingLevelName(ModelingLevel(lv)) + ") comes after a " +
                              modelingLevelName(ModelingLevel(maxLevel)) + " step: big before small (relations, masses, details), or say why");
        if (lv != int(ModelingLevel::Commands)) maxLevel = std::max(maxLevel, lv);
        if (!s.level && i == 0) p.notes.push_back("step 1 has no level (taken as commands)");
        for (int c = s.firstCall; c < s.firstCall + s.calls; ++c)
            if (isFilletCall(p.calls.items[size_t(c)]) && int(i) < lastMasses) {
                p.notes.push_back("step " + std::to_string(s.number) + " rounds edges before the last masses step (" +
                                  std::to_string(p.steps[size_t(lastMasses)].number) + "): fillets and chamfers go last, large first");
                break;
            }
        for (const std::string& d : s.depends) {
            bool before = false, after = false;
            for (size_t j = 0; j < p.steps.size(); ++j) {
                const bool match = lower(p.steps[j].name) == lower(d) || std::to_string(p.steps[j].number) == d || "#" + std::to_string(p.steps[j].number) == d;
                if (match) (j < i ? before : after) = true;
            }
            if (!before && !after) p.notes.push_back("step " + std::to_string(s.number) + " depends on '" + d + "', which no step names");
            else if (!before) p.notes.push_back("step " + std::to_string(s.number) + " depends on '" + d + "', made later: build what it rests on first");
        }
    }
    if (!p.steps.empty() && !anyRelations)
        p.notes.push_back("no relations step: say the proportions, axes and how the big parts touch first (they decide the rest)");
    // Card 37D: the details level is never left out (the scoring of 2026-11-22: 7 image rebuilds dropped it).
    if (layeredPlanLacksDetails(p))
        p.notes.push_back("no details step: keep the level even when the object has none ({\"level\": \"details\", \"what\": \"none\"}), "
                          "so it is clear the details were looked for");
}

std::string cell(std::string s)
{
    for (char& c : s)
        if (c == '|' || c == '\n') c = c == '|' ? '/' : ' ';
    return s;
}

std::string joined(const std::vector<std::string>& v, const char* sep = ", ")
{
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += (i ? sep : "") + v[i];
    return s;
}

}  // namespace

std::optional<ModelingLevel> modelingLevelNamed(const std::string& name)
{
    const std::string n = lower(trim(name));
    if (n == "relations" || n == "relation" || n == "1" || n == "\xE5\xA4\xA7\xE5\x85\xB3\xE7\xB3\xBB") return ModelingLevel::Relations;  // 大关系
    if (n == "masses" || n == "mass" || n == "2" || n == "\xE4\xBD\x93\xE5\x9D\x97") return ModelingLevel::Masses;                        // 体块
    if (n == "details" || n == "detail" || n == "3" || n == "\xE7\xBB\x86\xE8\x8A\x82") return ModelingLevel::Details;                    // 细节
    if (n == "commands" || n == "command" || n == "4" || n == "\xE5\x91\xBD\xE4\xBB\xA4") return ModelingLevel::Commands;                 // 命令
    return std::nullopt;
}

const char* modelingLevelName(ModelingLevel level)
{
    switch (level) {
    case ModelingLevel::Relations: return "relations";
    case ModelingLevel::Masses: return "masses";
    case ModelingLevel::Details: return "details";
    case ModelingLevel::Commands: return "commands";
    }
    return "commands";
}

std::optional<LayeredPlan> readLayeredPlan(const json::Value& args, std::string* why, const ToolTakesArgument& toolTakes)
{
    LayeredPlan p;
    for (const char* k : {"from_level", "until_level"}) {
        const json::Value* v = args.get(k);
        if (!v || v->isNull()) continue;
        const auto lv = modelingLevelNamed(shortText(*v));
        if (!lv) {
            if (why) *why = std::string(k) + " '" + shortText(*v) + "' is none of relations, masses, details, commands";
            return std::nullopt;
        }
        (std::string(k) == "from_level" ? p.from : p.until) = lv;
    }
    if (p.from && p.until && int(*p.from) > int(*p.until)) {
        if (why) *why = "from_level comes after until_level";
        return std::nullopt;
    }
    const json::Value* steps = args.get("steps");
    const json::Value* calls = args.get("calls");
    if (steps && !steps->isNull()) {
        if (calls && !calls->isNull() && !(calls->isArray() && calls->items.empty())) {
            if (why) *why = "give steps (each with its calls) or calls, not both";
            return std::nullopt;
        }
        if (!steps->isArray() || steps->items.empty()) {
            if (why) *why = "steps is a list of {level, name, what, inputs, params, why, depends, calls}";
            return std::nullopt;
        }
        p.layered = true;
        for (const auto& item : steps->items) {
            if (!item.isObject()) {
                if (why) *why = "step " + std::to_string(p.steps.size() + 1) + " is not an object";
                return std::nullopt;
            }
            PlanStep s;
            s.number = int(p.steps.size()) + 1;
            std::string w;
            if (!readStep(item, s, false, &w)) {
                if (why) *why = "step " + std::to_string(s.number) + ": " + w;
                return std::nullopt;
            }
            s.firstCall = int(p.calls.items.size());
            if (const auto* c = item.get("calls"); c && !c->isNull()) {
                if (!c->isArray()) {
                    if (why) *why = "step " + std::to_string(s.number) + ": calls is a list";
                    return std::nullopt;
                }
                for (const auto& call : c->items) {
                    p.calls.push(call);
                    p.stepOfCall.push_back(int(p.steps.size()));
                }
            }
            s.calls = int(p.calls.items.size()) - s.firstCall;
            p.steps.push_back(std::move(s));
        }
    } else if (calls && calls->isArray()) {
        // Calls as before; one carrying step fields starts a step, the calls after it belong to it.
        for (const auto& call : calls->items) {
            // Card 37D: a key the call's tool takes is its argument, not a step field.
            const bool wrapped = call.isObject() && call.get("arguments") && call.get("arguments")->isObject();
            const std::string tool = call.isObject() ? call.str("tool", call.str("name")) : std::string();
            auto isStepField = [&](const std::string& f) {
                return std::find(stepFields().begin(), stepFields().end(), f) != stepFields().end() && (wrapped || !toolTakes || !toolTakes(tool, f));
            };
            bool starts = false;
            if (call.isObject())
                for (const std::string& f : stepFields()) starts = starts || (call.get(f) != nullptr && isStepField(f));
            if (starts) {
                p.layered = true;
                PlanStep s;
                s.number = int(p.steps.size()) + 1;
                std::string w;
                if (!readStep(call, s, true, &w)) {
                    if (why) *why = "call " + std::to_string(p.calls.items.size() + 1) + ": " + w;
                    return std::nullopt;
                }
                s.firstCall = int(p.calls.items.size());
                p.steps.push_back(std::move(s));
            }
            json::Value clean = call;
            if (clean.isObject()) {
                std::vector<std::pair<std::string, json::Value>> kept;
                for (auto& f : clean.fields)
                    if (!isStepField(f.first)) kept.push_back(std::move(f));
                clean.fields = std::move(kept);
            }
            p.calls.push(std::move(clean));
            p.stepOfCall.push_back(p.steps.empty() ? -1 : int(p.steps.size()) - 1);
            if (!p.steps.empty()) p.steps.back().calls = int(p.calls.items.size()) - p.steps.back().firstCall;
        }
        if (!p.layered && (p.from || p.until)) {
            if (why) *why = "from_level / until_level need steps with levels";
            return std::nullopt;
        }
    }
    if (p.layered) addNotes(p);
    return p;
}

bool layeredPlanLacksDetails(const LayeredPlan& plan)
{
    if (!plan.layered || plan.steps.empty()) return false;
    for (size_t i = 0; i < plan.steps.size(); ++i)
        if (levelOf(plan, i) == ModelingLevel::Details) return false;
    return true;
}

StructureNeed layeredPlanStructureNeed(const LayeredPlan& plan, bool run, bool structureGiven, bool structureKept)
{
    StructureNeed out;
    if (!plan.layered || plan.calls.items.empty() || structureGiven || structureKept) return out;
    if (run) {
        out.error =
            "a run of steps by level needs a structure level first, and this plan has none (nor is one kept with the model). Nothing was run. "
            "Say what the thing is and its generic structure before building it: its kind, its parts (hidden ones too, inferred from the "
            "kind), how they join, its symmetry, and the strategy for forming the whole (the user's, when they gave one). Put it first "
            "among the steps, e.g. {\"level\": \"structure\", \"kind\": \"armchair\", \"symmetry\": \"x\", \"strategy\": {\"approach\": "
            "\"SubD box modeling\", \"why\": \"one-piece cast form\", \"steps\": [\"a flat SubD grid for the seat\", \"extrude the legs from "
            "its corner faces\", \"extrude the arms and merge them at the back\"]}, \"parts\": [{\"name\": \"seat\", \"seen\": true}, {\"name\": \"leg\", \"count\": 4, \"seen\": true}, "
            "{\"name\": \"arm\", \"count\": 2, \"inferred\": \"the far arm is hidden; armchairs have two\"}], \"relations\": [{\"type\": "
            "\"symmetric\", \"parts\": [\"leg\", \"arm\"], \"plane\": \"x\"}, {\"type\": \"on\", \"part\": \"seat\", \"on\": \"leg\"}]}. "
            "get_guide topic=logic/levels says more.";
    } else {
        out.hint =
            "No structure level: a run (mode=run) will be refused until the plan starts with one: {\"level\": \"structure\", \"kind\": "
            "\"<what the thing is>\", \"symmetry\": \"x\", \"strategy\": {\"approach\", \"why\", \"steps\"}, \"parts\": [...], \"relations\": "
            "[...]}. Name the kind first and take its generic "
            "parts, joints and symmetry; the image adjusts them, and overrides them only with clear evidence.";
    }
    return out;
}

ModelingLevel levelOf(const LayeredPlan& plan, size_t step)
{
    if (plan.steps.empty()) return ModelingLevel::Commands;
    for (size_t i = std::min(step, plan.steps.size() - 1) + 1; i-- > 0;)
        if (plan.steps[i].level) return *plan.steps[i].level;
    return ModelingLevel::Commands;
}

bool layeredCallRuns(const LayeredPlan& plan, size_t call)
{
    if (!plan.layered || call >= plan.stepOfCall.size()) return true;
    const int s = plan.stepOfCall[call];
    const int lv = s < 0 ? int(ModelingLevel::Commands) : int(levelOf(plan, size_t(s)));
    if (plan.from && lv < int(*plan.from)) return false;
    if (plan.until && lv > int(*plan.until)) return false;
    return true;
}

std::optional<ModelingLevel> nextLevelAfterStop(const LayeredPlan& plan)
{
    if (!plan.until) return std::nullopt;
    std::optional<ModelingLevel> next;
    for (size_t i = 0; i < plan.steps.size(); ++i) {
        const ModelingLevel lv = levelOf(plan, i);
        if (int(lv) > int(*plan.until) && (!next || int(lv) < int(*next))) next = lv;
    }
    return next;
}

std::string layeredPlanRatios(const LayeredPlan& plan)
{
    // Written by hand: numbers as measured (0.667, not 0.66700000000000004).
    std::string s;
    for (const auto& st : plan.steps)
        for (const auto& [k, v] : st.ratios) s += (s.empty() ? "{" : ",") + json::write(json::Value::string(k)) + ":" + numText(v);
    return s.empty() ? s : s + "}";
}

std::string layeredPlanTable(const LayeredPlan& plan)
{
    if (!plan.layered) return {};
    int count[4] = {0, 0, 0, 0}, often = 0;
    for (size_t i = 0; i < plan.steps.size(); ++i) {
        ++count[int(levelOf(plan, i))];
        for (const auto& p : plan.steps[i].params) often += p.often ? 1 : 0;
    }
    std::string s = "Layered plan: " + std::to_string(plan.steps.size()) + " steps (";
    bool first = true;
    for (int l = 0; l < 4; ++l)
        if (count[l]) s += std::string(first ? "" : ", ") + modelingLevelName(ModelingLevel(l)) + " " + std::to_string(count[l]), first = false;
    s += "); " + std::to_string(often) + " parameter" + (often == 1 ? "" : "s") + " marked \xE2\x98\x85 (changed often later).\n";
    if (plan.from || plan.until) {
        s += "Runs the levels " + std::string(modelingLevelName(plan.from ? *plan.from : ModelingLevel::Relations)) + " to " +
             modelingLevelName(plan.until ? *plan.until : ModelingLevel::Commands) + "; the other steps are listed, not run.\n";
    }
    for (int l = 0; l < 4; ++l) {
        if (!count[l]) continue;
        s += "\n" + std::to_string(l + 1) + " " + modelingLevelName(ModelingLevel(l)) + "\n| # | what | product | inputs | params | why | depends | calls |\n|---|---|---|---|---|---|---|---|\n";
        for (size_t i = 0; i < plan.steps.size(); ++i) {
            if (int(levelOf(plan, i)) != l) continue;
            const PlanStep& st = plan.steps[i];
            std::vector<std::string> params;
            for (const auto& p : st.params) params.push_back((p.often ? "\xE2\x98\x85" : "") + p.name + (p.value.empty() ? "" : "=" + p.value));
            std::string calls = "-";
            if (st.calls == 1) calls = std::to_string(st.firstCall + 1);
            else if (st.calls > 1) calls = std::to_string(st.firstCall + 1) + "-" + std::to_string(st.firstCall + st.calls);
            if (st.calls > 0 && !layeredCallRuns(plan, size_t(st.firstCall))) calls += " (not run)";
            s += "| " + std::to_string(st.number) + " | " + cell(st.what) + " | " + cell(st.name) + " | " + cell(joined(st.inputs)) + " | " +
                 cell(joined(params)) + " | " + cell(st.why) + " | " + cell(joined(st.depends)) + " | " + calls + " |\n";
        }
    }
    std::vector<std::string> unsure;
    for (const auto& st : plan.steps)
        for (const auto& u : st.unsure) unsure.push_back("step " + std::to_string(st.number) + ": " + u);
    if (!unsure.empty()) s += "\nUnsure (ask the user or keep both options open):\n- " + joined(unsure, "\n- ") + "\n";
    if (const std::string r = layeredPlanRatios(plan); !r.empty())
        s += "\nRatios to check on the image: view_proportions compare=" + r + "\n";
    if (!plan.notes.empty()) s += "\nNotes:\n- " + joined(plan.notes, "\n- ") + "\n";
    return s;
}

json::Value resolveProductNames(const json::Value& args, const std::map<std::string, long long>& named)
{
    if (named.empty()) return args;
    std::vector<std::pair<std::string, long long>> byLength(named.begin(), named.end());
    std::sort(byLength.begin(), byLength.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
    json::Value out = args;
    auto fix = [&](auto& self, json::Value& v) -> void {
        if (v.isString()) {
            if (v.s.find('$') == std::string::npos) return;
            for (const auto& [n, id] : byLength)
                if (v.s == "$" + n) {
                    v = json::Value::number(double(id));
                    return;
                }
            std::string t = v.s;
            for (const auto& [n, id] : byLength) {
                const std::string key = "$" + n;
                for (size_t at = 0; (at = t.find(key, at)) != std::string::npos;) {
                    const size_t end = at + key.size();
                    const bool wordEnd = end == t.size() || t[end] == ' ' || t[end] == ',' || t[end] == '\n' || t[end] == ')';
                    if (!wordEnd) {
                        at = end;
                        continue;
                    }
                    const std::string idText = std::to_string(id);
                    t.replace(at, key.size(), idText);
                    at += idText.size();
                }
            }
            v.s = t;
        } else if (v.isArray()) {
            for (auto& i : v.items) self(self, i);
        } else if (v.isObject()) {
            for (auto& f : v.fields) self(self, f.second);
        }
    };
    fix(fix, out);
    return out;
}

}  // namespace dn
