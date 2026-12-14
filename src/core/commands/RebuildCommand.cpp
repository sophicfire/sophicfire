// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "RebuildCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/Rebuild.h"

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

const char* fieldName(int f)
{
    static const char* names[] = {"Point count", "Degree", "U point count", "V point count", "U degree", "V degree"};
    return names[f];
}

// A NURBS form's free point count (a periodic one repeats `degree` points) and degree.
void countsOf(const ON_NurbsCurve& c, int& points, int& degree)
{
    degree = c.Degree();
    points = c.IsPeriodic() ? c.CVCount() - degree : c.CVCount();
}

}  // namespace

int& RebuildCommand::field(Field f)
{
    switch (f) {
    case Field::PointCount: return m_points;
    case Field::Degree: return m_degree;
    case Field::UPointCount: return m_uPoints;
    case Field::VPointCount: return m_vPoints;
    case Field::UDegree: return m_uDegree;
    case Field::VDegree: return m_vDegree;
    }
    return m_points;
}

Prompt RebuildCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Select) {
        p.text = "Select curves or surfaces to rebuild. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    if (m_stage == Stage::Master) {
        p.text = "Select the master curve: the others take its point count and degree";
        p.pickCurve = true;
        return p;
    }
    if (m_stage == Stage::Value) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%s <%d>", fieldName(int(m_field)), const_cast<RebuildCommand*>(this)->field(m_field));
        p.text = buf;
        return p;
    }
    p.text = "Press Enter to rebuild";
    auto num = [](int v) { return std::to_string(v); };
    if (!m_curves.empty()) {
        p.options.push_back({"PointCount", num(m_points)});
        p.options.push_back({"Degree", num(m_degree)});
        p.options.push_back({"PreserveTangents", m_keepTangents ? "Yes" : "No"});
        p.options.push_back({"SelectMasterCurve", ""});
    }
    if (!m_surfaces.empty()) {
        p.options.push_back({"UPointCount", num(m_uPoints)});
        p.options.push_back({"VPointCount", num(m_vPoints)});
        p.options.push_back({"UDegree", num(m_uDegree)});
        p.options.push_back({"VDegree", num(m_vDegree)});
    }
    p.options.push_back({"DeleteInput", m_deleteInput ? "Yes" : "No"});
    return p;
}

Step RebuildCommand::start(CommandContext& ctx, const std::string& args)
{
    std::string a;
    for (char ch : args)
        if (std::isalpha(static_cast<unsigned char>(ch))) a += char(std::tolower(static_cast<unsigned char>(ch)));
    m_askMaster = a.find("master") != std::string::npos;
    if (!ctx.doc.selected().empty()) return take(ctx, ctx.doc.selected());
    return cont(prompt());
}

Step RebuildCommand::pickMaster(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {  // back to the settings as they were
        m_stage = Stage::Settings;
        return cont(prompt());
    }
    const Object* o = in.kind == Input::Kind::Curve && in.object ? ctx.doc.find(ObjectId(in.object)) : nullptr;
    const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    ON_NurbsCurve nc;
    if (!c || !c->GetNurbForm(nc)) return cont(prompt(), "Pick a curve.");
    int points = 0, degree = 0;
    countsOf(nc, points, degree);
    // The master is the pattern, not rebuilt; the other curves take its counts.
    m_curves.erase(std::remove(m_curves.begin(), m_curves.end(), ObjectId(in.object)), m_curves.end());
    if (m_curves.empty() && m_surfaces.empty()) return {Step::State::Cancelled, {}, "Only the master curve was selected: nothing to rebuild."};
    m_points = std::max(points, degree + 1);
    m_degree = degree;
    m_stage = Stage::Settings;
    char buf[96];
    std::snprintf(buf, sizeof buf, "Master curve: %d points, degree %d. ", m_points, m_degree);
    return cont(prompt(), buf + recompute(ctx));
}

