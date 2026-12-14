// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ClippingSections, ClearClippingSections, ExtractClippingSections, ExtractClippingSlices, ViewClippingSections,
// SaveClippingSectionViews, SaveClippingSectionCPlanes (docs/commands/clipping_sections.md).
#include <algorithm>
#include <array>
#include <optional>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/ClippingPlane.h"
#include "core/ClippingSection.h"
#include "core/Command.h"
#include "core/Hatch.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

bool isOption(const std::string& typed, const char* name, size_t least = 1)
{
    const std::string t = lower(typed), n = lower(name);
    return t.size() >= least && n.rfind(t, 0) == 0;
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }

std::vector<ObjectId> planesIn(const CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    std::vector<ObjectId> out;
    for (ObjectId id : ids)
        if (const Object* o = ctx.doc.find(id); o && o->geometry && isClippingPlane(*o->geometry)) out.push_back(id);
    return out;
}

const ON_ClippingPlaneSurface& planeOf(const CommandContext& ctx, ObjectId id) { return *asClippingPlane(*ctx.doc.find(id)->geometry); }

std::string planeName(const CommandContext& ctx, ObjectId id, int n)
{
    const Object* o = ctx.doc.find(id);
    if (o && !o->name.empty()) return o->name;
    char buf[48];
    std::snprintf(buf, sizeof buf, "Section %02d", n);
    return buf;
}

// The objects a section cuts: those shown that have faces (not clipping planes, curves or annotations).
std::vector<ObjectId> sectioned(const CommandContext& ctx)
{
    std::vector<ObjectId> out;
    for (const Object& o : ctx.doc.objects()) {
        if (!o.geometry || !ctx.doc.isVisible(o) || isClippingPlane(*o.geometry)) continue;
        const ON_Geometry* g = o.geometry.get();
        if (ON_Brep::Cast(g) || ON_Mesh::Cast(g) || ON_Extrusion::Cast(g) || ON_SubD::Cast(g)) out.push_back(o.id);
    }
    return out;
}

// A base for the commands that work on picked clipping planes: the selection step, Enter to go on.
class PlanesCommand : public Command {
public:
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_args = args;
        begin();
        const auto pre = planesIn(ctx, ctx.doc.selected());
        if (!pre.empty() && !wantsOptionsFirst()) return run(ctx, pre);
        if (!pre.empty()) m_planes = pre;
        else ctx.doc.clearSelection();
        return cont(prompt(ctx));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) {
                m_asking.clear();
                return cont(prompt(ctx));
            }
            return {Step::State::Cancelled, {}, {}};
        }
        if (!m_asking.empty()) {
            if (in.kind == Input::Kind::Enter) {
                m_asking.clear();
                return cont(prompt(ctx));
            }
            if (in.kind != Input::Kind::Text) return cont(prompt(ctx), "Type a value.");
            const std::string what = m_asking;
            std::string why;
            if (!setValue(ctx, what, in.text, why)) return cont(prompt(ctx), why);
            m_asking.clear();
            return cont(prompt(ctx));
        }
        if (in.kind == Input::Kind::Text) {
            std::string why;
            if (option(ctx, in.text, why)) return cont(prompt(ctx), why);
            return cont(prompt(ctx), why.empty() ? "Unknown input: \"" + in.text + "\"" : why);
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt(ctx), "Select clipping planes, then press Enter.");
        auto planes = planesIn(ctx, ctx.doc.selected());
        if (planes.empty()) planes = m_planes;
        if (planes.empty()) return {Step::State::Cancelled, {}, "No clipping plane selected."};
        return run(ctx, planes);
    }

