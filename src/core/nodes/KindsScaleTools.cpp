// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66S-1 (docs/commands/batch66_jewelry_language.md, 66S): the scale-free tools as nodes, category "Placing" (排布与
// 纹样). The same code as the commands (core/ScaleTools.h); Scale is an input (Auto: from the input's size and the
// model's units), it gives only the defaults: a number input left at 0 (or below, for gaps) takes the scale's value.
//
//   place.along   Curves, Piece, Surface, Scale, Size, SizeTo, Gap, Count, Where, Avoid -> Placed, Frames, Sizes
//   pack          Surface, Piece, Scale, MinSize, MaxSize, Gap, Field, Mirror -> Placed, Frames, Sizes
//   hold          Placed, Scale, Style, Count, Diameter -> Holders
//   cut.for       Placed, Scale, Clearance -> Cutters
//   scale.keep    Objects, Keep, Factor, Base, Axes, Scale -> Scaled, Moved (the kept parts)
//   balance       Objects, Scale, Mode, Hang -> Centre, Weight, Stands, Margin, Tilt, Report
//   scale.to      Objects, Target, Value, Scale -> Objects, Factor
#include <cmath>
#include <cstdio>

#include "core/Fields.h"
#include "core/Jewelry.h"
#include "core/JewelNodes.h"
#include "core/Measure.h"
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
constexpr const char* kCat = "Placing";

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Placing"),    QT_TRANSLATE_NOOP("DNURBS", "Place Along"), QT_TRANSLATE_NOOP("DNURBS", "Pack"),
    QT_TRANSLATE_NOOP("DNURBS", "Hold"),       QT_TRANSLATE_NOOP("DNURBS", "Cut For"),     QT_TRANSLATE_NOOP("DNURBS", "Scale Keep"),
    QT_TRANSLATE_NOOP("DNURBS", "Balance"),    QT_TRANSLATE_NOOP("DNURBS", "Scale To"),    QT_TRANSLATE_NOOP("DNURBS", "Curves"),
    QT_TRANSLATE_NOOP("DNURBS", "Piece"),      QT_TRANSLATE_NOOP("DNURBS", "Surface"),     QT_TRANSLATE_NOOP("DNURBS", "Scale"),
    QT_TRANSLATE_NOOP("DNURBS", "Size"),       QT_TRANSLATE_NOOP("DNURBS", "SizeTo"),      QT_TRANSLATE_NOOP("DNURBS", "Gap"),
    QT_TRANSLATE_NOOP("DNURBS", "Count"),      QT_TRANSLATE_NOOP("DNURBS", "Where"),          QT_TRANSLATE_NOOP("DNURBS", "Avoid"),
    QT_TRANSLATE_NOOP("DNURBS", "Placed"),     QT_TRANSLATE_NOOP("DNURBS", "Frames"),      QT_TRANSLATE_NOOP("DNURBS", "Sizes"),
    QT_TRANSLATE_NOOP("DNURBS", "MinSize"),    QT_TRANSLATE_NOOP("DNURBS", "MaxSize"),     QT_TRANSLATE_NOOP("DNURBS", "Field"),
    QT_TRANSLATE_NOOP("DNURBS", "Mirror"),     QT_TRANSLATE_NOOP("DNURBS", "Style"),       QT_TRANSLATE_NOOP("DNURBS", "Diameter"),
    QT_TRANSLATE_NOOP("DNURBS", "Holders"),    QT_TRANSLATE_NOOP("DNURBS", "Clearance"),   QT_TRANSLATE_NOOP("DNURBS", "Cutters"),
    QT_TRANSLATE_NOOP("DNURBS", "Objects"),    QT_TRANSLATE_NOOP("DNURBS", "Keep"),        QT_TRANSLATE_NOOP("DNURBS", "Factor"),
    QT_TRANSLATE_NOOP("DNURBS", "Base"),       QT_TRANSLATE_NOOP("DNURBS", "Axes"),        QT_TRANSLATE_NOOP("DNURBS", "Moved"),     QT_TRANSLATE_NOOP("DNURBS", "Scaled"),
    QT_TRANSLATE_NOOP("DNURBS", "Mode"),       QT_TRANSLATE_NOOP("DNURBS", "Hang"),        QT_TRANSLATE_NOOP("DNURBS", "Centre"),
    QT_TRANSLATE_NOOP("DNURBS", "Weight"),     QT_TRANSLATE_NOOP("DNURBS", "Stands"),      QT_TRANSLATE_NOOP("DNURBS", "Margin"),
    QT_TRANSLATE_NOOP("DNURBS", "Tilt"),       QT_TRANSLATE_NOOP("DNURBS", "Report"),      QT_TRANSLATE_NOOP("DNURBS", "Target"),
    QT_TRANSLATE_NOOP("DNURBS", "Value"),      QT_TRANSLATE_NOOP("DNURBS", "Second Curve"), QT_TRANSLATE_NOOP("DNURBS", "Anchors"),
    QT_TRANSLATE_NOOP("DNURBS", "Positions"),  QT_TRANSLATE_NOOP("DNURBS", "Rows"),        QT_TRANSLATE_NOOP("DNURBS", "Carats"),
};

