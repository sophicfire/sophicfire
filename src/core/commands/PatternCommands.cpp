// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63A (docs/commands/batch63_pattern_cloth.md): pattern pieces and seams (core/Pattern.h).
//   Pattern [Name=前片]                 the selected closed planar curves become pattern pieces (several: 前片, 前片2 ...),
//                                       moved to the 版片 layer, each with its 3D placement on 版片摆放
//   Seam                                click a piece's segment (in the pattern view or in 3D), then the segment or
//                                       segments to sew it to, Enter. Or typed: Seam 前片.seg1 后片.seg3 [后片.seg4]
//                                       Options: Reverse=Yes|No Strength=0..1 Kind=plain|overlock|french|... Name=
//   PatternSegment [Mode=Split|Name] [Name=领口]   click on a piece: a split point there (Split), or the clicked
//                                       segment named (Name). Typed: PatternSegment 前片.seg2 Name=领口
//   ArrangePieces [Gap=50]              the selected pieces (none: all) placed front, back, left and right of an object
//                                       (selected next, then Enter; none: round the origin)
//   PatternView                         the pattern view (only the 版片 layer, from the top) beside the 3D view; again:
//                                       back to four views
// No option is remembered between runs; each run is one undo step.
#include <algorithm>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Pattern.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::pair<std::string, std::string> splitAssign(const std::string& t)
{
    const size_t eq = t.find('=');
    if (eq == std::string::npos) return {t, {}};
    return {t.substr(0, eq), t.substr(eq + 1)};
}

std::optional<bool> yesNo(const std::string& v)
{
    const std::string l = lowerOf(v);
    if (l == "yes" || l == "true" || l == "1" || l == "on") return true;
    if (l == "no" || l == "false" || l == "0" || l == "off") return false;
    return std::nullopt;
}

// The piece an object is: itself, or the piece it is the 3D placement of.
const Object* pieceFor(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o) return nullptr;
    if (o->pattern) return o;
    return pieceOfProxy(doc, *o);
}

// ---- Pattern ----------------------------------------------------------------------------------------------------------

class PatternCommand : public Command {
public:
    const char* name() const override { return "Pattern"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w;
        while (is >> w) take(w);
        if (!curves(ctx).empty() && !ctx.optionsWaiting) return apply(ctx);
        return cont({});
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            take(in.text);
            return cont({});
        }
        if (in.kind == Input::Kind::Enter) {
            if (curves(ctx).empty()) return {Step::State::Cancelled, {}, "Select closed planar curves to make pattern pieces of."};
            return apply(ctx);
        }
        return cont({});
    }

private:
    std::string m_name;

    void take(const std::string& text)
    {
        const auto [k, v] = splitAssign(text);
        if (lowerOf(k) == "name") m_name = v;
        else if (text.find('=') == std::string::npos) m_name = text;
    }
    static std::vector<ObjectId> curves(const CommandContext& ctx)
    {
        std::vector<ObjectId> out;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && o->geometry && ON_Curve::Cast(o->geometry.get()) && !pieceOfProxy(ctx.doc, *o)) out.push_back(id);
        return out;
    }
    Step cont(std::string msg) const
    {
        Prompt p;
        p.text = "Select closed planar curves for pattern pieces. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectCurves;
        p.enterAfterOptions = true;
        p.options = {{"Name", m_name}};
        return {Step::State::Continue, p, std::move(msg)};
    }
    Step apply(CommandContext& ctx)
    {
        std::string said;
        int made = 0;
        const auto ids = curves(ctx);
        for (size_t i = 0; i < ids.size(); ++i) {
            std::string why, given;
            if (!makePiece(ctx.doc, ids[i], m_name, &why, &given)) {
                said += why + " ";
                continue;
            }
            ++made;
            const Object* o = ctx.doc.find(ids[i]);
            said += "Piece " + given + " (object " + std::to_string(ids[i]) + "): " + std::to_string(o->pattern->segments.size()) + " segments. ";
        }
        if (!made) return {Step::State::Cancelled, {}, said.empty() ? "Nothing to mark." : said};
        return {Step::State::Done, {}, said + "On the 版片 layer; each placed in 3D on 版片摆放 (move it with the gumball, or ArrangePieces)."};
    }
};

// ---- Seam -------------------------------------------------------------------------------------------------------------

