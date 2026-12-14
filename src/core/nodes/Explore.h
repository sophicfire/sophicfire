// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 72C (docs/commands/batch72_node_ecosystem.md, "72C 设计空间"): exploring a design space with the Evolutionary
// Solver node (core/nodes/Evolve.h), beyond one best answer.
//
//   - Several objectives: every number flowing into the solver's Fitness input is one objective (several links, or a
//     list), each minimised or maximised. The search is the published NSGA-II method (Deb et al. 2002): a population
//     ranked by non-dominated sorting, ties broken by crowding distance, parents by binary tournament on (rank,
//     crowding), children by simulated binary crossover and polynomial mutation, parents and children merged and the
//     best half kept. Every non-dominated genome seen is kept in an archive: its non-dominated set is the Pareto front.
//   - Interactive evolution: a generation of candidates drawn as thumbnails (from one fixed view, no renderer: the 71E
//     software rasteriser); the user or the AI picks a few, the next generation is bred from the picks only.
//   - A catalogue of solutions: each record keeps the genes (parameters), the objectives and the extra metrics (the
//     solver's Metrics input), a thumbnail (a PNG, base64 in the record), and where it came from. It is filtered by
//     conditions ("Area > 1000 and Cost < 5"), clustered (k-means on the min-max normalised parameters and metrics, k
//     chosen by the silhouette when not given) with a representative per cluster, and a record restores its solution
//     (the genes put back into the graph). It is kept in the solver node's props (so it is saved with the graph, in the
//     document) and can be written to a file of its own (format "sophicfire-explore", version 1).
//
// Ideas only from the public documentation of third-party add-ons (Octopus, Wallacei: several objectives, the Pareto
// front, parallel coordinates; Biomorpher: breeding from picked thumbnails; Design Space Exploration, Libra: a catalogue
// clustered and filtered) and from the published algorithms (NSGA-II, k-means, the silhouette). Our own code. No Qt.

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/nodes/Evolve.h"
#include "core/nodes/NodeKinds.h"

class ON_Geometry;

