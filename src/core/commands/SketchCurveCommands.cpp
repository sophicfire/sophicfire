// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch, SketchOnSurface, SketchOnPolygonMesh: freehand curves dragged in a viewport (docs/commands/sketch_curve.md,
// batch 19). Not the Sketch menu's push-pull tools (SketchCommands.cpp and the other Sketch*Commands.cpp files).
//
// The drags come as TerrainSculpt's brush does (Prompt::brushDrag: Input::Kind::Drag, part 0 press, 1 move, 2
// release), with the mouse ray and the size of a screen pixel in the context. A release pauses; a press again goes on
// with the same curve; Enter (or a release back at the start, AutoClose) makes it.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>

#include "core/Command.h"
#include "core/CrvOnSrf.h"
#include "core/Document.h"
#include "core/Meshing.h"
#include "core/SketchCurve.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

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

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

enum class Target { Plane, Surface, Mesh };

class SketchCommand : public Command {
public:
    SketchCommand(Target t, const char* name) : m_target(t), m_name(name) {}
    const char* name() const override { return m_name; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        // The toolbar's "Sketch, on surface" and "Sketch, on mesh" run Sketch with these words.
        const std::string a = lower(args);
        if (a.find("surface") != std::string::npos) m_target = Target::Surface;
        else if (a.find("mesh") != std::string::npos) m_target = Target::Mesh;
        const auto sel = ctx.doc.selected();
        if (sel.size() == 1) {
            const Object* o = ctx.doc.find(sel[0]);
            const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
            if (m_target == Target::Surface && b && b->m_F.Count() == 1) m_object = sel[0], m_face = 0;
            if (m_target == Target::Mesh && o && ON_Mesh::Cast(o->geometry.get())) m_object = sel[0];
            if (m_object) ctx.doc.clearSelection();
        }
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (m_target != Target::Plane && !m_object) return pickTarget(ctx, in);
        if (m_target != Target::Plane && !targetAlive(ctx)) return {Step::State::Cancelled, {}, "The object to draw on is gone."};
        switch (in.kind) {
        case Input::Kind::Drag: return drag(ctx, in);
        case Input::Kind::Enter: return make(ctx, false);
        case Input::Kind::Text: return typed(ctx, in.text);
        default: return cont(prompt(), "Drag to draw.");
        }
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        for (const auto& s : m_strokes) {
            if (s.size() >= 2) pv.shapes.push_back(s);
        }
        // The gaps between strokes, as the curve will bridge them.
        for (size_t i = 1; i < m_strokes.size(); ++i)
            if (!m_strokes[i - 1].empty() && !m_strokes[i].empty())
                pv.guides.push_back({m_strokes[i - 1].back(), m_strokes[i].front()});
        if (!m_strokes.empty() && !m_strokes.front().empty()) pv.markers.push_back(m_strokes.front().front());
        return pv;
    }

private:
    // ---- the object drawn on

    const ON_BrepFace* face(const CommandContext& ctx) const
    {
        const Object* o = ctx.doc.find(m_object);
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        return b && m_face >= 0 && m_face < b->m_F.Count() ? &b->m_F[m_face] : nullptr;
    }
    const ON_Mesh* mesh(const CommandContext& ctx) const
    {
        const Object* o = ctx.doc.find(m_object);
        return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
    }
    bool targetAlive(const CommandContext& ctx) const
    {
        return m_target == Target::Surface ? face(ctx) != nullptr : mesh(ctx) != nullptr;
    }

    Step pickTarget(CommandContext& ctx, const Input& in)
    {
        if (m_target == Target::Surface) {
            if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
            const Object* o = in.kind == Input::Kind::Face && in.object ? ctx.doc.find(ObjectId(in.object)) : nullptr;
            const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
            if (!b || in.part < 0 || in.part >= b->m_F.Count()) return cont(prompt(), "Click a surface, or a face of a polysurface.");
            m_object = ObjectId(in.object), m_face = in.part;
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select a mesh in a viewport, then press Enter.");
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && ON_Mesh::Cast(o->geometry.get())) {
                m_object = id;
                break;
            }
        if (!m_object) return {Step::State::Cancelled, {}, {}};
        ctx.doc.clearSelection();
        return cont(prompt());
    }

