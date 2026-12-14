// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72C: several objectives (NSGA-II), interactive breeding and the catalogue of solutions (Explore.h).
#include "core/nodes/Explore.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numeric>
#include <random>
#include <regex>
#include <set>

#include "opennurbs.h"
#include "opennurbs_zlib.h"  // the zlib opennurbs carries (z_ prefixed)
#include "core/Assets.h"
#include "core/SceneExport.h"
#include "core/Tr.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Json.h"

namespace dn::nodes::explore {

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

double uniform(std::mt19937_64& r) { return double(r() >> 11) * (1.0 / 9007199254740992.0); }
double normal(std::mt19937_64& r)
{
    const double u1 = std::max(1e-300, uniform(r)), u2 = uniform(r);
    return std::sqrt(-2 * std::log(u1)) * std::cos(2 * 3.14159265358979323846 * u2);
}
size_t below(std::mt19937_64& r, size_t n) { return n ? size_t(uniform(r) * double(n)) % n : 0; }

double rounded(double v, int decimals)
{
    if (decimals < 0) return v;
    const double f = std::pow(10.0, decimals);
    return std::round(v * f) / f;
}
void clampRound(std::vector<double>& g, const std::vector<evolve::Gene>& genes)
{
    for (size_t i = 0; i < g.size() && i < genes.size(); ++i) g[i] = rounded(std::clamp(g[i], genes[i].min, genes[i].max), genes[i].decimals);
}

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
std::vector<std::string> splitComma(const std::string& s)
{
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        const size_t c = s.find(',', start);
        out.push_back(trim(s.substr(start, c == std::string::npos ? std::string::npos : c - start)));
        if (c == std::string::npos) break;
        start = c + 1;
    }
    return out;
}
std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

Data linkData(const Graph& g, const Link& l)
{
    const NodeKind* k = g.kindOf(l.from);
    const NodeState* s = g.state(l.from);
    const int o = k ? k->outputIndex(l.out) : -1;
    return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : Data{};
}
std::vector<double> numbersOf(const Data& d)
{
    std::vector<double> v;
    for (const Value& x : d)
        if (const auto c = convert(x, Type::Number)) v.push_back(*c->asNumber());
    return v;
}
// A link's source said in a word: its name, else its output's name unless that is a generic one, else its kind's name.
std::string sourceLabel(const Graph& g, const Link& l)
{
    const Node* n = g.node(l.from);
    if (!n) return l.out;
    if (const std::string nm = n->prop("name"); !nm.empty()) return nm;
    static const std::set<std::string> generic{"Result", "Value", "Number", "List", "Values", "Numbers", "Data", "Output", "Item"};
    if (!generic.count(l.out)) return l.out;
    const NodeKind* k = g.kindOf(l.from);
    return k ? k->name : l.out;
}
// Names for the numbers flowing into an input: per link, "<label>" or "<label> 1", "<label> 2" ...
std::vector<std::string> namesInto(const Graph& g, NodeId id, const char* input, const std::string& namesProp, size_t want)
{
    std::vector<std::string> names;
    for (const Link& l : g.linksInto(id, input)) {
        const size_t n = std::max<size_t>(1, numbersOf(linkData(g, l)).size());
        const std::string label = sourceLabel(g, l);
        for (size_t i = 0; i < n; ++i) names.push_back(n == 1 ? label : label + " " + std::to_string(i + 1));
    }
    if (const Node* nd = g.node(id); nd && !nd->prop(namesProp).empty()) {
        const auto given = splitComma(nd->prop(namesProp));
        for (size_t i = 0; i < given.size(); ++i) {
            if (given[i].empty()) continue;
            if (i < names.size()) names[i] = given[i];
            else names.push_back(given[i]);
        }
    }
    names.resize(want);
    std::set<std::string> seen;
    for (size_t i = 0; i < names.size(); ++i) {
        if (names[i].empty()) names[i] = (std::string(input) == "Fitness" ? "Objective " : "Metric ") + std::to_string(i + 1);
        std::string base = names[i];
        for (int k = 2; seen.count(lower(names[i])); ++k) names[i] = base + " " + std::to_string(k);
        seen.insert(lower(names[i]));
    }
    return names;
}

}  // namespace

// ---------------------------------------------------------------- what the solver node gives

std::vector<double> objectiveValues(const Graph& g, NodeId solver)
{
    std::vector<double> v;
    const auto links = g.linksInto(solver, "Fitness");
    if (links.empty()) return numbersOf(g.inputData(solver, "Fitness"));
    for (const Link& l : links)
        for (double d : numbersOf(linkData(g, l))) v.push_back(d);
    return v;
}

std::vector<Objective> objectivesOf(const Graph& g, NodeId solver, int count)
{
    const size_t n = count >= 0 ? size_t(count) : objectiveValues(g, solver).size();
    const auto names = namesInto(g, solver, "Fitness", "evolve.objective_names", n);
    const Node* nd = g.node(solver);
    const bool allMax = nd && nd->prop("evolve.goal") == "max";
    const auto goals = nd ? splitComma(nd->prop("evolve.goals")) : std::vector<std::string>{};
    std::vector<Objective> out;
    for (size_t i = 0; i < n; ++i) {
        Objective o;
        o.name = names[i];
        o.maximize = i < goals.size() && !goals[i].empty() ? lower(goals[i]).rfind("max", 0) == 0 : allMax;
        out.push_back(o);
    }
    return out;
}

std::vector<std::pair<std::string, double>> metricValues(const Graph& g, NodeId solver)
{
    std::vector<double> v;
    for (const Link& l : g.linksInto(solver, "Metrics"))
        for (double d : numbersOf(linkData(g, l))) v.push_back(d);
    const auto names = namesInto(g, solver, "Metrics", "evolve.metric_names", v.size());
    std::vector<std::pair<std::string, double>> out;
    for (size_t i = 0; i < v.size(); ++i) out.emplace_back(names[i], v[i]);
    return out;
}

std::vector<std::shared_ptr<const ON_Geometry>> shownGeometry(const Graph& g, NodeId solver)
{
    std::vector<std::shared_ptr<const ON_Geometry>> out;
    if (g.linkInto(solver, "Show")) {
        for (const Value& x : g.inputData(solver, "Show"))
            if (const auto* gp = x.asGeometry(); gp && *gp) out.push_back(*gp);
        return out;
    }
    for (const Node& n : g.nodes()) {
        if (!n.preview || n.id == solver) continue;
        for (const auto& gp : g.geometryOf(n.id))
            if (gp) out.push_back(gp);
    }
    return out;
}

std::string shapeSignature(const std::vector<std::shared_ptr<const ON_Geometry>>& geometry)
{
    std::string s = std::to_string(geometry.size());
    for (const auto& gp : geometry) {
        if (!gp) continue;
        const ON_BoundingBox bb = gp->BoundingBox();
        s += "|" + std::to_string(int(gp->ObjectType()));
        if (bb.IsValid())
            for (double v : {bb.m_min.x, bb.m_min.y, bb.m_min.z, bb.m_max.x, bb.m_max.y, bb.m_max.z}) s += "," + num(std::abs(v) < 1e-9 ? 0 : v);
        if (const auto* b = ON_Brep::Cast(gp.get())) s += ",f" + std::to_string(b->m_F.Count());
        else if (const auto* m = ON_Mesh::Cast(gp.get())) s += ",v" + std::to_string(m->VertexCount());
    }
    return s;
}

// ---------------------------------------------------------------- NSGA-II

bool dominates(const std::vector<double>& a, const std::vector<double>& b)
{
    bool better = false;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
        if (a[i] > b[i]) return false;
        if (a[i] < b[i]) better = true;
    }
    return better;
}

