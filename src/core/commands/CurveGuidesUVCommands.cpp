// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// AddGuide, RemoveGuide, CreateUVCrv, ApplyCrv, ApplyMesh, ApplyMeshUVN, MoveExtractedIsocurve, HandleCurve,
// PtOffSelected and ExtractLineTypeSegments (batch 19, docs/commands/curve_guides_uv.md).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <optional>
#include <set>

#include "core/Command.h"
#include "core/CurveGuidesUV.h"
#include "core/Document.h"
#include "core/MeshPrimitives.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool isOption(const std::string& typed, const char* option)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(option).rfind(t, 0) == 0;
}

// "Name=value" typed: the value when the name is this option's.
std::optional<std::string> optionValue(const std::string& typed, const char* option)
{
    const auto eq = typed.find('=');
    if (eq == std::string::npos || eq == 0) return std::nullopt;
    if (!isOption(typed.substr(0, eq), option)) return std::nullopt;
    return typed.substr(eq + 1);
}

// "Yes"/"No" (or "On"/"Off") typed after an option's "=": the value, or nothing for other words.
std::optional<bool> yesNo(const std::string& v)
{
    const std::string t = lower(v);
    if (t == "yes" || t == "y" || t == "on" || t == "true") return true;
    if (t == "no" || t == "n" || t == "off" || t == "false") return false;
    return std::nullopt;
}

std::string plural(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::optional<ON_3dPoint> pointOf(CommandContext& ctx, const Input& in)
{
    std::optional<ON_3dPoint> p;
    if ((in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve || in.kind == Input::Kind::Face ||
         in.kind == Input::Kind::Edge) &&
        in.point.IsValid())
        p = in.point;
    else if (in.kind == Input::Kind::Text)
        p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (p) ctx.lastPoint = p;
    return p;
}

std::vector<ObjectId> selectedOf(const CommandContext& ctx, unsigned kinds)
{
    std::vector<ObjectId> out;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && o->geometry && selectKindAllows(kinds, *o->geometry)) out.push_back(id);
    return out;
}

const ON_BrepFace* faceOf(const Document& doc, std::uint64_t id, int face)
{
    const Object* o = doc.find(id);
    const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!b || face < 0 || face >= b->m_F.Count()) return nullptr;
    return &b->m_F[face];
}

Prompt selectPrompt(const char* text, unsigned kinds)
{
    Prompt p;
    p.text = text;
    p.selectObjects = true;
    p.selectKinds = kinds;
    return p;
}

constexpr unsigned kBreps = SelectSurfaces | SelectPolysurfaces;

// ---------------------------------------------------------------- AddGuide

class AddGuideCommand : public Command {
public:
    const char* name() const override { return "AddGuide"; }
    bool recordsUndo() const override { return false; }  // guides are no objects (decided: not undone)
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return m_added ? done(plural(m_added, "guide", "guides") + " added.") : cancelled();
        if (in.kind == Input::Kind::Enter) {
            if (m_start) return cont(prompt(), "Pick the second point of the guide.");
            return m_added ? done(plural(m_added, "guide", "guides") + " added.") : cancelled();
        }
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Pick a point.");
        if (!m_start) {
            m_start = *p;
            return cont(prompt());
        }
        if (p->DistanceTo(*m_start) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "Pick a point away from the first.");
        auto guides = ctx.doc.guides();
        guides.emplace_back(*m_start, *p);
        ctx.doc.setGuides(std::move(guides));
        ++m_added;
        m_start.reset();
        return cont(prompt(), "Guide added.");
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_start || !cursor.IsValid()) return pv;
        pv.markers.push_back(*m_start);
        if (cursor.DistanceTo(*m_start) > 0) {
            const double reach = 1e3 * std::max(1.0, cursor.DistanceTo(*m_start));
            for (auto& pl : guidePolylines(ON_Line(*m_start, cursor), reach)) pv.guides.push_back(pl);
            pv.shapes.push_back({*m_start, cursor});
        }
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_start ? "Second point of the guide (its direction)"
                         : (m_added ? "Start of the next guide. Press Enter when done" : "Start of the guide");
        if (m_start) p.orthoFrom = *m_start;
        return p;
    }
    std::optional<ON_3dPoint> m_start;
    size_t m_added = 0;
};

