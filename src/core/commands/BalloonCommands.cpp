// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Balloon modelling (batch 18, docs/commands/balloon.md): BalloonTube, BalloonBreak, BalloonJoin and Inflate. The
// geometry is in core/Balloon and core/Inflate; here are the prompts and options.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <set>

#include "core/Balloon.h"
#include "core/Command.h"
#include "core/History.h"
#include "core/Inflate.h"
#include "core/PointInput.h"
#include "core/SubD.h"

namespace dn {

namespace {

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool starts(const std::string& word, const std::string& typed) { return !typed.empty() && lower(word).rfind(lower(typed), 0) == 0; }
std::pair<std::string, std::string> split(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}
std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}
std::string yesNo(bool b) { return b ? "Yes" : "No"; }
std::optional<bool> yesNoOf(const std::string& v)
{
    if (starts("Yes", v) || v == "1" || starts("On", v) || starts("True", v)) return true;
    if (starts("No", v) || v == "0" || starts("Off", v) || starts("False", v)) return false;
    return std::nullopt;
}
std::string count(long n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

// A balloon tube's id for an object picked: the tube itself, or the tube made from a picked centerline.
ObjectId tubeFor(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry) return 0;
    if (const auto info = balloonInfo(*o->geometry); info && !info->sphere) return id;
    if (ON_Curve::Cast(o->geometry.get())) return balloonTubeOf(doc, id);
    return 0;
}

// The tube's mark with its centerline's points as the centerline now is.
std::optional<BalloonInfo> currentInfo(const Document& doc, ObjectId tube)
{
    auto info = balloonCurrentInfo(doc, tube);
    if (!info || info->sphere) return std::nullopt;
    return info;
}

// The tube and its centerline taken out (BalloonBreak, BalloonJoin replace them).
void removeTube(Document& doc, ObjectId tube)
{
    const ObjectId c = balloonCenterlineOf(doc, tube);
    doc.remove(tube);
    if (c) doc.remove(c);
}

// The new tube (and centerline) dressed as the old one: layer, colour.
void dressLike(Document& doc, const BalloonAdded& a, const Object& like)
{
    for (ObjectId id : {a.curve, a.tube}) {
        if (!id) continue;
        if (like.color != ON_Color::UnsetColor) doc.setObjectColor(id, like.color);
    }
}

// Whether the window's mouse ray is the one through this point (it passes within a dozen pixels of it): a ray left
// from an earlier move is not used.
bool rayThrough(const CommandContext& ctx, const ON_3dPoint& p)
{
    if (!ctx.cursorRay || !p.IsValid()) return false;
    double t = 0;
    if (!ctx.cursorRay->ClosestPointTo(p, &t)) return false;
    const double px = ctx.pixelSize ? ctx.pixelSize(p) : 0;
    const double tol = px > 0 ? 12 * px : 1e-3 * std::max(1.0, p.DistanceTo(ctx.cursorRay->from));
    return ctx.cursorRay->PointAt(t).DistanceTo(p) <= tol;
}

const char* planeName(int p) { return p == 1 ? "XY" : p == 2 ? "XZ" : p == 3 ? "YZ" : "CPlane"; }

}  // namespace

// ---------------------------------------------------------------- BalloonTube

class BalloonTubeCommand : public Command {
public:
    const char* name() const override { return "BalloonTube"; }

    Step start(CommandContext& ctx, const std::string& args) override { m_o = balloonSettings(); return saved(started(ctx, args)); }
    Step input(CommandContext& ctx, const Input& in) override { return saved(handled(ctx, in)); }

    Step started(CommandContext& ctx, const std::string& args)
    {
        m_cplane = ctx.cplane;
        for (std::string w : splitWords(args)) {
            std::string why;
            auto [k, v] = split(w);
            if (!v.empty()) set(k, v, why);
        }
        return cont(prompt());
    }

    Step handled(CommandContext& ctx, const Input& in)
    {
        m_cplane = ctx.cplane;
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (m_stage == Stage::RebuildSelect || m_stage == Stage::CurveSelect) {
            if (in.kind == Input::Kind::Text) return option(ctx, in.text);
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            return m_stage == Stage::RebuildSelect ? rebuild(ctx) : fromCurves(ctx);
        }
        if (m_stage == Stage::Value) {
            if (in.kind == Input::Kind::Enter) {
                m_stage = m_back;
                return cont(prompt());
            }
            if (in.kind != Input::Kind::Text) return cont(prompt());
            std::string why;
            m_stage = m_back;
            if (!set(m_pending, in.text, why)) return cont(prompt(), why);
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return finish(ctx);
        if (in.kind == Input::Kind::Text) {
            if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
                m_pts.push_back(*p);
                ctx.lastPoint = *p;
                return cont(prompt());
            }
            return option(ctx, in.text);
        }
        if (in.kind == Input::Kind::Point && in.point.IsValid()) {
            const auto p = drawPoint(ctx, in.point);
            m_pts.push_back(p.first);
            ctx.lastPoint = p.first;
            return cont(prompt(), p.second ? "On a balloon." : "");
        }
        return cont(prompt());
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage != Stage::Points) return pv;
        std::vector<ON_3dPoint> pts = m_pts;
        if (cursor.IsValid()) {
            const auto p = drawPoint(ctx, cursor);
            pts.push_back(p.first);
            if (p.second) pv.dots.push_back(p.first);
        }
        pv.markers = m_pts;
        const bool closed = m_o.closed && pts.size() >= 3;
        if (pts.size() >= 2)
            if (auto c = balloonCenterline(pts, closed, m_o.kind)) {
                for (const auto& image : imagesOf(pts, closed))
                    if (auto other = balloonCenterline(image, closed, m_o.kind)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(other.release()));
                pv.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
            }
        // The tube's outline at each point: a circle across the line.
        const BalloonPath path = balloonPath(pts, closed);
        for (const ON_3dPoint& p : pts) {
            ON_3dVector t = pts.size() >= 2 ? path.tangentAt(path.nearest(p)) : ON_3dVector(drawPlane(ctx).zaxis);
            if (!t.Unitize()) t = ON_3dVector::ZAxis;
            ON_3dVector from;
            from.PerpendicularTo(t);
            from.Unitize();
            pv.guides.push_back(circleGuide(p, t, from, m_o.radius));
        }
        pv.readout = "R " + num(m_o.radius);
        return pv;
    }

