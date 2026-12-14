// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-2 (docs/commands/batch66_jewelry_language.md, 66N items 8-10): the pattern library, surface textures and basic
// sections as nodes, category "Placing" (排布与纹样). Scale gives only the defaults (Auto: from the size asked for and the
// model's units); a number left at 0 takes the scale's.
//
//   pattern.library  Pattern, Plane, Width, Height, Cell, Scale, Seed, Shape, Motif, Rule -> Lines, Tiles, Steps, Info
//   texture.surface  Surface, Texture, Scale, Depth, Tile, Output, Seed -> Texture
//   profile.basic    Profile, Width, Height, Plane, Scale, Rail -> Profile, Solid, Area
#include <cmath>
#include <cstdio>

#include "core/Measure.h"
#include "core/PatternLibrary.h"
#include "core/ScaleDecor.h"
#include "core/ScaleToolsDoc.h"
#include "core/Scales.h"
#include "core/SurfaceTextures.h"
#include "core/SurfaceTools.h"
#include "core/Sweep.h"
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
namespace pl = dn::patterns;
namespace tx = dn::textures;
constexpr const char* kCat = "Placing";

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Pattern Library"), QT_TRANSLATE_NOOP("DNURBS", "Surface Texture"), QT_TRANSLATE_NOOP("DNURBS", "Basic Profile"),
    QT_TRANSLATE_NOOP("DNURBS", "Pattern"),         QT_TRANSLATE_NOOP("DNURBS", "Width"),           QT_TRANSLATE_NOOP("DNURBS", "Height"),
    QT_TRANSLATE_NOOP("DNURBS", "Cell"),            QT_TRANSLATE_NOOP("DNURBS", "Seed"),            QT_TRANSLATE_NOOP("DNURBS", "Shape"),
    QT_TRANSLATE_NOOP("DNURBS", "Motif"),           QT_TRANSLATE_NOOP("DNURBS", "Rule"),            QT_TRANSLATE_NOOP("DNURBS", "Lines"),
    QT_TRANSLATE_NOOP("DNURBS", "Tiles"),           QT_TRANSLATE_NOOP("DNURBS", "Steps"),           QT_TRANSLATE_NOOP("DNURBS", "Info"),
    QT_TRANSLATE_NOOP("DNURBS", "Texture"),         QT_TRANSLATE_NOOP("DNURBS", "Rail"),            QT_TRANSLATE_NOOP("DNURBS", "Solid"),
    QT_TRANSLATE_NOOP("DNURBS", "Area"),
};

ON::LengthUnitSystem unitsOf(const RunArgs& a) { return a.ctx.model ? a.ctx.model->units() : ON::LengthUnitSystem::Millimeters; }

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

std::vector<std::pair<std::string, std::string>> listChoices(const std::vector<std::string>& words)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& w : words) out.push_back({w, w});
    return out;
}

const sc::Scale& scaleOf(const RunArgs& a, size_t input, double diagonal) { return st::resolveScale(words(a.in[input]), diagonal, unitsOf(a)); }

double diagonalOf(const ON_Geometry* g)
{
    ON_BoundingBox b;
    if (g && g->GetTightBoundingBox(b)) return b.Diagonal().Length();
    return 0;
}

// ---------------------------------------------------------------- pattern.library

