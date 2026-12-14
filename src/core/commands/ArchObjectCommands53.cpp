// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 53 (docs/commands/batch53_plan.md): the commands making the second step's architecture objects
// (core/arch/ArchObject.h): ArchColumn and ArchBeam (53A). Options are typed Name=Value; sizes are in the model's units.
// ArchSet changes them and ArchRelease makes them plain, as card 35A's.
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "core/commands/ArchCommandBase.h"

namespace dn {

namespace {

using arch::Kind;
using namespace archcmd;

// A column of the document as it stands now: its middle in plan and how far it reaches.
struct ColumnAt {
    ObjectId id = 0;
    ON_2dPoint at;
    double reach = 0;
};

std::vector<ColumnAt> columnsOf(const Document& doc, const std::vector<ObjectId>& only = {})
{
    std::vector<ColumnAt> out;
    for (const Object& o : doc.objects()) {
        if (arch::kindOf(o) != Kind::Column) continue;
        if (!only.empty() && std::find(only.begin(), only.end(), o.id) == only.end()) continue;
        const auto d = arch::dataOf(o);
        if (!d || d->pts.empty()) continue;
        ColumnAt c;
        c.id = o.id;
        c.at = ON_2dPoint(d->pts[0].x, d->pts[0].y);
        c.reach = 0.5 * std::max(d->params.num("width", 0), d->params.num("depth", 0));
        out.push_back(c);
    }
    return out;
}

// ======================================================================================================== ArchColumn

class ArchColumnCommand : public ArchCommand {
public:
    ArchColumnCommand() : ArchCommand("ArchColumn")
    {
        addOpt(choice("Section", "section", {"Rect", "Round", "I"}, "Rect"));
        addOpt(num("Width", "width"));
        addOpt(num("Depth", "depth"));
        addOpt(num("Height", "height"));
        addOpt(text("Level", "level"));
        addOpt(text("ToLevel", "to_level"));
        addOpt(num("Rotation", "rotation"));
        addOpt(choice("Form", "form", {"Straight", "Flared", "Umbrella", "Branching"}, "Straight"));
        addOpt(choice("Material", "material", {"Concrete", "Steel", "Timber"}, "Concrete"));
    }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_grids = selectedOf(ctx.doc, {Kind::Grid});
        Prompt p = prompt();
        if (m_grids.size() >= 2 && ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return m_made.empty() ? cancelled() : finish(ctx);
        if (in.kind == Input::Kind::Enter) {
            if (m_made.empty() && m_grids.size() >= 2) return onGrids(ctx);
            return m_made.empty() ? cancelled() : finish(ctx);
        }
        if (in.kind == Input::Kind::Text && !parsePoint(in.text, ctx.cplane, ctx.lastPoint))
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
        if (auto p = pointOf(ctx, in)) {
            std::string why;
            const ObjectId id = arch::create(ctx.doc, Kind::Column, params(), {*p}, &why);
            if (!id) return cont(prompt(), why);
            m_made.push_back(id);
            ctx.lastPoint = *p;
            return cont(prompt(), tr("%1 made.", ctx.doc.find(id)->name));
        }
        return cont(prompt(), tr("Pick where the column stands."));
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_made.empty() && m_grids.size() >= 2) p.text = tr("Press Enter to stand a column where the selected grid lines cross (or pick points)");
        else p.text = m_made.empty() ? tr("Where the column stands") : tr("Next column. Press Enter when done");
        p.options = states();
        return p;
    }
    Step finish(CommandContext& ctx)
    {
        ctx.doc.setSelection(m_made);
        return done(m_made.size() == 1 ? tr("1 column made.") : tr("%1 columns made.", std::to_string(m_made.size())));
    }
    // Every crossing of two selected grid lines (within both lines' lengths, a little past their ends).
    Step onGrids(CommandContext& ctx)
    {
        struct G {
            ObjectId id;
            ON_2dPoint a, b;
        };
        std::vector<G> gs;
        for (ObjectId id : m_grids)
            if (const Object* o = ctx.doc.find(id))
                if (auto d = arch::dataOf(*o); d && d->pts.size() >= 2) gs.push_back({id, ON_2dPoint(d->pts[0].x, d->pts[0].y), ON_2dPoint(d->pts[1].x, d->pts[1].y)});
        std::string why;
        for (size_t i = 0; i < gs.size(); ++i)
            for (size_t j = i + 1; j < gs.size(); ++j) {
                const ON_2dVector u = gs[i].b - gs[i].a, v = gs[j].b - gs[j].a;
                const double den = u.x * v.y - u.y * v.x;
                if (std::abs(den) < 1e-9 * u.Length() * v.Length() * 10) continue;  // parallel
                const ON_2dVector w = gs[j].a - gs[i].a;
                const double s = (w.x * v.y - w.y * v.x) / den, t = (w.x * u.y - w.y * u.x) / den;
                if (s < -0.05 || s > 1.05 || t < -0.05 || t > 1.05) continue;
                json::Value p = params();
                json::Value g = json::Value::array();
                // Lettered first: "Column A-1". By the names when one is a letter and the other a number, else the line
                // running along y (it sits at an x) first.
                auto lettered = [&](ObjectId id) {
                    const Object* o = ctx.doc.find(id);
                    return o && !o->name.empty() && !std::isdigit((unsigned char)o->name[0]);
                };
                const bool li = lettered(gs[i].id), lj = lettered(gs[j].id);
                const bool iFirst = li != lj ? li : std::abs(u.y) >= std::abs(u.x);
                g.push(json::Value::number(double(iFirst ? gs[i].id : gs[j].id)));
                g.push(json::Value::number(double(iFirst ? gs[j].id : gs[i].id)));
                p.set("grid_at", std::move(g));
                const ON_2dPoint c = gs[i].a + s * u;
                if (const ObjectId id = arch::create(ctx.doc, Kind::Column, p, {ON_3dPoint(c.x, c.y, 0)}, &why)) m_made.push_back(id);
            }
        if (m_made.empty()) return cancelled(why.empty() ? tr("The selected grid lines do not cross.") : why);
        return finish(ctx);
    }
    std::vector<ObjectId> m_grids, m_made;
};

// ======================================================================================================== ArchBeam

class ArchBeamCommand : public ArchCommand {
public:
    ArchBeamCommand() : ArchCommand("ArchBeam")
    {
        addOpt(choice("Section", "section", {"Rect", "I"}, "Rect"));
        addOpt(num("Width", "width"));
        addOpt(num("Depth", "depth"));
        addOpt(text("Level", "level"));
        addOpt(num("TopOffset", "top_offset"));
        addOpt(choice("Material", "material", {"Concrete", "Steel", "Timber"}, "Concrete"));
    }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_columns = selectedOf(ctx.doc, {Kind::Column});
        Prompt p = prompt();
        if (m_columns.size() >= 2 && ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return m_made.empty() ? cancelled() : finish(ctx);
        if (in.kind == Input::Kind::Enter) {
            if (m_made.empty() && !m_last && m_columns.size() >= 2) return betweenColumns(ctx);
            return m_made.empty() ? cancelled() : finish(ctx);
        }
        if (in.kind == Input::Kind::Text && !parsePoint(in.text, ctx.cplane, ctx.lastPoint))
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
        if (auto p = pointOf(ctx, in)) {
            ctx.lastPoint = *p;
            if (!m_last) {
                m_last = *p;
                return cont(prompt());
            }
            std::string why;
            const ObjectId id = make(ctx, *m_last, *p, why);
            if (!id) return cont(prompt(), why);
            m_made.push_back(id);
            m_last = *p;  // the next beam starts where this one ended
            const auto d = arch::dataOf(*ctx.doc.find(id));
            return cont(prompt(), tr("%1 made: span %2, span/depth %3.", ctx.doc.find(id)->name, number(d->facts.num("span", 0)), number(d->facts.num("span_depth", 0))));
        }
        return cont(prompt(), tr("Pick the beam's ends."));
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_last && cursor.IsValid()) pv.guides.push_back({*m_last, cursor});
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_made.empty() && !m_last && m_columns.size() >= 2) p.text = tr("Press Enter to join the selected columns to their neighbours (or pick the beam's ends)");
        else p.text = m_last ? tr("End of the beam (on a column: joined to it). Press Enter when done") : tr("Start of the beam (on a column: joined to it)");
        p.options = states();
        if (m_last) p.orthoFrom = *m_last;
        return p;
    }
    Step finish(CommandContext& ctx)
    {
        ctx.doc.setSelection(m_made);
        return done(m_made.size() == 1 ? tr("1 beam made.") : tr("%1 beams made.", std::to_string(m_made.size())));
    }
    // A beam from a to b, joined to the columns the points fall on.
    ObjectId make(CommandContext& ctx, const ON_3dPoint& a, const ON_3dPoint& b, std::string& why)
    {
        json::Value p = params();
        const auto cols = columnsOf(ctx.doc);
        auto onColumn = [&](const ON_3dPoint& q) -> ObjectId {
            ObjectId best = 0;
            double bd = 1e300;
            for (const ColumnAt& c : cols) {
                const double dd = c.at.DistanceTo(ON_2dPoint(q.x, q.y));
                if (dd <= std::max(c.reach, ctx.doc.absoluteTolerance()) && dd < bd) best = c.id, bd = dd;
            }
            return best;
        };
        if (const ObjectId c = onColumn(a)) p.set("start_column", json::Value::number(double(c)));
        if (const ObjectId c = onColumn(b)) p.set("end_column", json::Value::number(double(c)));
        return arch::create(ctx.doc, Kind::Beam, p, {a, b}, &why);
    }
    // Each selected column joined to its nearest selected neighbour along the two directions of the grid they stand on
    // (the closest pair's direction and the one across it).
    Step betweenColumns(CommandContext& ctx)
    {
        const auto cols = columnsOf(ctx.doc, m_columns);
        if (cols.size() < 2) return cancelled(tr("Select two columns or more."));
        ON_2dVector u(1, 0);
        double best = 1e300;
        for (size_t i = 0; i < cols.size(); ++i)
            for (size_t j = i + 1; j < cols.size(); ++j)
                if (const double d = cols[i].at.DistanceTo(cols[j].at); d > ctx.doc.absoluteTolerance() && d < best) best = d, u = cols[j].at - cols[i].at;
        u.Unitize();
        if (u.x < -1e-9 || (std::abs(u.x) <= 1e-9 && u.y < 0)) u = -u;
        const ON_2dVector v(-u.y, u.x);
        const double cosTol = std::cos(5 * ON_PI / 180);
        std::set<std::pair<size_t, size_t>> pairs;
        for (size_t i = 0; i < cols.size(); ++i)
            for (const ON_2dVector& dir : {u, v}) {
                size_t nb = cols.size();
                double nd = 1e300;
                for (size_t j = 0; j < cols.size(); ++j) {
                    if (j == i) continue;
                    ON_2dVector w = cols[j].at - cols[i].at;
                    const double L = w.Length();
                    if (!(L > ctx.doc.absoluteTolerance()) || (w * dir) / L < cosTol) continue;
                    if (L < nd) nd = L, nb = j;
                }
                if (nb < cols.size()) pairs.insert({i, nb});
            }
        std::string why;
        for (const auto& [i, j] : pairs) {
            json::Value p = params();
            p.set("start_column", json::Value::number(double(cols[i].id)));
            p.set("end_column", json::Value::number(double(cols[j].id)));
            if (const ObjectId id = arch::create(ctx.doc, Kind::Beam, p, {}, &why)) m_made.push_back(id);
        }
        if (m_made.empty()) return cancelled(why.empty() ? tr("No beam made.") : why);
        return finish(ctx);
    }
    std::vector<ObjectId> m_columns, m_made;
    std::optional<ON_3dPoint> m_last;
};

