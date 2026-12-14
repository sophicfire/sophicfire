// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62E (docs/commands/batch62_live_modeling.md, "62E 克隆器和效果器"): the cloner commands (core/Cloner.h).
//   Cloner Mode=Grid CountX=8 CountZ=4 SpacingX=3 SpacingZ=4     a cloner of the selected objects (its sources, used as
//                                                                variants); values not given: Origin at the first
//                                                                source's middle, the rest the mode's defaults.
//                                                                HideSources=No keeps them shown; Reference=Yes clones
//                                                                62B reference copies of them. Typed word by word too.
//   EditCloner CountX=10                                          the selected cloner's own values (Mode= too)
//   EditCloner Add=Field Field=#7 ScaleFrom=0.6 ScaleTo=1.2       an effector added (on top)
//   EditCloner Layer=e1 Strength=0.5 | On=No | Move=0 | Remove    an effector's values, turned off, moved, taken off
//   EditCloner List                                               the cloner and its effectors in words
//   BakeCloner As=Instances | Objects                             the clones made plain block instances or objects
// Each run is one undo step.
#include <algorithm>
#include <cctype>
#include <sstream>

#include "core/Cloner.h"
#include "core/Command.h"
#include "core/Document.h"
#include "core/Fields.h"
#include "core/ParamOptions.h"

namespace dn {

namespace {

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::pair<std::string, std::string> splitAssign(const std::string& t)
{
    const size_t eq = t.find('=');
    if (eq == std::string::npos) return {t, {}};
    return {t.substr(0, eq), t.substr(eq + 1)};
}

std::string modeList()
{
    std::string s;
    for (int i = 0; i <= int(ClonerMode::Object); ++i) s += (s.empty() ? "" : ", ") + std::string(clonerModeName(ClonerMode(i)));
    return s;
}

std::string kindList()
{
    std::string s;
    for (int i = 0; i <= int(EffectorKind::Snap); ++i) s += (s.empty() ? "" : ", ") + std::string(effectorKindName(EffectorKind(i)));
    return s;
}

// Card OPT-CLICK: the choices of a list option.
std::vector<std::string> modeNames()
{
    std::vector<std::string> out;
    for (int i = 0; i <= int(ClonerMode::Object); ++i) out.push_back(clonerModeName(ClonerMode(i)));
    return out;
}

std::vector<std::string> kindNames()
{
    std::vector<std::string> out;
    for (int i = 0; i <= int(EffectorKind::Snap); ++i) out.push_back(effectorKindName(EffectorKind(i)));
    return out;
}

// A cloner or effector parameter's fixed values (Plane=XY ...); empty for the others.
std::vector<std::string> paramChoices(const std::string& name)
{
    const std::string n = lowerOf(name);
    if (n == "plane") return {"XY", "XZ", "YZ"};
    if (n == "where") return {"Points", "Faces"};
    if (n == "variants") return {"Turn", "Random", "Field", "First"};
    return {};
}

const ClonerParamSpec* specNamed(const std::vector<ClonerParamSpec>& specs, const std::string& name)
{
    for (const ClonerParamSpec& s : specs)
        if (lowerOf(s.name) == lowerOf(name)) return &s;
    return nullptr;
}

// The value given (Name=Value) for this name, if any.
const std::string* givenValue(const std::vector<std::pair<std::string, std::string>>& values, const std::string& name)
{
    const std::string* v = nullptr;
    for (const auto& [k, val] : values)
        if (lowerOf(k) == lowerOf(name)) v = &val;
    return v;
}

const Object* selectedCloner(const Document& doc)
{
    const Object* found = nullptr;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && isCloner(*o)) {
            if (found) return nullptr;
            found = o;
        }
    return found;
}

std::string clonerWords(const Document& doc, const Object& o)
{
    const auto d = clonerOf(*o.geometry);
    const auto clones = clonesOf(doc, o);
    int shown = 0;
    if (clones)
        for (const Clone& c : *clones) shown += c.visible;
    std::string s = "Cloner " + std::to_string(o.id) + ": " + clonerText(*d) + "; " + std::to_string(clones ? clones->size() : 0) + " clones (" +
                    std::to_string(shown) + " shown) of " + std::to_string(d->sources.size()) + " source(s).";
    if (d->effectors.empty()) return s + " No effectors (EditCloner Add=Random|Index|Field|Aim|Push|Snap).";
    for (size_t i = 0; i < d->effectors.size(); ++i) s += "\n  " + std::to_string(i) + " " + effectorText(d->effectors[i], &doc);
    return s;
}

// ---- Cloner -------------------------------------------------------------------------------------------------------------------

class ClonerCommand : public Command {
public:
    const char* name() const override { return "Cloner"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w, said;
        while (is >> w) take(w, said);
        if (!said.empty()) return cont(ctx, said);
        if (!args.empty() && !ctx.optionsWaiting && !sources(ctx.doc).empty()) return apply(ctx);
        return cont(ctx, {});
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            take(in.text, said);
            return cont(ctx, said);
        }
        if (in.kind == Input::Kind::Enter) {
            if (sources(ctx.doc).empty()) return {Step::State::Cancelled, {}, "Cloner: select the objects to clone first (they are its sources)."};
            return apply(ctx);
        }
        return cont(ctx, {});
    }

private:
    ClonerMode m_mode = ClonerMode::Grid;
    std::vector<std::pair<std::string, std::string>> m_values;
    std::string m_name = "Cloner";
    bool m_hide = true, m_reference = false;