    // ---- the strokes

    // Where the drag is on what is drawn on; false when it misses it.
    bool sample(CommandContext& ctx, const Input& in, ON_3dPoint& p, ON_2dPoint& uv)
    {
        switch (m_target) {
        case Target::Plane:
            p = ctx.cursorRay ? sketchPlanePoint(ctx.cplane, *ctx.cursorRay) : in.point;
            break;
        case Target::Surface: {
            const ON_BrepFace* f = face(ctx);
            if (!f) return false;
            if (ctx.cursorRay) {
                if (!m_faceMesh) {
                    const Object* o = ctx.doc.find(m_object);
                    const auto* b = ON_Brep::Cast(o->geometry.get());
                    std::unique_ptr<ON_Brep> one(b->DuplicateFace(m_face, false));
                    m_faceMesh = std::make_unique<DisplayMesh>(one ? meshBrep(*one, displaySettings(*one)) : DisplayMesh{});
                }
                const auto h = rayHitFace(*f, *m_faceMesh, *ctx.cursorRay);
                if (!h) return false;
                uv = h->uv, p = h->point;
            } else {
                if (!in.point.IsValid()) return false;
                double u = 0, v = 0;
                nearestOnSurface(*f, in.point, u, v);
                uv = ON_2dPoint(u, v), p = f->PointAt(u, v);
            }
            break;
        }
        case Target::Mesh: {
            const ON_Mesh* m = mesh(ctx);
            if (!m) return false;
            if (ctx.cursorRay) {
                const auto h = rayHitMesh(*m, *ctx.cursorRay);
                if (!h) return false;
                p = *h;
            } else {
                if (!in.point.IsValid()) return false;
                const MeshNearest n = nearestOnMesh(*m, in.point);
                if (n.face < 0) return false;
                p = n.point;
            }
            break;
        }
        }
        if (!p.IsValid()) return false;
        if (ctx.pixelSize)
            if (const double px = ctx.pixelSize(p); px > 0 && std::isfinite(px)) m_pixel = px;
        return true;
    }

    void add(const ON_3dPoint& p, const ON_2dPoint& uv, bool newStroke)
    {
        if (newStroke || m_strokes.empty()) m_strokes.emplace_back(), m_uvStrokes.emplace_back();
        auto& s = m_strokes.back();
        // Points closer than half a pixel (or a quarter of the fit tolerance) add nothing.
        const double step = m_pixel > 0 ? 0.5 * m_pixel : 0.25 * m_fitTolOr(0);
        if (!s.empty() && p.DistanceTo(s.back()) < step) return;
        s.push_back(p);
        m_uvStrokes.back().push_back(uv);
    }

    Step drag(CommandContext& ctx, const Input& in)
    {
        ON_3dPoint p;
        ON_2dPoint uv(0, 0);
        const bool hit = sample(ctx, in, p, uv);
        if (in.part == 0) {
            m_pressed = true;
            m_drawing = hit;
            if (hit) add(p, uv, true);
            return cont(prompt(), hit || m_target == Target::Plane ? std::string() : std::string(missText()));
        }
        if (!m_pressed) return cont(prompt());
        if (hit) {
            add(p, uv, !m_drawing);  // dragged back onto the object: a stroke of its own (joined on)
            m_drawing = true;
        } else {
            m_drawing = false;  // off the object: that part does not count
        }
        if (in.part != 2) return cont(prompt());
        m_pressed = false, m_drawing = false;
        if (m_autoClose && sketchShouldClose(allPoints(), closeDistance())) return make(ctx, true);
        return cont(prompt());
    }

    const char* missText() const
    {
        return m_target == Target::Surface ? "Start the stroke on the surface." : "Start the stroke on the mesh.";
    }

