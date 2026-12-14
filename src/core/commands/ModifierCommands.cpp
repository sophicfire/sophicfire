// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62A (docs/commands/batch62_live_modeling.md): the modifier stack's commands (core/Modifiers.h).
//   AddModifier Type=Bend Degrees=60          a layer added on the selected objects (or select them, Enter); its other
//                                             values suit each object (Bend along its longest side ...). Typed word by
//                                             word: AddModifier, Bend, Degrees=60, Enter.
//   AddModifier Type=Fillet Edges=side.north|top Radius=2
//   EditModifiers Layer=m2 Degrees=30         a layer's values (Layer: its id, its index, or its type when only one has it)
//   EditModifiers Layer=m2 On=No | Move=0 | Remove   turned off, moved to place 0, taken off
//   EditModifiers Base=Yes / Base=No          edit the base (the object shows its base; edits go to it) / back to the result
//   EditModifiers List                        the stack in words
//   CollapseModifiers                         the whole stack baked: an ordinary object again
//   CollapseModifiers Layer=m2                that layer and every one before it baked into the base
// Each run is one undo step. Alone in the window, EditModifiers shows the Properties panel's modifier list.
// Card 62B (reference copies: Copy Reference=Yes, and the arrays' Reference=Yes):
//   MakeUnique                                the selected reference copies share no more (each keeps its shape)
//   SelReferences                             every object that shares a base with a selected one is selected
#include <algorithm>
#include <cctype>
#include <sstream>

#include "core/Cloner.h"  // card 62E: a cloner takes effectors, not modifiers
#include "core/Command.h"
#include "core/Document.h"
#include "core/Fields.h"  // card 62D: masks in words
#include "core/Modifiers.h"
#include "core/ParamOptions.h"  // card OPT-CLICK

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

std::string kindList()
{
    std::string s;
    for (const ModKindSpec& k : modifierKinds()) s += (s.empty() ? "" : ", ") + std::string(k.name);
    return s;
}

// Card OPT-CLICK: the modifier types (those done) for Type=, and a parameter's fixed values (Orient=Freeform ...).
std::vector<std::string> kindNames()
{
    std::vector<std::string> out;
    for (const ModKindSpec& k : modifierKinds())
        if (k.done) out.push_back(k.name);
    return out;
}

std::vector<std::string> paramChoices(const std::string& name)
{
    if (lowerOf(name) == "orient") return {"Freeform", "Roadlike", "None"};
    return {};
}

std::vector<ObjectId> withGeometry(const Document& doc)
{
    std::vector<ObjectId> out;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && o->geometry) out.push_back(id);
    return out;
}

std::string stackWords(const Document& doc, const Object& o)
{
    std::string s = "Object " + std::to_string(o.id) + ":";
    const std::string sharing = o.modifiers ? sharingText(doc, o) : std::string();  // card 62B
    if (!sharing.empty()) s += " " + sharing + ";";
    if (!o.modifiers || o.modifiers->layers.empty()) return s + " no modifiers.";
    if (o.modifiers->editingBase) s += " (editing the base)";
    for (size_t i = 0; i < o.modifiers->layers.size(); ++i) {
        const Modifier& m = o.modifiers->layers[i];
        const bool shared = !sharing.empty() && i < o.modifiers->shared;
        s += "\n  " + std::to_string(i) + " " + m.id + " " + modifierKindName(m.kind) + (m.enabled ? "" : " (off)") + (shared ? " (shared)" : "") + ":";
        for (const ModParam& p : m.params)
            if (p.type != ModParamType::Points) s += " " + p.name + "=" + paramText(p);
        if (m.maskField) s += " Mask=" + maskText(m, &doc);  // card 62D
        if (i < o.modifiers->cache.size() && !o.modifiers->cache[i].problem.empty()) s += "  [" + o.modifiers->cache[i].problem + "]";
    }
    return s;
}

// ---- AddModifier ------------------------------------------------------------------------------------------------------

class AddModifierCommand : public Command {
public:
    const char* name() const override { return "AddModifier"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w, said;
        while (is >> w) take(w, said);
        if (!said.empty()) return cont(ctx, said);
        if (m_kind && !withGeometry(ctx.doc).empty() && !ctx.optionsWaiting && !args.empty()) return apply(ctx);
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
            if (withGeometry(ctx.doc).empty()) return {Step::State::Cancelled, {}, "Select the objects to add the modifier to."};
            if (!m_kind) return cont(ctx, "Which modifier? " + kindList() + ".");
            return apply(ctx);
        }
        return cont(ctx, {});
    }

