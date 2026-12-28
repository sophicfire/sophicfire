// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DimCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/PointInput.h"

namespace dn {

namespace {
std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// How a placement's line stands out from the points: the direction away from them, and how far off it lies.
struct Away {
    ON_3dVector dir = ON_3dVector::UnsetVector;
    double base = 0;  // the points' reach that way, along dir
    double off = 0;
};
Away awayOf(const DimPlacement& at, const ON_3dPoint& p1, const ON_3dPoint& p2)
{
    Away out;
    const ON_3dPoint a = at.plane.ClosestPointTo(p1), b = at.plane.ClosestPointTo(p2);
    DimKind kind = at.kind;
    if (kind == DimKind::Auto) kind = autoDirection(at.plane, a, b, at.linePoint);
    ON_3dVector n = kind == DimKind::Horizontal ? at.plane.yaxis
                    : kind == DimKind::Vertical ? at.plane.xaxis
                                                : ON_CrossProduct(at.plane.zaxis, b - a);
    if (!n.Unitize()) return out;
    const double s1 = ON_3dVector(a) * n, s2 = ON_3dVector(b) * n, l = ON_3dVector(at.linePoint) * n;
    const double lo = std::min(s1, s2), hi = std::max(s1, s2);
    const bool plus = l >= (lo + hi) / 2;
    out.dir = plus ? n : -n;
    out.base = plus ? hi : -lo;
    out.off = (plus ? l : -l) - out.base;
    return out;
}
}  // namespace

Step DimCommand::start(CommandContext& ctx, const std::string& args)
{
    const std::string a = lower(args);
    if (a.find("horizontal") != std::string::npos) m_kind = DimKind::Horizontal;
    else if (a.find("vertical") != std::string::npos) m_kind = DimKind::Vertical;
    m_continue = a.find("continue") != std::string::npos;
    m_plane = ctx.cplane;
    return cont();
}

DimCursor DimCommand::cursorOf(const CommandContext& ctx, const ON_3dPoint& p, bool typed)
{
    DimCursor c;
    c.point = p;
    if (!typed && ctx.cursorRay && ctx.cursorLook) {  // the mouse, in the viewport it is in
        c.ray = ctx.cursorRay;
        c.look = ctx.cursorLook;
        c.exact = ctx.cursorSnapped;
        c.loose = ctx.cursorLoose;
        c.parallel = ctx.cursorParallel;
    } else if (ctx.cameraNow) {  // typed: the active viewport's view
        ON_3dPoint eye = ON_3dPoint::UnsetPoint, target = ON_3dPoint::UnsetPoint;
        ctx.cameraNow(eye, target);
        ON_3dVector look = target - eye;
        if (eye.IsValid() && target.IsValid() && look.Unitize()) c.look = look;
    }
    return c;
}

DimPlacement DimCommand::placementAt(const DimCursor& at) const
{
    if (m_choose) return placeDimension(m_kind, m_mode, m_plane, m_p1, m_p2, at, m_faces, m_tol);
    DimPlacement as;
    as.plane = m_plane;
    as.kind = m_kind;
    as.linePoint = at.point;
    return as;
}

// Points one above the other, in the construction plane's own terms (a view straight onto it).
bool DimCommand::height() const
{
    return !m_choose && m_p2.IsValid() && m_kind != DimKind::Horizontal && m_kind != DimKind::Vertical && isHeight(m_plane, m_p1, m_p2);
}

Prompt DimCommand::prompt() const
{
    Prompt p;
    p.wantsRay = true;  // the mouse ray and the view, for the plane the dimension lies in
    p.rayEnough = m_choose && (m_stage == Stage::Line || m_stage == Stage::Next);
    switch (m_stage) {
    case Stage::First: p.text = "First dimension point"; break;
    case Stage::Second: p.text = "Second dimension point"; p.orthoFrom = m_p1; break;
    case Stage::Line:
        if (m_choose) {
            p.text = "Dimension line location, or distance from the points";
            // Tab: the other plane (a width: standing up like a wall, or lying flat). A height only stands.
            DimCursor none;
            none.look = m_look;
            const DimPlacement as = placementAt(none);
            if (!as.height) {
                p.options.push_back({"Plane", dimPlaneModeName(m_mode), {"Auto", "Flat", "Upright"}, OptionState::Kind::Choice});
                // Auto follows the cursor: the other one than shown.
                const bool upright = m_mode == DimPlaneMode::Auto && m_shown ? m_shown->upright : as.upright;
                p.tabTyped = upright ? "Plane=Flat" : "Plane=Upright";
            }
        } else if (height()) {
            // Ortho measures on the ground from the foot of the points; a number is the distance out from them.
            p.text = "Dimension line location, or distance from the points";
            p.orthoFrom = m_plane.ClosestPointTo(m_p1);
        } else {
            p.text = "Dimension line location";
        }
        break;
    case Stage::Next: p.text = "Next dimension point. Press Enter when done"; p.orthoFrom = m_p2; break;
    }
    return p;
}

std::unique_ptr<ON_DimLinear> DimCommand::dimWith(const DimCursor& at) const
{
    if (m_stage == Stage::Line)
        return m_choose ? makePlacedDimension(placementAt(at), m_p1, m_p2) : makeLinearDimension(m_kind, m_plane, m_p1, m_p2, at.point);
    if (m_stage != Stage::Next) return nullptr;
    ON_3dPoint from = m_p2, p = at.point;
    if (m_choose) {  // on in the plane the first one took
        if (at.ray && !at.exact)
            if (const ON_3dPoint hit = rayOnPlane(at, m_plane); hit.IsValid()) p = hit;
        from = m_plane.ClosestPointTo(from), p = m_plane.ClosestPointTo(p);
    }
    // On from the last point, the line where the last one's was.
    if (m_made == DimKind::Aligned) {
        ON_3dVector along = m_plane.ClosestPointTo(p) - m_plane.ClosestPointTo(from);
        if (!along.Unitize()) return nullptr;
        const ON_3dVector left = ON_CrossProduct(m_plane.zaxis, along);
        return makeLinearDimension(DimKind::Aligned, m_plane, from, p, m_plane.ClosestPointTo(from) + m_offset * left);
    }
    return makeLinearDimension(m_made, m_plane, from, p, m_linePoint);
}

Step DimCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
        if (m_count > 0) return {Step::State::Done, {}, {}};
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Line && m_choose && in.kind == Input::Kind::Text) {
        const std::string t = lower(in.text);
        if (t.rfind("plane=", 0) == 0) {
            const std::string v = t.substr(6);
            for (DimPlaneMode m : {DimPlaneMode::Auto, DimPlaneMode::Flat, DimPlaneMode::Upright})
                if (!v.empty() && lower(dimPlaneModeName(m)).rfind(v, 0) == 0) return m_mode = m, m_shown.reset(), cont();
            return cont("Plane is Auto, Flat or Upright.");
        }
    }
    std::optional<ON_3dPoint> p;
    const bool typed = in.kind != Input::Kind::Point;
    std::optional<DimPlacement> given;  // a distance typed: the placement as last shown, that far out
    if (in.kind == Input::Kind::Point) p = in.point;
    else if (in.kind == Input::Kind::Text) {
        // A number is how far out the dimension stands (the way the cursor last showed, else its own way).
        if (m_stage == Stage::Line && (m_choose || height()))
            if (const auto n = parseNumber(in.text)) {
                if (!(*n > 0)) return cont("The distance must be more than 0.");
                if (m_choose) {
                    given = m_shown ? *m_shown : placementAt(cursorOf(ctx, m_p1, true));
                    const Away away = awayOf(*given, m_p1, m_p2);
                    if (!away.dir.IsValid()) return cont("These points make no length to dimension.");
                    given->linePoint = given->linePoint + (*n - away.off) * away.dir;
                    p = given->linePoint;
                } else {
                    const ON_3dVector side = m_heightSide.IsValid() ? m_heightSide : heightSide(m_plane, m_p1, m_p2, m_p1);
                    p = m_p1 + *n * side;
                }
            }
        if (!p) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    }
    if (!p) return cont("Pick a point, or type one.");
    ctx.lastPoint = p;
    const double tol = ctx.doc.absoluteTolerance();
    const DimCursor at = cursorOf(ctx, *p, typed);
    switch (m_stage) {
    case Stage::First:
        m_plane = ctx.cplane;
        m_p1 = *p;
        m_stage = Stage::Second;
        return cont();
    case Stage::Second:
        m_choose = choosesDimPlane(m_plane, at.look);
        m_look = at.look;
        m_tol = tol;
        // Apart in the plane, or one above the other (a height: Dim and DimAligned stand it upright; Vertical too in a
        // view that shows heights).
        if (p->DistanceTo(m_p1) <= tol ||
            (m_plane.ClosestPointTo(*p).DistanceTo(m_plane.ClosestPointTo(m_p1)) <= tol &&
             (m_kind == DimKind::Horizontal || (m_kind == DimKind::Vertical && !m_choose))))
            return cont("The two points must differ.");
        m_p2 = *p;
        if (m_choose) m_faces = uprightFacesAt(ctx.doc, m_plane.zaxis, m_p1, m_p2);
        m_stage = Stage::Line;
        return cont();
    case Stage::Line:
    case Stage::Next: {
        const DimPlacement as = given ? *given : m_stage == Stage::Line ? placementAt(at) : DimPlacement{};
        auto d = given ? makePlacedDimension(as, m_p1, m_p2) : dimWith(at);
        if (!d) return cont("These points make no length to dimension.");
        if (m_stage == Stage::Line) {
            // What Continue goes on with: the plane, the kind taken and where the line lies (a height goes on as heights).
            if (m_choose) {
                m_plane = as.plane;
                m_made = as.kind == DimKind::Auto ? autoDirection(m_plane, m_p1, m_p2, as.linePoint) : as.kind;
            } else {
                m_made = height() ? DimKind::Auto : m_kind == DimKind::Auto ? autoDirection(m_plane, m_p1, m_p2, *p) : m_kind;
            }
            m_linePoint = m_plane.ClosestPointTo(as.linePoint);
            ON_3dVector along = m_plane.ClosestPointTo(m_p2) - m_plane.ClosestPointTo(m_p1);
            along.Unitize();
            m_offset = (m_linePoint - m_plane.ClosestPointTo(m_p1)) * ON_CrossProduct(m_plane.zaxis, along);
        } else {
            m_p1 = m_p2;
            m_p2 = *p;
        }
        if (ObjectId id = ctx.doc.add(*d)) {
            ++m_count;
            ctx.doc.clearSelection();
            ctx.doc.setSelection({id});
        }
        if (!m_continue) return {Step::State::Done, {}, {}};
        m_stage = Stage::Next;
        return cont();
    }
    }
    return cont();
}

