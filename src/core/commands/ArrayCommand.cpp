// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ArrayCommand.h"

#include <map>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/ControlPoints.h"
#include "core/Modifiers.h"  // card 62B: copies carry the modifier stack (Reference=Yes: shared)
#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}
std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// Counts are kept while the program runs (docs/commands/array.md, item 3); spacings and angles are not.
int s_nx = 3, s_ny = 3, s_nz = 1;
int s_polar = 6;
int s_linear = 3;
constexpr int kMaxCount = 10000;
constexpr int kMaxPreviewCopies = 400;  // the preview stops drawing past this many copies

std::optional<int> wholeNumber(const std::string& text, int least)
{
    const auto n = parseNumber(text);
    if (!n || std::abs(*n - std::round(*n)) > 1e-9 || *n < least || *n > kMaxCount) return std::nullopt;
    return int(std::lround(*n));
}

}  // namespace

const char* ArrayCommand::name() const
{
    switch (m_kind) {
    case Kind::Rect: return "Array";
    case Kind::Polar: return "ArrayPolar";
    case Kind::Linear: return "ArrayLinear";
    }
    return "";
}

Step ArrayCommand::cont(std::string msg) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

ArrayCommand::Stage ArrayCommand::afterX() const { return m_ny > 1 ? Stage::SpacingY : afterY(); }
ArrayCommand::Stage ArrayCommand::afterY() const { return m_nz > 1 ? Stage::SpacingZ : Stage::Confirm; }

Prompt ArrayCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = "Select objects to array. Press Enter when done";
        p.selectObjects = true;
        return p;
    case Stage::CountX: p.text = "Number in X direction <" + std::to_string(m_nx) + ">"; break;
    case Stage::CountY: p.text = "Number in Y direction <" + std::to_string(m_ny) + ">"; break;
    case Stage::CountZ: p.text = "Number in Z direction <" + std::to_string(m_nz) + ">"; break;
    case Stage::Cell: p.text = "Unit cell or X spacing"; break;
    case Stage::CellCorner: p.text = "Other corner of unit cell, or X spacing"; break;
    case Stage::SpacingY: p.text = "Y spacing, or first reference point"; break;
    case Stage::SpacingZ: p.text = "Z spacing, or first reference point"; break;
    case Stage::SpacingY2:
    case Stage::SpacingZ2:
    case Stage::FillRef:
    case Stage::Ref2: p.text = "Second reference point"; break;
    case Stage::Center: p.text = "Center of polar array"; break;
    case Stage::Count: p.text = "Number of items <" + std::to_string(m_count) + ">"; break;
    case Stage::Fill: p.text = "Angle to fill or first reference point <360>"; break;
    case Stage::Ref1: p.text = "First reference point"; break;
    case Stage::Confirm: p.text = "Press Enter to accept"; break;
    case Stage::Value: p.text = "New value for " + m_pending; break;
    }
    if (m_stage == Stage::Value) return p;
    if (m_kind == Kind::Polar && m_stage != Stage::Center) {
        if (m_stage == Stage::Confirm) {
            p.options.push_back({"Items", std::to_string(m_count)});
            p.options.push_back({"FillAngle", num(m_fill)});
            const double step = std::abs(std::abs(m_fill) - 360) < 1e-9 ? m_fill / m_count : m_fill / (m_count - 1);
            p.options.push_back({"StepAngle", num(step)});
        }
        p.options.push_back({"Rotate", m_rotate ? "Yes" : "No"});
    }
    if (m_kind == Kind::Linear && (m_stage == Stage::Count || m_stage == Stage::Ref1 || m_stage == Stage::Ref2)) {  // card 39G3
        p.options = {{"Twist", num(m_twist)}, {"Scale", num(m_scale)}, {"ScaleAlong", m_scaleAlong ? "Yes" : "No"}};
    }
    if (m_kind == Kind::Rect && m_stage == Stage::Confirm) {
        p.options = {{"XNumber", std::to_string(m_nx)}, {"YNumber", std::to_string(m_ny)}, {"ZNumber", std::to_string(m_nz)},
                     {"XSpacing", num(m_sx)},          {"YSpacing", num(m_sy)},          {"ZSpacing", num(m_sz)}};
    }
    if (m_stage == Stage::FillRef) p.orthoFrom = m_center;
    // Card 62B (docs/commands/batch62_live_modeling.md): Reference=Yes, the copies share the original's base and modifier
    // layers (not remembered: No each time).
    p.options.push_back({"Reference", m_reference ? "Yes" : "No"});
    return p;
}

