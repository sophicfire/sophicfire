// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51A (docs/commands/batch51_light_bim.md, "51A 切片楼层"): FloorsFromMass cuts floors out of free forms
// (core/arch/Floors.h).
//   select masses (and curves dividing the floors into rooms), then
//   FloorsFromMass                                       on the 35A levels there are (else new ones from Ground/First/Typical)
//   FloorsFromMass Levels=New Ground=0 First=4.5 Typical=3.6 Count=12 (lengths in model units)
//   FloorsFromMass Cut=1.2 Headroom=2.2 Rooms=Yes Use=office
// The slabs are 35A slabs following their masses and levels at every undo step's end.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/Tr.h"
#include "core/arch/ArchObject.h"
#include "core/arch/Floors.h"

namespace dn {

namespace {

namespace fl = dn::arch::floors;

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
    std::string value;  // "" unset
    bool remembered = false;
    double metres = 0;  // a length's default in metres (shown in model units)
};

// Kept while the program runs: the remembered options (a run works on its own copy, written back on change).
std::map<std::string, std::string>& memory()
{
    static std::map<std::string, std::string> m;
    return m;
}

class FloorsFromMassCommand : public Command {
public:
    FloorsFromMassCommand()
    {
        add({"Levels", Opt::Text, "Auto", false});
        add({"Ground", Opt::Number, "0", false});
        add({"First", Opt::Number, "", true, 4.5});
        add({"Typical", Opt::Number, "", true, 3.6});
        add({"Count", Opt::Number, "0", false});
        add({"Cut", Opt::Number, "", true, 1.2});
        add({"Headroom", Opt::Number, "", true, 2.2});
        add({"Thickness", Opt::Number, "", true, 0.2});
        add({"Rooms", Opt::YesNo, "No", false});
        add({"Use", Opt::Text, "", false});
    }
    const char* name() const override { return "FloorsFromMass"; }

    Step start(CommandContext& ctx, const std::string&) override
    {
        // Lengths left unset show their defaults in the model's units.
        const double M = ON::UnitScale(ON::LengthUnitSystem::Meters, ctx.doc.units());
        for (auto& o : m_opts)
            if (o.type == Opt::Number && o.value.empty() && o.metres > 0) o.value = number(o.metres * M);
        if (!massesIn(ctx.doc).empty() && !ctx.optionsWaiting) return run(ctx);
        Prompt p = prompt();
        if (ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            if (massesIn(ctx.doc).empty()) return cont(prompt(), tr("FloorsFromMass: select one or more closed masses (polysurfaces, extrusions, SubD or meshes), then press Enter."));
            return run(ctx);
        }
        if (in.kind == Input::Kind::Text) {
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
            return cont(prompt(), tr("FloorsFromMass: unknown input \"%1\" (options are Name=Value).", in.text));
        }
        return cont(prompt());
    }

private:
    std::vector<Opt> m_opts;
    std::optional<std::string> m_waiting;

    void add(Opt o)
    {
        if (o.remembered)
            if (auto it = memory().find(o.name); it != memory().end()) o.value = it->second;
        m_opts.push_back(std::move(o));
    }
    Opt* opt(const std::string& n)
    {
        for (auto& o : m_opts)
            if (lower(o.name) == lower(n)) return &o;
        return nullptr;
    }
    std::string val(const std::string& n) { return opt(n) ? opt(n)->value : std::string(); }
    std::optional<double> numVal(const std::string& n)
    {
        const std::string v = val(n);
        return v.empty() ? std::nullopt : parseNumber(v);
    }
    std::vector<OptionState> states() const
    {
        std::vector<OptionState> s;
        for (const auto& o : m_opts) s.push_back({o.name, o.value.empty() ? (o.type == Opt::Text ? "-" : "Default") : o.value});
        return s;
    }
    bool setOpt(Opt& o, const std::string& v, std::string& why)
    {
        if (o.type == Opt::Number) {
            const auto n = parseNumber(v);
            if (!n) {
                why = tr("%1 takes a number.", o.name);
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
        } else {
            o.value = v == "-" ? std::string() : v;
        }
        if (o.remembered) memory()[o.name] = o.value;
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
        m_waiting = o->name;
        return tr("%1 <%2>:", o->name, o->value.empty() ? "-" : o->value);
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = tr("Select closed masses (and curves dividing the floors into rooms), then press Enter");
        p.selectObjects = true;
        p.options = states();
        return p;
    }
    static std::vector<ObjectId> massesIn(const Document& doc)
    {
        std::vector<ObjectId> out;
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && o->geometry && !arch::isArch(*o) && fl::isMass(*o->geometry)) out.push_back(id);
        return out;
    }
    Step run(CommandContext& ctx)
    {
        Document& doc = ctx.doc;
        fl::Request r;
        r.masses = massesIn(doc);
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && ON_Curve::Cast(o->geometry.get()) && !arch::isArch(*o)) r.dividers.push_back(id);
        const double M = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
        r.ground = numVal("Ground").value_or(0);
        r.first = numVal("First").value_or(4.5 * M);
        r.typical = numVal("Typical").value_or(3.6 * M);
        r.count = int(std::lround(numVal("Count").value_or(0)));
        r.cut.cut = numVal("Cut").value_or(1.2 * M);
        r.cut.headroom = numVal("Headroom").value_or(2.2 * M);
        r.slabThickness = numVal("Thickness").value_or(0.2 * M);
        r.rooms = val("Rooms") == "Yes" || !r.dividers.empty();
        r.use = val("Use");
        // Levels: Auto (the 35A levels there are, else new ones), New, All, or names (1F,2F ...).
        const std::string lv = lower(val("Levels"));
        bool anyLevel = false;
        for (const Object& o : doc.objects()) anyLevel = anyLevel || arch::kindOf(o) == arch::Kind::Level;
        if (lv == "new" || ((lv == "auto" || lv.empty()) && !anyLevel)) {
            r.makeLevels = true;
        } else if (lv != "auto" && lv != "all" && !lv.empty()) {
            std::string text = val("Levels");
            size_t at = 0;
            while (at <= text.size()) {
                size_t comma = text.find(',', at);
                if (comma == std::string::npos) comma = text.size();
                std::string nm = text.substr(at, comma - at);
                nm.erase(0, nm.find_first_not_of(' '));
                nm.erase(nm.find_last_not_of(' ') + 1);
                at = comma + 1;
                if (nm.empty()) continue;
                const Object* found = nullptr;
                for (const Object& o : doc.objects())
                    if (arch::kindOf(o) == arch::Kind::Level && (lower(o.name) == lower(nm) || std::to_string(o.id) == nm)) found = &o;
                if (!found) return done(tr("FloorsFromMass: there is no level %1 (Levels= takes Auto, New, All, or level names).", nm));
                r.levels.push_back(arch::key(found->uuid));
            }
        }
        const fl::Result res = fl::makeFloors(doc, r);
        if (!res.ok) return done(tr("FloorsFromMass: nothing made: %1.", res.why));
        std::vector<ObjectId> sel = res.slabs;
        sel.insert(sel.end(), res.rooms.begin(), res.rooms.end());
        doc.setSelection(sel);
        return done(res.said);
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("FloorsFromMass", dn::FloorsFromMassCommand())
