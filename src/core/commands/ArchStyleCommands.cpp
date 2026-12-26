// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49A (docs/commands/arch_styles.md): the ArchStyle command. Selected masses (closed solids) become buildings in a
// style, as Building Rules (arch.building) makes them with that style on its Style input; the masses are hidden. One
// undo step.
//   ArchStyle Style=classical            the selected masses (or select them, Enter)
//   ArchStyle Style=modernist Mix=chinese-courtyard:0.3     a mix (style:weight, comma separated; ;layer=style)
//   ArchStyle List                       the styles in the library
//   ArchStyle Describe=classical         a style's every layer
//   Masses=Hide (default) / Keep         what becomes of the masses
// Card 49F: Work=<a representative work> (its own features over the style; with no Style given its style is found),
// Save=<id> keeps a style of this document's in the user's styles (the settings folder's arch_styles); List shows the
// document's and the user's styles too.
// Card 65F: Strength=0-100 (%) the style at that share (its numbers toward the plain ones, fewer of its features;
// core/arch/ArchStrength.h); not remembered.
// Card 65C: Typology=Keep (default) / Regroup. Keep builds on the masses as they are and warns when one does not suit the
// style's type ("Beijing siheyuan is one storey of halls round a court; this mass is 12 m high, about 4 storeys");
// Regroup lays each mass's footprint out by the type (ArchTypology.h) as new masses on the mass's layer and builds on
// them; the original mass moves to the layer "Original masses" (never deleted). Remembered: a run works on its own copy,
// written back when it builds.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/arch/StyleMoves.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchFit.h"
#include "core/arch/ArchStyleOwn.h"
#include "core/arch/ArchStrength.h"  // card 65F
#include "core/arch/ArchTypology.h"
#include "core/arch/MassRoles.h"  // card 74C1
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/MassGroup.h"  // card 65F
#include "core/nodes/NodeGraph.h"

namespace dn {

namespace {

namespace st = dn::arch::style;

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string& rememberedStyle()
{
    static std::string s = "classical";
    return s;
}

// Card 65C: Typology= as last built with (Keep or Regroup).
bool& rememberedRegroup()
{
    static bool r = false;
    return r;
}

// The layer the regrouped masses' originals are kept on (made when first needed).
int originalMassLayer(Document& doc)
{
    for (size_t i = 0; i < doc.layers().size(); ++i)
        if (doc.layers()[i].name == dn::arch::fit::kOriginalMassLayer && doc.layers()[i].parent < 0) return int(i);
    Layer l = doc.newLayer();
    l.name = dn::arch::fit::kOriginalMassLayer;
    l.color = ON_Color(150, 150, 150);
    return doc.addLayer(l);
}

class ArchStyleCommand : public Command {
public:
    const char* name() const override { return "ArchStyle"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_style = rememberedStyle();
        m_regroup = rememberedRegroup();  // card 65C: this run's copy
        st::syncDocument(ctx.doc);  // card 49F: the document's own styles
        std::string said;
        std::istringstream is(args);
        std::string w;
        while (is >> w) {
            const Step s = option(ctx, w, said);
            if (s.state != Step::State::Continue) return s;
        }
        if (m_listedOnly) return {Step::State::Done, {}, said};
        // Options typed with the name come next (then Enter): build only once they are read.
        if (!selectedMasses(ctx).empty() && !ctx.optionsWaiting) return make(ctx, said);
        return cont(said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            const Step s = option(ctx, in.text, said);
            if (s.state != Step::State::Continue) return s;
            if (m_listedOnly) return {Step::State::Done, {}, said};  // List, Describe: said, done
            return cont(said);
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_listedOnly) return {Step::State::Done, {}, {}};
            if (selectedMasses(ctx).empty()) {
                if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
                return cont("Select masses: closed solids (a box, an extrusion, 45B's masses).");
            }
            return make(ctx, {});
        }
        return cont({});
    }

private:
    std::string m_style, m_mix, m_work;
    double m_strength = 1;  // card 65F: the style at this share (ArchStrength.h)
    bool m_styleTyped = false;
    bool m_hide = true, m_listedOnly = false;
    bool m_regroup = false;  // card 65C: Typology=Regroup

