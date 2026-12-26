// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SculptStroke (docs/commands/sculpt_ai.md, card SCULPT-AI-A): one brush stroke at points typed in model coordinates,
// its amount in model units, as one undo step, answered with what it did (core/SculptStroke.h). Not a mode: it runs at
// once on the selected meshes, SubDs and surfaces (or Id=). Its options are typed Name=Value, start from their defaults
// at every run and leave the settings Sculpt remembers alone.
//
//   SculptStroke Brush=Clay Radius=3 Depth=0.5 On=Surface Symmetry=X Points=10,0,5;12,0,5;14,1,5
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/Sculpt.h"
#include "core/SculptStroke.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step refuse(std::string msg) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::optional<bool> yesNo(const std::string& v)
{
    const std::string t = lower(v);
    if (t == "yes" || t == "true" || t == "on" || t == "y" || t == "1") return true;
    if (t == "no" || t == "false" || t == "off" || t == "n" || t == "0") return false;
    return std::nullopt;
}

// "1,2,3" -> three numbers (nothing when a part is not a number).
std::optional<std::vector<double>> numbers(const std::string& text)
{
    std::vector<double> out;
    std::string part;
    std::istringstream in(text);
    while (std::getline(in, part, ',')) {
        const auto v = parseNumber(part);
        if (!v) return std::nullopt;
        out.push_back(*v);
    }
    if (out.empty() || (!text.empty() && text.back() == ',')) return std::nullopt;
    return out;
}

// The options, in the order the prompt shows them.
struct Known {
    const char* name;
    const char* shown;  // its value before anything is typed
    OptionState::Kind kind;
    std::vector<std::string> choices;
};
const std::vector<Known>& known()
{
    using K = OptionState::Kind;
    static const std::vector<Known> k = {
        {"Points", "", K::Text, {}},
        {"Brush", "Clay", K::Choice, {"Clay", "Standard", "Inflate", "Crease", "Flatten", "Move", "Smooth", "Pinch", "SnakeHook", "Twist", "Mask", "Trim", "Polish", "Line", "Planar"}},
        {"Radius", "", K::Number, {}},
        {"Depth", "", K::Number, {}},
        {"Width", "", K::Number, {}},
        {"Plane", "", K::Text, {}},
        {"Normal", "", K::Text, {}},
        {"Angle", "35", K::Number, {}},
        {"By", "", K::Text, {}},
        {"Strength", "", K::Number, {}},
        {"On", "Surface", K::Choice, {"Surface", "Space"}},
        {"Falloff", "Brush", K::Choice, {"Brush", "Smooth", "Linear", "Sharp", "Flat"}},
        {"Invert", "No", K::Toggle, {}},
        {"Symmetry", "Off", K::Choice, {"Off", "X", "Y", "Z", "XY", "XZ", "YZ", "XYZ"}},
        {"SymmetryFrame", "World", K::Choice, {"World", "CPlane", "Object"}},
        {"Spacing", "0.15", K::Number, {}},
        {"DynamicTopology", "Yes", K::Toggle, {}},
        {"Detail", "Auto", K::Text, {}},
        {"Dry", "No", K::Toggle, {}},
        {"Id", "", K::Text, {}},
    };
    return k;
}

class SculptStrokeCommand : public Command {
public:
    const char* name() const override { return "SculptStroke"; }
    bool recordsUndo() const override { return false; }  // one step, made here (none for Dry=Yes)
    Step start(CommandContext& ctx, const std::string& args) override
    {
        take(args);
        // Options typed with the name are given first; with no points yet there is nothing to stroke: the options are
        // asked for.
        if (ctx.optionsWaiting || !has("points")) {
            Prompt p = prompt();
            p.enterAfterOptions = ctx.optionsWaiting;
            return cont(p);
        }
        return run(ctx);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return run(ctx);
        if (in.kind == Input::Kind::Text) take(in.text);
        return cont(prompt());
    }

private:
    std::map<std::string, std::string> m_opt;  // lower-case name -> value as typed
    std::vector<std::string> m_unknown;        // words that are no option of this command

