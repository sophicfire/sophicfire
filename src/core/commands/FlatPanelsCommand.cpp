// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// FlatPanels (docs/commands/flat_panels.md): an object covered with flat panels of a few shapes, shown live while their size,
// how many shapes and the gap are changed; each panel an object of its own in its type's colour, with a list of the types
// beside the model. What it makes opens again with a double click (GenRecord). The model is in core/FlatPanels.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>

#include "core/Annotation.h"
#include "core/Command.h"
#include "core/FlatPanelFrame.h"
#include "core/FlatPanels.h"
#include "core/GenRecord.h"
#include "core/Meshing.h"
#include "core/PointInput.h"
#include "core/Tr.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn {

namespace {

constexpr const char* kName = "FlatPanels";
constexpr int kMostPanels = 6000;  // each is an object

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
// A length with as many places as the panels' size asks for.
std::string fine(double v, double size)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.*f", std::clamp(3 - int(std::floor(std::log10(std::max(size, 1e-9)))), 0, 6), v);
    return b;
}

struct Settings {
    FlatPanelOptions o;
    FlatFrameOptions f;
    bool byGap = false, list = true, keep = false;
};
// Kept while the program runs; not what goes with the object's size.
Settings& remembered()
{
    static Settings s;
    return s;
}

bool takes(const ON_Geometry* g) { return g && (ON_Brep::Cast(g) || ON_Surface::Cast(g) || ON_SubD::Cast(g)); }

// What was found, in a few lines.
std::string report(const FlatPanelResult& r, const char* between = "\n")
{
    const std::string n = std::to_string(r.panels.size()), k = std::to_string(r.types.size());
    std::string t = r.pieces.empty() ? tr("%1 panels of %2 shapes.", n, k)
                                     : tr("%1 panels of %2 shapes, and %3 edge pieces each of its own shape.", n, k, std::to_string(r.pieces.size()));
    if (r.joints) {
        t += between + tr("Gaps %1 to %2, most about %3.", fine(r.gapLeast, r.size), fine(r.gapMost, r.size), fine(r.gapMiddle, r.size));
        t += between + tr("Neighbours stand up to %1 above each other.", fine(r.stepMost, r.size));
        if (r.tight) t += between + tr("%1 of %2 joints are under the gap asked: allow more shapes, smaller panels or a smaller gap.", std::to_string(r.tight), std::to_string(r.joints));
    }
    if (r.leftOut) t += between + tr("%1 places are too small or too crooked for a panel.", std::to_string(r.leftOut));
    return t;
}

// The frame, strips and fixings, in a few lines.
std::string frameReport(const FlatFrameResult& f, const FlatFrameOptions& o, double s, const char* between = "\n")
{
    std::string t;
    auto line = [&](const std::string& x) { t += (t.empty() ? "" : between) + x; };
    const double near = 1e-4 * s;
    if (o.covers) {
        const std::string w = fine(f.coverWidth, s), least = fine(f.coverNeeds, s);
        if (!f.coverBare.empty()) line(tr("Cover strips %1 wide: NOT enough, %2 panel sides show (red). At least %3 is needed.", w, std::to_string(f.coverBare.size()), least));
        else if (f.coverWidth < f.coverNeeds - near) line(tr("Cover strips %1 wide: every joint is covered, but only just. %2 is advised.", w, least));
        else if (o.coverWidth > 0) line(tr("Cover strips %1 wide: every joint is covered. The least is %2.", w, least));
        else line(tr("Cover strips %1 wide (automatic, the least): every joint is covered.", w));
    }
    if (o.frame) {
        const std::string w = fine(f.frameWidth, s), least = fine(f.frameNeeds, s);
        if (!f.frameBare.empty()) line(tr("Frame %1 wide: NOT enough, %2 panel sides have nothing under them. At least %3 is needed.", w, std::to_string(f.frameBare.size()), least));
        else if (f.frameWidth < f.frameNeeds - near) line(tr("Frame %1 wide: under every panel, but only just. %2 is advised.", w, least));
        else if (o.frameWidth > 0) line(tr("Frame %1 wide: under every panel. The least is %2.", w, least));
        else line(tr("Frame %1 wide (automatic, the least): under every panel.", w));
    }
    if (f.leftOut) line(tr("%1 panels are too small for strips this wide: they go without.", std::to_string(f.leftOut)));
    if (f.pads + f.clips) line(tr("%1 pads and %2 clips.", std::to_string(f.pads), std::to_string(f.clips)));
    if (f.missing) line(tr("%1 pads or clips found no room.", std::to_string(f.missing)));
    return t;
}

