// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SDFNew, SDFAdd, SDFEdit, SDFPushPull, SDFFromObjects and SDFToMesh (docs/commands/sdf.md, batch 23): DNURBS's own
// commands for SDF objects (core/Sdf.h).
//
// SDFEdit and SDFPushPull keep their own undo (recordsUndo false): every change typed (or made by the SDF panel, which
// only types SDFEdit's options) is one undo step. A change typed with a leading "~" (the panel's sliders and the gumball
// while dragging) is shown at once, meshed coarsely, without recording; the same change typed without it puts the object
// back as it was, then makes the change at the full resolution as one undo step.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Meshing.h"
#include "core/MeshHealth.h"
#include "core/PointInput.h"
#include "core/QuadRemesh.h"
#include "core/Sdf.h"
#include "core/SdfExact.h"
#include "core/SdfFaceCue.h"
#include "core/VoxelField.h"
#include "core/SdfNurbs.h"
#include "core/SdfSubD.h"
#include "core/Tr.h"

namespace dn {

namespace {

// A curve's length, from points along it (enough to pick how many points an outline gets).
inline double sampledLength(const ON_Curve& c)
{
    double len = 0;
    ON_3dPoint prev = c.PointAtStart();
    for (int i = 1; i <= 256; ++i) {
        const ON_3dPoint p = c.PointAt(c.Domain().ParameterAt(i / 256.0));
        len += p.DistanceTo(prev);
        prev = p;
    }
    return len;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}
bool isExactly(const std::string& typed, const char* name) { return lower(typed) == lower(name); }
std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}
std::pair<std::string, std::string> splitOption(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}
std::vector<double> numbers(const std::string& text)
{
    std::vector<double> out;
    std::string cur;
    for (char c : text + ",") {
        if (c == ',' || c == ' ' || c == ';') {
            if (!cur.empty()) {
                const auto v = parseNumber(cur);
                if (!v) return {};
                out.push_back(*v);
                cur.clear();
            }
        } else {
            cur += c;
        }
    }
    return out;
}
std::optional<int> axisNamed(const std::string& t)
{
    const std::string s = lower(t);
    if (s == "x" || s == "0") return 0;
    if (s == "y" || s == "1") return 1;
    if (s == "z" || s == "2") return 2;
    return std::nullopt;
}

const SdfShape kAddable[] = {SdfShape::Sphere, SdfShape::Box,   SdfShape::Cylinder, SdfShape::Capsule, SdfShape::Cone,
                             SdfShape::Torus,  SdfShape::Plane, SdfShape::Extrude,  SdfShape::Revolve};
const char* const kShapeChoices = "Sphere|Box|Cylinder|Capsule|Cone|Torus|Plane|Extrude|Revolve";

std::optional<SdfShape> addableNamed(const std::string& t)
{
    for (SdfShape s : kAddable)
        if (isOption(t, sdfShapeName(s)) && t.size() >= 2) return s;
    if (isOption(t, "Ball")) return SdfShape::Sphere;
    return std::nullopt;
}
std::optional<SdfOp> opPrefixed(const std::string& t)
{
    for (int i = 0; i <= int(SdfOp::Deboss); ++i)
        if (t.size() >= 2 && isOption(t, sdfOpName(SdfOp(i)))) return SdfOp(i);
    return sdfOpNamed(t);
}

// Card SDFR-2: the prompts' options marked with what their values are (OptionState::kind), so an option clicked on the
// command line asks for its value (a list for the named ones, a number, a word) and the value typed next goes to it.
void markSdfOptions(Prompt& p)
{
    using K = OptionState::Kind;
    for (OptionState& o : p.options) {
        const std::string n = lower(o.name);
        if (n == "shape") o.kind = K::Choice, o.choices = {"Sphere", "Box", "Cylinder", "Capsule", "Cone", "Torus", "Plane", "Extrude", "Revolve"};
        else if (n == "op") {
            o.kind = K::Choice, o.choices.clear();
            for (int i = 0; i <= int(SdfOp::Deboss); ++i) o.choices.push_back(sdfOpName(SdfOp(i)));
        } else if (n == "style") o.kind = K::Choice, o.choices = {"Round", "Chamfer", "Stairs"};
        else if (n == "output") o.kind = K::Choice, o.choices = {"Mesh", "SubD", "NURBS"};
        else if (n == "keep") o.kind = K::Choice, o.choices = {"None", "Exact"};
        else if (n == "blend" || n == "steps" || n == "cells" || n == "quads") o.kind = K::Number;
        else if (n == "resolution" || n == "thickness") o.kind = K::Text;  // a number, or Object / Auto
        else if (o.value == "Yes" || o.value == "No") o.kind = K::Toggle;
    }
}

// The SDF objects selected.
std::vector<ObjectId> selectedSdf(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && o->geometry && isSdf(*o->geometry)) ids.push_back(id);
    return ids;
}

std::optional<SdfObject> sdfIn(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o && o->geometry ? sdfOf(*o->geometry) : std::nullopt;
}

// A part's frame in the model: where it sits and which way its axes point (unit length).
ON_Plane frameOf(const SdfObject& o, const SdfPath& p)
{
    const ON_Xform x = o.toWorld * sdfToTree(o.tree, p);
    ON_3dVector ax = x * ON_3dVector::XAxis, ay = x * ON_3dVector::YAxis;
    ax.Unitize(), ay.Unitize();
    // A sampled part (SDFFromObjects) keeps its grid in the model's place, so its own origin is the model's: the
    // gumball goes to the middle of what it was sampled from (else of its grid) instead.
    ON_3dPoint at = ON_3dPoint::Origin;
    if (const SdfNode* n = sdfAt(o.tree, p); n && n->shape == SdfShape::Field) {
        ON_BoundingBox b;
        if (n->source) b = n->source->BoundingBox();
        if (!b.IsValid() && n->field && n->field->count() > 0) {
            const ScalarGrid& g = *n->field;
            b.Set(g.origin, FALSE);
            b.Set(g.node(g.nx - 1, g.ny - 1, g.nz - 1), TRUE);
        }
        if (b.IsValid()) at = b.Center();
    }
    ON_Plane pl(x * at, ax, ay);
    return pl;
}

// The part's own transform given its frame in the model (keeping its scale as it was).
ON_Xform partXformFor(const SdfObject& o, const SdfPath& p, const ON_Xform& worldMove)
{
    // New own-to-parent: parent^-1 * toWorld^-1 * worldMove * toWorld * parent * own.
    SdfPath parent(p.begin(), p.end() - 1);
    const ON_Xform toParentWorld = o.toWorld * sdfToTree(o.tree, parent);
    const SdfNode* n = sdfAt(o.tree, p);
    return toParentWorld.Inverse() * worldMove * toParentWorld * n->xform;
}

struct AddSettings {
    SdfShape shape = SdfShape::Sphere;
    SdfOp op = SdfOp::Union;
    double blend = 0;
    SdfBlendStyle style = SdfBlendStyle::Round;
    int steps = 4;
    double size = 10;
};
AddSettings& addSettings()
{
    static AddSettings s;
    return s;
}

// Closed planar curves as loops in one plane (the first curve's), as polylines within `tol`. The plane, or nothing with
// `why`.
std::optional<ON_Plane> loopsOfCurves(const Document& doc, const std::vector<ObjectId>& ids, double tol,
                                      std::vector<std::vector<ON_3dPoint>>& loops, std::string& why)
{
    std::optional<ON_Plane> plane;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        const auto* c = o && o->geometry ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) continue;
        if (!c->IsClosed()) {
            why = tr("Only closed curves make an outline.");
            continue;
        }
        ON_Plane pl;
        if (!c->IsPlanar(&pl, tol)) {
            why = tr("Only planar curves make an outline.");
            continue;
        }
        if (!plane) plane = pl;
        std::vector<ON_3dPoint> pts;
        const ON_Interval dom = c->Domain();
        // Points along the curve, closer where it bends.
        const int n = std::clamp(int(sampledLength(*c) / std::max(tol * 50, 1e-9)), 32, 2048);
        for (int i = 0; i < n; ++i) pts.push_back(c->PointAt(dom.ParameterAt(double(i) / n)));
        loops.push_back(std::move(pts));
    }
    if (!plane && why.empty()) why = tr("Select closed planar curves.");
    return plane;
}

// ---------------------------------------------------------------- SDFNew, SDFAdd

