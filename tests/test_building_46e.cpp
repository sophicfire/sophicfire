// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 46E (docs/commands/procedural_architecture.md, 46E): building and site details. Acute wall corners closed on the
// mitre; homes split into units (point access, double- and single-loaded corridors, a courtyard block); stairs in the
// cores; OSM roads joined at junctions, roofs from roof:shape, building:part instead of its outline; several pads
// balanced together; a road's grade limit.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>

#include "core/Measure.h"
#include "core/Terrain.h"
#include "core/TerrainField.h"
#include "core/UrbanPlan.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/Osm.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace osm = dn::arch::osm;
namespace tf = dn::tfield;
namespace urban = dn::urban;
using bld::Pt;
using bld::Region;

namespace {

Region rect(double x0, double y0, double x1, double y1) { return Region{{Pt(x0, y0), Pt(x1, y0), Pt(x1, y1), Pt(x0, y1)}, {}}; }

bool closedShells(const ON_Brep& b)
{
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (b.m_E[i].m_ti.Count() != 2) return false;
    return b.m_F.Count() > 0;
}

double msSince(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// Units of a storey: their areas add up with the corridor to the net area, ids unique, sizes like homes.
void checkUnits(const bld::Building& B, const char* access, double minArea, double maxArea)
{
    std::set<std::string> ids;
    int storeys = 0;
    for (const bld::Storey& s : B.storeys) {
        if (s.access.empty()) continue;
        ++storeys;
        CHECK(s.access == access);
        CHECK(s.netArea > 0 && s.unitArea > 0 && s.corridorArea > 0);
        const double sum = s.unitArea + s.corridorArea;
        if (std::fabs(sum - s.netArea) > 0.005 * s.netArea)
            std::printf("    storey %d: units %.2f + corridor %.2f = %.2f, net %.2f\n", s.index, s.unitArea, s.corridorArea, sum, s.netArea);
        CHECK(std::fabs(sum - s.netArea) <= 0.005 * s.netArea);
    }
    CHECK(storeys > 0);
    for (const bld::Unit& u : B.units) {
        CHECK(ids.insert(u.id).second);
        if (u.area < minArea || u.area > maxArea) std::printf("    unit %s: %.1f m2\n", u.id.c_str(), u.area);
        CHECK(u.area >= minArea && u.area <= maxArea);
        CHECK(u.shape.outer.size() >= 3);
    }
}

// With DNURBS_46E_SVG=<folder>: a storey's plan drawn to <folder>/<name>.svg (units tinted with their numbers and areas,
// the corridor grey, inner walls, cores, stairs seen from above) to look at the layouts. Nothing is written otherwise.
void planSvg(const bld::Building& B, int storey, const char* name)
{
    const char* dir = std::getenv("DNURBS_46E_SVG");
    if (!dir || !*dir) return;
    const bld::Storey& s = B.storeys[size_t(storey)];
    ON_BoundingBox bb;
    for (const auto& p : s.plan.outer) bb.Set(ON_3dPoint(p.x, p.y, 0), true);
    const double k = 12, pad = 30;
    const double W = (bb.m_max.x - bb.m_min.x) * k + 2 * pad, H = (bb.m_max.y - bb.m_min.y) * k + 2 * pad;
    auto X = [&](double x) { return pad + (x - bb.m_min.x) * k; };
    auto Y = [&](double y) { return pad + (bb.m_max.y - y) * k; };
    std::string svg = "<svg xmlns='http://www.w3.org/2000/svg' width='" + std::to_string(int(W)) + "' height='" + std::to_string(int(H)) +
                      "' viewBox='0 0 " + std::to_string(int(W)) + " " + std::to_string(int(H)) + "'><rect width='100%' height='100%' fill='white'/>";
    auto ring = [&](const bld::Ring& r) {
        std::string d;
        for (size_t i = 0; i < r.size(); ++i) d += (i ? " L" : "M") + std::to_string(X(r[i].x)) + "," + std::to_string(Y(r[i].y));
        return d + " Z";
    };
    auto region = [&](const Region& g, const char* fill) {
        std::string d = ring(g.outer);
        for (const auto& h : g.holes) d += " " + ring(h);
        svg += "<path d='" + d + "' fill='" + fill + "' fill-rule='evenodd' stroke='none'/>";
    };
    static const char* tints[] = {"#f3e3c3", "#dfe9d3", "#f1d9d0", "#d9e3ee", "#ece0ef", "#f6efc8"};
    int i = 0;
    for (const bld::Unit& u : B.units) {
        if (u.storey != storey) continue;
        region(u.shape, tints[i++ % 6]);
        const Pt c = urban::centroid(u.shape.outer);
        char t[200];
        std::snprintf(t, sizeof t, "<text x='%.1f' y='%.1f' font-size='12' font-family='Helvetica' text-anchor='middle'>%s / %.0f m2</text>", X(c.x),
                      Y(c.y), u.id.c_str(), u.area);
        svg += t;
    }
    for (const auto& p : B.pieces) {
        if (p.storey != storey || !p.brep) continue;
        const char* fill = p.part == bld::Part::Wall        ? "#222"
                           : p.part == bld::Part::Partition ? "#555"
                           : p.part == bld::Part::Core      ? "#333"
                           : p.part == bld::Part::Stair     ? "#999"
                                                            : nullptr;
        if (!fill) continue;
        // Each face looking up, as its outline.
        for (int f = 0; f < p.brep->m_F.Count(); ++f) {
            const ON_BrepFace& face = p.brep->m_F[f];
            ON_3dVector n = face.NormalAt(face.Domain(0).Mid(), face.Domain(1).Mid());
            if (face.m_bRev) n = -n;
            if (n.z < 0.99) continue;
            std::string d;
            for (int li = 0; li < face.LoopCount(); ++li) {
                const ON_BrepLoop* l = face.Loop(li);
                for (int ti = 0; ti < l->TrimCount(); ++ti) {
                    const ON_BrepTrim* tr = l->Trim(ti);
                    const ON_BrepEdge* e = tr->Edge();
                    if (!e) continue;
                    const ON_3dPoint q = tr->m_bRev3d ? e->PointAtEnd() : e->PointAtStart();
                    d += (ti ? " L" : " M") + std::to_string(X(q.x)) + "," + std::to_string(Y(q.y));
                }
                d += " Z";
            }
            svg += "<path d='" + d + "' fill='" + std::string(fill) + "' fill-rule='evenodd' stroke='none' opacity='" +
                   (p.part == bld::Part::Stair ? "0.5" : "1") + "'/>";
        }
    }
    svg += "</svg>";
    if (FILE* f = std::fopen((std::string(dir) + "/" + name + ".svg").c_str(), "w")) {
        std::fputs(svg.c_str(), f);
        std::fclose(f);
    }
}

int count(const bld::Building& B, bld::Part p, int storey = -1)
{
    int n = 0;
    for (const auto& x : B.pieces)
        if (x.part == p && (storey < 0 || x.storey == storey)) ++n;
    return n;
}

}  // namespace

// Acute outer corners: the walls stop on the mitre; nothing pokes out past the plan, every wall shell closed and valid.
TEST(building_46e_acute_corners)
{
    // A wedge with 30 and 60 degree corners, and a parallelogram with 45 degree corners.
    const double s3 = std::sqrt(3.0);
    std::vector<Region> plans = {Region{{Pt(0, 0), Pt(40, 0), Pt(40, 40 / s3 * 1.0)}, {}},
                                 Region{{Pt(0, 0), Pt(36, 0), Pt(50, 14), Pt(14, 14)}, {}}};
    for (const Region& plan : plans) {
        bld::Input in;
        in.footprint = plan;
        in.storeys = 3;
        bld::Rules R;
        R.function = "residential";
        R.units = "off";
        const bld::Building B = bld::build(in, R, 1e-6);
        CHECK(B.ok);
        int walls = 0;
        for (const auto& p : B.pieces) {
            if (p.part != bld::Part::Wall && !(p.part == bld::Part::Roof && p.kind == "parapet")) continue;
            ++walls;
            CHECK(p.brep && p.brep->IsValid());
            CHECK(closedShells(*p.brep));
            CHECK(p.faces.size() == size_t(p.brep->m_F.Count()));
            // Every corner of the walls inside the plan (or on its edge).
            int out = 0;
            for (int v = 0; v < p.brep->m_V.Count(); ++v) {
                const ON_3dPoint q = p.brep->m_V[v].point;
                if (!plan.contains(Pt(q.x, q.y)) && urban::distToRing(plan.outer, Pt(q.x, q.y)) > 1e-6) ++out;
            }
            if (out) std::printf("    %s storey %d: %d corners outside the plan\n", bld::partName(p.part), p.storey, out);
            CHECK(out == 0);
        }
        CHECK(walls == 4);  // three storeys of walls and the roof's parapet
    }
    // A right-angled plan keeps its walls as they were (boxes from corner to corner).
    {
        bld::Input in;
        in.footprint = rect(0, 0, 30, 12);
        in.storeys = 2;
        bld::Rules R;
        R.units = "off";
        const bld::Building B = bld::build(in, R, 1e-6);
        bool reach = false;
        for (const auto& p : B.pieces)
            if (p.part == bld::Part::Wall)
                for (int v = 0; v < p.brep->m_V.Count(); ++v)
                    if (p.brep->m_V[v].point.DistanceTo(ON_3dPoint(30, 0, p.brep->m_V[v].point.z)) < 1e-9) reach = true;
        CHECK(reach);
    }
}

// A point tower: a lobby round the core, five or six corner and side units, each 60-130 m2; stairs in the core.
TEST(building_46e_units_point_tower)
{
    bld::Input in;
    in.footprint = rect(0, 0, 27, 24);
    in.storeys = 18;
    in.type = "point";
    bld::Rules R;
    R.function = "residential";
    const auto t0 = std::chrono::steady_clock::now();
    const bld::Building B = bld::build(in, R, 1e-6);
    const double ms = msSince(t0);
    CHECK(B.ok);
    planSvg(B, 5, "point_tower");
    checkUnits(B, "point", 55, 140);
    const int perStorey = int(B.units.size()) / 17;
    std::printf("    point tower: %zu units (%d a storey), %.1f ms\n", B.units.size(), perStorey, ms);
    CHECK(int(B.units.size()) == perStorey * 17);  // every storey above the lobby floor
    CHECK(perStorey >= 4 && perStorey <= 7);
    CHECK(B.storeys[0].access.empty());           // the ground floor is the lobby
    CHECK(B.units.front().id == "201");
    // Stairs in the core on every storey but the top (no roof overrun below eight storeys: here there is one).
    CHECK(count(B, bld::Part::Stair) == 18);
    CHECK(count(B, bld::Part::Partition) >= 17);
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Stair || p.part == bld::Part::Partition || p.part == bld::Part::Unit) {
            CHECK(p.brep && p.brep->IsValid() && closedShells(*p.brep));
        }
    // Units cover their storey's plan inside the walls: no unit outside, none in the core.
    const bld::Storey& s = B.storeys[5];
    for (const bld::Unit& u : B.units)
        if (u.storey == 5) {
            const Pt c = urban::centroid(u.shape.outer);
            CHECK(s.plan.contains(c));
        }
}

