// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66F (docs/commands/batch66_jewelry_language.md, "66F"): chain, clasp and lettering nodes (core/ChainPieces.h,
// core/Clasps.h, core/Lettering.h). Like card 66N-1's a Scale input gives only the defaults (a number left at 0 takes
// the scale's, in the model's unit); the method never changes.
//
// Jewelry (首饰), sub-group Line Parts (线条件):
//   chain.whole   Curve, Scale, Link, Width, Length, Clasp, Open -> Chain, Clasp Parts, Count, Clashes, Least Bend
//   clasp         Plane, Scale, Type, Chain Width, Wire, Size, Open -> Clasp, Mate, Length, Sizes, Fits
// Jewelry, Lettering (文字):
//   name.pendant  Text, Outlines, Scale, Hand, Backing, Height, Stroke, Thickness, Loops -> Pendant, Outlines, Problems, Thinnest, Pieces, Loop Points
//   name.ring     Text, Outlines, Scale, Hand, Side, Mode, Inner, Width, Height -> Ring, Loose Letters, Problems, Thinnest
//   stroke.check  Outlines, Scale, Least Stroke, Least Counter, Least Gap, One Piece -> Problems, Spots, Thinnest, Pieces
#include <cmath>
#include <cstdio>

#include "core/ChainPieces.h"
#include "core/Clasps.h"
#include "core/Lettering.h"
#include "core/ScaleToolsDoc.h"
#include "core/Scales.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {
namespace {

namespace sc = dn::scales;
namespace st = dn::scaletools;
namespace jn = dn::jewelnodes;
namespace cp = dn::chainpieces;
namespace cl = dn::clasps;
namespace lt = dn::lettering;

constexpr const char* kJewelry = "Jewelry";
constexpr const char* kLines = "Line Parts";
constexpr const char* kLettering = "Lettering";

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Lettering"),     QT_TRANSLATE_NOOP("DNURBS", "Whole Chain"),  QT_TRANSLATE_NOOP("DNURBS", "Clasp"),
    QT_TRANSLATE_NOOP("DNURBS", "Name Pendant"),  QT_TRANSLATE_NOOP("DNURBS", "Name Ring"),    QT_TRANSLATE_NOOP("DNURBS", "Stroke Check"),
    QT_TRANSLATE_NOOP("DNURBS", "Clasp Parts"),   QT_TRANSLATE_NOOP("DNURBS", "Clashes"),      QT_TRANSLATE_NOOP("DNURBS", "Least Bend"),
    QT_TRANSLATE_NOOP("DNURBS", "Chain Width"),   QT_TRANSLATE_NOOP("DNURBS", "Mate"),         QT_TRANSLATE_NOOP("DNURBS", "Sizes"),
    QT_TRANSLATE_NOOP("DNURBS", "Fits"),          QT_TRANSLATE_NOOP("DNURBS", "Outlines"),     QT_TRANSLATE_NOOP("DNURBS", "Hand"),
    QT_TRANSLATE_NOOP("DNURBS", "Backing"),       QT_TRANSLATE_NOOP("DNURBS", "Stroke"),       QT_TRANSLATE_NOOP("DNURBS", "Loops"),
    QT_TRANSLATE_NOOP("DNURBS", "Pendant"),       QT_TRANSLATE_NOOP("DNURBS", "Problems"),     QT_TRANSLATE_NOOP("DNURBS", "Thinnest"),
    QT_TRANSLATE_NOOP("DNURBS", "Pieces"),        QT_TRANSLATE_NOOP("DNURBS", "Loop Points"),  QT_TRANSLATE_NOOP("DNURBS", "Side"),
    QT_TRANSLATE_NOOP("DNURBS", "Ring"),          QT_TRANSLATE_NOOP("DNURBS", "Loose Letters"), QT_TRANSLATE_NOOP("DNURBS", "Least Stroke"),
    QT_TRANSLATE_NOOP("DNURBS", "Least Counter"), QT_TRANSLATE_NOOP("DNURBS", "Least Gap"),    QT_TRANSLATE_NOOP("DNURBS", "One Piece"),
    QT_TRANSLATE_NOOP("DNURBS", "Spots"),          QT_TRANSLATE_NOOP("DNURBS", "Inner"),        QT_TRANSLATE_NOOP("DNURBS", "Open"),
};

ON::LengthUnitSystem unitsOf(const RunArgs& a) { return a.ctx.model ? a.ctx.model->units() : ON::LengthUnitSystem::Millimeters; }

