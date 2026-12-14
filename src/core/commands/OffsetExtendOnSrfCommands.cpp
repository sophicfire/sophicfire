// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// OffsetCrvOnSrf and ExtendCrvOnSrf (docs/commands/offset_extend_on_srf.md).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>

#include "core/Command.h"
#include "core/CrvOnSrf.h"
#include "core/Document.h"
#include "core/PointInput.h"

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

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string number(double x)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", x);
    return buf;
}

const char* kNotOn = "The curve is not on the surface (it strays farther than the tolerance): use Pull first.";

// The curve picked (a curve object, or a surface's edge) and the face picked, shared by both commands.
struct CurveAndFace {
    ObjectId curveObject = 0;
    int edge = -1;  // the edge of curveObject, or -1 for a curve object
    std::shared_ptr<ON_Curve> curve;
    ON_3dPoint clicked = ON_3dPoint::UnsetPoint;
    ObjectId faceObject = 0;
    int face = -1;

    // Takes a picked curve or edge; false when the input is not one.
    bool takeCurve(const Document& doc, const Input& in, bool edges)
    {
        const Object* o = in.object ? doc.find(ObjectId(in.object)) : nullptr;
        if (!o) return false;
        if (in.kind == Input::Kind::Curve) {
            const auto* c = ON_Curve::Cast(o->geometry.get());
            if (!c) return false;
            curve.reset(c->DuplicateCurve());
            edge = -1;
        } else if (edges && in.kind == Input::Kind::Edge) {
            const auto* b = ON_Brep::Cast(o->geometry.get());
            if (!b || in.part < 0 || in.part >= b->m_E.Count()) return false;
            curve.reset(b->m_E[in.part].DuplicateCurve());
            edge = in.part;
        } else {
            return false;
        }
        curveObject = ObjectId(in.object);
        clicked = in.point;
        return bool(curve);
    }
    bool takeFace(const Document& doc, const Input& in)
    {
        const Object* o = in.kind == Input::Kind::Face && in.object ? doc.find(ObjectId(in.object)) : nullptr;
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b || in.part < 0 || in.part >= b->m_F.Count()) return false;
        faceObject = ObjectId(in.object), face = in.part;
        return true;
    }
    const ON_Surface* surface(const Document& doc) const
    {
        const Object* o = doc.find(faceObject);
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        return b && face >= 0 && face < b->m_F.Count() ? &b->m_F[face] : nullptr;
    }
};

// ---- OffsetCrvOnSrf: a curve on a surface moved across it by a distance measured along the surface.

class OffsetCrvOnSrfCommand : public Command {
public:
    const char* name() const override { return "OffsetCrvOnSrf"; }

    Step start(CommandContext&, const std::string&) override
    {
        m_opt = remembered();  // remembered when it is done (Esc keeps the last ones)
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        switch (m_stage) {
        case Stage::Curve:
            if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
            if (!m_pick.takeCurve(ctx.doc, in, true)) return cont(prompt(), "Click a curve, or an edge of a surface.");
            m_stage = Stage::Surface;
            return cont(prompt());
        case Stage::Surface: {
            if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
            if (!m_pick.takeFace(ctx.doc, in)) return cont(prompt(), "Click the surface the curve lies on.");
            const ON_Surface* s = m_pick.surface(ctx.doc);
            if (curveOffSurface(*m_pick.curve, *s) > ctx.doc.absoluteTolerance()) return {Step::State::Cancelled, {}, kNotOn};
            m_stage = Stage::Distance;
            return cont(prompt());
        }
        case Stage::Distance: break;
        }
        const ON_Surface* s = m_pick.surface(ctx.doc);
        if (!s) return {Step::State::Cancelled, {}, "The surface is gone."};
        switch (in.kind) {
        case Input::Kind::Enter: return make(ctx, *s, m_opt.distance);
        case Input::Kind::Text:
            if (isOption(in.text, "throughpoint")) {
                m_through = !m_through;
                return cont(prompt());
            }
            if (isOption(in.text, "bothsides")) {
                m_opt.bothSides = !m_opt.bothSides;
                return cont(prompt());
            }
            if (isOption(in.text, "flipdirection")) {
                m_flip = !m_flip;
                return cont(prompt());
            }
            if (!m_through)
                if (auto d = parseNumber(in.text)) {
                    if (!(*d > 0)) return cont(prompt(), "The distance must be more than 0.");
                    m_opt.distance = *d;
                    return make(ctx, *s, *d);
                }
            if (m_through)
                if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return through(ctx, *s, *p);
            return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        case Input::Kind::Point:
        case Input::Kind::Face:
            if (m_through) return through(ctx, *s, in.point);
            return cont(prompt(), "Type the distance, or choose ThroughPoint to click where it goes.");
        default: return cont(prompt());
        }
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_stage != Stage::Distance) return pv;
        const ON_Surface* s = m_pick.surface(ctx.doc);
        ON_3dPoint at;
        ON_3dVector dir;
        if (!s || !offsetSideAt(*m_pick.curve, *s, at, dir)) return pv;
        if (m_opt.bothSides) {
            pv.arrows.push_back({at, dir});
            pv.arrows.push_back({at, -dir});
        } else {
            pv.arrows.push_back({at, m_flip ? -dir : dir});
        }
        return pv;
    }