private:
    std::optional<ModKind> m_kind;
    std::vector<std::pair<std::string, std::string>> m_values;

    std::string maskGiven() const
    {
        std::string v;
        for (const auto& [k, val] : m_values)
            if (lowerOf(k) == "mask") v = val;
        return v;
    }

    void take(const std::string& text, std::string& said)
    {
        const auto [key, value] = splitAssign(text);
        if (lowerOf(key) == "type" || (value.empty() && text.find('=') == std::string::npos)) {
            const std::string t = lowerOf(key) == "type" ? value : key;
            if (auto k = modifierKindNamed(t)) m_kind = k;
            else said += "Unknown modifier \"" + t + "\": " + kindList() + ". ";
            return;
        }
        m_values.emplace_back(key, value);
    }

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        const bool none = withGeometry(ctx.doc).empty();
        p.selectObjects = none;
        p.enterAfterOptions = true;
        if (!m_kind) {
            p.text = none ? "Select objects for the modifier, then type its type (Bend, Twist ...). Press Enter when done" : "Modifier type";
            for (const ModKindSpec& k : modifierKinds()) p.options.push_back({k.name, ""});
            return p;
        }
        p.text = std::string(none ? "Select objects for the " : "Values for the ") + modifierKindName(*m_kind) + " modifier (Name=Value). Press Enter to add it";
        // Card OPT-CLICK: Type clicked offers the types; a value clicked asks for it (its default suits the object, so
        // none is shown until given).
        p.options.push_back(valueOption("Type", modifierKindName(*m_kind), OptionState::Kind::Choice, kindNames()));
        for (const ModParamSpec& s : modifierKind(*m_kind).params) {
            std::string v;
            for (const auto& [k, val] : m_values)
                if (lowerOf(k) == lowerOf(s.name)) v = val;
            if (s.type != ModParamType::Points) p.options.push_back(paramOption(s.name, s.type, v, paramChoices(s.name)));
        }
        p.options.push_back(valueOption("Mask", maskGiven(), OptionState::Kind::Text));
        return p;
    }
    Step cont(const CommandContext& ctx, std::string msg) const { return {Step::State::Continue, prompt(ctx), std::move(msg)}; }

    Step apply(CommandContext& ctx)
    {
        std::string said;
        int added = 0;
        for (ObjectId id : withGeometry(ctx.doc)) {
            const Object* o = ctx.doc.find(id);
            if (isCloner(*o)) {  // card 62E: a cloner's layers are its effectors
                said += "Object " + std::to_string(id) + " is a cloner: its layers are effectors (EditCloner Add=Random|Index|Field|Aim|Push|Snap). ";
                continue;
            }
            auto s = stackOf(ctx.doc, *o);
            const auto input = evaluateStack(*s, ctx.doc.absoluteTolerance(), true).geometry;  // placed (62B)
            Modifier m = defaultModifier(*m_kind, input ? *input : *o->geometry, ctx.cplane);
            m.id = "m" + std::to_string(s->nextId++);
            followBaseHeight(m, *s);  // card 77J (62B)
            std::string why;
            for (const auto& [k, v] : m_values)
                if (!setParam(m, k, v, &ctx.doc, why)) return {Step::State::Continue, prompt(ctx), "AddModifier: " + why};
            s->layers.push_back(m);
            s->cache.resize(s->layers.size());
            std::vector<std::string> problems;
            if (!applyStack(ctx.doc, id, s, &why, &problems)) {
                said += "Object " + std::to_string(id) + ": " + why + ". ";
                continue;
            }
            ++added;
            said += "Object " + std::to_string(id) + ": " + modifierKindName(*m_kind) + " added as " + m.id + " (layer " +
                    std::to_string(s->layers.size() - 1) + ").";
            for (const std::string& p : problems) said += " " + p + ".";
            said += " ";
        }
        if (!added) return {Step::State::Cancelled, {}, said};
        return {Step::State::Done, {}, said};
    }
};

// ---- EditModifiers ----------------------------------------------------------------------------------------------------

