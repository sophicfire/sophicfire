// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SculptMark and SculptEvaluate (docs/commands/sculpt_ai.md, card SCULPT-AI-B): a mark keeps an object as it is now;
// SculptEvaluate says what changed since a mark (or against another object): signed distances, volume added and taken,
// the places that changed most, the outlines (core/SculptEvaluate.h). Neither changes the model. Options are typed
// Name=Value and start from their defaults at every run.
//
//   SculptMark Id=3 Name=blockin          SculptMark List=Yes          SculptMark Id=3 Name=blockin Drop=Yes
//   SculptEvaluate Id=3 Since=blockin     SculptEvaluate Id=3 Against=4
#include <algorithm>
#include <cctype>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/SculptEvaluate.h"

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
bool yes(const std::string& v)
{
    const std::string t = lower(v);
    return t == "yes" || t == "true" || t == "on" || t == "y" || t == "1";
}
bool sculptable(const Object* o)
{
    return o && o->geometry && (ON_Mesh::Cast(o->geometry.get()) || ON_SubD::Cast(o->geometry.get()) || ON_Brep::Cast(o->geometry.get()));
}

struct Known {
    const char* name;
    const char* shown;
    OptionState::Kind kind;
};

// The two commands' common part: Name=Value words kept, the prompt that lists them, Enter runs.
class OptionsCommand : public Command {
public:
    bool recordsUndo() const override { return false; }  // nothing is changed
    Step start(CommandContext& ctx, const std::string& args) override
    {
        take(args);
        if (ctx.optionsWaiting || (m_opt.empty() && m_unknown.empty() && ctx.doc.selected().empty())) {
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

protected:
    virtual const std::vector<Known>& known() const = 0;
    virtual const char* promptText() const = 0;
    virtual Step run(CommandContext& ctx) = 0;
    std::map<std::string, std::string> m_opt;
    std::vector<std::string> m_unknown;
    bool has(const char* n) const { return m_opt.count(lower(n)) != 0; }
    std::string opt(const char* n, const std::string& fallback = {}) const
    {
        const auto it = m_opt.find(lower(n));
        return it == m_opt.end() ? fallback : it->second;
    }
    std::string optionNames() const
    {
        std::string s;
        for (const Known& k : known()) s += std::string(s.empty() ? "" : " ") + k.name + "=";
        return s;
    }
    // The object: Id=, else the one selected. 0 with `why`.
    ObjectId object(CommandContext& ctx, std::string& why) const
    {
        const Document& d = ctx.doc;
        if (has("id")) {
            const auto v = parseNumber(opt("id"));
            if (!v || *v < 0 || !d.find(ObjectId(*v))) return why = "no object with id " + opt("id") + " (get_scene lists them)", 0;
            if (!sculptable(d.find(ObjectId(*v)))) return why = "object " + opt("id") + " is not a mesh, SubD, surface or polysurface", 0;
            return ObjectId(*v);
        }
        std::vector<ObjectId> picked;
        for (ObjectId id : d.selected())
            if (sculptable(d.find(id))) picked.push_back(id);
        if (picked.size() == 1) return picked[0];
        return why = picked.empty() ? "select one mesh, SubD or surface first, or give Id=" : "more than one object is selected: give Id=", 0;
    }

private:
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
            p.options.push_back(std::move(o));
        }
        return p;
    }
};