Step RebuildCommand::take(CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    m_curves.clear();
    m_surfaces.clear();
    size_t poly = 0, meshes = 0;
    for (ObjectId id : ids) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        if (ON_Mesh::Cast(o->geometry.get())) ++meshes;
        if (ON_Curve::Cast(o->geometry.get())) m_curves.push_back(id);
        else if (const auto* b = ON_Brep::Cast(o->geometry.get())) {
            if (b->m_F.Count() == 1) m_surfaces.push_back(id);
            else ++poly;
        }
    }
    const std::string polyNote = poly ? "A polysurface cannot be rebuilt as a whole; take its faces out first (ExtractSrf)." : "";
    // Meshes (the user, 2026-11-18): RebuildMesh makes them again with a face count.
    const std::string meshNote = meshes ? "Meshes are rebuilt with RebuildMesh (a number of faces)." : "";
    if (m_curves.empty() && m_surfaces.empty())
        return {Step::State::Cancelled, {}, poly ? polyNote : meshes ? meshNote : "No curves or surfaces selected."};
    // Settings start from the first curve's and the first surface's own counts.
    if (!m_curves.empty()) {
        ON_NurbsCurve nc;
        if (ON_Curve::Cast(ctx.doc.find(m_curves[0])->geometry.get())->GetNurbForm(nc)) {
            countsOf(nc, m_points, m_degree);
            m_points = std::max(m_points, m_degree + 1);
        }
    }
    if (!m_surfaces.empty()) {
        ON_NurbsSurface ns;
        if (ON_Brep::Cast(ctx.doc.find(m_surfaces[0])->geometry.get())->m_F[0].SurfaceOf()->GetNurbForm(ns)) {
            m_uDegree = ns.Degree(0), m_vDegree = ns.Degree(1);
            m_uPoints = ns.IsPeriodic(0) ? ns.CVCount(0) - m_uDegree : ns.CVCount(0);
            m_vPoints = ns.IsPeriodic(1) ? ns.CVCount(1) - m_vDegree : ns.CVCount(1);
        }
    }
    ctx.doc.clearSelection();
    m_stage = Stage::Settings;
    std::string msg = recompute(ctx);
    if (!polyNote.empty()) msg = polyNote + " " + msg;
    if (m_askMaster && !m_curves.empty()) m_stage = Stage::Master;  // the button: the master curve next
    return cont(prompt(), msg);
}

std::string RebuildCommand::recompute(const CommandContext& ctx)
{
    m_results.clear();
    m_deviation = 0;
    m_problem.clear();
    const double tol = ctx.doc.absoluteTolerance();
    for (ObjectId id : m_curves) {
        const auto* c = ON_Curve::Cast(ctx.doc.find(id)->geometry.get());
        double dev = 0;
        std::string why;
        auto r = rebuildCurve(*c, m_points, m_degree, m_keepTangents, dev, why);
        if (!r) {
            m_problem = why;
            m_results.clear();
            return why;
        }
        m_deviation = std::max(m_deviation, dev);
        m_results.push_back({id, std::move(r)});
    }
    for (ObjectId id : m_surfaces) {
        const auto* b = ON_Brep::Cast(ctx.doc.find(id)->geometry.get());
        double dev = 0;
        std::string why;
        auto r = rebuildFace(*b, m_uPoints, m_vPoints, m_uDegree, m_vDegree, tol, dev, why);
        if (!r) {
            m_problem = why;
            m_results.clear();
            return why;
        }
        m_deviation = std::max(m_deviation, dev);
        m_results.push_back({id, std::move(r)});
    }
    char buf[96];
    std::snprintf(buf, sizeof buf, "Maximum deviation %s.", lengthText(ctx.doc, m_deviation, 4).c_str());
    return buf;
}