std::vector<std::vector<int>> nonDominatedSort(const std::vector<std::vector<double>>& f)
{
    const int n = int(f.size());
    std::vector<std::vector<int>> dominated(static_cast<size_t>(n));
    std::vector<int> count(size_t(n), 0);
    std::vector<std::vector<int>> fronts(1);
    for (int p = 0; p < n; ++p) {
        for (int q = 0; q < n; ++q) {
            if (p == q) continue;
            if (dominates(f[size_t(p)], f[size_t(q)])) dominated[size_t(p)].push_back(q);
            else if (dominates(f[size_t(q)], f[size_t(p)])) ++count[size_t(p)];
        }
        if (count[size_t(p)] == 0) fronts[0].push_back(p);
    }
    for (size_t i = 0; i < fronts.size() && !fronts[i].empty(); ++i) {
        std::vector<int> next;
        for (int p : fronts[i])
            for (int q : dominated[size_t(p)])
                if (--count[size_t(q)] == 0) next.push_back(q);
        if (!next.empty()) fronts.push_back(std::move(next));
    }
    if (fronts.back().empty()) fronts.pop_back();
    return fronts;
}

std::vector<double> crowdingDistance(const std::vector<std::vector<double>>& f, const std::vector<int>& front)
{
    const size_t n = front.size();
    std::vector<double> d(n, 0);
    if (n <= 2) return std::vector<double>(n, kInf);
    const size_t m = f[size_t(front[0])].size();
    std::vector<size_t> order(n);
    for (size_t k = 0; k < m; ++k) {
        std::iota(order.begin(), order.end(), size_t(0));
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return f[size_t(front[a])][k] < f[size_t(front[b])][k]; });
        const double lo = f[size_t(front[order.front()])][k], hi = f[size_t(front[order.back()])][k];
        d[order.front()] = d[order.back()] = kInf;
        if (!(hi > lo)) continue;
        for (size_t i = 1; i + 1 < n; ++i)
            if (std::isfinite(d[order[i]])) d[order[i]] += (f[size_t(front[order[i + 1]])][k] - f[size_t(front[order[i - 1]])][k]) / (hi - lo);
    }
    return d;
}

std::vector<std::vector<double>> referencePoints(int m, int divisions, int atMost)
{
    std::vector<std::vector<double>> out;
    if (m < 1) return out;
    auto count = [m](int p) {
        // C(p + m - 1, m - 1)
        double c = 1;
        for (int i = 1; i < m; ++i) c = c * double(p + i) / double(i);
        return c;
    };
    if (divisions <= 0) {
        divisions = 1;
        while (atMost > 0 && divisions < 64 && count(divisions + 1) <= double(atMost)) ++divisions;
    }
    std::vector<double> at(size_t(m), 0);
    std::function<void(int, int)> fill = [&](int k, int left) {
        if (k == m - 1) {
            at[size_t(k)] = double(left) / double(divisions);
            out.push_back(at);
            return;
        }
        for (int i = 0; i <= left; ++i) {
            at[size_t(k)] = double(i) / double(divisions);
            fill(k + 1, left - i);
        }
    };
    fill(0, divisions);
    return out;
}

namespace {
// Solves a x = b (m x m) by Gaussian elimination with partial pivoting; false when it is singular.
bool solveLinear(std::vector<std::vector<double>> a, std::vector<double> b, std::vector<double>& x)
{
    const size_t n = b.size();
    for (size_t c = 0; c < n; ++c) {
        size_t piv = c;
        for (size_t r = c + 1; r < n; ++r)
            if (std::abs(a[r][c]) > std::abs(a[piv][c])) piv = r;
        if (std::abs(a[piv][c]) < 1e-12) return false;
        std::swap(a[c], a[piv]);
        std::swap(b[c], b[piv]);
        for (size_t r = c + 1; r < n; ++r) {
            const double f = a[r][c] / a[c][c];
            for (size_t k = c; k < n; ++k) a[r][k] -= f * a[c][k];
            b[r] -= f * b[c];
        }
    }
    x.assign(n, 0);
    for (size_t i = n; i-- > 0;) {
        double v = b[i];
        for (size_t k = i + 1; k < n; ++k) v -= a[i][k] * x[k];
        x[i] = v / a[i][i];
    }
    return true;
}
}  // namespace

std::vector<int> referenceNiching(const std::vector<std::vector<double>>& f, const std::vector<int>& chosen, const std::vector<int>& last, int count,
                                  const std::vector<std::vector<double>>& refs, unsigned seed)
{
    std::vector<int> picked;
    if (count <= 0 || last.empty()) return picked;
    if (count >= int(last.size())) return last;
    std::vector<int> all = chosen;
    all.insert(all.end(), last.begin(), last.end());
    const size_t m = f[size_t(all.front())].size();
    if (refs.empty() || m == 0) return std::vector<int>(last.begin(), last.begin() + count);
    // The ideal point, and the objectives translated by it.
    std::vector<double> ideal(m, kInf);
    for (int i : all)
        for (size_t k = 0; k < m; ++k) ideal[k] = std::min(ideal[k], f[size_t(i)][k]);
    auto shifted = [&](int i, size_t k) { return f[size_t(i)][k] - ideal[k]; };
    // The extreme point of each axis (the smallest achievement scalarising function along it), and the intercepts of
    // the hyperplane through them; the largest value per objective when they make no proper plane.
    std::vector<std::vector<double>> extreme(m, std::vector<double>(m, 0));
    for (size_t ax = 0; ax < m; ++ax) {
        double best = kInf;
        for (int i : all) {
            double asf = 0;
            for (size_t k = 0; k < m; ++k) asf = std::max(asf, shifted(i, k) / (k == ax ? 1.0 : 1e-6));
            if (asf < best) {
                best = asf;
                for (size_t k = 0; k < m; ++k) extreme[ax][k] = shifted(i, k);
            }
        }
    }
    std::vector<double> intercept(m, 0), a;
    bool ok = solveLinear(extreme, std::vector<double>(m, 1.0), a);
    for (size_t k = 0; ok && k < m; ++k) {
        if (!(a[k] > 1e-12) || !std::isfinite(a[k])) ok = false;
        else intercept[k] = 1.0 / a[k];
    }
    if (!ok)
        for (size_t k = 0; k < m; ++k) {
            intercept[k] = 0;
            for (int i : all) intercept[k] = std::max(intercept[k], shifted(i, k));
        }
    for (double& v : intercept)
        if (!(v > 1e-12)) v = 1e-12;
    // Each member's nearest reference line.
    std::vector<std::vector<double>> dir = refs;
    for (auto& d : dir) {
        double l = 0;
        for (double v : d) l += v * v;
        l = std::sqrt(l);
        if (l > 0)
            for (double& v : d) v /= l;
    }
    std::map<int, std::pair<size_t, double>> assoc;  // member -> (reference, distance)
    for (int i : all) {
        std::vector<double> x(m);
        for (size_t k = 0; k < m; ++k) x[k] = shifted(i, k) / intercept[k];
        size_t bestRef = 0;
        double bestD = kInf;
        for (size_t r = 0; r < dir.size(); ++r) {
            double dot = 0, xx = 0;
            for (size_t k = 0; k < m; ++k) dot += x[k] * dir[r][k], xx += x[k] * x[k];
            const double d = std::sqrt(std::max(0.0, xx - dot * dot));
            if (d < bestD) bestD = d, bestRef = r;
        }
        assoc[i] = {bestRef, bestD};
    }
    std::vector<int> niche(refs.size(), 0);
    for (int i : chosen) ++niche[assoc[i].first];
    std::vector<int> rest = last;
    std::vector<char> open(refs.size(), 1);
    std::mt19937_64 rng(seed);
    while (int(picked.size()) < count && !rest.empty()) {
        // The open references with the fewest members (ties at random).
        int low = std::numeric_limits<int>::max();
        for (size_t r = 0; r < refs.size(); ++r)
            if (open[r]) low = std::min(low, niche[r]);
        std::vector<size_t> ties;
        for (size_t r = 0; r < refs.size(); ++r)
            if (open[r] && niche[r] == low) ties.push_back(r);
        if (ties.empty()) break;
        const size_t r = ties[below(rng, ties.size())];
        std::vector<size_t> members;
        for (size_t j = 0; j < rest.size(); ++j)
            if (assoc[rest[j]].first == r) members.push_back(j);
        if (members.empty()) {
            open[r] = 0;
            continue;
        }
        size_t take = members[below(rng, members.size())];
        if (niche[r] == 0)
            for (size_t j : members)
                if (assoc[rest[j]].second < assoc[rest[take]].second) take = j;
        picked.push_back(rest[take]);
        rest.erase(rest.begin() + long(take));
        ++niche[r];
    }
    for (size_t j = 0; int(picked.size()) < count && j < rest.size(); ++j) picked.push_back(rest[j]);
    return picked;
}