class EditModifiersCommand : public Command {
public:
    const char* name() const override { return "EditModifiers"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w, said;
        while (is >> w) take(w, said);
        if (!said.empty()) return cont(ctx, said);
        if (!args.empty() && !ctx.optionsWaiting && target(ctx)) return apply(ctx);
        return cont(ctx, {});
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            take(in.text, said);
            if (m_list) {
                const Object* o = target(ctx);
                m_list = false;
                return cont(ctx, o ? stackWords(ctx.doc, *o) : "Select one object with modifiers.");
            }
            return cont(ctx, said);
        }
        if (in.kind == Input::Kind::Enter) {
            if (!target(ctx)) return {Step::State::Cancelled, {}, "Select one object with modifiers."};
            if (!m_changes) return {Step::State::Done, {}, stackWords(ctx.doc, *target(ctx))};
            return apply(ctx);
        }
        return cont(ctx, {});
    }

private:
    std::string m_layer;
    std::vector<std::pair<std::string, std::string>> m_values;
    std::optional<bool> m_on, m_base;
    std::optional<int> m_move;
    bool m_remove = false, m_list = false;
    int m_changes = 0;

    const Object* target(const CommandContext& ctx) const
    {
        const auto ids = withGeometry(ctx.doc);
        if (ids.size() != 1) return nullptr;
        const Object* o = ctx.doc.find(ids.front());
        return o && o->modifiers ? o : nullptr;
    }

    void take(const std::string& text, std::string& said)
    {
        const auto [key, value] = splitAssign(text);
        const std::string k = lowerOf(key);
        auto yes = [&](const std::string& v) { const std::string l = lowerOf(v); return l.empty() || l == "yes" || l == "true" || l == "on"; };
        if (k == "list") m_list = true;
        else if (k == "layer") m_layer = value;
        else if (k == "on" || k == "enabled") m_on = yes(value), ++m_changes;
        else if (k == "off") m_on = false, ++m_changes;
        else if (k == "base") m_base = yes(value), ++m_changes;
        else if (k == "remove" || k == "delete") m_remove = true, ++m_changes;
        else if (k == "move") {
            try {
                m_move = std::stoi(value);
                ++m_changes;
            } catch (...) {
                said += "Move takes the new place (0 is first). ";
            }
        } else if (!value.empty() || text.find('=') != std::string::npos) m_values.emplace_back(key, value), ++m_changes;
        else said += "Unknown input \"" + text + "\" (Layer=, a value Name=Value, On=, Move=, Remove, Base=, List). ";
    }

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.selectObjects = !target(ctx);
        p.enterAfterOptions = true;
        p.text = p.selectObjects ? "Select one object with modifiers. Press Enter when done" : "Layer=<id> and Name=Value to change. Press Enter to apply";
        // Card OPT-CLICK: Layer offers the object's layers; On and Base flip (asked when not known); then the chosen layer's
        // values (the only layer's when it has one), each asked for when clicked.
        const Object* o = p.selectObjects ? nullptr : target(ctx);
        std::vector<std::string> layers;
        int i = -1;
        if (o) {
            for (const Modifier& m : o->modifiers->layers) layers.push_back(m.id);
            i = layerIndex(*o->modifiers, m_layer.empty() && layers.size() == 1 ? "0" : m_layer);
        }
        const Modifier* m = i >= 0 ? &o->modifiers->layers[size_t(i)] : nullptr;
        const std::string on = m_on ? (*m_on ? "Yes" : "No") : m ? (m->enabled ? "Yes" : "No") : "";
        p.options = {valueOption("Layer", m_layer, OptionState::Kind::Choice, layers),
                     valueOption("On", on, OptionState::Kind::Toggle),
                     valueOption("Move", m_move ? std::to_string(*m_move) : "", OptionState::Kind::Number),
                     {"Remove", ""},
                     valueOption("Base", m_base ? (*m_base ? "Yes" : "No") : o && o->modifiers->editingBase ? "Yes" : "", OptionState::Kind::Toggle),
                     {"List", ""}};
        if (!m) return p;
        for (const ModParam& mp : m->params) {
            if (mp.type == ModParamType::Points) continue;
            std::string v = paramText(mp);
            for (const auto& [k, val] : m_values)
                if (lowerOf(k) == lowerOf(mp.name)) v = val;
            p.options.push_back(paramOption(mp.name, mp.type, v, paramChoices(mp.name)));
        }
        std::string mask;
        for (const auto& [k, val] : m_values)
            if (lowerOf(k) == "mask") mask = val;
        p.options.push_back(valueOption("Mask", mask, OptionState::Kind::Text));
        return p;
    }
    Step cont(const CommandContext& ctx, std::string msg) const { return {Step::State::Continue, prompt(ctx), std::move(msg)}; }

    Step apply(CommandContext& ctx)
    {
        const Object* o = target(ctx);
        if (!o) return {Step::State::Cancelled, {}, "Select one object with modifiers."};
        const ObjectId id = o->id;
        std::string why;
        if (m_base && m_values.empty() && !m_on && !m_move && !m_remove) {
            if (!setEditingBase(ctx.doc, id, *m_base, &why)) return {Step::State::Cancelled, {}, "EditModifiers: " + why};
            return {Step::State::Done, {}, *m_base ? "Editing the base of object " + std::to_string(id) + ": change it, then EditModifiers Base=No." : "The stack worked out on the base again."};
        }
        const ModifierStack& old = *o->modifiers;
        const int i = layerIndex(old, m_layer.empty() && old.layers.size() == 1 ? "0" : m_layer);
        if (i < 0) return {Step::State::Continue, prompt(ctx), "EditModifiers: give Layer= (an id such as m2, an index, or a type only one layer has)."};
        std::shared_ptr<ModifierStack> s;
        std::string what;
        if (m_remove) {
            s = editedCopy(old, size_t(i));
            what = old.layers[size_t(i)].id + " removed";
            s->layers.erase(s->layers.begin() + i);
            s->cache.erase(s->cache.begin() + i);
        } else if (m_move) {
            const int to = std::clamp(*m_move, 0, int(old.layers.size()) - 1);
            s = editedCopy(old, size_t(std::min(i, to)));
            Modifier m = s->layers[size_t(i)];
            s->layers.erase(s->layers.begin() + i);
            s->layers.insert(s->layers.begin() + to, m);
            what = m.id + " moved to " + std::to_string(to);
        } else {
            s = editedCopy(old, size_t(i));
            Modifier& m = s->layers[size_t(i)];
            if (m_on) m.enabled = *m_on;
            for (const auto& [k, v] : m_values)
                if (!setParam(m, k, v, &ctx.doc, why)) return {Step::State::Continue, prompt(ctx), "EditModifiers: " + why};
            what = m.id + " changed";
        }
        if (m_base) s->editingBase = *m_base;
        std::vector<std::string> problems;
        if (!applyStack(ctx.doc, id, s, &why, &problems)) return {Step::State::Cancelled, {}, "EditModifiers: " + why};
        std::string msg = "Object " + std::to_string(id) + ": " + what + ".";
        for (const std::string& p : problems) msg += " " + p + ".";
        return {Step::State::Done, {}, msg};
    }
};