double ArrayCommand::fillAt(const ON_3dPoint& p) const
{
    const ON_3dVector ax = m_plane.zaxis;
    ON_3dVector v1 = m_ref - m_center, v2 = p - m_center;
    v1 -= (v1 * ax) * ax;
    v2 -= (v2 * ax) * ax;
    double a = std::atan2(ON_CrossProduct(v1, v2) * ax, v1 * v2) * 180.0 / ON_PI;
    if (a <= 1e-9) a += 360;  // counterclockwise, so a pick just behind the first point fills almost all
    return a;
}

std::vector<ON_Xform> ArrayCommand::transforms(const CommandContext& ctx, ObjectId id,
                                               const std::optional<ON_3dPoint>& cursor) const
{
    std::vector<ON_Xform> out;
    const double tol = ctx.doc.absoluteTolerance();
    switch (m_kind) {
    case Kind::Rect: {
        double sx = m_sx, sy = m_sy, sz = m_sz;
        // The stage being answered takes its value from the cursor.
        if (cursor && m_stage == Stage::CellCorner) {
            const ON_3dVector v = *cursor - m_ref;
            sx = v * m_plane.xaxis;
            if (m_ny > 1) sy = v * m_plane.yaxis;
        } else if (cursor && (m_stage == Stage::SpacingY2 || m_stage == Stage::SpacingZ2)) {
            const ON_3dVector v = *cursor - m_ref;
            const ON_3dVector& a = m_stage == Stage::SpacingY2 ? m_plane.yaxis : m_plane.zaxis;
            double s = v * a;
            if (std::abs(s) <= tol) s = v.Length();
            (m_stage == Stage::SpacingY2 ? sy : sz) = s;
        } else if (m_stage == Stage::Cell || m_stage == Stage::CellCorner) {
            return out;
        }
        if (std::abs(sx) <= tol && m_nx > 1) return out;
        for (int k = 0; k < m_nz; ++k)
            for (int j = 0; j < m_ny; ++j)
                for (int i = 0; i < m_nx; ++i) {
                    if (i == 0 && j == 0 && k == 0) continue;
                    out.push_back(ON_Xform::TranslationTransformation(i * sx * m_plane.xaxis + j * sy * m_plane.yaxis +
                                                                      k * sz * m_plane.zaxis));
                }
        return out;
    }
    case Kind::Polar: {
        double fill = m_fill;
        if (m_stage == Stage::FillRef) {
            if (!cursor) return out;
            fill = fillAt(*cursor);
        } else if (m_stage != Stage::Confirm && m_stage != Stage::Value && m_stage != Stage::Fill) {
            return out;
        }
        const double step = std::abs(std::abs(fill) - 360) < 1e-9 ? fill / m_count : fill / (m_count - 1);
        // Rotate=No: each copy only moves, by where the rotation takes the middle of the object.
        ON_3dPoint mid = ON_3dPoint::Origin;
        if (!m_rotate)
            if (const Object* o = ctx.doc.find(id)) mid = o->geometry->BoundingBox().Center();
        for (int k = 1; k < m_count; ++k) {
            ON_Xform r;
            r.Rotation(k * step * ON_PI / 180.0, m_plane.zaxis, m_center);
            out.push_back(m_rotate ? r : ON_Xform::TranslationTransformation(r * mid - mid));
        }
        return out;
    }
    case Kind::Linear: {
        ON_3dVector step = m_step;
        if (m_stage == Stage::Ref2 && cursor) step = *cursor - m_ref;
        if (step.Length() <= tol) return out;
        // Card 39G3: Twist and Scale about the axis along the step through the first reference point, k times for copy k.
        ON_3dVector axis = step;
        axis.Unitize();
        for (int k = 1; k < m_count; ++k) {
            ON_Xform xf = ON_Xform::TranslationTransformation(k * step);
            if (std::abs(m_twist) > 1e-12) {
                ON_Xform r;
                r.Rotation(k * m_twist * ON_PI / 180.0, axis, m_ref);
                xf = xf * r;
            }
            if (std::abs(m_scale - 1) > 1e-12) {
                const double s = std::pow(m_scale, k);
                ON_Xform sc = ON_Xform::IdentityTransformation;
                // p' = ref + s (p - ref), less (s - 1) of its part along the axis when ScaleAlong=No.
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j)
                        sc.m_xform[i][j] = (i == j ? s : 0) + (m_scaleAlong ? 0 : (1 - s) * axis[i] * axis[j]);
                for (int i = 0; i < 3; ++i) {
                    double moved = 0;
                    for (int j = 0; j < 3; ++j) moved += sc.m_xform[i][j] * m_ref[j];
                    sc.m_xform[i][3] = m_ref[i] - moved;
                }
                xf = xf * sc;
            }
            out.push_back(xf);
        }
        return out;
    }
    }
    return out;
}

