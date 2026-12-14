// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "QueryCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "core/Describe.h"
#include "core/Document.h"
#include "core/PointInput.h"
#include "core/SplitIso.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

constexpr size_t kMaxObjects = 200;

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled() { return {Step::State::Cancelled, {}, {}}; }

std::string fmt(double v, const char* f)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, f, std::fabs(v) < 1e-12 ? 0.0 : v);
    return buf;
}
std::string xyz(double x, double y, double z) { return fmt(x, "%.3f") + ", " + fmt(y, "%.3f") + ", " + fmt(z, "%.3f"); }
std::string g6(double v) { return fmt(v, "%.6g"); }

bool sameAsWorld(const ON_Plane& p)
{
    const double e = 1e-12;
    return p.origin.DistanceTo(ON_3dPoint::Origin) <= e && (p.xaxis - ON_3dVector::XAxis).Length() <= e &&
           (p.yaxis - ON_3dVector::YAxis).Length() <= e;
}

Prompt facePrompt(const char* text)
{
    Prompt p;
    p.text = text;
    p.faceUnderCursor = true;
    return p;
}

// The face's surface and the (u, v) of its point nearest `at`.
const ON_Surface* surfaceAt(const Document& doc, ObjectId id, int face, const ON_3dPoint& at, double& u, double& v)
{
    const Object* o = doc.find(id);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!b || face < 0 || face >= b->m_F.Count()) return nullptr;
    const ON_Surface* s = b->m_F[face].SurfaceOf();
    if (!s) return nullptr;
    nearestOnSurface(*s, at, u, v);
    return s;
}

}  // namespace

// ---------------------------------------------------------------- What

Step WhatCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return describe(ctx);
    Prompt p;
    p.text = "Select objects to describe. Press Enter when done";
    p.selectObjects = true;
    return cont(p);
}

Step WhatCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return cancelled();
    if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? cancelled() : describe(ctx);
    return start(ctx, {});
}

Step WhatCommand::describe(CommandContext& ctx)
{
    std::string text;
    size_t n = 0;
    const auto& sel = ctx.doc.selected();
    for (ObjectId id : sel) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        if (n == kMaxObjects) {
            text += "... and " + std::to_string(sel.size() - n) + " more objects.\n";
            break;
        }
        if (!text.empty()) text += "\n";
        text += describeObject(ctx.doc, *o);
        ++n;
    }
    const std::string said = (sel.size() == 1 ? std::string("1 object") : std::to_string(sel.size()) + " objects") + " described.";
    if (ctx.showText && ctx.windows()) {  // card 39M2c: through MCP / scripts the text goes in the reply
        ctx.showText("What", text);
        return done(said);
    }
    return done(said + "\n" + text);
}

// ---------------------------------------------------------------- List

namespace {

constexpr size_t kMaxLines = 20000;

// openNURBS's own account of the geometry, cut after kMaxLines lines.
std::string dumpOf(const ON_Geometry& g)
{
    ON_wString ws;
    ON_TextLog log(ws);
    g.Dump(log);
    const ON_String s(ws);
    std::string text = s.Array() ? s.Array() : "";
    size_t lines = 0, at = 0;
    while (at < text.size()) {
        const size_t nl = text.find('\n', at);
        if (nl == std::string::npos) break;
        if (++lines == kMaxLines) {
            size_t more = 0;
            for (size_t i = nl + 1; i < text.size(); ++i) more += text[i] == '\n';
            return text.substr(0, nl + 1) + "(" + std::to_string(more) + " more lines, too long to show)\n";
        }
        at = nl + 1;
    }
    return text;
}

}  // namespace

Step ListCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return list(ctx);
    Prompt p;
    p.text = "Select objects to list. Press Enter when done";
    p.selectObjects = true;
    return cont(p);
}

Step ListCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return cancelled();
    if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? cancelled() : list(ctx);
    return start(ctx, {});
}