class SdfAddCommand : public Command {
public:
    explicit SdfAddCommand(bool alwaysNew) : m_new(alwaysNew), m_s(addSettings()) {}
    const char* name() const override { return m_new ? "SDFNew" : "SDFAdd"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        m_stage = Stage::Centre;
        if (needsCurves()) m_stage = Stage::Curves;
        if (!m_new) {
            const auto ids = selectedSdf(ctx.doc);
            if (ids.size() == 1) m_target = ids[0];
            // 修正 2026-11-19 (user: SDFAdd sometimes did nothing): with no SDF object (or several) selected it used to
            // make a new object without saying so. Now it asks which one to add to (Enter: a new one), when there is any.
            else if (anySdf(ctx.doc)) {
                m_stage = Stage::Target;
                ctx.doc.clearSelection();
            }
        }
        return cont(prompt(ctx), m_target ? tr("Adding to the selected SDF object.") : std::string());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            // A number at the size stage is the size; else an option.
            if (m_stage == Stage::Size || m_stage == Stage::Height) {
                if (const auto v = parseNumber(in.text); v && *v > 0) return finishSize(ctx, *v);
            }
            // Coordinates typed where a point is asked for.
            if (m_stage != Stage::Curves && in.text.find('=') == std::string::npos)
                if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return input(ctx, Input::picked(*p));
            const SdfShape before = m_s.shape;
            if (!option(in.text)) return cont(prompt(ctx), tr("Unknown input: \"%1\"", in.text));
            if (m_s.shape != before && (m_stage == Stage::Centre || m_stage == Stage::Curves)) {
                m_stage = needsCurves() ? Stage::Curves : Stage::Centre;
                ctx.doc.clearSelection();
                if (!m_new && m_target) ctx.doc.setSelection({m_target});
            }
            return cont(prompt(ctx));
        }
        switch (m_stage) {
        case Stage::Target: {
            const Stage next = needsCurves() ? Stage::Curves : Stage::Centre;
            if (in.kind == Input::Kind::Enter) {
                m_stage = next;
                return cont(prompt(ctx), tr("A new SDF object."));
            }
            if (in.kind != Input::Kind::Point) return cont(prompt(ctx));
            if (const auto id = sdfUnder(ctx)) {
                m_target = *id;
                m_stage = next;
                if (next == Stage::Centre) ctx.doc.setSelection({m_target});
                return cont(prompt(ctx), tr("Adding to the selected SDF object."));
            }
            return cont(prompt(ctx), tr("Click an SDF object, or press Enter for a new one."));
        }
        case Stage::Curves: {
            if (in.kind != Input::Kind::Enter) return cont(prompt(ctx));
            std::vector<ObjectId> ids;
            for (ObjectId id : ctx.doc.selected())
                if (const Object* o = ctx.doc.find(id); o && o->geometry && ON_Curve::Cast(o->geometry.get())) ids.push_back(id);
            m_loops3d.clear();
            std::string why;
            const auto plane = loopsOfCurves(ctx.doc, ids, ctx.doc.absoluteTolerance(), m_loops3d, why);
            if (!plane || m_loops3d.empty()) return cont(prompt(ctx), why);
            m_plane = *plane;
            m_curves = ids;
            if (m_s.shape == SdfShape::Extrude) {
                // The outline's plane faces the construction plane's way when it can.
                if (m_plane.Normal() * ctx.cplane.Normal() < 0) m_plane.Flip();
                m_stage = Stage::Height;
            } else {
                m_stage = Stage::AxisStart;
            }
            return cont(prompt(ctx));
        }
        case Stage::Centre:
            if (in.kind == Input::Kind::Enter) return cont(prompt(ctx), tr("Pick the part's centre."));
            if (in.kind != Input::Kind::Point) return cont(prompt(ctx));
            m_centre = in.point;
            m_plane = ctx.cplane;
            m_plane.SetOrigin(in.point);
            if (m_s.shape == SdfShape::Plane) return finish(ctx, makePart(1));
            m_stage = Stage::Size;
            return cont(prompt(ctx));
        case Stage::Size:
            if (in.kind == Input::Kind::Enter) return finishSize(ctx, m_s.size);
            if (in.kind != Input::Kind::Point) return cont(prompt(ctx));
            return finishSize(ctx, sizeFromPoint(in.point));
        case Stage::Height:
            if (in.kind == Input::Kind::Enter) return finishSize(ctx, m_s.size);
            if (in.kind != Input::Kind::Point) return cont(prompt(ctx));
            {
                const double h = (in.point - m_plane.origin) * m_plane.Normal();
                if (std::abs(h) < 1e-9) return cont(prompt(ctx), tr("The height cannot be 0."));
                if (h < 0) m_plane.Flip();
                return finishSize(ctx, std::abs(h));
            }
        case Stage::AxisStart:
            if (in.kind != Input::Kind::Point) return cont(prompt(ctx));
            m_axisStart = in.point;
            m_stage = Stage::AxisEnd;
            return cont(prompt(ctx));
        case Stage::AxisEnd: {
            if (in.kind != Input::Kind::Point) return cont(prompt(ctx));
            ON_3dVector z = in.point - m_axisStart;
            if (!z.Unitize()) return cont(prompt(ctx), tr("The axis needs two different points."));
            return finishRevolve(ctx, z);
        }
        }
        return cont(prompt(ctx));
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        // Card SDF-PP: the SDF object a click would add to, named under the cursor.
        if (m_stage == Stage::Target && ctx.cursorRay) {
            if (const auto under = sdfSurfaceUnder(ctx.doc, *ctx.cursorRay)) {
                pv.markers.push_back(under->at);
                pv.labels.emplace_back(under->at, tr("Add the part to this SDF object"));
            }
            return pv;
        }
        if (m_stage == Stage::Size && cursor.IsValid()) {
            const double r = sizeFromPoint(cursor);
            if (r > 0) {
                pv.guides.push_back(circleGuide(m_plane.origin, m_plane.Normal(), m_plane.xaxis, m_s.shape == SdfShape::Box ? r / 2 : r));
                // The part as it would be, meshed coarsely.
                SdfObject o = base(ctx.doc);
                SdfNode p = makePart(r);
                p.xform = o.toWorld.Inverse() * p.xform;
                o.tree.root.children.push_back(p);
                o.tree.resolution = o.tree.coarse;
                SdfMeshSettings s;
                s.resolution = 48;
                ON_Mesh m = sdfMesh(o.tree, s);
                if (m.FaceCount()) {
                    m.Transform(o.toWorld);
                    pv.meshes.push_back({std::make_shared<const DisplayMesh>(displayOf(m)), ON_Color(120, 170, 220)});
                }
            }
        }
        if (m_stage == Stage::AxisEnd && cursor.IsValid()) pv.guides.push_back({m_axisStart, cursor});
        return pv;
    }

