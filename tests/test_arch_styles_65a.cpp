// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65A (docs/commands/batch65_arch_style_quality.md "65A"): recognition criteria for architectural styles. Each
// architecture measure on hand-built geometry (boxes, tilted panels, cylinders, in a metre model); the 40 styles carry
// 3-5 criteria in our words, each a registered measure listed in the format; check style_fit kind=arch reports the
// passes and the misses with how much they miss, on a building in a document and on the sheet's building; the five test
// masses; the ready-made pictures fresh for their styles' JSON.
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>

#include "core/Document.h"
#include "core/ModelCheck.h"
#include "core/StyleFit.h"
#include "core/arch/ArchFit.h"
#include "core/arch/ArchPreviews.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/StyleSheet.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace af = dn::arch::fit;
namespace pv = dn::arch::previews;
namespace st = dn::arch::style;
using Json = dn::json::Value;

namespace {

using Geo = std::shared_ptr<const ON_Geometry>;

Geo box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                             ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return Geo(ON_BrepBox(c));
}

// A panel tilted about x: its foot along y0 at z0, rising dz over the depth to y1, t thick.
Geo slope(double x0, double y0, double x1, double y1, double z0, double dz, double t)
{
    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0),     ON_3dPoint(x1, y0, z0),     ON_3dPoint(x1, y1, z0 + dz),     ON_3dPoint(x0, y1, z0 + dz),
                             ON_3dPoint(x0, y0, z0 + t), ON_3dPoint(x1, y0, z0 + t), ON_3dPoint(x1, y1, z0 + dz + t), ON_3dPoint(x0, y1, z0 + dz + t)};
    return Geo(ON_BrepBox(c));
}

// A box turned by `deg` about its first corner in plan.
Geo turnedBox(double l, double w, double h, double deg, double x = 0, double y = 0)
{
    const double a = deg * ON_PI / 180, c = std::cos(a), s = std::sin(a);
    auto P = [&](double u, double v, double z) { return ON_3dPoint(x + u * c - v * s, y + u * s + v * c, z); };
    const ON_3dPoint k[8] = {P(0, 0, 0), P(l, 0, 0), P(l, w, 0), P(0, w, 0), P(0, 0, h), P(l, 0, h), P(l, w, h), P(0, w, h)};
    return Geo(ON_BrepBox(k));
}

// A wall leaning: its foot 0..l along x, w thick, its top moved `lean` towards -y.
Geo leaningWall(double l, double w, double h, double lean)
{
    const ON_3dPoint k[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(l, 0, 0), ON_3dPoint(l, w, 0), ON_3dPoint(0, w, 0),
                             ON_3dPoint(0, -lean, h), ON_3dPoint(l, -lean, h), ON_3dPoint(l, w - lean, h), ON_3dPoint(0, w - lean, h)};
    return Geo(ON_BrepBox(k));
}

Geo cylinder(const ON_3dPoint& base, const ON_3dVector& axis, double r, double h)
{
    ON_3dVector a = axis;
    a.Unitize();
    const ON_Plane pl(base, a);
    const ON_Cylinder cyl(ON_Circle(pl, r), h);
    return Geo(ON_BrepCylinder(cyl, true, true));
}

af::Building building(const Geo& mass)
{
    af::Building b;
    if (mass) b.masses = {mass};
    b.metre = 1;
    b.tol = 0.001;
    return b;
}

void add(af::Building& b, const char* part, const Geo& g)
{
    af::Part p;
    p.geometry = g;
    p.part = part;
    b.parts.push_back(p);
}

double measure(const af::Building& b, const std::string& name, bool* ok = nullptr)
{
    for (const auto& [n, v] : af::measureAll(b))
        if (n == name) {
            if (ok) *ok = true;
            return v;
        }
    if (ok) *ok = false;
    return -1;
}

bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

// Four walls round 0..w x 0..d, t thick, from z0 to z1.
void walls(af::Building& b, double w, double d, double z0, double z1, double t = 0.3)
{
    add(b, "wall", box(0, 0, z0, w, t, z1));
    add(b, "wall", box(0, d - t, z0, w, d, z1));
    add(b, "wall", box(0, t, z0, t, d - t, z1));
    add(b, "wall", box(w - t, t, z0, w, d - t, z1));
}

