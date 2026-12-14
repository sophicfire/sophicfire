// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45F: tiling by adjacency rules (wave function collapse), see Wfc.h.
#include "core/Wfc.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace dn::wfc {

namespace {

std::uint64_t mix64(std::uint64_t x)
{
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}
double unit(std::uint64_t a, std::uint64_t b, std::uint64_t c)
{
    return double(mix64(mix64(mix64(a) ^ b) ^ c) >> 11) * (1.0 / 9007199254740992.0);
}

std::vector<std::string> alternatives(const std::string& s)
{
    std::vector<std::string> out;
    size_t from = 0;
    for (;;) {
        const size_t bar = s.find('|', from);
        out.push_back(s.substr(from, bar == std::string::npos ? std::string::npos : bar - from));
        if (bar == std::string::npos) break;
        from = bar + 1;
    }
    return out;
}

}  // namespace

bool labelsFit(const std::string& a, const std::string& b, bool reverseMatch)
{
    for (const std::string& x : alternatives(a))
        for (std::string y : alternatives(b)) {
            if (reverseMatch) std::reverse(y.begin(), y.end());
            if (x == y) return true;
        }
    return false;
}

std::vector<Variant> variantsOf(const Rules& r)
{
    std::vector<Variant> out;
    for (size_t t = 0; t < r.tiles.size(); ++t) {
        const Tile& tile = r.tiles[t];
        const int turns = tile.rotate ? 4 : 1;
        std::vector<std::array<std::string, 4>> seen;
        for (int k = 0; k < turns; ++k) {
            Variant v;
            v.tile = int(t), v.turns = k, v.weight = tile.weight;
            // A quarter turn anticlockwise: what faced east faces north.
            for (int d = 0; d < 4; ++d) v.sides[size_t((d + k) % 4)] = tile.sides[size_t(d)];
            if (std::find(seen.begin(), seen.end(), v.sides) != seen.end()) continue;
            seen.push_back(v.sides);
            out.push_back(v);
        }
    }
    return out;
}

namespace {

class Solver {
public:
    Solver(const Rules& r, const Settings& s) : m_rules(r), m_s(s)
    {
        m_vars = variantsOf(r);
        m_T = int(m_vars.size());
        m_W = std::max(1, s.columns), m_H = std::max(1, s.rows);
        m_N = m_W * m_H;
        // fits[d][a] : variants b that may sit on side d of a.
        for (int d = 0; d < 4; ++d) {
            m_fits[size_t(d)].assign(size_t(m_T), {});
            for (int a = 0; a < m_T; ++a)
                for (int b = 0; b < m_T; ++b)
                    if (labelsFit(m_vars[size_t(a)].sides[size_t(d)], m_vars[size_t(b)].sides[size_t((d + 2) % 4)], r.reverseMatch))
                        m_fits[size_t(d)][size_t(a)].push_back(b);
        }
        m_dom.assign(size_t(m_N) * size_t(m_T), 1);
        m_count.assign(size_t(m_N), m_T);
        m_sumW.assign(size_t(m_N), 0);
        m_sumWlogW.assign(size_t(m_N), 0);
        double sw = 0, swl = 0;
        for (const Variant& v : m_vars) {
            const double w = std::max(v.weight, 1e-9);
            sw += w, swl += w * std::log(w);
        }
        std::fill(m_sumW.begin(), m_sumW.end(), sw);
        std::fill(m_sumWlogW.begin(), m_sumWlogW.end(), swl);
        m_noise.resize(size_t(m_N));
        for (int c = 0; c < m_N; ++c) m_noise[size_t(c)] = 1e-6 * unit(s.seed, 0x51ed, std::uint64_t(c));
    }