class SeamCommand : public Command {
public:
    const char* name() const override { return "Seam"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w, said;
        while (is >> w) take(ctx, w, said);
        if (m_a && !m_b.empty() && !ctx.optionsWaiting) return finish(ctx);
        return cont(said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            take(ctx, in.text, said);
            return cont(said);
        }
        if (in.kind == Input::Kind::Enter) {
            if (!m_a) return {Step::State::Cancelled, {}, {}};
            if (m_b.empty()) return cont("Click the segment (or segments) to sew " + segmentRefName(ctx.doc, *m_a) + " to.");
            return finish(ctx);
        }
        if (in.kind == Input::Kind::Curve) {
            const Object* p = in.object ? pieceFor(ctx.doc, ObjectId(in.object)) : nullptr;
            if (!p) return cont("That is not a pattern piece (Pattern makes one of a closed curve).");
            const int seg = in.point.IsValid() ? segmentAt(ctx.doc, *p, in.point) : (p->pattern->segments.size() == 1 ? p->pattern->segments[0].id : 0);
            if (!seg) return cont("Click on the segment itself (or type it: " + p->pattern->name + ".seg1).");
            return pick(ctx, {p->uuid, seg});
        }
        return cont({});
    }

private:
    std::optional<SeamSide> m_a;
    std::vector<SeamSide> m_b;
    SeamOptions m_o;

    Step pick(CommandContext& ctx, const SeamSide& s)
    {
        if (!m_a) {
            m_a = s;
            return cont("First side: " + segmentRefName(ctx.doc, s) + ".");
        }
        if (s == *m_a || std::find(m_b.begin(), m_b.end(), s) != m_b.end()) return cont(segmentRefName(ctx.doc, s) + " is in the seam already.");
        m_b.push_back(s);
        return cont("Sewn to: " + chainText(ctx.doc) + ". More (one-to-many), or Enter.");
    }
    std::string chainText(const Document& doc) const
    {
        std::string t;
        for (const SeamSide& b : m_b) t += (t.empty() ? "" : " + ") + segmentRefName(doc, b);
        return t;
    }
    void take(CommandContext& ctx, const std::string& text, std::string& said)
    {
        const auto [k, v] = splitAssign(text);
        const std::string key = lowerOf(k);
        if (text.find('=') != std::string::npos) {
            if (key == "reverse" || key == "reversed") {
                if (auto b = yesNo(v)) m_o.reversed = *b;
                else said += "Reverse is Yes or No. ";
            } else if (key == "strength") {
                if (auto n = parseNumber(v); n && *n >= 0 && *n <= 1) m_o.strength = *n;
                else said += "Strength is a number from 0 to 1. ";
            } else if (key == "kind") {
                m_o.kind = v;
            } else if (key == "name") {
                m_o.name = v;
            } else {
                said += "Unknown option " + k + ". ";
            }
            return;
        }
        if (lowerOf(text) == "reverse") {
            m_o.reversed = !m_o.reversed;
            return;
        }
        ObjectId piece = 0;
        int seg = 0;
        std::string why;
        if (!parseSegmentRef(ctx.doc, text, piece, seg, &why)) {
            said += why + " ";
            return;
        }
        const Step s = pick(ctx, {ctx.doc.find(piece)->uuid, seg});
        said += s.message + " ";
    }
    Step cont(std::string msg) const
    {
        Prompt p;
        p.text = !m_a ? "First segment of the seam (click a pattern piece's edge, or type 前片.seg1)"
                      : m_b.empty() ? "Segment to sew it to (click, or type 后片.seg3)" : "More segments (one-to-many). Press Enter when done";
        p.pickCurve = true;
        p.options = {{"Reverse", m_o.reversed ? "Yes" : "No"}, {"Strength", std::to_string(m_o.strength).substr(0, 4)}, {"Kind", m_o.kind}};
        return {Step::State::Continue, p, std::move(msg)};
    }
    Step finish(CommandContext& ctx)
    {
        std::string why, name;
        if (!addSeam(ctx.doc, *m_a, m_b, m_o, &why, &name)) return {Step::State::Cancelled, {}, "Seam: " + why};
        const auto at = seamNamed(ctx.doc, name);
        const SeamCheck c = checkSeam(ctx.doc, *at->seam);
        std::string said = name + ": " + segmentRefName(ctx.doc, *m_a) + " to " + chainText(ctx.doc) + (m_o.reversed ? " (reversed)" : "") +
                           ", aligned by length: " + c.words + ".";
        if (c.mismatch) said += " The lengths differ more than " + std::to_string(int(kSeamMismatch * 100)) + "%: shown yellow.";
        return {Step::State::Done, {}, said};
    }
};