    static std::vector<ObjectId> sources(const Document& doc)
    {
        std::vector<ObjectId> out;
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && o->geometry && !isCloner(*o) && !isField(*o->geometry)) out.push_back(id);
        return out;
    }

    void take(const std::string& text, std::string& said)
    {
        const auto [key, value] = splitAssign(text);
        const std::string k = lowerOf(key);
        if (k == "mode" || k == "type" || (value.empty() && text.find('=') == std::string::npos && clonerModeNamed(key))) {
            const std::string t = (k == "mode" || k == "type") ? value : key;
            if (auto m = clonerModeNamed(t)) m_mode = *m;
            else said += "Unknown mode \"" + t + "\": " + modeList() + ". ";
            return;
        }
        if (k == "name") {
            m_name = value;
            return;
        }
        if (k == "hidesources" || k == "reference") {
            const std::string v = lowerOf(value);
            const bool on = v.empty() || v == "yes" || v == "true" || v == "1";
            (k == "reference" ? m_reference : m_hide) = on;
            return;
        }
        if (text.find('=') == std::string::npos) {
            said += "Unknown input \"" + text + "\" (Mode=, Name=Value, HideSources=, Reference=). ";
            return;
        }
        m_values.emplace_back(key, value);
    }

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.selectObjects = sources(ctx.doc).empty();
        p.enterAfterOptions = true;
        p.text = p.selectObjects ? "Select the objects to clone (its sources). Press Enter when done"
                                 : std::string("Values for the ") + clonerModeName(m_mode) + " cloner (Name=Value). Press Enter to make it";
        // Card OPT-CLICK: each option clicked asks for its value (a list, a number, a point ...); a value not given shows
        // the mode's default (Origin: the first source's middle, so none).
        p.options.push_back(valueOption("Mode", clonerModeName(m_mode), OptionState::Kind::Choice, modeNames()));
        for (const std::string& n : clonerModeParamNames(m_mode)) {
            const ClonerParamSpec* spec = specNamed(clonerParamSpecs(), n);
            const std::string* given = givenValue(m_values, n);
            const std::string v = given ? *given : spec && lowerOf(n) != "origin" ? std::string(spec->value) : std::string();
            p.options.push_back(paramOption(n, spec ? spec->type : ModParamType::Text, v == "None" ? std::string() : v, paramChoices(n)));
        }
        p.options.push_back(valueOption("HideSources", m_hide ? "Yes" : "No", OptionState::Kind::Toggle));
        p.options.push_back(valueOption("Reference", m_reference ? "Yes" : "No", OptionState::Kind::Toggle));
        return p;
    }
    Step cont(const CommandContext& ctx, std::string msg) const { return {Step::State::Continue, prompt(ctx), std::move(msg)}; }

    Step apply(CommandContext& ctx)
    {
        const std::vector<ObjectId> src = sources(ctx.doc);
        ClonerDef d = defaultCloner(m_mode);
        // Origin at the first source's middle unless given: the clones start where it is.
        if (const Object* first = ctx.doc.find(src.front()))
            if (ModParam* o = d.param("Origin")) o->point = sourceAnchor(*first->geometry, &ctx.doc);
        std::string why;
        for (const auto& [k, v] : m_values)
            if (!setClonerParam(d, k, v, &ctx.doc, why)) return {Step::State::Continue, prompt(ctx), "Cloner: " + why};
        const ObjectId id = addCloner(ctx.doc, d, src, m_hide, m_reference, &why, m_name);
        if (!id) return {Step::State::Cancelled, {}, "Cloner: " + why};
        ctx.doc.clearSelection();
        ctx.doc.select(id);
        const auto clones = clonesOf(ctx.doc, *ctx.doc.find(id));
        return {Step::State::Done, {}, "Cloner " + std::to_string(id) + " added: " + clonerText(d) + ", " + std::to_string(clones ? clones->size() : 0) +
                                           " clones of " + std::to_string(src.size()) + " source(s). Add effectors with EditCloner Add=Random|Index|Field|Aim|Push|Snap."};
    }
};