namespace dn::nodes::explore {

// ---- what the solver node gives

struct Objective {
    std::string name;
    bool maximize = false;
    bool operator==(const Objective&) const = default;
};
// The numbers flowing into the solver's Fitness input now (computed): every link's numbers in wiring order.
std::vector<double> objectiveValues(const Graph& g, NodeId solver);
// The objectives: one per number of objectiveValues. Names from prop "evolve.objective_names" (comma separated), else
// each link's source ("Area", or "Area 2" for a link giving several); goals from "evolve.goals" ("max,min,min"), else
// "evolve.goal" for every one. `count` overrides how many (when the graph is not computed yet).
std::vector<Objective> objectivesOf(const Graph& g, NodeId solver, int count = -1);
// The extra numbers into the Metrics input, named like the objectives (prop "evolve.metric_names").
std::vector<std::pair<std::string, double>> metricValues(const Graph& g, NodeId solver);
// The geometry a solution is drawn and compared by: the Show input when linked, else every previewed node's geometry.
std::vector<std::shared_ptr<const ON_Geometry>> shownGeometry(const Graph& g, NodeId solver);
// A short text of geometry, the same when the geometry is the same (counts, bounding boxes, areas and volumes rounded):
// restoring a solution is checked by it.
std::string shapeSignature(const std::vector<std::shared_ptr<const ON_Geometry>>& geometry);

// ---- NSGA-II

// a dominates b when it is no worse in every objective and better in one (all minimised).
bool dominates(const std::vector<double>& a, const std::vector<double>& b);
// The fronts: indices of the rows, front 0 (non-dominated) first (fast non-dominated sort).
std::vector<std::vector<int>> nonDominatedSort(const std::vector<std::vector<double>>& objectives);
// The crowding distance of each member of one front (same order as `front`); the ends get infinity.
std::vector<double> crowdingDistance(const std::vector<std::vector<double>>& objectives, const std::vector<int>& front);

// Card 77J (NSGA-III, Deb & Jain 2014, the published method): the reference points on the unit simplex of `m`
// objectives, `divisions` parts a side (Das and Dennis' lattice: every point whose coordinates are multiples of
// 1/divisions summing to 1). divisions <= 0: the most whose count stays at or below `atMost`.
std::vector<std::vector<double>> referencePoints(int m, int divisions, int atMost = 0);
// The NSGA-III choice of `count` members of the last front `last` that fits, given the members already chosen
// (`chosen`, from the better fronts): objectives translated by the ideal point, normalised by the hyperplane through the
// extreme points (their intercepts; the largest value when that fails), each member associated with the reference line
// nearest it (perpendicular distance), then the reference points with the fewest members chosen filled first (the
// nearest member when it has none yet, else one at random). Indices into `objectives` (all minimised).
std::vector<int> referenceNiching(const std::vector<std::vector<double>>& objectives, const std::vector<int>& chosen, const std::vector<int>& last,
                                  int count, const std::vector<std::vector<double>>& refs, unsigned seed);

// Card 77J: the hypervolume of a set of points (all minimised) against reference point `ref`: the volume of the region
// they dominate inside the box up to `ref` (points not better than `ref` in every objective add nothing). Exact for 1 to
// 3 objectives (a sweep; slices along the third); more: an estimate from `samples` random points (seeded, so the same
// set gives the same number).
double hypervolume(const std::vector<std::vector<double>>& points, const std::vector<double>& ref, int samples = 20000, unsigned seed = 1);
// The reference point a front's hypervolume is measured from: each objective's worst value plus `margin` of its range
// (a range of 0: margin of the value's size, at least `margin`).
std::vector<double> hypervolumeReference(const std::vector<std::vector<double>>& points, double margin = 0.1);

struct Solution {
    std::vector<double> genes;
    std::vector<double> objectives;  // as the user reads them (a maximised one is not negated)
    int rank = 0;
    double crowding = 0;
    int generation = 0;
};

struct ParetoSettings {
    int population = 40, generations = 30;
    double crossover = 0.9;   // the chance two parents are crossed (simulated binary crossover)
    double mutation = -1;     // the chance a gene mutates (-1: one over the number of genes)
    double etaC = 15, etaM = 20;  // distribution indices of the crossover and the mutation
    unsigned seed = 1;
    int archive = 200;        // the most front members kept (thinned by crowding)
    // Genomes put into the first population (the user's picks of an earlier round: the search starts around them);
    // the rest is random.
    std::vector<std::vector<double>> seeds;
    // Card 77J: how the last front that fits is cut: "auto" (reference points for 3 or more objectives, else crowding),
    // "crowding" (NSGA-II) or "reference" (NSGA-III). divisions: the reference lattice's parts a side (0: chosen so
    // there are about as many reference points as the population).
    std::string niching = "auto";
    int divisions = 0;
};
struct ParetoRecord {
    std::vector<Objective> objectives;
    std::vector<Solution> front;       // non-dominated, sorted by the first objective
    std::vector<int> frontSizes;       // per generation: how many in the archive's front
    int evaluations = 0;
    bool stopped = false;
    // Card 77J: the front's hypervolume (objectives as the user reads them, a maximised one negated, so larger is better
    // either way), measured from `hvReference` (hypervolumeReference of the final front, kept for every generation so they
    // compare); per generation in `hvHistory`. "crowding" or "reference": the niching used.
    double hypervolume = 0;
    std::vector<double> hvReference;
    std::vector<double> hvHistory;
    std::string niching;
};
using MultiFitness = std::function<std::optional<std::vector<double>>(const std::vector<double>&)>;
// Runs the search. `fitness` gives a genome's objectives (nothing: it failed and is dropped); `progress` is told each
// generation and stops it when it returns false.
ParetoRecord runPareto(const ParetoSettings& s, const std::vector<evolve::Gene>& genes, const std::vector<Objective>& objectives,
                       const MultiFitness& fitness, const std::function<bool(int generation, const ParetoRecord&)>& progress = {});

// The front kept in the solver node's props ("evolve.front": a line a solution, "objectives:genes"; and
// "evolve.objective_names" left as the user set them): the node's Pareto Front and Pareto Genes outputs read it.
// Card 77J: "evolve.hypervolume" too (the number, then the reference point).
void frontToProps(const ParetoRecord& r, std::map<std::string, std::string>& props);
std::vector<Solution> frontFromProps(const Node& n);

// A fitness over a graph (a copy the search may change): sets the genes, computes, reads every number into Fitness.
MultiFitness graphObjectives(Graph& g, NodeId solver, const std::vector<evolve::Gene>& genes, EvalContext& ctx);

// ---- interactive evolution

// A first generation spread over the ranges (Latin hypercube: each gene's range cut in `count` strata, one sample each).
std::vector<std::vector<double>> firstGeneration(const std::vector<evolve::Gene>& genes, int count, unsigned seed);
// The next generation from the picks: the picks themselves first (when `keepPicks`), then children of two picks (a
// blend of each gene) mutated by a normal step of `mutation` times the gene's range. One pick: its mutants.
std::vector<std::vector<double>> breed(const std::vector<evolve::Gene>& genes, const std::vector<std::vector<double>>& picks, int count,
                                       double mutation, unsigned seed, bool keepPicks = true);

// ---- the catalogue

struct Entry {
    int id = 0;
    std::string source;      // "pareto", "interactive", "added"
    int round = 0;           // the exploration round (each op=run or breeding is one)
    int generation = 0;      // interactive: the generation; pareto: the generation it was found in
    std::vector<double> params;
    std::vector<double> metrics;  // the objectives, then the extra metrics (Catalogue::metricNames)
    std::string thumbnail;   // PNG bytes (base64 in the file)
    std::string shape;       // shapeSignature of its geometry
    int cluster = -1;
    bool picked = false;
    bool pareto = false;     // on the Pareto front of its round
    std::string note;
};

struct Catalogue {
    std::string name = "Exploration";
    std::vector<std::string> paramNames;
    std::vector<std::string> metricNames;
    std::vector<int> metricGoals;  // per metric: 1 maximised objective, -1 minimised objective, 0 a plain metric
    std::vector<Entry> entries;
    int nextId = 1;
    int round = 0;           // the last round
    std::string mode;        // the last round's: "pareto" or "interactive"
    int k = 0;               // the clustering's k (0: not clustered)

