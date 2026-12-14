// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66B (docs/commands/batch66_jewelry_language.md "66B"): the JewelryPiece command. A whole piece of jewelry in one
// step (core/JewelryPiece.h): a type (solitaire, halo, tennis, brooch ...) at a ring size and centre stone, in a metal,
// optionally in a 66A style; every part an object of its own carrying what it is, so the piece reads back, is measured
// as one (check style_fit kind=jewelry) and is made again in place when a value changes. One undo step each time.
//   JewelryPiece Type=halo RingSize=US:7 Centre=6.5 Metal=18KW      (any of the type's values: BandWidth=, Accent= ...)
//   JewelryPiece Type=three-stone Style=art-deco                   a 66A style's moves over the type
//   JewelryPiece Type=solitaire Sizes=US:5,US:6,US:7,US:8,US:9     a size set side by side (Centres=5,6.5,8 too)
//   JewelryPiece Read                                              the selected piece read back (by hand: recognised)
//   JewelryPiece Edit RingSize=US:9 Centre=7                       the selected piece made again with these values
//   JewelryPiece List / Describe=tension                           the types / one type's skeleton
// With a ring circle selected (RingSize's), a ring is made on it at its size. A file not in millimetres is scaled.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Jewelry.h"
#include "core/JewelryFit.h"
#include "core/JewelryPiece.h"
#include "core/JewelryStyleLibrary.h"

namespace dn {

namespace {

namespace jw = dn::jewelry;
namespace jp = dn::jewelry::piece;

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string fmtNum(double v, int d = 2)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.*f", d, v);
    return buf;
}

std::string userText(const Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

std::string& rememberedType()
{
    static std::string s = "solitaire";
    return s;
}

// The objects of the piece `pieceId` (every part carries it).
std::vector<ObjectId> partsOf(const Document& doc, const std::string& pieceId)
{
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects())
        if (userText(o, jp::kIdKey) == pieceId) out.push_back(o.id);
    return out;
}

std::string newPieceId()
{
    const ON_UUID u = ON_CreateId();
    char buf[64];
    ON_UuidToString(u, buf);
    return buf;
}

// The piece added to the document, placed; its parts' ids.
std::vector<ObjectId> addPiece(Document& doc, const jp::Built& b, const jp::Place& place, const std::string& pieceId, const ON_3dVector& offsetMm = ON_3dVector::ZeroVector)
{
    const ON_Xform xf = place.xform() * ON_Xform::TranslationTransformation(offsetMm);
    const std::string params = dn::json::write(jp::paramsJson(b.params));
    std::vector<ObjectId> made;
    jw::Piece placed = b.piece;
    for (jw::Unit& u : placed.units) u.face.Transform(xf);
    placed.axis.Transform(xf);
    for (size_t i = 0; i < b.piece.parts.size(); ++i) {
        const jw::Part& part = b.piece.parts[i];
        if (!part.geometry) continue;
        std::unique_ptr<ON_Geometry> g(part.geometry->Duplicate());
        g->Transform(xf);
        const ObjectId id = doc.add(*g);
        if (!id) continue;
        made.push_back(id);
        const std::string partName = i < b.partOf.size() ? b.partOf[i] : "piece";
        doc.setObjectName(id, "Jewel / " + b.params.type + " / " + partName + " / " + part.role);
        std::vector<std::pair<std::string, std::string>> us = {{jw::fit::kRoleKey, part.role},
                                                               {jw::fit::kUnitKey, std::to_string(part.unit)},
                                                               {jw::fit::kPieceKey, b.params.type + " " + b.piece.piece},
                                                               {jp::kIdKey, pieceId},
                                                               {jp::kPartKey, partName},
                                                               {jp::kGroupKey, i < b.groupOf.size() ? b.groupOf[i] : "Decoration"},
                                                               {jp::kPlaceKey, place.text()}};
        if (size_t(part.unit) < placed.units.size())
            us.push_back({jw::fit::kFaceKey, jw::fit::faceText(placed.units[size_t(part.unit)].face, placed.units[size_t(part.unit)].radius * place.scale)});
        if (placed.hasBand) us.push_back({jw::fit::kBandKey, jw::fit::bandText(placed.axis, placed.innerRadius * place.scale)});
        if (b.piece.fabrication == "hand") us.push_back({jw::fit::kFabricationKey, "hand"});  // card 66G
        // Card 66G: its metal, so a check over the document weighs it in its own metal (it read every piece as 18K yellow).
        if (part.role != "gem" && part.colour.empty()) us.push_back({"Jewelry.Metal", part.metal.empty() ? b.piece.metal : part.metal});
        // The params and the description ride on the first part (all parts find them through the piece id).
        if (made.size() == 1) {
            us.push_back({jp::kParamsKey, params});
            us.push_back({jp::kDescKey, b.description});
        }
        doc.setObjectUserStrings(id, std::move(us));
    }
    return made;
}

class JewelryPieceCommand : public Command {
public:
    const char* name() const override { return "JewelryPiece"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m = jp::Params();
        m.type = rememberedType();
        m_mode = Mode::Make;
        m_set.clear(), m_setKey.clear();
        m_typeGiven = false;
        std::string said;
        std::istringstream is(args);
        std::string w;
        bool given = false;
        while (is >> w) {
            const Step s = option(w, said, given);
            if (s.state != Step::State::Continue) return s;
        }
        if (m_mode == Mode::Listed) return {Step::State::Done, {}, said};
        if (m_mode == Mode::Read) return readSelected(ctx, said);
        if ((given || m_mode == Mode::Edit) && !ctx.optionsWaiting) return run(ctx, said);
        return cont(said.empty() ? "Choose a type (Type=, List names them), its values, then Enter." : said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            bool given = false;
            const Step s = option(in.text, said, given);
            if (s.state != Step::State::Continue) return s;
            if (m_mode == Mode::Listed) return {Step::State::Done, {}, said};
            if (m_mode == Mode::Read) return readSelected(ctx, said);
            return cont(said);
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_mode == Mode::Listed) return {Step::State::Done, {}, {}};
            return run(ctx, {});
        }
        return cont({});
    }

private:
    enum class Mode { Make, Edit, Read, Listed };
    jp::Params m;
    Mode m_mode = Mode::Make;
    std::string m_setKey;
    std::vector<std::string> m_set;