    bool has(const char* n) const { return m_opt.count(lower(n)) != 0; }
    std::string opt(const char* n, const std::string& fallback = {}) const
    {
        const auto it = m_opt.find(lower(n));
        return it == m_opt.end() ? fallback : it->second;
    }
    void take(const std::string& text)
    {
        std::istringstream in(text);
        for (std::string w; in >> w;) {
            const size_t eq = w.find('=');
            const std::string n = lower(eq == std::string::npos ? w : w.substr(0, eq));
            const bool is = eq != std::string::npos && eq > 0 &&
                            (n == "ids" || std::any_of(known().begin(), known().end(), [&](const Known& k) { return lower(k.name) == n; }));
            if (is) m_opt[n == "ids" ? "id" : n] = w.substr(eq + 1);
            else m_unknown.push_back(w);
        }
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Type the stroke's options, then press Enter (Points=x,y,z;x,y,z in model coordinates; Depth= or By= in model units)";
        p.valueOptions = true;
        for (const Known& k : known()) {
            OptionState o{k.name, opt(k.name, k.shown)};
            o.choices = k.choices;
            o.kind = k.kind;
            p.options.push_back(std::move(o));
        }
        return p;
    }

    // The request from the options; what is wrong in `why`.
    bool request(SculptStrokeRequest& rq, bool& dry, std::string& why) const
    {
        if (!m_unknown.empty()) {
            why = "\"" + m_unknown.front() + "\" is not an option of SculptStroke. Its options: Points= Brush= Radius= Depth= Width= Plane= Normal= Angle= By= Strength= On= "
                  "Falloff= Invert= Symmetry= SymmetryFrame= Spacing= DynamicTopology= Detail= Dry= Id=.";
            return false;
        }
        if (has("brush")) {
            const auto b = sculptBrushNamed(opt("brush"));
            if (!b) return why = "Brush= is one of Clay, Standard, Inflate, Crease, Flatten, Move, Smooth, Pinch, SnakeHook, Twist, Mask, Trim, Polish, Line, Planar.", false;
            rq.brush = *b;
        }
        {
            std::string part;
            std::istringstream in(opt("points"));
            while (std::getline(in, part, ';')) {
                if (part.empty()) continue;
                const auto v = numbers(part);
                if (!v || v->size() != 3) return why = "Points= is x,y,z;x,y,z ... in model coordinates (\"" + part + "\" is not a point).", false;
                rq.points.push_back(ON_3dPoint((*v)[0], (*v)[1], (*v)[2]));
            }
        }
        auto number = [&](const char* n, double& into) {
            if (!has(n)) return true;
            const auto v = parseNumber(opt(n));
            if (!v) return why = std::string(n) + "= is a number (\"" + opt(n) + "\" is not).", false;
            into = *v;
            return true;
        };
        double v = 0;
        if (!number("radius", rq.radius) || !number("spacing", rq.spacing)) return false;
        if (has("depth")) {
            if (!number("Depth", v)) return false;
            rq.depth = v;
        }
        if (has("strength")) {
            if (!number("Strength", v)) return false;
            rq.strength = v;
        }
        if (has("by")) {
            const auto b = numbers(opt("by"));
            if (!b || b->size() != 3) return why = "By= is dx,dy,dz in model units.", false;
            rq.by = ON_3dVector((*b)[0], (*b)[1], (*b)[2]);
        }
        if (has("detail") && lower(opt("detail")) != "auto" && !number("Detail", rq.detail)) return false;
        // Card SCULPT-AI-H: the hard-surface brushes' own options.
        if (!number("Width", rq.width) || !number("Angle", rq.angle)) return false;
        if (rq.brush == SculptBrush::Line && rq.width > 0) rq.radius = 0.5 * rq.width;  // the brush is the groove's half width
        else if (rq.brush == SculptBrush::Line && has("radius")) rq.width = 2 * rq.radius;
        if (has("plane")) {
            std::string text = opt("plane");
            std::replace(text.begin(), text.end(), ';', ',');
            const auto p = numbers(text);
            if (!p || p->size() != 6) return why = "Plane= is ox,oy,oz;nx,ny,nz: a point of the plane and its normal, in model coordinates.", false;
            rq.hasPlane = true;
            rq.planeAt = ON_3dPoint((*p)[0], (*p)[1], (*p)[2]);
            rq.planeNormal = ON_3dVector((*p)[3], (*p)[4], (*p)[5]);
        }
        if (has("normal")) {
            const auto p = numbers(opt("normal"));
            if (!p || p->size() != 3) return why = "Normal= is nx,ny,nz: the direction the polished face must have.", false;
            rq.normal = ON_3dVector((*p)[0], (*p)[1], (*p)[2]);
            rq.normal->Unitize();
        }
        rq.dynTopoGiven = has("dynamictopology");
        if (has("on")) {
            const std::string o = lower(opt("on"));
            if (o == "surface") rq.onSurface = true;
            else if (o == "space" || o == "world") rq.onSurface = false;
            else return why = "On= is Surface (the points brought onto the object, the stroke along it) or Space (the points where they are).", false;
        }
        if (has("falloff")) {
            const auto f = sculptFalloffNamed(opt("falloff"));
            if (!f) return why = "Falloff= is one of Brush, Smooth, Linear, Sharp, Flat.", false;
            rq.falloff = *f;
        }
        auto flag = [&](const char* n, bool& into) {
            if (!has(n)) return true;
            const auto b = yesNo(opt(n));
            if (!b) return why = std::string(n) + "= is Yes or No.", false;
            into = *b;
            return true;
        };
        if (!flag("Invert", rq.invert) || !flag("DynamicTopology", rq.dynTopo) || !flag("Dry", dry)) return false;
        if (has("symmetry")) {
            const std::string s = lower(opt("symmetry"));
            if (s == "off" || s == "none" || s == "no") rq.symX = rq.symY = rq.symZ = false;
            else if (!s.empty() && s.find_first_not_of("xyz") == std::string::npos)
                rq.symX = s.find('x') != std::string::npos, rq.symY = s.find('y') != std::string::npos, rq.symZ = s.find('z') != std::string::npos;
            else return why = "Symmetry= is Off, or the axes mirrored across: X, Y, Z, XY ...", false;
        }
        if (has("symmetryframe")) {
            const std::string s = lower(opt("symmetryframe"));
            using F = SculptSettings::SymmetryFrame;
            if (s == "world") rq.symFrame = F::World;
            else if (s == "cplane") rq.symFrame = F::CPlane;
            else if (s == "object") rq.symFrame = F::Object;
            else return why = "SymmetryFrame= is World, CPlane or Object.", false;
        }
        return true;
    }

