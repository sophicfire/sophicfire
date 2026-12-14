// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch groups, components and paint (docs/commands/sketch_groups_paint.md): SketchMakeGroup (what is picked keeps to
// itself: lines drawn touching it are not joined into it), SketchEditGroup (inside a group, the rest faded; a component
// is edited with BlockEdit), SketchMakeComponent (a DNURBS block: every copy is the same), SketchExplode (back to plain
// faces and edges, joined to what they touch) and SketchPaint (a colour per face, kept in the file as the brep face's
// colour). The picking of faces and edges by single, double and triple clicks is the window's (MainWindowSketch.cpp,
// core/SketchPicking.cpp).

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <set>

#include "core/Blocks.h"
#include "core/Command.h"
#include "core/SketchModel.h"
#include "core/SketchPalette.h"
#include "core/SketchPicking.h"

namespace dn {

namespace {

std::string lowered(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

Prompt selectPrompt(const std::string& text)
{
    Prompt p;
    p.text = text;
    p.selectObjects = true;
    return p;
}

// The picked parts taken out of their objects (one model each) and the Sketch objects selected whole; other objects
// are listed in `others`. Changes the document (the parts leave their objects).
struct Gathered {
    std::vector<SketchModel> pieces;  // taken-out parts
    std::vector<ObjectId> sketches;   // whole Sketch objects
    std::vector<ObjectId> others;
};
Gathered gather(Document& doc)
{
    Gathered g;
    const SketchSelection sel = sketchSelection(doc);
    for (const auto& [id, p] : sel.parts) {
        auto m = sketchModelOf(doc, id);
        if (!m) continue;
        SketchModel piece = m->extract(p.first, p.second, true);
        if (piece.edgeCount() == 0) continue;
        storeSketch(doc, id, *m);
        g.pieces.push_back(std::move(piece));
    }
    for (ObjectId id : sel.whole)
        if (const Object* o = doc.find(id)) (isSketchObject(*o) ? g.sketches : g.others).push_back(id);
    doc.setSketchParts({});
    return g;
}

// ---------------------------------------------------------------- SketchMakeGroup

class SketchMakeGroupCommand : public Command {
public:
    const char* name() const override { return "SketchMakeGroup"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!sketchSelection(ctx.doc).empty()) return run(ctx);
        return cont(selectPrompt("Select Sketch faces, edges or objects to group. Press Enter when done"));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return sketchSelection(ctx.doc).empty() ? cancelled() : run(ctx);
        return cont(selectPrompt("Select Sketch faces, edges or objects to group. Press Enter when done"));
    }

private:
    Step run(CommandContext& ctx)
    {
        Gathered g = gather(ctx.doc);
        if (g.pieces.empty() && g.sketches.empty()) return cancelled("Only Sketch faces, edges and objects can be grouped.");
        // One whole object: it is marked where it is.
        if (g.pieces.empty() && g.sketches.size() == 1) {
            setSketchGroup(ctx.doc, g.sketches[0], true);
            ctx.doc.setSelection({g.sketches[0]});
            return done("Grouped: it no longer joins with what touches it. Double-click it to edit inside.");
        }
        SketchModel all(ctx.doc.absoluteTolerance());
        int layer = -1;
        for (const auto& p : g.pieces) all.merge(p);
        for (ObjectId id : g.sketches) {
            if (auto m = sketchModelOf(ctx.doc, id)) all.merge(*m);
            if (layer < 0) layer = ctx.doc.find(id)->layer;
            ctx.doc.remove(id);
        }
        std::vector<ObjectId> made;
        for (auto& geom : all.toGeometry()) {
            geom->SetUserString(kSketchGroupKey, L"1");
            if (const ObjectId id = ctx.doc.add(*geom, layer)) made.push_back(id);
        }
        ctx.doc.setSelection(made);
        return done("Grouped: it no longer joins with what touches it. Double-click it to edit inside.");
    }
};

// ---------------------------------------------------------------- SketchEditGroup

class SketchEditGroupCommand : public Command {
public:
    const char* name() const override { return "SketchEditGroup"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        // An id from a double click; otherwise the one selected; run while editing, it closes the group.
        ObjectId id = 0;
        try {
            if (!args.empty()) id = ObjectId(std::stoull(args));
        } catch (...) {
            id = 0;
        }
        if (!id && ctx.doc.sketchGroupEdit()) {
            ctx.doc.setSketchGroupEdit(0);
            return done("Group closed.");
        }
        if (!id) {
            const auto sel = ctx.doc.selected();
            if (sel.size() == 1) id = sel[0];
        }
        if (id) return open(ctx, id);
        return cont(selectPrompt("Select a Sketch group or component to edit"));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        const auto sel = ctx.doc.selected();
        if (!sel.empty()) return open(ctx, sel.back());
        if (in.kind == Input::Kind::Enter) return cancelled();
        return cont(selectPrompt("Select a Sketch group or component to edit"));
    }

private:
    Step open(CommandContext& ctx, ObjectId id)
    {
        const Object* o = ctx.doc.find(id);
        if (!o) return cancelled();
        if (isSketchGroup(*o)) {
            ctx.doc.clearSelection();
            ctx.doc.setSketchGroupEdit(id);
            return done("Editing the group: the rest is faded. Click outside it, press Esc, or run SketchEditGroup again to close it.");
        }
        if (instanceRef(*o)) {
            if (ctx.doc.blockEdit()) return cancelled("A component is being edited already: finish it with BlockEditClose (or Done).");
            std::string why;
            if (!beginBlockEdit(ctx.doc, id, &why)) return cancelled(why);
            return done("Editing the component: every copy changes when it is closed (BlockEditClose, or Done).");
        }
        return cancelled("That is not a Sketch group or component.");
    }
};

// ---------------------------------------------------------------- SketchMakeComponent

class SketchMakeComponentCommand : public Command {
public:
    const char* name() const override { return "SketchMakeComponent"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_name = args;
        if (!sketchSelection(ctx.doc).empty()) return run(ctx);
        return cont(selectPrompt("Select Sketch faces, edges or objects to make a component of. Press Enter when done"));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return sketchSelection(ctx.doc).empty() ? cancelled() : run(ctx);
        return cont(selectPrompt("Select Sketch faces, edges or objects to make a component of. Press Enter when done"));
    }

private:
    std::string m_name;
    Step run(CommandContext& ctx)
    {
        Gathered g = gather(ctx.doc);
        std::vector<ObjectId> ids = g.sketches;
        ids.insert(ids.end(), g.others.begin(), g.others.end());
        for (const auto& p : g.pieces)
            for (ObjectId id : storeSketch(ctx.doc, 0, p)) ids.push_back(id);
        if (ids.empty()) return cancelled("Nothing to make a component of.");
        ON_BoundingBox box;
        for (ObjectId id : ids)
            if (const Object* o = ctx.doc.find(id)) box.Union(o->geometry->BoundingBox());
        const std::string name = uniqueBlockName(ctx.doc, m_name.empty() ? "Component" : m_name);
        std::string why;
        // Groups inside a component are plain Sketch objects there (the component keeps them apart).
        for (ObjectId id : ids) setSketchGroup(ctx.doc, id, false);
        const ObjectId inst = makeBlock(ctx.doc, ids, box.IsValid() ? box.m_min : ON_3dPoint::Origin, name, &why);
        if (!inst) return cancelled(why);
        ctx.doc.setSelection({inst});
        return done("Component \"" + name + "\" made (a block): copies of it change together; double-click one to edit it.");
    }
};

// ---------------------------------------------------------------- SketchExplode

// Joins a Sketch object to the plain Sketch objects it touches (shares a point, or lies on their edges or faces).
ObjectId stickToNeighbours(Document& doc, ObjectId id)
{
    auto m = sketchModelOf(doc, id);
    if (!m) return id;
    const double tol = doc.absoluteTolerance();
    std::vector<ObjectId> others;
    for (const Object& o : doc.objects())
        if (o.id != id && isSketchObject(o) && !isSketchGroup(o) && !o.hidden) others.push_back(o.id);
    for (ObjectId other : others) {
        auto y = sketchModelOf(doc, other);
        if (!y) continue;
        ON_BoundingBox a = m->boundingBox(), b = y->boundingBox();
        a.m_min -= ON_3dVector(tol, tol, tol);
        a.m_max += ON_3dVector(tol, tol, tol);
        if (!a.Intersection(b)) continue;
        auto touches = [&](const SketchModel& p, const SketchModel& q) {
            for (const auto& v : p.vertices())
                if (v.alive && (q.findVertex(v.p) >= 0 || q.edgeNear(v.p, tol) >= 0 || q.faceAt(v.p) >= 0)) return true;
            return false;
        };
        if (!touches(*m, *y) && !touches(*y, *m)) continue;
        y->merge(*m);
        storeSketch(doc, other, *y);
        doc.remove(id);
        id = other;
        m = std::move(y);
    }
    return id;
}

class SketchExplodeCommand : public Command {
public:
    const char* name() const override { return "SketchExplode"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) return run(ctx);
        return cont(selectPrompt("Select Sketch groups or components to explode. Press Enter when done"));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? cancelled() : run(ctx);
        return cont(selectPrompt("Select Sketch groups or components to explode. Press Enter when done"));
    }

private:
    Step run(CommandContext& ctx)
    {
        int groups = 0, components = 0;
        std::vector<ObjectId> loose;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            if (isSketchGroup(*o)) {
                if (ctx.doc.sketchGroupEdit() == id) ctx.doc.setSketchGroupEdit(0);
                setSketchGroup(ctx.doc, id, false);
                loose.push_back(id);
                ++groups;
            } else if (instanceRef(*o)) {
                for (ObjectId n : explodeInstance(ctx.doc, id))
                    if (const Object* no = ctx.doc.find(n); no && isSketchObject(*no)) {
                        setSketchGroup(ctx.doc, n, false);
                        loose.push_back(n);
                    }
                ++components;
            }
        }
        if (!groups && !components) return cancelled("No Sketch groups or components selected.");
        ctx.doc.clearSelection();
        std::vector<ObjectId> result;
        for (ObjectId id : loose)
            if (ctx.doc.find(id)) result.push_back(stickToNeighbours(ctx.doc, id));
        std::sort(result.begin(), result.end());
        result.erase(std::unique(result.begin(), result.end()), result.end());
        std::vector<ObjectId> alive;
        for (ObjectId id : result)
            if (ctx.doc.find(id)) alive.push_back(id);
        ctx.doc.setSelection(alive);
        return done("Exploded " + std::to_string(groups + components) + ": plain faces and edges again, joined to what they touch.");
    }
};