// The 40 styles card 65A writes criteria for (the groups of close relatives the blind test uses).
const std::vector<std::vector<std::string>>& groups()
{
    static const std::vector<std::vector<std::string>> g = {
        {"wang-shu", "li-xiaodong", "dong-gong", "zhang-ke", "zhang-lei"},
        {"tadao-ando", "kengo-kuma", "sanaa", "toyo-ito", "sou-fujimoto"},
        {"le-corbusier", "mies-van-der-rohe", "alvar-aalto", "louis-kahn", "frank-lloyd-wright"},
        {"frank-gehry", "zaha-hadid", "rem-koolhaas", "daniel-libeskind", "big-bjarke-ingels"},
        {"peter-zumthor", "alvaro-siza", "herzog-de-meuron", "carlo-scarpa", "luis-barragan"},
        {"huizhou", "beijing-siheyuan", "jiangnan", "lingnan", "hakka-tulou"},
        {"modernist", "brutalism", "minimalism", "international-style", "high-tech"},
        {"classical", "neoclassical", "gothic", "art-deco", "baroque"},
    };
    return g;
}

}  // namespace

TEST(arch65a_measures_registered_and_in_the_format)
{
    const std::vector<std::string> names = af::measureNames();
    CHECK(names.size() == 56);  // card 74C8 below_grade_depth, stair_hole_count, ground_open_share; card 65C added five type measures (ArchTypology.cpp); card 74G arched_openings, pointed_openings; card 74C3 five unit measures; card 74C4 site_share, path_length, open_sides; card 74C5 lantern_count, lantern_share, clerestory_length; card 74C6 four roof measures; card 74C7 capital_span, shaped_columns; card 74C9 span, deck_rise, parapet_height, support_count
    for (const std::string& n : names) {
        const dn::form::MeasureKind* k = dn::form::measureKind(n);
        CHECK(k != nullptr);
        if (k) CHECK(k->what.find("[architecture]") != std::string::npos);
    }
    // The format's enum lists exactly them.
    const Json* rec = st::schema().get("layers") ? st::schema().get("layers")->get("recognition") : nullptr;
    CHECK(rec != nullptr);
    std::set<std::string> inSchema;
    if (rec)
        if (const Json* c = rec->get("criteria"))
            if (const Json* it = c->get("items"))
                if (const Json* f = it->get("fields"))
                    if (const Json* m = f->get("measure"))
                        if (const Json* v = m->get("values"))
                            for (const Json& x : v->items) inSchema.insert(x.s);
    CHECK(inSchema == std::set<std::string>(names.begin(), names.end()));
    CHECK(dn::form::criteriaText().find("wall_beyond_mass (m)") != std::string::npos);
    // A form shape measured with an architecture measure says why not.
    Json style = Json::object();
    Json crit = Json::array();
    Json c = Json::object();
    c.set("measure", Json::string("pilotis"));
    c.set("min", Json::number(0.5));
    crit.push(c);
    Json rec2 = Json::object();
    rec2.set("criteria", crit);
    style.set("recognition", rec2);
    const Geo b = box(0, 0, 0, 1, 1, 1);
    const dn::form::FitResult r = dn::form::styleFit(*b, style, 0.001);
    CHECK(r.rows.size() == 1 && !r.rows[0].measured && r.rows[0].miss.find("kind=arch") != std::string::npos);
}