// ---------------------------------------------------------------- RemoveGuide

class RemoveGuideCommand : public Command {
public:
    const char* name() const override { return "RemoveGuide"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (ctx.doc.guides().empty()) return cancelled("There are no guides.");
        if (isOption(args, "all") && !args.empty()) return removeAll(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter)
            return m_removed ? done(plural(m_removed, "guide", "guides") + " removed.") : cancelled();
        if (in.kind == Input::Kind::Text && isOption(in.text, "all")) return removeAll(ctx);
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Click on a guide, or type All.");
        double dist = 0;
        ON_3dPoint at;
        // Card 39M2d: a typed point (MCP types its points) is not where the mouse is: the guide nearest it, without the
        // mouse's line of sight.
        const bool typed = in.kind == Input::Kind::Text;
        const std::optional<ON_Line> ray = typed ? std::nullopt : ctx.cursorRay;
        const int i = nearestGuide(ctx.doc.guides(), ray, *p, &dist, &at);
        if (i < 0) return cancelled("There are no guides.");
        // Within 20 pixels of the line of sight (any distance when the pixel size is not known: typed, tests).
        if (ray && ctx.pixelSize && dist > 20 * ctx.pixelSize(at)) return cont(prompt(), "No guide there.");
        auto guides = ctx.doc.guides();
        guides.erase(guides.begin() + i);
        ctx.doc.setGuides(std::move(guides));
        ++m_removed;
        if (ctx.doc.guides().empty()) return done(plural(m_removed, "guide", "guides") + " removed.");
        return cont(prompt(), "Guide removed.");
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_removed ? "Guide to remove. Press Enter when done" : "Guide to remove";
        p.options = {{"All", {}}};
        p.wantsRay = true;
        return p;
    }
    Step removeAll(CommandContext& ctx)
    {
        const size_t n = ctx.doc.guides().size() + m_removed;
        ctx.doc.setGuides({});
        return done(plural(n, "guide", "guides") + " removed.");
    }
    size_t m_removed = 0;
};

// ---------------------------------------------------------------- CreateUVCrv

class CreateUVCrvCommand : public Command {
public:
    const char* name() const override { return "CreateUVCrv"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!selectedOf(ctx, kBreps).empty()) return make(ctx);
        ctx.doc.clearSelection();
        return cont(selectPrompt("Select surfaces or polysurfaces to make UV curves of. Press Enter when done", kBreps));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter)
            return cont(selectPrompt("Select surfaces or polysurfaces to make UV curves of. Press Enter when done", kBreps));
        if (selectedOf(ctx, kBreps).empty()) return cancelled("No surfaces selected.");
        return make(ctx);
    }

private:
    Step make(CommandContext& ctx)
    {
        std::vector<ObjectId> made;
        double shift = 0;  // later faces go along +x past the ones before (decided)
        bool first = true;
        double right = 0;
        for (ObjectId id : selectedOf(ctx, kBreps)) {
            const auto* b = ON_Brep::Cast(ctx.doc.find(id)->geometry.get());
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                const ON_Surface* s = b->m_F[fi].SurfaceOf();
                if (!s) continue;
                const ON_Interval U = s->Domain(0);
                if (!first) shift = right + 0.1 * U.Length() - U.Min();
                first = false;
                right = U.Max() + shift;
                for (auto& c : uvCurves(b->m_F[fi], shift))
                    if (ObjectId nid = ctx.doc.add(*c, ctx.doc.currentLayer())) made.push_back(nid);
            }
        }
        if (made.empty()) return cancelled("No UV curves could be made.");
        ctx.doc.setSelection(made);
        return done(plural(made.size(), "UV curve", "UV curves") + " made on the world XY plane.");
    }
};

// ---------------------------------------------------------------- ApplyCrv, ApplyMesh, ApplyMeshUVN