// Slabs: deep ones double-loaded (corridor in the middle, full-depth end units), shallow ones single-loaded.
TEST(building_46e_units_slabs)
{
    {
        bld::Input in;
        in.footprint = rect(0, 0, 64, 18);
        in.storeys = 8;
        in.type = "slab";
        bld::Rules R;
        R.function = "residential";
        const bld::Building B = bld::build(in, R, 1e-6);
        CHECK(B.ok);
        planSvg(B, 3, "slab_double");
        checkUnits(B, "double", 45, 150);
        const bld::Storey& s = B.storeys[3];
        // The corridor: about 1.6 m wide between the full-depth end units (about 2 x 10 m), less the cores standing in it.
        std::printf("    double-loaded 64 x 18: %zu units a storey, corridor %.1f m2, net %.1f m2\n", B.units.size() / 7, s.corridorArea, s.netArea);
        CHECK(s.corridorArea > 1.6 * 30 && s.corridorArea < 1.6 * 64 + 80);
        CHECK(B.units.size() / 7 >= 8 && B.units.size() / 7 <= 16);
    }
    {
        bld::Input in;
        in.footprint = rect(0, 0, 60, 12);
        in.storeys = 6;
        in.type = "slab";
        bld::Rules R;
        R.function = "residential";
        const bld::Building B = bld::build(in, R, 1e-6);
        CHECK(B.ok);
        planSvg(B, 3, "slab_single");
        checkUnits(B, "single", 40, 140);
        // The corridor along the north: every unit's middle south of it.
        for (const bld::Unit& u : B.units) CHECK(urban::centroid(u.shape.outer).y < 12 - 0.3 - 1.6);
        std::printf("    single-loaded 60 x 12: %zu units a storey\n", B.units.size() / 5);
    }
    // Asked for: the same deep slab single-loaded, and Units off.
    {
        bld::Input in;
        in.footprint = rect(0, 0, 64, 18);
        in.storeys = 4;
        bld::Rules R;
        R.function = "residential";
        R.access = "single";
        const bld::Building B = bld::build(in, R, 1e-6);
        checkUnits(B, "single", 30, 260);
        R.units = "off";
        const bld::Building C = bld::build(in, R, 1e-6);
        CHECK(C.units.empty() && count(C, bld::Part::Stair) == 0 && count(C, bld::Part::Partition) == 0);
        R.units = "maybe";
        CHECK(!bld::build(in, R, 1e-6).ok);
    }
}