// ---- CollapseModifiers ------------------------------------------------------------------------------------------------

class CollapseModifiersCommand : public Command {
public:
    const char* name() const override { return "CollapseModifiers"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w;
        while (is >> w) take(w);
        if (!targets(ctx).empty() && !ctx.optionsWaiting) return apply(ctx);
        return cont(ctx, {});
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            take(in.text);
            return cont(ctx, {});
        }
        if (in.kind == Input::Kind::Enter) {
            if (targets(ctx).empty()) return {Step::State::Cancelled, {}, "Select objects with modifiers."};
            return apply(ctx);
        }
        return cont(ctx, {});
    }

private:
    std::string m_layer;

    void take(const std::string& text)
    {
        const auto [key, value] = splitAssign(text);
        if (lowerOf(key) == "layer") m_layer = value;
    }

    std::vector<ObjectId> targets(const CommandContext& ctx) const
    {
        std::vector<ObjectId> out;
        for (ObjectId id : withGeometry(ctx.doc))
            if (ctx.doc.find(id)->modifiers) out.push_back(id);
        return out;
    }

    Prompt prompt(const CommandContext&) const
    {
        Prompt p;
        p.selectObjects = true;
        p.enterAfterOptions = true;
        p.text = "Select objects with modifiers to collapse. Press Enter when done";
        p.options = {valueOption("Layer", m_layer.empty() ? std::string("All") : m_layer, OptionState::Kind::Text)};  // card OPT-CLICK
        return p;
    }
    Step cont(const CommandContext& ctx, std::string msg) const { return {Step::State::Continue, prompt(ctx), std::move(msg)}; }

    Step apply(CommandContext& ctx)
    {
        std::string said;
        int done = 0;
        for (ObjectId id : targets(ctx)) {
            const Object* o = ctx.doc.find(id);
            const bool all = m_layer.empty() || lowerOf(m_layer) == "all";
            const int i = all ? -1 : layerIndex(*o->modifiers, m_layer);
            if (!all && i < 0) {
                said += "Object " + std::to_string(id) + " has no layer " + m_layer + ". ";
                continue;
            }
            std::string why;
            if (!collapseStack(ctx.doc, id, i, &why)) {
                said += "Object " + std::to_string(id) + ": " + why + ". ";
                continue;
            }
            ++done;
            const Object* now = ctx.doc.find(id);
            said += "Object " + std::to_string(id) + ": " +
                    (now->modifiers ? "baked into the base up to " + m_layer + " (" + std::to_string(now->modifiers->layers.size()) + " layers left)." : std::string("the stack baked; an ordinary object now.")) + " ";
        }
        if (!done) return {Step::State::Cancelled, {}, said.empty() ? "Nothing to collapse." : said};
        return {Step::State::Done, {}, said};
    }
};