private:
    struct Options {
        double distance = 1;
        bool bothSides = false;
    };
    static Options& remembered()
    {
        static Options o;
        return o;
    }
    enum class Stage { Curve, Surface, Distance };

    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Curve:
            p.text = "Select a curve on a surface, or a surface edge, to offset";
            p.pickCurve = true;
            p.pickEdges = true;
            break;
        case Stage::Surface:
            p.text = "Select the surface it lies on";
            p.pickFaces = true;
            break;
        case Stage::Distance:
            p.text = m_through ? "Point on the surface to offset through" : "Offset distance <" + number(m_opt.distance) + ">";
            if (m_through) p.hoverFace = std::make_pair(std::uint64_t(m_pick.faceObject), m_pick.face);
            p.options = {{"ThroughPoint", m_through ? "Yes" : "No"},
                         {"BothSides", m_opt.bothSides ? "Yes" : "No"},
                         {"FlipDirection", {}}};
            break;
        }
        return p;
    }

    Step through(CommandContext& ctx, const ON_Surface& s, const ON_3dPoint& p)
    {
        const double d = offsetDistanceThrough(*m_pick.curve, s, p);
        if (!std::isfinite(d) || std::abs(d) <= ctx.doc.absoluteTolerance())
            return cont(prompt(), "That point is on the curve: pick a point beside it.");
        m_flip = d < 0;
        return make(ctx, s, std::abs(d));
    }

    Step make(CommandContext& ctx, const ON_Surface& s, double distance)
    {
        const double tol = ctx.doc.absoluteTolerance();
        std::vector<double> sides;
        if (m_opt.bothSides) sides = {distance, -distance};
        else sides = {m_flip ? -distance : distance};
        std::vector<ObjectId> ids;
        bool clipped = false;
        std::string why;
        for (double d : sides) {
            OffsetOnSurface r = offsetCurveOnSurface(*m_pick.curve, s, d, tol);
            clipped = clipped || r.clipped;
            if (r.curves.empty() && why.empty()) why = r.why;
            for (const auto& c : r.curves)
                if (ObjectId id = ctx.doc.add(*c, ctx.doc.currentLayer())) ids.push_back(id);
        }
        if (ids.empty())
            return {Step::State::Cancelled, {}, why.empty() ? "The offset runs off the surface everywhere: nothing made." : why};
        ctx.doc.setSelection(ids);
        m_opt.distance = distance;
        remembered() = m_opt;
        std::string msg = count(ids.size(), "curve", "curves") + " offset " + number(distance) + " along the surface.";
        if (clipped) msg += " Parts that would run off the surface's edge were left out.";
        return {Step::State::Done, {}, msg};
    }

    Stage m_stage = Stage::Curve;
    Options m_opt;
    CurveAndFace m_pick;
    bool m_through = false;
    bool m_flip = false;
};

// ---- ExtendCrvOnSrf: a curve on a surface continued along it to the surface's edge.

class ExtendCrvOnSrfCommand : public Command {
public:
    const char* name() const override { return "ExtendCrvOnSrf"; }

    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (!m_pick.curve) {
            if (!m_pick.takeCurve(ctx.doc, in, false)) return cont(prompt(), "Click a curve near the end to extend.");
            return cont(prompt());
        }
        if (!m_pick.takeFace(ctx.doc, in)) return cont(prompt(), "Click the surface the curve lies on.");
        const ON_Surface* s = m_pick.surface(ctx.doc);
        const double tol = ctx.doc.absoluteTolerance();
        const ON_Curve& c = *m_pick.curve;
        if (curveOffSurface(c, *s) > tol) return {Step::State::Cancelled, {}, kNotOn};
        // The end nearer the click (a curve picked without a point: its end).
        const bool atStart = m_pick.clicked.IsValid() &&
                             m_pick.clicked.DistanceTo(c.PointAtStart()) < m_pick.clicked.DistanceTo(c.PointAtEnd());
        std::string why;
        auto r = extendCurveOnSurface(c, *s, atStart, tol, why);
        if (!r) return {Step::State::Cancelled, {}, why};
        if (!ctx.doc.replace(m_pick.curveObject, *r)) return {Step::State::Cancelled, {}, "The extended curve came out invalid."};
        ctx.doc.setSelection({m_pick.curveObject});
        return {Step::State::Done, {}, std::string("Curve extended along the surface to its edge at its ") + (atStart ? "start." : "end.")};
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (!m_pick.curve) {
            p.text = "Select a curve on a surface, near the end to extend";
            p.pickCurve = true;
        } else {
            p.text = "Select the surface it lies on";
            p.pickFaces = true;
        }
        return p;
    }

    CurveAndFace m_pick;
};

}  // namespace

}  // namespace dn

DN_COMMAND("OffsetCrvOnSrf", dn::OffsetCrvOnSrfCommand())
DN_COMMAND("ExtendCrvOnSrf", dn::ExtendCrvOnSrfCommand())
