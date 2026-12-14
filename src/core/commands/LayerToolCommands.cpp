// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Layer, DupLayer, OneLayerOn, OneLayerOff, IsolateLock, UnisolateLock, LockSwap, HighlightObjectLayers,
// LayerStateManager (docs/commands/layer_tools.md). The work is in core/LayerTools; these ask for the layer, the objects
// or the state name and say what was done.
#include <algorithm>
#include <cctype>

#include "core/Command.h"
#include "core/LayerNames.h"
#include "core/LayerTools.h"
#include "core/nodes/NodeValue.h"

#include <optional>
#include <sstream>

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
std::string trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t") - a + 1);
}
std::string objectsWord(int n) { return std::to_string(n) + (n == 1 ? " object" : " objects"); }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled() { return {Step::State::Cancelled, {}, {}}; }

// DupLayer copies the objects too unless told not to; the last choice is kept (docs/commands/layer_tools.md, item 1).
bool g_dupObjects = true;

// Layer: the Layers panel (the window shows it before any command runs); without a window, the layers listed.
// Card B-A (docs/commands/buttons_finish.md), the Layer toolbar: "Layer Current" asks for the layer to make current (by
// name or number, Enter for the one picked in the panel); "Layer On, All" turns every layer on (one undo step).
class LayerCommand : public Command {
public:
    const char* name() const override { return "Layer"; }
    bool recordsUndo() const override { return true; }  // only On All changes anything (an empty step is dropped)
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::string key;
        for (char ch : lower(args))
            if (std::isalpha(static_cast<unsigned char>(ch))) key += ch;
        if (key == "current") {
            m_current = true;
            return {Step::State::Continue, prompt(ctx), layerListing(ctx.doc)};
        }
        if (key == "onall" || key == "allon") return allOn(ctx);
        return done(layerListing(ctx.doc));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (!m_current || in.kind == Input::Kind::Escape) return cancelled();
        int layer = -1;
        std::string why;
        if (in.kind == Input::Kind::Enter) layer = picked(ctx);
        else if (in.kind == Input::Kind::Text) layer = findLayer(ctx.doc, in.text, &why);
        if (layer < 0 || layer >= int(ctx.doc.layers().size()))
            return {Step::State::Continue, prompt(ctx), why.empty() ? "Type a layer name or number, or press Enter." : why};
        ctx.doc.setCurrentLayer(layer);
        return done("Layer " + layerFullName(ctx.doc, layer) + " is the current layer.");
    }
    std::string wordsAfterEnd() const override  // batch 29A
    {
        return "Layer only lists the layers. To make a layer, use -Layer New <name> (Enter ends), or ChangeLayer New "
               "<name> to make it and move the selected objects onto it";
    }

private:
    static int picked(const CommandContext& ctx)
    {
        const int p = ctx.panelLayer ? ctx.panelLayer() : -1;
        return p >= 0 && p < int(ctx.doc.layers().size()) ? p : ctx.doc.currentLayer();
    }
    static Prompt prompt(const CommandContext& ctx)
    {
        Prompt p;
        p.text = "Layer to make current (Enter: " + layerFullName(ctx.doc, picked(ctx)) + ")";
        return p;
    }
    static Step allOn(CommandContext& ctx)
    {
        Document& d = ctx.doc;
        int n = 0;
        d.holdNotify(true);  // card PERF-DWG: told once
        for (int i = 0; i < int(d.layers().size()); ++i) {
            Layer l = d.layers()[size_t(i)];
            if (l.visible) continue;
            l.visible = true;
            if (d.setLayer(i, l)) ++n;
        }
        d.holdNotify(false);
        if (!n) return done("Every layer is on already.");
        return done(std::to_string(n) + (n == 1 ? " layer turned on; every layer is on." : " layers turned on; every layer is on."));
    }
    bool m_current = false;
};