NodeKind patternKind()
{
    NodeKind k = kind("pattern.library", "Pattern Library", kCat);
    k.group = "Ornament and Surface";  // the node library's sub-heading (card 66N-1's groups)
    k.inputs = {in("Pattern", Type::Text, text("key")), in("Plane", Type::Plane, plane(ON_xy_plane)), in("Width", Type::Number, num(0)),
                in("Height", Type::Number, num(0)),     in("Cell", Type::Number, num(0)),             scalePort(),
                in("Seed", Type::Integer, integer(1)),  in("Shape", Type::Number, num(0.5)),          maybe(whole("Motif", Type::Geometry)),
                in("Rule", Type::Text, text("p4m"))};
    k.inputs[0].choices = [] {
        std::vector<std::pair<std::string, std::string>> out;
        for (const auto& p : pl::library()) out.push_back({p.id, p.name + "  " + p.nameZh});
        return out;
    };
    k.inputs[9].choices = [] {
        auto v = listChoices(pl::wallpaperGroups());
        for (const char* r : {"rotation:4", "rotation:6", "rotation:8", "brick", "halfdrop"}) v.push_back({r, r});
        return v;
    };
    k.outputs = {out("Lines", Type::Geometry), out("Tiles", Type::Geometry), out("Steps", Type::Text), out("Info", Type::Text)};
    k.outputs[0].list = k.outputs[1].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const pl::PatternInfo* info = pl::findPattern(words(a.in[0]));
        if (!info) return error = tr("Pattern: no pattern named %1 (the list shows them).", words(a.in[0])), false;
        const ON_Plane plane = planeOf(a.in[1]);
        const double W = std::max(0.0, number(a.in[2])), H = std::max(0.0, number(a.in[3]));
        const sc::Scale& s = scaleOf(a, 5, std::max(W, H));
        const double kk = sc::toModel(s, unitsOf(a));
        pl::PatternSettings set;
        set.cell = number(a.in[4]) > 0 ? number(a.in[4]) : s.made.cell * kk;
        set.width = W, set.height = H;
        set.seed = int(std::clamp<long long>(integerOf(a.in[6]), -1000000000, 1000000000));
        set.shape = number(a.in[7]);
        set.rule = words(a.in[9]);
        const double tol = tolerance(a.ctx);
        for (const Value& v : a.in[8])
            if (const auto* c = ON_Curve::Cast(geometryOf(v))) {
                auto pieces = tracery::curvePieces(*c, plane, tol);
                set.motif.insert(set.motif.end(), pieces.begin(), pieces.end());
            }
        if (!a.in[8].empty() && set.motif.empty()) a.warnings.push_back(tr("Motif: no curves; our own hook is used."));
        const pl::PatternResult r = pl::makePattern(info->id, set);
        if (!r.ok()) return error = r.why.empty() ? tr("No pattern could be made.") : r.why, false;
        for (auto& c : pl::toCurves(r, plane, tol)) a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(c.release())));
        for (auto& c : pl::tileCurves(r, plane)) a.out[1].push_back(geometry(std::unique_ptr<ON_Geometry>(c.release())));
        a.out[2].push_back(Value::text(info->rule));
        char b[256];
        if (r.across > 0)
            std::snprintf(b, sizeof b, "%s: %d x %d repeats of %.4g, %.4g x %.4g, %zu centre lines", info->name.c_str(), r.across, r.up, r.cell, r.width, r.height, r.lines.size());
        else
            std::snprintf(b, sizeof b, "%s: %.4g x %.4g, cell %.4g, %zu centre lines", info->name.c_str(), r.width, r.height, r.cell, r.lines.size() + r.smooth.size());
        a.out[3].push_back(Value::text(b));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "One of about fifty patterns and tilings as centre lines over a rectangle Width by Height on Plane (Pattern Library): frets and scrolls (key, round key, cloud, running scroll), waves and scales, weaves, grids, stars, the Archimedean, 2-uniform and pentagon tilings, Penrose, deformed (Escher-like) tiles, the 17 wallpaper groups with a Motif, Voronoi, pebbles, cracked ice, maze, veins and growth, or Custom (a Motif laid out by Rule). Each built by its own construction steps (Steps says them). Cell is one repeat (0: the scale's, 2.5 mm at Jewelry, 0.5 m at Architecture); a repeating pattern fits a whole number across the width. Tiles: the closed regions. Make bars with tracery.cut, solids with tracery.solid, bend onto a surface with tracery.map"));
    return k;
}

// ---------------------------------------------------------------- texture.surface