TEST(arch65a_measure_walls_and_mass)
{
    // A wall plate running 2 m past a 10 x 10 x 6 mass; a 0.15 m string course 0.4 m out does not count.
    af::Building b = building(box(0, 0, 0, 10, 10, 6));
    walls(b, 10, 10, 0, 6);
    add(b, "wall", box(-2, -0.3, 0, 12, 0, 6));
    add(b, "wall", box(-0.4, -0.4, 3, 10.4, 10.4, 3.35));
    CHECK(near(measure(b, "wall_beyond_mass"), std::hypot(2.0, 0.3), 0.01));  // its corner, 2 m out and 0.3 m in front
    af::Building plain = building(box(0, 0, 0, 10, 10, 6));
    walls(plain, 10, 10, 0, 6);
    CHECK(near(measure(plain, "wall_beyond_mass"), 0, 1e-9));
    // Thickness: 0.3 m walls; 0.9 m walls.
    CHECK(near(measure(plain, "wall_thickness"), 0.3, 0.01));
    af::Building thick = building(box(0, 0, 0, 10, 10, 6));
    walls(thick, 10, 10, 0, 6, 0.9);
    CHECK(near(measure(thick, "wall_thickness"), 0.9, 0.01));
    // A wall turned 30 degrees: its own thickness, and all of it skewed off the mass's axes.
    af::Building turned = building(box(0, 0, 0, 10, 10, 6));
    add(turned, "wall", turnedBox(8, 0.4, 6, 30, 1, 1));
    CHECK(near(measure(turned, "wall_thickness"), 0.4, 0.01));
    CHECK(near(measure(turned, "skew_share"), 1, 0.01));
    CHECK(near(measure(plain, "skew_share"), 0, 1e-9));
    // Leaning: a wall whose top moves 2 m over 6 m leans 18 degrees (its two big faces, most of its area).
    af::Building lean = building(box(0, 0, 0, 10, 10, 6));
    add(lean, "wall", leaningWall(10, 0.3, 6, 2));
    const double tilt = measure(lean, "tilted_share");
    CHECK(tilt > 0.9 && tilt <= 1);
    CHECK(near(measure(plain, "tilted_share"), 0, 1e-9));
    // Curved: a round tower's side against four flat walls of the same height.
    af::Building round = building(box(0, 0, 0, 10, 10, 6));
    add(round, "wall", cylinder(ON_3dPoint(5, 5, 0), ON_3dVector::ZAxis, 5, 6));
    CHECK(near(measure(round, "curved_share"), 1, 0.01));
    walls(round, 10, 10, 0, 6);
    const double cs = measure(round, "curved_share");
    CHECK(cs > 0.25 && cs < 0.32);  // 2 pi 5 x 6 = 188 against about 480 of flat wall (both faces of each wall)
    CHECK(near(measure(plain, "curved_share"), 0, 1e-9));
    // Round openings: two holes through a wall (each a short cylinder's two circles), and arcs smaller than 0.4 m none.
    af::Building holes = building(box(0, 0, 0, 10, 10, 6));
    walls(holes, 10, 10, 0, 6);
    add(holes, "wall", cylinder(ON_3dPoint(3, 0, 3), ON_3dVector::YAxis, 1.0, 0.3));
    add(holes, "wall", cylinder(ON_3dPoint(7, 0, 3), ON_3dVector::YAxis, 1.0, 0.3));
    add(holes, "wall", cylinder(ON_3dPoint(5, 10, 3), ON_3dVector::YAxis, 0.2, 0.3));
    CHECK(near(measure(holes, "round_openings"), 2, 1e-9));
    CHECK(near(measure(plain, "round_openings"), 0, 1e-9));
    // Plinth: the walls start 1.2 m above the mass's foot.
    af::Building podium = building(box(0, 0, 0, 10, 10, 6));
    walls(podium, 10, 10, 1.2, 6);
    CHECK(near(measure(podium, "plinth_height"), 1.2, 1e-6));
    CHECK(near(measure(plain, "plinth_height"), 0, 1e-9));
}