// DupLayer, OneLayerOn, OneLayerOff: a layer, by name or number, or Enter for the one picked in the Layers panel (else
// the current one); or the layer given with the command (the panel's menu passes it).
class LayerPickCommand : public Command {
public:
    // Sublayer, Up, Down, ToParent: card B-B (docs/commands/buttons_finish.md), the Layers panel's buttons as commands.
    enum class Kind { Dup, On, Off, Sublayer, Up, Down, ToParent };
    explicit LayerPickCommand(Kind k) : m_kind(k) {}
    const char* name() const override
    {
        switch (m_kind) {
        case Kind::Dup: return "DupLayer";
        case Kind::On: return "OneLayerOn";
        case Kind::Off: return "OneLayerOff";
        case Kind::Sublayer: return "NewSublayer";
        case Kind::Up: return "MoveLayerUp";
        case Kind::Down: return "MoveLayerDown";
        case Kind::ToParent: return "MoveLayerToParent";
        }
        return "";
    }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::string rest = trim(args);
        // "Objects=No" before the layer's name, from a macro (a layer may be named "Objects": only the "=" form counts).
        for (;;) {
            const std::string l = lower(rest);
            if (m_kind != Kind::Dup || l.rfind("objects=", 0) != 0) break;
            const size_t space = rest.find(' ');
            option(rest.substr(0, space));
            rest = space == std::string::npos ? std::string() : trim(rest.substr(space + 1));
        }
        if (!rest.empty()) return layerTyped(ctx, rest);
        return cont(ctx, layerListing(ctx.doc));
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return apply(ctx, defaultLayer(ctx));
        if (in.kind != Input::Kind::Text) return cont(ctx, "Type a layer name or number, or press Enter.");
        if (m_kind == Kind::Dup && lower(in.text).rfind("objects", 0) == 0) {
            option(in.text);
            return cont(ctx);
        }
        return layerTyped(ctx, in.text);
    }

