// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66S-2 (docs/commands/batch66_jewelry_language.md, 66S step 3): Ornament, Relief, Lattice, TextOn, Dome and Hinge
// as nodes, category "Placing" with card 66S-1's. The same code as the commands (core/ScaleDecor.h); Scale is an input
// (Auto: from the input's size and the model's units) and gives only the defaults: a number left at 0 takes the scale's.
//
//   ornament   Curve, Base, Motif, Scale, Size, Pitch, Piece -> Pieces
//   relief     Surface, Image, Scale, Depth, Tile, Seamless, Output -> Relief
//   lattice    Shape, Scale, Pattern, Cell, Frame, Thickness, Seed -> Lattice, Openings
//   text_on    Surface, Letters, Point, Scale, Mode, Raise -> Letters
//   dome       Base, Scale, Profile, Height, Shell -> Dome
//   hinge      A, B, Scale, Open -> Knuckles A, Knuckles B, Pin, Axis
#include <cmath>
#include <cstdio>

#include "core/CountLimit.h"
#include "core/CrvOnSrf.h"
#include "core/Jewelry.h"
#include "core/ScaleDecor.h"
#include "core/ScaleToolsDoc.h"
#include "core/Scales.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/SpecialInputs.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {
namespace {

namespace st = dn::scaletools;
namespace sc = dn::scales;
constexpr const char* kCat = "Placing";

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Ornament"),  QT_TRANSLATE_NOOP("DNURBS", "Relief"),    QT_TRANSLATE_NOOP("DNURBS", "Lattice"),
    QT_TRANSLATE_NOOP("DNURBS", "Text On"),   QT_TRANSLATE_NOOP("DNURBS", "Dome"),      QT_TRANSLATE_NOOP("DNURBS", "Hinge"),
    QT_TRANSLATE_NOOP("DNURBS", "Curve"),     QT_TRANSLATE_NOOP("DNURBS", "Motif"),     QT_TRANSLATE_NOOP("DNURBS", "Pitch"),
    QT_TRANSLATE_NOOP("DNURBS", "Pieces"),    QT_TRANSLATE_NOOP("DNURBS", "Image"),     QT_TRANSLATE_NOOP("DNURBS", "Depth"),
    QT_TRANSLATE_NOOP("DNURBS", "Tile"),      QT_TRANSLATE_NOOP("DNURBS", "Seamless"),  QT_TRANSLATE_NOOP("DNURBS", "Output"),
    QT_TRANSLATE_NOOP("DNURBS", "Shape"),     QT_TRANSLATE_NOOP("DNURBS", "Pattern"),   QT_TRANSLATE_NOOP("DNURBS", "Cell"),
    QT_TRANSLATE_NOOP("DNURBS", "Frame"),     QT_TRANSLATE_NOOP("DNURBS", "Thickness"), QT_TRANSLATE_NOOP("DNURBS", "Seed"),
    QT_TRANSLATE_NOOP("DNURBS", "Openings"),  QT_TRANSLATE_NOOP("DNURBS", "Letters"),   QT_TRANSLATE_NOOP("DNURBS", "Point"),
    QT_TRANSLATE_NOOP("DNURBS", "Raise"),     QT_TRANSLATE_NOOP("DNURBS", "Profile"),   QT_TRANSLATE_NOOP("DNURBS", "Height"),
    QT_TRANSLATE_NOOP("DNURBS", "Shell"),     QT_TRANSLATE_NOOP("DNURBS", "Open"),      QT_TRANSLATE_NOOP("DNURBS", "Knuckles A"),
    QT_TRANSLATE_NOOP("DNURBS", "Knuckles B"), QT_TRANSLATE_NOOP("DNURBS", "Pin"),      QT_TRANSLATE_NOOP("DNURBS", "Axis"),
    QT_TRANSLATE_NOOP("DNURBS", "Base"),      QT_TRANSLATE_NOOP("DNURBS", "Dome"),
};

ON::LengthUnitSystem unitsOf(const RunArgs& a) { return a.ctx.model ? a.ctx.model->units() : ON::LengthUnitSystem::Millimeters; }

