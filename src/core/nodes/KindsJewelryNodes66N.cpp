// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-1 (docs/commands/batch66_jewelry_language.md, "66N" items 1-7): jewelry and placing nodes that work at any
// scale (core/JewelNodes.h). A Scale input gives only the defaults (a number left at 0 takes the scale's, in the
// model's unit); the method never changes, so the ring's claw at Jewelry is the glass fixing at Architecture.
//
// Jewelry (首饰), sub-group Stone Settings (镶口和爪):
//   hold.prongs    Placed, Points, Scale, Type, Count, Diameter, Height, Angle -> Prongs
//   hold.bezel     Placed, Outline, Scale, Type, Wall, Lip, Height -> Bezels
//   hold.gallery   Placed, Cell Curves, Scale, Type, Count, Bar Size, Depth, Pattern, Opening Size -> Gallery
//   hold.basket    Placed, Scale, Type, Count, Rails, Diameter, Depth, Bulge -> Basket
// Jewelry, Seats and Grooves (石位和槽):
//   cut.groove     Curve, Second Curve, Surface, Scale, Type, Width, Depth, Claw Pitch, Cut From -> Cutters, Cut Solid
//   cut.hole       Placed, Points, Surface, Scale, Type, Size, SizeTo, Depth, Cut From -> Cutters, Cut Solid
// Jewelry, Line Parts (线条件):
//   rope           Curve, On Surface, Scale, Type, Size, SizeTo, Strands, Lay Length -> Rope
//   beads.along    Curve, On Surface, Scale, Type, Size, SizeTo, Gap, Count, Wire -> Beads, Wire, Centres, Sizes
//   chain          Curve, On Surface, Scale, Link, Wire, Length, Width, Chain Length, Closed -> Chain Links, Count, Link Pitch
// Placing (排布与纹样):
//   outline.points Outline, Rule, Count, Angle, Angles, Inset -> Points, Tangents, Normals, Plane     (Place Pieces)
//   wrap.onto      Design, Path or Surface, Onto, Diameter, Modules, Layers Across, Layer Gap, End Scale, Half Turns -> Flowed, Modules
#include <cmath>
#include <cstdio>