    Prompt prompt() const
    {
        Prompt p;
        p.text = m_mode == Mode::Edit ? "Press Enter to make the selected piece again with these values" : "Press Enter to make it (with a ring circle selected: on that circle)";
        p.enterAfterOptions = true;
        p.options = {{"Type", m.type}, {"Style", m.style.empty() ? "none" : m.style}, {"RingSize", m.values.count("ring_size") ? m.values.at("ring_size") : "type's"},
                     {"Centre", m.values.count("centre") ? m.values.at("centre") : "type's"}, {"Metal", m.values.count("metal") ? m.values.at("metal") : "type's"},
                     {"Sizes", ""}, {"Centres", ""}, {"Read", ""}, {"Edit", ""}, {"List", ""}, {"Describe", ""}};
        return p;
    }
    Step cont(std::string msg) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

    static std::vector<std::string> splitList(const std::string& v)
    {
        std::vector<std::string> out;
        size_t s = 0;
        while (s <= v.size()) {
            const size_t c = v.find(',', s);
            std::string x = v.substr(s, c == std::string::npos ? std::string::npos : c - s);
            if (!x.empty()) out.push_back(x);
            if (c == std::string::npos) break;
            s = c + 1;
        }
        return out;
    }

    Step option(const std::string& text, std::string& said, bool& given)
    {
        const size_t eq = text.find('=');
        const std::string raw = eq == std::string::npos ? text : text.substr(0, eq);
        const std::string key = lowerOf(raw), value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        if (key == "list") {
            said += "Jewelry piece types (JewelryPiece Type=ID [Style=ID RingSize=US:7 Centre=6.5 Metal=18KY ...]; Describe=ID for one):";
            std::string fam;
            for (const std::string& id : jp::typeIds()) {
                const std::string f = jp::typeFamily(id);
                if (f != fam) said += "\n  " + f + ":", fam = f;
                const jp::Json a = jp::typeAbout(id);
                said += "\n    " + id + " - " + a.str("name") + " " + a.str("name_zh") + ": " + a.str("summary");
            }
            m_mode = Mode::Listed;
            return cont(said);
        }
        if (key == "describe") {
            const jp::Json* t = jp::typeOf(value.empty() ? m.type : value);
            if (!t) {
                said += "JewelryPiece: no type \"" + value + "\" (List names them).";
                return cont(said);
            }
            const std::string id = t->str("id");
            const jp::Json a = jp::typeAbout(id);
            said += a.str("name") + " (" + a.str("name_zh") + ", " + t->str("family") + "): " + a.str("summary");
            if (const jp::Json* parts = t->get("parts"))
                for (const jp::Json& p : parts->items)
                    said += "\n  part " + p.str("part") + " [" + p.str("kind") + "; " + p.str("made_by") + "]: " + p.str("relation");
            if (const jp::Json* ps = t->get("params")) {
                said += "\n  values:";
                for (const auto& [k, v] : ps->fields) said += " " + k + "=" + (v.isNumber() ? fmtNum(v.n, 2) : v.s);
            }
            const jp::Json crit = jp::typeCriteria(id);
            if (const jp::Json* r = crit.get("recognition"))
                if (const jp::Json* c = r->get("criteria"))
                    for (const jp::Json& x : c->items) said += "\n  criterion " + x.str("measure") + ": " + x.str("what");
            if (!t->str("entry").empty()) said += "\n  extends the 66A entry " + t->str("entry") + " (JewelryStyle Describe=" + t->str("entry") + ")";
            m_mode = Mode::Listed;
            return cont(said);
        }
        if (key == "read") {
            m_mode = Mode::Read;
            return cont(said);
        }
        if (key == "edit") {
            m_mode = Mode::Edit;
            return cont(said);
        }
        if (key == "type") {
            const std::string id = jp::typeIdOf(value);
            if (id.empty()) {
                said += "JewelryPiece: no type \"" + value + "\" (List names them).";
                return cont(said);
            }
            m.type = id;
            m_typeGiven = true;
            given = true;
            return cont(said);
        }
        if (key == "style") {
            if (lowerOf(value) == "none" || value.empty()) {
                m.style.clear();
                return cont(said);
            }
            jw::Json st;
            std::string why;
            if (!jw::styleLibrary().resolve(value, st, why)) {  // card 66G: the whole style library
                said += "JewelryPiece: " + why + ".";
                return cont(said);
            }
            m.style = st.str("id", value);
            return cont(said);
        }
        if (key == "sizes" || key == "centres" || key == "centers" || key == "set") {
            if (key == "set") {
                const size_t c = value.find(':');
                m_setKey = jp::keyOf(value.substr(0, c));
                m_set = splitList(c == std::string::npos ? std::string() : value.substr(c + 1));
            } else {
                m_setKey = key == "sizes" ? "ring_size" : "centre";
                m_set = splitList(value);
            }
            given = true;
            return cont(said);
        }
        if (eq == std::string::npos || value.empty()) {
            said += "JewelryPiece: unknown input " + text + " (Type=ID, Style=ID, RingSize=US:7, Centre=6.5, Metal=18KY, any of the type's values, Sizes=, Centres=, Read, Edit, List, Describe=ID).";
            return cont(said);
        }
        m.values[jp::keyOf(raw)] = value;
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

    // The selected piece made by JewelryPiece: its id, params and place.
    bool selectedPiece(const CommandContext& ctx, std::string& pieceId, jp::Params& params, jp::Place& place) const
    {
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            const std::string pid = userText(*o, jp::kIdKey);
            if (pid.empty()) continue;
            for (ObjectId pidPart : partsOf(ctx.doc, pid)) {
                const Object* q = ctx.doc.find(pidPart);
                const std::string text = q ? userText(*q, jp::kParamsKey) : std::string();
                if (text.empty()) continue;
                auto j = dn::json::parse(text);
                if (!j || !jp::paramsFromJson(*j, params)) continue;
                pieceId = pid;
                if (!jp::Place::parse(userText(*q, jp::kPlaceKey), place)) place = jp::Place();
                return true;
            }
        }
        return false;
    }