    std::vector<ON_3dPoint> allPoints() const
    {
        std::vector<ON_3dPoint> all;
        for (const auto& s : m_strokes) all.insert(all.end(), s.begin(), s.end());
        return all;
    }
    std::vector<ON_2dPoint> allUv() const
    {
        std::vector<ON_2dPoint> all;
        for (const auto& s : m_uvStrokes) all.insert(all.end(), s.begin(), s.end());
        return all;
    }

    double strokeSize() const
    {
        ON_BoundingBox bb;
        for (const auto& s : m_strokes)
            for (const auto& p : s) bb.Set(p, true);
        return bb.IsValid() ? bb.Diagonal().Length() : 0.0;
    }
    // Fit tolerance: typed, or two screen pixels, or (no screen) ten times the file's tolerance.
    double m_fitTolOr(double docTol) const
    {
        if (m_fitTol > 0) return m_fitTol;
        if (m_pixel > 0) return 2 * m_pixel;
        return docTol > 0 ? 10 * docTol : 0.01;
    }
    // Close: within ten pixels of the start (no screen: 2 % of the stroke's size).
    double closeDistance() const { return m_pixel > 0 ? 10 * m_pixel : 0.02 * strokeSize(); }

    Step typed(CommandContext& ctx, const std::string& text)
    {
        if (m_askTol) {
            m_askTol = false;
            return setTol(text);
        }
        const auto eq = text.find('=');
        const std::string word = eq == std::string::npos ? text : text.substr(0, eq);
        const std::string value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        if (isOption(word, "AutoClose")) {
            if (value.empty()) m_autoClose = !m_autoClose;
            else m_autoClose = isOption(value, "Yes") || isOption(value, "True") || value == "1";
            return cont(prompt());
        }
        if (isOption(word, "FitTolerance")) {
            if (value.empty()) {
                m_askTol = true;
                Prompt p = prompt();
                p.text = "Fit tolerance (Auto: two screen pixels)";
                p.options = {{"Auto", {}}};
                return cont(p);
            }
            return setTol(value);
        }
        if (m_target == Target::Mesh && isOption(word, "Output")) {
            if (value.empty()) m_polyline = !m_polyline;
            else m_polyline = isOption(value, "Polyline");
            return cont(prompt());
        }
        if (isOption(word, "Undo")) {
            if (!m_strokes.empty()) m_strokes.pop_back(), m_uvStrokes.pop_back();
            return cont(prompt());
        }
        (void)ctx;
        return cont(prompt(), "Unknown input: \"" + text + "\"");
    }

    Step setTol(const std::string& text)
    {
        if (isOption(text, "Auto")) {
            m_fitTol = 0;
            return cont(prompt());
        }
        char* end = nullptr;
        const double v = std::strtod(text.c_str(), &end);
        if (end == text.c_str() || !(v > 0)) return cont(prompt(), "The fit tolerance is a number above 0, or Auto.");
        m_fitTol = v;
        return cont(prompt());
    }

    Prompt prompt() const
    {
        Prompt p;
        if (m_target == Target::Surface && !m_object) {
            p.text = "Select a surface to sketch on";
            p.pickFaces = true;
            return p;
        }
        if (m_target == Target::Mesh && !m_object) {
            p.text = "Select a mesh to sketch on. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectMeshes;
            return p;
        }
        const char* on = m_target == Target::Surface ? " on the surface" : m_target == Target::Mesh ? " on the mesh" : "";
        p.text = m_strokes.empty() ? std::string("Drag to sketch") + on
                                   : std::string("Drag to go on sketching") + on + ". Press Enter when done";
        p.brushDrag = true;
        p.wantsRay = true;  // the hover's ray and pixel size too (MainWindowSketch.cpp, sketchCursor)
        if (m_target == Target::Surface) p.hoverFace = std::make_pair(std::uint64_t(m_object), m_face);
        p.options = {{"AutoClose", m_autoClose ? "Yes" : "No"}, {"FitTolerance", m_fitTol > 0 ? num(m_fitTol) : "Auto"}};
        if (m_target == Target::Mesh) p.options.push_back({"Output", m_polyline ? "Polyline" : "Curve"});
        if (!m_strokes.empty()) p.options.push_back({"Undo", {}});
        return p;
    }