Step ArrayCommand::afterCounts()
{
    if (m_nx == 1 && m_ny == 1 && m_nz == 1) return {Step::State::Cancelled, {}, "Nothing to copy: every number is 1."};
    m_stage = m_nx > 1 ? Stage::Cell : afterX();  // no X copies: no X spacing to ask
    return cont();
}

Step ArrayCommand::make(CommandContext& ctx)
{
    std::vector<ObjectId> all = m_objects;
    std::size_t made = 0;
    // Copy k of every object together: each copy of a group is a group of its own.
    std::map<std::size_t, std::vector<std::pair<ObjectId, ObjectId>>> instances;
    for (ObjectId id : m_objects) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        const int layer = o->layer;
        const int linetype = o->linetype;
        const std::string name = o->name;
        const ON_Color color = o->color;
        const ON_Plane frame0 = o->frame;
        const auto look = o->fileLook;
        std::size_t k = 0;
        for (const ON_Xform& xf : transforms(ctx, id, std::nullopt)) {
            ++k;
            auto g = transformedTarget(ctx.doc, id, xf);
            if (!g) continue;
            const ON_Plane frame = transformedFrame(frame0, xf);
            if (ObjectId c = ctx.doc.add(*g, layer, &frame)) {
                ctx.doc.setObjectFileLook(c, look, &xf);
                ctx.doc.copyAttributes(c, linetype, name, color);
                carryStack(ctx.doc, id, c, xf, m_reference);  // card 62B: its own stack, or shared (Reference=Yes)
                all.push_back(c);
                instances[k].push_back({id, c});
                ++made;
            }
        }
    }
    for (const auto& [k, pairs] : instances) ctx.doc.copyGroups(pairs);
    ctx.doc.setSelection(all);  // the originals and the copies (docs/commands/array.md, item 4)
    std::string said = std::to_string(made) + (made == 1 ? " copy" : " copies") + " made.";
    if (m_kind == Kind::Linear && (std::abs(m_twist) > 1e-12 || std::abs(m_scale - 1) > 1e-12)) {  // card 39G3
        said += " Each turned " + num(m_twist) + " degrees";
        if (std::abs(m_scale - 1) > 1e-12) said += " and scaled " + num(m_scale) + (m_scaleAlong ? "" : " across the axis");
        said += " more than the last, about the axis through the first reference point.";
    }
    return {Step::State::Done, {}, said};
}