protected:
    virtual Step run(CommandContext& ctx, const std::vector<ObjectId>& planes) = 0;
    // Options shown at the selection step; typed ones handled (true), or why not.
    virtual std::vector<OptionState> options(const CommandContext&) const { return {}; }
    virtual bool option(CommandContext&, const std::string&, std::string&) { return false; }
    virtual bool setValue(CommandContext&, const std::string&, const std::string&, std::string&) { return false; }
    virtual bool wantsOptionsFirst() const { return false; }
    // The remembered options copied in at the start (and written back only when the command is done, so a run
    // cancelled leaves them as they were).
    virtual void begin() {}
    virtual std::string verb() const = 0;
    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking + (m_askHint.empty() ? "" : " <" + m_askHint + ">");
            return p;
        }
        p.text = m_planes.empty() ? "Select clipping planes to " + verb() + ". Press Enter when done"
                                  : "Clipping planes to " + verb() + " selected. Press Enter to go on";
        p.selectObjects = true;
        p.selectKinds = SelectClippingPlanes;
        p.options = options(ctx);
        return p;
    }
    void ask(const std::string& what, const std::string& hint)
    {
        m_asking = what;
        m_askHint = hint;
    }
    std::string m_args;
    std::vector<ObjectId> m_planes;
    std::string m_asking, m_askHint;
};

// Remembered between runs (as the options of other commands are).
SectionStyle& lastStyle()
{
    static SectionStyle s = [] {
        SectionStyle d;
        d.on = true;
        return d;
    }();
    return s;
}

const char* fillName(SectionFill f) { return f == SectionFill::Solid ? "Solid" : f == SectionFill::Hatch ? "Hatch" : "None"; }

std::string patternName(const CommandContext& ctx, int i)
{
    if (i < 0 || i >= int(ctx.doc.hatchPatterns().size())) return std::to_string(i);
    const ON_String n(ctx.doc.hatchPattern(i).Name());
    return n.IsEmpty() ? std::to_string(i) : std::string(static_cast<const char*>(n));
}

class ClippingSectionsCommand : public PlanesCommand {
public:
    const char* name() const override { return "ClippingSections"; }
    // Card B-A (docs/commands/buttons_finish.md), the Clipping Section Creation toolbar: "Dir=X", "Dir=Y", "Dir=CPlane"
    // make a new clipping plane through a picked point, facing world X, world Y or the construction plane's normal (a
    // plan cut), sized to the objects it cuts, on in the active viewport, with its section shown; "Dir=Custom" takes the
    // section line as two points on the construction plane, the plane standing on it.
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::string a;
        for (char ch : lower(args))
            if (!std::isspace(static_cast<unsigned char>(ch))) a += ch;
        if (a.rfind("dir=", 0) != 0) return PlanesCommand::start(ctx, args);
        const std::string d = a.substr(4);
        m_dir = d == "x" ? 'X' : d == "y" ? 'Y' : d == "cplane" ? 'P' : d == "custom" ? 'C' : 0;
        if (!m_dir) return {Step::State::Cancelled, {}, "ClippingSections: Dir is X, Y, CPlane or Custom."};
        begin();
        ctx.doc.clearSelection();
        return cont(createPrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (!m_dir) return PlanesCommand::input(ctx, in);
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve || in.kind == Input::Kind::Face) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p || !p->IsValid()) return cont(createPrompt(), "Pick a point or type x,y,z.");
        ctx.lastPoint = p;
        if (m_dir == 'C' && !m_first) {
            m_first = *p;
            return cont(createPrompt());
        }
        const auto plane = sectionPlane(ctx, *p);
        if (!plane) return cont(createPrompt(), "The two points must differ across the construction plane.");
        return make(ctx, *plane);
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_dir || !cursor.IsValid()) return pv;
        if (m_first) pv.markers.push_back(*m_first);
        if (m_dir == 'C' && !m_first) return pv;
        if (const auto plane = sectionPlane(ctx, cursor)) {
            const auto [x0, x1, y0, y1] = extent(ctx, *plane);
            const ON_3dPoint c[4] = {plane->PointAt(x0, y0), plane->PointAt(x1, y0), plane->PointAt(x1, y1), plane->PointAt(x0, y1)};
            pv.shapes.push_back({c[0], c[1], c[2], c[3], c[0]});
        }
        return pv;
    }

