// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch architectural tools that pick a face or an edge and make something from it, or place something from two points
// (docs/commands/sketch_1001_draw_edit.md, sketch_1001_walls.md, sketch_1001_stairs.md, sketch_1001_windows_roofs.md,
// SketchDivide of sketch_1001_setout.md). Options are typed as Name=Value; each shows its result until Enter.

#include "core/Tr.h"
#include "core/arch/ComponentBuild.h"
#include "core/arch/OpeningAlign.h"
#include "core/arch/Placement.h"
#include "core/commands/Sketch1001Common.h"

namespace dn {
namespace {

using namespace s1001cmd;
using namespace s1001;
using Spec = PickBuildCommand::Spec;

Built ok(std::string msg) { return {true, std::move(msg), {}}; }
Built no(std::string msg) { return {false, std::move(msg), {}}; }
std::string len(const CommandContext& ctx, double v) { return lengthText(ctx.doc, v); }
// Card 50A (docs/commands/components.md): what these commands make is a component type's (their options are its
// parameters, Options::fromType), built by its recipe (core/arch/ComponentBuild.h) with the options' values.
component::Built byType(const CommandContext& ctx, const Options& o, component::SketchTarget& g)
{
    const component::TypePtr t = o.type(ctx.doc);
    if (!t) return {false, 0, "There is no component type " + o.typeId() + "."};
    g.unit = mmUnit(ctx.doc);
    return component::buildSketch(*t, o.typeValues(*t), g);
}
component::Built onFace(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    component::SketchTarget g;
    g.out = &out, g.src = &src, g.face = p.face, g.at = p.at;
    return byType(ctx, o, g);
}
// Of an edge's two ends, the one nearer a point.
int nearerEnd(const SketchModel& m, int e, const ON_3dPoint& at)
{
    const auto& E = m.edges()[size_t(e)];
    if (!at.IsValid()) return E.v[1];
    return m.point(E.v[0]).DistanceTo(at) <= m.point(E.v[1]).DistanceTo(at) ? E.v[0] : E.v[1];
}

// ---------------------------------------------------------------- sizes that follow the model (card SK-SIZE)

// A face's extent across and along (the shorter and the longer side of its outline's box in its own plane).
std::pair<double, double> faceSpan(const SketchModel& m, int f)
{
    if (f < 0 || f >= int(m.faces().size()) || !m.faces()[size_t(f)].alive) return {0, 0};
    const ON_Plane pl = faceFrame(m, f);
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (const ON_3dPoint& q : facePoints(m, f)) {
        const ON_3dVector d = q - pl.origin;
        x0 = std::min(x0, d * pl.xaxis), x1 = std::max(x1, d * pl.xaxis);
        y0 = std::min(y0, d * pl.yaxis), y1 = std::max(y1, d * pl.yaxis);
    }
    if (x0 > x1) return {0, 0};
    return {std::min(x1 - x0, y1 - y0), std::max(x1 - x0, y1 - y0)};
}
// The size of a whole Sketch model (its box's longest side).
double modelSpan(const SketchModel& m)
{
    const ON_BoundingBox b = m.boundingBox();
    if (!b.IsValid()) return 0;
    const ON_3dVector d = b.Diagonal();
    return std::max({d.x, d.y, d.z});
}
// A size from what was picked: `share` of `span`, round, never more than the building-scale default `capMm` (so big models
// keep the sizes they always had; 0: no cap). Nothing picked to measure: the default.
double fromSpan(const CommandContext& ctx, double span, double share, double capMm)
{
    const double cap = capMm * mmUnit(ctx.doc);
    if (!(span > ctx.doc.absoluteTolerance())) return cap;
    const double v = niceSize(share * span);
    return capMm > 0 ? std::min(cap, v) : v;
}
// "Type Radius=… or click Radius."
std::string howToChange(const std::string& opt) { return "Type " + opt + "=… or click " + opt + "."; }

// ---------------------------------------------------------------- setting out: SketchDivide

Options divideOptions()
{
    Options o;
    o.choice("Mode", {"Count", "Distance", "MaxLength"}).integer("Count", 4).choice("Arrange", {"Ends", "Middles"});
    o.length("Distance", 1000).autoSized().choice("From", {"Start", "Middle", "MiddleSpaced"}).length("MaxLength", 1000).autoSized().yesNo("Points", false);
    return o;
}
Built buildDivide(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    if (p.edge < 0) return no("Pick an edge.");
    const int a = nearerEnd(src, p.edge, p.at);
    const int b = src.edges()[size_t(p.edge)].v[0] == a ? src.edges()[size_t(p.edge)].v[1] : src.edges()[size_t(p.edge)].v[0];
    const ON_3dPoint A = src.point(a), B = src.point(b);
    const double L = A.DistanceTo(B);
    const double step = fromSpan(ctx, L, 0.25, 1000);  // card SK-SIZE: a quarter of the edge, at most 1 m
    const auto pos = spreadPositions(L, Spread(o.index("Mode")), o.integer("Count"), Arrange(o.index("Arrange")),
                                     o.sized("Distance", step), From(o.index("From")), o.sized("MaxLength", step));
    Built r = ok("");
    int cuts = 0;
    for (double s : pos) {
        const ON_3dPoint q = A + (s / L) * (B - A);
        if (o.yes("Points")) r.points.push_back(q);
        if (s <= src.tolerance() || s >= L - src.tolerance()) continue;
        out.addVertex(q);
        ++cuts;
    }
    if (!cuts && r.points.empty()) return no("Nothing to divide at with those options.");
    r.message = "Divided into " + std::to_string(cuts + 1) + " pieces (" + len(ctx, L) + ").";
    return r;
}

// ---------------------------------------------------------------- draw / edit

Options taperOptions()
{
    Options o;
    o.length("Height", 1000).autoSized().choice("Taper", {"Inset", "Angle"}).length("Inset", 200).autoSized().angle("Angle", 15);
    return o;
}
Built buildTaper(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    // Card SK-SIZE: half the face's shorter side high (at most 1 m), a tenth of it in (at most 200 mm).
    const double across = faceSpan(src, p.face).first;
    const double h = o.sized("Height", fromSpan(ctx, across, 0.5, 1000));
    const bool byAngle = o.index("Taper") == 1;
    const double inset = !byAngle ? o.sized("Inset", fromSpan(ctx, across, 0.1, 200)) : h * std::tan(o.get("Angle") * ON_PI / 180);
    if (inset > 0 && p.face >= 0) {
        const double lim = taperInsetLimit(src, p.face);
        if (lim > 0 && inset >= lim - src.tolerance()) {
            if (byAngle)
                return no("Too steep for this face: the top would fold over itself. At " + len(ctx, h) + " high the Angle is under " +
                          num(std::floor(std::atan2(lim, h) * 1800 / ON_PI) / 10) + "° here (the face is " + len(ctx, across) +
                          " across). " + howToChange("Angle") + " Or lower the Height.");
            return no("Too big for this face: the top would fold over itself. Inset is under " + len(ctx, lim) + " here (the face is " +
                      len(ctx, across) + " across). " + howToChange("Inset"));
        }
    }
    std::string why;
    const int n = extrudeTaper(out, p.face, h, inset, &why);
    return n ? ok("Tapered: " + std::to_string(n) + " faces.") : no(why);
}

Options filletOptions()
{
    Options o;
    o.length("Radius", 500).autoSized().integer("Segments", 8);
    return o;
}
// "(the shorter edge is 96 mm)", with the corner's angle when it is not square.
std::string cornerText(const CommandContext& ctx, const CornerSize& c)
{
    std::string t = "the shorter edge is " + len(ctx, std::min(c.l1, c.l2));
    const double deg = c.angle * 180 / ON_PI;
    if (std::abs(deg - 90) > 0.5) t += ", the corner " + num(std::round(deg * 10) / 10) + "°";
    return "(" + t + ")";
}
Built buildFillet(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    if (p.edge < 0) return no("Pick an edge near a corner of a flat shape.");
    const int v = nearerEnd(src, p.edge, p.at);
    const CornerSize c = cornerSize(src, v, p.edge);
    // Card SK-SIZE: a quarter of the shorter edge (less where a sharp corner takes no more).
    const double r = o.sized("Radius", c.ok ? niceSize(std::min(0.25 * std::min(c.l1, c.l2), 0.9 * c.maxRadius())) : 500 * mmUnit(ctx.doc));
    if (c.ok && r > c.maxRadius() + src.tolerance())
        return no("Too big for this corner: Radius is at most " + len(ctx, c.maxRadius()) + " here " + cornerText(ctx, c) + ". " +
                  howToChange("Radius"));
    std::string why;
    return filletCorner(out, v, r, o.integer("Segments"), &why) ? ok("Corner rounded (Radius " + len(ctx, r) + ").") : no(why);
}
Options chamferOptions()
{
    Options o;
    o.length("Distance1", 300).autoSized().length("Distance2", 300).autoSized();
    return o;
}
Built buildChamfer(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    if (p.edge < 0) return no("Pick an edge near a corner of a flat shape.");
    const int v = nearerEnd(src, p.edge, p.at);
    const CornerSize c = cornerSize(src, v, p.edge);
    // Card SK-SIZE: a quarter of the shorter edge along both.
    const double a = c.ok ? niceSize(0.25 * std::min(c.l1, c.l2)) : 300 * mmUnit(ctx.doc);
    const double d1 = o.sized("Distance1", a), d2 = o.sized("Distance2", a);
    const bool big1 = c.ok && d1 > c.l1 + src.tolerance(), big2 = c.ok && d2 > c.l2 + src.tolerance();
    if (big1 || big2) {
        std::string lim;
        if (big1) lim = "Distance1 is at most " + len(ctx, c.l1) + " here (the picked edge is " + len(ctx, c.l1) + ")";
        if (big2) lim += std::string(big1 ? ", Distance2 at most " : "Distance2 is at most ") + len(ctx, c.l2) + " here (the other edge is " + len(ctx, c.l2) + ")";
        return no("Too big for this corner: " + lim + ". " + howToChange(big1 ? "Distance1" : "Distance2"));
    }
    std::string why;
    if (!chamferCorner(out, v, d1, d2, &why, p.edge)) return no(why);
    return ok("Corner cut (" + len(ctx, d1) + (std::abs(d1 - d2) > src.tolerance() ? " and " + len(ctx, d2) : std::string()) + ").");
}
Options extendOptions()
{
    Options o;
    o.length("Length", 0).autoSized();
    return o;
}
Built buildExtend(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    if (p.edge < 0) return no("Pick a line near the end to extend.");
    std::string why;
    // Card SK-SIZE: meeting nothing, it goes on by half its own length unless a Length is given.
    const auto& E = src.edges()[size_t(p.edge)];
    const double own = src.point(E.v[0]).DistanceTo(src.point(E.v[1]));
    const double d = extendEdge(out, p.edge, nearerEnd(src, p.edge, p.at), o.sized("Length", fromSpan(ctx, own, 0.5, 0)), &why);
    return d > 0 ? ok("Extended " + len(ctx, d) + ".") : no(why);
}
Options sliceOptions()
{
    Options o;
    o.length("Spacing", 3000).autoSized().length("First", 0);
    return o;
}
Built buildSlice(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    std::vector<int> faces;
    if (p.face >= 0) {
        faces = {p.face};
    } else {
        for (int f = 0; f < int(src.faces().size()); ++f)
            if (src.faces()[size_t(f)].alive) faces.push_back(f);
    }
    double zmin = 1e300, zmax = -1e300;
    for (int f : faces)
        for (int v : src.faces()[size_t(f)].outer) zmin = std::min(zmin, src.point(v).z), zmax = std::max(zmax, src.point(v).z);
    // Card SK-SIZE: a quarter of the height the faces span, at most a 3 m storey.
    const double sp = o.sized("Spacing", fromSpan(ctx, zmax > zmin ? zmax - zmin : 0, 0.25, 3000));
    if (sp <= src.tolerance()) return no("The spacing must be more than 0.");
    const double first = o.get("First") > src.tolerance() ? o.get("First") : sp;
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> segs;
    int levels = 0;
    for (double z = zmin + first; z < zmax - src.tolerance() && levels < 2000; z += sp, ++levels)
        for (int f : faces) {
            const auto s = levelSegments(src, f, z);
            segs.insert(segs.end(), s.begin(), s.end());
        }
    if (segs.empty()) return no("No level line crosses there; check Spacing and First.");
    for (const auto& [a, b] : segs) out.addEdge(a, b);
    return ok(std::to_string(levels) + " level lines.");
}
Options slopeOptions()
{
    Options o;
    o.choice("By", {"Angle", "Gradient", "Rise"}).angle("Angle", 5).number("Gradient", 12).length("Rise", 300).autoSized().choice("Mode", {"Move", "Draw"});
    return o;
}
Built buildSlope(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    if (p.edge < 0) return no("Pick an edge near its low end.");
    const int lo = nearerEnd(src, p.edge, p.at);
    const auto& E = src.edges()[size_t(p.edge)];
    const int hi = E.v[0] == lo ? E.v[1] : E.v[0];
    ON_3dVector plan = src.point(hi) - src.point(lo);
    plan.z = 0;
    const double l = plan.Length();
    if (l <= src.tolerance()) return no("That edge is vertical.");
    double rise = 0;
    switch (o.index("By")) {
    case 0: rise = l * std::tan(o.get("Angle") * ON_PI / 180); break;
    case 1: rise = o.get("Gradient") > 0 ? l / o.get("Gradient") : 0; break;
    default: rise = o.sized("Rise", fromSpan(ctx, l, 1.0 / 12, 300)); break;  // card SK-SIZE: 1 in 12 of the edge, at most 300 mm
    }
    if (std::abs(rise) <= src.tolerance()) return no("The slope comes to nothing.");
    const ON_3dVector up(0, 0, rise);
    if (o.index("Mode") == 0) {
        if (!out.transformVertices({hi}, ON_Xform::TranslationTransformation(up))) return no("That end could not be moved.");
    } else {
        out.addEdge(src.point(lo), src.point(hi) + up);
    }
    return ok("Rise " + len(ctx, rise) + " over " + len(ctx, l) + " (" + num(std::atan2(rise, l) * 180 / ON_PI) + "°).");
}

// ---------------------------------------------------------------- walls

Options wallOptions()
{
    Options o;
    o.choice("Align", {"Left", "Center", "Right"}, 1).length("Thickness", 200).autoSized().length("Height", 3000).autoSized().yesNo("Group", true);
    return o;
}
Built buildWall(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    std::vector<ON_3dPoint> chain;
    bool closed = false;
    if (p.face >= 0) {
        for (int v : src.faces()[size_t(p.face)].outer) chain.push_back(src.point(v));
        closed = true;
    } else if (p.edge < 0 || !chainOf(src, p.edge, true, chain, closed)) {
        return no("Pick a line (a run of lines) or a face's edge.");
    }
    // Which way the line goes (Left and Right are seen walking along it): a loop counterclockwise seen from above (Left
    // is inside), an open run from the end nearer the click.
    if (closed && loopNormal(chain).z < 0) std::reverse(chain.begin(), chain.end());
    if (!closed && p.at.IsValid() && chain.back().DistanceTo(p.at) < chain.front().DistanceTo(p.at)) std::reverse(chain.begin(), chain.end());
    // Card SK-SIZE: from the size of the object the line is part of: as high as it is big (at most 3 m), a twentieth of that
    // thick (at most 200 mm).
    double span = 0;
    if (const Object* obj = ctx.doc.find(p.id)) {
        ON_BoundingBox b;
        if (obj->geometry && obj->geometry->GetBoundingBox(b, false) && b.IsValid())
            span = std::max({b.Diagonal().x, b.Diagonal().y, b.Diagonal().z});
    }
    if (span <= 0) span = modelSpan(src);
    const double th = o.sized("Thickness", fromSpan(ctx, span, 0.05, 200)), h = o.sized("Height", fromSpan(ctx, span, 1.0, 3000));
    std::string why;
    if (!wallFromChain(out, chain, closed, Align(o.index("Align")), th, h, &why)) return no(why);
    return ok(std::string(closed ? "A ring of walls" : "A wall") + " " + len(ctx, h) + " high.");
}
Options openingOptions()
{
    Options o;
    o.fromType("sketch-opening", {"width", "height", "depth"}).typeOption();
    return o;
}
Built buildOpening(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    const auto b = onFace(ctx, src, p, o, out);
    return b.ok ? ok("Opening cut.") : no(b.why);
}
Options grooveOptions()
{
    Options o;
    o.length("Outer", 20).autoSized().length("Inner", 20).autoSized().length("Depth", 10).autoSized().length("Spacing", 300).autoSized();
    o.integer("Count", 3);
    return o;
}
Built buildGroove(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    // Card SK-SIZE: the defaults (300 mm apart, 20 wide, 10 deep) shrink with a face less than 1.2 m across.
    const double across = faceSpan(src, p.face).first;
    const double u = mmUnit(ctx.doc), k = across > 0 ? std::min(1.0, across / (1200 * u)) : 1.0;
    auto sz = [&](const char* n, double mm) { return o.sized(n, k < 1 ? niceSize(mm * u * k) : mm * u); };
    std::string why;
    const int n = cutGrooves(out, p.face, p.at, sz("Outer", 20), sz("Inner", 20), sz("Depth", 10), sz("Spacing", 300), o.integer("Count"), &why);
    return n ? ok(std::to_string(n) + " grooves.") : no(why);
}

// ---------------------------------------------------------------- windows, doors, screens, grilles

// The frames (card 50A: sketch-window-frame, sketch-door-frame, sketch-panel-divide).
Options frameOptions(const char* type, bool divide = false)
{
    Options o;
    if (divide) o.fromType(type, {"style", "width", "depth", "width2", "depth2", "rows", "columns", "divider", "location"});
    else o.fromType(type, {"style", "width", "depth", "width2", "depth2", "location"});
    o.typeOption();  // card 50C
    return o;
}
Built buildWindow(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    const auto b = onFace(ctx, src, p, o, out);
    return b.ok ? ok("Window frame.") : no(b.why);
}
Built buildDoor(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    const auto b = onFace(ctx, src, p, o, out);
    return b.ok ? ok("Door frame.") : no(b.why);
}
// SketchWindow, SketchDoor: an opening through the wall and its frame in one go (the user, 2026-11-16).
Options windowOptions(bool door)
{
    Options o;
    const char* type = door ? "sketch-door" : "sketch-window";  // card 50A
    o.fromType(type, {"width", "height"});
    // Exact place (the user, 2026-11-16: placing by eye was not exact; a door only moves left and right, a window up and
    // down too): Auto follows the click, a number places it from the wall face's left or right end, or above its bottom.
    o.length("Left", -1).perPick().length("Right", -1).perPick();
    if (!door) o.length("Sill", -1).perPick();
    // Card ALIGN (the user, 2026-12-07): the nearest opening's sill and head, its centre line, or both, taken exactly.
    o.choice("AlignTo", {"None", "Heights", "Centre", "Both"}, 0).perPick();
    o.fromType(type, {"frame", "style", "frame_width", "frame_depth"});
    // Card 50C: attached to the wall by default (pushing or moving the wall carries it; ArchRelease makes it plain).
    o.yesNo("Attach", true);
    o.typeOption();
    return o;
}
// Card 50C: the instance's own values: width and height, and the type's other parameters where they differ from it.
json::Value ownValues(const Options& o, const component::Type& t, double unit)
{
    json::Value v = json::Value::object();
    v.set("width", json::Value::number(o.get("Width")));
    v.set("height", json::Value::number(o.get("Height")));
    const component::Values def = component::defaults(t, component::unitsPerMm(unit)), cur = o.typeValues(t);
    for (const component::Param& p : t.params) {
        if (p.key == "width" || p.key == "height") continue;
        const double a = cur.get(p.key), b = def.get(p.key);
        if (std::abs(a - b) <= 1e-9 * std::max(1.0, std::abs(b))) continue;
        if (p.kind == component::ParamKind::Choice) v.set(p.key, json::Value::string(cur.str(p.key, p.choiceText())));
        else if (p.kind == component::ParamKind::Boolean) v.set(p.key, json::Value::boolean(a != 0));
        else v.set(p.key, json::Value::number(a));
    }
    return v;
}
// Card ALIGN: where a click on a wall face puts a window or door once lined up with the openings already there.
struct Lined {
    ON_3dPoint at = ON_3dPoint::UnsetPoint;  // the click, moved
    double height = -1;                      // AlignTo Heights: the height taken (below 0: as given)
    place::OpeningBox box;                   // the outline where it lands (before the wall decides: Left/Right/Sill win)
    std::vector<ON_Line> guides;
    std::vector<std::string> said;
    std::vector<place::OpeningBox> others;
    double tol = 0;
};
Lined lineUp(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, bool door)
{
    Lined L;
    L.at = p.at;
    if (p.face < 0 || p.face >= int(src.faces().size()) || !p.at.IsValid()) return L;
    const ON_3dVector N = src.faces()[size_t(p.face)].normal;
    if (std::abs(N.z) > 0.2) return L;
    const ON_3dPoint at = src.facePlane(p.face).ClosestPointTo(p.at);
    double low = 1e300;  // the face's lowest point: a door's bottom
    for (int v : src.faces()[size_t(p.face)].outer) low = std::min(low, src.point(v).z);
    ON_3dVector x = ON_CrossProduct(ON_3dVector::ZAxis, N);
    x.Unitize();
    ON_3dVector y = ON_CrossProduct(N, x);
    y.Unitize();
    const double w = o.get("Width");
    double h = o.get("Height");
    place::OpeningBox& me = L.box;
    me.frame = ON_Plane(door ? at + ((low - at.z) / std::max(y.z, 1e-9)) * y : at, x, y);
    me.frame.zaxis = N;
    me.frame.UpdateEquation();
    me.u0 = -w / 2, me.u1 = w / 2, me.h = h;
    L.tol = ctx.pixelSize ? 8 * ctx.pixelSize(at) : 0;
    L.others = place::openingsOn(ctx.doc, p.id);
    const double planeTol = std::max(10 * src.tolerance(), 1e-6);
    const bool givenAcross = o.get("Left") >= 0 || o.get("Right") >= 0, givenUp = door || o.get("Sill") >= 0;
    // AlignTo: taken from the nearest opening, exactly.
    const int what = o.index("AlignTo");
    bool fixedAcross = false, fixedUp = false;
    double dx = 0, dy = 0;
    if (what == 1 || what == 3) {
        if (const place::OpeningBox* r = place::nearestOpening(me, L.others, false, planeTol)) {
            if (door) {
                L.height = r->topZ() - low;
            } else {
                dy = (r->bottomZ() - me.bottomZ()) / std::max(y.z, 1e-9);
                L.height = r->h;
                fixedUp = true;
            }
            L.said.push_back(std::string(door ? "its head" : "its sill and head") + " level with #" + std::to_string(r->id) + "'s");
        } else {
            L.said.push_back("no other opening on this wall to take heights from");
        }
    }
    if (what == 2 || what == 3) {
        if (const place::OpeningBox* r = place::nearestOpening(me, L.others, true, planeTol)) {
            const double base = (r->frame.origin - me.frame.origin) * x;
            const double sign = r->frame.xaxis * x >= 0 ? 1.0 : -1.0;
            dx = base + sign * r->centre();
            fixedAcross = true;
            L.said.push_back("its centre line in line with #" + std::to_string(r->id) + "'s");
        } else {
            L.said.push_back("no other opening on this wall plane to centre on");
        }
    }
    if (L.height > 0) me.h = L.height;
    // Snapped where nothing above fixed it (and the wall's Left/Right/Sill do not place it).
    if (L.tol > 0) {
        place::Snapped sn = place::snapOpening(me, dx, dy, !door && !fixedUp && !givenUp, L.others, L.tol);
        if (fixedAcross || givenAcross) sn.dx = dx;
        else dx = sn.dx;
        if (!(fixedUp || givenUp)) dy = sn.dy;
        for (size_t k = 0; k < sn.said.size(); ++k) {
            const bool acrossLine = sn.said[k].find("in line") != std::string::npos;
            if (acrossLine && (fixedAcross || givenAcross)) continue;
            L.said.push_back(sn.said[k]);
            if (k < sn.guides.size()) L.guides.push_back(sn.guides[k]);
        }
    }
    // Lines for what AlignTo took, too.
    me.frame.origin = me.frame.origin + dx * x + (door ? 0.0 : dy) * y;
    me.frame.UpdateEquation();
    L.at = at + dx * x + (door ? 0.0 : dy) * y;
    return L;
}
// The distances beside an opening landed at `frame` (bottom middle) with the wall's Left / Right / Sill.
std::vector<std::pair<ON_3dPoint, std::string>> landedLabels(const CommandContext& ctx, const std::vector<place::OpeningBox>& others, const ON_Plane& frame,
                                                             double w, double h, double left, double right, double sill, bool door, double tol)
{
    place::OpeningBox me;
    me.frame = frame, me.u0 = -w / 2, me.u1 = w / 2, me.h = h;
    return place::gapLabels(ctx.doc, me, others, -w / 2 - left, w / 2 + right, me.bottomZ() - sill, !door, std::max(tol, ctx.doc.absoluteTolerance()));
}
// Card ALIGN: before the click, the outline a click here would make and the lines it would line up with.
void hoverWindowOrDoor(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, Preview& pv, bool door)
{
    const Lined L = lineUp(ctx, src, p, o, door);
    if (!L.box.h || !L.at.IsValid() || L.box.u1 <= L.box.u0) return;
    const place::OpeningBox& b = L.box;
    std::vector<ON_3dPoint> rect{b.at(b.u0, 0), b.at(b.u1, 0), b.at(b.u1, b.h), b.at(b.u0, b.h), b.at(b.u0, 0)};
    // A little in front of the face, so it is not hidden in it.
    for (auto& q : rect) q = q + 0.002 * std::max(b.h, 1.0) * b.frame.zaxis;
    pv.shapes.push_back(rect);
    for (const ON_Line& l : L.guides) pv.guides.push_back({l.from, l.to});
    for (const auto& lab : place::gapLabels(ctx.doc, b, L.others, -1e300, 1e300, -1e300, false, std::max(L.tol, ctx.doc.absoluteTolerance())))
        pv.labels.push_back(lab);
    pv.highlight = true;
}
void hoverWindow(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, Preview& pv)
{
    hoverWindowOrDoor(ctx, src, p, o, pv, false);
}
void hoverDoor(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, Preview& pv)
{
    hoverWindowOrDoor(ctx, src, p, o, pv, true);
}
Spec withHover(Spec s, decltype(Spec::hover) h)
{
    s.hover = std::move(h);
    return s;
}

Built buildWindowOrDoorAt(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out, bool door,
                          const Lined& lined)
{
    if (p.face < 0) return no("Pick a wall face.");
    SketchModel frame(out.tolerance(), out.angleTolerance());
    Placed at;
    component::SketchTarget g;
    g.out = &out, g.face = p.face, g.at = p.at, g.frameOut = &frame, g.placed = &at;
    g.left = o.get("Left"), g.right = o.get("Right"), g.sill = door ? 0.0 : o.get("Sill");
    if (const auto r = byType(ctx, o, g); !r.ok) return no(r.why);
    std::string where = "left " + len(ctx, at.left) + ", right " + len(ctx, at.right);
    if (!door) where += ", sill " + len(ctx, at.sill);
    Built b = ok(std::string(door ? "A door " : "A window ") + len(ctx, o.get("Width")) + " x " + len(ctx, o.get("Height")) + " through the wall (" +
                 len(ctx, at.thickness) + " thick)" + (o.yes("Frame") ? " with its frame" : "") + "; " + where +
                 " (Left, Right" + (door ? "" : ", Sill") + " place it exactly).");
    // Card ALIGN: what it lined up with, the lines drawn, the distances to its neighbours and its sill shown.
    if (!lined.said.empty()) {
        std::string w;
        for (const std::string& x : lined.said) w += (w.empty() ? "" : "; ") + x;
        b.message += " Lined up: " + w + ".";
    }
    b.guides = lined.guides;
    b.labels = landedLabels(ctx, lined.others, at.frame, o.get("Width"), o.get("Height"), at.left, at.right, at.sill, door, lined.tol);
    if (o.yes("Frame")) b.extras.push_back(std::move(frame));
    // Card 50C: attached to its wall as a placed component (core/arch/Placement.h), the geometry kept as made.
    const component::TypePtr t = o.type(ctx.doc);
    if (o.yes("Attach") && t) {
        const Object* host = ctx.doc.find(p.id);
        std::shared_ptr<const ON_Geometry> before = host ? place::formOf(*host) : nullptr;  // already a host: its uncut form
        auto srcCopy = std::make_shared<SketchModel>(src);
        const std::string typeId = t->id;
        const json::Value sizes = ownValues(o, *t, mmUnit(ctx.doc));
        const ON_Plane frame = at.frame;
        const double w = o.get("Width"), h = o.get("Height");
        b.after = [before, srcCopy, typeId, sizes, frame, w, h, door](CommandContext& c, ObjectId hostId, const std::vector<ObjectId>& extras) -> std::string {
            std::shared_ptr<const ON_Geometry> form = before;
            if (!form) {
                auto gs = srcCopy->toGeometry();
                if (!gs.empty() && gs[0]) form = std::shared_ptr<const ON_Geometry>(gs[0].release());
            }
            ObjectId comp = extras.empty() ? 0 : extras.front();
            const bool outline = comp == 0;
            if (outline) {  // Frame=No: the opening's outline stands for it
                ON_Polyline pl;
                for (const auto& [u, v] : {std::pair<double, double>{-w / 2, 0}, {w / 2, 0}, {w / 2, h}, {-w / 2, h}, {-w / 2, 0}})
                    pl.Append(frame.origin + u * frame.xaxis + v * frame.yaxis);
                comp = c.doc.add(ON_PolylineCurve(pl));
            }
            place::Placement hint;
            hint.cornerGap = 0;  // where the Sketch tool could cut it, it stays
            const place::Result r = place::adopt(c.doc, hostId, form.get(), comp, typeId, sizes, frame, w, h, hint);
            if (!r.ok) {
                if (outline) c.doc.remove(comp);
                return " " + tr("Not attached to the wall (%1): it is plain geometry.", r.why);
            }
            return " " + tr("Attached to the wall: it goes with it when the wall is pushed or moved (MoveComponent moves it, ArchSet Type= changes it, ArchRelease makes it plain).");
        };
    }
    return b;
}
Built buildWindowOrDoor(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& oIn, SketchModel& out, bool door)
{
    // Card ALIGN: lined up with the openings already there (a click within a few pixels; AlignTo exactly).
    const Lined lined = lineUp(ctx, src, p, oIn, door);
    Options o = oIn;
    if (lined.height > 0) {
        std::string err;
        o.apply("Height=" + num(lined.height), err);
    }
    Pick pa = p;
    if (lined.at.IsValid()) pa.at = lined.at;
    return buildWindowOrDoorAt(ctx, src, pa, o, out, door, lined);
}
Built buildWindowThrough(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    return buildWindowOrDoor(ctx, src, p, o, out, false);
}
Built buildDoorThrough(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    return buildWindowOrDoor(ctx, src, p, o, out, true);
}
Built buildPanels(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    const auto b = onFace(ctx, src, p, o, out);
    return b.ok ? ok(std::to_string(o.integer("Rows")) + " x " + std::to_string(o.integer("Columns")) + " panes.") : no(b.why);
}
Options screenOptions()
{
    Options o;
    o.fromType("sketch-screen", {"opening_width", "opening_height", "column_spacing", "row_spacing", "angle", "thickness", "location"}).typeOption();
    return o;
}
Built buildScreenPanel(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    const auto b = onFace(ctx, src, p, o, out);
    return b.count ? ok("A screen with " + std::to_string(b.count) + " openings.") : no(b.why);
}
Options louvreOptions()
{
    Options o;
    o.fromType("sketch-louvre", {"direction", "depth", "thickness", "spacing", "angle", "location"}).typeOption();
    return o;
}
Built buildLouvrePanel(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    const auto b = onFace(ctx, src, p, o, out);
    return b.count ? ok(std::to_string(b.count) + " louvres.") : no(b.why);
}
Options grilleOptions()
{
    Options o;
    o.fromType("sketch-grille", {"shape", "bar_width", "bar_depth", "spacing", "spacing_y", "spokes", "location"}).typeOption();
    return o;
}
Built buildGrillePanel(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    const bool circ = o.index("Shape") == 1;
    const auto b = onFace(ctx, src, p, o, out);
    return b.count ? ok(std::to_string(b.count) + (circ ? " rings and spokes." : " bars.")) : no(b.why);
}

// ---------------------------------------------------------------- roofs

Options rafterOptions(bool purlins)
{
    Options o;
    o.length("Width", 50).autoSized().length("Depth", 150).autoSized().length("Spacing", 600).autoSized();
    if (purlins)
        o.length("PurlinWidth", 50).autoSized().length("PurlinDepth", 30).autoSized().length("PurlinSpacing", 350).autoSized().yesNo("Purlins", true);
    o.yesNo("WholeRoof", true).yesNo("Ridges", true).length("RidgeWidth", 50).autoSized().length("RidgeDepth", 200).autoSized();
    // Card 75E: rafter tails out to the eaves, a wall plate, ties across opposite rafters.
    o.yesNo("Tails", false).yesNo("WallPlate", false).length("PlateWidth", 100).autoSized().length("PlateDepth", 75).autoSized();
    o.yesNo("Ties", false).number("TieHeight", 0.33);
    return o;
}
// "15 rafters, 4 purlins, 1 ridge board, 4 hip rafters, 2 valley rafters." (only what there is)
std::string roofFrameSummary(const s1001::RoofFrameCount& c, bool purlins)
{
    auto many = [](int n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); };
    std::string t = many(c.rafters, "rafter", "rafters");
    if (c.joists) t += ", " + many(c.joists, "joist", "joists");
    if (purlins) t += ", " + many(c.purlins, "purlin", "purlins");
    if (c.ridges) t += ", " + many(c.ridges, "ridge board", "ridge boards");
    if (c.curbs) t += ", " + many(c.curbs, "curb plate", "curb plates");
    if (c.hips) t += ", " + many(c.hips, "hip rafter", "hip rafters");
    if (c.valleys) t += ", " + many(c.valleys, "valley rafter", "valley rafters");
    if (c.verges) t += ", " + many(c.verges, "verge rafter", "verge rafters");
    if (c.plates) t += ", " + many(c.plates, "wall plate", "wall plates");
    if (c.ties) t += ", " + many(c.ties, "tie", "ties");
    if (c.faces > 1) t += " on " + std::to_string(c.faces) + " roof faces";
    return t + ".";
}
// Card 75E: the roof's overhang past the wall line, as SketchRoof wrote it on the roof (0: none known).
double roofOverhang(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    if (!o) return 0;
    for (const auto& [k, v] : o->userStrings)
        if (k == "SketchRoof.Overhang") return std::max(0.0, std::atof(v.c_str()));
    return 0;
}
Built buildRoofFrameWith(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, bool purlinsAsked, SketchModel& out)
{
    // Card SK-SIZE: the timber sizes are for a roof face 4 m across or more; on a smaller one they shrink with it.
    const double across = faceSpan(src, p.face).first;
    const double u = mmUnit(ctx.doc), k = across > 0 ? std::min(1.0, across / (4000 * u)) : 1.0;
    auto sz = [&](const char* n, double mm) { return o.sized(n, k < 1 ? niceSize(mm * u * k) : mm * u); };
    s1001::RoofFrameSizes s;
    s.rw = sz("Width", 50), s.rd = sz("Depth", 150), s.rs = sz("Spacing", 600);
    s.purlins = purlinsAsked && o.yes("Purlins");
    if (purlinsAsked) s.pw = sz("PurlinWidth", 50), s.pd = sz("PurlinDepth", 30), s.ps = sz("PurlinSpacing", 350);
    s.whole = o.yes("WholeRoof"), s.members = o.yes("Ridges");
    s.mw = sz("RidgeWidth", 50), s.md = sz("RidgeDepth", 200);
    s.overhang = roofOverhang(ctx, p.id);
    s.tails = o.yes("Tails"), s.plate = o.yes("WallPlate"), s.plw = sz("PlateWidth", 100), s.pld = sz("PlateDepth", 75);
    s.ties = o.yes("Ties"), s.tieShare = o.get("TieHeight");
    if (s.ties && (s.tieShare <= 0 || s.tieShare >= 1)) return no("TieHeight is a share of the rise, between 0 and 1.");
    std::string why;
    s1001::RoofFrameCount c;
    const int n = s1001::buildRoofFrameAll(out, src, p.face, s, &c, &why);
    return n ? ok(roofFrameSummary(c, s.purlins)) : no(why);
}
Built buildRafters(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    return buildRoofFrameWith(ctx, src, p, o, false, out);
}
Built buildRoofFrameParts(const CommandContext& ctx, const SketchModel& src, const Pick& p, const Options& o, SketchModel& out)
{
    return buildRoofFrameWith(ctx, src, p, o, true, out);
}

Spec faceSpec(const char* name, const char* what, bool inPlace)
{
    Spec s;
    s.name = name;
    s.pickText = what;
    s.faces = true;
    s.inPlace = inPlace;
    return s;
}
Spec edgeSpec(const char* name, const char* what)
{
    Spec s;
    s.name = name;
    s.pickText = what;
    s.faces = false;
    s.edges = true;
    s.inPlace = true;
    return s;
}
Spec wallSpec()
{
    Spec s = faceSpec("SketchWall", "a line (or a face: its outline)", false);
    s.edges = true;
    return s;
}
Spec sliceSpec()
{
    Spec s = faceSpec("SketchSliceFaces", "a face (or select Sketch objects first: all their faces)", true);
    s.selection = true;
    return s;
}

// ---------------------------------------------------------------- placed from two points: stairs, escalators

class PlaceBuildCommand : public Command {
public:
    using Build = std::function<Built(const CommandContext&, const ON_3dPoint& a, const ON_3dPoint& b, const Options&, SketchModel& out)>;
    PlaceBuildCommand(const char* name, const char* first, const char* second, Options o, Build b)
        : m_name(name), m_first(first), m_second(second), m_opt(std::move(o)), m_build(std::move(b))
    {
    }
    const char* name() const override { return m_name; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_opt.begin(m_name, ctx.doc);
        std::string err;
        if (!args.empty() && !m_opt.apply(args, err)) return cancelled(err);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (std::string askErr; m_opt.takeAsk(in, askErr)) return cont(prompt(), askErr);  // a clicked number option (the user, 2026-11-16)
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text && m_opt.isOption(in.text)) {
            std::string err;
            if (!m_opt.apply(in.text, err)) return cont(prompt(), err);
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_pts.size() < 2) return cancelled();
            SketchModel out(ctx.doc.absoluteTolerance());
            const Built b = m_build(ctx, m_pts[0], m_pts[1], m_opt, out);
            if (!b.ok) return cont(prompt(), b.message);
            for (ObjectId id : storeSketch(ctx.doc, 0, out)) setSketchGroup(ctx.doc, id, true);
            m_opt.remember(ctx.doc);
            return done(b.message);
        }
        if (m_pts.size() == 1) ctx.lastPoint = m_pts[0];
        const auto p = pointFrom(ctx, in);
        if (!p) return cont(prompt(), m_pts.empty() ? std::string("Pick ") + m_first + "." : std::string("Pick ") + m_second + ".");
        if (m_pts.size() == 2) m_pts.pop_back();
        if (m_pts.size() == 1 && p->DistanceTo(m_pts[0]) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "Pick another point.");
        m_pts.push_back(*p);
        if (m_pts.size() == 2) {
            SketchModel out(ctx.doc.absoluteTolerance());
            const Built b = m_build(ctx, m_pts[0], m_pts[1], m_opt, out);
            // Batch 32A: the summary is said once, when Enter makes it; here it is the preview's.
            return cont(prompt(), b.ok ? "Preview: " + b.message + " Enter makes it." : b.message);
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_pts.empty()) return pv;
        const ON_3dPoint b = m_pts.size() >= 2 ? m_pts[1] : cursor;
        if (!b.IsValid() || b.DistanceTo(m_pts[0]) <= ctx.doc.absoluteTolerance()) return pv;
        SketchModel out(ctx.doc.absoluteTolerance());
        const Built r = m_build(ctx, m_pts[0], b, m_opt, out);
        if (r.ok) addWires(pv, out);
        pv.markers = {m_pts[0]};
        pv.highlight = true;
        pv.readout = r.message;
        return pv;
    }

