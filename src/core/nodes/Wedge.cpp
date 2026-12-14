// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44E: wedging a node graph (Wedge.h).
#include "core/nodes/Wedge.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <random>
#include <set>
#include <sstream>

#include "core/Tr.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeCache.h"
#include "core/nodes/NodeFile.h"

namespace dn::nodes::wedge {

namespace fs = std::filesystem;

namespace {

std::string trim(std::string s)
{
    while (!s.empty() && std::isspace((unsigned char)s.front())) s.erase(s.begin());
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    return s;
}
std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}
bool readNumber(const std::string& t, double& v)
{
    const std::string s = trim(t);
    if (s.empty()) return false;
    char* end = nullptr;
    v = std::strtod(s.c_str(), &end);
    return end && *end == 0 && std::isfinite(v);
}

double roundFor(double v, const std::string& kind)
{
    if (kind == "boolean") return v > 0.5 ? 1 : 0;
    if (kind == "integer") return double(std::llround(v));
    return v;
}

std::optional<double> numberOfValue(const Value& v)
{
    if (const double* d = v.asNumber()) return std::isfinite(*d) ? std::optional<double>(*d) : std::nullopt;
    if (const long long* i = v.asInteger()) return double(*i);
    if (const bool* b = v.asBoolean()) return *b ? 1.0 : 0.0;
    if (const std::string* t = v.asText()) {
        double d = 0;
        if (readNumber(*t, d)) return d;
        return std::nullopt;
    }
    return std::nullopt;
}

std::string nodeLabel(const Graph& g, NodeId id)
{
    const Node* n = g.node(id);
    if (!n) return "#" + std::to_string(id);
    if (const std::string name = n->prop("name"); !name.empty()) return name;
    const NodeKind* k = g.kindOf(id);
    return (k ? k->name : n->kind) + " " + std::to_string(id);
}

// The parameter nodes upstream of the Parameters input, in link order (through Lists and anything that is not one).
void collect(const Graph& g, NodeId id, std::vector<NodeId>& out, std::set<NodeId>& seen, std::vector<std::string>* problems)
{
    if (!seen.insert(id).second) return;
    const Node* n = g.node(id);
    if (!n) return;
    if (isParameterKind(n->kind)) {
        if (g.linkInto(id, "Value")) {
            if (problems) problems->push_back(tr("%1 is fed by a link, so it is not a free parameter.", nodeLabel(g, id)));
            return;
        }
        out.push_back(id);
        return;
    }
    const NodeKind* k = g.kindOf(id);
    if (!k) return;
    for (const Port& p : k->inputs)
        for (const Link& l : g.linksInto(id, p.name)) collect(g, l.from, out, seen, problems);
}

double currentValue(const Graph& g, NodeId id)
{
    const Data d = g.inputData(id, "Value");
    if (d.empty()) return 0;
    return numberOfValue(d[0]).value_or(0);
}

std::mutex& memoryMutex()
{
    static std::mutex m;
    return m;
}
std::map<std::string, Variant>& memory()
{
    static std::map<std::string, Variant> m;
    return m;
}

std::string metricsText(const Spec& s)
{
    std::string t;
    for (const Metric& m : s.metrics) t += m.key() + ";";
    return t;
}

// A graph's content without canvas places and Wedge nodes, for keys (made once a run).
struct KeyMaker {
    Graph stripped;
    std::string tail;
    const Spec* spec = nullptr;
    KeyMaker(const Graph& g, const Spec& s) : spec(&s)
    {
        std::string why;
        readGraph(writeGraph(g, 0), stripped, &why);
        std::vector<NodeId> wedges;
        for (const Node& n : stripped.nodes())
            if (n.kind == kWedgeKind) wedges.push_back(n.id);
        for (NodeId id : wedges) stripped.remove(id);
        std::vector<NodeId> all;
        for (const Node& n : stripped.nodes()) all.push_back(n.id);
        for (NodeId id : all) stripped.move(id, 0, 0);
        tail = "\x1e" + metricsText(s) + "\x1e" + s.salt;
    }
    std::string key(const std::vector<double>& values)
    {
        setValues(stripped, *spec, values);
        return cacheKey(writeGraph(stripped, 0) + tail, {});
    }
};

}  // namespace

std::string summaryName(Summary s)
{
    switch (s) {
    case Summary::First: return "first";
    case Summary::Sum: return "sum";
    case Summary::Mean: return "mean";
    case Summary::Min: return "min";
    case Summary::Max: return "max";
    case Summary::Count: return "count";
    }
    return "first";
}

