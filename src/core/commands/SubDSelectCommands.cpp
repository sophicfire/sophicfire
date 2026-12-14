// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SubD part selection and symmetry (docs/commands/subd_select.md): SelectionFilterVertices / Edges / Faces,
// SelEdgeLoop, SelEdgeRing, SelFaceLoop, SelSubDEdges, Reflect, Radiate, RadiateFind and RemoveSymmetry.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/SelectionFilter.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDPicking.h"
#include "core/SubDSymmetry.h"

namespace dn {

namespace {

Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step more(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool startsWith(const std::string& word, const std::string& typed) { return !typed.empty() && lower(word).rfind(lower(typed), 0) == 0; }
std::string plural(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

Prompt selectSubDs(const std::string& text)
{
    Prompt p;
    p.text = text;
    p.selectObjects = true;
    p.selectKinds = SelectSubD;
    return p;
}

// ---- SelectionFilterVertices / Edges / Faces: a part mode (the user, 2026-11-14: pick vertices, edges, faces as in a
// polygon modeler). The filter keeps only that kind of SubD part, so a plain click or box takes those parts; run again
// (or SelectionFilterNone) to pick objects again.

class SubDFilterCommand : public Command {
public:
    SubDFilterCommand(const char* name, unsigned bit, const char* what) : m_name(name), m_bit(bit), m_what(what) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        static unsigned own = kFilterAll;  // without the window (tests)
        const unsigned f = ctx.selectionFilter ? ctx.selectionFilter() : own;
        const unsigned next = f == m_bit ? kFilterAll : m_bit;
        if (ctx.setSelectionFilter) ctx.setSelectionFilter(next);
        own = next;
        if (next == kFilterAll) return done("Objects can be picked again.");
        // Card 77R: edges and faces of solids too (docs/commands/direct_pick_drag.md).
        return done(std::string("Picking SubD ") + m_what + (m_bit == SelectSubDVertices ? "" : " and solids'") +
                    ": a click or box takes them (" + m_name + " again, or SelectionFilterNone, goes back to objects).");
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }

private:
    const char* m_name;
    unsigned m_bit;
    const char* m_what;
};

// ---- SelEdgeLoop, SelEdgeRing: the loop or ring through each picked edge (or the edge clicked).

class SelEdgeLoopCommand : public Command {
public:
    explicit SelEdgeLoopCommand(bool ring) : m_ring(ring) {}
    const char* name() const override { return m_ring ? "SelEdgeRing" : "SelEdgeLoop"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const auto picked = partsByObject(ctx.doc, SubDPickEdges);
        if (!picked.empty()) {
            size_t added = 0;
            for (const auto& [id, parts] : picked)
                for (const SubDPart& p : parts) added += take(ctx, id, p.comp);
            return done(report(added));
        }
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return done({});
        if (in.kind != Input::Kind::Edge || !in.object) return more(prompt());
        const size_t added = take(ctx, in.object, unsigned(in.part));
        return more(prompt(), report(added));
    }

private:
    bool m_ring;
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_ring ? "Pick a SubD edge to select the ring of edges across from it (Enter when done)"
                        : "Pick a SubD edge to select its loop (Enter when done)";
        p.subdParts = SubDPickEdges;
        return p;
    }
    size_t take(CommandContext& ctx, ObjectId id, unsigned edge) const
    {
        const Object* o = ctx.doc.find(id);
        const auto* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
        if (!s) return 0;
        size_t added = 0;
        for (unsigned e : m_ring ? subdEdgeRing(*s, edge) : subdEdgeLoop(*s, edge)) {
            const SubDPart p{id, SubDPartEdge, e};
            if (!ctx.doc.isSubDPartSelected(p)) ctx.doc.selectSubDPart(p), ++added;
        }
        return added;
    }
    static std::string report(size_t added) { return plural(added, "edge", "edges") + " added to the selection."; }
};

// ---- SelFaceLoop: from two faces next to each other, the loop of faces on that way.

class SelFaceLoopCommand : public Command {
public:
    const char* name() const override { return "SelFaceLoop"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        for (const auto& [id, parts] : partsByObject(ctx.doc, SubDPickFaces))
            if (parts.size() >= 2) {
                const Object* o = ctx.doc.find(id);
                const auto loop = subdFaceLoop(*ON_SubD::Cast(o->geometry.get()), parts[parts.size() - 2].comp, parts.back().comp);
                if (!loop.empty()) return done(select(ctx, id, loop));
            }
        return more(prompt("Pick a SubD face"));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind != Input::Kind::Face || !in.object) return more(prompt(m_first.id ? "Pick a face next to it" : "Pick a SubD face"));
        if (!m_first.id || m_first.id != in.object) {
            m_first = {in.object, SubDPartFace, unsigned(in.part)};
            ctx.doc.selectSubDPart(m_first);
            return more(prompt("Pick a face next to it, on the way the loop goes"));
        }
        const Object* o = ctx.doc.find(in.object);
        const auto loop = subdFaceLoop(*ON_SubD::Cast(o->geometry.get()), m_first.comp, unsigned(in.part));
        if (loop.empty()) return more(prompt("Pick a face next to the first one"), "Those faces are not next to each other.");
        return done(select(ctx, in.object, loop));
    }

private:
    SubDPart m_first;
    static Prompt prompt(const char* text)
    {
        Prompt p;
        p.text = text;
        p.subdParts = SubDPickFaces;
        return p;
    }
    static std::string select(CommandContext& ctx, ObjectId id, const std::vector<unsigned>& loop)
    {
        for (unsigned f : loop) ctx.doc.selectSubDPart({id, SubDPartFace, f});
        return plural(loop.size(), "face", "faces") + " in the loop selected.";
    }
};

// ---- SelSubDEdges: the edges of the selected SubD objects (Type=All|Boundary|Crease).

class SelSubDEdgesCommand : public Command {
public:
    const char* name() const override { return "SelSubDEdges"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!args.empty()) set(args);
        if (!selectedSubDs(ctx.doc).empty()) {
            // Batch 27B (docs/commands/mcp_ai_modeling.md): options typed with the name are given first.
            if (!ctx.optionsWaiting) return run(ctx);
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return more(p);
        }
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            if (!set(in.text)) return more(prompt(), "Type=All, Boundary or Crease.");
            return more(prompt());
        }
        if (in.kind == Input::Kind::Enter) {
            if (selectedSubDs(ctx.doc).empty()) return cancelled("No SubD objects selected.");
            return run(ctx);
        }
        return more(prompt());
    }

