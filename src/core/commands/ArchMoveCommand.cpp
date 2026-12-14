// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65B (docs/commands/batch65_arch_style_quality.md, "65B"): the ArchMove command. Selected masses (closed solids)
// become buildings in a style with one more signature move (core/arch/StyleMoves.h) added to the style's own: the move
// picked by name, where it acts (On= facades, Levels= storeys) and its parameters (Params= JSON, lengths in metres).
// The building is made as ArchStyle makes it (Building Rules with the style on its Style input), the masses hidden; the
// answer says what each move did and lists what could not be made (the moves' _gaps). One undo step.
//   ArchMove Move=light_slits Style=minimalism On=S Levels=upper     the selected masses (or select them, Enter)
//   ArchMove Move=stick_lattice Params={"orientation":"crossed","spacing":0.3}
//   ArchMove List                        the moves, grouped
//   ArchMove Describe=folded_roof        one move: what it does, where, its parameters
//   Masses=Hide (default) / Keep
// Move, Style, On and Levels are remembered between runs (a run works on its own copy, kept when it succeeds).
// Card 65G (the loop get_guide topic=style_loop teaches: build, check style_fit, add a move, check again):
//   KeepAs=my-ando   the style with the move kept in the document as my-ando (its parent the style it started from,
//                    the moves whole), so the next step is ArchMove Move=... Style=my-ando KeepAs=my-ando and check
//                    style_fit style=my-ando measures the parent's criteria; one undo step with the building
//   Replace=Yes      the buildings already made on these masses are taken away first; with no masses selected, the
//                    hidden masses under the buildings there are used (ArchStyle hid them). Neither is remembered.
#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchStyleOwn.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeGraph.h"

namespace dn {

namespace {

namespace st = dn::arch::style;
namespace mv = dn::arch::moves;

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Card 74C6: a command line (run_command, a command file) takes the quotes out of its words, so Params={"sag":1.5}
// arrives as {sag:1.5}: the bare words are quoted again (numbers, true, false and null left as they are).
std::string quotedWords(const std::string& v)
{
    std::string out;
    bool inQuote = false;
    for (size_t i = 0; i < v.size();) {
        const char c = v[i];
        if (c == '"') inQuote = !inQuote;
        if (!inQuote && (std::isalpha(static_cast<unsigned char>(c)) || c == '_')) {
            size_t j = i;
            while (j < v.size() && (std::isalnum(static_cast<unsigned char>(v[j])) || v[j] == '_' || v[j] == '-' || v[j] == '.')) ++j;
            const std::string w = v.substr(i, j - i);
            out += (w == "true" || w == "false" || w == "null") ? w : "\"" + w + "\"";
            i = j;
            continue;
        }
        out += c;
        ++i;
    }
    return out;
}

std::optional<dn::json::Value> paramsJson(const std::string& v, std::string* why = nullptr)
{
    if (auto p = dn::json::parse(v, why)) return p;
    return dn::json::parse(quotedWords(v), why);
}

struct Remembered {
    std::string move = "light_slits", style = "neutral", on, levels;
};
Remembered& remembered()
{
    static Remembered r;
    return r;
}

class ArchMoveCommand : public Command {
public:
    const char* name() const override { return "ArchMove"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_opt = remembered();  // this run's copy; written back when it succeeds
        m_params.clear();
        m_keep.clear();
        m_replace = false;
        m_listedOnly = false;
        st::syncDocument(ctx.doc);
        std::string said;
        std::istringstream is(args);
        std::string w;
        while (is >> w) {
            const Step s = option(w, said);
            if (s.state != Step::State::Continue) return s;
        }
        if (m_listedOnly) return {Step::State::Done, {}, said};
        if (!selectedMasses(ctx).empty() && !ctx.optionsWaiting) return make(ctx, said);
        if (m_replace && !ctx.optionsWaiting)
            if (const auto under = massesUnderBuildings(ctx.doc); !under.empty()) return make(ctx, said, under);
        return cont(said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            const Step s = option(in.text, said);
            if (s.state != Step::State::Continue) return s;
            if (m_listedOnly) return {Step::State::Done, {}, said};
            return cont(said);
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_listedOnly) return {Step::State::Done, {}, {}};
            if (selectedMasses(ctx).empty()) {
                if (m_replace)
                    if (const auto under = massesUnderBuildings(ctx.doc); !under.empty()) return make(ctx, {}, under);
                if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
                return cont("Select masses: closed solids (a box, an extrusion, 45B's masses).");
            }
            return make(ctx, {});
        }
        return cont({});
    }

private:
    Remembered m_opt;
    std::string m_params, m_keep;
    bool m_hide = true, m_listedOnly = false, m_replace = false;