private:
    char m_dir = 0;  // X, Y, P (CPlane), C (Custom); 0: the selection way
    std::optional<ON_3dPoint> m_first;
    Prompt createPrompt() const
    {
        Prompt p;
        if (m_dir == 'C') p.text = m_first ? "End of the section line" : "Start of the section line";
        else p.text = "Point the section goes through";
        return p;
    }
    // The clipping plane's plane through `p` (its normal: the side cut away).
    std::optional<ON_Plane> sectionPlane(const CommandContext& ctx, const ON_3dPoint& p) const
    {
        const ON_Plane& cp = ctx.cplane;
        switch (m_dir) {
        case 'X': return ON_Plane(p, ON_3dVector::YAxis, ON_3dVector::ZAxis);
        case 'Y': return ON_Plane(p, -ON_3dVector::XAxis, ON_3dVector::ZAxis);
        case 'P': return ON_Plane(p, cp.xaxis, cp.yaxis);
        case 'C': {
            ON_3dVector along = p - *m_first;
            along -= (along * cp.zaxis) * cp.zaxis;
            if (along.Length() <= ctx.doc.absoluteTolerance() || !along.Unitize()) return std::nullopt;
            return ON_Plane(*m_first, along, cp.zaxis);
        }
        default: return std::nullopt;
        }
    }
    // The rectangle on `plane` covering what it cuts (a tenth more round it); 10 by 10 about its origin with nothing.
    std::array<double, 4> extent(const CommandContext& ctx, const ON_Plane& plane) const
    {
        ON_BoundingBox box;
        for (ObjectId id : sectioned(ctx))
            if (const Object* o = ctx.doc.find(id)) box.Union(o->geometry->BoundingBox());
        if (!box.IsValid()) return {-5, 5, -5, 5};
        double x0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y0 = ON_DBL_MAX, y1 = -ON_DBL_MAX;
        ON_3dPoint corners[8];
        box.GetCorners(corners);
        for (const ON_3dPoint& c : corners) {
            double u = 0, v = 0;
            plane.ClosestPointTo(c, &u, &v);
            x0 = std::min(x0, u), x1 = std::max(x1, u), y0 = std::min(y0, v), y1 = std::max(y1, v);
        }
        const double m = 0.1 * std::max({x1 - x0, y1 - y0, 1.0});
        return {x0 - m, x1 + m, y0 - m, y1 + m};
    }
    Step make(CommandContext& ctx, const ON_Plane& plane)
    {
        const auto [x0, x1, y0, y1] = extent(ctx, plane);
        std::vector<ON_UUID> views;
        const auto& ids = ctx.doc.viewportIds();
        if (!ids.empty()) {
            const int i = std::clamp(ctx.activeViewport ? ctx.activeViewport() : 1, 0, int(ids.size()) - 1);
            views.push_back(ids[size_t(i)]);
        }
        SectionStyle s = m_style;
        s.on = true;
        lastStyle() = m_style;
        const ON_ClippingPlaneSurface cp = makeClippingPlane(plane, x0, x1, y0, y1, views);
        const ObjectId id = ctx.doc.add(*withSectionStyle(cp, s));
        if (!id) return {Step::State::Cancelled, {}, "The clipping plane could not be made."};
        ctx.doc.setSelection({id});
        static const char* const names[] = {"facing X", "facing Y", "parallel to the construction plane", "on the section line"};
        const int k = m_dir == 'X' ? 0 : m_dir == 'Y' ? 1 : m_dir == 'P' ? 2 : 3;
        return done(std::string("Clipping plane ") + names[k] + ", showing its section (Fill=" + fillName(s.fill) + ").");
    }

