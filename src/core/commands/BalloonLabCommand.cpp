// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// BalloonLab (docs/commands/balloon.md, 修正 2026-11-17): the user's DONG BALLOON LAB's way of working inside DNURBS. The
// balloons stay light while the lab runs (core/BalloonLab.h) and become DNURBS objects only at Convert (Enter with no
// tube being drawn, or the panel's Convert button).
//
// As in the tool:
// - Modes: Draw (D) clicks points, Enter finishes the tube (and goes on to Edit); Edit (E) drags the selected tube's
//   points (a sphere's centre), in the plane facing the view; Move (M) drags the selected balloons, X± Y± Z± nudge them;
//   Select (V) clicks to select, Shift (or Cmd) to add or take away.
// - B: the break tool (click on a tube to cut it there, round ends both sides). J: join two tubes, or close one. R:
//   rebuild the selected tubes' points. H: hide the selected, Shift+H show all. Delete: delete the selected. Cmd+Z, Cmd+Y
//   (Cmd+Shift+Z): the lab's undo and redo (a point being drawn is taken back first).
// - Tween, linear and polar arrays, mirror, duplicate, a sphere, colours, the brush's style on the selected: the panel's
//   buttons (typed as words).
// - 2026-12-27 (the user: a balloon's thickness could not be changed while editing it): out of Draw, Radius and Curve
//   are the selected balloons' (Style was needed after them); one selected gives them its own. In Draw, the next tube's.
// - Mirror (修正 2026-12-29, the user: balloons could not be mirrored): the Mirror command and the Balloon tab's Mirror
//   act here too, on the selected balloons (none: they are clicked first): two points of the mirror line in the view,
//   snapped as in any command, the copies shown meanwhile; X, Y, Z: through the panel's centre, as its buttons.
// - Symmetry (修正 2026-12-29, the user meant this by mirroring): X, Y, Z or several, planes through the panel's centre.
//   A tube drawn has its mirror image drawn with it; points dragged, moves, radius, colour, Break, Join, Delete ... act
//   on both sides. A point within 8 pixels of a plane goes onto it, and a balloon in the middle stays in the middle.
// - Undo goes on after the lab was left and entered again (BalloonLabSession), and Convert's undo brings the balloons
//   back here. With nothing left to undo and nothing changed, Undo leaves the lab.
// - Esc: the break tool off, else the tube being drawn dropped, else the selection cleared; with nothing of those, the
//   lab is left. Its balloons are not lost: they are kept with the document after every change (Document::balloonLab,
//   saved in the file), and the next BalloonLab goes on with them, however the lab ended (Esc, Leave, another command).
//   Only Discard (asked first) and Convert empty it.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <utility>

#include "core/Balloon.h"
#include "core/BalloonLab.h"
#include "core/Command.h"
#include "core/Meshing.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool starts(const std::string& word, const std::string& typed) { return !typed.empty() && lower(word).rfind(lower(typed), 0) == 0; }
bool is(const std::string& word, const std::string& typed) { return lower(word) == lower(typed); }
std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}
std::optional<bool> yesNoOf(const std::string& v)
{
    if (starts("Yes", v) || v == "1" || starts("On", v) || starts("True", v)) return true;
    if (starts("No", v) || v == "0" || starts("Off", v) || starts("False", v)) return false;
    return std::nullopt;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
const char* planeName(int p) { return p == 1 ? "XY" : p == 2 ? "XZ" : p == 3 ? "YZ" : "CPlane"; }
const ON_Color kDefault(33, 143, 134);  // the tool's first colour (teal)
const ON_Color kPicked(255, 196, 0);    // selected balloons' outline
// Whether the window's mouse ray passes within a dozen pixels of this point.
bool rayThrough(const CommandContext& ctx, const ON_3dPoint& p)
{
    if (!ctx.cursorRay || !p.IsValid()) return false;
    double t = 0;
    if (!ctx.cursorRay->ClosestPointTo(p, &t)) return false;
    const double px = ctx.pixelSize ? ctx.pixelSize(p) : 0;
    const double tol = px > 0 ? 12 * px : 1e-3 * std::max(1.0, p.DistanceTo(ctx.cursorRay->from));
    return ctx.cursorRay->PointAt(t).DistanceTo(p) <= tol;
}

}  // namespace

