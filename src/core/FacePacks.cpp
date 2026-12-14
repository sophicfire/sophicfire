// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SubD face packs (docs/commands/blocks_layers_more.md).
#include "core/FacePacks.h"

#include <algorithm>
#include <deque>
#include <set>
#include <vector>

namespace dn {

namespace {

// A quad seen as a cell of a grid: which of its edges is its west side, and whether its south side comes after the
// west one (as the face goes round) or before it (`flip`).
struct Cell {
    const ON_SubDFace* f = nullptr;
    unsigned w = 0;
    bool flip = false;
    explicit operator bool() const { return f != nullptr; }
};

const ON_SubDVertex* V(const ON_SubDFace* f, unsigned i) { return f->Vertex(i % 4); }
unsigned southEdge(const Cell& c) { return (c.w + (c.flip ? 3 : 1)) % 4; }
unsigned northEdge(const Cell& c) { return (c.w + (c.flip ? 1 : 3)) % 4; }
unsigned eastEdge(const Cell& c) { return (c.w + 2) % 4; }
const ON_SubDVertex* SW(const Cell& c) { return V(c.f, c.flip ? c.w : c.w + 1); }
const ON_SubDVertex* NW(const Cell& c) { return V(c.f, c.flip ? c.w + 1 : c.w); }
// The south-east corner: where the east and south sides meet.
const ON_SubDVertex* SE(const Cell& c)
{
    const unsigned e = eastEdge(c), s = southEdge(c);
    for (unsigned a : {e, e + 1})
        for (unsigned b : {s, s + 1})
            if (V(c.f, a) == V(c.f, b)) return V(c.f, a);
    return nullptr;
}

// Ordinary: inside with four edges, on the boundary with three, a boundary corner with two.
bool ordinary(const ON_SubDVertex* v)
{
    const unsigned e = v->EdgeCount(), f = v->FaceCount();
    return (e == 4 && f == 4) || (e == 3 && f == 2) || (e == 2 && f == 1);
}

// The quad across side `i` of `f` and that side's place in it; null where a grid stops.
const ON_SubDFace* across(const ON_SubDFace* f, unsigned i, unsigned& k)
{
    const ON_SubDEdge* e = f->Edge(i % 4);
    if (!e || e->FaceCount() != 2 || e->IsCrease()) return nullptr;
    if (!ordinary(e->Vertex(0)) || !ordinary(e->Vertex(1))) return nullptr;
    const ON_SubDFace* g = e->NeighborFace(f, false);
    if (!g || g == f || g->EdgeCount() != 4) return nullptr;
    for (k = 0; k < 4; ++k)
        if (g->Edge(k) == e) return g;
    return nullptr;
}

Cell east(const Cell& c)
{
    unsigned k = 0;
    const ON_SubDFace* g = across(c.f, eastEdge(c), k);
    if (!g) return {};
    const ON_SubDVertex* sw = SE(c);
    if (V(g, k + 1) == sw) return {g, k, false};
    if (V(g, k) == sw) return {g, k, true};
    return {};
}
Cell west(const Cell& c)
{
    unsigned k = 0;
    const ON_SubDFace* g = across(c.f, c.w, k);
    if (!g) return {};
    // In g that side is its east one (k); its south-east corner is c's south-west one.
    const ON_SubDVertex* se = SW(c);
    if (V(g, k) == se) return {g, (k + 2) % 4, false};
    if (V(g, k + 1) == se) return {g, (k + 2) % 4, true};
    return {};
}
Cell north(const Cell& c)
{
    unsigned j = 0;
    const ON_SubDFace* g = across(c.f, northEdge(c), j);
    if (!g) return {};
    const ON_SubDVertex* sw = NW(c);  // g's south-west corner
    if (V(g, j) == sw) return {g, (j + 3) % 4, false};
    if (V(g, j + 1) == sw) return {g, (j + 1) % 4, true};
    return {};
}
Cell south(const Cell& c)
{
    unsigned j = 0;
    const ON_SubDFace* g = across(c.f, southEdge(c), j);
    if (!g) return {};
    const ON_SubDVertex* nw = SW(c);  // g's north-west corner
    if (V(g, j + 1) == nw) return {g, (j + 1) % 4, false};
    if (V(g, j) == nw) return {g, (j + 3) % 4, true};
    return {};
}

// The next row (north or south of `row`), or empty when it is not a whole row of free quads.
std::vector<Cell> nextRow(const std::vector<Cell>& row, bool up, const std::set<const ON_SubDFace*>& taken)
{
    std::vector<Cell> out;
    std::set<const ON_SubDFace*> mine;
    for (const Cell& c : row) {
        const Cell n = up ? north(c) : south(c);
        if (!n || taken.count(n.f) || !mine.insert(n.f).second) return {};
        out.push_back(n);
    }
    for (size_t i = 0; i + 1 < out.size(); ++i)
        if (east(out[i]).f != out[i + 1].f) return {};
    return out;
}

}  // namespace

std::map<unsigned, unsigned> subdFacePacks(const ON_SubD& s)
{
    std::map<unsigned, unsigned> out;
    std::vector<const ON_SubDFace*> faces;
    ON_SubDFaceIterator it(s);
    for (const ON_SubDFace* f = it.FirstFace(); f; f = it.NextFace()) faces.push_back(f);
    std::sort(faces.begin(), faces.end(), [](const ON_SubDFace* a, const ON_SubDFace* b) { return a->m_id < b->m_id; });
    // A packing it carries already (every face has a pack).
    if (!faces.empty() && std::all_of(faces.begin(), faces.end(), [](const ON_SubDFace* f) { return f->PackId() != 0; })) {
        std::map<unsigned, unsigned> renumber;
        for (const ON_SubDFace* f : faces) {
            auto r = renumber.emplace(f->PackId(), unsigned(renumber.size() + 1)).first;
            out[f->m_id] = r->second;
        }
        return out;
    }
    std::set<const ON_SubDFace*> taken;
    unsigned next = 1;
    for (const ON_SubDFace* f : faces) {
        if (taken.count(f)) continue;
        const unsigned id = next++;
        if (f->EdgeCount() != 4) {
            taken.insert(f);
            out[f->m_id] = id;
            continue;
        }
        // One row through f, as long as it goes.
        std::deque<Cell> row{Cell{f, 0, false}};
        std::set<const ON_SubDFace*> inRow{f};
        for (Cell c = west(row.front()); c && !taken.count(c.f) && inRow.insert(c.f).second; c = west(row.front())) row.push_front(c);
        for (Cell c = east(row.back()); c && !taken.count(c.f) && inRow.insert(c.f).second; c = east(row.back())) row.push_back(c);
        std::vector<std::vector<Cell>> grid{std::vector<Cell>(row.begin(), row.end())};
        std::set<const ON_SubDFace*> used(inRow.begin(), inRow.end());
        for (bool up : {true, false}) {
            while (true) {
                std::set<const ON_SubDFace*> blocked = taken;
                blocked.insert(used.begin(), used.end());
                const auto n = nextRow(up ? grid.back() : grid.front(), up, blocked);
                if (n.empty()) break;
                for (const Cell& c : n) used.insert(c.f);
                if (up) grid.push_back(n);
                else grid.insert(grid.begin(), n);
            }
        }
        for (const ON_SubDFace* g : used) taken.insert(g), out[g->m_id] = id;
    }
    return out;
}

unsigned facePackCount(const std::map<unsigned, unsigned>& packs)
{
    std::set<unsigned> ids;
    for (const auto& [f, p] : packs) ids.insert(p);
    return unsigned(ids.size());
}

std::unique_ptr<ON_SubD> subdColouredByFacePack(const ON_SubD& s, unsigned* packs)
{
    const auto byFace = subdFacePacks(s);
    auto copy = std::make_unique<ON_SubD>(s);
    ON_SubDFaceIterator it(*copy);
    for (const ON_SubDFace* f = it.FirstFace(); f; f = it.NextFace()) {
        auto p = byFace.find(f->m_id);
        if (p == byFace.end()) continue;
        auto* face = const_cast<ON_SubDFace*>(f);
        if (face->PackId() != p->second) face->SetPackIdForExperts(p->second);
        face->SetPerFaceColor(ON_Color::RandomColor(p->second));
    }
    copy->ChangeRenderContentSerialNumber();
    if (packs) *packs = facePackCount(byFace);
    return copy;
}

std::unique_ptr<ON_SubD> subdWithoutFaceColours(const ON_SubD& s)
{
    if (!s.HasPerFaceColors()) return nullptr;
    auto copy = std::make_unique<ON_SubD>(s);
    copy->ClearPerFaceColors();
    return copy;
}

}  // namespace dn