std::optional<GrayImage> textureImage(const std::string& name, int seed, std::string& error)
{
    if (auto t = tx::texturePicture(name.empty() ? "Hammered" : name, 256, seed)) return t;
    if (auto b = st::builtinPicture(name)) return b;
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

std::unique_ptr<ON_Brep> brepFrom(const ON_Geometry* g)
{
    if (!g) return nullptr;
    if (const auto* b = ON_Brep::Cast(g)) return std::make_unique<ON_Brep>(*b);
    if (const auto* e = ON_Extrusion::Cast(g)) return std::unique_ptr<ON_Brep>(e->BrepForm());
    if (const auto* s = ON_Surface::Cast(g)) return std::unique_ptr<ON_Brep>(s->BrepForm());
    return nullptr;
}

NodeKind textureKind()
{
    NodeKind k = kind("texture.surface", "Surface Texture", kCat);
    k.group = "Ornament and Surface";  // the node library's sub-heading (card 66N-1's groups)
    k.inputs = {in("Surface", Type::Geometry), in("Texture", Type::Text, text("Hammered")), scalePort(), in("Depth", Type::Number, num(0)),
                in("Tile", Type::Number, num(0)),  in("Output", Type::Text, text("Mesh")),      in("Seed", Type::Integer, integer(1))};
    k.inputs[1].choices = [] { return listChoices(tx::textureNames()); };
    k.inputs[5].choices = [] { return listChoices({"Mesh", "Surface"}); };
    k.outputs = {out("Texture", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        auto b = brepFrom(g);
        if (!b) return error = tr("Surface: no surface or polysurface."), false;
        auto img = textureImage(words(a.in[1]), int(integerOf(a.in[6])), error);
        if (!img) return false;
        const sc::Scale& s = scaleOf(a, 2, diagonalOf(g));
        const double kk = sc::toModel(s, unitsOf(a));
        st::ReliefSettings set;
        set.depth = number(a.in[3]) > 0 ? number(a.in[3]) : s.made.reliefDepth * kk;
        // a texture repeats a few times across the scale's relief tile (finer than a relief)
        set.tile = number(a.in[4]) > 0 ? number(a.in[4]) : s.made.reliefTile * kk * 0.5;
        set.seam = st::Seamless::None;  // the textures repeat by themselves
        set.most = 160000;
        const bool surface = words(a.in[5]) == "Surface";
        for (int fi = 0; fi < b->m_F.Count(); ++fi) {
            std::shared_ptr<const ON_Surface> srf(b->m_F[fi].DuplicateSurface());
            const auto map = st::SheetMap::fit(srf, st::sheetFlipped(*b, fi));
            // card 58G: far too many tiles (millimetres over metres) refused, not run out of memory
            if (std::string many = st::reliefTooMany(map, set); !many.empty()) return error = many, false;
            if (surface) {
                if (auto s2 = st::reliefSurface(map, *img, set)) a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(s2.release())));
            } else if (auto m = st::reliefMesh(map, *img, set)) {
                a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(m.release())));
            }
        }
        if (a.out[0].empty()) return error = tr("No texture could be made."), false;
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A surface texture over each face (Surface Texture): Hammered, Pitted, Nugget (rounded lumps), Triangles, Hexagons, Squares, Diamonds (faceted pyramids), RaisedPoints (sharp cones), or a picture file as a relief; each repeats seamlessly every Tile, standing Depth out (0: the scale's, 0.3 mm at Jewelry, 30 mm at Architecture). Seeded ones change with Seed. Output Mesh or Surface. The same code as Relief"));
    return k;
}

// ---------------------------------------------------------------- profile.basic