private:
    void option(const std::string& text)
    {
        const std::string l = lower(text);
        const size_t eq = l.find('=');
        if (eq == std::string::npos) m_objects = !m_objects;
        else m_objects = trim(l.substr(eq + 1)).rfind("y", 0) == 0;
    }
    int defaultLayer(const CommandContext& ctx) const
    {
        const int picked = ctx.panelLayer ? ctx.panelLayer() : -1;
        return picked >= 0 && picked < int(ctx.doc.layers().size()) ? picked : ctx.doc.currentLayer();
    }
    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        const char* what = "Layer to turn off";
        switch (m_kind) {
        case Kind::Dup: what = "Layer to copy"; break;
        case Kind::On: what = "Layer to keep on"; break;
        case Kind::Off: break;
        case Kind::Sublayer: what = "Layer to make a sublayer in"; break;
        case Kind::Up: what = "Layer to move up"; break;
        case Kind::Down: what = "Layer to move down"; break;
        case Kind::ToParent: what = "Layer to move out of its parent"; break;
        }
        p.text = std::string(what) + " (Enter: " + layerFullName(ctx.doc, defaultLayer(ctx)) + ")";
        if (m_kind == Kind::Dup) p.options.push_back({"Objects", m_objects ? "Yes" : "No"});
        return p;
    }
    Step cont(const CommandContext& ctx, std::string message = {}) const { return {Step::State::Continue, prompt(ctx), std::move(message)}; }
    Step layerTyped(CommandContext& ctx, const std::string& text)
    {
        std::string why;
        const int layer = findLayer(ctx.doc, text, &why);
        if (layer < 0) return cont(ctx, why + " " + layerListing(ctx.doc));
        return apply(ctx, layer);
    }
    Step apply(CommandContext& ctx, int layer)
    {
        // Card PERF-DWG: the window told once, not once per layer (OneLayerOn turns off every other layer).
        ctx.doc.holdNotify(true);
        Step step = applyNow(ctx, layer);
        ctx.doc.holdNotify(false);
        return step;
    }
    Step applyNow(CommandContext& ctx, int layer)
    {
        Document& d = ctx.doc;
        const std::string name = layerFullName(d, layer);
        std::string why;
        switch (m_kind) {
        case Kind::Dup: {
            int copied = 0;
            g_dupObjects = m_objects;  // kept for next time once a copy is made
            const int made = duplicateLayer(d, layer, m_objects, &copied);
            if (made < 0) return cont(ctx, "No such layer.");
            const int sub = int(layerAndSublayers(d, made).size()) - 1;
            std::string msg = "Layer " + name + " copied to " + layerFullName(d, made);
            if (sub > 0) msg += " with " + std::to_string(sub) + (sub == 1 ? " sublayer" : " sublayers");
            msg += m_objects ? "; " + objectsWord(copied) + " copied." : " (objects not copied).";
            return done(msg);
        }
        case Kind::On:
            if (!oneLayerOn(d, layer, &why)) return cont(ctx, why);
            return done("Only layer " + name + " is on; it is the current layer.");
        case Kind::Off:
            if (!oneLayerOff(d, layer, &why)) return cont(ctx, why);
            return done("Layer " + name + " is off.");
        case Kind::Sublayer: {
            const int made = newSublayer(d, layer);
            if (made < 0) return cont(ctx, "No such layer.");
            return done("New layer " + layerFullName(d, made) + "; it is the current layer.");
        }
        case Kind::Up:
        case Kind::Down:
        case Kind::ToParent: {
            // Layer names are unique, so the layer is found again by its own name after the table changed.
            const std::string own = d.layers()[size_t(layer)].name;
            const bool ok = m_kind == Kind::ToParent ? moveLayerToParent(d, layer, &why)
                                                     : moveLayerAmongSiblings(d, layer, m_kind == Kind::Up ? -1 : 1, &why);
            if (!ok) return done(why);
            int at = -1;
            for (int i = 0; i < int(d.layers().size()); ++i)
                if (d.layers()[size_t(i)].name == own) at = i;
            if (m_kind == Kind::ToParent) return done("Layer " + name + " moved up a level: " + layerFullName(d, at) + ".");
            const auto [place, of] = layerPlaceAmongSiblings(d, at);
            return done("Layer " + name + " moved " + (m_kind == Kind::Up ? "up" : "down") + " (" + std::to_string(place + 1) +
                        " of " + std::to_string(of) + ").");
        }
        }
        return done({});
    }
    Kind m_kind;
    bool m_objects = g_dupObjects;
};

// IsolateLock: select the objects to keep unlocked (or take the selection), Enter; the rest are locked.
class IsolateLockCommand : public Command {
public:
    const char* name() const override { return "IsolateLock"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) return apply(ctx);
        return {Step::State::Continue, prompt(), {}};
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? cancelled() : apply(ctx);
        return {Step::State::Continue, prompt(), "Select objects in a viewport, then press Enter."};
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Select objects to keep unlocked (the rest are locked). Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    static Step apply(CommandContext& ctx)
    {
        const size_t kept = ctx.doc.selected().size();
        const int n = isolateLock(ctx.doc);
        return done(objectsWord(n) + " locked; " + objectsWord(int(kept)) + " left unlocked. UnisolateLock unlocks them again.");
    }
};

class UnisolateLockCommand : public Command {
public:
    const char* name() const override { return "UnisolateLock"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const int n = unisolateLock(ctx.doc);
        if (n == 0) return done("Nothing to unlock: no objects are locked by IsolateLock.");
        return done(objectsWord(n) + " unlocked.");
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }
};

class LockSwapCommand : public Command {
public:
    const char* name() const override { return "LockSwap"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const auto [unlocked, locked] = lockSwap(ctx.doc);
        return done(objectsWord(unlocked) + " unlocked, " + objectsWord(locked) + " locked.");
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }
};