std::vector<std::pair<std::string, std::string>> listChoices(std::initializer_list<const char*> words)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (const char* w : words) out.push_back({w, w});
    return out;
}

Port scalePort()
{
    Port p = in("Scale", Type::Text, text("Auto"));
    p.choices = [] {
        std::vector<std::pair<std::string, std::string>> out{{"Auto", "Auto"}};
        for (const auto& s : sc::all()) out.push_back({s.id, s.nameZh + "  " + s.id});
        return out;
    };
    return p;
}

const sc::Scale& scaleFor(const RunArgs& a, size_t input, const std::vector<const ON_Geometry*>& gs)
{
    ON_BoundingBox box;
    for (const ON_Geometry* g : gs) {
        ON_BoundingBox b;
        if (g && g->GetTightBoundingBox(b)) box.Union(b);
    }
    return st::resolveScale(words(a.in[input]), box.IsValid() ? box.Diagonal().Length() : 0, unitsOf(a));
}

double orScale(const Data& d, double scaleValue) { return number(d) > 0 ? number(d) : scaleValue; }

std::unique_ptr<ON_Brep> brepFrom(const ON_Geometry* g)
{
    if (!g) return nullptr;
    if (const auto* b = ON_Brep::Cast(g)) return std::make_unique<ON_Brep>(*b);
    if (const auto* e = ON_Extrusion::Cast(g)) return std::unique_ptr<ON_Brep>(e->BrepForm());
    return nullptr;
}

void putBreps(RunArgs& a, size_t out, std::vector<std::unique_ptr<ON_Brep>>& v)
{
    for (auto& b : v) a.out[out].push_back(geometry(std::unique_ptr<ON_Geometry>(b.release())));
}

// ---------------------------------------------------------------- ornament

