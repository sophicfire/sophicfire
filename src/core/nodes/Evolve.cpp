// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card N: the evolutionary solver (Evolve.h).
#include "core/nodes/Evolve.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <set>
#include <sstream>

#include "core/Tr.h"
#include "core/nodes/Evaluator.h"

namespace dn::nodes::evolve {

namespace {

double numberIn(const Graph& g, NodeId id, const char* input, double fallback)
{
    const Data d = g.inputData(id, input);
    if (d.empty()) return fallback;
    const auto v = convert(d[0], Type::Number);
    return v ? *v->asNumber() : fallback;
}

std::vector<double> numbersOf(const std::string& text)
{
    std::vector<double> out;
    std::stringstream ss(text);
    std::string part;
    while (std::getline(ss, part, ',')) {
        char* end = nullptr;
        const double v = std::strtod(part.c_str(), &end);
        if (end != part.c_str()) out.push_back(v);
    }
    return out;
}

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

double rounded(double v, int decimals)
{
    if (decimals < 0) return v;
    const double f = std::pow(10.0, decimals);
    return std::round(v * f) / f;
}

// A uniform number in [0, 1) from the 64-bit generator, the same on every machine.
double uniform(std::mt19937_64& r) { return double(r() >> 11) * (1.0 / 9007199254740992.0); }
double normal(std::mt19937_64& r)
{
    const double u1 = std::max(1e-300, uniform(r)), u2 = uniform(r);
    return std::sqrt(-2 * std::log(u1)) * std::cos(2 * 3.14159265358979323846 * u2);
}

void collect(const Graph& g, NodeId id, std::vector<Gene>& out, std::set<NodeId>& seen)
{
    if (!seen.insert(id).second) return;
    const Node* n = g.node(id);
    if (!n) return;
    if (n->kind == "slider") {
        Gene ge;
        ge.node = id;
        double lo = numberIn(g, id, "Min", 0), hi = numberIn(g, id, "Max", 10);
        if (lo > hi) std::swap(lo, hi);
        ge.min = lo;
        ge.max = hi;
        const std::string d = n->prop("slider.decimals");
        ge.decimals = d.empty() ? -1 : std::atoi(d.c_str());
        ge.label = n->prop("name", "Slider " + std::to_string(id));
        out.push_back(ge);
        return;
    }
    if (n->kind == "input.genepool") {
        const int count = std::clamp(std::atoi(n->prop("genes.count", "5").c_str()), 1, 1000);
        const double lo = std::strtod(n->prop("genes.min", "0").c_str(), nullptr), hi = std::strtod(n->prop("genes.max", "1").c_str(), nullptr);
        const std::string d = n->prop("genes.decimals", "2");
        for (int i = 0; i < count; ++i) {
            Gene ge;
            ge.node = id;
            ge.index = i;
            ge.min = std::min(lo, hi);
            ge.max = std::max(lo, hi);
            ge.decimals = d.empty() ? -1 : std::atoi(d.c_str());
            ge.label = n->prop("name", "Gene Pool") + " [" + std::to_string(i) + "]";
            out.push_back(ge);
        }
        return;
    }
    // Through anything else (List, reroute points ...): its inputs' sources, in input order.
    const NodeKind* k = g.kindOf(id);
    if (!k) return;
    for (const Port& p : k->inputs)
        for (const Link& l : g.linksInto(id, p.name)) collect(g, l.from, out, seen);
}

std::vector<double> genePoolValues(const Node& n, int count, double lo)
{
    std::vector<double> v = numbersOf(n.prop("genes.values"));
    v.resize(size_t(count), lo);
    return v;
}

}  // namespace

std::vector<Gene> solverGenes(const Graph& g, NodeId solver, std::string* why)
{
    std::vector<Gene> out;
    const auto l = g.linkInto(solver, "Genome");
    if (!l) {
        if (why) *why = tr("Link sliders or gene pools (directly or through a List) to the solver's Genome input.");
        return out;
    }
    std::set<NodeId> seen{solver};
    collect(g, l->from, out, seen);
    if (out.empty() && why) *why = tr("There are no sliders or gene pools upstream of the Genome input.");
    for (const Gene& ge : out)
        if (!(ge.max > ge.min)) {
            if (why) *why = tr("A gene's range is empty (its Min equals its Max).");
            return {};
        }
    return out;
}

std::vector<double> currentGenes(const Graph& g, const std::vector<Gene>& genes)
{
    std::vector<double> v;
    for (const Gene& ge : genes) {
        const Node* n = g.node(ge.node);
        if (!n) {
            v.push_back(ge.min);
            continue;
        }
        if (ge.index < 0) v.push_back(numberIn(g, ge.node, "Value", ge.min));
        else {
            const int count = std::clamp(std::atoi(n->prop("genes.count", "5").c_str()), 1, 1000);
            v.push_back(genePoolValues(*n, count, ge.min)[size_t(ge.index)]);
        }
    }
    return v;
}

void setGenes(Graph& g, const std::vector<Gene>& genes, const std::vector<double>& values)
{
    std::map<NodeId, std::vector<double>> pools;
    for (size_t i = 0; i < genes.size() && i < values.size(); ++i) {
        const Gene& ge = genes[i];
        const double v = rounded(std::clamp(values[i], ge.min, ge.max), ge.decimals);
        if (ge.index < 0) g.setValue(ge.node, "Value", {Value::number(v)});
        else {
            auto it = pools.find(ge.node);
            if (it == pools.end()) {
                const Node* n = g.node(ge.node);
                const int count = n ? std::clamp(std::atoi(n->prop("genes.count", "5").c_str()), 1, 1000) : 1;
                it = pools.emplace(ge.node, n ? genePoolValues(*n, count, ge.min) : std::vector<double>(1)).first;
            }
            if (size_t(ge.index) < it->second.size()) it->second[size_t(ge.index)] = v;
        }
    }
    for (const auto& [id, vals] : pools) g.setProp(id, "genes.values", numbersText(vals));
}

std::optional<double> fitnessOf(const Graph& g, NodeId solver)
{
    const auto l = g.linkInto(solver, "Fitness");
    const Data d = l ? [&] {
        const NodeKind* k = g.kindOf(l->from);
        const NodeState* s = g.state(l->from);
        const int o = k ? k->outputIndex(l->out) : -1;
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : Data{};
    }()
                     : g.inputData(solver, "Fitness");
    if (d.empty()) return std::nullopt;
    const auto v = convert(d[0], Type::Number);
    if (!v || !std::isfinite(*v->asNumber())) return std::nullopt;
    return *v->asNumber();
}

Settings Settings::fromProps(const Node& n)
{
    Settings s;
    auto num = [&](const char* k, double fallback) {
        const std::string t = n.prop(k);
        return t.empty() ? fallback : std::strtod(t.c_str(), nullptr);
    };
    s.maximize = n.prop("evolve.goal") == "max";
    s.annealing = n.prop("evolve.method") == "annealing";
    s.population = std::clamp(int(num("evolve.population", s.population)), 2, 1000);
    s.generations = std::clamp(int(num("evolve.generations", s.generations)), 1, 10000);
    s.mutation = std::clamp(num("evolve.mutation", s.mutation), 0.0, 1.0);
    s.crossover = std::clamp(num("evolve.crossover", s.crossover), 0.0, 1.0);
    s.elite = std::clamp(int(num("evolve.elite", s.elite)), 0, s.population - 1);
    s.temperature = std::max(1e-9, num("evolve.temperature", s.temperature));
    s.cooling = std::clamp(num("evolve.cooling", s.cooling), 0.01, 0.9999);
    s.seed = unsigned(num("evolve.seed", s.seed));
    if (!n.prop("evolve.target").empty()) s.target = num("evolve.target", s.target);
    return s;
}

void Settings::toProps(std::map<std::string, std::string>& p) const
{
    auto put = [&](const char* k, double v) { p[k] = numbersText({v}); };
    p["evolve.goal"] = maximize ? "max" : "min";
    p["evolve.method"] = annealing ? "annealing" : "genetic";
    put("evolve.population", population);
    put("evolve.generations", generations);
    put("evolve.mutation", mutation);
    put("evolve.crossover", crossover);
    put("evolve.elite", elite);
    put("evolve.temperature", temperature);
    put("evolve.cooling", cooling);
    put("evolve.seed", seed);
    if (std::isfinite(target)) put("evolve.target", target);
    else p.erase("evolve.target");
}

Record run(const Settings& s, const std::vector<Gene>& genes, const std::function<std::optional<double>(const std::vector<double>&)>& fitness,
           const std::function<bool(int, const Record&)>& progress)
{
    Record rec;
    if (genes.empty()) return rec;
    std::mt19937_64 rng(s.seed);
    const bool maxi = s.maximize;
    auto better = [maxi](double a, double b) { return maxi ? a > b : a < b; };
    auto clampRound = [&](std::vector<double>& g) {
        for (size_t i = 0; i < g.size(); ++i) g[i] = rounded(std::clamp(g[i], genes[i].min, genes[i].max), genes[i].decimals);
    };
    std::map<std::vector<double>, std::optional<double>> cache;
    auto evaluate = [&](const std::vector<double>& g) {
        const auto it = cache.find(g);
        if (it != cache.end()) return it->second;
        const auto f = fitness(g);
        ++rec.evaluations;
        cache[g] = f;
        return f;
    };
    auto remember = [&](const std::vector<double>& g, double f, int gen) {
        for (const Genome& t : rec.top)
            if (t.genes == g) return;
        rec.top.push_back({g, f, gen});
        std::stable_sort(rec.top.begin(), rec.top.end(), [&](const Genome& a, const Genome& b) { return better(a.fitness, b.fitness); });
        if (rec.top.size() > 20) rec.top.resize(20);
    };
    auto reached = [&](double f) { return std::isfinite(s.target) && (maxi ? f >= s.target : f <= s.target); };
    auto randomGenome = [&] {
        std::vector<double> g(genes.size());
        for (size_t i = 0; i < genes.size(); ++i) g[i] = genes[i].min + (genes[i].max - genes[i].min) * uniform(rng);
        clampRound(g);
        return g;
    };
    auto mutate = [&](std::vector<double>& g, double share, double size) {
        bool any = false;
        for (size_t i = 0; i < g.size(); ++i)
            if (uniform(rng) < share) {
                const double range = genes[i].max - genes[i].min;
                double step = normal(rng) * size * range;
                // Whole-number genes move at least one step.
                if (genes[i].decimals >= 0 && std::abs(step) < std::pow(10.0, -genes[i].decimals))
                    step = (uniform(rng) < 0.5 ? -1 : 1) * std::pow(10.0, -genes[i].decimals);
                g[i] += step;
                any = true;
            }
        if (!any) {
            const size_t i = size_t(uniform(rng) * double(g.size())) % g.size();
            g[i] += normal(rng) * size * (genes[i].max - genes[i].min);
        }
        clampRound(g);
    };

    if (!s.annealing) {
        struct Ind {
            std::vector<double> g;
            double f;
        };
        std::vector<Ind> pop;
        for (int i = 0; i < s.population; ++i) {
            std::vector<double> g = randomGenome();
            if (const auto f = evaluate(g)) pop.push_back({g, *f});
        }
        for (int gen = 0; gen < s.generations; ++gen) {
            if (pop.empty()) break;
            std::stable_sort(pop.begin(), pop.end(), [&](const Ind& a, const Ind& b) { return better(a.f, b.f); });
            double sum = 0;
            for (const Ind& i : pop) sum += i.f;
            rec.best.push_back(pop[0].f);
            rec.average.push_back(sum / double(pop.size()));
            for (size_t i = 0; i < pop.size() && i < 5; ++i) remember(pop[i].g, pop[i].f, gen);
            if (progress && !progress(gen, rec)) {
                rec.stopped = true;
                break;
            }
            if (reached(pop[0].f) || gen + 1 == s.generations) break;
            // Breed the next generation: the elite kept, the rest from tournaments of three.
            auto pick = [&]() -> const Ind& {
                const Ind* best = nullptr;
                for (int t = 0; t < 3; ++t) {
                    const Ind& c = pop[size_t(uniform(rng) * double(pop.size())) % pop.size()];
                    if (!best || better(c.f, best->f)) best = &c;
                }
                return *best;
            };
            std::vector<Ind> next(pop.begin(), pop.begin() + std::min<long>(long(pop.size()), s.elite));
            // Mutations shrink as the generations go by.
            const double size = 0.25 * (1.0 - 0.8 * double(gen) / double(std::max(1, s.generations - 1)));
            int tries = 0;
            while (int(next.size()) < s.population && tries++ < s.population * 20) {
                std::vector<double> child = pick().g;
                if (uniform(rng) < s.crossover) {
                    const std::vector<double>& other = pick().g;
                    for (size_t i = 0; i < child.size(); ++i) {
                        const double r = uniform(rng);
                        if (r < 0.35) child[i] = other[i];
                        else if (r < 0.7) {
                            const double a = uniform(rng);
                            child[i] = child[i] * a + other[i] * (1 - a);
                        }
                    }
                }
                mutate(child, s.mutation, size);
                if (const auto f = evaluate(child)) next.push_back({child, *f});
            }
            pop = std::move(next);
        }
    } else {
        std::vector<double> cur = randomGenome();
        std::optional<double> fc = evaluate(cur);
        for (int tries = 0; !fc && tries < 50; ++tries) fc = evaluate(cur = randomGenome());
        if (!fc) return rec;
        std::vector<double> best = cur;
        double fb = *fc;
        double scale = std::max(1e-9, std::abs(*fc));
        double temp = s.temperature * scale;
        for (int round = 0; round < s.generations; ++round) {
            double sum = 0;
            int n = 0;
            for (int step = 0; step < s.population; ++step) {
                std::vector<double> cand = cur;
                mutate(cand, std::max(1.0 / double(genes.size()), s.mutation), 0.3 * std::sqrt(temp / (s.temperature * scale)) + 0.01);
                const auto f = evaluate(cand);
                if (!f) continue;
                sum += *f;
                ++n;
                const double delta = maxi ? *fc - *f : *f - *fc;  // > 0: worse
                if (delta <= 0 || uniform(rng) < std::exp(-delta / std::max(1e-12, temp))) {
                    cur = cand;
                    fc = f;
                }
                if (better(*f, fb)) {
                    fb = *f;
                    best = cand;
                }
            }
            rec.best.push_back(fb);
            rec.average.push_back(n ? sum / n : fb);
            remember(best, fb, round);
            remember(cur, *fc, round);
            if (progress && !progress(round, rec)) {
                rec.stopped = true;
                break;
            }
            if (reached(fb)) break;
            temp *= s.cooling;
        }
    }
    return rec;
}

std::function<std::optional<double>(const std::vector<double>&)> graphFitness(Graph& g, NodeId solver, const std::vector<Gene>& genes, EvalContext& ctx)
{
    return [&g, solver, genes, &ctx](const std::vector<double>& values) -> std::optional<double> {
        setGenes(g, genes, values);
        Evaluator ev(g);
        ev.runAll(ctx);
        if (ev.stopped()) return std::nullopt;
        return fitnessOf(g, solver);
    };
}

std::vector<double> landscape(const std::vector<Gene>& genes, int n, const std::function<std::optional<double>(const std::vector<double>&)>& fitness,
                              const std::vector<double>& others, const std::function<bool(double)>& progress)
{
    std::vector<double> out;
    if (genes.size() < 2 || n < 2) return out;
    std::vector<double> g = others;
    g.resize(genes.size(), 0);
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            g[0] = genes[0].min + (genes[0].max - genes[0].min) * double(i) / double(n - 1);
            g[1] = genes[1].min + (genes[1].max - genes[1].min) * double(j) / double(n - 1);
            const auto f = fitness(g);
            out.push_back(f ? *f : std::numeric_limits<double>::quiet_NaN());
        }
        if (progress && !progress(double(j + 1) / double(n))) break;
    }
    return out;
}

void recordToProps(const Record& r, std::map<std::string, std::string>& props)
{
    props["evolve.best"] = numbersText(r.best);
    props["evolve.average"] = numbersText(r.average);
    std::string top;
    for (const Genome& gm : r.top) top += numbersText({gm.fitness, double(gm.generation)}) + ":" + numbersText(gm.genes) + "\n";
    props["evolve.top"] = top;
}

Record recordFromProps(const Node& n)
{
    Record r;
    r.best = numbersOf(n.prop("evolve.best"));
    r.average = numbersOf(n.prop("evolve.average"));
    std::stringstream ss(n.prop("evolve.top"));
    std::string line;
    while (std::getline(ss, line)) {
        const size_t c = line.find(':');
        if (c == std::string::npos) continue;
        const auto head = numbersOf(line.substr(0, c));
        if (head.empty()) continue;
        r.top.push_back({numbersOf(line.substr(c + 1)), head[0], head.size() > 1 ? int(head[1]) : 0});
    }
    return r;
}

}  // namespace dn::nodes::evolve
