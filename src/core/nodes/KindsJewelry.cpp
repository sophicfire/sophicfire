// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66B (docs/commands/batch66_jewelry_language.md "66B"): jewelry as nodes, category "Jewelry" (首饰). The whole
// piece (JewelryPiece's builder, core/JewelryPiece.h) with each group of parts its own output, and batch 18's eleven
// commands, so variants are made parametrically: a list of ring sizes or centre stones into one node gives one piece a
// value (laid side by side by Spacing). Lengths typed in millimetres; geometry in the model's unit.
//
//   jewelry.piece        Type, Style, RingSize, Centre, Metal, Values, Spacing -> Band, Body, Setting, Stones, Decoration,
//                        Fittings, All, Description, Grams, Carats, Fit
//   jewelry.ring_size    Standard, Size, Plane -> Circle, Diameter, Circumference
//   jewelry.ring_shank   Circle, Profile, Width, Thickness, TopWidth, TopThickness -> Shank
//   jewelry.gem          Cut, Width, Length, Plane, Stone -> Gem, Carats
//   jewelry.gem_on_surface  Surface, Point, Cut, Width, Depth -> Gem
//   jewelry.gems_on_curve   Curve, Surface, Size, SizeTo, Gap, Count, Cut -> Gems
//   jewelry.pave         Surface, MinSize, MaxSize, Gap -> Gems
//   jewelry.prongs       Gems, Count, Diameter, Shape, Shared -> Prongs
//   jewelry.bezel        Gems, Thickness, Height, Lip -> Bezels
//   jewelry.gem_cutter   Gems, Clearance, Above, HoleRatio, Through -> Cutters
//   jewelry.gem_report   Gems -> Report, Count, Carats
//   jewelry.metal_weight Solids, Metal -> Grams, Volume
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/CountLimit.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/Jewelry.h"
#include "core/JewelryPave.h"
#include "core/JewelryPiece.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {
namespace {

namespace jp = dn::jewelry::piece;
constexpr const char* kCat = "Jewelry";

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Jewelry"),      QT_TRANSLATE_NOOP("DNURBS", "Jewelry Piece"),  QT_TRANSLATE_NOOP("DNURBS", "Ring Size"),
    QT_TRANSLATE_NOOP("DNURBS", "Ring Shank"),   QT_TRANSLATE_NOOP("DNURBS", "Gem"),            QT_TRANSLATE_NOOP("DNURBS", "Gem On Surface"),
    QT_TRANSLATE_NOOP("DNURBS", "Gems On Curve"), QT_TRANSLATE_NOOP("DNURBS", "Pave"),          QT_TRANSLATE_NOOP("DNURBS", "Prongs"),
    QT_TRANSLATE_NOOP("DNURBS", "Bezel"),        QT_TRANSLATE_NOOP("DNURBS", "Gem Cutter"),     QT_TRANSLATE_NOOP("DNURBS", "Gem Report"),
    QT_TRANSLATE_NOOP("DNURBS", "Metal Weight"), QT_TRANSLATE_NOOP("DNURBS", "Type"),           QT_TRANSLATE_NOOP("DNURBS", "RingSize"),
    QT_TRANSLATE_NOOP("DNURBS", "Metal"),        QT_TRANSLATE_NOOP("DNURBS", "Values"),         QT_TRANSLATE_NOOP("DNURBS", "Spacing"),
    QT_TRANSLATE_NOOP("DNURBS", "Band"),         QT_TRANSLATE_NOOP("DNURBS", "Body"),           QT_TRANSLATE_NOOP("DNURBS", "Setting"),
    QT_TRANSLATE_NOOP("DNURBS", "Stones"),       QT_TRANSLATE_NOOP("DNURBS", "Decoration"),     QT_TRANSLATE_NOOP("DNURBS", "Fittings"),
    QT_TRANSLATE_NOOP("DNURBS", "All"),          QT_TRANSLATE_NOOP("DNURBS", "Description"),    QT_TRANSLATE_NOOP("DNURBS", "Grams"),
    QT_TRANSLATE_NOOP("DNURBS", "Carats"),       QT_TRANSLATE_NOOP("DNURBS", "Fit"),            QT_TRANSLATE_NOOP("DNURBS", "Standard"),
    QT_TRANSLATE_NOOP("DNURBS", "Circle"),       QT_TRANSLATE_NOOP("DNURBS", "Circumference"),  QT_TRANSLATE_NOOP("DNURBS", "Profile"),
    QT_TRANSLATE_NOOP("DNURBS", "Thickness"),    QT_TRANSLATE_NOOP("DNURBS", "TopWidth"),       QT_TRANSLATE_NOOP("DNURBS", "TopThickness"),
    QT_TRANSLATE_NOOP("DNURBS", "Shank"),        QT_TRANSLATE_NOOP("DNURBS", "Cut"),            QT_TRANSLATE_NOOP("DNURBS", "Stone"),
    QT_TRANSLATE_NOOP("DNURBS", "Depth"),        QT_TRANSLATE_NOOP("DNURBS", "Gems"),           QT_TRANSLATE_NOOP("DNURBS", "Shared"),
    QT_TRANSLATE_NOOP("DNURBS", "Bezels"),       QT_TRANSLATE_NOOP("DNURBS", "Lip"),            QT_TRANSLATE_NOOP("DNURBS", "Above"),
    QT_TRANSLATE_NOOP("DNURBS", "HoleRatio"),    QT_TRANSLATE_NOOP("DNURBS", "Through"),        QT_TRANSLATE_NOOP("DNURBS", "Solids"),
    QT_TRANSLATE_NOOP("DNURBS", "Volume"),       QT_TRANSLATE_NOOP("DNURBS", "Prong"),
};