    // Card 65G: the buildings in the document, each its pieces (user text Arch.Style, named "Building 2 / 3F / wall")
    // under the label their names give, with their box.
    struct Made {
        std::vector<ObjectId> ids;
        ON_BoundingBox box;
    };
    static std::map<std::string, Made> buildingsIn(const Document& doc)
    {
        std::map<std::string, Made> out;
        for (const Object& o : doc.objects()) {
            bool piece = false;
            for (const auto& [k, v] : o.userStrings) piece = piece || (k == "Arch.Style" && !v.empty());
            if (!piece || !o.geometry) continue;
            const std::string label = o.name.substr(0, o.name.find(" / "));
            Made& m = out[label];
            m.ids.push_back(o.id);
            ON_BoundingBox b;
            if (o.geometry->GetBoundingBox(b, false)) m.box.Union(b);
        }
        return out;
    }
    // A building stands on a mass when its box's centre is over the mass's box in plan.
    static bool under(const ON_BoundingBox& mass, const ON_BoundingBox& building)
    {
        if (!mass.IsValid() || !building.IsValid()) return false;
        const ON_3dPoint c = building.Center();
        return c.x >= mass.m_min.x && c.x <= mass.m_max.x && c.y >= mass.m_min.y && c.y <= mass.m_max.y;
    }
    static std::vector<ObjectId> massesUnderBuildings(const Document& doc)
    {
        const auto made = buildingsIn(doc);
        std::vector<ObjectId> out;
        for (const Object& o : doc.objects()) {
            if (!o.hidden || !o.geometry) continue;
            bool piece = false;
            for (const auto& [k, v] : o.userStrings) piece = piece || k == "Arch.Style";
            if (piece) continue;
            const ON_Brep* b = ON_Brep::Cast(o.geometry.get());
            const ON_Extrusion* e = ON_Extrusion::Cast(o.geometry.get());
            if (!((b && b->IsSolid()) || (e && e->IsSolid()))) continue;
            ON_BoundingBox mb;
            if (!o.geometry->GetBoundingBox(mb, false)) continue;
            for (const auto& [label, m] : made)
                if (under(mb, m.box)) {
                    out.push_back(o.id);
                    break;
                }
        }
        return out;
    }

    Prompt prompt() const
    {
        Prompt p;
        p.text = "Select masses to make into buildings with the move. Press Enter when done";
        p.selectObjects = true;
        p.enterAfterOptions = true;
        p.options = {{"Move", m_opt.move}, {"Style", m_opt.style}, {"On", m_opt.on}, {"Levels", m_opt.levels}, {"Params", m_params},
                     {"Masses", m_hide ? "Hide" : "Keep"}, {"KeepAs", m_keep}, {"Replace", m_replace ? "Yes" : "No"}, {"List", ""}, {"Describe", ""}};
        return p;
    }
    Step cont(std::string msg) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

    std::vector<ObjectId> selectedMasses(const CommandContext& ctx) const
    {
        std::vector<ObjectId> out;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            const ON_Geometry* g = o ? o->geometry.get() : nullptr;
            const ON_Brep* b = ON_Brep::Cast(g);
            const ON_Extrusion* e = ON_Extrusion::Cast(g);
            if ((b && b->IsSolid()) || (e && e->IsSolid())) out.push_back(id);
        }
        return out;
    }