TEST(arch65a_measure_ground_and_floors)
{
    // Pilotis: columns at the corners, walls from 3 m up: the outline 1.5 m up is open all round; one wall at the foot
    // closes a quarter of it.
    af::Building p = building(box(0, 0, 0, 10, 10, 6));
    for (const auto& [x, y] : std::vector<std::pair<double, double>>{{0, 0}, {9.6, 0}, {9.6, 9.6}, {0, 9.6}}) add(p, "wall", box(x, y, 0, x + 0.4, y + 0.4, 3));
    walls(p, 10, 10, 3, 6);
    CHECK(near(measure(p, "pilotis"), 1, 1e-9));
    CHECK(near(measure(p, "columns"), 4, 1e-9));
    add(p, "wall", box(0, 0, 0, 10, 0.3, 3));
    const double open = measure(p, "pilotis");
    CHECK(open > 0.6 && open < 0.8);  // the south side and a metre round each of its ends
    af::Building closed = building(box(0, 0, 0, 10, 10, 6));
    walls(closed, 10, 10, 0, 6);
    CHECK(near(measure(closed, "pilotis"), 0, 1e-9));
    CHECK(near(measure(closed, "columns"), 0, 1e-9));
    // Slabs: three levels, the top one smaller: two storeys, one terrace; an upper floor reaching 3 m out past the ground
    // storey's walls.
    af::Building s = building(box(0, 0, 0, 10, 10, 9));
    walls(s, 10, 10, 0, 9);
    add(s, "slab", box(0, 0, 0, 10, 10, 0.3));
    add(s, "slab", box(0, 0, 3, 10, 10, 3.3));
    add(s, "slab", box(0, 0, 6, 6, 10, 6.3));
    CHECK(near(measure(s, "storeys"), 2, 1e-9));
    CHECK(near(measure(s, "terraces"), 1, 1e-9));
    CHECK(near(measure(s, "cantilever"), 0, 1e-9));
    add(s, "slab", box(-3, 0, 6.5, 10, 10, 6.8));  // within 1.5 m of the level below: the same level
    CHECK(near(measure(s, "storeys"), 2, 1e-9));
    CHECK(near(measure(s, "cantilever"), 3, 1e-6));
    // Courts: a ring of roof round a 4 x 4 m opening in a 10 x 10 plan.
    af::Building c = building(box(0, 0, 0, 10, 10, 6));
    walls(c, 10, 10, 0, 6);
    add(c, "roof", box(0, 0, 6, 10, 3, 6.3));
    add(c, "roof", box(0, 7, 6, 10, 10, 6.3));
    add(c, "roof", box(0, 3, 6, 3, 7, 6.3));
    add(c, "roof", box(7, 3, 6, 10, 7, 6.3));
    CHECK(near(measure(c, "court_share"), 0.16, 0.02));
    af::Building full = building(box(0, 0, 0, 10, 10, 6));
    add(full, "roof", box(0, 0, 6, 10, 10, 6.3));
    CHECK(near(measure(full, "court_share"), 0, 1e-9));
}

TEST(arch65a_measure_roofs)
{
    // A gable: two panels rising 30 degrees from the eaves to a ridge at y = 5, reaching 1 m past the walls at the eaves.
    af::Building g = building(box(0, 0, 0, 10, 10, 6));
    walls(g, 10, 10, 0, 6);
    const double rise = 6 * std::tan(30 * ON_PI / 180);
    add(g, "roof", slope(0, -1, 10, 5, 6, rise, 0.2));
    add(g, "roof", slope(0, 11, 10, 5, 6, rise, 0.2));
    const double pitch = measure(g, "roof_pitch");
    CHECK(pitch > 27 && pitch < 31);  // the panels' ends are upright; their tops 30
    CHECK(near(measure(g, "roof_folds"), 2, 1e-9));
    CHECK(near(measure(g, "eave_overhang"), 0.5, 1e-6));  // 1 m on two sides, none on the gables
    // Flat with a 1 m eave all round.
    af::Building f = building(box(0, 0, 0, 10, 10, 6));
    walls(f, 10, 10, 0, 6);
    add(f, "roof", box(-1, -1, 6, 11, 11, 6.3));
    CHECK(near(measure(f, "roof_pitch"), 0, 1e-6));
    CHECK(near(measure(f, "roof_folds"), 0, 1e-9));
    CHECK(near(measure(f, "eave_overhang"), 1, 1e-6));
    // A gable wall stepped up 1.2 m over a flat roof next to it.
    add(f, "wall", box(0, 0, 6, 0.3, 10, 7.5));
    CHECK(near(measure(f, "wall_over_roof"), 1.2, 1e-6));
    af::Building low = building(box(0, 0, 0, 10, 10, 6));
    walls(low, 10, 10, 0, 6);
    add(low, "roof", box(0, 0, 6, 10, 10, 6.3));
    CHECK(near(measure(low, "wall_over_roof"), 0, 1e-9));
    // 2026-12-23: a pitched roof over a level slab (the top storey's ceiling): the slab is not seen and not counted; a
    // level roof beside the pitched one (a lower wing's) is.
    af::Building over = building(box(0, 0, 0, 10, 10, 6));
    walls(over, 10, 10, 0, 6);
    add(over, "roof", box(0, 0, 6, 10, 10, 6.3));
    add(over, "roof", slope(0, -1, 10, 5, 6.3, rise, 0.2));
    add(over, "roof", slope(0, 11, 10, 5, 6.3, rise, 0.2));
    const double covered = measure(over, "roof_pitch");
    std::printf("    a 30 degree gable over a level slab reads %.1f\n", covered);
    CHECK(covered > 27 && covered < 31);
    add(over, "roof", box(10, 0, 3, 16, 10, 3.3));  // 60 m2 of level roof next to it
    const double beside = measure(over, "roof_pitch");
    std::printf("    with a level wing roof beside it %.1f\n", beside);
    CHECK(beside > 15 && beside < 26);
    bool ok = true;
    af::Building none = building(box(0, 0, 0, 10, 10, 6));
    walls(none, 10, 10, 0, 6);
    measure(none, "roof_pitch", &ok);
    CHECK(!ok);  // no roof: not measured
}