// A courtyard block (a ring): a corridor round the courtyard side; offices get stairs, no units.
TEST(building_46e_units_courtyard_and_office)
{
    Region g = rect(0, 0, 48, 40);
    g.holes.push_back({Pt(12, 12), Pt(12, 28), Pt(36, 28), Pt(36, 12)});
    bld::Input in;
    in.footprint = g;
    in.storeys = 6;
    in.type = "perimeter";
    bld::Rules R;
    R.function = "residential";
    const bld::Building B = bld::build(in, R, 1e-6);
    CHECK(B.ok);
    planSvg(B, 3, "courtyard");
    checkUnits(B, "single", 45, 130);  // corners too: no unit swallows a corner and a leg
    std::printf("    courtyard 48 x 40: %zu units a storey\n", B.units.size() / 5);
    R.function = "office";
    const bld::Building O = bld::build(in, R, 1e-6);
    CHECK(O.ok && O.units.empty() && count(O, bld::Part::Stair) > 0);
}

// Speed: a 30-storey tower with units, and a district (simple detail: no units, as before).
TEST(building_46e_speed)
{
    bld::Input in;
    in.footprint = rect(0, 0, 30, 26);
    in.storeys = 30;
    bld::Rules R;
    R.function = "residential";
    auto t0 = std::chrono::steady_clock::now();
    const bld::Building B = bld::build(in, R, 1e-6);
    const double tower = msSince(t0);
    in.footprint = rect(0, 0, 72, 16);
    in.storeys = 12;
    t0 = std::chrono::steady_clock::now();
    const bld::Building S = bld::build(in, R, 1e-6);
    const double slab = msSince(t0);
    std::printf("    30-storey tower with units: %zu pieces, %zu units, %.1f ms; 12-storey 72 m slab: %zu units, %.1f ms\n", B.pieces.size(),
                B.units.size(), tower, S.units.size(), slab);
    CHECK(B.ok && S.ok && !B.units.empty() && !S.units.empty());
    CHECK(tower < 2000 && slab < 2000);
}