    Step option(const std::string& text, std::string& said)
    {
        const size_t eq = text.find('=');
        const std::string key = lowerOf(eq == std::string::npos ? text : text.substr(0, eq)), value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        if (key == "list") {
            said += mv::movesText();
            m_listedOnly = true;
            return cont(said);
        }
        if (key == "describe") {
            const mv::Info* i = mv::info(value.empty() ? m_opt.move : value);
            if (!i) said += "ArchMove: no move \"" + value + "\" (ArchMove List names them).";
            else said += i->op + " (" + i->whatZh + ", " + i->group + "): " + i->what + "\n  Where: " + i->where + "\n  Parameters: " + i->params;
            m_listedOnly = true;
            return cont(said);
        }
        if (key == "move") {
            if (!mv::info(value)) {
                said += "ArchMove: no move \"" + value + "\" (ArchMove List names them).";
                return cont(said);
            }
            m_opt.move = value, m_listedOnly = false;
            return cont(said);
        }
        if (key == "style") {
            st::Json s;
            std::string why;
            if (!st::resolve(value, s, why)) {
                said += "ArchMove: " + why + ".";
                return cont(said);
            }
            m_opt.style = value, m_listedOnly = false;
            return cont(said);
        }
        if (key == "on") return m_opt.on = value == "-" ? std::string() : value, cont(said);
        if (key == "levels") return m_opt.levels = value == "-" ? std::string() : value, cont(said);
        if (key == "params") {
            if (!value.empty()) {
                std::string why;
                const auto p = paramsJson(value, &why);
                if (!p || !p->isObject()) {
                    said += "ArchMove: Params is a group of fields in JSON with no spaces ({\"width\":0.3}).";
                    return cont(said);
                }
            }
            m_params = value;
            return cont(said);
        }
        if (key == "keepas") {  // card 65G
            m_keep = value == "-" ? std::string() : value;
            return cont(said);
        }
        if (key == "replace") {  // card 65G
            const std::string v = lowerOf(value);
            if (v == "yes" || v == "no" || v.empty()) m_replace = v != "no";
            else said += "ArchMove: Replace is Yes or No.";
            return cont(said);
        }
        if (key == "masses") {
            const std::string v = lowerOf(value);
            if (v == "hide" || v == "keep") m_hide = v == "hide";
            else said += "ArchMove: Masses is Hide or Keep.";
            return cont(said);
        }
        said += "ArchMove: unknown input \"" + text + "\" (Move=, Style=, On=, Levels=, Params=, Masses=Hide|Keep, KeepAs=ID, Replace=Yes|No, List, Describe=).";
        return cont(said);
    }

