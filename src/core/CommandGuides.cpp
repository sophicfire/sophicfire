// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 26B: the command guides (docs/commands/mcp_knowledge.md).
#include "core/CommandGuides.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <sstream>

#include "core/Cage.h"
#include "core/nodes/Json.h"

namespace dn {

namespace {

// Built in from data/mcp/command_guides.json by CMake.
const char* builtInGuides()
{
    static const char* text =
#include "core/CommandGuidesData.inc"
        ;
    return text;
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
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

json::Value stringArray(const std::vector<std::string>& v)
{
    json::Value a = json::Value::array();
    for (const auto& s : v) a.push(json::Value::string(s));
    return a;
}

}  // namespace

std::string commandGuidesText()
{
    if (const char* f = std::getenv("DNURBS_COMMAND_GUIDES"); f && *f) {
        std::ifstream in(f, std::ios::binary);
        if (in) {
            std::ostringstream s;
            s << in.rdbuf();
            return s.str();
        }
    }
    return builtInGuides();
}

std::vector<CommandGuide> parseCommandGuides(const std::string& text, std::string* why)
{
    std::vector<CommandGuide> out;
    const auto root = json::parse(text, why);
    if (!root) return out;
    const json::Value* list = root->isObject() ? root->get("guides") : &*root;
    if (!list || !list->isArray()) {
        if (why) *why = "no \"guides\" list";
        return out;
    }
    for (const auto& e : list->items) {
        if (!e.isObject()) continue;
        CommandGuide g;
        g.name = e.str("name");
        g.what = e.str("what");
        g.selectFirst = e.flag("select_first");
        g.inputs = strings(e.get("inputs"));
        if (const auto* opts = e.get("options"); opts && opts->isArray())
            for (const auto& o : opts->items) {
                CommandGuideOption opt;
                opt.name = o.str("name");
                opt.values = strings(o.get("values"));
                if (const auto* d = o.get("default"); d && d->isNumber()) {
                    std::ostringstream s;
                    s << d->n;
                    opt.def = s.str();
                } else
                    opt.def = o.str("default");
                g.options.push_back(std::move(opt));
            }
        g.setup = strings(e.get("setup"));
        if (const auto* s = e.get("select"); s && s->isArray()) {
            for (const auto& i : s->items)
                if (i.isNumber()) g.select += (g.select.empty() ? "" : " ") + std::to_string(int(i.n));
        } else
            g.select = e.str("select");
        g.example = e.str("example");
        if (const auto* t = e.get("then"); t && t->isArray())
            for (const auto& s : t->items) {
                CommandGuideStep step;
                if (s.isString()) step.text = s.s;
                else if (const auto* c = s.isObject() ? s.get("click") : nullptr; c && c->isArray() && c->items.size() == 3)
                    step.click = ON_3dPoint(c->items[0].n, c->items[1].n, c->items[2].n);
                else if (const auto* pt = s.isObject() ? s.get("part") : nullptr; pt && pt->isObject()) {  // batch 29C
                    if (const auto* n = pt->get("object"); n && n->isNumber()) step.partObject = int(n->n);
                    for (const char* k : {"face", "edge", "vertex"})
                        if (const auto* i = pt->get(k); i && i->isNumber()) step.partKind = k, step.partIndex = int(i->n);
                    if (step.partObject < 0) step.partObject = 0;
                } else if (const auto* sel = s.isObject() ? s.get("select") : nullptr; sel && sel->isArray()) {
                    for (const auto& i : sel->items)
                        if (i.isNumber()) step.select += (step.select.empty() ? "" : " ") + std::to_string(int(i.n));
                } else if (s.isObject() && s.get("select"))
                    step.select = s.str("select");
                else if (s.isObject())
                    step.text = s.str("text");
                g.then.push_back(std::move(step));
            }
        g.makes = e.str("makes");
        g.notes = e.str("notes");
        g.needs = e.str("needs");
        out.push_back(std::move(g));
    }
    return out;
}

const std::vector<CommandGuide>& commandGuides()
{
    static const std::vector<CommandGuide> guides = parseCommandGuides(commandGuidesText());
    return guides;
}

const CommandGuide* findCommandGuide(const std::string& name)
{
    const std::string n = lower(name);
    for (const auto& g : commandGuides())
        if (lower(g.name) == n) return &g;
    return nullptr;
}

std::string commandGuideJson(const CommandGuide& g)
{
    json::Value o = json::Value::object();
    o.set("name", json::Value::string(g.name));
    o.set("what", json::Value::string(g.what));
    o.set("select_first", json::Value::boolean(g.selectFirst));
    o.set("inputs", stringArray(g.inputs));
    json::Value opts = json::Value::array();
    for (const auto& op : g.options) {
        json::Value v = json::Value::object();
        v.set("name", json::Value::string(op.name));
        v.set("values", stringArray(op.values));
        v.set("default", json::Value::string(op.def));
        opts.push(std::move(v));
    }
    o.set("options", std::move(opts));
    if (!g.setup.empty()) o.set("setup", stringArray(g.setup));
    if (!g.select.empty()) o.set("select", json::Value::string(g.select));
    o.set("example", json::Value::string(g.example));
    if (!g.then.empty()) {
        json::Value t = json::Value::array();
        for (const auto& s : g.then) {
            if (s.click) {
                json::Value c = json::Value::object();
                c.set("click", json::Value::array({json::Value::number(s.click->x), json::Value::number(s.click->y), json::Value::number(s.click->z)}));
                t.push(std::move(c));
            } else if (s.partObject >= 0) {  // batch 29C
                json::Value part = json::Value::object();
                part.set("object", json::Value::number(s.partObject));
                part.set(s.partKind, json::Value::number(s.partIndex));
                json::Value c = json::Value::object();
                c.set("part", std::move(part));
                t.push(std::move(c));
            } else if (!s.select.empty()) {
                json::Value c = json::Value::object();
                c.set("select", json::Value::string(s.select));
                t.push(std::move(c));
            } else
                t.push(json::Value::string(s.text));
        }
        o.set("then", std::move(t));
    }
    o.set("makes", json::Value::string(g.makes));
    if (!g.notes.empty()) o.set("notes", json::Value::string(g.notes));
    if (!g.needs.empty()) o.set("needs", json::Value::string(g.needs));
    return json::write(o, 2);
}

CommandGuideMakes readGuideMakes(const std::string& makesText)
{
    CommandGuideMakes m;
    // Only the part before a dash or a full stop is read; what follows is for people.
    std::string s = makesText;
    for (const char* cut : {" - ", " \xE2\x80\x94 ", ". ", "; ", " ("})
        if (auto at = s.find(cut); at != std::string::npos) s = s.substr(0, at);
    if (!s.empty() && s.back() == '.') s.pop_back();
    const std::string l = lower(s);
    if (l.rfind("changes", 0) == 0 || l.rfind("moves", 0) == 0) {
        m.kind = CommandGuideMakes::Kind::Changes;
        return m;
    }
    if (l.rfind("nothing", 0) == 0 || l.rfind("reports", 0) == 0 || l.rfind("prints", 0) == 0) {
        m.kind = CommandGuideMakes::Kind::Nothing;
        return m;
    }
    // "removes 2 objects": only deletes.
    {
        std::smatch r;
        if (std::regex_match(l, r, std::regex("^removes (\\d+) [a-z ]+$"))) {
            m.kind = CommandGuideMakes::Kind::Adds;
            m.replaced = std::stoi(r[1]);
            return m;
        }
    }
    std::string rest = l;
    if (auto at = rest.find(", replacing "); at != std::string::npos) {
        const std::string r = rest.substr(at + 12);
        rest = rest.substr(0, at);
        std::smatch n;
        if (std::regex_search(r, n, std::regex("(\\d+)"))) m.replaced = std::stoi(n[1]);
        else m.replaced = 1;
    }
    // "2 curves and 1 point", "1 closed polysurface, 3 curves"
    static const std::regex item("^\\s*(?:and\\s+)?(\\d+)\\s+([a-z][a-z ]*?)\\s*$");
    std::stringstream parts(std::regex_replace(rest, std::regex(" and "), ","));
    std::string part;
    while (std::getline(parts, part, ',')) {
        std::smatch mm;
        if (!std::regex_match(part, mm, item)) return {};
        std::string kind = mm[2];
        // plural to singular
        if (kind == "meshes") kind = "mesh";
        else if (kind == "subds") kind = "subd";
        else if (kind == "polysurfaces" || kind == "closed polysurfaces") kind.pop_back();
        else if (kind.size() > 1 && kind.back() == 's' && kind.substr(kind.size() - 2) != "ss") kind.pop_back();
        if (kind == "closed meshe") kind = "closed mesh";
        if (kind == "hatche") kind = "hatch";
        if (kind == "points cloud") kind = "point cloud";
        m.added.emplace_back(kind, std::stoi(mm[1]));
    }
    if (m.added.empty()) return {};
    m.kind = CommandGuideMakes::Kind::Adds;
    return m;
}

std::string guideKindOf(const ON_Geometry& g)
{
    if (ON_Point::Cast(&g)) return "point";
    if (ON_PointCloud::Cast(&g)) return "point cloud";
    if (const auto* c = ON_Curve::Cast(&g)) return c->IsClosed() ? "closed curve" : "curve";
    if (const auto* e = ON_Extrusion::Cast(&g)) {
        const bool closed = e->IsSolid();
        return closed ? "closed polysurface" : (e->IsCapped() ? "polysurface" : "surface");
    }
    if (const auto* b = ON_Brep::Cast(&g)) {
        const bool closed = b->IsSolid();
        const bool one = b->m_F.Count() == 1;
        return std::string(closed ? "closed " : "") + (one ? "surface" : "polysurface");
    }
    if (const auto* s = ON_Surface::Cast(&g)) {
        (void)s;
        return "surface";
    }
    if (const auto* m = ON_Mesh::Cast(&g)) return m->IsClosed() ? "closed mesh" : "mesh";
    if (const auto* d = ON_SubD::Cast(&g)) return d->IsSolid() ? "closed subd" : "subd";
    if (ON_TextDot::Cast(&g)) return "dot";
    if (ON_Text::Cast(&g)) return "text";
    if (ON_Dimension::Cast(&g)) return "dimension";
    if (ON_Hatch::Cast(&g)) return "hatch";
    if (ON_InstanceRef::Cast(&g)) return "block instance";
    if (isCage(g)) return "cage";  // batch 29B (docs/commands/mcp_ai_round3.md): not "morphcontrol"
    std::string n = g.ClassId()->ClassName();
    if (n.rfind("ON_", 0) == 0) n = n.substr(3);
    return lower(n);
}

}  // namespace dn