// Select the things to apply, then click the surface.
class ApplyToSurfaceCommand : public Command {
public:
    Step start(CommandContext& ctx, const std::string& args) override
    {
        readArgs(args);
        if (!selectedOf(ctx, kinds()).empty()) {
            m_items = selectedOf(ctx, kinds());
            return cont(surfacePrompt());
        }
        ctx.doc.clearSelection();
        return cont(selectPrompt(selectText(), kinds()));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_items.empty()) {
            if (in.kind == Input::Kind::Text && readOption(in.text)) return cont(selectPrompt(selectText(), kinds()));
            if (in.kind != Input::Kind::Enter) return cont(selectPrompt(selectText(), kinds()));
            m_items = selectedOf(ctx, kinds());
            if (m_items.empty()) return cancelled("Nothing selected.");
            return cont(surfacePrompt());
        }
        if (in.kind == Input::Kind::Text) {
            if (readOption(in.text)) return cont(surfacePrompt());
            return cont(surfacePrompt(), "Click a surface.");
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind != Input::Kind::Face) return cont(surfacePrompt(), "Click a surface.");
        const ON_BrepFace* f = faceOf(ctx.doc, in.object, in.part);
        if (!f || !f->SurfaceOf()) return cont(surfacePrompt(), "That is not a surface.");
        return apply(ctx, *f);
    }

protected:
    virtual unsigned kinds() const = 0;
    virtual const char* selectText() const = 0;
    virtual Step apply(CommandContext& ctx, const ON_BrepFace& f) = 0;
    virtual std::vector<OptionState> options() const { return {}; }
    virtual bool readOption(const std::string&) { return false; }
    void readArgs(const std::string& args)
    {
        size_t at = 0;
        while (at < args.size()) {
            const size_t sp = args.find(' ', at);
            const std::string w = args.substr(at, sp == std::string::npos ? std::string::npos : sp - at);
            if (!w.empty()) readOption(w);
            if (sp == std::string::npos) break;
            at = sp + 1;
        }
    }
    Prompt surfacePrompt() const
    {
        Prompt p;
        p.text = "Surface to apply to";
        p.faceUnderCursor = true;
        p.noSnap = true;
        p.options = options();
        return p;
    }
    std::vector<ObjectId> m_items;
};

class ApplyCrvCommand : public ApplyToSurfaceCommand {
public:
    const char* name() const override { return "ApplyCrv"; }

protected:
    unsigned kinds() const override { return SelectCurves; }
    const char* selectText() const override { return "Select curves to apply (x as u, y as v). Press Enter when done"; }
    Step apply(CommandContext& ctx, const ON_BrepFace& f) override
    {
        std::vector<ObjectId> made;
        size_t clipped = 0, failed = 0;
        std::string why;
        for (ObjectId id : m_items) {
            const auto* c = ON_Curve::Cast(ctx.doc.find(id)->geometry.get());
            if (!c) continue;
            Applied a = applyCurve(*c, *f.SurfaceOf(), ctx.doc.absoluteTolerance());
            if (a.curves.empty()) {
                ++failed, why = a.why;
                continue;
            }
            if (a.clipped) ++clipped;
            for (auto& r : a.curves)
                if (ObjectId nid = ctx.doc.add(*r, ctx.doc.currentLayer())) made.push_back(nid);
        }
        if (made.empty()) return cancelled(why.empty() ? "Nothing could be applied." : why);
        ctx.doc.setSelection(made);
        std::string msg = plural(made.size(), "curve", "curves") + " applied to the surface.";
        if (clipped) msg += " " + plural(clipped, "curve", "curves") + " reached outside its parameters: only the inside applied.";
        if (failed) msg += " " + plural(failed, "curve", "curves") + " left out: " + why;
        return done(msg);
    }
};