TEST(arch65a_measure_glass_and_screens)
{
    // A 10 x 10 x 6 mass (240 m2 of sides): four panes 2 x 1.5 set 0.5 m in from the south face.
    af::Building b = building(box(0, 0, 0, 10, 10, 6));
    walls(b, 10, 10, 0, 6);
    for (int i = 0; i < 4; ++i) add(b, "glass", box(1 + 2.2 * i, 0.5, 2, 3 + 2.2 * i, 0.52, 3.5));
    const double wr = measure(b, "window_ratio");
    // 2026-12-23: the window share of the four elevations. These panes stand behind whole walls: no elevation shows
    // them.
    CHECK(near(wr, 0, 1e-9));
    {
        // A 10 x 10 x 6 house with one opening 4 x 3 in its south wall and a pane in it, set back 0.15: the south
        // elevation is 12 of 60 window, the other three are blank.
        af::Building e = building(box(0, 0, 0, 10, 10, 6));
        add(e, "wall", box(0, 0, 0, 3, 0.3, 6));   // left of the opening
        add(e, "wall", box(7, 0, 0, 10, 0.3, 6));  // right of it
        add(e, "wall", box(3, 0, 0, 7, 0.3, 1));   // under it
        add(e, "wall", box(3, 0, 4, 7, 0.3, 6));   // over it
        add(e, "wall", box(0, 9.7, 0, 10, 10, 6));
        add(e, "wall", box(0, 0.3, 0, 0.3, 9.7, 6));
        add(e, "wall", box(9.7, 0.3, 0, 10, 9.7, 6));
        add(e, "glass", box(3, 0.15, 1, 7, 0.17, 4));
        const double plain = measure(e, "window_ratio");
        std::printf("    one opening 4 x 3 in a 10 x 10 x 6 house reads %.4f (12 / 240 = 0.05)\n", plain);
        CHECK(near(plain, 12.0 / 240, 0.004));
        // Fins 1 m deep and 0.6 wide on the two blank sides, east and west: wall pieces across the facade. Seen from
        // the south and north they widen the picture by a metre each side (2 x 6 more solid in each); from east and
        // west they stand in front of the wall. The window share falls only by that: 12 / 264.
        for (int i = 0; i < 5; ++i) {
            add(e, "wall", box(-1, 1 + 2 * i, 0, 0, 1.6 + 2 * i, 6));
            add(e, "wall", box(10, 1 + 2 * i, 0, 11, 1.6 + 2 * i, 6));
        }
        const double fins = measure(e, "window_ratio");
        std::printf("    with ten fins 1 m deep on its blank sides %.4f (12 / 264 = 0.0455)\n", fins);
        CHECK(near(fins, 12.0 / 264, 0.004));
        // A slab edge between two storeys of glass all round: glass 2.8 high, slab 0.3: 2 x 2.8 of 6.2 on each side.
        af::Building g = building(box(0, 0, 0, 10, 10, 6.2));
        add(g, "slab", box(0, 0, 0, 10, 10, 0.3));
        add(g, "slab", box(0, 0, 3.1, 10, 10, 3.4));
        for (int k = 0; k < 2; ++k) {
            const double z = 0.3 + 3.1 * k;
            add(g, "glass", box(0, 0, z, 10, 0.02, z + 2.8));
            add(g, "glass", box(0, 9.98, z, 10, 10, z + 2.8));
            add(g, "glass", box(0, 0.02, z, 0.02, 9.98, z + 2.8));
            add(g, "glass", box(9.98, 0.02, z, 10, 9.98, z + 2.8));
        }
        const double curtain = measure(g, "window_ratio");
        std::printf("    two storeys of glass between slab edges %.4f (5.6 / 6.2 = 0.903)\n", curtain);
        CHECK(near(curtain, 5.6 / 6.2, 0.02));
    }
    CHECK(near(measure(b, "reveal_depth"), 0.51, 0.01));
    // 2026-12-23: panes with only a mullion between them (0.2 m here) are one band of window: 8.6 long, 1.5 high. A long
    // horizontal window is built as such a row, and pane by pane it never read as long.
    CHECK(near(measure(b, "window_wide"), 8.6 / 1.5, 0.01));
    CHECK(near(measure(b, "window_tall"), 1.5 / 2, 0.01));  // the panes themselves, as before
    {
        // The same panes a metre apart are four windows; panes one above the other are not a band either.
        af::Building apart = building(box(0, 0, 0, 14, 10, 6));
        walls(apart, 14, 10, 0, 6);
        for (int i = 0; i < 4; ++i) add(apart, "glass", box(1 + 3 * i, 0.5, 2, 3 + 3 * i, 0.52, 3.5));
        CHECK(near(measure(apart, "window_wide"), 2 / 1.5, 0.01));
        af::Building stacked = building(box(0, 0, 0, 10, 10, 6));
        walls(stacked, 10, 10, 0, 6);
        add(stacked, "glass", box(4, 0.5, 1, 6, 0.52, 2.5));
        add(stacked, "glass", box(4, 0.5, 2.6, 6, 0.52, 4.1));
        CHECK(near(measure(stacked, "window_wide"), 2 / 1.5, 0.01));
    }
    CHECK(near(measure(b, "opening_variety"), 0, 1e-6));
    CHECK(near(measure(b, "opening_density"), 4 / 240.0 * 100, 1e-6));
    CHECK(near(measure(b, "slit_share"), 0, 1e-9));
    // A slit 0.3 x 3 and a band 8 x 1: slits; sizes now differ.
    add(b, "glass", box(4, 9.6, 1, 4.3, 9.62, 4));
    add(b, "glass", box(1, 9.6, 4.5, 9, 9.62, 5.5));
    const double slit = measure(b, "slit_share");
    CHECK(slit > 0.4 && slit < 0.5);  // (0.9 + 8) of (12.1 + 0.9 + 8), about 0.42
    CHECK(measure(b, "opening_variety") > 0.5);
    // A screen of thin upright sticks 0.4 m apart along the whole south side: a quarter of the four sides.
    af::Building s = building(box(0, 0, 0, 10, 10, 6));
    walls(s, 10, 10, 0, 6);
    for (double x = 0.1; x < 10; x += 0.4) add(s, "frame", box(x, -0.3, 0, x + 0.05, -0.25, 6));
    CHECK(near(measure(s, "lattice_share"), 0.25, 0.02));
    CHECK(near(measure(b, "lattice_share"), 0, 1e-9));
    bool ok = true;
    af::Building none = building(box(0, 0, 0, 10, 10, 6));
    walls(none, 10, 10, 0, 6);
    measure(none, "window_tall", &ok);
    CHECK(!ok);  // no glass: not measured
    CHECK(near(measure(none, "window_ratio"), 0, 1e-9));
}