namespace {
double hv2(std::vector<std::pair<double, double>> pts, double r0, double r1)
{
    std::sort(pts.begin(), pts.end());
    double cur = r1, hv = 0;
    for (const auto& [x, y] : pts)
        if (y < cur) {
            hv += (r0 - x) * (cur - y);
            cur = y;
        }
    return hv;
}
}  // namespace

double hypervolume(const std::vector<std::vector<double>>& points, const std::vector<double>& ref, int samples, unsigned seed)
{
    const size_t m = ref.size();
    std::vector<std::vector<double>> p;
    for (const auto& x : points) {
        if (x.size() < m) continue;
        bool in = true;
        for (size_t k = 0; k < m && in; ++k) in = std::isfinite(x[k]) && x[k] < ref[k];
        if (in) p.push_back(x);
    }
    if (p.empty() || m == 0) return 0;
    if (m == 1) {
        double lo = ref[0];
        for (const auto& x : p) lo = std::min(lo, x[0]);
        return ref[0] - lo;
    }
    if (m == 2) {
        std::vector<std::pair<double, double>> q;
        for (const auto& x : p) q.emplace_back(x[0], x[1]);
        return hv2(std::move(q), ref[0], ref[1]);
    }
    if (m == 3) {
        std::sort(p.begin(), p.end(), [](const auto& a, const auto& b) { return a[2] < b[2]; });
        double hv = 0;
        std::vector<std::pair<double, double>> q;
        for (size_t i = 0; i < p.size(); ++i) {
            q.emplace_back(p[i][0], p[i][1]);
            const double top = i + 1 < p.size() ? p[i + 1][2] : ref[2];
            if (top > p[i][2]) hv += hv2(q, ref[0], ref[1]) * (top - p[i][2]);
        }
        return hv;
    }
    std::vector<double> lo(m, kInf);
    for (const auto& x : p)
        for (size_t k = 0; k < m; ++k) lo[k] = std::min(lo[k], x[k]);
    double box = 1;
    for (size_t k = 0; k < m; ++k) box *= ref[k] - lo[k];
    std::mt19937_64 rng(seed);
    int hit = 0;
    const int n = std::max(1000, samples);
    std::vector<double> s(m);
    for (int t = 0; t < n; ++t) {
        for (size_t k = 0; k < m; ++k) s[k] = lo[k] + (ref[k] - lo[k]) * uniform(rng);
        for (const auto& x : p) {
            bool dom = true;
            for (size_t k = 0; k < m && dom; ++k) dom = x[k] <= s[k];
            if (dom) {
                ++hit;
                break;
            }
        }
    }
    return box * double(hit) / double(n);
}

std::vector<double> hypervolumeReference(const std::vector<std::vector<double>>& points, double margin)
{
    std::vector<double> ref;
    if (points.empty()) return ref;
    const size_t m = points.front().size();
    std::vector<double> lo(m, kInf), hi(m, -kInf);
    for (const auto& x : points)
        for (size_t k = 0; k < m && k < x.size(); ++k) lo[k] = std::min(lo[k], x[k]), hi[k] = std::max(hi[k], x[k]);
    for (size_t k = 0; k < m; ++k) {
        const double range = hi[k] - lo[k];
        ref.push_back(hi[k] + (range > 0 ? margin * range : std::max(margin, margin * std::abs(hi[k]))));
    }
    return ref;
}