private:
    enum class Stage { Target, Curves, Centre, Size, Height, AxisStart, AxisEnd };
    bool m_new;
    AddSettings m_s;  // this run's settings, remembered for the next run when it finishes
    ObjectId m_target = 0;
    Stage m_stage = Stage::Centre;
    ON_3dPoint m_centre, m_axisStart;
    ON_Plane m_plane = ON_xy_plane;
    std::vector<std::vector<ON_3dPoint>> m_loops3d;
    std::vector<ObjectId> m_curves;

    bool needsCurves() const { return m_s.shape == SdfShape::Extrude || m_s.shape == SdfShape::Revolve; }

    static bool anySdf(const Document& doc)
    {
        for (const Object& o : doc.objects())
            if (o.geometry && doc.isVisible(o) && isSdf(*o.geometry)) return true;
        return false;
    }
    // The SDF object whose surface the cursor's ray meets first.
    static std::optional<ObjectId> sdfUnder(const CommandContext& ctx)
    {
        if (!ctx.cursorRay) return std::nullopt;
        std::optional<ObjectId> best;
        double bestT = 1e300;
        for (const Object& ob : ctx.doc.objects()) {
            if (!ob.geometry || !ctx.doc.isVisible(ob) || !ctx.doc.isSelectable(ob)) continue;
            const auto o = sdfOf(*ob.geometry);
            if (!o) continue;
            ON_Line local = *ctx.cursorRay;
            local.Transform(o->toWorld.Inverse());
            const auto hit = sdfRayHit(o->tree, local);
            if (!hit) continue;
            const double t = (o->toWorld * hit->point - ctx.cursorRay->from) * ctx.cursorRay->Direction();
            if (t < bestT) bestT = t, best = ob.id;
        }
        return best;
    }

    double sizeFromPoint(const ON_3dPoint& p) const
    {
        ON_3dVector d = p - m_plane.origin;
        d -= (d * m_plane.Normal()) * m_plane.Normal();
        const double r = d.Length();
        return m_s.shape == SdfShape::Box ? 2 * std::max(std::abs(d * m_plane.xaxis), std::abs(d * m_plane.yaxis)) : r;
    }

    // The object being added to (its tree and place), or a new one.
    SdfObject base(const Document& doc) const
    {
        if (m_target)
            if (auto o = sdfIn(doc, m_target)) return *o;
        return SdfObject{};
    }

    // The part (its own space -> the model) for a size: radius, or a box's side.
    SdfNode makePart(double size) const
    {
        const AddSettings& s = m_s;
        SdfNode n = sdfDefaultPart(s.shape, s.shape == SdfShape::Box ? size / 2 : size);
        if (s.shape == SdfShape::Capsule) n.size = ON_3dVector(size, size, 4 * size);
        if (s.shape == SdfShape::Cone) n.size = ON_3dVector(size, 0, 2 * size);
        if (s.shape == SdfShape::Cylinder) n.size = ON_3dVector(size, size, 2 * size);
        if (s.shape == SdfShape::Torus) n.size = ON_3dVector(size, size * 0.3, 0);
        ON_Xform x;
        x.ChangeBasis(m_plane, ON_xy_plane);
        // A capsule and a cone stand on the point; a box and a cylinder are centred on it, as a sphere is (batch 31C,
        // docs/commands/ai_native_plan_check.md: they stood on it before; parts already made keep their place).
        double lift = 0;
        if (s.shape == SdfShape::Capsule || s.shape == SdfShape::Cone) lift = n.size.z / 2;
        n.xform = x * ON_Xform::TranslationTransformation(0, 0, lift);
        n.op = s.op;
        n.blend = s.blend;
        n.blendStyle = s.style;
        n.steps = s.steps;
        return n;
    }

    Step finishSize(CommandContext& ctx, double size)
    {
        if (!(size > 0)) return cont(prompt(ctx), tr("The size must be more than 0."));
        m_s.size = size;
        if (m_stage == Stage::Height) {
            SdfNode n = sdfDefaultPart(SdfShape::Extrude, 1);
            n.size = ON_3dVector(1, 1, size);
            std::vector<std::vector<ON_2dPoint>> loops;
            for (const auto& l : m_loops3d) {
                std::vector<ON_2dPoint> out;
                for (const ON_3dPoint& p : l) {
                    double u = 0, v = 0;
                    m_plane.ClosestPointTo(p, &u, &v);
                    out.emplace_back(u, v);
                }
                loops.push_back(std::move(out));
            }
            n.loops = std::move(loops);
            ON_Xform x;
            x.ChangeBasis(m_plane, ON_xy_plane);
            n.xform = x;
            n.op = m_s.op;
            n.blend = m_s.blend;
            return finish(ctx, n);
        }
        return finish(ctx, makePart(size));
    }

    Step finishRevolve(CommandContext& ctx, const ON_3dVector& z)
    {
        // The axis' frame: z along it, x towards the profile.
        ON_3dPoint far = m_loops3d[0][0];
        ON_3dVector x = far - m_axisStart;
        x -= (x * z) * z;
        if (!x.Unitize()) x.PerpendicularTo(z), x.Unitize();
        const ON_Plane frame(m_axisStart, x, ON_CrossProduct(z, x));
        SdfNode n = sdfDefaultPart(SdfShape::Revolve, 1);
        for (const auto& l : m_loops3d) {
            std::vector<ON_2dPoint> out;
            for (const ON_3dPoint& p : l) {
                const ON_3dVector d = p - m_axisStart;
                const double along = d * z;
                const double r = (d - along * z).Length();
                out.emplace_back(r, along);
            }
            n.loops.push_back(std::move(out));
        }
        ON_Xform xf;
        xf.ChangeBasis(frame, ON_xy_plane);
        n.xform = xf;
        n.op = m_s.op;
        n.blend = m_s.blend;
        return finish(ctx, n);
    }

    Step finish(CommandContext& ctx, SdfNode part)
    {
        SdfObject o = base(ctx.doc);
        // The part's place into the tree's space.
        part.xform = o.toWorld.Inverse() * part.xform;
        if (o.tree.root.children.empty()) part.op = SdfOp::Union;
        const std::string shapeName = sdfShapeName(part.shape);
        part.name = sdfDefaultPart(part.shape, 1, &o.tree).name;
        o.tree.root.children.push_back(std::move(part));
        // Card SDF-DISP: sampled parts grown as far as the new part's blend reaches.
        const SdfFieldFit fit = sdfFitFieldsToBlends(o.tree);
        std::string fitNote;
        for (const std::string& n : fit.notes) fitNote += "\n" + n;
        if (fit.grown > 0) fitNote = "\n" + tr("Sampled %1 part(s) again with room for the blend.", fit.grown) + fitNote;
        const ON_Mesh m = sdfObjectMesh(o.tree, o.toWorld);
        if (m.FaceCount() == 0) {
            if (!m_target) return cancelled(tr("The part has no surface on its own (a plane cuts other parts: add it to an SDF object)."));
            return cancelled(tr("The SDF object would have no surface left."));
        }
        ObjectId id = m_target;
        if (id) ctx.doc.replace(id, m);
        else id = ctx.doc.add(m);
        if (!id) return cancelled(tr("The SDF object could not be made."));
        ctx.doc.setSelection({id});
        addSettings() = m_s;
        return done((m_target ? tr("Added a part: %1 (%2 faces).", shapeName, m.FaceCount())
                              : tr("Made an SDF object with a part: %1 (%2 faces).", shapeName, m.FaceCount())) +
                    fitNote);
    }

    Prompt prompt(const CommandContext&) const
    {
        Prompt p;
        const AddSettings& s = m_s;
        p.options = {{"Shape", sdfShapeName(s.shape)}, {"Op", sdfOpName(s.op)}, {"Blend", num(s.blend)}, {"Style", sdfBlendStyleName(s.style)}};
        if (s.style == SdfBlendStyle::Stairs) p.options.push_back({"Steps", std::to_string(s.steps)});
        switch (m_stage) {
        case Stage::Target:
            p.wantsRay = true;
            p.text = tr("Click the SDF object to add the part to (Enter: a new SDF object)");
            break;
        case Stage::Curves:
            p.selectObjects = true;
            p.selectKinds = SelectCurves;
            p.text = s.shape == SdfShape::Extrude ? tr("Select closed planar curves to extrude (one inside another is a hole). Press Enter when done")
                                                  : tr("Select a closed planar profile curve to revolve. Press Enter when done");
            break;
        case Stage::Centre:
            p.text = s.shape == SdfShape::Plane ? tr("Point on the cutting plane (the part is everything below the construction plane through it)")
            : (s.shape == SdfShape::Capsule || s.shape == SdfShape::Cone) ? tr("Centre of the part's base (%1)", sdfShapeName(s.shape))
                                                                          : tr("Centre of the part (%1)", sdfShapeName(s.shape));
            break;
        case Stage::Size:
            p.text = s.shape == SdfShape::Box        ? tr("Side length <%1>", num(s.size))
                     : s.shape == SdfShape::Cylinder ? tr("Radius <%1> (the height is twice the radius; SDFEdit SizeZ= changes it)", num(s.size))
                                                     : tr("Radius <%1>", num(s.size));
            p.options.clear();
            break;
        case Stage::Height:
            p.text = tr("Height <%1>", num(s.size));
            p.constrainTo = ON_Line(m_plane.origin, m_plane.origin + m_plane.Normal());
            p.options.clear();
            break;
        case Stage::AxisStart:
            p.text = tr("Start of the revolve axis");
            p.options.clear();
            break;
        case Stage::AxisEnd:
            p.text = tr("End of the revolve axis");
            p.options.clear();
            break;
        }
        markSdfOptions(p);  // card SDFR-2
        return p;
    }

    bool option(const std::string& text)
    {
        const auto [name, value] = splitOption(text);
        AddSettings& s = m_s;
        if (isOption(name, "Shape") && name.size() >= 2) {
            if (value.empty()) {
                // Shape on its own: the next one.
                for (size_t i = 0; i < std::size(kAddable); ++i)
                    if (kAddable[i] == s.shape) return s.shape = kAddable[(i + 1) % std::size(kAddable)], true;
                return true;
            }
            const auto sh = addableNamed(value);
            if (!sh) return false;
            s.shape = *sh;
            return true;
        }
        if (const auto sh = addableNamed(name); sh && value.empty()) return s.shape = *sh, true;
        if (isOption(name, "Op") && name.size() >= 2) {
            const auto o = opPrefixed(value);
            if (!o) return false;
            s.op = *o;
            return true;
        }
        if (isOption(name, "Blend") && name.size() >= 2) {
            const auto v = parseNumber(value);
            if (!v || *v < 0) return false;
            s.blend = *v;
            return true;
        }
        if (isOption(name, "Style") && name.size() >= 2) {
            if (value.empty()) {  // Style on its own: the next one
                s.style = SdfBlendStyle((int(s.style) + 1) % 3);
                return true;
            }
            const auto st = sdfBlendStyleNamed(value);
            if (!st) return false;
            s.style = *st;
            return true;
        }
        if (isOption(name, "Steps") && name.size() >= 3) {
            const auto v = parseNumber(value);
            if (!v || *v < 1) return false;
            s.steps = std::clamp(int(std::lround(*v)), 1, 64);
            return true;
        }
        return false;
    }
};

// ---------------------------------------------------------------- SDFEdit

class SdfEditCommand : public Command {
public:
    ~SdfEditCommand() override { sdfEditStateMutable().active = false; }
    const char* name() const override { return "SDFEdit"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        const auto ids = selectedSdf(ctx.doc);
        if (ids.size() == 1) {
            m_id = ids[0];
            read(ctx);
            if (!m_obj.tree.root.children.empty()) m_sel = {0};
            // 修正 2026-11-19 (user: the whole object stayed yellow, selected, while editing): the object is not shown
            // selected while it is edited (the gumball shows the chosen part); it is selected again at the end.
            ctx.doc.clearSelection();
        }
        std::istringstream words(args);
        for (std::string w; words >> w;)
            if (m_id) apply(ctx, w);
        return cont(prompt(ctx), m_id ? tr("Editing the SDF object: choose a part (click it), change it here or in the SDF panel. Enter ends.")
                                      : std::string());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (!m_id) {
            if (in.kind == Input::Kind::Escape) return end(ctx, true);
            if (in.kind == Input::Kind::Enter) {
                const auto ids = selectedSdf(ctx.doc);
                if (ids.size() != 1) return cont(prompt(ctx), ids.empty() ? tr("Select an SDF object.") : tr("Select one SDF object."));
                m_id = ids[0];
                read(ctx);
                if (!m_obj.tree.root.children.empty()) m_sel = {0};
                ctx.doc.clearSelection();
            }
            return cont(prompt(ctx));
        }
        if (!ctx.doc.find(m_id)) return end(ctx, true, tr("The SDF object is gone."));
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return end(ctx, false);
        if (in.kind == Input::Kind::Point) {
            // A click on the surface chooses the part there.
            if (ctx.cursorRay) {
                ON_Line local = *ctx.cursorRay;
                local.Transform(m_obj.toWorld.Inverse());
                if (const auto hit = sdfRayHit(m_obj.tree, local)) {
                    m_sel = hit->part;
                    return cont(prompt(ctx), tr("Part: %1", describe(m_sel)));
                }
            }
            return cont(prompt(ctx));
        }
        if (in.kind != Input::Kind::Text) return cont(prompt(ctx));
        std::string msg;
        const bool ok = apply(ctx, in.text, &msg);
        if (m_ending) return end(ctx, false, msg);
        if (!ok && msg.empty()) msg = tr("Unknown input: \"%1\"", in.text);
        return cont(prompt(ctx), msg);
    }
    // Card SDF-PP, card SDF-CUE: the part a click would choose drawn as its own clean wireframe (a box's edges, a
    // cylinder's circles and silhouette ...; the stretches the object hides dashed) with its name, and the chosen part's
    // wireframe quieter. While a live change (the gumball dragging, a slider) remakes the object, the chosen part's
    // wireframe where it is now: the primitive itself, crisp every frame, over the coarse surface.
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (!m_id) return pv;
        if (ctx.cursorRay) {
            ON_3dVector d = -ctx.cursorRay->Direction();
            if (d.Unitize()) m_toViewer = d;
        }
        if (m_before) {
            if (!m_sel.empty()) addSdfCue(pv, m_cues.part(ctx.doc, m_id, m_obj, m_sel, ON_3dPoint::UnsetPoint, m_toViewer));
            return pv;
        }
        const auto under = ctx.cursorRay ? sdfSurfaceUnder(ctx.doc, *ctx.cursorRay, m_id) : std::nullopt;
        const bool hovered = under && !under->hit.part.empty();
        if (!m_sel.empty() && (!hovered || under->hit.part != m_sel))
            addSdfCue(pv, m_cues.part(ctx.doc, m_id, m_obj, m_sel, ON_3dPoint::UnsetPoint, m_toViewer), SdfCueLook::Chosen);
        if (!hovered) return pv;
        addSdfCue(pv, m_cues.part(ctx.doc, m_id, under->obj, under->hit.part, under->at, m_toViewer));
        if (const SdfNode* n = sdfAt(under->obj.tree, under->hit.part))
            pv.labels.emplace_back(under->at, n->name + " (" + sdfShapeName(n->shape) + ")");
        return pv;
    }