bool ArrayCommand::option(const std::string& typed)
{
    if (m_stage != Stage::Select && m_stage != Stage::Value && lower(typed).size() >= 3 && isOption(typed, "Reference")) {  // card 62B
        m_reference = !m_reference;
        return true;
    }
    if (m_kind == Kind::Polar && m_stage != Stage::Center && m_stage != Stage::Select && isOption(typed, "rotate")) {
        m_rotate = !m_rotate;
        return true;
    }
    if (m_kind == Kind::Linear && (m_stage == Stage::Count || m_stage == Stage::Ref1 || m_stage == Stage::Ref2)) {  // card 39G3
        const std::string t = lower(typed);
        if (t.size() > 5 && isOption(typed, "ScaleAlong")) {
            m_scaleAlong = !m_scaleAlong;
            return true;
        }
        if (isOption(typed, "Twist")) m_pending = "Twist";
        else if (t.size() >= 2 && t.size() <= 5 && isOption(typed, "Scale")) m_pending = "Scale";
        if (m_pending.empty()) return false;
        m_back = m_stage;
        m_stage = Stage::Value;
        return true;
    }
    if (m_stage != Stage::Confirm) return false;
    static const char* rect[] = {"XNumber", "YNumber", "ZNumber", "XSpacing", "YSpacing", "ZSpacing"};
    static const char* polar[] = {"Items", "FillAngle", "StepAngle"};
    if (m_kind == Kind::Rect) {
        for (const char* n : rect)
            if (isOption(typed, n)) m_pending = n;
    } else if (m_kind == Kind::Polar) {
        for (const char* n : polar)
            if (isOption(typed, n)) m_pending = n;
    }
    if (m_pending.empty()) return false;
    m_stage = Stage::Value;
    return true;
}

Step ArrayCommand::setValue(CommandContext& ctx, double v)
{
    const double tol = ctx.doc.absoluteTolerance();
    const bool whole = std::abs(v - std::round(v)) <= 1e-9;
    const std::string name = m_pending;
    auto count = [&](int least, int& to, int* keep) -> bool {
        if (!whole || v < least || v > kMaxCount) return false;
        to = int(std::lround(v));
        if (keep) *keep = to;
        return true;
    };
    bool ok = true;
    if (name == "XNumber") ok = count(1, m_nx, &s_nx);
    else if (name == "YNumber") ok = count(1, m_ny, &s_ny);
    else if (name == "ZNumber") ok = count(1, m_nz, &s_nz);
    else if (name == "Items") ok = count(2, m_count, &s_polar);
    else if (name == "XSpacing" || name == "YSpacing" || name == "ZSpacing") {
        ok = std::abs(v) > tol;
        if (ok) (name == "XSpacing" ? m_sx : name == "YSpacing" ? m_sy : m_sz) = v;
    } else if (name == "Twist") {  // card 39G3: degrees each copy turns more than the last
        ok = std::isfinite(v) && std::abs(v) < 360;
        if (ok) m_twist = v;
    } else if (name == "Scale") {  // card 39G3: each copy's size over the last one's
        ok = std::isfinite(v) && v > 1e-6 && v < 1e6;
        if (ok) m_scale = v;
    } else if (name == "FillAngle") {
        ok = std::abs(v) > 1e-9 && std::abs(v) <= 360 + 1e-9;
        if (ok) m_fill = v;
    } else if (name == "StepAngle") {
        // Keeps the number of items; the fill follows (and a full turn is kept as a full turn).
        ok = std::abs(v) > 1e-9 && std::abs(v) * (m_count - 1) <= 360 + 1e-9;
        if (ok) m_fill = std::abs(std::abs(v) * m_count - 360) < 1e-9 ? std::copysign(360.0, v) : v * (m_count - 1);
    }
    if (!ok) return cont("That value cannot be used for " + name + ".");
    m_pending.clear();
    m_stage = m_back;
    m_back = Stage::Confirm;
    return cont();
}

Step ArrayCommand::start(CommandContext& ctx, const std::string&)
{
    m_plane = ctx.cplane;
    m_nx = s_nx;
    m_ny = s_ny;
    m_nz = s_nz;
    m_count = m_kind == Kind::Polar ? s_polar : s_linear;
    for (ObjectId id : transformTargets(ctx.doc))
        if (!movesPointsOnly(ctx.doc, id)) m_objects.push_back(id);  // whole objects only, not control points
    m_stage = m_objects.empty() ? Stage::Select
              : m_kind == Kind::Rect  ? Stage::CountX
              : m_kind == Kind::Polar ? Stage::Center
                                      : Stage::Count;
    return cont();
}

