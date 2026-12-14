// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62D (docs/commands/batch62_live_modeling.md, "62D 场"): the field commands (core/Fields.h).
//   AddField Type=Sphere Center=0,0,5 Radius=4      a new field object with one layer; values not given suit the selected
//                                                   objects' box (a sphere round their middle, a ramp along their longest
//                                                   side ...), or a 10-unit cube at the origin. Typed word by word:
//                                                   AddField, Sphere, Radius=4, Enter.
//   EditField Layer=f1 Radius=6                     a layer's values on the selected field object
//   EditField Add=Linear Blend=Multiply Start=.. End=..   a layer added (on top)
//   EditField Layer=f2 On=No | Move=0 | Remove      turned off, moved to place 0, taken off
//   EditField List                                  the layers in words
// A field masks a modifier layer with EditModifiers Layer=m1 Mask=#<field> (or MCP's modifiers / fields tools). Each
// run is one undo step.
#include <algorithm>
#include <cctype>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Fields.h"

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
    for (int i = 0; i <= int(FieldKind::Image); ++i) s += (s.empty() ? "" : ", ") + std::string(fieldKindName(FieldKind(i)));
    return s;
}

// ---- Card OPT-CLICK (docs/commands/batch46_plan.md): field values as prompt options, each asked for when clicked.
std::vector<std::string> kindNames()
{
    std::vector<std::string> out;
    for (int i = 0; i <= int(FieldKind::Image); ++i) out.push_back(fieldKindName(FieldKind(i)));
    return out;
}

OptionState fieldOption(const std::string& name, const std::string& value)
{
    using K = OptionState::Kind;
    const std::string n = lowerOf(name);
    OptionState o{name, value};
    if (n == "blend") {
        o.kind = K::Choice;
        for (int i = 0; i <= int(FieldBlend::Invert); ++i) o.choices.push_back(fieldBlendName(FieldBlend(i)));
    } else if (n == "mode") {
        o.kind = K::Choice;
        o.choices = {"Distance", "Angle"};
    } else if (n == "on" || n == "smooth") {
        o.kind = K::Toggle;
    } else if (n == "center" || n == "start" || n == "end" || n == "origin" || n == "axis") {
        o.kind = K::Point;
    } else if (n == "strength" || n == "clampmin" || n == "clampmax" || n == "radius" || n == "falloff" || n == "angle" ||
               n == "scale" || n == "seed" || n == "octaves" || n == "width" || n == "height") {
        o.kind = K::Number;
    } else {
        o.kind = K::Text;  // Remap, Size (one length or x,y,z), Curve and Target (#id), Image (a file)
    }
    return o;
}

// The selected objects' box (fields left out): where a new field's defaults go.
ON_BoundingBox selectionBox(const Document& doc)
{
    ON_BoundingBox box;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && o->geometry && !isField(*o->geometry)) box.Union(o->geometry->BoundingBox());
    return box;
}

const Object* selectedField(const Document& doc)
{
    const Object* found = nullptr;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && o->geometry && isField(*o->geometry)) {
            if (found) return nullptr;
            found = o;
        }
    return found;
}

std::string fieldWords(const Object& o)
{
    const auto f = fieldOf(*o.geometry);
    std::string s = "Field object " + std::to_string(o.id) + ":";
    if (!f || f->layers.empty()) return s + " no layers.";
    for (size_t i = 0; i < f->layers.size(); ++i) s += "\n  " + std::to_string(i) + " " + fieldLayerText(f->layers[i]);
    return s;
}

// ---- AddField -------------------------------------------------------------------------------------------------------------

class AddFieldCommand : public Command {
public:
    const char* name() const override { return "AddField"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w, said;
        while (is >> w) take(w, said);
        if (!said.empty()) return cont(said);
        if (m_kind && !args.empty() && !ctx.optionsWaiting) return apply(ctx);
        return cont({});
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            take(in.text, said);
            return cont(said);
        }
        if (in.kind == Input::Kind::Enter) {
            if (!m_kind) return cont("Which field? " + kindList() + ".");
            return apply(ctx);
        }
        return cont({});
    }

