// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41B (docs/commands/diagram.md): the grammar's six-step example and a second, curved set, built from real
// geometry (breps made with DNURBS's own Boolean, an extrusion with a vaulted profile, a SubD form). Used by the Diagram
// command's Example option, the tests and the acceptance pictures.
#include <cmath>

#include "core/Boolean.h"
#include "core/Diagram.h"
#include "core/PrimitiveShape.h"
#include "core/SubD.h"

namespace dn {

namespace {

// The grammar's coordinates run x to the drawing's right-down (east) and y to its left-down (south), z up; the model's
// north is +y, so a grammar point (x, y, z) is the model point (x, -y, z).
// The grammar's units are schematic: a floor is about 10 of them, 3.5 m; the example is built in metres (x 0.35), so
// people and trees come out at their true size.
const double kUnit = 0.35;
ON_3dPoint G(double x, double y, double z) { return ON_3dPoint(kUnit * x, -kUnit * y, kUnit * z); }

std::shared_ptr<const ON_Geometry> box(double x, double y, double z, double w, double d, double h)
{
    ON_3dPoint c[8] = {G(x, y + d, z), G(x + w, y + d, z), G(x + w, y, z), G(x, y, z),
                       G(x, y + d, z + h), G(x + w, y + d, z + h), G(x + w, y, z + h), G(x, y, z + h)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

// A flat rectangle (an open planar surface) at height z.
std::shared_ptr<const ON_Geometry> sheet(double x, double y, double z, double w, double d)
{
    ON_3dPoint c[4] = {G(x, y + d, z), G(x + w, y + d, z), G(x + w, y, z), G(x, y, z)};
    ON_PlaneSurface ps(ON_Plane(c[0], c[1], c[3]));
    ps.SetExtents(0, ON_Interval(0, c[0].DistanceTo(c[1])));
    ps.SetExtents(1, ON_Interval(0, c[0].DistanceTo(c[3])));
    return std::shared_ptr<const ON_Geometry>(ps.BrepForm());
}

// A vertical rectangle in the plane x = const, from y0 to y1 (grammar), z0 to z1.
std::shared_ptr<const ON_Geometry> wallX(double x, double y0, double y1, double z0, double z1)
{
    ON_Plane pl(G(x, y1, z0), G(x, y0, z0), G(x, y1, z1));
    ON_PlaneSurface ps(pl);
    ps.SetExtents(0, ON_Interval(0, kUnit * std::abs(y1 - y0)));
    ps.SetExtents(1, ON_Interval(0, kUnit * (z1 - z0)));
    return std::shared_ptr<const ON_Geometry>(ps.BrepForm());
}

std::shared_ptr<const ON_Geometry> unite(const std::vector<std::shared_ptr<const ON_Geometry>>& parts)
{
    std::vector<const ON_Brep*> in;
    for (const auto& p : parts) in.push_back(ON_Brep::Cast(p.get()));
    BooleanResult r = booleanSets(in, {}, BooleanOp::Union, 1e-6);
    if (r.breps.size() == 1) return std::shared_ptr<const ON_Geometry>(r.breps.front().release());
    return parts.front();
}

std::shared_ptr<const ON_Geometry> minus(const std::shared_ptr<const ON_Geometry>& a, const std::shared_ptr<const ON_Geometry>& b)
{
    BooleanResult r = booleanSolids(*ON_Brep::Cast(a.get()), *ON_Brep::Cast(b.get()), BooleanOp::Difference, 1e-6);
    if (r.breps.size() == 1) return std::shared_ptr<const ON_Geometry>(r.breps.front().release());
    return a;
}

std::shared_ptr<const ON_Geometry> polyline(const std::vector<ON_3dPoint>& pts, bool closed)
{
    ON_Polyline pl;
    for (const auto& p : pts) pl.Append(p);
    if (closed) pl.Append(pts.front());
    return std::make_shared<ON_PolylineCurve>(pl);
}

std::shared_ptr<const ON_Geometry> point(const ON_3dPoint& p) { return std::make_shared<ON_Point>(p); }

std::shared_ptr<const ON_Geometry> line(const ON_3dPoint& a, const ON_3dPoint& b) { return std::make_shared<ON_LineCurve>(a, b); }

void add(DiagramStep& s, std::shared_ptr<const ON_Geometry> g, const std::string& role = {}, const std::string& outline = {},
         const std::string& text = {})
{
    DiagramObject o;
    o.geometry = std::move(g);
    o.role = role;
    o.outline = outline;
    o.text = text;
    s.objects.push_back(std::move(o));
}

}  // namespace

std::vector<DiagramStep> diagramSixStepExample()
{
    const double W = 80, D = 70, H = 48;
    const double ctx[][5] = {{-50, -40, 34, 24, 14}, {-8, -44, 44, 22, 20}, {44, -40, 40, 22, 10}, {96, -30, 26, 34, 18},
                             {98, 12, 28, 36, 24},   {96, 56, 26, 26, 10},  {-52, -8, 26, 28, 10}, {-52, 28, 26, 34, 18},
                             {-48, 76, 50, 18, 8},   {14, 82, 36, 18, 12},  {62, 80, 28, 18, 6}};
    auto ground = [&](DiagramStep& s) {
        for (const auto& c : ctx) add(s, box(c[0], c[1], 0, c[2], c[3], c[4]), "context");
        add(s, polyline({G(0, 0, 0), G(W, 0, 0), G(W, D, 0), G(0, D, 0)}, true), "lot");
    };
    const auto whole = box(0, 0, 0, W, D, H);
    const auto courtyard = box(20, 20, -1, 40, 30, H + 2);
    const auto uShape = minus(whole, courtyard);
    const auto backAndSides = unite({box(0, 0, 0, W, 20, H), box(0, 20, 0, 20, 50, H), box(60, 20, 0, 20, 50, H)});
    std::vector<DiagramStep> steps(6);

    // 01 SITE: the lot, marked as this step's object.
    steps[0].title = "SITE  场地";
    steps[0].caption = "周边为既有街区；地块朝南临街";
    ground(steps[0]);
    add(steps[0], sheet(0, 0, 0.3, W, D), "operated", "dashed");
    add(steps[0], point(G(58, -18, 0)), "north");
    // (The lot's front side is dimensioned by the site step itself, card 44G: no label of its own, card 77M.)

    // 02 EXTRUDE: the whole lot pushed up; a fat arrow up.
    steps[1].title = "EXTRUDE  挤出";
    steps[1].caption = "按容积率上限挤满地块";
    ground(steps[1]);
    add(steps[1], whole, "operated");
    add(steps[1], line(G(40, 35, H + 5), G(40, 35, H + 36)), "arrow");
    // The lot's edges pushed up all round: small red arrows at the corners.
    for (const auto& c : {std::pair<double, double>{0, 0}, {W, 0}, {W, D}, {0, D}})
        add(steps[1], line(G(c.first, c.second, H + 1), G(c.first, c.second, H + 15)), "arrow_red");

    // 03 CARVE: the courtyard taken out (lifted, red dashes), the block before (black dashes).
    steps[2].title = "CARVE  挖庭院";
    steps[2].caption = "中心挖空，每户获得内院采光";
    ground(steps[2]);
    add(steps[2], sheet(20, 20, 0.4, 40, 30), "operated");
    add(steps[2], uShape);
    add(steps[2], whole, "previous");
    add(steps[2], box(20, 20, H + 18, 40, 30, H), "removed");
    for (const auto& c : {std::pair<double, double>{20, 50}, {60, 50}, {60, 20}}) add(steps[2], point(G(c.first, c.second, H + 18)), "drop");
    add(steps[2], line(G(66, 30, H + 54), G(66, 30, H + 22)), "arrow");

    // 04 PRESS: the south wing pressed down to two floors; the sun reaches the courtyard.
    steps[3].title = "PRESS  压低南翼";
    steps[3].caption = "南翼降至两层，阳光进入庭院";
    ground(steps[3]);
    add(steps[3], sheet(20, 20, 0.4, 40, 30), "sun");
    add(steps[3], backAndSides);
    add(steps[3], box(20, 50, 0, 40, 20, 20), "operated");
    add(steps[3], whole, "previous");
    add(steps[3], box(20, 50, 20, 40, 20, H - 20), "removed");
    add(steps[3], line(G(40, 60, H + 32), G(40, 60, 24)), "arrow");
    {
        const ON_3dPoint sun = G(-69, 129, 60);
        add(steps[3], point(sun), "sun_icon", {}, "S");
        add(steps[3], polyline({sun, G(20, 50, 20), G(20, 20, 0), G(60, 20, 0), G(60, 50, 20)}, true), "sun_light");
    }

    // 05 CUT: the south wing cut at its east end; the street runs into the courtyard.
    steps[4].title = "CUT  切开入口";
    steps[4].caption = "南翼东端切开，街道直通庭院";
    ground(steps[4]);
    add(steps[4], backAndSides);
    add(steps[4], box(20, 50, 0, 24, 20, 20));
    add(steps[4], wallX(44.0, 50, 70, 0, 20), "operated");
    add(steps[4], whole, "previous");
    add(steps[4], box(44, 50, 0, 16, 20, 20), "removed");
    add(steps[4], line(G(52, 100, 0.3), G(52, 72, 0.3)), "arrow_red");
    add(steps[4], point(G(52, 92, 0)), "person");
    add(steps[4], point(G(50, 32, 0)), "person");

    // 06 PROGRAM: housing above, shops on the street floor, the public wing; the courtyard planted.
    steps[5].title = "PROGRAM  程序";
    steps[5].caption = "功能分色";
    ground(steps[5]);
    add(steps[5], unite({box(0, 0, 8, W, 20, H - 8), box(0, 20, 8, 20, 50, H - 8), box(60, 20, 8, 20, 50, H - 8)}), "program:res");
    add(steps[5], box(20, 50, 0, 24, 20, 20), "program:pub");
    add(steps[5], unite({box(0, 0, 0, W, 20, 8), box(0, 20, 0, 20, 50, 8), box(60, 20, 0, 20, 50, 8)}), "program:com");
    add(steps[5], sheet(20, 20, 0.4, 40, 30), "landscape");
    add(steps[5], whole, "previous");
    for (const auto& t : {std::pair<double, double>{30, 30}, {48, 26}, {-20, 92}, {100, 94}}) add(steps[5], point(G(t.first, t.second, 0)), "tree");
    for (const auto& p : {std::pair<double, double>{52, 88}, {70, 94}, {30, 36}}) add(steps[5], point(G(p.first, p.second, 0)), "person");
    return steps;
}

std::vector<DiagramStep> diagramCurvedRoofExample()
{
    // A market hall under a barrel vault on a 90 x 60 lot, split for a passage, a SubD pavilion in the gap.
    const double L = 72, Wd = 30, wall = 7, rise = 19;
    auto vault = [&](double y0, double y1) {
        // The profile in the plane y = y0 (model coordinates), extruded to y1.
        ON_PolyCurve prof;
        prof.Append(new ON_LineCurve(ON_3dPoint(0, y0, 0), ON_3dPoint(Wd, y0, 0)));
        prof.Append(new ON_LineCurve(ON_3dPoint(Wd, y0, 0), ON_3dPoint(Wd, y0, wall)));
        ON_Arc arc(ON_3dPoint(Wd, y0, wall), ON_3dPoint(Wd / 2, y0, rise), ON_3dPoint(0, y0, wall));
        prof.Append(new ON_ArcCurve(arc));
        prof.Append(new ON_LineCurve(ON_3dPoint(0, y0, wall), ON_3dPoint(0, y0, 0)));
        ON_Plane pl(ON_3dPoint(0, y0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis);
        ON_Brep* b = ON_BrepTrimmedPlane(pl, prof);
        if (!b) return std::shared_ptr<const ON_Geometry>();
        ON_LineCurve path(ON_3dPoint(0, y0, 0), ON_3dPoint(0, y1, 0));
        ON_BrepExtrude(*b, path, true);
        if (b->IsSolid() && b->SolidOrientation() == -1) b->Flip();
        return std::shared_ptr<const ON_Geometry>(b);
    };
    auto mbox = [](double x, double y, double z, double w, double d, double h) {
        ON_3dPoint c[8] = {ON_3dPoint(x, y, z), ON_3dPoint(x + w, y, z), ON_3dPoint(x + w, y + d, z), ON_3dPoint(x, y + d, z),
                           ON_3dPoint(x, y, z + h), ON_3dPoint(x + w, y, z + h), ON_3dPoint(x + w, y + d, z + h), ON_3dPoint(x, y + d, z + h)};
        return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
    };
    auto msheet = [](double x, double y, double z, double w, double d) {
        ON_PlaneSurface ps(ON_Plane(ON_3dPoint(x, y, z), ON_3dVector::XAxis, ON_3dVector::YAxis));
        ps.SetExtents(0, ON_Interval(0, w));
        ps.SetExtents(1, ON_Interval(0, d));
        return std::shared_ptr<const ON_Geometry>(ps.BrepForm());
    };
    auto pebble = [&]() -> std::shared_ptr<const ON_Geometry> {
        PrimitiveShape s;
        s.kind = PrimitiveShape::Kind::Ellipsoid;
        s.frame = ON_Plane(ON_3dPoint(Wd * 0.8, L / 2, 2.5), ON_3dVector::XAxis, ON_3dVector::YAxis);
        s.a = 13, s.b = 7.5, s.c = 11;
        SubDFaceCounts counts;
        counts.sphereFaces = 2;
        auto sd = subdForShape(s, counts);
        if (!sd) return nullptr;
        return std::shared_ptr<const ON_Geometry>(sd.release());
    };
    const double ctx[][6] = {{-34, -14, 22, 26, 10}, {-34, 20, 22, 30, 16}, {-34, 58, 22, 22, 9}, {44, -16, 26, 24, 12},
                             {46, 16, 22, 36, 20},   {46, 60, 24, 20, 8},   {-8, 82, 46, 14, 11}, {-6, -30, 40, 12, 7}};
    auto ground = [&](DiagramStep& s) {
        for (const auto& c : ctx) add(s, mbox(c[0], c[1], 0, c[2], c[3], c[4]), "context");
        add(s, polyline({ON_3dPoint(-6, -6, 0), ON_3dPoint(Wd + 6, -6, 0), ON_3dPoint(Wd + 6, L + 6, 0), ON_3dPoint(-6, L + 6, 0)}, true), "lot");
    };
    const double gap0 = L / 2 - 9, gap1 = L / 2 + 9;
    const auto hall = vault(0, L), north = vault(gap1, L), south = vault(0, gap0), slice = vault(gap0, gap1);
    const auto peb = pebble();
    std::vector<DiagramStep> steps(6);
    steps[0].title = "SITE  场地";
    steps[0].caption = "旧市场的地块，南北向长条";
    ground(steps[0]);
    add(steps[0], msheet(-6, -6, 0.3, Wd + 12, L + 12), "operated", "dashed");

    steps[1].title = "VAULT  拱顶";
    steps[1].caption = "一道筒拱罩住整个市场";
    ground(steps[1]);
    add(steps[1], hall, "operated");
    add(steps[1], line(ON_3dPoint(Wd / 2, L / 2, rise + 4), ON_3dPoint(Wd / 2, L / 2, rise + 30)), "arrow");

    steps[2].title = "SPLIT  分开";
    steps[2].caption = "中段抽去，东西向穿行";
    ground(steps[2]);
    add(steps[2], north);
    add(steps[2], south);
    add(steps[2], hall, "previous");
    add(steps[2], slice, "removed");
    add(steps[2], line(ON_3dPoint(Wd + 26, L / 2, 0.3), ON_3dPoint(Wd + 4, L / 2, 0.3)), "arrow_red");
    add(steps[2], line(ON_3dPoint(-24, L / 2, 0.3), ON_3dPoint(-4, L / 2, 0.3)), "arrow_red");

    steps[3].title = "PEBBLE  卵石";
    steps[3].caption = "缺口里放一个圆润的小馆";
    ground(steps[3]);
    add(steps[3], north);
    add(steps[3], south);
    if (peb) add(steps[3], peb, "operated");
    add(steps[3], line(ON_3dPoint(Wd * 0.8, L / 2, 44), ON_3dPoint(Wd * 0.8, L / 2, 17)), "arrow");

    steps[4].title = "SUN  采光";
    steps[4].caption = "拱顶朝南，阳光落进缺口";
    ground(steps[4]);
    add(steps[4], north);
    add(steps[4], south);
    if (peb) add(steps[4], peb);
    add(steps[4], msheet(0, gap0, 0.4, Wd, gap1 - gap0), "sun");
    {
        const ON_3dPoint sun(-34, -46, 48);
        add(steps[4], point(sun), "sun_icon");
        add(steps[4], polyline({sun, ON_3dPoint(0, gap0, 0), ON_3dPoint(Wd, gap0, 0), ON_3dPoint(Wd, gap1, 0), ON_3dPoint(0, gap1, 0)}, true), "sun_light");
    }

    steps[5].title = "PROGRAM  程序";
    steps[5].caption = "南为公共市场，北为办公，小馆是教室";
    ground(steps[5]);
    add(steps[5], south, "program:pub");
    add(steps[5], north, "program:off");
    if (peb) add(steps[5], peb, "program:edu");
    add(steps[5], msheet(0, gap0, 0.4, Wd, gap1 - gap0), "landscape");
    for (const auto& t : {ON_3dPoint(-8, 12, 0), ON_3dPoint(-8, 30, 0), ON_3dPoint(Wd + 8, 52, 0), ON_3dPoint(Wd + 8, 66, 0)}) add(steps[5], point(t), "tree");
    for (const auto& p : {ON_3dPoint(4, L / 2 - 4, 0), ON_3dPoint(6, L / 2 + 5, 0), ON_3dPoint(Wd + 12, L / 2 - 6, 0)}) add(steps[5], point(p), "person");
    return steps;
}

// Card 42B: a six-storey building on a 24 x 16 m plot, in metres, north +y. Ground floor 4.5 m (shops, a public lobby),
// floors 2-3 offices, floor 4 a public floor (a library), floors 5-6 flats set back from the east with a roof garden on
// the 4th floor's roof; a core in each floor. "spaces": a block per programme and floor, on layers named for their
// programme ("L2 办公"), with no roles (a programme stack reads them from the layer names). "structure": slabs, outer
// walls with ribbon windows, the core's walls, partitions, columns, a stair; people on the floors, trees round it.
DiagramStep diagramTowerExample(const std::string& which)
{
    auto mbox = [](double x0, double y0, double z0, double x1, double y1, double z1) {
        ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                           ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
        return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
    };
    auto msheet = [](double x0, double y0, double z, double x1, double y1) {
        ON_PlaneSurface ps(ON_Plane(ON_3dPoint(x0, y0, z), ON_3dVector::XAxis, ON_3dVector::YAxis));
        ps.SetExtents(0, ON_Interval(0, x1 - x0));
        ps.SetExtents(1, ON_Interval(0, y1 - y0));
        return std::shared_ptr<const ON_Geometry>(ps.BrepForm());
    };
    const double W = 24, D = 16, slab = 0.3, wall = 0.25;
    const double zs[] = {0, 4.5, 8.1, 11.7, 15.3, 18.9, 22.5};  // floor levels, then the roof
    auto east = [&](int f) { return f >= 4 ? 18.0 : W; };      // floors 5-6 set back
    DiagramStep s;
    const bool structure = which == "structure";
    s.title = structure ? "SECTION  剖透视" : "PROGRAM  功能叠层";
    s.caption = structure ? "六层：商业、办公、图书馆、住宅，屋顶花园" : "每层按功能分块，面积按楼板算";
    auto put = [&](std::shared_ptr<const ON_Geometry> g, const std::string& layer, const std::string& role = {}) {
        DiagramObject o;
        o.geometry = std::move(g);
        o.layer = layer;
        o.role = role;
        s.objects.push_back(std::move(o));
    };
    if (!structure) {
        // Programme blocks, a floor at a time; the core (stairs, lifts) on its own layer.
        const char* names[] = {"L1 商业", "L2 办公", "L3 办公", "L4 公共", "L5 住宅", "L6 住宅"};
        for (int f = 0; f < 6; ++f) {
            const double z0 = zs[f], z1 = zs[f + 1], e = east(f);
            const std::string layer = names[f];
            put(mbox(0, 0, z0, 10, D, z1), layer);
            put(mbox(10, 0, z0, 14, 11, z1), layer);
            put(mbox(14, 0, z0, e, D, z1), f == 0 ? std::string("L1 公共 Lobby") : layer);
            put(mbox(10, 11, z0, 14, D, z1), "Core 交通");
        }
        put(msheet(18, 0, zs[4], W, D), "Roof garden", "landscape");
        return s;
    }
    // Slabs (the 6th and the roof set back), a parapet round the roof garden.
    for (int f = 0; f <= 6; ++f) {
        const double z = zs[f], e = f >= 5 ? 18.0 : W;
        put(mbox(0, 0, z, e, D, z + slab), "Slabs");
        if (f == 4) {  // the 4th floor's roof east of the flats: a parapet round the garden
            put(mbox(18, 0, z + slab, W, wall, z + slab + 1.1), "Parapet");
            put(mbox(18, D - wall, z + slab, W, D, z + slab + 1.1), "Parapet");
            put(mbox(W - wall, wall, z + slab, W, D - wall, z + slab + 1.1), "Parapet");
        }
    }
    put(msheet(18.4, 0.4, zs[4] + slab + 0.02, W - 0.4, D - 0.4), "Roof garden", "landscape");
    for (int f = 0; f < 6; ++f) {
        const double z0 = zs[f] + slab, z1 = zs[f + 1], e = east(f);
        const std::string layer = "Walls";
        // North wall: a spandrel, a ribbon window, a head band; mullions every 4 m.
        put(mbox(0, D - wall, z0, e, D, z0 + 0.9), layer);
        put(mbox(0, D - wall, z1 - 0.6, e, D, z1), layer);
        for (double x = 0; x <= e - 0.2; x += 4) put(mbox(x, D - wall, z0 + 0.9, x + 0.2, D, z1 - 0.6), layer);
        put(mbox(e - 0.2, D - wall, z0 + 0.9, e, D, z1 - 0.6), layer);
        // South wall: the same rhythm (left out by the cut, in sight in the axon).
        put(mbox(0, 0, z0, e, wall, z0 + 0.9), layer);
        put(mbox(0, 0, z1 - 0.6, e, wall, z1), layer);
        for (double x = 0; x <= e - 0.2; x += 4) put(mbox(x, 0, z0 + 0.9, x + 0.2, wall, z1 - 0.6), layer);
        put(mbox(e - 0.2, 0, z0 + 0.9, e, wall, z1 - 0.6), layer);
        // West and east walls: solid, a slot window in the west.
        put(mbox(0, wall, z0, wall, D / 2 - 1, z1), layer);
        put(mbox(0, D / 2 + 1, z0, wall, D - wall, z1), layer);
        put(mbox(0, D / 2 - 1, z0, wall, D / 2 + 1, z0 + 0.9), layer);
        put(mbox(e - wall, wall, z0, e, D - wall, z1), layer);
        // The core: three walls and a door.
        put(mbox(10, 11, z0, 10 + wall, D - wall, z1), "Core");
        put(mbox(14 - wall, 11, z0, 14, D - wall, z1), "Core");
        put(mbox(10 + wall, 11, z0, 11, 11 + wall, z1), "Core");
        put(mbox(12.4, 11, z0, 14 - wall, 11 + wall, z1), "Core");
        put(mbox(11, 11, z1 - 0.9, 12.4, 11 + wall, z1), "Core");
        // Columns on a grid, inside.
        for (double x : {4.0, 18.0})
            if (x < e - 1)
                for (double y : {5.0, 11.0}) put(mbox(x - 0.2, y - 0.2, z0, x + 0.2, y + 0.2, z1), "Columns");
        // Partitions: the flats in rooms, a wall between shop and lobby.
        if (f >= 4) {
            put(mbox(6 - 0.1, 8.5, z0, 6 + 0.1, D - wall, z1), "Partitions");
            put(mbox(wall, 11, z0, 4.5, 11.12, z1), "Partitions");
        }
        if (f == 0) put(mbox(14 - 0.1, 1.5, z0, 14 + 0.1, 9, z1), "Partitions");
    }
    // A stair in the lobby up to the first floor: a flight of 16 steps along the core.
    for (int k = 0; k < 16; ++k) {
        const double x0 = 15.5 + k * 0.4, rise = (zs[1] - slab) / 16;
        put(mbox(x0, 12.5, slab, x0 + 0.4, 14, slab + rise * (k + 1)), "Stair");
    }
    // People on the floors and in the roof garden, trees on the north side and in the garden.
    const ON_3dPoint people[] = {ON_3dPoint(3, 10, slab),           ON_3dPoint(8.5, 13.5, slab),      ON_3dPoint(20, 10.5, slab),
                                 ON_3dPoint(7, 12, zs[1] + slab),   ON_3dPoint(16, 9.5, zs[2] + slab), ON_3dPoint(3, 13, zs[3] + slab),
                                 ON_3dPoint(15.5, 12, zs[3] + slab), ON_3dPoint(8, 9.5, zs[4] + slab), ON_3dPoint(2.5, 14, zs[5] + slab),
                                 ON_3dPoint(21, 11, zs[4] + slab + 0.02)};
    for (const auto& p : people) put(std::make_shared<ON_Point>(p), "People", "person");
    for (const auto& t : {ON_3dPoint(-3, 20, 0), ON_3dPoint(5, 21, 0), ON_3dPoint(15, 20.5, 0), ON_3dPoint(27, 21, 0),
                          ON_3dPoint(22.5, 13, zs[4] + slab + 0.02)})
        put(std::make_shared<ON_Point>(t), "Trees", "tree");
    return s;
}

}  // namespace dn
