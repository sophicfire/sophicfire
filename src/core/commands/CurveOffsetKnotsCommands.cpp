// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// OffsetMultiple, RibbonOffset, CSec, RemoveMultiKnot, RebuildCrvNonUniform, InsertLineIntoCrv and FitCurveToSurface
// (docs/commands/curve_offset_knots_more.md).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>

#include "core/Command.h"
#include "core/CurveMath.h"
#include "core/CurveOffsetKnots.h"
#include "core/Document.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool isOption(const std::string& typed, const char* option)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(option).rfind(t, 0) == 0;
}

// "Name=value" typed: the value when the name is this option's.
std::optional<std::string> optionValue(const std::string& typed, const char* option)
{
    const auto eq = typed.find('=');
    if (eq == std::string::npos || eq == 0) return std::nullopt;
    if (!isOption(typed.substr(0, eq), option)) return std::nullopt;
    return typed.substr(eq + 1);
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

std::string plural(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = id ? ctx.doc.find(id) : nullptr;
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

// The one curve selected before the command started (none when zero or several).
ObjectId preselectedCurve(const CommandContext& ctx)
{
    ObjectId found = 0;
    for (ObjectId id : ctx.doc.selected()) {
        if (!curveOf(ctx, id)) continue;
        if (found) return 0;
        found = id;
    }
    return found;
}

Prompt pickPrompt(std::string text)
{
    Prompt p;
    p.text = std::move(text);
    p.pickCurve = true;
    return p;
}

PreviewMarks pickedMarks(const CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    PreviewMarks m;
    m.color = ON_Color(255, 204, 0);
    m.width = 2.6f;
    for (ObjectId id : ids)
        if (const ON_Curve* c = curveOf(ctx, id)) m.curves.push_back(std::shared_ptr<const ON_Curve>(c->DuplicateCurve()));
    return m;
}

// Adds geometry on the layer (and with the frame) of the object it came from.
ObjectId addLike(CommandContext& ctx, const ON_Geometry& g, ObjectId from)
{
    const Object* o = ctx.doc.find(from);
    if (!o) return ctx.doc.add(g);
    const int layer = o->layer;
    const ON_Plane frame = o->frame;
    return ctx.doc.add(g, layer, &frame);
}

// ---------------------------------------------------------------- OffsetMultiple

class OffsetMultipleCommand : public Command {
public:
    const char* name() const override { return "OffsetMultiple"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (ObjectId id = preselectedCurve(ctx)) return take(ctx, id);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_curve) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            if (in.kind != Input::Kind::Curve) return cont(prompt(), "Pick a curve to offset.");
            return take(ctx, ObjectId(in.object));
        }
        if (in.kind == Input::Kind::Enter) return m_asking.empty() ? cancelled() : (m_asking.clear(), cont(prompt()));
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve) return make(ctx, in.point);
        if (in.kind != Input::Kind::Text) return cont(prompt());
        const std::string& t = in.text;
        if (!m_asking.empty()) {
            const std::string what = m_asking;
            m_asking.clear();
            return setValue(what, t);
        }
        for (const char* opt : {"Distance", "Count"})
            if (auto v = optionValue(t, opt)) return setValue(opt, *v);
        if (isOption(t, "Distance")) return m_asking = "Distance", cont(prompt());
        if (isOption(t, "Count")) return m_asking = "Count", cont(prompt());
        if (isOption(t, "Side")) return m_both = !m_both, cont(prompt());
        if (auto n = parseNumber(t)) return setValue("Distance", t);
        if (auto p = parsePoint(t, ctx.cplane, ctx.lastPoint)) return make(ctx, *p);
        return cont(prompt(), "Unknown input: \"" + t + "\"");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_curve) return pv;
        pv.marks.push_back(pickedMarks(ctx, {m_curve}));
        const ON_Curve* c = curveOf(ctx, m_curve);
        if (!c || !cursor.IsValid() || !m_asking.empty()) return pv;
        auto r = offsetMultiple(*c, m_plane, m_distance, m_count, offsetSideOf(*c, m_plane, cursor).side, m_both,
                                ctx.doc.absoluteTolerance());
        for (auto& k : r.curves) pv.curves.push_back(std::shared_ptr<const ON_Curve>(k.release()));
        pv.readout = number(m_distance) + " × " + std::to_string(m_count);
        return pv;
    }