// ---- PatternSegment ----------------------------------------------------------------------------------------------------

class PatternSegmentCommand : public Command {
public:
    const char* name() const override { return "PatternSegment"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w, said;
        std::vector<std::string> refs;
        while (is >> w) {
            if (w.find('=') == std::string::npos && w.find('.') != std::string::npos) refs.push_back(w);
            else take(w, said);
        }
        for (const std::string& r : refs) {
            ObjectId piece = 0;
            int seg = 0;
            std::string why;
            if (!parseSegmentRef(ctx.doc, r, piece, seg, &why)) return {Step::State::Cancelled, {}, why};
            if (m_newName.empty()) return {Step::State::Cancelled, {}, "Give the new name: PatternSegment " + r + " Name=领口"};
            if (!renameSegment(ctx.doc, piece, seg, m_newName, &why)) return {Step::State::Cancelled, {}, why};
            return {Step::State::Done, {}, r + " is now " + ctx.doc.find(piece)->pattern->name + "." + m_newName + "."};
        }
        return cont(said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter)
            return m_changes ? Step{Step::State::Done, {}, {}} : Step{Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            // A segment typed by name ("前片.seg3"), before or after Name=: named once both are given.
            if (in.text.find('=') == std::string::npos && in.text.find('.') != std::string::npos) {
                ObjectId piece = 0;
                int seg = 0;
                std::string why;
                if (!parseSegmentRef(ctx.doc, in.text, piece, seg, &why)) return cont(why);
                m_ref = {piece, seg};
                m_name = true;
            } else {
                std::string said;
                take(in.text, said);
                if (!said.empty()) return cont(said);
            }
            if (m_ref.first && !m_newName.empty()) {
                const Object* p = ctx.doc.find(m_ref.first);
                const PatternSegment* s = p && p->pattern ? segmentOf(*p->pattern, m_ref.second) : nullptr;
                if (!s) return cont("That segment is gone.");
                const std::string before = p->pattern->name + "." + s->name;
                std::string why;
                if (!renameSegment(ctx.doc, m_ref.first, m_ref.second, m_newName, &why)) return cont(why);
                m_ref = {};
                ++m_changes;
                return {Step::State::Done, {}, before + " is now " + p->pattern->name + "." + m_newName + "."};
            }
            return cont({});
        }
        if (in.kind != Input::Kind::Curve) return cont({});
        const Object* p = in.object ? pieceFor(ctx.doc, ObjectId(in.object)) : nullptr;
        if (!p || !in.point.IsValid()) return cont("Click on a pattern piece.");
        std::string why, made;
        if (m_name) {
            if (m_newName.empty()) return cont("Type the name first (Name=领口), then click the segment.");
            const int seg = segmentAt(ctx.doc, *p, in.point);
            const std::string before = p->pattern->name + "." + segmentOf(*p->pattern, seg)->name;
            if (!renameSegment(ctx.doc, p->id, seg, m_newName, &why)) return cont(why);
            ++m_changes;
            return cont(before + " is now " + p->pattern->name + "." + m_newName + ".");
        }
        if (!splitSegment(ctx.doc, p->id, in.point, &why, &made)) return cont(why);
        ++m_changes;
        return cont("Split: the new segment is " + made + ".");
    }

private:
    bool m_name = false;
    std::string m_newName;
    std::pair<ObjectId, int> m_ref{0, 0};  // a segment typed by name, waiting for Name=
    int m_changes = 0;

