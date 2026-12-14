// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FilletCornersCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/CurveCorners.h"
#include "core/PointInput.h"

namespace dn {

namespace {

double s_radius = 1;  // kept apart from Fillet's: as last time corners were rounded
// Card 34D (docs/commands/ai_freeform.md, gap 10): Continuity=Arc (G1, the default) or Curvature (G2 blends from the
// same tangent points). Remembered.
bool s_curvature = false;

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

}  // namespace

Prompt FilletCornersCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Select) {
        p.text = "Select curves to fillet the corners of. Press Enter when done";
        p.selectObjects = true;
    } else {
        p.text = "Fillet radius <" + number(s_radius) + ">";
    }
    p.options = {{"Continuity", m_curvature ? "Curvature" : "Arc"}};
    return p;
}

Step FilletCornersCommand::start(CommandContext& ctx, const std::string&)
{
    m_curvature = s_curvature;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) m_curves.push_back(id);
    if (!m_curves.empty()) m_stage = Stage::Radius;
    return cont(prompt());
}

Step FilletCornersCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        std::string t = in.text, v;
        if (const size_t eq = t.find('='); eq != std::string::npos) v = t.substr(eq + 1), t = t.substr(0, eq);
        std::transform(t.begin(), t.end(), t.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
        std::transform(v.begin(), v.end(), v.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
        if (t.size() >= 2 && std::string("continuity").rfind(t, 0) == 0) {
            if (v.empty()) m_curvature = !m_curvature;
            else if (v == "curvature" || v == "g2") m_curvature = true;
            else if (v == "arc" || v == "tangency" || v == "g1") m_curvature = false;
            else return cont(prompt(), "Continuity is Arc (G1) or Curvature (G2).");
            return cont(prompt());
        }
    }
    if (m_stage == Stage::Select) {
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select curves, then press Enter.");
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) m_curves.push_back(id);
        if (m_curves.empty()) return {Step::State::Cancelled, {}, "No curves selected."};
        m_stage = Stage::Radius;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return round(ctx, s_radius);
    const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
    if (!v || !(*v > 0)) return cont(prompt(), "The radius is a number greater than 0.");
    return round(ctx, *v);
}

Step FilletCornersCommand::round(CommandContext& ctx, double radius)
{
    const double tol = ctx.doc.absoluteTolerance();
    const double angleTol = ON_PI / 180;  // one degree: the joints of a curve that turn more are corners
    int filleted = 0, skipped = 0, without = 0;
    double largest = -1, tightest = 0;
    std::string why;
    for (ObjectId id : m_curves) {
        const Object* o = ctx.doc.find(id);
        const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) continue;
        CornersResult r = filletCorners(*c, radius, tol, angleTol, m_curvature);
        if (r.tightest > 0) tightest = tightest > 0 ? std::min(tightest, r.tightest) : r.tightest;
        if (!r.corners) ++without;
        filleted += r.filleted;
        skipped += r.skipped;
        if (r.skipped) largest = largest < 0 ? r.largest : std::min(largest, r.largest);
        if (r.curve) ctx.doc.replace(id, *r.curve);
        else if (r.corners && why.empty()) why = r.why;
    }
    s_radius = radius;
    s_curvature = m_curvature;
    std::string msg;
    if (!filleted && !skipped) {
        ctx.doc.clearSelection();
        return {Step::State::Cancelled, {}, without == 1 ? "That curve has no sharp corners." : "Those curves have no sharp corners."};
    }
    msg = std::to_string(filleted) + (filleted == 1 ? " corner filleted" : " corners filleted");
    if (skipped) {
        msg += "; " + std::to_string(skipped) + " skipped: the radius is too large for them";
        msg += largest > 0 ? " (largest that fits: " + number(std::floor(largest * 1000) / 1000) + ")." : ".";
    } else {
        msg += ".";
    }
    if (m_curvature && filleted)
        msg += " Curvature-continuous (G2) blends from the tangent points of radius " + number(radius) + "; the tightest bend in them has radius " +
               number(std::floor(tightest * 1000 + 0.5) / 1000) + ".";
    if (without) msg += " " + std::to_string(without) + (without == 1 ? " curve has" : " curves have") + " no sharp corners.";
    ctx.doc.clearSelection();
    if (!filleted) return {Step::State::Cancelled, {}, msg};
    return {Step::State::Done, {}, msg};
}

}  // namespace dn