private:
    ObjectId m_id = 0;
    SdfObject m_obj;
    SdfPath m_sel;
    SdfCueCache m_cues;  // card SDF-CUE: the parts' wireframes as last shown
    mutable ON_3dVector m_toViewer = ON_3dVector::ZAxis;  // towards the viewer (the cursor's ray, as last given)
    std::shared_ptr<const ON_Geometry> m_before;  // the object as it was before a live ("~") change
    std::optional<SdfObject> m_liveBase;          // the tree then: every live change (and the last) starts from it
    bool m_ending = false;
    std::string m_fitNote;  // card SDF-DISP: what growing the sampled parts for the blends did or could not do

    void read(CommandContext& ctx)
    {
        if (auto o = sdfIn(ctx.doc, m_id)) m_obj = *o;
        if (!sdfAt(m_obj.tree, m_sel)) m_sel.clear();
    }

    std::string describe(const SdfPath& p) const
    {
        const SdfNode* n = sdfAt(m_obj.tree, p);
        if (!n) return tr("none");
        if (p.empty()) return tr("the whole object");
        return n->name + " (" + sdfShapeName(n->shape) + ", " + sdfOpName(n->op) + ")";
    }

    Step end(CommandContext& ctx, bool cancel, std::string msg = {})
    {
        restoreLive(ctx);
        sdfEditStateMutable().active = false;
        if (m_id && ctx.doc.find(m_id)) ctx.doc.setSelection({m_id});
        if (cancel && !m_id) return cancelled(msg);
        return done(msg.empty() ? tr("SDF edit ended.") : msg);
    }

    // Puts the object back as it was before the live changes (no undo step).
    void restoreLive(CommandContext& ctx)
    {
        if (m_before) ctx.doc.swapGeometry(m_id, m_before);
        m_before.reset();
        m_liveBase.reset();
    }

    // The object made again from m_obj: live (coarse, not recorded) or as one undo step.
    bool commit(CommandContext& ctx, bool live, const std::string& what)
    {
        if (sdfPartCount(m_obj.tree) == 0) return false;
        // Card SDF-DISP: sampled parts grown as far as the blends reach (not while dragging: once let go).
        if (!live) {
            const SdfFieldFit fit = sdfFitFieldsToBlends(m_obj.tree);
            m_fitNote.clear();
            for (const std::string& n : fit.notes) m_fitNote += (m_fitNote.empty() ? "" : "\n") + n;
            if (fit.grown > 0)
                m_fitNote = tr("Sampled %1 part(s) again with room for the blend (%2 -> %3 grid points, %4 s).", fit.grown,
                               std::to_string(fit.nodesBefore), std::to_string(fit.nodesAfter), num(fit.seconds)) +
                            (m_fitNote.empty() ? "" : "\n" + m_fitNote);
        }
        ON_Mesh m = sdfObjectMesh(m_obj.tree, m_obj.toWorld, live);
        if (m.FaceCount() == 0) return false;
        if (live) {
            if (!m_before) {
                const Object* o = ctx.doc.find(m_id);
                m_before = o ? o->geometry : nullptr;
            }
            ctx.doc.swapGeometry(m_id, std::make_shared<const ON_Mesh>(std::move(m)));
            return true;
        }
        restoreLive(ctx);
        ctx.doc.beginUndo("SDFEdit " + what);
        ctx.doc.replace(m_id, m);
        ctx.doc.endUndo();
        return true;
    }

    Prompt prompt(CommandContext& ctx)
    {
        Prompt p;
        SdfEditState& st = sdfEditStateMutable();
        if (!m_id) {
            p.selectObjects = true;
            p.selectKinds = SelectMeshes;
            p.text = tr("Select an SDF object to edit. Press Enter when done");
            st.active = false;
            return p;
        }
        if (!m_before) read(ctx);  // an undo or redo since: the object as it is now
        p.wantsRay = true;
        p.text = tr("SDF part: %1. Click a part, or choose an option. Press Enter when done", describe(m_sel));
        const SdfNode* n = sdfAt(m_obj.tree, m_sel);
        p.options = {{"Part", m_sel.empty() ? "Root" : sdfPathText(m_sel)}, {"Add", ""}};
        if (n && !m_sel.empty()) {
            p.options.push_back({"Op", sdfOpName(n->op)});
            p.options.push_back({"Blend", num(n->blend)});
            p.options.push_back({"Style", sdfBlendStyleName(n->blendStyle)});
            if (n->blendStyle == SdfBlendStyle::Stairs) p.options.push_back({"Steps", std::to_string(n->steps)});
            if (!n->isGroup()) p.options.push_back({"Size", num(n->size.x) + "," + num(n->size.y) + "," + num(n->size.z)});
            p.options.push_back({"Delete", ""});
            p.options.push_back({"Duplicate", ""});
            if (n->shape == SdfShape::Field && !ON_UuidIsNil(n->sourceId)) p.options.push_back({"Refresh", ""});
        }
        p.options.push_back({"Modifier", ""});
        p.options.push_back({"Resolution", std::to_string(m_obj.tree.resolution)});
        p.options.push_back({"ToMesh", ""});
        st.active = true;
        st.object = m_id;
        st.tree = m_obj.tree;
        st.selected = m_sel;
        st.toWorld = m_obj.toWorld;
        if (n && !m_sel.empty()) st.frame = frameOf(m_obj, m_sel);
        else st.frame.reset();
        ++st.version;
        return p;
    }

    // One option typed. A leading "~": live (shown coarsely, not recorded).
    bool apply(CommandContext& ctx, std::string text, std::string* msg = nullptr)
    {
        bool live = false;
        if (!text.empty() && text[0] == '~') live = true, text.erase(0, 1);
        if (!m_before) read(ctx);
        // A gumball drag sends the whole move so far each time: it goes on from where the drag began.
        if (m_liveBase) m_obj = *m_liveBase;
        else if (live) m_liveBase = m_obj;
        auto say = [&](const std::string& s) {
            if (msg) *msg = s;
        };
        auto [name, value] = splitOption(text);
        SdfNode* n = sdfAt(m_obj.tree, m_sel);
        const SdfObject before = m_obj;
        const SdfPath selBefore = m_sel;
        auto changed = [&](const std::string& what) {
            if (!commit(ctx, live, what)) {
                m_obj = before;
                m_sel = selBefore;
                say(tr("That would leave the SDF object with no surface."));
                return false;
            }
            if (!live && !m_fitNote.empty()) say(m_fitNote);  // card SDF-DISP
            return true;
        };
        auto needPart = [&]() {
            if (!n || m_sel.empty()) {
                say(tr("Choose a part first (Part=, or click it)."));
                return false;
            }
            return true;
        };
        if (isExactly(name, "Part") || (isOption(name, "Part") && name.size() >= 2 && !value.empty())) {
            if (value.empty()) return say(tr("Type Part=<number path such as 1 or 2/0>, Part=Root or a part's name.")), true;
            if (isOption(value, "Root")) return m_sel.clear(), true;
            if (auto p = sdfPathRead(value); p && sdfAt(m_obj.tree, *p)) return m_sel = *p, true;
            for (const auto& [path, depth] : sdfPaths(m_obj.tree))
                if (lower(sdfAt(m_obj.tree, path)->name) == lower(value)) return m_sel = path, true;
            say(tr("No such part: %1", value));
            return true;
        }
        if (isOption(name, "Add") && name.size() >= 2) {
            const auto sh = value.empty() ? std::optional<SdfShape>(addSettings().shape) : addableNamed(value);
            if (!sh || *sh == SdfShape::Extrude || *sh == SdfShape::Revolve) {
                say(tr("Add takes Sphere, Box, Cylinder, Capsule, Cone, Torus or Plane (use SDFAdd for curves)."));
                return true;
            }
            // Next to the chosen part, a little along its x axis; its size in proportion.
            double scale = 1;
            ON_Xform at = ON_Xform::IdentityTransformation;
            if (n && !m_sel.empty() && !n->isGroup()) {
                scale = std::max({std::abs(n->size.x), std::abs(n->size.y) / 2, 1e-3});
                if (n->shape == SdfShape::Box) scale = std::abs(n->size.x) / 2;
                at = sdfToTree(m_obj.tree, SdfPath(m_sel.begin(), m_sel.end() - 1)).Inverse() * sdfToTree(m_obj.tree, m_sel) *
                     ON_Xform::TranslationTransformation(scale, 0, 0);
            } else if (const ON_BoundingBox b = sdfBounds(m_obj.tree); b.IsValid()) {
                scale = std::max(b.Diagonal().Length() / 6, 1e-3);
                at = ON_Xform::TranslationTransformation(ON_3dVector(b.Center()) + ON_3dVector(scale, 0, 0));
            }
            SdfNode part = sdfDefaultPart(*sh, scale, &m_obj.tree);
            part.xform = at;
            const SdfPath after = n && !m_sel.empty() && !n->isGroup() ? m_sel : (n && n->isGroup() ? m_sel : SdfPath{});
            m_sel = sdfInsert(m_obj.tree, after, std::move(part));
            if (changed("Add")) say(tr("Added %1.", describe(m_sel)));
            return true;
        }
        if (isExactly(name, "Delete") || isExactly(name, "Remove")) {
            if (!needPart()) return true;
            SdfTree t = m_obj.tree;
            const auto sel = sdfRemove(t, m_sel);
            if (!sel || sdfPartCount(t) == 0) return say(tr("The last part cannot be deleted.")), true;
            m_obj.tree = t;
            m_sel = *sel;
            changed("Delete");
            return true;
        }
        if (isOption(name, "Duplicate") && name.size() >= 2) {
            if (!needPart()) return true;
            if (auto sel = sdfDuplicate(m_obj.tree, m_sel)) m_sel = *sel, changed("Duplicate");
            return true;
        }
        if (isExactly(name, "Group")) {
            if (!needPart()) return true;
            if (auto sel = sdfGroup(m_obj.tree, m_sel)) m_sel = *sel, changed("Group");
            return true;
        }
        if (isExactly(name, "Up") || isExactly(name, "Down")) {
            if (!needPart()) return true;
            if (auto sel = sdfMove(m_obj.tree, m_sel, isExactly(name, "Up") ? -1 : 1)) m_sel = *sel, changed("Reorder");
            return true;
        }
        if (isExactly(name, "Hide") || isExactly(name, "Show")) {
            if (!needPart()) return true;
            n->hidden = value.empty() ? (isExactly(name, "Hide") ? !n->hidden : false) : isOption(value, "Yes");
            changed("Hide");
            return true;
        }
        if (isExactly(name, "Name")) {
            if (!needPart()) return true;
            if (value.empty()) return say(tr("Type Name=<new name>.")), true;
            n->name = value;
            changed("Name");
            return true;
        }
        if (isOption(name, "Op") && name.size() >= 2) {
            if (!needPart()) return true;
            const auto o = opPrefixed(value);
            if (!o) return say(tr("Op takes Union, Subtract, Intersect, Push, Emboss or Deboss.")), true;
            n->op = *o;
            changed("Op");
            return true;
        }
        auto number = [&](double& target, double lo, const char* what) {
            const auto v = parseNumber(value);
            if (!v || *v < lo) {
                say(std::string(what) + " takes a number" + (lo > -1e299 ? " of at least " + num(lo) : std::string()) + ".");
                return true;
            }
            const double old = target;
            target = *v;
            if (old == target && !live && !m_before) return true;
            changed(what);
            return true;
        };
        if (isOption(name, "Blend") && name.size() >= 2) {
            if (!needPart()) return true;
            return number(n->blend, 0, "Blend");
        }
        if (isOption(name, "Depth") && name.size() >= 3) {
            if (!needPart()) return true;
            return number(n->depth, 0, "Depth");
        }
        if (isOption(name, "Style") && name.size() >= 2) {
            if (!needPart()) return true;
            const auto st = value.empty() ? std::optional<SdfBlendStyle>(SdfBlendStyle((int(n->blendStyle) + 1) % 3)) : sdfBlendStyleNamed(value);
            if (!st) return say(tr("Style takes Round, Chamfer or Stairs.")), true;
            n->blendStyle = *st;
            changed("Style");
            return true;
        }
        if (isOption(name, "Steps") && name.size() >= 3) {
            if (!needPart()) return true;
            const auto v = parseNumber(value);
            if (!v || *v < 1) return say(tr("Steps takes a whole number from 1.")), true;
            n->steps = std::clamp(int(std::lround(*v)), 1, 64);
            changed("Steps");
            return true;
        }
        if (isOption(name, "Rounding") && name.size() >= 2) {
            if (!needPart()) return true;
            return number(n->rounding, 0, "Rounding");
        }
        if (isExactly(name, "SizeX") || isExactly(name, "SizeY") || isExactly(name, "SizeZ")) {
            if (!needPart() || n->isGroup()) return true;
            return number(n->size[lower(name).back() - 'x'], 1e-9, "Size");
        }
        if (isOption(name, "Size") && name.size() >= 2) {
            if (!needPart() || n->isGroup()) return true;
            const auto v = numbers(value);
            if (v.empty() || std::any_of(v.begin(), v.end(), [](double x) { return x < 0; }))
                return say(tr("Size takes one number (all three) or x,y,z.")), true;
            n->size = v.size() >= 3 ? ON_3dVector(v[0], v[1], v[2]) : ON_3dVector(v[0], v[0], v[0]);
            if (v.size() == 1 && (n->shape == SdfShape::Cylinder || n->shape == SdfShape::Capsule || n->shape == SdfShape::Cone)) {
                n->size = ON_3dVector(v[0], n->size.y, n->size.z);
            }
            changed("Size");
            return true;
        }
        if (isExactly(name, "Move") || isExactly(name, "Position") || isExactly(name, "Rotate") || isExactly(name, "Scale") ||
            isExactly(name, "Transform")) {
            if (!needPart()) return true;
            ON_Xform world = ON_Xform::IdentityTransformation;
            const ON_Plane f = frameOf(m_obj, m_sel);
            if (isExactly(name, "Transform")) {
                const auto v = numbers(value);
                if (v.size() != 16) return say(tr("Transform takes 16 numbers (row by row).")), true;
                for (int i = 0; i < 16; ++i) world.m_xform[i / 4][i % 4] = v[size_t(i)];
            } else if (isExactly(name, "Rotate")) {
                const auto comma = value.find(',');
                const auto ax = axisNamed(value.substr(0, comma));
                const auto deg = comma == std::string::npos ? std::nullopt : parseNumber(value.substr(comma + 1));
                if (!ax || !deg) return say(tr("Rotate takes x, y or z and degrees: Rotate=z,45.")), true;
                const ON_3dVector axis = *ax == 0 ? f.xaxis : *ax == 1 ? f.yaxis : f.zaxis;
                world.Rotation(*deg * ON_PI / 180, axis, f.origin);
            } else if (isExactly(name, "Scale")) {
                const auto v = parseNumber(value);
                if (!v || *v <= 0) return say(tr("Scale takes a factor more than 0.")), true;
                world = ON_Xform::ScaleTransformation(f.origin, *v);
            } else {
                const auto v = numbers(value);
                if (v.size() != 3) return say(tr("%1 takes x,y,z.", name)), true;
                const ON_3dVector d(v[0], v[1], v[2]);
                world = ON_Xform::TranslationTransformation(isExactly(name, "Move") ? d : ON_3dPoint(d.x, d.y, d.z) - f.origin);
            }
            n->xform = partXformFor(m_obj, m_sel, world);
            changed("Transform");
            return true;
        }
        if (isOption(name, "Modifier") && name.size() >= 3) {
            if (value.empty()) return say(tr("Type Modifier=Round, Shell, Twist, Bend, Taper, Repeat, RadialRepeat, Mirror or Noise (on the chosen part, or the whole object).")), true;
            const auto k = sdfModNamed(value);
            if (!k) return say(tr("No such modifier: %1", value)), true;
            SdfNode* target = n ? n : &m_obj.tree.root;
            SdfModifier m;
            m.kind = *k;
            const ON_BoundingBox b = sdfBounds(m_obj.tree);
            const double size = b.IsValid() ? std::max(b.Diagonal().Length(), 1e-6) : 1;
            switch (*k) {
            case SdfModKind::Round: m.a = size * 0.02; break;
            case SdfModKind::Shell: m.a = size * 0.02; break;
            case SdfModKind::Twist: m.a = 90 / std::max(size / 2, 1e-6); break;
            case SdfModKind::Bend: m.a = 45 / std::max(size / 2, 1e-6); break;
            case SdfModKind::Taper: m.a = -0.5 / std::max(size / 2, 1e-6); break;
            case SdfModKind::Repeat: m.a = size * 0.6, m.count = 3, m.axis = 0; break;
            case SdfModKind::RadialRepeat: m.count = 6; break;
            case SdfModKind::Mirror: m.axis = 0; break;
            case SdfModKind::Noise: m.a = size * 0.01, m.b = size * 0.1; break;
            }
            target->mods.push_back(m);
            if (changed("Modifier")) say(tr("Added %1 to %2.", sdfModName(*k), describe(m_sel)));
            return true;
        }
        if (isExactly(name, "ModA") || isExactly(name, "ModB") || isExactly(name, "ModCount") || isExactly(name, "ModAxis") ||
            isExactly(name, "RemoveMod")) {
            SdfNode* target = n ? n : &m_obj.tree.root;
            const auto comma = value.find(',');
            int idx = -1;
            try {
                idx = std::stoi(value.substr(0, comma));
            } catch (...) {
            }
            if (idx < 0 || size_t(idx) >= target->mods.size()) return say(tr("No such modifier on %1.", describe(m_sel))), true;
            SdfModifier& m = target->mods[size_t(idx)];
            if (isExactly(name, "RemoveMod")) {
                target->mods.erase(target->mods.begin() + idx);
                changed("Modifier");
                return true;
            }
            const std::string rest = comma == std::string::npos ? std::string() : value.substr(comma + 1);
            if (isExactly(name, "ModAxis")) {
                const auto ax = axisNamed(rest);
                if (!ax) return say(tr("ModAxis takes an index and x, y or z.")), true;
                m.axis = *ax;
            } else {
                const auto v = parseNumber(rest);
                if (!v) return say(tr("%1 takes an index and a number: %1=0,1.5", name)), true;
                if (isExactly(name, "ModA")) m.a = *v;
                else if (isExactly(name, "ModB")) m.b = *v;
                else m.count = std::clamp(int(std::lround(*v)), 1, 1000);
            }
            changed("Modifier");
            return true;
        }
        if (isOption(name, "Resolution") && name.size() >= 2) {
            const auto v = parseNumber(value);
            if (!v || *v < 8 || *v > 512) return say(tr("Resolution takes 8 to 512 (cells along the longest side).")), true;
            m_obj.tree.resolution = int(std::lround(*v));
            changed("Resolution");
            return true;
        }
        if (isExactly(name, "Coarse")) {
            const auto v = parseNumber(value);
            if (!v || *v < 8 || *v > 256) return say(tr("Coarse takes 8 to 256.")), true;
            m_obj.tree.coarse = int(std::lround(*v));
            changed("Resolution");
            return true;
        }
        if (isExactly(name, "Refresh")) {  // card 54A: a sampled part taken again from its original object
            if (!needPart()) return true;
            if (n->shape != SdfShape::Field) return say(tr("Refresh is for parts sampled from objects (SDFFromObjects).")), true;
            const Object* src = ON_UuidIsNil(n->sourceId) ? nullptr : ctx.doc.findUuid(n->sourceId);
            if (!src || !src->geometry) return say(tr("The part's original object is no longer in the model.")), true;
            ON_Object* dup = src->geometry->Duplicate();
            ON_Geometry* g = dup ? ON_Geometry::Cast(dup) : nullptr;
            if (!g) {
                delete dup;
                return say(tr("The part's original object could not be copied.")), true;
            }
            std::shared_ptr<const ON_Geometry> keep(g);
            // Into the part's own space (the part may have been moved since it was sampled).
            g->Transform((m_obj.toWorld * sdfToTree(m_obj.tree, m_sel)).Inverse());
            const ON_Mesh m = meshForRemesh(*g);
            int cells = 64;
            if (n->field) cells = int(std::clamp<size_t>(std::max({n->field->nx, n->field->ny, n->field->nz}), 8, 400));
            std::string why;
            auto field = m.FaceCount() > 0 ? sdfFieldFromMeshes({&m}, cells, &why) : nullptr;
            if (!field) return say(why.empty() ? tr("The original object has no closed surface to sample.") : why), true;
            n->field = std::move(field);
            n->source = std::move(keep);
            if (changed("Refresh")) say(tr("Took %1 again from its original object.", describe(m_sel)));
            return true;
        }
        if (isExactly(name, "ToMesh") || isExactly(name, "Done")) {
            m_ending = true;
            return true;
        }
        return false;
    }
};