Step ListCommand::list(CommandContext& ctx)
{
    std::string text;
    size_t n = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        if (!text.empty()) text += "\n";
        text += "Object " + std::to_string(id);
        if (o->layer >= 0 && o->layer < int(ctx.doc.layers().size())) text += ", layer \"" + ctx.doc.layers()[size_t(o->layer)].name + "\"";
        if (!o->name.empty()) text += ", name \"" + o->name + "\"";
        text += "\n" + dumpOf(*o->geometry);
        ++n;
    }
    const std::string said = (n == 1 ? std::string("1 object") : std::to_string(n) + " objects") + " listed.";
    if (ctx.showText && ctx.windows()) {  // card 39M2c
        ctx.showText("List", text);
        return done(said);
    }
    return done(said + "\n" + text);
}

// ---------------------------------------------------------------- PointsFromUV

namespace {
bool& normalizedUV()  // remembered while the program runs (docs/commands/list_points_from_uv.md, item 3)
{
    static bool n = true;
    return n;
}
}  // namespace

Prompt PointsFromUVCommand::prompt() const
{
    if (!m_object) return facePrompt("Surface to put points on");
    Prompt p;
    p.text = normalizedUV() ? "U and V (0 to 1). Press Enter when done" : "U and V. Press Enter when done";
    p.options = {{"Normalized", normalizedUV() ? "Yes" : "No"}};
    return p;
}

Step PointsFromUVCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step PointsFromUVCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return m_added ? done({}) : cancelled();
    if (in.kind == Input::Kind::Enter) return m_added ? done(std::to_string(m_added) + (m_added == 1 ? " point added." : " points added.")) : cancelled();
    if (!m_object) {
        const Object* o = in.kind == Input::Kind::Face ? ctx.doc.find(in.object) : nullptr;
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b || in.part < 0 || in.part >= b->m_F.Count()) return cont(prompt(), "Click a surface.");
        m_object = in.object;
        m_face = in.part;
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Text) return cont(prompt());
    std::string t = in.text;
    for (char& c : t) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (t == "normalized" || t == "n") {
        normalizedUV() = !normalizedUV();
        return cont(prompt());
    }
    // "0.5,0.5" or "0.5 0.5".
    for (char& c : t) if (c == ',') c = ' ';
    std::istringstream in2(t);
    double a = 0, b = 0;
    if (!(in2 >> a >> b)) return cont(prompt(), "Type U and V, for example 0.5,0.5.");
    const Object* o = ctx.doc.find(m_object);
    const ON_Brep* br = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!br || m_face >= br->m_F.Count()) return cancelled();
    const ON_BrepFace& f = br->m_F[m_face];
    const ON_Surface* s = f.SurfaceOf();
    const ON_Interval du = s->Domain(0), dv = s->Domain(1);
    const double eps = 1e-12;
    if (normalizedUV()) {
        if (a < -eps || a > 1 + eps) return cont(prompt(), "U must be from 0 to 1.");
        if (b < -eps || b > 1 + eps) return cont(prompt(), "V must be from 0 to 1.");
        a = du.ParameterAt(std::clamp(a, 0.0, 1.0));
        b = dv.ParameterAt(std::clamp(b, 0.0, 1.0));
    } else {
        const double eu = eps * std::max(1.0, du.Length()), ev = eps * std::max(1.0, dv.Length());
        if (a < du.Min() - eu || a > du.Max() + eu) return cont(prompt(), "U must be from " + g6(du.Min()) + " to " + g6(du.Max()) + ".");
        if (b < dv.Min() - ev || b > dv.Max() + ev) return cont(prompt(), "V must be from " + g6(dv.Min()) + " to " + g6(dv.Max()) + ".");
        a = std::clamp(a, du.Min(), du.Max());
        b = std::clamp(b, dv.Min(), dv.Max());
    }
    const ON_3dPoint p = s->PointAt(a, b);
    const ObjectId id = ctx.doc.add(ON_Point(p));
    if (!id) return cont(prompt(), "The point could not be added.");
    ++m_added;
    std::vector<ObjectId> sel = m_added == 1 ? std::vector<ObjectId>{} : ctx.doc.selected();
    sel.push_back(id);
    ctx.doc.setSelection(sel);
    std::string msg = "Point at " + xyz(p.x, p.y, p.z) + ".";
    if (!insideTrims(f, a, b)) msg += " The point is in a trimmed-away part of the face.";
    return cont(prompt(), msg);
}

