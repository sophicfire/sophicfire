// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60B, level 09: the shapes of curved architecture (batch 59): MassForm's twisted, tapered, leaning, rounded and
// bent masses, FlowForms' ribbon, shell roof, ruled sheet and flowing loft, and BuildingFromMass on a twisted mass.
// A twist or a lean keeps every storey's plan, so the volume is the plan's area times the height.
#include <cmath>

#include "core/FlowForms.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/MassForm.h"
#include "kernel_ladder/shapes.h"

namespace {
using namespace ladder;
using namespace ladder::shapes;
namespace ms = dn::arch::mass;
namespace bld = dn::arch::building;
namespace fl = dn::flow;

bld::Region rect(double x0, double y0, double x1, double y1)
{
    using bld::Pt;
    return bld::Region{{Pt(x0, y0), Pt(x1, y0), Pt(x1, y1), Pt(x0, y1)}, {}};
}
ms::Form massForm(const std::string& ops, double w = 20, double d = 20, double H = 140, int storeys = 40)
{
    ms::Request rq;
    rq.m = 1, rq.tol = kTol;
    rq.plan = rect(0, 0, w, d), rq.height = H, rq.storeys = storeys;
    std::string why;
    if (!ms::parseOps(ops, 1, rq.ops, why)) {
        ms::Form F;
        F.why = "read: " + why;
        return F;
    }
    return ms::makeForm(rq);
}
Made mass(const std::string& ops, double w = 20, double d = 20, double H = 140, int storeys = 40)
{
    ms::Form F = massForm(ops, w, d, H, storeys);
    Made m;
    if (!F.ok) return Made{{}, F.why.empty() ? "no form" : F.why};
    for (auto& p : F.pieces) m.add(std::move(p.brep));
    return m;
}
Expect solid(double v, double rel = 1e-3)
{
    Expect e;
    e.volume = v, e.closed = true, e.pieces = 1, e.rel = rel;
    return e;
}
Expect crossed(bool closed = true)
{
    Expect e;
    e.closed = closed, e.pieces = 1, e.crossCheck = true;
    return e;
}

LADDER_TASK{"09_mass_twist", "a 20 x 20 x 140 tower twisted 90 degrees", true, false, [] { return mass("twist 90"); },
            [] {
                Expect e = solid(56000);
                e.crossCheck = true;
                return e;
            }()};

LADDER_TASK{"09_mass_lean", "the tower leaning 8 degrees", true, false, [] { return mass("lean 8 toward=E"); }, solid(56000)};

LADDER_TASK{"09_mass_taper", "the tower tapered to 0.6 at the top", true, false, [] { return mass("taper 0.6"); },
            solid(140.0 / 3 * (400 + 144 + 240))};

LADDER_TASK{"09_mass_pyramid", "a 30 x 30 x 40 block pulled up to a point", true, false, [] { return mass("pyramid", 30, 30, 40, 10); },
            solid(900 * 40 / 3.0)};

LADDER_TASK{"09_mass_round", "a 30 x 20 x 20 block with its corners rounded r 4", true, false, [] { return mass("round 4", 30, 20, 20, 5); },
            solid(20 * (600 - 16 * (4 - pi)))};

LADDER_TASK{"09_mass_bend", "a 12 x 20 x 140 tower bent 60 degrees", false, true, [] { return mass("bend 60 toward=E", 12, 20, 140, 40); },
            crossed()};

// A straight band 100 long, 10 wide, 1 thick, twisted 90 degrees about its centre line: a twisted prism, 1000.
LADDER_TASK{"09_ribbon_twisted", "a straight ribbon 10 wide, 1 thick, twisted 90 degrees", true, false,
            [] {
                ON_LineCurve c(P(0, 0, 0), P(100, 0, 0));
                fl::RibbonOptions o;
                o.width = 10, o.thickness = 1, o.twist = 90;
                fl::RibbonResult r = fl::flowRibbon(c, o, kTol);
                return one(std::move(r.brep), r.error);
            },
            [] {
                Expect e = solid(1000, 2e-3);
                e.centroid = P(50, 0, 0), e.centroidTol = 0.05, e.faces = 6;
                return e;
            }()};

LADDER_TASK{"09_shell_roof_four", "a shell roof on four supports, 0.2 thick", false, true,
            [] {
                fl::ShellRoofOptions o;
                o.height = 8, o.thickness = 0.2, o.metersPerUnit = 1;
                fl::ShellRoofResult r = fl::shellRoof({P(0, 0), P(30, 0), P(30, 26), P(0, 26)}, o, kTol);
                return one(std::move(r.brep), r.error);
            },
            crossed()};

LADDER_TASK{"09_shell_roof_three_thick", "a shell roof on three supports, 0.12 thick", false, true,
            [] {
                fl::ShellRoofOptions o;
                o.height = 6, o.thickness = 0.12, o.metersPerUnit = 1;
                fl::ShellRoofResult r = fl::shellRoof({P(0, 0), P(24, 0), P(10, 20)}, o, kTol);
                return one(std::move(r.brep), r.error);
            },
            crossed()};

LADDER_TASK{"09_ruled_line_arc", "a ruled sheet between a line and an arc", true, true,
            [] {
                ON_LineCurve a(P(0, 0, 0), P(20, 0, 0));
                ON_ArcCurve b(ON_Arc(P(0, 10, 0), P(10, 10, 6), P(20, 10, 0)));
                fl::RuledResult r = fl::ruledSurface(a, b, kTol);
                return one(std::move(r.brep), r.error);
            },
            crossed(false)};

LADDER_TASK{"09_flow_loft", "a flowing loft through three circles, capped", true, true,
            [] {
                auto a = circleAt(0, 0, 0, 10), b = circleAt(2, 0, 20, 14), c = circleAt(0, 3, 40, 8);
                fl::FlowLoftResult r = fl::flowLoft({a.get(), b.get(), c.get()}, fl::FlowLoftOptions{}, kTol);
                return one(std::move(r.brep), r.error);
            },
            crossed()};

LADDER_TASK{"09_building_from_mass", "BuildingFromMass's walls, windows and floors on a twisted mass", false, false,
            [] {
                auto F = std::make_shared<ms::Form>(massForm("twist 45", 20, 20, 35, 10));
                if (!F->ok) return Made{{}, F->why};
                bld::Input in;
                in.footprint = rect(0, 0, 20, 20);
                in.height = F->height;
                for (const auto& p : F->pieces) in.masses.push_back(std::shared_ptr<const ON_Geometry>(F, p.brep.get()));
                bld::Rules r;
                r.facade = "windows", r.storeys = 10, r.typicalHeight = 3.5, r.groundHeight = 3.5, r.topHeight = 3.5, r.detail = "simple";
                bld::Building B = bld::build(in, r, kTol);
                if (!B.ok) return Made{{}, B.why};
                if (B.storeys.size() != 10) return Made{{}, std::to_string(B.storeys.size()) + " storeys, want 10"};
                Made m;
                int invalid = 0;
                for (auto& p : B.pieces)
                    if (p.brep) {
                        invalid += !p.brep->IsValid();
                        m.add(std::move(p.brep));
                    }
                if (invalid) return Made{{}, std::to_string(invalid) + " of its pieces are not valid breps"};
                return m;
            },
            Expect{}};

}  // namespace