private:
    std::optional<FieldKind> m_kind;
    std::vector<std::pair<std::string, std::string>> m_values;
    std::string m_name;

    void take(const std::string& text, std::string& said)
    {
        const auto [key, value] = splitAssign(text);
        const std::string k = lowerOf(key);
        if (k == "type" || k == "kind" || (value.empty() && text.find('=') == std::string::npos)) {
            const std::string t = (k == "type" || k == "kind") ? value : key;
            if (auto f = fieldKindNamed(t)) m_kind = f;
            else said += "Unknown field \"" + t + "\": " + kindList() + ". ";
            return;
        }
        if (k == "name") {
            m_name = value;
            return;
        }
        m_values.emplace_back(key, value);
    }

    Prompt prompt() const
    {
        Prompt p;
        p.enterAfterOptions = true;
        if (!m_kind) {
            p.text = "Field type (Sphere, Box, Linear ...)";
            for (int i = 0; i <= int(FieldKind::Image); ++i) p.options.push_back({fieldKindName(FieldKind(i)), ""});
            return p;
        }
        p.text = std::string("Values for the ") + fieldKindName(*m_kind) + " field (Name=Value). Press Enter to add it";
        OptionState type{"Type", fieldKindName(*m_kind), kindNames()};
        type.kind = OptionState::Kind::Choice;  // card OPT-CLICK
        p.options.push_back(type);
        for (const std::string& n : fieldParamNames(*m_kind)) {
            std::string v;
            for (const auto& [k, val] : m_values)
                if (lowerOf(k) == lowerOf(n)) v = val;
            p.options.push_back(fieldOption(n, v));
        }
        return p;
    }
    Step cont(std::string msg) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

    Step apply(CommandContext& ctx)
    {
        FieldDef f;
        FieldLayer l = defaultFieldLayer(*m_kind, selectionBox(ctx.doc));
        l.id = "f" + std::to_string(f.nextId++);
        std::string why;
        for (const auto& [k, v] : m_values)
            if (!setFieldParam(l, k, v, &ctx.doc, why, ctx.readImage)) return {Step::State::Continue, prompt(), "AddField: " + why};
        f.layers.push_back(l);
        const ObjectId id = addField(ctx.doc, f, m_name);
        if (!id) return {Step::State::Cancelled, {}, "AddField: the field could not be added."};
        ctx.doc.clearSelection();
        ctx.doc.select(id);
        return {Step::State::Done, {}, "Field object " + std::to_string(id) + " added: " + fieldLayerText(l) +
                                           ". Mask a modifier layer with it: EditModifiers Layer=m1 Mask=#" + std::to_string(id) + "."};
    }
};

// ---- EditField ------------------------------------------------------------------------------------------------------------

class EditFieldCommand : public Command {
public:
    const char* name() const override { return "EditField"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w, said;
        while (is >> w) take(w, said);
        if (!said.empty()) return cont(ctx, said);
        if (!args.empty() && !ctx.optionsWaiting && selectedField(ctx.doc)) {
            if (m_list && !m_changes) return {Step::State::Done, {}, fieldWords(*selectedField(ctx.doc))};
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
                const Object* o = selectedField(ctx.doc);
                return cont(ctx, o ? fieldWords(*o) : "Select one field object.");
            }
            return cont(ctx, said);
        }
        if (in.kind == Input::Kind::Enter) {
            const Object* o = selectedField(ctx.doc);
            if (!o) return {Step::State::Cancelled, {}, "Select one field object."};
            if (!m_changes) return {Step::State::Done, {}, fieldWords(*o)};
            return apply(ctx);
        }
        return cont(ctx, {});
    }

