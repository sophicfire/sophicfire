// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 34E (docs/commands/ai_freeform.md): the graph's results measured, before and after a change.
#include "core/nodes/GraphMeasure.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <sstream>

#include "core/BoundingBox.h"  // card 46D: tight boxes for polysurfaces
#include "core/Measure.h"
#include "core/SoftEdit.h"  // curveLength
#include "core/nodes/NodeKinds.h"

namespace dn::nodes {

namespace {

// Areas are exact integrals: for very many items only the first ones are measured (said in the line).
constexpr int kAreaItems = 3000;
// Card 46D: a polysurface's own box can be far too big (a Boolean's faces keep the cutter's untrimmed surfaces: a 20 m
// courtyard block answered "extent ... x 22000"); the first this many are measured from their edges and trimmed faces.
constexpr int kTightItems = 3000;

// Six significant digits, written out in full (4480000, not 4.48e+06) unless very large or small.
std::string num(double v)
{
    if (std::abs(v) < 1e-9) v = 0;
    std::ostringstream s;
    const double a = std::abs(v);
    if (a == 0 || (a >= 1e-3 && a < 1e12)) {
        const int decimals = a == 0 ? 0 : std::max(0, 5 - int(std::floor(std::log10(a))));
        s.setf(std::ios::fixed);
        s.precision(decimals);
        s << v;
        std::string t = s.str();
        if (t.find('.') != std::string::npos) {
            while (!t.empty() && t.back() == '0') t.pop_back();
            if (!t.empty() && t.back() == '.') t.pop_back();
        }
        return t == "-0" ? "0" : t;
    }
    s.precision(6);
    s << v;
    return s.str();
}

std::string range(double lo, double hi) { return std::abs(hi - lo) <= 1e-9 * std::max(1.0, std::abs(hi)) ? num(lo) : num(lo) + ".." + num(hi); }

bool near(double a, double b) { return std::abs(a - b) <= 1e-9 * std::max({1.0, std::abs(a), std::abs(b)}); }

std::string labelOf(const Graph& g, NodeId id, const std::string& out)
{
    const Node* n = g.node(id);
    const std::string name = n ? n->prop("name") : std::string();
    return (name.empty() ? std::to_string(id) : name) + "." + out;
}

void widen(double v, double& lo, double& hi, bool& any)
{
    if (!any) lo = hi = v, any = true;
    else lo = std::min(lo, v), hi = std::max(hi, v);
}

std::string extent(const ON_BoundingBox& b)
{
    if (!b.IsValid()) return "none";
    const ON_3dVector d = b.Diagonal();
    return num(d.x) + " x " + num(d.y) + " x " + num(d.z);
}

bool sameBox(const ON_BoundingBox& a, const ON_BoundingBox& b)
{
    if (a.IsValid() != b.IsValid()) return false;
    if (!a.IsValid()) return true;
    const double s = std::max({1.0, a.Diagonal().Length(), b.Diagonal().Length()});
    return a.m_min.DistanceTo(b.m_min) <= 1e-9 * s && a.m_max.DistanceTo(b.m_max) <= 1e-9 * s;
}

}  // namespace

std::vector<std::pair<NodeId, std::string>> watchedOutputs(const Graph& g, size_t max)
{
    std::vector<std::pair<NodeId, std::string>> out;
    for (const Node& n : g.nodes()) {
        const auto it = n.props.find("watch");
        if (it == n.props.end() || it->second.empty()) continue;
        const NodeKind* k = findKind(n.kind);
        if (!k) continue;
        const std::string list = "," + it->second + ",";
        for (const Port& p : k->outputs)
            if (it->second == "*" || list.find("," + p.name + ",") != std::string::npos) out.emplace_back(n.id, p.name);
    }
    if (!out.empty()) return out;
    // None marked: the last nodes' outputs that hold anything.
    std::set<NodeId> feeding;
    for (const Link& l : g.links()) feeding.insert(l.from);
    for (const Node& n : g.nodes()) {
        if (feeding.count(n.id) || !n.preview || n.prop("display.template") == "1") continue;  // card 44F: a template is not an output
        const NodeKind* k = findKind(n.kind);
        const NodeState* s = g.state(n.id);
        if (!k || !s) continue;
        for (size_t i = 0; i < k->outputs.size() && i < s->outputs.size(); ++i)
            if (!s->outputs[i].empty() && out.size() < max) out.emplace_back(n.id, k->outputs[i].name);
    }
    return out;
}

OutputMeasure measureOutput(const Graph& g, NodeId node, const std::string& output)
{
    OutputMeasure m;
    m.node = node;
    m.output = output;
    m.label = labelOf(g, node, output);
    const NodeKind* k = g.kindOf(node);
    const NodeState* s = g.state(node);
    const int o = k ? k->outputIndex(output) : -1;
    if (!s || o < 0 || size_t(o) >= s->outputs.size()) {
        m.computed = false;
        return m;
    }
    if (!s->error.empty()) m.error = s->error;
    if (s->dirty) m.computed = false;
    bool anySize = false, anyNum = false, anyArea = false, anyLen = false;
    int areas = 0, tight = 0;
    double numTotal = 0, areaTotal = 0, lenTotal = 0;
    for (const Value& v : s->outputs[size_t(o)]) {
        if (const double* d = v.asNumber()) {
            ++m.count, widen(*d, m.lo, m.hi, anyNum), numTotal += *d;
            continue;
        }
        if (const long long* i = v.asInteger()) {
            ++m.count, widen(double(*i), m.lo, m.hi, anyNum), numTotal += double(*i);
            continue;
        }
        if (const ON_3dPoint* p = v.asPoint()) {
            ++m.count, ++m.geometry;
            m.box.Set(*p, true);
            continue;
        }
        const Value::Geometry* gp = v.asGeometry();
        if (!gp || !*gp) {
            if (!v.asText() || !v.asText()->empty()) ++m.count;  // an empty item (a run that gave nothing) is not counted
            continue;
        }
        const ON_Geometry& geo = **gp;
        ++m.count, ++m.geometry;
        ON_BoundingBox b = geo.BoundingBox();
        if (ON_Brep::Cast(&geo) && tight < kTightItems) {  // card 46D
            ++tight;
            const ON_BoundingBox t = tightBoxIn({&geo}, ON_Plane::World_xy);
            if (t.IsValid()) b = t;
        }
        if (b.IsValid()) {
            m.box.Union(b);
            const ON_3dVector d = b.Diagonal();
            widen(std::max({d.x, d.y, d.z}), m.lo, m.hi, anySize);
        }
        if (const ON_Curve* c = ON_Curve::Cast(&geo)) {
            double len = 0;
            len = curveLength(*c);
            widen(len, m.lengthLo, m.lengthHi, anyLen), lenTotal += len;
            continue;
        }
        if (areas >= kAreaItems) continue;
        double area = -1;
        if (const ON_Mesh* mesh = ON_Mesh::Cast(&geo)) area = meshArea(*mesh);
        else if (const ON_Brep* br = ON_Brep::Cast(&geo)) area = brepAreaQuick(*br);
        else if (const ON_Surface* sf = ON_Surface::Cast(&geo)) {
            ON_Brep tmp;  // an extrusion too (it is a surface)
            if (sf->BrepForm(&tmp)) area = brepAreaQuick(tmp);
        }
        if (area >= 0) ++areas, widen(area, m.areaLo, m.areaHi, anyArea), areaTotal += area;
    }
    m.numbers = anyNum && m.geometry == 0;
    m.total = m.numbers ? numTotal : anyArea ? areaTotal : lenTotal;
    return m;
}

std::vector<OutputMeasure> measureWatched(const Graph& g)
{
    std::vector<OutputMeasure> out;
    for (const auto& [id, port] : watchedOutputs(g)) out.push_back(measureOutput(g, id, port));
    return out;
}

std::string measureText(const OutputMeasure& m)
{
    std::string s = m.label + ": ";
    if (!m.error.empty()) return s + "error: " + m.error;
    if (!m.computed) return s + "not computed";
    s += std::to_string(m.count) + (m.count == 1 ? " item" : " items");
    if (m.numbers) return m.count == 1 ? s + ", value " + num(m.lo) : s + ", values " + range(m.lo, m.hi) + ", sum " + num(m.total);
    if (m.geometry == 0) return s;
    if (m.hi > 0) s += ", largest side " + range(m.lo, m.hi);
    if (m.areaHi > 0) s += ", area " + range(m.areaLo, m.areaHi) + " (total " + num(m.total) + ")";
    else if (m.lengthHi > 0) s += ", length " + range(m.lengthLo, m.lengthHi) + " (total " + num(m.total) + ")";
    s += ", extent " + extent(m.box);
    return s;
}

bool measuresDiffer(const OutputMeasure& a, const OutputMeasure& b)
{
    return a.count != b.count || a.geometry != b.geometry || a.error != b.error || a.computed != b.computed || !near(a.lo, b.lo) ||
           !near(a.hi, b.hi) || !near(a.areaLo, b.areaLo) || !near(a.areaHi, b.areaHi) || !near(a.lengthLo, b.lengthLo) ||
           !near(a.lengthHi, b.lengthHi) || !near(a.total, b.total) || !sameBox(a.box, b.box);
}

std::string changeText(const OutputMeasure& a, const OutputMeasure& b)
{
    if (!measuresDiffer(a, b)) return b.label + ": unchanged (" + measureText(b).substr(b.label.size() + 2) + ")";
    if (!b.error.empty()) return b.label + ": now fails: " + b.error;
    if (!b.computed) return b.label + ": not computed";
    if (!a.computed || !a.error.empty()) return b.label + ": " + measureText(b).substr(b.label.size() + 2) + " (before: " + (a.error.empty() ? "not computed" : "error") + ")";
    if (b.numbers && a.count == 1 && b.count == 1) return b.label + ": value " + num(a.lo) + " -> " + num(b.lo);
    std::vector<std::string> parts;
    parts.push_back(a.count == b.count ? std::to_string(b.count) + " items (same count)" : std::to_string(a.count) + " -> " + std::to_string(b.count) + " items");
    auto pair = [&](const char* what, double alo, double ahi, double blo, double bhi) {
        if (ahi <= 0 && bhi <= 0) return;
        if (near(alo, blo) && near(ahi, bhi)) parts.push_back(std::string(what) + " " + range(blo, bhi) + " (same)");
        else parts.push_back(std::string(what) + " " + range(alo, ahi) + " -> " + range(blo, bhi));
    };
    if (b.numbers) {
        if (near(a.lo, b.lo) && near(a.hi, b.hi)) parts.push_back("values " + range(b.lo, b.hi) + " (same)");
        else parts.push_back("values " + range(a.lo, a.hi) + " -> " + range(b.lo, b.hi));
        if (!near(a.total, b.total)) parts.push_back("sum " + num(a.total) + " -> " + num(b.total));
    } else {
        pair("largest side", a.lo, a.hi, b.lo, b.hi);
        pair("area", a.areaLo, a.areaHi, b.areaLo, b.areaHi);
        pair("length", a.lengthLo, a.lengthHi, b.lengthLo, b.lengthHi);
        if (!near(a.total, b.total) && (b.areaHi > 0 || b.lengthHi > 0)) parts.push_back("total " + num(a.total) + " -> " + num(b.total));
        if (!sameBox(a.box, b.box)) parts.push_back("extent " + extent(a.box) + " -> " + extent(b.box));
    }
    std::string s = b.label + ": ";
    for (size_t i = 0; i < parts.size(); ++i) s += (i ? "; " : "") + parts[i];
    return s;
}

std::vector<std::string> changeLines(const std::vector<OutputMeasure>& before, const std::vector<OutputMeasure>& after, const Graph* now)
{
    std::vector<std::string> out;
    for (const OutputMeasure& b : after) {
        const auto it = std::find_if(before.begin(), before.end(), [&](const OutputMeasure& a) { return a.node == b.node && a.output == b.output; });
        out.push_back(it == before.end() ? b.label + ": new: " + measureText(b).substr(b.label.size() + 2) : changeText(*it, b));
    }
    for (const OutputMeasure& a : before)
        if (std::none_of(after.begin(), after.end(), [&](const OutputMeasure& b) { return a.node == b.node && a.output == b.output; }))
        {
            // Card 44F: an output no longer among the last nodes (a node now takes from it) is measured again: unchanged ones
            // are left out, changed ones said as changes; only a node taken away is "removed".
            if (!now) {
                out.push_back(a.label + ": gone (no longer reported)");
                continue;
            }
            if (!now->node(a.node)) {
                out.push_back(a.label + ": removed (its node was deleted)");
                continue;
            }
            const OutputMeasure b = measureOutput(*now, a.node, a.output);
            if (measuresDiffer(a, b)) out.push_back(changeText(a, b));
        }
    return out;
}

}  // namespace dn::nodes