// ---- card 62B: MakeUnique, SelReferences --------------------------------------------------------------------------------

// The selected reference copies, or select them and press Enter.
class MakeUniqueCommand : public Command {
public:
    const char* name() const override { return "MakeUnique"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) return apply(ctx);
        return cont();
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
            return apply(ctx);
        }
        return cont("Select reference copies in a viewport, then press Enter.");
    }

private:
    Step cont(std::string msg = {}) const
    {
        Prompt p;
        p.text = "Select reference copies to make unique. Press Enter when done";
        p.selectObjects = true;
        return {Step::State::Continue, p, std::move(msg)};
    }
    Step apply(CommandContext& ctx)
    {
        int done = 0, skipped = 0;
        std::string said;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (!o || !o->modifiers || o->modifiers->shareKey.empty()) {
                ++skipped;
                continue;
            }
            std::string why;
            if (!makeUnique(ctx.doc, id, &why)) {
                said += "Object " + std::to_string(id) + ": " + why + ". ";
                continue;
            }
            ++done;
        }
        if (!done)
            return {Step::State::Cancelled, {}, said.empty() ? "No reference copy selected (Copy Reference=Yes makes them)." : said};
        said += done == 1 ? "1 object made unique: it no longer shares its base and layers." :
                            std::to_string(done) + " objects made unique: they no longer share their base and layers.";
        if (skipped) said += " " + std::to_string(skipped) + (skipped == 1 ? " selected object was" : " selected objects were") + " no reference copy.";
        return {Step::State::Done, {}, said};
    }
};

class SelReferencesCommand : public Command {
public:
    const char* name() const override { return "SelReferences"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) return apply(ctx);
        Prompt p;
        p.text = "Select a reference copy. Press Enter when done";
        p.selectObjects = true;
        return {Step::State::Continue, p, {}};
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        return apply(ctx);
    }

private:
    Step apply(CommandContext& ctx)
    {
        std::vector<ObjectId> all;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (!o || !o->modifiers || o->modifiers->shareKey.empty()) continue;
            if (std::find(all.begin(), all.end(), id) == all.end()) all.push_back(id);
            for (ObjectId x : sharersOf(ctx.doc, id))
                if (std::find(all.begin(), all.end(), x) == all.end()) all.push_back(x);
        }
        if (all.empty()) return {Step::State::Cancelled, {}, "No reference copy selected (Copy Reference=Yes makes them)."};
        std::sort(all.begin(), all.end());
        ctx.doc.setSelection(all);
        return {Step::State::Done, {}, std::to_string(all.size()) + " objects share a base: selected."};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("MakeUnique", dn::MakeUniqueCommand())
DN_COMMAND("SelReferences", dn::SelReferencesCommand())
DN_COMMAND("AddModifier", dn::AddModifierCommand())
DN_COMMAND("EditModifiers", dn::EditModifiersCommand())
DN_COMMAND("CollapseModifiers", dn::CollapseModifiersCommand())