protected:
    std::string verb() const override { return "show sections on"; }
    void begin() override { m_style = lastStyle(); }
    SectionStyle m_style;
    bool wantsOptionsFirst() const override { return true; }
    std::vector<OptionState> options(const CommandContext& ctx) const override
    {
        const SectionStyle& s = m_style;
        std::string colour = "Object";
        if (s.color != ON_Color::UnsetColor)
            colour = std::to_string(s.color.Red()) + "," + std::to_string(s.color.Green()) + "," + std::to_string(s.color.Blue());
        return {{"Fill", fillName(s.fill)}, {"Pattern", patternName(ctx, s.pattern)}, {"PatternScale", number(s.patternScale)},
                {"Color", colour},          {"LineWidth", number(s.lineWidth)}};
    }
    bool option(CommandContext&, const std::string& t, std::string&) override
    {
        SectionStyle& s = m_style;
        if (isOption(t, "Fill")) {
            s.fill = s.fill == SectionFill::Solid ? SectionFill::Hatch : s.fill == SectionFill::Hatch ? SectionFill::None : SectionFill::Solid;
            return true;
        }
        if (isOption(t, "Solid", 2)) return s.fill = SectionFill::Solid, true;
        if (isOption(t, "Hatch", 1) && lower(t) != "h") return s.fill = SectionFill::Hatch, true;
        if (isOption(t, "None", 2)) return s.fill = SectionFill::None, true;
        if (isOption(t, "PatternScale", 8)) return ask("Pattern scale", number(s.patternScale)), true;
        if (isOption(t, "Pattern")) return ask("Hatch pattern (name or number)", std::to_string(s.pattern)), true;
        if (isOption(t, "Color")) return ask("Fill colour (Object, or red,green,blue)", ""), true;
        if (isOption(t, "LineWidth")) return ask("Section line width (times an object's line)", number(s.lineWidth)), true;
        return false;
    }
    bool setValue(CommandContext& ctx, const std::string& what, const std::string& text, std::string& why) override
    {
        SectionStyle& s = m_style;
        if (what == "Pattern scale") {
            const auto v = parseNumber(text);
            if (!v || !(*v > 0)) return why = "The scale must be a positive number.", false;
            s.patternScale = *v;
            return true;
        }
        if (what.rfind("Hatch pattern", 0) == 0) {
            for (int i = 0; i < int(ctx.doc.hatchPatterns().size()); ++i)
                if (lower(patternName(ctx, i)) == lower(text)) return s.pattern = i, s.fill = SectionFill::Hatch, true;
            const auto v = parseNumber(text);
            if (v && *v >= 0 && *v < double(ctx.doc.hatchPatterns().size()) && std::floor(*v) == *v)
                return s.pattern = int(*v), s.fill = SectionFill::Hatch, true;
            return why = "No hatch pattern \"" + text + "\".", false;
        }
        if (what.rfind("Fill colour", 0) == 0) {
            if (isOption(text, "Object") || isOption(text, "ByObject")) return s.color = ON_Color::UnsetColor, true;
            int r = 0, g = 0, b = 0;
            if (std::sscanf(text.c_str(), "%d,%d,%d", &r, &g, &b) == 3 && r >= 0 && g >= 0 && b >= 0 && r < 256 && g < 256 && b < 256)
                return s.color = ON_Color(r, g, b), true;
            return why = "Type Object, or a colour as red,green,blue (0-255).", false;
        }
        if (what.rfind("Section line width", 0) == 0) {
            const auto v = parseNumber(text);
            if (!v || *v < 1 || *v > 20) return why = "The width must be from 1 to 20.", false;
            s.lineWidth = *v;
            return true;
        }
        return false;
    }
    Step run(CommandContext& ctx, const std::vector<ObjectId>& planes) override
    {
        SectionStyle s = m_style;
        s.on = true;
        lastStyle() = m_style;
        int changed = 0;
        for (ObjectId id : planes) {
            const auto& c = planeOf(ctx, id);
            if (sectionStyle(c) == s) continue;
            if (ctx.doc.replace(id, *withSectionStyle(c, s))) ++changed;
        }
        ctx.doc.clearSelection();
        const std::string n = std::to_string(planes.size()) + (planes.size() == 1 ? " clipping plane" : " clipping planes");
        return done(n + " showing sections (Fill=" + fillName(s.fill) + ").");
    }
};

class ClearClippingSectionsCommand : public PlanesCommand {
public:
    const char* name() const override { return "ClearClippingSections"; }

protected:
    std::string verb() const override { return "stop showing sections on"; }
    Step run(CommandContext& ctx, const std::vector<ObjectId>& planes) override
    {
        int changed = 0;
        for (ObjectId id : planes) {
            const auto& c = planeOf(ctx, id);
            if (!sectionStyle(c).on) continue;
            if (ctx.doc.replace(id, *withSectionStyle(c, SectionStyle{}))) ++changed;
        }
        ctx.doc.clearSelection();
        return done(changed ? std::to_string(changed) + (changed == 1 ? " clipping plane" : " clipping planes") + " no longer showing sections."
                            : "Those clipping planes showed no sections.");
    }
};