ParetoRecord runPareto(const ParetoSettings& s, const std::vector<evolve::Gene>& genes, const std::vector<Objective>& objectives,
                       const MultiFitness& fitness, const std::function<bool(int, const ParetoRecord&)>& progress)
{
    ParetoRecord rec;
    rec.objectives = objectives;
    if (genes.empty()) return rec;
    std::mt19937_64 rng(s.seed);
    const size_t nGenes = genes.size();
    const int N = std::max(4, s.population + (s.population % 2));
    const double pm = s.mutation >= 0 ? s.mutation : 1.0 / double(nGenes);
    struct Ind {
        std::vector<double> g, f;  // f: minimised (maximised objectives negated)
        std::vector<double> shown;
        int rank = 0;
        double crowd = 0;
        int gen = 0;
    };
    std::map<std::vector<double>, std::optional<std::vector<double>>> cache;
    size_t mObj = objectives.size();
    // Card 77J: the niching (NSGA-III's reference points for 3 or more objectives) and the fronts kept for the
    // hypervolume of each generation.
    std::vector<std::vector<double>> refs;
    std::vector<std::vector<std::vector<double>>> frontsSeen;
    auto useReference = [&] {
        if (s.niching == "crowding") return false;
        if (s.niching == "reference") return mObj >= 2;
        return mObj >= 3;
    };
    auto evaluate = [&](const std::vector<double>& g) -> std::optional<std::vector<double>> {
        if (const auto it = cache.find(g); it != cache.end()) return it->second;
        auto f = fitness(g);
        ++rec.evaluations;
        if (f && (f->empty() || std::any_of(f->begin(), f->end(), [](double v) { return !std::isfinite(v); }))) f.reset();
        if (f && mObj == 0) mObj = f->size();
        if (f && f->size() != mObj) f.reset();
        cache[g] = f;
        return f;
    };
    auto make = [&](const std::vector<double>& g, int gen) -> std::optional<Ind> {
        const auto f = evaluate(g);
        if (!f) return std::nullopt;
        Ind i;
        i.g = g;
        i.shown = *f;
        i.f = *f;
        for (size_t k = 0; k < i.f.size(); ++k)
            if (k < objectives.size() && objectives[k].maximize) i.f[k] = -i.f[k];
        i.gen = gen;
        return i;
    };
    // The archive of non-dominated genomes seen.
    std::vector<Ind> archive;
    auto toArchive = [&](const Ind& x) {
        for (const Ind& a : archive)
            if (a.g == x.g || a.f == x.f || dominates(a.f, x.f)) return;
        archive.erase(std::remove_if(archive.begin(), archive.end(), [&](const Ind& a) { return dominates(x.f, a.f); }), archive.end());
        archive.push_back(x);
        if (int(archive.size()) > std::max(8, s.archive)) {
            std::vector<std::vector<double>> fs;
            for (const Ind& a : archive) fs.push_back(a.f);
            std::vector<int> all(archive.size());
            std::iota(all.begin(), all.end(), 0);
            const auto cd = crowdingDistance(fs, all);
            const size_t worst = size_t(std::min_element(cd.begin(), cd.end()) - cd.begin());
            archive.erase(archive.begin() + long(worst));
        }
    };
    auto publish = [&] {
        rec.front.clear();
        std::vector<std::vector<double>> fs;
        for (const Ind& a : archive) rec.front.push_back({a.g, a.shown, 0, 0, a.gen}), fs.push_back(a.f);
        frontsSeen.push_back(std::move(fs));
        std::stable_sort(rec.front.begin(), rec.front.end(), [](const Solution& a, const Solution& b) { return a.objectives[0] < b.objectives[0]; });
        rec.frontSizes.push_back(int(archive.size()));
    };
    auto rankAndCrowd = [&](std::vector<Ind>& pop) {
        std::vector<std::vector<double>> fs;
        for (const Ind& i : pop) fs.push_back(i.f);
        const auto fronts = nonDominatedSort(fs);
        for (size_t r = 0; r < fronts.size(); ++r) {
            const auto cd = crowdingDistance(fs, fronts[r]);
            for (size_t j = 0; j < fronts[r].size(); ++j) {
                pop[size_t(fronts[r][j])].rank = int(r);
                pop[size_t(fronts[r][j])].crowd = cd[j];
            }
        }
        return fronts;
    };
    auto randomGenome = [&] {
        std::vector<double> g(nGenes);
        for (size_t i = 0; i < nGenes; ++i) g[i] = genes[i].min + (genes[i].max - genes[i].min) * uniform(rng);
        clampRound(g, genes);
        return g;
    };

    // The first population: the seeds (picks), then random genomes.
    std::vector<Ind> pop;
    for (const auto& sd : s.seeds) {
        if (int(pop.size()) >= N) break;
        std::vector<double> g = sd;
        g.resize(nGenes, 0);
        clampRound(g, genes);
        if (auto i = make(g, 0)) pop.push_back(*i);
    }
    for (int tries = 0; int(pop.size()) < N && tries < N * 20; ++tries)
        if (auto i = make(randomGenome(), 0)) pop.push_back(*i);
    // Card 77J: the hypervolume of the final front and of each generation's, all from the final front's reference point.
    auto finishHv = [&] {
        rec.niching = useReference() ? "reference" : "crowding";
        if (frontsSeen.empty()) return;
        rec.hvReference = hypervolumeReference(frontsSeen.back());
        rec.hvHistory.clear();
        for (const auto& fs : frontsSeen) rec.hvHistory.push_back(hypervolume(fs, rec.hvReference));
        rec.hypervolume = rec.hvHistory.back();
        // The reference point as the user reads the objectives (a maximised one not negated).
        for (size_t k = 0; k < rec.hvReference.size() && k < objectives.size(); ++k)
            if (objectives[k].maximize) rec.hvReference[k] = -rec.hvReference[k];
    };
    if (pop.empty()) return rec;
    rankAndCrowd(pop);
    for (const Ind& i : pop) toArchive(i);
    publish();
    if (progress && !progress(0, rec)) {
        rec.stopped = true;
        finishHv();
        return rec;
    }

    auto tournament = [&]() -> const Ind& {
        const Ind& a = pop[below(rng, pop.size())];
        const Ind& b = pop[below(rng, pop.size())];
        if (a.rank != b.rank) return a.rank < b.rank ? a : b;
        if (a.crowd != b.crowd) return a.crowd > b.crowd ? a : b;
        return uniform(rng) < 0.5 ? a : b;
    };
    auto sbx = [&](std::vector<double>& c1, std::vector<double>& c2) {
        for (size_t i = 0; i < nGenes; ++i) {
            if (uniform(rng) > 0.5) continue;
            const double lo = genes[i].min, hi = genes[i].max;
            double y1 = c1[i], y2 = c2[i];
            if (std::abs(y1 - y2) < 1e-14 * std::max(1.0, hi - lo)) continue;
            if (y1 > y2) std::swap(y1, y2);
            const double u = uniform(rng);
            auto betaq = [&](double beta) {
                const double alpha = 2.0 - std::pow(beta, -(s.etaC + 1.0));
                return u <= 1.0 / alpha ? std::pow(u * alpha, 1.0 / (s.etaC + 1.0)) : std::pow(1.0 / (2.0 - u * alpha), 1.0 / (s.etaC + 1.0));
            };
            double a = 0.5 * ((y1 + y2) - betaq(1.0 + 2.0 * (y1 - lo) / (y2 - y1)) * (y2 - y1));
            double b = 0.5 * ((y1 + y2) + betaq(1.0 + 2.0 * (hi - y2) / (y2 - y1)) * (y2 - y1));
            a = std::clamp(a, lo, hi);
            b = std::clamp(b, lo, hi);
            if (uniform(rng) < 0.5) std::swap(a, b);
            c1[i] = a;
            c2[i] = b;
        }
    };
    auto mutate = [&](std::vector<double>& g) {
        for (size_t i = 0; i < nGenes; ++i) {
            if (uniform(rng) >= pm) continue;
            const double lo = genes[i].min, hi = genes[i].max;
            if (!(hi > lo)) continue;
            const double y = g[i], d1 = (y - lo) / (hi - lo), d2 = (hi - y) / (hi - lo);
            const double u = uniform(rng), p = 1.0 / (s.etaM + 1.0);
            double dq;
            if (u < 0.5) dq = std::pow(2 * u + (1 - 2 * u) * std::pow(1 - d1, s.etaM + 1), p) - 1;
            else dq = 1 - std::pow(2 * (1 - u) + 2 * (u - 0.5) * std::pow(1 - d2, s.etaM + 1), p);
            double step = dq * (hi - lo);
            // Whole-number genes move at least one step when they mutate.
            if (genes[i].decimals >= 0 && std::abs(step) < std::pow(10.0, -genes[i].decimals))
                step = (u < 0.5 ? -1 : 1) * std::pow(10.0, -genes[i].decimals);
            g[i] = y + step;
        }
    };

    for (int gen = 1; gen < std::max(1, s.generations); ++gen) {
        std::vector<Ind> kids;
        for (int tries = 0; int(kids.size()) < N && tries < N * 20; ++tries) {
            std::vector<double> c1 = tournament().g, c2 = tournament().g;
            if (uniform(rng) < s.crossover) sbx(c1, c2);
            mutate(c1);
            mutate(c2);
            clampRound(c1, genes);
            clampRound(c2, genes);
            for (auto* c : {&c1, &c2})
                if (int(kids.size()) < N)
                    if (auto i = make(*c, gen)) kids.push_back(*i);
        }
        // Parents and children together; the best N by (rank, crowding) go on. Genomes seen twice count once.
        std::vector<Ind> all = pop;
        for (Ind& k : kids)
            if (std::none_of(all.begin(), all.end(), [&](const Ind& x) { return x.g == k.g; })) all.push_back(std::move(k));
        const auto fronts = rankAndCrowd(all);
        std::vector<Ind> next;
        for (const auto& fr : fronts) {
            if (int(next.size() + fr.size()) <= N) {
                for (int i : fr) next.push_back(all[size_t(i)]);
                continue;
            }
            std::vector<int> rest = fr;
            if (useReference()) {
                // NSGA-III: the members of this front that fill the reference points with the fewest chosen so far.
                if (refs.empty()) refs = referencePoints(int(mObj), s.divisions, N);
                std::vector<std::vector<double>> fs;
                for (const Ind& x : all) fs.push_back(x.f);
                std::vector<int> chosenIdx;
                for (const auto& better : fronts) {
                    if (&better == &fr) break;
                    chosenIdx.insert(chosenIdx.end(), better.begin(), better.end());
                }
                for (int i : referenceNiching(fs, chosenIdx, rest, N - int(next.size()), refs, s.seed * 7919u + unsigned(gen)))
                    next.push_back(all[size_t(i)]);
                break;
            }
            std::stable_sort(rest.begin(), rest.end(), [&](int a, int b) { return all[size_t(a)].crowd > all[size_t(b)].crowd; });
            for (int i : rest)
                if (int(next.size()) < N) next.push_back(all[size_t(i)]);
            break;
        }
        pop = std::move(next);
        rankAndCrowd(pop);
        for (const Ind& i : pop)
            if (i.rank == 0) toArchive(i);
        publish();
        if (progress && !progress(gen, rec)) {
            rec.stopped = true;
            break;
        }
    }
    finishHv();
    return rec;
}

