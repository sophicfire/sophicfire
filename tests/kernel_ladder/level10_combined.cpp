// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60B, level 10: parts that use every level before: primitives, Booleans with coincident faces, fillets,
// chamfers, arrays, mirrors, shells and a curved-architecture mass.
#include <cmath>

#include "core/arch/MassForm.h"
#include "kernel_ladder/shapes.h"

namespace {
using namespace ladder;
using namespace ladder::shapes;
using Op = dn::BooleanOp;
namespace ms = dn::arch::mass;
namespace bld = dn::arch::building;

std::vector<const ON_Brep*> raw(const std::vector<std::unique_ptr<ON_Brep>>& v)
{
    std::vector<const ON_Brep*> r;
    for (const auto& b : v) r.push_back(b.get());
    return r;
}
Expect solid(double v)
{
    Expect e;
    e.volume = v, e.closed = true, e.pieces = 1;
    return e;
}

// A flange: a plate 40 x 40 x 5 with its corners rounded r 4, a boss r 8, h 10 on it (faces on each other), the boss's
// top rim chamfered 1, a bore r 3 through both and four bolt holes r 2 in a polar array.
//   plate 8000 - 4 (16 - 4 pi) 5, boss 640 pi, chamfer pi (8 - 1/3), bore 135 pi, holes 80 pi.
LADDER_TASK{"10_flange", "a flange: rounded plate, boss, chamfer, bore and a bolt circle", true, false,
            [] {
                auto plate0 = box(-20, -20, 0, 20, 20, 5);
                auto plate = only(round(plate0.get(), edgesWhere(*plate0, [](const ON_3dPoint& p) { return at(std::abs(p.x), 20) && at(std::abs(p.y), 20); }), 4, false));
                if (!plate) return Made{{}, "the plate's corners were not rounded"};
                auto boss = upright(0, 0, 5, 8, 10);
                auto body = only(booleanOf(plate.get(), boss.get(), Op::Union));
                if (!body) return Made{{}, "the boss was not joined"};
                auto rim = edgesWhere(*body, [](const ON_3dPoint& p) { return at(p.z, 15) && at(std::hypot(p.x, p.y), 8); });
                auto top = only(round(body.get(), rim, 1, true));
                if (!top) return Made{{}, "the boss's rim was not chamfered"};
                std::vector<std::unique_ptr<ON_Brep>> cut;
                cut.push_back(upright(0, 0, -1, 3, 17));
                auto hole = upright(10, 10, -1, 2, 7);
                for (int i = 0; i < 4; ++i) {
                    ON_Xform r;
                    r.Rotation(i * pi / 2, ON_3dVector::ZAxis, ON_3dPoint::Origin);
                    cut.push_back(transformed(hole.get(), r));
                }
                return sets({top.get()}, raw(cut), Op::Difference);
            },
            solid(8000 - 20 * (16 - 4 * pi) + 640 * pi - pi * (8 - 1.0 / 3) - 135 * pi - 80 * pi)};

// A bracket: level 03's L block (4 thick), its inside edge filleted r 1, its outer top edges chamfered 0.5, two holes r 1
// through its foot, then mirrored across x = 0 and united (the faces at x = 0 on each other).
LADDER_TASK{"10_bracket", "an L bracket: fillet, chamfers, holes, mirrored and united", true, true,
            [] {
                auto l = lBlock();
                auto f = only(round(l.get(), edgesWhere(*l, [](const ON_3dPoint& p) { return at(p.x, 3) && at(p.y, 3); }), 1, false));
                if (!f) return Made{{}, "the inside edge was not filleted"};
                auto ends = edgesWhere(*f, [](const ON_3dPoint& p) { return at(p.z, 4) && (at(p.x, 10) || at(p.y, 8)); });
                auto c = only(round(f.get(), ends, 0.5, true));
                if (!c) return Made{{}, "the ends were not chamfered"};
                std::vector<std::unique_ptr<ON_Brep>> holes;
                for (double x : {5.5, 8.0}) holes.push_back(upright(x, 1.5, -1, 0.6, 6));
                auto drilled = only(sets({c.get()}, raw(holes), Op::Difference));
                if (!drilled) return Made{{}, "the holes were not drilled"};
                ON_Xform m;
                m.Mirror(ON_3dPoint::Origin, ON_3dVector::XAxis);
                auto other = transformed(drilled.get(), m);
                Made r = booleanOf(drilled.get(), other.get(), Op::Union);
                r.refVolume = 2 * measure({drilled.get()}).volume, r.refName = "twice the half";
                return r;
            },
            [] {
                Expect e;
                e.closed = true, e.pieces = 1, e.crossCheck = true;
                return e;
            }()};

// A twisted tower (level 09) with an atrium r 4 through its middle (the twisted square always holds it): 56000 - 2240 pi,
// and OCCT's own Boolean of the same two solids must agree.
LADDER_TASK{"10_twisted_tower_atrium", "level 09's twisted tower with a round atrium cut through it", true, false,
            [] {
                ms::Request rq;
                rq.m = 1, rq.tol = kTol;
                rq.plan = bld::Region{{bld::Pt(0, 0), bld::Pt(20, 0), bld::Pt(20, 20), bld::Pt(0, 20)}, {}};
                rq.height = 140, rq.storeys = 40;
                std::string why;
                if (!ms::parseOps("twist 90", 1, rq.ops, why)) return Made{{}, why};
                ms::Form F = ms::makeForm(rq);
                if (!F.ok || F.pieces.size() != 1) return Made{{}, F.why.empty() ? "no single mass" : F.why};
                auto atrium = upright(10, 10, -1, 4, 142);
                return booleanVsOcct(F.pieces[0].brep.get(), atrium.get(), Op::Difference);
            },
            [] {
                Expect e = solid(56000 - 2240 * pi);
                e.rel = 1e-3;
                return e;
            }()};

}  // namespace
