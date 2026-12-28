// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// EqualDistance (docs/commands/equal_distance.md): the object, the starts (clicked on it, curves, its open edges), then the
// spacing with the lines, strips or relief shown live; what it makes opens again with a double click (GenRecord). The
// model is in core/EqualDistance.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <utility>

#include "core/Command.h"
#include "core/EqualDistance.h"
#include "core/GenRecord.h"
#include "core/Meshing.h"
#include "core/PointInput.h"
#include "core/Tr.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn {

namespace {

constexpr const char* kName = "EqualDistance";

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool starts(const std::string& word, const std::string& typed) { return !typed.empty() && lower(word).rfind(lower(typed), 0) == 0; }
std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.5g", v);
    return b;
}
const char* outputName(EqualDistanceOutput o)
{
    return o == EqualDistanceOutput::Lines ? "Lines" : o == EqualDistanceOutput::Strips ? "Strips" : "Relief";
}

struct Settings {
    EqualDistanceOptions o;
    bool edges = false;
    bool keep = false;  // the object stays shown beside strips or a relief
};
// Kept while the program runs; not the spacing, height and thickness, which go with the object's size.
Settings& remembered()
{
    static Settings s;
    return s;
}

bool takes(const ON_Geometry* g)
{
    return g && (ON_Brep::Cast(g) || ON_Surface::Cast(g) || ON_SubD::Cast(g) || ON_Mesh::Cast(g));
}

// A curve as points close enough together (its own corners kept when it is a polyline).
std::vector<ON_3dPoint> pointsOf(const ON_Curve& c)
{
    ON_SimpleArray<ON_3dPoint> pl;
    std::vector<ON_3dPoint> out;
    if (c.IsPolyline(&pl) >= 2) {
        for (int i = 0; i < pl.Count(); ++i) out.push_back(pl[i]);
        return out;
    }
    const int n = std::clamp(c.SpanCount() * 24, 64, 4000);
    for (int i = 0; i <= n; ++i) out.push_back(c.PointAt(c.Domain().ParameterAt(double(i) / n)));
    return out;
}

// The last object's triangles kept, so editing the same one again opens at once.
EqualDistanceBase baseFor(const std::shared_ptr<const ON_Geometry>& g, double spacing, std::string* why)
{
    static EqualDistanceBase last;
    if (last.empty() || last.source != g || equalDistanceNeedsFiner(last, spacing)) last = equalDistanceBase(g, spacing, why);
    return last;
}

class EqualDistanceCommand : public Command {
public:
    const char* name() const override { return kName; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_s = remembered();
        // A double click on what it made (its id in `args`), or the command run with that selected: opened again.
        ObjectId again = 0;
        if (!args.empty() && std::all_of(args.begin(), args.end(), [](unsigned char c) { return std::isdigit(c); })) again = std::stoull(args);
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (!again && o && isOurs(*o)) again = id;
        }
        if (again) return reopen(ctx, again);
        for (ObjectId id : ctx.doc.selected()) take(ctx, id);
        if (m_sources.empty()) return cont();
        return begin(ctx);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_stage == Stage::Curves || m_stage == Stage::Value) {
                m_stage = Stage::Shape;
                return cont();
            }
            return {Step::State::Cancelled, {}, {}};
        }
        switch (m_stage) {
        case Stage::Select:
            if (in.kind == Input::Kind::Text) return option(ctx, in.text);
            if (in.kind != Input::Kind::Enter) return cont();
            for (ObjectId id : ctx.doc.selected()) take(ctx, id);
            if (m_sources.empty()) return {Step::State::Cancelled, {}, tr("No surface, polysurface, SubD or mesh selected.")};
            return begin(ctx);
        case Stage::Curves: {
            if (in.kind == Input::Kind::Text) {
                m_stage = Stage::Shape;
                return option(ctx, in.text);
            }
            if (in.kind != Input::Kind::Enter) return cont();
            for (ObjectId id : ctx.doc.selected())
                if (const Object* o = ctx.doc.find(id))
                    if (const ON_Curve* c = ON_Curve::Cast(o->geometry.get())) m_starts.starts.push_back(pointsOf(*c));
            ctx.doc.clearSelection();
            m_stage = Stage::Shape;
            return refield(ctx);
        }
        case Stage::Value:
            m_stage = Stage::Shape;
            if (in.kind == Input::Kind::Text) return option(ctx, in.text.find('=') == std::string::npos ? m_pending + "=" + in.text : in.text);
            return cont();
        case Stage::Shape: break;
        }
        if (in.kind != Input::Kind::Text || in.text.find('=') == std::string::npos)
            if (std::string why; !catchUp(ctx, why)) return {Step::State::Cancelled, {}, why};
        if (in.kind == Input::Kind::Enter) return make(ctx);
        if (in.kind == Input::Kind::Text) {
            // A point typed is a start; a number on its own is the spacing.
            if (in.text.find('=') == std::string::npos) {
                if (parseNumber(in.text)) return option(ctx, "Spacing=" + in.text);
                if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return click(ctx, *p);
            }
            return option(ctx, in.text);
        }
        if (in.kind == Input::Kind::Drag) return drag(ctx, in);
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) return click(ctx, in.point);
        return cont();
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_stage == Stage::Select) return pv;
        pv.meshes = m_shown;
        pv.shapes = m_lines;
        for (const auto& s : m_starts.starts) {
            if (s.size() == 1) pv.markers.push_back(s[0]);
            else pv.guides.push_back(s);
        }
        if (m_handle) {
            Preview::Handle h;
            h.base = m_handle->from, h.tip = m_handle->to;
            h.text = lengthText(ctx.doc, spacing());
            h.active = m_dragging;
            pv.handle = h;
        } else if (!m_field.empty()) {
            pv.readout = lengthText(ctx.doc, spacing());
        }
        if (m_stage == Stage::Shape && !m_dragging && ctx.cursorRay)
            if (const auto p = under(ctx)) pv.dots.push_back(*p);
        return pv;
    }