Step RebuildCommand::finish(CommandContext& ctx)
{
    if (m_results.empty()) return cont(prompt(), m_problem.empty() ? "Nothing to rebuild." : m_problem);
    std::vector<ObjectId> made;
    for (auto& [id, g] : m_results) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        if (m_deleteInput) {
            if (ctx.doc.replace(id, *g)) made.push_back(id);
        } else {
            const ON_Plane frame = o->frame;
            if (ObjectId nid = ctx.doc.add(*g, o->layer, &frame)) made.push_back(nid);
        }
    }
    ctx.doc.setSelection(made);
    char buf[128];
    std::snprintf(buf, sizeof buf, "%zu %s rebuilt. Maximum deviation %s.", made.size(), made.size() == 1 ? "object" : "objects",
                  lengthText(ctx.doc, m_deviation, 4).c_str());
    return {Step::State::Done, {}, buf};
}

Step RebuildCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (m_stage == Stage::Value || m_stage == Stage::Master) {
            m_stage = Stage::Settings;
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Master) return pickMaster(ctx, in);
    if (m_stage == Stage::Select) {
        if (in.kind == Input::Kind::Enter) return take(ctx, ctx.doc.selected());
        return cont(prompt(), "Select curves or surfaces in a viewport, then press Enter.");
    }
    if (m_stage == Stage::Value) {
        if (in.kind == Input::Kind::Enter) {
            m_stage = Stage::Settings;
            return cont(prompt());
        }
        const auto n = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!n || *n < 1 || *n != std::floor(*n)) return cont(prompt(), "Type a whole number.");
        field(m_field) = int(*n);
        m_stage = Stage::Settings;
        return cont(prompt(), recompute(ctx));
    }
    // Settings.
    if (in.kind == Input::Kind::Enter) return finish(ctx);
    if (in.kind != Input::Kind::Text) return cont(prompt());
    if (auto n = parseNumber(in.text)) {
        // A number alone: the point count (both directions for surfaces).
        if (*n < 1 || *n != std::floor(*n)) return cont(prompt(), "Type a whole number.");
        m_points = m_uPoints = m_vPoints = int(*n);
        return cont(prompt(), recompute(ctx));
    }
    struct Named {
        const char* name;
        Field f;
        bool forCurves;
    };
    // Longer names first, so "UPointCount" is not taken for "UDegree" and the like.
    static const Named numeric[] = {{"PointCount", Field::PointCount, true},   {"Degree", Field::Degree, true},
                                    {"UPointCount", Field::UPointCount, false}, {"VPointCount", Field::VPointCount, false},
                                    {"UDegree", Field::UDegree, false},         {"VDegree", Field::VDegree, false}};
    for (const Named& nm : numeric) {
        if (nm.forCurves ? m_curves.empty() : m_surfaces.empty()) continue;
        if (isOption(in.text, nm.name)) {
            m_field = nm.f;
            m_stage = Stage::Value;
            return cont(prompt());
        }
    }
    if (!m_curves.empty() && isOption(in.text, "selectmastercurve")) {
        m_stage = Stage::Master;
        return cont(prompt());
    }
    if (!m_curves.empty() && isOption(in.text, "preservetangents")) {
        m_keepTangents = !m_keepTangents;
        return cont(prompt(), recompute(ctx));
    }
    if (isOption(in.text, "deleteinput")) {
        m_deleteInput = !m_deleteInput;
        return cont(prompt());
    }
    return cont(prompt(), "Unknown input: \"" + in.text + "\"");
}

Preview RebuildCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    // The rebuilt shapes and their new control points.
    Preview pv;
    if (m_stage == Stage::Select) return pv;
    for (const auto& [id, g] : m_results) {
        for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
        if (const auto* c = ON_NurbsCurve::Cast(g.get()))
            for (int i = 0; i < c->CVCount(); ++i) {
                ON_3dPoint p;
                c->GetCV(i, p);
                pv.markers.push_back(p);
            }
        if (const auto* b = ON_Brep::Cast(g.get()))
            if (const auto* s = ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf()))
                for (int i = 0; i < s->CVCount(0); ++i)
                    for (int j = 0; j < s->CVCount(1); ++j) {
                        ON_3dPoint p;
                        s->GetCV(i, j, p);
                        pv.markers.push_back(p);
                    }
    }
    pv.readout = "deviation " + lengthText(ctx.doc, m_deviation, 4);
    return pv;
}

}  // namespace dn