    Step make(CommandContext& ctx, bool closedByRelease)
    {
        const std::vector<ON_3dPoint> all = allPoints();
        if (all.size() < 2) return {Step::State::Cancelled, {}, all.empty() ? "" : "Drag to draw; a click alone makes nothing."};
        const double docTol = ctx.doc.absoluteTolerance();
        const double fitTol = m_fitTolOr(docTol);
        const bool closed = closedByRelease || (m_autoClose && sketchShouldClose(all, closeDistance()));
        std::unique_ptr<ON_Curve> c;
        switch (m_target) {
        case Target::Plane: c = fitSketch(all, closed, fitTol); break;
        case Target::Surface:
            if (const ON_BrepFace* f = face(ctx)) c = sketchOnSurface(*f, all, allUv(), closed, fitTol, docTol);
            break;
        case Target::Mesh:
            if (const ON_Mesh* m = mesh(ctx)) {
                std::vector<ON_3dPoint> pulled = pullStrokeToMesh(*m, all, std::max(4 * fitTol, docTol));
                if (m_polyline) {
                    if (closed && pulled.size() >= 3) pulled.push_back(pulled.front());
                    ON_3dPointArray arr;
                    for (const auto& q : pulled) arr.Append(q);
                    if (arr.Count() >= 2) c = std::make_unique<ON_PolylineCurve>(arr);
                } else {
                    c = fitSketch(pulled, closed, fitTol);
                }
            }
            break;
        }
        double length = 0;  // along 64 samples
        if (c) for (int i = 1; i <= 64; ++i) length += c->PointAt(c->Domain().ParameterAt(i / 64.0)).DistanceTo(c->PointAt(c->Domain().ParameterAt((i - 1) / 64.0)));
        if (!c || !c->IsValid() || length <= docTol)
            return {Step::State::Cancelled, {}, "The stroke is too short to make a curve."};
        const ObjectId id = ctx.doc.add(*c, ctx.doc.currentLayer());
        if (!id) return {Step::State::Cancelled, {}, "The curve came out invalid; nothing was made."};
        ctx.doc.setSelection({id});
        std::string msg = "Sketched a ";
        msg += closed ? "closed " : "";
        if (const auto* n = ON_NurbsCurve::Cast(c.get())) msg += "curve with " + std::to_string(n->CVCount() - (n->IsPeriodic() ? n->Degree() : 0)) + " control points";
        else msg += "polyline";
        msg += m_target == Target::Surface ? " on the surface." : m_target == Target::Mesh ? " on the mesh." : ".";
        return {Step::State::Done, {}, msg};
    }

    Target m_target;
    const char* m_name;
    ObjectId m_object = 0;
    int m_face = -1;
    std::unique_ptr<DisplayMesh> m_faceMesh;
    std::vector<std::vector<ON_3dPoint>> m_strokes;
    std::vector<std::vector<ON_2dPoint>> m_uvStrokes;
    bool m_pressed = false, m_drawing = false;
    bool m_autoClose = true, m_polyline = false, m_askTol = false;
    double m_fitTol = 0;  // 0: Auto
    double m_pixel = 0;   // a screen pixel at the stroke (model units), 0 when not known
};

}  // namespace

}  // namespace dn

DN_COMMAND("Sketch", dn::SketchCommand(dn::Target::Plane, "Sketch"))
DN_COMMAND("SketchOnSurface", dn::SketchCommand(dn::Target::Surface, "SketchOnSurface"))
DN_COMMAND("SketchOnPolygonMesh", dn::SketchCommand(dn::Target::Mesh, "SketchOnPolygonMesh"))