    Step readSelected(CommandContext& ctx, std::string said)
    {
        std::vector<const Object*> objs;
        std::string pid;
        jp::Params params;
        jp::Place place;
        std::string carried;
        if (selectedPiece(ctx, pid, params, place)) {
            for (ObjectId id : partsOf(ctx.doc, pid))
                if (const Object* o = ctx.doc.find(id)) objs.push_back(o);
            carried = dn::json::write(jp::paramsJson(params));
        } else {
            for (ObjectId id : ctx.doc.selected())
                if (const Object* o = ctx.doc.find(id)) objs.push_back(o);
        }
        if (objs.empty()) return {Step::State::Cancelled, {}, said + "JewelryPiece Read: select a piece first (one part of a JewelryPiece piece is enough)."};
        const jw::Piece p = jw::fit::fromDocument(ctx.doc, objs);
        const jp::ReadBack r = jp::readBack(p, carried);
        return {Step::State::Done, {}, said + r.text};
    }

    Step run(CommandContext& ctx, std::string said)
    {
        const double mm = mmToDoc(ctx.doc);
        jp::Place place;
        place.scale = mm;
        std::vector<ObjectId> old;
        std::string pieceId = newPieceId();
        jp::Params params = m;
        if (m_mode == Mode::Edit) {
            jp::Params was;
            if (!selectedPiece(ctx, pieceId, was, place))
                return {Step::State::Cancelled, {}, said + "JewelryPiece Edit: select a piece JewelryPiece made (JewelryPiece Read reads one made by hand)."};
            // The values asked for over the piece's own; Type= and Style= only when given.
            jp::Params next = was;
            for (const auto& [k, v] : m.values) next.values[k] = v;
            if (m.values.count("ring_size")) next.values.erase("inner");
            if (m.values.count("inner")) next.values.erase("ring_size");
            if (m_typeGiven) next.type = m.type;
            if (!m.style.empty()) next.style = m.style;
            params = next;
            old = partsOf(ctx.doc, pieceId);
        } else if (jp::typeFamily(params.type) == "ring") {
            if (auto c = ringCircle(ctx)) {
                // On the circle: its size, its plane (the circle's normal along the finger, its y axis the top).
                params.values["inner"] = fmtNum(2 * c->Radius() / mm, 3);
                params.values.erase("ring_size");
                const ON_Plane ringPlane(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis);
                ON_Xform r;
                r.Rotation(ringPlane, c->Plane());
                ON_Plane f = ON_Plane::World_xy;
                f.Transform(r);
                place.frame = f;
                said += "On the selected ring circle (" + fmtNum(2 * c->Radius() / mm, 2) + " mm inside).\n";
            }
        }
        std::string msg = said + jewelryUnitWarning(ctx.doc);
        if (!msg.empty() && msg.back() != '\n') msg += "\n";
        if (!m_set.empty()) {
            std::vector<jp::SetItem> items;
            std::string why;
            if (!jp::buildSet(params, m_setKey, m_set, items, why)) return {Step::State::Cancelled, {}, msg + "JewelryPiece: " + why + "."};
            ctx.doc.beginUndo("JewelryPiece " + params.type + " set");
            std::vector<ObjectId> all;
            for (const jp::SetItem& it : items) {
                auto made = addPiece(ctx.doc, it.built, place, newPieceId(), it.offset);
                all.insert(all.end(), made.begin(), made.end());
            }
            ctx.doc.endUndo();
            ctx.doc.setSelection(all);
            rememberedType() = params.type;
            msg += "JewelryPiece " + params.type + ": a set of " + std::to_string(items.size()) + " side by side (one undo step, " + std::to_string(all.size()) + " parts):";
            for (const jp::SetItem& it : items) {
                char buf[200];
                std::snprintf(buf, sizeof buf, "\n  %s: %.2f g, %d stones, %.3f ct, criteria %d of %d", it.label.c_str(), it.built.weight.grams, it.built.weight.gems,
                              it.built.weight.carats, it.built.fit.passed, it.built.fit.total());
                msg += buf;
                msg += it.check.empty() ? (jp::checkHook() ? "; check: no problem" : "") : "; check: " + it.check;
            }
            if (!jp::checkHook()) msg += "\nProduction checks on each (card 66E) are not in yet.";
            return {Step::State::Done, {}, msg};
        }
        jp::Built b;
        std::string why;
        if (!jp::build(params, b, why)) return {Step::State::Cancelled, {}, msg + "JewelryPiece: " + why + "."};
        ctx.doc.beginUndo(std::string("JewelryPiece ") + (m_mode == Mode::Edit ? "Edit " : "") + params.type);
        for (ObjectId id : old) ctx.doc.remove(id);
        const std::vector<ObjectId> made = addPiece(ctx.doc, b, place, pieceId);
        ctx.doc.endUndo();
        ctx.doc.setSelection(made);
        rememberedType() = params.type;
        char buf[200];
        std::snprintf(buf, sizeof buf, "%.2f g of %s, %d stone(s), %.3f ct", b.weight.grams, b.weight.metalName.c_str(), b.weight.gems, b.weight.carats);
        msg += std::string("JewelryPiece ") + (m_mode == Mode::Edit ? "made again: " : "") + b.typeName + (b.sizeText.empty() ? "" : ", " + b.sizeText) + ": " +
               std::to_string(made.size()) + " parts (one undo step), " + buf + ".\n" + b.fit.text();
        msg += "\n" + b.description;
        for (const std::string& n : b.piece.notes) msg += "\n  note: " + n;
        msg += "\nAgain with other values: select it, JewelryPiece Edit RingSize=US:9 Centre=7 (" + jp::paramsText(b.params) + ").";
        return {Step::State::Done, {}, msg};
    }

    bool m_typeGiven = false;
};

}  // namespace

}  // namespace dn

DN_COMMAND("JewelryPiece", dn::JewelryPieceCommand())
