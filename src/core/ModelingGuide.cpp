// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 27C: the modeling guide (docs/commands/mcp_ai_modeling.md).
#include "core/ModelingGuide.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "core/NodeKindLookup.h"  // card 44F
#include "core/PausedDomains.h"  // card PAUSEAI
#include "core/nodes/GraphBuild.h"  // card 37A: templates in the guide
#include "core/nodes/Json.h"

namespace dn {

namespace {

// Built in from data/mcp/modeling_guide.json by CMake.
const char* builtInGuide()
{
    static const char* text =
#include "core/ModelingGuideData.inc"
        ;
    return text;
}

std::string key(std::string s)
{
    for (char& c : s) {
        c = char(std::tolower(static_cast<unsigned char>(c)));
        if (c == '-' || c == ' ') c = '_';
    }
    return s;
}

std::vector<std::string> strings(const json::Value* v)
{
    std::vector<std::string> out;
    if (!v || !v->isArray()) return out;
    for (const auto& i : v->items)
        if (i.isString()) out.push_back(i.s);
    return out;
}

std::optional<ON_3dPoint> point(const json::Value* v)
{
    if (!v || !v->isArray() || v->items.size() != 3) return std::nullopt;
    for (const auto& i : v->items)
        if (!i.isNumber()) return std::nullopt;
    return ON_3dPoint(v->items[0].n, v->items[1].n, v->items[2].n);
}

// A number as typed: no trailing zeros.
std::string num(double d)
{
    if (std::fabs(d - std::round(d)) < 1e-9) return std::to_string(static_cast<long long>(std::llround(d)));
    std::ostringstream s;
    s.precision(6);
    s << d;
    return s.str();
}

std::string pointText(const ON_3dPoint& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); }

// One call as an AI client writes it.
std::string callText(const GuideCall& c)
{
    switch (c.kind) {
    case GuideCall::Kind::Run: {
        std::string t = c.text;
        for (size_t at = 0; (at = t.find('\n', at)) != std::string::npos; at += 2) t.replace(at, 1, "\\n");
        return "run_command \"" + t + "\"";
    }
    case GuideCall::Kind::Select: {
        if (!c.selectWord.empty()) return c.selectWord == "none" ? "select mode=none" : "select " + c.selectWord + " (every object's id)";
        std::string s = "select ids=[";
        for (size_t i = 0; i < c.objects.size(); ++i) s += (i ? ", #" : "#") + std::to_string(c.objects[i]);
        return s + "]";
    }
    case GuideCall::Kind::Click: return "send_input click=[" + pointText(*c.click) + "]";
    case GuideCall::Kind::Text: return "send_input text=\"" + c.text + "\"";
    case GuideCall::Kind::Key: return "send_input key=" + c.text;
    case GuideCall::Kind::Object:
        return "send_input object={\"id\": #" + std::to_string(c.objects.empty() ? 0 : c.objects[0]) + "" +
               (c.text.empty() ? std::string() : ", \"end\": \"" + c.text + "\"") + "}";    case GuideCall::Kind::SelectParts: {  // batch 29C
        if (!c.where.empty())  // card 35L-C: by a condition
            return "select_parts id=#" + std::to_string(c.objects.empty() ? 0 : c.objects[0]) + " kind=" + c.text + " where=" + c.where;
        std::string s = "select_parts id=#" + std::to_string(c.objects.empty() ? 0 : c.objects[0]) + " " + c.text + "=[";
        for (size_t i = 0; i < c.parts.size(); ++i) s += (i ? ", " : "") + std::to_string(c.parts[i]);
        for (size_t i = 0; i < c.partNames.size(); ++i) s += (i || !c.parts.empty() ? ", \"" : "\"") + c.partNames[i] + "\"";  // card 60A
        return s + "]";
    }
    case GuideCall::Kind::SetHistory:  // card 35L-C
        return "set_history_value id=#" + std::to_string(c.objects.empty() ? 0 : c.objects[0]) + " key=" + c.text + " value=" + num(c.value);
    case GuideCall::Kind::Part:
        return "send_input part={\"id\": #" + std::to_string(c.objects.empty() ? 0 : c.objects[0]) + ", \"" + c.text + "\": " +
               (c.partNames.empty() ? std::to_string(c.parts.empty() ? -1 : c.parts[0]) : "\"" + c.partNames[0] + "\"") + "}";
    case GuideCall::Kind::Nodes: {  // batch 30D
        std::string s = "nodes op=" + c.text;
        for (const auto& [k, n] : c.nodeRefs) s += " " + k + "=#" + std::to_string(n);
        for (const auto& [k, v] : c.args) {
            const bool plain = !v.empty() && v.find_first_of(" ,;\"") == std::string::npos;
            s += " " + k + "=" + (plain ? v : "\"" + v + "\"");
        }
        if (!c.objects.empty()) {
            s += " ids=[";
            for (size_t i = 0; i < c.objects.size(); ++i) s += (i ? ", #" : "#") + std::to_string(c.objects[i]);
            s += "]";
        }
        return s;
    }
    case GuideCall::Kind::Tool: return c.text + " " + c.json;  // cards 35L-0 / 35L-A: arguments as JSON
    }
    return {};
}

// The examples' part of a topic's or a section's text.
std::string examplesText(const std::vector<GuideExample>& examples, const char* heading)
{
    if (examples.empty()) return {};
    std::string s = std::string(heading) + "\n\nEach example starts from an empty model. #1, #2 ... are the objects it made, in order: use the ids "
                    "run_command answered for them.";
    // Batch 30D: node examples name their nodes the same way.
    bool nodeCalls = false, toolCalls = false;
    for (const auto& e : examples)
        for (const auto& c : e.calls) {
            nodeCalls = nodeCalls || c.kind == GuideCall::Kind::Nodes;
            toolCalls = toolCalls || c.kind == GuideCall::Kind::Tool;
        }
    if (nodeCalls) s += " In nodes calls, #1, #2 ... are the nodes the example added, in order: use the ids nodes op=add answered.";
    if (toolCalls) s += " A call written TOOL {...} is that tool with those arguments; inside a plan, \"$N\" is the plan's call N's new object and \"$name\" a step's named product.";
    s += "\n";
    for (const auto& e : examples) {
        s += "\n### " + e.what + "\n\n";
        for (size_t i = 0; i < e.calls.size(); ++i) s += std::to_string(i + 1) + ". " + callText(e.calls[i]) + "\n";
        s += "\nThe model then holds: " + e.makes;
        if (e.size) s += "; overall " + num(e.size->x) + " x " + num(e.size->y) + " x " + num(e.size->z);
        s += ".";
        if (e.needs == "OCCT") s += " (Uses Sophicfire's OCCT kernel, which the app has.)";
        if (e.needs == "Full") s += " (Needs the Full permission: it reads a file.)";  // card 77G
        s += "\n";
        if (e.change) {  // card 35L-C
            s += "\n★ Change it later: " + e.change->star + "\n";
            for (size_t i = 0; i < e.change->calls.size(); ++i) s += std::to_string(i + 1) + ". " + callText(e.change->calls[i]) + "\n";
            s += "\nThen it holds: " + (e.change->makes.empty() ? e.makes : e.change->makes);
            if (e.change->size) s += "; overall " + num(e.change->size->x) + " x " + num(e.change->size->y) + " x " + num(e.change->size->z);
            s += ".\n";
        }
    }
    return s;
}

std::string sectionText(const GuideSection& sec)
{
    std::string s = "\n## " + sec.title + " (" + sec.name + ")\n\n";
    for (size_t i = 0; i < sec.steps.size(); ++i) s += std::to_string(i + 1) + ". " + sec.steps[i] + "\n";
    if (!sec.examples.empty()) s += "\n" + examplesText(sec.examples, "### Example");
    return s;
}

// One example: what it makes and its calls, as the guide's JSON writes them.
GuideExample readExample(const json::Value& e)
{
    GuideExample g;
    g.what = e.str("what");
    g.makes = e.str("makes");
    g.needs = e.str("needs");
    if (const auto s = point(e.get("size"))) g.size = ON_3dVector(s->x, s->y, s->z);
    auto readCalls = [](const json::Value* calls, std::vector<GuideCall>& into) {
    if (calls && calls->isArray())
        for (const auto& c : calls->items) {
            if (!c.isObject()) continue;
            GuideCall call;
            if (const auto* r = c.get("run_command"); r && r->isString()) {
                call.kind = GuideCall::Kind::Run;
                call.text = r->s;
            } else if (const auto* sel = c.get("select")) {
                call.kind = GuideCall::Kind::Select;
                if (sel->isString()) call.selectWord = sel->s;
                else if (sel->isArray())
                    for (const auto& i : sel->items)
                        if (i.isNumber()) call.objects.push_back(int(i.n));
            } else if (const auto* sh = c.get("set_history_value"); sh && sh->isObject()) {  // card 35L-C
                call.kind = GuideCall::Kind::SetHistory;
                if (const auto* n = sh->get("id"); n && n->isNumber()) call.objects.push_back(int(n->n));
                call.text = sh->str("key");
                call.value = sh->num("value");
            } else if (const auto* sp = c.get("select_parts"); sp && sp->isObject()) {  // batch 29C
                call.kind = GuideCall::Kind::SelectParts;
                if (const auto* n = sp->get("id"); n && n->isNumber()) call.objects.push_back(int(n->n));
                if (const auto* w = sp->get("where"); w && w->isObject()) {  // card 35L-C: by a condition
                    call.where = json::write(*w);
                    call.text = sp->str("kind", "faces");
                }
                for (const char* k : {"faces", "edges", "vertices"})
                    if (const auto* l = sp->get(k); l && l->isArray()) {
                        call.text = k;
                        for (const auto& i : l->items)
                            if (i.isNumber()) call.parts.push_back(int(i.n));
                            else if (i.isString()) call.partNames.push_back(i.s);  // card 60A: by name
                    }
            } else if (const auto* nd = c.get("nodes"); nd && nd->isObject()) {  // batch 30D
                call.kind = GuideCall::Kind::Nodes;
                call.text = nd->str("op");
                for (const char* k : {"id", "from", "to"})
                    if (const auto* n = nd->get(k); n && n->isNumber()) call.nodeRefs.emplace_back(k, int(n->n));
                for (const char* k : {"kind", "port", "value", "out", "in", "side", "mods", "replace"})  // replace: card 35L-C
                    if (const auto* v = nd->get(k); v && v->isString()) call.args.emplace_back(k, v->s);
                if (const auto* l = nd->get("ids"); l && l->isArray())
                    for (const auto& i : l->items)
                        if (i.isNumber()) call.objects.push_back(int(i.n));
            } else if (const auto* in = c.get("send_input"); in && in->isObject()) {
                if (const auto* pt = in->get("part"); pt && pt->isObject()) {  // batch 29C
                    call.kind = GuideCall::Kind::Part;
                    if (const auto* n = pt->get("id"); n && n->isNumber()) call.objects.push_back(int(n->n));
                    for (const char* k : {"face", "edge", "vertex"})
                        if (const auto* i = pt->get(k); i && i->isNumber()) call.text = k, call.parts.push_back(int(i->n));
                        else if (i && i->isString()) call.text = k, call.partNames.push_back(i->s);  // card 60A
                } else if (const auto* o = in->get("object"); o && o->isObject()) {  // batch 28A
                    call.kind = GuideCall::Kind::Object;
                    if (const auto* n = o->get("id"); n && n->isNumber()) call.objects.push_back(int(n->n));
                    call.text = o->str("end");
                } else if (const auto p = point(in->get("click"))) {
                    call.kind = GuideCall::Kind::Click;
                    call.click = p;
                } else if (in->get("key")) {
                    call.kind = GuideCall::Kind::Key;
                    call.text = in->str("key");
                } else {
                    call.kind = GuideCall::Kind::Text;
                    call.text = in->str("text");
                }
            } else if (const auto* tl = c.get("tool"); tl && tl->isString()) {  // cards 35L-0 / 35L-A
                call.kind = GuideCall::Kind::Tool;
                call.text = tl->s;
                const json::Value* args = c.get("arguments");
                call.json = args ? json::write(*args) : std::string("{}");
            } else
                continue;
            into.push_back(std::move(call));
        }
    };
    readCalls(e.get("calls"), g.calls);
    if (const auto* ch = e.get("change"); ch && ch->isObject()) {  // card 35L-C: the ★ parameter changed once
        GuideChange change;
        change.star = ch->str("star");
        change.makes = ch->str("makes");
        if (const auto sz = point(ch->get("size"))) change.size = ON_3dVector(sz->x, sz->y, sz->z);
        readCalls(ch->get("calls"), change.calls);
        g.change = std::move(change);
    }
    return g;
}

}  // namespace