// The curves (and hatches) where `plane` cuts the shown objects, added to the document; the ids made.
std::vector<ObjectId> extractAt(CommandContext& ctx, const ON_Plane& plane, const SectionStyle& style, bool hatch, int& curves,
                                int& hatches)
{
    std::vector<ObjectId> made;
    const double tol = ctx.doc.absoluteTolerance();
    // By id: adding the curves moves the document's objects in memory.
    for (ObjectId sid : sectioned(ctx)) {
        const std::shared_ptr<const ON_Geometry> geometry = ctx.doc.find(sid)->geometry;
        const ON_BoundingBox box = geometry->BoundingBox();
        double lo = 1e300, hi = -1e300;
        ON_3dPoint corners[8];
        box.GetCorners(corners);
        for (const ON_3dPoint& c : corners) {
            const double v = plane.plane_equation.ValueAt(c);
            lo = std::min(lo, v), hi = std::max(hi, v);
        }
        if (lo > tol || hi < -tol) continue;
        const int layer = ctx.doc.find(sid)->layer;
        const ObjectId source = sid;
        const bool caps = capsWhenCut(*geometry);
        auto cut = exactSectionCurves(*geometry, plane, tol);
        std::vector<const ON_Curve*> closed;
        for (auto& c : cut) {
            if (!c) continue;
            if (ObjectId id = ctx.doc.add(*c, layer)) made.push_back(id), ++curves;
            if (c->IsClosed()) closed.push_back(c.get());
        }
        if (hatch && caps && !closed.empty()) {
            const int pattern = style.fill == SectionFill::Hatch ? style.pattern : 0;  // Solid otherwise
            for (auto& h : makeHatches(closed, plane, pattern, 0, style.fill == SectionFill::Hatch ? style.patternScale : 1, tol)) {
                if (ObjectId id = ctx.doc.add(*h, layer)) {
                    made.push_back(id), ++hatches;
                    if (style.color != ON_Color::UnsetColor) ctx.doc.setObjectColor(id, style.color);
                    else if (const Object* src = ctx.doc.find(source); src && src->color != ON_Color::UnsetColor) ctx.doc.setObjectColor(id, src->color);
                }
            }
        }
    }
    return made;
}

ON_Plane planeWithEquation(ON_Plane p)
{
    p.UpdateEquation();
    return p;
}

class ExtractClippingSectionsCommand : public PlanesCommand {
public:
    const char* name() const override { return "ExtractClippingSections"; }

protected:
    std::string verb() const override { return "extract the sections of"; }
    std::vector<OptionState> options(const CommandContext&) const override { return {{"Hatch", hatch() ? "Yes" : "No"}}; }
    bool option(CommandContext&, const std::string& t, std::string&) override
    {
        if (!isOption(t, "Hatch")) return false;
        hatch() = !hatch();
        return true;
    }
    static bool& remembered()
    {
        static bool h = true;
        return h;
    }
    void begin() override { m_hatch = remembered(); }
    bool& hatch() { return m_hatch; }
    bool hatch() const { return m_hatch; }
    bool m_hatch = true;
    Step run(CommandContext& ctx, const std::vector<ObjectId>& planes) override
    {
        remembered() = m_hatch;
        std::vector<ObjectId> made;
        int curves = 0, hatches = 0;
        for (ObjectId id : planes) {
            const auto& c = planeOf(ctx, id);
            SectionStyle s = sectionStyle(c);
            if (!s.on) s = lastStyle();
            auto m = extractAt(ctx, planeWithEquation(c.m_clipping_plane.m_plane), s, hatch(), curves, hatches);
            made.insert(made.end(), m.begin(), m.end());
        }
        ctx.doc.setSelection(made);
        if (made.empty()) return done("The clipping planes cut no objects.");
        return done(std::to_string(curves) + (curves == 1 ? " section curve" : " section curves") +
                    (hatches ? ", " + std::to_string(hatches) + (hatches == 1 ? " hatch" : " hatches") : std::string()) + " made.");
    }
};