// ---------------------------------------------------------------- SDFPushPull (WILD's Push/Pull on box parts)

class SdfPushPullCommand : public Command {
public:
    const char* name() const override { return "SDFPushPull"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
            if (m_before) ctx.doc.swapGeometry(m_id, m_before), m_before.reset();
            return done({});
        }
        if (in.kind == Input::Kind::Text) {
            // A distance typed: the last face moved by exactly that from where its drag began.
            const auto v = parseNumber(in.text);
            if (!v || !m_last) return cont(prompt(), tr("Drag a part's face first; then a typed number sets how far it moved."));
            SdfObject o = m_last->start;
            if (!sdfPushPull(o.tree, m_last->part, m_last->face, m_last->dir, *v)) return cont(prompt());
            record(ctx, m_last->id, o);
            m_last->distance = *v;
            m_lastGeometry = geometryOf(ctx.doc, m_last->id);
            return cont(prompt(), tr("Moved the face %1.", num(*v)));
        }
        if (in.kind != Input::Kind::Drag || !ctx.cursorRay) return cont(prompt());
        if (in.part == 0) {
            m_drag.reset();
            // Card SDF-PP: a press on the last face's arrow goes on moving that face, from where it is now.
            if (const auto arrow = lastArrow(ctx); arrow && nearArrow(ctx, *arrow)) {
                Drag d = *m_last;
                d.offset = d.distance - axisParameter(d, *ctx.cursorRay);
                m_drag = d;
                return cont(prompt(), tr("Moving the face again (it moved %1).", lengthText(ctx.doc, d.distance)));
            }
            // The nearest SDF object's surface under the cursor.
            const auto under = sdfSurfaceUnder(ctx.doc, *ctx.cursorRay);
            if (!under) return cont(prompt(), tr("Press on an SDF object's surface and drag."));
            if (under->hit.face < 0) return cont(prompt(), cannotPush());
            Drag d;
            d.id = under->id;
            d.start = under->obj;
            d.part = under->hit.part;
            d.face = under->hit.face;
            d.at = under->at;
            d.dir = under->hit.normal;
            d.normal = under->normal;
            m_drag = d;
            return cont(prompt());
        }
        if (!m_drag) return cont(prompt());
        // How far along the face's normal: an object snap's point (the window gives one while the face is dragged, with
        // `text` "snap"), else
        // where the cursor's ray comes nearest the axis.
        double dist = in.text == "snap" && in.point.IsValid() ? (in.point - m_drag->at) * m_drag->normal
                                         : axisParameter(*m_drag, *ctx.cursorRay) + m_drag->offset;
        if (!std::isfinite(dist)) dist = m_drag->distance;
        m_drag->distance = dist;
        SdfObject o = m_drag->start;
        sdfPushPull(o.tree, m_drag->part, m_drag->face, m_drag->dir, dist);
        m_drag->now = o;  // card SDF-CUE: the face's frame drawn from the pushed part
        if (in.part == 1) {
            ON_Mesh m = sdfObjectMesh(o.tree, o.toWorld, true);
            if (m.FaceCount()) {
                if (!m_before) {
                    const Object* ob = ctx.doc.find(m_drag->id);
                    m_before = ob ? ob->geometry : nullptr;
                    m_id = m_drag->id;
                }
                ctx.doc.swapGeometry(m_drag->id, std::make_shared<const ON_Mesh>(std::move(m)));
            }
            return cont(prompt());
        }
        // Released.
        if (m_before) ctx.doc.swapGeometry(m_id, m_before), m_before.reset();
        const bool again = m_last && m_drag->id == m_last->id && m_drag->part == m_last->part && m_drag->face == m_last->face &&
                           m_drag->at.DistanceTo(m_last->at) < 1e-12;
        const double before = again ? m_last->distance : 0;
        m_last = m_drag;
        m_drag.reset();
        if (std::abs(dist - before) < 1e-12) {
            m_lastGeometry = geometryOf(ctx.doc, m_last->id);
            return cont(prompt());
        }
        record(ctx, m_last->id, o);
        m_lastGeometry = geometryOf(ctx.doc, m_last->id);
        return cont(prompt(), tr("Moved the face %1. Type a number to set the distance exactly.", num(dist)));
    }
    // Card SDF-PP: the face under the cursor shown with an arrow along the way it moves (planes, revolved outlines and
    // sampled parts say they cannot be pushed); while dragging, the face where it is going, the arrow and the distance;
    // the last face moved keeps its arrow, to be dragged again. Card SDF-CUE: the face drawn as the primitive's own face
    // (a box face's rectangle, a cap's circle, a round side's end circles and silhouette), the stretches the object hides
    // dashed, lightly tinted; while dragging, the pushed part's face (its ghost), worked out again each move.
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (ctx.cursorRay) {
            ON_3dVector d = -ctx.cursorRay->Direction();
            if (d.Unitize()) m_toViewer = d;
        }
        if (m_drag) {
            const ON_3dVector v = m_drag->distance * m_drag->normal;
            addSdfCue(pv, m_cues.face(ctx.doc, m_drag->id, m_drag->now ? *m_drag->now : m_drag->start, m_drag->part, m_drag->face,
                                      m_drag->at + v, m_toViewer));
            Preview::Handle h;
            h.base = m_drag->at + v;
            h.tip = h.base + arrowLength(ctx, h.base) * m_drag->normal;
            h.text = lengthText(ctx.doc, m_drag->distance);
            h.active = true;
            pv.handle = h;
            pv.guides.push_back({m_drag->at, h.base});
            pv.markers.push_back(m_drag->at);
            pv.readout = h.text;
            return pv;
        }
        const auto arrow = lastArrow(ctx);
        if (arrow) pv.handle = *arrow;
        if (!ctx.cursorRay) return pv;
        const auto under = sdfSurfaceUnder(ctx.doc, *ctx.cursorRay);
        if (!under) return pv;
        if (under->hit.face < 0) {
            // A plane: a square round the point, to show which part it is.
            if (const SdfNode* n = sdfAt(under->obj.tree, under->hit.part); n && n->shape == SdfShape::Plane)
                addSdfCue(pv, m_cues.face(ctx.doc, under->id, under->obj, under->hit.part, -1, under->at, m_toViewer), SdfCueLook::Chosen);
            pv.labels.emplace_back(under->at, tr("Can't push or pull this part"));
            pv.readout = cannotPush();
            pv.markers.push_back(under->at);
            return pv;
        }
        addSdfCue(pv, m_cues.face(ctx.doc, under->id, under->obj, under->hit.part, under->hit.face, under->at, m_toViewer));
        if (arrow && nearArrow(ctx, *arrow)) return pv;  // the last face's arrow is under the cursor: it is the one to drag
        const bool sameAsLast = arrow && under->id == m_last->id && under->hit.part == m_last->part && under->hit.face == m_last->face;
        if (!sameAsLast) {
            Preview::Handle h;
            h.base = under->at;
            h.tip = h.base + arrowLength(ctx, h.base) * under->normal;
            pv.moreHandles.push_back(h);
        }
        return pv;
    }