std::string modelingGuideText()
{
    if (const char* f = std::getenv("DNURBS_MODELING_GUIDE"); f && *f) {
        std::ifstream in(f, std::ios::binary);
        if (in) {
            std::ostringstream s;
            s << in.rdbuf();
            return s.str();
        }
    }
    return builtInGuide();
}

ModelingGuide parseModelingGuide(const std::string& text, std::string* why)
{
    ModelingGuide out;
    const auto root = json::parse(text, why);
    if (!root) return out;
    if (!root->isObject() || !root->get("topics") || !root->get("topics")->isArray()) {
        if (why) *why = "no \"topics\" list";
        return out;
    }
    out.intro = root->str("intro");
    for (const auto& t : root->get("topics")->items) {
        if (!t.isObject()) continue;
        GuideTopic topic;
        topic.name = t.str("name");
        topic.title = t.str("title");
        topic.summary = t.str("summary");
        topic.steps = strings(t.get("steps"));
        topic.commands = strings(t.get("commands"));
        if (const auto* ex = t.get("examples"); ex && ex->isArray())
            for (const auto& e : ex->items)
                if (e.isObject()) topic.examples.push_back(readExample(e));
        // Cards 35L-0 / 35L-A: sections, each with its steps and examples.
        if (const auto* secs = t.get("sections"); secs && secs->isArray())
            for (const auto& sv : secs->items) {
                if (!sv.isObject()) continue;
                GuideSection sec;
                sec.name = sv.str("name");
                sec.title = sv.str("title");
                sec.steps = strings(sv.get("steps"));
                if (const auto* ex = sv.get("examples"); ex && ex->isArray())
                    for (const auto& e : ex->items)
                        if (e.isObject()) sec.examples.push_back(readExample(e));
                topic.sections.push_back(std::move(sec));
            }
        out.topics.push_back(std::move(topic));
    }
    return out;
}