class ApplyMeshCommand : public ApplyToSurfaceCommand {
public:
    explicit ApplyMeshCommand(bool uvn) : m_uvn(uvn) {}
    const char* name() const override { return m_uvn ? "ApplyMeshUVN" : "ApplyMesh"; }

protected:
    unsigned kinds() const override { return SelectMeshes; }
    const char* selectText() const override { return "Select meshes to apply. Press Enter when done"; }
    std::vector<OptionState> options() const override
    {
        if (!m_uvn) return {};
        return {{"Height", m_height ? "Yes" : "No"}};
    }
    bool readOption(const std::string& typed) override
    {
        if (!m_uvn) return false;
        if (const auto v = optionValue(typed, "Height")) {
            if (const auto b = yesNo(*v)) m_height = *b;
            return true;
        }
        if (isOption(typed, "Height")) {
            m_height = !m_height;
            return true;
        }
        return false;
    }
    Step apply(CommandContext& ctx, const ON_BrepFace& f) override
    {
        std::vector<ObjectId> made;
        int dropped = 0;
        std::string why;
        for (ObjectId id : m_items) {
            const Object* o = ctx.doc.find(id);
            const auto* m = ON_Mesh::Cast(o->geometry.get());
            if (!m) continue;
            int lost = 0;
            std::unique_ptr<ON_Mesh> r = m_uvn ? applyMeshUVN(*m, *f.SurfaceOf(), m_height, f.m_bRev, &why)
                                               : applyMesh(*m, *f.SurfaceOf(), &lost);
            dropped += lost;
            if (!r) {
                if (!m_uvn) why = "Every face of the mesh lies outside the surface's parameters.";
                continue;
            }
            // Card 58H: the map onto the surface can mirror the mesh (a reversed face, its normal against u x v): a closed
            // mesh keeps its normals' side (out stays out).
            if (r->IsClosed() && m->IsClosed() && (meshSignedVolume(*r) < 0) != (meshSignedVolume(*m) < 0)) r->Flip();
            if (ObjectId nid = ctx.doc.add(*r, o->layer)) made.push_back(nid);
        }
        if (made.empty()) return cancelled(why.empty() ? "Nothing could be applied." : why);
        ctx.doc.setSelection(made);
        std::string msg = plural(made.size(), "mesh", "meshes") + " applied to the surface.";
        if (dropped) msg += " " + plural(size_t(dropped), "face", "faces") + " outside its parameters left out.";
        return done(msg);
    }

private:
    bool m_uvn = false;
    bool m_height = true;
};

// ---------------------------------------------------------------- MoveExtractedIsocurve

