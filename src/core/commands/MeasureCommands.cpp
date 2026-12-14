// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeasureCommands.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/CurveMath.h"
#include "core/Measure.h"
#include "core/PointInput.h"
#include "core/Picking.h"

namespace dn {

namespace {

const int kDecimals = 3;
const double kDegrees = 180.0 / 3.14159265358979323846;

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

// A point from a click or from typed text; nothing when the text is not a point.
std::optional<ON_3dPoint> pointFrom(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Point) return in.point;
    if (in.kind != Input::Kind::Text) return std::nullopt;
    const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (p) ctx.lastPoint = p;
    return p;
}

std::string plainNumber(double v, int decimals = kDecimals)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    return buf;
}

// "314.159 mm²": the length text with the power after its unit, if it has one.
std::string withPower(const Document& doc, double v, const char* power)
{
    std::string s = lengthText(doc, v, kDecimals);
    if (!s.empty() && std::isalpha(static_cast<unsigned char>(s.back()))) s += power;
    return s;
}

std::string errorText(double e)
{
    return " (+/- " + plainNumber(std::max(e, 1e-6), 6) + ")";
}

double curveLengthOf(const ON_Curve& c) { return arcLength(c, c.Domain().Min(), c.Domain().Max()); }

const char* plural(size_t n) { return n == 1 ? "" : "s"; }

double angleBetween(const ON_3dVector& a, const ON_3dVector& b)
{
    return std::atan2(ON_CrossProduct(a, b).Length(), a * b) * kDegrees;
}

}  // namespace

// ---- Length

namespace {
Prompt lengthPrompt()
{
    Prompt p;
    p.text = "Select curves or surface edges to measure. Press Enter when done";
    p.pickCurve = true;
    p.pickEdges = true;
    return p;
}
const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}
const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}
}  // namespace

Step LengthCommand::start(CommandContext& ctx, const std::string&)
{
    for (ObjectId id : ctx.doc.selected())
        if (curveOf(ctx, id)) m_curves.push_back(id);
    if (!m_curves.empty()) return report(ctx);
    return cont(lengthPrompt());
}

Step LengthCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Curve) {
        if (curveOf(ctx, in.object)) {
            auto it = std::find(m_curves.begin(), m_curves.end(), ObjectId(in.object));
            if (it == m_curves.end()) m_curves.push_back(in.object);
            else m_curves.erase(it);
        }
        return cont(lengthPrompt());
    }
    if (in.kind == Input::Kind::Edge) {
        if (in.object && brepOf(ctx, in.object)) {
            const auto key = std::make_pair(ObjectId(in.object), in.part);
            auto it = std::find(m_edges.begin(), m_edges.end(), key);
            if (it == m_edges.end()) m_edges.push_back(key);
            else m_edges.erase(it);
        }
        return cont(lengthPrompt());
    }
    if (in.kind == Input::Kind::Edges) {  // a box adds what it takes in and drops nothing
        for (const auto& [id, ei] : in.parts) {
            const auto key = std::make_pair(ObjectId(id), ei);
            if (brepOf(ctx, id) && std::find(m_edges.begin(), m_edges.end(), key) == m_edges.end()) m_edges.push_back(key);
        }
        return cont(lengthPrompt());
    }
    if (in.kind == Input::Kind::Box) {
        // Curves: a crossing box takes any it touches, a window only those wholly inside.
        std::map<ObjectId, std::pair<bool, bool>> reach;  // any point inside, every point inside
        for (const BoxSample& s : in.samples) {
            auto [it, fresh] = reach.try_emplace(ObjectId(s.object), false, true);
            (void)fresh;
            it->second.first = it->second.first || s.inside;
            it->second.second = it->second.second && s.inside;
        }
        for (const auto& [id, r] : reach)
            if ((in.crossing ? r.first : r.second) && curveOf(ctx, id) &&
                std::find(m_curves.begin(), m_curves.end(), id) == m_curves.end())
                m_curves.push_back(id);
        return cont(lengthPrompt());
    }
    if (in.kind != Input::Kind::Enter) return cont(lengthPrompt(), "Click curves or edges, then press Enter.");
    if (m_curves.empty() && m_edges.empty()) return {Step::State::Cancelled, {}, {}};
    return report(ctx);
}