    Step run(CommandContext& ctx)
    {
        Document& d = ctx.doc;
        SculptStrokeRequest rq;
        bool dry = false;
        std::string why;
        if (!request(rq, dry, why)) return refuse("SculptStroke: " + why + " Nothing was changed.");
        // The objects: Id= (one or several, 3,4), else the selection.
        std::vector<ObjectId> ids;
        if (has("id")) {
            const auto list = numbers(opt("id"));
            if (!list) return refuse("SculptStroke: Id= is an object's id (or several: 3,4). Nothing was changed.");
            for (double v : *list) {
                const ObjectId id = ObjectId(v);
                if (v < 0 || !d.find(id)) return refuse("SculptStroke: no object with id " + opt("id") + " (get_scene lists them). Nothing was changed.");
                ids.push_back(id);
            }
        } else ids = d.selected();
        struct Target {
            ObjectId id;
            std::shared_ptr<const ON_Geometry> g;
            ON_Plane frame;
        };
        std::vector<Target> targets;
        for (ObjectId id : ids)
            if (const Object* o = d.find(id); o && o->geometry &&
                                              (ON_Mesh::Cast(o->geometry.get()) || ON_SubD::Cast(o->geometry.get()) || ON_Brep::Cast(o->geometry.get())))
                targets.push_back({id, o->geometry, sculptObjectFrame(*o->geometry, o->frame)});
        if (targets.empty())
            return refuse(has("id") ? "SculptStroke: object " + opt("id") + " cannot be sculpted (meshes, SubDs, surfaces and polysurfaces can). Nothing was changed."
                                    : "SculptStroke: nothing to sculpt. Select meshes, SubDs or surfaces first, or give Id=.");
        // No Radius=: the one Sculpt remembers (read, not set); when it has none yet, a tenth of the objects' size.
        if (!has("radius") && !(rq.brush == SculptBrush::Line && rq.width > 0)) {  // (Line's Width= is twice its radius)
            rq.radius = rememberedSculpt().radius;
            if (!(rq.radius > 0)) {
                double size = 0;
                for (const auto& t : targets) size = std::max(size, t.g->BoundingBox().Diagonal().Length());
                rq.radius = 0.1 * size;
            }
        }
        if (const std::string problem = sculptStrokeProblem(rq); !problem.empty()) return refuse("SculptStroke: " + problem + " Nothing was changed.");

        // Every object's stroke worked out first: when one cannot be done, none is changed.
        std::vector<SculptStrokeResult> results;
        for (size_t k = 0; k < targets.size(); ++k) {
            if (ctx.progress && targets.size() > 1) ctx.progress("Sculpting", double(k) / double(targets.size()));
            results.push_back(sculptStroke(*targets[k].g, rq, ctx.cplane, targets[k].frame));
            if (!results.back().ok) {
                if (ctx.progress && targets.size() > 1) ctx.progress("", 1);
                return refuse("SculptStroke: " + (targets.size() > 1 ? "object " + std::to_string(targets[k].id) + ": " : std::string()) + results.back().why +
                              (results.back().why.find("othing was changed") == std::string::npos ? " Nothing was changed." : ""));
            }
        }
        if (ctx.progress && targets.size() > 1) ctx.progress("", 1);

        bool any = false;
        // A result the model would not take (not a valid object) is said, not passed over in silence: the report would
        // tell of a stroke that is not there.
        if (!dry)
            for (size_t k = 0; k < targets.size(); ++k)
                if (results[k].geometry && results[k].report.pointsAdded != 0 && !results[k].geometry->IsValid())  // (only where faces were made)
                    return refuse("SculptStroke: " + (targets.size() > 1 ? "object " + std::to_string(targets[k].id) + ": " : std::string()) +
                                  "the stroke's result is not a valid object and was not kept (a fault of Sophicfire's, not of the call: try without DynamicTopology=Yes, or "
                                  "Remesh first). Nothing was changed.");
        if (!dry) {
            d.beginUndo(name());
            for (size_t k = 0; k < targets.size(); ++k)
                if (results[k].geometry && d.replace(targets[k].id, *results[k].geometry)) any = true;
            d.endUndo();
        }
        SculptStrokeRun& last = lastSculptStroke();
        ++last.serial;
        last.dry = dry;
        last.reports.clear();
        std::string text = dry ? "SculptStroke (dry run: nothing was changed): " : "SculptStroke: ";
        for (size_t k = 0; k < targets.size(); ++k) {
            last.reports.push_back({targets[k].id, results[k].report});
            if (targets.size() > 1) text += (k ? "\n" : "") + std::string("object ") + std::to_string(targets[k].id) + ": ";
            text += sculptStrokeText(results[k].report);
        }
        (void)any;
        return done(text);
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SculptStroke", dn::SculptStrokeCommand())