class MoveExtractedIsocurveCommand : public Command {
public:
    const char* name() const override { return "MoveExtractedIsocurve"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const auto sel = selectedOf(ctx, SelectCurves);
        ctx.doc.clearSelection();
        if (sel.size() == 1) return take(ctx, sel.front());
        return cont(curvePrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (!m_source) {
            if (in.kind != Input::Kind::Curve || !in.object) return cont(curvePrompt(), "Click an extracted isocurve.");
            return take(ctx, in.object);
        }
        const auto p = pointOf(ctx, in);
        if (!p) return cont(placePrompt(), "Click a place on the surface.");
        const ON_BrepFace* f = faceOf(ctx.doc, m_source->object, m_source->face);
        if (!f) return cancelled("The surface is gone.");
        auto c = isoCurveThrough(*f, m_source->line.dir, *p);
        if (!c) return cont(placePrompt(), "No isocurve there.");
        ctx.doc.replace(m_curve, *c);
        ctx.doc.setSelection({m_curve});
        return done("Isocurve moved.");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_source || !cursor.IsValid()) return pv;
        const ON_BrepFace* f = faceOf(ctx.doc, m_source->object, m_source->face);
        if (!f) return pv;
        if (auto c = isoCurveThrough(*f, m_source->line.dir, cursor)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
        pv.highlight = true;
        pv.quiet = {m_curve};
        return pv;
    }

private:
    Prompt curvePrompt() const
    {
        Prompt p;
        p.text = "Extracted isocurve to move";
        p.pickCurve = true;
        return p;
    }
    Prompt placePrompt() const
    {
        Prompt p;
        p.text = "New place on the surface";
        if (m_source) p.hoverFace = std::make_pair(m_source->object, m_source->face);
        return p;
    }
    Step take(CommandContext& ctx, ObjectId id)
    {
        const Object* o = ctx.doc.find(id);
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return cont(curvePrompt(), "That is not a curve.");
        const auto src = findIsoSource(ctx.doc, *c, 10 * ctx.doc.absoluteTolerance());
        if (!src) return cont(curvePrompt(), "That curve is not an isocurve of any surface.");
        m_source = src;
        m_curve = id;
        return cont(placePrompt());
    }
    std::optional<IsoSource> m_source;
    ObjectId m_curve = 0;
};

// ---------------------------------------------------------------- HandleCurve

class HandleCurveCommand : public Command {
public:
    const char* name() const override { return "HandleCurve"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (lower(args).find("symmetric=no") != std::string::npos) m_symmetric = false;
        if (lower(args).find("close=yes") != std::string::npos) m_closed = true;
        const auto sel = selectedOf(ctx, SelectCurves);
        if (lower(args).find("edit") != std::string::npos || sel.size() == 1) {
            m_edit = true;
            if (sel.size() == 1) return takeCurve(ctx, sel.front());
            ctx.doc.clearSelection();
            return cont(prompt());
        }
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_edit && m_editing) return done("Handles changed.");
            return cancelled();
        }
        if (in.kind == Input::Kind::Text && !parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return option(ctx, in.text);
        return m_edit ? editInput(ctx, in) : drawInput(ctx, in);
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        std::shared_ptr<ON_NurbsCurve> c;
        if (m_edit) {
            if (!m_editing) return pv;
            c = std::make_shared<ON_NurbsCurve>(*m_editing);
            if (m_anchor >= 0 && cursor.IsValid()) setHandle(*c, m_anchor, cursor, m_symmetric);
        } else {
            auto anchors = m_anchors;
            if (cursor.IsValid()) {
                if (m_wantHandle) anchors.back().handle = cursor;
                else anchors.push_back({cursor, std::nullopt});
            }
            if (auto made = handleCurve(anchors, m_closed && anchors.size() >= 3)) c = std::move(made);
            for (const auto& a : anchors) {
                pv.markers.push_back(a.anchor);
                if (a.handle) pv.guides.push_back({a.anchor + (a.anchor - *a.handle), a.anchor, *a.handle});
            }
        }
        if (c) {
            if (m_edit)
                for (auto& l : handleLines(*c)) pv.guides.push_back(l);
            if (m_edit)
                for (const ON_3dPoint& p : anchorsOf(*c)) pv.markers.push_back(p);
            pv.curves.push_back(c);
            pv.highlight = m_edit;
            if (m_edit) pv.quiet = {m_curve};
        }
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_edit) {
            if (!m_editing) {
                p.text = "Curve to edit the handles of";
                p.pickCurve = true;
            } else if (m_anchor < 0) {
                p.text = "Anchor to change. Press Enter when done";
                p.wantsRay = true;
            } else {
                p.text = "New handle point";
                p.orthoFrom = anchorPoint(m_anchor);
            }
            p.options = {{"Symmetric", m_symmetric ? "Yes" : "No"}};
            return p;
        }
        if (m_wantHandle) {
            p.text = "Handle direction. Press Enter for a sharp corner";
            p.orthoFrom = m_anchors.back().anchor;
        } else if (m_anchors.empty()) {
            p.text = "Start of the curve";
        } else {
            p.text = m_anchors.size() >= 2 ? "Next anchor. Press Enter when done" : "Next anchor";
        }
        p.options = {{"Close", m_closed ? "Yes" : "No"}, {"Edit", {}}};
        if (!m_anchors.empty()) p.options.push_back({"Undo", {}});
        return p;
    }
    ON_3dPoint anchorPoint(int k) const
    {
        ON_3dPoint p = ON_3dPoint::UnsetPoint;
        if (m_editing) m_editing->GetCV(3 * k, p);
        return p;
    }
    Step option(CommandContext& ctx, const std::string& t)
    {
        if (const auto v = optionValue(t, "Symmetric")) {
            if (const auto b = yesNo(*v)) m_symmetric = *b;
            return cont(prompt());
        }
        if (isOption(t, "Symmetric")) {
            m_symmetric = !m_symmetric;
            return cont(prompt());
        }
        if (!m_edit) {
            if (const auto v = optionValue(t, "Close")) {
                if (const auto b = yesNo(*v)) m_closed = *b;
                return cont(prompt());
            }
            if (isOption(t, "Close")) {
                m_closed = !m_closed;
                return cont(prompt());
            }
            if (isOption(t, "Edit")) {
                m_edit = true;
                m_anchors.clear();
                m_wantHandle = false;
                return cont(prompt());
            }
            if (isOption(t, "Undo") && !m_anchors.empty()) {
                if (m_wantHandle) m_wantHandle = false, m_anchors.pop_back();
                else if (m_anchors.back().handle) m_anchors.back().handle.reset(), m_wantHandle = true;
                else m_anchors.pop_back();
                return cont(prompt());
            }
        }
        (void)ctx;
        return cont(prompt(), "Unknown option.");
    }
    Step drawInput(CommandContext& ctx, const Input& in)
    {
        if (in.kind == Input::Kind::Enter) {
            if (m_wantHandle) {
                m_wantHandle = false;  // a sharp corner
                return cont(prompt());
            }
            return finish(ctx);
        }
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Pick a point.");
        if (m_wantHandle) {
            if (p->DistanceTo(m_anchors.back().anchor) > ctx.doc.absoluteTolerance()) m_anchors.back().handle = *p;
            m_wantHandle = false;
            return cont(prompt());
        }
        m_anchors.push_back({*p, std::nullopt});
        m_wantHandle = true;
        return cont(prompt());
    }
    Step finish(CommandContext& ctx)
    {
        const bool closed = m_closed && m_anchors.size() >= 3;
        auto c = handleCurve(m_anchors, closed);
        if (!c) return m_anchors.empty() ? cancelled() : cancelled("A handle curve needs two anchors at least.");
        const ObjectId id = ctx.doc.add(*c, ctx.doc.currentLayer());
        if (!id) return cancelled("The curve could not be made.");
        ctx.doc.setSelection({id});
        return done("Handle curve made (" + plural(m_anchors.size(), "anchor", "anchors") + ").");
    }
    Step takeCurve(CommandContext& ctx, ObjectId id)
    {
        const Object* o = ctx.doc.find(id);
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return cont(prompt(), "That is not a curve.");
        std::string why;
        auto b = bezierSpans(*c, &why);
        if (!b) {
            ctx.doc.clearSelection();
            return cont(prompt(), why);
        }
        m_editing = std::move(b);
        m_curve = id;
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step editInput(CommandContext& ctx, const Input& in)
    {
        if (!m_editing) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            if (in.kind != Input::Kind::Curve || !in.object) return cont(prompt(), "Click a curve.");
            return takeCurve(ctx, in.object);
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_anchor >= 0) {
                m_anchor = -1;
                return cont(prompt());
            }
            return done(m_changed ? "Handles changed." : "");
        }
        const auto p = pointOf(ctx, in);
        if (!p) return cont(prompt(), "Pick a point.");
        if (m_anchor < 0) {
            const auto anchors = anchorsOf(*m_editing);
            int best = -1;
            double bestD = ON_DBL_MAX;
            for (size_t i = 0; i < anchors.size(); ++i) {
                double d = anchors[i].DistanceTo(*p);
                if (ctx.cursorRay && ctx.cursorRay->Length() > 0) {
                    ON_3dVector r = ctx.cursorRay->to - ctx.cursorRay->from;
                    r.Unitize();
                    const ON_3dVector w = anchors[i] - ctx.cursorRay->from;
                    d = (w - (w * r) * r).Length();
                }
                if (d < bestD) bestD = d, best = int(i);
            }
            if (best < 0) return cont(prompt(), "The curve has no anchors.");
            m_anchor = best;
            return cont(prompt());
        }
        if (!setHandle(*m_editing, m_anchor, *p, m_symmetric)) return cont(prompt(), "Pick a point away from the anchor.");
        ctx.doc.replace(m_curve, *m_editing);
        m_changed = true;
        m_anchor = -1;
        return cont(prompt(), "Handle changed.");
    }

    // Drawing
    std::vector<HandleAnchor> m_anchors;
    bool m_wantHandle = false;
    bool m_closed = false;
    // Editing
    bool m_edit = false;
    std::unique_ptr<ON_NurbsCurve> m_editing;
    ObjectId m_curve = 0;
    int m_anchor = -1;
    bool m_symmetric = true;
    bool m_changed = false;
};