Step ArrayCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    const double tol = ctx.doc.absoluteTolerance();

    if (m_stage == Stage::Select) {
        if (in.kind != Input::Kind::Enter) return cont("Select objects in a viewport, then press Enter.");
        m_objects = ctx.doc.selected();
        if (m_objects.empty()) return {Step::State::Cancelled, {}, {}};
        m_plane = ctx.cplane;
        m_stage = m_kind == Kind::Rect ? Stage::CountX : m_kind == Kind::Polar ? Stage::Center : Stage::Count;
        return cont();
    }

    // Enter: keeps a count's default, fills a full turn, accepts the array; elsewhere it cancels.
    if (in.kind == Input::Kind::Enter) {
        switch (m_stage) {
        case Stage::CountX: m_stage = Stage::CountY; return cont();
        case Stage::CountY: m_stage = Stage::CountZ; return cont();
        case Stage::CountZ: return afterCounts();
        case Stage::Count: m_stage = m_kind == Kind::Polar ? Stage::Fill : Stage::Ref1; return cont();
        case Stage::Fill: m_fill = 360; m_stage = Stage::Confirm; return cont();
        case Stage::Value: m_pending.clear(); m_stage = m_back; m_back = Stage::Confirm; return cont();
        case Stage::Confirm: return make(ctx);
        default: return {Step::State::Cancelled, {}, {}};
        }
    }

    std::optional<double> number;
    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) {
        point = in.point;
    } else {
        if (option(in.text)) return cont();
        number = parseNumber(in.text);
        if (!number) {
            point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!point) return cont("Unknown input: \"" + in.text + "\"");
            ctx.lastPoint = point;
        }
    }

    switch (m_stage) {
    case Stage::Select: break;
    case Stage::CountX:
    case Stage::CountY:
    case Stage::CountZ: {
        const auto n = number ? wholeNumber(in.text, 1) : std::nullopt;
        if (!n) return cont("Type a whole number from 1 to " + std::to_string(kMaxCount) + ".");
        if (m_stage == Stage::CountX) s_nx = m_nx = *n;
        else if (m_stage == Stage::CountY) s_ny = m_ny = *n;
        else s_nz = m_nz = *n;
        if (m_stage == Stage::CountZ) return afterCounts();
        m_stage = m_stage == Stage::CountX ? Stage::CountY : Stage::CountZ;
        return cont();
    }
    case Stage::Cell:
    case Stage::CellCorner:
        if (number) {
            if (std::abs(*number) <= tol) return cont("The spacing must not be zero.");
            m_sx = *number;
            m_stage = afterX();
            return cont();
        }
        if (m_stage == Stage::Cell) {
            m_ref = *point;
            m_stage = Stage::CellCorner;
            return cont();
        } else {
            const ON_3dVector v = *point - m_ref;
            const double dx = v * m_plane.xaxis, dy = v * m_plane.yaxis;
            if (std::abs(dx) <= tol) return cont("The unit cell needs a width in X.");
            m_sx = dx;
            if (m_ny > 1 && std::abs(dy) > tol) {  // a rectangle: X and Y spacing at once
                m_sy = dy;
                m_stage = afterY();
            } else {
                m_stage = afterX();
            }
            return cont();
        }
    case Stage::SpacingY:
    case Stage::SpacingZ:
        if (number) {
            if (std::abs(*number) <= tol) return cont("The spacing must not be zero.");
            (m_stage == Stage::SpacingY ? m_sy : m_sz) = *number;
            m_stage = m_stage == Stage::SpacingY ? afterY() : Stage::Confirm;
            return cont();
        }
        m_ref = *point;
        m_stage = m_stage == Stage::SpacingY ? Stage::SpacingY2 : Stage::SpacingZ2;
        return cont();
    case Stage::SpacingY2:
    case Stage::SpacingZ2: {
        if (number) return cont("Pick the second reference point.");
        const ON_3dVector v = *point - m_ref;
        if (v.Length() <= tol) return cont("The two points must differ.");
        const bool y = m_stage == Stage::SpacingY2;
        double s = v * (y ? m_plane.yaxis : m_plane.zaxis);
        if (std::abs(s) <= tol) s = v.Length();  // measured across: the distance itself
        (y ? m_sy : m_sz) = s;
        m_stage = y ? afterY() : Stage::Confirm;
        return cont();
    }
    case Stage::Center:
        if (!point) return cont("Pick the center of the array.");
        m_center = *point;
        m_plane = ctx.cplane;
        m_stage = Stage::Count;
        return cont();
    case Stage::Count: {
        const auto n = number ? wholeNumber(in.text, 2) : std::nullopt;
        if (!n) return cont("Type a whole number from 2 to " + std::to_string(kMaxCount) + ".");
        m_count = *n;
        (m_kind == Kind::Polar ? s_polar : s_linear) = *n;
        m_stage = m_kind == Kind::Polar ? Stage::Fill : Stage::Ref1;
        return cont();
    }
    case Stage::Fill:
        if (number) {
            if (std::abs(*number) <= 1e-9 || std::abs(*number) > 360 + 1e-9)
                return cont("The angle must be more than 0 and at most 360 degrees.");
            m_fill = *number;
            m_stage = Stage::Confirm;
            return cont();
        } else {
            ON_3dVector v = *point - m_center;
            v -= (v * m_plane.zaxis) * m_plane.zaxis;
            if (v.Length() <= tol) return cont("The reference point must differ from the center.");
            m_ref = *point;
            m_stage = Stage::FillRef;
            return cont();
        }
    case Stage::FillRef: {
        if (number) return cont("Pick the second reference point.");
        ON_3dVector v = *point - m_center;
        v -= (v * m_plane.zaxis) * m_plane.zaxis;
        if (v.Length() <= tol) return cont("The reference point must differ from the center.");
        m_fill = fillAt(*point);
        m_stage = Stage::Confirm;
        return cont();
    }
    case Stage::Ref1:
        if (!point) return cont("Pick the first reference point.");
        m_ref = *point;
        m_stage = Stage::Ref2;
        return cont();
    case Stage::Ref2: {
        if (!point) return cont("Pick the second reference point.");
        const ON_3dVector v = *point - m_ref;
        if (v.Length() <= tol) return cont("The two points must differ.");
        m_step = v;
        return make(ctx);
    }
    case Stage::Confirm: return cont("Press Enter to accept, or choose an option.");
    case Stage::Value:
        if (!number) return cont("Type a number.");
        return setValue(ctx, *number);
    }
    return cont();
}