private:
    enum class Stage { Points, Value, RebuildSelect, CurveSelect };

    static std::vector<std::string> splitWords(const std::string& s)
    {
        std::vector<std::string> out;
        std::string w;
        for (char c : s) {
            if (std::isspace(static_cast<unsigned char>(c))) {
                if (!w.empty()) out.push_back(w), w.clear();
            } else w += c;
        }
        if (!w.empty()) out.push_back(w);
        return out;
    }

    ON_Plane drawPlane(const CommandContext& ctx) const
    {
        ON_Plane p = m_o.plane == 1 ? ON_xy_plane : m_o.plane == 2 ? ON_zx_plane : m_o.plane == 3 ? ON_yz_plane : ctx.cplane;
        if (m_o.plane == 2) p = ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis);
        p.origin += m_o.offset * p.zaxis;
        p.UpdateEquation();
        return p;
    }

    // Where a clicked point goes: on a balloon (SnapToBalloons, by the mouse ray), else on the drawing plane (along the
    // mouse ray, or straight onto it). The second: whether it is on a balloon.
    std::pair<ON_3dPoint, bool> drawPoint(const CommandContext& ctx, const ON_3dPoint& clicked) const
    {
        if (m_o.snap && rayThrough(ctx, clicked))
            if (const auto hit = balloonRayHit(ctx.doc, *ctx.cursorRay, m_o.snapOffset)) return {hit->point, true};
        if (m_o.plane == 0 && m_o.offset == 0) return {clicked, false};  // the construction plane (and object snaps) as given
        const ON_Plane pl = drawPlane(ctx);
        if (rayThrough(ctx, clicked)) {
            double t = 0;
            if (ON_Intersect(*ctx.cursorRay, pl, &t)) return {ctx.cursorRay->PointAt(t), false};
        }
        return {pl.ClosestPointTo(clicked), false};
    }

    Prompt prompt() const
    {
        Prompt p;
        if (m_stage == Stage::Value) {
            p.text = m_pending + " <" + valueOf(m_pending) + ">";
            if (m_pending == "Curve") p.options = {{"CatmullRom", ""}, {"Centripetal", ""}, {"Chordal", ""}};
            if (m_pending == "Plane") p.options = {{"CPlane", ""}, {"XY", ""}, {"XZ", ""}, {"YZ", ""}};
            if (m_pending == "Output") p.options = {{"SubD", ""}, {"NURBS", ""}};
            return p;
        }
        if (m_stage == Stage::CurveSelect) {
            p.text = "Select curves to make balloon tubes along (TweenCurves' curves ...). Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectCurves;
            p.options = {{"Radius", valueOf("Radius")}, {"Curve", valueOf("Curve")}, {"Output", valueOf("Output")}};
            return p;
        }
        if (m_stage == Stage::RebuildSelect) {
            p.text = "Select balloon tubes (or their centerlines) to rebuild. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectSubD | SelectPolysurfaces | SelectCurves;
            p.options = {{"PointCount", std::to_string(m_o.rebuild)}};
            return p;
        }
        p.text = m_pts.empty() ? "Start of the balloon tube" : "Next point. Press Enter when done";
        p.wantsRay = true;
        p.options = {{"Radius", valueOf("Radius")},   {"Curve", valueOf("Curve")},
                     {"Plane", valueOf("Plane")},     {"Offset", valueOf("Offset")},
                     {"SnapToBalloons", valueOf("SnapToBalloons")}, {"SnapOffset", valueOf("SnapOffset")},
                     {"Closed", valueOf("Closed")},   {"Symmetry", valueOf("Symmetry")},
                     {"Output", valueOf("Output")}};
        if (!m_pts.empty()) p.options.push_back({"Undo", ""});
        else p.options.push_back({"Rebuild", ""}), p.options.push_back({"FromCurves", ""});
        return p;
    }

    std::string valueOf(const std::string& o) const
    {
        if (o == "Radius") return num(m_o.radius);
        if (o == "Curve") return balloonCurveName(m_o.kind);
        if (o == "Plane") return planeName(m_o.plane);
        if (o == "Offset") return num(m_o.offset);
        if (o == "SnapToBalloons") return yesNo(m_o.snap);
        if (o == "SnapOffset") return num(m_o.snapOffset);
        if (o == "Closed") return yesNo(m_o.closed);
        if (o == "Output") return m_o.nurbs ? "NURBS" : "SubD";
        if (o == "Symmetry") return balloonSymmetryName(m_o.symmetry);
        if (o == "PointCount") return std::to_string(m_o.rebuild);
        return {};
    }

    // The mirror images of a tube's points (Symmetry), without those it is itself.
    std::vector<std::vector<ON_3dPoint>> imagesOf(const std::vector<ON_3dPoint>& pts, bool closed) const
    {
        std::vector<std::vector<ON_3dPoint>> all{pts};
        const double tol = 0.01 * m_o.radius;
        for (const ON_Xform& x : balloonSymmetryImages(m_o.symmetry, balloonSettings().center)) {
            const bool there = std::any_of(all.begin(), all.end(), [&](const auto& have) { return !balloonImageOrder(pts, x, have, closed, tol).empty(); });
            if (there) continue;
            all.push_back(pts);
            for (ON_3dPoint& p : all.back()) p = x * p;
        }
        all.erase(all.begin());
        return all;
    }

    bool set(const std::string& key, const std::string& v, std::string& why)
    {
        const std::string o = canonical(key);
        if (o == "Radius" || o == "Offset" || o == "SnapOffset") {
            const auto n = parseNumber(v);
            if (!n || (o == "Radius" && !(*n > 0))) return why = o == "Radius" ? "Type a radius more than 0." : "Type a number.", false;
            (o == "Radius" ? m_o.radius : o == "Offset" ? m_o.offset : m_o.snapOffset) = *n;
            return true;
        }
        if (o == "Curve") {
            const auto k = balloonCurveNamed(v);
            if (!k) return why = "Choose CatmullRom, Centripetal or Chordal.", false;
            m_o.kind = *k;
            return true;
        }
        if (o == "Plane") {
            const std::string l = lower(v);
            if (starts("CPlane", v)) m_o.plane = 0;
            else if (l == "xy") m_o.plane = 1;
            else if (l == "xz") m_o.plane = 2;
            else if (l == "yz") m_o.plane = 3;
            else return why = "Choose CPlane, XY, XZ or YZ.", false;
            return true;
        }
        if (o == "SnapToBalloons" || o == "Closed") {
            const auto b = yesNoOf(v);
            if (!b) return why = "Choose Yes or No.", false;
            (o == "Closed" ? m_o.closed : m_o.snap) = *b;
            return true;
        }
        if (o == "Output") {
            if (starts("SubD", v)) m_o.nurbs = false;
            else if (starts("NURBS", v)) m_o.nurbs = true;
            else return why = "Choose SubD or NURBS.", false;
            return true;
        }
        if (o == "Symmetry") {
            const auto axes = balloonSymmetryOf(v);
            if (!axes) return why = "Choose X, Y or Z, several (XY), or None.", false;
            m_o.symmetry = *axes;
            if (*axes) m_o.symmetryLast = *axes;
            return true;
        }
        if (o == "PointCount") {
            const auto n = parseNumber(v);
            if (!n || std::abs(*n - std::round(*n)) > 1e-9 || *n < 2 || *n > 128) return why = "Type a whole number from 2 to 128.", false;
            m_o.rebuild = int(std::lround(*n));
            return true;
        }
        why = "Unknown option.";
        return false;
    }

    static std::string canonical(const std::string& key)
    {
        for (const char* o : {"Radius", "Curve", "Plane", "Offset", "SnapToBalloons", "SnapOffset", "Closed", "Symmetry", "Output", "PointCount"})
            if (lower(key) == lower(o)) return o;
        for (const char* o : {"Radius", "Curve", "Plane", "Offset", "SnapToBalloons", "SnapOffset", "Closed", "Symmetry", "Output", "PointCount"})
            if (starts(o, key)) return o;
        return key;
    }

    Step option(CommandContext& ctx, const std::string& text)
    {
        auto [key, value] = split(text);
        if (m_stage == Stage::Points && starts("Undo", key) && value.empty() && key.size() >= 2) {
            if (m_pts.empty()) return cont(prompt(), "No point to take back.");
            m_pts.pop_back();
            return cont(prompt(), "The last point taken back.");
        }
        if (m_stage == Stage::Points && m_pts.empty() && starts("Rebuild", key) && key.size() >= 3) {
            if (!value.empty()) {
                std::string why;
                if (!set("PointCount", value, why)) return cont(prompt(), why);
            }
            m_stage = Stage::RebuildSelect;
            // Tubes selected already are rebuilt at once.
            for (ObjectId id : ctx.doc.selected())
                if (tubeFor(ctx.doc, id)) return rebuild(ctx);
            return cont(prompt());
        }
        if (m_stage == Stage::Points && m_pts.empty() && starts("FromCurves", key) && key.size() >= 3) {
            m_stage = Stage::CurveSelect;
            for (ObjectId id : ctx.doc.selected())
                if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get()) && !tubeFor(ctx.doc, id))
                    return fromCurves(ctx);
            return cont(prompt());
        }
        const std::string o = canonical(key);
        std::string why;
        if (value.empty()) {
            // Switches turn over; the others ask for their value.
            if (o == "SnapToBalloons") m_o.snap = !m_o.snap;
            else if (o == "Closed") m_o.closed = !m_o.closed;
            else if (o == "Output") m_o.nurbs = !m_o.nurbs;
            else if (o == "Curve") m_o.kind = BalloonCurve((int(m_o.kind) + 1) % 3);
            else if (o == "Plane") m_o.plane = (m_o.plane + 1) % 4;
            else if (o == "Symmetry") set(o, balloonSymmetryName(balloonSymmetryNext(m_o.symmetry)), why);
            else if (o == "Radius" || o == "Offset" || o == "SnapOffset" || o == "PointCount") {
                m_back = m_stage;
                m_pending = o;
                m_stage = Stage::Value;
                return cont(prompt());
            } else
                return cont(prompt(), "Unknown option.");
            return cont(prompt());
        }
        if (!set(o, value, why)) return cont(prompt(), why);
        return cont(prompt());
    }

    Step finish(CommandContext& ctx)
    {
        const bool closed = m_o.closed;
        if (m_pts.size() < (closed ? 3u : 2u))
            return cont(prompt(), closed ? "A loop needs at least 3 points." : "A tube needs at least 2 points.");
        BalloonTubeOptions o;
        o.radius = m_o.radius;
        o.nurbs = m_o.nurbs;
        std::string why;
        const BalloonAdded a = addBalloonTube(ctx.doc, m_pts, closed, m_o.kind, o, -1, &why);
        if (!a.tube) return {Step::State::Cancelled, {}, why.empty() ? "The tube could not be made." : why};
        std::vector<ObjectId> tubes{a.tube};
        for (const auto& pts : imagesOf(m_pts, closed))
            if (const BalloonAdded b = addBalloonTube(ctx.doc, pts, closed, m_o.kind, o, -1, &why); b.tube) tubes.push_back(b.tube);
        if (const ON_Color c = balloonSettings().color; c != ON_Color::UnsetColor) balloonSetColor(ctx.doc, tubes, c);  // the panel's colour, as it is now
        ctx.doc.setSelection(tubes);
        if (tubes.size() > 1)
            return {Step::State::Done, {}, std::to_string(tubes.size()) + " balloon tubes made (symmetry " + valueOf("Symmetry") + ", radius " +
                                               num(m_o.radius) + "); their centerlines keep History."};
        return {Step::State::Done, {},
                std::string("1 balloon tube made (") + (m_o.nurbs ? "NURBS" : count(a.controlPoints, "control point", "control points")) +
                    ", radius " + num(m_o.radius) + "); its centerline keeps History."};
    }

    // FromCurves: a balloon tube along each curve selected (its points: a balloon centerline's own, else points thinned
    // along it); the curve is left as it is, the tube gets a centerline of its own.
    Step fromCurves(CommandContext& ctx)
    {
        std::vector<ObjectId> made;
        std::string why;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (!c || tubeFor(ctx.doc, id)) continue;
            BalloonTubeOptions bo;
            bo.radius = m_o.radius;
            bo.nurbs = m_o.nurbs;
            const auto kind = balloonCurveOf(*c).value_or(m_o.kind);
            const BalloonAdded a = addBalloonTube(ctx.doc, balloonThroughPoints(*c, m_o.radius), c->IsClosed() != 0, kind, bo, o->layer, &why);
            if (const ON_Color col = balloonSettings().color; a.tube && col != ON_Color::UnsetColor) balloonSetColor(ctx.doc, {a.tube}, col);
            if (a.tube) made.push_back(a.tube);
        }
        if (made.empty()) return cont(prompt(), why.empty() ? "Select curves." : why);
        ctx.doc.setSelection(made);
        return {Step::State::Done, {}, count(long(made.size()), "balloon tube", "balloon tubes") + " made along the curves."};
    }

    Step rebuild(CommandContext& ctx)
    {
        std::set<ObjectId> tubes;
        for (ObjectId id : ctx.doc.selected())
            if (const ObjectId t = tubeFor(ctx.doc, id)) tubes.insert(t);
        if (tubes.empty()) return cont(prompt(), "Select balloon tubes (or their centerlines).");
        int done = 0;
        for (ObjectId t : tubes) {
            auto curve = balloonCenterlineCurve(ctx.doc, t);
            const auto info = currentInfo(ctx.doc, t);
            if (!curve || !info) continue;
            auto line = balloonCenterline(balloonRebuild(*curve, m_o.rebuild), info->closed, info->kind);
            if (!line) continue;
            if (const ObjectId c = balloonCenterlineOf(ctx.doc, t)) {
                // The centerline changed: History makes the tube again.
                if (ctx.doc.replace(c, *line)) ++done;
            } else {
                BalloonTubeOptions o;
                o.radius = info->radius;
                o.capStart = info->capStart;
                o.capEnd = info->capEnd;
                o.nurbs = ON_Brep::Cast(ctx.doc.find(t)->geometry.get()) != nullptr;
                auto made = balloonTube(*line, o, ctx.doc.absoluteTolerance());
                if (made.geometry && ctx.doc.replace(t, *made.geometry)) ++done;
            }
        }
        ctx.doc.clearSelection();
        return {Step::State::Done, {}, count(done, "balloon tube", "balloon tubes") + " rebuilt with " + std::to_string(m_o.rebuild) + " points."};
    }

    // Its own copy of the settings (another runner's run is not changed by this one's options), written back after
    // each input; the Balloon panel reaches a tube being drawn by typing its options.
    Step saved(Step st)
    {
        BalloonSettings& r = balloonSettings();
        r.radius = m_o.radius, r.kind = m_o.kind, r.plane = m_o.plane, r.offset = m_o.offset, r.snap = m_o.snap;
        r.snapOffset = m_o.snapOffset, r.closed = m_o.closed, r.nurbs = m_o.nurbs, r.rebuild = m_o.rebuild;
        r.symmetry = m_o.symmetry, r.symmetryLast = m_o.symmetryLast;
        return st;
    }
    BalloonSettings m_o;
    Stage m_stage = Stage::Points, m_back = Stage::Points;
    std::string m_pending;
    std::vector<ON_3dPoint> m_pts;
    ON_Plane m_cplane = ON_xy_plane;
};