std::vector<std::pair<std::string, std::string>> listOf(const std::vector<std::string>& words)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (const std::string& w : words) out.push_back({w, w});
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
Port choicePort(const char* name, const std::vector<std::string>& (*names)(), const char* def)
{
    Port p = in(name, Type::Text, text(def));
    p.choices = [names] { return listOf(names()); };
    return p;
}
Port wordsPort(const char* name, std::vector<std::string> values, const char* def)
{
    Port p = in(name, Type::Text, text(def));
    p.choices = [values] { return listOf(values); };
    return p;
}
const sc::Scale& scaleFor(const RunArgs& a, size_t input, double diag) { return st::resolveScale(words(a.in[input]), diag, unitsOf(a)); }
double kFor(const RunArgs& a, const sc::Scale& s) { return sc::toModel(s, unitsOf(a)); }
double orDefault(const Data& d, double def)
{
    const double v = number(d);
    return v > 0 ? v : def;
}
std::vector<const ON_Curve*> curvesOf(const Data& d)
{
    std::vector<const ON_Curve*> out;
    for (const Value& v : d)
        if (const auto* c = ON_Curve::Cast(geometryOf(v))) out.push_back(c);
    return out;
}

// ---------------------------------------------------------------- chain.whole

NodeKind chainWholeKind()
{
    NodeKind k = kind("chain.whole", "Whole Chain", kJewelry);
    k.group = kLines;
    k.inputs = {maybe(in("Curve", Type::Geometry)), scalePort(), choicePort("Link", jn::linkKindNames, "Cable"), in("Width", Type::Number, num(0)),
                in("Length", Type::Number, num(0)), choicePort("Clasp", cp::claspChoices, "Lobster"), in("Open", Type::Boolean, boolean(false))};
    k.outputs = {out("Chain", Type::Geometry), out("Clasp Parts", Type::Geometry), out("Count", Type::Integer), out("Clashes", Type::Point), out("Least Bend", Type::Number)};
    k.outputs[0].list = k.outputs[1].list = k.outputs[3].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Curve* c = ON_Curve::Cast(geometryOf(a.in[0]));
        const double diag = c ? c->BoundingBox().Diagonal().Length() : number(a.in[4]) / ON_PI;
        const sc::Scale& s = scaleFor(a, 1, diag);
        const double kk = kFor(a, s);
        const cp::Defaults d = cp::defaultsFor(s, kk);
        cp::ChainBuild b;
        b.kind = jn::linkKindNamed(words(a.in[2])).value_or(jn::LinkKind::Cable);
        b.width = orDefault(a.in[3], d.chainWidth);
        b.open = yes(a.in[6]);
        b.minWall = std::max(s.minWall, 1e-9) * kk;
        b.tol = tolerance(a.ctx);
        const std::string claspWord = words(a.in[5]);
        if (claspWord != "None") b.clasp = cl::claspKindNamed(claspWord);
        std::unique_ptr<ON_Curve> own;
        if (!c) {
            own = cp::necklaceLoop(orDefault(a.in[4], d.chainLength), ON_xy_plane);
            c = own.get();
        } else if (!c->IsClosed()) {
            b.length = number(a.in[4]);
        }
        if (!c) return error = tr("No curve."), false;
        auto r = cp::buildChain(*c, b);
        if (!r.why.empty() || r.parts.empty()) return error = r.why.empty() ? tr("No chain.") : r.why, false;
        for (auto& p : r.parts) {
            if (!p.brep) continue;
            a.out[p.role == "link" || p.role == "cap" ? 0 : 1].push_back(geometry(std::unique_ptr<ON_Geometry>(p.brep.release())));
        }
        a.out[2].push_back(Value::integer(r.links));
        for (const auto& x : r.clashes) a.out[3].push_back(Value::point(x.at));
        a.out[4].push_back(Value::number(r.minBend));
        if (!r.clashes.empty()) a.warnings.push_back(tr("Links run into each other: %1", cp::clashText(r.clashes, r.minBend, "")));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A whole chain: Link links along Curve (none: a necklace loop Length long), Width across a link's outside, the count from the length, a closed curve's chain bridged by its Clasp (Lobster, SpringRing, Toggle, Box or None: endless), Open shows the clasp open. Clashes: where links run into each other on a tight bend; Least Bend: the tightest radius it lies round. Width 0 takes the scale's: a 2 mm necklace at Jewelry, a 60 mm bollard chain at Architecture"));
    return k;
}

// ---------------------------------------------------------------- clasp