// ---------------------------------------------------------------- SketchPaint

int s_paint = 2;  // the colour last chosen (Brick at first, so the first click shows)

class SketchPaintCommand : public Command {
public:
    const char* name() const override { return "SketchPaint"; }
    Step start(CommandContext&, const std::string& args) override
    {
        if (!args.empty()) choose(args);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
            s_paint = m_paint;  // the colour chosen, for the next time
            return m_count ? done() : cancelled();
        }
        if (in.kind == Input::Kind::Text) {
            if (lowered(in.text) == "color" || lowered(in.text) == "colour") {
                m_paint = (m_paint + 1) % int(sketchPalette().size());
                return cont(prompt());
            }
            if (!choose(in.text)) return cont(prompt(), "No such colour; pick one in the palette, or type its name or #RRGGBB.");
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Face || !in.object) return cont(prompt(), "Click a face of a Sketch object.");
        auto m = sketchModelOf(ctx.doc, in.object);
        const int f = m ? m->faceForBrepFace(in.part) : -1;
        if (f < 0) return cont(prompt(), "Click a face of a Sketch object.");
        const unsigned held = ctx.held();
        const ON_Color was = m->faces()[size_t(f)].color;
        // Option (or Cmd): take the face's colour.
        if (held & (CommandContext::HeldOption | CommandContext::HeldCommand)) {
            m_paint = paletteIndex(was);
            return cont(prompt(), "Took " + sketchPalette()[size_t(m_paint)].name + ".");
        }
        const ON_Color c = sketchPalette()[size_t(m_paint)].color;
        int n = 0;
        if (held & CommandContext::HeldShift) {
            // Every face joined to it (through shared edges) of its colour.
            std::set<int> seen{f};
            std::vector<int> todo{f};
            while (!todo.empty()) {
                const int g = todo.back();
                todo.pop_back();
                m->setFaceColor(g, c);
                ++n;
                for (const auto& loop : m->faceLoops(g))
                    for (size_t i = 0; i < loop.size(); ++i) {
                        const int e = m->findEdge(loop[i], loop[(i + 1) % loop.size()]);
                        if (e < 0) continue;
                        for (int h : m->facesOfEdge(e))
                            if (!seen.count(h) && m->faces()[size_t(h)].color == was) seen.insert(h), todo.push_back(h);
                    }
            }
        } else {
            m->setFaceColor(f, c);
            n = 1;
        }
        storeSketch(ctx.doc, in.object, *m);
        m_count += n;
        return cont(prompt(), std::to_string(n) + (n == 1 ? " face painted " : " faces painted ") + sketchPalette()[size_t(m_paint)].name + ".");
    }

private:
    int m_count = 0;
    int m_paint = s_paint;
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Face to paint (Option takes a face's colour; Shift paints every joined face of that colour)";
        p.pickFaces = true;
        p.options = {{"Color", sketchPalette()[size_t(m_paint)].name}};
        return p;
    }
    bool choose(const std::string& text)
    {
        const int i = paletteIndexNamed(text);
        if (i < 0) return false;
        m_paint = i;
        return true;
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SketchMakeGroup", dn::SketchMakeGroupCommand())
DN_COMMAND("SketchEditGroup", dn::SketchEditGroupCommand())
DN_COMMAND("SketchMakeComponent", dn::SketchMakeComponentCommand())
DN_COMMAND("SketchExplode", dn::SketchExplodeCommand())
DN_COMMAND("SketchPaint", dn::SketchPaintCommand())