private:
    struct Drag {
        ObjectId id = 0;
        SdfObject start;
        SdfPath part;
        int face = -1;
        ON_3dVector dir = ON_3dVector::ZeroVector;  // the face's way out, the part's own space
        ON_3dPoint at;
        ON_3dVector normal = ON_3dVector::ZAxis;
        double distance = 0;                         // how far it has moved from `at`
        double offset = 0;                           // a drag from the arrow: what to add to the axis' parameter
        std::optional<SdfObject> now;                // card SDF-CUE: the object as the drag has pushed it
    };
    std::optional<Drag> m_drag, m_last;
    std::shared_ptr<const ON_Geometry> m_before;
    std::shared_ptr<const ON_Geometry> m_lastGeometry;  // the object as the last face left it (its arrow shows while it is)
    ObjectId m_id = 0;
    SdfCueCache m_cues;  // card SDF-CUE: the faces as last shown
    mutable ON_3dVector m_toViewer = ON_3dVector::ZAxis;

    Prompt prompt() const
    {
        Prompt p;
        p.brushDrag = true;
        p.text = tr("Drag a face of an SDF part to push or pull it (the opposite side stays). Press Enter when done");
        if (m_drag) {
            // While dragging, the window snaps the cursor to points and edges (not on the object being changed): their
            // distance along the axis is how far the face moves.
            Prompt::DragHandle h;
            h.base = m_drag->at;
            h.tip = m_drag->at + m_drag->normal;
            h.dir = m_drag->normal;
            h.skipSnaps = {m_drag->id};
            p.dragHandle = h;
        }
        return p;
    }
    static std::string cannotPush() { return tr("Can't push or pull this: planes, revolved outlines and sampled parts have no face to move."); }
    static std::shared_ptr<const ON_Geometry> geometryOf(const Document& doc, ObjectId id)
    {
        const Object* o = doc.find(id);
        return o ? o->geometry : nullptr;
    }
    // Where along the drag's axis the cursor's ray comes nearest.
    static double axisParameter(const Drag& d, const ON_Line& ray)
    {
        const ON_Line axis(d.at, d.at + d.normal);
        double ta = 0, tb = 0;
        if (!ON_Intersect(axis, ray, &ta, &tb)) return d.distance - d.offset;
        return ta;
    }
    // An arrow about 60 pixels long on screen (a tenth of the object's size when the pixel size is not known).
    static double arrowLength(const CommandContext& ctx, const ON_3dPoint& at)
    {
        const double px = ctx.pixelSize ? ctx.pixelSize(at) : 0;
        if (px > 0 && std::isfinite(px)) return 60 * px;
        ON_BoundingBox bb;
        for (const Object& o : ctx.doc.objects())
            if (o.geometry && isSdf(*o.geometry)) bb.Union(o.geometry->BoundingBox());
        return bb.IsValid() ? 0.1 * bb.Diagonal().Length() : 10;
    }
    // The last face's arrow, while the object is as that face left it.
    std::optional<Preview::Handle> lastArrow(const CommandContext& ctx) const
    {
        if (!m_last || !m_lastGeometry || geometryOf(ctx.doc, m_last->id) != m_lastGeometry) return std::nullopt;
        Preview::Handle h;
        h.base = m_last->at + m_last->distance * m_last->normal;
        h.tip = h.base + arrowLength(ctx, h.base) * m_last->normal;
        h.text = lengthText(ctx.doc, m_last->distance);
        h.active = true;
        return h;
    }
    // Whether the cursor's ray passes within 10 pixels of the arrow's outer two thirds.
    static bool nearArrow(const CommandContext& ctx, const Preview::Handle& h)
    {
        if (!ctx.cursorRay) return false;
        const ON_Line shaft(h.base + 0.3 * (h.tip - h.base), h.tip);
        double ta = 0, tb = 0;
        if (!ON_Intersect(shaft, *ctx.cursorRay, &ta, &tb)) return false;
        ta = std::clamp(ta, 0.0, 1.0);
        const ON_3dPoint p = shaft.PointAt(ta);
        const ON_3dPoint q = ctx.cursorRay->ClosestPointTo(p);
        const double px = ctx.pixelSize ? ctx.pixelSize(p) : 0;
        const double reach = px > 0 && std::isfinite(px) ? 10 * px : 0.1 * shaft.Length();
        return p.DistanceTo(q) <= reach;
    }
    static void record(CommandContext& ctx, ObjectId id, const SdfObject& o)
    {
        const ON_Mesh m = sdfObjectMesh(o.tree, o.toWorld);
        if (!m.FaceCount()) return;
        ctx.doc.beginUndo("SDFPushPull");
        ctx.doc.replace(id, m);
        ctx.doc.endUndo();
    }
};