private:
    const char* m_name;
    const char* m_first;
    const char* m_second;
    Options m_opt;
    Build m_build;
    std::vector<ON_3dPoint> m_pts;
    Prompt prompt() const
    {
        Prompt p;
        if (m_opt.asking()) {
            p.text = m_opt.askText();
            return p;
        }
        p.text = m_pts.empty() ? std::string(m_first) : m_pts.size() == 1 ? std::string(m_second) : "Enter to make it, or Name=Value to change it";
        p.options = m_opt.states();
        return p;
    }
};

Options stairOptions()
{
    Options o;
    o.fromType("stair-straight", {"style", "width", "riser", "tread", "risers", "slab", "stringer_width", "stringer_depth", "rail_offset", "rail_height", "rails"});
    o.typeOption();
    return o;
}
// The stairs (card 50A: stair-straight, stair-dogleg, stair-spiral), placed by two points.
component::Built stairByType(const CommandContext& ctx, const Options& o, const ON_3dPoint& a, const ON_3dPoint& b, SketchModel& out)
{
    component::SketchTarget g;
    g.out = &out, g.a = a, g.b = b;
    return byType(ctx, o, g);
}
// Batch 32A: rails are part of the object and stand above the treads, so its height is more than the rise.
std::string railsText(const CommandContext& ctx, bool rails, double height)
{
    return rails ? " Rails " + lengthText(ctx.doc, height) + " high are part of it (its height is the rise plus them; Rails=No leaves them out)." : "";
}
std::string stairText(const CommandContext& ctx, int n, double R, double T)
{
    return std::to_string(n) + " risers, rise " + lengthText(ctx.doc, n * R) + ", going " + lengthText(ctx.doc, n * T) + ", pitch " +
           num(std::round(std::atan2(R, T) * 1800 / ON_PI) / 10) + "°.";
}
Built buildStairFlight(const CommandContext& ctx, const ON_3dPoint& a, const ON_3dPoint& b, const Options& o, SketchModel& out)
{
    const int risers = o.integer("Risers");
    if (o.get("Riser") <= 0 || o.get("Tread") <= 0 || o.get("Width") <= 0 || risers < 1) return no("Riser, tread, width and risers must be more than 0.");
    if (const auto r = stairByType(ctx, o, a, b, out); !r.ok) return no(r.why);
    return ok(stairText(ctx, risers, o.get("Riser"), o.get("Tread")) + railsText(ctx, o.yes("Rails"), o.get("RailHeight")));
}
Options stairUOptions()
{
    Options o;
    o.fromType("stair-dogleg", {"style", "stringer_type", "width", "riser", "tread", "gap", "risers1", "risers2", "hand", "slab", "stringer_width",
                                "stringer_depth", "rail_offset", "rail_height", "rails"});
    o.typeOption();
    return o;
}
Built buildStairUTurn(const CommandContext& ctx, const ON_3dPoint& a, const ON_3dPoint& b, const Options& o, SketchModel& out)
{
    const int r1 = o.integer("Risers1"), r2 = o.integer("Risers2");
    if (o.get("Riser") <= 0 || o.get("Tread") <= 0 || o.get("Width") <= 0 || r1 < 1 || r2 < 1) return no("Riser, tread, width and risers must be more than 0.");
    if (const auto r = stairByType(ctx, o, a, b, out); !r.ok) return no(r.why);
    return ok(stairText(ctx, r1 + r2, o.get("Riser"), o.get("Tread")) + railsText(ctx, o.yes("Rails"), o.get("RailHeight")));
}
Options spiralOptions()
{
    Options o;
    o.fromType("stair-spiral", {"width", "riser", "angle", "risers", "thickness", "pole", "rail_offset", "rail_height", "rails", "turn"}).typeOption();
    return o;
}
Built buildSpiralStair(const CommandContext& ctx, const ON_3dPoint& a, const ON_3dPoint& b, const Options& o, SketchModel& out)
{
    const int risers = o.integer("Risers");
    const double riser = o.get("Riser"), angle = o.get("Angle");
    if (o.get("Width") <= 0 || riser <= 0 || risers < 1 || angle <= 0) return no("Width, riser, angle and risers must be more than 0.");
    if (const auto r = stairByType(ctx, o, a, b, out); !r.ok) return no(r.why);
    return ok(std::to_string(risers) + " risers, rise " + lengthText(ctx.doc, risers * riser) + ", turning " + num(risers * angle) + "°." + railsText(ctx, o.yes("Rails"), o.get("RailHeight")));
}
Options escalatorOptions()
{
    Options o;
    o.length("Width", 1000).length("Side", 100).length("Height", 4500);
    return o;
}
Built buildEscalatorParts(const CommandContext& ctx, const ON_3dPoint& a, const ON_3dPoint& b, const Options& o, SketchModel& out)
{
    EscalatorParams p;
    p.unit = mmUnit(ctx.doc);
    p.width = o.get("Width"), p.side = o.get("Side");
    p.height = std::abs(b.z - a.z) > ctx.doc.absoluteTolerance() ? b.z - a.z : o.get("Height");
    if (p.height <= 0 || p.width <= 0) return no("The escalator goes up from its lower end; width and height must be more than 0.");
    buildEscalator(out, a, b - a, p);
    return ok("Rise " + lengthText(ctx.doc, p.height) + " at 30°.");
}

}  // namespace
}  // namespace dn