class FlatPanelsCommand : public Command {
public:
    const char* name() const override { return kName; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_s = remembered();
        ObjectId again = 0;
        if (!args.empty() && std::all_of(args.begin(), args.end(), [](unsigned char c) { return std::isdigit(c); })) again = std::stoull(args);
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            const auto r = o && !again ? genRecordOf(*o->geometry) : std::nullopt;
            if (r && r->command == kName) again = id;
        }
        if (again) return reopen(ctx, again);
        return begin(ctx, cont());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_stage == Stage::Value) {
                m_stage = Stage::Shape;
                return cont();
            }
            return {Step::State::Cancelled, {}, {}};
        }
        if (m_stage == Stage::Select) {
            if (in.kind == Input::Kind::Text) return option(ctx, in.text);
            if (in.kind != Input::Kind::Enter) return cont();
            return begin(ctx, {Step::State::Cancelled, {}, tr("No surface, polysurface or SubD selected.")});
        }
        if (m_stage == Stage::Value) {
            m_stage = Stage::Shape;
            if (in.kind == Input::Kind::Text) return option(ctx, in.text.find('=') == std::string::npos ? m_pending + "=" + in.text : in.text);
            return cont();
        }
        if (in.kind == Input::Kind::Text) return option(ctx, in.text.find('=') == std::string::npos && parseNumber(in.text) ? "Size=" + in.text : in.text);
        if (in.kind == Input::Kind::Enter) {
            if (m_stale) work(ctx);
            return make(ctx);
        }
        return cont();
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_stage == Stage::Select) return pv;
        pv.meshes = m_shown;
        pv.shapes = m_lines;
        return pv;
    }