// ---------------------------------------------------------------- SDFFromObjects

class SdfFromObjectsCommand : public Command {
public:
    const char* name() const override { return "SDFFromObjects"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        if (!picked(ctx.doc).empty()) return cont(prompt(), tr("Press Enter to sample the selected objects."));
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) return option(in.text) ? cont(prompt()) : cont(prompt(), tr("Unknown input: \"%1\"", in.text));
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        const auto ids = picked(ctx.doc);
        if (ids.empty()) return cancelled(tr("Nothing selected to sample."));
        SdfTree tree;
        int n = 0;
        std::string health;  // card 54C: each object's health, and what was done about it
        for (ObjectId id : ids) {
            const Object* o = ctx.doc.find(id);
            const ON_Mesh m = meshForRemesh(*o->geometry);
            if (m.FaceCount() == 0) continue;
            std::string why;
            const MeshHealth hh = meshHealth(m, cells());
            health += "\n#" + std::to_string(id) + ": " + hh.text();
            // Open sheets (no inside): a shell Thickness thick (given, or the suggested one).
            const bool sheet = hh.sheets > 0;
            const double thick = sheet ? (m_thickness > 0 ? m_thickness : hh.suggestedThickness) : 0;
            if (sheet) health += m_thickness > 0 ? tr("; sampled as a shell %1 thick", num(thick)) : tr("; sampled as a shell %1 thick (the suggested Thickness)", num(thick));
            else if (hh.selfIntersections > 0 || hh.inconsistentShells > 0)
                health += tr("; sampled by winding number (crossing or flipped faces are read as the shape they enclose)");
            auto field = sheet ? sdfShellFieldFromMeshes({&m}, cells(), thick, &why)
                               : sdfFieldFromMeshes({&m}, cells(), &why, [&](double f) {
                                     return !ctx.progress || ctx.progress(tr("Sampling the distance field"), f);
                                 });
            if (!field) {
                if (why == tr("Cancelled.")) return cancelled(why);
                continue;
            }
            SdfNode p;
            p.shape = SdfShape::Field;
            p.field = std::move(field);
            p.name = o->name.empty() ? "Field " + std::to_string(++n) : o->name;
            // Card 54A: the original object goes with the part (its own geometry is kept where nothing blends); a sheet made a
            // shell (card 54C) has a surface of its own (not the original's), so it keeps none.
            if (sheet) {
                tree.root.children.push_back(std::move(p));
                continue;
            }
            if (ON_Object* dup = o->geometry->Duplicate()) {
                if (ON_Geometry* g = ON_Geometry::Cast(dup)) p.source.reset(g);
                else delete dup;
            }
            p.sourceId = o->uuid;
            tree.root.children.push_back(std::move(p));
        }
        if (tree.root.children.empty()) return cancelled(tr("The selected objects have no closed surface to sample."));
        tree.resolution = std::max(48, std::min(cells(), 160));
        const ON_Mesh m = sdfObjectMesh(tree, ON_Xform::IdentityTransformation);
        if (m.FaceCount() == 0) return cancelled(tr("No surface came out (are the objects closed?)."));
        const ObjectId id = ctx.doc.add(m);
        if (!id) return cancelled(tr("The SDF object could not be made."));
        if (m_delete)
            for (ObjectId old : ids) ctx.doc.remove(old);
        ctx.doc.setSelection({id});
        return done(tr("SDF object made from %1 object(s), %2 cells along the longest side.", tree.root.children.size(), cells()) + health);
    }

private:
    bool m_delete = false;
    double m_thickness = 0;  // card 54C: open sheets' shell thickness (0: the health check's suggestion)
    static int& cells()
    {
        static int c = 64;
        return c;
    }
    static unsigned kinds() { return SelectMeshes | SelectSubD | SelectSurfaces | SelectPolysurfaces; }
    static std::vector<ObjectId> picked(const Document& doc)
    {
        std::vector<ObjectId> ids;
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && o->geometry && selectKindAllows(kinds(), *o->geometry) && !isSdf(*o->geometry))
                ids.push_back(id);
        return ids;
    }
    Prompt prompt() const
    {
        Prompt p;
        p.selectObjects = true;
        p.selectKinds = kinds();
        p.text = tr("Select closed meshes, SubD or solids to turn into an SDF object. Press Enter when done");
        p.options = {{"Cells", std::to_string(cells())}, {"DeleteInput", m_delete ? "Yes" : "No"},
                     {"Thickness", m_thickness > 0 ? num(m_thickness) : std::string("Auto")}};
        markSdfOptions(p);  // card SDFR-2
        return p;
    }
    bool option(const std::string& text)
    {
        const auto [name, value] = splitOption(text);
        if (isOption(name, "Cells") && name.size() >= 2) {
            const auto v = parseNumber(value);
            if (!v || *v < 8 || *v > 400) return false;
            cells() = int(std::lround(*v));
            return true;
        }
        if (isOption(name, "DeleteInput") && name.size() >= 2) {
            m_delete = value.empty() ? !m_delete : isOption(value, "Yes");
            return true;
        }
        if (isOption(name, "Thickness") && name.size() >= 2) {  // card 54C
            if (isOption(value, "Auto")) return m_thickness = 0, true;
            const auto v = parseNumber(value);
            if (!v || *v < 0) return false;
            m_thickness = *v;
            return true;
        }
        return false;
    }
};

// ---------------------------------------------------------------- SDFToMesh, SDFToNURBS