// ---------------------------------------------------------------- BalloonBreak

class BalloonBreakCommand : public Command {
public:
    const char* name() const override { return "BalloonBreak"; }

    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Point && in.kind != Input::Kind::Text) return cont(prompt());
        ON_3dPoint at = in.point;
        if (in.kind == Input::Kind::Text) {
            const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return cont(prompt(), "Click a balloon tube, or type a point on one.");
            at = *p;
        }
        ObjectId tube = 0;
        if (in.kind == Input::Kind::Point && rayThrough(ctx, in.point))
            if (const auto hit = balloonRayHit(ctx.doc, *ctx.cursorRay))
                if (tubeFor(ctx.doc, hit->id) == hit->id) tube = hit->id, at = hit->point;
        if (!tube) {
            const auto near = balloonTubeNear(ctx.doc, at, 1e300);
            if (near) {
                const Object* o = ctx.doc.find(near->id);
                const auto info = o ? balloonInfo(*o->geometry) : std::nullopt;
                if (info && near->distance <= 0.5 * info->radius) tube = near->id;
            }
        }
        if (!tube) return cont(prompt(), "There is no balloon tube there.");
        const auto info = currentInfo(ctx.doc, tube);
        auto curve = balloonCenterlineCurve(ctx.doc, tube);
        if (!info || !curve) return cont(prompt(), "That tube has no centerline to break.");
        const double along = balloonPath(*curve).nearest(at);
        std::string why;
        const auto pieces = balloonBreak(*curve, info->radius, along, &why);
        if (pieces.empty()) return cont(prompt(), why);
        const Object like = *ctx.doc.find(tube);
        const bool nurbs = ON_Brep::Cast(like.geometry.get()) != nullptr;
        removeTube(ctx.doc, tube);
        std::vector<ObjectId> made;
        for (const auto& pts : pieces) {
            BalloonTubeOptions o;
            o.radius = info->radius;
            o.nurbs = nurbs;
            // The ends the cut made are round; an open tube's own ends keep their caps.
            if (!info->closed) {
                if (&pts == &pieces.front()) o.capStart = info->capStart;
                else o.capEnd = info->capEnd;
            }
            const BalloonAdded a = addBalloonTube(ctx.doc, pts, false, info->kind, o, like.layer, &why);
            if (!a.tube) continue;
            dressLike(ctx.doc, a, like);
            made.push_back(a.tube);
        }
        ctx.doc.setSelection(made);
        return {Step::State::Done, {},
                info->closed ? "The loop broken open: 1 balloon tube with round ends."
                             : count(long(made.size()), "balloon tube", "balloon tubes") + " made, each with round ends."};
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Click a balloon tube where to break it";
        p.wantsRay = true;
        p.noSnap = true;
        return p;
    }
};

