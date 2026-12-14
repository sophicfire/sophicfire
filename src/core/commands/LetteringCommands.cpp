// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66F (docs/commands/batch66_jewelry_language.md, "66F", item 3): NamePendant and NameRing.
//   NamePendant Text="Anna" Hand=Script Backing=Joined   letters grown to one solid with loops for the chain, joined to
//                                                       each other, to a bar or to a back plate
//   NameRing Text="A & J 2026" Side=Inside Mode=Engraved  a band with letters engraved or raised, inside or out
// Both check the strokes (thin strokes, counters that fill in, gaps that close up, loose pieces) and say by how much and
// where. The letters come from our own stroke font (no fonts needed), from a system font (Font=, through the text
// window's outlines), or from closed curves selected first (any outlines a user drew). Scale= gives the defaults.
#include <algorithm>
#include <cmath>
#include <sstream>

#include "core/ChainPieces.h"
#include "core/Jewelry.h"
#include "core/JewelryFit.h"
#include "core/Lettering.h"
#include "core/PointInput.h"
#include "core/ScaleTools.h"
#include "core/Scales.h"
#include "core/TextObject.h"
#include "core/Units.h"
#include "core/commands/Jewel66fCommand.h"

namespace dn::jewel66f {
namespace {

namespace st = dn::scaletools;
namespace lt = dn::lettering;
namespace cp = dn::chainpieces;

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

double tolOf(const Document& doc) { return std::max(doc.absoluteTolerance(), 1e-9); }
// Card 58H (batch58_scores item 15): letters made at their own size whatever the model's units: a pendant's 8 mm letters
// in a metre model (tolerance 1 mm) are made to a 400th of their height, not to the model's coarse tolerance.
double tolFor(const Document& doc, double letterHeight)
{
    return std::max(std::min(doc.absoluteTolerance(), letterHeight / 400), 1e-9);
}

bool isClosedCurve(const Object& o)
{
    const auto* c = ON_Curve::Cast(o.geometry.get());
    return c && c->IsClosed() && c->IsPlanar();
}

void groupThem(Document& doc, const std::vector<ObjectId>& ids)
{
    if (ids.size() < 2) return;
    GroupRef g;
    g.id = doc.newGroupId();
    g.name = doc.newGroupName();
    for (ObjectId id : ids) {
        auto groups = doc.find(id) ? doc.find(id)->groups : std::vector<GroupRef>{};
        groups.push_back(g);
        doc.setGroups(id, groups);
    }
}

// The letters' outlines: closed curves selected first (laid flat in the construction plane), or a system font's
// (Font=) through the text window; empty: the built-in stroke font draws them.
struct Outlines {
    std::vector<std::unique_ptr<ON_Curve>> own;
    std::vector<const ON_Curve*> ptrs;
    std::string from = "the built-in stroke font";
};

class LetterCommand : public Command66F {
protected:
    LetterCommand()
    {
        addFree("Text", "Anna");
        addFree("Font", "");
        addNum("Height", "Letter height", 0, true);
        addNum("Stroke", "Stroke width (the built-in font)", 0, true);
        addWord("Hand", lt::handNames(), "Script");
    }
    std::vector<ObjectId> m_curves;
    ON_3dPoint m_at = ON_3dPoint::UnsetPoint;

