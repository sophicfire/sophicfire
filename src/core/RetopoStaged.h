// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Retopo, staged (docs/commands/remesh_retopo.md, 修正 2026-11-17: the user wanted retopology as an automatic process in
// levels, one stage at a time, not lines drawn by hand).
//
// Level 0 is a coarse cage of the target: QuadRemesh at a low count (following the polygroups' borders and the hard edges
// when there are any), made a SubD and fitted so its smooth surface lies on the target. Each next level is the level
// before subdivided once and fitted again (its points sliding along the surface towards their neighbours as they go, so
// the net stays even). Every level made is kept, so one can step back and forth and stop at any; a level is made only
// when it is first asked for.
//
// Our own design and code (no third-party plugin was opened or looked inside; what the ZRetopoIt plugin does from the
// user's side is noted in the card).

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"
#include "core/QuadRemesh.h"

namespace dn {

class TriangleTree;

// ---- the kind of object (the peer's notes on ZRetopoIt's presets, 2026-11-17): how faces are grouped before the cage is
// laid out, how strongly the quads' size follows the detail, and whether hard edges stay creases.
enum class RetopoKind { Organic, HardSurface, Cloth };
const char* retopoKindName(RetopoKind k);
std::optional<RetopoKind> retopoKindNamed(const std::string& name);  // case-insensitive, a prefix will do

struct RetopoPreset {
    double groupAngle = 0;         // faces split where they meet at more than this (0: not by angle)
    double curvatureSplit = 0;     // split into bulging / hollow / flat regions (0: not): the bend that counts, as a part
                                   // of the median bend
    double smallGroup = 0.02;      // groups under this part of the area join a neighbour
    double densityStrength = 1;    // 0..1: how much the density follows the detail (1: from half to twice the size)
    bool hardEdges = false;        // hard edges creased in the cage
    // The borders of the groups made here are loops of the cage (the object's own groups always are). Organic and Cloth:
    // no: their regions are shown and shape the density, but loops forced along curved region borders made the cage's
    // corners some 20 degrees off square on average (against about 6), the messy lines the user objected to.
    bool loopsFromAutoGroups = false;
    double smooth = 0.3;
};
RetopoPreset retopoPreset(RetopoKind k);

// What the cage is laid out from, shown before it is made: the target welded, its faces' groups (the object's own, or
// made by the preset), the borders between them (the cage's loops follow them) and a density per point (-1 sparser .. +1
// denser, from how much the surface bends there against the median), also kept as the target's vertex colours (red
// denser, blue sparser), which QuadRemesh's DensityPaint reads.
struct RetopoPrep {
    ON_Mesh target;
    std::vector<int> groups;                         // per face of `target`
    std::vector<std::vector<ON_3dPoint>> borders;
    std::vector<double> density;                     // per vertex of `target`
    bool ownGroups = false;                          // the groups came with the object
    RetopoKind kind = RetopoKind::Organic;
};
// `ownGroups`: the object's groups (per face of `target`, as given); empty to make them by the preset (`autoGroups`), or
// none at all.
// Groups made here are kept to at least about 16 of the cage's quads (`targetQuads`); the borders are smoothed (as curves
// on the surface, not the mesh's staircase of edges) so the cage's loops can follow them.
RetopoPrep retopoPrepare(const ON_Mesh& target, RetopoKind kind, const std::vector<int>& ownGroups, bool autoGroups = true,
                         int targetQuads = 400);
// The faces of each group, or of each band of density (five, sparse to dense), as coloured pieces to show.
std::vector<std::pair<ON_Color, ON_Mesh>> retopoGroupPieces(const RetopoPrep& p);
std::vector<std::pair<ON_Color, ON_Mesh>> retopoDensityPieces(const RetopoPrep& p);

struct RetopoStagedSettings {
    int targetQuads = 400;        // faces of the base cage (level 0)
    int levels = 3;               // levels above the base one may go to
    bool keepPolygroups = true;   // the cage's edges follow the borders between polygroups (given as guides)
    double smooth = 0.3;          // 0..1: how far points slide along the surface towards their neighbours when fitted
    bool detectHardEdges = true;  // the target's hard edges stay edges (creases) of the cage
    double hardAngle = 30;
    int symmetry = 0;             // as QuadRemesh: 0 none, 1 X, 2 Y, 3 Z
    RetopoKind kind = RetopoKind::Organic;
    bool autoGroups = true;       // no groups of its own: made by the kind's preset
};

class StagedRetopo {
public:
    // The base cage (level 0) of `target`; `guides` are lines its edges should follow (the polygroups' borders). False
    // with `why` when it cannot be made (or `progress` stopped it).
    bool begin(const ON_Mesh& target, const std::vector<std::vector<ON_3dPoint>>& guides, const RetopoStagedSettings& s,
               std::string* why = nullptr, const std::function<bool(double)>& progress = {});
    // The same from a prepared target: its group borders as guides (when KeepPolygroups), its density painted.
    bool begin(const RetopoPrep& prep, const RetopoStagedSettings& s, std::string* why = nullptr,
               const std::function<bool(double)>& progress = {});
    // One level finer (made the first time, kept after); false at the last level allowed or when it cannot be made.
    bool next(std::string* why = nullptr, const std::function<bool(double)>& progress = {});
    // One level coarser; false at the base.
    bool back();
    // Levels above the current one made with other settings are dropped (Smooth changed): they are made again.
    void setSmooth(double smooth);
    void setLevels(int levels);

    bool started() const { return !m_levels.empty(); }
    int level() const { return m_at; }
    int made() const { return int(m_levels.size()); }
    int maxLevel() const { return m_s.levels; }
    const RetopoStagedSettings& settings() const { return m_s; }
    const ON_SubD* subd(int level) const;
    const ON_SubD* current() const { return subd(m_at); }
    // The level's control net as a mesh of quads, each point at its point of the smooth surface (on the target).
    ON_Mesh mesh(int level) const;
    // How far the level's smooth surface is from the target: the mean and the largest, over its limit points.
    std::pair<double, double> distance(int level) const;
    QuadMeshQuality quality(int level) const;
    const TriangleTree* target() const { return m_target.get(); }

private:
    bool beginWith(const ON_Mesh& target, const std::vector<std::vector<ON_3dPoint>>& guides, const RetopoStagedSettings& s,
                   bool density, std::string* why, const std::function<bool(double)>& progress);
    std::shared_ptr<TriangleTree> m_target;
    std::vector<std::unique_ptr<ON_SubD>> m_levels;
    RetopoStagedSettings m_s;
    std::vector<std::vector<ON_3dPoint>> m_guides;
    int m_at = -1;
};

}  // namespace dn