// ======================================================================================================== ArchRailing

class ArchRailingCommand : public ArchCommand {
public:
    ArchRailingCommand() : ArchCommand("ArchRailing")
    {
        addOpt(choice("Infill", "infill", {"Bars", "Glass", "Panel", "Cables", "None"}, "Bars"));
        addOpt(num("Height", "height"));
        addOpt(num("PostSpacing", "post_spacing"));
        addOpt(choice("Side", "side", {"Both", "Left", "Right"}, "Both"));
        addOpt(choice("Around", "around", {"Outline", "Holes", "Both"}, "Outline"));
        addOpt(text("Level", "level"));
    }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_hosts = selectedOf(ctx.doc, {Kind::Stair, Kind::Slab});
        Prompt p = prompt();
        if (!m_hosts.empty() && ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) {
            if (m_pts.empty() && !m_hosts.empty()) return onHosts(ctx);
            return alongPoints(ctx);
        }
        if (in.kind == Input::Kind::Text && lower(in.text) == "close") {
            if (m_pts.size() < 3) return cont(prompt(), tr("Close needs three points or more."));
            m_pts.push_back(m_pts.front());
            return alongPoints(ctx);
        }
        if (in.kind == Input::Kind::Text && !parsePoint(in.text, ctx.cplane, ctx.lastPoint))
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
        if (auto p = pointOf(ctx, in)) {
            ctx.lastPoint = *p;
            m_pts.push_back(*p);
            return cont(prompt());
        }
        return cont(prompt(), tr("Pick the railing's points."));
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        for (size_t i = 1; i < m_pts.size(); ++i) pv.guides.push_back({m_pts[i - 1], m_pts[i]});
        if (!m_pts.empty() && cursor.IsValid()) pv.guides.push_back({m_pts.back(), cursor});
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_pts.empty() && !m_hosts.empty()) p.text = tr("Press Enter for a railing on the selected stairs and slabs (or pick its points)");
        else if (m_pts.empty()) p.text = tr("Start of the railing");
        else p.text = tr("Next point of the railing. Press Enter when done (Close: back to the start)");
        p.options = states();
        if (!m_pts.empty()) p.orthoFrom = m_pts.back();
        return p;
    }
    Step finish(CommandContext& ctx)
    {
        ctx.doc.setSelection(m_made);
        if (m_made.size() == 1) {
            const auto d = arch::dataOf(*ctx.doc.find(m_made[0]));
            return done(tr("%1 made: %2 long, %3 high, %4 posts.", ctx.doc.find(m_made[0])->name, number(d->facts.num("length", 0)), number(d->facts.num("height", 0)),
                           number(d->facts.num("posts", 0))));
        }
        return done(tr("%1 railings made.", std::to_string(m_made.size())));
    }
    Step onHosts(CommandContext& ctx)
    {
        std::string why;
        for (ObjectId h : m_hosts) {
            json::Value p = params();
            std::erase_if(p.fields, [](const auto& f) { return f.first == "level"; });
            p.set("host", json::Value::number(double(h)));
            if (const ObjectId id = arch::create(ctx.doc, Kind::Railing, p, {}, &why)) m_made.push_back(id);
        }
        if (m_made.empty()) return cancelled(why);
        return finish(ctx);
    }
    Step alongPoints(CommandContext& ctx)
    {
        if (m_pts.size() < 2) return cancelled(tr("A railing needs two points or more."));
        std::string why;
        const ObjectId id = arch::create(ctx.doc, Kind::Railing, params(), m_pts, &why);
        if (!id) return cancelled(why);
        m_made.push_back(id);
        return finish(ctx);
    }
    std::vector<ObjectId> m_hosts, m_made;
    std::vector<ON_3dPoint> m_pts;
};