NodeKind ornamentKind()
{
    NodeKind k = kind("ornament", "Ornament", kCat);
    k.group = "Ornament and Surface";  // card 66N-1: the library's sub-group
    k.inputs = {in("Curve", Type::Geometry), maybe(in("Base", Type::Geometry)), in("Motif", Type::Text, text("Auto")), scalePort(),
                in("Size", Type::Number, num(0)), in("Pitch", Type::Number, num(0)), maybe(whole("Piece", Type::Geometry))};
    k.inputs[2].choices = [] { return listChoices({"Auto", "Milgrain", "Rope", "Beads", "Moulding", "EggDart", "Dentil", "Band"}); };
    k.outputs = {out("Pieces", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c = curveOf(a.in[0]);
        if (!c) return error = tr("Curve: no curve."), false;
        const sc::Scale& s = scaleFor(a, 3, {c});
        const double kk = sc::toModel(s, unitsOf(a));
        st::OrnamentSettings set;
        std::vector<std::shared_ptr<const ON_Geometry>> object;
        std::unique_ptr<ON_Curve> profile;
        for (const Value& v : a.in[6])
            if (const ON_Geometry* g = geometryOf(v)) {
                if (const auto* pc = ON_Curve::Cast(g); pc && pc->IsClosed() && !profile) profile.reset(pc->DuplicateCurve());
                else object.emplace_back(g->Duplicate());
            }
        const std::string m = words(a.in[2]);
        if (!object.empty()) set.motif = st::Motif::Object;
        else if (profile) set.motif = st::Motif::Profile;
        else set.motif = st::motifNamed(m == "Auto" || m.empty() ? s.made.motif : m).value_or(st::Motif::Milgrain);
        const bool own = set.motif == st::Motif::Object || set.motif == st::Motif::Profile;
        set.size = number(a.in[4]) > 0 ? number(a.in[4]) : own ? 0 : s.bead * kk * st::motifAcross(set.motif);
        set.pitch = std::max(0.0, number(a.in[5])), set.tol = tolerance(a.ctx);
        if (std::string coarse = toleranceTooCoarse(set.size, set.tol, "The motifs are"); !coarse.empty()) return error = std::move(coarse), false;  // card 77N
        std::shared_ptr<const ON_Geometry> base;
        if (const ON_Geometry* g = geometryOf(a.in[1])) base.reset(g->Duplicate());
        ON_Plane pl;
        ON_3dVector n = ON_3dVector::ZAxis;
        if (c->IsPlanar(&pl, set.tol) && !c->IsLinear(set.tol)) n = pl.zaxis.z < 0 ? -pl.zaxis : pl.zaxis;
        const st::UpAt up = [base, n](const ON_3dPoint& p, const ON_3dVector&) {
            ON_3dPoint at;
            ON_3dVector nn;
            if (base && surfaceFrameAt(*base, p, at, nn) && nn.Unitize()) return nn;
            return n;
        };
        auto r = st::ornament(*c, set, up, object.empty() ? nullptr : &object, profile.get());
        for (auto& g : r.pieces) a.out[0].push_back(geometry(std::move(g)));
        if (a.out[0].empty()) return error = r.why, false;
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A motif repeated along a curve (Ornament): Milgrain (beads on an edge), Rope (twisted strands), Beads (a bead string), Moulding (an ogee swept along), EggDart, Dentil or Band (an edge or handrail band); Auto takes the scale's (milgrain at Jewelry, a band at Product, rope at Sculpture, egg-and-dart at Architecture). Piece: any object repeated, or a closed curve swept as the profile. Size across and Pitch (0: the scale's bead times the motif's share, and the motif's own pitch); standing out along Base's normal when given"));
    return k;
}

// ---------------------------------------------------------------- relief

std::optional<GrayImage> pictureNamed(const std::string& name, std::string& error)
{
    if (auto b = st::builtinPicture(name.empty() ? "Hammered" : name)) return b;
    auto img = special::loadImage(name, error);
    if (!img) return std::nullopt;
    GrayImage g;
    g.width = img->width, g.height = img->height;
    g.values.resize(img->argb.size());
    for (size_t i = 0; i < img->argb.size(); ++i) {
        const unsigned c = img->argb[i];
        g.values[i] = float((0.299 * ((c >> 16) & 255) + 0.587 * ((c >> 8) & 255) + 0.114 * (c & 255)) / 255.0);
    }
    return g;
}

NodeKind reliefKind()
{
    NodeKind k = kind("relief", "Relief", kCat);
    k.group = "Ornament and Surface";  // card 66N-1: the library's sub-group
    k.inputs = {in("Surface", Type::Geometry), in("Image", Type::Text, text("Hammered")), scalePort(), in("Depth", Type::Number, num(0)),
                in("Tile", Type::Number, num(0)), in("Seamless", Type::Text, text("Blend")), in("Output", Type::Text, text("Mesh"))};
    k.inputs[1].choices = [] { return listChoices({"Hammered", "Waves", "Weave", "Scales", "Dots"}); };
    k.inputs[5].choices = [] { return listChoices({"Blend", "Mirror", "None"}); };
    k.inputs[6].choices = [] { return listChoices({"Mesh", "Surface", "Curves"}); };
    k.outputs = {out("Relief", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        auto b = brepFrom(g);
        if (!b) return error = tr("Surface: no surface or polysurface."), false;
        auto img = pictureNamed(words(a.in[1]), error);
        if (!img) return false;
        const sc::Scale& s = scaleFor(a, 2, {g});
        const double kk = sc::toModel(s, unitsOf(a));
        st::ReliefSettings set;
        set.depth = orScale(a.in[3], s.made.reliefDepth * kk), set.tile = orScale(a.in[4], s.made.reliefTile * kk);
        set.seam = st::seamlessNamed(words(a.in[5])).value_or(st::Seamless::Blend);
        set.most = 120000;
        const std::string output = words(a.in[6]);
        for (int fi = 0; fi < b->m_F.Count(); ++fi) {
            std::shared_ptr<const ON_Surface> srf(b->m_F[fi].DuplicateSurface());
            const auto map = st::SheetMap::fit(srf, st::sheetFlipped(*b, fi));
            if (output != "Curves")  // card 58G: far too many tiles (millimetres over metres) refused, not run out of memory
                if (std::string many = st::reliefTooMany(map, set); !many.empty()) return error = many, false;
            if (output == "Curves") {
                for (auto& c : st::traceOutlines(*img, 0.5, set.tile, [&](double x, double y) { return map.point(x, y, 0); }, tolerance(a.ctx)))
                    a.out[0].push_back(geometry(std::move(c)));
            } else if (output == "Surface") {
                if (auto srf2 = st::reliefSurface(map, *img, set)) a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(srf2.release())));
            } else if (auto m = st::reliefMesh(map, *img, set)) {
                a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(m.release())));
            }
        }
        if (a.out[0].empty()) return error = tr("No relief could be made."), false;
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A picture as a relief over each face of a surface (Relief), laid by the face's parameters at true lengths: Image is a picture file or a built-in pattern (Hammered, Waves, Weave, Scales, Dots), repeated every Tile, white Depth out along the normal (0: the scale's, 0.3 mm at Jewelry, 30 mm at Architecture). Seamless Blend fades each tile into itself at its edges, Mirror flips every other one. Output Mesh, Surface, or Curves (the picture's outlines traced, one tile)"));
    return k;
}

