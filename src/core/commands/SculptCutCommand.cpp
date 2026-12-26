// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SculptCut (docs/commands/sculpt_ai.md, card SCULPT-AI-H): a mesh cut through, one side kept, the cut closed with
// faces (core/SculptCut.h). Typed whole in one line, so a client says what it means and the line replays:
//
//   SculptCut Plane=0,0,9;0,0,1                      (what is above the plane z = 9 goes; the cut is closed)
//   SculptCut Plane=0,0,9;0,0,1 Keep=Above Cap=No    (the other side, left open)
//   SculptCut Curve=7 Keep=Inside                    (the shape of closed curve 7 cut out, along the curve's own normal)
//   SculptCut Curve=7 Direction=0,1,0 Keep=0,0,5     (drawn out along Y; the side of the point 0,0,5 is kept)
//
// Id=n names the mesh (else the one selected). One undo step; the object keeps its id. The answer says what was cut:
// faces before and after, the cut line's loops and length, whether it was closed, the volume before and after. Nothing
// is asked in the view. Typed alone, it shows its options to click and runs at Enter.

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/SculptCut.h"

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
    std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}
std::string point(const ON_3dPoint& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); }

// Numbers separated by commas and semicolons; empty when a part is not a number.
std::vector<double> numbers(const std::string& text)
{
    std::vector<double> out;
    std::string part;
    auto take = [&]() {
        const auto v = parseNumber(part);
        part.clear();
        if (!v) return false;
        out.push_back(*v);
        return true;
    };
    for (char c : text) {
        if (c == ',' || c == ';') {
            if (!take()) return {};
        } else part += c;
    }
    if (!take()) return {};
    return out;
}

struct Known {
    const char* name;
    const char* shown;
    OptionState::Kind kind;
};
const std::vector<Known>& known()
{
    using K = OptionState::Kind;
    static const std::vector<Known> k = {{"Plane", "", K::Text},  {"Curve", "", K::Text}, {"Direction", "", K::Text}, {"Keep", "Below", K::Text},
                                         {"Cap", "Yes", K::Text}, {"Tolerance", "", K::Number}, {"Id", "", K::Text}};
    return k;
}