// ================================================================================================== ArchCurtainWall

class ArchCurtainWallCommand : public ArchCommand {
public:
    ArchCurtainWallCommand() : ArchCommand("ArchCurtainWall")
    {
        addOpt(num("Module", "module"));
        addOpt(num("Spandrel", "spandrel"));
        addOpt(choice("System", "system", {"Unitized", "Stick"}, "Unitized"));
        addOpt(num("Mullion", "mullion"));
        addOpt(num("MullionDepth", "mullion_depth"));
        addOpt(num("Transom", "transom"));
        addOpt(num("Fins", "fins"));
        addOpt(text("Level", "level"));
        addOpt(text("ToLevel", "to_level"));
        addOpt(num("Height", "height"));
        addOpt(yesNo("Flip", "flip", false));
    }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_curves = selectedCurves(ctx.doc, false);
        Prompt p = prompt();
        if (!m_curves.empty() && ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) {
            if (m_pts.empty() && !m_curves.empty()) return onCurves(ctx);
            return alongPoints(ctx, false);
        }
        if (in.kind == Input::Kind::Text && lower(in.text) == "close") {
            if (m_pts.size() < 3) return cont(prompt(), tr("Close needs three points or more."));
            return alongPoints(ctx, true);
        }
        if (in.kind == Input::Kind::Text && !parsePoint(in.text, ctx.cplane, ctx.lastPoint))
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
        if (auto p = pointOf(ctx, in)) {
            ctx.lastPoint = *p;
            m_pts.push_back(*p);
            return cont(prompt());
        }
        return cont(prompt(), tr("Pick the curtain wall's base line."));
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        for (size_t i = 1; i < m_pts.size(); ++i) pv.guides.push_back({m_pts[i - 1], m_pts[i]});
        if (!m_pts.empty() && cursor.IsValid()) pv.guides.push_back({m_pts.back(), cursor});
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_pts.empty() && !m_curves.empty()) p.text = tr("Press Enter for a curtain wall along the selected curves (or pick its base line)");
        else if (m_pts.empty()) p.text = tr("Start of the curtain wall's base line (the outside on its right)");
        else p.text = tr("Next point of the base line. Press Enter when done (Close: round to the start)");
        p.options = states();
        if (!m_pts.empty()) p.orthoFrom = m_pts.back();
        return p;
    }
    Step finish(CommandContext& ctx)
    {
        ctx.doc.setSelection(m_made);
        if (m_made.size() == 1) {
            const auto d = arch::dataOf(*ctx.doc.find(m_made[0]));
            return done(tr("%1 made: %2 long, %3 high, %4 panels (%5 spandrels).", ctx.doc.find(m_made[0])->name, number(d->facts.num("length", 0)),
                           number(d->facts.num("height", 0)), number(d->facts.num("panels", 0)), number(d->facts.num("spandrels", 0))));
        }
        return done(tr("%1 curtain walls made.", std::to_string(m_made.size())));
    }
    ObjectId make(CommandContext& ctx, const std::vector<ON_3dPoint>& pts, bool closed, std::string& why)
    {
        json::Value p = params();
        p.set("closed", json::Value::boolean(closed));
        return arch::create(ctx.doc, Kind::CurtainWall, p, pts, &why);
    }
    Step onCurves(CommandContext& ctx)
    {
        std::string why;
        for (ObjectId id : m_curves) {
            const Object* o = ctx.doc.find(id);
            const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            std::vector<ON_3dPoint> pts;
            bool closed = false;
            if (c && cornersOf(*c, pts, closed))
                if (const ObjectId made = make(ctx, pts, closed, why)) m_made.push_back(made);
        }
        if (m_made.empty()) return cancelled(why);
        return finish(ctx);
    }
    Step alongPoints(CommandContext& ctx, bool closed)
    {
        if (m_pts.size() < 2) return cancelled(tr("A curtain wall needs a base line (two points or more)."));
        std::string why;
        const ObjectId id = make(ctx, m_pts, closed, why);
        if (!id) return cancelled(why);
        m_made.push_back(id);
        return finish(ctx);
    }
    std::vector<ObjectId> m_curves, m_made;
    std::vector<ON_3dPoint> m_pts;
};

}  // namespace

}  // namespace dn

DN_COMMAND("ArchCurtainWall", dn::ArchCurtainWallCommand())
DN_COMMAND("ArchColumn", dn::ArchColumnCommand())
DN_COMMAND("ArchBeam", dn::ArchBeamCommand())
DN_COMMAND("ArchRailing", dn::ArchRailingCommand())