// ---------------------------------------------------------------- lattice

NodeKind latticeKind()
{
    NodeKind k = kind("lattice", "Lattice", kCat);
    k.group = "Ornament and Surface";  // card 66N-1: the library's sub-group
    k.inputs = {in("Shape", Type::Geometry), scalePort(), in("Pattern", Type::Text, text("Voronoi")), in("Cell", Type::Number, num(0)),
                in("Frame", Type::Number, num(0)), in("Thickness", Type::Number, num(0)), in("Seed", Type::Integer, integer(1))};
    k.inputs[2].choices = [] { return listChoices({"Voronoi", "Hex"}); };
    k.outputs = {out("Lattice", Type::Geometry), out("Openings", Type::Integer)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("Shape: nothing to open up."), false;
        const sc::Scale& s = scaleFor(a, 1, {g});
        const double kk = sc::toModel(s, unitsOf(a));
        st::LatticeSettings set;
        set.kind = st::latticeKindNamed(words(a.in[2])).value_or(st::LatticeKind::Voronoi);
        set.cell = orScale(a.in[3], s.made.cell * kk), set.frame = orScale(a.in[4], s.made.frame * kk);
        set.thickness = orScale(a.in[5], s.made.panel * kk), set.smooth = s.made.smooth;
        set.seed = int(std::max<long long>(1, integerOf(a.in[6]))), set.tol = tolerance(a.ctx);
        if (!(set.frame < set.cell * 0.8)) return error = tr("The frame must be well under the cell."), false;
        if (std::string coarse = toleranceTooCoarse(std::min(set.frame, std::abs(set.thickness)), set.tol, "The lattice's bars are"); !coarse.empty()) return error = std::move(coarse), false;  // card 77N
        long long openings = 0;
        std::string why;
        if (const auto* c = ON_Curve::Cast(g)) {
            ON_Plane pl;
            if (!c->IsClosed() || !c->IsPlanar(&pl, set.tol)) return error = tr("Shape: a closed planar curve or a surface."), false;
            if (pl.zaxis.z < 0) pl.Flip();
            auto r = st::latticeFlat(*c, pl, set);
            why = r.why, openings += r.openings;
            if (r.brep) a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(r.brep.release())));
        } else if (auto b = brepFrom(g)) {
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                std::shared_ptr<const ON_Surface> srf(b->m_F[fi].DuplicateSurface());
                auto r = st::latticeOn(st::SheetMap::fit(srf, st::sheetFlipped(*b, fi)), set);
                if (!r.why.empty()) why = r.why;
                openings += r.openings;
                if (r.brep) a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(r.brep.release())));
            }
        }
        if (a.out[0].empty()) return error = why.empty() ? tr("No lattice could be made.") : why, false;
        a.out[1].push_back(Value::integer(openings));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Honeycomb (Hex) or Voronoi openings in a flat shape (a closed planar curve) or over a surface (Lattice): cells Cell across, bars and rim Frame wide, the sheet Thickness thick, corners rounded; 0 takes the scale's (2.5 mm cells with 0.6 mm bars at Jewelry, 0.5 m cells with 60 mm bars at Architecture). Over a closed surface the seam is one bar. The Voronoi is our own (seeded, evened twice)"));
    return k;
}