// HighlightObjectLayers: the selected objects' layers picked in the Layers panel, opened and scrolled to. Changes nothing
// in the model, so it is no undo step.
class HighlightObjectLayersCommand : public Command {
public:
    const char* name() const override { return "HighlightObjectLayers"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) return apply(ctx);
        return {Step::State::Continue, prompt(), {}};
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? cancelled() : apply(ctx);
        return {Step::State::Continue, prompt(), "Select objects in a viewport, then press Enter."};
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Select objects to show their layers. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    static Step apply(CommandContext& ctx)
    {
        const std::vector<int> layers = layersOf(ctx.doc, ctx.doc.selected());
        if (ctx.highlightLayers) ctx.highlightLayers(layers);
        std::string names;
        for (int l : layers) names += (names.empty() ? "" : ", ") + layerFullName(ctx.doc, l);
        return done((layers.size() == 1 ? "Layer: " : "Layers: ") + names + ".");
    }
};

// LayerStateManager: its window when there is one; otherwise on the command line, Save, Restore, Delete and Rename, each
// asking for a name, until Enter. One undo step (restoring changes the layers; the states themselves are not undone).
class LayerStateManagerCommand : public Command {
public:
    const char* name() const override { return "LayerStateManager"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        const std::string a = trim(args);
        // Card 39M2b: driven by an AI client or a macro (ctx.windows() false) it works on the command line, as its
        // description says, instead of opening the window and leaving the typed words unused.
        if (a.empty() && ctx.showLayerStates && ctx.windows()) {
            ctx.showLayerStates();
            return done({});
        }
        if (!a.empty()) {  // "Save Plan A", from a macro
            const size_t space = a.find(' ');
            Step s = input(ctx, Input::typed(a.substr(0, space)));
            if (space != std::string::npos && m_action != Action::None) return input(ctx, Input::typed(trim(a.substr(space + 1))));
            return s;
        }
        return cont(ctx, listing(ctx.doc));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        Document& d = ctx.doc;
        if (m_action == Action::None) {
            if (in.kind == Input::Kind::Enter) return done({});
            if (in.kind != Input::Kind::Text) return cont(ctx, "Choose Save, Restore, Delete or Rename.");
            const std::string t = lower(in.text);
            if (t == "save") m_action = Action::Save;
            else if (t == "restore") m_action = Action::Restore;
            else if (t == "delete") m_action = Action::Delete;
            else if (t == "rename") m_action = Action::Rename;
            else if (findLayerState(d, in.text) >= 0) return restore(ctx, in.text);  // a state's name restores it
            else return cont(ctx, "Choose Save, Restore, Delete or Rename. " + listing(d));
            return cont(ctx);
        }
        if (in.kind == Input::Kind::Enter) {
            m_action = Action::None;
            m_renaming.clear();
            return cont(ctx);
        }
        if (in.kind != Input::Kind::Text) return cont(ctx, "Type the layer state's name.");
        std::string why;
        const std::string name = in.text;
        switch (m_action) {
        case Action::Save:
            m_action = Action::None;
            if (!saveLayerState(d, name, &why)) return cont(ctx, why);
            return cont(ctx, "Layer state \"" + name + "\" saved.");
        case Action::Restore: m_action = Action::None; return restore(ctx, name);
        case Action::Delete:
            m_action = Action::None;
            if (!deleteLayerState(d, name, &why)) return cont(ctx, why);
            return cont(ctx, "Layer state \"" + name + "\" deleted.");
        case Action::Rename:
            if (m_renaming.empty()) {
                if (findLayerState(d, name) < 0) return cont(ctx, "No layer state \"" + name + "\". " + listing(d));
                m_renaming = name;
                return cont(ctx);
            }
            m_action = Action::None;
            {
                const std::string from = m_renaming;
                m_renaming.clear();
                if (!renameLayerState(d, from, name, &why)) return cont(ctx, why);
                return cont(ctx, "Layer state \"" + from + "\" renamed \"" + name + "\".");
            }
        case Action::None: break;
        }
        return cont(ctx);
    }

private:
    enum class Action { None, Save, Restore, Delete, Rename };
    Step restore(CommandContext& ctx, const std::string& name)
    {
        std::string why;
        if (!restoreLayerState(ctx.doc, name, &why)) return cont(ctx, why);
        return cont(ctx, "Layer state \"" + name + "\" restored.");
    }
    static std::string listing(const Document& d)
    {
        if (d.layerStates().empty()) return "No layer states saved yet.";
        std::string s = "Layer states:";
        for (const LayerState& st : d.layerStates()) s += " \"" + st.name + "\"";
        return s + ".";
    }
    Prompt prompt() const
    {
        Prompt p;
        switch (m_action) {
        case Action::None:
            p.text = "Layer states (Enter when done)";
            p.options = {{"Save", {}}, {"Restore", {}}, {"Delete", {}}, {"Rename", {}}};
            break;
        case Action::Save: p.text = "Name to save the layer state as"; break;
        case Action::Restore: p.text = "Layer state to restore"; break;
        case Action::Delete: p.text = "Layer state to delete"; break;
        case Action::Rename: p.text = m_renaming.empty() ? "Layer state to rename" : "New name for \"" + m_renaming + "\""; break;
        }
        return p;
    }
    Step cont(const CommandContext&, std::string message = {}) const { return {Step::State::Continue, prompt(), std::move(message)}; }
    Action m_action = Action::None;
    std::string m_renaming;
};