// ---------------------------------------------------------------- BalloonJoin

class BalloonJoinCommand : public Command {
public:
    const char* name() const override { return "BalloonJoin"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_bridge = rememberedBridge();
        if (lower(args).find("tangent") != std::string::npos) m_bridge = BalloonBridge::Tangent;
        if (lower(args).find("straight") != std::string::npos) m_bridge = BalloonBridge::Straight;
        std::vector<ObjectId> tubes = picked(ctx);
        if (tubes.size() == 1 || tubes.size() == 2) return join(ctx, tubes);
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            auto [k, v] = split(in.text);
            if (starts("Bridge", k)) {
                if (v.empty()) m_bridge = m_bridge == BalloonBridge::Straight ? BalloonBridge::Tangent : BalloonBridge::Straight;
                else if (starts("Straight", v)) m_bridge = BalloonBridge::Straight;
                else if (starts("Tangent", v)) m_bridge = BalloonBridge::Tangent;
                else return cont(prompt(), "Choose Straight or Tangent.");
                rememberedBridge() = m_bridge;
                return cont(prompt());
            }
            if (starts("Straight", k)) m_bridge = BalloonBridge::Straight, rememberedBridge() = m_bridge;
            else if (starts("Tangent", k)) m_bridge = BalloonBridge::Tangent, rememberedBridge() = m_bridge;
            else return cont(prompt(), "Unknown option.");
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        std::vector<ObjectId> tubes = picked(ctx);
        if (tubes.empty() || tubes.size() > 2) return cont(prompt(), "Select one open balloon tube (to close it) or two (to join them).");
        return join(ctx, tubes);
    }

private:
    static BalloonBridge& rememberedBridge()
    {
        static BalloonBridge b = BalloonBridge::Straight;
        return b;
    }

