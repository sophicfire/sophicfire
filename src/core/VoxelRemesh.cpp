// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// VoxelRemesh (docs/commands/remesh_retopo.md). See VoxelRemesh.h.
#include "core/VoxelRemesh.h"

#include <cstdlib>
#include <cstdio>
#include <chrono>
#include <algorithm>
#include <cmath>

#include "core/IsoRemesh.h"
#include "core/MeshWeld.h"
#include "core/VoxelField.h"

namespace dn {

double voxelRemeshStep(const ON_BoundingBox& box, const VoxelRemeshSettings& s, double* voxels)
{
    if (!box.IsValid()) return 0;
    double h = s.voxelSize > 0 ? s.voxelSize : gridStepFor(box, std::max(4, s.resolution));
    if (!(h > 0)) h = 1;
    auto count = [&](double step) {
        const ON_3dVector d = box.Diagonal();
        return (d.x / step + 7) * (d.y / step + 7) * (d.z / step + 7);
    };
    while (count(h) > kVoxelRemeshMaxVoxels) h *= 1.1;
    if (voxels) *voxels = count(h);
    return h;
}

VoxelRemeshResult voxelRemesh(const std::vector<const ON_Mesh*>& pieces, const VoxelRemeshSettings& s,
                              const std::function<bool(double)>& progress)
{
    VoxelRemeshResult R;
    auto go = [&](double f) { return !progress || progress(f); };
    auto cancelled = [&] {
        R.ok = false;
        R.why = "Cancelled.";
        R.mesh = ON_Mesh();
        return R;
    };
    // DNURBS_VOXELREMESH_DEBUG: what each step took, to stderr.
    const bool dbg = std::getenv("DNURBS_VOXELREMESH_DEBUG") != nullptr;
    auto last = std::chrono::steady_clock::now();
    auto took = [&](const char* what) {
        if (!dbg) return;
        const auto now = std::chrono::steady_clock::now();
        std::fprintf(stderr, "  voxel remesh: %-28s %.2f s\n", what, std::chrono::duration<double>(now - last).count());
        last = now;
    };
    TriangleTree tree(trianglesOfMeshes(pieces));
    if (tree.empty()) {
        R.why = "Nothing to remesh.";
        return R;
    }
    took("tree of the pieces");
    const double h = voxelRemeshStep(tree.box(), s, &R.voxels);
    R.voxel = h;
    SolidFieldSettings fs;
    fs.h = h;
    ScalarGrid sdf = solidSignedDistance(tree, fs, [&](double x) { return go(0.6 * x); });
    if (sdf.count() == 0) return cancelled();
    took("signed distance");
    ON_Mesh iso = isoSurface(sdf, 0, [&](double x) { return go(0.6 + 0.1 * x); });
    took("surface of the field");
    if (!go(0.7)) return cancelled();
    sdf.v.clear();
    sdf.v.shrink_to_fit();
    if (iso.m_F.Count() == 0) {
        R.why = "The pieces enclose nothing at this resolution; try a higher Resolution.";
        return R;
    }
    taubinSmooth(iso, std::max(0, s.smooth));
    took("smoothed");
    if (!go(0.75)) return cancelled();
    // Even triangles of about a voxel, kept on the smoothed surface.
    TriangleTree ref(trianglesOfMeshes({&iso}));
    IsoRemeshSettings rs;
    rs.length = h;
    rs.rounds = 5;
    rs.project = [&ref, h](const ON_3dPoint& p) {
        const auto n = ref.nearest(p, 4 * h);
        return n.triangle >= 0 ? n.point : p;
    };
    took("tree of the surface");
    ON_Mesh out = isotropicRemesh(iso, rs, [&](double x) { return go(0.75 + 0.24 * x); });
    took("even triangles");
    if (out.m_F.Count() == 0) return cancelled();
    out.DestroyTopology();
    rebuildMeshNormals(out);
    R.mesh = std::move(out);
    R.ok = true;
    go(1);
    return R;
}

}  // namespace dn
