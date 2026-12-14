// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50B (docs/commands/components.md section 7): placing components by real lengths (core/arch/Placement.h).
//   PlaceComponent Type=arch-window Host=3 Mode=Facade S=1200 Z=900     on a facade: along its section, above its base
//   PlaceComponent Type=sketch-opening Host=3 Mode=Plan X=5000 Y=4000    a skylight: put straight down onto the roof
//   PlaceComponent Type=arch-window Host=3 Mode=Point At=1000,-200,4500  a free point on the host and its normal
//   MoveComponent S=2400 (selected components; DS=, DZ= move by; Panel=, Width= ...)
//   ComponentPlacement [Json=Yes]                                         every placement, its state and why
// A placement that does not fit is refused with the reason and the nearest that fits; nothing is moved quietly.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/SketchModel.h"
#include "core/Tr.h"
#include "core/arch/ArchObject.h"
#include "core/arch/ComponentType.h"
#include "core/arch/OpeningAlign.h"
#include "core/arch/Placement.h"

namespace dn {

namespace {

namespace pl = dn::place;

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
    enum Type { Number, Choice, YesNo, Text };
    std::string name;
    Type type = Number;
    std::string value;  // "" unset
    std::vector<std::string> choices;
    bool remembered = false;
};

// Kept while the program runs: each command's remembered options (a run works on its own copy, written back on change).
std::map<std::string, std::string>& memory(const std::string& command)
{
    static std::map<std::string, std::map<std::string, std::string>> m;
    return m[command];
}

// An object named by its id ("12") or its name (any case, _ for spaces).
const Object* named(const Document& doc, const std::string& text)
{
    if (text.empty()) return nullptr;
    if (std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c); })) return doc.find(std::stoull(text));
    std::string want = lower(text);
    std::replace(want.begin(), want.end(), '_', ' ');
    for (const Object& o : doc.objects())
        if (!o.name.empty() && lower(o.name) == want) return &o;
    if (const Object* o = arch::byKey(doc, text)) return o;
    return nullptr;
}

class PlacementCommand : public Command {
public:
    explicit PlacementCommand(const char* name) : m_name(name) {}
    const char* name() const override { return m_name; }

protected:
    void addOpt(Opt o)
    {
        if (o.remembered)
            if (auto it = memory(m_name).find(o.name); it != memory(m_name).end()) o.value = it->second;
        m_opts.push_back(std::move(o));
    }
    Opt* opt(const std::string& n)
    {
        for (auto& o : m_opts)
            if (lower(o.name) == lower(n)) return &o;
        return nullptr;
    }
    const Opt* opt(const std::string& n) const { return const_cast<PlacementCommand*>(this)->opt(n); }
    std::string val(const std::string& n) const
    {
        const Opt* o = opt(n);
        return o ? o->value : std::string();
    }
    std::optional<double> numVal(const std::string& n) const
    {
        const std::string v = val(n);
        return v.empty() ? std::nullopt : parseNumber(v);
    }
    std::vector<OptionState> states() const
    {
        std::vector<OptionState> s;
        for (const auto& o : m_opts) s.push_back({o.name, o.value.empty() ? "Default" : o.value});
        return s;
    }
    bool setOpt(Opt& o, const std::string& v, std::string& why)
    {
        if (o.type == Opt::Number) {
            if (lower(v) == "default" || lower(v) == "auto") {
                o.value.clear();
            } else {
                const auto n = parseNumber(v);
                if (!n) {
                    why = tr("%1 takes a number.", o.name);
                    return false;
                }
                o.value = number(*n);
            }
        } else if (o.type == Opt::YesNo) {
            const std::string l = lower(v);
            if (l != "yes" && l != "no" && l != "true" && l != "false") {
                why = tr("%1 is Yes or No.", o.name);
                return false;
            }
            o.value = l == "yes" || l == "true" ? "Yes" : "No";
        } else if (o.type == Opt::Choice) {
            bool ok = false;
            for (const auto& c : o.choices)
                if (lower(c) == lower(v)) o.value = c, ok = true;
            if (!ok) {
                std::string list;
                for (const auto& c : o.choices) list += (list.empty() ? "" : ", ") + c;
                why = tr("%1 is one of %2.", o.name, list);
                return false;
            }
        } else {
            o.value = v;
        }
        if (o.remembered) memory(m_name)[o.name] = o.value;
        return true;
    }
    // "Name=Value", or a name (the value comes next; Yes/No and choices change at once). nullopt: no option.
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
        if (o->type == Opt::Choice && !o->choices.empty()) {
            auto it = std::find(o->choices.begin(), o->choices.end(), o->value);
            const size_t next = it == o->choices.end() ? 0 : size_t(it - o->choices.begin() + 1) % o->choices.size();
            setOpt(*o, o->choices[next], why);
            return std::string();
        }
        m_waiting = o->name;
        return tr("%1 <%2>:", o->name, o->value.empty() ? "Default" : o->value);
    }
    // Level=, Axis= as lasting ids (empty with `why` when not found).
    std::string levelKey(const Document& doc, const std::string& v, std::string& why) const
    {
        const Object* o = named(doc, v);
        if (!o || arch::kindOf(*o) != arch::Kind::Level) {
            why = tr("There is no level %1 (a 35A level, by name or id).", v);
            return {};
        }
        return arch::key(o->uuid);
    }
    std::string axisKey(const Document& doc, const std::string& v, std::string& why) const
    {
        const Object* o = named(doc, v);
        const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!o || (arch::kindOf(*o) != arch::Kind::Grid && !(c && c->IsLinear()))) {
            why = tr("There is no axis %1 (a 35A grid line or a line, by name or id).", v);
            return {};
        }
        return arch::key(o->uuid);
    }
    static std::string refusal(const pl::Result& r, const char* cmd)
    {
        std::string s = std::string(cmd) + ": refused: " + r.why + ".";
        if (!r.nearest.empty()) s += " " + tr("Nearest that fits: %1.", r.nearest);
        return s;
    }

    const char* m_name;
    std::vector<Opt> m_opts;
    std::optional<std::string> m_waiting;
};