    Result run()
    {
        Result res;
        res.variants = m_vars;
        res.cells.assign(size_t(m_N), -1);
        if (m_T == 0) return fail(res, -1, "The rules have no tiles.");
        // Borders and fixed cells first: what cannot be is taken out before any choice.
        for (int c = 0; c < m_N; ++c) {
            const int i = c % m_W, j = c / m_W;
            for (int d = 0; d < 4; ++d) {
                const std::string& lab = m_rules.border[size_t(d)];
                if (lab.empty()) continue;
                const bool onEdge = (d == East && i == m_W - 1) || (d == West && i == 0) || (d == North && j == m_H - 1) || (d == South && j == 0);
                if (!onEdge) continue;
                for (int t = 0; t < m_T; ++t)
                    if (has(c, t) && !labelsFit(m_vars[size_t(t)].sides[size_t(d)], lab, false)) remove(c, t);
            }
        }
        for (const Fixed& f : m_s.fixed) {
            if (f.column < 0 || f.column >= m_W || f.row < 0 || f.row >= m_H) continue;
            const int c = f.row * m_W + f.column;
            for (int t = 0; t < m_T; ++t)
                if (has(c, t) && m_rules.tiles[size_t(m_vars[size_t(t)].tile)].name != f.tile) remove(c, t);
        }
        for (int c = 0; c < m_N; ++c)
            if (m_count[size_t(c)] == 0) return fail(res, c, "no tile fits the border or the fixed tile there");
        for (int c = 0; c < m_N; ++c) m_queue.push_back(c);
        if (int bad = propagate(); bad >= 0) return fail(res, bad, "the border and fixed tiles leave nothing that fits there");
        m_trail.clear();  // what was taken out before the first choice is never put back

        std::uint64_t pick = 0;
        for (;;) {
            const int c = lowestEntropy();
            if (c < 0) break;  // every cell holds one tile
            // Pick a tile by weight.
            double total = 0;
            for (int t = 0; t < m_T; ++t)
                if (has(c, t)) total += std::max(m_vars[size_t(t)].weight, 1e-9);
            double x = unit(m_s.seed, 0xc401ce, pick++) * total;
            int chosen = -1;
            for (int t = 0; t < m_T; ++t)
                if (has(c, t)) {
                    chosen = t;
                    x -= std::max(m_vars[size_t(t)].weight, 1e-9);
                    if (x < 0) break;
                }
            ++m_choices;
            m_decisions.push_back({m_trail.size(), c, chosen});
            for (int t = 0; t < m_T; ++t)
                if (t != chosen && has(c, t)) remove(c, t);
            m_queue.push_back(c);
            int bad = propagate();
            while (bad >= 0) {
                m_lastBad = bad;
                // Undo the last choice and rule its tile out there; further back while that fails too.
                if (m_decisions.empty()) return fail(res, m_lastBad, "every way of tiling runs out of tiles there");
                if (m_backtracks >= m_s.maxBacktracks)
                    return fail(res, m_lastBad, "gave up after " + std::to_string(m_backtracks) + " undone choices; it ran out of tiles there");
                ++m_backtracks;
                const Decision d = m_decisions.back();
                m_decisions.pop_back();
                undoTo(d.trail);
                m_queue.clear();
                remove(d.cell, d.tile);
                if (m_count[size_t(d.cell)] == 0) {
                    bad = d.cell;
                    continue;
                }
                m_queue.push_back(d.cell);
                bad = propagate();
            }
        }
        res.solved = true;
        for (int c = 0; c < m_N; ++c)
            for (int t = 0; t < m_T; ++t)
                if (has(c, t)) {
                    res.cells[size_t(c)] = t;
                    break;
                }
        res.choices = m_choices, res.backtracks = m_backtracks;
        char b[200];
        std::snprintf(b, sizeof b, "Tiled %d x %d cells with %d choices and %d undone.", m_W, m_H, m_choices, m_backtracks);
        res.report = b;
        return res;
    }

private:
    struct Decision {
        size_t trail;
        int cell, tile;
    };
    const Rules& m_rules;
    const Settings& m_s;
    std::vector<Variant> m_vars;
    int m_T = 0, m_W = 1, m_H = 1, m_N = 1;
    std::array<std::vector<std::vector<int>>, 4> m_fits;
    std::vector<unsigned char> m_dom;
    std::vector<int> m_count;
    std::vector<double> m_sumW, m_sumWlogW, m_noise;
    std::vector<std::pair<int, int>> m_trail;
    std::vector<Decision> m_decisions;
    std::vector<int> m_queue;
    int m_choices = 0, m_backtracks = 0, m_lastBad = -1;