ON::LengthUnitSystem unitsOf(const RunArgs& a) { return a.ctx.model ? a.ctx.model->units() : ON::LengthUnitSystem::Millimeters; }

std::vector<std::pair<std::string, std::string>> scaleChoices()
{
    std::vector<std::pair<std::string, std::string>> out{{"Auto", "Auto"}};
    for (const auto& s : sc::all()) out.push_back({s.id, s.nameZh + "  " + s.id});
    return out;
}
std::vector<std::pair<std::string, std::string>> listChoices(std::initializer_list<const char*> words)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (const char* w : words) out.push_back({w, w});
    return out;
}

Port scalePort()
{
    Port p = in("Scale", Type::Text, text("Auto"));
    p.choices = [] { return scaleChoices(); };
    return p;
}

ON_BoundingBox boxOf(const std::vector<const ON_Geometry*>& gs)
{
    ON_BoundingBox box;
    for (const ON_Geometry* g : gs) {
        ON_BoundingBox b;
        if (g && g->GetTightBoundingBox(b)) box.Union(b);
    }
    return box;
}

const sc::Scale& scaleFor(const RunArgs& a, size_t input, const std::vector<const ON_Geometry*>& gs)
{
    const ON_BoundingBox box = boxOf(gs);
    return st::resolveScale(words(a.in[input]), box.IsValid() ? box.Diagonal().Length() : 0, unitsOf(a));
}

double mmToModel(const RunArgs& a) { return ON::UnitScale(ON::LengthUnitSystem::Millimeters, unitsOf(a)); }

// A piece to place from a geometry (a gem stays a gem), or the scale's own.
st::PieceSource sourceOf(const ON_Geometry* g, const sc::Scale& s, double mm)
{
    if (g) {
        if (const auto gem = gemOf(*g)) {
            st::PieceSource src;
            src.kind = st::PieceSource::Kind::Gem;
            src.gem = gem->spec, src.mmScale = gem->scale;
            src.shape = st::shapeOfGem(*gem);
            return src;
        }
        if (auto shape = st::shapeOf(st::pointsOf(*g, 1e-3 * (1 + g->BoundingBox().Diagonal().Length())), nullptr, ON_xy_plane)) {
            st::PieceSource src;
            src.kind = st::PieceSource::Kind::Object;
            src.shape = *shape;
            src.parts.emplace_back(g->Duplicate());
            return src;
        }
    }
    return st::defaultSource(s, mm);
}

std::optional<st::PieceShape> shapeOfGeometry(const ON_Geometry& g)
{
    if (const auto gem = gemOf(g)) return st::shapeOfGem(*gem);
    return st::shapeOf(st::pointsOf(g, 1e-3 * (1 + g.BoundingBox().Diagonal().Length())), nullptr, ON_xy_plane);
}

void putPieces(RunArgs& a, const st::PieceSource& src, const std::vector<st::Placement>& places)
{
    for (const auto& p : places) {
        for (auto& g : st::makePiece(src, p)) a.out[0].push_back(geometry(std::move(g)));
        a.out[1].push_back(Value::plane(st::placedFrame(src, p)));
        a.out[2].push_back(Value::number(p.size));
    }
}

std::vector<const ON_Geometry*> geometries(const Data& d)
{
    std::vector<const ON_Geometry*> out;
    for (const Value& v : d)
        if (const ON_Geometry* g = geometryOf(v)) out.push_back(g);
    return out;
}