const ModelingGuide& modelingGuide()
{
    static const ModelingGuide guide = parseModelingGuide(modelingGuideText());
    return guide;
}

const GuideTopic* findGuideTopic(const std::string& name)
{
    const std::string k = key(name);
    for (const auto& t : modelingGuide().topics)
        if (key(t.name) == k) return &t;
    // Batch 33C: a part of a topic's name made of two ("subd", "mesh" for mesh_subd) finds it, when only one has it.
    const GuideTopic* found = nullptr;
    for (const auto& t : modelingGuide().topics) {
        const std::string n = key(t.name);
        for (size_t at = 0; !k.empty() && (at = n.find(k, at)) != std::string::npos; ++at) {
            const bool starts = at == 0 || n[at - 1] == '_', ends = at + k.size() == n.size() || n[at + k.size()] == '_';
            if (!starts || !ends) continue;
            if (found && found != &t) return nullptr;
            found = &t;
            break;
        }
    }
    return found;
}

std::string guideTopicList()
{
    const ModelingGuide& g = modelingGuide();
    std::string s = g.intro.empty() ? std::string() : g.intro + "\n\n";
    s += "Topics (get_guide topic=NAME):\n";
    for (const auto& t : g.topics)
        if (!paused::guideTopicDomain(t.name)) s += "- " + t.name + ": " + t.title + ". " + t.summary + "\n";  // card PAUSEAI: not listed
    return s;
}