class SculptMarkCommand : public OptionsCommand {
public:
    const char* name() const override { return "SculptMark"; }

protected:
    const std::vector<Known>& known() const override
    {
        using K = OptionState::Kind;
        static const std::vector<Known> k = {{"Name", "", K::Text}, {"Id", "", K::Text}, {"List", "No", K::Toggle}, {"Drop", "No", K::Toggle}};
        return k;
    }
    const char* promptText() const override { return "Type the mark's options, then press Enter (Name=blockin Id=3; List=Yes lists the marks)"; }
    Step run(CommandContext& ctx) override
    {
        Document& d = ctx.doc;
        if (!m_unknown.empty())
            return refuse("SculptMark: \"" + m_unknown.front() + "\" is not an option of SculptMark. Its options: " + optionNames() + ". Nothing was marked.");
        if (yes(opt("list"))) {
            const auto list = sculptMarksOf(d);
            if (list.empty()) return done("SculptMark: no marks (SculptMark Id=3 Name=blockin makes one).");
            std::string t = "SculptMark: " + std::to_string(list.size()) + " mark" + (list.size() == 1 ? "" : "s") + " (kept until Sophicfire quits; at most 8):";
            for (const auto& m : list) {
                const Object* o = d.find(m.id);
                t += "\n  " + m.name + ": object " + std::to_string(m.id) + (o && o->geometry == m.geometry ? ", unchanged since" : ", changed since");
            }
            return done(t);
        }
        std::string why;
        const ObjectId id = object(ctx, why);
        if (!id) return refuse("SculptMark: " + why + ". Nothing was marked.");
        if (yes(opt("drop"))) {
            const bool was = sculptDropMark(d, id, opt("name"));
            return done(was ? "SculptMark: dropped " + (has("name") ? "mark \"" + opt("name") + "\"" : std::string("the marks")) + " of object " + std::to_string(id) + "."
                            : "SculptMark: object " + std::to_string(id) + " has no " + (has("name") ? "mark \"" + opt("name") + "\"." : std::string("marks.")));
        }
        std::string nm = opt("name");
        if (nm.empty()) nm = "mark" + std::to_string(sculptMarksOf(d).size() + 1);
        const std::string dropped = sculptAddMark(d, id, nm, d.find(id)->geometry);
        return done("SculptMark: object " + std::to_string(id) + " marked as \"" + nm + "\" (kept in memory until Sophicfire quits, not saved; the model is not changed). " +
                    "SculptEvaluate Id=" + std::to_string(id) + " Since=" + nm + " says what changed since." +
                    (dropped.empty() ? "" : " The oldest mark, " + dropped + ", was dropped (at most 8)."));
    }
};

class SculptEvaluateCommand : public OptionsCommand {
public:
    const char* name() const override { return "SculptEvaluate"; }

protected:
    const std::vector<Known>& known() const override
    {
        using K = OptionState::Kind;
        static const std::vector<Known> k = {{"Since", "", K::Text}, {"Against", "", K::Text}, {"Id", "", K::Text}};
        return k;
    }
    const char* promptText() const override { return "Type what to compare with, then press Enter (Since=a mark's name, or Against=another object's id; Id=the object)"; }
    Step run(CommandContext& ctx) override
    {
        Document& d = ctx.doc;
        if (!m_unknown.empty())
            return refuse("SculptEvaluate: \"" + m_unknown.front() + "\" is not an option of SculptEvaluate. Its options: " + optionNames() + ".");
        std::string why;
        const ObjectId id = object(ctx, why);
        if (!id) return refuse("SculptEvaluate: " + why + ".");
        if (has("since") && has("against")) return refuse("SculptEvaluate: give Since= (a mark) or Against= (another object), not both.");
        std::shared_ptr<const ON_Geometry> before;
        std::string what;
        if (has("against")) {
            const auto v = parseNumber(opt("against"));
            const Object* o = v && *v >= 0 ? d.find(ObjectId(*v)) : nullptr;
            if (!o) return refuse("SculptEvaluate: no object with id " + opt("against") + " (Against= is another object's id).");
            if (!sculptable(o)) return refuse("SculptEvaluate: object " + opt("against") + " is not a mesh, SubD, surface or polysurface.");
            if (ObjectId(*v) == id) return refuse("SculptEvaluate: Against= is another object, not the object itself (a mark compares an object with itself earlier: Since=).");
            before = o->geometry;
            what = "object " + opt("against") + " (taken as the earlier form)";
        } else {
            const auto m = sculptFindMark(d, id, opt("since"));
            if (!m) {
                std::string have;
                for (const auto& k : sculptMarksOf(d))
                    if (k.id == id) have += (have.empty() ? "" : ", ") + k.name;
                return refuse("SculptEvaluate: object " + std::to_string(id) + " has no " + (has("since") ? "mark \"" + opt("since") + "\"" : std::string("mark")) +
                              (have.empty() ? " (SculptMark Id=" + std::to_string(id) + " Name=blockin makes one before the changes)." : " (its marks: " + have + ")."));
            }
            before = m->geometry;
            what = "mark \"" + m->name + "\"";
        }
        if (ctx.progress) ctx.progress("Measuring", 0.1);
        SculptEvaluation e = sculptEvaluate(*before, *d.find(id)->geometry, d.absoluteTolerance());
        if (ctx.progress) ctx.progress("", 1);
        if (!e.ok) return refuse("SculptEvaluate: " + e.why + ".");
        const std::string text = sculptEvaluationText(e, what);
        SculptEvaluateRun& last = lastSculptEvaluate();
        ++last.serial;
        last.id = id;
        last.against = what;
        last.evaluation = std::move(e);
        return done(text);
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SculptMark", dn::SculptMarkCommand())
DN_COMMAND("SculptEvaluate", dn::SculptEvaluateCommand())