private:
    int m_type = 0;
    bool set(const std::string& text)
    {
        const auto eq = text.find('=');
        const std::string v = eq == std::string::npos ? text : text.substr(eq + 1);
        if (startsWith("All", v)) m_type = 0;
        else if (startsWith("Boundary", v)) m_type = 1;
        else if (startsWith("Crease", v)) m_type = 2;
        else if (startsWith("Type", v)) m_type = (m_type + 1) % 3;
        else return false;
        return true;
    }
    Prompt prompt() const
    {
        Prompt p = selectSubDs("Select SubD objects whose edges to select (Enter when done)");
        p.options = {{"Type", m_type == 0 ? "All" : m_type == 1 ? "Boundary" : "Crease"}};
        return p;
    }
    Step run(CommandContext& ctx)
    {
        const auto ids = selectedSubDs(ctx.doc);
        size_t n = 0;
        std::vector<SubDPart> parts = ctx.doc.subdParts();
        for (ObjectId id : ids)
            for (unsigned e : subdEdgesOfType(*ON_SubD::Cast(ctx.doc.find(id)->geometry.get()), m_type)) parts.push_back({id, SubDPartEdge, e}), ++n;
        ctx.doc.clearSelection();
        ctx.doc.setSubDParts(parts);
        if (!n) return done(m_type == 1 ? "No open edges." : m_type == 2 ? "No crease edges." : "No edges.");
        return done(plural(n, "edge", "edges") + " selected.");
    }
};

// ---- Reflect, Radiate: the symmetry made; RadiateFind; RemoveSymmetry.

