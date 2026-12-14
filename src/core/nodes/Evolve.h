// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 24 card N (docs/commands/model_inputs_nodes.md): the evolutionary solver. A Solver node takes a Genome input
// (linked, directly or through List / reroute points, from sliders, integer sliders and gene pools: its genes) and a
// Fitness number. Solving changes the genes, computes the graph and reads the fitness, again and again, to find the
// genes that make it smallest (or largest). Two ways: a genetic search (a population bred over generations by
// selection, crossover and mutation, the best few kept) and simulated annealing (one genome stepping at random, worse
// steps taken less and less often as it cools). Written from the general, public description of these methods.

#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/nodes/NodeKinds.h"

namespace dn::nodes::evolve {

// One gene: a slider's Value (index -1) or one of a gene pool's genes, with its range.
struct Gene {
    NodeId node = 0;
    int index = -1;
    double min = 0, max = 1;
    int decimals = -1;  // round to this many decimals (-1: no rounding); integers: 0
    std::string label;
};
// The genes upstream of the solver's Genome input, in link order. Empty with `why` when there are none.
std::vector<Gene> solverGenes(const Graph& g, NodeId solver, std::string* why = nullptr);
std::vector<double> currentGenes(const Graph& g, const std::vector<Gene>& genes);
// Puts gene values into the graph (sliders' Value, gene pools' props); the nodes become dirty.
void setGenes(Graph& g, const std::vector<Gene>& genes, const std::vector<double>& values);
// The number flowing into the solver's Fitness input now (computed), if any.
std::optional<double> fitnessOf(const Graph& g, NodeId solver);

struct Settings {
    bool maximize = false;
    bool annealing = false;  // simulated annealing instead of the genetic search
    int population = 30, generations = 40;
    double mutation = 0.15;   // the share of genes changed in a child
    double crossover = 0.7;   // the chance a child mixes two parents (else it copies one)
    int elite = 2;            // the best kept unchanged into the next generation
    double temperature = 1.0, cooling = 0.95;  // annealing: start temperature (as a share of the fitness range), cooling per round
    unsigned seed = 1;
    // Stop early once the best fitness reaches this (minimising: at or below; maximising: at or above). NaN: never.
    double target = std::numeric_limits<double>::quiet_NaN();
    static Settings fromProps(const Node& n);
    void toProps(std::map<std::string, std::string>& props) const;
};

struct Genome {
    std::vector<double> genes;
    double fitness = 0;
    int generation = 0;
};
struct Record {
    std::vector<double> best, average;  // per generation (annealing: per round)
    std::vector<Genome> top;            // the best genomes found, best first, different from each other
    int evaluations = 0;
    bool stopped = false;
};

// Runs the search. `fitness` computes a genome's fitness (nothing: it failed, the genome is dropped); `progress` is
// told each generation and stops the search when it returns false.
Record run(const Settings& s, const std::vector<Gene>& genes, const std::function<std::optional<double>(const std::vector<double>&)>& fitness,
           const std::function<bool(int generation, const Record&)>& progress = {});

// A fitness function over a graph (a copy the search may change): sets the genes, computes, reads the Fitness input.
std::function<std::optional<double>(const std::vector<double>&)> graphFitness(Graph& g, NodeId solver, const std::vector<Gene>& genes, EvalContext& ctx);

// Two genes: the fitness over an n x n grid of their ranges (row by row, the first gene across), for the landscape view.
std::vector<double> landscape(const std::vector<Gene>& genes, int n, const std::function<std::optional<double>(const std::vector<double>&)>& fitness,
                              const std::vector<double>& others, const std::function<bool(double)>& progress = {});

// The record kept in the solver node's props (so the window shows it again, and it is saved in the file).
void recordToProps(const Record& r, std::map<std::string, std::string>& props);
Record recordFromProps(const Node& n);

}  // namespace dn::nodes::evolve
