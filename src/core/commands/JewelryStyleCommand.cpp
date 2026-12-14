// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66A (docs/commands/batch66_jewelry_language.md "66A"): the JewelryStyle command. A jewelry type or style
// (data/jewelry_styles, core/JewelryStyle.h) made into the model on one of its test pieces, with batch 18's own
// functions; every part an object of its own ("Jewel / art-deco / bead"), with what a check needs to read it back as one
// piece (core/JewelryFit.h); one undo step. The answer gives the weight, the carats and the style's criteria.
//   JewelryStyle Style=art-deco Piece=Ring     (Ring, Pendant, Earrings, Bangle; a type is made on its own piece)
//   JewelryStyle Style=halo                    with a ring circle selected (RingSize's): made on that circle
//   JewelryStyle List                          the types and styles, by group
//   JewelryStyle Describe=filigree             one entry's every layer
// Typed alone in the window: the Jewelry window (MainWindowJewelry.cpp). Style and Piece are remembered: a run works on
// its own copy, written back when it builds.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Jewelry.h"
#include "core/JewelryFit.h"
#include "core/JewelryMoves.h"
#include "core/JewelryStyle.h"
#include "core/JewelryStyleLibrary.h"

namespace dn {

namespace {

namespace jw = dn::jewelry;

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string& rememberedEntry()
{
    static std::string s = "solitaire";
    return s;
}
std::string& rememberedPiece()
{
    static std::string s = "ring";
    return s;
}

std::string pieceWord(const std::string& p)
{
    std::string s = p;
    if (!s.empty()) s[0] = char(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

class JewelryStyleCommand : public Command {
public:
    const char* name() const override { return "JewelryStyle"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_entry = rememberedEntry();
        m_piece = rememberedPiece();
        std::string said;
        std::istringstream is(args);
        std::string w;
        bool styleGiven = false;
        while (is >> w) {
            const Step s = option(w, said, styleGiven);
            if (s.state != Step::State::Continue) return s;
        }
        if (m_listedOnly) return {Step::State::Done, {}, said};
        if (styleGiven && !ctx.optionsWaiting) return make(ctx, said);
        return cont(said.empty() ? "Choose a type or style (Style=, List names them) and a piece, then Enter." : said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            bool styleGiven = false;
            const Step s = option(in.text, said, styleGiven);
            if (s.state != Step::State::Continue) return s;
            if (m_listedOnly) return {Step::State::Done, {}, said};
            return cont(said);
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_listedOnly) return {Step::State::Done, {}, {}};
            return make(ctx, {});
        }
        return cont({});
    }

private:
    std::string m_entry, m_piece;
    bool m_listedOnly = false;

    Prompt prompt() const
    {
        Prompt p;
        p.text = "Press Enter to make it (with a ring circle selected: on that circle)";
        p.enterAfterOptions = true;
        p.options = {{"Style", m_entry}, {"Piece", pieceWord(m_piece)}, {"List", ""}, {"Describe", ""}};
        return p;
    }
    Step cont(std::string msg) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

    Step option(const std::string& text, std::string& said, bool& styleGiven)
    {
        const size_t eq = text.find('=');
        const std::string key = lowerOf(eq == std::string::npos ? text : text.substr(0, eq)), value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        if (key == "list") {
            said += "Jewelry types and styles (JewelryStyle Style=ID Piece=Ring|Pendant|Earrings|Bangle; Describe=ID for one):";
            for (const std::string& g : jw::styleGroups()) {
                said += "\n  " + g + ":";
                for (const std::string& id : jw::styleGroupMembers(g)) {
                    jw::Json st;
                    std::string why;
                    if (jw::styleLibrary().resolve(id, st, why)) said += "\n    " + jw::styleLibrary().oneLine(st);
                }
            }
            m_listedOnly = true;
            return cont(said);
        }
        if (key == "describe") {
            jw::Json st;
            std::string why;
            if (!jw::styleLibrary().resolve(value.empty() ? m_entry : value, st, why)) {
                said += "JewelryStyle: " + why + ".";
                return cont(said);
            }
            said += jw::styleLibrary().describe(st);
            m_listedOnly = true;
            return cont(said);
        }
        if (key == "style" || key == "type") {
            jw::Json st;
            std::string why;
            if (!jw::styleLibrary().resolve(value, st, why)) {
                said += "JewelryStyle: " + why + ".";
                return cont(said);
            }
            m_entry = st.str("id", value);
            const std::vector<std::string> on = jw::piecesOf(st);
            if (std::find(on.begin(), on.end(), m_piece) == on.end()) m_piece = on.front();  // a type: its own piece
            styleGiven = true;
            m_listedOnly = false;
            return cont(said);
        }
        if (key == "piece") {
            const std::string p = lowerOf(value);
            if (std::find(jw::pieceNames().begin(), jw::pieceNames().end(), p) == jw::pieceNames().end()) {
                said += "JewelryStyle: Piece is Ring, Pendant, Earrings or Bangle (not \"" + value + "\").";
                return cont(said);
            }
            m_piece = p;
            return cont(said);
        }
        said += "JewelryStyle: unknown input " + text + " (Style=ID Piece=Ring|Pendant|Earrings|Bangle, List, Describe=ID).";
        return cont(said);
    }

    // A selected ring circle (RingSize's inner circle), when there is one.
    std::optional<ON_Circle> ringCircle(const CommandContext& ctx) const
    {
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            ON_Arc arc;
            if (c && c->IsClosed() && c->IsArc(nullptr, &arc, ctx.doc.absoluteTolerance()) && arc.IsCircle()) return ON_Circle(arc.Plane(), arc.Radius());
        }
        return std::nullopt;
    }

    Step make(CommandContext& ctx, std::string said)
    {
        jw::Json st;
        std::string why;
        if (!jw::styleLibrary().resolve(m_entry, st, why)) return {Step::State::Cancelled, {}, said + "JewelryStyle: " + why + "."};
        const std::vector<std::string> on = jw::piecesOf(st);
        if (std::find(on.begin(), on.end(), m_piece) == on.end()) m_piece = on.front();
        jw::Where where;
        where.scale = mmToDoc(ctx.doc);
        bool onCircle = false;
        if (m_piece == "ring")
            if (auto c = ringCircle(ctx)) where.ringCircle = true, where.circle = *c, onCircle = true;
        jw::Piece p;
        if (!jw::build(st, m_piece, p, why, where)) return {Step::State::Cancelled, {}, said + "JewelryStyle: " + why + "."};
        // Placed: the test pieces sit round the origin in millimetres; scaled to the file's unit when not on a circle.
        if (!onCircle && std::fabs(where.scale - 1) > 1e-12) {
            const ON_Xform s = ON_Xform::DiagonalTransformation(where.scale);
            for (jw::Part& part : p.parts) {
                std::unique_ptr<ON_Geometry> g(part.geometry->Duplicate());
                g->Transform(s);
                part.geometry = std::shared_ptr<const ON_Geometry>(g.release());
            }
            for (jw::Unit& u : p.units) u.face.Transform(s);
            p.axis.Transform(s);
            p.scale = where.scale;
        }
        const jw::Weights wt = jw::weights(p);
        const dn::form::FitResult fit = jw::fit::fit(p, st);
        ctx.doc.beginUndo("JewelryStyle " + m_entry);
        std::vector<ObjectId> made;
        for (const jw::Part& part : p.parts) {
            const ObjectId id = ctx.doc.add(*part.geometry);
            if (!id) continue;
            made.push_back(id);
            ctx.doc.setObjectName(id, "Jewel / " + m_entry + " / " + part.role);
            std::vector<std::pair<std::string, std::string>> us = {{jw::fit::kRoleKey, part.role},
                                                                   {jw::fit::kUnitKey, std::to_string(part.unit)},
                                                                   {jw::fit::kPieceKey, m_entry + " " + m_piece}};
            if (size_t(part.unit) < p.units.size())
                us.push_back({jw::fit::kFaceKey, jw::fit::faceText(p.units[size_t(part.unit)].face, p.units[size_t(part.unit)].radius * where.scale)});
            if (p.hasBand) us.push_back({jw::fit::kBandKey, jw::fit::bandText(p.axis, p.innerRadius * where.scale)});
            if (p.fabrication == "hand") us.push_back({jw::fit::kFabricationKey, "hand"});  // card 66G
            for (auto& kv : jw::moves::partLook(part, p)) us.push_back(std::move(kv));  // card 66C: metal, finish, its texture
            ctx.doc.setObjectUserStrings(id, std::move(us));
            ctx.doc.setObjectColor(id, jw::moves::partColour(part, p));
        }
        ctx.doc.endUndo();
        ctx.doc.setSelection(made);
        rememberedEntry() = m_entry;
        rememberedPiece() = m_piece;
        char buf[160];
        std::snprintf(buf, sizeof buf, "%.2f g of %s, %d stone(s), %.3f ct", wt.grams, wt.metalName.c_str(), wt.gems, wt.carats);
        std::string msg = said + jewelryUnitWarning(ctx.doc);
        if (!msg.empty() && msg.back() != '\n') msg += "\n";
        msg += "JewelryStyle " + m_entry + " on the " + (onCircle ? std::string("selected ring circle") : m_piece) + ": " + std::to_string(made.size()) +
               " parts (one undo step), " + buf + ".\n" + fit.text();
        for (const std::string& n : p.notes) msg += "\n  note: " + n;
        msg += "\nProduction checks (wall, claws, seats) come with card 66E; GemReport and MetalWeight work on the parts now.";
        return {Step::State::Done, {}, msg};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("JewelryStyle", dn::JewelryStyleCommand())