    void take(const std::string& text, std::string& said)
    {
        const auto [k, v] = splitAssign(text);
        const std::string key = lowerOf(k);
        if (key == "mode") {
            if (lowerOf(v) == "split") m_name = false;
            else if (lowerOf(v) == "name") m_name = true;
            else said += "Mode is Split or Name. ";
        } else if (key == "name" && text.find('=') != std::string::npos) {
            m_newName = v;
            m_name = true;
        } else if (key == "split") {
            m_name = false;
        } else {
            said += "Unknown option " + k + ". ";
        }
    }
    Step cont(std::string msg) const
    {
        Prompt p;
        p.text = m_name ? "Click the segment to name " + (m_newName.empty() ? std::string("(Name= first)") : "\"" + m_newName + "\"") + ". Press Enter when done"
                        : "Click on a pattern piece where it splits. Press Enter when done";
        p.pickCurve = true;
        p.options = {{"Mode", m_name ? "Name" : "Split"}, {"Name", m_newName}};
        return {Step::State::Continue, p, std::move(msg)};
    }
};

// ---- ArrangePieces ----------------------------------------------------------------------------------------------------

class ArrangePiecesCommand : public Command {
public:
    const char* name() const override { return "ArrangePieces"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w, said;
        while (is >> w) take(w, said);
        for (ObjectId id : ctx.doc.selected())
            if (const Object* p = pieceFor(ctx.doc, id); p && std::find(m_pieces.begin(), m_pieces.end(), p->id) == m_pieces.end()) m_pieces.push_back(p->id);
        if (m_pieces.empty())
            for (const Object* p : pieceObjects(ctx.doc)) m_pieces.push_back(p->id);
        if (m_pieces.empty()) return {Step::State::Cancelled, {}, "There are no pattern pieces (Pattern makes them)."};
        if (m_around && !ctx.optionsWaiting) return apply(ctx, m_around);
        ctx.doc.setSelection({});
        return cont(said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            take(in.text, said);
            if (m_around) return apply(ctx, m_around);
            return cont(said);
        }
        if (in.kind == Input::Kind::Enter) {
            ObjectId around = 0;
            for (ObjectId id : ctx.doc.selected())
                if (!pieceFor(ctx.doc, id)) around = id;
            return apply(ctx, around);
        }
        return cont({});
    }

private:
    std::vector<ObjectId> m_pieces;
    ObjectId m_around = 0;
    double m_gap = 50;

    void take(const std::string& text, std::string& said)
    {
        const auto [k, v] = splitAssign(text);
        const std::string key = lowerOf(k);
        if (key == "gap") {
            if (auto n = parseNumber(v); n && *n >= 0) m_gap = *n;
            else said += "Gap is a length, 0 or more. ";
        } else if (key == "around") {
            if (auto n = parseNumber(v); n && *n > 0) m_around = ObjectId(*n);
            else said += "Around is an object's id. ";
        } else {
            said += "Unknown option " + k + ". ";
        }
    }
    Step cont(std::string msg) const
    {
        Prompt p;
        p.text = "Select the object to arrange " + std::to_string(m_pieces.size()) + " pieces around (Enter alone: round the origin)";
        p.selectObjects = true;
        p.options = {{"Gap", std::to_string(m_gap)}};
        if (p.options[0].value.find('.') != std::string::npos) {
            while (p.options[0].value.back() == '0') p.options[0].value.pop_back();
            if (p.options[0].value.back() == '.') p.options[0].value.pop_back();
        }
        return {Step::State::Continue, p, std::move(msg)};
    }
    Step apply(CommandContext& ctx, ObjectId around)
    {
        std::string why, said;
        if (!arrangeAround(ctx.doc, m_pieces, around, m_gap, &why, &said)) return {Step::State::Cancelled, {}, "ArrangePieces: " + why};
        return {Step::State::Done, {}, "Arranged " + std::string(around ? "around object " + std::to_string(around) : "round the origin") + ": " + said + "."};
    }
};

// ---- PatternView ------------------------------------------------------------------------------------------------------

class PatternViewCommand : public Command {
public:
    const char* name() const override { return "PatternView"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (ctx.viewAction && ctx.viewAction("patternview", 0)) return {Step::State::Done, {}, {}};
        return {Step::State::Cancelled, {}, "PatternView needs the window (the pattern view beside the 3D view)."};
    }
    Step input(CommandContext&, const Input&) override { return {Step::State::Cancelled, {}, {}}; }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Pattern", dn::PatternCommand())
DN_COMMAND("Seam", dn::SeamCommand())
DN_COMMAND("PatternSegment", dn::PatternSegmentCommand())
DN_COMMAND("ArrangePieces", dn::ArrangePiecesCommand())
DN_COMMAND("PatternView", dn::PatternViewCommand())