// ---------------------------------------------------------------- PtOffSelected

class PtOffSelectedCommand : public Command {
public:
    const char* name() const override { return "PtOffSelected"; }
    bool recordsUndo() const override { return false; }  // showing points changes no geometry
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!targets(ctx).empty()) return turnOff(ctx);
        return cont(selectPrompt("Select objects to turn the control points off. Press Enter when done", SelectAnyKind));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter)
            return cont(selectPrompt("Select objects to turn the control points off. Press Enter when done", SelectAnyKind));
        if (targets(ctx).empty()) return cancelled("Nothing selected has its control points on.");
        return turnOff(ctx);
    }

private:
    static std::set<ObjectId> targets(const CommandContext& ctx)
    {
        std::set<ObjectId> out;
        for (ObjectId id : ctx.doc.selected())
            if (ctx.doc.pointsOn(id)) out.insert(id);
        for (const auto& [id, pts] : ctx.doc.selectedPoints())
            if (!pts.empty()) out.insert(id);
        return out;
    }
    Step turnOff(CommandContext& ctx)
    {
        const auto ids = targets(ctx);
        for (ObjectId id : ids) ctx.doc.setPointsOn(id, false);
        return done("Control points off for " + plural(ids.size(), "object", "objects") + ".");
    }
};

