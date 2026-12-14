// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60B, level 07: shells (Shell: walls inside a solid, open faces or sealed) and offsets (OffsetSrf's solid
// between two offsets, a surface moved out, Thicken) of level 01-05 shapes.
#include <cmath>

#include "core/FaceOps.h"
#include "core/MoveFace.h"
#include "core/OffsetSrf.h"
#include "core/ShellCurved.h"
#include "kernel_ladder/shapes.h"

namespace {
using namespace ladder;
using namespace ladder::shapes;

Expect solid(double v, int faces = -1)
{
    Expect e;
    e.volume = v, e.closed = true, e.pieces = 1;
    if (faces >= 0) e.faces = faces;
    return e;
}
Expect crossed()
{
    Expect e;
    e.closed = true, e.pieces = 1, e.crossCheck = true;
    return e;
}
// The face of b whose middle is highest and points up.
int topFace(const ON_Brep& b)
{
    int best = -1;
    double z = -1e300;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const dn::FacePoint fp = dn::faceMiddleNormal(b, i);
        if (fp.normal.z > 0.99 && fp.point.z > z) z = fp.point.z, best = i;
    }
    return best;
}
Made shell(std::unique_ptr<ON_Brep> b, bool openTop, double t)
{
    if (!b) return Made{{}, "the input was not made"};
    std::vector<int> open;
    if (openTop) {
        const int f = topFace(*b);
        if (f < 0) return Made{{}, "no top face"};
        open.push_back(f);
    }
    // As the Shell command does (it hands curved solids on to shellCurved).
    dn::MoveFacesResult r = dn::shellSolid(*b, open, t, kTol);
    std::string why = r.why;
    if (!r.brep) {
        const double most = dn::maxShellThickness(*b, open);
        if (most < 1e300) why += " (the thickest the faces allow: " + std::to_string(most) + ")";
    }
    return one(std::move(r.brep), why);
}

LADDER_TASK{"07_shell_cube_open_top", "a cube shelled 1, its top open", true, false, [] { return shell(cube10(), true, 1); },
            solid(1000 - 8 * 8 * 9, 11)};

LADDER_TASK{"07_shell_cube_sealed", "a cube shelled 1, sealed (a hollow inside)", true, false, [] { return shell(cube10(), false, 1); },
            solid(1000 - 512, 12)};

LADDER_TASK{"07_shell_cylinder_open_top", "a cylinder r 5 shelled 1, its top open", true, false,
            [] { return shell(upright(0, 0, 0, 5, 10), true, 1); }, solid(pi * (250 - 16 * 9))};

LADDER_TASK{"07_shell_sphere_sealed", "a sphere r 5 shelled 1, sealed", true, false, [] { return shell(sphere(P(0, 0, 0), 5), false, 1); },
            solid(4.0 / 3 * pi * (125 - 64))};

// Level 05's cube with its vertical edges rounded r 2, shelled 1 open at the top: the inside is 8 x 8 with corners r 1.
LADDER_TASK{"07_shell_filleted_cube", "level 05's rounded cube shelled 1, its top open", true, false,
            [] { return shell(filletedCubeVertical(2), true, 1); },
            solid((100 - 4 * (4 - pi)) * 10 - (64 - (4 - pi)) * 9)};

LADDER_TASK{"07_shell_free_loft", "level 04's free-form loft shelled 0.5, its top open", true, true,
            [] { return shell(dentedLoft(), true, 0.5); }, crossed()};

LADDER_TASK{"07_offset_solid_square", "a flat square 10 x 10 made a solid between offsets 0 and 2", true, false,
            [] {
                ON_Polyline sq;
                for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}) sq.Append(p);
                ON_PolylineCurve c(sq);
                dn::PlanarSurfaces ps = dn::planarSurfaces({&c}, ON_3dVector::ZAxis, kTol);
                if (ps.breps.size() != 1) return Made{{}, "no planar surface"};
                std::string why;
                return one(dn::offsetSolid(*ps.breps[0], 0, 2, kTol, why), why);
            },
            [] {
                Expect e = solid(200, 6);
                e.box = Box{P(0, 0, 0), P(10, 10, 2)};
                return e;
            }()};

LADDER_TASK{"07_offset_solid_tube", "a cylinder's side surface r 5 made a solid between offsets -0.5 and 0.5", true, false,
            [] {
                std::string why;
                auto s = dn::extrudeCurve(ON_ArcCurve(ON_Circle(P(0, 0, 0), 5)), ON_3dVector(0, 0, 10), false, kTol, why);
                if (!s) return Made{{}, why};
                return one(dn::offsetSolid(*s, -0.5, 0.5, kTol, why), why);
            },
            solid(100 * pi)};

// A sphere's face moved out 1 along its normal (outward on the solid): the sphere r 6.
LADDER_TASK{"07_offset_sphere_face", "a sphere r 5's surface offset 1 outward: area of the sphere r 6", true, false,
            [] {
                auto s = sphere(P(0, 0, 0), 5);
                std::string why;
                return one(dn::offsetFace(*s, 1, kTol, why), why);
            },
            [] {
                Expect e;
                e.area = 144 * pi, e.pieces = 1, e.rel = 1e-3;
                return e;
            }()};

LADDER_TASK{"07_thicken_hemisphere", "level 02's hemisphere's round face made a surface, thickened 0.5 (OCCT)", true, true,
            [] {
                auto h = hemisphere();
                if (!h) return Made{{}, "the hemisphere was not made"};
                int round = -1;
                for (int i = 0; i < h->m_F.Count(); ++i)
                    if (!h->m_F[i].IsPlanar()) round = i;
                if (round < 0) return Made{{}, "no round face"};
                std::unique_ptr<ON_Brep> f(h->DuplicateFace(round, false));
                if (!f) return Made{{}, "face not copied"};
                dn::MoveFacesResult r = dn::thickenBrep(*f, 0.5, 0, kTol);
                return one(std::move(r.brep), r.why);
            },
            crossed()};

}  // namespace