private:
    enum class Stage { Select, Shape, Curves, Value };

    static bool isOurs(const Object& o)
    {
        const auto r = genRecordOf(*o.geometry);
        return r && r->command == kName;
    }

    Step cont(std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

    double spacing() const { return equalDistanceSpacing(m_field, m_s.o); }
    double height() const { return m_s.o.height != 0 ? m_s.o.height : spacing() / 5; }

    std::vector<OptionState> options() const
    {
        using K = OptionState::Kind;
        const EqualDistanceOptions& o = m_s.o;
        std::vector<OptionState> out;
        out.push_back({"Output", outputName(o.output), {"Lines", "Strips", "Relief"}, K::Choice});
        const bool known = !m_field.empty();
        out.push_back({"Spacing", known ? num(spacing()) : o.spacing > 0 ? num(o.spacing) : "Auto", {}, K::Number});
        out.push_back({"Count", std::to_string(known ? int(std::ceil(m_field.farthest / spacing() - 1e-6)) : o.count), {}, K::Number});
        out.push_back({"Smooth", num(o.smooth), {}, K::Number});
        if (o.output == EqualDistanceOutput::Strips) {
            out.push_back({"BandWidth", num(o.stripWidth), {}, K::Number});
            out.push_back({"Thickness", num(o.thickness), {}, K::Number});
            out.push_back({"Colors", std::to_string(o.colors), {}, K::Number});
        } else if (o.output == EqualDistanceOutput::Relief) {
            out.push_back({"BandWidth", num(o.reliefWidth), {}, K::Number});
            out.push_back({"Height", known ? num(height()) : o.height != 0 ? num(o.height) : "Auto", {}, K::Number});
            out.push_back({"Profile", o.profile == EqualDistanceProfile::Round ? "Round" : "Square", {"Square", "Round"}, K::Choice});
            out.push_back({"Thickness", num(o.thickness), {}, K::Number});
        }
        if (o.output != EqualDistanceOutput::Lines) out.push_back({"KeepObject", m_s.keep ? "Yes" : "No", {}, K::Toggle});
        out.push_back({"Edges", m_s.edges ? "Yes" : "No", {}, K::Toggle});
        if (m_stage != Stage::Select) {
            out.push_back({"Curves", ""});
            if (!m_starts.starts.empty()) out.push_back({"ClearStarts", ""});
        }
        return out;
    }

    std::shared_ptr<const PanelSpec> panel() const
    {
        using R = PanelSpec::Row;
        auto p = std::make_shared<PanelSpec>();
        const double far = m_field.empty() ? 100 : m_field.farthest;
        const int dec = std::clamp(3 - int(std::floor(std::log10(std::max(far, 1e-9)))), 0, 6);
        p->command = kName;
        p->title = QT_TRANSLATE_NOOP("DNURBS", "Equal Distance");
        p->icon = ":/assets/icons/surface.equal_distance.svg";
        p->about = QT_TRANSLATE_NOOP("DNURBS", "Lines, strips or a relief at equal distances along an object, measured from the start points you click on it.");
        if (m_stage == Stage::Select) {
            p->step = QT_TRANSLATE_NOOP("DNURBS", "Step 1 of 2: click a surface, polysurface, SubD or mesh in a view, then press Continue (or Enter).");
            p->done = QT_TRANSLATE_NOOP("DNURBS", "Continue");
        } else if (m_stage == Stage::Curves) {
            p->step = QT_TRANSLATE_NOOP("DNURBS", "Click the curves to start from in a view, then press Continue (or Enter).");
            p->done = QT_TRANSLATE_NOOP("DNURBS", "Continue");
        }
        p->rows = {
            {R::Kind::Choice, "Output", QT_TRANSLATE_NOOP("DNURBS", "Output"), QT_TRANSLATE_NOOP("DNURBS", "Lines on the object, separate strips between them, or the whole object with every second band raised or sunk"), 0, 0, 0, 0, 0, {"Lines", "Strips", "Relief"}},
            {R::Kind::Slider, "Spacing", QT_TRANSLATE_NOOP("DNURBS", "Spacing"), QT_TRANSLATE_NOOP("DNURBS", "The distance along the object from one line to the next"), far / 100, far / 2, far / 1000, 1e9, dec},
            {R::Kind::Slider, "Count", QT_TRANSLATE_NOOP("DNURBS", "Count"), QT_TRANSLATE_NOOP("DNURBS", "How many bands from the starts to the farthest place"), 1, 100, 1, 1000, 0},
            {R::Kind::Slider, "BandWidth", QT_TRANSLATE_NOOP("DNURBS", "Band width %"), QT_TRANSLATE_NOOP("DNURBS", "How much of the spacing a strip or a raised band takes"), 1, 100, 1, 100, 0},
            {R::Kind::Slider, "Height", QT_TRANSLATE_NOOP("DNURBS", "Height"), QT_TRANSLATE_NOOP("DNURBS", "Above 0: the bands stand out. Below 0: they are grooves"), -far / 20, far / 20, -1e9, 1e9, dec},
            {R::Kind::Choice, "Profile", QT_TRANSLATE_NOOP("DNURBS", "Profile"), QT_TRANSLATE_NOOP("DNURBS", "The bands' cross-section"), 0, 0, 0, 0, 0, {"Square", "Round"}},
            {R::Kind::Slider, "Thickness", QT_TRANSLATE_NOOP("DNURBS", "Thickness"), QT_TRANSLATE_NOOP("DNURBS", "Strips: solids this thick (0: sheets). Relief on an open object: a back this far behind"), 0, far / 20, 0, 1e9, dec},
            {R::Kind::Slider, "Colors", QT_TRANSLATE_NOOP("DNURBS", "Colors"), QT_TRANSLATE_NOOP("DNURBS", "How many colors the strips take in turn"), 1, 12, 1, 12, 0},
            {R::Kind::Slider, "Smooth", QT_TRANSLATE_NOOP("DNURBS", "Smooth"), QT_TRANSLATE_NOOP("DNURBS", "0: the lines fold sharply where fronts from two starts meet. Higher: the folds are rounded"), 0, 100, 0, 100, 0},
            {R::Kind::Toggle, "Edges", QT_TRANSLATE_NOOP("DNURBS", "Start from open edges"), QT_TRANSLATE_NOOP("DNURBS", "The object's open edges are a start too")},
            {R::Kind::Toggle, "KeepObject", QT_TRANSLATE_NOOP("DNURBS", "Keep the object shown"), QT_TRANSLATE_NOOP("DNURBS", "Otherwise it is hidden once the strips or the relief are made")},
            {R::Kind::Button, "Curves", QT_TRANSLATE_NOOP("DNURBS", "Start from Curves..."), QT_TRANSLATE_NOOP("DNURBS", "Pick curves on or near the object as starts")},
            {R::Kind::Button, "ClearStarts", QT_TRANSLATE_NOOP("DNURBS", "Clear Starts"), QT_TRANSLATE_NOOP("DNURBS", "Takes out every start point and curve")},
        };
        p->hint = QT_TRANSLATE_NOOP("DNURBS", "Click on the object to add a start point, click a start again to take it out. Drag the arrow to change the spacing. Enter or Done makes it, Esc cancels.");
        if (m_stage == Stage::Select || m_stage == Stage::Curves) p->hint = QT_TRANSLATE_NOOP("DNURBS", "Esc cancels.");
        return p;
    }

    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Select:
            p.text = tr("Select a surface, polysurface, SubD or mesh to divide. Press Enter when done");
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectSubD | SelectMeshes;
            p.options = options();
            p.panel = panel();
            return p;
        case Stage::Curves:
            p.text = tr("Select curves to start from. Press Enter when done");
            p.selectObjects = true;
            p.selectKinds = SelectCurves;
            p.panel = panel();
            return p;
        case Stage::Value:
            p.text = m_pending;
            return p;
        case Stage::Shape: break;
        }
        p.text = m_field.empty() ? tr("Click start points on the object")
                                 : tr("Click more start points (a start again takes it out), or drag the arrow. Press Enter to make it");
        p.wantsRay = true;
        p.options = options();
        p.panel = panel();
        if (m_handle) {
            Prompt::DragHandle h;
            h.base = m_handle->from, h.tip = m_handle->to, h.dir = m_handle->Direction();
            h.dir.Unitize();
            p.dragHandle = h;
        }
        return p;
    }

    // ---- starting

    void take(CommandContext& ctx, ObjectId id)
    {
        const Object* o = ctx.doc.find(id);
        if (!o) return;
        if (takes(o->geometry.get())) {
            if (std::find(m_sources.begin(), m_sources.end(), id) == m_sources.end()) m_sources.push_back(id);
        } else if (const ON_Curve* c = ON_Curve::Cast(o->geometry.get())) {
            m_starts.starts.push_back(pointsOf(*c));
        }
    }

    Step begin(CommandContext& ctx)
    {
        if (m_sources.size() > 1) return {Step::State::Cancelled, {}, tr("Divide one object at a time (join surfaces first to run across them).")};
        m_geometry = ctx.doc.find(m_sources[0])->geometry;
        m_layer = ctx.doc.find(m_sources[0])->layer;
        ctx.doc.clearSelection();
        m_stage = Stage::Shape;
        return rebase(ctx);
    }

    Step reopen(CommandContext& ctx, ObjectId id)
    {
        const Object* o = ctx.doc.find(id);
        const auto r = o ? genRecordOf(*o->geometry) : std::nullopt;
        if (!r || r->command != kName) return {Step::State::Cancelled, {}, tr("That object was not made by EqualDistance.")};
        const Object* src = r->sources.empty() ? nullptr : ctx.doc.findUuid(r->sources[0]);
        if (!src || !takes(src->geometry.get()))
            return {Step::State::Cancelled, {}, tr("The object it was made on is no longer in the model, so it cannot be edited again.")};
        m_sources = {src->id};
        m_layer = o->layer;
        m_geometry = src->geometry;
        if (!r->moved.IsIdentity(1e-12)) {
            std::shared_ptr<ON_Geometry> g(src->geometry->Duplicate());
            if (g && g->Transform(r->moved)) m_geometry = g;
        }
        EqualDistanceOptions& e = m_s.o;
        e.spacing = r->value("spacing");
        e.count = int(r->value("count", 20));
        e.smooth = r->value("smooth");
        e.output = EqualDistanceOutput(std::clamp(int(r->value("output", 1)), 0, 2));
        e.stripWidth = r->value("strip_width", 100);
        e.reliefWidth = r->value("relief_width", 50);
        e.thickness = r->value("thickness");
        e.colors = int(r->value("colors", 2));
        e.height = r->value("height");
        e.profile = r->value("profile") > 0 ? EqualDistanceProfile::Round : EqualDistanceProfile::Square;
        m_s.edges = r->value("edges") > 0;
        m_s.keep = r->value("keep") > 0;
        m_starts.starts = r->points;
        for (auto& s : m_starts.starts)
            for (auto& p : s) p.Transform(r->moved);
        m_old = genRunOf(ctx.doc, id);
        ctx.doc.clearSelection();
        for (ObjectId x : m_old) ctx.doc.setState(x, true, false);  // their preview takes their place
        m_stage = Stage::Shape;
        return rebase(ctx);
    }

    // ---- working it out

    // What is out of date: worked out at once, or, while more words of the same line follow, before the first that needs it.
    enum Stale { Fresh, Shape, Field, Base };
    static bool waiting(const CommandContext& ctx) { return ctx.optionsWaiting || ctx.lineWordsLeft > 0; }
    bool catchUp(CommandContext& ctx, std::string& why)
    {
        const Stale s = std::exchange(m_stale, Fresh);
        if (s == Fresh) return true;
        Step r = s == Base ? rebase(ctx, true) : s == Field ? refield(ctx, true) : reshape(ctx, {}, true);
        why = r.message;
        return r.state == Step::State::Continue;
    }

    Step rebase(CommandContext& ctx, bool now = false)
    {
        if (!now && waiting(ctx)) {
            m_stale = Base;
            return cont();
        }
        std::string why;
        m_base = baseFor(m_geometry, m_s.o.spacing, &why);
        if (m_base.empty()) return {Step::State::Cancelled, {}, why};
        return refield(ctx, now);
    }

    Step refield(CommandContext& ctx, bool now = false)
    {
        if (!now && waiting(ctx)) {
            m_stale = std::max(m_stale, Field);
            return cont();
        }
        if (m_stale == Base) {
            m_stale = Fresh;
            return rebase(ctx, true);
        }
        m_stale = Fresh;
        std::string why;
        m_starts.edges = m_s.edges;
        m_field = m_starts.empty() ? EqualDistanceField() : equalDistanceField(m_base, m_starts, m_s.o.smooth, &why);
        return reshape(ctx, why, true);
    }

    Step reshape(CommandContext& ctx, std::string msg = {}, bool now = false)
    {
        if (!now && waiting(ctx)) {
            m_stale = std::max(m_stale, Shape);
            return cont();
        }
        if (!now && m_stale > Shape) return refield(ctx);
        m_stale = Fresh;
        if (!m_field.empty() && !m_dragging && equalDistanceNeedsFiner(m_base, spacing())) {
            const double was = m_s.o.spacing;
            const double s = spacing();
            m_base = baseFor(m_geometry, s, &msg);
            m_field = equalDistanceField(m_base, m_starts, m_s.o.smooth, &msg);
            m_s.o.spacing = was;
        }
        m_shown.clear();
        m_lines.clear();
        m_handle.reset();
        const EqualDistanceOptions& o = m_s.o;
        if (!m_field.empty()) {
            const auto lines = equalDistanceLines(m_field, spacing());
            if (o.output == EqualDistanceOutput::Lines) {
                for (const auto& l : lines) m_lines.push_back(l.points);
            } else if (o.output == EqualDistanceOutput::Strips) {
                std::map<int, std::shared_ptr<DisplayMesh>> by;
                const int n = std::clamp(o.colors, 1, 12);
                for (const auto& s : equalDistanceStrips(m_field, o)) {
                    auto& m = by[s.band % n];
                    if (!m) m = std::make_shared<DisplayMesh>();
                    const DisplayMesh d = displayOfMeshObject(s.mesh);
                    const int at = int(m->vertices.size());
                    m->vertices.insert(m->vertices.end(), d.vertices.begin(), d.vertices.end());
                    m->normals.insert(m->normals.end(), d.normals.begin(), d.normals.end());
                    for (auto f : d.faces) {
                        for (int& k : f) k += at;
                        m->faces.push_back(f);
                    }
                }
                for (const auto& [k, m] : by) m_shown.push_back({m, equalDistanceColor(k, n)});
            } else {
                m_shown.push_back({std::make_shared<DisplayMesh>(displayOfMeshObject(equalDistanceRelief(m_field, o))), ON_Color(214, 216, 220)});
            }
            // The arrow: from the first point start to its nearest place on the first line.
            for (const auto& s : m_starts.starts) {
                if (s.size() != 1) continue;
                double best = ON_DBL_MAX;
                ON_3dPoint at;
                for (const auto& l : lines) {
                    if (l.level > 1) break;
                    for (const auto& p : l.points)
                        if (const double d = p.DistanceTo(s[0]); d < best) best = d, at = p;
                }
                if (best < ON_DBL_MAX && best > 0) m_handle = ON_Line(s[0], at);
                break;
            }
        }
        show(ctx);
        return cont(msg);
    }

    // The object hidden while strips or a relief stand in its place.
    void show(CommandContext& ctx)
    {
        const bool hide = !m_shown.empty();
        if (hide == m_hid || (hide && ctx.doc.find(m_sources[0])->hidden)) return;
        const bool locked = ctx.doc.find(m_sources[0])->locked;
        ctx.doc.setState(m_sources[0], hide, locked);
        m_hid = hide;
    }

    // ---- clicks and drags

    std::optional<ON_3dPoint> under(const CommandContext& ctx) const
    {
        if (!ctx.cursorRay || m_base.empty()) return std::nullopt;
        ON_3dVector d = ctx.cursorRay->Direction();
        if (!d.Unitize()) return std::nullopt;
        const double s = m_base.tree->hit(ctx.cursorRay->from, d, 0, 1e30);
        if (s < 0) return std::nullopt;
        return ctx.cursorRay->from + s * d;
    }

    Step click(CommandContext& ctx, const ON_3dPoint& given)
    {
        // A snapped or typed point near the object is taken to it; else the place under the cursor.
        ON_3dPoint at = given;
        double off = ON_DBL_MAX;
        if (given.IsValid()) off = m_base.tree->closest(given, &at);
        const auto hit = under(ctx);
        if (hit && off > 1e-3 * m_base.diagonal) at = *hit, off = 0;
        if (off > 0.25 * m_base.diagonal) return cont(tr("Click on the object."));
        const double px = ctx.pixelSize && hit ? ctx.pixelSize(at) : 0;
        const double reach = px > 0 && std::isfinite(px) ? 9 * px : 1e-6 * m_base.diagonal;
        for (size_t i = 0; i < m_starts.starts.size(); ++i)
            for (const auto& p : m_starts.starts[i])
                if (p.DistanceTo(at) <= reach) {
                    m_starts.starts.erase(m_starts.starts.begin() + long(i));
                    return refield(ctx);
                }
        m_starts.starts.push_back({at});
        return refield(ctx);
    }

    Step drag(CommandContext& ctx, const Input& in)
    {
        if (!m_handle && !m_dragging) return cont();
        if (in.part == 0 && m_handle) m_dragging = true, m_axis = *m_handle;
        if (!m_dragging) return cont();
        if (ctx.cursorRay) {
            double a = 0, b = 0;
            ON_3dVector d = m_axis.Direction();
            const double len = d.Length();
            if (len > 0 && ON_Intersect(m_axis, *ctx.cursorRay, &a, &b)) {
                // Along the arrow's line, in the proportion the first line lies at (the surface may bend under it).
                if (in.part == 0) m_grab = a, m_grabSpacing = spacing();
                const double s = m_grabSpacing * (a - m_grab + 1);
                if (in.part != 0) m_s.o.spacing = std::clamp(s, m_field.farthest / 300, m_field.farthest * 0.98);
            }
        }
        if (in.part == 2) m_dragging = false;
        return reshape(ctx);
    }

    // ---- options

    Step option(CommandContext& ctx, const std::string& text)
    {
        const auto eq = text.find('=');
        const std::string key = text.substr(0, eq), value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        static const char* names[] = {"Output", "Spacing", "Count", "Smooth", "BandWidth", "Thickness", "Colors", "Height",
                                      "Profile", "KeepObject", "Edges", "Curves", "ClearStarts"};
        std::string n;
        for (const char* x : names)
            if (n.empty() && starts(x, key)) n = x;
        if (n.empty()) return cont(tr("Unknown input: \"%1\"", text));
        if (n == "Curves" || n == "ClearStarts") {
            if (m_stage == Stage::Select) return cont();
            if (n == "ClearStarts") {
                m_starts.starts.clear();
                return refield(ctx);
            }
            if (!m_shown.empty()) m_shown.clear();
            m_stage = Stage::Curves;
            return cont();
        }
        if (n == "Edges" || n == "KeepObject") {
            bool& b = n == "Edges" ? m_s.edges : m_s.keep;
            b = value.empty() ? !b : starts("Yes", value) || starts("On", value) || value == "1";
            return n == "Edges" ? changed(ctx, true) : changed(ctx, false);
        }
        if (value.empty()) {
            if (m_stage == Stage::Shape) m_pending = n, m_stage = Stage::Value;
            return cont();
        }
        EqualDistanceOptions& o = m_s.o;
        if (n == "Output") {
            if (starts("Lines", value)) o.output = EqualDistanceOutput::Lines;
            else if (starts("Strips", value)) o.output = EqualDistanceOutput::Strips;
            else if (starts("Relief", value)) o.output = EqualDistanceOutput::Relief;
            else return cont(tr("Type Lines, Strips or Relief."));
            return changed(ctx, false);
        }
        if (n == "Profile") {
            if (starts("Square", value)) o.profile = EqualDistanceProfile::Square;
            else if (starts("Round", value)) o.profile = EqualDistanceProfile::Round;
            else return cont(tr("Type Square or Round."));
            return changed(ctx, false);
        }
        const auto v = parseNumber(value);
        if (n == "Spacing" && lower(value) == "auto") {
            o.spacing = 0;
            return changed(ctx, false);
        }
        if (!v) return cont(tr("Type a number."));
        auto within = [&](double lo, double hi) { return *v >= lo && *v <= hi; };
        if (n == "Spacing") {
            if (!(*v > 0)) return cont(tr("The spacing must be more than 0."));
            if (!m_field.empty() && *v < m_field.farthest / 1000) return cont(tr("The spacing must be at least %1 here.", num(m_field.farthest / 1000)));
            o.spacing = *v;
        } else if (n == "Count") {
            if (!within(1, 1000)) return cont(tr("Type a number from %1 to %2.", "1", "1000"));
            o.count = int(std::lround(*v)), o.spacing = 0;
        } else if (n == "Smooth") {
            if (!within(0, 100)) return cont(tr("Type a number from %1 to %2.", "0", "100"));
            o.smooth = *v;
            return changed(ctx, true);
        } else if (n == "BandWidth") {
            if (!within(1, 100)) return cont(tr("Type a number from %1 to %2.", "1", "100"));
            (o.output == EqualDistanceOutput::Relief ? o.reliefWidth : o.stripWidth) = *v;
        } else if (n == "Thickness") {
            if (!(*v >= 0)) return cont(tr("The thickness cannot be below 0."));
            o.thickness = *v;
        } else if (n == "Colors") {
            if (!within(1, 12)) return cont(tr("Type a number from %1 to %2.", "1", "12"));
            o.colors = int(std::lround(*v));
        } else if (n == "Height") {
            if (*v == 0) return cont(tr("The height cannot be 0."));
            o.height = *v;
        }
        return changed(ctx, false);
    }

    Step changed(CommandContext& ctx, bool field)
    {
        if (m_stage == Stage::Select) return cont();
        return field ? refield(ctx) : reshape(ctx);
    }

    // ---- making it

    Step make(CommandContext& ctx)
    {
        if (m_field.empty()) return cont(tr("Click at least one start point on the object, or set Edges=Yes."));
        const EqualDistanceOptions& o = m_s.o;
        if (spacing() < m_field.farthest / 1000) return cont(tr("The spacing must be at least %1 here.", num(m_field.farthest / 1000)));
        struct Made {
            std::unique_ptr<ON_Geometry> g;
            std::string name;
            ON_Color color = ON_Color::UnsetColor;
        };
        std::vector<Made> made;
        if (o.output == EqualDistanceOutput::Lines) {
            const auto lines = equalDistanceLines(m_field, spacing());
            std::vector<std::unique_ptr<ON_Curve>> curves(lines.size());
            nodes::measure::parallelFor(lines.size(), 0, nullptr, [&](size_t i) { curves[i] = equalDistanceCurve(lines[i], m_base); });
            for (size_t i = 0; i < lines.size(); ++i)
                if (curves[i]) made.push_back({std::move(curves[i]), "Line " + std::to_string(lines[i].level)});
        } else if (o.output == EqualDistanceOutput::Strips) {
            for (auto& s : equalDistanceStrips(m_field, o))
                made.push_back({std::make_unique<ON_Mesh>(std::move(s.mesh)), "Strip " + std::to_string(s.band + 1), equalDistanceColor(s.band, o.colors)});
        } else if (ON_Mesh m = equalDistanceRelief(m_field, o); m.FaceCount() > 0) {
            made.push_back({std::make_unique<ON_Mesh>(std::move(m)), "Relief"});
        }
        if (made.empty()) return cont(tr("Nothing to make: the spacing is more than the farthest distance (%1).", num(m_field.farthest)));

        GenRecord r;
        r.command = kName;
        ON_CreateUuid(r.run);
        r.sources = {ctx.doc.find(m_sources[0])->uuid};
        r.values = {{"spacing", o.spacing},      {"count", double(o.count)},         {"smooth", o.smooth},
                    {"output", double(int(o.output))}, {"strip_width", o.stripWidth}, {"relief_width", o.reliefWidth},
                    {"thickness", o.thickness},  {"colors", double(o.colors)},       {"height", o.height},
                    {"profile", double(int(o.profile))}, {"edges", m_s.edges ? 1.0 : 0.0}, {"keep", m_s.keep ? 1.0 : 0.0}};
        r.points = m_starts.starts;
        // Edited after the lot was moved: a hidden copy of the object stands where the lot is now, to be edited on again.
        const bool moved = m_geometry != ctx.doc.find(m_sources[0])->geometry;
        if (moved) {
            const ObjectId copy = ctx.doc.add(*m_geometry, ctx.doc.find(m_sources[0])->layer);
            if (copy) {
                ctx.doc.setState(copy, true, false);
                r.sources = {ctx.doc.find(copy)->uuid};
            }
        }
        std::vector<ObjectId> ids;
        for (auto& x : made) {
            setGenRecord(*x.g, r);
            const ObjectId id = ctx.doc.add(*x.g, m_layer);
            if (!id) continue;
            ctx.doc.setObjectName(id, x.name);
            if (x.color != ON_Color::UnsetColor) ctx.doc.setObjectColor(id, x.color);
            ids.push_back(id);
        }
        if (ids.empty()) return {Step::State::Cancelled, {}, tr("Nothing could be made.")};
        if (ids.size() > 1) {
            const GroupRef g{ctx.doc.newGroupId(), ctx.doc.newGroupName()};
            for (ObjectId id : ids) ctx.doc.setGroups(id, {g});
        }
        for (ObjectId id : m_old) ctx.doc.remove(id);
        const bool keep = o.output == EqualDistanceOutput::Lines || m_s.keep;
        if (const Object* s = ctx.doc.find(m_sources[0]); s && !moved && s->hidden == keep) ctx.doc.setState(m_sources[0], !keep, s->locked);
        Settings kept = m_s;
        kept.o.spacing = 0, kept.o.height = 0, kept.o.thickness = 0;
        kept.edges = false;
        remembered() = kept;
        const std::string at = lengthText(ctx.doc, spacing());
        std::string msg = o.output == EqualDistanceOutput::Lines    ? tr("%1 equal-distance lines, %2 apart.", std::to_string(ids.size()), at)
                          : o.output == EqualDistanceOutput::Strips ? tr("%1 strips, %2 apart.", std::to_string(ids.size()), at)
                                                                    : tr("A relief with bands %1 apart.", at);
        if (ids.size() < made.size()) msg += " " + tr("%1 more could not be made: there are gaps there. Try a slightly different spacing.", std::to_string(made.size() - ids.size()));
        msg += " " + tr("Double-click it to edit it again.");
        return {Step::State::Done, {}, msg};
    }

    Settings m_s;
    std::vector<ObjectId> m_sources, m_old;
    std::shared_ptr<const ON_Geometry> m_geometry;
    int m_layer = -1;
    EqualDistanceStarts m_starts;
    EqualDistanceBase m_base;
    EqualDistanceField m_field;
    std::vector<Preview::Mesh> m_shown;
    std::vector<PreviewPolyline> m_lines;
    std::optional<ON_Line> m_handle;
    ON_Line m_axis;
    double m_grab = 0, m_grabSpacing = 0;
    bool m_dragging = false, m_hid = false;
    Stale m_stale = Fresh;
    Stage m_stage = Stage::Select;
    std::string m_pending;
};

}  // namespace

}  // namespace dn

DN_COMMAND("EqualDistance", dn::EqualDistanceCommand())