std::string guideTopicText(const GuideTopic& t)
{
    std::string s = "# " + t.title + "\n\n" + t.summary + "\n";
    if (!t.steps.empty()) {
        s += "\n## Steps\n\n";
        for (size_t i = 0; i < t.steps.size(); ++i) s += std::to_string(i + 1) + ". " + t.steps[i] + "\n";
    }
    if (!t.sections.empty()) {  // cards 35L-0 / 35L-A
        s += "\n## Sections\n\nOne at a time: get_guide topic=" + t.name + "/NAME.\n";
        for (const auto& sec : t.sections) s += "- " + sec.name + ": " + sec.title + "\n";
        for (const auto& sec : t.sections) s += sectionText(sec);
    }
    if (!t.examples.empty()) s += "\n" + examplesText(t.examples, "## Examples");
    if (!t.commands.empty()) {
        s += "\n## Commands to read\n\ndescribe_command gives each one's inputs and options: ";
        for (size_t i = 0; i < t.commands.size(); ++i) s += (i ? ", " : "") + t.commands[i];
        s += ".\n";
    }
    return s;
}

std::string guideTopicUri(const GuideTopic& t) { return "dnurbs://guide/" + t.name; }

const GuideTopic* guideTopicForUri(const std::string& uri)
{
    const std::string prefix = "dnurbs://guide/";
    if (uri.rfind(prefix, 0) != 0) return nullptr;
    return findGuideTopic(uri.substr(prefix.size()));
}