using dn::s1001cmd::PickBuildCommand;
DN_COMMAND("SketchDivide", PickBuildCommand(dn::edgeSpec("SketchDivide", "an edge (near the end to measure from)"), dn::divideOptions(), dn::buildDivide))
DN_COMMAND("SketchExtrudeTaper", PickBuildCommand(dn::faceSpec("SketchExtrudeTaper", "a face", true), dn::taperOptions(), dn::buildTaper))
DN_COMMAND("SketchFillet", PickBuildCommand(dn::edgeSpec("SketchFillet", "an edge near a corner of a flat shape (two edges meeting)"), dn::filletOptions(), dn::buildFillet))
DN_COMMAND("SketchChamfer", PickBuildCommand(dn::edgeSpec("SketchChamfer", "an edge near a corner of a flat shape (two edges meeting)"), dn::chamferOptions(), dn::buildChamfer))
DN_COMMAND("SketchExtend", PickBuildCommand(dn::edgeSpec("SketchExtend", "a line near the end to extend"), dn::extendOptions(), dn::buildExtend))
DN_COMMAND("SketchSliceFaces", PickBuildCommand(dn::sliceSpec(), dn::sliceOptions(), dn::buildSlice))
DN_COMMAND("SketchSlopeEdges", PickBuildCommand(dn::edgeSpec("SketchSlopeEdges", "an edge near its low end"), dn::slopeOptions(), dn::buildSlope))
DN_COMMAND("SketchWall", PickBuildCommand(dn::wallSpec(), dn::wallOptions(), dn::buildWall))
DN_COMMAND("SketchWindow", PickBuildCommand(dn::withHover(dn::faceSpec("SketchWindow", "a wall face where the window goes", true), dn::hoverWindow),
                                            dn::windowOptions(false), dn::buildWindowThrough))
