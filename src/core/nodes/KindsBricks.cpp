// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The Bricks node (docs/commands/bricks.md, batch 23): a mesh, SubD, surface or polysurface (or a voxel object) laid in
// studded bricks, as the Bricks command does (core/Bricks.h), with the standard colours. Each brick comes out as a light
// mesh with its colour and layer beside it, and the parts list as CSV text. Added with addKindSource (no shared file).
#include <cmath>

#include "core/Bricks.h"
#include "core/Document.h"
#include "core/QuadRemesh.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

// The node's words, for tools/i18n (the editor translates names and ports when it shows them).
[[maybe_unused]] const char* const kBrickNodeWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Bricks"), QT_TRANSLATE_NOOP("DNURBS", "Studs"),  QT_TRANSLATE_NOOP("DNURBS", "Iterations"),
    QT_TRANSLATE_NOOP("DNURBS", "Plates"), QT_TRANSLATE_NOOP("DNURBS", "Pitch"),  QT_TRANSLATE_NOOP("DNURBS", "Colors"),
    QT_TRANSLATE_NOOP("DNURBS", "Brick layers"), QT_TRANSLATE_NOOP("DNURBS", "Parts list"),  QT_TRANSLATE_NOOP("DNURBS", "Weak spots"),
    QT_TRANSLATE_NOOP("DNURBS", "Pieces"),
};

NodeKind bricksKind()
{
    NodeKind k = kind("model.bricks", "Bricks", "Model");
    k.inputs = {in("Geometry", Type::Geometry), in("Studs", Type::Number, num(16)), in("Plates", Type::Boolean, boolean(false)),
                in("Pitch", Type::Number, num(0)), in("Iterations", Type::Integer, integer(300))};
    k.outputs = {out("Bricks", Type::Geometry), out("Colors", Type::Text), out("Brick layers", Type::Integer), out("Parts list", Type::Text),
                 out("Pieces", Type::Integer), out("Weak spots", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("Bricks takes a mesh, SubD, surface or polysurface."), false;
        ON_Mesh mesh = meshForRemesh(*g);
        if (mesh.FaceCount() == 0) return error = tr("Bricks takes a mesh, SubD, surface or polysurface."), false;
        const double studs = number(a.in[1]), pitch = number(a.in[3]);
        const bool plates = yes(a.in[2]);
        const long long iterations = integerOf(a.in[4]);
        if (studs < 0 || studs > 400) return error = tr("Studs: 0 (as modelled) to 400."), false;
        if (pitch < 0) return error = tr("Pitch: 0 (real size) or more."), false;
        if (iterations < 0 || iterations > 1000000) return error = tr("Iterations: 0 (the first layout only) to 1000000."), false;
        // Real millimetres in the model's unit, or the pitch given.
        const double mm = a.ctx.model ? ON::UnitScale(ON::LengthUnitSystem::Millimeters, a.ctx.model->units()) : 1.0;
        const BrickDims dims = BrickDims().scaled(pitch > 0 ? pitch / BrickDims().pitch : mm);
        if (studs >= 1) {
            const ON_BoundingBox box = mesh.BoundingBox();
            const double across = std::max(box.Diagonal().x, box.Diagonal().y);
            if (across > 0) {
                const ON_3dPoint base((box.m_min.x + box.m_max.x) / 2, (box.m_min.y + box.m_max.y) / 2, box.m_min.z);
                mesh.Transform(ON_Xform::ScaleTransformation(base, std::round(studs) * dims.pitch / across));
            }
        }
        const auto& palette = standardBrickColours();
        BrickPlacement place;
        place.pitch = dims.pitch;
        place.layer = plates ? dims.plateH : dims.brickH;
        std::string why;
        const BrickGrid grid = bricksFromMeshes({{&mesh, ON_Color(200, 200, 200)}}, palette, place, &why);
        if (grid.cells.empty()) return error = why, false;
        BrickLayoutSettings ls;
        ls.iterations = int(iterations);
        if (a.ctx.progress) {
            auto progress = a.ctx.progress;
            ls.progress = [progress](double f) { return progress(tr("Laying bricks"), f); };
        }
        const auto bricks = layoutBricks(grid, ls);
        const auto st = brickStability(grid, bricks);
        for (const Brick& b : bricks) {
            a.out[0].push_back(geometry(std::make_unique<ON_Mesh>(brickMesh(b.w, b.d, plates, dims, brickCorner(b, place), 6))));
            a.out[1].push_back(Value::text(brickHex(palette[size_t(b.colour)].colour)));
            a.out[2].push_back(Value::integer(b.z + 1));
        }
        a.out[3].push_back(Value::text(partsCsv(countParts(bricks, palette, plates))));
        a.out[4].push_back(Value::integer(st.parts));
        a.out[5].push_back(Value::integer(st.weak));
        return true;
    };
    return k;
}

[[maybe_unused]] const bool kBricksAdded = addKindSource([] { return std::vector<NodeKind>{bricksKind()}; });

}  // namespace

}  // namespace dn::nodes::kindlib
