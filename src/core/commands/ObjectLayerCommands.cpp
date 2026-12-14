// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ChangeLayer, ChangeToCurrentLayer, CopyToLayer, MatchLayer, SetLayerToObject (docs/commands/object_layers.md).
#include <algorithm>
#include <cctype>

#include "core/Command.h"
#include "core/LayerNames.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string objectsWord(int n) { return std::to_string(n) + (n == 1 ? " object" : " objects"); }

// What moving onto a layer that is off or locked means for the objects, said after the result.
std::string layerStateNote(const Document& doc, int layer)
{
    const std::string name = layerFullName(doc, layer);
    if (!doc.layerShown(layer)) return " Layer " + name + " is off: they are not shown.";
    if (doc.layerLocked(layer)) return " Layer " + name + " is locked: they are shown greyed and cannot be selected.";
    return {};
}

// The four commands that work on selected objects: select (or take the selection), Enter, then
// ChangeLayer / CopyToLayer: a layer name or number; ChangeToCurrentLayer: nothing more; MatchLayer: a reference object.
class ObjectLayerCommand : public Command {
public:
    enum class Kind { Change, Current, Copy, Match };
    explicit ObjectLayerCommand(Kind kind) : m_kind(kind) {}
    const char* name() const override
    {
        switch (m_kind) {
        case Kind::Change: return "ChangeLayer";
        case Kind::Current: return "ChangeToCurrentLayer";
        case Kind::Copy: return "CopyToLayer";
        case Kind::Match: return "MatchLayer";
        }
        return "";
    }

    // Card 76L-1: the layer typed after the name is taken whole, spaces and all ("ChangeLayer Vehicle base::Body",
    // "ChangeLayer New Vehicle base::Body"); before, each word went to the prompt on its own.
    bool takesArguments() const override { return m_kind == Kind::Change || m_kind == Kind::Copy; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (ctx.doc.selected().empty()) return cont(ctx);
        return selected(ctx, args);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        switch (m_stage) {
        case Stage::Select:
            if (in.kind == Input::Kind::Enter) {
                if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, "Nothing selected."};
                return selected(ctx, {});
            }
            return cont(ctx, "Select objects in a viewport, then press Enter.");
        case Stage::Layer:
            if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
            if (in.kind != Input::Kind::Text) return cont(ctx, "Type a layer name or number.");
            return layerTyped(ctx, in.text);
        case Stage::NewName:
            if (in.kind == Input::Kind::Enter) return makeLayer(ctx, ctx.doc.newLayer().name);
            if (in.kind != Input::Kind::Text) return cont(ctx, "Type the new layer's name.");
            return makeLayer(ctx, in.text);
        case Stage::Reference: {
            const Object* o = in.kind == Input::Kind::Curve && in.object ? ctx.doc.find(in.object) : nullptr;
            if (!o) return cont(ctx, "Pick the object whose layer to take.");
            return apply(ctx, o->layer);
        }
        }
        return cont(ctx);
    }

