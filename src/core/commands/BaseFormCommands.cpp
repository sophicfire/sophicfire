// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card BASE-C (docs/commands/base_surface.md): the base surface adjusted as a whole (core/BaseForm.h).
//   FormHandle Length=4700 Width=1800 Height=1420          overall sizes, about the ground and the mirror plane
//   FormHandle At=3200 Falloff=900 Scale=1,0.92,1.05 Move=0,0,30 Tilt=4
//                                                          one section along the main axis, fading off either side
//   FormHandle Taper=0.8 Twist=30 Lean=0,0,200 Bow=0,300,0 over the whole length
//   FormHandle Save=beltline                               the picked SubD points / edges / faces kept as a named set
//   FormHandle Name=beltline Move=0,0,15 Rings=2           the set moved (Scale=, Turn=) with two rings following
//   FitBase Target=5 Stiffness=0.6 Fair=0.15 Iterations=30 a lean cage fitted to a reference as a whole
// On a SubD with a modifier stack the base is changed (the layers stay). One undo step each.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>

#include "core/BaseForm.h"
#include "core/Command.h"
#include "core/Document.h"
#include "core/Modifiers.h"
#include "core/QuadRemesh.h"
#include "core/SubD.h"
#include "core/VoxelField.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}
std::optional<double> number(const std::string& s)
{
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str()) return std::nullopt;
    return v;
}
std::vector<double> numbers(const std::string& s)
{
    std::vector<double> out;
    std::string t = s;
    for (char& c : t)
        if (c == ',' || c == ';' || c == '[' || c == ']') c = ' ';
    std::istringstream in(t);
    double v;
    while (in >> v) out.push_back(v);
    return out;
}
std::optional<ON_3dVector> triple(const std::string& s)
{
    const auto v = numbers(s);
    if (v.size() == 3) return ON_3dVector(v[0], v[1], v[2]);
    return std::nullopt;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step refuse(std::string msg) { return {Step::State::Cancelled, {}, std::move(msg)}; }

// The SubD to work on: Id= or the one selected (or the one whose parts are picked). Its control net: the stack's base
// when it has modifiers.
const Object* subdTarget(const CommandContext& ctx, const std::map<std::string, std::string>& opt, std::string& why)
{
    ObjectId id = 0;
    if (auto it = opt.find("id"); it != opt.end()) id = ObjectId(std::atoll(it->second.c_str()));
    if (!id) {
        std::vector<ObjectId> sel;
        for (ObjectId s : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(s); o && o->geometry && ON_SubD::Cast((o->modifiers && o->modifiers->base ? o->modifiers->base : o->geometry).get())) sel.push_back(s);
        if (sel.empty())
            for (const SubDPart& p : ctx.doc.subdParts())
                if (std::find(sel.begin(), sel.end(), p.id) == sel.end()) sel.push_back(p.id);
        if (sel.size() != 1) return why = "select one SubD (or give Id=)", nullptr;
        id = sel.front();
    }
    const Object* o = ctx.doc.find(id);
    if (!o || !o->geometry) return why = "no object " + std::to_string(id), nullptr;
    const auto& g = o->modifiers && o->modifiers->base ? o->modifiers->base : o->geometry;
    if (!ON_SubD::Cast(g.get())) return why = "object " + std::to_string(id) + " is not a SubD", nullptr;
    return o;
}

const ON_SubD& controlNet(const Object& o)
{
    const auto& g = o.modifiers && o.modifiers->base ? o.modifiers->base : o.geometry;
    return *ON_SubD::Cast(g.get());
}

// The new control net in place: as the stack's base (the layers worked out again on it) or as the object.
bool putBack(CommandContext& ctx, const Object& o, std::unique_ptr<ON_SubD> s, std::string& why)
{
    if (o.modifiers && o.modifiers->base) {
        auto n = editedCopy(*o.modifiers, 0);
        n->base = std::shared_ptr<const ON_Geometry>(std::move(s));
        n->cache.assign(n->layers.size(), {});
        return applyStack(ctx.doc, o.id, n, &why);
    }
    if (!ctx.doc.replace(o.id, *s)) return why = "the SubD could not be replaced", false;
    return true;
}

class OptionCommandBase : public Command {
public:
    Step start(CommandContext& ctx, const std::string& args) override
    {
        take(args);
        if (ctx.optionsWaiting) return cont(prompt(), {});
        return run(ctx);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return run(ctx);
        if (in.kind == Input::Kind::Text) take(in.text);
        return cont(prompt(), {});
    }

protected:
    std::map<std::string, std::string> m_opt;
    virtual Step run(CommandContext& ctx) = 0;
    virtual Prompt prompt() const = 0;
    void take(const std::string& text)
    {
        std::istringstream in(text);
        std::string w;
        while (in >> w) {
            const size_t eq = w.find('=');
            if (eq != std::string::npos && eq > 0) m_opt[lower(w.substr(0, eq))] = w.substr(eq + 1);
            else if (!w.empty()) m_opt[lower(w)] = "Yes";
        }
    }
    bool has(const char* k) const { return m_opt.count(lower(k)) != 0; }
    std::string opt(const char* k) const
    {
        auto it = m_opt.find(lower(k));
        return it == m_opt.end() ? std::string() : it->second;
    }
};

// ---------------------------------------------------------------- FormHandle

class FormHandleCommand : public OptionCommandBase {
public:
    const char* name() const override { return "FormHandle"; }

protected:
    Prompt prompt() const override
    {
        Prompt p;
        p.text = "Big-form handle on the SubD base (Length= Width= Height=, At= with Scale= Move= Tilt=, Taper= Twist= Lean= Bow=, "
                 "Save=name / Name= with Move= Scale= Turn= Rings=). Press Enter to apply";
        p.enterAfterOptions = true;
        for (const char* o : {"Length", "Width", "Height", "At", "Falloff", "Scale", "Move", "Tilt", "Taper", "Twist", "Lean", "Bow", "Name", "Save",
                              "Vertices", "Edges", "Rings", "Turn", "Axis", "Id"})
            p.options.push_back({o, opt(o)});
        return p;
    }

    Step run(CommandContext& ctx) override
    {
        std::string why;
        const Object* o = subdTarget(ctx, m_opt, why);
        if (!o) return refuse("FormHandle: " + why + ".");
        const ON_SubD& s = controlNet(*o);
        // Save=beltline (or Save=Yes Name=beltline) keeps the set under that name.
        const std::string saveOpt = opt("save");
        const bool save = has("save") && lower(saveOpt) != "no";
        const std::string name = !opt("name").empty() ? opt("name") : (save && lower(saveOpt) != "yes" ? saveOpt : std::string());
        const std::string key = "base.handle." + lower(name);
        // The named set: given vertices / edges, or the parts picked on this SubD.
        std::vector<unsigned> verts;
        for (double v : numbers(opt("vertices"))) verts.push_back(unsigned(v));
        if (has("edges")) {
            std::set<unsigned> want;
            for (double v : numbers(opt("edges"))) want.insert(unsigned(v));
            ON_SubDEdgeIterator it(s);
            for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge())
                if (want.count(e->m_id))
                    for (int k = 0; k < 2; ++k) verts.push_back(e->Vertex(k)->m_id);
        }
        if (save) {
            if (name.empty()) return refuse("FormHandle: Save needs a name: Save=beltline (the set's name: beltline, roof_edge ...).");
            if (verts.empty()) {
                const auto parts = ctx.doc.subdParts();
                std::set<unsigned> vs;
                for (const SubDPart& p : parts) {
                    if (p.id != o->id) continue;
                    if (p.kind == SubDPartVertex) vs.insert(p.comp);
                    else if (p.kind == SubDPartEdge) {
                        ON_SubDEdgeIterator it(s);
                        for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge())
                            if (e->m_id == p.comp) vs.insert(e->Vertex(0)->m_id), vs.insert(e->Vertex(1)->m_id);
                    } else {
                        ON_SubDFaceIterator it(s);
                        for (const ON_SubDFace* f = it.FirstFace(); f; f = it.NextFace())
                            if (f->m_id == p.comp)
                                for (unsigned k = 0; k < f->EdgeCount(); ++k) vs.insert(f->Vertex(k)->m_id);
                    }
                }
                verts.assign(vs.begin(), vs.end());
            }
            if (verts.empty()) return refuse("FormHandle: pick the set's points, edges or faces first (select_parts), or give Vertices= / Edges=.");
            std::string list;
            for (unsigned v : verts) list += (list.empty() ? "" : ",") + std::to_string(v);
            auto strings = o->userStrings;
            bool found = false;
            for (auto& [k, v] : strings)
                if (k == key) v = list, found = true;
            if (!found) strings.emplace_back(key, list);
            ctx.doc.setObjectUserStrings(o->id, strings);
            return done("FormHandle: the set \"" + name + "\" on object " + std::to_string(o->id) + " is " + std::to_string(verts.size()) +
                        " point(s); move it with FormHandle Name=" + name + " Move=x,y,z (Scale=, Turn=, Rings=).");
        }
        if (!name.empty() && verts.empty()) {
            for (const auto& [k, v] : o->userStrings)
                if (k == key)
                    for (double x : numbers(v)) verts.push_back(unsigned(x));
            if (verts.empty()) {
                std::string known;
                for (const auto& [k, v] : o->userStrings)
                    if (k.rfind("base.handle.", 0) == 0) known += (known.empty() ? "" : ", ") + k.substr(12);
                return refuse("FormHandle: no set \"" + name + "\" on object " + std::to_string(o->id) + (known.empty() ? "" : " (it has " + known + ")") +
                              "; make it with FormHandle Save=" + name + " after picking its parts.");
            }
        }
        FormHandleOp op;
        if (has("axis")) {
            const std::string a = lower(opt("axis"));
            op.axis = a == "x" ? 0 : a == "y" ? 1 : a == "z" ? 2 : -1;
        }
        auto pos = [&](const char* k) -> std::optional<double> { return has(k) ? number(opt(k)) : std::nullopt; };
        op.length = pos("length"), op.width = pos("width"), op.height = pos("height");
        op.at = pos("at");
        op.falloff = pos("falloff").value_or(0);
        op.tilt = pos("tilt").value_or(0);
        op.taper = pos("taper").value_or(1);
        op.twist = pos("twist").value_or(0);
        if (auto v = triple(opt("lean"))) op.lean = *v;
        if (auto v = triple(opt("bow"))) op.bow = *v;
        op.vertices = verts;
        op.rings = int(pos("rings").value_or(1));
        const auto sc = numbers(opt("scale"));
        const auto mv = triple(opt("move"));
        if (!verts.empty()) {
            if (mv) op.setMove = *mv;
            if (sc.size() == 1) op.setScale = sc[0];
            op.setTurn = pos("turn").value_or(0);
        } else {
            if (mv) op.move = *mv;
            if (sc.size() == 1) op.scale = ON_3dVector(sc[0], sc[0], sc[0]);
            if (sc.size() == 3) op.scale = ON_3dVector(sc[0], sc[1], sc[2]);
            if (sc.size() == 2) {
                // two numbers: across (the horizontal cross axis), then up
                const FormFrame fr = formFrameOf(s, op.axis);
                op.scale = ON_3dVector(1, 1, 1);
                const int across = fr.axis == 2 ? 0 : 1 - fr.axis;
                op.scale[across] = sc[0];
                op.scale[fr.axis == 2 ? 1 : 2] = sc[1];
            }
            if (!op.at && (mv || !sc.empty() || op.tilt != 0)) return refuse("FormHandle: Scale=, Move= and Tilt= work on a section: give At= (its place along the main axis), or Name= for a set.");
        }
        FormHandleResult r = formHandle(s, op);
        if (!r.subd) return refuse("FormHandle: " + r.why + ".");
        if (!putBack(ctx, *o, std::move(r.subd), why)) return refuse("FormHandle: " + why + ".");
        return done("FormHandle on object " + std::to_string(o->id) + ": " + r.what + ". " + std::to_string(r.moved) + " control point(s) moved, the furthest " +
                    num(r.maxMove) + ". Check it: check checks=[\"base_surface\"] ids=[" + std::to_string(o->id) + "].");
    }
};