    std::vector<ObjectId> picked(const CommandContext& ctx) const
    {
        std::vector<ObjectId> out;
        for (ObjectId id : ctx.doc.selected())
            if (const ObjectId t = tubeFor(ctx.doc, id); t && std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
        return out;
    }

    Prompt prompt() const
    {
        Prompt p;
        p.text = "Select one open balloon tube to close, or two to join. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectSubD | SelectPolysurfaces | SelectCurves;
        p.options = {{"Bridge", m_bridge == BalloonBridge::Tangent ? "Tangent" : "Straight"}};
        return p;
    }

    Step join(CommandContext& ctx, const std::vector<ObjectId>& tubes)
    {
        std::vector<BalloonInfo> infos;
        for (ObjectId t : tubes) {
            auto info = currentInfo(ctx.doc, t);
            if (!info) return cont(prompt(), "Select balloon tubes.");
            infos.push_back(std::move(*info));
        }
        std::string why;
        const auto j = tubes.size() == 1 ? balloonClose(infos[0], m_bridge, &why) : balloonJoin(infos[0], infos[1], m_bridge, &why);
        if (!j) {
            ctx.doc.clearSelection();
            return cont(prompt(), why);
        }
        const Object like = *ctx.doc.find(tubes[0]);
        const bool nurbs = ON_Brep::Cast(like.geometry.get()) != nullptr;
        for (ObjectId t : tubes) removeTube(ctx.doc, t);
        BalloonTubeOptions o;
        o.radius = j->radius;
        o.capStart = j->capStart;
        o.capEnd = j->capEnd;
        o.nurbs = nurbs;
        const BalloonAdded a = addBalloonTube(ctx.doc, j->points, j->closed, j->kind, o, like.layer, &why);
        if (!a.tube) return {Step::State::Cancelled, {}, why.empty() ? "The tubes could not be joined." : why};
        dressLike(ctx.doc, a, like);
        ctx.doc.setSelection({a.tube});
        return {Step::State::Done, {},
                tubes.size() == 1 ? "The tube closed into a loop." : std::string("2 balloon tubes joined (") +
                                                                          (m_bridge == BalloonBridge::Tangent ? "Tangent" : "Straight") + " bridge)."};
    }

    BalloonBridge m_bridge = BalloonBridge::Straight;
};

// ---------------------------------------------------------------- Inflate

class InflateCommand : public Command {
public:
    const char* name() const override { return "Inflate"; }

    Step start(CommandContext& ctx, const std::string&) override
    {
        m_o = rememberedInflate();
        for (ObjectId id : ctx.doc.selected())
            if (accept(ctx, id, -1)) return setup(ctx);
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        switch (m_stage) {
        case Stage::Select:
            if (in.kind == Input::Kind::Face && in.object) {
                if (!accept(ctx, in.object, in.part)) return cont(prompt(), m_why);
                return setup(ctx);
            }
            if (in.kind == Input::Kind::Enter) {
                for (ObjectId id : ctx.doc.selected())
                    if (accept(ctx, id, -1)) return setup(ctx);
                return cont(prompt(), m_why.empty() ? "Select a closed planar curve or a planar face." : m_why);
            }
            return cont(prompt());
        case Stage::Value: {
            if (in.kind == Input::Kind::Enter) {
                m_stage = Stage::Options;
                return cont(prompt());
            }
            if (in.kind != Input::Kind::Text) return cont(prompt());
            m_stage = Stage::Options;
            std::string why;
            if (!set(m_pending, in.text, why)) return cont(prompt(), why);
            return setup(ctx);
        }
        case Stage::Options:
            if (in.kind == Input::Kind::Enter) return make(ctx);
            if (in.kind == Input::Kind::Text) {
                auto [k, v] = split(in.text);
                const std::string o = canonical(k);
                if (o.empty()) return cont(prompt(), "Unknown option.");
                if (v.empty()) {
                    m_pending = o;
                    m_stage = Stage::Value;
                    return cont(prompt());
                }
                std::string why;
                if (!set(o, v, why)) return cont(prompt(), why);
                return setup(ctx);
            }
            return cont(prompt());
        }
        return cont(prompt());
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_wire) pv.shapes = *m_wire;
        if (m_sim) {
            char b[96];
            std::snprintf(b, sizeof b, "step %d%s, height %.4g", m_sim->steps(), m_sim->settled() ? " (settled)" : "", m_sim->height());
            pv.readout = b;
        }
        return pv;
    }

    // Live: the sheet keeps inflating while the options show.
    bool poll(std::string&) override
    {
        if (m_stage == Stage::Select || !m_sim || m_sim->settled()) return false;
        if (m_o.iterations > 0 && m_sim->steps() >= m_o.iterations) return false;
        m_sim->step(m_o.iterations > 0 ? std::min(200, m_o.iterations - m_sim->steps()) : 200);
        showWire();
        return true;
    }

    static InflateOptions& rememberedInflate() { return rememberedInflateOptions(); }  // the Balloon panel's too

private:
    enum class Stage { Select, Options, Value };

    bool accept(CommandContext& ctx, ObjectId id, int face)
    {
        const Object* o = ctx.doc.find(id);
        if (!o || !o->geometry) return false;
        std::vector<std::vector<ON_3dPoint>> loops;
        ON_Plane plane;
        if (!inflateOutline(*o->geometry, face, loops, plane, ctx.doc.absoluteTolerance(), &m_why)) return false;
        m_loops = std::move(loops);
        m_plane = plane;
        m_source = id;
        return true;
    }

    Step setup(CommandContext& ctx)
    {
        m_stage = Stage::Options;
        ctx.doc.clearSelection();
        m_sim = std::make_unique<InflateSim>();
        std::string why;
        if (!m_sim->setup(m_loops, m_plane, m_o, &why)) {
            m_sim.reset();
            m_wire.reset();
            return {Step::State::Cancelled, {}, why};
        }
        // A first look at once; Live goes on in poll().
        m_sim->step(m_o.iterations > 0 ? std::min(m_o.iterations, 300) : 300);
        showWire();
        rememberedInflate() = m_o;
        return cont(prompt());
    }