    bool has(int c, int t) const { return m_dom[size_t(c) * size_t(m_T) + size_t(t)] != 0; }
    void remove(int c, int t)
    {
        unsigned char& f = m_dom[size_t(c) * size_t(m_T) + size_t(t)];
        if (!f) return;
        f = 0;
        --m_count[size_t(c)];
        const double w = std::max(m_vars[size_t(t)].weight, 1e-9);
        m_sumW[size_t(c)] -= w, m_sumWlogW[size_t(c)] -= w * std::log(w);
        m_trail.emplace_back(c, t);
    }
    void undoTo(size_t pos)
    {
        while (m_trail.size() > pos) {
            const auto [c, t] = m_trail.back();
            m_trail.pop_back();
            m_dom[size_t(c) * size_t(m_T) + size_t(t)] = 1;
            ++m_count[size_t(c)];
            const double w = std::max(m_vars[size_t(t)].weight, 1e-9);
            m_sumW[size_t(c)] += w, m_sumWlogW[size_t(c)] += w * std::log(w);
        }
    }
    int neighbour(int c, int d) const
    {
        const int i = c % m_W, j = c / m_W;
        switch (d) {
        case East: return i + 1 < m_W ? c + 1 : -1;
        case West: return i > 0 ? c - 1 : -1;
        case North: return j + 1 < m_H ? c + m_W : -1;
        default: return j > 0 ? c - m_W : -1;
        }
    }
    // Takes out what no tile left in a changed cell allows next door; the cell left empty, or -1.
    int propagate()
    {
        std::vector<unsigned char> allowed(static_cast<size_t>(m_T), 0);
        while (!m_queue.empty()) {
            const int c = m_queue.back();
            m_queue.pop_back();
            for (int d = 0; d < 4; ++d) {
                const int n = neighbour(c, d);
                if (n < 0) continue;
                std::fill(allowed.begin(), allowed.end(), 0);
                for (int a = 0; a < m_T; ++a)
                    if (has(c, a))
                        for (int b : m_fits[size_t(d)][size_t(a)]) allowed[size_t(b)] = 1;
                bool changed = false;
                for (int b = 0; b < m_T; ++b)
                    if (has(n, b) && !allowed[size_t(b)]) remove(n, b), changed = true;
                if (m_count[size_t(n)] == 0) return n;
                if (changed) m_queue.push_back(n);
            }
        }
        return -1;
    }
    int lowestEntropy() const
    {
        int best = -1;
        double bestH = 1e300;
        for (int c = 0; c < m_N; ++c) {
            if (m_count[size_t(c)] <= 1) continue;
            const double sw = m_sumW[size_t(c)];
            const double h = std::log(sw) - m_sumWlogW[size_t(c)] / sw + m_noise[size_t(c)];
            if (h < bestH) bestH = h, best = c;
        }
        return best;
    }
    Result& fail(Result& res, int cell, const std::string& why)
    {
        res.solved = false;
        res.choices = m_choices, res.backtracks = m_backtracks;
        if (cell >= 0) res.badColumn = cell % m_W, res.badRow = cell / m_W;
        char b[120] = "";
        if (cell >= 0) std::snprintf(b, sizeof b, " at column %d, row %d", res.badColumn + 1, res.badRow + 1);
        res.report = "Contradiction" + std::string(b) + ": " + why + ".";
        return res;
    }
};

}  // namespace

Result solve(const Rules& r, const Settings& s)
{
    Solver solver(r, s);
    return solver.run();
}

// ---------------------------------------------------------------- built-in sets

Rules facadeRules()
{
    // Sides: east, north, west, south. Up and down: what the bay is (a solid pier "pier", glazing "win"), so bays line
    // up floor over floor; across: "x" next to anything, a pair's inner side its own label (a balcony two bays wide, a
    // ribbon window). The lowest row stands on the ground: shop fronts, entrances, a solid base.
    Rules r;
    r.reverseMatch = false;
    r.tiles = {
        {"window", {"x", "win", "x", "win"}, 4.0, false},
        {"french_window", {"x", "win", "x", "win"}, 1.2, false},
        {"pier", {"x", "pier", "x", "pier"}, 1.6, false},
        {"balcony_left", {"bal", "win", "x", "win"}, 0.9, false},
        {"balcony_right", {"x", "win", "bal", "win"}, 0.9, false},
        {"ribbon_left", {"rib", "win", "x", "win"}, 0.5, false},
        {"ribbon_right", {"x", "win", "rib", "win"}, 0.5, false},
        {"shopfront", {"x", "win", "x", "ground"}, 3.0, false},
        {"entrance", {"x", "win", "x", "ground"}, 0.8, false},
        {"base", {"x", "pier", "x", "ground"}, 1.6, false},
    };
    r.border = {"x", "", "x", "ground"};
    return r;
}

Rules pavingRules()
{
    // Corner-coloured tiles: s stone, g planting. A side's label is its two corners going round the tile anticlockwise
    // (east: south-east then north-east ...), so neighbours fit when one label is the other backwards. No diagonal tile:
    // the planting comes out as rounded beds, not a chequer.
    Rules r;
    r.reverseMatch = true;
    // corners NE, NW, SW, SE -> east "SE NE", north "NE NW", west "NW SW", south "SW SE"
    auto corners = [](const char* name, char ne, char nw, char sw, char se, double w, bool rot) {
        Tile t;
        t.name = name, t.weight = w, t.rotate = rot;
        t.sides = {std::string{se, ne}, std::string{ne, nw}, std::string{nw, sw}, std::string{sw, se}};
        return t;
    };
    r.tiles = {
        corners("paver", 's', 's', 's', 's', 6.0, false),
        corners("lawn", 'g', 'g', 'g', 'g', 2.5, false),
        corners("bed_edge", 'g', 'g', 's', 's', 1.0, true),
        corners("bed_corner", 'g', 's', 's', 's', 0.5, true),
        corners("bed_inner", 's', 'g', 'g', 'g', 0.5, true),
        corners("tree_pit", 's', 's', 's', 's', 0.35, false),
    };
    return r;
}

}  // namespace dn::wfc