Step LengthCommand::report(CommandContext& ctx) const
{
    std::vector<double> lengths;
    for (ObjectId id : m_curves)
        if (const ON_Curve* c = curveOf(ctx, id)) lengths.push_back(curveLengthOf(*c));
    for (const auto& [id, ei] : m_edges)
        if (const ON_Brep* b = brepOf(ctx, id); b && ei >= 0 && ei < b->m_E.Count())
            lengths.push_back(curveLengthOf(b->m_E[ei]));
    if (lengths.empty()) return {Step::State::Cancelled, {}, "Nothing to measure."};
    std::string msg;
    double total = 0;
    for (size_t i = 0; i < lengths.size(); ++i) {
        total += lengths[i];
        if (lengths.size() > 1)
            msg += "Length " + std::to_string(i + 1) + " = " + lengthText(ctx.doc, lengths[i], kDecimals) + "\n";
    }
    msg += (lengths.size() > 1 ? "Total length = " : "Length = ") + lengthText(ctx.doc, total, kDecimals);
    return {Step::State::Done, {}, msg};
}

Preview LengthCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    for (const auto& [id, ei] : m_edges)
        if (const ON_Brep* b = brepOf(ctx, id); b && ei >= 0 && ei < b->m_E.Count())
            if (ON_Curve* c = b->m_E[ei].DuplicateCurve()) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c));
    for (ObjectId id : m_curves)
        if (const ON_Curve* c = curveOf(ctx, id)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c->DuplicateCurve()));
    pv.highlight = true;
    return pv;
}

// ---- Distance

namespace {
Prompt distancePrompt(bool second)
{
    Prompt p;
    p.text = second ? "Second point" : "First point";
    return p;
}
}  // namespace

Step DistanceCommand::start(CommandContext&, const std::string&) { return cont(distancePrompt(false)); }

Step DistanceCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    const auto p = pointFrom(ctx, in);
    if (!p) return cont(distancePrompt(bool(m_first)), "Unknown input: \"" + in.text + "\"");
    if (!m_first) {
        m_first = p;
        return cont(distancePrompt(true));
    }
    const ON_3dVector d = *p - *m_first;
    return {Step::State::Done, {},
            "Distance = " + lengthText(ctx.doc, d.Length(), kDecimals) + "   dX = " + plainNumber(d.x) +
                "  dY = " + plainNumber(d.y) + "  dZ = " + plainNumber(d.z)};
}

Preview DistanceCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!m_first) return pv;
    pv.markers = {*m_first};
    if (cursor.IsValid()) {
        pv.guides = {{*m_first, cursor}};
        pv.readout = lengthText(ctx.doc, m_first->DistanceTo(cursor), kDecimals);
    }
    return pv;
}

// ---- Angle

namespace {
Prompt anglePrompt(size_t given)
{
    static const char* const text[4] = {"Start of first line", "End of first line", "Start of second line",
                                        "End of second line"};
    Prompt p;
    p.text = text[std::min<size_t>(given, 3)];
    return p;
}
}  // namespace

Step AngleCommand::start(CommandContext&, const std::string&) { return cont(anglePrompt(0)); }

Step AngleCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    const auto p = pointFrom(ctx, in);
    if (!p) return cont(anglePrompt(m_points.size()), "Unknown input: \"" + in.text + "\"");
    if (m_points.size() % 2 == 1 && m_points.back().DistanceTo(*p) <= ctx.doc.absoluteTolerance())
        return cont(anglePrompt(m_points.size()), "The two ends of a line must differ; pick another point.");
    m_points.push_back(*p);
    if (m_points.size() < 4) return cont(anglePrompt(m_points.size()));
    return {Step::State::Done, {},
            "Angle = " + plainNumber(angleBetween(m_points[1] - m_points[0], m_points[3] - m_points[2])) + "\xC2\xB0"};
}

Preview AngleCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    pv.markers = m_points;
    if (m_points.size() >= 2) pv.guides.push_back({m_points[0], m_points[1]});
    if (m_points.size() % 2 == 1 && cursor.IsValid()) pv.guides.push_back({m_points.back(), cursor});
    if (m_points.size() == 3 && cursor.IsValid() && m_points[2].DistanceTo(cursor) > 0)
        pv.readout = plainNumber(angleBetween(m_points[1] - m_points[0], cursor - m_points[2]), 2) + "\xC2\xB0";
    return pv;
}

// ---- Area and Volume

Prompt MassCommand::prompt() const
{
    Prompt p;
    p.text = m_volume ? "Select closed polysurfaces or meshes. Press Enter when done"
                      : "Select surfaces, polysurfaces, meshes or closed planar curves. Press Enter when done";
    p.selectObjects = true;
    return p;
}

Step MassCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return report(ctx);
    return cont(prompt());
}

Step MassCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects in a viewport, then press Enter.");
    if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
    return report(ctx);
}

