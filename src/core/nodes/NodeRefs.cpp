// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 38C (docs/commands/batch38_nodes_from_gh.md): nodes by name, script ports checked (see NodeRefs.h).
#include "core/nodes/NodeRefs.h"

#include <algorithm>
#include <cctype>
#include <sstream>

#include "core/nodes/GraphBuild.h"
#include "core/nodes/NodeAi.h"  // card NODEAI
#include "core/nodes/Subnet.h"

namespace dn::nodes {

namespace {

std::string trimmed(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string lowered(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

NodeId resolveNodeRef(const Graph& g, const std::string& refIn, std::string* why)
{
    const std::string ref = trimmed(refIn);
    if (ref.empty()) {
        if (why) *why = "no node given (a name from op=build, or an id from op=state)";
        return 0;
    }
    if (std::all_of(ref.begin(), ref.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }))
        return ref.size() > 18 ? 0 : NodeId(std::stoull(ref));
    std::string many;
    if (const NodeId id = findNamedNode(g, ref, &many)) return id;
    if (!many.empty()) {
        if (why) *why = many;
        return 0;
    }
    // Card NODEAI (docs/commands/nodes_for_ai.md): no node is named so: the one node of a kind of that name or key
    // ("Divide Curve", "crv.divide.length", any case), as the canvas titles it. Several: their ids.
    std::vector<NodeId> ofKind;
    std::vector<std::string> near;  // names and kind titles there are, for "did you mean"
    for (const Node& n : g.nodes()) {
        if (isSubnetIo(n)) continue;
        if (const std::string name = n.prop("name"); !name.empty()) near.push_back(name);
        const NodeKind* k = g.kindOf(n.id);
        if (!k) continue;
        near.push_back(k->name);
        if (nameKey(k->name) == nameKey(ref) || lowered(k->key) == lowered(ref)) ofKind.push_back(n.id);
    }
    if (ofKind.size() == 1) return ofKind.front();
    if (!why) return 0;
    if (ofKind.size() > 1) {
        *why = "\"" + ref + "\" is the kind of " + std::to_string(ofKind.size()) + " nodes (ids ";
        for (size_t i = 0; i < ofKind.size() && i < 20; ++i) *why += (i ? ", " : "") + std::to_string(ofKind[i]);
        *why += std::string(ofKind.size() > 20 ? ", ..." : "") + "): use the id, or give them names (op=build, or op=add name=)";
        return 0;
    }
    *why = "no node named \"" + ref + "\"" + didYouMean(ref, near) + " (named nodes: " + namedNodesText(g) + "; op=state lists every id)";
    return 0;
}

std::string namedNodesText(const Graph& g)
{
    std::string out;
    int shown = 0, more = 0;
    for (const Node& n : g.nodes()) {
        if (isSubnetIo(n)) continue;
        const std::string name = n.prop("name");
        if (name.empty()) continue;
        if (shown >= 60) {
            ++more;
            continue;
        }
        out += (out.empty() ? "" : ", ") + name + " = " + std::to_string(n.id);
        ++shown;
    }
    if (more) out += " and " + std::to_string(more) + " more";
    return out.empty() ? "(no node has a name)" : out;
}

std::optional<std::vector<ScriptPort>> readPortsChecked(const std::string& text, std::string* why)
{
    static const Type kTypes[] = {Type::Any,   Type::Number, Type::Integer, Type::Boolean, Type::Text,
                                  Type::Point, Type::Vector, Type::Plane,   Type::Geometry};
    auto fail = [&](const std::string& w) -> std::optional<std::vector<ScriptPort>> {
        if (why) *why = w;
        return std::nullopt;
    };
    std::vector<ScriptPort> out;
    std::stringstream ss(text);
    std::string part;
    while (std::getline(ss, part, ';')) {
        part = trimmed(part);
        if (part.empty()) continue;
        std::vector<std::string> f;
        std::stringstream ps(part);
        std::string x;
        while (std::getline(ps, x, ':')) f.push_back(trimmed(x));
        if (f.empty() || f[0].empty()) return fail("a port without a name in \"" + part + "\" (name:Type or name:Type:list)");
        if (f.size() > 3) return fail("\"" + part + "\" has more than three parts (name:Type or name:Type:list)");
        ScriptPort p;
        p.name = f[0];
        if (f.size() > 1 && !f[1].empty()) {
            bool known = false;
            for (Type t : kTypes)
                if (lowered(f[1]) == lowered(typeName(t))) p.type = t, known = true;
            if (!known) {
                std::string list;
                for (Type t : kTypes) list += (list.empty() ? "" : ", ") + std::string(typeName(t));
                return fail("no port type \"" + f[1] + "\" in \"" + part + "\" (types: " + list + ")");
            }
        }
        if (f.size() > 2) {
            const std::string how = lowered(f[2]);
            if (how != "list" && how != "item" && !how.empty())
                return fail("\"" + f[2] + "\" in \"" + part + "\": the third part is list (the whole list at once) or item (one run per item)");
            p.list = how == "list";
        }
        out.push_back(p);
    }
    return out;
}

namespace {

void collectRisks(const Graph& g, const std::function<bool(const std::string&)>& fileCommand, GraphRisks& r, const std::string& where,
                  int depth)
{
    for (const Node& n : g.nodes()) {
        ++r.nodes;
        const std::string name = n.prop("name");
        const std::string label = (name.empty() ? std::string() : name + " ") + "(node " + std::to_string(n.id) + where + ")";
        if (isPythonScriptNode(n) || n.kind == "attr.python") {  // card 43B: Element Python's Code is Python too
            std::string code = scriptSpecOf(n).code;
            if (n.kind == "attr.python") {
                const auto v = n.values.find("Code");
                code = v != n.values.end() && !v->second.empty() && v->second[0].asText() ? *v->second[0].asText() : std::string("(its starting code)");
            }
            const int lines = code.empty() ? 0 : int(std::count(code.begin(), code.end(), '\n')) + (code.back() == '\n' ? 0 : 1);
            std::string first;
            std::stringstream ss(code);
            for (std::string l; std::getline(ss, l);)
                if (!trimmed(l).empty()) {
                    first = trimmed(l);
                    break;
                }
            if (first.size() > 80) first = first.substr(0, 77) + "...";
            r.pythonCode += "#node " + std::to_string(n.id) + where + " " + n.kind + "\n" + code + "\n";
            r.scripts.push_back(label + ": Python, " + std::to_string(lines) + (lines == 1 ? " line" : " lines") + (first.empty() ? "" : ": " + first));
        }
        if (const NodeKind* k = findKind(n.kind); k && !k->command.empty() && fileCommand && fileCommand(k->command))
            r.fileCommands.push_back(label + ": " + k->command);
        if ((isSubnetNode(n) || n.kind.rfind("user:", 0) == 0) && depth < 16) {  // a subnet, or a saved node holding one
            Graph inner;
            if (innerGraphOf(g, n.id, inner)) collectRisks(inner, fileCommand, r, where + " in " + (name.empty() ? "subnet " + std::to_string(n.id) : name), depth + 1);
        }
    }
}

}  // namespace

GraphRisks graphRisks(const Graph& g, const std::function<bool(const std::string& command)>& fileCommand)
{
    GraphRisks r;
    collectRisks(g, fileCommand, r, std::string(), 0);
    return r;
}

}  // namespace dn::nodes