namespace {
std::string numbersText(const std::vector<double>& v)
{
    std::string s;
    for (double d : v) {
        char b[48];
        std::snprintf(b, sizeof b, "%.10g", d);
        s += (s.empty() ? "" : ",") + std::string(b);
    }
    return s;
}
std::vector<double> numbersIn(const std::string& text)
{
    std::vector<double> out;
    for (const auto& part : splitComma(text)) {
        char* end = nullptr;
        const double v = std::strtod(part.c_str(), &end);
        if (end != part.c_str()) out.push_back(v);
    }
    return out;
}
}  // namespace

void frontToProps(const ParetoRecord& r, std::map<std::string, std::string>& props)
{
    std::string t;
    for (const Solution& s : r.front) t += numbersText(s.objectives) + ":" + numbersText(s.genes) + "\n";
    props["evolve.front"] = t;
    if (!r.hvReference.empty()) props["evolve.hypervolume"] = numbersText({r.hypervolume}) + ":" + numbersText(r.hvReference);
}

std::vector<Solution> frontFromProps(const Node& n)
{
    std::vector<Solution> out;
    const std::string t = n.prop("evolve.front");
    size_t start = 0;
    while (start < t.size()) {
        size_t end = t.find('\n', start);
        if (end == std::string::npos) end = t.size();
        const std::string line = t.substr(start, end - start);
        start = end + 1;
        const size_t c = line.find(':');
        if (c == std::string::npos) continue;
        Solution s;
        s.objectives = numbersIn(line.substr(0, c));
        s.genes = numbersIn(line.substr(c + 1));
        if (!s.objectives.empty()) out.push_back(std::move(s));
    }
    return out;
}

MultiFitness graphObjectives(Graph& g, NodeId solver, const std::vector<evolve::Gene>& genes, EvalContext& ctx)
{
    return [&g, solver, genes, &ctx](const std::vector<double>& values) -> std::optional<std::vector<double>> {
        evolve::setGenes(g, genes, values);
        Evaluator ev(g);
        ev.runAll(ctx);
        if (ev.stopped()) return std::nullopt;
        auto v = objectiveValues(g, solver);
        if (v.empty()) return std::nullopt;
        return v;
    };
}

// ---------------------------------------------------------------- interactive evolution

std::vector<std::vector<double>> firstGeneration(const std::vector<evolve::Gene>& genes, int count, unsigned seed)
{
    std::vector<std::vector<double>> out(size_t(std::max(0, count)), std::vector<double>(genes.size()));
    if (count <= 0) return out;
    std::mt19937_64 rng(seed * 7919ull + 17);
    for (size_t i = 0; i < genes.size(); ++i) {
        std::vector<int> strata(static_cast<size_t>(count));
        std::iota(strata.begin(), strata.end(), 0);
        for (size_t k = strata.size(); k > 1; --k) std::swap(strata[k - 1], strata[below(rng, k)]);
        for (int j = 0; j < count; ++j)
            out[size_t(j)][i] = genes[i].min + (genes[i].max - genes[i].min) * (double(strata[size_t(j)]) + uniform(rng)) / double(count);
    }
    for (auto& g : out) clampRound(g, genes);
    return out;
}

std::vector<std::vector<double>> breed(const std::vector<evolve::Gene>& genes, const std::vector<std::vector<double>>& picksIn, int count,
                                       double mutation, unsigned seed, bool keepPicks)
{
    std::vector<std::vector<double>> out;
    std::vector<std::vector<double>> picks;
    for (auto p : picksIn) {
        p.resize(genes.size(), 0);
        clampRound(p, genes);
        if (std::find(picks.begin(), picks.end(), p) == picks.end()) picks.push_back(p);
    }
    if (picks.empty()) return firstGeneration(genes, count, seed);
    std::mt19937_64 rng(seed * 104729ull + 3);
    if (keepPicks)
        for (const auto& p : picks)
            if (int(out.size()) < count) out.push_back(p);
    const double m = std::clamp(mutation, 0.0, 1.0);
    for (int tries = 0; int(out.size()) < count && tries < count * 50; ++tries) {
        const auto& a = picks[below(rng, picks.size())];
        std::vector<double> child = a;
        if (picks.size() > 1) {
            const auto* b = &picks[below(rng, picks.size())];
            for (int t = 0; b == &a && t < 8; ++t) b = &picks[below(rng, picks.size())];
            for (size_t i = 0; i < child.size(); ++i) {
                const double r = uniform(rng);
                if (r < 0.3) child[i] = (*b)[i];
                else if (r < 0.8) {
                    const double t = uniform(rng);
                    child[i] = a[i] * (1 - t) + (*b)[i] * t;
                }
            }
        }
        bool moved = false;
        for (size_t i = 0; i < child.size(); ++i)
            if (uniform(rng) < 0.6) {
                child[i] += normal(rng) * m * (genes[i].max - genes[i].min);
                moved = true;
            }
        if (!moved && !child.empty()) {
            const size_t i = below(rng, child.size());
            child[i] += normal(rng) * m * (genes[i].max - genes[i].min);
        }
        clampRound(child, genes);
        // Not a copy of one already in the generation (whole-number genes may land on one: tried again).
        if (std::find(out.begin(), out.end(), child) != out.end() && tries < count * 40) continue;
        out.push_back(child);
    }
    return out;
}

// ---------------------------------------------------------------- the catalogue

const Entry* Catalogue::find(int id) const
{
    for (const Entry& e : entries)
        if (e.id == id) return &e;
    return nullptr;
}
Entry* Catalogue::find(int id)
{
    for (Entry& e : entries)
        if (e.id == id) return &e;
    return nullptr;
}
int Catalogue::indexOf(int id) const
{
    for (size_t i = 0; i < entries.size(); ++i)
        if (entries[i].id == id) return int(i);
    return -1;
}
int Catalogue::add(Entry e)
{
    for (Entry& x : entries)
        if (x.params == e.params) {
            x.pareto = x.pareto || e.pareto;
            if (x.thumbnail.empty()) x.thumbnail = e.thumbnail;
            return x.id;
        }
    e.id = nextId++;
    entries.push_back(std::move(e));
    while (entries.size() > kMaxEntries) {
        auto it = std::find_if(entries.begin(), entries.end(), [](const Entry& x) { return !x.picked; });
        if (it == entries.end()) break;
        entries.erase(it);
    }
    return entries.empty() ? 0 : entries.back().id;
}
std::vector<int> Catalogue::picked() const
{
    std::vector<int> out;
    for (const Entry& e : entries)
        if (e.picked) out.push_back(e.id);
    return out;
}
std::vector<std::string> Catalogue::columns() const
{
    std::vector<std::string> c = paramNames;
    c.insert(c.end(), metricNames.begin(), metricNames.end());
    return c;
}
std::optional<double> Catalogue::value(const Entry& e, const std::string& column) const
{
    const std::string w = lower(trim(column));
    for (size_t i = 0; i < paramNames.size(); ++i)
        if (lower(paramNames[i]) == w) return i < e.params.size() ? std::optional<double>(e.params[i]) : std::nullopt;
    for (size_t i = 0; i < metricNames.size(); ++i)
        if (lower(metricNames[i]) == w) return i < e.metrics.size() ? std::optional<double>(e.metrics[i]) : std::nullopt;
    return std::nullopt;
}