private:
    Prompt prompt() const
    {
        if (!m_curve) return pickPrompt("Select a curve to offset");
        Prompt p;
        if (m_asking == "Distance") p.text = "Distance between the offsets <" + number(m_distance) + ">";
        else if (m_asking == "Count") p.text = "Number of offsets <" + std::to_string(m_count) + ">";
        else p.text = "Side to offset";
        p.options = {{"Distance", number(m_distance)}, {"Count", std::to_string(m_count)}, {"Side", m_both ? "Both" : "One"}};
        return p;
    }
    Step take(CommandContext& ctx, ObjectId id)
    {
        const ON_Curve* c = curveOf(ctx, id);
        if (!c) return cont(prompt(), "Pick a curve to offset.");
        if (!offsetPlane(*c, ctx.cplane, ctx.doc.absoluteTolerance(), m_plane))
            return cancelled("The curve does not lie in a plane; only flat curves can be offset.");
        m_curve = id;
        return cont(prompt());
    }
    Step setValue(const std::string& what, const std::string& text)
    {
        auto n = parseNumber(text);
        if (what == "Distance") {
            if (!n || !(std::abs(*n) > 0)) return cont(prompt(), "The distance must be more than 0.");
            m_distance = std::abs(*n);
        } else {
            if (!n || *n < 1 || *n > 1000 || std::floor(*n) != *n) return cont(prompt(), "The count must be a whole number from 1 to 1000.");
            m_count = int(*n);
        }
        return cont(prompt());
    }
    Step make(CommandContext& ctx, const ON_3dPoint& p)
    {
        const ON_Curve* c = curveOf(ctx, m_curve);
        if (!c) return cancelled("The curve is gone.");
        const double side = offsetSideOf(*c, m_plane, p).side;
        auto r = offsetMultiple(*c, m_plane, m_distance, m_count, side, m_both, ctx.doc.absoluteTolerance());
        if (r.curves.empty()) return cont(prompt(), r.why.empty() ? "No offset could be made there." : r.why);
        std::vector<ObjectId> made;
        for (const auto& k : r.curves)
            if (ObjectId id = addLike(ctx, *k, m_curve)) made.push_back(id);
        ctx.doc.clearSelection();
        ctx.doc.setSelection(made);
        s_distance = m_distance, s_count = m_count, s_both = m_both;
        std::string msg = plural(made.size(), "offset curve", "offset curves") + " made.";
        if (!r.why.empty()) msg += " " + r.why;
        return done(msg);
    }
    ObjectId m_curve = 0;
    ON_Plane m_plane;
    std::string m_asking;
    // Remembered from one use to the next (while the program runs), when the command finishes.
    inline static double s_distance = 1;
    inline static int s_count = 3;
    inline static bool s_both = false;
    double m_distance = s_distance;
    int m_count = s_count;
    bool m_both = s_both;
};

// ---------------------------------------------------------------- RibbonOffset

class RibbonOffsetCommand : public Command {
public:
    const char* name() const override { return "RibbonOffset"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (ObjectId id = preselectedCurve(ctx)) return take(ctx, id);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_curve) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            if (in.kind != Input::Kind::Curve) return cont(prompt(), "Pick a flat curve.");
            return take(ctx, ObjectId(in.object));
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_asking) return m_asking = false, cont(prompt());
            return cancelled();
        }
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve) return make(ctx, in.point);
        if (in.kind != Input::Kind::Text) return cont(prompt());
        const std::string& t = in.text;
        if (m_asking || optionValue(t, "Distance")) {
            m_asking = false;
            auto n = parseNumber(optionValue(t, "Distance").value_or(t));
            if (!n || !(std::abs(*n) > 0)) return cont(prompt(), "The distance must be more than 0.");
            m_distance = std::abs(*n);
            return cont(prompt());
        }
        if (isOption(t, "Distance")) return m_asking = true, cont(prompt());
        if (isOption(t, "Surface")) return m_surface = !m_surface, cont(prompt());
        if (isOption(t, "Connect")) return m_connect = !m_connect, cont(prompt());
        if (auto n = parseNumber(t)) {
            if (!(std::abs(*n) > 0)) return cont(prompt(), "The distance must be more than 0.");
            m_distance = std::abs(*n);
            return cont(prompt());
        }
        if (auto p = parsePoint(t, ctx.cplane, ctx.lastPoint)) return make(ctx, *p);
        return cont(prompt(), "Unknown input: \"" + t + "\"");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_curve) return pv;
        pv.marks.push_back(pickedMarks(ctx, {m_curve}));
        const ON_Curve* c = curveOf(ctx, m_curve);
        if (!c || !cursor.IsValid() || m_asking) return pv;
        auto r = ribbonOffset(*c, m_plane, offsetSideOf(*c, m_plane, cursor).side * m_distance, m_connect, false,
                              ctx.doc.absoluteTolerance());
        if (r.offset) pv.curves.push_back(std::shared_ptr<const ON_Curve>(r.offset.release()));
        for (auto& k : r.connectors) pv.curves.push_back(std::shared_ptr<const ON_Curve>(k.release()));
        pv.readout = number(m_distance);
        return pv;
    }