class ReflectCommand : public Command {
public:
    const char* name() const override { return "Reflect"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_ids = selectedSubDs(ctx.doc);
        if (m_ids.empty()) return more(selectSubDs("Select SubD objects to make mirror symmetric (Enter when done)"));
        return more(planePrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_ids.empty()) {
            if (in.kind != Input::Kind::Enter) return more(selectSubDs("Select SubD objects to make mirror symmetric (Enter when done)"));
            m_ids = selectedSubDs(ctx.doc);
            if (m_ids.empty()) return cancelled("No SubD objects selected.");
            return more(planePrompt());
        }
        const ON_Plane& cp = ctx.cplane;
        if (in.kind == Input::Kind::Enter) return run(ctx, ON_Plane(cp.origin, cp.xaxis));  // the plane across the CPlane's x
        if (in.kind == Input::Kind::Text) {
            if (startsWith("X", in.text)) return run(ctx, ON_Plane(cp.origin, cp.xaxis));
            if (startsWith("Y", in.text)) return run(ctx, ON_Plane(cp.origin, cp.yaxis));
            if (startsWith("Z", in.text)) return run(ctx, ON_Plane(cp.origin, cp.zaxis));
            if (const auto p = parsePoint(in.text, cp, ctx.lastPoint)) return point(ctx, *p);
            return more(planePrompt(), "Type X, Y or Z, or give two points on the mirror plane.");
        }
        if (in.kind == Input::Kind::Point) return point(ctx, in.point);
        return more(planePrompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_first && cursor.IsValid()) pv.guides.push_back({*m_first, cursor});
        (void)ctx;
        return pv;
    }

private:
    std::vector<ObjectId> m_ids;
    std::optional<ON_3dPoint> m_first;
    Prompt planePrompt() const
    {
        Prompt p;
        p.text = m_first ? "Second point on the mirror plane" : "First point on the mirror plane (Enter: the CPlane's YZ plane)";
        p.orthoFrom = m_first;  // Ortho from the first point (the user, 2026-11-14: Ortho did not hold for the plane)
        if (!m_first) p.options = {{"X", {}}, {"Y", {}}, {"Z", {}}};
        return p;
    }
    Step point(CommandContext& ctx, const ON_3dPoint& p)
    {
        if (!m_first) {
            m_first = p;
            return more(planePrompt());
        }
        ON_3dVector along = p - *m_first;
        ON_3dVector n = ON_CrossProduct(along, ctx.cplane.zaxis);
        if (!n.Unitize()) return more(planePrompt(), "The two points are at one place.");
        return run(ctx, ON_Plane(*m_first, n));
    }
    Step run(CommandContext& ctx, const ON_Plane& plane)
    {
        int made = 0;
        std::string why;
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            const auto* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
            if (!s) continue;
            auto r = subdReflected(*s, plane, &why);
            if (!r) continue;
            ctx.doc.replace(id, *r);
            ++made;
        }
        ctx.doc.clearPointSelection();
        if (!made) return cancelled("Nothing was reflected." + (why.empty() ? std::string() : " " + why));
        return done(plural(size_t(made), "SubD object", "SubD objects") + " made mirror symmetric: change one side and the other follows.");
    }
};

class RadiateCommand : public Command {
public:
    const char* name() const override { return "Radiate"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_ids = selectedSubDs(ctx.doc);
        if (m_ids.empty()) return more(selectSubDs("Select SubD objects to make round symmetric (Enter when done)"));
        return more(axisPrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_ids.empty()) {
            if (in.kind != Input::Kind::Enter) return more(selectSubDs("Select SubD objects to make round symmetric (Enter when done)"));
            m_ids = selectedSubDs(ctx.doc);
            if (m_ids.empty()) return cancelled("No SubD objects selected.");
            return more(axisPrompt());
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_from) return more(axisPrompt());
            // The CPlane's z axis through its origin.
            return run(ctx, ON_Line(ctx.cplane.origin, ctx.cplane.origin + ctx.cplane.zaxis), ctx.cplane.xaxis);
        }
        if (in.kind == Input::Kind::Text) {
            const auto eq = in.text.find('=');
            const std::string key = in.text.substr(0, eq), val = eq == std::string::npos ? std::string() : in.text.substr(eq + 1);
            if (startsWith("Count", key)) {
                if (const auto n = parseNumber(val); n && *n >= 2 && *n <= 64) count() = int(*n);
                else return more(axisPrompt(), "Count is 2 to 64.");
                return more(axisPrompt());
            }
            if (const auto n = parseNumber(in.text); n && !m_from && *n >= 2 && *n <= 64) {
                count() = int(*n);
                return more(axisPrompt());
            }
            if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return point(ctx, *p);
            return more(axisPrompt(), "Give the axis by two points, or Enter for the CPlane's z axis.");
        }
        if (in.kind == Input::Kind::Point) return point(ctx, in.point);
        return more(axisPrompt());
    }
    static int& count()
    {
        static int n = 6;
        return n;
    }