double mmOf(const RunArgs& a)
{
    return ON::UnitScale(ON::LengthUnitSystem::Millimeters, a.ctx.model ? a.ctx.model->units() : ON::LengthUnitSystem::Millimeters);
}

std::vector<std::pair<std::string, std::string>> listChoices(const std::vector<std::string>& words)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (const std::string& w : words) out.push_back({w, w});
    return out;
}

std::vector<std::string> cutNames()
{
    std::vector<std::string> out;
    for (GemCut c : allGemCuts()) out.push_back(gemCutName(c));
    return out;
}

std::vector<GemInfo> gemsOf(const Data& d)
{
    std::vector<GemInfo> out;
    for (const Value& v : d)
        if (const ON_Geometry* g = geometryOf(v))
            if (auto gi = gemOf(*g)) out.push_back(*gi);
    return out;
}

// ---------------------------------------------------------------- jewelry.piece

NodeKind pieceKind()
{
    NodeKind k = kind("jewelry.piece", "Jewelry Piece", kCat);
    k.group = "Whole Pieces";  // card 66N-1: the library's sub-group
    k.inputs = {in("Type", Type::Text, text("solitaire")), in("Style", Type::Text, text("")), in("RingSize", Type::Text, text("")),
                in("Centre", Type::Number, num(0)),     in("Metal", Type::Text, text("")), in("Values", Type::Text, text("")),
                in("Spacing", Type::Number, num(0))};
    k.inputs[0].choices = [] { return listChoices(jp::typeIds()); };
    k.inputs[1].choices = [] {
        std::vector<std::string> s = {""};
        for (const std::string& id : dn::jewelry::idsOfKind("style")) s.push_back(id);
        return listChoices(s);
    };
    k.outputs = {out("Band", Type::Geometry),       out("Body", Type::Geometry),        out("Setting", Type::Geometry),
                 out("Stones", Type::Geometry),     out("Decoration", Type::Geometry),  out("Fittings", Type::Geometry),
                 out("All", Type::Geometry),        out("Description", Type::Text),     out("Grams", Type::Number),
                 out("Carats", Type::Number),       out("Fit", Type::Text)};
    for (size_t i = 0; i < 7; ++i) k.outputs[i].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        jp::Params p;
        p.type = words(a.in[0]);
        p.style = words(a.in[1]);
        if (const std::string rs = words(a.in[2]); !rs.empty()) p.values["ring_size"] = rs;
        if (number(a.in[3]) > 0) {
            char buf[32];
            std::snprintf(buf, sizeof buf, "%.4g", number(a.in[3]));
            p.values["centre"] = buf;
        }
        if (const std::string m = words(a.in[4]); !m.empty()) p.values["metal"] = m;
        // Values: "BandWidth=2.4 Accent=2" (any of the type's values).
        {
            const std::string v = words(a.in[5]);
            size_t s = 0;
            while (s < v.size()) {
                while (s < v.size() && (v[s] == ' ' || v[s] == ',' || v[s] == ';')) ++s;
                size_t e = s;
                while (e < v.size() && v[e] != ' ' && v[e] != ',' && v[e] != ';') ++e;
                const std::string w = v.substr(s, e - s);
                if (const size_t eq = w.find('='); eq != std::string::npos && eq > 0) p.values[jp::keyOf(w.substr(0, eq))] = w.substr(eq + 1);
                s = e;
            }
        }
        jp::Built b;
        std::string why;
        if (!jp::build(p, b, why)) return error = why, false;
        const double mm = mmOf(a);
        const ON_Xform xf = ON_Xform::TranslationTransformation(ON_3dVector(number(a.in[6]) * a.item, 0, 0)) * ON_Xform::DiagonalTransformation(mm);
        for (size_t i = 0; i < b.piece.parts.size(); ++i) {
            const auto& part = b.piece.parts[i];
            if (!part.geometry) continue;
            std::unique_ptr<ON_Geometry> g(part.geometry->Duplicate());
            g->Transform(xf);
            Value v = geometry(std::move(g));
            const std::string& grp = i < b.groupOf.size() ? b.groupOf[i] : std::string("Decoration");
            const auto& names = jp::groupNames();
            const size_t at = size_t(std::find(names.begin(), names.end(), grp) - names.begin());
            if (at < 6) a.out[at].push_back(v);
            a.out[6].push_back(v);
        }
        a.out[7].push_back(Value::text(b.description));
        a.out[8].push_back(Value::number(b.weight.grams));
        a.out[9].push_back(Value::number(b.weight.carats));
        a.out[10].push_back(Value::text(b.fit.text()));
        for (const auto& n : b.piece.notes) a.warnings.push_back(n);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A whole piece of jewelry in one step (JewelryPiece): Type (solitaire, three-stone, halo, eternity, plain-band, signet, cluster, crossover, split-shank, tension, solitaire-pendant, halo-pendant, tag, enhancer, stud, drop, hoop, ear-cuff, bangle, open-cuff, wide-cuff, tennis, brooch, collar ...), a jewelry Style laid over it, RingSize (US:7, EU:54 or a diameter), Centre (mm; 0: the type's), Metal, and any of the type's other values (\"BandWidth=2.4 Accent=2\"). Each group of parts is its own output; a list of ring sizes or centres gives one piece each, Spacing mm apart along x"));
    return k;
}