private:
    Prompt prompt() const
    {
        if (!m_curve) return pickPrompt("Select a flat curve for the ribbon");
        Prompt p;
        p.text = m_asking ? "Ribbon width <" + number(m_distance) + ">" : "Side to offset";
        p.options = {{"Distance", number(m_distance)}, {"Surface", m_surface ? "Yes" : "No"}, {"Connect", m_connect ? "Yes" : "No"}};
        return p;
    }
    Step take(CommandContext& ctx, ObjectId id)
    {
        const ON_Curve* c = curveOf(ctx, id);
        if (!c) return cont(prompt(), "Pick a flat curve.");
        if (!offsetPlane(*c, ctx.cplane, ctx.doc.absoluteTolerance(), m_plane))
            return cancelled("The curve does not lie in a plane; RibbonOffset takes flat curves only.");
        m_curve = id;
        return cont(prompt());
    }
    Step make(CommandContext& ctx, const ON_3dPoint& p)
    {
        const ON_Curve* c = curveOf(ctx, m_curve);
        if (!c) return cancelled("The curve is gone.");
        auto r = ribbonOffset(*c, m_plane, offsetSideOf(*c, m_plane, p).side * m_distance, m_connect, m_surface,
                              ctx.doc.absoluteTolerance());
        if (!r.offset) return cont(prompt(), r.why);
        std::vector<ObjectId> made;
        if (ObjectId id = addLike(ctx, *r.offset, m_curve)) made.push_back(id);
        for (const auto& k : r.connectors)
            if (ObjectId id = addLike(ctx, *k, m_curve)) made.push_back(id);
        std::string msg = "Ribbon made: the offset";
        if (!r.connectors.empty()) msg += ", two connecting lines";
        if (m_surface) {
            if (r.surface) {
                if (ObjectId id = addLike(ctx, *r.surface, m_curve)) made.push_back(id);
                msg += " and the surface";
            } else {
                msg += "; the surface could not be made";
            }
        }
        ctx.doc.clearSelection();
        ctx.doc.setSelection(made);
        s_distance = m_distance, s_surface = m_surface, s_connect = m_connect;
        return done(msg + ".");
    }
    ObjectId m_curve = 0;
    ON_Plane m_plane;
    bool m_asking = false;
    inline static double s_distance = 1;
    inline static bool s_surface = true, s_connect = true;
    double m_distance = s_distance;
    bool m_surface = s_surface, m_connect = s_connect;
};

// ---------------------------------------------------------------- CSec