Step MassCommand::report(CommandContext& ctx) const
{
    std::vector<Measured> found;
    size_t other = 0, open = 0, flipped = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        const ON_Geometry* g = o->geometry.get();
        if (const auto* b = ON_Brep::Cast(g)) {
            if (m_volume && !b->IsSolid()) ++open;
            else found.push_back(m_volume ? brepVolume(*b) : brepArea(*b));
        } else if (const auto* m = ON_Mesh::Cast(g)) {
            if (!m_volume) found.push_back({meshArea(*m), 0});
            else if (!m->IsClosed()) ++open;
            else if (!m->IsOriented()) ++flipped;
            else found.push_back({meshVolume(*m), 0});
        } else if (const auto* c = ON_Curve::Cast(g); c && !m_volume) {
            Measured r;
            if (enclosedArea(*c, ctx.doc.absoluteTolerance(), r)) found.push_back(r);
            else ++other;
        } else {
            ++other;
        }
    }
    const char* word = m_volume ? "Volume" : "Area";
    const char* power = m_volume ? "\xC2\xB3" : "\xC2\xB2";
    std::string msg;
    Measured total;
    auto line = [&](const Measured& r) {
        return withPower(ctx.doc, r.value, power) + (r.error > 0 ? errorText(r.error) : std::string());
    };
    for (size_t i = 0; i < found.size(); ++i) {
        total.value += found[i].value;
        total.error += found[i].error;
        if (found.size() > 1) msg += std::string(word) + " " + std::to_string(i + 1) + " = " + line(found[i]) + "\n";
    }
    if (!found.empty()) msg += (found.size() > 1 ? "Total " + std::string(m_volume ? "volume" : "area") : std::string(word)) + " = " + line(total);
    auto note = [&](size_t n, const std::string& text) {
        if (!n) return;
        if (!msg.empty()) msg += "\n";
        msg += std::to_string(n) + " object" + plural(n) + " " + text;
    };
    note(open, "not closed, no volume measured.");
    note(flipped, "with faces pointing opposite ways, no volume measured.");
    note(other, m_volume ? "not a closed polysurface or mesh, skipped."
                         : "not a surface, mesh or closed planar curve, skipped.");
    if (found.empty()) return {Step::State::Cancelled, {}, msg.empty() ? "Nothing to measure." : msg};
    return {Step::State::Done, {}, msg};
}

// ---- AreaCentroid, VolumeCentroid, AreaMoments, VolumeMoments

Prompt MassPropertiesCommand::prompt() const
{
    Prompt p;
    p.text = m_volume ? "Select closed polysurfaces or meshes. Press Enter when done"
                      : "Select surfaces, polysurfaces, meshes or closed planar curves. Press Enter when done";
    p.selectObjects = true;
    return p;
}

Step MassPropertiesCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return report(ctx);
    return cont(prompt());
}

Step MassPropertiesCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects in a viewport, then press Enter.");
    if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
    return report(ctx);
}

namespace {

// Without "-0.000" for a coordinate that is zero but for rounding.
double unsignedZero(double v, int decimals) { return std::abs(v) < 0.5 * std::pow(10.0, -decimals) ? 0.0 : v; }
std::string coords(const ON_3dPoint& p)
{
    return plainNumber(unsignedZero(p.x, 3)) + ", " + plainNumber(unsignedZero(p.y, 3)) + ", " + plainNumber(unsignedZero(p.z, 3));
}
std::string coords(const ON_3dVector& v)
{
    return plainNumber(unsignedZero(v.x, 4), 4) + ", " + plainNumber(unsignedZero(v.y, 4), 4) + ", " + plainNumber(unsignedZero(v.z, 4), 4);
}

const char* const kSup[6] = {"", "", "\xC2\xB2", "\xC2\xB3", "\xE2\x81\xB4", "\xE2\x81\xB5"};

// The figures for one object (or all together), a few lines.
std::string momentsText(const Document& doc, const MassProperties& m, bool volume)
{
    const int p = volume ? 3 : 2;  // the power of the size
    const Inertia in = inertiaOf(m);
    auto val = [&](double v, int power) { return withPower(doc, v, kSup[power]); };
    std::string t;
    t += std::string(volume ? "Volume = " : "Area = ") + val(m.size, p) + errorText(m.sizeError) + "\n";
    t += "Centroid = " + coords(m.centroid()) + errorText(m.centroidError()) + "\n";
    t += "First moments: x = " + val(m.first.x, p + 1) + ", y = " + val(m.first.y, p + 1) + ", z = " + val(m.first.z, p + 1) +
         errorText(m.firstError) + "\n";
    t += "Second moments about the world axes: Ixx = " + val(in.world[0], p + 2) + ", Iyy = " + val(in.world[1], p + 2) + ", Izz = " +
         val(in.world[2], p + 2) + errorText(2 * m.secondError) + "\n";
    t += "Product moments: Ixy = " + val(in.product[0], p + 2) + ", Iyz = " + val(in.product[1], p + 2) + ", Izx = " +
         val(in.product[2], p + 2) + errorText(m.secondError) + "\n";
    t += "About the centroid (axes parallel to the world's): Ixx = " + val(in.centroid[0], p + 2) + ", Iyy = " + val(in.centroid[1], p + 2) +
         ", Izz = " + val(in.centroid[2], p + 2) + "\n";
    t += "Radii of gyration about the centroid: Rx = " + lengthText(doc, in.radii[0], 3) + ", Ry = " + lengthText(doc, in.radii[1], 3) +
         ", Rz = " + lengthText(doc, in.radii[2], 3) + "\n";
    t += "Principal moments about the centroid:\n";
    for (int i = 0; i < 3; ++i) t += "  I" + std::to_string(i + 1) + " = " + val(in.principal[i], p + 2) + " along (" + coords(in.axes[i]) + ")\n";
    return t;
}

}  // namespace