Preview ArrayCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage == Stage::Select) return pv;
    const std::optional<ON_3dPoint> c = cursor.IsValid() ? std::optional<ON_3dPoint>(cursor) : std::nullopt;
    if (m_kind == Kind::Polar && m_center.IsValid()) pv.markers.push_back(m_center);
    const bool twoPoint = m_stage == Stage::CellCorner || m_stage == Stage::SpacingY2 || m_stage == Stage::SpacingZ2 ||
                          m_stage == Stage::FillRef || m_stage == Stage::Ref2;
    if (twoPoint) {
        pv.markers.push_back(m_ref);
        if (c) pv.guides.push_back({m_kind == Kind::Polar ? m_center : m_ref, *c});
        if (m_kind == Kind::Polar) pv.guides.push_back({m_center, m_ref});
        if (m_stage == Stage::CellCorner && c) {  // the unit cell as a rectangle
            const ON_3dVector v = *c - m_ref;
            const ON_3dVector dx = (v * m_plane.xaxis) * m_plane.xaxis, dy = (v * m_plane.yaxis) * m_plane.yaxis;
            pv.guides.push_back({m_ref, m_ref + dx, m_ref + dx + dy, m_ref + dy, m_ref});
        }
        if (m_stage == Stage::FillRef && c) {
            char buf[32];
            std::snprintf(buf, sizeof buf, "%.2f°", fillAt(*c));
            pv.readout = buf;
        }
    }
    int drawn = 0;
    for (ObjectId id : m_objects) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        for (const ON_Xform& xf : transforms(ctx, id, c)) {
            if (++drawn > kMaxPreviewCopies) return pv;
            std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
            if (!g || !g->Transform(xf)) continue;
            for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
        }
    }
    return pv;
}

}  // namespace dn
