// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SculptLevels and SculptLayer (docs/commands/sculpt_ai.md, card SCULPT-AI-F): a mesh's subdivision levels and its sculpt
// layers (core/SculptLevels.h). Each is typed whole in one line, an action word and Name=Value options, so a client says
// what it means and the line replays:
//
//   SculptLevels Add                 SculptLevels Level=0            SculptLevels DeleteHigher     SculptLevels DeleteLower
//   SculptLevels Reset               SculptLevels List               (the levels and layers listed; nothing changed)
//   SculptLayer New Name=wrinkles    SculptLayer Strength=0.5 Name=wrinkles    SculptLayer Off Name=wrinkles
//   SculptLayer On Name=wrinkles     SculptLayer Merge Name=wrinkles SculptLayer Delete Name=wrinkles
//   SculptLayer Current Name=wrinkles   SculptLayer Current          (no name: strokes go to the level itself)
//
// Id=n names the object (else the one selected). Every change is one undo step and says what it did to the form: points
// moved and by how much, the volume before and after. Nothing is asked in the view. The words after the name are the
// command's own (takesArguments); typed alone, it shows its actions and options to click, and runs at the action.

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/SculptLevels.h"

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
std::string signedNum(double v) { return (v >= 0 ? "+" : "") + num(v); }

// The levels and layers in words.
std::string stateText(const SculptLevelsState& s)
{
    if (!s.has) return "no levels or layers (SculptLevels Add makes the mesh level 0 and subdivides it once; SculptLayer New Name=... makes a layer)";
    std::string t = "levels (" + s.scheme + "):";
    for (size_t k = 0; k < s.levels.size(); ++k)
        t += std::string(k ? ";" : "") + " " + std::to_string(k) + ": " + std::to_string(s.levels[k].points) + " points, " + std::to_string(s.levels[k].faces) +
             " faces" + (int(k) == s.current ? " (shown)" : "");
    t += "\n  layers:";
    if (s.layers.empty()) t += " none";
    for (size_t k = 0; k < s.layers.size(); ++k) {
        const SculptLayerInfo& l = s.layers[k];
        t += std::string(k ? ";" : "") + " " + l.name + ": level " + std::to_string(l.level) + ", strength " + num(l.strength) + (l.on ? ", on" : ", off") +
             ", moves " + std::to_string(l.moved) + " points (most " + num(l.maxMove) + " at strength 1)" + (l.current ? ", current" : "");
    }
    if (!s.why.empty()) t += "\n  " + s.why + ".";
    else if (s.pending)
        t += "\n  sculpted since the last levels or layers command: " + std::to_string(s.pending) + " points (most " + num(s.pendingMax) +
             "); the next one keeps them in " + s.pendingTo + ".";
    return t;
}

std::string changeText(const SculptLevelsChange& c)
{
    std::string t;
    if (c.samePoints) {
        t = c.moved ? "moved " + std::to_string(c.moved) + " of " + std::to_string(c.pointsAfter) + " points: most " + num(c.maxMove) + " at " + num(c.maxAt.x) + "," +
                          num(c.maxAt.y) + "," + num(c.maxAt.z) + ", mean " + num(c.meanMove)
                    : "no point moved (" + std::to_string(c.pointsAfter) + " points)";
    } else {
        t = std::to_string(c.pointsAfter) + " points, " + std::to_string(c.facesAfter) + " faces (was " + std::to_string(c.pointsBefore) + " points, " +
            std::to_string(c.facesBefore) + " faces)";
    }
    if (c.closed) t += "; volume " + num(c.volumeBefore) + " -> " + num(c.volumeAfter) + " (" + signedNum(c.volumeAfter - c.volumeBefore) + ")";
    return t;
}

struct Known {
    const char* name;
    const char* shown;
    OptionState::Kind kind;
};