    void showWire()
    {
        auto s = m_sim ? m_sim->subd() : nullptr;
        m_wire = std::make_shared<std::vector<PreviewPolyline>>(s ? subdWire(*s) : std::vector<PreviewPolyline>{});
    }

    Prompt prompt() const
    {
        Prompt p;
        if (m_stage == Stage::Select) {
            p.text = "Select a closed planar curve, or click a planar face, to inflate";
            p.selectObjects = true;
            p.selectKinds = SelectCurves | SelectSurfaces;
            p.pickFaces = false;
            return p;
        }
        if (m_stage == Stage::Value) {
            p.text = m_pending + " <" + valueOf(m_pending) + ">";
            if (m_pending == "Iterations") p.options = {{"Live", ""}};
            return p;
        }
        p.text = m_sim && m_sim->settled() ? "Inflated. Press Enter to make it" : "Inflating. Press Enter to make it";
        p.options = {{"Pressure", valueOf("Pressure")}, {"Stretch", valueOf("Stretch")}, {"Iterations", valueOf("Iterations")},
                     {"Thickness", valueOf("Thickness")}};
        return p;
    }

    std::string valueOf(const std::string& o) const
    {
        if (o == "Pressure") return num(m_o.pressure);
        if (o == "Stretch") return num(m_o.stretch);
        if (o == "Iterations") return m_o.iterations > 0 ? std::to_string(m_o.iterations) : "Live";
        if (o == "Thickness") return num(m_o.thickness);
        return {};
    }

    static std::string canonical(const std::string& k)
    {
        for (const char* o : {"Pressure", "Stretch", "Iterations", "Thickness"})
            if (starts(o, k)) return o;
        return {};
    }

    bool set(const std::string& o, const std::string& v, std::string& why)
    {
        if (o == "Iterations") {
            if (starts("Live", v) || v == "0") {
                m_o.iterations = 0;
                return true;
            }
            const auto n = parseNumber(v);
            if (!n || *n < 1 || *n > 100000) return why = "Type Live or a number of steps from 1 to 100000.", false;
            m_o.iterations = int(std::lround(*n));
            return true;
        }
        const auto n = parseNumber(v);
        if (!n) return why = "Type a number.", false;
        if (o == "Pressure") {
            if (*n <= 0 || *n > 100) return why = "Type a pressure more than 0 (up to 100).", false;
            m_o.pressure = *n;
        } else if (o == "Stretch") {
            if (*n <= 0.001 || *n > 10) return why = "Type a stretch from 0.001 to 10.", false;
            m_o.stretch = *n;
        } else if (o == "Thickness") {
            if (*n < 0) return why = "Type 0 (one closed surface) or a thickness more than 0.", false;
            m_o.thickness = *n;
        } else {
            return why = "Unknown option.", false;
        }
        return true;
    }

    Step make(CommandContext& ctx)
    {
        if (!m_sim) return {Step::State::Cancelled, {}, "Nothing to inflate."};
        m_sim->run();
        std::string why;
        auto s = m_sim->subd(&why);
        if (s && m_o.thickness > 0) s = inflateSkin(*s, m_o.thickness, &why);
        if (!s) return {Step::State::Cancelled, {}, why.empty() ? "The inflated shape could not be made." : why};
        const Object* src = ctx.doc.find(m_source);
        const ObjectId id = ctx.doc.add(*s, src ? src->layer : -1);
        if (!id) return {Step::State::Cancelled, {}, "The inflated shape could not be added."};
        ctx.doc.setSelection({id});
        rememberedInflate() = m_o;
        const auto net = subdNet(*s);
        char b[64];
        std::snprintf(b, sizeof b, "%.4g", m_sim->height());
        return {Step::State::Done, {},
                std::string("Inflated: 1 SubD (") + count(long(net.pts.size()), "control point", "control points") + ", seam creased, " +
                    std::to_string(m_sim->steps()) + " steps" + (m_sim->settled() ? ", settled" : "") + ", " + b + " high)."};
    }

    InflateOptions m_o;
    Stage m_stage = Stage::Select;
    std::string m_pending, m_why;
    std::vector<std::vector<ON_3dPoint>> m_loops;
    ON_Plane m_plane;
    ObjectId m_source = 0;
    std::unique_ptr<InflateSim> m_sim;
    std::shared_ptr<std::vector<PreviewPolyline>> m_wire;
};

// ---------------------------------------------------------------- BalloonTween, BalloonArray, BalloonMirror, BalloonColor
// The Balloon panel's edits (修正 2026-11-17, after the user's DONG BALLOON LAB). With balloons selected they act at once
// with the settings as they are (the panel's buttons); otherwise they ask for balloons, and Enter acts. Options typed
// (or given after the command's name) change the remembered settings.

namespace {

std::vector<std::string> words(const std::string& s)
{
    std::vector<std::string> out;
    std::string w;
    for (char c : s) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!w.empty()) out.push_back(w), w.clear();
        } else w += c;
    }
    if (!w.empty()) out.push_back(w);
    return out;
}

const char* axisName(int a) { return a == 1 ? "Y" : a == 2 ? "Z" : "X"; }
std::optional<int> axisOf(const std::string& v)
{
    const std::string l = lower(v);
    if (l == "x") return 0;
    if (l == "y") return 1;
    if (l == "z") return 2;
    return std::nullopt;
}
std::string pointText(const ON_3dPoint& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); }
std::optional<ON_3dPoint> pointOf(const std::string& v)
{
    double x = 0, y = 0, z = 0;
    char extra = 0;
    const int n = std::sscanf(v.c_str(), "%lf,%lf,%lf%c", &x, &y, &z, &extra);
    if (n == 3) return ON_3dPoint(x, y, z);
    if (std::sscanf(v.c_str(), "%lf,%lf%c", &x, &y, &extra) == 2) return ON_3dPoint(x, y, 0);
    return std::nullopt;
}
std::optional<int> wholeIn(const std::string& v, int lo, int hi)
{
    const auto n = parseNumber(v);
    if (!n || std::abs(*n - std::round(*n)) > 1e-9 || *n < lo || *n > hi) return std::nullopt;
    return int(std::lround(*n));
}

}  // namespace