#include "core/Boolean.h"
#include "core/Jewelry.h"
#include "core/JewelNodes.h"
#include "core/ScaleTools.h"
#include "core/ScaleToolsDoc.h"
#include "core/Scales.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {
namespace {

namespace st = dn::scaletools;
namespace sc = dn::scales;
namespace jn = dn::jewelnodes;

constexpr const char* kJewelry = "Jewelry";
constexpr const char* kPlacing = "Placing";
// The sub-groups (shown under small headings in the node library; card 66N-1 item 1).
constexpr const char* kSettings = "Stone Settings";
constexpr const char* kSeats = "Seats and Grooves";
constexpr const char* kLines = "Line Parts";
constexpr const char* kPlace = "Place Pieces";
constexpr const char* kFlow = "Flow and Wrap";

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Stone Settings"), QT_TRANSLATE_NOOP("DNURBS", "Seats and Grooves"), QT_TRANSLATE_NOOP("DNURBS", "Line Parts"),
    QT_TRANSLATE_NOOP("DNURBS", "Place Pieces"),   QT_TRANSLATE_NOOP("DNURBS", "Flow and Wrap"),         QT_TRANSLATE_NOOP("DNURBS", "Whole Pieces"),
    QT_TRANSLATE_NOOP("DNURBS", "Rings and Sizes"), QT_TRANSLATE_NOOP("DNURBS", "Gem Tools"),        QT_TRANSLATE_NOOP("DNURBS", "Weights and Reports"),
    QT_TRANSLATE_NOOP("DNURBS", "Hold and Cut"),   QT_TRANSLATE_NOOP("DNURBS", "Ornament and Surface"), QT_TRANSLATE_NOOP("DNURBS", "Size and Balance"),
    QT_TRANSLATE_NOOP("DNURBS", "Prongs on Pieces"), QT_TRANSLATE_NOOP("DNURBS", "Bezel Setting"),   QT_TRANSLATE_NOOP("DNURBS", "Gallery"),
    QT_TRANSLATE_NOOP("DNURBS", "Basket Setting"), QT_TRANSLATE_NOOP("DNURBS", "Groove"),            QT_TRANSLATE_NOOP("DNURBS", "Holes"),
    QT_TRANSLATE_NOOP("DNURBS", "Rope"),           QT_TRANSLATE_NOOP("DNURBS", "Beads Along"),       QT_TRANSLATE_NOOP("DNURBS", "Chain"),
    QT_TRANSLATE_NOOP("DNURBS", "Outline Points"), QT_TRANSLATE_NOOP("DNURBS", "Flow Onto"),         QT_TRANSLATE_NOOP("DNURBS", "Placed"),
    QT_TRANSLATE_NOOP("DNURBS", "Points"),         QT_TRANSLATE_NOOP("DNURBS", "Type"),              QT_TRANSLATE_NOOP("DNURBS", "Diameter"),
    QT_TRANSLATE_NOOP("DNURBS", "Prongs"),         QT_TRANSLATE_NOOP("DNURBS", "Outline"),           QT_TRANSLATE_NOOP("DNURBS", "Wall"),
    QT_TRANSLATE_NOOP("DNURBS", "Bezels"),         QT_TRANSLATE_NOOP("DNURBS", "Cell Curves"),             QT_TRANSLATE_NOOP("DNURBS", "Bar Size"),
    QT_TRANSLATE_NOOP("DNURBS", "Opening Size"),           QT_TRANSLATE_NOOP("DNURBS", "Rails"),             QT_TRANSLATE_NOOP("DNURBS", "Bulge"),
    QT_TRANSLATE_NOOP("DNURBS", "Basket"),         QT_TRANSLATE_NOOP("DNURBS", "Second Curve"),            QT_TRANSLATE_NOOP("DNURBS", "Width"),
    QT_TRANSLATE_NOOP("DNURBS", "Claw Pitch"),          QT_TRANSLATE_NOOP("DNURBS", "Strands"),           QT_TRANSLATE_NOOP("DNURBS", "Lay Length"),
    QT_TRANSLATE_NOOP("DNURBS", "Beads"),          QT_TRANSLATE_NOOP("DNURBS", "Wire"),              QT_TRANSLATE_NOOP("DNURBS", "Centres"),
    QT_TRANSLATE_NOOP("DNURBS", "Link"),           QT_TRANSLATE_NOOP("DNURBS", "Chain Length"),             QT_TRANSLATE_NOOP("DNURBS", "Closed"),
    QT_TRANSLATE_NOOP("DNURBS", "Chain Links"),          QT_TRANSLATE_NOOP("DNURBS", "Rule"),              QT_TRANSLATE_NOOP("DNURBS", "Inset"),
    QT_TRANSLATE_NOOP("DNURBS", "Tangents"),       QT_TRANSLATE_NOOP("DNURBS", "Normals"),           QT_TRANSLATE_NOOP("DNURBS", "Design"),
    QT_TRANSLATE_NOOP("DNURBS", "Onto"),           QT_TRANSLATE_NOOP("DNURBS", "Modules"),            QT_TRANSLATE_NOOP("DNURBS", "Layers Across"),
    QT_TRANSLATE_NOOP("DNURBS", "Layer Gap"),       QT_TRANSLATE_NOOP("DNURBS", "End Scale"),             QT_TRANSLATE_NOOP("DNURBS", "Half Turns"),
    QT_TRANSLATE_NOOP("DNURBS", "Flowed"),         QT_TRANSLATE_NOOP("DNURBS", "Link Pitch"),            QT_TRANSLATE_NOOP("DNURBS", "Angle"),
    QT_TRANSLATE_NOOP("DNURBS", "Angles"),  QT_TRANSLATE_NOOP("DNURBS", "On Surface"), QT_TRANSLATE_NOOP("DNURBS", "Path or Surface"), QT_TRANSLATE_NOOP("DNURBS", "Cut From"), QT_TRANSLATE_NOOP("DNURBS", "Cut Solid"),
};

ON::LengthUnitSystem unitsOf(const RunArgs& a) { return a.ctx.model ? a.ctx.model->units() : ON::LengthUnitSystem::Millimeters; }

std::vector<std::pair<std::string, std::string>> scaleChoices()
{
    std::vector<std::pair<std::string, std::string>> out{{"Auto", "Auto"}};
    for (const auto& s : sc::all()) out.push_back({s.id, s.nameZh + "  " + s.id});
    return out;
}
std::vector<std::pair<std::string, std::string>> listOf(const std::vector<std::string>& words)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (const std::string& w : words) out.push_back({w, w});
    return out;
}
Port scalePort()
{
    Port p = in("Scale", Type::Text, text("Auto"));
    p.choices = [] { return scaleChoices(); };
    return p;
}
Port choicePort(const char* name, const std::vector<std::string>& (*names)(), const char* def)
{
    Port p = in(name, Type::Text, text(def));
    p.choices = [names] { return listOf(names()); };
    return p;
}

std::vector<const ON_Geometry*> geometries(const Data& d)
{
    std::vector<const ON_Geometry*> out;
    for (const Value& v : d)
        if (const ON_Geometry* g = geometryOf(v)) out.push_back(g);
    return out;
}
std::vector<ON_3dPoint> points(const Data& d)
{
    std::vector<ON_3dPoint> out;
    for (const Value& v : d) {
        const ON_3dPoint p = pointOf(Data{v});
        if (p.IsValid()) out.push_back(p);
    }
    return out;
}
std::vector<double> numbers(const Data& d)
{
    std::vector<double> out;
    for (const Value& v : d) out.push_back(number(Data{v}));
    return out;
}

ON_BoundingBox boxOf(const std::vector<const ON_Geometry*>& gs, const std::vector<ON_3dPoint>& pts = {})
{
    ON_BoundingBox box;
    for (const ON_Geometry* g : gs) {
        ON_BoundingBox b;
        if (g && g->GetTightBoundingBox(b)) box.Union(b);
    }
    for (const auto& p : pts) box.Set(p, box.IsValid());
    return box;
}