std::optional<Summary> summaryFromName(const std::string& t)
{
    const std::string s = lower(trim(t));
    if (s == "first" || s.empty()) return Summary::First;
    if (s == "sum" || s == "total") return Summary::Sum;
    if (s == "mean" || s == "average" || s == "avg" || s == "share" || s == "rate") return Summary::Mean;
    if (s == "min") return Summary::Min;
    if (s == "max") return Summary::Max;
    if (s == "count") return Summary::Count;
    return std::nullopt;
}

std::string Metric::key() const { return std::to_string(node) + "." + output; }

bool isParameterKind(const std::string& kind) { return kind == "slider" || kind == "number" || kind == "integer" || kind == "boolean"; }

std::vector<double> parseValues(const std::string& text, const std::string& kind, std::string* why)
{
    std::vector<double> out;
    auto bad = [&](const std::string& w) {
        if (why) *why = w;
        return std::vector<double>{};
    };
    std::string all = text;
    std::replace(all.begin(), all.end(), ';', ',');
    std::replace(all.begin(), all.end(), '\n', ',');
    std::stringstream ss(all);
    std::string part;
    while (std::getline(ss, part, ',')) {
        part = trim(part);
        if (part.empty()) continue;
        const std::string lp = lower(part);
        if (lp == "yes" || lp == "true" || lp == "on") {
            out.push_back(1);
            continue;
        }
        if (lp == "no" || lp == "false" || lp == "off") {
            out.push_back(0);
            continue;
        }
        const size_t dots = part.find("..");
        if (dots == std::string::npos) {
            double v = 0;
            if (!readNumber(part, v)) return bad(tr("\"%1\" is not a number (give values as 10, 20, 30 or a range 10..30:5).", part));
            out.push_back(v);
            continue;
        }
        double a = 0, b = 0;
        std::string rest = part.substr(dots + 2);
        if (!readNumber(part.substr(0, dots), a)) return bad(tr("\"%1\": the range's start is not a number.", part));
        int count = 0;
        double step = 0;
        if (const size_t c = rest.find(':'); c != std::string::npos) {
            double n = 0;
            if (!readNumber(rest.substr(c + 1), n) || n < 1 || n != std::floor(n)) return bad(tr("\"%1\": after ':' comes how many values (a whole number).", part));
            count = int(std::min(n, 1e7));
            rest = rest.substr(0, c);
        } else if (const size_t st = lower(rest).find("step"); st != std::string::npos) {
            if (!readNumber(rest.substr(st + 4), step) || !(step > 0)) return bad(tr("\"%1\": the step is a number above 0.", part));
            rest = rest.substr(0, st);
        }
        if (!readNumber(rest, b)) return bad(tr("\"%1\": the range's end is not a number.", part));
        if (count == 0 && step == 0) {
            if (kind == "integer" || kind == "boolean") step = 1;
            else return bad(tr("\"%1\": say how many values (10..30:5) or the step (10..30 step 5).", part));
        }
        if (step > 0) {
            const double span = std::fabs(b - a);
            const double n = std::floor(span / step + 1e-9) + 1;
            if (n > 10000) return bad(tr("\"%1\" gives more than 10,000 values.", part));
            const double dir = b >= a ? 1 : -1;
            for (int i = 0; i < int(n); ++i) out.push_back(a + dir * step * i);
        } else {
            if (count > 10000) return bad(tr("\"%1\" gives more than 10,000 values.", part));
            for (int i = 0; i < count; ++i) out.push_back(count == 1 ? a : a + (b - a) * double(i) / double(count - 1));
        }
        if (out.size() > 10000) return bad(tr("The values are more than 10,000."));
    }
    // Rounded to the kind; a value given twice is kept once (in the order first given).
    std::vector<double> kept;
    for (double v : out) {
        v = roundFor(v, kind);
        if (std::abs(v) < 1e-12) v = 0;
        if (std::find_if(kept.begin(), kept.end(), [&](double k) { return std::fabs(k - v) <= 1e-12 * std::max(1.0, std::fabs(v)); }) == kept.end())
            kept.push_back(v);
    }
    if (kept.size() > 10000) return bad(tr("The values are more than 10,000."));
    if (why) why->clear();
    return kept;
}

