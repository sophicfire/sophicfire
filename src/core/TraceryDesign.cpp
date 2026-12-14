// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47C: tracery designs in a document (core/TraceryDesign.h).
#include "core/TraceryDesign.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include "core/Document.h"
#include "core/History.h"
#include "core/LayerNames.h"

namespace dn::tracery {

namespace {

std::string num(double v)
{
    if (std::fabs(v) < 5e-13) v = 0;
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.12g", v);
    return buf;
}

std::string userString(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

void setStrings(Document& doc, ObjectId id, const std::vector<std::pair<std::string, std::string>>& add)
{
    const Object* o = doc.find(id);
    if (!o) return;
    auto s = o->userStrings;
    for (const auto& [k, v] : add) {
        bool found = false;
        for (auto& [k2, v2] : s)
            if (k2 == k) v2 = v, found = true;
        if (!found) s.emplace_back(k, v);
    }
    if (s != o->userStrings) doc.setObjectUserStrings(id, s);
}

std::string signature(const Graph& g)
{
    std::string s = toText(g);
    for (const ON_3dVector& v : {ON_3dVector(g.plane.origin), g.plane.xaxis, g.plane.yaxis}) s += "|" + num(v.x) + "," + num(v.y) + "," + num(v.z);
    return s;
}

std::string syncText(const std::map<std::string, double>& values)
{
    std::string s;
    for (const auto& [k, v] : values) s += (s.empty() ? "" : ";") + k + "=" + num(v);
    return s;
}

std::map<std::string, double> readSync(const std::string& text)
{
    std::map<std::string, double> out;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find(';', at);
        if (end == std::string::npos) end = text.size();
        const std::string part = text.substr(at, end - at);
        const size_t eq = part.find('=');
        if (eq != std::string::npos) {
            try {
                out[part.substr(0, eq)] = std::stod(part.substr(eq + 1));
            } catch (...) {
            }
        }
        at = end + 1;
    }
    return out;
}

double rootValue(const Graph& g, const std::string& name, double fallback)
{
    const Item* it = g.item(name);
    if (!it || it->op != "number" || it->args.empty()) return fallback;
    try {
        return std::stod(it->args[0]);
    } catch (...) {
        return fallback;
    }
}

int findChild(const Document& doc, const std::string& name, int parent)
{
    const auto& L = doc.layers();
    for (size_t i = 0; i < L.size(); ++i)
        if (L[i].parent == parent && L[i].name == name) return int(i);
    return -1;
}

void moveConstruction(Document& doc, const std::string& graph, const DesignLayers& layers)
{
    for (const auto& [id, key] : productObjects(doc, graph)) {
        const std::string base = key.substr(0, key.find_first_of("#/~"));
        const Object* o = doc.find(id);
        if (o && isConstruction(base) && o->layer == layers.skeleton && layers.construction >= 0) doc.setObjectLayer(id, layers.construction);
    }
}

ON_Plane planeOf(const HistoryRecord& h)
{
    const ON_3dPoint o = h.point("origin", ON_3dPoint::Origin), x = h.point("xaxis", ON_3dPoint(1, 0, 0)), y = h.point("yaxis", ON_3dPoint(0, 1, 0));
    ON_Plane p(o, ON_3dVector(x), ON_3dVector(y));
    return p.IsValid() ? p : ON_xy_plane;
}

// History (docs/commands/history.md): the bars again from the Tracery command's options (the steps written afresh;
// the step end hook then brings the design's own graph, with any edits of its steps, into line).
std::vector<std::unique_ptr<ON_Geometry>> traceryAgain(const HistoryRecord& h, const std::vector<const ON_Geometry*>&, double tol, std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    MotifSpec s;
    for (const auto& [k, v] : h.values) setSpecValue(s, k, v);
    auto g = motifGraph(s, "TraceryAgain", &why);
    if (!g) return out;
    g->plane = planeOf(h);
    const Evaluation e = evaluate(*g);
    if (auto b = makeBars(*g, e, tol, why)) out.push_back(std::move(b));
    return out;
}

[[maybe_unused]] const bool kHooked = [] {
    registerHistoryBuild("Tracery", traceryAgain);
    addStepEndHook([](Document& doc) { followDesigns(doc); }, StepPass::TraceryDesign);
    return true;
}();

}  // namespace

std::map<std::string, double> historyValues(const MotifSpec& s)
{
    std::map<std::string, double> m;
    for (const auto& [k, v] : specValues(s)) m[k] = v;
    return m;
}

DesignLayers designLayers(Document& doc)
{
    DesignLayers d;
    int top = findChild(doc, "Tracery", -1);
    if (top < 0) {
        Layer l;
        l.name = "Tracery";
        l.color = ON_Color(96, 84, 70);
        top = doc.addLayer(l);
    }
    if (top < 0) return d;
    int dashed = -1;
    for (size_t i = 0; i < doc.linetypes().size(); ++i) {
        ON_wString n = doc.linetypes()[i].Name();
        if (n.EqualOrdinal(L"Dashed", true)) dashed = int(i);
    }
    auto child = [&](const char* name, ON_Color c, int linetype) {
        int i = findChild(doc, name, top);
        if (i >= 0) return i;
        Layer l;
        l.name = name;
        l.color = c;
        l.parent = top;
        l.linetype = linetype;
        return doc.addLayer(l);
    };
    d.construction = child("Construction", ON_Color(150, 146, 138), dashed);
    d.skeleton = child("Skeleton", ON_Color(168, 58, 40), -1);
    d.bars = child("Bars", ON_Color(112, 96, 76), -1);
    return d;
}

std::string nextDesignName(const Document& doc)
{
    const auto names = graphNames(doc);
    for (int i = 1;; ++i) {
        const std::string n = "Tracery" + std::to_string(i);
        if (std::find(names.begin(), names.end(), n) == names.end()) return n;
    }
}

std::unique_ptr<ON_Brep> makeBars(const Graph& g, const Evaluation& e, double tol, std::string& why, BarRegions* regions)
{
    const double w = rootValue(g, "w", 6), depth = rootValue(g, "depth", 0);
    const int layers = int(std::lround(rootValue(g, "layers", 1)));
    BarRegions r = trimBars(skeletonOf(e), w, layers);
    std::unique_ptr<ON_Brep> b;
    if (r.ok()) b = barsBrep(g, r, depth, tol, why);
    else why = r.why;
    if (regions) *regions = std::move(r);
    return b;
}

ObjectId barsOf(const Document& doc, const std::string& graph)
{
    for (const Object& o : doc.objects())
        if (userString(o, kBarsKey) == graph) return o.id;
    return 0;
}

std::vector<std::string> designNames(const Document& doc)
{
    std::vector<std::string> out;
    for (const Object& o : doc.objects())
        if (const std::string g = userString(o, kBarsKey); !g.empty()) out.push_back(g);
    return out;
}

DesignResult addDesign(Document& doc, Graph g, const std::string& step, bool recordHist)
{
    DesignResult res;
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    const DesignLayers layers = designLayers(doc);
    res.apply = applyGraph(doc, std::move(g), step, layers.skeleton);
    const Graph& kept = res.apply.graph;
    moveConstruction(doc, kept.name, layers);
    std::string why;
    auto b = makeBars(kept, res.apply.eval, doc.absoluteTolerance(), why, &res.regions);
    const auto spec = specOf(kept);
    if (b) {
        res.bars = doc.add(*b, layers.bars);
        if (res.bars) {
            const auto values = spec ? historyValues(*spec) : std::map<std::string, double>{};
            setStrings(doc, res.bars,
                       {{kBarsKey, kept.name}, {kBarsSigKey, signature(kept)}, {kBarsSyncKey, syncText(values)},
                        {kBarsStructKey, spec ? structureKey(*spec) : std::string()}});
            if (recordHist && spec) {
                HistoryRecord h;
                h.command = "Tracery";
                h.values = values;
                h.points = {{"origin", kept.plane.origin}, {"xaxis", ON_3dPoint(kept.plane.xaxis)}, {"yaxis", ON_3dPoint(kept.plane.yaxis)}};
                recordHistory(doc, {res.bars}, {}, h);
            }
        }
    }
    if (own) doc.endUndo();
    res.ok = res.bars != 0;
    int openings = 0;
    if (!res.regions.openings.empty()) openings = int(res.regions.openings[0].size());
    res.summary = res.apply.summary;
    if (res.ok) {
        res.summary += " Bars: " + std::to_string(openings) + " openings";
        if (res.regions.vanished) res.summary += " (" + std::to_string(res.regions.vanished) + " too small for the bar left solid)";
        res.summary += rootValue(kept, "depth", 0) > 0 ? ", extruded." : ", flat.";
    } else
        res.summary += " The bars could not be made: " + why + ".";
    return res;
}

bool changeDesign(Document& doc, const std::string& name, const MotifSpec& s, const std::string& step, std::string& why)
{
    auto g = loadGraph(doc, name, &why);
    const auto old = g ? specOf(*g) : std::nullopt;
    if (!old) return false;
    if (structureKey(s) != structureKey(*old)) {
        auto ng = motifGraph(s, name, &why);
        if (!ng) return false;
        ng->plane = g->plane;
        ng->last = g->last;
        g = std::move(ng);
    } else
        for (const auto& [r, v] : specRoots(s))
            if (std::fabs(rootValue(*g, r, v + 1) - v) > 1e-12) setRoot(*g, r, num(v));
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    const DesignLayers layers = designLayers(doc);
    applyGraph(doc, *g, step, layers.skeleton);
    moveConstruction(doc, name, layers);
    if (own) doc.endUndo();
    return true;
}

std::vector<std::string> followDesigns(Document& doc)
{
    std::vector<std::string> said;
    if (graphNames(doc).empty()) return said;
    std::vector<std::pair<ObjectId, std::string>> designs;
    for (const Object& o : doc.objects())
        if (const std::string g = userString(o, kBarsKey); !g.empty()) designs.emplace_back(o.id, g);
    for (const auto& [id, name] : designs) {
        auto loaded = loadGraph(doc, name);
        if (!loaded) continue;
        Graph g = *loaded;
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        auto spec = specOf(g);
        bool changed = false;
        // the history values changed since the graph took them (set_history_value): the graph follows
        if (const HistoryRecord* rec = historyOf(*o); rec && spec) {
            const auto sync = readSync(userString(*o, kBarsSyncKey));
            MotifSpec s2 = *spec;
            bool any = false;
            for (const auto& [k, v] : rec->values) {
                auto it = sync.find(k);
                if (it != sync.end() && std::fabs(it->second - v) <= 1e-12) continue;
                any = setSpecValue(s2, k, v) || any;
            }
            if (any && checkSpec(s2).empty()) {
                if (structureKey(s2) != structureKey(*spec)) {
                    if (auto ng = motifGraph(s2, name)) {
                        ng->plane = g.plane;
                        ng->last = g.last;
                        g = *ng;
                    }
                } else
                    for (const auto& [r, v] : specRoots(s2))
                        if (std::fabs(rootValue(g, r, v + 1) - v) > 1e-12) setRoot(g, r, num(v));
                spec = s2;
                changed = true;
            }
        }
        // a structural root changed by hand (TraceryGraph set motif 3): the steps written again
        if (spec && !changed && userString(*o, kBarsStructKey) != structureKey(*spec) && checkSpec(*spec).empty()) {
            if (auto ng = motifGraph(*spec, name)) {
                ng->plane = g.plane;
                ng->last = g.last;
                g = *ng;
                changed = true;
            }
        }
        if (changed) {
            const DesignLayers layers = designLayers(doc);
            const ApplyResult r = applyGraph(doc, g, "Tracery", layers.skeleton);
            moveConstruction(doc, name, layers);
            g = r.graph;
        }
        const std::string sig = signature(g);
        o = doc.find(id);
        if (!o || userString(*o, kBarsSigKey) == sig) continue;
        std::string why;
        BarRegions regions;
        auto b = makeBars(g, evaluate(g), doc.absoluteTolerance(), why, &regions);
        if (!b) {
            said.push_back(name + ": the bars could not be made again (" + why + "); they keep their last shape.");
            stepMessage(said.back());
            continue;
        }
        const auto values = spec ? historyValues(*spec) : std::map<std::string, double>{};
        carryHistory(*b, *o->geometry, values);
        doc.replace(id, *b);
        setStrings(doc, id,
                   {{kBarsSigKey, sig}, {kBarsSyncKey, syncText(values)}, {kBarsStructKey, spec ? structureKey(*spec) : std::string()}});
        said.push_back(name + ": bars made again (" + std::to_string(regions.openings.empty() ? 0 : regions.openings[0].size()) + " openings).");
    }
    return said;
}

}  // namespace dn::tracery