// ---- 46E, OSM

namespace {

// A crossing of two streets and a T, a gabled house, a hipped one with roof:levels, a skillion, a building with two parts.
const char* kOsm = R"(<osm version='0.6'>
<bounds minlat='31.2290' minlon='121.4690' maxlat='31.2310' maxlon='121.4710'/>
<node id='1' lat='31.2300' lon='121.4690'/><node id='2' lat='31.2300' lon='121.4710'/>
<node id='3' lat='31.2290' lon='121.4700'/><node id='4' lat='31.2310' lon='121.4700'/>
<node id='5' lat='31.2300' lon='121.4705'/><node id='6' lat='31.2290' lon='121.4705'/>
<way id='10'><nd ref='1'/><nd ref='2'/><tag k='highway' v='secondary'/></way>
<way id='11'><nd ref='3'/><nd ref='4'/><tag k='highway' v='residential'/></way>
<way id='12'><nd ref='5'/><nd ref='6'/><tag k='highway' v='service'/></way>
<node id='20' lat='31.23020' lon='121.46920'/><node id='21' lat='31.23020' lon='121.46940'/><node id='22' lat='31.23030' lon='121.46940'/><node id='23' lat='31.23030' lon='121.46920'/>
<way id='30'><nd ref='20'/><nd ref='21'/><nd ref='22'/><nd ref='23'/><nd ref='20'/><tag k='building' v='house'/><tag k='building:levels' v='2'/><tag k='roof:shape' v='gabled'/><tag k='roof:height' v='3'/><tag k='name' v='Gable House'/></way>
<node id='24' lat='31.23020' lon='121.46960'/><node id='25' lat='31.23020' lon='121.46980'/><node id='26' lat='31.23035' lon='121.46980'/><node id='27' lat='31.23035' lon='121.46960'/>
<way id='31'><nd ref='24'/><nd ref='25'/><nd ref='26'/><nd ref='27'/><nd ref='24'/><tag k='building' v='house'/><tag k='height' v='10'/><tag k='roof:shape' v='hipped'/><tag k='roof:levels' v='1'/><tag k='name' v='Hip House'/></way>
<node id='40' lat='31.23060' lon='121.46920'/><node id='41' lat='31.23060' lon='121.46940'/><node id='42' lat='31.23070' lon='121.46940'/><node id='43' lat='31.23070' lon='121.46920'/>
<way id='32'><nd ref='40'/><nd ref='41'/><nd ref='42'/><nd ref='43'/><nd ref='40'/><tag k='building' v='shed'/><tag k='building:levels' v='1'/><tag k='roof:shape' v='skillion'/><tag k='roof:direction' v='S'/><tag k='name' v='Lean-to'/></way>
<node id='50' lat='31.23060' lon='121.47020'/><node id='51' lat='31.23060' lon='121.47060'/><node id='52' lat='31.23080' lon='121.47060'/><node id='53' lat='31.23080' lon='121.47020'/>
<node id='54' lat='31.23060' lon='121.47040'/><node id='55' lat='31.23080' lon='121.47040'/>
<way id='33'><nd ref='50'/><nd ref='51'/><nd ref='52'/><nd ref='53'/><nd ref='50'/><tag k='building' v='yes'/><tag k='building:levels' v='4'/><tag k='name' v='Two Parts'/></way>
<way id='34'><nd ref='50'/><nd ref='54'/><nd ref='55'/><nd ref='53'/><nd ref='50'/><tag k='building:part' v='yes'/><tag k='building:levels' v='8'/></way>
<way id='35'><nd ref='54'/><nd ref='51'/><nd ref='52'/><nd ref='55'/><nd ref='54'/><tag k='building:part' v='yes'/><tag k='building:levels' v='3'/><tag k='roof:shape' v='gabled'/></way>
</osm>)";