class CSecCommand : public Command {
public:
    const char* name() const override { return "CSec"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled(summary());
        if (!m_railsDone) {
            if (in.kind == Input::Kind::Enter) {
                if (m_rails.size() < 2) return m_rails.empty() ? cancelled() : cont(prompt(), "Pick at least two rails.");
                m_railsDone = true;
                return cont(prompt());
            }
            if (in.kind != Input::Kind::Curve || !curveOf(ctx, ObjectId(in.object))) return cont(prompt(), "Pick the rail curves in order.");
            const ObjectId id(in.object);
            if (std::find(m_rails.begin(), m_rails.end(), id) != m_rails.end()) return cont(prompt(), "That rail is already picked.");
            m_rails.push_back(id);
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return m_made.empty() ? cancelled() : finish(ctx);
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), "Pick the start of the section line.");
        ctx.lastPoint = p;
        if (!m_start) {
            m_start = p;
            return cont(prompt());
        }
        const ON_3dPoint a = *m_start;
        m_start.reset();
        if (a.DistanceTo(*p) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The section line needs two different points.");
        std::vector<int> missed;
        auto sec = section(ctx, a, *p, missed);
        if (!sec) {
            std::string which;
            for (int i : missed) which += (which.empty() ? "" : ", ") + std::to_string(i + 1);
            return cont(prompt(), missed.empty() ? "No section could be made there."
                                                  : "The line does not cross rail " + which + "; no section made.");
        }
        if (ObjectId id = ctx.doc.add(*sec)) m_made.push_back(id);
        return cont(prompt(), "Section " + std::to_string(m_made.size()) + " made.");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        pv.marks.push_back(pickedMarks(ctx, m_rails));
        if (m_start && cursor.IsValid()) {
            pv.guides.push_back({*m_start, cursor});
            pv.markers.push_back(*m_start);
            std::vector<int> missed;
            if (auto sec = section(ctx, *m_start, cursor, missed)) {
                pv.curves.push_back(std::shared_ptr<const ON_Curve>(sec.release()));
                pv.highlight = true;
            }
        }
        return pv;
    }

private:
    Prompt prompt() const
    {
        if (!m_railsDone)
            return pickPrompt(m_rails.empty() ? "Select the rail curves in order"
                                              : "Select the next rail curve. Press Enter when done (" + plural(m_rails.size(), "rail", "rails") + ")");
        Prompt p;
        p.text = m_start ? "End of the section line" : (m_made.empty() ? "Start of the section line" : "Start of the next section line. Press Enter when done");
        if (m_start) p.orthoFrom = *m_start;
        return p;
    }
    std::unique_ptr<ON_Curve> section(const CommandContext& ctx, const ON_3dPoint& a, const ON_3dPoint& b, std::vector<int>& missed) const
    {
        std::vector<const ON_Curve*> rails;
        for (ObjectId id : m_rails)
            if (const ON_Curve* c = curveOf(ctx, id)) rails.push_back(c);
        if (rails.size() != m_rails.size()) return nullptr;
        return crossSection(rails, a, b, ctx.cplane.zaxis, ctx.doc.absoluteTolerance(), missed);
    }
    Step finish(CommandContext& ctx)
    {
        ctx.doc.clearSelection();
        ctx.doc.setSelection(m_made);
        return done(summary());
    }
    std::string summary() const { return m_made.empty() ? std::string() : plural(m_made.size(), "section curve", "section curves") + " made."; }
    std::vector<ObjectId> m_rails, m_made;
    bool m_railsDone = false;
    std::optional<ON_3dPoint> m_start;
};

// ---------------------------------------------------------------- RemoveMultiKnot

class RemoveMultiKnotCommand : public Command {
public:
    const char* name() const override { return "RemoveMultiKnot"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        std::vector<ObjectId> curves;
        for (ObjectId id : ctx.doc.selected())
            if (curveOf(ctx, id)) curves.push_back(id);
        if (!curves.empty()) return run(ctx, curves);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select curves, then press Enter.");
        std::vector<ObjectId> curves;
        for (ObjectId id : ctx.doc.selected())
            if (curveOf(ctx, id)) curves.push_back(id);
        if (curves.empty()) return cancelled("No curve selected.");
        return run(ctx, curves);
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Select curves to remove repeated knots from";
        p.selectObjects = true;
        p.selectKinds = SelectCurves;
        return p;
    }
    Step run(CommandContext& ctx, const std::vector<ObjectId>& ids)
    {
        const double tol = ctx.doc.absoluteTolerance();
        int removed = 0, kept = 0, changed = 0;
        double dev = 0;
        std::string why;
        for (ObjectId id : ids) {
            const ON_Curve* c = curveOf(ctx, id);
            if (!c) continue;
            auto r = removeMultiKnots(*c, tol);
            kept += r.kept;
            if (!r.curve) {
                why = r.why;
                continue;
            }
            if (!ctx.doc.replace(id, *r.curve)) continue;
            removed += r.removed, ++changed;
            dev = std::max(dev, r.deviation);
        }
        if (removed == 0) return cancelled(why.empty() ? "No repeated knots removed." : why);
        std::string msg = plural(size_t(removed), "knot removed", "knots removed") + " from " + plural(size_t(changed), "curve", "curves") +
                          "; the shape moved " + number(dev) + " at most.";
        if (kept) msg += " " + plural(size_t(kept), "repeated knot", "repeated knots") + " kept (removing would move the curve more than the tolerance).";
        return done(msg);
    }
};

// ---------------------------------------------------------------- RebuildCrvNonUniform