private:
    enum class Stage { Select, Shape, Value };

    Step cont(std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }
    bool one() const { return m_base.patches.size() == 1; }
    double size() const { return (m_s.o.u > 0 || m_s.o.v > 0) && m_result.size > 0 ? m_result.size : flatPanelSize(m_base, m_s.o); }

    std::vector<OptionState> options() const
    {
        using K = OptionState::Kind;
        const FlatPanelOptions& o = m_s.o;
        const bool known = !m_base.empty();
        std::vector<OptionState> out;
        out.push_back({"Size", known ? num(size()) : o.size > 0 ? num(o.size) : "Auto", {}, K::Number});
        if (!known || one()) {
            out.push_back({"UCount", known && m_result.u ? std::to_string(m_result.u) : o.u ? std::to_string(o.u) : "Auto", {}, K::Number});
            out.push_back({"VCount", known && m_result.v ? std::to_string(m_result.v) : o.v ? std::to_string(o.v) : "Auto", {}, K::Number});
        }
        out.push_back({"Types", std::to_string(o.types), {}, K::Number});
        out.push_back({"Gap", known ? num(flatPanelGap(m_base, o)) : o.gap >= 0 ? num(o.gap) : "Auto", {}, K::Number});
        out.push_back({"Thickness", num(o.thickness), {}, K::Number});
        const FlatFrameOptions& f = m_s.f;
        out.push_back({"Recommend", "", {}, K::Plain});
        if (!m_plans.empty()) out.push_back({"Plan", m_plan, {"Own", "Best", "FewestTypes", "NarrowestStrips"}, K::Choice});
        auto own = [&](double set, double made) { return set > 0 ? num(set) : known && made > 0 ? num(made) : std::string("Auto"); };
        out.push_back({"Frame", f.frame ? "Yes" : "No", {}, K::Toggle});
        if (f.frame) {
            out.push_back({"FrameWidth", own(f.frameWidth, m_made.frameWidth), {}, K::Number});
            out.push_back({"FrameDepth", own(f.frameDepth, m_made.frameDepth), {}, K::Number});
        }
        out.push_back({"CoverStrips", f.covers ? "Yes" : "No", {}, K::Toggle});
        if (f.covers) out.push_back({"StripWidth", own(f.coverWidth, m_made.coverWidth), {}, K::Number});
        if (f.covers) out.push_back({"Lining", f.lining ? "Yes" : "No", {}, K::Toggle});
        if (f.covers) out.push_back({"EdgeBand", f.edge ? "Yes" : "No", {}, K::Toggle});
        if (f.any()) out.push_back({"Standoff", own(f.standoff, m_made.standoff), {}, K::Number});
        if (f.any() && (f.frameWidth > 0 || f.coverWidth > 0 || f.frameDepth > 0 || f.standoff > 0)) out.push_back({"AutoWidths", "", {}, K::Plain});
        if (f.frame) out.push_back({"Fixings", f.fixings ? "Yes" : "No", {}, K::Toggle});
        out.push_back({"ColorBy", m_s.byGap ? "Gap" : "Type", {"Type", "Gap"}, K::Choice});
        out.push_back({"List", m_s.list ? "Yes" : "No", {}, K::Toggle});
        out.push_back({"KeepObject", m_s.keep ? "Yes" : "No", {}, K::Toggle});
        return out;
    }

    std::shared_ptr<const PanelSpec> panel() const
    {
        using R = PanelSpec::Row;
        auto p = std::make_shared<PanelSpec>();
        FlatPanelOptions plain;
        const double s = flatPanelSize(m_base, plain);
        const int dec = std::clamp(2 - int(std::floor(std::log10(std::max(s, 1e-9)))), 0, 6);
        p->command = kName;
        p->title = QT_TRANSLATE_NOOP("DNURBS", "Flat Panels");
        p->icon = ":/assets/icons/surface.flat_panels.svg";
        p->about = QT_TRANSLATE_NOOP("DNURBS", "Covers an object with flat panels of a few shapes, with gaps between them, coloured by type, and a list of the panels.");
        if (m_stage == Stage::Select) {
            p->step = QT_TRANSLATE_NOOP("DNURBS", "Step 1 of 2: click a surface, polysurface or SubD in a view, then press Continue (or Enter).");
            p->done = QT_TRANSLATE_NOOP("DNURBS", "Continue");
        }
        p->rows = {
            {R::Kind::Slider, "Size", QT_TRANSLATE_NOOP("DNURBS", "Panel size"), QT_TRANSLATE_NOOP("DNURBS", "About how long a panel's side is"), s / 3, 4 * s, s / 1000, 1e9, dec},
            {R::Kind::Slider, "UCount", QT_TRANSLATE_NOOP("DNURBS", "Panels in U"), QT_TRANSLATE_NOOP("DNURBS", "How many panels one way across the surface"), 1, 80, 1, 2000, 0},
            {R::Kind::Slider, "VCount", QT_TRANSLATE_NOOP("DNURBS", "Panels in V"), QT_TRANSLATE_NOOP("DNURBS", "How many panels the other way"), 1, 80, 1, 2000, 0},
            {R::Kind::Slider, "Types", QT_TRANSLATE_NOOP("DNURBS", "Panel types"), QT_TRANSLATE_NOOP("DNURBS", "How many different shapes at most. Fewer: cheaper to make, the gaps less even"), 1, 64, 1, 500, 0},
            {R::Kind::Slider, "Gap", QT_TRANSLATE_NOOP("DNURBS", "Smallest gap"), QT_TRANSLATE_NOOP("DNURBS", "No joint between panels should be narrower than this"), 0, size() / 5, 0, 1e9, dec + 1},
            {R::Kind::Slider, "Thickness", QT_TRANSLATE_NOOP("DNURBS", "Thickness"), QT_TRANSLATE_NOOP("DNURBS", "0: sheets. Above 0: solids this thick, behind their face"), 0, size() / 5, 0, 1e9, dec + 1},
{R::Kind::Button, "Recommend", QT_TRANSLATE_NOOP("DNURBS", "Recommend types and size..."), QT_TRANSLATE_NOOP("DNURBS", "Tries about thirty numbers of types and sizes and offers the best, the one with the fewest types, and the one with the narrowest strips")},
            {R::Kind::Choice, "Plan", QT_TRANSLATE_NOOP("DNURBS", "Recommended"), QT_TRANSLATE_NOOP("DNURBS", "Own: as you set it yourself"), 0, 0, 0, 0, 0, {"Own", "Best", "FewestTypes", "NarrowestStrips"}, {"My own", "Best balance", "Fewest types", "Narrowest strips"}},
            {R::Kind::Toggle, "Frame", QT_TRANSLATE_NOOP("DNURBS", "Frame under the joints"), QT_TRANSLATE_NOOP("DNURBS", "A frame of one width behind the panels, along every joint")},
            {R::Kind::Slider, "FrameWidth", QT_TRANSLATE_NOOP("DNURBS", "Width"), QT_TRANSLATE_NOOP("DNURBS", "The least that still reaches under every panel, until you set it; 0 works it out again"), 0, s / 2, 0, 1e9, dec + 1},
            {R::Kind::Slider, "FrameDepth", QT_TRANSLATE_NOOP("DNURBS", "Depth"), QT_TRANSLATE_NOOP("DNURBS", "How deep the frame is; 0 works it out again"), 0, s / 2, 0, 1e9, dec + 1},
            {R::Kind::Toggle, "CoverStrips", QT_TRANSLATE_NOOP("DNURBS", "Cover strips"), QT_TRANSLATE_NOOP("DNURBS", "Strips of one width over the joints, in front of the panels")},
            {R::Kind::Slider, "StripWidth", QT_TRANSLATE_NOOP("DNURBS", "Width"), QT_TRANSLATE_NOOP("DNURBS", "The least that still reaches over every panel, until you set it; 0 works it out again"), 0, s / 2, 0, 1e9, dec + 1},
            {R::Kind::Toggle, "Lining", QT_TRANSLATE_NOOP("DNURBS", "Lining round the openings"), QT_TRANSLATE_NOOP("DNURBS", "The strips turned down round every opening, to the face of the panel: nothing is seen between them from the side")},
            {R::Kind::Toggle, "EdgeBand", QT_TRANSLATE_NOOP("DNURBS", "Close the outer edge"), QT_TRANSLATE_NOOP("DNURBS", "A thin wall along the open edges of the object, from the strips to the frame")},
            {R::Kind::Slider, "Standoff", QT_TRANSLATE_NOOP("DNURBS", "Off the panels"), QT_TRANSLATE_NOOP("DNURBS", "How far the frame and the strips stand off the panels; 0 works it out again"), 0, s / 5, 0, 1e9, dec + 1},
            {R::Kind::Button, "AutoWidths", QT_TRANSLATE_NOOP("DNURBS", "Automatic widths"), QT_TRANSLATE_NOOP("DNURBS", "The frame and strips again at the least widths that cover every joint; they then follow the panels")},
            {R::Kind::Toggle, "Fixings", QT_TRANSLATE_NOOP("DNURBS", "Pads and clips"), QT_TRANSLATE_NOOP("DNURBS", "A pad behind each side of a panel, down to the frame; a clip through each joint, from the strip to the frame")},
            {R::Kind::Choice, "ColorBy", QT_TRANSLATE_NOOP("DNURBS", "Color by"), QT_TRANSLATE_NOOP("DNURBS", "Type: each shape its own color. Gap: pale where the joints are as asked, darker blue the wider they get, red where one is too narrow"), 0, 0, 0, 0, 0, {"Type", "Gap"}},
            {R::Kind::Toggle, "List", QT_TRANSLATE_NOOP("DNURBS", "Panel list beside the model"), QT_TRANSLATE_NOOP("DNURBS", "Each shape drawn flat at its true size, with its number, how many and its sides")},
            {R::Kind::Toggle, "KeepObject", QT_TRANSLATE_NOOP("DNURBS", "Keep the object shown"), QT_TRANSLATE_NOOP("DNURBS", "Otherwise it is hidden once the panels are made")},
        };
        std::string plans;
        for (const FlatPanelPlan& x : m_plans) {
            const char* title = x.name == "Best" ? "Best balance" : x.name == "FewestTypes" ? "Fewest types" : "Narrowest strips";
            plans += "\n" + tr("%1: %2 types, %3 panels of %4, strips %5, frame %6", tr(title), std::to_string(x.types), std::to_string(x.panels), fine(x.size, x.size), fine(x.coverWidth, x.size), fine(x.frameWidth, x.size)) +
                     (x.passes ? "" : " " + tr("(%1 joints still too narrow)", std::to_string(x.tight)));
        }
        if (!plans.empty()) plans = "\n\n" + tr("%1 were tried.", std::to_string(m_tried)) + plans;
        const std::string more = m_result.error.empty() ? frameReport(m_made, m_s.f, m_result.size) : std::string();
        p->hint = (m_result.error.empty() ? report(m_result) : m_result.error) + (more.empty() ? "" : "\n" + more) + plans + "\n\n" + tr("Enter or Done makes the panels, Esc cancels.");
        if (m_stage == Stage::Select) p->hint = QT_TRANSLATE_NOOP("DNURBS", "Esc cancels.");
        return p;
    }

    Prompt prompt() const
    {
        Prompt p;
        if (m_stage == Stage::Select) {
            p.text = tr("Select a surface, polysurface or SubD to cover with flat panels. Press Enter when done");
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectSubD;
            p.options = options();
            p.panel = panel();
            return p;
        }
        if (m_stage == Stage::Value) {
            p.text = m_pending;
            return p;
        }
        p.text = tr("Panel size, types and gap. Press Enter to make the panels");
        p.options = options();
        p.panel = panel();
        return p;
    }

    // ---- starting

    Step begin(CommandContext& ctx, Step none)
    {
        std::vector<ObjectId> ids;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && takes(o->geometry.get())) ids.push_back(id);
        if (ids.empty()) return none;
        if (ids.size() > 1) return {Step::State::Cancelled, {}, tr("One object at a time (join surfaces first to cover them together).")};
        m_source = ids[0];
        m_geometry = ctx.doc.find(m_source)->geometry;
        m_layer = ctx.doc.find(m_source)->layer;
        ctx.doc.clearSelection();
        return open(ctx);
    }

    Step reopen(CommandContext& ctx, ObjectId id)
    {
        const Object* o = ctx.doc.find(id);
        const auto r = o ? genRecordOf(*o->geometry) : std::nullopt;
        if (!r || r->command != kName) return {Step::State::Cancelled, {}, tr("That object was not made by FlatPanels.")};
        const Object* src = r->sources.empty() ? nullptr : ctx.doc.findUuid(r->sources[0]);
        if (!src || !takes(src->geometry.get()))
            return {Step::State::Cancelled, {}, tr("The object it was made on is no longer in the model, so it cannot be edited again.")};
        m_source = src->id;
        m_layer = o->layer;
        m_geometry = src->geometry;
        if (!r->moved.IsIdentity(1e-12)) {
            std::shared_ptr<ON_Geometry> g(src->geometry->Duplicate());
            if (g && g->Transform(r->moved)) m_geometry = g;
        }
        FlatPanelOptions& e = m_s.o;
        e.size = r->value("size"), e.u = int(r->value("u")), e.v = int(r->value("v"));
        e.types = int(r->value("types", 8)), e.gap = r->value("gap", -1), e.thickness = r->value("thickness");
        FlatFrameOptions& f = m_s.f;
        f.frame = r->value("frame") > 0, f.covers = r->value("covers") > 0, f.fixings = r->value("fixings") > 0, f.lining = r->value("lining") > 0, f.edge = r->value("edge") > 0;
        f.frameWidth = r->value("frame_width"), f.coverWidth = r->value("cover_width"), f.frameDepth = r->value("frame_depth"), f.standoff = r->value("standoff");
        m_s.byGap = r->value("by_gap") > 0, m_s.list = r->value("list") > 0, m_s.keep = r->value("keep") > 0;
        m_old = genRunOf(ctx.doc, id);
        ctx.doc.clearSelection();
        for (ObjectId x : m_old) ctx.doc.setState(x, true, false);  // their preview takes their place
        return open(ctx);
    }

    Step open(CommandContext& ctx)
    {
        std::string why;
        m_base = flatPanelBase(m_geometry, ctx.doc.absoluteTolerance(), &why);
        if (m_base.empty()) return {Step::State::Cancelled, {}, why};
        m_s.o.maxPanels = kMostPanels;
        m_stage = Stage::Shape;
        if (const Object* o = ctx.doc.find(m_source); o && !o->hidden) ctx.doc.setState(m_source, true, o->locked);
        return changed(ctx);
    }

    // ---- working it out

    Step changed(CommandContext& ctx)
    {
        if (m_stage == Stage::Select) return cont();
        m_stale = true;
        if (!ctx.optionsWaiting && ctx.lineWordsLeft <= 0) work(ctx);
        return cont();
    }

    void work(CommandContext&)
    {
        m_stale = false;
        m_result = flatPanels(m_base, m_s.o);
        framed();
    }
    void framed()
    {
        m_made = m_result.error.empty() ? flatFrame(m_result, m_s.o, m_s.f) : FlatFrameResult();
        show();
    }
    static ON_Color frameColor() { return ON_Color(84, 96, 106); }
    static ON_Color coverColor() { return ON_Color(206, 184, 148); }
    static ON_Color fixingColor() { return ON_Color(150, 108, 78); }

    ON_Color colorOf(const FlatPanel& p) const { return m_s.byGap ? flatPanelGapColor(p, m_result) : flatPanelTypeColor(p.type); }
    static ON_Color edgeColor() { return ON_Color(226, 222, 210); }

    void show()
    {
        m_shown.clear();
        m_lines.clear();
        const double t = m_s.o.thickness;
        std::map<unsigned, std::shared_ptr<DisplayMesh>> by;
        auto meshOf = [&](const ON_Color& c) -> DisplayMesh& {
            auto& m = by[unsigned(c)];
            if (!m) m = std::make_shared<DisplayMesh>();
            return *m;
        };
        // A flat outline's face and, for a solid, its back and sides.
        auto add = [&](DisplayMesh& m, const std::vector<std::vector<ON_3dPoint>>& loops, const ON_3dVector& n, const std::vector<ON_3dPoint>& pts, const std::vector<std::array<int, 3>>& tris) {
            const int at = int(m.vertices.size()), k = int(pts.size());
            for (const auto& p : pts) m.vertices.push_back(p), m.normals.push_back(n);
            for (const auto& f : tris) m.faces.push_back({at + f[0], at + f[1], at + f[2], at + f[2]});
            if (t > 0) {
                for (const auto& p : pts) m.vertices.push_back(p - t * n), m.normals.push_back(-n);
                for (const auto& f : tris) m.faces.push_back({at + k + f[2], at + k + f[1], at + k + f[0], at + k + f[0]});
            }
            for (const auto& l : loops)
                for (size_t i = 0; i < l.size(); ++i) {
                    const ON_3dPoint &a = l[i], &b = l[(i + 1) % l.size()];
                    if (!(t > 0)) break;
                    ON_3dVector side = ON_CrossProduct(b - a, n);
                    side.Unitize();
                    const int v = int(m.vertices.size());
                    for (const ON_3dPoint& q : {a - t * n, b - t * n, b, a}) m.vertices.push_back(q), m.normals.push_back(side);
                    m.faces.push_back({v, v + 1, v + 2, v + 3});
                }
            if (m_result.panels.size() < 4000)
                for (auto l : loops) l.push_back(l.front()), m_lines.push_back(std::move(l));
        };
        for (const FlatPanel& p : m_result.panels) {
            const std::vector<ON_3dPoint> q(p.corner.begin(), p.corner.end());
            add(meshOf(colorOf(p)), {q}, p.normal, q, {{0, 1, 2}, {0, 2, 3}});
        }
        for (const FlatPanelEdgePiece& p : m_result.pieces) {
            std::vector<ON_2dPoint> flat;
            const auto tris = triangulatePolygon(p.loops[0], {p.loops.begin() + 1, p.loops.end()}, flat);
            std::vector<ON_3dPoint> pts;
            for (const auto& q : flat) pts.push_back(p.plane.PointAt(q.x, q.y));
            std::vector<std::vector<ON_3dPoint>> loops;
            for (const auto& l : p.loops) {
                loops.emplace_back();
                for (const auto& q : l) loops.back().push_back(p.plane.PointAt(q.x, q.y));
            }
            add(meshOf(edgeColor()), loops, p.plane.zaxis, pts, tris);
        }
        for (const auto& [c, m] : by) m_shown.push_back({m, ON_Color(c)});
        for (const auto& [m, c] : {std::pair(m_made.frame, frameColor()), std::pair(m_made.covers, coverColor()), std::pair(m_made.fixings, fixingColor())})
            if (m) m_shown.push_back({std::make_shared<DisplayMesh>(displayOf(*m)), c});
        // Panel sides in sight (or with no frame under them): a red line along each, on both faces.
        auto red = std::make_shared<DisplayMesh>();
        for (const auto& sides : {m_made.coverBare, m_made.frameBare})
            for (const auto& b : sides) {
                const FlatPanel& p = m_result.panels[size_t(b.panel)];
                const ON_3dPoint &a = p.corner[size_t(b.side)], &c = p.corner[size_t(b.side + 1) % 4];
                ON_3dVector in = ON_CrossProduct(p.normal, c - a);
                in.Unitize();
                const double w = 0.04 * m_result.size, up = 1.8 * m_made.standoff;  // above the strip, to be seen
                for (const auto& [h, n] : {std::pair(up, p.normal), std::pair(-t - up, -p.normal)}) {
                    const int v = int(red->vertices.size());
                    for (const ON_3dPoint& q : {a - w * in, c - w * in, c + w * in, a + w * in}) red->vertices.push_back(q + h * p.normal), red->normals.push_back(n);
                    if (h > 0) red->faces.push_back({v, v + 1, v + 2, v + 3});
                    else red->faces.push_back({v + 3, v + 2, v + 1, v});
                }
            }
        if (m_made.covers || m_made.frame)
            if (!red->faces.empty()) m_shown.push_back({red, ON_Color(224, 36, 36)});
    }

    // ---- options

    Step option(CommandContext& ctx, const std::string& text)
    {
        const auto eq = text.find('=');
        const std::string key = text.substr(0, eq), value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        static const char* names[] = {"Size", "UCount", "VCount", "Types", "Gap", "Thickness", "ColorBy", "List", "KeepObject", "Recommend", "Plan", "FrameWidth", "FrameDepth", "AutoWidths", "Frame", "CoverStrips", "StripWidth", "Lining", "EdgeBand", "Standoff", "Fixings"};
        std::string n;
        for (const char* x : names)
            if (n.empty() && lower(x) == lower(key)) n = x;
        for (const char* x : names)
            if (n.empty() && starts(x, key)) n = x;
        if (n.empty()) return cont(tr("Unknown input: \"%1\"", text));
        if (n == "List" || n == "KeepObject") {
            bool& b = n == "List" ? m_s.list : m_s.keep;
            b = value.empty() ? !b : starts("Yes", value) || starts("On", value) || value == "1";
            return cont();
        }
        if (n == "Frame" || n == "CoverStrips" || n == "Fixings" || n == "Lining" || n == "EdgeBand") {
            bool& b = n == "EdgeBand" ? m_s.f.edge : n == "Lining" ? m_s.f.lining : n == "Frame" ? m_s.f.frame : n == "Fixings" ? m_s.f.fixings : m_s.f.covers;
            b = value.empty() ? !b : starts("Yes", value) || starts("On", value) || value == "1";
            if (m_stage == Stage::Shape && !m_stale) framed();
            return cont();
        }
        if (n == "AutoWidths") {
            m_s.f.frameWidth = m_s.f.coverWidth = m_s.f.frameDepth = m_s.f.standoff = 0;
            if (m_stage == Stage::Shape && !m_stale) framed();
            return cont();
        }
        if (n == "Recommend") {
            if (m_stage != Stage::Shape) return cont();
            if (m_stale) work(ctx);
            m_plans = flatPanelPlans(m_base, m_s.o, flatPanelGap(m_base, m_s.o), m_s.f, &m_tried);
            if (m_plans.empty()) return cont(tr("Nothing could be made."));
            return plan(ctx, "Best");
        }
        if (n == "Plan") {
            if (m_plans.empty()) return cont(tr("Choose Recommend first."));
            return plan(ctx, value);
        }
        if (n == "ColorBy" && (value.empty() || starts("Type", value) || starts("Gap", value))) {
            m_s.byGap = value.empty() ? !m_s.byGap : starts("Gap", value);
            if (m_stage == Stage::Shape && !m_stale) show();
            return cont();
        }
        if (n == "ColorBy") return cont(tr("Type Type or Gap."));
        if (value.empty()) {
            if (m_stage == Stage::Shape) m_pending = n, m_stage = Stage::Value;
            return cont();
        }
        FlatPanelOptions& o = m_s.o;
        const bool automatic = lower(value) == "auto";
        const auto v = automatic ? std::optional<double>(0) : parseNumber(value);
        if (!v) return cont(tr("Type a number."));
        if (n == "FrameWidth" || n == "FrameDepth" || n == "StripWidth" || n == "Standoff") {
            if (!(*v >= 0)) return cont(tr("Type a number from 0."));
            FlatFrameOptions& f = m_s.f;
            (n == "FrameWidth" ? f.frameWidth : n == "FrameDepth" ? f.frameDepth : n == "Standoff" ? f.standoff : f.coverWidth) = *v;
            if (m_stage == Stage::Shape && !m_stale) framed();
            return cont();
        }
        if (n != "Thickness") m_plan = "Own";
        if (n == "Gap") m_plans.clear();  // they were for the other gap
        if (n == "Size") {
            if (!automatic && !(*v > 0)) return cont(tr("The size must be more than 0."));
            o.size = *v, o.u = o.v = 0;
        } else if (n == "UCount" || n == "VCount") {
            if (!automatic && !(*v >= 1 && *v <= 2000)) return cont(tr("Type a number from %1 to %2.", "1", "2000"));
            if (!m_base.empty() && !one()) return cont(tr("UCount and VCount are for a single surface: give a Size for this object."));
            // The other way keeps the count it shows.
            if (m_result.u > 0) o.u = m_result.u, o.v = m_result.v;
            (n == "UCount" ? o.u : o.v) = int(std::lround(*v));
        } else if (n == "Types") {
            if (!(*v >= 1 && *v <= 500)) return cont(tr("Type a number from %1 to %2.", "1", "500"));
            o.types = int(std::lround(*v));
        } else if (n == "Gap") {
            if (!(*v >= 0)) return cont(tr("The gap cannot be below 0."));
            o.gap = automatic ? -1 : *v;
        } else {
            if (!(*v >= 0)) return cont(tr("The thickness cannot be below 0."));
            o.thickness = *v;
            if (m_stage == Stage::Shape && !m_stale) return framed(), cont();
        }
        return changed(ctx);
    }

    Step plan(CommandContext& ctx, const std::string& name)
    {
        if (starts("Own", name)) return m_plan = "Own", cont();
        for (const FlatPanelPlan& x : m_plans)
            if (starts(x.name, name)) {
                // The gap stays what it was, whatever the size; a single surface at this size keeps its counts.
                m_s.o.gap = flatPanelGap(m_base, m_s.o);
                m_s.o.types = x.types;
                if (std::abs(x.size - m_result.size) > 1e-6 * x.size) m_s.o.size = x.size, m_s.o.u = m_s.o.v = 0;
                m_s.f.frameWidth = m_s.f.coverWidth = 0;  // the plan's widths are the least for it
                m_plan = x.name;
                return changed(ctx);
            }
        return cont(tr("Unknown input: \"%1\"", name));
    }

    // ---- making it

    struct Made {
        std::unique_ptr<ON_Geometry> g;
        std::string name;
        ON_Color color = ON_Color::UnsetColor;
        std::vector<std::pair<std::string, std::string>> notes = {};
    };

    // The list: each shape flat at its true size in rows beside the object, its number, count and sides under it.
    void list(std::vector<Made>& out) const
    {
        const double s = m_result.size, h = 0.15 * s;
        ON_BoundingBox box = m_geometry->BoundingBox();
        double w = 0, d = 0;
        for (const auto& t : m_result.types)
            for (const auto& q : t.outline) w = std::max(w, 2 * std::abs(q.x)), d = std::max(d, 2 * std::abs(q.y));
        const int across = std::clamp(int(std::ceil(std::sqrt(double(m_result.types.size())))), 4, 12);
        const double cell = std::max(w, 10 * h), stepX = cell + 0.35 * s, stepY = d + 8 * h + 0.35 * s;
        const ON_3dPoint top(box.m_max.x + 1.5 * s, box.m_max.y, box.m_min.z);
        auto text = [&](const std::string& words, const ON_3dPoint& at, double height, const std::string& name) {
            ON_Plane p = ON_Plane::World_xy;
            p.SetOrigin(at);
            if (auto t = makeText(words, p, height)) out.push_back({std::move(t), name});
        };
        text(report(m_result) + (m_s.f.any() ? "\n" + frameReport(m_made, m_s.f, s) : ""), top + ON_3dVector(0, 12 * h, 0), 1.5 * h, "Panel list");
        for (size_t i = 0; i < m_result.types.size(); ++i) {
            const FlatPanelType& t = m_result.types[i];
            const ON_3dPoint mid = top + ON_3dVector((double(int(i) % across) + 0.5) * stepX, -double(int(i) / across) * stepY - 0.5 * d, 0);
            ON_3dPointArray p;
            for (size_t k = 0; k < 5; ++k) p.Append(mid + ON_3dVector(t.outline[k % 4].x, t.outline[k % 4].y, 0));
            const std::string name = flatPanelTypeName(int(i));
            out.push_back({std::make_unique<ON_PolylineCurve>(p), "List " + name, flatPanelTypeColor(int(i))});
            // Its number and count, then its sides in turn, two a line.
            const double left = -0.5 * cell, under = -0.5 * d;
            text(name + " x " + std::to_string(t.count), mid + ON_3dVector(left, under - 2.2 * h, 0), 1.5 * h, "List " + name);
            text(fine(t.side[0], s) + " / " + fine(t.side[1], s) + "\n" + fine(t.side[2], s) + " / " + fine(t.side[3], s), mid + ON_3dVector(left, under - 5.8 * h, 0), h, "List " + name);
        }
    }

    Step make(CommandContext& ctx)
    {
        if (!m_result.error.empty()) return cont(m_result.error);
        const double tol = ctx.doc.absoluteTolerance();
        std::vector<Made> panels, sheet;
        std::vector<int> number(m_result.types.size(), 0);
        for (const FlatPanel& p : m_result.panels)
            if (auto b = flatPanelBrep(p, m_s.o.thickness)) {
                const std::string type = flatPanelTypeName(p.type);
                panels.push_back({std::move(b), type + "-" + std::to_string(++number[size_t(p.type)]), colorOf(p),
                                  {{"panel.type", type}, {"panel.gap_min", fine(p.gapLeast, m_result.size)}, {"panel.gap_max", fine(p.gapMost, m_result.size)},
                                   {"panel.step", fine(p.step, m_result.size)}}});
            }
        int edge = 0;
        for (const FlatPanelEdgePiece& p : m_result.pieces)
            if (auto b = flatPanelBrep(p, m_s.o.thickness, tol)) panels.push_back({std::move(b), "Edge-" + std::to_string(++edge), edgeColor(), {{"panel.type", "Edge"}}});
        if (panels.empty()) return cont(tr("Nothing could be made."));
        for (const auto& [m, name, c] : {std::tuple(m_made.frame, "Frame", frameColor()), std::tuple(m_made.covers, "Cover strips", coverColor()), std::tuple(m_made.fixings, "Fixings", fixingColor())})
            if (m) panels.push_back({std::make_unique<ON_Mesh>(*m), name, c});
        if (m_s.list) list(sheet);

        const FlatPanelOptions& o = m_s.o;
        GenRecord r;
        r.command = kName;
        ON_CreateUuid(r.run);
        r.sources = {ctx.doc.find(m_source)->uuid};
        r.values = {{"size", o.size},   {"u", double(o.u)},       {"v", double(o.v)},           {"types", double(o.types)}, {"gap", o.gap},
                    {"thickness", o.thickness}, {"by_gap", m_s.byGap ? 1.0 : 0.0}, {"list", m_s.list ? 1.0 : 0.0}, {"keep", m_s.keep ? 1.0 : 0.0},
                    {"frame", m_s.f.frame ? 1.0 : 0.0}, {"covers", m_s.f.covers ? 1.0 : 0.0}, {"fixings", m_s.f.fixings ? 1.0 : 0.0}, {"lining", m_s.f.lining ? 1.0 : 0.0}, {"edge", m_s.f.edge ? 1.0 : 0.0}, {"frame_width", m_s.f.frameWidth},
                    {"cover_width", m_s.f.coverWidth}, {"frame_depth", m_s.f.frameDepth}, {"standoff", m_s.f.standoff}};
        // Edited after the lot was moved: a hidden copy of the object stands where the lot is now, to be edited on again.
        const bool moved = m_geometry != ctx.doc.find(m_source)->geometry;
        if (moved)
            if (const ObjectId copy = ctx.doc.add(*m_geometry, ctx.doc.find(m_source)->layer)) {
                ctx.doc.setState(copy, true, false);
                r.sources = {ctx.doc.find(copy)->uuid};
            }
        size_t count = 0;
        for (auto* lot : {&panels, &sheet}) {
            std::vector<ObjectId> ids;
            for (Made& x : *lot) {
                setGenRecord(*x.g, r);
                const ObjectId id = ctx.doc.add(*x.g, m_layer);
                if (!id) continue;
                ctx.doc.setObjectName(id, x.name);
                if (x.color != ON_Color::UnsetColor) ctx.doc.setObjectColor(id, x.color);
                if (!x.notes.empty()) ctx.doc.setObjectUserStrings(id, std::move(x.notes));
                ids.push_back(id);
            }
            if (lot == &panels) count = ids.size();
            if (ids.size() > 1) {
                const GroupRef g{ctx.doc.newGroupId(), ctx.doc.newGroupName()};
                for (ObjectId id : ids) ctx.doc.setGroups(id, {g});
            }
        }
        if (!count) return {Step::State::Cancelled, {}, tr("Nothing could be made.")};
        for (ObjectId id : m_old) ctx.doc.remove(id);
        if (const Object* s = ctx.doc.find(m_source); s && !moved && s->hidden == m_s.keep) ctx.doc.setState(m_source, !m_s.keep, s->locked);
        Settings kept = m_s;
        kept.o = FlatPanelOptions();
        kept.o.types = m_s.o.types;
        kept.f = FlatFrameOptions();  // the sizes went with this object
        kept.f.frame = m_s.f.frame, kept.f.covers = m_s.f.covers, kept.f.fixings = m_s.f.fixings, kept.f.lining = m_s.f.lining, kept.f.edge = m_s.f.edge;
        remembered() = kept;
        return {Step::State::Done, {}, report(m_result, " ") + " " + (m_s.f.any() ? frameReport(m_made, m_s.f, m_result.size, " ") + " " : "") + tr("Double-click it to edit it again.")};
    }

    Settings m_s;
    ObjectId m_source = 0;
    std::vector<ObjectId> m_old;
    std::shared_ptr<const ON_Geometry> m_geometry;
    int m_layer = -1;
    FlatPanelBase m_base;
    FlatPanelResult m_result;
    FlatFrameResult m_made;
    std::vector<FlatPanelPlan> m_plans;
    int m_tried = 0;
    std::string m_plan = "Own";
    std::vector<Preview::Mesh> m_shown;
    std::vector<PreviewPolyline> m_lines;
    bool m_stale = false;
    Stage m_stage = Stage::Select;
    std::string m_pending;
};

}  // namespace

}  // namespace dn

DN_COMMAND("FlatPanels", dn::FlatPanelsCommand())
