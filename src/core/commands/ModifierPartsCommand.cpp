// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ModifierParts (card MOD-EDGES, docs/commands/batch62_live_modeling.md "MOD-EDGES 修改器的边在视图里点选"): a Fillet or Chamfer
// modifier's edges (a Shell modifier's open faces) picked in the view instead of typed as names. The Properties panel's
// Pick... button starts it as `ModifierParts <object id> <layer id> <parameter>`; typed with no arguments it takes the one
// selected object's last layer that picks edges or faces.
//
// While it runs, the object shows the layer's input (the stack worked out up to the layer before, core/Modifiers.h
// layerInput), so the edges are the ones the layer acts on, even when the layer fails or is already applied; nothing of
// that is recorded. A click on an edge adds it or drops it, a box adds those it takes in, a name typed adds or drops that
// one; the parts already given start picked. Enter (or Done) keeps them as the parameter's lasting names, one undo step,
// and the stack is worked out again; Escape gives up with the object as it was.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Modifiers.h"
#include "core/Tr.h"

namespace dn {

namespace {

std::string lowered(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

class ModifierPartsCommand : public Command {
public:
    ~ModifierPartsCommand() override { restore(); }
    const char* name() const override { return "ModifierParts"; }
    bool takesArguments() const override { return true; }  // card 75F (F09): <object id> <layer id> <parameter>

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_doc = &ctx.doc;
        std::istringstream in(args);
        std::string idText, layerText, param;
        in >> idText >> layerText >> param;
        if (!idText.empty()) {
            m_id = ObjectId(std::strtoull(idText.c_str(), nullptr, 10));
        } else {
            const auto sel = ctx.doc.selected();
            if (sel.size() == 1) m_id = sel[0];
        }
        const Object* o = m_id ? ctx.doc.find(m_id) : nullptr;
        if (!o || !o->modifiers || o->modifiers->layers.empty())
            return cancelled(tr("ModifierParts: select one object with a Fillet, Chamfer or Shell modifier (or use Pick… in the Properties panel)."));
        const ModifierStack& s = *o->modifiers;
        int layer = -1;
        if (!layerText.empty()) {
            layer = layerIndex(s, layerText);
        } else {
            for (int i = int(s.layers.size()) - 1; i >= 0 && layer < 0; --i)
                for (const ModParamSpec& p : modifierKind(s.layers[size_t(i)].kind).params)
                    if (modParamParts(s.layers[size_t(i)].kind, p.name)) {
                        layer = i;
                        param = p.name;
                        break;
                    }
        }
        if (layer < 0) return cancelled(tr("ModifierParts: that object has no such modifier layer."));
        const Modifier& m = s.layers[size_t(layer)];
        if (param.empty())
            for (const ModParamSpec& p : modifierKind(m.kind).params)
                if (modParamParts(m.kind, p.name)) param = p.name;
        m_kind = modParamParts(m.kind, param);
        if (!m_kind || !m.param(param)) return cancelled(tr("ModifierParts: that layer takes no edges or faces."));
        if (s.editingBase) return cancelled(tr("ModifierParts: turn Edit base off first."));
        m_layerId = m.id;
        m_param = m.param(param)->name;
        m_fillet = m.kind == ModKind::Fillet;
        // The shape the layer works on, where it is in the model, as a polysurface (edges are picked on breps).
        const auto input = layerInput(s, size_t(layer), ctx.doc.absoluteTolerance(), true);
        std::shared_ptr<const ON_Geometry> shown;
        if (input && ON_Brep::Cast(input.get())) {
            shown = input;
        } else if (const auto* e = input ? ON_Extrusion::Cast(input.get()) : nullptr) {
            if (ON_Brep* b = e->BrepForm()) shown = std::shared_ptr<const ON_Geometry>(b);
        }
        if (!shown) return cancelled(tr("ModifierParts: the shape this layer works on is no polysurface."));
        m_shown = shown;
        m_brep = ON_Brep::Cast(shown.get());
        // The parts already given start picked.
        std::string why;
        for (int i : layerPartIndices(s, size_t(layer), m.param(param)->text, m_kind == 2, ctx.doc.absoluteTolerance(), why))
            if (std::find(m_parts.begin(), m_parts.end(), i) == m_parts.end()) m_parts.push_back(i);
        std::string note;
        if (!why.empty()) note = tr("Some of the names given are not on this shape (%1); pick the parts again.", why);
        m_original = o->geometry;
        ctx.doc.swapGeometry(m_id, shown);
        m_swapped = true;
        updateMarks();
        return {Step::State::Continue, prompt(), note};
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        switch (in.kind) {
        case Input::Kind::Escape: restore(); return cancelled({});
        case Input::Kind::Enter: return finish(ctx);
        case Input::Kind::Edge:
        case Input::Kind::Face:
            if (ObjectId(in.object) == m_id && (in.kind == Input::Kind::Edge) == (m_kind == 1)) toggle(in.part);
            break;
        case Input::Kind::Edges:
        case Input::Kind::Faces:
            for (const auto& [id, i] : in.parts)
                if (ObjectId(id) == m_id && std::find(m_parts.begin(), m_parts.end(), i) == m_parts.end() && valid(i)) m_parts.push_back(i);
            break;
        case Input::Kind::Text: {
            const std::string t = lowered(in.text);
            if (t == "done") return finish(ctx);
            if (t == "clear") {
                m_parts.clear();
                break;
            }
            // Names (or indices) typed: each added, or dropped when already picked.
            const Object* o = ctx.doc.find(m_id);
            const int layer = o && o->modifiers ? layerIndex(*o->modifiers, m_layerId) : -1;
            if (layer < 0) break;
            std::string why;
            const auto named = layerPartIndices(*o->modifiers, size_t(layer), in.text, m_kind == 2, ctx.doc.absoluteTolerance(), why);
            if (named.empty()) return {Step::State::Continue, prompt(), why.empty() ? tr("Nothing named %1 here.", in.text) : why};
            for (int i : named) toggle(i);
            break;
        }
        default: break;
        }
        updateMarks();
        return {Step::State::Continue, prompt(), {}};
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        PreviewMarks chosen;
        chosen.curves = m_marks;
        chosen.color = ON_Color(255, 140, 0);
        chosen.width = 4.0f;
        if (!chosen.curves.empty()) pv.marks.push_back(std::move(chosen));
        pv.readout = m_kind == 1 ? tr("%1 edges", int(m_parts.size())) : tr("%1 faces", int(m_parts.size()));
        return pv;
    }

private:
    static Step cancelled(std::string msg) { return {Step::State::Cancelled, {}, std::move(msg)}; }

    Prompt prompt() const
    {
        Prompt p;
        if (m_kind == 1)
            p.text = m_fillet ? tr("Click the edges to round (click again to drop one). Press Enter when done")
                              : tr("Click the edges to chamfer (click again to drop one). Press Enter when done");
        else
            p.text = tr("Click the faces to leave open (click again to drop one). Press Enter when done");
        p.options = {{"Done", ""}, {"Clear", ""}};
        p.pickEdges = m_kind == 1;
        p.pickFaces = m_kind == 2;
        p.hoverParts = true;
        p.partsOf = {m_id};  // card 75F (F06): this object's parts only, lit and clicked
        return p;
    }

    bool valid(int i) const { return m_brep && i >= 0 && i < (m_kind == 1 ? m_brep->m_E.Count() : m_brep->m_F.Count()); }

    void toggle(int i)
    {
        if (!valid(i)) return;
        auto it = std::find(m_parts.begin(), m_parts.end(), i);
        if (it == m_parts.end()) m_parts.push_back(i);
        else m_parts.erase(it);
    }

    // The picked parts drawn thick: an edge's curve, a face's outline.
    void updateMarks()
    {
        m_marks.clear();
        if (!m_brep) return;
        for (int i : m_parts) {
            if (!valid(i)) continue;
            if (m_kind == 1) {
                if (ON_Curve* c = m_brep->m_E[i].DuplicateCurve()) m_marks.emplace_back(c);
                continue;
            }
            const ON_BrepFace& f = m_brep->m_F[i];
            for (int l = 0; l < f.LoopCount(); ++l)
                for (int t = 0; t < f.Loop(l)->TrimCount(); ++t)
                    if (const ON_BrepEdge* e = f.Loop(l)->Trim(t)->Edge())
                        if (ON_Curve* c = e->DuplicateCurve()) m_marks.emplace_back(c);
        }
    }

    // The object back as it was (the stack's result).
    void restore()
    {
        if (!m_swapped || !m_doc) return;
        m_swapped = false;
        m_brep = nullptr;
        if (m_doc->find(m_id) && m_original) m_doc->swapGeometry(m_id, m_original);
    }

    Step finish(CommandContext& ctx)
    {
        restore();
        const Object* o = ctx.doc.find(m_id);
        const int layer = o && o->modifiers ? layerIndex(*o->modifiers, m_layerId) : -1;
        if (layer < 0) return cancelled(tr("ModifierParts: the layer is gone."));
        const std::string kind = modifierKindName(o->modifiers->layers[size_t(layer)].kind);
        std::string why;
        if (!setLayerParts(ctx.doc, m_id, size_t(layer), m_param, m_parts, &why)) return cancelled(why);
        const std::string what = m_kind == 1 ? tr("%1 edges", int(m_parts.size())) : tr("%1 faces", int(m_parts.size()));
        return {Step::State::Done, {}, tr("%1 %2: %3 picked.", m_layerId, kind, what)};
    }

    Document* m_doc = nullptr;
    ObjectId m_id = 0;
    std::string m_layerId, m_param;
    int m_kind = 0;  // 1 edges, 2 faces
    bool m_fillet = false;
    std::vector<int> m_parts;
    std::shared_ptr<const ON_Geometry> m_original;
    std::shared_ptr<const ON_Geometry> m_shown;  // the input shown (the object's geometry while picking)
    const ON_Brep* m_brep = nullptr;              // m_shown as a brep
    bool m_swapped = false;
    std::vector<std::shared_ptr<const ON_Curve>> m_marks;
};

}  // namespace

}  // namespace dn

DN_COMMAND("ModifierParts", dn::ModifierPartsCommand())