const osm::Placed* placedNamed(const std::vector<osm::Placed>& v, const std::string& name)
{
    for (const auto& p : v)
        if (p.name == name && p.cls == osm::Class::Building) return &p;
    return nullptr;
}

}  // namespace

TEST(osm_46e_roofs_parts_and_junctions)
{
    osm::Data d;
    std::string why;
    CHECK(osm::parse(kOsm, d, why));
    osm::Result r;
    CHECK(osm::features(d, {}, r, why));
    CHECK(r.roofs == 4);  // gable, hip, skillion, the low part's gable
    CHECK(r.outlinesWithParts == 1);
    osm::GeometryOptions g;
    const auto placed = osm::geometry(r, g);
    // Roofs from the tags: the gabled house's walls to 6 m (2 levels), its ridge 3 m higher.
    {
        const auto* p = placedNamed(placed, "Gable House");
        CHECK(p);
        const auto* b = p ? ON_Brep::Cast(p->geometry.get()) : nullptr;
        CHECK(b && b->IsValid());
        if (b) {
            ON_BoundingBox bb;
            for (int v = 0; v < b->m_V.Count(); ++v) bb.Set(b->m_V[v].point, true);
            CHECK(std::fabs(bb.m_max.z - 9) < 1e-6);
            // A ridge: the top corners on one line, the gables vertical (two points at 9 m).
            int top = 0;
            for (int v = 0; v < b->m_V.Count(); ++v) top += std::fabs(b->m_V[v].point.z - 9) < 1e-6 ? 1 : 0;
            CHECK(top == 2);
            CHECK(dn::brepVolume(*b).value > 0);
        }
        bool tagged = false;
        for (const auto& kv : p->userText) tagged |= kv.first == "roof" && kv.second == "gable";
        CHECK(tagged);
    }
    // Hipped, height 10 with one roof level (3 m): walls to 7, the roof's top no higher than 10.
    {
        const auto* p = placedNamed(placed, "Hip House");
        const auto* b = p ? ON_Brep::Cast(p->geometry.get()) : nullptr;
        CHECK(b);
        if (b) {
            ON_BoundingBox bb;
            for (int v = 0; v < b->m_V.Count(); ++v) bb.Set(b->m_V[v].point, true);
            CHECK(bb.m_max.z <= 10 + 1e-6 && bb.m_max.z > 8);
            bool eave = false;
            for (int v = 0; v < b->m_V.Count(); ++v) eave |= std::fabs(b->m_V[v].point.z - 7) < 1e-6;
            CHECK(eave);
        }
    }
    // The skillion falls to the south: its low edge on the south side.
    {
        const auto* p = placedNamed(placed, "Lean-to");
        const auto* b = p ? ON_Brep::Cast(p->geometry.get()) : nullptr;
        CHECK(b);
        if (b) {
            ON_BoundingBox bb;
            for (int v = 0; v < b->m_V.Count(); ++v) bb.Set(b->m_V[v].point, true);
            double southTop = 0, northTop = 0;
            for (int v = 0; v < b->m_V.Count(); ++v) {
                const ON_3dPoint q = b->m_V[v].point;
                if (std::fabs(q.y - bb.m_min.y) < 1e-6) southTop = std::max(southTop, q.z);
                if (std::fabs(q.y - bb.m_max.y) < 1e-6) northTop = std::max(northTop, q.z);
            }
            CHECK(northTop > southTop + 1);
        }
    }
    // building:part: the outline has no mass; its two parts stand side by side (8 and 3 levels), named after it.
    {
        int parts = 0;
        double tall = 0, low = 1e9;
        for (const auto& p : placed)
            if (p.cls == osm::Class::Building && p.name == "Two Parts") {
                ++parts;
                const ON_BoundingBox bb = p.geometry->BoundingBox();
                tall = std::max(tall, bb.m_max.z), low = std::min(low, bb.m_max.z);
            }
        CHECK(parts == 2);
        // The low part: 3 levels (walls to 9 m) under a gable pitched from its width (no roof:height).
        if (!(std::fabs(tall - 24) < 1e-6 && low > 9 && low < 16)) std::printf("    parts: tall %.3f, low %.3f\n", tall, low);
        CHECK(std::fabs(tall - 24) < 1e-6 && low > 9 && low < 16);
    }
    // Junctions: one carriageway, no road band of its own, nothing counted twice; every road's middle on it.
    {
        std::vector<const ON_Brep*> areas;
        for (const auto& p : placed)
            if (p.cls == osm::Class::RoadArea) areas.push_back(ON_Brep::Cast(p.geometry.get()));
        int carriageways = 0;
        std::vector<std::vector<std::vector<ON_2dPoint>>> regions;
        for (const auto& f : r.features)
            if (f.cls == osm::Class::RoadArea && f.type == "carriageway") ++carriageways, regions.push_back(f.loops);
        CHECK(carriageways >= 1 && areas.size() == size_t(carriageways));
        auto inRegion = [](const std::vector<std::vector<ON_2dPoint>>& loops, const ON_2dPoint& q) {
            if (!urban::inRing(loops[0], q)) return false;
            for (size_t h = 1; h < loops.size(); ++h)
                if (urban::inRing(loops[h], q)) return false;
            return true;
        };
        // Overlap: a fine grid of points is in at most one surface; the road middles are in one.
        int twice = 0, covered = 0;
        for (double x = -100; x <= 100; x += 1.3)
            for (double y = -110; y <= 110; y += 1.3) {
                int in = 0;
                for (const auto& g2 : regions) in += inRegion(g2, ON_2dPoint(x, y)) ? 1 : 0;
                twice += in > 1 ? 1 : 0;
                covered += in > 0 ? 1 : 0;
            }
        CHECK(twice == 0 && covered > 100);
        for (const auto& f : r.features)
            if (f.cls == osm::Class::Road) {
                CHECK(f.joined);
                const ON_2dPoint m = f.line[0] + (f.line.back() - f.line[0]) * 0.37;
                int in = 0;
                for (const auto& g2 : regions) in += inRegion(g2, m) ? 1 : 0;
                CHECK(in == 1);
            }
        // The crossing's kerb corners are rounded: the carriageway has more than the 4 x 3 corners of square ones.
        size_t pts = 0;
        for (const auto& g2 : regions)
            for (const auto& l : g2) pts += l.size();
        if (pts <= 20) std::printf("    carriageway: %zu regions, %zu points\n", regions.size(), pts);
        CHECK(pts > 20);
    }
    // The old way: one band per road.
    osm::Options o;
    o.joinRoads = false;
    osm::Result r2;
    CHECK(osm::features(d, o, r2, why));
    const auto placed2 = osm::geometry(r2, g);
    int bands = 0;
    for (const auto& p : placed2) bands += p.cls == osm::Class::RoadArea ? 1 : 0;
    CHECK(bands == 3);
    // And the 45E test map joins too (5 vehicle roads and the footway's own band).
    {
        osm::Data d3;
        CHECK(osm::readFile(std::string(DNURBS_SOURCE_DIR) + "/tests/data/osm_45e_site.osm", d3, why));
        osm::Result r3;
        const auto t0 = std::chrono::steady_clock::now();
        CHECK(osm::features(d3, {}, r3, why));
        std::printf("    45E map: features with joined roads %.1f ms\n", msSince(t0));
        int joined = 0, own = 0;
        for (const auto& f : r3.features)
            if (f.cls == osm::Class::Road) (f.joined ? joined : own) += 1;
        CHECK(joined == 4 && own == 1);
    }
}