private:
    enum class Stage { Select, Layer, NewName, Reference };

    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Select:
            p.text = m_kind == Kind::Copy ? "Select objects to copy to a layer. Press Enter when done"
                     : m_kind == Kind::Match ? "Select objects to change layer. Press Enter when done"
                                             : "Select objects to move to a layer. Press Enter when done";
            p.selectObjects = true;
            break;
        case Stage::Layer:
            p.text = "Layer name or number";
            if (m_kind == Kind::Change) p.options.push_back({"New", {}});
            break;
        case Stage::NewName: p.text = "Name of the new layer (Enter: the next free name)"; break;
        case Stage::Reference:
            p.text = "Select the object to match its layer";
            p.pickCurve = true;  // a click picks the object under it, whatever its kind
            break;
        }
        return p;
    }
    Step cont(const CommandContext&, std::string message = {}) const { return {Step::State::Continue, prompt(), std::move(message)}; }

    // The objects are chosen: go on to the layer, the reference, or (ChangeToCurrentLayer) finish.
    Step selected(CommandContext& ctx, const std::string& args)
    {
        m_objects = ctx.doc.selected();
        switch (m_kind) {
        case Kind::Current: return apply(ctx, ctx.doc.currentLayer());
        case Kind::Match: m_stage = Stage::Reference; return cont(ctx);
        default: break;
        }
        m_stage = Stage::Layer;
        if (!args.empty()) return layerTyped(ctx, args);
        return cont(ctx, layerListing(ctx.doc));
    }

    // Card 76L-1: a name in double quotes (a name with spaces, "Vehicle base::Body") is taken without them.
    static std::string unquoted(const std::string& t)
    {
        const size_t a = t.find_first_not_of(" \t"), b = t.find_last_not_of(" \t");
        if (a == std::string::npos) return {};
        std::string s = t.substr(a, b - a + 1);
        if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
        return s;
    }

    Step layerTyped(CommandContext& ctx, const std::string& typed)
    {
        const std::string text = unquoted(typed);
        if (m_kind == Kind::Change && lower(text) == "new") {
            m_stage = Stage::NewName;
            return cont(ctx);
        }
        if (m_kind == Kind::Change && lower(text).rfind("new ", 0) == 0) return makeLayer(ctx, text.substr(4));
        std::string why;
        const int layer = findLayer(ctx.doc, text, &why);
        if (layer < 0) return cont(ctx, why + " " + layerListing(ctx.doc));
        return apply(ctx, layer);
    }

    // ChangeLayer New: a layer named so ("Parent::Child" makes it a sublayer of Parent), then the move. Batch 31C
    // (docs/commands/ai_native_plan_check.md): parents that do not exist yet are made too ("Building::Floor1" with no
    // Building makes both).
    Step makeLayer(CommandContext& ctx, const std::string& quoted)
    {
        const std::string typed = unquoted(quoted);
        std::string name = typed;
        int parent = -1;
        std::string madeParents;
        if (const auto cut = typed.rfind("::"); cut != std::string::npos) {
            const std::string parentPath = typed.substr(0, cut);
            name = typed.substr(cut + 2);
            if (name.empty()) return cont(ctx, "Type the new layer's name.");
            parent = findLayer(ctx.doc, parentPath, nullptr);
            if (parent < 0) {
                // Walk the path from the top, making each missing layer under the one before.
                std::vector<std::string> parts;
                for (std::size_t at = 0;;) {
                    const auto next = parentPath.find("::", at);
                    parts.push_back(parentPath.substr(at, next == std::string::npos ? std::string::npos : next - at));
                    if (next == std::string::npos) break;
                    at = next + 2;
                }
                for (const std::string& part : parts) {
                    if (part.empty()) return cont(ctx, "A layer name between \"::\" is empty.");
                    int found = -1;
                    for (int i = 0; i < int(ctx.doc.layers().size()); ++i)
                        if (ctx.doc.layers()[size_t(i)].parent == parent && lower(ctx.doc.layers()[size_t(i)].name) == lower(part)) found = i;
                    if (found < 0) {
                        Layer l = ctx.doc.newLayer();
                        l.name = part;
                        l.parent = parent;
                        found = ctx.doc.addLayer(l);
                        madeParents += (madeParents.empty() ? "" : ", ") + layerFullName(ctx.doc, found);
                    }
                    parent = found;
                }
            }
        }
        if (name.empty()) return cont(ctx, "Type the new layer's name.");
        for (int i = 0; i < int(ctx.doc.layers().size()); ++i)
            if (ctx.doc.layers()[size_t(i)].parent == parent && lower(ctx.doc.layers()[size_t(i)].name) == lower(name))
                // Card 76L-1: the layer there already is used (a command file that makes its layers runs again).
                return apply(ctx, i, "Layer " + layerFullName(ctx.doc, i) + " is there already. ");
        Layer l = ctx.doc.newLayer();
        l.name = name;
        l.parent = parent;
        const int index = ctx.doc.addLayer(l);
        return apply(ctx, index, (madeParents.empty() ? std::string() : "New parent layer " + madeParents + ". ") + "New layer " +
                                     layerFullName(ctx.doc, index) + ". ");
    }

    Step apply(CommandContext& ctx, int layer, const std::string& before = {})
    {
        const std::string name = layerFullName(ctx.doc, layer);
        if (m_kind == Kind::Copy) {
            std::vector<std::pair<ObjectId, ObjectId>> made;
            std::vector<ObjectId> copies;
            for (ObjectId id : m_objects) {
                const Object* o = ctx.doc.find(id);
                if (!o) continue;
                const Object original = *o;  // add() may move the vector
                if (const ObjectId c = ctx.doc.add(*original.geometry, layer, &original.frame, original.broken)) {
                    ctx.doc.copyAttributes(c, original.linetype, original.name, original.color);
                    made.push_back({id, c});
                    copies.push_back(c);
                }
            }
            ctx.doc.copyGroups(made);
            ctx.doc.setSelection(copies);  // only the copies that can be selected stay so
            return {Step::State::Done, {},
                    before + objectsWord(int(copies.size())) + " copied to layer " + name + "." + layerStateNote(ctx.doc, layer)};
        }
        int moved = 0;
        for (ObjectId id : m_objects) moved += ctx.doc.setObjectLayer(id, layer) ? 1 : 0;
        const int already = int(m_objects.size()) - moved;
        std::string msg = before + objectsWord(moved) + " moved to layer " + name + ".";
        if (already > 0 && moved == 0) msg = before + "Already on layer " + name + ".";
        else if (already > 0) msg += " " + std::to_string(already) + " already there.";
        if (moved > 0) msg += layerStateNote(ctx.doc, layer);
        return {Step::State::Done, {}, msg};
    }

