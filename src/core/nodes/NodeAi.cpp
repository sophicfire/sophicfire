// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NODEAI (docs/commands/nodes_for_ai.md): near names, ports in any case, link types, what a change touched (see
// NodeAi.h).
#include "core/nodes/NodeAi.h"

#include <algorithm>
#include <cctype>
#include <memory>
#include <set>

#include "opennurbs.h"

namespace dn::nodes {

namespace {

// Edits from one word to the other: a letter added, left out, changed, or two neighbours swapped ("Raduis") count one.
size_t editDistance(const std::string& a, const std::string& b)
{
    const size_t n = a.size(), m = b.size();
    std::vector<std::vector<size_t>> d(n + 1, std::vector<size_t>(m + 1));
    for (size_t i = 0; i <= n; ++i) d[i][0] = i;
    for (size_t j = 0; j <= m; ++j) d[0][j] = j;
    for (size_t i = 1; i <= n; ++i)
        for (size_t j = 1; j <= m; ++j) {
            d[i][j] = std::min({d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + 1);
        }
    return d[n][m];
}

std::string joined(const std::vector<std::string>& words, const char* last)
{
    std::string out;
    for (size_t i = 0; i < words.size(); ++i) {
        if (i) out += i + 1 == words.size() ? last : ", ";
        out += words[i];
    }
    return out;
}

// A sample of each type, tried with the real conversion rules (text as people type a number and a point).
const std::map<Type, std::vector<Value>>& samples()
{
    static const std::map<Type, std::vector<Value>> m = [] {
        std::map<Type, std::vector<Value>> s;
        s[Type::Number] = {Value::number(1.5)};
        s[Type::Integer] = {Value::integer(1)};
        s[Type::Boolean] = {Value::boolean(true)};
        s[Type::Text] = {Value::text("1"), Value::text("1,2,3")};
        s[Type::Point] = {Value::point(ON_3dPoint(1, 2, 3))};
        s[Type::Vector] = {Value::vector(ON_3dVector(1, 2, 3))};
        s[Type::Plane] = {Value::plane(ON_Plane::World_xy)};
        s[Type::Colour] = {Value::colour(ON_Color(255, 128, 0))};
        s[Type::Geometry] = {Value::geometry(std::make_shared<ON_LineCurve>(ON_Line(ON_3dPoint::Origin, ON_3dPoint(1, 0, 0)))),
                             Value::geometry(std::make_shared<ON_Point>(ON_3dPoint(1, 2, 3)))};
        return s;
    }();
    return m;
}

}  // namespace

std::string nameKey(const std::string& s)
{
    std::string out;
    for (char c : s) {
        if (c == ' ' || c == '_' || c == '-' || c == '\t') continue;
        out += char(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::vector<std::string> nearestNames(const std::string& want, const std::vector<std::string>& candidates, size_t most)
{
    const std::string w = nameKey(want);
    if (w.empty() || most == 0) return {};
    struct Scored {
        size_t score;
        size_t order;
        std::string name;
    };
    std::vector<Scored> found;
    std::set<std::string> seen;
    for (size_t i = 0; i < candidates.size(); ++i) {
        const std::string& c = candidates[i];
        const std::string k = nameKey(c);
        if (k.empty() || !seen.insert(c).second) continue;
        size_t score = 0;
        if (k == w) score = 0;
        else if (k.rfind(w, 0) == 0 || w.rfind(k, 0) == 0) score = 1;  // one starts the other ("pt" / "points")
        else if (k.find(w) != std::string::npos || (k.size() >= 3 && w.find(k) != std::string::npos)) score = 2;
        else {
            const size_t d = editDistance(w, k);
            const size_t allowed = std::max<size_t>(1, std::max(w.size(), k.size()) / 3);
            if (d > allowed) continue;
            score = 2 + d;
        }
        found.push_back({score, i, c});
    }
    std::stable_sort(found.begin(), found.end(), [](const Scored& a, const Scored& b) { return a.score != b.score ? a.score < b.score : a.order < b.order; });
    std::vector<std::string> out;
    for (const Scored& s : found) {
        if (out.size() >= most) break;
        out.push_back(s.name);
    }
    return out;
}

std::string didYouMean(const std::string& want, const std::vector<std::string>& candidates)
{
    const auto near = nearestNames(want, candidates);
    return near.empty() ? std::string() : " (did you mean " + joined(near, " or ") + "?)";
}

std::string resolvePort(const NodeKind& k, bool output, const std::string& given, std::string* why)
{
    const std::vector<Port>& ports = output ? k.outputs : k.inputs;
    std::vector<std::string> names;
    for (const Port& p : ports) names.push_back(p.name);
    const char* side = output ? "output" : "input";
    if (given.empty()) {
        if (ports.size() == 1) return ports.front().name;
        if (why) *why = k.name + " has " + std::to_string(ports.size()) + " " + side + "s: name one (" + (names.empty() ? std::string("none") : joined(names, ", ")) + ")";
        return {};
    }
    for (const Port& p : ports)
        if (p.name == given) return p.name;
    const std::string key = nameKey(given);
    std::vector<std::string> same;
    for (const Port& p : ports)
        if (nameKey(p.name) == key) same.push_back(p.name);
    if (same.size() == 1) return same.front();
    if (why) {
        *why = k.name + " has no " + side + " \"" + given + "\" (its " + side + "s: " + (names.empty() ? std::string("none") : joined(names, ", ")) + ")";
        if (const auto near = nearestNames(given, names); !near.empty()) *why += "; did you mean " + joined(near, " or ") + "?";
        // The other side has it: a common slip (an output named where an input is asked).
        for (const Port& p : output ? k.inputs : k.outputs)
            if (nameKey(p.name) == key) {
                *why += std::string("; ") + p.name + " is an " + (output ? "input" : "output") + " of it";
                break;
            }
    }
    return {};
}

TypeFit typeFit(Type from, Type to)
{
    if (from == to || from == Type::Any || to == Type::Any) return TypeFit::All;
    const auto it = samples().find(from);
    if (it == samples().end()) return TypeFit::None;
    size_t ok = 0;
    for (const Value& v : it->second)
        if (convert(v, to)) ++ok;
    return ok == it->second.size() ? TypeFit::All : ok ? TypeFit::Some : TypeFit::None;
}

std::string linkTypeWarning(Type from, Type to, const std::string& fromText, const std::string& toText)
{
    const TypeFit fit = typeFit(from, to);
    if (fit == TypeFit::All) return {};
    const std::string what = fromText + " (" + typeName(from) + ") -> " + toText + " (" + typeName(to) + ")";
    if (fit == TypeFit::Some) {
        if (from == Type::Geometry && (to == Type::Point || to == Type::Plane))
            return what + ": only point objects convert; curves, surfaces and meshes give empty items (a node that takes geometry, or one that "
                          "gives points from it, fits better)";
        if (from == Type::Text) return what + ": only text that reads as " + typeName(to) + " converts; other text gives empty items";
        return what + ": only some values convert; the others give empty items";
    }
    return what + ": these types do not convert, so the input gets empty items (nodes_kinds finds a node that turns one into the other)";
}

namespace {
// Where a fingerprint's settings start (not a character of messages).
constexpr char kSettingsFrom = '\x1f';
// A fingerprint's settings: what the node is set to, apart from what computing it gave.
std::string settingsOf(const std::string& f)
{
    const size_t at = f.find(kSettingsFrom);
    return at == std::string::npos ? f : f.substr(at + 1);
}
}  // namespace

std::string nodeFingerprint(const Graph& g, const Node& n)
{
    // Two parts, kSettingsFrom between them (card NODEOPT, touchedRows): what computing it gave (how often it was
    // computed, whether it waits, its error, warnings and notes), then its own settings.
    std::string f = n.kind;
    const NodeState* s = g.state(n.id);
    if (s) f += "|r" + std::to_string(s->revision) + (s->dirty ? "d" : "") + "|e" + s->error;
    if (s)
        for (const std::string& w : s->warnings) f += "|w" + w;
    if (s)
        for (const std::string& w : s->notes) f += "|n" + w;
    f += kSettingsFrom;
    for (const auto& [port, data] : n.values) {
        f += "|v" + port + "=";
        for (size_t i = 0; i < data.size() && i < 50; ++i) f += toText(data[i]) + ";";
        f += "#" + std::to_string(data.size());
    }
    for (const Link& l : g.linksIntoNode(n.id)) f += "|l" + std::to_string(l.from) + "." + l.out + ">" + l.in;
    for (const auto& [port, bits] : n.inputMods) f += "|mi" + port + std::to_string(bits);
    for (const auto& [port, bits] : n.outputMods) f += "|mo" + port + std::to_string(bits);
    for (const auto& [key, text] : n.props) f += "|p" + key + "=" + text;
    f += std::string("|f") + (n.preview ? "p" : "") + (n.bypass ? "b" : "") + (n.frozen ? "z" : "");
    f += "|k" + std::to_string(n.refs.size());
    return f;
}

std::map<NodeId, std::string> graphFingerprints(const Graph& g)
{
    std::map<NodeId, std::string> out;
    for (const Node& n : g.nodes()) out[n.id] = nodeFingerprint(g, n);
    return out;
}

TouchedRows touchedRows(const std::map<NodeId, std::string>& before, const Graph& after, const std::vector<NodeId>& changed,
                        const std::vector<NodeId>& named, size_t allUpTo, size_t most)
{
    TouchedRows out;
    const std::set<NodeId> byName(named.begin(), named.end());
    std::set<NodeId> all(changed.begin(), changed.end());
    all.insert(byName.begin(), byName.end());
    if (all.size() <= allUpTo) {
        for (const Node& n : after.nodes())
            if (all.count(n.id)) out.listed.push_back(n.id);
        return out;
    }
    std::set<NodeId> feeds;  // nodes something takes an output of
    for (const Link& l : after.links()) feeds.insert(l.from);
    enum class What { Edited, Trouble, End, Quiet };
    std::vector<std::pair<NodeId, What>> what;
    size_t edited = 0;
    for (const Node& n : after.nodes()) {
        if (!all.count(n.id)) continue;
        const NodeState* s = after.state(n.id);
        const auto was = before.find(n.id);
        What w = What::Quiet;
        if (byName.count(n.id) || was == before.end() || settingsOf(was->second) != settingsOf(nodeFingerprint(after, n))) w = What::Edited;
        else if (s && (!s->error.empty() || !s->warnings.empty() || s->dirty)) w = What::Trouble;
        else if (!feeds.count(n.id)) w = What::End;
        what.push_back({n.id, w});
        if (w == What::Edited) ++edited;
    }
    size_t trouble = most;
    size_t ends = std::max<size_t>(edited < most ? most - edited : 0, 4);
    for (const auto& [id, w] : what) {
        if (w == What::Edited) out.listed.push_back(id);
        else if (w == What::Trouble && trouble > 0) out.listed.push_back(id), --trouble;
        else if (w == What::Trouble) out.troubled.push_back(id);
        else if (w == What::End && ends > 0) out.listed.push_back(id), --ends;
        else out.quiet.push_back(id);
    }
    return out;
}

StateRows stateRows(const Graph& g, size_t allUpTo, size_t most)
{
    StateRows out;
    std::set<NodeId> feeds, fed;  // nodes something takes an output of; nodes a link feeds
    for (const Link& l : g.links()) feeds.insert(l.from), fed.insert(l.to);
    std::set<NodeId> listed;
    size_t trouble = most, starts = most, ends = most;
    for (const Node& n : g.nodes()) {
        const NodeState* s = g.state(n.id);
        const bool troubled = s && (!s->error.empty() || !s->warnings.empty() || s->dirty);
        const bool start = !fed.count(n.id), end = !feeds.count(n.id);
        out.troubled += troubled;
        out.starts += start;
        out.ends += end;
        if (troubled && trouble > 0) listed.insert(n.id), --trouble;
        else if (start && starts > 0) listed.insert(n.id), --starts;
        else if (end && ends > 0) listed.insert(n.id), --ends;
    }
    const bool all = g.nodes().size() <= allUpTo;
    std::map<std::string, size_t> kinds;
    for (const Node& n : g.nodes()) {
        if (all || listed.count(n.id)) out.listed.push_back(n.id);
        else out.rest.push_back(n.id), ++kinds[n.kind];
    }
    out.kinds.assign(kinds.begin(), kinds.end());
    std::stable_sort(out.kinds.begin(), out.kinds.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    return out;
}

std::string idRanges(std::vector<NodeId> ids, size_t most)
{
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    std::string out;
    size_t ranges = 0;
    for (size_t i = 0; i < ids.size();) {
        size_t j = i;
        while (j + 1 < ids.size() && ids[j + 1] == ids[j] + 1) ++j;
        if (ranges++ >= most) return out + " ...";
        out += (out.empty() ? "" : ", ") + std::to_string(ids[i]) + (j > i ? "-" + std::to_string(ids[j]) : std::string());
        i = j + 1;
    }
    return out;
}

GraphChanges graphChanges(const std::map<NodeId, std::string>& before, const Graph& after)
{
    GraphChanges c;
    std::set<NodeId> now;
    for (const Node& n : after.nodes()) {
        now.insert(n.id);
        const auto it = before.find(n.id);
        if (it == before.end() || it->second != nodeFingerprint(after, n)) c.changed.push_back(n.id);
        else ++c.unchanged;
    }
    for (const auto& [id, text] : before)
        if (!now.count(id)) c.removed.push_back(id);
    return c;
}

}  // namespace dn::nodes