// ---------------------------------------------------------------- batch 18's commands

NodeKind ringSizeKind()
{
    NodeKind k = kind("jewelry.ring_size", "Ring Size", kCat);
    k.group = "Rings and Sizes";  // card 66N-1: the library's sub-group
    k.inputs = {in("Standard", Type::Text, text("US")), in("Size", Type::Text, text("7")),
                in("Plane", Type::Plane, plane(ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis)))};
    k.inputs[0].choices = [] {
        std::vector<std::string> s;
        for (const auto& st : ringSizeStandards()) s.push_back(st.id);
        return listChoices(s);
    };
    k.outputs = {out("Circle", Type::Geometry), out("Diameter", Type::Number), out("Circumference", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        auto e = ringSize(words(a.in[0]), words(a.in[1]));
        if (!e) return error = tr("No ring size %1 in the %2 standard.", words(a.in[1]), words(a.in[0])), false;
        const double mm = mmOf(a);
        a.out[0].push_back(geometry(std::make_unique<ON_ArcCurve>(ON_Circle(planeOf(a.in[2]), 0.5 * e->diameter * mm))));
        a.out[1].push_back(Value::number(e->diameter));
        a.out[2].push_back(Value::number(e->circumference));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A ring size (RingSize): the inside circle of Size in a Standard (US, EU, UK, JP, HK, CN), on Plane (its normal along the finger, its y axis the ring's top); Diameter and Circumference in mm"));
    return k;
}

NodeKind ringShankKind()
{
    NodeKind k = kind("jewelry.ring_shank", "Ring Shank", kCat);
    k.group = "Rings and Sizes";  // card 66N-1: the library's sub-group
    k.inputs = {in("Circle", Type::Geometry), in("Profile", Type::Text, text("D")), in("Width", Type::Number, num(3)), in("Thickness", Type::Number, num(1.8)),
                in("TopWidth", Type::Number, num(0)), in("TopThickness", Type::Number, num(0))};
    k.inputs[1].choices = [] { return listChoices({"D", "Flat", "Round", "Knife", "Square"}); };
    k.outputs = {out("Shank", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c = curveOf(a.in[0]);
        ON_Arc arc;
        if (!c || !c->IsArc(nullptr, &arc, 1e-6) || !arc.IsCircle()) return error = tr("Circle: not a circle (RingSize's inner circle)."), false;
        ShankSpec sp;
        auto prof = shankProfileNamed(words(a.in[1]));
        if (!prof) return error = tr("Profile is D, Flat, Round, Knife or Square."), false;
        sp.profile = *prof;
        sp.width = number(a.in[2]), sp.thickness = number(a.in[3]), sp.topWidth = number(a.in[4]), sp.topThickness = number(a.in[5]);
        std::string why;
        auto b = ringShank(ON_Circle(arc.Plane(), arc.Radius()), sp, mmOf(a), nullptr, nullptr, why);
        if (!b) return error = why, false;
        a.out[0].push_back(geometry(std::move(b)));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A ring's shank (RingShank) round Circle (its normal along the finger, its y axis the top): Profile D, Flat, Round, Knife or Square, Width and Thickness in mm at the bottom, TopWidth and TopThickness at the top (0: the same)"));
    return k;
}

NodeKind gemKind()
{
    NodeKind k = kind("jewelry.gem", "Gem", kCat);
    k.group = "Gem Tools";  // card 66N-1: the library's sub-group
    k.inputs = {in("Cut", Type::Text, text("Round")), in("Width", Type::Number, num(6.5)), in("Length", Type::Number, num(0)),
                in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Stone", Type::Text, text("Diamond"))};
    k.inputs[0].choices = [] { return listChoices(cutNames()); };
    k.outputs = {out("Gem", Type::Geometry), out("Carats", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        auto cut = gemCutNamed(words(a.in[0]));
        if (!cut) return error = tr("Cut: no such cut."), false;
        if (!(number(a.in[1]) > 0)) return error = tr("Width must be above 0."), false;
        GemSpec g = standardGem(*cut, number(a.in[1]), number(a.in[2]));
        g.material = words(a.in[4]);
        auto b = gemBrep(g, planeOf(a.in[3]), mmOf(a));
        if (!b) return error = tr("The gem could not be made."), false;
        a.out[0].push_back(geometry(std::move(b)));
        a.out[1].push_back(Value::number(gemCarats(g)));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A faceted gem (Gem): Cut (12 cuts at their standard proportions), Width and Length in mm (Length 0: the cut's usual ratio), its girdle's middle on Plane with the table up its z; Carats by its Stone's density"));
    return k;
}

NodeKind gemOnSurfaceKind()
{
    NodeKind k = kind("jewelry.gem_on_surface", "Gem On Surface", kCat);
    k.group = "Gem Tools";  // card 66N-1: the library's sub-group
    k.inputs = {in("Surface", Type::Geometry), in("Point", Type::Point, point(0, 0, 0)), in("Cut", Type::Text, text("Round")), in("Width", Type::Number, num(1.5)),
                in("Depth", Type::Number, num(0))};
    k.inputs[2].choices = [] { return listChoices(cutNames()); };
    k.outputs = {out("Gem", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* s = geometryOf(a.in[0]);
        auto cut = gemCutNamed(words(a.in[2]));
        if (!s || !cut) return error = tr("Surface and Cut are needed."), false;
        ON_3dPoint at;
        ON_3dVector n;
        if (!surfaceFrameAt(*s, pointOf(a.in[1]), at, n)) return error = tr("Surface: not a surface, polysurface, mesh or SubD."), false;
        const double mm = mmOf(a);
        GemSpec g = standardGem(*cut, number(a.in[3]));
        auto b = gemBrep(g, gemFrameAt(at, n, ON_3dVector::UnsetVector, number(a.in[4]) * mm), mm);
        if (!b) return error = tr("The gem could not be made."), false;
        a.out[0].push_back(geometry(std::move(b)));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A gem standing on a surface (GemOnSurface) at the point nearest Point, its table along the surface's normal, its girdle Depth mm below the surface"));
    return k;
}

NodeKind gemsOnCurveKind()
{
    NodeKind k = kind("jewelry.gems_on_curve", "Gems On Curve", kCat);
    k.group = "Gem Tools";  // card 66N-1: the library's sub-group
    k.inputs = {in("Curve", Type::Geometry), maybe(in("Surface", Type::Geometry)), in("Size", Type::Number, num(1.5)), in("SizeTo", Type::Number, num(0)),
                in("Gap", Type::Number, num(0.2)), in("Count", Type::Integer, integer(0)), in("Cut", Type::Text, text("Round"))};
    k.inputs[6].choices = [] { return listChoices(cutNames()); };
    k.outputs = {out("Gems", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c = curveOf(a.in[0]);
        auto cut = gemCutNamed(words(a.in[6]));
        if (!c || !cut) return error = tr("Curve and Cut are needed."), false;
        const double mm = mmOf(a);
        const double length = arcLength(*c, c->Domain().Min(), c->Domain().Max());
        const GemSpec g = standardGem(*cut, number(a.in[2]));
        const double sizeTo = number(a.in[3]) > 0 ? number(a.in[3]) : g.width;
        // Card 77H: the count is estimated first and refused past the limit Pave keeps (2 mm gems along a 10 m circle in
        // a metre model asked for 25000 and closed the app's MCP connection).
        {
            const double smallest = std::min(g.width, sizeTo) + std::max(0.0, number(a.in[4]));
            const double estimate = integerOf(a.in[5]) > 0 ? double(integerOf(a.in[5])) : smallest > 0 && mm > 0 ? length / (smallest * mm) : 0;
            if (const std::string too = tooMany(estimate, "gems"); !too.empty()) return error = too, false;
        }
        const CurveLayout lay = layoutOnCurve(length, c->IsClosed(), g.width, sizeTo, number(a.in[4]), int(integerOf(a.in[5])), mm);
        if (lay.at.empty()) return error = tr("Not even one gem fits on the curve."), false;
        const std::vector<double> ts = parametersAtLengths(*c, lay.at);
        const ON_Geometry* s = geometryOf(a.in[1]);
        for (size_t i = 0; i < ts.size() && i < lay.sizes.size(); ++i) {
            ON_3dPoint at = c->PointAt(ts[i]);
            ON_3dVector n = ON_3dVector::ZAxis;
            if (s) {
                ON_3dPoint q;
                ON_3dVector m;
                if (surfaceFrameAt(*s, at, q, m)) at = q, n = m;
            }
            GemSpec gi = g;
            const double ratio = g.width > 0 ? g.length / g.width : 1;
            gi.width = lay.sizes[i], gi.length = lay.sizes[i] * ratio;
            if (auto b = gemBrep(gi, gemFrameAt(at, n, c->TangentAt(ts[i]), 0), mm)) a.out[0].push_back(geometry(std::move(b)));
        }
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Gems in a row along a curve (GemsOnCurve): Size mm, growing to SizeTo along it (0: the same), Gap mm apart, Count of them (0: as many as fit; a closed curve all round), standing on Surface when given (else up the z axis)"));
    return k;
}

NodeKind paveKind()
{
    NodeKind k = kind("jewelry.pave", "Pave", kCat);
    k.group = "Gem Tools";  // card 66N-1: the library's sub-group
    k.inputs = {in("Surface", Type::Geometry), in("MinSize", Type::Number, num(1.0)), in("MaxSize", Type::Number, num(1.5)), in("Gap", Type::Number, num(0.2))};
    k.outputs = {out("Gems", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        std::shared_ptr<const ON_Brep> keep;
        const ON_Brep* b = brepOf(a.in[0], keep);
        if (!b || b->m_F.Count() < 1) return error = tr("Surface: not a surface or polysurface."), false;
        PaveSettings ps;
        ps.minSize = number(a.in[1]), ps.maxSize = number(a.in[2]), ps.gap = number(a.in[3]);
        if (ps.minSize > ps.maxSize) std::swap(ps.minSize, ps.maxSize);
        const double mm = mmOf(a);
        std::string why;
        for (int f = 0; f < b->m_F.Count(); ++f)
            for (const PaveGem& g : paveFace(b->m_F[f], nullptr, ps, mm, &why)) {
                GemSpec spec = standardGem(GemCut::Round, g.size);
                if (auto gb = gemBrep(spec, gemFrameAt(g.at, g.normal, ON_3dVector::UnsetVector, 0), mm)) a.out[0].push_back(geometry(std::move(gb)));
            }
        if (a.out[0].empty()) return error = why.empty() ? tr("No gem fits.") : why, false;
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Round gems packed over a surface's faces (Pave): MaxSize mm hexagonally, relaxed apart, the room left filled down to MinSize, Gap mm apart"));
    return k;
}

NodeKind prongsKind()
{
    NodeKind k = kind("jewelry.prongs", "Prongs", kCat);
    k.group = "Stone Settings";  // card 66N-1: the library's sub-group
    k.inputs = {whole("Gems", Type::Geometry), in("Count", Type::Integer, integer(4)), in("Diameter", Type::Number, num(0.7)), in("Shape", Type::Text, text("Round")),
                in("Shared", Type::Boolean, boolean(false))};
    k.inputs[3].choices = [] { return listChoices({"Round", "Claw", "V"}); };
    k.outputs = {out("Prongs", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const std::vector<GemInfo> gems = gemsOf(a.in[0]);
        if (gems.empty()) return error = tr("Gems: no gem (Gem, GemsOnCurve, Pave make them)."), false;
        ProngSettings ps;
        ps.count = int(integerOf(a.in[1]));
        ps.diameter = number(a.in[2]);
        if (auto s = prongShapeNamed(words(a.in[3]))) ps.shape = *s;
        ps.shared = yes(a.in[4]);
        const double mm = mmOf(a);
        for (const Prong& p : prongLayout(gems, ps))
            if (auto b = prongSolid(p, ps, mm)) a.out[0].push_back(geometry(std::move(b)));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Claws holding gems (Prongs): Count a gem, Diameter mm, Shape Round, Claw or V; Shared: neighbouring gems share claws (pavé)"));
    return k;
}

NodeKind bezelKind()
{
    NodeKind k = kind("jewelry.bezel", "Bezel", kCat);
    k.group = "Stone Settings";  // card 66N-1: the library's sub-group
    k.inputs = {whole("Gems", Type::Geometry), in("Thickness", Type::Number, num(0.5)), in("Height", Type::Number, num(0)), in("Lip", Type::Number, num(0.2))};
    k.outputs = {out("Bezels", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const std::vector<GemInfo> gems = gemsOf(a.in[0]);
        if (gems.empty()) return error = tr("Gems: no gem (Gem, GemsOnCurve, Pave make them)."), false;
        BezelSettings bs;
        bs.thickness = number(a.in[1]), bs.height = number(a.in[2]), bs.lip = number(a.in[3]);
        for (const GemInfo& g : gems)
            if (auto b = bezelSolid(g, bs)) a.out[0].push_back(geometry(std::move(b)));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A rim of metal round each gem (Bezel): Thickness mm, from Height mm below its top (0: halfway down the pavilion) to over the crown, its top edge leaning in Lip mm"));
    return k;
}

NodeKind gemCutterKind()
{
    NodeKind k = kind("jewelry.gem_cutter", "Gem Cutter", kCat);
    k.group = "Seats and Grooves";  // card 66N-1: the library's sub-group
    k.inputs = {whole("Gems", Type::Geometry), in("Clearance", Type::Number, num(0.05)), in("Above", Type::Number, num(1.0)), in("HoleRatio", Type::Number, num(0.5)),
                in("Through", Type::Number, num(3.0))};
    k.outputs = {out("Cutters", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const std::vector<GemInfo> gems = gemsOf(a.in[0]);
        if (gems.empty()) return error = tr("Gems: no gem (Gem, GemsOnCurve, Pave make them)."), false;
        CutterSpec cs;
        cs.clearance = number(a.in[1]), cs.above = number(a.in[2]), cs.holeRatio = number(a.in[3]), cs.throughDepth = number(a.in[4]);
        for (const GemInfo& g : gems)
            if (auto b = gemCutter(g, cs)) a.out[0].push_back(geometry(std::move(b)));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "What to cut from the metal for each gem (GemCutter): its girdle grown by Clearance mm from Above mm over the table, a seat down the pavilion, a hole of HoleRatio of the girdle Through mm below the culet"));
    return k;
}

NodeKind gemReportKind()
{
    NodeKind k = kind("jewelry.gem_report", "Gem Report", kCat);
    k.group = "Weights and Reports";  // card 66N-1: the library's sub-group
    k.inputs = {whole("Gems", Type::Geometry)};
    k.outputs = {out("Report", Type::Text), out("Count", Type::Integer), out("Carats", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        std::vector<GemSpec> specs;
        for (const GemInfo& g : gemsOf(a.in[0])) specs.push_back(g.spec);
        if (specs.empty()) return error = tr("Gems: no gem."), false;
        const auto rows = gemReport(specs);
        double ct = 0;
        for (const auto& r : rows) ct += r.caratsTotal;
        a.out[0].push_back(Value::text(gemReportText(rows)));
        a.out[1].push_back(Value::integer((long long)specs.size()));
        a.out[2].push_back(Value::number(ct));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The gems counted by cut, size and stone with their carats (GemReport)"));
    return k;
}

NodeKind metalWeightKind()
{
    NodeKind k = kind("jewelry.metal_weight", "Metal Weight", kCat);
    k.group = "Weights and Reports";  // card 66N-1: the library's sub-group
    k.inputs = {whole("Solids", Type::Geometry), in("Metal", Type::Text, text("18KY"))};
    k.inputs[1].choices = [] {
        std::vector<std::string> s;
        for (const Density& d : metalDensities()) s.push_back(d.id);
        return listChoices(s);
    };
    k.outputs = {out("Grams", Type::Number), out("Volume", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const Density* d = findDensity(metalDensities(), words(a.in[1]));
        if (!d) return error = tr("Metal: no such metal."), false;
        const double mm = mmOf(a);
        double vol = 0;
        for (const Value& v : a.in[0])
            if (const ON_Geometry* g = geometryOf(v)) {
                if (gemOf(*g)) continue;
                std::unique_ptr<ON_Brep> own;
                const ON_Brep* b = ON_Brep::Cast(g);
                if (!b)
                    if (const auto* e = ON_Extrusion::Cast(g)) own.reset(e->BrepForm()), b = own.get();
                if (b && b->IsSolid()) vol += std::fabs(brepVolume(*b).value) / (mm * mm * mm);
            }
        if (!(vol > 0)) return error = tr("Solids: no closed solid (gems are left out)."), false;
        a.out[0].push_back(Value::number(vol / 1000.0 * d->density));
        a.out[1].push_back(Value::number(vol));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The weight in grams of closed solids in a Metal (MetalWeight), gems left out; Volume in cubic mm"));
    return k;
}

[[maybe_unused]] const bool kAdded = addKindSource([] {
    return std::vector<NodeKind>{pieceKind(),     ringSizeKind(), ringShankKind(), gemKind(),       gemOnSurfaceKind(), gemsOnCurveKind(),
                                 paveKind(),      prongsKind(),   bezelKind(),     gemCutterKind(), gemReportKind(),    metalWeightKind()};
});

}  // namespace
}  // namespace dn::nodes::kindlib