NodeKind claspKind()
{
    NodeKind k = kind("clasp", "Clasp", kJewelry);
    k.group = kLines;
    k.inputs = {maybe(in("Plane", Type::Plane)), scalePort(), choicePort("Type", cl::claspKindNames, "Lobster"), in("Chain Width", Type::Number, num(0)),
                in("Wire", Type::Number, num(0)), in("Size", Type::Number, num(0)), in("Open", Type::Boolean, boolean(false))};
    k.outputs = {out("Clasp", Type::Geometry), out("Mate", Type::Geometry), out("Length", Type::Number), out("Sizes", Type::Text), out("Fits", Type::Boolean)};
    k.outputs[0].list = k.outputs[1].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const sc::Scale& s = scaleFor(a, 1, 4 * number(a.in[3]));
        const double kk = kFor(a, s);
        const cp::Defaults d = cp::defaultsFor(s, kk);
        cl::ClaspSet cs;
        cs.kind = cl::claspKindNamed(words(a.in[2])).value_or(cl::ClaspKind::Lobster);
        cs.chainWidth = orDefault(a.in[3], d.chainWidth);
        cs.wire = number(a.in[4]);
        cs.size = number(a.in[5]);
        cs.open = yes(a.in[6]);
        cs.minWall = std::max(s.minWall, 1e-9) * kk;
        cs.tol = tolerance(a.ctx);
        cl::Clasp c = cl::makeClasp(cs);
        if (!c.why.empty()) return error = c.why, false;
        if (!a.in[0].empty()) cp::placeClasp(c, planeOf(a.in[0]));
        for (auto& p : c.parts) a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(p.brep.release())));
        for (auto& p : c.mate) a.out[1].push_back(geometry(std::unique_ptr<ON_Geometry>(p.brep.release())));
        a.out[2].push_back(Value::number(c.length));
        std::string all = c.sizes;
        for (const auto& x : c.checks) all += "; " + x;
        a.out[3].push_back(Value::text(all));
        a.out[4].push_back(Value::boolean(c.fits));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A clasp sized by the chain it closes: Type Lobster (a claw with a sprung gate), SpringRing, Toggle (a ring and a T bar) or Box (a tongue that clicks into a box), Open or closed. Made from Plane's origin (where the one chain end's wire is) along its x to the Mate at Length (the other end's wire); jump rings included. Chain Width 0 takes the scale's"));
    return k;
}

// ---------------------------------------------------------------- lettering

std::vector<std::string> problemLines(const lt::StrokeCheck& c, const lt::Line* line, const std::string& u)
{
    std::vector<std::string> out;
    for (size_t i = 0; i < c.spots.size(); ++i) {
        lt::StrokeCheck one;
        one.spots = {c.spots[i]};
        out.push_back(lt::checkText(one, line, u, 1));
    }
    return out;
}

std::string unitWord(const RunArgs& a)
{
    switch (unitsOf(a)) {
    case ON::LengthUnitSystem::Meters: return "m";
    case ON::LengthUnitSystem::Centimeters: return "cm";
    case ON::LengthUnitSystem::Inches: return "in";
    default: return "mm";
    }
}

