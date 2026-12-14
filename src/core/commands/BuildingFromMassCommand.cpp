// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59C (docs/commands/batch59_curved_architecture.md, "59C" item 2): BuildingFromMass makes a selected mass (a closed
// polysurface, an extrusion, a SubD, a closed mesh; several selected are one building, as a pixel block's cells) into a
// building in one go: storeys and slabs on its true sections, walls its own surface, windows on it, its own top the
// roof, 51A floors for the schedule and a structure (core/arch/MassBuilding.h); all live: when the mass changes it is
// made again a second later.
//   select the mass, then  BuildingFromMass Style=zaha-hadid-late Structure=Regular Enter
// Card 59F: Facade=Auto (a curtain wall on tall, large, public and curved buildings), CurtainWall or Windows; the
// curtain wall's Module, System, Fins, Mullion, DoubleSkin, Grid and Planarize.
// Lengths (StoreyHeight, Module, Fins, Mullion) in model units.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/Tr.h"
#include "core/arch/MassBuilding.h"

namespace dn {

namespace {

namespace mb = dn::arch::massbuilding;

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
std::string number(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }

struct Opt {
    enum Type { Number, YesNo, Text };
    std::string name;
    Type type = Number;
    std::string value;                 // "" unset
    std::vector<std::string> choices;  // a Text option's words (empty: any)
};

class BuildingFromMassCommand : public Command {
public:
    BuildingFromMassCommand()
    {
        m_opts = {{"Style", Opt::Text, "", {}},
                  {"Function", Opt::Text, "Auto", {}},
                  {"Storeys", Opt::Number, "0", {}},
                  {"StoreyHeight", Opt::Number, "0", {}},
                  {"Walls", Opt::Text, "True", {"True", "Upright"}},
                  {"Panels", Opt::Text, "Flat", {"Flat", "Follow"}},
                  {"Window", Opt::Text, "Auto", {}},
                  {"Structure", Opt::Text, "Regular", {}},
                  {"Floors", Opt::YesNo, "Yes", {}},
                  {"Detail", Opt::Text, "Full", {"Full", "Simple"}},
                  {"Together", Opt::YesNo, "Yes", {}},
                  {"Live", Opt::YesNo, "Yes", {}},
                  {"HideMass", Opt::YesNo, "Yes", {}},
                  // Card 59F: the facade and its curtain wall (Module 0: 1.5 m; Fins 0: none; model units)
                  {"Facade", Opt::Text, "Auto", {"Auto", "CurtainWall", "Windows"}},
                  {"Module", Opt::Number, "0", {}},
                  {"System", Opt::Text, "Unitized", {"Unitized", "Stick"}},
                  {"Fins", Opt::Number, "0", {}},
                  {"Mullion", Opt::Number, "0", {}},  // the mullions' width (0: the system's own)
                  {"DoubleSkin", Opt::YesNo, "No", {}},
                  {"Grid", Opt::Text, "Auto", {"Auto", "Storey", "Curvature"}},
                  {"Planarize", Opt::YesNo, "No", {}},
                  {"PanelColours", Opt::YesNo, "No", {}},
                  // Card 48D: the mullions by a dynamic symmetry armature on each facade (Pick: 48D pick terms, no spaces)
                  {"Division", Opt::Text, "Module", {"Module", "Dynamic"}},
                  {"Root", Opt::Text, "Auto", {}},
                  {"Armature", Opt::Text, "Basic", {}},
                  {"Pick", Opt::Text, "", {}}};
    }
    const char* name() const override { return "BuildingFromMass"; }

    Step start(CommandContext& ctx, const std::string&) override
    {
        Prompt p = prompt();
        if (ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            if (m_waiting) {
                m_waiting.reset();
                return cont(prompt());
            }
            if (masses(ctx.doc).empty()) return cont(prompt(), tr("BuildingFromMass: select a mass (a closed polysurface, an extrusion, a SubD or a closed mesh), then press Enter."));
            return run(ctx);
        }
        if (in.kind == Input::Kind::Text) {
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
            return cont(prompt(), tr("BuildingFromMass: \"%1\" is no option (Style, Function, Storeys, StoreyHeight, Walls, Panels, Window, Structure, Floors, Detail, Together, Live, HideMass, Facade, Module, System, Fins, Mullion, DoubleSkin, Grid, Planarize, PanelColours, Division, Root, Armature, Pick).", in.text));
        }
        return cont(prompt());
    }

private:
    std::vector<Opt> m_opts;
    std::optional<std::string> m_waiting;