    bool outlinesFor(CommandContext& ctx, double height, Outlines& o, std::string& why)
    {
        if (!m_curves.empty()) {
            // Curves drawn by the user, taken into the construction plane's x-y (baseline at their bottom).
            ON_Xform toPlane;
            toPlane.ChangeBasis(ON_xy_plane, ctx.cplane);
            ON_BoundingBox box;
            std::vector<std::unique_ptr<ON_Curve>> cs;
            for (ObjectId id : m_curves) {
                const Object* ob = ctx.doc.find(id);
                const auto* c = ob ? ON_Curve::Cast(ob->geometry.get()) : nullptr;
                if (!c) continue;
                std::unique_ptr<ON_Curve> d(c->DuplicateCurve());
                d->Transform(toPlane);
                box.Union(d->BoundingBox());
                cs.push_back(std::move(d));
            }
            const ON_Xform down = ON_Xform::TranslationTransformation(-box.m_min.x, -box.m_min.y, -box.Center().z);
            for (auto& c : cs) c->Transform(down), o.ptrs.push_back(c.get()), o.own.push_back(std::move(c));
            o.from = "the selected curves";
            return !o.own.empty() || (why = "No closed curves.", false);
        }
        const std::string font = freeValue("Font");
        if (font.empty() || st::lowerWord(font) == "auto" || st::lowerWord(font) == "builtin") return true;
        if (!ctx.makeText) return why = "System fonts cannot be read here: leave Font= out for the built-in stroke font.", false;
        TextGiven tg;
        tg.text = freeValue("Text"), tg.font = font, tg.height = height, tg.align = 0, tg.output = TextOutput::Curves;
        auto req = ctx.makeText(tg);
        if (!req || req->loops.empty()) return why = "No letters for that text in " + font + ".", false;
        for (const auto& c : req->loops) {
            std::unique_ptr<ON_Curve> d(c->DuplicateCurve());
            o.ptrs.push_back(d.get());
            o.own.push_back(std::move(d));
        }
        o.from = "the font " + font;
        return true;
    }
    lt::FontSet fontFor(double height) const
    {
        lt::FontSet f;
        f.hand = lt::handNamed(word("Hand")).value_or(lt::Hand::Script);
        f.height = height;
        f.stroke = num("Stroke", 0);
        return f;
    }
    // The point it goes at: picked, typed, or the construction plane's origin.
    bool pointFrom(CommandContext& ctx, const Input& in)
    {
        if (in.kind == Input::Kind::Point) return m_at = in.point, true;
        if (in.kind == Input::Kind::Text)
            if (const auto q = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return m_at = *q, true;
        if (in.kind == Input::Kind::Enter) return m_at = ctx.cplane.origin, true;
        return false;
    }
    Prompt pointPrompt(const char* what) const
    {
        Prompt p;
        if (!m_asking.empty()) return p.text = askText(), p;
        p.text = what;
        p.options = promptOptions();
        return p;
    }
};

// ================================================================ NamePendant

std::string& pendantScale()
{
    static std::string s = "Auto";
    return s;
}

class NamePendantCommand : public LetterCommand {
public:
    NamePendantCommand()
    {
        addNum("Thickness", "Thickness", 0, true);
        addNum("Hole", "Across the loops' holes", 0, true);
        addWord("Backing", lt::backingNames(), "Joined");
        addWord("Loops", {"Yes", "No"}, "Yes");
    }
    const char* name() const override { return "NamePendant"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        readLine(args);
        m_curves = st::selectedWhere(ctx.doc, isClosedCurve);
        return cont(pointPrompt("Where the pendant goes (Enter: the construction plane's origin)"), m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (freeAnswer(in)) return cont(pointPrompt("Where the pendant goes (Enter: the construction plane's origin)"));
        Step st;
        if (common(in, st, [this] { return pointPrompt("Where the pendant goes (Enter: the construction plane's origin)"); })) return st;
        if (!pointFrom(ctx, in)) return cont(pointPrompt("Where the pendant goes (Enter: the construction plane's origin)"));
        return make(ctx);
    }

private:
    std::string& scaleSetting() const override { return pendantScale(); }
    Step make(CommandContext& ctx)
    {
        Document& doc = ctx.doc;
        bool guessed = false;
        // Scale=Auto from what it works on: the height given, else the outlines selected (card 58H).
        double guess = given("Height") ? 4 * num("Height", 0) : 0;
        if (guess <= 0 && !m_curves.empty()) {
            const ON_BoundingBox cb = st::objectsBox(doc, m_curves);
            if (cb.IsValid()) guess = cb.Diagonal().Length();
        }
        const scales::Scale& sc = st::resolveScale(scaleSetting(), guess, doc.units(), &guessed);
        const double k = scales::toModel(sc, doc);
        const cp::Defaults d = cp::defaultsFor(sc, k);
        const double height = num("Height", d.letterHeight);
        Outlines o;
        std::string why;
        if (!outlinesFor(ctx, height, o, why)) return cancelled(why);
        lt::PendantSet s;
        s.font = fontFor(height);
        s.backing = lt::backingNamed(word("Backing")).value_or(lt::Backing::Joined);
        s.thickness = num("Thickness", d.letterThickness);
        s.loops = word("Loops") == "Yes";
        s.loopHole = num("Hole", 0);
        s.limits.stroke = d.minStroke, s.limits.counter = d.minCounter, s.limits.gap = d.minGap;
        s.tol = tolFor(doc, height);
        auto r = lt::namePendant(freeValue("Text"), o.ptrs, s);
        if (!r.why.empty() || r.solids.empty()) return cancelled(r.why.empty() ? "No pendant could be made." : r.why);
        // Placed on the construction plane at the point.
        ON_Plane at = ctx.cplane;
        at.origin = m_at.IsValid() ? m_at : ctx.cplane.origin;
        at.UpdateEquation();
        ON_Xform x;
        x.Rotation(ON_xy_plane, at);
        std::vector<ObjectId> ids;
        for (auto& b : r.solids) {
            b->Transform(x);
            if (const ObjectId id = doc.add(*b)) {
                doc.setObjectName(id, "NamePendant / " + freeValue("Text"));
                doc.setObjectUserStrings(id, {{jewelry::fit::kRoleKey, "plate"}, {"Lettering.Text", freeValue("Text")}});
                ids.push_back(id);
            }
        }
        groupThem(doc, ids);
        doc.setSelection(ids);
        const std::string un = " " + unitsShort(doc.units());
        std::ostringstream m;
        m << "\"" << freeValue("Text") << "\" from " << o.from << ", " << word("Backing") << ": " << st::numText(r.box.m_max.x - r.box.m_min.x, 2) << " x "
          << st::numText(r.box.m_max.y - r.box.m_min.y, 2) << " x " << st::numText(r.box.m_max.z - r.box.m_min.z, 2) << un << ", " << st::numText(r.line.stroke, 3)
          << un << " strokes";
        if (s.loops) m << ", loops with " << st::numText(r.loopHole, 2) << un << " holes";
        // Weight in the scale's material (silver at the jewelry scale is the usual pendant).
        if (sc.id == "Jewelry") {
            const double mm3 = r.volume / (k * k * k);
            m << ", " << st::numText(mm3 * 10.36 / 1000, 2) << " g in silver";
        }
        m << ".";
        if (!r.line.missing.empty()) m << " Not in the font (left out): " << r.line.missing << ".";
        if (r.check.ok()) {
            m << " Strokes all at least " << st::numText(s.limits.stroke, 3) << un << " (thinnest " << st::numText(r.check.thinnest, 3) << ")"
              << (r.check.smallestCounter > 0 ? ", counters at least " + st::numText(r.check.smallestCounter, 3) : std::string()) << ", one piece.";
        } else {
            m << " Check: " << lt::checkText(r.check, o.ptrs.empty() ? &r.line : nullptr, unitsShort(doc.units())) << ".";
        }
        m << " " << st::scaleWords(sc, guessed, guess, doc.units()) << ".";
        return done(m.str());
    }
};

// ================================================================ NameRing

std::string& ringScale()
{
    static std::string s = "Auto";
    return s;
}

class NameRingCommand : public LetterCommand {
public:
    NameRingCommand()
    {
        addFree("RingSize", "");
        addNum("Inner", "Inside diameter", 0, true);
        addNum("Width", "Band width", 0, true);
        addNum("Thickness", "Band thickness", 0, true);
        addNum("Depth", "Engraving depth", 0, true);
        addNum("Raise", "How far raised letters stand", 0, true);
        addWord("Side", {"Inside", "Outside"}, "Inside");
        addWord("Mode", {"Engraved", "Raised"}, "Engraved");
        setWord("Hand", "Print");
        setFree("Text", "Always");
    }
    const char* name() const override { return "NameRing"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        readLine(args);
        m_curves = st::selectedWhere(ctx.doc, isClosedCurve);
        return cont(pointPrompt("Where the ring goes (Enter: the construction plane's origin)"), m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (freeAnswer(in)) return cont(pointPrompt("Where the ring goes (Enter: the construction plane's origin)"));
        Step st;
        if (common(in, st, [this] { return pointPrompt("Where the ring goes (Enter: the construction plane's origin)"); })) return st;
        if (!pointFrom(ctx, in)) return cont(pointPrompt("Where the ring goes (Enter: the construction plane's origin)"));
        return make(ctx);
    }

private:
    std::string& scaleSetting() const override { return ringScale(); }
    Step make(CommandContext& ctx)
    {
        Document& doc = ctx.doc;
        bool guessed = false;
        const double guess = given("Inner") ? num("Inner", 0) : 0;
        const scales::Scale& sc = st::resolveScale(scaleSetting(), guess, doc.units(), &guessed);
        const double k = scales::toModel(sc, doc);
        const cp::Defaults d = cp::defaultsFor(sc, k);
        lt::RingSet s;
        s.inner = num("Inner", d.ringInner);
        const std::string rs = freeValue("RingSize");
        if (!rs.empty()) {
            // US:7, EU:54 ... (millimetres, taken into the model's units).
            const auto colon = rs.find(':');
            const auto e = colon == std::string::npos ? std::nullopt : ringSize(rs.substr(0, colon), rs.substr(colon + 1));
            if (!e) return cancelled("RingSize: write it as US:7, EU:54, UK:N ...");
            s.inner = e->diameter * scales::toModel(scales::jewelry(), doc);
        }
        s.width = num("Width", d.ringWidth), s.thickness = num("Thickness", d.ringThickness);
        s.inside = word("Side") == "Inside";
        s.engrave = word("Mode") == "Engraved";
        s.depth = num("Depth", d.engraveDepth), s.raise = num("Raise", d.raise);
        const double height = num("Height", d.ringLetter);
        s.font = fontFor(height);
        // Raised letters are cast: their strokes at least the least stroke unless asked otherwise.
        if (!s.engrave && !given("Stroke")) s.font.stroke = std::max(0.09 * height, d.minStroke);
        s.limits.stroke = s.engrave ? d.engraveStroke : d.minStroke;
        s.limits.counter = s.engrave ? d.engraveStroke : d.minCounter;
        s.limits.gap = s.engrave ? d.engraveStroke : d.minGap;
        s.tol = tolFor(doc, height);
        Outlines o;
        std::string why;
        if (!outlinesFor(ctx, height, o, why)) return cancelled(why);
        auto r = lt::nameRing(freeValue("Text"), o.ptrs, s);
        if (!r.why.empty() || !r.band) return cancelled(r.why.empty() ? "No ring could be made." : r.why);
        ON_Plane at = ctx.cplane;
        at.origin = m_at.IsValid() ? m_at : ctx.cplane.origin;
        at.UpdateEquation();
        ON_Xform x;
        x.Rotation(ON_xy_plane, at);
        std::vector<ObjectId> ids;
        r.band->Transform(x);
        if (const ObjectId id = doc.add(*r.band)) {
            doc.setObjectName(id, "NameRing / " + freeValue("Text"));
            doc.setObjectUserStrings(id, {{jewelry::fit::kRoleKey, "shank"}, {"Lettering.Text", freeValue("Text")}});
            ids.push_back(id);
        }
        for (auto& l : r.letters) {
            l->Transform(x);
            if (const ObjectId id = doc.add(*l)) doc.setObjectName(id, s.engrave ? "NameRing / cutter" : "NameRing / letter"), ids.push_back(id);
        }
        groupThem(doc, ids);
        doc.setSelection(ids);
        const std::string un = " " + unitsShort(doc.units());
        std::ostringstream m;
        m << "\"" << freeValue("Text") << "\" " << (s.engrave ? "engraved " + st::numText(s.depth, 3) + un + " deep" : "raised " + st::numText(s.raise, 3) + un) << " on the "
          << (s.inside ? "inside" : "outside") << " of a " << st::numText(s.inner, 2) << un << " band (" << st::numText(s.width, 2) << " x " << st::numText(s.thickness, 2)
          << un << "), from " << o.from << ": " << st::numText(r.textLength, 2) << " of " << st::numText(r.room, 2) << un << " round, " << st::numText(r.line.stroke, 3) << un
          << " strokes.";
        if (!r.letters.empty()) m << " " << r.letters.size() << " letter pieces could not be joined and are left as solids.";
        if (!r.note.empty()) m << " " << r.note;
        if (!r.line.missing.empty()) m << " Not in the font (left out): " << r.line.missing << ".";
        if (r.check.ok()) m << " Strokes all at least " << st::numText(s.limits.stroke, 3) << un << " (thinnest " << st::numText(r.check.thinnest, 3) << ").";
        else m << " Check: " << lt::checkText(r.check, o.ptrs.empty() ? &r.line : nullptr, unitsShort(doc.units())) << ".";
        m << " " << st::scaleWords(sc, guessed, guess, doc.units()) << ".";
        return done(m.str());
    }
};

}  // namespace
}  // namespace dn::jewel66f

DN_COMMAND("NamePendant", dn::jewel66f::NamePendantCommand())
DN_COMMAND("NameRing", dn::jewel66f::NameRingCommand())