class ExtractClippingSlicesCommand : public PlanesCommand {
public:
    const char* name() const override { return "ExtractClippingSlices"; }

protected:
    std::string verb() const override { return "slice from"; }
    std::vector<OptionState> options(const CommandContext&) const override
    {
        return {{"Spacing", number(spacing())}, {"Count", std::to_string(count())}, {"Hatch", hatch() ? "Yes" : "No"}};
    }
    bool option(CommandContext& ctx, const std::string& t, std::string& why) override
    {
        if (isOption(t, "Spacing", 1)) return ask("Spacing between slices", number(spacing())), true;
        if (isOption(t, "Count", 1)) return ask("Number of slices", std::to_string(count())), true;
        if (isOption(t, "Hatch", 1)) return hatch() = !hatch(), true;
        if (auto v = parseNumber(t); v && *v > ctx.doc.absoluteTolerance()) return spacing() = *v, true;
        (void)why;
        return false;
    }
    bool setValue(CommandContext& ctx, const std::string& what, const std::string& text, std::string& why) override
    {
        const auto v = parseNumber(text);
        if (what.rfind("Spacing", 0) == 0) {
            if (!v || !(*v > ctx.doc.absoluteTolerance())) return why = "The spacing must be a positive number.", false;
            spacing() = *v;
            return true;
        }
        if (!v || *v < 1 || *v > 1000 || std::floor(*v) != *v) return why = "The count must be a whole number from 1 to 1000.", false;
        count() = int(*v);
        return true;
    }
    struct Settings {
        double spacing = 5;
        int count = 10;
        bool hatch = false;
    };
    static Settings& remembered()
    {
        static Settings s;
        return s;
    }
    void begin() override { m_set = remembered(); }
    Settings m_set;
    double& spacing() { return m_set.spacing; }
    double spacing() const { return m_set.spacing; }
    int& count() { return m_set.count; }
    int count() const { return m_set.count; }
    bool& hatch() { return m_set.hatch; }
    bool hatch() const { return m_set.hatch; }
    Step run(CommandContext& ctx, const std::vector<ObjectId>& planes) override
    {
        remembered() = m_set;
        std::vector<ObjectId> made;
        int curves = 0, hatches = 0, slicesWithCurves = 0;
        for (ObjectId id : planes) {
            const auto& c = planeOf(ctx, id);
            SectionStyle s = sectionStyle(c);
            if (!s.on) s = lastStyle();
            // From the plane itself into the part it keeps (against its normal), `spacing` apart.
            ON_Plane p = c.m_clipping_plane.m_plane;
            ON_3dVector n = p.zaxis;
            n.Unitize();
            for (int k = 0; k < count(); ++k) {
                ON_Plane at = p;
                at.origin = p.origin - (k * spacing()) * n;
                const int before = curves;
                auto m = extractAt(ctx, planeWithEquation(at), s, hatch(), curves, hatches);
                if (curves > before) ++slicesWithCurves;
                made.insert(made.end(), m.begin(), m.end());
            }
        }
        ctx.doc.setSelection(made);
        if (made.empty()) return done("The slices cut no objects.");
        return done(std::to_string(slicesWithCurves) + (slicesWithCurves == 1 ? " slice" : " slices") + " cut the objects; " +
                    std::to_string(curves) + (curves == 1 ? " curve" : " curves") + " made.");
    }
};

// A parallel view looking at the clipping plane's kept side from the side it cuts away (straight at the section), its
// rectangle filling the view; the construction plane the clipping plane.
ON_3dmView sectionView(const CommandContext& ctx, const ON_ClippingPlaneSurface& c, const std::string& name)
{
    ON_3dmView v;
    std::vector<unsigned char> png;
    if (ctx.currentView) ctx.currentView(name, v, png);
    ON_Viewport& vp = v.m_vp;
    const ON_Plane& p = c.m_clipping_plane.m_plane;
    const ON_Interval du = c.Domain(0), dv = c.Domain(1);
    const ON_3dPoint centre = c.PointAt(du.Mid(), dv.Mid());
    const double halfX = 0.5 * c.PointAt(du.Min(), dv.Mid()).DistanceTo(c.PointAt(du.Max(), dv.Mid()));
    const double halfY = 0.5 * c.PointAt(du.Mid(), dv.Min()).DistanceTo(c.PointAt(du.Mid(), dv.Max()));
    double w = 4, h = 3;
    if (ctx.viewSize) {
        const auto [pw, ph] = ctx.viewSize();
        if (pw > 0 && ph > 0) w = pw, h = ph;
    }
    double hw = 1.15 * std::max(halfX, 1e-6), hh = 1.15 * std::max(halfY, 1e-6);
    if (hw / hh < w / h) hw = hh * w / h;
    else hh = hw * h / w;
    ON_BoundingBox box;
    for (const Object& o : ctx.doc.objects()) box.Union(o.geometry->BoundingBox());
    const double back = std::max(1000.0, box.IsValid() ? 2 * box.Diagonal().Length() + centre.DistanceTo(box.Center()) : 0.0);
    ON_3dVector z = p.zaxis;
    z.Unitize();
    vp.SetProjection(ON::parallel_view);
    vp.SetCameraLocation(centre + back * z);
    vp.SetCameraDirection(-z);
    vp.SetCameraUp(p.yaxis);
    vp.SetFrustum(-hw, hw, -hh, hh, 1e-3 * back, 3 * back);
    vp.SetTargetPoint(centre);
    v.m_cplane.m_plane = ON_Plane(centre, p.xaxis, p.yaxis);
    v.m_name = ON_wString(name.c_str());
    return v;
}