std::string numberText(double v)
{
    if (!std::isfinite(v)) return "-";
    char b[48];
    if (std::fabs(v - std::round(v)) < 1e-9 && std::fabs(v) < 1e15) std::snprintf(b, sizeof b, "%.0f", v);
    else if (std::fabs(v) >= 100) std::snprintf(b, sizeof b, "%.1f", v);
    else std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}

std::string valuesText(const std::vector<double>& values, const std::string& kind)
{
    std::string s;
    for (double v : values) {
        if (!s.empty()) s += ", ";
        if (kind == "boolean") s += v > 0.5 ? "yes" : "no";
        else {
            char b[48];
            std::snprintf(b, sizeof b, "%.10g", v);
            s += b;
        }
    }
    return s;
}

Spec readSpec(const Graph& g, NodeId wedge, std::vector<std::string>* problems)
{
    Spec s;
    s.wedge = wedge;
    const Node* w = g.node(wedge);
    if (!w || w->kind != kWedgeKind) {
        if (problems) problems->push_back(tr("Not a Wedge node."));
        return s;
    }
    std::vector<NodeId> ids;
    std::set<NodeId> seen{wedge};
    for (const Link& l : g.linksInto(wedge, "Parameters")) collect(g, l.from, ids, seen, problems);
    for (NodeId id : ids) {
        Param p;
        p.node = id;
        p.kind = g.node(id)->kind;
        p.label = nodeLabel(g, id);
        p.current = currentValue(g, id);
        p.text = w->prop("wedge.values." + std::to_string(id));
        if (!trim(p.text).empty()) {
            std::string why;
            p.values = parseValues(p.text, p.kind, &why);
            if (p.values.empty() && problems) problems->push_back(p.label + ": " + why);
        }
        // A slider's values stay between its Min and Max (it would keep them there itself).
        if (p.kind == "slider") {
            double lo = 0, hi = 10;
            if (const Data d = g.inputData(id, "Min"); !d.empty()) lo = numberOfValue(d[0]).value_or(0);
            if (const Data d = g.inputData(id, "Max"); !d.empty()) hi = numberOfValue(d[0]).value_or(10);
            if (lo > hi) std::swap(lo, hi);
            bool outside = false;
            for (double v : p.values) outside = outside || v < lo - 1e-12 || v > hi + 1e-12;
            if (outside && problems) problems->push_back(tr("%1: some values are outside its Min and Max (%2 to %3); the slider keeps them inside.", p.label, numberText(lo), numberText(hi)));
        }
        s.params.push_back(std::move(p));
    }
    for (const Link& l : g.linksInto(wedge, "Metrics")) {
        Metric m;
        m.node = l.from;
        m.output = l.out;
        const std::string props = w->prop("wedge.metric." + m.key());
        m.label = nodeLabel(g, l.from) + "." + l.out;
        std::stringstream ss(props);
        std::string part;
        while (std::getline(ss, part, ';')) {
            const size_t eq = part.find('=');
            if (eq == std::string::npos) continue;
            const std::string k = trim(part.substr(0, eq)), v = trim(part.substr(eq + 1));
            if (k == "summary") {
                if (auto su = summaryFromName(v)) m.summary = *su;
            } else if (k == "goal") m.maximize = lower(v) != "min";
            else if (k == "label" && !v.empty()) m.label = v;
        }
        s.metrics.push_back(std::move(m));
    }
    s.random = w->prop("wedge.mode") == "random";
    auto num = [&](const char* k, double fallback) {
        const std::string t = w->prop(k);
        double v = 0;
        return readNumber(t, v) ? v : fallback;
    };
    s.sample = std::clamp(int(num("wedge.sample", 20)), 1, 100000);
    s.seed = unsigned(std::clamp(num("wedge.seed", 1), 0.0, 4294967295.0));
    s.cap = std::clamp(int(num("wedge.cap", 200)), 1, 100000);
    s.salt = w->prop("wedge.salt");
    if (problems) {
        if (s.params.empty()) problems->push_back(tr("Link sliders, numbers, integers or toggles to the Wedge node's Parameters input."));
        if (s.metrics.empty()) problems->push_back(tr("Link the outputs to compare (numbers or yes/no) to the Wedge node's Metrics input."));
    }
    return s;
}