const sc::Scale& scaleFor(const RunArgs& a, size_t input, const std::vector<const ON_Geometry*>& gs, const std::vector<ON_3dPoint>& pts = {})
{
    const ON_BoundingBox box = boxOf(gs, pts);
    return st::resolveScale(words(a.in[input]), box.IsValid() ? box.Diagonal().Length() : 0, unitsOf(a));
}

std::vector<st::PieceShape> shapesOf(const std::vector<const ON_Geometry*>& gs)
{
    std::vector<st::PieceShape> out;
    for (const ON_Geometry* g : gs) {
        if (!g) continue;
        if (const auto gem = gemOf(*g)) {
            out.push_back(st::shapeOfGem(*gem));
            continue;
        }
        if (auto s = st::shapeOf(st::pointsOf(*g, 1e-3 * (1 + g->BoundingBox().Diagonal().Length())), nullptr, ON_xy_plane)) out.push_back(*s);
    }
    return out;
}

template <class T>
void putAll(RunArgs& a, size_t output, std::vector<std::unique_ptr<T>>& parts)
{
    for (auto& b : parts)
        if (b) a.out[output].push_back(geometry(std::unique_ptr<ON_Geometry>(b.release())));
}

// Card 66N-1: the cutters taken from a solid one by one (only those that reach it; one that fails is left out and said).
void cutFrom(RunArgs& a, size_t input, size_t output, const std::vector<std::unique_ptr<ON_Brep>>& cutters)
{
    std::shared_ptr<const ON_Brep> keep;
    const ON_Brep* from = brepOf(a.in[input], keep);
    if (!from) return;
    std::unique_ptr<ON_Brep> now(from->Duplicate());
    if (!now->IsSolid()) {
        a.warnings.push_back(tr("Cut From: not a closed solid; nothing was cut."));
        return;
    }
    const double tol = tolerance(a.ctx);
    int failed = 0;
    ON_BoundingBox box = now->BoundingBox();
    for (const auto& c : cutters) {
        if (!c) continue;
        ON_BoundingBox cb = c->BoundingBox();
        if (!cb.Intersection(box)) continue;
        BooleanResult r = booleanSolids(*now, *c, BooleanOp::Difference, tol);
        if (r.breps.size() == 1) now = std::move(r.breps[0]), box = now->BoundingBox();
        else if (!r.breps.empty() || !r.error.empty()) ++failed;
    }
    if (failed) a.warnings.push_back(tr("%1 cutters could not be taken from the solid.", std::to_string(failed)));
    a.out[output].push_back(geometry(std::unique_ptr<ON_Geometry>(now.release())));
}

// The "up" of a line part: the base surface's normal near the curve's middle, else none (the curve's own plane).
std::optional<ON_3dVector> upFrom(const ON_Geometry* base, const ON_Curve& c)
{
    if (!base) return std::nullopt;
    ON_3dPoint at;
    ON_3dVector n;
    if (surfaceFrameAt(*base, c.PointAt(c.Domain().Mid()), at, n)) return n;
    return std::nullopt;
}

// ---------------------------------------------------------------- hold.prongs