// ---- 46E, terrain

TEST(terrain_46e_pads_together)
{
    // A slope rising 12 % to the north; three pads stepping up it.
    auto t = tf::plane(0, 0, 160, 120, 1, 10, 0.12, 0);
    CHECK(t.has_value());
    if (!t) return;
    const dn::Terrain before = *t;
    std::vector<tf::Pad> pads;
    for (int i = 0; i < 3; ++i) {
        tf::Pad p;
        const double y0 = 20 + i * 30;
        p.outline = {ON_2dPoint(40, y0), ON_2dPoint(100, y0), ON_2dPoint(100, y0 + 18), ON_2dPoint(40, y0 + 18)};
        p.level = 4 + 3.0 * i;  // steps of 3 m
        pads.push_back(p);
    }
    tf::GradeSettings gs;
    gs.together = true;
    const auto t0 = std::chrono::steady_clock::now();
    const auto res = tf::grade(*t, pads, gs);
    const double ms = msSince(t0);
    double cut = 0, fill = 0;
    tf::volumes(before, *t, cut, fill);
    const double shift = tf::lastTogetherShift();
    std::printf("    three pads together: shift %.3f m, cut %.1f, fill %.1f m3, %.1f ms\n", shift, cut, fill, ms);
    CHECK(std::fabs(cut - fill) < 1e-3 * std::max(1.0, cut));
    CHECK(res.size() == 3);
    CHECK(std::fabs((res[1].level - res[0].level) - 3) < 1e-9 && std::fabs((res[2].level - res[1].level) - 3) < 1e-9);
    double pc = 0, pf = 0;
    for (const auto& p : res) pc += p.cut, pf += p.fill;
    CHECK(std::fabs(pc - cut) < 1e-6 * std::max(1.0, cut) && std::fabs(pf - fill) < 1e-6 * std::max(1.0, fill));
    // Each on its own (45D) balances each pad, but not the sum when slopes overlap; together with balance-marked pads
    // starts from the ground under each.
    auto t2 = before;
    for (auto& p : pads) p.balance = true;
    const auto res2 = tf::grade(t2, pads, gs);
    double c2 = 0, f2 = 0;
    tf::volumes(before, t2, c2, f2);
    CHECK(std::fabs(c2 - f2) < 1e-3 * std::max(1.0, c2));
    CHECK(res2[2].level > res2[1].level && res2[1].level > res2[0].level);
}