    Opt* opt(const std::string& n)
    {
        for (auto& o : m_opts)
            if (lower(o.name) == lower(n)) return &o;
        return nullptr;
    }
    std::string val(const std::string& n) { return opt(n) ? opt(n)->value : std::string(); }
    std::vector<OptionState> states() const
    {
        std::vector<OptionState> s;
        for (const auto& o : m_opts) s.push_back({o.name, o.value.empty() ? "-" : o.value});
        return s;
    }
    bool setOpt(Opt& o, const std::string& v, std::string& why)
    {
        if (o.type == Opt::Number) {
            const auto n = parseNumber(v);
            if (!n || *n < 0) {
                why = tr("%1 takes a number, 0 or more.", o.name);
                return false;
            }
            o.value = number(*n);
        } else if (o.type == Opt::YesNo) {
            const std::string l = lower(v);
            if (l != "yes" && l != "no" && l != "true" && l != "false") {
                why = tr("%1 is Yes or No.", o.name);
                return false;
            }
            o.value = l == "yes" || l == "true" ? "Yes" : "No";
        } else if (!o.choices.empty()) {
            for (const std::string& c : o.choices)
                if (lower(c) == lower(v)) {
                    o.value = c;
                    return true;
                }
            why = tr("%1 is one of: %2.", o.name, [&] {
                std::string all;
                for (const std::string& c : o.choices) all += (all.empty() ? "" : ", ") + c;
                return all;
            }());
            return false;
        } else {
            o.value = v == "-" ? std::string() : v;
        }
        return true;
    }
    std::optional<std::string> typedOption(const std::string& text)
    {
        if (m_waiting) {
            Opt* o = opt(*m_waiting);
            m_waiting.reset();
            std::string why;
            if (o && !setOpt(*o, text, why)) return why;
            return std::string();
        }
        const size_t eq = text.find('=');
        const std::string n = eq == std::string::npos ? text : text.substr(0, eq);
        Opt* o = opt(n);
        if (!o) return std::nullopt;
        std::string why;
        if (eq != std::string::npos) return setOpt(*o, text.substr(eq + 1), why) ? std::string() : why;
        if (o->type == Opt::YesNo) return setOpt(*o, o->value == "Yes" ? "No" : "Yes", why), std::string();
        if (o->choices.size() == 2) {  // two words: typing the name flips it
            o->value = o->value == o->choices[0] ? o->choices[1] : o->choices[0];
            return std::string();
        }
        m_waiting = o->name;
        return tr("%1 <%2>:", o->name, o->value.empty() ? "-" : o->value);
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = tr("Select the mass (a closed polysurface, an extrusion, a SubD or a closed mesh; several are one building), then press Enter");
        p.selectObjects = true;
        p.options = states();
        return p;
    }
    static std::vector<ObjectId> masses(const Document& doc)
    {
        std::vector<ObjectId> out;
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && mb::isMass(*o)) out.push_back(id);
        return out;
    }
    Step run(CommandContext& ctx)
    {
        Document& doc = ctx.doc;
        mb::Options o;
        o.style = val("Style");
        o.function = lower(val("Function").empty() ? std::string("auto") : val("Function"));
        o.storeys = int(std::lround(parseNumber(val("Storeys")).value_or(0)));
        o.storeyHeight = parseNumber(val("StoreyHeight")).value_or(0);
        o.walls = lower(val("Walls"));
        o.panels = lower(val("Panels"));
        o.window = lower(val("Window").empty() ? std::string("auto") : val("Window"));
        o.structure = val("Structure").empty() ? std::string("regular") : val("Structure");
        o.floors = val("Floors") == "Yes";
        o.detail = lower(val("Detail"));
        o.together = val("Together") == "Yes";
        o.live = val("Live") == "Yes";
        o.hideMass = val("HideMass") == "Yes";
        o.facade = lower(val("Facade").empty() ? std::string("auto") : val("Facade"));
        o.module = parseNumber(val("Module")).value_or(0);
        o.system = lower(val("System").empty() ? std::string("unitized") : val("System"));
        o.fins = parseNumber(val("Fins")).value_or(0);
        o.mullion = parseNumber(val("Mullion")).value_or(0);
        o.doubleSkin = val("DoubleSkin") == "Yes";
        o.grid = lower(val("Grid").empty() ? std::string("auto") : val("Grid"));
        o.planarize = val("Planarize") == "Yes";
        o.panelColours = val("PanelColours") == "Yes";
        o.division = lower(val("Division").empty() ? std::string("module") : val("Division"));
        o.root = val("Root").empty() ? std::string("auto") : val("Root");
        o.armature = lower(val("Armature").empty() ? std::string("basic") : val("Armature"));
        o.pick = val("Pick");
        const auto ids = masses(doc);
        const mb::Result r = mb::make(doc, ids, o);
        if (!r.ok) return done(tr("BuildingFromMass: %1.", r.why));
        return done(tr("BuildingFromMass: %1", r.said));
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("BuildingFromMass", dn::BuildingFromMassCommand())