class BalloonLabCommand : public Command {
public:
    const char* name() const override { return "BalloonLab"; }
    ~BalloonLabCommand() override
    {
        if (!m_doc) return;
        m_doc->clearLabHidden();  // left in any way: the objects it stood for are shown again
        if (!m_converted) keepSession();
    }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_o = balloonSettings();
        m_cplane = ctx.cplane;
        m_scene.setSymmetry(m_o.symmetry, m_o.center);
        // The balloons kept from before (not converted): the lab goes on with them.
        std::string msg;
        if (!ctx.doc.balloonLab().empty()) {
            const auto& s = ctx.doc.balloonLabSession();
            if (s && s->json == ctx.doc.balloonLab() && s->scene.upToDate(ctx.doc)) m_scene = s->scene;  // with its undo
            else m_scene.load(ctx.doc.balloonLab(), ctx.doc);
            const size_t n = m_scene.items().size();
            msg = n ? "The balloon lab goes on with its " + std::to_string(n) + (n == 1 ? " balloon." : " balloons.")
                    : "The balloon lab goes on; Convert removes " + std::to_string(m_scene.pending()) + " converted before.";
            if (!m_scene.items().empty()) m_mode = Mode::Select;
        }
        // Balloons selected (converted before, or BalloonTube's): worked on again (修正 2026-12-27).
        m_doc = &ctx.doc;
        if (const auto picked = balloonsAmong(ctx.doc, ctx.doc.selected()); !picked.empty()) {
            std::string why;
            const auto in = m_scene.takeIn(ctx.doc, picked, false, &why);
            if (!in.empty()) {
                ctx.doc.clearSelection();
                m_mode = in.size() == 1 ? Mode::Edit : Mode::Select;
                brushFrom(in);
                msg += (msg.empty() ? "" : " ") + std::to_string(in.size()) + (in.size() == 1 ? " balloon" : " balloons") +
                       " taken into the lab; Convert changes " + (in.size() == 1 ? "it" : "them") + " in place.";
            }
            if (in.size() < picked.size() && !why.empty()) msg += (msg.empty() ? "" : " ") + why;
        }
        symmetryOn(ctx);  // also after the scene came from the session, with its planes of then
        m_kept = m_scene.revision();
        std::string w;
        std::istringstream in(args);
        while (in >> w) word(ctx, w);
        return saved(ctx, cont(prompt(), msg));
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        m_scene.setSymmetry(m_o.symmetry, balloonSettings().center);
        const Step st = handled(ctx, in);
        if (m_drag == Drag::None) m_scene.holdPartners(false);
        return saved(ctx, st);
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        for (const LabBalloon& b : m_scene.items()) {
            if (b.hidden) continue;
            const ON_Color own = b.color == ON_Color::UnsetColor ? b.shown : b.color;
            pv.meshes.push_back({m_scene.mesh(b), own == ON_Color::UnsetColor ? kDefault : own});
            if (!m_scene.isSelected(b.id)) continue;
            PreviewMarks mk;
            mk.color = kPicked;
            mk.width = 2.4f;
            if (b.sphere) {
                mk.dots.push_back(b.center);
                for (const ON_3dVector& n : {ON_3dVector::ZAxis, ON_3dVector::XAxis, ON_3dVector::YAxis})
                    mk.curves.push_back(std::make_shared<ON_ArcCurve>(ON_Circle(ON_Plane(b.center, n), b.radius * 1.02)));
            } else if (auto c = m_scene.centerline(b)) {
                mk.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
            }
            pv.marks.push_back(std::move(mk));
            if (m_mode == Mode::Edit) {
                if (b.sphere) pv.markers.push_back(b.center);
                else pv.markers.insert(pv.markers.end(), b.points.begin(), b.points.end());
            }
        }
        symmetryPreview(ctx, pv);
        if (m_drag == Drag::Handle)
            if (const LabBalloon* b = m_scene.find(m_dragId))
                pv.dots.push_back(b->sphere ? b->center : b->points[size_t(std::clamp(m_handle, 0, int(b->points.size()) - 1))]);
        if (m_ask == Ask::MirrorTo) mirrorPreview(cursor, pv);
        // The tube being drawn, live through the cursor's point.
        if (m_mode == Mode::Draw && !m_break) {
            std::vector<ON_3dPoint> pts = m_pts;
            if (cursor.IsValid() || ctx.cursorRay) {
                const auto p = drawPoint(ctx, cursor);
                if (p.first.IsValid()) {
                    pts.push_back(p.first);
                    pv.dots.push_back(p.first);
                }
            }
            pv.markers.insert(pv.markers.end(), m_pts.begin(), m_pts.end());
            const bool closed = m_o.closed && pts.size() >= 3;
            if (pts.size() >= 2)
                if (auto c = balloonCenterline(pts, closed, m_o.kind)) {
                    const BalloonPath path = balloonPath(*c);
                    pv.meshes.push_back({balloonTubeMesh(path, m_o.radius, true, true, 12), nextColor()});
                    for (const ON_Xform& x : m_scene.images()) {  // its mirror images, unless it is its own
                        if (!balloonImageOrder(pts, x, pts, closed, 0.01 * m_o.radius).empty()) continue;
                        BalloonPath other = path;
                        for (ON_3dPoint& p : other.pts) p = x * p;
                        pv.meshes.push_back({balloonTubeMesh(other, m_o.radius, true, true, 12), nextColor()});
                    }
                    pv.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
                }
        }
        // The break tool: where the cut would be.
        if (m_break && ctx.cursorRay)
            if (const auto h = hit(ctx, *ctx.cursorRay)) {
                BalloonInfo info;
                if (h->second) {
                    if (const Object* o = ctx.doc.find(h->first.id)) info = balloonInfo(*o->geometry).value_or(info);
                } else if (const LabBalloon* b = m_scene.find(int(h->first.id))) {
                    info = m_scene.info(*b);
                }
                if (!info.sphere && !info.path.empty()) {
                    const BalloonPath path = balloonPath(info.path, info.closed);
                    const double at = path.nearest(h->first.point);
                    PreviewMarks cut;
                    cut.color = ON_Color(230, 0, 140);
                    cut.width = 3.2f;
                    cut.dots = {path.pointAt(at - info.radius), path.pointAt(at + info.radius)};
                    if (!h->second && !m_scene.partners(int(h->first.id)).empty())
                        for (const auto& p : m_scene.partners(int(h->first.id)))
                            for (int k = 0; k < 2; ++k) cut.dots.push_back(m_scene.images()[size_t(p.image)] * ON_3dPoint(cut.dots[size_t(k)]));
                    pv.marks.push_back(std::move(cut));
                }
            }
        pv.readout = std::string(modeName()) + (m_break ? " · Break" : "") + " · " + std::to_string(m_scene.visibleCount()) + (m_scene.visibleCount() == 1 ? " balloon" : " balloons");
        if (m_o.symmetry) pv.readout += " · Symmetry " + balloonSymmetryName(m_o.symmetry);
        return pv;
    }

    // The mirror line snaps to the lab's balloons: their centerlines, a sphere's middle.
    std::vector<std::shared_ptr<const ON_Curve>> snapCurves() const override
    {
        std::vector<std::shared_ptr<const ON_Curve>> out;
        if (m_ask != Ask::MirrorFrom && m_ask != Ask::MirrorTo) return out;
        for (const LabBalloon& b : m_scene.items()) {
            if (b.hidden) continue;
            if (b.sphere) out.push_back(std::make_shared<ON_ArcCurve>(ON_Circle(ON_Plane(b.center, m_cplane.zaxis), b.radius)));
            else if (auto c = m_scene.centerline(b)) out.push_back(std::shared_ptr<const ON_Curve>(c.release()));
        }
        return out;
    }

    // For the tests.
    const BalloonLabScene& scene() const { return m_scene; }