// ---------------------------------------------------------------- EvaluatePt

Step EvaluatePtCommand::start(CommandContext&, const std::string&)
{
    Prompt p;
    p.text = "Point to evaluate";
    return cont(p);
}

Step EvaluatePtCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p || !p->IsValid()) return start(ctx, {});
    std::string msg = "World: " + xyz(p->x, p->y, p->z);
    const ON_Plane& c = ctx.cplane;
    if (!sameAsWorld(c)) {
        const ON_3dVector d = *p - c.origin;
        msg += "   CPlane: " + xyz(d * c.xaxis, d * c.yaxis, d * c.zaxis);
    }
    return done(msg);
}

// ---------------------------------------------------------------- EvaluateUVPt

Step EvaluateUVPtCommand::start(CommandContext&, const std::string&) { return cont(facePrompt("Point on a surface to evaluate")); }

Step EvaluateUVPtCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
    if (in.kind != Input::Kind::Face) return cont(facePrompt("Point on a surface to evaluate"), "Click a point on a surface.");
    double u = 0, v = 0;
    const ON_Surface* s = surfaceAt(ctx.doc, in.object, in.part, in.point, u, v);
    if (!s) return cont(facePrompt("Point on a surface to evaluate"), "Click a point on a surface.");
    const ON_3dPoint p = s->PointAt(u, v);
    return done("u = " + g6(u) + "  v = " + g6(v) + "  (normalized: " + fmt(s->Domain(0).NormalizedParameterAt(u), "%.2f") + ", " +
                fmt(s->Domain(1).NormalizedParameterAt(v), "%.2f") + ")   Point: " + xyz(p.x, p.y, p.z));
}

Preview EvaluateUVPtCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!ctx.faceUnderCursor || !cursor.IsValid()) return pv;
    double u = 0, v = 0;
    const ON_Surface* s = surfaceAt(ctx.doc, ctx.faceUnderCursor->first, ctx.faceUnderCursor->second, cursor, u, v);
    if (!s) return pv;
    // The two isocurves through the point, and its (u, v) in the status bar.
    for (int dir = 0; dir < 2; ++dir)
        if (ON_Curve* iso = s->IsoCurve(dir, dir == 0 ? v : u)) pv.marks.push_back({{std::shared_ptr<const ON_Curve>(iso)}, {}, ON_Color(31, 111, 235), 1.4f});
    pv.markers.push_back(s->PointAt(u, v));
    pv.readout = "u " + g6(u) + "  v " + g6(v);
    return pv;
}

// ---------------------------------------------------------------- Domain

Step DomainCommand::start(CommandContext&, const std::string&)
{
    Prompt p;
    p.text = "Curve or surface";
    p.curveUnderCursor = true;
    p.faceUnderCursor = true;
    return cont(p);
}

Step DomainCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
    const Object* o = ctx.doc.find(in.object);
    if (o && (in.kind == Input::Kind::Edge || in.kind == Input::Kind::Curve)) {
        const ON_Curve* c = nullptr;
        if (in.kind == Input::Kind::Curve || in.part < 0) c = ON_Curve::Cast(o->geometry.get());
        else if (const auto* b = ON_Brep::Cast(o->geometry.get()); b && in.part < b->m_E.Count()) c = &b->m_E[in.part];
        if (c) {
            const ON_Interval d = c->Domain();
            return done("Domain: " + g6(d[0]) + " to " + g6(d[1]) + (in.part >= 0 && in.kind == Input::Kind::Edge ? "  (edge)" : "  (curve)"));
        }
    }
    if (o && in.kind == Input::Kind::Face)
        if (const auto* b = ON_Brep::Cast(o->geometry.get()); b && in.part >= 0 && in.part < b->m_F.Count()) {
            const ON_Surface* s = b->m_F[in.part].SurfaceOf();
            const ON_Interval du = s->Domain(0), dv = s->Domain(1);
            return done("U domain: " + g6(du[0]) + " to " + g6(du[1]) + "   V domain: " + g6(dv[0]) + " to " + g6(dv[1]));
        }
    return start(ctx, {});
}

}  // namespace dn