std::optional<std::string> guideText(const std::string& name)
{
    // Card 37A: the node templates (built in with the graph code), as their own topic and under nodes.
    if (key(name) == "templates" || key(name) == "nodes/templates" || key(name) == "nodes.templates") return nodes::templatesGuideText();
    // Card 44F: the common kinds by task, as nodes/kinds and at the end of nodes.
    if (key(name) == "nodes/kinds" || key(name) == "nodes.kinds" || key(name) == "kinds") return kindLookupText();
    if (key(name) == "nodes")
        if (const GuideTopic* t = findGuideTopic("nodes")) return guideTopicText(*t) + "\n" + nodes::templatesGuideText() + "\n" + kindLookupText();
    const auto slash = name.find_first_of("/.");
    const GuideTopic* t = findGuideTopic(slash == std::string::npos ? name : name.substr(0, slash));
    if (!t) return std::nullopt;
    // Card PAUSEAI: a topic of a domain paused for AI clients says so (the AI client's get_guide is the only reader).
    if (const paused::Domain* d = paused::guideTopicDomain(t->name)) return "The topic " + t->name + ": " + paused::message(t->name, *d) + ".";
    if (slash == std::string::npos) return guideTopicText(*t);
    const std::string k = key(name.substr(slash + 1));
    for (const auto& sec : t->sections)
        if (key(sec.name) == k) return "# " + t->title + "\n" + sectionText(sec);
    return std::nullopt;
}

std::vector<const GuideExample*> guideTopicExamples(const GuideTopic& t)
{
    std::vector<const GuideExample*> out;
    for (const auto& e : t.examples) out.push_back(&e);
    for (const auto& sec : t.sections)
        for (const auto& e : sec.examples) out.push_back(&e);
    return out;
}

}  // namespace dn