    Step make(CommandContext& ctx, std::string said, std::vector<ObjectId> masses = {})
    {
        if (masses.empty()) masses = selectedMasses(ctx);
        st::Json style;
        std::string why;
        if (!st::resolve(m_opt.style.empty() ? std::string("neutral") : m_opt.style, style, why)) return cont(said + "ArchMove: " + why + ".");
        st::Json move = st::Json::object();
        if (!m_params.empty())
            if (const auto p = paramsJson(m_params); p && p->isObject()) move = *p;
        move.set("op", st::Json::string(m_opt.move));
        if (!m_opt.on.empty()) move.set("on", st::Json::string(m_opt.on));
        if (!m_opt.levels.empty()) move.set("levels", st::Json::string(m_opt.levels));
        st::Json withIt;
        if (!mv::withMove(style, move, withIt, why)) return cont(said + "ArchMove: " + why + ".");
        for (const std::string& w : st::validate(withIt))
            if (w.rfind("moves", 0) == 0) return cont(said + "ArchMove: " + w + ".");
        // Card 65G: KeepAs= the style with the move as a document style: its parent the style it started from (or that
        // style's own parent when it is the one kept), the moves whole; checked before anything is built.
        st::Json kept;
        if (!m_keep.empty()) {
            const std::string base = style.str("id");
            if (base.empty() || style.get("_mixed")) return cont(said + "ArchMove: KeepAs= needs a style by its id (not a mix or JSON) to start from.");
            st::Json own = st::Json::object();
            if (const std::string t = st::ownStyleText(base); !t.empty() && base == m_keep)
                if (const auto j = dn::json::parse(t); j && j->isObject()) own = *j;
            own.set("id", st::Json::string(m_keep));
            if (base != m_keep) {
                own.set("parent", st::Json::string(base));
                st::Json about = st::Json::object();
                about.set("name", st::Json::string(st::text(style, "about", "name", base) + " + moves"));
                about.set("name_zh", st::Json::string(st::text(style, "about", "name_zh", base) + "（加手法）"));
                own.set("about", about);
            }
            if (const st::Json* mvLayer = withIt.get("moves")) own.set("moves", *mvLayer);
            if (!st::checkOwn(own, kept, why)) return cont(said + "ArchMove: KeepAs=" + m_keep + ": " + why + ".");
            withIt.set("id", st::Json::string(kept.str("id")));
        }
        nodes::Graph g;
        const nodes::NodeId id = g.add("arch.building");
        nodes::Data in;
        for (ObjectId m : masses)
            if (const Object* o = ctx.doc.find(m)) in.push_back(nodes::Value::geometry(o->geometry));
        g.setValue(id, "Masses", in);
        g.setValue(id, "Style", {nodes::Value::text(dn::json::write(withIt))});
        g.setValue(id, "Unit Plans", {nodes::Value::text("off")});
        nodes::EvalContext ec;
        ec.model = &ctx.doc;
        nodes::Evaluator ev(g);
        ev.runAll(ec);
        const nodes::NodeState* state = g.state(id);
        if (!state || !state->error.empty()) return cont(said + "ArchMove: " + (state ? state->error : std::string("not made")));
        // Card 65G: Replace=Yes takes the buildings made on these masses before away (in this undo step).
        int replaced = 0;
        if (m_replace) {
            std::vector<ON_BoundingBox> boxes;
            for (ObjectId m : masses)
                if (const Object* o = ctx.doc.find(m); o && o->geometry) {
                    ON_BoundingBox b;
                    if (o->geometry->GetBoundingBox(b, false)) boxes.push_back(b);
                }
            for (const auto& [label, m] : buildingsIn(ctx.doc))
                if (std::any_of(boxes.begin(), boxes.end(), [&](const ON_BoundingBox& b) { return under(b, m.box); })) {
                    for (ObjectId x : m.ids) ctx.doc.remove(x);
                    ++replaced;
                }
        }
        if (!m_keep.empty() && !st::putInDocument(ctx.doc, kept, why, "ArchMove")) return cont(said + "ArchMove: KeepAs=" + m_keep + ": " + why + ".");
        ctx.doc.holdUndo(true);
        const std::vector<ObjectId> made = nodes::bake(g, {id}, ctx.doc);
        ctx.doc.holdUndo(false);
        if (m_hide)
            for (ObjectId m : masses) ctx.doc.setState(m, true, false);
        remembered() = m_opt;  // the run worked: its options are kept for the next
        st::Json ops;
        std::string list;
        if (mv::movesOf(withIt, ops, why))
            for (size_t i = 0; i < ops.items.size(); ++i) list += (i ? ", " : "") + std::to_string(i + 1) + " " + ops.items[i].str("op");
        std::string msg = said + "ArchMove: " + m_opt.move + " added to " + st::text(style, "about", "name", style.str("id", "neutral")) + " (" +
                          std::to_string(made.size()) + " objects on the Building layers" + (m_hide ? "; the masses are hidden" : "") + "). Moves in order: " + list + ".";
        int gaps = 0;
        for (const std::string& w : state->warnings) {
            msg += "\n  " + w;
            gaps += w.rfind("move ", 0) == 0 && w.find(" stepped down: ") == std::string::npos;
        }
        msg += gaps ? "\n  " + std::to_string(gaps) + " move(s) not made (_gaps above)." : "\n  Every move was made (or stepped down, said).";
        if (replaced) msg += "\n  Replaced " + std::to_string(replaced) + " building(s) made on these masses before.";
        if (!m_keep.empty())
            msg += "\n  Kept as the document's style " + kept.str("id") + " (parent " + kept.str("parent", "-") + "): next ArchMove Move=... Style=" + kept.str("id") +
                   " KeepAs=" + kept.str("id") + " Replace=Yes, and check checks=[\"style_fit\"] style=" + kept.str("id") + ".";
        return {Step::State::Done, {}, msg};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ArchMove", dn::ArchMoveCommand())