// Card 37C: Output=NURBS (and SDFToNURBS, the same with NURBS fixed) makes a polysurface through core/SdfNurbs (quads
// on the field, a SubD fitted to it, a NURBS patch per quad) and says how far it lies from the field and its volume.
class SdfToMeshCommand : public Command {
public:
    explicit SdfToMeshCommand(bool nurbsOnly = false) : m_nurbsOnly(nurbsOnly) {}
    const char* name() const override { return m_nurbsOnly ? "SDFToNURBS" : "SDFToMesh"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        if (!selectedSdf(ctx.doc).empty()) return cont(prompt(), tr("Press Enter to convert the selected SDF objects."));
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) return option(in.text) ? cont(prompt()) : cont(prompt(), tr("Unknown input: \"%1\"", in.text));
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        const auto ids = selectedSdf(ctx.doc);
        if (ids.empty()) return cancelled(tr("Select SDF objects."));
        std::vector<ObjectId> made;
        size_t faces = 0;
        std::string why, measured;
        for (ObjectId id : ids) {
            const Object* ob = ctx.doc.find(id);
            const auto o = sdfIn(ctx.doc, id);
            if (!o) continue;
            const int layer = ob->layer;
            const ON_Color colour = ob->color;
            ObjectId nid = 0;
            // Card 54A: Keep=Exact keeps every part's own geometry outside the blends.
            std::optional<SdfExactResult> exact;
            if (keepExact()) {
                if (output() == Out::NURBS) {
                    SdfExactBrepResult eb = sdfExactBrep(o->tree, ctx.doc.absoluteTolerance());
                    if (eb.brep) {
                        eb.brep->Transform(o->toWorld);
                        nid = ctx.doc.add(*eb.brep, layer);
                        faces += size_t(eb.brep->m_F.Count());
                        if (nid && eb.seams == 0 && eb.fittedFaces == 0)
                            measured += (measured.empty() ? "" : " ") +
                                        tr("Object %1: the parts' own NURBS solids (%2) joined by Boolean: every face exact, nothing fitted.", nid, eb.solids);
                        else if (nid)  // card SDF-CONV: the blends rounded on the parts' own solids
                            measured += (measured.empty() ? "" : " ") +
                                        tr("Object %1: a polysurface of the parts' own surfaces with the blends filled: %2.", nid, eb.text());
                        if (nid && colour != ON_Color::UnsetColor) ctx.doc.setObjectColor(nid, colour);
                        if (nid) made.push_back(nid);
                        if (nid && m_delete) ctx.doc.remove(id);
                        continue;
                    }
                    // Card SDF-CONV: NURBS was asked, so NURBS is given (the user, 2026-12-08: "都成了mesh"): the whole
                    // object fitted, as Keep=None does.
                    measured += (measured.empty() ? "" : " ") +
                                tr("Object %1: no exact NURBS (%2); fitted the whole object as NURBS patches instead.", id, eb.why);
                }
            }
            if (keepExact() && output() != Out::NURBS) {
                SdfExactSettings es;
                es.resolution = res() > 0 ? res() : o->tree.resolution;
                es.tolerance = ctx.doc.absoluteTolerance();
                exact = sdfExactMesh(o->tree, es);
                if (!exact->ok()) {
                    measured += (measured.empty() ? "" : " ") + tr("Object %1: the exact way failed (%2); converted as a whole.", id, exact->why);
                    exact.reset();
                } else {
                    measured += (measured.empty() ? "" : " ") + tr("Object %1: %2.", id, exact->text());
                }
            }
            if (exact && output() != Out::SubD) {
                ON_Mesh m = std::move(exact->mesh);
                m.Transform(o->toWorld);
                nid = ctx.doc.add(m, layer);
                faces += size_t(m.FaceCount());
            } else if (output() == Out::NURBS) {
                SdfNurbsSettings ns;
                ns.quads = nurbsQuads();
                ns.resolution = res();
                SdfNurbsResult r = sdfToNurbs(*o, ns, ctx.doc.absoluteTolerance());
                if (!r.brep) {
                    why = r.why;
                    continue;
                }
                nid = ctx.doc.add(*r.brep, layer);
                faces += size_t(r.faces);
                if (nid) measured += (measured.empty() ? "" : " ") + tr("Object %1: %2.", nid, r.text());
            } else {
                SdfMeshSettings s;
                s.resolution = res() > 0 ? res() : o->tree.resolution;
                ON_Mesh m = exact ? std::move(exact->mesh) : sdfMesh(o->tree, s);
                if (m.FaceCount() == 0) continue;
                m.Transform(o->toWorld);
                if (output() == Out::SubD) {
                    // Card SDF-CONV: the quads made to follow the true sharp edges and corners, the blend an even strip.
                    SdfSubDSettings ss;
                    ss.quads = quads();
                    SdfSubDResult r = sdfSubD(m, exact ? exact->faceSource : std::vector<int>{}, ss);
                    if (!r.subd) {
                        why = r.why;
                        continue;
                    }
                    nid = ctx.doc.add(*r.subd, layer);
                    faces += size_t(r.faces);
                    if (nid) measured += (measured.empty() ? "" : " ") + tr("SubD %1: %2.", nid, r.text());
                } else {
                    nid = ctx.doc.add(m, layer);
                    faces += size_t(m.FaceCount());
                }
            }
            if (!nid) continue;
            if (colour != ON_Color::UnsetColor) ctx.doc.setObjectColor(nid, colour);
            made.push_back(nid);
            if (m_delete) ctx.doc.remove(id);
        }
        if (made.empty()) return cancelled(why.empty() ? tr("Nothing was made.") : why);
        ctx.doc.setSelection(made);
        remembered() = m_r;
        const std::string tail = measured.empty() ? std::string() : " " + measured;
        if (output() == Out::NURBS) return done(tr("Made %1 object(s) (%2 faces).", made.size(), faces) + tail);
        return done((output() == Out::SubD ? tr("Made %1 SubD (%2 faces).", made.size(), faces) : tr("Made %1 mesh(es) (%2 faces).", made.size(), faces)) + tail);
    }

private:
    enum class Out { Mesh, SubD, NURBS };
    bool m_nurbsOnly = false;
    bool m_keepExact = true;  // card 54A: Keep=Exact (each run starts with it) or None (the whole object converted)
    bool m_delete = false;
    struct Remembered {
        Out out = Out::Mesh;
        int res = 0;  // 0: the object's own
        int quads = 2000;
        int nurbsQuads = 600;  // a NURBS patch each: fewer than a SubD's
    };
    static Remembered& remembered()
    {
        static Remembered r;
        return r;
    }
    Remembered m_r = remembered();  // this run's; remembered when it finishes
    Out output() const { return m_nurbsOnly ? Out::NURBS : m_r.out; }
    int& res() { return m_r.res; }
    int res() const { return m_r.res; }
    int& quads() { return m_r.quads; }
    int quads() const { return m_r.quads; }
    int& nurbsQuads() { return m_r.nurbsQuads; }
    int nurbsQuads() const { return m_r.nurbsQuads; }
    bool keepExact() const { return m_keepExact; }
    Prompt prompt() const
    {
        Prompt p;
        p.selectObjects = true;
        p.selectKinds = SelectMeshes;
        p.text = m_nurbsOnly ? tr("Select SDF objects to turn into NURBS polysurfaces. Press Enter when done")
                             : tr("Select SDF objects to turn into plain meshes, SubD or NURBS. Press Enter when done");
        if (!m_nurbsOnly)
            p.options.push_back({"Output", output() == Out::SubD ? "SubD" : output() == Out::NURBS ? "NURBS" : "Mesh"});
        if (output() == Out::SubD) p.options.push_back({"Quads", std::to_string(quads())});
        if (output() == Out::NURBS) p.options.push_back({"Quads", std::to_string(nurbsQuads())});
        p.options.push_back({"Keep", keepExact() ? "Exact" : "None"});
        p.options.push_back({"Resolution", res() > 0 ? std::to_string(res()) : std::string("Object")});
        p.options.push_back({"DeleteInput", m_delete ? "Yes" : "No"});
        markSdfOptions(p);  // card SDFR-2
        return p;
    }
    bool option(const std::string& text)
    {
        const auto [name, value] = splitOption(text);
        if (!m_nurbsOnly && isOption(name, "Output") && name.size() >= 2) {
            if (value.empty()) return m_r.out = m_r.out == Out::Mesh ? Out::SubD : m_r.out == Out::SubD ? Out::NURBS : Out::Mesh, true;
            if (isOption(value, "SubD")) return m_r.out = Out::SubD, true;
            if (isOption(value, "Mesh")) return m_r.out = Out::Mesh, true;
            if (isOption(value, "NURBS")) return m_r.out = Out::NURBS, true;
            return false;
        }
        if (isOption(name, "Keep") && name.size() >= 2) {
            if (value.empty()) return m_keepExact = !m_keepExact, true;
            if (isOption(value, "Exact")) return m_keepExact = true, true;
            if (isOption(value, "None")) return m_keepExact = false, true;
            return false;
        }
        if (isOption(name, "Resolution") && name.size() >= 2) {
            if (isOption(value, "Object")) return res() = 0, true;
            const auto v = parseNumber(value);
            if (!v || *v < 8 || *v > 512) return false;
            res() = int(std::lround(*v));
            return true;
        }
        if (isOption(name, "Quads") && name.size() >= 2) {
            const auto v = parseNumber(value);
            if (!v || *v < (output() == Out::NURBS ? 20 : 50) || *v > 100000) return false;
            (output() == Out::NURBS ? nurbsQuads() : quads()) = int(std::lround(*v));
            return true;
        }
        if (isOption(name, "DeleteInput") && name.size() >= 2) {
            m_delete = value.empty() ? !m_delete : isOption(value, "Yes");
            return true;
        }
        return false;
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SDFNew", dn::SdfAddCommand(true))
DN_COMMAND("SDFAdd", dn::SdfAddCommand(false))
DN_COMMAND("SDFEdit", dn::SdfEditCommand())
DN_COMMAND("SDFPushPull", dn::SdfPushPullCommand())
DN_COMMAND("SDFFromObjects", dn::SdfFromObjectsCommand())
DN_COMMAND("SDFToMesh", dn::SdfToMeshCommand())
DN_COMMAND("SDFToNURBS", dn::SdfToMeshCommand(true))  // card 37C