NodeKind namePendantKind()
{
    NodeKind k = kind("name.pendant", "Name Pendant", kJewelry);
    k.group = kLettering;
    k.inputs = {in("Text", Type::Text, text("Anna")), maybe(whole("Outlines", Type::Geometry)), scalePort(), choicePort("Hand", lt::handNames, "Script"),
                choicePort("Backing", lt::backingNames, "Joined"), in("Height", Type::Number, num(0)), in("Stroke", Type::Number, num(0)),
                in("Thickness", Type::Number, num(0)), in("Loops", Type::Boolean, boolean(true))};
    k.outputs = {out("Pendant", Type::Geometry), out("Outlines", Type::Geometry), out("Problems", Type::Text), out("Thinnest", Type::Number), out("Pieces", Type::Integer),
                 out("Loop Points", Type::Point)};
    k.outputs[0].list = k.outputs[1].list = k.outputs[2].list = k.outputs[5].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const sc::Scale& s = scaleFor(a, 2, 4 * number(a.in[5]));
        const double kk = kFor(a, s);
        const cp::Defaults d = cp::defaultsFor(s, kk);
        lt::PendantSet ps;
        ps.font.hand = lt::handNamed(words(a.in[3])).value_or(lt::Hand::Script);
        ps.font.height = orDefault(a.in[5], d.letterHeight);
        ps.font.stroke = number(a.in[6]);
        ps.backing = lt::backingNamed(words(a.in[4])).value_or(lt::Backing::Joined);
        ps.thickness = orDefault(a.in[7], d.letterThickness);
        ps.loops = a.in[8].empty() ? true : yes(a.in[8]);
        ps.limits.stroke = d.minStroke, ps.limits.counter = d.minCounter, ps.limits.gap = d.minGap;
        ps.tol = std::max(std::min(tolerance(a.ctx), ps.font.height / 400), 1e-9);  // card 77N: to the letters' own size, as the command
        const auto outlines = curvesOf(a.in[1]);
        auto r = lt::namePendant(words(a.in[0]), outlines, ps);
        if (!r.why.empty()) return error = r.why, false;
        for (auto& b : r.solids) a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(b.release())));
        for (auto& c : r.outlines) a.out[1].push_back(geometry(std::unique_ptr<ON_Geometry>(c.release())));
        for (const auto& p : problemLines(r.check, outlines.empty() ? &r.line : nullptr, unitWord(a))) a.out[2].push_back(Value::text(p));
        a.out[3].push_back(Value::number(r.check.thinnest));
        a.out[4].push_back(Value::integer(r.check.pieces));
        if (ps.loops)
            for (const auto& p : r.loops) a.out[5].push_back(Value::point(p));
        if (!r.line.missing.empty()) a.warnings.push_back(tr("Not in the font: %1", r.line.missing));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A name pendant: Text in the built-in stroke font (Hand Script: joined letters; Print) or Outlines (closed letter curves, e.g. a font's), grown to one solid Thickness thick, the letters Joined to each other, standing on a Bar or raised on a Plate, with Loops for the chain at both ends. Problems: strokes thinner than the scale's least, counters that fill in, gaps that close up, loose pieces - each with by how much and where. 0 takes the scale's: 8 mm letters of 0.72 mm strokes at Jewelry"));
    return k;
}

NodeKind nameRingKind()
{
    NodeKind k = kind("name.ring", "Name Ring", kJewelry);
    k.group = kLettering;
    k.inputs = {in("Text", Type::Text, text("Always")), maybe(whole("Outlines", Type::Geometry)), scalePort(), choicePort("Hand", lt::handNames, "Print"),
                wordsPort("Side", {"Inside", "Outside"}, "Inside"), wordsPort("Mode", {"Engraved", "Raised"}, "Engraved"), in("Inner", Type::Number, num(0)),
                in("Width", Type::Number, num(0)), in("Height", Type::Number, num(0)), in("Join", Type::Boolean, boolean(true))};
    k.outputs = {out("Ring", Type::Geometry), out("Loose Letters", Type::Geometry), out("Problems", Type::Text), out("Thinnest", Type::Number)};
    k.outputs[1].list = k.outputs[2].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const sc::Scale& s = scaleFor(a, 2, number(a.in[6]));
        const double kk = kFor(a, s);
        const cp::Defaults d = cp::defaultsFor(s, kk);
        lt::RingSet rs;
        rs.font.hand = lt::handNamed(words(a.in[3])).value_or(lt::Hand::Print);
        rs.font.height = orDefault(a.in[8], d.ringLetter);
        if (words(a.in[5]) == "Raised") rs.font.stroke = std::max(0.09 * rs.font.height, d.minStroke);  // cast letters
        rs.inside = words(a.in[4]) != "Outside";
        rs.engrave = words(a.in[5]) != "Raised";
        rs.inner = orDefault(a.in[6], d.ringInner);
        rs.width = orDefault(a.in[7], d.ringWidth);
        rs.thickness = d.ringThickness, rs.depth = d.engraveDepth, rs.raise = d.raise;
        rs.limits.stroke = rs.engrave ? d.engraveStroke : d.minStroke;
        rs.limits.counter = rs.engrave ? d.engraveStroke : d.minCounter;
        rs.limits.gap = rs.engrave ? d.engraveStroke : d.minGap;
        rs.join = a.in[9].empty() ? true : yes(a.in[9]);
        rs.tol = std::max(std::min(tolerance(a.ctx), rs.font.height / 400), 1e-9);  // card 77N: to the letters' own size, as the command
        const auto outlines = curvesOf(a.in[1]);
        auto r = lt::nameRing(words(a.in[0]), outlines, rs);
        if (!r.why.empty() || !r.band) return error = r.why.empty() ? tr("No ring.") : r.why, false;
        a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(r.band.release())));
        for (auto& l : r.letters) a.out[1].push_back(geometry(std::unique_ptr<ON_Geometry>(l.release())));
        for (const auto& p : problemLines(r.check, outlines.empty() ? &r.line : nullptr, unitWord(a))) a.out[2].push_back(Value::text(p));
        a.out[3].push_back(Value::number(r.check.thinnest));
        if (!r.note.empty()) a.warnings.push_back(r.note);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A band with Text (the built-in stroke font, or Outlines) engraved into it or raised on it, on its Inside or Outside, round the y axis with the letters centred at the top; Join No leaves the letters as solids (cutters when engraved) beside the band. Problems: strokes, counters and gaps under the scale's least (finer limits when engraved). 0 takes the scale's: a US 7 band 4 mm wide with 2.2 mm letters at Jewelry"));
    return k;
}