// ---------------------------------------------------------------- place.along

NodeKind placeAlongKind()
{
    NodeKind k = kind("place.along", "Place Along", kCat);
    // Card 66N-1: Curves may be empty (Anchors); Mode, Second Curve, Anchors, Positions, Rows and Carats added at the end.
    k.inputs = {maybe(whole("Curves", Type::Geometry)), maybe(in("Piece", Type::Geometry)), maybe(in("Surface", Type::Geometry)), scalePort(),
                in("Size", Type::Number, num(0)), in("SizeTo", Type::Number, num(0)), in("Gap", Type::Number, num(-1)),
                in("Count", Type::Integer, integer(0)), in("Where", Type::Text, text("Along")), maybe(whole("Avoid", Type::Geometry)),
                in("Mode", Type::Text, text("Auto")), maybe(in("Second Curve", Type::Geometry)), maybe(whole("Anchors", Type::Point)),
                maybe(whole("Positions", Type::Number)), in("Rows", Type::Integer, integer(0)), in("Carats", Type::Number, num(0))};
    k.inputs[8].choices = [] { return listChoices({"Along", "Crossings", "Both"}); };
    k.inputs[10].choices = [] {
        std::vector<std::pair<std::string, std::string>> out;
        for (const auto& w : dn::jewelnodes::placeModeNames()) out.push_back({w, w});
        return out;
    };
    k.group = "Place Pieces";
    k.outputs = {out("Placed", Type::Geometry), out("Frames", Type::Plane), out("Sizes", Type::Number)};
    for (auto& o : k.outputs) o.list = true;
    k.run = [](RunArgs& a, std::string& error) {
        std::vector<const ON_Curve*> curves;
        std::vector<const ON_Geometry*> gs;
        for (const Value& v : a.in[0])
            if (const ON_Geometry* g = geometryOf(v))
                if (const auto* c = ON_Curve::Cast(g)) curves.push_back(c), gs.push_back(g);
        namespace jn = dn::jewelnodes;
        const jn::PlaceMode mode = jn::placeModeNamed(words(a.in[10])).value_or(jn::PlaceMode::Auto);
        std::vector<ON_3dPoint> anchors;
        for (const Value& v : a.in[12])
            if (const ON_3dPoint p = pointOf(Data{v}); p.IsValid()) anchors.push_back(p);
        if (curves.empty() && !(mode == jn::PlaceMode::Anchors && !anchors.empty())) return error = tr("Curves: no curve."), false;
        std::unique_ptr<ON_PointCloud> anchorCloud;
        if (gs.empty()) {
            anchorCloud = std::make_unique<ON_PointCloud>();
            for (const auto& p : anchors) anchorCloud->AppendPoint(p);
            gs.push_back(anchorCloud.get());
        }
        const sc::Scale& s = scaleFor(a, 3, gs);
        const double kk = sc::toModel(s, unitsOf(a));
        const st::PieceSource src = sourceOf(geometryOf(a.in[1]), s, mmToModel(a));
        st::AlongSettings set;
        const double own = src.kind == st::PieceSource::Kind::Object ? src.shape.across() : s.size * kk;
        set.size = number(a.in[4]) > 0 ? number(a.in[4]) : own;
        set.sizeTo = std::max(0.0, number(a.in[5]));
        set.gap = number(a.in[6]) >= 0 ? number(a.in[6]) : s.gap * kk;
        set.count = int(std::max<long long>(0, integerOf(a.in[7])));
        set.at = st::alongAtNamed(words(a.in[8])).value_or(st::AlongAt::Along);
        set.tol = tolerance(a.ctx);
        if (mode == jn::PlaceMode::Carats) {
            // Sized by weight: a gem by carats (its cut's proportions), any other piece by weight in the scale's unit.
            const double want = number(a.in[15]);
            if (!(want > 0)) return error = tr("Carats: the weight each piece should have."), false;
            if (src.kind == st::PieceSource::Kind::Gem) {
                const double w = jn::gemWidthForCarats(src.gem, want);
                if (!(w > 0)) return error = tr("No stone of that cut weighs that much."), false;
                set.size = w * mmToModel(a);
            } else {
                st::Placement p0;
                p0.size = set.size;
                double vol = 0;
                for (const auto& g : st::makePiece(src, p0))
                    if (const auto* b = ON_Brep::Cast(g.get()); b && b->IsSolid()) vol += std::abs(brepVolume(*b).value);
                const double cm = ON::UnitScale(unitsOf(a), ON::LengthUnitSystem::Centimeters);
                const double grams = vol * cm * cm * cm * s.density;
                const double target = want * (s.weightUnit == "kg" ? 1000 : s.weightUnit == "t" ? 1e6 : 1);
                if (!(grams > 0)) return error = tr("That piece has no volume to weigh."), false;
                set.size *= std::cbrt(target / grams);
            }
            set.sizeTo = 0;
        }
        int left = 0;
        std::vector<st::Placement> places;
        if (mode == jn::PlaceMode::Auto || mode == jn::PlaceMode::Fixed || mode == jn::PlaceMode::Crossings || mode == jn::PlaceMode::Carats) {
            if (mode == jn::PlaceMode::Fixed || mode == jn::PlaceMode::Carats) set.at = st::AlongAt::Along, set.sizeTo = 0;
            if (mode == jn::PlaceMode::Crossings) set.at = st::AlongAt::Crossings;
            places = st::placeAlong(curves, geometryOf(a.in[2]), set, ON_3dVector::ZAxis, geometries(a.in[9]), &left);
        } else {
            jn::PlaceRequest r;
            r.mode = mode, r.curves = curves, r.second = ON_Curve::Cast(geometryOf(a.in[11])), r.surface = geometryOf(a.in[2]);
            r.anchors = anchors;
            for (const Value& v : a.in[13]) r.at.push_back(number(Data{v}));
            r.size = set.size, r.sizeTo = set.sizeTo, r.gap = set.gap, r.count = set.count, r.rows = int(std::max<long long>(0, integerOf(a.in[14])));
            r.tol = set.tol;
            std::string why;
            places = jn::placeByMode(r, &why);
            if (places.empty()) return error = why.empty() ? tr("Nothing fits.") : why, false;
            // Left out near the objects to avoid, as placeAlong does.
            const auto avoid = geometries(a.in[9]);
            if (!avoid.empty()) {
                std::vector<std::vector<ON_3dPoint>> near;
                for (const ON_Geometry* g : avoid) near.push_back(st::pointsOf(*g, set.tol, 3000));
                std::vector<st::Placement> kept;
                for (const auto& p : places) {
                    double d = ON_DBL_MAX;
                    for (const auto& ps : near)
                        for (const auto& q : ps) d = std::min(d, q.DistanceTo(p.at));
                    if (d < 0.5 * p.size + set.gap) ++left;
                    else kept.push_back(p);
                }
                places = std::move(kept);
            }
        }
        putPieces(a, src, places);
        if (left) a.warnings.push_back(tr("%1 pieces left out near the objects to avoid.", std::to_string(left)));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Places pieces along curves or a curve network (Place Along): Piece is any geometry (a gem stays a gem; empty: the scale's own - a gem, a disc or a dome), sized to Size across (0: its own or the scale's), with a gradient to SizeTo, Gap apart (below 0: the scale's), Count on each curve (0: as many as fit); Where: Along, Crossings (on the points where curves cross: a gridshell's nodes) or Both; standing on Surface when given; pieces too near the Avoid objects are left out. Scale (Auto, Jewelry, Product, Sculpture, Architecture) gives only the defaults. Mode (card 66N-1): Auto (as Where says), Fixed, Gradient (Size at the middle to SizeTo at the ends), Specified (at Positions: shares along, 0 to 1), Between (filling the room between Curves and Second Curve), Crossings, Anchors (at the Anchors points), Rectangle or Staggered (rows filling a closed curve; Rows: at most), Range (only between the two Positions shares) or Carats (each piece sized to weigh Carats; other pieces: that weight in the scale's unit)"));
    return k;
}

// ---------------------------------------------------------------- pack

NodeKind packKind()
{
    NodeKind k = kind("pack", "Pack", kCat);
    k.group = "Place Pieces";  // card 66N-1: the library's sub-group
    k.inputs = {in("Surface", Type::Geometry), maybe(in("Piece", Type::Geometry)), scalePort(), in("MinSize", Type::Number, num(0)),
                in("MaxSize", Type::Number, num(0)), in("Gap", Type::Number, num(-1)), maybe(in("Field", Type::Geometry)),
                in("Mirror", Type::Text, text("None"))};
    k.inputs[7].choices = [] { return listChoices({"None", "X", "Y"}); };
    k.outputs = {out("Placed", Type::Geometry), out("Frames", Type::Plane), out("Sizes", Type::Number)};
    for (auto& o : k.outputs) o.list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* target = geometryOf(a.in[0]);
        if (!target) return error = tr("Surface: nothing to pack on."), false;
        const sc::Scale& s = scaleFor(a, 2, {target});
        const double kk = sc::toModel(s, unitsOf(a));
        const st::PieceSource src = sourceOf(geometryOf(a.in[1]), s, mmToModel(a));
        st::PackSettings set;
        const double own = src.kind == st::PieceSource::Kind::Object ? src.shape.across() : s.size * kk;
        set.maxSize = number(a.in[4]) > 0 ? number(a.in[4]) : own;
        set.minSize = number(a.in[3]) > 0 ? number(a.in[3]) : own * s.sizeMin / s.size;
        if (set.minSize > set.maxSize) std::swap(set.minSize, set.maxSize);
        set.gap = number(a.in[5]) >= 0 ? number(a.in[5]) : s.gap * kk;
        set.margin = s.margin * kk, set.step = s.step * kk, set.tol = tolerance(a.ctx);
        std::shared_ptr<const FieldDef> field;
        if (const ON_Geometry* f = geometryOf(a.in[6])) field = fieldOf(*f);
        set.field = field.get();
        const std::string m = words(a.in[7]);
        if (m == "X" || m == "x" || m == "Y" || m == "y") {
            set.symmetry = 1;
            set.mirror = ON_Plane(target->BoundingBox().Center(), m == "X" || m == "x" ? ON_3dVector::XAxis : ON_3dVector::YAxis);
        }
        std::string why;
        const auto places = st::pack(*target, -1, nullptr, set, ON_3dVector::XAxis, &why);
        if (places.empty()) return error = why.empty() ? tr("Nothing fits.") : why, false;
        putPieces(a, src, places);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Packs pieces over a surface, polysurface, SubD or mesh (Pack): pavé on a ring, vent holes on a shell, scales on a sculpture, discs on a facade. Piece is any geometry (empty: the scale's own), MinSize to MaxSize across (0: the scale's), Gap apart (below 0: the scale's); a Field makes them smallest where it is 1; Mirror X or Y packs one half and mirrors it. Faces without a field or mirror are packed as Pave packs (hexagonal, relaxed, the room filled); otherwise from a front over the surface. Frames: each piece's frame (z out of the surface); Placed wires into Hold and Cut For"));
    return k;
}

// ---------------------------------------------------------------- hold

NodeKind holdKind()
{
    NodeKind k = kind("hold", "Hold", kCat);
    k.group = "Hold and Cut";  // card 66N-1: the library's sub-group
    k.inputs = {whole("Placed", Type::Geometry), scalePort(), in("Style", Type::Text, text("Prongs")), in("Count", Type::Integer, integer(4)),
                in("Diameter", Type::Number, num(0))};
    k.inputs[2].choices = [] { return listChoices({"Prongs", "Bezel", "Basket", "Seat"}); };
    k.outputs = {out("Holders", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto gs = geometries(a.in[0]);
        std::vector<st::PieceShape> shapes;
        for (const ON_Geometry* g : gs)
            if (auto s = shapeOfGeometry(*g)) shapes.push_back(*s);
        if (shapes.empty()) return error = tr("Placed: nothing to hold."), false;
        const sc::Scale& s = scaleFor(a, 1, gs);
        const double kk = sc::toModel(s, unitsOf(a));
        st::HoldSettings set;
        set.style = st::holdStyleNamed(words(a.in[2])).value_or(st::HoldStyle::Prongs);
        set.count = int(std::max<long long>(1, integerOf(a.in[3])));
        set.diameter = number(a.in[4]) > 0 ? number(a.in[4]) : s.holder * kk;
        set.wall = s.wall * kk, set.lip = s.lip * kk, set.floor = s.minThickness * kk;
        std::string why;
        for (auto& b : st::hold(shapes, set, &why)) a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(b.release())));
        if (a.out[0].empty()) return error = why, false;
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Holds pieces (Hold): Prongs (on a gem batch 18's prongs; on any other piece round its outline, at the corners of a rectangle), a Bezel (a surround with a lip), a Basket (prongs and a rail) or a Seat (a floor and a low rim). Diameter 0 takes the scale's: 0.7 mm at Jewelry, a 60 mm spider arm at Architecture. A piece faces along its thinnest side when it is flat"));
    return k;
}

// ---------------------------------------------------------------- cut.for

NodeKind cutForKind()
{
    NodeKind k = kind("cut.for", "Cut For", kCat);
    k.group = "Hold and Cut";  // card 66N-1: the library's sub-group
    k.inputs = {whole("Placed", Type::Geometry), scalePort(), in("Clearance", Type::Number, num(-1))};
    k.outputs = {out("Cutters", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto gs = geometries(a.in[0]);
        const sc::Scale& s = scaleFor(a, 1, gs);
        const double kk = sc::toModel(s, unitsOf(a));
        st::CutSettings set;
        set.clearance = number(a.in[2]) >= 0 ? number(a.in[2]) : s.clearance * kk;
        set.above = s.above * kk, set.through = s.through * kk, set.holeRatio = s.holeRatio;
        for (const ON_Geometry* g : gs)
            if (auto shape = shapeOfGeometry(*g))
                for (auto& b : st::cutterFor(*shape, set)) a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(b.release())));
        if (a.out[0].empty()) return error = tr("Placed: no cutter could be made."), false;
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Cutters for pieces (Cut For): a gem's stepped seat (GemCutter's); any other piece its outline grown by Clearance (below 0: the scale's - 0.05 mm at Jewelry, 15 mm at Architecture) from its bottom to past its top, with the scale's through hole (a straight opening at Architecture: doors and windows; a pocket at Product)"));
    return k;
}

// ---------------------------------------------------------------- scale.keep

NodeKind scaleKeepKind()
{
    NodeKind k = kind("scale.keep", "Scale Keep", kCat);
    k.group = "Size and Balance";  // card 66N-1: the library's sub-group
    k.inputs = {whole("Objects", Type::Geometry), maybe(whole("Keep", Type::Geometry)), in("Factor", Type::Number, num(1.25)),
                maybe(in("Base", Type::Point)), in("Axes", Type::Text, text("Auto")), scalePort()};
    k.inputs[4].choices = [] { return listChoices({"Auto", "All", "XY", "XZ", "YZ"}); };
    k.outputs = {out("Scaled", Type::Geometry), out("Moved", Type::Geometry)};
    for (auto& o : k.outputs) o.list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto objs = geometries(a.in[0]), kept = geometries(a.in[1]);
        if (objs.empty() && kept.empty()) return error = tr("Objects: nothing to scale."), false;
        std::vector<const ON_Geometry*> all = objs;
        all.insert(all.end(), kept.begin(), kept.end());
        const sc::Scale& s = scaleFor(a, 5, all);
        const double f = number(a.in[2]);
        if (!(f > 0)) return error = tr("Factor must be above 0."), false;
        const ON_BoundingBox box = boxOf(all);
        ON_3dPoint base = a.in[3].empty() ? ON_3dPoint(box.Center().x, box.Center().y, box.m_min.z) : pointOf(a.in[3]);
        const std::string ax = words(a.in[4]);
        const std::string w = ax == "Auto" || ax.empty() ? (s.keepHeights ? "XY" : "All") : ax;
        const double fx = (w == "All" || w == "XY" || w == "XZ") ? f : 1, fy = (w == "All" || w == "XY" || w == "YZ") ? f : 1,
                     fz = (w == "All" || w == "XZ" || w == "YZ") ? f : 1;
        const ON_Xform S = st::axesScale(ON_Plane(base, ON_3dVector::XAxis, ON_3dVector::YAxis), fx, fy, fz);
        std::vector<std::vector<ON_3dPoint>> pts;
        std::vector<std::vector<const ON_Geometry*>> geoms;
        std::vector<bool> keep;
        const double tol = tolerance(a.ctx);
        for (const ON_Geometry* g : all) pts.push_back(st::pointsOf(*g, tol, 3000)), geoms.push_back({g}), keep.push_back(pts.size() > objs.size());
        const auto xfs = st::scaleKeeping(pts, geoms, keep, S);
        for (size_t i = 0; i < all.size(); ++i) {
            if (auto g = st::transformed(*all[i], xfs[i])) a.out[keep[i] ? 1 : 0].push_back(geometry(std::move(g)));
        }
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Resizes Objects by Factor while the Keep parts keep their size (Scale Keep; out: Scaled, and Moved, the kept parts moved): each kept part moves with the point where it sits on the rest (a ring's setting on its shank, a sculpture's bolts on its base, a building's doors on its walls). Axes Auto takes the scale's: plan only at Architecture (storey, door and railing heights stay), all three elsewhere. Base: the point scaled from (empty: the middle of the bottom)"));
    return k;
}

// ---------------------------------------------------------------- balance

NodeKind balanceKind()
{
    NodeKind k = kind("balance", "Balance", kCat);
    k.group = "Size and Balance";  // card 66N-1: the library's sub-group
    k.inputs = {whole("Objects", Type::Geometry), scalePort(), in("Mode", Type::Text, text("Auto")), maybe(in("Hang", Type::Point))};
    k.inputs[2].choices = [] { return listChoices({"Auto", "Stand", "Hang"}); };
    k.outputs = {out("Centre", Type::Point), out("Weight", Type::Number), out("Stands", Type::Boolean), out("Margin", Type::Number),
                 out("Tilt", Type::Number), out("Report", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const auto gs = geometries(a.in[0]);
        const sc::Scale& s = scaleFor(a, 1, gs);
        const double cm = ON::UnitScale(unitsOf(a), ON::LengthUnitSystem::Centimeters);
        std::vector<st::MassPart> parts;
        std::vector<ON_3dPoint> pts;
        const double tol = tolerance(a.ctx);
        for (const ON_Geometry* g : gs) {
            std::unique_ptr<ON_Brep> fromExt;
            const ON_Brep* b = ON_Brep::Cast(g);
            if (const auto* e = ON_Extrusion::Cast(g)) fromExt.reset(e->BrepForm()), b = fromExt.get();
            MassProperties m;
            if (b && b->IsSolid()) m = brepVolumeProperties(*b);
            else if (const auto* mesh = ON_Mesh::Cast(g); mesh && mesh->IsClosed()) m = meshVolumeProperties(*mesh);
            else continue;
            if (m.size < 0) m.size = -m.size, m.first = -m.first;
            st::MassPart p;
            p.volume = m.size, p.centroid = m.centroid(), p.density = s.density;
            if (const auto gem = gemOf(*g))
                if (const Density* d = findDensity(gemMaterials(), gem->spec.material)) p.density = d->density;
            parts.push_back(p);
            for (const auto& q : st::pointsOf(*g, tol, 3000)) pts.push_back(q);
        }
        if (parts.empty()) return error = tr("Objects: no closed solid."), false;
        const std::string mode = words(a.in[2]);
        const bool hang = mode == "Hang" || ((mode == "Auto" || mode.empty()) && s.balance == "hangs");
        st::BalanceResult r;
        if (hang) {
            ON_3dPoint h = a.in[3].empty() ? ON_3dPoint::UnsetPoint : pointOf(a.in[3]);
            if (!h.IsValid()) {
                double best = -ON_DBL_MAX;
                for (const auto& p : pts)
                    if (p.z > best) best = p.z, h = p;
            }
            r = st::hanging(parts, h, -ON_3dVector::ZAxis, cm);
        } else {
            const ON_BoundingBox box = boxOf(gs);
            r = st::standing(parts, pts, ON_xy_plane, std::max(2 * tol, 0.002 * box.Diagonal().Length()), cm);
        }
        a.out[0].push_back(Value::point(r.com));
        a.out[1].push_back(Value::number(sc::gramsToWeightUnit(s, r.mass)));
        a.out[2].push_back(Value::boolean(hang ? true : r.stands));
        a.out[3].push_back(Value::number(r.margin));
        a.out[4].push_back(Value::number(hang ? r.tilt : r.tipAngle));
        char buf[256];
        if (hang)
            std::snprintf(buf, sizeof buf, "%s: %.4g %s, hangs %.1f degrees from the way it is drawn", s.id.c_str(), sc::gramsToWeightUnit(s, r.mass),
                          s.weightUnit.c_str(), r.tilt);
        else
            std::snprintf(buf, sizeof buf, "%s: %.4g %s, %s, centre %.4g inside its support (%.0f%% of its width), tips past %.1f degrees", s.id.c_str(),
                          sc::gramsToWeightUnit(s, r.mass), s.weightUnit.c_str(), r.stands ? "stands" : "falls", r.margin, 100 * r.ratio, r.tipAngle);
        a.out[5].push_back(Value::text(buf));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Centre of mass and balance of closed solids (Balance): Weight in the scale's unit and material (gems by their stone); Mode Stand (on the lowest points: Stands, Margin - how far inside the support the centre stands - and Tilt, the angle it tips over at) or Hang (from Hang, else the highest point: Tilt, how far it swings from the way it is drawn). Auto: hanging at Jewelry, standing elsewhere"));
    return k;
}

// ---------------------------------------------------------------- scale.to

NodeKind scaleToKind()
{
    NodeKind k = kind("scale.to", "Scale To", kCat);
    k.group = "Size and Balance";  // card 66N-1: the library's sub-group
    k.inputs = {whole("Objects", Type::Geometry), in("Target", Type::Text, text("Weight")), in("Value", Type::Number, num(1)), scalePort()};
    k.inputs[1].choices = [] { return listChoices({"Weight", "Volume", "Area", "Footprint", "Length"}); };
    k.outputs = {out("Objects", Type::Geometry), out("Factor", Type::Number)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto gs = geometries(a.in[0]);
        if (gs.empty()) return error = tr("Objects: nothing to scale."), false;
        const sc::Scale& s = scaleFor(a, 3, gs);
        const auto t = st::targetNamed(words(a.in[1])).value_or(st::Target::Weight);
        const double cm = ON::UnitScale(unitsOf(a), ON::LengthUnitSystem::Centimeters);
        double vol = 0, area = 0;
        std::vector<ON_3dPoint> pts;
        for (const ON_Geometry* g : gs) {
            std::unique_ptr<ON_Brep> fromExt;
            const ON_Brep* b = ON_Brep::Cast(g);
            if (const auto* e = ON_Extrusion::Cast(g)) fromExt.reset(e->BrepForm()), b = fromExt.get();
            if (b) {
                if (b->IsSolid()) vol += std::abs(brepVolume(*b).value);
                area += brepArea(*b).value;
            } else if (const auto* m = ON_Mesh::Cast(g)) {
                if (m->IsClosed()) vol += std::abs(meshVolume(*m));
                area += meshArea(*m);
            }
            for (const auto& q : st::pointsOf(*g, tolerance(a.ctx), 3000)) pts.push_back(q);
        }
        const ON_BoundingBox box = boxOf(gs);
        const ON_3dVector d = box.m_max - box.m_min;
        double now = 0, target = number(a.in[2]), power = 3;
        switch (t) {
        case st::Target::Weight:
            now = vol * cm * cm * cm * s.density;
            target *= s.weightUnit == "kg" ? 1000 : s.weightUnit == "t" ? 1e6 : 1;
            break;
        case st::Target::Volume: now = vol; break;
        case st::Target::Area: now = area, power = 2; break;
        case st::Target::Footprint: now = st::footprintArea(pts, ON_xy_plane), power = 2; break;
        case st::Target::Length: now = std::max({d.x, d.y, d.z}), power = 1; break;
        }
        const double f = st::factorFor(now, target, power);
        if (!(f > 0)) return error = tr("Nothing to measure, or the target is not above 0."), false;
        const ON_Xform S = ON_Xform::ScaleTransformation(ON_3dPoint(box.Center().x, box.Center().y, box.m_min.z), f);
        for (const ON_Geometry* g : gs) {
            if (auto c = st::transformed(*g, S)) a.out[0].push_back(geometry(std::move(c)));
        }
        a.out[1].push_back(Value::number(f));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Scales objects to a target (Scale To): Weight (in the scale's unit and material: grams of 18K gold at Jewelry, tonnes of concrete at Architecture), Volume (material used), Area, Footprint (seen from above) or Length (the longest side), from the middle of their bottom. Factor is the scale used"));
    return k;
}

[[maybe_unused]] const bool kAdded = addKindSource([] {
    return std::vector<NodeKind>{placeAlongKind(), packKind(), holdKind(), cutForKind(), scaleKeepKind(), balanceKind(), scaleToKind()};
});

}  // namespace
}  // namespace dn::nodes::kindlib
