// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60B, level 08: arrays and mirrors of level 01-05 shapes, joined by Booleans (many at once, faces lying on each
// other, overlapping lenses).
#include <cmath>

#include "kernel_ladder/shapes.h"

namespace {
using namespace ladder;
using namespace ladder::shapes;
using Op = dn::BooleanOp;

Expect solid(double v, int pieces = 1)
{
    Expect e;
    e.volume = v, e.closed = true, e.pieces = pieces;
    return e;
}
template <class F>
Expect with(Expect e, F f)
{
    f(e);
    return e;
}
std::vector<const ON_Brep*> raw(const std::vector<std::unique_ptr<ON_Brep>>& v)
{
    std::vector<const ON_Brep*> r;
    for (const auto& b : v) r.push_back(b.get());
    return r;
}

// Five pins r 2, h 5 standing on a bar (their feet on its top face).
LADDER_TASK{"08_linear_array_pins", "five pins in a row on a bar, all united", true, false,
            [] {
                auto bar = box(0, 0, 0, 50, 10, 2);
                std::vector<std::unique_ptr<ON_Brep>> pins;
                for (int i = 0; i < 5; ++i) pins.push_back(upright(5 + 10 * i, 5, 2, 2, 5));
                auto all = raw(pins);
                all.insert(all.begin(), bar.get());
                return sets(all, {}, Op::Union);
            },
            with(solid(1000 + 100 * pi), [](Expect& e) { e.centroid = P(25, 5, (1000 * 1 + 100 * pi * 4.5) / (1000 + 100 * pi)); })};

LADDER_TASK{"08_polar_array_holes", "six holes in a polar array taken from a disc", true, false,
            [] {
                auto disc = upright(0, 0, 0, 20, 3);
                std::vector<std::unique_ptr<ON_Brep>> holes;
                auto one = upright(12, 0, -1, 2, 5);
                for (int i = 0; i < 6; ++i) {
                    ON_Xform r;
                    r.Rotation(i * pi / 3, ON_3dVector::ZAxis, ON_3dPoint::Origin);
                    holes.push_back(transformed(one.get(), r));
                }
                return sets({disc.get()}, raw(holes), Op::Difference);
            },
            with(solid(1200 * pi - 72 * pi), [](Expect& e) { e.faces = 9, e.centroid = P(0, 0, 1.5); })};

LADDER_TASK{"08_grid_touching_cubes", "a 3 x 3 grid of cubes touching face to face, united", true, false,
            [] {
                std::vector<std::unique_ptr<ON_Brep>> cs;
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j) cs.push_back(box(10 * i, 10 * j, 0, 10 * i + 10, 10 * j + 10, 10));
                return sets(raw(cs), {}, Op::Union);
            },
            with(solid(9000), [](Expect& e) { e.area = 2 * 900 + 4 * 300, e.centroid = P(15, 15, 5), e.faces = 6, e.edges = 12; })};

LADDER_TASK{"08_mirror_filleted_cube", "level 05's filleted cube mirrored across its face x = 0, united", true, false,
            [] {
                auto b = filletedCubeOneEdge();
                ON_Xform m;
                m.Mirror(ON_3dPoint::Origin, ON_3dVector::XAxis);
                auto c = transformed(b.get(), m);
                return booleanOf(b.get(), c.get(), Op::Union);
            },
            with(solid(2 * (1000 - (1 - pi / 4) * 10)), [](Expect& e) { e.faces = 8; })};

// Three spheres r 5 eight apart: two lenses of pi (4r + d)(2r - d)^2 / 12 each.
LADDER_TASK{"08_sphere_chain", "three overlapping spheres in a row, united", true, false,
            [] {
                auto a = sphere(P(0, 0, 0), 5), b = sphere(P(8, 0, 0), 5), c = sphere(P(16, 0, 0), 5);
                return sets({a.get(), b.get(), c.get()}, {}, Op::Union);
            },
            with(solid(500 * pi - 2 * pi * 28 * 4 / 12), [](Expect& e) { e.centroid = P(8, 0, 0); })};

LADDER_TASK{"08_mirror_loft", "level 04's free-form loft mirrored across its base, united", true, true,
            [] {
                auto b = dentedLoft();
                ON_Xform m;
                m.Mirror(ON_3dPoint::Origin, ON_3dVector::ZAxis);
                auto c = transformed(b.get(), m);
                Made r = booleanOf(b.get(), c.get(), Op::Union);
                // Twice the loft's own volume.
                if (b) r.refVolume = 2 * std::abs(measure({b.get()}).volume), r.refName = "twice the loft";
                return r;
            },
            [] {
                Expect e = solid(0);
                e.volume.reset();
                e.crossCheck = true;
                return e;
            }()};

}  // namespace