DN_COMMAND("SketchDoor", PickBuildCommand(dn::withHover(dn::faceSpec("SketchDoor", "a wall face where the door goes", true), dn::hoverDoor),
                                          dn::windowOptions(true), dn::buildDoorThrough))
DN_COMMAND("SketchOpening", PickBuildCommand(dn::faceSpec("SketchOpening", "a wall face at the opening's bottom middle", true), dn::openingOptions(), dn::buildOpening))
DN_COMMAND("SketchGroove", PickBuildCommand(dn::faceSpec("SketchGroove", "a face at the first groove's bottom", true), dn::grooveOptions(), dn::buildGroove))
DN_COMMAND("SketchWindowFrame", PickBuildCommand(dn::faceSpec("SketchWindowFrame", "the opening's face", false), dn::frameOptions("sketch-window-frame"), dn::buildWindow))
DN_COMMAND("SketchDoorFrame", PickBuildCommand(dn::faceSpec("SketchDoorFrame", "the opening's face", false), dn::frameOptions("sketch-door-frame"), dn::buildDoor))
DN_COMMAND("SketchPanelDivide", PickBuildCommand(dn::faceSpec("SketchPanelDivide", "a rectangular face", false), dn::frameOptions("sketch-panel-divide", true), dn::buildPanels))
DN_COMMAND("SketchScreen", PickBuildCommand(dn::faceSpec("SketchScreen", "a face", false), dn::screenOptions(), dn::buildScreenPanel))
DN_COMMAND("SketchLouvres", PickBuildCommand(dn::faceSpec("SketchLouvres", "a rectangular face", false), dn::louvreOptions(), dn::buildLouvrePanel))
DN_COMMAND("SketchGrille", PickBuildCommand(dn::faceSpec("SketchGrille", "a face", false), dn::grilleOptions(), dn::buildGrillePanel))
DN_COMMAND("SketchRafters", PickBuildCommand(dn::faceSpec("SketchRafters", "a roof face", false), dn::rafterOptions(false), dn::buildRafters))
DN_COMMAND("SketchRoofFrame", PickBuildCommand(dn::faceSpec("SketchRoofFrame", "a roof face", false), dn::rafterOptions(true), dn::buildRoofFrameParts))
DN_COMMAND("SketchStair", dn::PlaceBuildCommand("SketchStair", "Start of the first riser (its left end)", "Direction going up", dn::stairOptions(), dn::buildStairFlight))
DN_COMMAND("SketchStairU", dn::PlaceBuildCommand("SketchStairU", "Start of the first riser (its left end)", "Direction going up", dn::stairUOptions(), dn::buildStairUTurn))
DN_COMMAND("SketchSpiralStair", dn::PlaceBuildCommand("SketchSpiralStair", "Centre of the stair", "Direction of the first step", dn::spiralOptions(), dn::buildSpiralStair))
DN_COMMAND("SketchEscalator", dn::PlaceBuildCommand("SketchEscalator", "Lower end (middle of the steps)", "Upper end (or the direction, with Height)", dn::escalatorOptions(), dn::buildEscalatorParts))