TEST(arch65a_forty_styles_have_criteria)
{
    std::set<std::string> registered;
    for (const std::string& n : af::measureNames()) registered.insert(n);
    int styles = 0;
    for (const auto& g : groups())
        for (const std::string& id : g) {
            ++styles;
            // Written in the style's own file (not only inherited), 3 to 5 of them, each a measure with a bound and words.
            const std::string own = st::libraryText(id);
            const auto j = dn::json::parse(own);
            const Json* rec = j && j->isObject() ? j->get("recognition") : nullptr;
            const Json* list = rec ? rec->get("criteria") : nullptr;
            CHECK(list && list->isArray() && list->items.size() >= 3 && list->items.size() <= 5);
            if (!list || !list->isArray()) {
                std::printf("  %s: no recognition.criteria of its own\n", id.c_str());
                continue;
            }
            for (const Json& c : list->items) {
                CHECK(registered.count(c.str("measure")) == 1);
                CHECK((c.get("min") && c.get("min")->isNumber()) || (c.get("max") && c.get("max")->isNumber()));
                CHECK(c.str("what").size() > 10 && !c.str("what_zh").empty());
            }
            Json full;
            std::string why;
            CHECK(st::resolve(id, full, why));
            CHECK(st::validate(*j).empty());
        }
    CHECK(styles == 40);
}