// ---- EditCloner ---------------------------------------------------------------------------------------------------------------------

class EditClonerCommand : public Command {
public:
    const char* name() const override { return "EditCloner"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w, said;
        while (is >> w) take(w, said);
        if (!said.empty()) return cont(ctx, said);
        if (!args.empty() && !ctx.optionsWaiting && selectedCloner(ctx.doc)) {
            if (m_list && !m_changes) return {Step::State::Done, {}, clonerWords(ctx.doc, *selectedCloner(ctx.doc))};
            return apply(ctx);
        }
        return cont(ctx, {});
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            take(in.text, said);
            if (m_list) {
                m_list = false;
                const Object* o = selectedCloner(ctx.doc);
                return cont(ctx, o ? clonerWords(ctx.doc, *o) : "Select one cloner.");
            }
            return cont(ctx, said);
        }
        if (in.kind == Input::Kind::Enter) {
            const Object* o = selectedCloner(ctx.doc);
            if (!o) return {Step::State::Cancelled, {}, "Select one cloner."};
            if (!m_changes) return {Step::State::Done, {}, clonerWords(ctx.doc, *o)};
            return apply(ctx);
        }
        return cont(ctx, {});
    }

private:
    std::string m_layer;
    std::optional<EffectorKind> m_add;
    std::vector<std::pair<std::string, std::string>> m_values;
    std::optional<int> m_move;
    bool m_remove = false, m_list = false;
    int m_changes = 0;

    void take(const std::string& text, std::string& said)
    {
        const auto [key, value] = splitAssign(text);
        const std::string k = lowerOf(key);
        if (k == "list") m_list = true;
        else if (k == "layer" || k == "effector") m_layer = value;
        else if (k == "add") {
            if (auto e = effectorKindNamed(value)) m_add = e, ++m_changes;
            else said += "Add takes an effector: " + kindList() + ". ";
        } else if (k == "remove" || k == "delete") m_remove = true, ++m_changes;
        else if (k == "move") {
            try {
                m_move = std::stoi(value);
                ++m_changes;
            } catch (...) {
                said += "Move takes the new place (0 is first). ";
            }
        } else if (k == "off") m_values.emplace_back("On", "No"), ++m_changes;
        else if (!value.empty() || text.find('=') != std::string::npos) m_values.emplace_back(key, value), ++m_changes;
        else said += "Unknown input \"" + text + "\" (Name=Value, Layer=e1, Add=<effector>, On=, Move=, Remove, List). ";
    }

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.selectObjects = !selectedCloner(ctx.doc);
        p.enterAfterOptions = true;
        p.text = p.selectObjects ? "Select one cloner. Press Enter when done" : "Name=Value for the cloner, Layer=e1 for an effector, or Add=<effector>. Press Enter to apply";
        // Card OPT-CLICK: Layer offers the cloner and its effectors, Add the effector kinds; then the values of what is
        // being changed (the cloner's mode and its values, the effector's, or the new effector's), each asked for when clicked.
        const Object* o = p.selectObjects ? nullptr : selectedCloner(ctx.doc);
        const auto d = o ? clonerOf(*o->geometry) : nullptr;
        std::vector<std::string> layers = {"Cloner"};
        if (d)
            for (const Effector& e : d->effectors) layers.push_back(e.id);
        p.options = {valueOption("Layer", m_layer, OptionState::Kind::Choice, layers),
                     valueOption("Add", m_add ? effectorKindName(*m_add) : "", OptionState::Kind::Choice, kindNames()),
                     valueOption("Move", m_move ? std::to_string(*m_move) : "", OptionState::Kind::Number),
                     {"Remove", ""},
                     {"List", ""}};
        if (!d) return p;
        auto add = [&](const std::vector<ClonerParamSpec>& specs, auto current) {
            for (const ClonerParamSpec& sp : specs) {
                const std::string* given = givenValue(m_values, sp.name);
                p.options.push_back(paramOption(sp.name, sp.type, given ? *given : current(sp), paramChoices(sp.name)));
            }
        };
        const std::string layer = lowerOf(m_layer);
        if (m_add) {
            add(effectorParamSpecs(*m_add), [](const ClonerParamSpec& sp) { return std::string(sp.value); });
        } else if (layer.empty() || layer == "cloner") {
            const std::string* mode = givenValue(m_values, "Mode");
            const auto m = mode ? clonerModeNamed(*mode) : std::nullopt;
            const ClonerMode shown = m ? *m : d->mode;
            p.options.push_back(valueOption("Mode", clonerModeName(shown), OptionState::Kind::Choice, modeNames()));
            std::vector<ClonerParamSpec> specs;
            for (const std::string& n : clonerModeParamNames(shown))
                if (const ClonerParamSpec* sp = specNamed(clonerParamSpecs(), n)) specs.push_back(*sp);
            add(specs, [&](const ClonerParamSpec& sp) {
                const ModParam* mp = d->param(sp.name);
                return mp ? paramText(*mp) : std::string(sp.value);
            });
        } else if (const int i = effectorIndex(*d, m_layer); i >= 0) {
            const Effector& e = d->effectors[size_t(i)];
            const std::string* on = givenValue(m_values, "On");
            p.options.push_back(valueOption("On", on ? *on : e.enabled ? "Yes" : "No", OptionState::Kind::Toggle));
            add(effectorParamSpecs(e.kind), [&](const ClonerParamSpec& sp) {
                const ModParam* mp = e.param(sp.name);
                return mp ? paramText(*mp) : std::string(sp.value);
            });
        }
        return p;
    }
    Step cont(const CommandContext& ctx, std::string msg) const { return {Step::State::Continue, prompt(ctx), std::move(msg)}; }

    Step apply(CommandContext& ctx)
    {
        const Object* o = selectedCloner(ctx.doc);
        if (!o) return {Step::State::Cancelled, {}, "Select one cloner."};
        const ObjectId id = o->id;
        ClonerDef d = *clonerOf(*o->geometry);
        std::string why, what;
        const std::string layer = lowerOf(m_layer);
        if (m_add) {
            Effector e = defaultEffector(*m_add);
            e.id = "e" + std::to_string(d.nextId++);
            for (const auto& [k, v] : m_values)
                if (!setEffectorParam(e, k, v, &ctx.doc, why)) return {Step::State::Continue, prompt(ctx), "EditCloner: " + why};
            d.effectors.push_back(e);
            what = "added " + effectorText(e, &ctx.doc);
        } else if (layer.empty() || layer == "cloner") {
            if (m_remove || m_move) return {Step::State::Continue, prompt(ctx), "EditCloner: give Layer= (an effector's id such as e1) to move or remove it."};
            for (const auto& [k, v] : m_values)
                if (!setClonerParam(d, k, v, &ctx.doc, why)) return {Step::State::Continue, prompt(ctx), "EditCloner: " + why};
            what = clonerText(d);
        } else {
            const int i = effectorIndex(d, m_layer);
            if (i < 0) return {Step::State::Continue, prompt(ctx), "EditCloner: no effector '" + m_layer + "' (EditCloner List lists them)."};
            if (m_remove) {
                what = d.effectors[size_t(i)].id + " removed";
                d.effectors.erase(d.effectors.begin() + i);
            } else if (m_move) {
                const int to = std::clamp(*m_move, 0, int(d.effectors.size()) - 1);
                Effector e = d.effectors[size_t(i)];
                d.effectors.erase(d.effectors.begin() + i);
                d.effectors.insert(d.effectors.begin() + to, e);
                what = e.id + " moved to " + std::to_string(to);
            } else {
                Effector& e = d.effectors[size_t(i)];
                for (const auto& [k, v] : m_values)
                    if (!setEffectorParam(e, k, v, &ctx.doc, why)) return {Step::State::Continue, prompt(ctx), "EditCloner: " + why};
                what = effectorText(e, &ctx.doc);
            }
        }
        std::vector<std::string> problems;
        if (!setCloner(ctx.doc, id, d, &why, &problems)) return {Step::State::Cancelled, {}, "EditCloner: " + why};
        const auto clones = clonesOf(ctx.doc, *ctx.doc.find(id));
        std::string msg = "Cloner " + std::to_string(id) + ": " + what + "; " + std::to_string(clones ? clones->size() : 0) + " clones.";
        for (const std::string& p : problems) msg += " (" + p + ")";
        return {Step::State::Done, {}, msg};
    }
};