class SculptCutCommand : public Command {
public:
    const char* name() const override { return "SculptCut"; }
    bool takesArguments() const override { return true; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        take(args);
        if (has("plane") || has("curve") || !m_unknown.empty()) return run(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return run(ctx);
        if (in.kind == Input::Kind::Text) {
            take(in.text);
            if (!m_unknown.empty()) return run(ctx);
        }
        return cont(prompt());
    }

private:
    std::map<std::string, std::string> m_opt;
    std::vector<std::string> m_unknown;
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
            if (eq != std::string::npos && eq > 0 && std::any_of(known().begin(), known().end(), [&](const Known& k) { return lower(k.name) == n; })) m_opt[n] = w.substr(eq + 1);
            else m_unknown.push_back(w);
        }
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Cut the mesh: Plane=ox,oy,oz;nx,ny,nz or Curve=<id>, then Enter";
        p.valueOptions = true;
        for (const Known& k : known()) {
            OptionState o{k.name, opt(k.name, k.shown)};
            o.kind = k.kind;
            p.options.push_back(std::move(o));
        }
        return p;
    }
    Step run(CommandContext& ctx)
    {
        static const char* const usage =
            "SculptCut Plane=ox,oy,oz;nx,ny,nz (Keep=Below | Above) or SculptCut Curve=<a curve's id> (Direction=x,y,z; Keep=Inside | Outside for a closed curve, "
            "Left | Right for an open one); Keep= may also be a point x,y,z on the side to keep; Cap=Yes | No; Tolerance=; Id=<the mesh>";
        if (!m_unknown.empty()) {
            std::string list;
            for (const std::string& u : m_unknown) list += (list.empty() ? "" : " ") + u;
            return refuse("SculptCut: not understood: " + list + ". It is typed as " + usage + ". Nothing was changed.");
        }
        if (has("plane") == has("curve"))
            return refuse(std::string("SculptCut: ") + (has("plane") ? "give Plane= or Curve=, not both" : "give the cutting surface") + ": " + usage + ". Nothing was changed.");
        Document& d = ctx.doc;
        ObjectId id = 0;
        if (has("id")) {
            const auto v = parseNumber(opt("id"));
            if (!v || *v < 0 || !d.find(ObjectId(*v))) return refuse("SculptCut: no object with id " + opt("id") + " (get_scene lists them). Nothing was changed.");
            id = ObjectId(*v);
        } else {
            std::vector<ObjectId> meshes;
            for (ObjectId s : d.selected())
                if (const Object* o = d.find(s); o && o->geometry && ON_Mesh::Cast(o->geometry.get())) meshes.push_back(s);
            if (meshes.size() != 1)
                return refuse(std::string("SculptCut: ") + (meshes.empty() ? "select one mesh first, or give Id=." : "more than one mesh is selected: give Id=.") +
                              " Nothing was changed.");
            id = meshes[0];
        }
        const Object* o = d.find(id);
        const ON_Mesh* mesh = o && o->geometry ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
        if (!mesh)
            return refuse("SculptCut: object " + std::to_string(id) +
                          " is not a mesh. SculptCut cuts meshes (Sculpt's Remesh makes a mesh of a SubD or a surface; a solid is cut with BooleanDifference, "
                          "Trim or WireCut). Nothing was changed.");

        SculptCutRequest rq;
        std::string with;
        if (has("plane")) {
            const std::vector<double> v = numbers(opt("plane"));
            if (v.size() != 6) return refuse("SculptCut: Plane= is a point and a normal, six numbers: Plane=ox,oy,oz;nx,ny,nz. Nothing was changed.");
            rq.byPlane = true;
            rq.planeAt = ON_3dPoint(v[0], v[1], v[2]);
            rq.planeNormal = ON_3dVector(v[3], v[4], v[5]);
            if (has("direction")) return refuse("SculptCut: Direction= goes with Curve= (the way the curve is drawn out); a plane needs none. Nothing was changed.");
            with = "the plane through " + point(rq.planeAt) + " (normal " + num(v[3]) + "," + num(v[4]) + "," + num(v[5]) + ")";
        } else {
            const auto v = parseNumber(opt("curve"));
            const Object* c = v && *v >= 0 ? d.find(ObjectId(*v)) : nullptr;
            rq.curve = c && c->geometry ? ON_Curve::Cast(c->geometry.get()) : nullptr;
            if (!rq.curve) return refuse("SculptCut: Curve= is the id of a curve; " + opt("curve") + " is not one (get_scene lists them). Nothing was changed.");
            rq.byPlane = false;
            if (has("direction")) {
                const std::vector<double> dir = numbers(opt("direction"));
                if (dir.size() != 3) return refuse("SculptCut: Direction= is three numbers: Direction=x,y,z. Nothing was changed.");
                rq.direction = ON_3dVector(dir[0], dir[1], dir[2]);
                if (rq.direction.IsZero()) return refuse("SculptCut: Direction= is not zero. Nothing was changed.");
            }
            with = "curve " + opt("curve") + " drawn out along " + (has("direction") ? opt("direction") : std::string("its own plane's normal"));
        }
        if (has("keep")) {
            using Keep = SculptCutRequest::Keep;
            const std::string k = lower(opt("keep"));
            static const std::map<std::string, Keep> words = {{"below", Keep::Below},     {"above", Keep::Above}, {"inside", Keep::Inside},
                                                              {"outside", Keep::Outside}, {"left", Keep::Left},   {"right", Keep::Right}};
            if (const auto it = words.find(k); it != words.end()) rq.keep = it->second;
            else if (const std::vector<double> at = numbers(opt("keep")); at.size() == 3) rq.keep = Keep::Point, rq.keepPoint = ON_3dPoint(at[0], at[1], at[2]);
            else
                return refuse("SculptCut: Keep= is Below or Above (a plane), Inside or Outside (a closed curve), Left or Right (an open curve), or a point x,y,z on the "
                              "side to keep. Nothing was changed.");
        }
        if (has("cap")) {
            const std::string c = lower(opt("cap"));
            if (c != "yes" && c != "no") return refuse("SculptCut: Cap= is Yes or No. Nothing was changed.");
            rq.cap = c == "yes";
        }
        if (has("tolerance")) {
            const auto v = parseNumber(opt("tolerance"));
            if (!v || !(*v > 0)) return refuse("SculptCut: Tolerance= is a length above zero (how far the cut line may lie from a curve's surface). Nothing was changed.");
            rq.tolerance = *v;
        }

        SculptCutResult r = sculptCut(*mesh, rq);
        if (!r.mesh) return refuse("SculptCut: " + r.why + ". Nothing was changed.");
        if (!d.replace(id, *r.mesh)) return refuse("SculptCut: the object could not be changed. Nothing was changed.");

        std::string text = "SculptCut: object " + std::to_string(id) + " cut by " + with + ", kept " + r.kept + ": " + std::to_string(r.facesBefore) + " -> " +
                           std::to_string(r.facesAfter) + " faces, " + std::to_string(r.pointsBefore) + " -> " + std::to_string(r.pointsAfter) + " points (" +
                           std::to_string(r.cutPoints) + " made on the cut" + (r.refined ? ", " + std::to_string(r.refined) + " before it to follow the curve" : "") + ").";
        text += "\n  cut line: " + std::to_string(r.loops) + (r.loops == 1 ? " closed loop" : " closed loops") +
                (r.openRuns ? " and " + std::to_string(r.openRuns) + (r.openRuns == 1 ? " open run" : " open runs") : std::string()) + ", " + num(r.cutLength) + " long" +
                (rq.byPlane ? std::string() : "; it lies within " + num(r.offCurve) + " of the curve's surface") + ".";
        if (r.capped) text += "\n  closed with " + std::to_string(r.capFaces) + " faces (area " + num(r.capArea) + ").";
        else if (rq.cap && !r.capWhy.empty()) text += "\n  not closed: " + r.capWhy + ".";
        else if (!rq.cap) text += "\n  left open (Cap=No).";
        if (r.closedBefore && r.closedAfter && r.volumeBefore > 0)
            text += "\n  volume " + num(r.volumeBefore) + " -> " + num(r.volumeAfter) + " (" + num(100.0 * (r.volumeBefore - r.volumeAfter) / r.volumeBefore) +
                    "% cut off); the mesh is closed.";
        else
            text += "\n  area " + num(r.areaBefore) + " -> " + num(r.areaAfter) + "; the mesh is " + (r.closedAfter ? "closed" : "open") +
                    (r.closedBefore && !r.closedAfter ? " (it was closed before the cut)" : "") + ".";
        if (r.box.IsValid()) text += "\n  box now: " + point(r.box.m_min) + " to " + point(r.box.m_max) + ".";
        return done(text);
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SculptCut", dn::SculptCutCommand())
