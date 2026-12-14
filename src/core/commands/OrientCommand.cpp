// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "OrientCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/ControlPoints.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/commands/TransformCommand.h"

namespace dn {

namespace {

const char* const kOrdinal[3] = {"First", "Second", "Third"};

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

bool frameOf(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, ON_Plane& out)
{
    ON_3dVector x = b - a, z = ON_CrossProduct(x, c - a);
    if (!x.Unitize() || !z.Unitize()) return false;
    const ON_3dVector y = ON_CrossProduct(z, x);
    out = ON_Plane(a, x, y);
    return true;
}

// The smallest turn taking unit vector u to unit vector v, about `center`.
ON_Xform turning(const ON_3dVector& u, const ON_3dVector& v, const ON_3dPoint& center)
{
    ON_Xform r = ON_Xform::IdentityTransformation;
    ON_3dVector axis = ON_CrossProduct(u, v);
    const double sine = axis.Length(), cosine = u * v;
    if (sine > 1e-12) {
        axis.Unitize();
        r.Rotation(sine, cosine, axis, center);
    } else if (cosine < 0) {
        axis.PerpendicularTo(u);
        axis.Unitize();
        r.Rotation(ON_PI, axis, center);
    }
    return r;
}

}  // namespace

Prompt OrientCommand::prompt() const
{
    Prompt p;
    if (m_selecting) {
        p.text = "Select objects to orient. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    const int n = int(m_points.size());
    const bool target = n >= m_count;
    p.text = std::string(kOrdinal[target ? n - m_count : n]) + (target ? " target point" : " reference point");
    p.options = {{"Copy", m_copy ? "Yes" : "No"}};
    if (m_count == 2) p.options.push_back({"Scale", m_scale ? "Yes" : "No"});
    return p;
}

Step OrientCommand::start(CommandContext& ctx, const std::string& args)
{
    if (lower(args).find("copy") != std::string::npos) m_copy = true;
    m_objects = transformTargets(ctx.doc);
    m_selecting = m_objects.empty();
    return cont(prompt());
}

std::string OrientCommand::problemWith(const CommandContext& ctx, const ON_3dPoint& p) const
{
    const double tol = ctx.doc.absoluteTolerance();
    const int n = int(m_points.size());
    const int group = n >= m_count ? m_count : 0;  // where this set of points starts
    const int have = n - group;
    if (have >= 1 && p.DistanceTo(m_points[size_t(group + have - 1)]) <= tol) return "The points must be different.";
    if (have >= 1 && p.DistanceTo(m_points[size_t(group)]) <= tol) return "The points must be different.";
    if (have == 2) {
        ON_Plane f;
        if (!frameOf(m_points[size_t(group)], m_points[size_t(group + 1)], p, f) ||
            ON_CrossProduct(m_points[size_t(group + 1)] - m_points[size_t(group)], p - m_points[size_t(group)]).Length() <=
                tol * m_points[size_t(group + 1)].DistanceTo(m_points[size_t(group)]))
            return "The three points must not lie on one line.";
    }
    return "";
}

std::optional<ON_Xform> OrientCommand::transformTo(const ON_3dPoint& last) const
{
    if (int(m_points.size()) != 2 * m_count - 1) return std::nullopt;
    if (m_count == 3) {
        ON_Plane from, to;
        if (!frameOf(m_points[0], m_points[1], m_points[2], from) || !frameOf(m_points[3], m_points[4], last, to)) return std::nullopt;
        ON_Xform xf;
        xf.Rotation(from, to);
        return xf;
    }
    const ON_3dPoint a = m_points[0], b = m_points[1], c = m_points[2];
    ON_3dVector u = b - a, v = last - c;
    const double lu = u.Length(), lv = v.Length();
    if (!u.Unitize() || !v.Unitize()) return std::nullopt;
    const ON_Xform move = ON_Xform::TranslationTransformation(c - a);
    ON_Xform out = turning(u, v, c) * move;
    if (m_scale) out = ON_Xform::ScaleTransformation(c, lv / lu) * out;
    return out;
}

Step OrientCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_selecting) {
        if (in.kind == Input::Kind::Enter) {
            m_objects = ctx.doc.selected();
            if (m_objects.empty()) return {Step::State::Cancelled, {}, {}};
            m_selecting = false;
            return cont(prompt());
        }
        return cont(prompt(), "Select objects in a viewport, then press Enter.");
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) {
        point = in.point;
    } else {
        const std::string t = lower(in.text);
        if (!t.empty() && std::string("copy").rfind(t, 0) == 0) {
            m_copy = !m_copy;
            return cont(prompt());
        }
        if (m_count == 2 && !t.empty() && std::string("scale").rfind(t, 0) == 0) {
            m_scale = !m_scale;
            return cont(prompt());
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        ctx.lastPoint = point;
    }
    const std::string problem = problemWith(ctx, *point);
    if (!problem.empty()) return cont(prompt(), problem);
    if (int(m_points.size()) + 1 < 2 * m_count) {
        m_points.push_back(*point);
        return cont(prompt());
    }
    const auto xf = transformTo(*point);
    if (!xf) return cont(prompt(), "These points give no placement; pick another.");
    std::vector<ObjectId> copies;
    const std::string note = applyTransform(ctx.doc, m_objects, *xf, m_copy, copies);
    if (m_copy) ctx.doc.setSelection(copies);
    return {Step::State::Done, {}, note};
}

Preview OrientCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_selecting) return pv;
    for (const ON_3dPoint& p : m_points) pv.markers.push_back(p);
    const int n = int(m_points.size());
    if (!cursor.IsValid() || n == 0) return pv;
    // Lines between the points of each set; the last one to the cursor.
    for (int i = 1; i < n; ++i)
        if (i != m_count) pv.guides.push_back({m_points[size_t(i - 1)], m_points[size_t(i)]});
    if (n != m_count) pv.guides.push_back({m_points[size_t(n - 1)], cursor});
    if (!problemWith(ctx, cursor).empty()) return pv;
    if (const auto xf = transformTo(cursor)) {
        for (ObjectId id : m_objects)
            if (auto g = transformedTarget(ctx.doc, id, *xf))
                for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
        pv.highlight = true;
        pv.quiet = m_objects;
    }
    return pv;
}

}  // namespace dn