TEST(arch65a_check_style_fit_on_a_building)
{
    // A hand-built building in a metre document: pieces on the Building layers named as Building Rules names them.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    doc.setAbsoluteTolerance(0.001);
    dn::Layer parent;
    parent.name = "Building";
    const int pl = doc.addLayer(parent);
    std::map<std::string, int> layers;
    for (const char* n : {"Walls", "Glass", "Roof", "Slabs"}) {
        dn::Layer l;
        l.name = n;
        l.parent = pl;
        layers[n] = doc.addLayer(l);
    }
    auto put = [&](const Geo& g, const char* layer, const char* name) {
        const dn::ObjectId id = doc.add(*g, layers[layer]);
        doc.setObjectName(id, name);
        return id;
    };
    put(box(0, 0, 0, 10, 0.3, 6), "Walls", "Building 1 / 1F / wall");
    put(box(0, 9.7, 0, 10, 10, 6), "Walls", "Building 1 / 1F / wall");
    put(box(0, 0.3, 0, 0.3, 9.7, 6), "Walls", "Building 1 / 1F / wall");
    put(box(9.7, 0.3, 0, 10, 9.7, 6), "Walls", "Building 1 / 1F / wall");
    put(box(-2, -0.6, 0, 12, -0.3, 6), "Walls", "Building 1 / 1F / wall");  // a plate 2 m past the mass
    put(box(1, 0.5, 2, 3, 0.52, 3.5), "Glass", "Building 1 / 1F / glass");
    put(box(-0.2, -0.2, 6, 10.2, 10.2, 6.3), "Roof", "Building 1 / RF / roof");
    const dn::ObjectId mass = doc.add(*box(0, 0, 0, 10, 10, 6));
    // A style written here: walls past the mass (passes), little glass (passes), deep eaves (misses: the roof's edge is
    // 0.2 m past the walls on one side only, the plate standing out on the others; 0.05 on average).
    const char* text = R"({"id": "test-65a", "parent": "minimalism", "recognition": {"criteria": [
        {"measure": "wall_beyond_mass", "min": 1, "what": "walls run on past the mass", "what_zh": "墙伸出体块"},
        {"measure": "window_ratio", "max": 0.2, "what": "mostly solid wall", "what_zh": "以实墙为主"},
        {"measure": "eave_overhang", "min": 1, "what": "deep eaves all round", "what_zh": "深出檐"}]}})";
    dn::CheckRequest q;
    q.checks = {"style_fit"};
    q.style = text;
    q.styleKind = "arch";
    dn::Info a = dn::runChecks(doc, q);
    const dn::Info* rows = a.get("results");
    CHECK(rows && rows->list.size() == 1);  // one building, not one row an object
    if (rows && rows->list.size() == 1) {
        const dn::Info& r = rows->list[0];
        CHECK(r.get("kind") && r.get("kind")->text == "arch");
        CHECK(r.get("passed") && r.get("passed")->number == 2 && r.get("of") && r.get("of")->number == 3);
        CHECK(r.get("summary") && r.get("summary")->text.find("eave_overhang 0.05, needs at least 1 (0.95 short)") != std::string::npos);
        if (r.get("summary")) std::printf("  %s\n", r.get("summary")->text.c_str());
    }
    CHECK(a.get("failed") && !a.get("failed")->list.empty() && a.get("failed")->list[0].text.find("0.95 short") != std::string::npos);
    // Given ids: the mass among them is the mass (wall_beyond_mass measured against it).
    std::vector<dn::ObjectId> ids;
    for (const dn::Object& o : doc.objects()) ids.push_back(o.id);
    q.ids = ids;
    a = dn::runChecks(doc, q);
    CHECK(a.get("results") && a.get("results")->list.size() == 1 && a.get("results")->list[0].get("passed")->number == 2);
    // A library style, and an object that is no building.
    q.style = "tadao-ando";
    q.styleKind = "";
    a = dn::runChecks(doc, q);
    CHECK(a.get("results") && a.get("results")->list.size() == 1 && a.get("results")->list[0].get("kind")->text == "arch");
    q.ids = {mass};
    a = dn::runChecks(doc, q);
    CHECK(a.get("results") && a.get("results")->list[0].get("summary")->text.find("not a building") != std::string::npos);
}

