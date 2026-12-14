// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59A (docs/commands/batch59_curved_architecture.md, "59A 体块形操作"): MassForm makes masses that are not upright
// boxes (core/arch/MassForm.h) from selected footprints (closed curves, or closed solids whose foot is used):
//   select footprints (and an open curve as the Path), then
//   MassForm Ops=twist=90;taper=0.6 Height=120            ops one after another, ';' between (no spaces in one word)
//   MassForm Ops                                          then type the ops with spaces: twist 90 about=NE; lean 8 toward=N
//   MassForm twist=90 taper=0.6                           a typed op that is no option is added to Ops
//   MassForm Ops=twist=20 Form=flow,swell=0.15,top=0.6     card 59E-2: a form over the ops (core/arch/MassFlow.h), the
//                                                          one-line text flowFormText writes (Form alone: no ops needed)
// Lengths (Height, StoreyHeight, in the ops and in Form) in model units.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/Tr.h"
#include "core/arch/ArchObject.h"
#include "core/arch/MassBuilding.h"  // card 59G: tagBlock
#include "core/arch/MassFlow.h"
#include "core/arch/MassForm.h"

namespace dn {

namespace {

namespace ms = dn::arch::mass;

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
    std::optional<double> keptMetres;  // card 75D: a remembered length, in metres (given in the model's units at start)
};

// Remembered values; a length (Height, StoreyHeight) in metres (card 75D: kept as typed, StoreyHeight=3.5 in a metres
// model gave 10,286 storeys in the next millimetre model: "at most 300 storeys").
std::map<std::string, std::string>& memory()
{
    static std::map<std::string, std::string> m;
    return m;
}

class MassFormCommand : public Command {
public:
    MassFormCommand()
    {
        add({"Ops", Opt::Text, "", false});
        add({"Form", Opt::Text, "", false});  // card 59E-2
        add({"Height", Opt::Number, "", true, 30});
        add({"Storeys", Opt::Number, "0", false});
        add({"StoreyHeight", Opt::Number, "", true, 3.5});
        add({"DeleteInput", Opt::YesNo, "No", false});
    }
    const char* name() const override { return "MassForm"; }

    Step start(CommandContext& ctx, const std::string&) override
    {
        const double M = ON::UnitScale(ON::LengthUnitSystem::Meters, ctx.doc.units());
        m_M = M;
        for (auto& o : m_opts) {
            if (o.type == Opt::Number && o.keptMetres) o.value = number(*o.keptMetres * M);
            if (o.type == Opt::Number && o.value.empty() && o.metres > 0) o.value = number(o.metres * M);
        }
        Prompt p = prompt();
        if (ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            if (footprints(ctx.doc).empty())
                return cont(prompt(), tr("MassForm: select one or more footprints (closed curves or closed solids), then press Enter."));
            return run(ctx);
        }
        if (in.kind == Input::Kind::Text) {
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
            // An op typed on its own is added to Ops.
            const double M = ON::UnitScale(ON::LengthUnitSystem::Meters, ctx.doc.units());
            std::vector<ms::Op> ops;
            std::string why;
            if (ms::parseOps(in.text, M, ops, why) && !ops.empty()) {
                Opt* o = opt("Ops");
                o->value = o->value.empty() ? in.text : o->value + "; " + in.text;
                return cont(prompt());
            }
            return cont(prompt(), tr("MassForm: \"%1\" is neither an option nor an operation: %2.", in.text, why));
        }
        return cont(prompt());
    }

private:
    std::vector<Opt> m_opts;
    std::optional<std::string> m_waiting;
    double m_M = 1;  // the model's units in a metre (set at start)