NodeKind profileKind()
{
    NodeKind k = kind("profile.basic", "Basic Profile", kCat);
    k.group = "Ornament and Surface";  // the node library's sub-heading (card 66N-1's groups)
    k.inputs = {in("Profile", Type::Text, text("HalfRound")), in("Width", Type::Number, num(0)), in("Height", Type::Number, num(0)),
                in("Plane", Type::Plane, plane(ON_xy_plane)), scalePort(), maybe(in("Rail", Type::Geometry))};
    k.inputs[0].choices = [] { return listChoices(tx::profileNames()); };
    k.outputs = {out("Profile", Type::Geometry), out("Solid", Type::Geometry), out("Area", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string name = words(a.in[0]);
        const ON_Curve* rail = curveOf(a.in[5]);
        const sc::Scale& s = scaleOf(a, 4, rail ? diagonalOf(rail) : std::max(number(a.in[1]), number(a.in[2])));
        const double kk = sc::toModel(s, unitsOf(a));
        const double W = number(a.in[1]) > 0 ? number(a.in[1]) : 4 * s.made.frame * kk;
        const double ratio = (name == "Round" || name == "Square" || name == "Diamond" || name == "Heart") ? 1.0 : name == "Oval" ? 0.6 : 0.65;
        const double H = number(a.in[2]) > 0 ? number(a.in[2]) : W * ratio;
        const double tol = tolerance(a.ctx);
        // the section's plane: given, or set on the rail's start (closed and flat: across along its axis, height outward;
        // else across level and the height up)
        ON_Plane pl = planeOf(a.in[3]);
        bool ring = false;
        if (rail) {
            const ON_3dPoint o = rail->PointAtStart();
            ON_3dVector t = rail->TangentAt(rail->Domain().Min());
            ON_Plane rp;
            if (rail->IsClosed() && rail->IsPlanar(&rp, tol)) {
                ON_3dVector n = rp.zaxis, outward = ON_CrossProduct(t, n);
                ON_3dPoint c = rp.origin;
                if (ON_BoundingBox bb; rail->GetTightBoundingBox(bb)) c = bb.Center();
                if (outward * (o - c) < 0) outward = -outward;
                pl = ON_Plane(o, n, outward);
                ring = true;
            } else {
                ON_3dVector side = ON_CrossProduct(ON_3dVector::ZAxis, t);
                if (!side.Unitize()) side = ON_3dVector::XAxis;
                ON_3dVector up = ON_CrossProduct(t, side);
                if (!up.Unitize()) up = ON_3dVector::ZAxis;
                pl = ON_Plane(o, side, up);
            }
        }
        auto prof = tx::basicProfile(name, W, H, pl);
        if (!prof) return error = tr("Profile: one of the list, Width and Height above 0."), false;
        double area = 0;
        {
            Measured mm;
            if (enclosedArea(*prof, std::max(tol, 1e-9), mm)) area = std::abs(mm.value);
        }
        if (rail) {
            auto sw = sweep1(*rail, {prof.get()}, SweepFrame::Roadlike, ring && rail->IsClosed(), ring ? pl.xaxis : ON_3dVector::ZAxis, tol);
            if (!sw.brep) return error = sw.error.empty() ? tr("The section could not be swept along the rail.") : sw.error, false;
            std::unique_ptr<ON_Brep> solid = std::move(sw.brep);
            if (!solid->IsSolid())
                if (auto cap = capPlanarHoles(*solid, tol); cap.brep) solid = std::move(cap.brep);
            a.out[1].push_back(geometry(std::unique_ptr<ON_Geometry>(solid.release())));
        }
        a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(prof.release())));
        a.out[2].push_back(Value::number(area));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A basic section for sweeps (Basic Profile): Round, Oval, Square, Rounded, HalfRound (D), Comfort, Drum, Knife, Bevel, Diamond, Trapezoid, Heart, Egg, Ogee or Channel, Width across and Height up (0: the scale's, 2.4 mm at Jewelry, 0.24 m at Architecture), standing on Plane's x axis. With a Rail it is set on the rail's start and swept into Solid: round a closed flat rail (a ring, a bangle) across along its axis and up outward, along an open one (a handrail, a moulding) level and upright"));
    return k;
}

[[maybe_unused]] const bool kAdded = addKindSource([] { return std::vector<NodeKind>{patternKind(), textureKind(), profileKind()}; });

}  // namespace
}  // namespace dn::nodes::kindlib