class RebuildCrvNonUniformCommand : public Command {
public:
    const char* name() const override { return "RebuildCrvNonUniform"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!(m_tol > 0)) m_tol = ctx.doc.absoluteTolerance();
        for (ObjectId id : ctx.doc.selected())
            if (curveOf(ctx, id)) m_curves.push_back(id);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Curve && m_asking.empty()) {
            const ObjectId id(in.object);
            if (std::find(m_curves.begin(), m_curves.end(), id) == m_curves.end()) m_curves.push_back(id);
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt());
            if (m_curves.empty()) return cancelled();
            return run(ctx);
        }
        if (in.kind != Input::Kind::Text) return cont(prompt());
        const std::string& t = in.text;
        std::string what = m_asking;
        std::string value = t;
        m_asking.clear();
        for (const char* opt : {"MaxPointCount", "Tolerance"})
            if (auto v = optionValue(t, opt)) what = opt, value = *v;
        if (what.empty()) {
            if (isOption(t, "MaxPointCount")) return m_asking = "MaxPointCount", cont(prompt());
            if (isOption(t, "Tolerance")) return m_asking = "Tolerance", cont(prompt());
            return cont(prompt(), "Unknown input: \"" + t + "\"");
        }
        auto n = parseNumber(value);
        if (what == "MaxPointCount") {
            if (!n || *n < 4 || std::floor(*n) != *n) return cont(prompt(), "MaxPointCount must be a whole number, at least 4.");
            m_max = int(*n);
        } else {
            if (!n || !(*n > 0)) return cont(prompt(), "The tolerance must be more than 0.");
            m_tol = *n;
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        pv.marks.push_back(pickedMarks(ctx, m_curves));
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_asking == "MaxPointCount") p.text = "Most control points <" + std::to_string(m_max) + ">";
        else if (m_asking == "Tolerance") p.text = "Tolerance <" + number(m_tol) + ">";
        else p.text = m_curves.empty() ? "Select curves to rebuild" : "Select more curves, or press Enter to rebuild";
        p.pickCurve = m_asking.empty();
        p.options = {{"MaxPointCount", std::to_string(m_max)}, {"Tolerance", number(m_tol)}};
        return p;
    }
    Step run(CommandContext& ctx)
    {
        int done_ = 0, short_ = 0, before = 0, after = 0;
        double dev = 0;
        std::string why;
        for (ObjectId id : m_curves) {
            const ON_Curve* c = curveOf(ctx, id);
            if (!c) continue;
            auto r = rebuildNonUniform(*c, m_max, m_tol, ctx.doc.absoluteTolerance());
            if (!r.curve) {
                why = r.why;
                continue;
            }
            ON_NurbsCurve n;
            if (c->GetNurbForm(n)) before += n.CVCount();
            if (!ctx.doc.replace(id, *r.curve)) continue;
            ++done_;
            after += r.points;
            dev = std::max(dev, r.deviation);
            if (!r.withinTolerance) ++short_;
        }
        if (!done_) return cancelled(why.empty() ? "Nothing was rebuilt." : why);
        ctx.doc.clearSelection();
        ctx.doc.setSelection(m_curves);
        s_max = m_max;
        std::string msg = plural(size_t(done_), "curve rebuilt", "curves rebuilt") + ": " + std::to_string(before) + " → " +
                          std::to_string(after) + " control points, deviation " + number(dev) + ".";
        if (short_) msg += " MaxPointCount was reached before the tolerance on " + plural(size_t(short_), "curve", "curves") + ".";
        return done(msg);
    }
    std::vector<ObjectId> m_curves;
    std::string m_asking;
    double m_tol = 0;  // the file's tolerance unless typed
    inline static int s_max = 100;
    int m_max = s_max;
};

// ---------------------------------------------------------------- InsertLineIntoCrv