    void add(Opt o)
    {
        if (o.remembered)
            if (auto it = memory().find(o.name); it != memory().end()) {
                if (o.type != Opt::Number) o.value = it->second;
                else if (!it->second.empty()) o.keptMetres = parseNumber(it->second);
            }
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
        if (o.remembered) {
            const auto n = o.type == Opt::Number && !o.value.empty() ? parseNumber(o.value) : std::nullopt;
            char b[40];
            if (n) std::snprintf(b, sizeof b, "%.12g", *n / m_M);
            memory()[o.name] = n ? std::string(b) : o.value;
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
        m_waiting = o->name;
        return tr("%1 <%2>:", o->name, o->value.empty() ? "-" : o->value);
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = tr("Select footprints (closed curves or closed solids; an open curve as the path), then press Enter");
        p.selectObjects = true;
        p.options = states();
        return p;
    }
    static std::vector<ObjectId> footprints(const Document& doc)
    {
        std::vector<ObjectId> out;
        for (ObjectId id : doc.selected()) {
            const Object* o = doc.find(id);
            if (!o || !o->geometry || arch::isArch(*o)) continue;
            const ON_Geometry* g = o->geometry.get();
            if (const ON_Curve* c = ON_Curve::Cast(g)) {
                if (c->IsClosed()) out.push_back(id);
            } else if (const ON_Brep* b = ON_Brep::Cast(g)) {
                if (b->IsSolid()) out.push_back(id);
            } else if (ON_Extrusion::Cast(g)) {
                out.push_back(id);
            }
        }
        return out;
    }
    Step run(CommandContext& ctx)
    {
        Document& doc = ctx.doc;
        const double M = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
        std::vector<ms::Op> ops;
        std::string why;
        if (!ms::parseOps(val("Ops"), M, ops, why)) return done(tr("MassForm: %1.", why));
        ms::FormSpec form;
        if (!ms::parseFlowForm(val("Form"), M, form, why)) return done(tr("MassForm: Form: %1.", why));
        if (ops.empty() && form.kind.empty())
            return done(tr("MassForm: give the operations: Ops=twist=90;taper=0.6, or MassForm Ops and type them (twist 90; lean 8 toward=N); or a form: Form=flow,swell=0.15."));
        const double H = numVal("Height").value_or(30 * M), sh = numVal("StoreyHeight").value_or(3.5 * M);
        if (!(H > 0) || !(sh > 0)) return done(tr("MassForm: Height and StoreyHeight are more than 0."));
        const int n = int(std::lround(numVal("Storeys").value_or(0)));
        std::shared_ptr<const ON_Curve> path;
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && ON_Curve::Cast(o->geometry.get()) && !ON_Curve::Cast(o->geometry.get())->IsClosed())
                path.reset(ON_Curve::Cast(o->geometry.get())->DuplicateCurve());
        const std::vector<ObjectId> feet = footprints(doc);
        std::vector<ObjectId> made, used;
        std::vector<std::string> notes;
        int faces = 0;
        for (ObjectId id : feet) {
            const Object* o = doc.find(id);
            if (!o) continue;
            ms::Request rq;
            rq.m = M, rq.tol = doc.absoluteTolerance(), rq.storeys = n, rq.storeyHeight = sh, rq.ops = ops, rq.path = path;
            rq.form = form;
            if (!ms::planFromGeometry(*o->geometry, rq.tol, rq, why)) return done(tr("MassForm: %1.", why));
            rq.height = H;
            const ms::Form F = ms::makeForm(rq);
            if (!F.ok) return done(tr("MassForm: nothing made: %1.", F.why));
            std::vector<ObjectId> cut;  // card 59G: the pieces to build on, one block
            for (const auto& p : F.pieces) {
                const ObjectId nid = doc.add(*p.brep);
                if (!nid) continue;
                if (p.cut && p.brep->IsSolid()) cut.push_back(nid);
                // Card 59E-2: a form's rough mass that is cut and not shown (under a crumpled skin) says so.
                doc.setObjectName(nid, "Mass / " + p.kind + (p.label.empty() ? std::string() : " " + p.label) + (p.shown ? std::string() : " (rough: build on it)"));
                if (p.colour != ON_Color::UnsetColor) doc.setObjectColor(nid, p.colour);
                if (p.kind == "panel" && !p.label.empty()) doc.setObjectUserStrings(nid, {{"flow.panel", p.label}});  // card 59E-2: check curved counts them
                made.push_back(nid);
            }
            dn::arch::massbuilding::tagBlock(doc, cut, form.kind == "none" ? std::string() : form.kind);
            for (const std::string& t : F.notes) notes.push_back(t);
            faces += F.faces;
            used.push_back(id);
        }
        if (made.empty()) return done(tr("MassForm: nothing made."));
        if (val("DeleteInput") == "Yes")
            for (ObjectId id : used) doc.remove(id);
        doc.setSelection(made);
        std::string said = tr("MassForm: %1 pieces, %2 faces.", (long long)made.size(), (long long)faces);
        for (const std::string& t : notes) said += " " + t + ".";
        return done(said);
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("MassForm", dn::MassFormCommand())