void writeSpecProps(Graph& g, const Spec& s)
{
    if (!g.node(s.wedge)) return;
    for (const Param& p : s.params) g.setProp(s.wedge, "wedge.values." + std::to_string(p.node), p.text, false);
    for (const Metric& m : s.metrics)
        g.setProp(s.wedge, "wedge.metric." + m.key(),
                  "summary=" + summaryName(m.summary) + ";goal=" + (m.maximize ? "max" : "min") + ";label=" + m.label, false);
    g.setProp(s.wedge, "wedge.mode", s.random ? "random" : "all", false);
    g.setProp(s.wedge, "wedge.sample", std::to_string(s.sample), false);
    g.setProp(s.wedge, "wedge.seed", std::to_string(s.seed), false);
    g.setProp(s.wedge, "wedge.cap", std::to_string(s.cap), false);
}

unsigned long long combinationCount(const Spec& s)
{
    unsigned long long n = 1;
    const unsigned long long limit = 1ull << 62;
    for (const Param& p : s.params) {
        const unsigned long long c = std::max<size_t>(1, p.values.size());
        if (n > limit / c) return limit;
        n *= c;
    }
    return n;
}

std::vector<double> combination(const Spec& s, unsigned long long index)
{
    std::vector<double> v(s.params.size());
    for (size_t i = s.params.size(); i-- > 0;) {
        const Param& p = s.params[i];
        if (p.values.empty()) {
            v[i] = p.current;
            continue;
        }
        const unsigned long long c = p.values.size();
        v[i] = p.values[size_t(index % c)];
        index /= c;
    }
    return v;
}