public:
    // Card 42D (42C's C1): words after the layer's name on one line ("ChangeLayer New Option A" made layer "Option"): a
    // name with spaces goes in quotes.
    std::string wordsAfterEnd() const override
    {
        if (m_kind != Kind::Change && m_kind != Kind::Copy) return {};
        return std::string("A layer name with spaces goes in quotes: ") + (m_kind == Kind::Change ? "ChangeLayer" : "CopyToLayer") +
               (m_stage == Stage::NewName ? " New" : "") + " \"Option A\". The words after the first one were not used.";
    }

private:
    Kind m_kind;
    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_objects;
};

// SetLayerToObject: the current layer becomes the picked object's. Not an undo step, as setting the current layer in the
// layers panel is not.
class SetLayerToObjectCommand : public Command {
public:
    const char* name() const override { return "SetLayerToObject"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext&, const std::string&) override { return {Step::State::Continue, prompt(), {}}; }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        const Object* o = in.kind == Input::Kind::Curve && in.object ? ctx.doc.find(in.object) : nullptr;
        if (!o) return {Step::State::Continue, prompt(), "Pick an object."};
        ctx.doc.setCurrentLayer(o->layer);
        return {Step::State::Done, {}, "Current layer: " + layerFullName(ctx.doc, ctx.doc.currentLayer()) + "."};
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Select the object whose layer becomes current";
        p.pickCurve = true;
        return p;
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ChangeLayer", dn::ObjectLayerCommand(dn::ObjectLayerCommand::Kind::Change))
DN_COMMAND("ChangeToCurrentLayer", dn::ObjectLayerCommand(dn::ObjectLayerCommand::Kind::Current))
DN_COMMAND("CopyToLayer", dn::ObjectLayerCommand(dn::ObjectLayerCommand::Kind::Copy))
DN_COMMAND("MatchLayer", dn::ObjectLayerCommand(dn::ObjectLayerCommand::Kind::Match))
DN_COMMAND("SetLayerToObject", dn::SetLayerToObjectCommand())