TEST(terrain_46e_road_grade_limit)
{
    // A ramp rising 20 % over 40 m in the middle of flat ground: a road over it.
    auto t = tf::plane(0, 0, 200, 20, 1, 0, 0, 0);
    CHECK(t.has_value());
    if (!t) return;
    for (int j = 0; j < t->ny; ++j)
        for (int i = 0; i < t->nx; ++i) {
            const double x = t->x0 + i * t->dx;
            t->z[t->index(i, j)] = std::clamp((x - 80) * 0.2, 0.0, 8.0);
        }
    ON_LineCurve road(ON_3dPoint(0, 10, 0), ON_3dPoint(200, 10, 0));
    tf::ProfileReport rep;
    const ON_Polyline warn = tf::followGround(*t, road, 0.5, 0, 0, 0.08, false, &rep);
    CHECK(!rep.eased && rep.steepestGround > 0.19 && rep.overLength > 35);
    CHECK(rep.atLength > 79 && rep.atLength < 121);
    const ON_Polyline eased = tf::followGround(*t, road, 0.5, 0, 0, 0.08, true, &rep);
    CHECK(rep.eased && rep.steepest <= 0.08 + 1e-9);
    double steep = 0;
    for (int k = 1; k < eased.Count(); ++k) steep = std::max(steep, std::fabs(eased[k].z - eased[k - 1].z) / eased[k].DistanceTo(ON_3dPoint(eased[k - 1].x, eased[k - 1].y, eased[k].z)));
    CHECK(steep <= 0.08 + 1e-9);
    // It cuts the crest and fills the foot about equally, the ends stay on the ground far from the ramp.
    CHECK(rep.maxCut > 1 && rep.maxFill > 1 && std::fabs(rep.maxCut - rep.maxFill) < 0.5);
    CHECK(std::fabs(eased[0].z) < 1e-9 && std::fabs(eased[eased.Count() - 1].z - 8) < 1e-9);
    // Under the limit nothing changes.
    const ON_Polyline same = tf::followGround(*t, road, 0.5, 0, 0, 0.25, true, &rep);
    CHECK(!rep.eased && same.Count() == warn.Count());
    for (int k = 0; k < same.Count(); ++k) CHECK(same[k].z == warn[k].z);
}