// "#rrggbb", "r,g,b" (0-255) or a swatch's number (1-12).
std::optional<ON_Color> balloonColorOf(const std::string& v)
{
    if (v.size() == 7 && v[0] == '#') {
        unsigned r = 0, g = 0, b = 0;
        if (std::sscanf(v.c_str() + 1, "%2x%2x%2x", &r, &g, &b) == 3) return ON_Color(int(r), int(g), int(b));
        return std::nullopt;
    }
    int r = 0, g = 0, b = 0;
    char extra = 0;
    if (std::sscanf(v.c_str(), "%d,%d,%d%c", &r, &g, &b, &extra) == 3) {
        if (r < 0 || g < 0 || b < 0 || r > 255 || g > 255 || b > 255) return std::nullopt;
        return ON_Color(r, g, b);
    }
    if (const auto n = wholeIn(v, 1, int(balloonSwatches().size()))) return balloonSwatches()[size_t(*n - 1)];
    if (starts("ByLayer", v) || starts("None", v)) return ON_Color::UnsetColor;
    return std::nullopt;
}
std::string balloonColorText(const ON_Color& c)
{
    if (c == ON_Color::UnsetColor) return "ByLayer";
    char b[16];
    std::snprintf(b, sizeof b, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return b;
}

class BalloonEditCommand : public Command {
public:
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_s = balloonSettings();
        return saved(started(ctx, args));
    }
    Step input(CommandContext& ctx, const Input& in) override { return saved(handled(ctx, in)); }

private:
    Step started(CommandContext& ctx, const std::string& args)
    {
        for (const std::string& w : words(args)) {
            auto [k, v] = split(w);
            std::string why;
            if (!v.empty() && !set(canonical(k), v, why)) return {Step::State::Cancelled, {}, why};
        }
        m_args = !args.empty();
        if (!balloonsAmong(ctx.doc, ctx.doc.selected()).empty()) return act(ctx);
        if (const auto done = withoutBalloons(ctx)) return *done;
        return cont(prompt());
    }

    Step handled(CommandContext& ctx, const Input& in)
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (!m_pending.empty()) {
            const std::string o = m_pending;
            m_pending.clear();
            if (in.kind != Input::Kind::Text) return cont(prompt());
            std::string why;
            if (!set(o, in.text, why)) return cont(prompt(), why);
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) {
            if (balloonsAmong(ctx.doc, ctx.doc.selected()).empty()) return cont(prompt(), "Select balloon tubes or spheres.");
            m_s = balloonSettings();  // as the panel left them while this waited (this run's options are in them already)
            return act(ctx);
        }
        if (in.kind == Input::Kind::Text) {
            auto [k, v] = split(in.text);
            const std::string o = canonical(k);
            if (o.empty()) return cont(prompt(), "Unknown option.");
            if (v.empty()) {
                if (toggle(o)) return cont(prompt());
                m_pending = o;
                return cont(prompt());
            }
            std::string why;
            if (!set(o, v, why)) return cont(prompt(), why);
            return cont(prompt());
        }
        return cont(prompt());
    }

protected:
    virtual std::vector<std::string> optionNames() const = 0;
    virtual std::string valueOf(const std::string& o) const = 0;
    virtual bool set(const std::string& o, const std::string& v, std::string& why) = 0;
    virtual bool toggle(const std::string&) { return false; }
    virtual std::string what() const = 0;  // "balloons to tween" ...
    virtual Step act(CommandContext& ctx) = 0;
    // With nothing selected at the start: done already (BalloonColor given a colour), or ask.
    virtual std::optional<Step> withoutBalloons(CommandContext&) { return std::nullopt; }

    std::string canonical(const std::string& key) const
    {
        for (const std::string& o : optionNames())
            if (lower(key) == lower(o)) return o;
        for (const std::string& o : optionNames())
            if (starts(o, key)) return o;
        return {};
    }

    Prompt prompt() const
    {
        Prompt p;
        if (!m_pending.empty()) {
            p.text = m_pending + " <" + valueOf(m_pending) + ">";
            return p;
        }
        p.text = "Select " + what() + ". Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectSubD | SelectPolysurfaces | SelectCurves;
        for (const std::string& o : optionNames()) p.options.push_back({o, valueOf(o)});
        return p;
    }

    // Its own copy (as BalloonTube), the copies' settings and the colour written back after each input.
    Step saved(Step st)
    {
        BalloonSettings& r = balloonSettings();
        r.color = m_s.color, r.tweenCount = m_s.tweenCount, r.arrayCount = m_s.arrayCount, r.arrayAxis = m_s.arrayAxis;
        r.arraySpacing = m_s.arraySpacing, r.polarCount = m_s.polarCount, r.polarAxis = m_s.polarAxis, r.mirrorAxis = m_s.mirrorAxis;
        r.center = m_s.center;
        return st;
    }
    BalloonSettings m_s;
    std::string m_pending;
    bool m_args = false;
};

class BalloonTweenCommand : public BalloonEditCommand {
public:
    const char* name() const override { return "BalloonTween"; }

protected:
    std::vector<std::string> optionNames() const override { return {"Count"}; }
    std::string valueOf(const std::string&) const override { return std::to_string(m_s.tweenCount); }
    bool set(const std::string& o, const std::string& v, std::string& why) override
    {
        if (o != "Count") return why = "Unknown option.", false;
        const auto n = wholeIn(v, 1, 32);
        if (!n) return why = "Type a whole number from 1 to 32.", false;
        m_s.tweenCount = *n;
        return true;
    }
    std::string what() const override { return "two balloon tubes (or two spheres) to blend"; }
    Step act(CommandContext& ctx) override
    {
        const auto b = balloonsAmong(ctx.doc, ctx.doc.selected());
        if (b.size() != 2) return cont(prompt(), "Select exactly two balloons.");
        std::string why;
        const auto made = balloonTween(ctx.doc, b[0], b[1], m_s.tweenCount, &why);
        if (made.empty()) return cont(prompt(), why.empty() ? "The balloons could not be blended." : why);
        ctx.doc.setSelection(made);
        return {Step::State::Done, {}, count(long(made.size()), "in-between balloon", "in-between balloons") + " made."};
    }
};