class ViewClippingSectionsCommand : public PlanesCommand {
public:
    const char* name() const override { return "ViewClippingSections"; }
    bool recordsUndo() const override { return false; }

protected:
    std::string verb() const override { return "look at"; }
    Step run(CommandContext& ctx, const std::vector<ObjectId>& planes) override
    {
        ctx.doc.clearSelection();
        if (!ctx.restoreView) return done("No viewport to turn.");
        const ON_3dmView v = sectionView(ctx, planeOf(ctx, planes.front()), "");
        if (!ctx.restoreView(v, true)) return done("No viewport to turn.");
        return done(planes.size() > 1 ? "Looking at the first clipping plane's section." : "Looking at the section.");
    }
};

class SaveClippingSectionViewsCommand : public PlanesCommand {
public:
    const char* name() const override { return "SaveClippingSectionViews"; }

protected:
    std::string verb() const override { return "save views of"; }
    Step run(CommandContext& ctx, const std::vector<ObjectId>& planes) override
    {
        std::vector<NamedView> list = ctx.doc.namedViews();
        int n = 0;
        for (ObjectId id : planes) {
            ++n;
            NamedView nv;
            nv.name = planeName(ctx, id, n);
            nv.view = sectionView(ctx, planeOf(ctx, id), nv.name);
            list = withNamedView(std::move(list), std::move(nv));
        }
        ctx.doc.setNamedViews(std::move(list));
        ctx.doc.clearSelection();
        return done(std::to_string(planes.size()) + (planes.size() == 1 ? " named view" : " named views") + " saved.");
    }
};

class SaveClippingSectionCPlanesCommand : public PlanesCommand {
public:
    const char* name() const override { return "SaveClippingSectionCPlanes"; }

protected:
    std::string verb() const override { return "save construction planes of"; }
    Step run(CommandContext& ctx, const std::vector<ObjectId>& planes) override
    {
        int n = 0;
        for (ObjectId id : planes) {
            ++n;
            const auto& c = planeOf(ctx, id);
            const ON_Interval du = c.Domain(0), dv = c.Domain(1);
            const ON_Plane& p = c.m_clipping_plane.m_plane;
            ctx.doc.saveCPlane(planeName(ctx, id, n), ON_Plane(c.PointAt(du.Mid(), dv.Mid()), p.xaxis, p.yaxis));
        }
        ctx.doc.clearSelection();
        return done(std::to_string(planes.size()) + (planes.size() == 1 ? " named construction plane" : " named construction planes") +
                    " saved.");
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ClippingSections", dn::ClippingSectionsCommand())
DN_COMMAND("ClearClippingSections", dn::ClearClippingSectionsCommand())
DN_COMMAND("ExtractClippingSections", dn::ExtractClippingSectionsCommand())
DN_COMMAND("ExtractClippingSlices", dn::ExtractClippingSlicesCommand())
DN_COMMAND("ViewClippingSections", dn::ViewClippingSectionsCommand())
DN_COMMAND("SaveClippingSectionViews", dn::SaveClippingSectionViewsCommand())
DN_COMMAND("SaveClippingSectionCPlanes", dn::SaveClippingSectionCPlanesCommand())