std::string base64(const std::string& bytes)
{
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < bytes.size(); i += 3) {
        const unsigned v = unsigned(static_cast<unsigned char>(bytes[i])) << 16 | unsigned(static_cast<unsigned char>(bytes[i + 1])) << 8 |
                           unsigned(static_cast<unsigned char>(bytes[i + 2]));
        out += t[(v >> 18) & 63], out += t[(v >> 12) & 63], out += t[(v >> 6) & 63], out += t[v & 63];
    }
    if (i < bytes.size()) {
        unsigned v = unsigned(static_cast<unsigned char>(bytes[i])) << 16;
        if (i + 1 < bytes.size()) v |= unsigned(static_cast<unsigned char>(bytes[i + 1])) << 8;
        out += t[(v >> 18) & 63], out += t[(v >> 12) & 63];
        out += i + 1 < bytes.size() ? t[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}
std::string unbase64(const std::string& text)
{
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::string out;
    unsigned buf = 0;
    int bits = 0;
    for (char c : text) {
        const int v = val(c);
        if (v < 0) continue;
        buf = (buf << 6) | unsigned(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += char((buf >> bits) & 0xff);
        }
    }
    return out;
}

std::string writeCatalogue(const Catalogue& c, bool thumbnails)
{
    using json::Value;
    Value root = Value::object();
    root.set("format", Value::string(kCatalogueFormat));
    root.set("version", Value::number(1));
    root.set("name", Value::string(c.name));
    auto strings = [](const std::vector<std::string>& v) {
        Value a = Value::array();
        for (const auto& s : v) a.push(Value::string(s));
        return a;
    };
    auto numbers = [](const std::vector<double>& v) {
        Value a = Value::array();
        for (double d : v) a.push(Value::number(d));
        return a;
    };
    root.set("params", strings(c.paramNames));
    root.set("metrics", strings(c.metricNames));
    Value goals = Value::array();
    for (int g : c.metricGoals) goals.push(Value::number(g));
    root.set("goals", goals);
    root.set("round", Value::number(c.round));
    root.set("mode", Value::string(c.mode));
    root.set("k", Value::number(c.k));
    root.set("next_id", Value::number(c.nextId));
    Value es = Value::array();
    for (const Entry& e : c.entries) {
        Value o = Value::object();
        o.set("id", Value::number(e.id));
        o.set("source", Value::string(e.source));
        o.set("round", Value::number(e.round));
        o.set("generation", Value::number(e.generation));
        o.set("params", numbers(e.params));
        o.set("metrics", numbers(e.metrics));
        if (e.pareto) o.set("pareto", Value::boolean(true));
        if (e.picked) o.set("picked", Value::boolean(true));
        if (e.cluster >= 0) o.set("cluster", Value::number(e.cluster));
        if (!e.shape.empty()) o.set("shape", Value::string(e.shape));
        if (!e.note.empty()) o.set("note", Value::string(e.note));
        if (thumbnails && !e.thumbnail.empty()) o.set("thumbnail", Value::string(base64(e.thumbnail)));
        es.push(std::move(o));
    }
    root.set("entries", es);
    return json::write(root);
}

bool readCatalogue(const std::string& text, Catalogue& out, std::string* why)
{
    const auto root = json::parse(text, why);
    if (!root) return false;
    if (root->str("format") != kCatalogueFormat) {
        if (why) *why = "not a catalogue of solutions (format sophicfire-explore)";
        return false;
    }
    if (root->num("version", 1) > 1) {
        if (why) *why = "written by a newer Sophicfire";
        return false;
    }
    Catalogue c;
    c.name = root->str("name", c.name);
    auto strings = [](const json::Value* a) {
        std::vector<std::string> v;
        if (a)
            for (const auto& x : a->items) v.push_back(x.s);
        return v;
    };
    auto numbers = [](const json::Value* a) {
        std::vector<double> v;
        if (a)
            for (const auto& x : a->items) v.push_back(x.n);
        return v;
    };
    c.paramNames = strings(root->get("params"));
    c.metricNames = strings(root->get("metrics"));
    for (double g : numbers(root->get("goals"))) c.metricGoals.push_back(int(g));
    c.metricGoals.resize(c.metricNames.size(), 0);
    c.round = int(root->num("round"));
    c.mode = root->str("mode");
    c.k = int(root->num("k"));
    c.nextId = std::max(1, int(root->num("next_id", 1)));
    if (const auto* es = root->get("entries"))
        for (const auto& o : es->items) {
            Entry e;
            e.id = int(o.num("id"));
            e.source = o.str("source");
            e.round = int(o.num("round"));
            e.generation = int(o.num("generation"));
            e.params = numbers(o.get("params"));
            e.metrics = numbers(o.get("metrics"));
            e.pareto = o.flag("pareto");
            e.picked = o.flag("picked");
            e.cluster = int(o.num("cluster", -1));
            e.shape = o.str("shape");
            e.note = o.str("note");
            if (const std::string t = o.str("thumbnail"); !t.empty()) e.thumbnail = unbase64(t);
            c.nextId = std::max(c.nextId, e.id + 1);
            c.entries.push_back(std::move(e));
        }
    out = std::move(c);
    return true;
}

Catalogue catalogueOf(const Node& solver)
{
    Catalogue c;
    const std::string t = solver.prop(kCatalogueProp);
    if (!t.empty()) readCatalogue(t, c);
    return c;
}
void storeCatalogue(Graph& g, NodeId solver, const Catalogue& c) { g.setProp(solver, kCatalogueProp, writeCatalogue(c), false); }

std::optional<std::vector<Condition>> parseFilter(const Catalogue& c, const std::string& textIn, std::string* why)
{
    std::vector<Condition> out;
    std::string text = textIn;
    // "and", "&&" and "," join conditions.
    for (const std::string& sep : {std::string("&&")}) {
        size_t p;
        while ((p = text.find(sep)) != std::string::npos) text.replace(p, sep.size(), ",");
    }
    {
        static const std::regex andWord("\\s+and\\s+", std::regex::icase);
        text = std::regex_replace(text, andWord, ",");
    }
    static const std::regex cond(R"re(^\s*(?:"([^"]+)"|'([^']+)'|([^<>=!]+?))\s*(>=|<=|==|!=|=|>|<)\s*([-+]?[0-9]*\.?[0-9]+(?:[eE][-+]?[0-9]+)?)\s*$)re");
    for (const std::string& part : splitComma(text)) {
        if (part.empty()) continue;
        std::smatch m;
        if (!std::regex_match(part, m, cond)) {
            if (why) *why = "cannot read \"" + part + "\" (write a column, a comparison and a number: Area > 1000)";
            return std::nullopt;
        }
        Condition k;
        k.column = trim(m[1].matched ? m[1].str() : m[2].matched ? m[2].str() : m[3].str());
        k.op = m[4].str() == "==" ? "=" : m[4].str();
        k.value = std::strtod(m[5].str().c_str(), nullptr);
        bool known = false;
        for (const auto& col : c.columns())
            if (lower(col) == lower(k.column)) known = true, k.column = col;
        if (!known) {
            std::string cols;
            for (const auto& col : c.columns()) cols += (cols.empty() ? "" : ", ") + col;
            if (why) *why = "no column " + k.column + " (columns: " + cols + ")";
            return std::nullopt;
        }
        out.push_back(k);
    }
    return out;
}

std::vector<int> filterIds(const Catalogue& c, const std::string& text, std::string* why)
{
    std::vector<int> out;
    const auto conds = parseFilter(c, text, why);
    if (!conds) return out;
    for (const Entry& e : c.entries) {
        bool pass = true;
        for (const Condition& k : *conds) {
            const auto v = c.value(e, k.column);
            if (!v) {
                pass = false;
                break;
            }
            const double x = *v, y = k.value, eps = 1e-9 * std::max(1.0, std::abs(y));
            const bool ok = k.op == ">" ? x > y : k.op == ">=" ? x >= y - eps : k.op == "<" ? x < y : k.op == "<=" ? x <= y + eps
                          : k.op == "!=" ? std::abs(x - y) > eps : std::abs(x - y) <= eps;
            if (!ok) {
                pass = false;
                break;
            }
        }
        if (pass) out.push_back(e.id);
    }
    return out;
}

namespace {

double dist2(const std::vector<double>& a, const std::vector<double>& b)
{
    double s = 0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) s += (a[i] - b[i]) * (a[i] - b[i]);
    return s;
}

struct KResult {
    std::vector<int> label;
    std::vector<std::vector<double>> centres;
    double inertia = kInf;
};

KResult kmeans(const std::vector<std::vector<double>>& rows, int k, std::mt19937_64& rng)
{
    KResult r;
    const size_t n = rows.size();
    if (n == 0 || k <= 0) return r;
    // k-means++ seeding.
    r.centres.push_back(rows[below(rng, n)]);
    std::vector<double> d(n);
    while (int(r.centres.size()) < k) {
        double total = 0;
        for (size_t i = 0; i < n; ++i) {
            d[i] = kInf;
            for (const auto& c : r.centres) d[i] = std::min(d[i], dist2(rows[i], c));
            total += d[i];
        }
        if (total <= 0) {
            r.centres.push_back(rows[below(rng, n)]);
            continue;
        }
        double t = uniform(rng) * total;
        size_t pick = n - 1;
        for (size_t i = 0; i < n; ++i) {
            t -= d[i];
            if (t <= 0) {
                pick = i;
                break;
            }
        }
        r.centres.push_back(rows[pick]);
    }
    r.label.assign(n, 0);
    for (int it = 0; it < 100; ++it) {
        bool changed = false;
        for (size_t i = 0; i < n; ++i) {
            int best = 0;
            double bd = kInf;
            for (int c = 0; c < k; ++c)
                if (const double dd = dist2(rows[i], r.centres[size_t(c)]); dd < bd) bd = dd, best = c;
            if (r.label[i] != best) {
                r.label[i] = best;
                changed = true;
            }
        }
        std::vector<std::vector<double>> sum(size_t(k), std::vector<double>(rows[0].size(), 0));
        std::vector<int> cnt(size_t(k), 0);
        for (size_t i = 0; i < n; ++i) {
            ++cnt[size_t(r.label[i])];
            for (size_t j = 0; j < rows[i].size(); ++j) sum[size_t(r.label[i])][j] += rows[i][j];
        }
        for (int c = 0; c < k; ++c)
            if (cnt[size_t(c)] > 0)
                for (size_t j = 0; j < sum[size_t(c)].size(); ++j) r.centres[size_t(c)][j] = sum[size_t(c)][j] / cnt[size_t(c)];
        if (!changed && it > 0) break;
    }
    r.inertia = 0;
    for (size_t i = 0; i < n; ++i) r.inertia += dist2(rows[i], r.centres[size_t(r.label[i])]);
    return r;
}

double silhouette(const std::vector<std::vector<double>>& rows, const std::vector<int>& label, int k)
{
    const size_t n = rows.size();
    if (k < 2 || n < 3) return 0;
    double total = 0;
    for (size_t i = 0; i < n; ++i) {
        std::vector<double> sum(size_t(k), 0);
        std::vector<int> cnt(size_t(k), 0);
        for (size_t j = 0; j < n; ++j) {
            if (i == j) continue;
            sum[size_t(label[j])] += std::sqrt(dist2(rows[i], rows[j]));
            ++cnt[size_t(label[j])];
        }
        const int own = label[i];
        if (cnt[size_t(own)] == 0) continue;  // alone in its cluster: 0
        const double a = sum[size_t(own)] / cnt[size_t(own)];
        double b = kInf;
        for (int c = 0; c < k; ++c)
            if (c != own && cnt[size_t(c)] > 0) b = std::min(b, sum[size_t(c)] / cnt[size_t(c)]);
        if (!std::isfinite(b)) continue;
        const double m = std::max(a, b);
        total += m > 0 ? (b - a) / m : 0;
    }
    return total / double(n);
}

}  // namespace

Clusters cluster(const Catalogue& c, const std::vector<int>& idsIn, int k, unsigned seed, int maxK)
{
    Clusters out;
    for (int id : idsIn)
        if (c.find(id)) out.ids.push_back(id);
    const size_t n = out.ids.size();
    if (n == 0) return out;
    // Rows: params and metrics, each column normalised over these entries (a constant column drops out).
    std::vector<std::vector<double>> rows(n);
    const size_t np = c.paramNames.size(), nm = c.metricNames.size();
    for (size_t col = 0; col < np + nm; ++col) {
        double lo = kInf, hi = -kInf;
        std::vector<double> v(n, 0);
        for (size_t i = 0; i < n; ++i) {
            const Entry& e = *c.find(out.ids[i]);
            const double x = col < np ? (col < e.params.size() ? e.params[col] : 0) : (col - np < e.metrics.size() ? e.metrics[col - np] : 0);
            v[i] = std::isfinite(x) ? x : 0;
            lo = std::min(lo, v[i]), hi = std::max(hi, v[i]);
        }
        if (!(hi > lo)) continue;
        for (size_t i = 0; i < n; ++i) rows[i].push_back((v[i] - lo) / (hi - lo));
    }
    auto best = [&](int kk) {
        std::mt19937_64 rng(seed * 2654435761ull + unsigned(kk));
        KResult b;
        for (int start = 0; start < 6; ++start) {
            KResult r = kmeans(rows, kk, rng);
            if (r.inertia < b.inertia) b = std::move(r);
        }
        return b;
    };
    KResult chosen;
    if (rows[0].empty() || n < 2) {
        out.k = 1;
        chosen.label.assign(n, 0);
        chosen.centres.assign(1, rows[0]);
    } else if (k > 0) {
        out.k = std::min<int>(k, int(n));
        chosen = best(out.k);
        out.silhouette = silhouette(rows, chosen.label, out.k);
    } else {
        double bestS = -2;
        for (int kk = 2; kk <= std::min<int>(std::max(2, maxK), int(n) - 1); ++kk) {
            KResult r = best(kk);
            const double s = silhouette(rows, r.label, kk);
            if (s > bestS + 1e-9) bestS = s, chosen = std::move(r), out.k = kk;
        }
        if (out.k == 0) {
            out.k = 1;
            chosen.label.assign(n, 0);
            chosen.centres.assign(1, std::vector<double>(rows[0].size(), 0));
        }
        out.silhouette = std::max(0.0, bestS);
    }
    // Clusters numbered in the order their first entry comes; empty ones dropped.
    std::map<int, int> renum;
    for (int l : chosen.label)
        if (!renum.count(l)) renum[l] = int(renum.size());
    out.k = int(renum.size());
    out.label.resize(n);
    out.sizes.assign(size_t(out.k), 0);
    out.representative.assign(size_t(out.k), 0);
    std::vector<double> bestD(size_t(out.k), kInf);
    for (size_t i = 0; i < n; ++i) {
        const int old = chosen.label[i];
        const int l = renum[old];
        out.label[i] = l;
        ++out.sizes[size_t(l)];
        const double d = old < int(chosen.centres.size()) ? dist2(rows[i], chosen.centres[size_t(old)]) : 0;
        if (d < bestD[size_t(l)]) bestD[size_t(l)] = d, out.representative[size_t(l)] = out.ids[i];
    }
    return out;
}

void applyClusters(Catalogue& c, const Clusters& cl)
{
    for (Entry& e : c.entries) e.cluster = -1;
    for (size_t i = 0; i < cl.ids.size(); ++i)
        if (Entry* e = c.find(cl.ids[i])) e->cluster = cl.label[i];
    c.k = cl.k;
}

std::vector<int> representatives(const Catalogue& c, const std::vector<int>& ids, int n, unsigned seed)
{
    if (int(ids.size()) <= n) return ids;
    return cluster(c, ids, std::max(1, n), seed).representative;
}

std::string entryLine(const Catalogue& c, const Entry& e)
{
    std::string s = "#" + std::to_string(e.id) + " (round " + std::to_string(e.round) + ", " + e.source;
    if (e.source == "interactive") s += " gen " + std::to_string(e.generation);
    if (e.pareto) s += ", front";
    if (e.picked) s += ", picked";
    if (e.cluster >= 0) s += ", cluster " + std::to_string(e.cluster + 1);
    s += ") ";
    for (size_t i = 0; i < e.params.size(); ++i) s += (i ? " · " : "") + (i < c.paramNames.size() ? c.paramNames[i] : "p" + std::to_string(i)) + " " + num(e.params[i]);
    if (!e.metrics.empty()) s += " -> ";
    for (size_t i = 0; i < e.metrics.size(); ++i) {
        s += (i ? " · " : "") + (i < c.metricNames.size() ? c.metricNames[i] : "m" + std::to_string(i)) + " " + num(e.metrics[i]);
        if (i < c.metricGoals.size() && c.metricGoals[i] != 0) s += c.metricGoals[i] > 0 ? " (max)" : " (min)";
    }
    return s;
}

// ---------------------------------------------------------------- thumbnails

namespace {
void be32(std::string& s, std::uint32_t v)
{
    for (int i = 3; i >= 0; --i) s += char((v >> (8 * i)) & 0xff);
}
std::uint32_t crc32(const std::string& d)
{
    static std::uint32_t table[256];
    static const bool made = [] {
        for (std::uint32_t n = 0; n < 256; ++n) {
            std::uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
            table[n] = c;
        }
        return true;
    }();
    (void)made;
    std::uint32_t c = 0xffffffffu;
    for (unsigned char b : d) c = table[(c ^ b) & 0xff] ^ (c >> 8);
    return c ^ 0xffffffffu;
}
void chunk(std::string& out, const char* type, const std::string& data)
{
    be32(out, std::uint32_t(data.size()));
    const std::string body = std::string(type, 4) + data;
    out += body;
    be32(out, crc32(body));
}
// A PNG of an RGBA image, its rows deflated with the zlib opennurbs carries (stored blocks when that fails).
std::string compressedPng(const assets::Image& im)
{
    std::string raw;
    raw.reserve(size_t(im.height) * (size_t(im.width) * 4 + 1));
    for (int y = 0; y < im.height; ++y) {
        raw += char(0);
        raw.append(reinterpret_cast<const char*>(im.rgba.data()) + size_t(y) * size_t(im.width) * 4, size_t(im.width) * 4);
    }
    uLongf len = compressBound(uLong(raw.size()));
    std::string z(len, '\0');
    if (compress2(reinterpret_cast<Bytef*>(z.data()), &len, reinterpret_cast<const Bytef*>(raw.data()), uLong(raw.size()), 9) != Z_OK)
        return assets::encodePng(im);
    z.resize(len);
    std::string out("\x89PNG\r\n\x1a\n", 8);
    std::string ihdr;
    be32(ihdr, std::uint32_t(im.width));
    be32(ihdr, std::uint32_t(im.height));
    ihdr += char(8), ihdr += char(6), ihdr += char(0), ihdr += char(0), ihdr += char(0);
    chunk(out, "IHDR", ihdr);
    chunk(out, "IDAT", z);
    chunk(out, "IEND", "");
    return out;
}
}  // namespace

double commonSpan(const std::vector<std::vector<std::shared_ptr<const ON_Geometry>>>& sets)
{
    double span = 0;
    for (const auto& set : sets) {
        ON_BoundingBox bb;
        for (const auto& g : set)
            if (g) bb.Union(g->BoundingBox());
        if (bb.IsValid()) span = std::max(span, bb.Diagonal().Length());
    }
    return span;
}

std::string thumbnailPng(const std::vector<std::shared_ptr<const ON_Geometry>>& geometry, int size, double span)
{
    std::vector<assets::detail::Shape> shapes;
    for (const auto& g : geometry)
        // Card 77J: curves and points are drawn too (lines and dots), not only what meshes.
        if (auto s = assets::detail::shapeOfGeometry(g, ON_Color(214, 208, 196), 0)) shapes.push_back(std::move(*s));
    if (shapes.empty()) return {};
    const assets::Image im = assets::detail::drawShapes(shapes, std::clamp(size, 16, 512), span);
    if (im.empty()) return {};
    return compressedPng(im);
}

// ---------------------------------------------------------------- one solution computed

Evaluated evaluate(Graph& g, NodeId solver, const std::vector<evolve::Gene>& genes, const std::vector<double>& values, EvalContext& ctx)
{
    Evaluated out;
    evolve::setGenes(g, genes, values);
    Evaluator ev(g);
    ev.runAll(ctx);
    if (ev.stopped()) return out;
    out.objectives = objectiveValues(g, solver);
    for (const auto& [name, v] : metricValues(g, solver)) out.metrics.push_back(v);
    out.geometry = shownGeometry(g, solver);
    out.ok = !out.objectives.empty() && std::all_of(out.objectives.begin(), out.objectives.end(), [](double v) { return std::isfinite(v); });
    return out;
}

Entry makeEntry(const Evaluated& ev, const std::vector<double>& values, int thumbSize, double span)
{
    Entry e;
    e.params = values;
    e.metrics = ev.objectives;
    e.metrics.insert(e.metrics.end(), ev.metrics.begin(), ev.metrics.end());
    e.shape = shapeSignature(ev.geometry);
    if (thumbSize > 0) e.thumbnail = thumbnailPng(ev.geometry, thumbSize, span);
    return e;
}

bool prepareCatalogue(Catalogue& c, const std::vector<evolve::Gene>& genes, const std::vector<Objective>& objectives,
                      const std::vector<std::string>& metricNames)
{
    std::vector<std::string> params;
    for (const auto& g : genes) params.push_back(g.label);
    std::vector<std::string> metrics;
    std::vector<int> goals;
    for (const auto& o : objectives) metrics.push_back(o.name), goals.push_back(o.maximize ? 1 : -1);
    for (const auto& m : metricNames) metrics.push_back(m), goals.push_back(0);
    const bool same = c.paramNames == params && c.metricNames == metrics;
    if (!same) {
        c.entries.clear();
        c.k = 0;
    }
    c.paramNames = params;
    c.metricNames = metrics;
    c.metricGoals = goals;
    return same;
}

}  // namespace dn::nodes::explore