std::vector<unsigned long long> variantIndices(const Spec& s, bool* capped)
{
    const unsigned long long total = combinationCount(s);
    std::vector<unsigned long long> out;
    if (capped) *capped = false;
    if (!s.random) {
        const unsigned long long n = std::min<unsigned long long>(total, (unsigned long long)s.cap);
        if (capped) *capped = n < total;
        for (unsigned long long i = 0; i < n; ++i) out.push_back(i);
        return out;
    }
    unsigned long long want = std::min<unsigned long long>((unsigned long long)s.sample, total);
    if (want > (unsigned long long)s.cap) {
        want = (unsigned long long)s.cap;
        if (capped) *capped = true;
    }
    // Distinct indices from a 64-bit generator seeded by the seed alone: the same on every machine and run.
    std::mt19937_64 r(0x5eedULL * 1000003ULL + s.seed);
    if (total <= 200000) {
        // A partial shuffle of all the indices.
        std::vector<unsigned long long> all(static_cast<size_t>(total));
        for (unsigned long long i = 0; i < total; ++i) all[size_t(i)] = i;
        for (unsigned long long i = 0; i < want; ++i) {
            const unsigned long long j = i + r() % (total - i);
            std::swap(all[size_t(i)], all[size_t(j)]);
            out.push_back(all[size_t(i)]);
        }
    } else {
        std::set<unsigned long long> got;
        while (got.size() < want) got.insert(r() % total);
        out.assign(got.begin(), got.end());
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::optional<double> summarize(const Data& items, Summary s)
{
    if (s == Summary::Count) return double(items.size());
    std::vector<double> v;
    for (const Value& x : items)
        if (auto d = numberOfValue(x)) v.push_back(*d);
    if (v.empty()) return std::nullopt;
    switch (s) {
    case Summary::First: return v.front();
    case Summary::Sum: {
        double t = 0;
        for (double d : v) t += d;
        return t;
    }
    case Summary::Mean: {
        double t = 0;
        for (double d : v) t += d;
        return t / double(v.size());
    }
    case Summary::Min: return *std::min_element(v.begin(), v.end());
    case Summary::Max: return *std::max_element(v.begin(), v.end());
    case Summary::Count: break;
    }
    return std::nullopt;
}

void summarizeAll(const Spec& s, Variant& v)
{
    v.metrics.assign(s.metrics.size(), std::nullopt);
    for (size_t i = 0; i < s.metrics.size() && i < v.raw.size(); ++i) v.metrics[i] = summarize(v.raw[i], s.metrics[i].summary);
}

void setValues(Graph& g, const Spec& s, const std::vector<double>& values)
{
    for (size_t i = 0; i < s.params.size() && i < values.size(); ++i) {
        const Param& p = s.params[i];
        const Node* n = g.node(p.node);
        if (!n) continue;
        const double v = roundFor(values[i], p.kind);
        // Unchanged values are left alone (nothing downstream becomes dirty for them).
        if (const auto it = n->values.find("Value"); it != n->values.end() && it->second.size() == 1)
            if (auto cur = numberOfValue(it->second[0]); cur && *cur == v) {
                const bool sameType = (p.kind == "boolean" && it->second[0].asBoolean()) || (p.kind == "integer" && it->second[0].asInteger()) ||
                                      ((p.kind == "slider" || p.kind == "number") && it->second[0].asNumber());
                if (sameType) continue;
            }
        if (p.kind == "boolean") g.setValue(p.node, "Value", {Value::boolean(v > 0.5)});
        else if (p.kind == "integer") g.setValue(p.node, "Value", {Value::integer((long long)v)});
        else g.setValue(p.node, "Value", {Value::number(v)});
    }
}

std::string variantKey(const Graph& g, const Spec& s, const std::vector<double>& values)
{
    KeyMaker k(g, s);
    return k.key(values);
}

std::string variantFile(const std::string& key) { return (fs::path(cacheFolder()) / "wedge" / ("v_" + key + ".sfcache")).string(); }

bool readCached(const std::string& key, size_t metricCount, Variant& v)
{
    {
        std::lock_guard<std::mutex> lock(memoryMutex());
        if (const auto it = memory().find(key); it != memory().end() && it->second.raw.size() == metricCount) {
            const auto index = v.index;
            const auto values = v.values;
            v = it->second;
            v.index = index, v.values = values;
            v.cached = true, v.ms = 0;
            return true;
        }
    }
    std::vector<Tree> trees;
    std::string error;
    if (!readCacheFile(variantFile(key), key, trees, error) || trees.size() != metricCount + 2) return false;
    v.raw.clear();
    for (size_t i = 0; i < metricCount; ++i) v.raw.push_back(trees[i].flatten());
    v.shown.clear(), v.context.clear();
    for (const Value& x : trees[metricCount].flatten())
        if (const auto* gp = x.asGeometry(); gp && *gp) v.shown.push_back(*gp);
    for (const Value& x : trees[metricCount + 1].flatten())
        if (const auto* gp = x.asGeometry(); gp && *gp) v.context.push_back(*gp);
    v.key = key;
    v.cached = true, v.ms = 0;
    v.error.clear();
    std::lock_guard<std::mutex> lock(memoryMutex());
    memory()[key] = v;
    return true;
}

void writeCached(const Variant& v)
{
    if (v.key.empty() || !v.error.empty()) return;
    {
        std::lock_guard<std::mutex> lock(memoryMutex());
        memory()[v.key] = v;
    }
    std::vector<Tree> trees;
    for (const Data& d : v.raw) trees.push_back(Tree::list(d));
    Data shown, context;
    for (const auto& gp : v.shown) shown.push_back(Value::geometry(gp));
    for (const auto& gp : v.context) context.push_back(Value::geometry(gp));
    trees.push_back(Tree::list(shown));
    trees.push_back(Tree::list(context));
    std::error_code ec;
    fs::create_directories(fs::path(variantFile(v.key)).parent_path(), ec);
    std::string error;
    writeCacheFile(variantFile(v.key), v.key, trees, error);
}

void clearMemoryCache()
{
    std::lock_guard<std::mutex> lock(memoryMutex());
    memory().clear();
}

size_t memoryCacheSize()
{
    std::lock_guard<std::mutex> lock(memoryMutex());
    return memory().size();
}

RunStats run(Graph& copy, const Spec& s, const std::vector<unsigned long long>& indices, EvalContext& ctx, std::vector<Variant>& out,
             const std::function<void(size_t, const Variant&)>& done, const std::atomic<bool>* stop, bool useCache)
{
    RunStats st;
    const auto t0 = std::chrono::steady_clock::now();
    KeyMaker keys(copy, s);
    const std::vector<double> start = [&] {
        std::vector<double> v;
        for (const Param& p : s.params) v.push_back(currentValue(copy, p.node));
        return v;
    }();
    for (size_t k = 0; k < indices.size(); ++k) {
        if (stop && stop->load()) {
            st.stopped = true;
            break;
        }
        Variant v;
        v.index = indices[k];
        v.values = combination(s, v.index);
        v.key = keys.key(v.values);
        if (useCache && readCached(v.key, s.metrics.size(), v)) {
            summarizeAll(s, v);
            ++st.cached;
            out.push_back(v);
            if (done) done(k, out.back());
            continue;
        }
        const auto a = std::chrono::steady_clock::now();
        setValues(copy, s, v.values);
        Evaluator ev(copy);
        ev.runAll(ctx);
        if (ev.stopped() || (stop && stop->load())) {
            st.stopped = true;
            break;
        }
        v.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
        for (const Metric& m : s.metrics) {
            const NodeKind* kd = copy.kindOf(m.node);
            const NodeState* ns = copy.state(m.node);
            const int o = kd ? kd->outputIndex(m.output) : -1;
            v.raw.push_back(ns && o >= 0 && size_t(o) < ns->outputs.size() ? ns->outputs[size_t(o)] : Data{});
        }
        // The thumbnail's geometry: Show when linked, else every previewed node's (Context's nodes and Wedge nodes left out).
        const Data ctxData = copy.inputData(s.wedge, "Context");
        for (const Value& x : ctxData)
            if (const auto* gp = x.asGeometry(); gp && *gp) v.context.push_back(*gp);
        if (copy.linkInto(s.wedge, "Show")) {
            for (const Value& x : copy.inputData(s.wedge, "Show"))
                if (const auto* gp = x.asGeometry(); gp && *gp) v.shown.push_back(*gp);
        } else {
            std::set<NodeId> contextNodes;
            for (const Link& l : copy.linksInto(s.wedge, "Context")) contextNodes.insert(l.from);
            for (const Node& n : copy.nodes()) {
                if (!n.preview || n.kind == kWedgeKind || contextNodes.count(n.id)) continue;
                for (const auto& gp : copy.geometryOf(n.id))
                    if (gp) v.shown.push_back(gp);
            }
        }
        for (const Node& n : copy.nodes())
            if (const NodeState* ns = copy.state(n.id); ns && !ns->error.empty() && n.kind != kWedgeKind) {
                v.error = nodeLabel(copy, n.id) + ": " + ns->error;
                break;
            }
        summarizeAll(s, v);
        if (v.error.empty()) {
            ++st.computed;
            if (useCache) writeCached(v);
        } else ++st.failed;
        out.push_back(v);
        if (done) done(k, out.back());
    }
    // The copy back to the values it started with (a caller may keep computing on it).
    setValues(copy, s, start);
    st.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return st;
}

double estimateMs(const Graph& g, const Spec& s, const std::vector<unsigned long long>& indices, double* perVariant, int* uncached)
{
    std::set<NodeId> after;
    for (const Param& p : s.params) {
        after.insert(p.node);
        for (NodeId d : g.downstream(p.node)) after.insert(d);
    }
    double per = 0;
    for (NodeId id : after) {
        const Node* n = g.node(id);
        if (!n || n->kind == kWedgeKind) continue;
        if (const NodeState* ns = g.state(id)) per += ns->ms;
    }
    int todo = 0;
    if (!indices.empty()) {
        KeyMaker keys(g, s);
        for (unsigned long long i : indices) {
            const std::string k = keys.key(combination(s, i));
            bool have = false;
            {
                std::lock_guard<std::mutex> lock(memoryMutex());
                have = memory().count(k) > 0;
            }
            std::error_code ec;
            if (!have) have = fs::exists(variantFile(k), ec);
            todo += have ? 0 : 1;
        }
    }
    if (perVariant) *perVariant = per;
    if (uncached) *uncached = todo;
    return per * todo;
}

std::vector<int> bestPerMetric(const Spec& s, const std::vector<Variant>& variants)
{
    std::vector<int> best(s.metrics.size(), -1);
    for (size_t m = 0; m < s.metrics.size(); ++m)
        for (size_t i = 0; i < variants.size(); ++i) {
            if (m >= variants[i].metrics.size() || !variants[i].metrics[m] || !variants[i].error.empty()) continue;
            const double v = *variants[i].metrics[m];
            if (best[m] < 0) {
                best[m] = int(i);
                continue;
            }
            const double b = *variants[size_t(best[m])].metrics[m];
            if (s.metrics[m].maximize ? v > b : v < b) best[m] = int(i);
        }
    return best;
}

bool apply(Graph& g, const Spec& s, const Variant& v, std::string* why)
{
    for (const Param& p : s.params)
        if (!g.node(p.node) || !isParameterKind(g.node(p.node)->kind)) {
            if (why) *why = tr("%1 is no longer in the graph.", p.label);
            return false;
        }
    if (v.values.size() != s.params.size()) {
        if (why) *why = tr("The parameters changed since this variant was computed.");
        return false;
    }
    setValues(g, s, v.values);
    g.setProp(s.wedge, "wedge.applied", std::to_string(v.index), false);
    return true;
}

namespace {
std::string csvCell(const std::string& t)
{
    if (t.find_first_of(",\"\n") == std::string::npos) return t;
    std::string q = "\"";
    for (char c : t) q += c == '"' ? std::string("\"\"") : std::string(1, c);
    return q + "\"";
}
std::string full(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.10g", v);
    return b;
}
}  // namespace

std::string csv(const Spec& s, const std::vector<Variant>& variants)
{
    std::string out = "variant";
    for (const Param& p : s.params) out += "," + csvCell(p.label);
    for (const Metric& m : s.metrics) out += "," + csvCell(m.label + " (" + summaryName(m.summary) + ")");
    out += ",best,cached,ms,error\n";
    const auto best = bestPerMetric(s, variants);
    for (size_t i = 0; i < variants.size(); ++i) {
        const Variant& v = variants[i];
        out += std::to_string(v.index + 1);
        for (size_t p = 0; p < s.params.size(); ++p) {
            const double x = p < v.values.size() ? v.values[p] : 0;
            out += "," + (s.params[p].kind == "boolean" ? std::string(x > 0.5 ? "yes" : "no") : full(x));
        }
        for (size_t m = 0; m < s.metrics.size(); ++m) out += "," + (m < v.metrics.size() && v.metrics[m] ? full(*v.metrics[m]) : std::string());
        std::string bestIn;
        for (size_t m = 0; m < best.size(); ++m)
            if (best[m] == int(i)) bestIn += (bestIn.empty() ? "" : "; ") + s.metrics[m].label;
        out += "," + csvCell(bestIn) + "," + (v.cached ? "yes" : "no") + "," + full(std::round(v.ms * 10) / 10) + "," + csvCell(v.error) + "\n";
    }
    return out;
}

namespace {
// UTF-8 characters of a label (a CJK character is one, not three bytes).
std::vector<std::string> glyphs(const std::string& s)
{
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
        out.push_back(s.substr(i, n));
        i += n;
    }
    return out;
}
// How wide a title line is, in Latin letters of the band's monospaced font (a CJK character about one and a half).
double titleWidth(const std::string& s)
{
    double w = 0;
    for (const std::string& g : glyphs(s)) w += g.size() >= 3 && static_cast<unsigned char>(g[0]) >= 0xE3 ? 1.5 : 1.0;
    return w;
}
// A turn's value carries a degree sign ("ROTATION 30°", "转 30°").
bool isAngle(const std::string& label)
{
    std::string low = label;
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    for (const char* k : {"rot", "angle", "turn", "twist", "deg", "\xE8\xBD\xAC", "\xE8\xA7\x92", "\xE6\x89\xAD"})  // 转 角 扭
        if (low.find(k) != std::string::npos) return true;
    return false;
}
}  // namespace

std::string variantTitle(const Spec& s, const Variant& v)
{
    // Card 46C (the user: full words when they fit, "高 18 · 转 30° · 退 12" / "H 18 · R 30° · S 12", not HEI ROT SET):
    // the labels in full when the line fits a tile's band (about 30 letters); else each label's first word; else each
    // its first letter (as many more as tell two labels apart).
    const size_t n = std::min(s.params.size(), v.values.size());
    std::vector<std::string> full(n), first(n);
    for (size_t p = 0; p < n; ++p) {
        std::string label = s.params[p].label;
        std::transform(label.begin(), label.end(), label.begin(), [](unsigned char c) { return char(std::toupper(c)); });
        full[p] = label;
        const size_t sp = label.find_first_of(" _-");
        first[p] = sp == std::string::npos || sp == 0 ? label : label.substr(0, sp);
    }
    // A label of several words goes by each word's first letter ("FLOOR HEIGHT" -> "FH"); one word by its first letters.
    std::vector<std::string> word(n);
    for (size_t p = 0; p < n; ++p) {
        std::string w;
        bool start = true;
        for (const std::string& c : glyphs(full[p])) {
            const bool gap = c == " " || c == "_" || c == "-";
            if (!gap && start) w += c;
            start = gap;
        }
        word[p] = glyphs(w).size() > 1 ? w : first[p];
    }
    std::vector<std::string> initial(n);
    for (size_t p = 0; p < n; ++p) {
        if (word[p] != first[p]) {
            initial[p] = word[p];
            continue;
        }
        const std::vector<std::string> g = glyphs(first[p]);
        size_t keep = 1;
        for (size_t q = 0; q < n; ++q) {
            if (q == p) continue;
            const std::vector<std::string> h = glyphs(first[q]);
            size_t same = 0;
            while (same < g.size() && same < h.size() && g[same] == h[same]) ++same;
            if (same >= keep && same < g.size()) keep = same + 1;
        }
        for (size_t k = 0; k < std::min(keep, g.size()); ++k) initial[p] += g[k];
    }
    auto line = [&](const std::vector<std::string>& labels) {
        std::string t;
        for (size_t p = 0; p < n; ++p) {
            if (!t.empty()) t += " \xC2\xB7 ";  // " · "
            const bool yesNo = s.params[p].kind == "boolean";
            t += labels[p] + " " + (yesNo ? std::string(v.values[p] > 0.5 ? "YES" : "NO") : numberText(v.values[p]));
            if (!yesNo && isAngle(s.params[p].label)) t += "\xC2\xB0";  // °
        }
        return t;
    };
    const bool firstTell = std::set<std::string>(first.begin(), first.end()).size() == n;  // first words tell them apart
    for (const auto* labels : {&full, &first}) {
        if (labels == &first && !firstTell) continue;
        const std::string t = line(*labels);
        if (titleWidth(t) <= 30) return t;
    }
    return line(initial);
}

std::string variantTitleFull(const Spec& s, const Variant& v)
{
    std::string t;
    for (size_t p = 0; p < s.params.size() && p < v.values.size(); ++p) {
        if (!t.empty()) t += "  ";
        std::string label = s.params[p].label;
        std::transform(label.begin(), label.end(), label.begin(), [](unsigned char c) { return char(std::toupper(c)); });
        t += label + " " + (s.params[p].kind == "boolean" ? std::string(v.values[p] > 0.5 ? "YES" : "NO") : numberText(v.values[p]));
    }
    return t;
}

std::string variantCaption(const Spec& s, const Variant& v, const std::vector<int>& best, int self)
{
    if (!v.error.empty()) return "error: " + v.error.substr(0, 60);
    std::string c;
    for (size_t m = 0; m < s.metrics.size(); ++m) {
        if (!c.empty()) c += "  ·  ";
        const auto x = m < v.metrics.size() ? v.metrics[m] : std::nullopt;
        // A share of yes/no (a pass rate) as a percentage.
        bool share = s.metrics[m].summary == Summary::Mean && m < v.raw.size() && !v.raw[m].empty();
        if (share)
            for (const Value& it : v.raw[m]) share = share && it.asBoolean();
        char pc[32];
        if (x && share) std::snprintf(pc, sizeof pc, "%.0f%%", *x * 100);
        c += s.metrics[m].label + " " + (x ? (share ? std::string(pc) : numberText(*x)) : std::string("-"));
        if (m < best.size() && best[m] == self) c += " ▲";
    }
    return c;
}

DiagramSheet sheet(const Spec& s, const std::vector<Variant>& variants, const SheetOptions& o)
{
    DiagramRequest req;
    req.style = o.style;
    req.metersPerUnit = o.metersPerUnit;
    const auto best = bestPerMetric(s, variants);
    for (size_t i = 0; i < variants.size(); ++i) {
        const Variant& v = variants[i];
        DiagramStep step;
        step.number = int(v.index + 1);
        step.title = variantTitle(s, v);
        // Ties with the best are marked too (several variants at 100 %).
        std::vector<int> mine(best.size(), -1);
        for (size_t m = 0; m < best.size(); ++m)
            if (best[m] >= 0 && m < v.metrics.size() && v.metrics[m] && v.error.empty() && *v.metrics[m] == *variants[size_t(best[m])].metrics[m]) mine[m] = int(i);
        step.caption = variantCaption(s, v, mine, int(i));
        step.legend = false;
        for (const auto& gp : v.context) step.objects.push_back(DiagramObject{gp, "context", "", "", 0, ""});
        for (const auto& gp : v.shown) step.objects.push_back(DiagramObject{gp, "", "", "", 0, ""});
        req.steps.push_back(std::move(step));
    }
    int cols = o.columns;
    if (cols <= 0) cols = std::clamp(int(std::ceil(std::sqrt(double(std::max<size_t>(1, variants.size()))))), 1, 6);
    req.columns = cols;
    return buildDiagram(req);
}

}  // namespace dn::nodes::wedge