// -Layer (修正 2026-11-19: an AI working through MCP could not set a layer's colour from the command line): the layers
// worked one word at a time, as in a macro. New <name> [colour], Color <layer> <colour>, Current <layer>, On <layer>,
// Off <layer>, Lock <layer>, Unlock <layer>; Enter ends. A colour: #rrggbb, r,g,b, or a name (red, 灰 ...).
// Card 71D (docs/commands/batch71_blender_unreal.md): also Rename <layer> <new name> and Delete <layer>, so the Layers
// panel's edits are recorded as lines that run again.
class LayerScriptCommand : public Command {
public:
    const char* name() const override { return "-Layer"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::string msg;
        std::istringstream words(args);
        // The window's command line gives the words after the name here: "Enter" among them is Enter (batch 29A).
        for (std::string w; words >> w;) {
            if (lower(w) != "enter") {
                msg = word(ctx, w);
                continue;
            }
            const Step s = enter();
            if (s.state != Step::State::Continue) return s;
            msg = s.message;
        }
        return cont(msg.empty() ? layerListing(ctx.doc) : msg);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return done(m_changed ? summary() : std::string());
        if (in.kind == Input::Kind::Enter) return enter();
        if (in.kind != Input::Kind::Text) return cont();
        return cont(word(ctx, in.text));
    }

private:
    enum class Step_ { Choose, NewName, NewColour, ColourLayer, ColourValue, Current, On, Off, Lock, Unlock, RenameLayer, RenameTo, Delete };
    Step_ m_step = Step_::Choose;
    int m_layer = -1;
    int m_changed = 0;
    Step enter()
    {
        // After New <name> the colour may be left out: Enter ends (修正 2026-11-19, batch 29A; it took two).
        if (m_step != Step_::Choose && m_step != Step_::NewColour) {
            m_step = Step_::Choose;
            return cont("Not finished; choose again.");
        }
        return done(m_changed ? summary() : std::string());
    }
    std::string summary() const { return std::to_string(m_changed) + (m_changed == 1 ? " layer change." : " layer changes."); }

    static std::optional<ON_Color> colourOf(const std::string& text)
    {
        if (auto c = nodes::readColour(text)) {
            ON_Color o = *c;
            o.SetAlpha(0);
            return o;
        }
        static const std::vector<std::pair<std::string, unsigned>> zh = {
            {"红", 0xd62828}, {"绿", 0x2a9d4b}, {"蓝", 0x1f6feb}, {"黑", 0x000000}, {"白", 0xffffff}, {"灰", 0x808080},
            {"黄", 0xe9c46a}, {"青", 0x00a6a6}, {"紫", 0x7b4fbf}, {"橙", 0xf08c00}, {"粉", 0xf4a6c0}, {"棕", 0x8b5a2b}};
        for (const auto& [n, v] : zh)
            if (text == n || text == n + "色") return ON_Color(int(v >> 16), int((v >> 8) & 255), int(v & 255));
        return std::nullopt;
    }