// ---- BakeCloner ------------------------------------------------------------------------------------------------------------------------

class BakeClonerCommand : public Command {
public:
    const char* name() const override { return "BakeCloner"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w, said;
        while (is >> w) take(w, said);
        if (!said.empty()) return cont(ctx, said);
        if (!ctx.optionsWaiting && !cloners(ctx.doc).empty()) return apply(ctx);
        return cont(ctx, {});
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            take(in.text, said);
            return cont(ctx, said);
        }
        if (in.kind == Input::Kind::Enter) {
            if (cloners(ctx.doc).empty()) return {Step::State::Cancelled, {}, "BakeCloner: select a cloner."};
            return apply(ctx);
        }
        return cont(ctx, {});
    }

private:
    bool m_objects = false;

    static std::vector<ObjectId> cloners(const Document& doc)
    {
        std::vector<ObjectId> out;
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && isCloner(*o)) out.push_back(id);
        return out;
    }

    void take(const std::string& text, std::string& said)
    {
        const auto [key, value] = splitAssign(text);
        const std::string k = lowerOf(key), v = lowerOf(value);
        const std::string as = k == "as" ? v : k;
        if (as == "instances" || as == "blocks" || as == "instance") m_objects = false;
        else if (as == "objects" || as == "geometry" || as == "object") m_objects = true;
        else said += "As is Instances or Objects. ";
    }

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.selectObjects = cloners(ctx.doc).empty();
        p.enterAfterOptions = true;
        p.text = p.selectObjects ? "Select the cloners to bake. Press Enter when done" : "Bake as. Press Enter to bake";
        p.options = {valueOption("As", m_objects ? "Objects" : "Instances", OptionState::Kind::Choice, {"Instances", "Objects"})};
        return p;
    }
    Step cont(const CommandContext& ctx, std::string msg) const { return {Step::State::Continue, prompt(ctx), std::move(msg)}; }

    Step apply(CommandContext& ctx)
    {
        size_t made = 0;
        std::string why;
        std::vector<ObjectId> all;
        for (ObjectId id : cloners(ctx.doc)) {
            const auto out = bakeCloner(ctx.doc, id, m_objects, &why);
            all.insert(all.end(), out.begin(), out.end());
            made += out.size();
        }
        ctx.doc.clearSelection();
        for (ObjectId id : all) ctx.doc.select(id);
        return {Step::State::Done, {}, "Baked: " + std::to_string(made) + (m_objects ? " objects" : " block instances") + " in place of the clones."};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Cloner", dn::ClonerCommand())
DN_COMMAND("EditCloner", dn::EditClonerCommand())
DN_COMMAND("BakeCloner", dn::BakeClonerCommand())