// The two commands' common part: an action word and Name=Value words kept, the prompt that lists them, Enter runs.
class LevelsCommand : public Command {
public:
    bool takesArguments() const override { return true; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        take(args);
        if (ready() || !m_unknown.empty()) return run(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return run(ctx);  // no action: the listing
        if (in.kind == Input::Kind::Text) {
            take(in.text);
            if (ready() || !m_unknown.empty()) return run(ctx);
        }
        return cont(prompt());
    }

protected:
    virtual const std::vector<Known>& known() const = 0;
    virtual const std::vector<std::string>& actions() const = 0;
    virtual const char* promptText() const = 0;
    virtual SculptLevelsResult act(const ON_Mesh& mesh, std::string& action, std::string& why) = 0;
    virtual bool ready() const = 0;  // an action is given, or a value that is one (Level=, Strength=)

    std::map<std::string, std::string> m_opt;
    std::string m_action;  // as in actions(), lower case
    std::vector<std::string> m_unknown;
    bool has(const char* n) const { return m_opt.count(lower(n)) != 0; }
    std::string opt(const char* n, const std::string& fallback = {}) const
    {
        const auto it = m_opt.find(lower(n));
        return it == m_opt.end() ? fallback : it->second;
    }

private:
    Step run(CommandContext& ctx)
    {
        const std::string me = name();
        if (!m_unknown.empty()) {
            std::string list, acts;
            for (const std::string& u : m_unknown) list += (list.empty() ? "" : " ") + u;
            for (const std::string& a : actions()) acts += (acts.empty() ? "" : ", ") + a;
            std::string opts;
            for (const Known& k : known()) opts += std::string(opts.empty() ? "" : " ") + k.name + "=";
            return refuse(me + ": not understood: " + list + ". An action is one of " + acts + "; the options are " + opts + ". Nothing was changed.");
        }
        Document& d = ctx.doc;
        ObjectId id = 0;
        if (has("id")) {
            const auto v = parseNumber(opt("id"));
            if (!v || *v < 0 || !d.find(ObjectId(*v))) return refuse(me + ": no object with id " + opt("id") + " (get_scene lists them).");
            id = ObjectId(*v);
        } else {
            std::vector<ObjectId> meshes;
            for (ObjectId s : d.selected())
                if (const Object* o = d.find(s); o && o->geometry && ON_Mesh::Cast(o->geometry.get())) meshes.push_back(s);
            if (meshes.size() != 1)
                return refuse(me + (meshes.empty() ? ": select one mesh first, or give Id=." : ": more than one mesh is selected: give Id=."));
            id = meshes[0];
        }
        const Object* o = d.find(id);
        const ON_Mesh* mesh = o && o->geometry ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
        if (!mesh)
            return refuse(me + ": object " + std::to_string(id) +
                          " is not a mesh. Levels and layers are kept on meshes (a SubD is already a coarse cage with its smooth surface; Sculpt's Remesh "
                          "makes a mesh of a SubD or a surface).");
        std::string action = m_action, why;
        SculptLevelsResult r = act(*mesh, action, why);
        if (!why.empty()) return refuse(me + ": " + why + ". Nothing was changed.");
        if (action == "list") return done(me + ": object " + std::to_string(id) + ": " + stateText(sculptLevelsState(*mesh)));
        if (!r.geometry) return refuse(me + ": " + r.why + ". Nothing was changed.");
        if (!d.replace(id, *r.geometry)) return refuse(me + ": the object could not be changed.");
        std::string text = me + " " + action + ": object " + std::to_string(id) + ": " + changeText(r.change) + ".";
        if (!r.note.empty()) text += "\n  " + r.note + ".";
        text += "\n  " + stateText(r.state);
        return done(text);
    }
    void take(const std::string& text)
    {
        std::istringstream in(text);
        for (std::string w; in >> w;) {
            const size_t eq = w.find('=');
            const std::string n = lower(eq == std::string::npos ? w : w.substr(0, eq));
            const bool option = eq != std::string::npos && eq > 0 && std::any_of(known().begin(), known().end(), [&](const Known& k) { return lower(k.name) == n; });
            const bool action = eq == std::string::npos && std::any_of(actions().begin(), actions().end(), [&](const std::string& a) { return lower(a) == n; });
            if (option) m_opt[n] = w.substr(eq + 1);
            else if (action) m_action = n;
            else m_unknown.push_back(w);
        }
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = promptText();
        p.valueOptions = true;
        for (const std::string& a : actions()) p.options.push_back(OptionState{a, ""});
        for (const Known& k : known()) {
            OptionState o{k.name, opt(k.name, k.shown)};
            o.kind = k.kind;
            p.options.push_back(std::move(o));
        }
        return p;
    }
};

class SculptLevelsCommand : public LevelsCommand {
public:
    const char* name() const override { return "SculptLevels"; }

protected:
    const std::vector<Known>& known() const override
    {
        using K = OptionState::Kind;
        static const std::vector<Known> k = {{"Level", "", K::Number}, {"Id", "", K::Text}};
        return k;
    }
    const std::vector<std::string>& actions() const override
    {
        static const std::vector<std::string> a = {"Add", "DeleteHigher", "DeleteLower", "Reset", "List"};
        return a;
    }
    const char* promptText() const override
    {
        return "Subdivision levels of the selected mesh: Add, Level=n, DeleteHigher, DeleteLower, Reset, or List";
    }
    bool ready() const override { return !m_action.empty() || has("level"); }
    SculptLevelsResult act(const ON_Mesh& mesh, std::string& action, std::string& why) override
    {
        if (has("level")) {
            if (!action.empty() && action != "list") return why = "Level=n shows a level; give it without " + action, SculptLevelsResult{};
            const auto v = parseNumber(opt("level"));
            if (!v || *v != std::floor(*v)) return why = "Level is a whole number (0 is the coarsest)", SculptLevelsResult{};
            action = "level";
            return sculptLevels(mesh, SculptLevelsOp::SetLevel, int(*v));
        }
        if (action.empty()) action = "list";
        if (action == "list") return {};
        const SculptLevelsOp op = action == "add" ? SculptLevelsOp::Add
                                  : action == "deletehigher" ? SculptLevelsOp::DeleteHigher
                                  : action == "deletelower" ? SculptLevelsOp::DeleteLower
                                  : SculptLevelsOp::Reset;
        return sculptLevels(mesh, op);
    }
};

class SculptLayerCommand : public LevelsCommand {
public:
    const char* name() const override { return "SculptLayer"; }

protected:
    const std::vector<Known>& known() const override
    {
        using K = OptionState::Kind;
        static const std::vector<Known> k = {{"Name", "", K::Text}, {"Strength", "", K::Number}, {"Id", "", K::Text}};
        return k;
    }
    const std::vector<std::string>& actions() const override
    {
        static const std::vector<std::string> a = {"New", "On", "Off", "Merge", "Delete", "Current", "List"};
        return a;
    }
    const char* promptText() const override
    {
        return "Sculpt layers of the selected mesh (Name= first, then the action): New, Strength=x, On, Off, Merge, Delete, Current, or List";
    }
    bool ready() const override { return !m_action.empty() || has("strength"); }
    SculptLevelsResult act(const ON_Mesh& mesh, std::string& action, std::string& why) override
    {
        const std::string name = opt("name");
        if (has("strength")) {
            if (!action.empty() && action != "list") return why = "Strength=x sets a layer's strength; give it without " + action, SculptLevelsResult{};
            const auto v = parseNumber(opt("strength"));
            if (!v) return why = "Strength is a number (1 is the layer as sculpted, 0 none of it, 0.5 half)", SculptLevelsResult{};
            action = "strength";
            return sculptLayer(mesh, SculptLayerOp::Strength, name, *v);
        }
        if (action.empty()) action = "list";
        if (action == "list") return {};
        const SculptLayerOp op = action == "new" ? SculptLayerOp::New
                                 : action == "on" ? SculptLayerOp::On
                                 : action == "off" ? SculptLayerOp::Off
                                 : action == "merge" ? SculptLayerOp::Merge
                                 : action == "delete" ? SculptLayerOp::Delete
                                 : SculptLayerOp::Current;
        return sculptLayer(mesh, op, name);
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SculptLevels", dn::SculptLevelsCommand())
DN_COMMAND("SculptLayer", dn::SculptLayerCommand())