NodeKind prongsKind()
{
    NodeKind k = kind("hold.prongs", "Prongs on Pieces", kJewelry);
    k.group = kSettings;
    k.inputs = {maybe(whole("Placed", Type::Geometry)), maybe(whole("Points", Type::Point)), scalePort(), choicePort("Type", jn::prongTypeNames, "Round"),
                in("Count", Type::Integer, integer(4)), in("Diameter", Type::Number, num(0)), in("Height", Type::Number, num(0)),
                in("Angle", Type::Number, num(0))};
    k.outputs = {out("Prongs", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto gs = geometries(a.in[0]);
        const auto pts = points(a.in[1]);
        if (gs.empty() && pts.empty()) return error = tr("Placed or Points: nothing to hold."), false;
        const sc::Scale& s = scaleFor(a, 2, gs, pts);
        const double kk = sc::toModel(s, unitsOf(a));
        jn::ProngSet ps;
        ps.type = jn::prongTypeNamed(words(a.in[3])).value_or(jn::ProngType::Round);
        ps.count = int(std::max<long long>(1, integerOf(a.in[4])));
        ps.diameter = number(a.in[5]) > 0 ? number(a.in[5]) : s.holder * kk;
        ps.height = std::max(0.0, number(a.in[6]));
        ps.angle = number(a.in[7]);
        auto parts = jn::prongs(shapesOf(gs), pts, ps);
        if (parts.empty()) return error = tr("No prong could be made."), false;
        putAll(a, 0, parts);
        if (ps.diameter < s.minHolder * kk * 0.999)
            a.warnings.push_back(tr("Diameter %1 is under the %2 scale's least holder.", sc::lengthText(ps.diameter, unitsOf(a)), s.id));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Prongs on any piece (gems keep batch 18's prongs): Type Round, Claw, V (corners and pear tips), Flat (a tab), Double (split), Bead (a bead on a post) or Button (a point fixing: an arm from behind and a clamp disc). Round each piece (Count, turned by Angle; four go to a rectangle's corners) or at Points (from Outline Points: a prong where each point is). Diameter 0 takes the scale's: 0.7 mm at Jewelry, a 60 mm fixing at Architecture"));
    return k;
}

// ---------------------------------------------------------------- hold.bezel

NodeKind bezelKind()
{
    NodeKind k = kind("hold.bezel", "Bezel Setting", kJewelry);
    k.group = kSettings;
    k.inputs = {maybe(whole("Placed", Type::Geometry)), maybe(in("Outline", Type::Geometry)), scalePort(), choicePort("Type", jn::bezelKindNames, "Single"),
                in("Wall", Type::Number, num(0)), in("Lip", Type::Number, num(-1)), in("Height", Type::Number, num(0))};
    k.outputs = {out("Bezels", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto gs = geometries(a.in[0]);
        const ON_Curve* outline = ON_Curve::Cast(geometryOf(a.in[1]));
        std::vector<const ON_Geometry*> all = gs;
        if (outline) all.push_back(outline);
        if (all.empty()) return error = tr("Placed or Outline: nothing to set."), false;
        const sc::Scale& s = scaleFor(a, 2, all);
        const double kk = sc::toModel(s, unitsOf(a));
        jn::BezelSet bs;
        bs.kind = jn::bezelKindNamed(words(a.in[3])).value_or(jn::BezelKind::Single);
        bs.wall = number(a.in[4]) > 0 ? number(a.in[4]) : s.wall * kk;
        bs.lip = number(a.in[5]) >= 0 ? number(a.in[5]) : s.lip * kk;
        bs.height = std::max(0.0, number(a.in[6]));
        std::vector<std::unique_ptr<ON_Brep>> parts;
        if (bs.kind == jn::BezelKind::Sweep || (gs.empty() && outline)) {
            if (!outline) return error = tr("Sweep: give the Outline (a closed curve)."), false;
            std::string why;
            if (auto b = jn::bezelAlong(*outline, bs, false, &why)) parts.push_back(std::move(b));
            else return error = why, false;
        }
        if (!gs.empty() && bs.kind != jn::BezelKind::Sweep)
            for (auto& b : jn::bezels(shapesOf(gs), bs)) parts.push_back(std::move(b));
        if (parts.empty()) return error = tr("No bezel could be made."), false;
        putAll(a, 0, parts);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Bezels round pieces: Type Single (batch 18's bezel on gems, a wall with a lip on anything else), Double (a second, lower wall outside, joined by a floor), Outer (an outer ring with a ledge under the piece) or Sweep (a wall with a lip along any closed Outline: a free-form stone's bezel, a window's surround). Wall and Lip below 0 or at 0 take the scale's"));
    return k;
}

// ---------------------------------------------------------------- hold.gallery

NodeKind galleryKind()
{
    NodeKind k = kind("hold.gallery", "Gallery", kJewelry);
    k.group = kSettings;
    k.inputs = {whole("Placed", Type::Geometry), maybe(whole("Cell Curves", Type::Geometry)), scalePort(), choicePort("Type", jn::galleryKindNames, "Arches"),
                in("Count", Type::Integer, integer(8)), in("Bar Size", Type::Number, num(0)), in("Depth", Type::Number, num(0)),
                in("Pattern", Type::Text, text("Voronoi")), in("Opening Size", Type::Number, num(0))};
    k.inputs[7].choices = [] { return listOf({"Voronoi", "Hex"}); };
    k.outputs = {out("Gallery", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto gs = geometries(a.in[0]);
        const auto shapes = shapesOf(gs);
        if (shapes.empty()) return error = tr("Placed: nothing to set."), false;
        const sc::Scale& s = scaleFor(a, 2, gs);
        const double kk = sc::toModel(s, unitsOf(a));
        jn::GallerySet g;
        g.kind = jn::galleryKindNamed(words(a.in[3])).value_or(jn::GalleryKind::Arches);
        g.count = int(std::max<long long>(3, integerOf(a.in[4])));
        // The bars: the scale's holder, but never thinner than 4 % of the piece (a 6 m canopy's ring beam is not 48 mm).
        double big = 0;
        for (const auto& sh : shapes) big = std::max(big, sh.across());
        g.bar = number(a.in[5]) > 0 ? number(a.in[5]) : std::max(0.8 * s.holder * kk, 0.04 * big);
        g.depth = std::max(0.0, number(a.in[6]));
        g.pattern = words(a.in[7]);
        g.cell = number(a.in[8]) > 0 ? number(a.in[8]) : s.made.cell * kk;
        g.frame = std::min(s.made.frame * kk, 0.3 * g.cell);
        g.thickness = s.made.panel * kk;
        for (const ON_Geometry* c : geometries(a.in[1]))
            if (const auto* cc = ON_Curve::Cast(c)) g.cells.push_back(cc);
        std::string why;
        auto parts = jn::gallery(shapes, g, tolerance(a.ctx), &why);
        if (parts.empty()) return error = why.empty() ? tr("No gallery could be made.") : why, false;
        putAll(a, 0, parts);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A gallery under pieces: two rails (the foot smaller) with Posts, Crosses or Arches between them (Count round), or a Net: a plate under the piece with openings, a Voronoi or Hex Pattern of Opening Size across, or the given Cell Curves (closed curves, such as a batch 47 tracery's). Bar Size and Opening Size at 0 take the scale's: a jewel's under-gallery, a canopy's ring beam and struts"));
    return k;
}

// ---------------------------------------------------------------- hold.basket

NodeKind basketKind()
{
    NodeKind k = kind("hold.basket", "Basket Setting", kJewelry);
    k.group = kSettings;
    k.inputs = {whole("Placed", Type::Geometry), scalePort(), choicePort("Type", jn::basketKindNames, "Basket"), in("Count", Type::Integer, integer(4)),
                in("Rails", Type::Integer, integer(2)), in("Diameter", Type::Number, num(0)), in("Depth", Type::Number, num(0)),
                in("Bulge", Type::Number, num(0.3))};
    k.outputs = {out("Basket", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto gs = geometries(a.in[0]);
        const auto shapes = shapesOf(gs);
        if (shapes.empty()) return error = tr("Placed: nothing to set."), false;
        const sc::Scale& s = scaleFor(a, 1, gs);
        const double kk = sc::toModel(s, unitsOf(a));
        jn::BasketSet b;
        b.kind = jn::basketKindNamed(words(a.in[2])).value_or(jn::BasketKind::Basket);
        b.count = int(std::max<long long>(3, integerOf(a.in[3])));
        b.rails = int(std::clamp<long long>(integerOf(a.in[4]), 0, 6));
        b.diameter = number(a.in[5]) > 0 ? number(a.in[5]) : s.holder * kk;
        b.depth = std::max(0.0, number(a.in[6]));
        b.bulge = std::clamp(number(a.in[7]), 0.0, 1.5);
        auto parts = jn::basket(shapes, b, tolerance(a.ctx));
        if (parts.empty()) return error = tr("No basket could be made."), false;
        putAll(a, 0, parts);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A basket under each piece: Count prongs from a small foot up past its widest part, with Rails round them; Type Lantern bows the prongs out (Bulge, a share of the piece's half size). Diameter 0 takes the scale's: a 0.7 mm basket at Jewelry, a pavilion's ribs at Architecture"));
    return k;
}

// ---------------------------------------------------------------- cut.groove

NodeKind grooveKind()
{
    NodeKind k = kind("cut.groove", "Groove", kJewelry);
    k.group = kSeats;
    k.inputs = {in("Curve", Type::Geometry), maybe(in("Second Curve", Type::Geometry)), maybe(in("Surface", Type::Geometry)), scalePort(),
                choicePort("Type", jn::grooveKindNames, "Channel"), in("Width", Type::Number, num(0)), in("Depth", Type::Number, num(0)),
                in("Claw Pitch", Type::Number, num(0)), maybe(in("Cut From", Type::Geometry))};
    k.outputs = {out("Cutters", Type::Geometry), out("Cut Solid", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c1 = ON_Curve::Cast(geometryOf(a.in[0]));
        const ON_Curve* c2 = ON_Curve::Cast(geometryOf(a.in[1]));
        if (!c1) return error = tr("Curve: no curve."), false;
        std::vector<const ON_Geometry*> gs{c1};
        if (c2) gs.push_back(c2);
        const sc::Scale& s = scaleFor(a, 3, gs);
        const double kk = sc::toModel(s, unitsOf(a));
        jn::GrooveSet g;
        g.kind = jn::grooveKindNamed(words(a.in[4])).value_or(jn::GrooveKind::Channel);
        g.width = number(a.in[5]) > 0 ? number(a.in[5]) : s.size * kk;
        g.depth = std::max(0.0, number(a.in[6]));
        g.pitch = std::max(0.0, number(a.in[7]));
        g.above = s.above * kk;
        g.surface = geometryOf(a.in[2]);
        g.tol = tolerance(a.ctx);
        if (!g.surface) {
            ON_Plane pl;
            if (c1->IsPlanar(&pl, g.tol) && !c2) g.up = pl.zaxis.z < 0 ? -pl.zaxis : pl.zaxis;
        }
        std::string why;
        auto parts = jn::groove(*c1, c2, g, &why);
        if (parts.empty()) return error = why, false;
        cutFrom(a, 8, 1, parts);
        putAll(a, 0, parts);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A groove's cutter between two curves (or along one, Width across), up from Surface when given: Type Channel (straight walls, a channel setting's seat), Claw (scallops bitten into the walls every Claw Pitch, leaving claws between), BrightCut (a bevelled bright edge each side) or Flow (a round-bottomed groove). Depth 0: 0.8 of the width. Cut From: a solid the cutters are taken from (Cut Solid) - the metal, or a facade's panel (a reveal)"));
    return k;
}

// ---------------------------------------------------------------- cut.hole

NodeKind holeKind()
{
    NodeKind k = kind("cut.hole", "Holes", kJewelry);
    k.group = kSeats;
    k.inputs = {maybe(whole("Placed", Type::Geometry)), maybe(whole("Points", Type::Point)), maybe(in("Surface", Type::Geometry)), scalePort(),
                choicePort("Type", jn::holeKindNames, "Seat"), in("Size", Type::Number, num(0)), in("SizeTo", Type::Number, num(0)),
                in("Depth", Type::Number, num(0)), maybe(in("Cut From", Type::Geometry))};
    k.outputs = {out("Cutters", Type::Geometry), out("Cut Solid", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto gs = geometries(a.in[0]);
        const auto pts = points(a.in[1]);
        if (gs.empty() && pts.empty()) return error = tr("Placed or Points: nowhere to make holes."), false;
        const sc::Scale& s = scaleFor(a, 3, gs, pts);
        const double kk = sc::toModel(s, unitsOf(a));
        jn::HoleSet h;
        h.kind = jn::holeKindNamed(words(a.in[4])).value_or(jn::HoleKind::Seat);
        h.size = std::max(0.0, number(a.in[5]));
        if (!(h.size > 0) && !pts.empty()) h.size = s.size * s.holeRatio * kk;
        h.sizeTo = std::max(0.0, number(a.in[6]));
        h.depth = number(a.in[7]) > 0 ? number(a.in[7]) : std::max(s.through, s.minThickness) * kk;
        h.above = s.above * kk;
        h.cut.clearance = s.clearance * kk, h.cut.above = s.above * kk, h.cut.through = s.through * kk, h.cut.holeRatio = s.holeRatio;
        const ON_Geometry* surface = geometryOf(a.in[2]);
        std::vector<ON_3dVector> normals;
        for (const auto& p : pts) {
            ON_3dPoint at;
            ON_3dVector n = ON_3dVector::UnsetVector;
            if (surface && surfaceFrameAt(*surface, p, at, n)) normals.push_back(n);
            else normals.push_back(ON_3dVector::UnsetVector);
        }
        std::string why;
        auto parts = jn::holes(shapesOf(gs), pts, normals, h, ON_3dVector::ZAxis, &why);
        if (parts.empty()) return error = why, false;
        cutFrom(a, 8, 1, parts);
        putAll(a, 0, parts);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Hole cutters: Type Seat (a gem's stepped seat, batch 18's GemCutter; any other piece its outline with the scale's clearance), Straight or Taper (a countersink) through each piece's middle or at Points (along Surface's normal there, else up), graded from Size to SizeTo over the list. Size 0 takes the scale's. Cut From: a solid the cutters are taken from (Cut Solid)"));
    return k;
}

// ---------------------------------------------------------------- rope

NodeKind ropeKind()
{
    NodeKind k = kind("rope", "Rope", kJewelry);
    k.group = kLines;
    k.inputs = {in("Curve", Type::Geometry), maybe(in("On Surface", Type::Geometry)), scalePort(), choicePort("Type", jn::ropeKindNames, "Plain"),
                in("Size", Type::Number, num(0)), in("SizeTo", Type::Number, num(0)), in("Strands", Type::Integer, integer(3)), in("Lay Length", Type::Number, num(0))};
    k.outputs = {out("Rope", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c = ON_Curve::Cast(geometryOf(a.in[0]));
        if (!c) return error = tr("Curve: no curve."), false;
        const sc::Scale& s = scaleFor(a, 2, {c});
        const double kk = sc::toModel(s, unitsOf(a));
        jn::RopeSet r;
        r.kind = jn::ropeKindNamed(words(a.in[3])).value_or(jn::RopeKind::Plain);
        r.size = number(a.in[4]) > 0 ? number(a.in[4]) : 2 * s.bead * kk;
        r.sizeTo = std::max(0.0, number(a.in[5]));
        r.strands = int(std::clamp<long long>(integerOf(a.in[6]), 2, 6));
        r.lay = std::max(0.0, number(a.in[7]));
        r.tol = tolerance(a.ctx);
        const auto up = upFrom(geometryOf(a.in[1]), *c);
        auto res = jn::rope(*c, r, up ? &*up : nullptr);
        if (res.parts.empty()) return error = res.why, false;
        putAll(a, 0, res.parts);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Twisted rope along a curve: Type Plain (Strands round wires twisted), Square or Trapezoid (one bar of that section twisted: twisted wire), Graded (thinner to SizeTo at the ends) or Double (two ropes side by side, twisted opposite ways). Lay Length: one turn's length (0: 3.4 sizes). Size 0 takes the scale's: a 1 mm rope at Jewelry, a 120 mm cable moulding at Architecture"));
    return k;
}

// ---------------------------------------------------------------- beads.along

NodeKind beadsKind()
{
    NodeKind k = kind("beads.along", "Beads Along", kJewelry);
    k.group = kLines;
    k.inputs = {in("Curve", Type::Geometry), maybe(in("On Surface", Type::Geometry)), scalePort(), choicePort("Type", jn::beadKindNames, "Round"),
                in("Size", Type::Number, num(0)), in("SizeTo", Type::Number, num(0)), in("Gap", Type::Number, num(-1)), in("Count", Type::Integer, integer(0)),
                in("Wire", Type::Number, num(0))};
    k.outputs = {out("Beads", Type::Geometry), out("Wire", Type::Geometry), out("Centres", Type::Point), out("Sizes", Type::Number)};
    for (auto& o : k.outputs) o.list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c = ON_Curve::Cast(geometryOf(a.in[0]));
        if (!c) return error = tr("Curve: no curve."), false;
        const sc::Scale& s = scaleFor(a, 2, {c});
        const double kk = sc::toModel(s, unitsOf(a));
        jn::BeadSet b;
        b.kind = jn::beadKindNamed(words(a.in[3])).value_or(jn::BeadKind::Round);
        b.size = number(a.in[4]) > 0 ? number(a.in[4]) : 3 * s.bead * kk;
        b.sizeTo = std::max(0.0, number(a.in[5]));
        b.gap = number(a.in[6]) >= 0 ? number(a.in[6]) : s.gap * kk;
        b.count = int(std::max<long long>(0, integerOf(a.in[7])));
        b.wire = std::max(0.0, number(a.in[8]));
        b.tol = tolerance(a.ctx);
        const auto up = upFrom(geometryOf(a.in[1]), *c);
        auto res = jn::beadsAlong(*c, b, up ? &*up : nullptr);
        if (res.beads.empty()) return error = res.why, false;
        putAll(a, 0, res.beads);
        if (res.wire) a.out[1].push_back(geometry(std::unique_ptr<ON_Geometry>(res.wire.release())));
        for (const auto& p : res.centres) a.out[2].push_back(Value::point(p));
        for (double d : res.sizes) a.out[3].push_back(Value::number(d));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Beads along a curve, Gap apart (Count: how many, 0 as many as fit): Type Round, Graded (Size at the middle to SizeTo at the ends), Faceted (cut beads) or GradedFaceted; a Wire through them when above 0. Size 0 takes the scale's: 1.5 mm beads at Jewelry, 180 mm balls along a parapet at Architecture"));
    return k;
}

// ---------------------------------------------------------------- chain

NodeKind chainKind()
{
    NodeKind k = kind("chain", "Chain", kJewelry);
    k.group = kLines;
    k.inputs = {in("Curve", Type::Geometry), maybe(in("On Surface", Type::Geometry)), scalePort(), choicePort("Link", jn::linkKindNames, "Cable"),
                in("Wire", Type::Number, num(0)), in("Length", Type::Number, num(0)), in("Width", Type::Number, num(0)), in("Chain Length", Type::Number, num(0)),
                in("Closed", Type::Text, text("Auto"))};
    k.inputs[8].choices = [] { return listOf({"Auto", "Yes", "No"}); };
    k.outputs = {out("Chain Links", Type::Geometry), out("Count", Type::Integer), out("Link Pitch", Type::Number),
                 out("Clashes", Type::Point), out("Least Bend", Type::Number)};  // card 66F: the last two
    k.outputs[0].list = true;
    k.outputs[3].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c = ON_Curve::Cast(geometryOf(a.in[0]));
        if (!c) return error = tr("Curve: no curve."), false;
        const sc::Scale& s = scaleFor(a, 2, {c});
        const double kk = sc::toModel(s, unitsOf(a));
        jn::ChainSet ch;
        ch.kind = jn::linkKindNamed(words(a.in[3])).value_or(jn::LinkKind::Cable);
        ch.wire = number(a.in[4]) > 0 ? number(a.in[4]) : 1.6 * s.bead * kk;
        ch.length = std::max(0.0, number(a.in[5]));
        ch.width = std::max(0.0, number(a.in[6]));
        ch.total = std::max(0.0, number(a.in[7]));
        const std::string cl = words(a.in[8]);
        ch.closed = cl == "Yes" || cl == "yes" ? 1 : cl == "No" || cl == "no" ? 0 : -1;
        ch.tol = tolerance(a.ctx);
        const auto up = upFrom(geometryOf(a.in[1]), *c);
        auto res = jn::chain(*c, ch, up ? &*up : nullptr);
        if (res.links.empty()) return error = res.why, false;
        const long long n = (long long)res.links.size();
        putAll(a, 0, res.links);
        a.out[1].push_back(Value::integer(n));
        a.out[2].push_back(Value::number(res.pitch));
        // Card 66F: where links run into each other on a tight bend, and the tightest bend these links take.
        for (const auto& c : res.clashes) a.out[3].push_back(Value::point(c.at));
        a.out[4].push_back(Value::number(jn::chainMinBend(ch)));
        if (!res.clashes.empty())
            a.warnings.push_back(tr("%1 pairs of links run into each other on a tight bend (the worst by %2).", std::to_string(res.clashes.size()),
                                    std::to_string(std::max_element(res.clashes.begin(), res.clashes.end(), [](const auto& x, const auto& y) { return x.overlap < y.overlap; })->overlap)));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A chain along a curve: Link Cable (round links, each across the last), Oval, Box (square links bent up, each a quarter turn round), Curb (twisted to lie flat), Figaro (three short, one long) or Rope (round rings, each through the next two), Wire thick, Length and Width inside (0: by the link). Chain Length: the chain's whole length (0: the curve's); Closed Auto follows the curve, a closed chain's links evened out to meet. Clashes: where links run into each other on a tight bend; Least Bend: the tightest radius they lie round. Wire 0 takes the scale's: 0.8 mm at Jewelry, a 96 mm bollard chain at Architecture"));
    return k;
}

// ---------------------------------------------------------------- outline.points

NodeKind outlinePointsKind()
{
    NodeKind k = kind("outline.points", "Outline Points", kPlacing);
    k.group = kPlace;
    k.inputs = {in("Outline", Type::Geometry), choicePort("Rule", jn::pointRuleNames, "Six"), in("Count", Type::Integer, integer(6)),
                in("Angle", Type::Number, num(0)), maybe(whole("Angles", Type::Number)), in("Inset", Type::Number, num(0))};
    k.outputs = {out("Points", Type::Point), out("Tangents", Type::Vector), out("Normals", Type::Vector), out("Plane", Type::Plane)};
    for (size_t i = 0; i < 3; ++i) k.outputs[i].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c = ON_Curve::Cast(geometryOf(a.in[0]));
        if (!c) return error = tr("Outline: no curve."), false;
        jn::OutlinePointSettings s;
        s.rule = jn::pointRuleNamed(words(a.in[1])).value_or(jn::PointRule::Six);
        s.count = int(std::max<long long>(1, integerOf(a.in[2])));
        s.angle = number(a.in[3]);
        s.at = numbers(a.in[4]);
        s.inset = number(a.in[5]);
        ON_Plane plane;
        std::string why;
        const auto pts = jn::outlinePoints(*c, s, &plane, &why);
        if (pts.empty()) return error = why.empty() ? tr("No points.") : why, false;
        for (const auto& p : pts) {
            a.out[0].push_back(Value::point(p.p));
            a.out[1].push_back(Value::vector(p.tangent));
            a.out[2].push_back(Value::vector(p.outward));
        }
        a.out[3].push_back(Value::plane(plane));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Points on any closed outline by a rule: Six (every 60 degrees from the middle), Cross (top, right, bottom, left), Symmetric (Count points mirrored about the up axis), Diagonal (towards the box's corners: a rectangle's corners), Count (evenly by length) or Free (Angles: in degrees from the top, clockwise). Angle turns the set; Inset moves them in (out below 0). Prongs on a stone, columns on a plan, bolts round a panel, a sculpture's supports"));
    return k;
}

// ---------------------------------------------------------------- wrap.onto

NodeKind flowOntoKind()
{
    NodeKind k = kind("wrap.onto", "Flow Onto", kPlacing);
    k.group = kFlow;
    k.inputs = {whole("Design", Type::Geometry), maybe(in("Path or Surface", Type::Geometry)), choicePort("Onto", jn::flowTargetNames, "Ring"),
                in("Diameter", Type::Number, num(0)), in("Modules", Type::Integer, integer(1)), in("Layers Across", Type::Integer, integer(1)),
                in("Layer Gap", Type::Number, num(0)), in("End Scale", Type::Number, num(1)), in("Half Turns", Type::Number, num(1))};
    k.outputs = {out("Flowed", Type::Geometry), out("Modules", Type::Integer)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto design = geometries(a.in[0]);
        if (design.empty()) return error = tr("Design: nothing to flow."), false;
        jn::FlowSet f;
        f.target = jn::flowTargetNamed(words(a.in[2])).value_or(jn::FlowTarget::Ring);
        f.diameter = std::max(0.0, number(a.in[3]));
        f.repeat = int(std::clamp<long long>(integerOf(a.in[4]), 0, 2000));
        f.layers = int(std::clamp<long long>(integerOf(a.in[5]), 1, 50));
        f.layerGap = number(a.in[6]);
        f.grade = number(a.in[7]);
        f.halfTurns = number(a.in[8]);
        f.tol = tolerance(a.ctx);
        auto res = jn::flowOnto(design, geometryOf(a.in[1]), f);
        if (res.geometry.empty()) return error = res.why, false;
        putAll(a, 0, res.geometry);
        a.out[1].push_back(Value::integer(res.copies));
        if (!res.why.empty()) a.warnings.push_back(res.why);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Flows a straight design (along x in the xy plane, across y, out along z) onto a ring, a bangle (an oval) or a Moebius band (Half Turns) made here - inside Diameter, 0: the design's length round once - or onto Path or Surface: any curve's band (out on its convex side) or a surface (along its first parameter). Modules: copies along (0: as many as fit); Layers Across, Layer Gap apart; End Scale: across and out at the ends as a share of the middle. A Greek key on a bangle, the same key along a curved facade"));
    return k;
}

[[maybe_unused]] const bool kAdded = addKindSource([] {
    return std::vector<NodeKind>{prongsKind(), bezelKind(),   galleryKind(),       basketKind(),  grooveKind(), holeKind(),
                                 ropeKind(),   beadsKind(),   chainKind(),         outlinePointsKind(), flowOntoKind()};
});

}  // namespace
}  // namespace dn::nodes::kindlib