Step MassPropertiesCommand::report(CommandContext& ctx) const
{
    struct Found {
        ObjectId id;
        MassProperties m;
    };
    std::vector<Found> found;
    size_t other = 0, open = 0, flipped = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        const ON_Geometry* g = o->geometry.get();
        if (const auto* b = ON_Brep::Cast(g)) {
            if (m_volume && !b->IsSolid()) ++open;
            else found.push_back({id, m_volume ? brepVolumeProperties(*b) : brepAreaProperties(*b)});
        } else if (const auto* m = ON_Mesh::Cast(g)) {
            if (!m_volume) found.push_back({id, meshAreaProperties(*m)});
            else if (!m->IsClosed()) ++open;
            else if (!m->IsOriented()) ++flipped;
            else found.push_back({id, meshVolumeProperties(*m)});
        } else if (const auto* c = ON_Curve::Cast(g); c && !m_volume) {
            MassProperties r;
            if (curveAreaProperties(*c, ctx.doc.absoluteTolerance(), r)) found.push_back({id, r});
            else ++other;
        } else {
            ++other;
        }
    }
    std::string notes;
    auto note = [&](size_t n, const std::string& text) {
        if (!n) return;
        if (!notes.empty()) notes += "\n";
        notes += std::to_string(n) + " object" + plural(n) + " " + text;
    };
    note(open, "not closed, no volume measured.");
    note(flipped, "with faces pointing opposite ways, no volume measured.");
    note(other, m_volume ? "not a closed polysurface or mesh, skipped." : "not a surface, mesh or closed planar curve, skipped.");
    if (found.empty()) return {Step::State::Cancelled, {}, notes.empty() ? "Nothing to measure." : notes};
    MassProperties all;
    for (const Found& f : found) all.add(f.m);
    const char* word = m_volume ? "Volume centroid" : "Area centroid";
    std::string msg;
    if (!m_moments) {
        // A point at each centroid, selected.
        std::vector<ObjectId> points;
        for (size_t i = 0; i < found.size(); ++i) {
            const ON_3dPoint c = found[i].m.centroid();
            if (!c.IsValid()) continue;
            if (const ObjectId p = ctx.doc.add(ON_Point(c))) points.push_back(p);
            msg += std::string(word) + (found.size() > 1 ? " " + std::to_string(i + 1) : std::string()) + " = " + coords(c) +
                   errorText(found[i].m.centroidError()) + "\n";
        }
        if (found.size() > 1) msg += "Centroid of all = " + coords(all.centroid()) + errorText(all.centroidError()) + "\n";
        ctx.doc.setSelection(points);
    } else {
        std::string text;
        for (size_t i = 0; i < found.size(); ++i) {
            if (found.size() > 1) text += objectLabel(ctx.doc, found[i].id) + "\n";
            text += momentsText(ctx.doc, found[i].m, m_volume);
            if (found.size() > 1) text += "\n";
        }
        if (found.size() > 1) text += "All together\n" + momentsText(ctx.doc, all, m_volume);
        msg = "Moments of " + std::to_string(found.size()) + " object" + plural(found.size()) + ".\n";
        if (ctx.showText && ctx.windows()) ctx.showText(m_volume ? "VolumeMoments" : "AreaMoments", text);
        else msg += text;
    }
    if (!notes.empty()) msg += notes + "\n";
    if (!msg.empty() && msg.back() == '\n') msg.pop_back();
    return {Step::State::Done, {}, msg};
}

}  // namespace dn
