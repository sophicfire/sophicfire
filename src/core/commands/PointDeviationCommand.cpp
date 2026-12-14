// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PointDeviationCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/Document.h"
#include "core/PointInput.h"

namespace dn {

namespace {

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

const char* const kLines[3] = {"Bad", "All", "None"};
const ON_Color kGrade[4] = {ON_Color(20, 170, 60), ON_Color(235, 190, 0), ON_Color(220, 30, 30), ON_Color(150, 150, 150)};

// Remembered while the program runs (docs/commands/point_deviation.md, item 1); unset until first used (then from the
// document's tolerance).
struct Kept {
    bool set = false;
    double good = 0, bad = 0, ignore = 0;
    int lines = 0;
};
Kept& kept()
{
    static Kept k;
    return k;
}

bool isTarget(const ON_Geometry* g) { return ON_Curve::Cast(g) || ON_Brep::Cast(g); }

}  // namespace

void PointDeviationCommand::keep() const { kept() = {true, m_good, m_bad, m_ignore, int(m_lines)}; }

Prompt PointDeviationCommand::prompt() const
{
    Prompt p;
    switch (m_ask) {
    case Ask::Good: p.text = "Distance within which points are good"; return p;
    case Ask::Bad: p.text = "Distance beyond which points are bad"; return p;
    case Ask::Ignore: p.text = "Distance beyond which points are left out (0: none)"; return p;
    case Ask::None: break;
    }
    if (m_stage == Stage::Targets) p.text = "Select curves, surfaces or polysurfaces to measure to. Press Enter when done";
    else if (m_stage == Stage::Points) p.text = "Select points or point clouds. Press Enter when done";
    else p.text = "Press Enter when done";
    p.selectObjects = m_stage != Stage::Shown;
    p.options = {{"Good", num(m_good)}, {"Bad", num(m_bad)}, {"Ignore", m_ignore > 0 ? num(m_ignore) : "None"}, {"Lines", kLines[int(m_lines)]}};
    return p;
}

Step PointDeviationCommand::start(CommandContext& ctx, const std::string&)
{
    const Kept& k = kept();
    const double tol = ctx.doc.absoluteTolerance();
    m_good = k.set ? k.good : 10 * tol;
    m_bad = k.set ? k.bad : 100 * tol;
    m_ignore = k.set ? k.ignore : 0;
    m_lines = Lines(k.set ? k.lines : 0);
    // Objects chosen first: the curves and surfaces among them are the targets.
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && isTarget(o->geometry.get())) m_targets.push_back(id);
    if (!m_targets.empty()) {
        ctx.doc.clearSelection();
        m_stage = Stage::Points;
    }
    return cont(prompt());
}

std::string PointDeviationCommand::summary(const CommandContext& ctx) const
{
    size_t n[4] = {0, 0, 0, 0}, measured = 0;
    double largest = 0, sum = 0;
    for (const PointDistance& d : m_found) {
        if (!d.found) continue;
        const PointGrade g = gradeOf(d.distance, m_good, m_bad, m_ignore);
        ++n[int(g)];
        if (g == PointGrade::Ignored) continue;
        ++measured;
        largest = std::max(largest, d.distance);
        sum += d.distance;
    }
    std::string msg = std::to_string(m_found.size()) + (m_found.size() == 1 ? " point: " : " points: ") + std::to_string(n[0]) + " good, " +
                      std::to_string(n[1]) + " within " + num(m_bad) + ", " + std::to_string(n[2]) + " bad.";
    if (measured) msg += " Largest " + lengthText(ctx.doc, largest, 3) + ", average " + lengthText(ctx.doc, sum / double(measured), 3) + ".";
    if (n[3]) msg += " " + std::to_string(n[3]) + " ignored (farther than " + num(m_ignore) + ").";
    return msg;
}

Step PointDeviationCommand::measure(CommandContext& ctx)
{
    std::vector<ON_3dPoint> points;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        if (const auto* p = ON_Point::Cast(o->geometry.get())) points.push_back(p->point);
        else if (const auto* c = ON_PointCloud::Cast(o->geometry.get()))
            for (int i = 0; i < c->m_P.Count(); ++i) points.push_back(c->m_P[i]);
    }
    if (points.empty()) return cont(prompt(), "Select points or point clouds.");
    std::vector<const ON_Geometry*> targets;
    for (ObjectId id : m_targets)
        if (const Object* o = ctx.doc.find(id)) targets.push_back(o->geometry.get());
    m_found = pointDistances(targets, points);
    ctx.doc.clearSelection();
    m_stage = Stage::Shown;
    return cont(prompt(), summary(ctx));
}

Step PointDeviationCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_ask != Ask::None) {
        const Ask was = m_ask;
        m_ask = Ask::None;
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cont(prompt());
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v || *v < 0) return cont(prompt(), "Type a distance, 0 or more.");
        if (was == Ask::Good) m_good = *v;
        else if (was == Ask::Bad) m_bad = *v;
        else m_ignore = *v;
        if (m_bad < m_good) std::swap(m_good, m_bad);
        return cont(prompt(), m_stage == Stage::Shown ? summary(ctx) : std::string());
    }
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "good")) m_ask = Ask::Good;
        else if (isOption(in.text, "bad")) m_ask = Ask::Bad;
        else if (isOption(in.text, "ignore")) m_ask = Ask::Ignore;
        else if (isOption(in.text, "lines")) m_lines = Lines((int(m_lines) + 1) % 3);
        else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt());
    switch (m_stage) {
    case Stage::Targets:
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && isTarget(o->geometry.get())) m_targets.push_back(id);
        if (m_targets.empty()) return ctx.doc.selected().empty() ? Step{Step::State::Cancelled, {}, {}}
                                                                  : cont(prompt(), "Select curves, surfaces or polysurfaces.");
        ctx.doc.clearSelection();
        m_stage = Stage::Points;
        return cont(prompt());
    case Stage::Points:
        // A box round the points often takes in the surface too: only the points count.
        if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        return measure(ctx);
    case Stage::Shown:
        keep();
        return {Step::State::Done, {}, {}};
    }
    return cont(prompt());
}

Preview PointDeviationCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    if (m_stage != Stage::Shown) return pv;
    PreviewMarks marks[4];
    for (int g = 0; g < 4; ++g) marks[g] = {{}, {}, kGrade[g], 1.4f};
    for (const PointDistance& d : m_found) {
        if (!d.found) continue;
        const int g = int(gradeOf(d.distance, m_good, m_bad, m_ignore));
        marks[g].dots.push_back(d.point);
        const bool line = m_lines == Lines::All ? g != int(PointGrade::Ignored) : m_lines == Lines::Bad && g == int(PointGrade::Bad);
        if (line && d.distance > 0) marks[g].curves.push_back(std::make_shared<ON_LineCurve>(d.point, d.nearest));
    }
    for (int g = 3; g >= 0; --g)  // bad ones drawn last, on top
        if (!marks[g].dots.empty()) pv.marks.push_back(marks[g]);
    return pv;
}

}  // namespace dn