// ---------------------------------------------------------------- ExtractLineTypeSegments

class ExtractLineTypeSegmentsCommand : public Command {
public:
    const char* name() const override { return "ExtractLineTypeSegments"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (lower(args).find("deleteinput=yes") != std::string::npos) m_delete = true;
        if (!selectedOf(ctx, SelectCurves).empty()) return make(ctx);
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            if (const auto v = optionValue(in.text, "DeleteInput")) {
                if (const auto b = yesNo(*v)) m_delete = *b;
            } else if (isOption(in.text, "DeleteInput")) {
                m_delete = !m_delete;
            }
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (selectedOf(ctx, SelectCurves).empty()) return cancelled("No curves selected.");
        return make(ctx);
    }

private:
    Prompt prompt() const
    {
        Prompt p = selectPrompt("Select curves with a dashed linetype. Press Enter when done", SelectCurves);
        p.options = {{"DeleteInput", m_delete ? "Yes" : "No"}};
        return p;
    }
    Step make(CommandContext& ctx)
    {
        const double scale = ctx.doc.named().linetypeScale > 0 ? ctx.doc.named().linetypeScale : 1.0;
        std::vector<ObjectId> made;
        size_t solid = 0, used = 0;
        const int continuous = ctx.doc.linetypeIndex(L"Continuous");
        for (ObjectId id : selectedOf(ctx, SelectCurves)) {
            const Object* o = ctx.doc.find(id);
            const auto* c = ON_Curve::Cast(o->geometry.get());
            const ON_Linetype* lt = ctx.doc.effectiveLinetype(*o);
            if (!c || !lt) {
                ++solid;
                continue;
            }
            const ON_Linetype pattern(*lt);  // the table may grow while adding
            Dashes d = linetypeDashes(*c, pattern, scale);
            if (d.curves.empty() && d.dots.empty()) {
                ++solid;
                continue;
            }
            const int layer = o->layer;
            const ON_Color color = o->color;
            for (const auto& piece : d.curves)
                if (ObjectId nid = ctx.doc.add(*piece, layer)) {
                    ctx.doc.setObjectLinetype(nid, continuous);
                    ctx.doc.setObjectColor(nid, color);
                    made.push_back(nid);
                }
            for (const ON_3dPoint& p : d.dots)
                if (ObjectId nid = ctx.doc.add(ON_Point(p), layer)) {
                    ctx.doc.setObjectColor(nid, color);
                    made.push_back(nid);
                }
            ++used;
            if (m_delete) ctx.doc.remove(id);
        }
        if (made.empty()) return cancelled("The curves are drawn with continuous lines: no dashes to extract.");
        ctx.doc.setSelection(made);
        std::string msg = plural(made.size(), "segment", "segments") + " extracted from " + plural(used, "curve", "curves") + ".";
        if (solid) msg += " " + plural(solid, "curve", "curves") + " with continuous lines left out.";
        return done(msg);
    }
    bool m_delete = false;
};

}  // namespace

}  // namespace dn

DN_COMMAND("AddGuide", dn::AddGuideCommand())
DN_COMMAND("RemoveGuide", dn::RemoveGuideCommand())
DN_COMMAND("CreateUVCrv", dn::CreateUVCrvCommand())
DN_COMMAND("ApplyCrv", dn::ApplyCrvCommand())
DN_COMMAND("ApplyMesh", dn::ApplyMeshCommand(false))
DN_COMMAND("ApplyMeshUVN", dn::ApplyMeshCommand(true))
DN_COMMAND("MoveExtractedIsocurve", dn::MoveExtractedIsocurveCommand())
DN_COMMAND("HandleCurve", dn::HandleCurveCommand())
DN_COMMAND("PtOffSelected", dn::PtOffSelectedCommand())
DN_COMMAND("ExtractLineTypeSegments", dn::ExtractLineTypeSegmentsCommand())