// ================================================================================================== PlaceComponent

class PlaceComponentCommand : public PlacementCommand {
public:
    PlaceComponentCommand() : PlacementCommand("PlaceComponent")
    {
        addOpt({"Type", Opt::Text, "arch-window", {}, true});
        addOpt({"Host", Opt::Text, "", {}, false});
        addOpt({"Mode", Opt::Choice, "Facade", {"Facade", "Plan", "Point"}, true});
        for (const char* n : {"S", "Z"}) addOpt({n, Opt::Number, "", {}, false});
        addOpt({"Level", Opt::Text, "", {}, false});
        addOpt({"From", Opt::Choice, "Corner", {"Corner", "Axis"}, true});
        addOpt({"Corner", Opt::Number, "", {}, false});
        addOpt({"Axis", Opt::Text, "", {}, false});
        addOpt({"Piece", Opt::Number, "", {}, false});
        for (const char* n : {"X", "Y"}) addOpt({n, Opt::Number, "", {}, false});
        addOpt({"At", Opt::Text, "", {}, false});
        for (const char* n : {"Width", "Height"}) addOpt({n, Opt::Number, "", {}, false});
        addOpt({"Panel", Opt::Choice, "Flat", {"Flat", "Follow"}, true});
        addOpt({"Depth", Opt::Number, "", {}, false});
        addOpt({"CornerGap", Opt::Number, "", {}, false});
    }
    Step start(CommandContext& ctx, const std::string&) override
    {
        // One selected object that can hold components is the host.
        const auto sel = ctx.doc.selected();
        if (sel.size() == 1)
            if (const Object* o = ctx.doc.find(sel[0]); o && !pl::isPlaced(*o) && !arch::isArch(*o) ? canHost(*o) : (o && arch::kindOf(*o) == arch::Kind::Wall))
                m_host = sel[0];
        Prompt p = prompt();
        if (ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return place(ctx, std::nullopt);
        if (in.kind == Input::Kind::Face || in.kind == Input::Kind::Edge) {
            m_host = in.object;
            return place(ctx, in.point);
        }
        if (in.kind == Input::Kind::Text) {
            if (!m_waiting)
                if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return place(ctx, *p);
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
            return cont(prompt(), tr("PlaceComponent: unknown input \"%1\" (options are Name=Value; a point is x,y,z).", in.text));
        }
        if (in.kind == Input::Kind::Point) return place(ctx, in.point);
        return cont(prompt());
    }

private:
    ObjectId m_host = 0;

    static bool canHost(const Object& o)
    {
        const ON_Geometry* g = o.geometry.get();
        if (const ON_Brep* b = ON_Brep::Cast(g)) return b->IsSolid() || SketchModel::isSketch(*g);
        return ON_Extrusion::Cast(g) != nullptr;
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_host ? tr("Type where it goes (S= Z=, X= Y=, or At=x,y,z) or click the host, then press Enter")
                        : tr("Click the host where the component goes (or Host=ID and S= Z=, X= Y=, At=), then press Enter");
        p.pickFaces = true;
        p.options = states();
        return p;
    }
    Step place(CommandContext& ctx, std::optional<ON_3dPoint> at)
    {
        Document& doc = ctx.doc;
        pl::Request r;
        r.type = val("Type");
        std::string why;
        if (const std::string h = val("Host"); !h.empty()) {
            const Object* o = named(doc, h);
            if (!o) return cont(prompt(), tr("PlaceComponent: there is no object %1 (Host= takes an id or a name).", h));
            r.host = o->id;
        } else {
            r.host = m_host;
        }
        if (!r.host) return cont(prompt(), tr("PlaceComponent: give the host: Host=ID, select it first, or click it."));
        const std::string mode = lower(val("Mode"));
        r.at.mode = mode == "plan" ? pl::Mode::Plan : mode == "point" ? pl::Mode::Point : pl::Mode::Facade;
        r.at.panel = lower(val("Panel")) == "follow" ? pl::Panel::Follow : pl::Panel::Flat;
        r.at.from = lower(val("From")) == "axis" ? pl::From::Axis : pl::From::Corner;
        if (auto v = numVal("S")) r.at.s = *v, r.haveS = true;
        if (auto v = numVal("Z")) r.at.z = *v, r.haveZ = true;
        if (auto v = numVal("Corner")) r.at.corner = int(std::lround(*v));
        if (auto v = numVal("Piece")) r.at.piece = int(std::lround(*v));
        if (auto x = numVal("X"), y = numVal("Y"); x || y) {
            if (!x || !y) return done(tr("PlaceComponent: give both X= and Y=."));
            r.at.x = *x, r.at.y = *y, r.haveXY = true;
        }
        if (auto v = numVal("Depth")) r.at.depth = *v;
        if (auto v = numVal("CornerGap")) r.at.cornerGap = *v;
        if (const std::string lv = val("Level"); !lv.empty()) {
            r.at.level = levelKey(doc, lv, why);
            if (r.at.level.empty()) return done("PlaceComponent: " + why);
        }
        if (const std::string ax = val("Axis"); !ax.empty()) {
            r.at.axis = axisKey(doc, ax, why);
            if (r.at.axis.empty()) return done("PlaceComponent: " + why);
            r.at.from = pl::From::Axis;
        }
        if (r.at.from == pl::From::Axis && r.at.axis.empty()) return done(tr("PlaceComponent: From=Axis needs Axis= (a grid line's name or id)."));
        if (const std::string a = val("At"); !a.empty()) {
            auto p = parsePoint(a, ctx.cplane, ctx.lastPoint);
            if (!p) return done(tr("PlaceComponent: At= takes a point x,y,z."));
            at = *p;
        }
        if (at) r.near = *at;
        for (const char* k : {"Width", "Height"})
            if (auto v = numVal(k)) r.sizes.set(lower(k), json::Value::number(*v));
        const pl::Result res = pl::place(doc, r);
        if (!res.ok) return done(refusal(res, "PlaceComponent"));
        doc.setSelection({res.id});
        return done("PlaceComponent: " + res.said);
    }
};

// ================================================================================================== MoveComponent

class MoveComponentCommand : public PlacementCommand {
public:
    MoveComponentCommand() : PlacementCommand("MoveComponent")
    {
        addOpt({"Id", Opt::Text, "", {}, false});
        for (const char* n : {"S", "Z", "DS", "DZ"}) addOpt({n, Opt::Number, "", {}, false});
        addOpt({"Level", Opt::Text, "", {}, false});
        addOpt({"From", Opt::Choice, "", {"Corner", "Axis"}, false});
        addOpt({"Corner", Opt::Number, "", {}, false});
        addOpt({"Axis", Opt::Text, "", {}, false});
        addOpt({"Piece", Opt::Number, "", {}, false});
        for (const char* n : {"X", "Y", "DX", "DY"}) addOpt({n, Opt::Number, "", {}, false});
        addOpt({"At", Opt::Text, "", {}, false});
        for (const char* n : {"Width", "Height"}) addOpt({n, Opt::Number, "", {}, false});
        addOpt({"Panel", Opt::Choice, "", {"Flat", "Follow"}, false});
        addOpt({"Depth", Opt::Number, "", {}, false});
        addOpt({"CornerGap", Opt::Number, "", {}, false});
        // Card ALIGN (the user, 2026-12-07): the sill and head, the centre line, or both, of another placed window or door.
        addOpt({"AlignTo", Opt::Text, "", {}, false});
        addOpt({"Align", Opt::Choice, "", {"Both", "Heights", "Centre"}, false});
    }
    Step start(CommandContext& ctx, const std::string&) override
    {
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && (pl::isPlaced(*o) || arch::kindOf(*o) == arch::Kind::Door || arch::kindOf(*o) == arch::Kind::Window))
                m_ids.push_back(id);
        Prompt p = prompt();
        p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return apply(ctx);
        if (in.kind == Input::Kind::Text) {
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
            return cont(prompt(), tr("MoveComponent: unknown input \"%1\" (options are Name=Value).", in.text));
        }
        return cont(prompt());
    }

private:
    std::vector<ObjectId> m_ids;
    Prompt prompt() const
    {
        Prompt p;
        p.text = tr("Type the new placement (S= Z= DS= DZ=, X= Y=, At=, Panel= Width= ...), then press Enter");
        p.options = states();
        return p;
    }
    Step apply(CommandContext& ctx)
    {
        Document& doc = ctx.doc;
        std::vector<ObjectId> ids = m_ids;
        if (const std::string id = val("Id"); !id.empty()) {
            const Object* o = named(doc, id);
            if (!o) return done(tr("MoveComponent: there is no object %1.", id));
            ids = {o->id};
        }
        if (ids.empty()) return done(tr("MoveComponent: select placed components (or 35A doors and windows) first, or give Id=."));
        json::Value patch = json::Value::object();
        std::string why;
        for (const char* k : {"S", "Z", "DS", "DZ", "Corner", "Piece", "X", "Y", "DX", "DY", "Width", "Height", "Depth"})
            if (auto v = numVal(k)) patch.set(lower(k), json::Value::number(*v));
        if (auto v = numVal("CornerGap")) patch.set("corner_gap", json::Value::number(*v));
        if (const std::string f = val("From"); !f.empty()) patch.set("from", json::Value::string(lower(f)));
        if (const std::string p = val("Panel"); !p.empty()) patch.set("panel", json::Value::string(lower(p)));
        if (const std::string lv = val("Level"); !lv.empty()) {
            const std::string k = levelKey(doc, lv, why);
            if (k.empty()) return done("MoveComponent: " + why);
            patch.set("level", json::Value::string(k));
        }
        if (const std::string ax = val("Axis"); !ax.empty()) {
            const std::string k = axisKey(doc, ax, why);
            if (k.empty()) return done("MoveComponent: " + why);
            patch.set("axis", json::Value::string(k));
            if (!patch.get("from")) patch.set("from", json::Value::string("axis"));
        }
        if (const std::string a = val("At"); !a.empty()) {
            auto p = parsePoint(a, ctx.cplane, ctx.lastPoint);
            if (!p) return done(tr("MoveComponent: At= takes a point x,y,z."));
            json::Value pt = json::Value::array();
            for (double v : {p->x, p->y, p->z}) pt.push(json::Value::number(v));
            patch.set("point", std::move(pt));
            // In plan: x and y; on a facade: s and z read from the point (as PlaceComponent does).
            patch.set("at_given", json::Value::boolean(true));
        }
        // Card ALIGN: AlignTo= another placed window or door (each component's own change, worked out below).
        ObjectId alignTo = 0;
        pl::AlignWhat alignWhat = pl::AlignWhat::Both;
        if (const std::string a = val("AlignTo"); !a.empty()) {
            const Object* t = named(doc, a);
            if (!t) return done(tr("MoveComponent: there is no object %1 to line up with.", a));
            alignTo = t->id;
            if (const std::string w = val("Align"); !w.empty())
                if (auto x = pl::alignWhatOf(w)) alignWhat = *x;
        }
        if (patch.fields.empty() && !alignTo) return done(tr("MoveComponent: nothing to change (S=, Z=, DS=, DZ=, X=, Y=, At=, Panel=, Width= ...)."));
        std::string said;
        int moved = 0;
        for (ObjectId id : ids) {
            json::Value p = patch;
            if (alignTo) {
                const pl::AlignPatch a = pl::alignPatch(doc, id, alignTo, alignWhat);
                if (!a.ok) {
                    said += (said.empty() ? "" : "\n") + std::string("MoveComponent: ") + a.why + ".";
                    continue;
                }
                if (a.across) p.set("ds", json::Value::number(a.ds));
                if (a.up && std::abs(a.dz) > 0) p.set("dz", json::Value::number(a.dz));
                if (a.height > 0) p.set("height", json::Value::number(a.height));
                if (p.fields.empty()) continue;
            }
            if (patch.get("at_given")) {
                // At= on a facade or in plan: the coordinates read from the point.
                json::Value q = json::Value::object();
                for (const auto& [k, v] : patch.fields)
                    if (k != "at_given" && k != "point") q.set(k, v);
                const Object* o = doc.find(id);
                const Info d = o ? pl::details(doc, *o) : Info();
                const Info* m = d.get("mode");
                const json::Value* pt = patch.get("point");
                const ON_3dPoint P(pt->items[0].n, pt->items[1].n, pt->items[2].n);
                if (m && m->text == "plan") q.set("x", json::Value::number(P.x)), q.set("y", json::Value::number(P.y));
                else if (m && m->text == "point") q.set("point", *pt);
                else {
                    const pl::Result r = pl::locate(doc, id, P, q);
                    if (!r.ok) {
                        said += (said.empty() ? "" : "\n") + refusal(r, "MoveComponent");
                        continue;
                    }
                }
                p = q;
            }
            const pl::Result r = pl::move(doc, id, p);
            if (r.ok) ++moved, said += (said.empty() ? "" : "\n") + std::string("MoveComponent: ") + r.said;
            else said += (said.empty() ? "" : "\n") + refusal(r, "MoveComponent");
        }
        return done(said);
    }
};

// ================================================================================================== ComponentPlacement

class ComponentPlacementCommand : public PlacementCommand {
public:
    ComponentPlacementCommand() : PlacementCommand("ComponentPlacement") { addOpt({"Json", Opt::YesNo, "No", {}, false}); }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.optionsWaiting) return report(ctx);
        Prompt p = prompt();
        p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return report(ctx);
        if (in.kind == Input::Kind::Text)
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
        return cont(prompt());
    }
    bool recordsUndo() const override { return false; }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = tr("Press Enter to list the placements (Json=Yes for JSON)");
        p.options = states();
        return p;
    }
    Step report(CommandContext& ctx)
    {
        std::vector<ObjectId> only;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && pl::details(ctx.doc, *o).kind == Info::Kind::Map) only.push_back(id);
        return done(val("Json") == "Yes" ? pl::listJson(ctx.doc, only) : pl::listText(ctx.doc, only));
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("PlaceComponent", dn::PlaceComponentCommand())
DN_COMMAND("MoveComponent", dn::MoveComponentCommand())
DN_COMMAND("ComponentPlacement", dn::ComponentPlacementCommand())