    const Entry* find(int id) const;
    Entry* find(int id);
    int indexOf(int id) const;  // -1 when none
    // Adds an entry (its id given here). Entries with the same params as one kept are not added twice: that one's id.
    int add(Entry e);
    std::vector<int> picked() const;  // ids
    // The value of a column by name (a parameter or a metric, any case); nothing when there is no such column.
    std::optional<double> value(const Entry& e, const std::string& column) const;
    std::vector<std::string> columns() const;  // parameters, then metrics
};

constexpr const char* kCatalogueFormat = "sophicfire-explore";
constexpr const char* kCatalogueProp = "explore.catalogue";
constexpr size_t kMaxEntries = 600;  // the oldest unpicked entries go first beyond this

std::string writeCatalogue(const Catalogue& c, bool thumbnails = true);
bool readCatalogue(const std::string& text, Catalogue& out, std::string* why = nullptr);
// In the solver node's props.
Catalogue catalogueOf(const Node& solver);
void storeCatalogue(Graph& g, NodeId solver, const Catalogue& c);

// Conditions joined by "and" (or ","): <column> <op> <number>, op one of > >= < <= = == !=. Column names any case;
// a name with spaces in quotes. Nothing and `why` when it cannot be read or names no column.
struct Condition {
    std::string column, op;
    double value = 0;
};
std::optional<std::vector<Condition>> parseFilter(const Catalogue& c, const std::string& text, std::string* why = nullptr);
// The ids of the entries passing every condition (empty text: all), in catalogue order.
std::vector<int> filterIds(const Catalogue& c, const std::string& text, std::string* why = nullptr);

// k-means (k-means++ seeding, seeded; best of a few starts) on the rows of the given entries: their params and metrics,
// each column normalised to 0..1 over those entries. k 0: the k from 2 to `maxK` with the best mean silhouette.
struct Clusters {
    int k = 0;
    std::vector<int> ids;             // the entries clustered
    std::vector<int> label;           // per entry of `ids`
    std::vector<int> representative;  // per cluster: the id nearest its centre
    std::vector<int> sizes;
    double silhouette = 0;
};
Clusters cluster(const Catalogue& c, const std::vector<int>& ids, int k = 0, unsigned seed = 1, int maxK = 6);
// Writes the labels into the catalogue's entries (the others -1).
void applyClusters(Catalogue& c, const Clusters& cl);
// `n` entries that stand for the given ones: the representatives of an n-means clustering (fewer when fewer entries).
std::vector<int> representatives(const Catalogue& c, const std::vector<int>& ids, int n, unsigned seed = 1);

// One line about an entry for MCP and the command line: "#12 (round 2, pareto) W 24 · D 18 · F 6 -> Area 2592 · Facade 1764".
std::string entryLine(const Catalogue& c, const Entry& e);

// ---- thumbnails (drawn with no renderer)
// The geometry from the fixed south-west view (71E's rasteriser; card 77J: curves as lines and points as dots too), a PNG
// (zlib-compressed) of size x size.
std::string thumbnailPng(const std::vector<std::shared_ptr<const ON_Geometry>>& geometry, int size = 96, double span = 0);
// The span that fits every one of these sets of geometry drawn at one scale (their largest bounding-box diagonal).
double commonSpan(const std::vector<std::vector<std::shared_ptr<const ON_Geometry>>>& sets);
std::string base64(const std::string& bytes);
std::string unbase64(const std::string& text);

// ---- one solution computed (the window's runs and the tests)
struct Evaluated {
    std::vector<double> objectives, metrics;  // metrics: the extra ones only
    std::vector<std::shared_ptr<const ON_Geometry>> geometry;
    bool ok = false;
};
// Sets the genes in `g`, computes it, reads the objectives, the metrics and the shown geometry.
Evaluated evaluate(Graph& g, NodeId solver, const std::vector<evolve::Gene>& genes, const std::vector<double>& values, EvalContext& ctx);
// An entry from a computed solution (its thumbnail drawn when `thumbSize` > 0).
Entry makeEntry(const Evaluated& ev, const std::vector<double>& values, int thumbSize = 96, double span = 0);
// The catalogue's columns for these genes and objectives (a new catalogue, or one whose genes changed: its entries
// dropped); `metricNames` the extra metrics. True when the catalogue's columns were kept.
bool prepareCatalogue(Catalogue& c, const std::vector<evolve::Gene>& genes, const std::vector<Objective>& objectives,
                      const std::vector<std::string>& metricNames);

}  // namespace dn::nodes::explore