// ---------------------------------------------------------------- text_on

NodeKind textOnKind()
{
    NodeKind k = kind("text_on", "Text On", kCat);
    k.group = "Ornament and Surface";  // card 66N-1: the library's sub-group
    k.inputs = {in("Surface", Type::Geometry), whole("Letters", Type::Geometry), maybe(in("Point", Type::Point)), scalePort(),
                in("Mode", Type::Text, text("Raised")), in("Raise", Type::Number, num(0))};
    k.inputs[4].choices = [] { return listChoices({"Raised", "Engraved"}); };
    k.outputs = {out("Letters", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        auto b = brepFrom(g);
        if (!b || b->m_F.Count() == 0) return error = tr("Surface: no surface or polysurface."), false;
        std::vector<std::shared_ptr<const ON_Curve>> loops;
        for (const Value& v : a.in[1])
            if (const auto* c = ON_Curve::Cast(geometryOf(v)); c && c->IsClosed()) loops.emplace_back(c->DuplicateCurve());
        if (loops.empty()) return error = tr("Letters: no closed curves (the letters' outlines, flat in the xy plane)."), false;
        const sc::Scale& s = scaleFor(a, 3, {g});
        const double kk = sc::toModel(s, unitsOf(a));
        const double tol = tolerance(a.ctx);
        int face = 0;
        double u = b->m_F[0].Domain(0).Mid(), v = b->m_F[0].Domain(1).Mid();
        if (!a.in[2].empty()) {
            const auto bn = nearestOnBrep(*b, pointOf(a.in[2]), tol);
            if (bn.face >= 0) face = bn.face, u = bn.u, v = bn.v;
        }
        std::shared_ptr<const ON_Surface> srf(b->m_F[face].DuplicateSurface());
        const auto map = st::SheetMap::upright(srf, b->m_F[face].m_bRev, u, v, ON_3dVector::ZAxis, ON_3dVector::YAxis);
        st::TextOnSettings set;
        set.engrave = words(a.in[4]) == "Engraved", set.tol = tol;
        set.raise = orScale(a.in[5], s.made.textRaise * kk), set.depth = orScale(a.in[5], s.made.textDepth * kk);
        auto r = st::textOn(loops, map, set);
        putBreps(a, 0, r.letters);
        if (a.out[0].empty()) return error = r.why, false;
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Letters laid on a surface and grown into solids (Text On): Letters are the letters' closed outlines flat in the xy plane (from TextObject, Output=Curves), centred on Point (else the face's middle), upright (their up along the world's z, or y on a level face) and reading from the front; Raised stands Raise out of the surface (0: the scale's, 0.5 mm at Jewelry), Engraved gives cutters Raise deep (0: the scale's). Union or subtract them with the solid"));
    return k;
}

// ---------------------------------------------------------------- dome

NodeKind domeKind()
{
    NodeKind k = kind("dome", "Dome", kCat);
    k.group = "Ornament and Surface";  // card 66N-1: the library's sub-group
    k.inputs = {in("Base", Type::Geometry), scalePort(), in("Profile", Type::Text, text("Round")), in("Height", Type::Number, num(0)),
                in("Shell", Type::Number, num(-1))};
    k.inputs[2].choices = [] { return listChoices({"Round", "Low", "Pointed", "Onion"}); };
    k.outputs = {out("Dome", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c = curveOf(a.in[0]);
        if (!c) return error = tr("Base: no closed curve."), false;
        const sc::Scale& s = scaleFor(a, 1, {c});
        const double kk = sc::toModel(s, unitsOf(a));
        st::DomeSettings set;
        set.profile = st::domeProfileNamed(words(a.in[2])).value_or(st::DomeProfile::Round);
        if (set.profile == st::DomeProfile::Pick) set.profile = st::DomeProfile::Round;
        set.height = std::max(0.0, number(a.in[3])), set.rise = s.made.domeRise;
        set.shell = number(a.in[4]) >= 0 ? number(a.in[4]) : s.made.domeShell * kk, set.tol = tolerance(a.ctx);
        if (std::string coarse = toleranceTooCoarse(std::abs(set.shell), set.tol, "The dome's shell is"); !coarse.empty()) return error = std::move(coarse), false;  // card 77N
        auto r = st::dome(*c, ON_3dVector::ZAxis, set);
        if (!r.brep) return error = r.why, false;
        a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(r.brep.release())));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A dome raised on a closed planar curve (Dome): Round, Low (a saucer), Pointed or Onion, Height high (0: the scale's rise times the span: a 0.35 cap at Jewelry, a 0.15 button at Product, a half-round dome at Architecture), a shell Shell thick (below 0: the scale's; 0 solid). Every ring is the base scaled about its middle, so the surface is exact NURBS"));
    return k;
}

// ---------------------------------------------------------------- hinge

NodeKind hingeKind()
{
    NodeKind k = kind("hinge", "Hinge", kCat);
    k.group = "Ornament and Surface";  // card 66N-1: the library's sub-group
    k.inputs = {in("A", Type::Geometry), in("B", Type::Geometry), scalePort(), in("Open", Type::Number, num(0))};
    k.outputs = {out("Knuckles A", Type::Geometry), out("Knuckles B", Type::Geometry), out("Pin", Type::Geometry), out("Axis", Type::Geometry)};
    for (auto& o : k.outputs) o.list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* ga = geometryOf(a.in[0]);
        const ON_Geometry* gb = geometryOf(a.in[1]);
        if (!ga || !gb) return error = tr("A and B: the two parts."), false;
        const sc::Scale& s = scaleFor(a, 2, {ga, gb});
        const double kk = sc::toModel(s, unitsOf(a));
        const double tol = tolerance(a.ctx);
        const auto pa = st::pointsOf(*ga, tol, 2500), pb = st::pointsOf(*gb, tol, 2500);
        const auto ax = st::hingeAxis(pa, pb, ON_xy_plane);
        if (!ax) return error = tr("The parts do not face each other."), false;
        st::HingeSettings set;
        set.knuckle = s.made.knuckle * kk, set.pin = s.made.pin * kk, set.play = s.made.play * kk, set.gap = s.made.knuckleGap * kk;
        set.knuckles = s.made.knuckles, set.length = s.made.hingeLength * kk, set.open = number(a.in[3]), set.tol = tol;
        if (std::string coarse = toleranceTooCoarse(std::min(set.knuckle, set.pin), set.tol, "The hinge's pin is"); !coarse.empty()) return error = std::move(coarse), false;  // card 77N
        st::HingeParts parts;
        parts.dirA = -ax->across - ax->out, parts.dirB = ax->across - ax->out, parts.reachA = parts.reachB = 1.25 * set.knuckle;
        auto mean = [](const std::vector<ON_3dPoint>& v) {
            ON_3dVector sum(0, 0, 0);
            for (const auto& p : v) sum += ON_3dVector(p);
            return ON_3dPoint(sum / double(std::max<size_t>(1, v.size())));
        };
        parts.midA = mean(pa), parts.midB = mean(pb);
        auto r = st::hinge(ax->line, parts, set);
        putBreps(a, 0, r.knucklesA);
        for (auto& kb : r.knucklesB) {
            kb->Transform(r.open);
            a.out[1].push_back(geometry(std::unique_ptr<ON_Geometry>(kb.release())));
        }
        putBreps(a, 2, r.pins);
        a.out[3].push_back(geometry(std::make_unique<ON_LineCurve>(ax->line)));
        if (a.out[0].empty()) return error = r.why, false;
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A hinge between two parts (Hinge): the axis where they come nearest (at the edge of that stretch, on top or at the back), knuckles alternating between them with leaves into each, a pin, sized by the scale (2 mm knuckles and a 0.8 mm pin at Jewelry, 50 mm knuckles at Architecture as separate 120 mm hinges); B's knuckles turned Open degrees. Union each part with its knuckles (the Hinge command does it, with the clearances cut)"));
    return k;
}

[[maybe_unused]] const bool kAdded = addKindSource([] {
    return std::vector<NodeKind>{ornamentKind(), reliefKind(), latticeKind(), textOnKind(), domeKind(), hingeKind()};
});

}  // namespace
}  // namespace dn::nodes::kindlib