NodeKind strokeCheckKind()
{
    NodeKind k = kind("stroke.check", "Stroke Check", kJewelry);
    k.group = kLettering;
    k.inputs = {whole("Outlines", Type::Geometry), scalePort(), in("Least Stroke", Type::Number, num(0)), in("Least Counter", Type::Number, num(0)),
                in("Least Gap", Type::Number, num(0)), in("One Piece", Type::Boolean, boolean(true))};
    k.outputs = {out("Problems", Type::Text), out("Spots", Type::Point), out("Thinnest", Type::Number), out("Pieces", Type::Integer)};
    k.outputs[0].list = k.outputs[1].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto curves = curvesOf(a.in[0]);
        if (curves.empty()) return error = tr("Outlines: no closed curves."), false;
        ON_BoundingBox box;
        for (const auto* c : curves) box.Union(c->BoundingBox());
        const sc::Scale& s = scaleFor(a, 1, box.Diagonal().Length());
        const cp::Defaults d = cp::defaultsFor(s, kFor(a, s));
        lt::CheckLimits lim;
        lim.stroke = orDefault(a.in[2], d.minStroke), lim.counter = orDefault(a.in[3], d.minCounter), lim.gap = orDefault(a.in[4], d.minGap);
        lim.onePiece = a.in[5].empty() ? true : yes(a.in[5]);
        // The curves taken into their own plane (the first's), checked flat.
        ON_Plane pl;
        if (!curves[0]->IsPlanar(&pl)) pl = ON_xy_plane;
        ON_Xform toXY;
        toXY.ChangeBasis(ON_xy_plane, pl);
        ON_Xform back;
        back.Rotation(ON_xy_plane, pl);
        std::vector<std::unique_ptr<ON_Curve>> flat;
        std::vector<const ON_Curve*> ptrs;
        ON_BoundingBox fb;
        for (const auto* c : curves) {
            std::unique_ptr<ON_Curve> f(c->DuplicateCurve());
            f->Transform(toXY);
            fb.Union(f->BoundingBox());
            ptrs.push_back(f.get());
            flat.push_back(std::move(f));
        }
        const double cell = std::max(std::min(lim.stroke, lim.gap) / 9, std::sqrt((fb.m_max.x - fb.m_min.x + 1e-9) * (fb.m_max.y - fb.m_min.y + 1e-9) / 6e6));
        fb.m_min -= ON_3dVector(lim.stroke + lim.gap, lim.stroke + lim.gap, 0), fb.m_max += ON_3dVector(lim.stroke + lim.gap, lim.stroke + lim.gap, 0);
        lt::Region r(fb, cell);
        if (!r.ok()) return error = tr("The outlines are too large for the check's grid."), false;
        r.addLoops(ptrs);
        const auto c = lt::checkRegion(r, lim);
        for (const auto& p : problemLines(c, nullptr, unitWord(a))) a.out[0].push_back(Value::text(p));
        for (const auto& sp : c.spots) {
            ON_3dPoint p = sp.at;
            p.Transform(back);
            a.out[1].push_back(Value::point(p));
        }
        a.out[2].push_back(Value::number(c.thinnest));
        a.out[3].push_back(Value::integer(c.pieces));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Checks flat outlines (letters, a pierced pattern, any closed curves in one plane; holes inside outlines) for what cannot be cast or cut: strokes thinner than Least Stroke, counters (closed holes) smaller than Least Counter, gaps narrower than Least Gap, and loose pieces when One Piece. Each problem says by how much and where; Spots are their places. 0 takes the scale's: 0.6 mm strokes at Jewelry"));
    return k;
}

[[maybe_unused]] const bool kAdded = addKindSource([] {
    return std::vector<NodeKind>{chainWholeKind(), claspKind(), namePendantKind(), nameRingKind(), strokeCheckKind()};
});

}  // namespace
}  // namespace dn::nodes::kindlib