Preview DimCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage == Stage::First || !cursor.IsValid()) return pv;
    pv.markers.push_back(m_stage == Stage::Next ? m_p2 : m_p1);
    if (m_stage == Stage::Second) {
        pv.guides.push_back({m_p1, cursor});
        return pv;
    }
    const DimCursor at = cursorOf(ctx, cursor, false);
    auto d = dimWith(at);
    if (!d) return pv;
    const DimDrawing dr = dimensionDrawing(*d, defaultDimStyle());
    for (const auto& l : dr.lines) pv.shapes.push_back(l);
    for (const auto& a : dr.arrows) pv.shapes.push_back({a[0], a[1], a[2], a[0]});
    pv.readout = dr.text;
    if (m_stage == Stage::Line && (m_choose || height())) {
        // How far out it stands, and which way (kept for a distance typed in).
        double off = 0;
        if (m_choose) {
            m_shown = placementAt(at);
            off = awayOf(*m_shown, m_p1, m_p2).off;
        } else {
            m_heightSide = heightSide(m_plane, m_p1, m_p2, cursor);
            off = (cursor - m_p1) * m_heightSide;
        }
        char buf[64];
        std::snprintf(buf, sizeof buf, "%s   off %.2f", dr.text.c_str(), off);
        pv.readout = buf;
    }
    return pv;
}

}  // namespace dn