private:
    std::vector<ObjectId> m_ids;
    std::optional<ON_3dPoint> m_from;
    Prompt axisPrompt() const
    {
        Prompt p;
        p.text = m_from ? "End of the axis" : "Start of the axis (Enter: the CPlane's z axis)";
        p.orthoFrom = m_from;   // Ortho from the axis's start
        p.options = {{"Count", std::to_string(count())}};
        return p;
    }
    Step point(CommandContext& ctx, const ON_3dPoint& p)
    {
        if (!m_from) {
            m_from = p;
            return more(axisPrompt());
        }
        if (p.DistanceTo(*m_from) <= 0) return more(axisPrompt(), "The axis needs two different points.");
        return run(ctx, ON_Line(*m_from, p), ctx.cplane.xaxis);
    }
    Step run(CommandContext& ctx, const ON_Line& axis, const ON_3dVector& zero)
    {
        int made = 0;
        std::string why;
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            const auto* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
            if (!s) continue;
            auto r = subdRadiated(*s, axis, zero, count(), &why);
            if (!r) continue;
            ctx.doc.replace(id, *r);
            ++made;
        }
        ctx.doc.clearPointSelection();
        if (!made) return cancelled("Nothing was made round symmetric." + (why.empty() ? std::string() : " " + why));
        return done(plural(size_t(made), "SubD object", "SubD objects") + " made of " + std::to_string(count()) +
                    " turned copies: change one and the others follow.");
    }
};

class SymmetrySmallCommand : public Command {
public:
    explicit SymmetrySmallCommand(bool find) : m_find(find) {}
    const char* name() const override { return m_find ? "RadiateFind" : "RemoveSymmetry"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!selectedSubDs(ctx.doc).empty()) return run(ctx);
        return more(selectSubDs(m_find ? "Select SubD objects to look for round symmetry in (Enter when done)"
                                       : "Select SubD objects to remove the symmetry from (Enter when done)"));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return more(selectSubDs("Select SubD objects (Enter when done)"));
        if (selectedSubDs(ctx.doc).empty()) return cancelled("No SubD objects selected.");
        return run(ctx);
    }

private:
    bool m_find;
    Step run(CommandContext& ctx)
    {
        int changed = 0;
        unsigned found = 0;
        for (ObjectId id : selectedSubDs(ctx.doc)) {
            const auto* s = ON_SubD::Cast(ctx.doc.find(id)->geometry.get());
            ON_SubD copy(*s);
            if (m_find) {
                const ON_Plane& cp = ctx.cplane;
                const ON_Symmetry sym = findRadiate(*s, {cp.zaxis, ON_3dVector::ZAxis, ON_3dVector::XAxis, ON_3dVector::YAxis, cp.xaxis, cp.yaxis});
                if (!sym.IsSet()) continue;
                found = std::max(found, sym.RotationCount());
                setSubDSymmetry(copy, sym);
            } else {
                if (!subdSymmetry(*s).IsSet()) continue;
                setSubDSymmetry(copy, ON_Symmetry::Unset);
            }
            ctx.doc.replace(id, copy);
            ++changed;
        }
        if (m_find) {
            if (!changed) return cancelled("No round symmetry found (the control points do not repeat round an axis through their middle).");
            return done("Round symmetry of " + std::to_string(found) + " copies found and turned on for " +
                        plural(size_t(changed), "SubD object.", "SubD objects."));
        }
        if (!changed) return cancelled("The selected SubD objects have no symmetry.");
        return done("Symmetry removed from " + plural(size_t(changed), "SubD object", "SubD objects") + "; their shape stays.");
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SelectionFilterVertices", dn::SubDFilterCommand("SelectionFilterVertices", dn::SelectSubDVertices, "vertices"))
DN_COMMAND("SelectionFilterEdges", dn::SubDFilterCommand("SelectionFilterEdges", dn::SelectSubDEdges, "edges"))
DN_COMMAND("SelectionFilterFaces", dn::SubDFilterCommand("SelectionFilterFaces", dn::SelectSubDFaces, "faces"))
DN_COMMAND("SelEdgeLoop", dn::SelEdgeLoopCommand(false))
DN_COMMAND("SelEdgeRing", dn::SelEdgeLoopCommand(true))
DN_COMMAND("SelFaceLoop", dn::SelFaceLoopCommand())
DN_COMMAND("SelSubDEdges", dn::SelSubDEdgesCommand())
DN_COMMAND("Reflect", dn::ReflectCommand())
DN_COMMAND("Radiate", dn::RadiateCommand())
DN_COMMAND("RadiateFind", dn::SymmetrySmallCommand(true))
DN_COMMAND("RemoveSymmetry", dn::SymmetrySmallCommand(false))