private:
    enum class Mode { Draw, Edit, Move, Select };
    enum class Drag { None, Click, Handle, Move };
    enum class Ask { None, MirrorWhat, MirrorFrom, MirrorTo };  // Mirror: the balloons, then its line's two points

    const char* modeName() const
    {
        return m_mode == Mode::Draw ? "Draw" : m_mode == Mode::Edit ? "Edit" : m_mode == Mode::Move ? "Move" : "Select";
    }
    ON_Color nextColor() const
    {
        const ON_Color c = balloonSettings().color;
        return c == ON_Color::UnsetColor ? kDefault : c;
    }

    Step saved(CommandContext& ctx, Step st)
    {
        // The balloons kept with the document after every change, so nothing is lost when the lab ends in any way (Esc,
        // another command, closing the window: it is saved with the file). While a drag goes on the window is not told.
        if (m_scene.revision() != m_kept || (m_quietKeep && m_drag == Drag::None)) {
            ctx.doc.setBalloonLab(m_scene.toJson(), m_drag == Drag::None);
            m_quietKeep = m_drag != Drag::None;
            m_kept = m_scene.revision();
        }
        // The objects it works on again are drawn by the lab meanwhile.
        const auto taken = st.state == Step::State::Continue ? m_scene.takenObjects(ctx.doc) : std::vector<std::uint64_t>{};
        ctx.doc.setLabHidden({taken.begin(), taken.end()});
        BalloonSettings& r = balloonSettings();
        r.radius = m_o.radius, r.kind = m_o.kind, r.plane = m_o.plane, r.offset = m_o.offset, r.snap = m_o.snap;
        r.symmetry = m_o.symmetry, r.symmetryLast = m_o.symmetryLast;
        r.labCanRedo = st.state == Step::State::Continue && m_scene.redoCount() > 0;
        r.labSelected = st.state == Step::State::Continue && onSelected() ? int(m_scene.selected().size()) : 0;
        r.snapOffset = m_o.snapOffset, r.closed = m_o.closed, r.nurbs = m_o.nurbs, r.rebuild = m_o.rebuild;
        return st;
    }

    Prompt prompt() const
    {
        Prompt p;
        p.balloonLab = true;
        p.wantsRay = true;
        if (m_confirm) {
            const int n = m_scene.pending();
            p.text = "Discard the balloon lab's " + std::to_string(n) + (n == 1 ? " balloon" : " balloons") +
                     " for good? (Enter: no, keep them)";
            p.options = {{"Yes", ""}, {"No", ""}, {"Convert", ""}};
            return p;
        }
        if (!m_pending.empty()) {
            p.text = m_pending + " <" + valueOf(m_pending) + ">";
            return p;
        }
        if (m_ask != Ask::None) {
            p.text = m_ask == Ask::MirrorWhat   ? "Balloons to mirror: click them, Enter when done"
                     : m_ask == Ask::MirrorFrom ? "Start of the mirror line (X, Y, Z: across the panel's centre)"
                                                : "End of the mirror line (Shift: straight)";
            if (m_ask != Ask::MirrorWhat) {
                // The line's points are picked as in any command: object snaps, Ortho, Shift.
                p.wantsRay = false;
                p.options = {{"X", ""}, {"Y", ""}, {"Z", ""}};
                if (m_ask == Ask::MirrorTo) p.orthoFrom = m_mirrorFrom;
            }
            return p;
        }
        if (m_break) p.text = "Break: click on a tube where to cut it (B or Esc: done)";
        else if (m_mode == Mode::Draw)
            p.text = m_pts.empty() ? "Balloon lab, Draw: click points of a tube (Enter with none: Convert)"
                                   : "Next point. Enter finishes the tube";
        else if (m_mode == Mode::Edit) p.text = "Balloon lab, Edit: drag the selected tube's points (Enter: Convert)";
        else if (m_mode == Mode::Move) p.text = "Balloon lab, Move: drag the selected balloons (Enter: Convert)";
        else p.text = "Balloon lab, Select: click balloons, Shift adds (Enter: Convert)";
        p.options = {{"Mode", modeName()},
                     {"Radius", valueOf("Radius")},
                     {"Curve", valueOf("Curve")},
                     {"Plane", valueOf("Plane")},
                     {"Offset", valueOf("Offset")},
                     {"SnapToBalloons", valueOf("SnapToBalloons")},
                     {"SnapOffset", valueOf("SnapOffset")},
                     {"Closed", valueOf("Closed")},
                     {"Symmetry", valueOf("Symmetry")},
                     {"Output", valueOf("Output")},
                     {"Convert", ""}};
        return p;
    }

    std::string valueOf(const std::string& o) const
    {
        if (o == "Radius") return num(m_o.radius);
        if (o == "Curve") return balloonCurveName(m_o.kind);
        if (o == "Plane") return planeName(m_o.plane);
        if (o == "Offset") return num(m_o.offset);
        if (o == "SnapToBalloons") return m_o.snap ? "Yes" : "No";
        if (o == "SnapOffset") return num(m_o.snapOffset);
        if (o == "Closed") return m_o.closed ? "Yes" : "No";
        if (o == "Output") return m_o.nurbs ? "NURBS" : "SubD";
        if (o == "Symmetry") return balloonSymmetryName(m_o.symmetry);
        if (o == "PointCount") return std::to_string(m_o.rebuild);
        return {};
    }

    // A setting: false with `why` when the value is not one.
    bool set(const std::string& o, const std::string& v, std::string& why)
    {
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
        if (o == "PointCount") {
            const auto n = parseNumber(v);
            if (!n || std::abs(*n - std::round(*n)) > 1e-9 || *n < 2 || *n > 128) return why = "Type a whole number from 2 to 128.", false;
            m_o.rebuild = int(std::lround(*n));
            return true;
        }
        if (o == "Mode") {
            if (starts("Draw", v)) setMode(Mode::Draw);
            else if (starts("Edit", v)) setMode(Mode::Edit);
            else if (starts("Move", v)) setMode(Mode::Move);
            else if (starts("Select", v)) setMode(Mode::Select);
            else return why = "Choose Draw, Edit, Move or Select.", false;
            return true;
        }
        why = "Unknown option.";
        return false;
    }

    void setMode(Mode m)
    {
        m_mode = m;
        m_break = false;
        m_ask = Ask::None;
        if (m != Mode::Draw) m_pts.clear();
    }

    // Whether Radius and Curve are the selected balloons' now (else the next tube's).
    bool onSelected() const { return m_mode != Mode::Draw && !m_scene.selected().empty(); }

    // After a setting: Radius or Curve on the selected balloons. The same setting again and again (a spin box's arrows)
    // is one step of the lab's undo.
    std::string toSelected(const std::string& o)
    {
        if (!onSelected() || (o != "Radius" && o != "Curve")) return {};
        const bool more = m_same.option == o && m_same.revision == m_scene.revision() && m_same.ids == m_scene.selected();
        const int n = o == "Radius" ? m_scene.radiusSelected(m_o.radius, !more) : m_scene.curveSelected(m_o.kind, !more);
        if (!n) return {};
        m_same = {o, m_scene.revision(), m_scene.selected()};
        const std::string who = n == 1 ? "1 balloon" : std::to_string(n) + " balloons";
        return o == "Radius" ? "Radius " + num(m_o.radius) + " on " + who + "." : std::string(balloonCurveName(m_o.kind)) + " on " + who + ".";
    }

    ON_Plane drawPlane(const CommandContext& ctx) const
    {
        ON_Plane p = m_o.plane == 1 ? ON_xy_plane : m_o.plane == 3 ? ON_yz_plane : ctx.cplane;
        if (m_o.plane == 2) p = ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis);
        p.origin += m_o.offset * p.zaxis;
        p.UpdateEquation();
        return p;
    }

    // Where a point goes: on a balloon (SnapToBalloons), else where the mouse ray meets the drawing plane; a point given
    // without a ray (typed) as it is. The second: whether it is on a balloon.
    std::pair<ON_3dPoint, bool> drawPoint(const CommandContext& ctx, const ON_3dPoint& given) const
    {
        if (ctx.cursorRay) {
            if (m_o.snap)
                if (const auto h = hit(ctx, *ctx.cursorRay, m_o.snapOffset)) return {ontoPlane(ctx, h->first.point), true};
            double t = 0;
            if (ON_Intersect(*ctx.cursorRay, drawPlane(ctx), &t)) return {ontoPlane(ctx, ctx.cursorRay->PointAt(t)), false};
        }
        if (given.IsValid()) return {given, false};
        return {ON_3dPoint::UnsetPoint, false};
    }

    // The first balloon the ray meets, the lab's or one of the document's (second: true) that the lab does not hold.
    std::optional<std::pair<BalloonHit, bool>> hit(const CommandContext& ctx, const ON_Line& ray, double offset = 0) const
    {
        const auto own = m_scene.hit(ray, offset);
        if (m_shapesAt != ctx.doc.changeCount() || !m_shapesRead) {
            m_shapes.clear();
            for (const Object& o : ctx.doc.objects())
                if (o.geometry && ctx.doc.isVisible(o))
                    if (auto info = balloonInfo(*o.geometry)) m_shapes.push_back({o.id, std::move(*info)});
            m_shapesAt = ctx.doc.changeCount();
            m_shapesRead = true;
        }
        const auto other = m_shapes.empty() ? std::nullopt : balloonRayHit(m_shapes, ray, offset);
        if (other && (!own || other->distance < own->distance)) return std::make_pair(*other, true);
        if (own) return std::make_pair(*own, false);
        return std::nullopt;
    }

    // The lab's balloon under the ray: one of the document's is taken in first (a step of the lab's undo). 0: none.
    int take(CommandContext& ctx, const ON_Line& ray, BalloonHit* at, std::string* why, bool shift = false)
    {
        const auto h = hit(ctx, ray);
        if (!h) return 0;
        if (at) *at = h->first;
        if (!h->second) return int(h->first.id);
        const std::vector<int> before = m_scene.selected();
        const auto in = m_scene.takeIn(ctx.doc, {h->first.id}, true, why);
        if (in.empty()) return 0;
        m_scene.takePartners(ctx.doc, in);
        if (shift) m_scene.select(before);  // the click adds it
        else brushFrom(in);
        return in[0];
    }

    // One balloon selected: the panel's radius and curve are its own, so they are changed from there.
    void brushFrom(const std::vector<int>& in)
    {
        if (in.size() != 1) return;
        const LabBalloon* b = m_scene.find(in[0]);
        if (!b) return;
        m_o.radius = b->radius;
        if (!b->sphere) m_o.kind = b->kind;
    }

    Step handled(CommandContext& ctx, const Input& in)
    {
        m_cplane = ctx.cplane;
        if (m_confirm) {  // Discard? Only Yes throws the balloons away.
            if (in.kind == Input::Kind::Text && starts("Yes", in.text)) {
                m_scene.clear();
                return {Step::State::Cancelled, {}, "The balloon lab's balloons were discarded."};
            }
            if (in.kind == Input::Kind::Text && starts("Convert", in.text)) {
                m_confirm = false;
                return convert(ctx);
            }
            m_confirm = false;
            return cont(prompt(), "Kept.");
        }
        if (m_ask != Ask::None)
            if (auto st = mirrorInput(ctx, in)) return *st;
        if (in.kind == Input::Kind::Escape) {
            if (!m_pending.empty()) m_pending.clear();
            else if (m_drag != Drag::None) m_drag = Drag::None;
            else if (m_break) m_break = false;
            else if (!m_pts.empty()) m_pts.clear();
            else if (!m_scene.selected().empty()) m_scene.select({});
            else return leave();
            return cont(prompt());
        }
        if (!m_pending.empty()) {
            const std::string o = m_pending;
            m_pending.clear();
            if (in.kind != Input::Kind::Text) return cont(prompt());
            std::string why;
            if (!set(o, in.text, why)) return cont(prompt(), why);
            const std::string msg = toSelected(o);
            return cont(prompt(), msg);
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_mode == Mode::Draw && !m_pts.empty()) {
                const std::string msg = finishTube();  // first: it changes the mode the prompt shows
                return cont(prompt(), msg);
            }
            return convert(ctx);
        }
        if (in.kind == Input::Kind::Text) {
            if (m_mode == Mode::Draw)
                if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
                    m_pts.push_back(*p);
                    ctx.lastPoint = *p;
                    return cont(prompt());
                }
            std::string msg = word(ctx, in.text);
            if (msg == "\x01convert") return convert(ctx);
            if (msg == "\x01leave") return leave();
            if (msg == "\x01discard") {
                if (!m_scene.pending()) return leave();
                m_pts.clear();
                m_break = false;
                m_confirm = true;
                return cont(prompt());
            }
            return cont(prompt(), msg);
        }
        if (in.kind == Input::Kind::Point && in.point.IsValid()) {
            // A click that did not come as a press and release (a typed or AI click): as a click there.
            const std::optional<ON_Line> keep = ctx.cursorRay;
            if (!rayThrough(ctx, in.point)) ctx.cursorRay.reset();  // a ray left from an earlier move is not this click's
            const std::string msg = click(ctx, in.point, false);
            ctx.cursorRay = keep;
            return cont(prompt(), msg);
        }
        if (in.kind == Input::Kind::Drag) {
            const std::string msg = drag(ctx, in);  // first: the prompt shows the clicked balloon's radius
            return cont(prompt(), msg);
        }
        return cont(prompt());
    }

    // A word typed (or a panel button): what it did, for the history line.
    std::string word(CommandContext& ctx, const std::string& text)
    {
        const auto eq = text.find('=');
        const std::string key = eq == std::string::npos ? text : text.substr(0, eq);
        const std::string value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        BalloonSettings& st = balloonSettings();
        std::string why;
        auto count = [](int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); };
        // Modes and tools.
        for (const char* m : {"Draw", "Edit", "Move", "Select"})
            if (is(m, key) && value.empty()) {
                set("Mode", m, why);
                return {};
            }
        const Ask asked = std::exchange(m_ask, Ask::None);  // another word ends a Mirror begun
        if (is("Mode", key) && value.empty()) {
            setMode(Mode((int(m_mode) + 1) % 4));
            return {};
        }
        if (is("Break", key)) {
            m_break = !m_break;
            m_pts.clear();
            return m_break ? "Break: click on a tube." : "";
        }
        if (is("Join", key) || is("Close", key)) {
            const bool tangent = !value.empty() ? starts("Tangent", value) : true;
            if (!m_scene.joinSelected(tangent ? BalloonBridge::Tangent : BalloonBridge::Straight, &why)) return why;
            return "Joined.";
        }
        if (is("Rebuild", key)) {
            if (!value.empty() && !set("PointCount", value, why)) return why;
            const int n = m_scene.rebuildSelected(m_o.rebuild);
            return n ? count(n, "tube", "tubes") + " rebuilt with " + std::to_string(m_o.rebuild) + " points." : "Select tubes to rebuild.";
        }
        if (is("Hide", key)) return count(m_scene.hideSelected(), "balloon", "balloons") + " hidden.";
        if (is("ShowAll", key) || is("Show", key)) return count(m_scene.showAll(), "balloon", "balloons") + " shown.";
        if (is("Delete", key)) return count(m_scene.deleteSelected(), "balloon", "balloons") + " deleted.";
        if (is("SelectAll", key)) {
            std::vector<int> all;
            for (const LabBalloon& b : m_scene.items())
                if (!b.hidden) all.push_back(b.id);
            m_scene.select(all);
            return {};
        }
        if (is("SelectNone", key)) {
            m_scene.select({});
            return {};
        }
        if (is("Undo", key)) {
            if (!m_pts.empty()) {  // a point being drawn first, as the tool does
                m_pts.pop_back();
                return "The last point taken back.";
            }
            if (asked == Ask::MirrorTo) {
                m_ask = Ask::MirrorFrom;
                return {};
            }
            if (asked != Ask::None) return {};
            // Nothing done here: Undo ends the lab as it does any command with no steps to take back.
            if (!m_scene.undoCount() && !m_scene.pending()) return "\x01leave";
            const bool undone = m_scene.undo();
            brushFrom(m_scene.selected());
            return undone ? "Undone (in the lab)." : "Nothing to undo in the lab.";
        }
        if (is("Redo", key)) {
            const bool redone = m_scene.redo();
            brushFrom(m_scene.selected());
            return redone ? "Redone (in the lab)." : "Nothing to redo in the lab.";
        }
        if (is("Tween", key)) {
            if (!value.empty())
                if (const auto n = parseNumber(value)) st.tweenCount = std::clamp(int(std::lround(*n)), 1, 32);
            const int n = m_scene.tweenSelected(st.tweenCount, &why);
            return n ? count(n, "in-between balloon", "in-between balloons") + "." : why;
        }
        if (is("ArrayLinear", key)) {
            const int n = m_scene.arrayLinear(st.arraySpacing * balloonAxis(st.arrayAxis), st.arrayCount);
            return n ? count(n, "copy", "copies") + "." : "Select balloons to copy.";
        }
        if (is("ArrayPolar", key)) {
            const int n = m_scene.arrayPolar(ON_Line(st.center, st.center + balloonAxis(st.polarAxis)), st.polarCount);
            return n ? count(n, "copy", "copies") + " round the centre." : "Select balloons to copy.";
        }
        if (is("Mirror", key)) {
            if (m_mode == Mode::Draw && m_pts.size() >= 2) finishTube();  // the tube just drawn is what is meant
            m_pts.clear();
            m_break = false;
            if (value.empty()) {
                if (m_mode == Mode::Draw) m_mode = Mode::Select;
                m_ask = m_scene.selected().empty() ? Ask::MirrorWhat : Ask::MirrorFrom;
                return {};
            }
            const int a = is("Y", value) ? 1 : is("Z", value) ? 2 : is("X", value) ? 0 : -1;
            if (a < 0) return "Mirror=X, Y or Z, or Mirror alone for a line.";
            st.mirrorAxis = a;
            return mirrorAcross(ON_Plane(st.center, balloonAxis(a)));
        }
        if (is("Duplicate", key)) {
            const double d = std::max(0.1, 1.5 * m_o.radius);
            const int n = m_scene.duplicate(ON_3dVector(d, d, 0));
            return n ? count(n, "copy", "copies") + "." : "Select balloons to duplicate.";
        }
        if (is("Sphere", key)) {
            // At the selection's middle (an eye on a tube), else at the drawing plane's origin.
            const ON_BoundingBox bb = m_scene.box(m_scene.selected());
            const ON_3dPoint c = !m_scene.selected().empty() && bb.IsValid() ? bb.Center() : drawPlane(ctx).origin;
            m_scene.addSphere(c, m_o.radius * 1.4, st.color);
            return "A sphere added (drag it in Move or Edit).";
        }
        if (is("Nudge", key)) {
            if (value.size() != 2) return "Nudge=X+ (X-, Y+, Y-, Z+, Z-).";
            const int a = std::toupper(static_cast<unsigned char>(value[0])) - 'X';
            if (a < 0 || a > 2) return "Nudge=X+ (X-, Y+, Y-, Z+, Z-).";
            const double step = value[1] == '-' ? -m_nudge : m_nudge;
            const int n = m_scene.moveSelected(ON_Xform::TranslationTransformation(step * balloonAxis(a)));
            return n ? std::string() : "Select balloons to nudge.";
        }
        if (is("NudgeStep", key)) {
            if (const auto n = parseNumber(value); n && *n > 0) m_nudge = *n;
            return {};
        }
        if (is("Color", key) || is("Colour", key)) {
            const auto c = balloonColorOf(value);
            if (!c) return "Type #rrggbb, r,g,b, a swatch's number (1-12) or ByLayer.";
            st.color = *c;
            const int n = m_scene.colorSelected(*c);
            return n ? count(n, "balloon", "balloons") + " coloured." : std::string();
        }
        if (is("Symmetry", key)) {
            if (value.empty()) m_o.symmetry = balloonSymmetryNext(m_o.symmetry);
            else if (const auto axes = balloonSymmetryOf(value)) m_o.symmetry = *axes;
            else return "Symmetry=X, Y or Z, several (XY), or None.";
            return symmetryOn(ctx);
        }
        if (is("SymmetryAt", key)) {  // where its planes are: a point, or alone the selected balloons' middle
            if (value.empty()) {
                const ON_BoundingBox bb = m_scene.box(m_scene.selected());
                if (m_scene.selected().empty() || !bb.IsValid()) return "Select a balloon first: the symmetry plane goes through its middle.";
                if (!m_o.symmetry) m_o.symmetry = std::max(1, m_o.symmetryLast);
                for (int a = 0; a < 3; ++a)
                    if (m_o.symmetry & (1 << a)) st.center[a] = bb.Center()[a];
            } else if (const auto p = parsePoint(value, ctx.cplane, std::nullopt)) {
                st.center = *p;
            } else {
                return "SymmetryAt=x,y,z, or alone with balloons selected.";
            }
            return symmetryOn(ctx);
        }
        if (is("ApplyStyle", key)) {
            const int n = m_scene.styleSelected(m_o.radius, st.color);
            return n ? "The brush's radius and colour on " + count(n, "balloon", "balloons") + "." : "Select balloons.";
        }
        if (is("Import", key)) {
            std::ifstream f(value, std::ios::binary);
            if (!f) return "Could not open " + value + ".";
            std::stringstream ss;
            ss << f.rdbuf();
            const int n = m_scene.importJson(ss.str(), &why);
            return n ? count(n, "balloon", "balloons") + " read into the lab." : why;
        }
        if (is("Convert", key)) return "\x01convert";
        if (is("Leave", key)) return "\x01leave";
        if (is("Discard", key)) return "\x01discard";
        // The settings.
        for (const char* o : {"Radius", "Curve", "Plane", "Offset", "SnapToBalloons", "SnapOffset", "Closed", "Output", "PointCount"})
            if (is(o, key) || (key.size() >= 2 && starts(o, key) && !is("S", key))) {
                if (value.empty()) {
                    // Switches turn over; the others ask.
                    const std::string k = o;
                    if (k == "SnapToBalloons") m_o.snap = !m_o.snap;
                    else if (k == "Closed") m_o.closed = !m_o.closed;
                    else if (k == "Output") m_o.nurbs = !m_o.nurbs;
                    else if (k == "Curve") m_o.kind = BalloonCurve((int(m_o.kind) + 1) % 3);
                    else if (k == "Plane") m_o.plane = (m_o.plane + 1) % 4;
                    else m_pending = k;
                    return k == "Curve" ? toSelected(k) : std::string();
                }
                if (!set(o, value, why)) return why;
                return toSelected(o);
            }
        return "Unknown option.";
    }

    std::string finishTube()
    {
        const bool closed = m_o.closed;
        if (m_pts.size() < (closed ? 3u : 2u)) return closed ? "A loop needs at least 3 points." : "A tube needs at least 2 points.";
        LabBalloon b;
        b.points = m_pts;
        b.closed = closed;
        b.kind = m_o.kind;
        b.radius = m_o.radius;
        b.color = balloonSettings().color == ON_Color::UnsetColor ? kDefault : balloonSettings().color;
        m_scene.record();
        const size_t before = m_scene.items().size();
        const int id = m_scene.addWithImages(std::move(b));
        const size_t images = m_scene.items().size() - before - 1;
        m_scene.select({id});
        m_pts.clear();
        m_mode = Mode::Edit;  // as the tool: drag its points next
        if (images) return "Tube made, with its mirror image" + std::string(images > 1 ? "s" : "") + "; drag its points (Edit), or D to draw another.";
        return "Tube made; drag its points (Edit), or D to draw another.";
    }

    // Esc with nothing else to drop, the panel's Leave: the lab ends, its balloons kept for the next BalloonLab.
    Step leave()
    {
        const int n = m_scene.pending();
        if (!n) return {Step::State::Cancelled, {}, m_scene.items().empty() ? "The balloon lab was left." : "The balloon lab was left; nothing was changed."};
        return {Step::State::Cancelled, {},
                "The balloon lab was left; its " + std::to_string(n) + (n == 1 ? " balloon is" : " balloons are") +
                    " kept (BalloonLab goes on with them, saved with the file; Convert makes them objects)."};
    }

    Step convert(CommandContext& ctx)
    {
        if (!m_pts.empty()) finishTube();
        if (m_scene.items().empty() && !m_scene.pending()) return {Step::State::Done, {}, "The balloon lab was left; it had no balloons."};
        std::string report;
        ctx.doc.setLabHidden({});  // shown again, so they can be selected
        // Kept with its undo: Undo of this step brings the balloons back to the lab as they are now.
        keepSession();
        m_converted = true;
        const std::string was = m_scene.toJson();
        const auto ids = m_scene.convert(ctx.doc, m_o.nurbs, &report);
        ctx.doc.convertBalloonLab(was);
        std::vector<ObjectId> tubes;
        for (auto id : ids)
            if (const Object* o = ctx.doc.find(id); o && o->geometry && balloonInfo(*o->geometry)) tubes.push_back(id);
        ctx.doc.setSelection(tubes);
        m_scene.clear();  // made: nothing left to keep
        m_kept = m_scene.revision();
        return {Step::State::Done, {}, "Converted: " + report};
    }

    void keepSession()
    {
        std::string json = m_scene.toJson();
        if (json.empty() && !m_doc->balloonLabSession()) return;
        auto s = json.empty() ? nullptr : std::make_shared<BalloonLabSession>();
        if (s) s->scene = m_scene, s->json = std::move(json), s->documentSteps = m_doc->undoCount();
        m_doc->setBalloonLabSession(std::move(s));
    }

    // ---- symmetry

    // The planes as set now; the document's balloons that are images of the lab's come in too. What it means, in words.
    std::string symmetryOn(CommandContext& ctx)
    {
        BalloonSettings& st = balloonSettings();
        m_scene.setSymmetry(m_o.symmetry, st.center);
        if (!m_o.symmetry) return "Symmetry off.";
        m_o.symmetryLast = m_o.symmetry;
        std::vector<int> all;
        for (const LabBalloon& b : m_scene.items()) all.push_back(b.id);
        m_scene.takePartners(ctx.doc, all);
        std::string at;
        for (int a = 0; a < 3; ++a)
            if (m_o.symmetry & (1 << a)) at += std::string(at.empty() ? "" : ", ") + char('x' + a) + " = " + num(st.center[a]);
        std::string msg = "Symmetry " + balloonSymmetryName(m_o.symmetry) + " (" + at + "): both sides are drawn and changed together.";
        if (const int n = m_scene.lonely())
            msg += " " + std::to_string(n) + (n == 1 ? " balloon has" : " balloons have") +
                   " no mirror image here and change alone; Mirror makes one.";
        return msg;
    }

    // A point the mouse gave, within 8 pixels of a symmetry plane: on it.
    ON_3dPoint ontoPlane(const CommandContext& ctx, const ON_3dPoint& p) const
    {
        const BalloonSettings& st = balloonSettings();
        const double px = m_o.symmetry && ctx.pixelSize ? ctx.pixelSize(p) : 0;
        return px > 0 ? balloonOntoSymmetry(p, m_o.symmetry, st.center, 8 * px) : p;
    }

    // The planes' outlines round the balloons, and the images of the selected balloons, which change with them.
    void symmetryPreview(const CommandContext& ctx, Preview& pv) const
    {
        const BalloonSettings& st = balloonSettings();
        if (!m_o.symmetry) return;
        if (m_scene.selected().size() <= 60) {
            PreviewMarks mk;
            mk.color = ON_Color(255, 222, 130);  // paler than the selected
            mk.width = 1.8f;
            std::vector<int> done;
            for (int id : m_scene.selected())
                for (const auto& p : m_scene.partners(id)) {
                    const LabBalloon* b = m_scene.find(p.id);
                    if (!b || b->hidden || m_scene.isSelected(p.id) || std::find(done.begin(), done.end(), p.id) != done.end()) continue;
                    done.push_back(p.id);
                    if (b->sphere)
                        for (const ON_3dVector& n : {ON_3dVector::ZAxis, ON_3dVector::XAxis, ON_3dVector::YAxis})
                            mk.curves.push_back(std::make_shared<ON_ArcCurve>(ON_Circle(ON_Plane(b->center, n), b->radius * 1.02)));
                    else if (auto c = m_scene.centerline(*b)) mk.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
                }
            if (!mk.curves.empty()) pv.marks.push_back(std::move(mk));
        }
        // As large as what is there, in steps, so the outline does not creep while a balloon grows.
        ON_BoundingBox bb = m_scene.box({});
        if (!bb.IsValid()) bb = ON_BoundingBox(st.center, st.center);
        const double px = ctx.pixelSize ? ctx.pixelSize(st.center) : 0;
        double half = std::max(10 * m_o.radius, 120 * px);
        for (int a = 0; a < 3; ++a) half = std::max({half, 1.15 * (bb.m_max[a] - st.center[a]), 1.15 * (st.center[a] - bb.m_min[a])});
        half = std::pow(2.0, std::ceil(2 * std::log2(half)) / 2);
        for (int a = 0; a < 3; ++a) {
            if (!(m_o.symmetry & (1 << a))) continue;
            const ON_3dVector u = half * balloonAxis((a + 1) % 3), v = half * balloonAxis((a + 2) % 3);
            PreviewMarks frame;
            frame.color = a == 0 ? ON_Color(205, 70, 70) : a == 1 ? ON_Color(70, 160, 80) : ON_Color(70, 110, 210);
            frame.width = 1.6f;
            frame.dashed = true;
            const ON_3dPoint c = st.center, q[4] = {c - u - v, c + u - v, c + u + v, c - u + v};
            for (int k = 0; k < 4; ++k) frame.curves.push_back(std::make_shared<ON_LineCurve>(q[k], q[(k + 1) % 4]));
            frame.curves.push_back(std::make_shared<ON_LineCurve>(c - u, c + u));
            frame.curves.push_back(std::make_shared<ON_LineCurve>(c - v, c + v));
            pv.marks.push_back(std::move(frame));
        }
    }

    // ---- Mirror

    std::string mirrorAcross(const ON_Plane& plane)
    {
        if (m_scene.selected().empty()) return "Select balloons to mirror first (Select, then click them).";
        int same = 0;
        const int n = m_scene.mirror(plane, &same);
        std::string msg = n ? std::to_string(n) + (n == 1 ? " balloon" : " balloons") + " mirrored." : std::string();
        if (same)
            msg += std::string(msg.empty() ? "" : " ") + (same == 1 ? "1 balloon has its" : std::to_string(same) + " balloons have their") +
                   " mirror image there already: not copied.";
        return msg;
    }

    // Square to the view's construction plane, through the line. None: the two points are one there.
    std::optional<ON_Plane> mirrorPlane(const ON_3dPoint& to) const
    {
        ON_3dVector d = to - m_mirrorFrom;
        d -= (d * m_mirrorPlane.zaxis) * m_mirrorPlane.zaxis;
        if (!to.IsValid() || d.Length() < 1e-9 * std::max(1.0, m_mirrorFrom.MaximumCoordinate()) || !d.Unitize()) return std::nullopt;
        return ON_Plane(m_mirrorFrom, ON_CrossProduct(d, m_mirrorPlane.zaxis));
    }

    void mirrorPreview(const ON_3dPoint& to, Preview& pv) const
    {
        const auto plane = mirrorPlane(to);
        pv.markers.push_back(m_mirrorFrom);
        if (!plane) return;
        pv.dots.push_back(to);
        pv.curves.push_back(std::make_shared<ON_LineCurve>(m_mirrorFrom, to));
        size_t meshes = 0;
        for (int id : m_scene.selected()) {
            const LabBalloon* b = m_scene.find(id);
            if (!b || b->hidden) continue;
            const LabBalloon n = m_scene.mirrored(*b, *plane);
            const ON_Color c = b->color != ON_Color::UnsetColor ? b->color : b->shown != ON_Color::UnsetColor ? b->shown : kDefault;
            if (n.sphere) {
                pv.meshes.push_back({balloonSphereMesh(n.center, n.radius, 12), c});
            } else if (auto line = m_scene.centerline(n)) {
                if (++meshes <= 60) pv.meshes.push_back({balloonTubeMesh(balloonPath(*line), n.radius, n.capStart, n.capEnd, 10), c});
                else pv.curves.push_back(std::shared_ptr<const ON_Curve>(line.release()));  // many: their lines
            }
        }
    }

    Step mirrorTo(const ON_3dPoint& p)
    {
        const auto plane = mirrorPlane(p);
        if (!plane) return cont(prompt(), "The two points are one: click the end of the mirror line elsewhere.");
        m_ask = Ask::None;
        const std::string msg = mirrorAcross(*plane);  // first: the prompt shows what is selected then
        return cont(prompt(), msg);
    }

    // While Mirror asks. None: not its input (another word, which ends it).
    std::optional<Step> mirrorInput(CommandContext& ctx, const Input& in)
    {
        if (in.kind == Input::Kind::Escape) {
            m_ask = Ask::None;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) {  // never Convert by a stray Enter here
            if (m_ask != Ask::MirrorWhat) return cont(prompt());
            if (m_scene.selected().empty()) return cont(prompt(), "Click the balloons to mirror first.");
            m_ask = Ask::MirrorFrom;
            return cont(prompt());
        }
        auto from = [&](const ON_3dPoint& p) {
            if (!p.IsValid()) return;
            m_mirrorFrom = p;
            m_mirrorPlane = ctx.cplane;
            m_ask = Ask::MirrorTo;
        };
        if (in.kind == Input::Kind::Text) {
            if (m_ask == Ask::MirrorWhat) return std::nullopt;
            for (const char* a : {"X", "Y", "Z"})
                if (is(a, in.text)) {
                    const std::string msg = word(ctx, std::string("Mirror=") + a);
                    return cont(prompt(), msg);
                }
            const auto p = parsePoint(in.text, ctx.cplane, m_ask == Ask::MirrorTo ? std::optional<ON_3dPoint>(m_mirrorFrom) : ctx.lastPoint);
            if (!p) return std::nullopt;
            if (m_ask == Ask::MirrorTo) return mirrorTo(*p);
            from(*p);
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Point && in.point.IsValid()) {
            if (m_ask == Ask::MirrorWhat) pickForMirror(ctx);  // a typed or AI click
            else if (m_ask == Ask::MirrorTo) return mirrorTo(in.point);
            else from(in.point);
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Drag && in.part == 2 && m_ask == Ask::MirrorWhat && in.text.find("click") != std::string::npos)
            pickForMirror(ctx);
        return cont(prompt());
    }

    void pickForMirror(CommandContext& ctx)
    {
        std::string why;
        if (const int id = ctx.cursorRay ? take(ctx, *ctx.cursorRay, nullptr, &why, true) : 0) m_scene.toggle(id);
    }

    // ---- the mouse

    std::string click(CommandContext& ctx, const ON_3dPoint& at, bool shift)
    {
        if (m_break) {
            if (!ctx.cursorRay) return "Click on a tube.";
            BalloonHit h;
            std::string why;
            const int id = take(ctx, *ctx.cursorRay, &h, &why);
            if (!id) return why.empty() ? "Click on a tube." : why;
            return m_scene.breakAt(id, h.point, &why) ? "Broken (round ends both sides)." : why;
        }
        if (m_mode == Mode::Draw) {
            const auto p = drawPoint(ctx, at);
            if (!p.first.IsValid()) return {};
            m_pts.push_back(p.first);
            ctx.lastPoint = p.first;
            return p.second ? "On a balloon." : "";
        }
        std::string why;
        const size_t before = m_scene.items().size();
        const int id = ctx.cursorRay ? take(ctx, *ctx.cursorRay, nullptr, &why, shift) : 0;
        if (!id) {
            if (!shift) m_scene.select({});
            return why;
        }
        if (shift) m_scene.toggle(id);
        else m_scene.select({id});
        brushFrom(m_scene.selected());
        return m_scene.items().size() > before ? "Taken into the lab; Convert changes it in place." : "";
    }

    // The selected balloons' point nearest the ray, within 10 pixels: (balloon, index; -1 a sphere's centre).
    std::optional<std::pair<int, int>> handleUnder(const CommandContext& ctx) const
    {
        if (!ctx.cursorRay) return std::nullopt;
        std::optional<std::pair<int, int>> best;
        double bestD = 1e300;
        auto test = [&](int id, int k, const ON_3dPoint& p) {
            double t = 0;
            if (!ctx.cursorRay->ClosestPointTo(p, &t)) return;
            const double d = ctx.cursorRay->PointAt(t).DistanceTo(p);
            const double px = ctx.pixelSize ? ctx.pixelSize(p) : 0;
            const double tol = px > 0 ? 10 * px : 0.02 * std::max(1.0, p.DistanceTo(ctx.cursorRay->from));
            if (d <= tol && d < bestD) bestD = d, best = std::make_pair(id, k);
        };
        for (int id : m_scene.selected()) {
            const LabBalloon* b = m_scene.find(id);
            if (!b || b->hidden) continue;
            if (b->sphere) test(id, -1, b->center);
            for (size_t k = 0; k < b->points.size(); ++k) test(id, int(k), b->points[k]);
        }
        return best;
    }

    std::string drag(CommandContext& ctx, const Input& in)
    {
        const bool shift = in.text.find("shift") != std::string::npos;
        const bool isClick = in.text.find("click") != std::string::npos;
        if (!ctx.cursorRay) return {};
        const ON_Line ray = *ctx.cursorRay;
        ON_3dVector look = ray.Direction();
        look.Unitize();
        if (in.part == 0) {
            m_drag = Drag::Click;
            m_scene.holdPartners(true);
            if (m_break || m_mode == Mode::Draw || m_mode == Mode::Select) return {};
            if (m_mode == Mode::Edit)
                if (const auto hd = handleUnder(ctx)) {
                    const LabBalloon* b = m_scene.find(hd->first);
                    m_dragId = hd->first;
                    m_handle = hd->second;
                    const ON_3dPoint p = hd->second < 0 ? b->center : b->points[size_t(hd->second)];
                    m_plane = ON_Plane(p, look);
                    m_drag = Drag::Handle;
                    m_moved = false;
                    return {};
                }
            if (m_mode == Mode::Move)
                if (BalloonHit h; const int id = take(ctx, ray, &h, nullptr, shift)) {
                    if (!m_scene.isSelected(id)) {
                        if (shift) m_scene.toggle(id);
                        else m_scene.select({id});
                        brushFrom(m_scene.selected());
                    }
                    m_dragId = id;
                    m_scene.holdPartners(true);  // it may have come in just now
                    m_plane = ON_Plane(h.point, look);
                    m_last = h.point;
                    m_drag = Drag::Move;
                    m_moved = false;
                    return {};
                }
            return {};
        }
        auto onPlane = [&](ON_3dPoint& out) {
            double t = 0;
            if (!ON_Intersect(ray, m_plane, &t)) return false;
            out = ray.PointAt(t);
            return true;
        };
        if (m_drag == Drag::Handle) {
            ON_3dPoint p;
            if (onPlane(p))
                if (const LabBalloon* b = m_scene.find(m_dragId)) {
                    if (!m_moved) m_scene.record(), b = m_scene.find(m_dragId);  // recorded once it really moves
                    m_moved = true;
                    m_scene.movePoint(b->id, m_handle, ontoPlane(ctx, p));
                }
            if (in.part == 2) m_drag = Drag::None;
            return {};
        }
        if (m_drag == Drag::Move) {
            ON_3dPoint p;
            if (onPlane(p) && p.DistanceTo(m_last) > 0) {
                if (!m_moved) m_scene.record();
                m_scene.moveSelected(ON_Xform::TranslationTransformation(p - m_last), false, m_dragId);
                m_last = p;
                m_moved = true;
            }
            if (in.part == 2) m_drag = Drag::None;
            return {};
        }
        if (in.part == 2) {
            m_drag = Drag::None;
            if (isClick) return click(ctx, in.point, shift);
        }
        return {};
    }

    BalloonLabScene m_scene;
    Document* m_doc = nullptr;
    // The document's balloons as shapes for the mouse ray, read again when the document changed.
    mutable std::vector<BalloonShape> m_shapes;
    mutable unsigned long m_shapesAt = 0;
    mutable bool m_shapesRead = false;
    BalloonSettings m_o;
    ON_Plane m_cplane = ON_xy_plane;
    Mode m_mode = Mode::Draw;
    bool m_break = false, m_confirm = false, m_moved = false, m_quietKeep = false;
    int m_kept = 0;
    std::vector<ON_3dPoint> m_pts;
    std::string m_pending;
    Drag m_drag = Drag::None;
    int m_dragId = 0, m_handle = 0;
    ON_Plane m_plane;
    ON_3dPoint m_last;
    double m_nudge = 0.1;
    Ask m_ask = Ask::None;
    ON_3dPoint m_mirrorFrom;
    ON_Plane m_mirrorPlane;
    bool m_converted = false;  // the session kept is the one Convert's undo needs
    struct Same {
        std::string option;
        int revision = -1;
        std::vector<int> ids;
    } m_same;  // the setting last put on the selected
};

}  // namespace dn

DN_COMMAND("BalloonLab", dn::BalloonLabCommand())