class InsertLineIntoCrvCommand : public Command {
public:
    const char* name() const override { return "InsertLineIntoCrv"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (ObjectId id = preselectedCurve(ctx)) m_curve = id;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text && isOption(in.text, "Blend")) return m_blend = !m_blend, cont(prompt());
        if (!m_curve) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            if (in.kind != Input::Kind::Curve || !curveOf(ctx, ObjectId(in.object))) return cont(prompt(), "Pick a curve.");
            m_curve = ObjectId(in.object);
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        const ON_Curve* c = curveOf(ctx, m_curve);
        if (!c) return cancelled("The curve is gone.");
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), "Pick a point on the curve.");
        const double t = closestParameter(*c, *p);
        if (!m_t0) {
            m_t0 = t;
            return cont(prompt());
        }
        std::string why;
        auto r = insertLineIntoCurve(*c, *m_t0, t, m_blend, ctx.doc.absoluteTolerance(), why);
        if (!r) {
            m_t0.reset();
            return cont(prompt(), why);
        }
        if (!ctx.doc.replace(m_curve, *r)) return cancelled("The curve could not be changed.");
        ctx.doc.clearSelection();
        ctx.doc.setSelection({m_curve});
        s_blend = m_blend;
        return done(m_blend ? "Line inserted, blended in smoothly at both ends." : "Line inserted.");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_curve) return pv;
        pv.marks.push_back(pickedMarks(ctx, {m_curve}));
        const ON_Curve* c = curveOf(ctx, m_curve);
        if (!c) return pv;
        if (m_t0) pv.markers.push_back(c->PointAt(*m_t0));
        if (!m_t0 || !cursor.IsValid()) return pv;
        std::string why;
        if (auto r = insertLineIntoCurve(*c, *m_t0, closestParameter(*c, cursor), m_blend, ctx.doc.absoluteTolerance(), why)) {
            pv.curves.push_back(std::shared_ptr<const ON_Curve>(r.release()));
            pv.highlight = true;
        }
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (!m_curve) p = pickPrompt("Select a curve to insert a line into");
        else p.text = m_t0 ? "End of the line on the curve" : "Start of the line on the curve";
        p.options = {{"Blend", m_blend ? "Yes" : "No"}};
        return p;
    }
    ObjectId m_curve = 0;
    std::optional<double> m_t0;
    inline static bool s_blend = true;
    bool m_blend = s_blend;
};

// ---------------------------------------------------------------- FitCurveToSurface

class FitCurveToSurfaceCommand : public Command {
public:
    const char* name() const override { return "FitCurveToSurface"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (ObjectId id = preselectedCurve(ctx)) m_curve = id;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (!m_curve) {
            if (in.kind != Input::Kind::Curve || !curveOf(ctx, ObjectId(in.object))) return cont(prompt(), "Pick a curve on or near a surface.");
            m_curve = ObjectId(in.object);
            return cont(prompt());
        }
        const Object* o = in.kind == Input::Kind::Face ? ctx.doc.find(ObjectId(in.object)) : nullptr;
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b || in.part < 0 || in.part >= b->m_F.Count()) return cont(prompt(), "Click the surface to fit the curve to.");
        const ON_Curve* c = curveOf(ctx, m_curve);
        if (!c) return cancelled("The curve is gone.");
        const ON_Surface* srf = b->m_F[in.part].SurfaceOf();
        if (!srf) return cont(prompt(), "That face has no surface.");
        auto r = fitCurveToSurface(*c, *srf, ctx.doc.absoluteTolerance());
        if (r.curves.empty()) return cont(prompt(), r.why);
        std::vector<ObjectId> made;
        for (const auto& k : r.curves)
            if (ObjectId id = addLike(ctx, *k, m_curve)) made.push_back(id);
        ctx.doc.clearSelection();
        ctx.doc.setSelection(made);
        int points = 0;
        for (const auto& k : r.curves) {
            ON_NurbsCurve n;
            if (k->GetNurbForm(n)) points += n.CVCount();
        }
        return done(plural(made.size(), "curve", "curves") + " fitted to the surface (" + std::to_string(points) +
                    " control points), within " + number(r.deviation) + " of it.");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_curve) pv.marks.push_back(pickedMarks(ctx, {m_curve}));
        return pv;
    }

private:
    Prompt prompt() const
    {
        if (!m_curve) return pickPrompt("Select a curve to fit to a surface");
        Prompt p;
        p.text = "Select the surface";
        p.pickFaces = true;
        return p;
    }
    ObjectId m_curve = 0;
};

}  // namespace

}  // namespace dn

DN_COMMAND("OffsetMultiple", dn::OffsetMultipleCommand())
DN_COMMAND("RibbonOffset", dn::RibbonOffsetCommand())
DN_COMMAND("CSec", dn::CSecCommand())
DN_COMMAND("RemoveMultiKnot", dn::RemoveMultiKnotCommand())
DN_COMMAND("RebuildCrvNonUniform", dn::RebuildCrvNonUniformCommand())
DN_COMMAND("InsertLineIntoCrv", dn::InsertLineIntoCrvCommand())
DN_COMMAND("FitCurveToSurface", dn::FitCurveToSurfaceCommand())