    Prompt prompt() const
    {
        Prompt p;
        p.text = "Select masses to make into buildings. Press Enter when done";
        p.selectObjects = true;
        p.enterAfterOptions = true;
        p.options = {{"Style", m_style}, {"Mix", m_mix}, {"Work", m_work}, {"Strength", std::to_string(int(std::lround(m_strength * 100)))}, {"Masses", m_hide ? "Hide" : "Keep"},
                     {"Typology", m_regroup ? "Regroup" : "Keep"}, {"List", ""}, {"Describe", ""}, {"Save", ""}};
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

    // An option typed: Style=, Mix=, Masses=, List, Describe=.
    Step option(CommandContext&, const std::string& text, std::string& said)
    {
        const size_t eq = text.find('=');
        const std::string key = lowerOf(eq == std::string::npos ? text : text.substr(0, eq)), value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        if (key == "list") {
            said += "Architectural styles (ArchStyle Style=ID; ArchStyle Describe=ID for one):";
            for (const std::string& id : st::libraryIds()) {
                st::Json s;
                std::string why;
                if (st::resolve(id, s, why)) said += "\n  " + st::oneLine(s);
            }
            if (const std::string own = st::ownList(); !own.empty()) said += "\nThis document's and your own styles:\n" + own;
            m_listedOnly = true;
            return cont(said);
        }
        if (key == "describe") {
            st::Json s;
            std::string why;
            if (!st::resolve(value.empty() ? m_style : value, s, why)) {
                said += "ArchStyle: " + why + ".";
                return cont(said);
            }
            said += st::describe(s);
            m_listedOnly = true;
            return cont(said);
        }
        if (key == "style") {
            st::Json s;
            std::string why;
            if (!st::resolve(value, s, why)) {
                said += "ArchStyle: " + why + ".";
                return cont(said);
            }
            m_style = value;
            m_styleTyped = true;
            rememberedStyle() = value;
            m_listedOnly = false;
            return cont(said);
        }
        if (key == "mix") {
            st::Mix m;
            std::string why;
            if (!st::readMix(value, m, why)) {
                said += "ArchStyle: " + why + ".";
                return cont(said);
            }
            m_mix = value;
            return cont(said);
        }
        if (key == "work") {  // card 49F: Work=Villa_Savoye (a name with spaces typed with _)
            m_work = value;
            std::replace(m_work.begin(), m_work.end(), '_', ' ');
            return cont(said);
        }
        if (key == "strength") {  // card 65F: 0-100 (%), not remembered
            char* end = nullptr;
            const double v = std::strtod(value.c_str(), &end);
            if (value.empty() || !end || *end != 0 || !std::isfinite(v) || v < 0 || v > 100) said += "ArchStyle: Strength is 0 to 100 (%).";
            else m_strength = v / 100;
            return cont(said);
        }
        if (key == "save") {  // card 49F: a document's style kept in the user's styles
            std::string path, why;
            if (!st::saveToUser(value.empty() ? m_style : value, path, why)) said += "ArchStyle: " + why + ".";
            else said += "ArchStyle: saved to " + path + "; every document finds it now (ArchStyle List).";
            m_listedOnly = true;
            return cont(said);
        }
        if (key == "typology") {  // card 65C
            const std::string v = lowerOf(value);
            if (v.empty()) m_regroup = !m_regroup;  // the name alone flips it
            else if (v == "keep" || v == "regroup") m_regroup = v == "regroup";
            else said += "ArchStyle: Typology is Keep or Regroup.";
            return cont(said);
        }
        if (key == "masses") {
            const std::string v = lowerOf(value);
            if (v == "hide" || v == "keep") m_hide = v == "hide";
            else said += "ArchStyle: Masses is Hide or Keep.";
            return cont(said);
        }
        said += "ArchStyle: unknown input \"" + text + "\" (Style=, Mix=, Work=, Strength=0-100, Masses=Hide|Keep, Typology=Keep|Regroup, List, Describe=, Save=).";
        return cont(said);
    }

    Step make(CommandContext& ctx, std::string said)
    {
        const std::vector<ObjectId> masses = selectedMasses(ctx);
        // The style as Architectural Style gives it: the name, mixed when asked.
        st::Json style;
        std::string why;
        // Card 49F: a work with no style typed finds its style (the architect's, or the period's, that lists it)
        std::string styleName = m_style;
        if (!m_work.empty() && !m_styleTyped)
            if (const auto ids = st::stylesWithWork(m_work); !ids.empty()) styleName = ids.front();
        if (!st::resolve(styleName, style, why)) return cont(said + "ArchStyle: " + why + ".");
        if (!m_mix.empty()) {
            st::Mix m;
            st::Json mixed;
            if (!st::readMix(m_mix, m, why) || !st::mix(style, m, mixed, why)) return cont(said + "ArchStyle: " + why + ".");
            style = mixed;
        }
        if (!m_work.empty()) {
            std::string names;
            if (!st::applyWork(style, m_work, names))
                return cont(said + "ArchStyle: the style has no work \"" + m_work + "\" (it has: " + (names.empty() ? std::string("none") : names) + ").");
        }
        if (m_strength < 0.999) style = st::atStrength(style, m_strength);  // card 65F
        // Card 65C: the type. Keep warns when a mass does not suit it; Regroup lays the footprints out by it.
        namespace ty = dn::arch::typology;
        const double unitsPerMetre = ON::UnitScale(ON::LengthUnitSystem::Meters, ctx.doc.units());
        const double tol = ctx.doc.absoluteTolerance();
        std::vector<std::shared_ptr<const ON_Geometry>> massGeoms;
        for (ObjectId m : masses)
            if (const Object* o = ctx.doc.find(m)) massGeoms.push_back(o->geometry);
        std::vector<std::string> typeLines;
        std::vector<ObjectId> buildOn = masses;
        std::vector<int> groupsOf;          // card 65F
        std::vector<std::string> rolesOf;
        bool regrouped = false;
        if (!m_regroup) {
            const ty::Judgement j = ty::judge(style, massGeoms, unitsPerMetre, tol);
            for (const std::string& l : j.en) typeLines.push_back(l);
        } else if (!ty::read(style).has) {
            typeLines.push_back(st::text(style, "about", "name", style.str("id")) + " has no typology layer: the masses are kept as they are.");
        } else {
            ty::Regrouped rg = ty::regroup(style, massGeoms, unitsPerMetre, tol);
            if (!rg.ok) return cont(said + "ArchStyle: Typology=Regroup: " + rg.why + ".");
            style = rg.style;
            groupsOf = rg.groups, rolesOf = rg.roles;
            // The new masses on each original's layer (the first's), the originals kept on their own layer.
            const Object* first = ctx.doc.find(masses.front());
            const int layer = first ? first->layer : -1;
            const int keepLayer = originalMassLayer(ctx.doc);
            buildOn.clear();
            for (const auto& b : rg.masses)
                if (const ObjectId nid = ctx.doc.add(*b, layer); nid) {
                    buildOn.push_back(nid);
                    ctx.doc.setObjectName(nid, "Regrouped mass");
                }
            for (ObjectId m : masses) {
                ctx.doc.setObjectLayer(m, keepLayer);
                ctx.doc.setState(m, true, false);  // kept for reference, out of the way
            }
            regrouped = true;
            typeLines.push_back("Typology=Regroup: " + rg.said + "; the original mass" + std::string(masses.size() == 1 ? " is" : "es are") + " kept on the layer \"" +
                                dn::arch::fit::kOriginalMassLayer + "\" (hidden).");
            massGeoms.clear();
            for (ObjectId m : buildOn)
                if (const Object* o = ctx.doc.find(m)) massGeoms.push_back(o->geometry);
        }
        // Card 73D: a mass's role (heavy, light) for the style's roles: its Arch.Role text, else a tag heavy / light
        // (or role:heavy ...; name_object add_tags).
        // Card 74C1: existing and new too, and the relation said on a mass (Arch.Relation, a tag relation:roof).
        std::vector<std::string> relationsOf(buildOn.size());
        std::vector<nodes::MassUse> usesOf(buildOn.size());
        if (!regrouped) {
            rolesOf.assign(buildOn.size(), std::string());
            for (size_t i = 0; i < buildOn.size(); ++i)
                if (const Object* o = ctx.doc.find(buildOn[i])) {
                    rolesOf[i] = dn::arch::roles::roleOf(o->tags, o->userStrings);
                    relationsOf[i] = dn::arch::roles::relationOf(o->tags, o->userStrings);
                    usesOf[i] = dn::arch::roles::useOf(o->tags, o->userStrings);  // card 74J / 74K: a use, storeys, windows said on the mass
                }
        }
        nodes::Graph g;
        const nodes::NodeId id = g.add("arch.building");
        const nodes::Data in = nodes::groupedMasses(massGeoms, groupsOf, rolesOf, relationsOf, usesOf);  // card 65F: separate halls one building
        g.setValue(id, "Masses", in);
        g.setValue(id, "Style", {nodes::Value::text(dn::json::write(style))});
        g.setValue(id, "Unit Plans", {nodes::Value::text("off")});  // the look of a style, not flats (Building Rules does those)
        nodes::EvalContext ec;
        ec.model = &ctx.doc;
        nodes::Evaluator ev(g);
        // 2026-12-23: what each of the style's moves did, said in the answer (below). ArchStyle said how many objects
        // it made and nothing of the moves: a move that could not be made on this mass (an atrium the plan is too
        // small for, a corner cut that is no knife edge) was left out or made otherwise in silence, and the one asking
        // (an AI client reads only this answer) took the building for the style as written.
        std::vector<std::string> moveLines;
        {
            struct Log {
                explicit Log(std::vector<std::string>* l) { dn::arch::moves::reportLog() = l; }
                ~Log() { dn::arch::moves::reportLog() = nullptr; }
            } log(&moveLines);
            ev.runAll(ec);
        }
        const nodes::NodeState* state = g.state(id);
        if (!state || !state->error.empty()) return cont(said + "ArchStyle: " + (state ? state->error : std::string("not made")));
        ctx.doc.holdUndo(true);  // the bake joins this command's undo step
        const std::vector<ObjectId> made = nodes::bake(g, {id}, ctx.doc);
        ctx.doc.holdUndo(false);
        if (m_hide)
            for (ObjectId m : buildOn) ctx.doc.setState(m, true, false);
        rememberedRegroup() = m_regroup;  // card 65C: written back now it has built
        long long buildings = 0;
        const auto* k = g.kindOf(id);
        if (k) {
            const int o = k->outputIndex("Buildings");
            if (o >= 0 && size_t(o) < state->outputs.size() && !state->outputs[size_t(o)].empty())
                if (const long long* n = state->outputs[size_t(o)][0].asInteger()) buildings = *n;
        }
        std::string msg = said + "ArchStyle: " + std::to_string(buildings) + (buildings == 1 ? " building" : " buildings") + " in the style " +
                          st::text(style, "about", "name", style.str("id")) + " (" + std::to_string(made.size()) + " objects on the Building layers)" +
                          (m_hide ? "; the masses are hidden." : ".");
        // Card 49F: a work laid on says what it changed (its own layers), not only its name.
        if (!m_work.empty())
            if (const st::Json* a = style.get("about"); a && a->get("works"))
                for (const st::Json& w : a->get("works")->items) {
                    if (lowerOf(w.str("name")) != lowerOf(m_work)) continue;
                    std::string layers;
                    if (const st::Json* o = w.get("overrides"); o && o->isObject())
                        for (const auto& [k, v] : o->fields) layers += (layers.empty() ? "" : ", ") + k;
                    msg += "\n  Work " + w.str("name") + ": its own " + (layers.empty() ? std::string("features are words only (nothing changed)") : layers) + " laid over the style";
                    if (const st::Json* f = w.get("features"); f && f->isArray() && !f->items.empty()) msg += " (" + f->items.front().s + ")";
                    msg += ".";
                }
        for (const std::string& w : state->warnings) msg += "\n  " + w;
        for (const std::string& l : typeLines) msg += "\n  " + l;
        if (!moveLines.empty()) {
            // Each line once (several buildings of one style say the same), the first 24.
            std::vector<std::string> once;
            for (const std::string& l : moveLines)
                if (std::find(once.begin(), once.end(), l) == once.end()) once.push_back(l);
            size_t done = 0;
            for (const std::string& l : once)
                if (l.find(": done") != std::string::npos) ++done;
            msg += "\n  The style's moves (" + std::to_string(done) + " of " + std::to_string(once.size()) + " done):";
            for (size_t i = 0; i < once.size() && i < 24; ++i) msg += "\n    " + once[i];
            if (once.size() > 24) msg += "\n    ... and " + std::to_string(once.size() - 24) + " more";
        }
        (void)regrouped;
        return {Step::State::Done, {}, msg};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ArchStyle", dn::ArchStyleCommand())