private:
    std::string m_layer;
    std::optional<FieldKind> m_add;
    std::vector<std::pair<std::string, std::string>> m_values;
    std::optional<int> m_move;
    bool m_remove = false, m_list = false;
    int m_changes = 0;

    void take(const std::string& text, std::string& said)
    {
        const auto [key, value] = splitAssign(text);
        const std::string k = lowerOf(key);
        if (k == "list") m_list = true;
        else if (k == "layer") m_layer = value;
        else if (k == "add") {
            if (auto f = fieldKindNamed(value)) m_add = f, ++m_changes;
            else said += "Add takes a field type: " + kindList() + ". ";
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
        else said += "Unknown input \"" + text + "\" (Layer=, Name=Value, Add=<type>, On=, Move=, Remove, List). ";
    }

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.selectObjects = !selectedField(ctx.doc);
        p.enterAfterOptions = true;
        p.text = p.selectObjects ? "Select one field object. Press Enter when done" : "Layer=<id> and Name=Value to change, or Add=<type>. Press Enter to apply";
        p.options = {{"Layer", m_layer}, {"Add", m_add ? fieldKindName(*m_add) : ""}, {"Move", m_move ? std::to_string(*m_move) : ""}, {"Remove", ""}, {"List", ""}};
        // Card OPT-CLICK: Layer offers the field's layers, Add the types, Move a number; then the values of the layer being
        // changed (or added), each asked for when clicked.
        const Object* o = p.selectObjects ? nullptr : selectedField(ctx.doc);
        const auto f = o ? fieldOf(*o->geometry) : nullptr;
        p.options[0].kind = p.options[1].kind = OptionState::Kind::Choice;
        p.options[1].choices = kindNames();
        p.options[2].kind = OptionState::Kind::Number;
        if (f)
            for (const FieldLayer& l : f->layers) p.options[0].choices.push_back(l.id);
        std::optional<FieldKind> kind = m_add;
        if (!kind && f)
            if (const int i = fieldLayerIndex(*f, m_layer); i >= 0) kind = f->layers[size_t(i)].kind;
        if (kind)
            for (const std::string& n : fieldParamNames(*kind)) {
                std::string v;
                for (const auto& [k, val] : m_values)
                    if (lowerOf(k) == lowerOf(n)) v = val;
                p.options.push_back(fieldOption(n, v));
            }
        return p;
    }
    Step cont(const CommandContext& ctx, std::string msg) const { return {Step::State::Continue, prompt(ctx), std::move(msg)}; }

    Step apply(CommandContext& ctx)
    {
        const Object* o = selectedField(ctx.doc);
        if (!o) return {Step::State::Cancelled, {}, "Select one field object."};
        const ObjectId id = o->id;
        FieldDef f = *fieldOf(*o->geometry);
        std::string why, what;
        if (m_add) {
            ON_BoundingBox box = fieldExtent(f);
            FieldLayer l = defaultFieldLayer(*m_add, box);
            l.id = "f" + std::to_string(f.nextId++);
            l.blend = FieldBlend::Multiply;  // a layer put on others shapes them unless told otherwise (Blend=)
            for (const auto& [k, v] : m_values)
                if (!setFieldParam(l, k, v, &ctx.doc, why, ctx.readImage)) return {Step::State::Continue, prompt(ctx), "EditField: " + why};
            f.layers.push_back(l);
            what = "added " + fieldLayerText(l);
        } else {
            const int i = fieldLayerIndex(f, m_layer);
            if (i < 0) return {Step::State::Continue, prompt(ctx), "EditField: give Layer= (an id such as f2, an index, or a type only one layer has)."};
            if (m_remove) {
                what = f.layers[size_t(i)].id + " removed";
                f.layers.erase(f.layers.begin() + i);
            } else if (m_move) {
                const int to = std::clamp(*m_move, 0, int(f.layers.size()) - 1);
                FieldLayer l = f.layers[size_t(i)];
                f.layers.erase(f.layers.begin() + i);
                f.layers.insert(f.layers.begin() + to, l);
                what = l.id + " moved to " + std::to_string(to);
            } else {
                FieldLayer& l = f.layers[size_t(i)];
                for (const auto& [k, v] : m_values)
                    if (!setFieldParam(l, k, v, &ctx.doc, why, ctx.readImage)) return {Step::State::Continue, prompt(ctx), "EditField: " + why};
                what = fieldLayerText(l);
            }
        }
        const size_t masked = maskedBy(ctx.doc, id).size();
        if (!setField(ctx.doc, id, f, &why)) return {Step::State::Cancelled, {}, "EditField: " + why};
        std::string msg = "Field object " + std::to_string(id) + ": " + what + ".";
        if (masked) msg += " " + std::to_string(masked) + (masked == 1 ? " object it masks followed." : " objects it masks followed.");
        return {Step::State::Done, {}, msg};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("AddField", dn::AddFieldCommand())
DN_COMMAND("EditField", dn::EditFieldCommand())
