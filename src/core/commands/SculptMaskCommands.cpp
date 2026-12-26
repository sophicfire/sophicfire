// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Masks by rule and the mask's own operations (docs/commands/sculpt_ai.md, card SCULPT-AI-G; core/SculptMaskRules.h).
// Each is typed whole in one line with its options as Name=Value, so a client says what it means and the line replays:
//
//   MaskByCurvature Kind=Convex Radius=5        (Kind=Convex | Concave | Flat; the radius of curvature, model units)
//   MaskByNormal Direction=0,0,1 Angle=30       (the surface faces within 30 degrees of +Z; Direction also X, -X, Y ...)
//   MaskByRange Axis=Z From=10 To=20            (or Point=x,y,z / Curve=<id> / Plane=ox,oy,oz,nx,ny,nz with From= To=)
//   MaskByGroup Group=2                         (a Polygroups group; several: Group=2,5)
//   MaskByBox Min=0,0,0 Max=10,10,5             MaskBySphere Centre=0,0,10 Radius=4
//   MaskGrow Distance=1   MaskShrink Distance=1   MaskFeather Width=2   MaskSharpen
//   MaskExtract Thickness=0.5                   (the masked part of a mesh as a new object with that thickness)
//
// The rules take Mode=Replace (default) | Add | Subtract | Intersect: what the rule's part does to the mask there is.
// Id=n (or Id=3,5) names the objects, else the selected meshes, SubDs and surfaces. One undo step. Each answers what is
// masked now: points, the share of the area, the box of the masked part.

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Measure.h"
#include "core/PointInput.h"
#include "core/SculptMaskRules.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
Step cont(Prompt p) { return {Step::State::Continue, std::move(p), {}}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step refuse(std::string msg) { return {Step::State::Cancelled, {}, std::move(msg)}; }
std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

// "a,b,c" as numbers; empty when a part is not a number.
std::vector<double> numbers(const std::string& text)
{
    std::vector<double> out;
    std::istringstream in(text);
    for (std::string part; std::getline(in, part, ',');) {
        const auto v = parseNumber(part);
        if (!v) return {};
        out.push_back(*v);
    }
    return out;
}

bool sculptable(const Object* o)
{
    return o && o->geometry && (ON_Mesh::Cast(o->geometry.get()) || ON_SubD::Cast(o->geometry.get()) || ON_Brep::Cast(o->geometry.get()));
}

struct Known {
    const char* name;
    const char* shown;
    OptionState::Kind kind;
    std::vector<std::string> choices = {};
};

class MaskRuleCommand : public Command {
public:
    enum class Kind { Curvature, Normal, Range, Group, Box, Sphere, Grow, Shrink, Feather, Sharpen, Extract };
    explicit MaskRuleCommand(Kind k) : m_kind(k) {}
    const char* name() const override
    {
        switch (m_kind) {
        case Kind::Curvature: return "MaskByCurvature";
        case Kind::Normal: return "MaskByNormal";
        case Kind::Range: return "MaskByRange";
        case Kind::Group: return "MaskByGroup";
        case Kind::Box: return "MaskByBox";
        case Kind::Sphere: return "MaskBySphere";
        case Kind::Grow: return "MaskGrow";
        case Kind::Shrink: return "MaskShrink";
        case Kind::Feather: return "MaskFeather";
        case Kind::Sharpen: return "MaskSharpen";
        case Kind::Extract: return "MaskExtract";
        }
        return "";
    }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        take(args);
        // Options typed with the name are given next (then Enter); with nothing to go on, or something still missing, it asks.
        if (ctx.optionsWaiting || (!m_unknown.empty() ? false : !missing().empty()) || (m_opt.empty() && m_unknown.empty() && targets(ctx).empty())) {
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
    Kind m_kind;
    std::map<std::string, std::string> m_opt;
    std::vector<std::string> m_unknown;

    bool rule() const { return m_kind <= Kind::Sphere; }
    const std::vector<Known>& known() const
    {
        using K = OptionState::Kind;
        static const Known mode{"Mode", "Replace", K::Choice, {"Replace", "Add", "Subtract", "Intersect"}};
        static const Known id{"Id", "", K::Text};
        static const std::map<Kind, std::vector<Known>> all = {
            {Kind::Curvature, {{"Kind", "Convex", K::Choice, {"Convex", "Concave", "Flat"}}, {"Radius", "", K::Number}, mode, id}},
            {Kind::Normal, {{"Direction", "", K::Text}, {"Angle", "45", K::Number}, mode, id}},
            {Kind::Range, {{"Axis", "", K::Choice, {"X", "Y", "Z"}}, {"Point", "", K::Text}, {"Curve", "", K::Text}, {"Plane", "", K::Text},
                           {"From", "", K::Number}, {"To", "", K::Number}, mode, id}},
            {Kind::Group, {{"Group", "", K::Text}, mode, id}},
            {Kind::Box, {{"Min", "", K::Text}, {"Max", "", K::Text}, mode, id}},
            {Kind::Sphere, {{"Centre", "", K::Text}, {"Radius", "", K::Number}, mode, id}},
            {Kind::Grow, {{"Distance", "", K::Number}, id}},
            {Kind::Shrink, {{"Distance", "", K::Number}, id}},
            {Kind::Feather, {{"Width", "", K::Number}, id}},
            {Kind::Sharpen, {id}},
            {Kind::Extract, {{"Thickness", "", K::Number}, id}},
        };
        return all.at(m_kind);
    }
    const char* promptText() const
    {
        switch (m_kind) {
        case Kind::Curvature: return "Mask by curvature: Kind= and Radius= (the radius of curvature, model units); Enter runs";
        case Kind::Normal: return "Mask where the surface faces Direction= within Angle= degrees; Enter runs";
        case Kind::Range: return "Mask by a range: Axis=, or the distance from Point= / Curve= / Plane=, with From= and To=; Enter runs";
        case Kind::Group: return "Mask the faces of a Polygroups group: Group=; Enter runs";
        case Kind::Box: return "Mask inside a box: Min=x,y,z Max=x,y,z; Enter runs";
        case Kind::Sphere: return "Mask inside a ball: Centre=x,y,z Radius=; Enter runs";
        case Kind::Grow: return "Grow the mask by Distance= (model units); Enter runs";
        case Kind::Shrink: return "Shrink the mask by Distance= (model units); Enter runs";
        case Kind::Feather: return "Feather the mask's border over Width= (model units); Enter runs";
        case Kind::Sharpen: return "Sharpen the mask's border; Enter runs";
        case Kind::Extract: return "Make the masked part of a mesh a new object: Thickness= (model units, negative: inwards); Enter runs";
        }
        return "";
    }
    bool has(const char* n) const { return m_opt.count(lower(n)) != 0; }
    std::string opt(const char* n, const std::string& fallback = {}) const
    {
        const auto it = m_opt.find(lower(n));
        return it == m_opt.end() ? fallback : it->second;
    }
    // What must still be given, in words; empty when the line is whole.
    std::string missing() const
    {
        switch (m_kind) {
        case Kind::Curvature: return has("radius") ? "" : "Radius= (the radius of curvature, model units)";
        case Kind::Normal: return has("direction") ? "" : "Direction= (dx,dy,dz, or X, -X, Y, -Y, Z, -Z)";
        case Kind::Range: {
            const int from = int(has("axis")) + int(has("point")) + int(has("curve")) + int(has("plane"));
            if (from != 1) return "one of Axis=X|Y|Z, Point=x,y,z, Curve=<id>, Plane=ox,oy,oz,nx,ny,nz (what the range is measured along or from)";
            return has("from") || has("to") ? "" : "From= or To= (or both)";
        }
        case Kind::Group: return has("group") ? "" : "Group= (a Polygroups group's number; several: 2,5)";
        case Kind::Box: return has("min") && has("max") ? "" : "Min=x,y,z and Max=x,y,z";
        case Kind::Sphere: return has("centre") && has("radius") ? "" : "Centre=x,y,z and Radius=";
        case Kind::Grow:
        case Kind::Shrink: return has("distance") ? "" : "Distance= (model units)";
        case Kind::Feather: return has("width") ? "" : "Width= (model units)";
        case Kind::Sharpen: return "";
        case Kind::Extract: return has("thickness") ? "" : "Thickness= (model units; negative: inwards)";
        }
        return "";
    }
    std::vector<ObjectId> targets(const CommandContext& ctx) const
    {
        std::vector<ObjectId> out;
        for (ObjectId id : ctx.doc.selected())
            if (sculptable(ctx.doc.find(id))) out.push_back(id);
        return out;
    }
    void take(const std::string& text)
    {
        std::istringstream in(text);
        for (std::string w; in >> w;) {
            const size_t eq = w.find('=');
            const std::string n = lower(eq == std::string::npos ? w : w.substr(0, eq));
            const bool is = eq != std::string::npos && eq > 0 && std::any_of(known().begin(), known().end(), [&](const Known& k) { return lower(k.name) == n; });
            if (is) m_opt[n] = w.substr(eq + 1);
            else m_unknown.push_back(w);
        }
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = promptText();
        p.valueOptions = true;
        for (const Known& k : known()) {
            OptionState o{k.name, opt(k.name, k.shown)};
            o.kind = k.kind;
            o.choices = k.choices;
            p.options.push_back(std::move(o));
        }
        return p;
    }

    // The rule's values on one object; empty with `why`.
    std::vector<float> ruleValues(CommandContext& ctx, const ON_Geometry& g, const MaskSurface& s, std::string& why) const
    {
        auto vec3 = [&](const char* n, ON_3dPoint& p) {
            const auto v = numbers(opt(n));
            if (v.size() != 3) return why = std::string(n) + " is x,y,z (model coordinates, no spaces)", false;
            p = ON_3dPoint(v[0], v[1], v[2]);
            return true;
        };
        auto length = [&](const char* n, double& out) {
            const auto v = parseNumber(opt(n));
            if (!v || !(*v > 0)) return why = std::string(n) + " is a length over 0, in model units", false;
            out = *v;
            return true;
        };
        switch (m_kind) {
        case Kind::Curvature: {
            const std::string k = lower(opt("kind", "convex"));
            if (k != "convex" && k != "concave" && k != "flat") return why = "Kind is Convex, Concave or Flat", std::vector<float>{};
            double r = 0;
            if (!length("Radius", r)) return {};
            return maskByCurvature(s, k == "convex" ? MaskCurvature::Convex : k == "concave" ? MaskCurvature::Concave : MaskCurvature::Flat, r);
        }
        case Kind::Normal: {
            ON_3dVector d = ON_3dVector::ZeroVector;
            const std::string t = lower(opt("direction"));
            const std::string axis = !t.empty() && (t[0] == '+' || t[0] == '-') ? t.substr(1) : t;
            if (axis == "x" || axis == "y" || axis == "z") {
                d[axis[0] - 'x'] = t[0] == '-' ? -1.0 : 1.0;
            } else {
                const auto v = numbers(t);
                if (v.size() == 3) d = ON_3dVector(v[0], v[1], v[2]);
            }
            if (!(d.Length() > 0)) return why = "Direction is dx,dy,dz (not zero), or X, -X, Y, -Y, Z, -Z", std::vector<float>{};
            const auto a = parseNumber(opt("angle", "45"));
            if (!a || !(*a > 0) || *a > 180) return why = "Angle is in degrees, over 0 and at most 180", std::vector<float>{};
            return maskByNormal(s, d, *a);
        }
        case Kind::Range: {
            std::optional<double> from, to;
            if (has("from")) {
                from = parseNumber(opt("from"));
                if (!from) return why = "From is a number (model units)", std::vector<float>{};
            }
            if (has("to")) {
                to = parseNumber(opt("to"));
                if (!to) return why = "To is a number (model units)", std::vector<float>{};
            }
            if (from && to && *from > *to) return why = "From is more than To: nothing lies between them", std::vector<float>{};
            if (has("axis")) {
                const std::string a = lower(opt("axis"));
                if (a != "x" && a != "y" && a != "z") return why = "Axis is X, Y or Z (the world's)", std::vector<float>{};
                return maskByRange(s, maskValuesAlongAxis(s, a[0] - 'x'), from, to);
            }
            if (has("point")) {
                ON_3dPoint p;
                if (!vec3("Point", p)) return {};
                return maskByRange(s, maskValuesFromPoint(s, p), from, to);
            }
            if (has("curve")) {
                const auto v = parseNumber(opt("curve"));
                const Object* o = v && *v >= 0 ? ctx.doc.find(ObjectId(*v)) : nullptr;
                const ON_Curve* c = o && o->geometry ? ON_Curve::Cast(o->geometry.get()) : nullptr;
                if (!c) return why = "Curve is the id of a curve (get_scene lists them); " + opt("curve") + " is not one", std::vector<float>{};
                return maskByRange(s, maskValuesFromCurve(s, *c), from, to);
            }
            const auto v = numbers(opt("plane"));
            ON_3dVector n = v.size() == 6 ? ON_3dVector(v[3], v[4], v[5]) : ON_3dVector::ZeroVector;
            if (v.size() != 6 || !n.Unitize()) return why = "Plane is ox,oy,oz,nx,ny,nz (a point and its normal, not zero)", std::vector<float>{};
            return maskByRange(s, maskValuesFromPlane(s, ON_Plane(ON_3dPoint(v[0], v[1], v[2]), n)), from, to);
        }
        case Kind::Group: {
            const auto v = numbers(opt("group"));
            std::vector<int> groups;
            for (double x : v) groups.push_back(int(x));
            if (groups.empty()) return why = "Group is a group's number (several: 2,5)", std::vector<float>{};
            return maskByGroups(g, s, groups, why);
        }
        case Kind::Box: {
            ON_3dPoint a, b;
            if (!vec3("Min", a) || !vec3("Max", b)) return {};
            const ON_3dPoint lo(std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)), hi(std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z));
            return maskByBox(s, lo, hi);
        }
        case Kind::Sphere: {
            ON_3dPoint c;
            double r = 0;
            if (!vec3("Centre", c) || !length("Radius", r)) return {};
            return maskBySphere(s, c, r);
        }
        default: break;
        }
        return {};
    }

    Step run(CommandContext& ctx)
    {
        const std::string me = name();
        if (!m_unknown.empty()) {
            std::string list, opts;
            for (const std::string& u : m_unknown) list += (list.empty() ? "" : " ") + u;
            for (const Known& k : known()) opts += std::string(opts.empty() ? "" : " ") + k.name + "=";
            return refuse(me + ": not understood: " + list + ". Its options are " + opts + ". Nothing was changed.");
        }
        if (const std::string need = missing(); !need.empty()) return refuse(me + ": give " + need + ". Nothing was changed.");
        Document& d = ctx.doc;
        std::vector<ObjectId> ids;
        if (has("id")) {
            const auto v = numbers(opt("id"));
            if (v.empty()) return refuse(me + ": Id is an object's id (several: 3,5).");
            for (double x : v) {
                if (x < 0 || !d.find(ObjectId(x))) return refuse(me + ": no object with id " + num(x) + " (get_scene lists them).");
                if (!sculptable(d.find(ObjectId(x)))) return refuse(me + ": object " + num(x) + " is not a mesh, SubD, surface or polysurface.");
                ids.push_back(ObjectId(x));
            }
        } else {
            ids = targets(ctx);
            if (ids.empty()) return refuse(me + ": select meshes, SubDs or surfaces first, or give Id=.");
        }
        MaskMode mode = MaskMode::Replace;
        if (rule()) {
            const std::string m = lower(opt("mode", "replace"));
            if (m == "replace") mode = MaskMode::Replace;
            else if (m == "add") mode = MaskMode::Add;
            else if (m == "subtract") mode = MaskMode::Subtract;
            else if (m == "intersect") mode = MaskMode::Intersect;
            else return refuse(me + ": Mode is Replace, Add, Subtract or Intersect. Nothing was changed.");
        }
        double amount = 0;
        if (m_kind == Kind::Grow || m_kind == Kind::Shrink || m_kind == Kind::Feather || m_kind == Kind::Extract) {
            const char* n = m_kind == Kind::Feather ? "Width" : m_kind == Kind::Extract ? "Thickness" : "Distance";
            const auto v = parseNumber(opt(n));
            if (!v || (m_kind == Kind::Extract ? *v == 0 : !(*v > 0)))
                return refuse(me + ": " + n + (m_kind == Kind::Extract ? " is a length in model units, not 0 (negative: inwards)." : " is a length over 0, in model units.") +
                              " Nothing was changed.");
            amount = *v;
        }

        // Worked out for every object before anything is changed: a line that cannot be done changes nothing.
        struct Made {
            ObjectId id = 0;
            std::shared_ptr<const ON_Geometry> geometry;  // null: nothing to change
            std::string line;
        };
        std::vector<Made> made;
        for (ObjectId id : ids) {
            const Object* o = d.find(id);
            const ON_Geometry& g = *o->geometry;
            const std::string head = "object " + std::to_string(id) + ": ";
            if (m_kind == Kind::Extract) {
                std::string why;
                auto mesh = maskExtracted(g, amount, why);
                if (!mesh) return refuse(me + ": " + head + why + ". Nothing was changed.");
                const bool closed = mesh->IsClosed();
                made.push_back({id, std::shared_ptr<const ON_Geometry>(mesh.release()), std::string()});
                const auto* m = ON_Mesh::Cast(made.back().geometry.get());
                made.back().line = std::to_string(m->FaceCount()) + " faces, " + (closed ? "closed, volume " + num(std::abs(meshVolume(*m))) : "open");
                continue;
            }
            auto s = maskSurfaceOf(g);
            if (!s) return refuse(me + ": " + head + "it cannot carry a mask. Nothing was changed.");
            const std::vector<float> before = s->net.mask;
            std::vector<float> after;
            if (rule()) {
                std::string why;
                const std::vector<float> values = ruleValues(ctx, g, *s, why);
                if (!why.empty() || values.size() != before.size()) return refuse(me + ": " + (why.empty() ? head + "the rule could not be worked out" : why) + ". Nothing was changed.");
                after = maskCombined(*s, before, values, mode);
            } else {
                bool any = false;
                for (float m : before) any = any || m >= 0.5f;
                if (!any) {
                    made.push_back({id, nullptr, head + "nothing is masked: nothing to " + lower(me.substr(4)) + "."});
                    continue;
                }
                after = m_kind == Kind::Grow ? maskGrown(*s, before, amount) : m_kind == Kind::Shrink ? maskGrown(*s, before, -amount)
                        : m_kind == Kind::Feather ? maskFeathered(*s, before, amount) : maskSharpened(*s, before);
            }
            int changed = 0;
            for (size_t i = 0; i < after.size(); ++i) changed += std::abs(after[i] - before[i]) > 1e-4f;
            const MaskReport was = maskReport(*s, before), now = maskReport(*s, after);
            std::string line = head + maskReportText(now) + ". " + std::to_string(changed) + " points changed";
            if (was.area > 0) line += " (before: " + num(100.0 * was.maskedArea / was.area) + "% of the area)";
            line += ".";
            if (m_kind == Kind::Feather && s->edge > 0 && amount < 2 * s->edge)
                line += " The width is under two of the object's edges (" + num(s->edge) + " each): the border cannot be that fine; it is as soft as the points allow.";
            if ((m_kind == Kind::Grow || m_kind == Kind::Shrink) && s->edge > 0 && amount < 0.5 * s->edge)
                line += " The distance is under half an edge of the object (" + num(s->edge) + "): the border moves, no whole point changes sides.";
            std::shared_ptr<const ON_Geometry> out;
            if (changed) {
                out = std::shared_ptr<const ON_Geometry>(withNetMask(g, *s, after).release());
                if (!out) return refuse(me + ": " + head + "the mask could not be put on it. Nothing was changed.");
            }
            made.push_back({id, out, line});
        }
        std::string text = me + (rule() ? " Mode=" + opt("mode", "Replace") : "") + ":";
        for (const Made& m : made) {
            if (m_kind == Kind::Extract) {
                const ObjectId added = d.add(*m.geometry);
                if (!added) return refuse(me + ": the new object could not be added.");
                text += "\n  object " + std::to_string(added) + " made from the masked part of object " + std::to_string(m.id) + ": " + m.line + ", thickness " + num(amount) + ".";
                continue;
            }
            if (m.geometry && !d.replace(m.id, *m.geometry)) return refuse(me + ": object " + std::to_string(m.id) + " could not be changed.");
            text += "\n  " + m.line;
        }
        return done(text);
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("MaskByCurvature", dn::MaskRuleCommand(dn::MaskRuleCommand::Kind::Curvature))
DN_COMMAND("MaskByNormal", dn::MaskRuleCommand(dn::MaskRuleCommand::Kind::Normal))
DN_COMMAND("MaskByRange", dn::MaskRuleCommand(dn::MaskRuleCommand::Kind::Range))
DN_COMMAND("MaskByGroup", dn::MaskRuleCommand(dn::MaskRuleCommand::Kind::Group))
DN_COMMAND("MaskByBox", dn::MaskRuleCommand(dn::MaskRuleCommand::Kind::Box))
DN_COMMAND("MaskBySphere", dn::MaskRuleCommand(dn::MaskRuleCommand::Kind::Sphere))
DN_COMMAND("MaskGrow", dn::MaskRuleCommand(dn::MaskRuleCommand::Kind::Grow))
DN_COMMAND("MaskShrink", dn::MaskRuleCommand(dn::MaskRuleCommand::Kind::Shrink))
DN_COMMAND("MaskFeather", dn::MaskRuleCommand(dn::MaskRuleCommand::Kind::Feather))
DN_COMMAND("MaskSharpen", dn::MaskRuleCommand(dn::MaskRuleCommand::Kind::Sharpen))
DN_COMMAND("MaskExtract", dn::MaskRuleCommand(dn::MaskRuleCommand::Kind::Extract))