TEST(arch65a_test_masses_and_the_sheet_building)
{
    const std::map<std::string, std::array<double, 3>> sizes = {{"house", {12, 9, 7}}, {"slab", {30, 18, 12}}, {"tower", {30, 30, 80}}, {"plot", {40, 40, 6}}};
    for (const std::string& n : pv::massNames()) {
        std::string why;
        const Geo g = pv::testMass(n, 1000, &why);
        CHECK(g != nullptr);
        if (!g) {
            std::printf("  %s: %s\n", n.c_str(), why.c_str());
            continue;
        }
        const ON_Brep* b = ON_Brep::Cast(g.get());
        CHECK(b && b->IsSolid() && b->IsValid());
        ON_BoundingBox bb;
        g->GetBoundingBox(bb, true);
        if (auto it = sizes.find(n); it != sizes.end()) {
            CHECK(near(bb.Diagonal().x, it->second[0] * 1000, 1) && near(bb.Diagonal().y, it->second[1] * 1000, 1) && near(bb.Diagonal().z, it->second[2] * 1000, 1));
        } else {
            CHECK(n == "curved" && near(bb.Diagonal().z, 15000, 200) && b && b->m_F.Count() > 2);
        }
    }
    CHECK(pv::testMass("nothing", 1) == nullptr);
    // The sheet keeps each style's building; style_fit on it (Tadao Ando on the slab) measures every criterion.
    const pv::Tile t = pv::makeTile("tadao-ando", "slab");
    CHECK(t.ok);
    if (!t.ok) std::printf("  tadao-ando on the slab: %s\n", t.why.c_str());
    CHECK(t.request.steps.size() == 1 && t.request.steps[0].title.empty());  // no names on the picture
    CHECK(!t.building.parts.empty() && t.building.masses.size() == 1);
    CHECK(t.fit.error.empty() && t.fit.total() >= 3 && t.fit.total() <= 5);
    int measured = 0;
    for (const auto& r : t.fit.rows) {
        measured += r.measured;
        if (!r.pass) CHECK(!r.miss.empty() && (r.miss.find("short") != std::string::npos || r.miss.find("over") != std::string::npos || r.miss.find("not measured") != std::string::npos));
    }
    CHECK(measured >= t.fit.total() - 1);
    const pv::Tile titled = pv::makeTile("classical", "house", "simple", true);
    CHECK(titled.ok && !titled.request.steps.empty() && titled.request.steps[0].title.find("CLASSICAL") != std::string::npos);
    std::atomic<bool> stop{true};
    CHECK(!pv::makeTile("classical", "house", "simple", false, &stop).ok);  // cancelled before it starts
}

TEST(arch65a_previews_fresh)
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::path(DNURBS_SOURCE_DIR) / "data" / "arch_styles" / "previews";
    const std::vector<std::string> ids = pv::previewIds();
    CHECK(ids.size() >= 200);
    int stale = 0, missing = 0;
    std::set<std::string> want(ids.begin(), ids.end());
    for (const std::string& id : ids) {
        std::ifstream f(dir / (id + ".json"));
        if (!f || !fs::exists(dir / (id + ".png"))) {
            ++missing;
            if (missing <= 5) std::printf("  %s: no ready-made picture (re-run tools/arch_styles/make_previews.py)\n", id.c_str());
            continue;
        }
        std::stringstream ss;
        ss << f.rdbuf();
        pv::Meta m;
        std::string why;
        CHECK(pv::readMeta(ss.str(), m, why));
        if (m.hash != pv::styleHash(id)) {
            ++stale;
            if (stale <= 5) std::printf("  %s: its picture is older than the style (re-run tools/arch_styles/make_previews.py)\n", id.c_str());
        }
        CHECK(m.id == id && m.mass == "slab");
    }
    CHECK(missing == 0);
    CHECK(stale == 0);
    // No pictures of styles that are gone.
    if (fs::exists(dir))
        for (const auto& e : fs::directory_iterator(dir)) {
            const std::string stem = e.path().stem().string();
            if (!want.count(stem)) std::printf("  %s: a picture of no style\n", e.path().filename().string().c_str());
            CHECK(want.count(stem) == 1);
        }
}