class BalloonArrayCommand : public BalloonEditCommand {
public:
    const char* name() const override { return "BalloonArray"; }

protected:
    std::vector<std::string> optionNames() const override
    {
        if (m_polar) return {"Mode", "Count", "Axis", "Center"};
        return {"Mode", "Count", "Axis", "Spacing"};
    }
    std::string valueOf(const std::string& o) const override
    {
        if (o == "Mode") return m_polar ? "Polar" : "Linear";
        if (o == "Count") return std::to_string(m_polar ? m_s.polarCount : m_s.arrayCount);
        if (o == "Axis") return axisName(m_polar ? m_s.polarAxis : m_s.arrayAxis);
        if (o == "Spacing") return num(m_s.arraySpacing);
        if (o == "Center") return pointText(m_s.center);
        return {};
    }
    bool toggle(const std::string& o) override
    {
        if (o == "Mode") return m_polar = !m_polar, true;
        if (o == "Axis") {
            int& a = m_polar ? m_s.polarAxis : m_s.arrayAxis;
            a = (a + 1) % 3;
            return true;
        }
        return false;
    }
    bool set(const std::string& o, const std::string& v, std::string& why) override
    {
        if (o == "Mode") {
            if (starts("Linear", v)) m_polar = false;
            else if (starts("Polar", v)) m_polar = true;
            else return why = "Choose Linear or Polar.", false;
            return true;
        }
        if (o == "Count") {
            const auto n = wholeIn(v, 2, 64);
            if (!n) return why = "Type a whole number from 2 to 64.", false;
            (m_polar ? m_s.polarCount : m_s.arrayCount) = *n;
            return true;
        }
        if (o == "Axis") {
            const auto a = axisOf(v);
            if (!a) return why = "Choose X, Y or Z.", false;
            (m_polar ? m_s.polarAxis : m_s.arrayAxis) = *a;
            return true;
        }
        if (o == "Spacing") {
            const auto n = parseNumber(v);
            if (!n) return why = "Type a number.", false;
            m_s.arraySpacing = *n;
            return true;
        }
        if (o == "Center") {
            const auto p = pointOf(v);
            if (!p) return why = "Type x,y,z.", false;
            m_s.center = *p;
            return true;
        }
        return why = "Unknown option.", false;
    }
    std::string what() const override { return "balloons to array"; }
    Step act(CommandContext& ctx) override
    {
        const auto b = balloonsAmong(ctx.doc, ctx.doc.selected());
        const auto made = m_polar ? balloonArrayPolar(ctx.doc, b, ON_Line(m_s.center, m_s.center + balloonAxis(m_s.polarAxis)), m_s.polarCount)
                                  : balloonArrayLinear(ctx.doc, b, m_s.arraySpacing * balloonAxis(m_s.arrayAxis), m_s.arrayCount);
        if (made.empty()) return cont(prompt(), "No copies could be made.");
        std::vector<ObjectId> all = b;
        all.insert(all.end(), made.begin(), made.end());
        ctx.doc.setSelection(all);
        return {Step::State::Done, {},
                count(long(made.size()), "balloon copy", "balloon copies") + (m_polar ? " round " : " along ") + axisName(m_polar ? m_s.polarAxis : m_s.arrayAxis) + "."};
    }

    bool m_polar = false;
};

class BalloonMirrorCommand : public BalloonEditCommand {
public:
    const char* name() const override { return "BalloonMirror"; }

protected:
    std::vector<std::string> optionNames() const override { return {"Axis", "Center"}; }
    std::string valueOf(const std::string& o) const override { return o == "Axis" ? axisName(m_s.mirrorAxis) : pointText(m_s.center); }
    bool toggle(const std::string& o) override
    {
        if (o != "Axis") return false;
        m_s.mirrorAxis = (m_s.mirrorAxis + 1) % 3;
        return true;
    }
    bool set(const std::string& o, const std::string& v, std::string& why) override
    {
        if (o == "Axis") {
            const auto a = axisOf(v);
            if (!a) return why = "Choose X, Y or Z.", false;
            m_s.mirrorAxis = *a;
            return true;
        }
        if (o == "Center") {
            const auto p = pointOf(v);
            if (!p) return why = "Type x,y,z.", false;
            m_s.center = *p;
            return true;
        }
        return why = "Unknown option.", false;
    }
    std::string what() const override { return "balloons to mirror"; }
    Step act(CommandContext& ctx) override
    {
        const auto b = balloonsAmong(ctx.doc, ctx.doc.selected());
        const ON_Plane plane(m_s.center, balloonAxis(m_s.mirrorAxis));
        const auto made = balloonMirror(ctx.doc, b, plane);
        if (made.empty()) return cont(prompt(), "No copies could be made.");
        ctx.doc.setSelection(made);
        return {Step::State::Done, {}, count(long(made.size()), "balloon", "balloons") + " mirrored across " + axisName(m_s.mirrorAxis) + "."};
    }
};

class BalloonColorCommand : public BalloonEditCommand {
public:
    const char* name() const override { return "BalloonColor"; }

protected:
    std::vector<std::string> optionNames() const override { return {"Color"}; }
    std::string valueOf(const std::string&) const override { return balloonColorText(m_s.color); }
    bool set(const std::string& o, const std::string& v, std::string& why) override
    {
        if (o != "Color") return why = "Unknown option.", false;
        const auto c = balloonColorOf(v);
        if (!c) return why = "Type #rrggbb, r,g,b, a swatch's number (1-12) or ByLayer.", false;
        m_s.color = *c;
        return true;
    }
    std::string what() const override { return "balloons to colour"; }
    std::optional<Step> withoutBalloons(CommandContext&) override
    {
        // Given a colour with nothing selected: it is the next tube's colour, and that is all.
        if (m_args) return Step{Step::State::Done, {}, "The next balloon tube's colour: " + balloonColorText(m_s.color) + "."};
        return std::nullopt;
    }
    Step act(CommandContext& ctx) override
    {
        const auto b = balloonsAmong(ctx.doc, ctx.doc.selected());
        const int n = balloonSetColor(ctx.doc, b, m_s.color);
        return {Step::State::Done, {}, count(n, "balloon", "balloons") + " coloured " + balloonColorText(m_s.color) + " (the next tube's colour too)."};
    }
};

}  // namespace dn

DN_COMMAND("BalloonTube", dn::BalloonTubeCommand())
DN_COMMAND("BalloonBreak", dn::BalloonBreakCommand())
DN_COMMAND("BalloonJoin", dn::BalloonJoinCommand())
DN_COMMAND("Inflate", dn::InflateCommand())
DN_COMMAND("BalloonTween", dn::BalloonTweenCommand())
DN_COMMAND("BalloonArray", dn::BalloonArrayCommand())
DN_COMMAND("BalloonMirror", dn::BalloonMirrorCommand())
DN_COMMAND("BalloonColor", dn::BalloonColorCommand())