    std::string word(CommandContext& ctx, const std::string& w)
    {
        Document& d = ctx.doc;
        auto layerOf = [&](std::string* why) { return findLayer(d, w, why); };
        auto change = [&](int index, auto edit) -> std::string {
            Layer l = d.layers()[size_t(index)];
            edit(l);
            std::string why;
            if (!d.setLayer(index, l, &why)) return why;
            ++m_changed;
            return {};
        };
        switch (m_step) {
        case Step_::Choose: {
            const std::string l = lower(w);
            auto is = [&](const char* opt, size_t least) { return l.size() >= least && std::string(opt).rfind(l, 0) == 0; };
            if (is("new", 1)) m_step = Step_::NewName;
            else if (is("color", 2) || is("colour", 2)) m_step = Step_::ColourLayer;
            else if (is("current", 2)) m_step = Step_::Current;
            else if (l == "on") m_step = Step_::On;
            else if (is("off", 2)) m_step = Step_::Off;
            else if (is("lock", 1)) m_step = Step_::Lock;
            else if (is("unlock", 1)) m_step = Step_::Unlock;
            else if (is("rename", 1)) m_step = Step_::RenameLayer;  // card 71D
            else if (is("delete", 1)) m_step = Step_::Delete;       // card 71D
            else return "Choose New, Color, Current, On, Off, Lock, Unlock, Rename or Delete (Enter ends).";
            return {};
        }
        case Step_::NewName: {
            Layer l = d.newLayer();
            l.name = w;
            for (const Layer& other : d.layers())
                if (other.name == w && other.parent < 0) {
                    m_step = Step_::Choose;
                    return "There is a layer " + w + " already.";
                }
            m_layer = d.addLayer(l);
            ++m_changed;
            m_step = Step_::NewColour;  // a colour may follow
            return "New layer " + w + ".";
        }
        case Step_::NewColour:
            m_step = Step_::Choose;
            if (const auto c = colourOf(w)) {
                const std::string why = change(m_layer, [&](Layer& l) { l.color = *c; });
                return why.empty() ? "Its colour set." : why;
            }
            return word(ctx, w);  // not a colour: the next option
        case Step_::ColourLayer: {
            std::string why;
            m_layer = layerOf(&why);
            if (m_layer < 0) {
                m_step = Step_::Choose;
                return why;
            }
            m_step = Step_::ColourValue;
            return {};
        }
        case Step_::ColourValue: {
            m_step = Step_::Choose;
            const auto c = colourOf(w);
            if (!c) return "Not a colour: " + w + " (#rrggbb, r,g,b, or a name such as red or 灰).";
            const std::string why = change(m_layer, [&](Layer& l) { l.color = *c; });
            return why.empty() ? "Layer " + layerFullName(d, m_layer) + "'s colour set." : why;
        }
        case Step_::RenameLayer: {  // card 71D
            std::string why;
            m_layer = layerOf(&why);
            m_step = m_layer < 0 ? Step_::Choose : Step_::RenameTo;
            return why;
        }
        case Step_::RenameTo: {
            m_step = Step_::Choose;
            for (size_t i = 0; i < d.layers().size(); ++i)
                if (int(i) != m_layer && d.layers()[i].name == w && d.layers()[i].parent == d.layers()[size_t(m_layer)].parent)
                    return "There is a layer " + w + " there already.";
            const std::string old = layerFullName(d, m_layer);
            const std::string why = change(m_layer, [&](Layer& l) { l.name = w; });
            return why.empty() ? "Layer " + old + " is now " + layerFullName(d, m_layer) + "." : why;
        }
        case Step_::Delete: {
            m_step = Step_::Choose;
            std::string why;
            const int layer = layerOf(&why);
            if (layer < 0) return why;
            const std::string old = layerFullName(d, layer);
            if (!d.deleteLayer(layer, &why)) return why;
            ++m_changed;
            return "Layer " + old + " deleted.";
        }
        default: {
            const Step_ was = m_step;
            m_step = Step_::Choose;
            std::string why;
            const int layer = layerOf(&why);
            if (layer < 0) return why;
            if (was == Step_::Current) {
                d.setCurrentLayer(layer);
                ++m_changed;
                return "Current layer: " + layerFullName(d, layer) + ".";
            }
            const std::string why2 = change(layer, [&](Layer& l) {
                if (was == Step_::On) l.visible = true;
                if (was == Step_::Off) l.visible = false;
                if (was == Step_::Lock) l.locked = true;
                if (was == Step_::Unlock) l.locked = false;
            });
            return why2.empty() ? "Layer " + layerFullName(d, layer) + " changed." : why2;
        }
        }
    }
    Prompt prompt() const
    {
        Prompt p;
        switch (m_step) {
        case Step_::NewName: p.text = "Name of the new layer"; break;
        case Step_::NewColour: p.text = "Its colour (#rrggbb, r,g,b or a name), or the next option"; break;
        case Step_::ColourLayer: p.text = "Layer whose colour to set"; break;
        case Step_::ColourValue: p.text = "Colour (#rrggbb, r,g,b or a name)"; break;
        case Step_::Current: p.text = "Layer to make current"; break;
        case Step_::On: p.text = "Layer to turn on"; break;
        case Step_::Off: p.text = "Layer to turn off"; break;
        case Step_::Lock: p.text = "Layer to lock"; break;
        case Step_::Unlock: p.text = "Layer to unlock"; break;
        case Step_::RenameLayer: p.text = "Layer to rename"; break;
        case Step_::RenameTo: p.text = "Its new name"; break;
        case Step_::Delete: p.text = "Layer to delete"; break;
        default:
            p.text = "Layer option. Press Enter when done";
            p.options = {{"New", ""}, {"Color", ""}, {"Current", ""}, {"On", ""}, {"Off", ""}, {"Lock", ""}, {"Unlock", ""}, {"Rename", ""}, {"Delete", ""}};
        }
        return p;
    }
    Step cont(std::string message = {}) const { return {Step::State::Continue, prompt(), std::move(message)}; }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Layer", dn::LayerCommand())
DN_COMMAND("-Layer", dn::LayerScriptCommand())
DN_COMMAND("DupLayer", dn::LayerPickCommand(dn::LayerPickCommand::Kind::Dup))
DN_COMMAND("OneLayerOn", dn::LayerPickCommand(dn::LayerPickCommand::Kind::On))
DN_COMMAND("OneLayerOff", dn::LayerPickCommand(dn::LayerPickCommand::Kind::Off))
DN_COMMAND("NewSublayer", dn::LayerPickCommand(dn::LayerPickCommand::Kind::Sublayer))
DN_COMMAND("MoveLayerUp", dn::LayerPickCommand(dn::LayerPickCommand::Kind::Up))
DN_COMMAND("MoveLayerDown", dn::LayerPickCommand(dn::LayerPickCommand::Kind::Down))
DN_COMMAND("MoveLayerToParent", dn::LayerPickCommand(dn::LayerPickCommand::Kind::ToParent))
DN_COMMAND("IsolateLock", dn::IsolateLockCommand())
DN_COMMAND("UnisolateLock", dn::UnisolateLockCommand())
DN_COMMAND("LockSwap", dn::LockSwapCommand())
DN_COMMAND("HighlightObjectLayers", dn::HighlightObjectLayersCommand())
DN_COMMAND("LayerStateManager", dn::LayerStateManagerCommand())