// ---------------------------------------------------------------- FitBase

class FitBaseCommand : public OptionCommandBase {
public:
    const char* name() const override { return "FitBase"; }

protected:
    Prompt prompt() const override
    {
        Prompt p;
        p.text = "Fit the SubD base to the reference as a whole (Target=, Stiffness=, Fair=, Iterations=, Affine=, KeepMirror=, KeepCreases=, Lock=). Press Enter to fit";
        p.enterAfterOptions = true;
        for (const char* o : {"Target", "Stiffness", "Fair", "Iterations", "Affine", "KeepMirror", "KeepCreases", "Lock", "Id"}) p.options.push_back({o, opt(o)});
        return p;
    }

    Step run(CommandContext& ctx) override
    {
        std::string why;
        const Object* o = subdTarget(ctx, m_opt, why);
        if (!o) return refuse("FitBase: " + why + ".");
        std::vector<ObjectId> targets;
        for (double v : numbers(opt("target"))) targets.push_back(ObjectId(v));
        if (targets.empty())
            for (const Object& x : ctx.doc.objects())
                if (x.reference && x.id != o->id) targets.push_back(x.id);
        if (targets.empty()) return refuse("FitBase: give Target=ID (the reference mesh), or mark it with SetReference.");
        std::vector<ON_Mesh> meshes;
        for (ObjectId t : targets) {
            const Object* x = ctx.doc.find(t);
            if (!x || !x->geometry) return refuse("FitBase: no object " + std::to_string(t) + ".");
            meshes.push_back(meshForRemesh(*x->geometry));
        }
        std::vector<const ON_Mesh*> mp;
        for (const auto& m : meshes) mp.push_back(&m);
        const TriangleTree tree(trianglesOfMeshes(mp));
        FitBaseSettings p;
        auto yesNo = [&](const char* k, bool fallback) {
            if (!has(k)) return fallback;
            const std::string v = lower(opt(k));
            return v == "yes" || v == "true" || v == "1" || v == "on";
        };
        if (has("iterations")) p.iterations = std::clamp(int(number(opt("iterations")).value_or(30)), 1, 500);
        if (has("stiffness")) p.stiffness = std::clamp(number(opt("stiffness")).value_or(0.6), 0.0, 1.0);
        if (has("fair")) p.fair = std::clamp(number(opt("fair")).value_or(0.15), 0.0, 1.0);
        p.affine = yesNo("affine", true);
        p.keepMirror = yesNo("keepmirror", true);
        p.keepCreases = yesNo("keepcreases", false);
        for (double v : numbers(opt("lock"))) p.locked.push_back(unsigned(v));
        FitBaseResult r = fitBase(controlNet(*o), tree, p);
        if (!r.subd) return refuse("FitBase: " + r.why + ".");
        if (!putBack(ctx, *o, std::move(r.subd), why)) return refuse("FitBase: " + why + ".");
        return done("FitBase on object " + std::to_string(o->id) + ": the limit surface to the reference, mean " + num(r.meanBefore) + " -> " + num(r.meanAfter) +
                    ", p95 " + num(r.p95Before) + " -> " + num(r.p95After) + " (" + std::to_string(r.samples) + " samples at the points and edge middles, " +
                    std::to_string(r.rounds) + " rounds" + (p.affine ? ", box matched first" : "") + (r.held ? ", " + std::to_string(r.held) + " points held" : "") +
                    "). The cage moved as a whole (Stiffness " + num(p.stiffness) + ", Fair " + num(p.fair) +
                    "); then check deviation way=both and check base_surface, and fix the worst places with FormHandle.");
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("FormHandle", dn::FormHandleCommand())
DN_COMMAND("FitBase", dn::FitBaseCommand())
