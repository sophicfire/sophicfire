// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ClippingDrawings, EditClippingDrawings, UpdateClippingDrawings, ExportClippingDrawings, ExportClippingSectionInfo,
// LinetypeDisplay (docs/commands/clipping_drawings.md).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <optional>

#include "core/ClippingDrawing.h"
#include "core/ClippingPlane.h"
#include "core/Command.h"
#include "core/PointInput.h"
#include "core/Tr.h"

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

std::string unquoted(std::string s)
{
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    if (!s.empty() && s[0] == '~')
        if (const char* home = std::getenv("HOME")) s = home + s.substr(1);
    return s;
}

std::string desktopFile(const std::string& name)
{
    const char* home = std::getenv("HOME");  // i18n: not shown
    return std::string(home ? home : ".") + "/Desktop/" + name;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::vector<ObjectId> planesIn(const CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    std::vector<ObjectId> out;
    for (ObjectId id : ids)
        if (const Object* o = ctx.doc.find(id); o && o->geometry && isClippingPlane(*o->geometry)) out.push_back(id);
    return out;
}

// The drawings the selected objects belong to (each once).
std::vector<ClippingDrawingInfo> drawingsIn(const CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    std::vector<ClippingDrawingInfo> out;
    for (ObjectId id : ids) {
        ClippingDrawingInfo d = clippingDrawingOf(ctx.doc, id);
        if (d.members.empty()) continue;
        if (std::none_of(out.begin(), out.end(), [&](const ClippingDrawingInfo& e) { return e.id == d.id; })) out.push_back(std::move(d));
    }
    return out;
}

std::string drawingName(const CommandContext& ctx, const ClippingDrawingInfo& d)
{
    if (const Object* p = ctx.doc.findUuid(d.source)) return clippingPlaneName(ctx.doc, p->id);
    if (d.layer >= 0 && d.layer < int(ctx.doc.layers().size())) return ctx.doc.layers()[size_t(d.layer)].name;
    return "ClippingDrawing";
}

// The options on the command line: shown, and typed (a name toggles or asks; "Name=Value" sets).
struct DrawingOptionsUi {
    ClippingDrawingOptions o;
    std::string asking;
    std::vector<OptionState> shown() const
    {
        return {{"Projected", o.projected ? "Yes" : "No"},
                {"Depth", o.depth > 0 ? number(o.depth) : "Unlimited"},
                {"Fill", o.fill ? "Yes" : "No"},
                {"Place", o.place == DrawingPlace::Flat ? "Flat" : "InPlace"},
                {"SectionWeight", number(o.sectionWeight)},
                {"ProjectedWeight", number(o.projectedWeight)}};
    }
    std::string askText() const
    {
        if (asking == "Depth") return tr("How far behind the plane to look (0 or Unlimited: all the way) <%1>", o.depth > 0 ? number(o.depth) : "Unlimited");
        if (asking == "SectionWeight") return tr("Print width of the section lines in mm <%1>", number(o.sectionWeight));
        return tr("Print width of the lines behind in mm <%1>", number(o.projectedWeight));
    }
    static bool yes(const std::string& v, bool& out)
    {
        if (isOption(v, "Yes") || v == "1" || isOption(v, "On", 2)) return out = true, true;
        if (isOption(v, "No") || v == "0" || isOption(v, "Off", 2)) return out = false, true;
        return false;
    }
    // Sets a value (the one asked for, or a typed Name=Value); false with `why`.
    bool set(const std::string& what, const std::string& v, std::string& why)
    {
        if (what == "Projected") return yes(v, o.projected) || (why = tr("Type Yes or No."), false);
        if (what == "Fill") return yes(v, o.fill) || (why = tr("Type Yes or No."), false);
        if (what == "Place") {
            if (isOption(v, "Flat")) return o.place = DrawingPlace::Flat, true;
            if (isOption(v, "InPlace")) return o.place = DrawingPlace::InPlace, true;
            return why = tr("Type Flat or InPlace."), false;
        }
        if (what == "Depth") {
            if (isOption(v, "Unlimited")) return o.depth = 0, true;
            const auto d = parseNumber(v);
            if (!d || *d < 0) return why = tr("The depth must be 0 or more (0: unlimited)."), false;
            return o.depth = *d, true;
        }
        const auto d = parseNumber(v);
        if (!d || !(*d > 0) || *d > 10) return why = tr("The width must be more than 0 and at most 10 mm."), false;
        (what == "SectionWeight" ? o.sectionWeight : o.projectedWeight) = *d;
        return true;
    }
    // A typed option: handled (true), or not an option of these (false; `why` set when it was one but wrong).
    bool typed(const std::string& t, std::string& why)
    {
        static const char* names[] = {"Projected", "Depth", "Fill", "Place", "SectionWeight", "ProjectedWeight"};
        if (const auto eq = t.find('='); eq != std::string::npos) {
            const std::string k = t.substr(0, eq), v = t.substr(eq + 1);
            for (const char* n : names)
                if (lower(k) == lower(n)) return set(n, v, why) || true;
            return false;
        }
        if (isOption(t, "Projected", 2)) return o.projected = !o.projected, true;
        if (isOption(t, "ProjectedWeight", 10)) return asking = "ProjectedWeight", true;
        if (isOption(t, "Depth")) return asking = "Depth", true;
        if (isOption(t, "Fill", 2)) return o.fill = !o.fill, true;
        if (isOption(t, "Flat", 2)) return o.place = DrawingPlace::Flat, true;
        if (isOption(t, "InPlace")) return o.place = DrawingPlace::InPlace, true;
        if (isOption(t, "Place", 2)) return o.place = o.place == DrawingPlace::Flat ? DrawingPlace::InPlace : DrawingPlace::Flat, true;
        if (isOption(t, "SectionWeight")) return asking = "SectionWeight", true;
        return false;
    }
};

// NestedClippingDrawing keeps its own (docs/commands/blocks_layers_more.md).
ClippingDrawingOptions& remembered(bool nested = false)
{
    static ClippingDrawingOptions o, n;
    return nested ? n : o;
}

// Where a new flat drawing goes when no point is given: to the right of the model, lined up with its bottom.
ON_2dVector besideModel(const Document& doc, const ON_BoundingBox& drawing, double& x)
{
    ON_BoundingBox model;
    for (ObjectId id : drawnObjects(doc)) doc.find(id)->geometry->GetBoundingBox(model, true);
    for (const auto& d : clippingDrawings(doc))
        for (ObjectId id : d.members) doc.find(id)->geometry->GetBoundingBox(model, true);
    if (!model.IsValid()) model.Set(ON_3dPoint::Origin, false);
    const double gap = std::max(0.2 * (model.m_max.x - model.m_min.x), 0.2 * (drawing.m_max.x - drawing.m_min.x));
    if (std::isnan(x)) x = model.m_max.x + std::max(gap, 1.0);
    return ON_2dVector(x - drawing.m_min.x, model.m_min.y - drawing.m_min.y);
}

// The work: progress shown (Esc stops it).
std::function<bool(double)> progressOf(CommandContext& ctx, const std::string& what)
{
    if (!ctx.progress) return {};
    return [&ctx, what](double f) { return ctx.progress(what, f); };
}

// Makes a drawing's parts again where its plane is now, removes the old members and adds the new ones. Missing plane:
// false with `gone`; stopped: false with `stopped`.
bool regenerate(CommandContext& ctx, ClippingDrawingInfo& d, std::vector<ObjectId>& made, bool& gone, bool& stopped)
{
    gone = stopped = false;
    const Object* p = ctx.doc.findUuid(d.source);
    const ON_ClippingPlaneSurface* clip = p && p->geometry ? asClippingPlane(*p->geometry) : nullptr;
    if (!clip) return gone = true, false;
    const std::string name = clippingPlaneName(ctx.doc, p->id);
    ClippingDrawingParts parts = makeClippingDrawingParts(ctx.doc, *clip, d.options, progressOf(ctx, tr("Clipping drawing %1", name)));
    if (parts.stopped) return stopped = true, false;
    for (ObjectId id : d.members) ctx.doc.remove(id);
    auto m = addClippingDrawing(ctx.doc, parts, d, name);
    made.insert(made.end(), m.begin(), m.end());
    return true;
}

// ---------------------------------------------------------------- ClippingDrawings

// NestedClippingDrawing (docs/commands/blocks_layers_more.md) is the same with `nested`: first the plane to draw, then
// the planes that limit it.
class ClippingDrawingsCommand : public Command {
public:
    explicit ClippingDrawingsCommand(bool nested = false) : m_nested(nested) {}
    const char* name() const override { return m_nested ? "NestedClippingDrawing" : "ClippingDrawings"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_ui.o = remembered(m_nested);
        m_ui.o.nested.clear();
        for (size_t at = 0; at < args.size();) {  // options from a macro: "Projected=No Place=InPlace"
            const size_t end = std::min(args.find(' ', at), args.size());
            std::string why;
            if (end > at) m_ui.typed(args.substr(at, end - at), why);
            at = end + 1;
        }
        m_planes = planesIn(ctx, ctx.doc.selected());
        if (m_nested) {
            if (m_planes.size() == 1) {
                m_main = m_planes.front();
                ctx.doc.clearSelection();
            }
            m_planes.clear();
            if (!m_main) ctx.doc.clearSelection();
            return cont(prompt());
        }
        if (m_planes.empty()) ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_ui.asking.empty()) return m_ui.asking.clear(), cont(prompt());
            return cancelled({});
        }
        if (m_placing) return place(ctx, in);
        if (!m_ui.asking.empty()) {
            if (in.kind == Input::Kind::Enter) return m_ui.asking.clear(), cont(prompt());
            if (in.kind != Input::Kind::Text) return cont(prompt(), tr("Type a value."));
            std::string why;
            if (!m_ui.set(m_ui.asking, in.text, why)) return cont(prompt(), why);
            m_ui.asking.clear();
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text) {
            std::string why;
            if (m_ui.typed(in.text, why)) return cont(prompt(), why);
            return cont(prompt(), tr("Unknown input: \"%1\"", in.text));
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt(), tr("Select clipping planes, then press Enter."));
        auto planes = planesIn(ctx, ctx.doc.selected());
        if (m_nested && !m_main) {
            if (planes.empty()) return cancelled(tr("No clipping plane selected."));
            if (planes.size() > 1) {
                ctx.doc.clearSelection();
                return cont(prompt(), tr("Select one clipping plane to draw."));
            }
            m_main = planes.front();
            ctx.doc.clearSelection();
            return cont(prompt());
        }
        if (m_nested) {
            std::erase(planes, m_main);
            if (planes.empty()) return cont(prompt(), tr("Select the other clipping planes that limit the drawing."));
            m_ui.o.nested.clear();
            for (ObjectId id : planes) m_ui.o.nested.push_back(ctx.doc.find(id)->uuid);
            planes = {m_main};
        }
        if (planes.empty()) planes = m_planes;
        if (planes.empty()) return cancelled(tr("No clipping plane selected."));
        m_planes = planes;
        remembered(m_nested) = m_ui.o;
        remembered(m_nested).nested.clear();
        if (m_ui.o.place == DrawingPlace::Flat) {
            m_placing = true;
            ctx.doc.clearSelection();
            return cont(prompt());
        }
        return make(ctx, std::nullopt);
    }

private:
    DrawingOptionsUi m_ui;
    std::vector<ObjectId> m_planes;
    bool m_placing = false;
    bool m_nested = false;
    ObjectId m_main = 0;  // NestedClippingDrawing: the plane drawn

    Prompt prompt() const
    {
        Prompt p;
        if (m_placing) {
            p.text = tr("Lower left corner of the drawing (Enter: next to the model)");
            return p;
        }
        if (!m_ui.asking.empty()) {
            p.text = m_ui.askText();
            return p;
        }
        if (m_nested)
            p.text = !m_main ? tr("Select the clipping plane to draw. Press Enter when done")
                             : tr("Select the clipping planes that limit the drawing. Press Enter when done");
        else
            p.text = m_planes.empty() ? tr("Select clipping planes to draw. Press Enter when done")
                                      : tr("Clipping planes selected. Press Enter to draw them");
        p.selectObjects = true;
        p.selectKinds = SelectClippingPlanes;
        p.options = m_ui.shown();
        return p;
    }
    Step place(CommandContext& ctx, const Input& in)
    {
        if (in.kind == Input::Kind::Enter) return make(ctx, std::nullopt);
        if (in.kind == Input::Kind::Point) return make(ctx, in.point);
        if (in.kind == Input::Kind::Text)
            if (auto pt = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return make(ctx, *pt);
        return cont(prompt(), tr("Pick a point, or press Enter."));
    }
    Step make(CommandContext& ctx, std::optional<ON_3dPoint> at)
    {
        // All of them worked out first: stopped half way, nothing is added.
        std::vector<ClippingDrawingParts> all;
        for (ObjectId id : m_planes) {
            const std::string name = clippingPlaneName(ctx.doc, id);
            all.push_back(makeClippingDrawingParts(ctx.doc, *asClippingPlane(*ctx.doc.find(id)->geometry), m_ui.o,
                                                   progressOf(ctx, tr("Clipping drawing %1", name))));
            if (all.back().stopped) return cancelled(tr("Stopped: no clipping drawing made."));
        }
        std::vector<ObjectId> made;
        double x = at ? at->x : std::nan("");
        int count = 0, sections = 0, fills = 0, behind = 0;
        std::string layers;
        for (size_t i = 0; i < m_planes.size(); ++i) {
            ClippingDrawingParts& parts = all[i];
            if (!parts.box.IsValid()) continue;
            const double width = parts.box.m_max.x - parts.box.m_min.x;
            ClippingDrawingInfo info;
            info.source = ctx.doc.find(m_planes[i])->uuid;
            info.options = m_ui.o;
            if (at) info.offset = ON_2dVector(x - parts.box.m_min.x, at->y - parts.box.m_min.y);
            else info.offset = besideModel(ctx.doc, parts.box, x);
            sections += int(parts.section.size()), fills += int(parts.fills.size()), behind += int(parts.projected.size());
            const std::string name = clippingPlaneName(ctx.doc, m_planes[i]);
            auto m = addClippingDrawing(ctx.doc, parts, info, name);
            made.insert(made.end(), m.begin(), m.end());
            if (!m.empty()) ++count, layers += (layers.empty() ? "" : ", ") + std::string("ClippingDrawings::") + name;
            x += width + std::max(0.2 * width, 1.0);
        }
        ctx.doc.setSelection(made);
        if (!count) return done(tr("The clipping planes cut nothing: no drawing made."));
        return done(tr("%1 clipping drawing(s) made on %2: %3 section lines, %4 fills, %5 lines behind.", count, layers, sections, fills,
                       behind));
    }
};

// ---------------------------------------------------------------- picking drawings (Edit, Update, Export)

class DrawingsCommand : public Command {
public:
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_args = args;
        if (isOption(args, "All", 3)) return withDrawings(ctx, clippingDrawings(ctx.doc));
        auto pre = drawingsIn(ctx, ctx.doc.selected());
        if (!pre.empty()) return withDrawings(ctx, std::move(pre));
        ctx.doc.clearSelection();
        return cont(selectPrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (m_picked) return more(ctx, in);
        if (in.kind == Input::Kind::Escape) return cancelled({});
        if (in.kind == Input::Kind::Text) {
            if (allowsAll() && isOption(in.text, "All")) return withDrawings(ctx, clippingDrawings(ctx.doc));
            return cont(selectPrompt(), tr("Unknown input: \"%1\"", in.text));
        }
        if (in.kind != Input::Kind::Enter) return cont(selectPrompt(), tr("Select clipping drawings, then press Enter."));
        auto ds = drawingsIn(ctx, ctx.doc.selected());
        if (ds.empty()) return cancelled(tr("No clipping drawing selected."));
        return withDrawings(ctx, std::move(ds));
    }

protected:
    virtual std::string verb() const = 0;
    virtual bool allowsAll() const { return true; }
    virtual Step run(CommandContext& ctx) = 0;
    virtual Step more(CommandContext&, const Input&) { return cancelled({}); }
    Step withDrawings(CommandContext& ctx, std::vector<ClippingDrawingInfo> ds)
    {
        if (ds.empty()) return cancelled(tr("There are no clipping drawings."));
        m_drawings = std::move(ds);
        m_picked = true;
        return run(ctx);
    }
    Prompt selectPrompt() const
    {
        Prompt p;
        p.text = tr("Select clipping drawings to %1. Press Enter when done", verb());
        p.selectObjects = true;
        p.selectKinds = SelectCurves | SelectAnnotations;
        if (allowsAll()) p.options = {{"All", ""}};
        return p;
    }
    std::string m_args;
    std::vector<ClippingDrawingInfo> m_drawings;
    bool m_picked = false;
};

// ---------------------------------------------------------------- UpdateClippingDrawings

class UpdateClippingDrawingsCommand : public DrawingsCommand {
public:
    const char* name() const override { return "UpdateClippingDrawings"; }

protected:
    std::string verb() const override { return tr("update"); }
    Step run(CommandContext& ctx) override
    {
        std::vector<ObjectId> made;
        int updated = 0;
        std::string gone;
        for (auto& d : m_drawings) {
            bool missing = false, stopped = false;
            if (regenerate(ctx, d, made, missing, stopped)) ++updated;
            else if (stopped) return cancelled(tr("Stopped: the clipping drawings were left as they were."));
            else if (missing) gone += (gone.empty() ? "" : ", ") + drawingName(ctx, d);
        }
        ctx.doc.setSelection(made);
        std::string msg = updated ? tr("%1 clipping drawing(s) updated.", updated) : std::string();
        if (!gone.empty())
            msg += (msg.empty() ? "" : " ") + tr("The clipping plane of %1 is gone: left as it is.", gone);
        return done(msg);
    }
};

// ---------------------------------------------------------------- EditClippingDrawings

class EditClippingDrawingsCommand : public DrawingsCommand {
public:
    const char* name() const override { return "EditClippingDrawings"; }

protected:
    std::string verb() const override { return tr("edit"); }
    bool allowsAll() const override { return false; }
    DrawingOptionsUi m_ui;
    Prompt prompt() const
    {
        Prompt p;
        if (!m_ui.asking.empty()) {
            p.text = m_ui.askText();
            return p;
        }
        p.text = tr("Change the options, then press Enter to draw again");
        p.options = m_ui.shown();
        return p;
    }
    Step run(CommandContext& ctx) override
    {
        m_ui.o = m_drawings.front().options;
        ctx.doc.setSelection(m_drawings.front().members);
        for (size_t at = 0; at < m_args.size();) {  // options from a macro
            const size_t end = std::min(m_args.find(' ', at), m_args.size());
            std::string why;
            if (end > at) m_ui.typed(m_args.substr(at, end - at), why);
            at = end + 1;
        }
        return cont(prompt());
    }
    Step more(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_ui.asking.empty()) return m_ui.asking.clear(), cont(prompt());
            return cancelled({});
        }
        if (!m_ui.asking.empty()) {
            if (in.kind == Input::Kind::Enter) return m_ui.asking.clear(), cont(prompt());
            if (in.kind != Input::Kind::Text) return cont(prompt(), tr("Type a value."));
            std::string why;
            if (!m_ui.set(m_ui.asking, in.text, why)) return cont(prompt(), why);
            m_ui.asking.clear();
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text) {
            std::string why;
            if (m_ui.typed(in.text, why)) return cont(prompt(), why);
            return cont(prompt(), tr("Unknown input: \"%1\"", in.text));
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        std::vector<ObjectId> made;
        int changed = 0;
        std::string gone;
        for (auto& d : m_drawings) {
            d.options = m_ui.o;
            bool missing = false, stopped = false;
            if (regenerate(ctx, d, made, missing, stopped)) ++changed;
            else if (stopped) return cancelled(tr("Stopped: the clipping drawings were left as they were."));
            else if (missing) gone += (gone.empty() ? "" : ", ") + drawingName(ctx, d);
        }
        ctx.doc.setSelection(made);
        std::string msg = changed ? tr("%1 clipping drawing(s) drawn again.", changed) : std::string();
        if (!gone.empty()) msg += (msg.empty() ? "" : " ") + tr("The clipping plane of %1 is gone: left as it is.", gone);
        return done(msg);
    }
};

// ---------------------------------------------------------------- ExportClippingDrawings

class ExportClippingDrawingsCommand : public DrawingsCommand {
public:
    const char* name() const override { return "ExportClippingDrawings"; }
    bool recordsUndo() const override { return false; }

protected:
    std::string verb() const override { return tr("export"); }
    bool allowsAll() const override { return true; }
    static std::string& lastPath()
    {
        static std::string p;
        return p;
    }
    static bool& oneFile()
    {
        static bool b = true;
        return b;
    }
    static double& scale()
    {
        static double s = 1;
        return s;
    }
    bool m_askScale = false;
    std::string suggested(const CommandContext& ctx) const
    {
        if (!lastPath().empty()) return lastPath();
        return desktopFile(m_drawings.size() == 1 ? drawingName(ctx, m_drawings.front()) + ".dxf" : std::string("ClippingDrawings.dxf"));
    }
    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        if (m_askScale) {
            p.text = tr("Model units per paper unit for SVG and PDF (50: 1:50) <%1>", number(scale()));
            return p;
        }
        p.text = tr("File to export to (.dxf, .svg or .pdf) <%1>", suggested(ctx));
        p.options = {{"Layout", oneFile() ? "OneFile" : "Separate"}, {"Scale", number(scale())}};
        return p;
    }
    Step run(CommandContext& ctx) override { return cont(prompt(ctx)); }
    Step more(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_askScale) return m_askScale = false, cont(prompt(ctx));
            return cancelled({});
        }
        if (m_askScale) {
            if (in.kind == Input::Kind::Enter) return m_askScale = false, cont(prompt(ctx));
            const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
            if (!v || !(*v > 0)) return cont(prompt(ctx), tr("The scale must be a positive number."));
            scale() = *v;
            m_askScale = false;
            return cont(prompt(ctx));
        }
        std::string path;
        if (in.kind == Input::Kind::Enter) path = suggested(ctx);
        else if (in.kind == Input::Kind::Text) {
            if (isOption(in.text, "Layout", 2)) return oneFile() = !oneFile(), cont(prompt(ctx));
            if (isOption(in.text, "OneFile", 2)) return oneFile() = true, cont(prompt(ctx));
            if (isOption(in.text, "Separate", 2)) return oneFile() = false, cont(prompt(ctx));
            if (isOption(in.text, "Scale", 2)) return m_askScale = true, cont(prompt(ctx));
            if (isOption(in.text, "All", 3)) {  // every drawing, though some were picked first
                m_drawings = clippingDrawings(ctx.doc);
                return cont(prompt(ctx));
            }
            path = unquoted(in.text);
        } else {
            return cont(prompt(ctx));
        }
        const std::string ext = lower(path.size() >= 4 ? path.substr(path.size() - 4) : path);
        if (ext != ".dxf" && ext != ".svg" && ext != ".pdf") return cont(prompt(ctx), tr("Export to .dxf, .svg or .pdf."));
        std::vector<FlatDrawing> flats;
        for (const auto& d : m_drawings) flats.push_back(flatDrawing(ctx.doc, d, drawingName(ctx, d)));
        std::string why;
        std::vector<std::string> written;
        if (oneFile() || flats.size() == 1) {
            if (!writeFlatDrawings(flats, path, ctx.doc.units(), scale(), why)) return cancelled(why);
            written.push_back(path);
        } else {
            const std::string stem = path.substr(0, path.size() - 4);
            for (auto& f : flats) {
                std::string safe = f.name;
                for (char& ch : safe)
                    if (ch == '/' || ch == ':') ch = '_';
                const std::string one = stem + "-" + safe + path.substr(path.size() - 4);
                if (!writeFlatDrawings({f}, one, ctx.doc.units(), scale(), why)) return cancelled(why);
                written.push_back(one);
            }
        }
        lastPath() = path;
        return done(written.size() == 1 ? tr("%1 clipping drawing(s) exported to %2.", flats.size(), written.front())
                                        : tr("%1 clipping drawings exported, one file each, next to %2.", flats.size(), path));
    }
};

// ---------------------------------------------------------------- ExportClippingSectionInfo

class ExportClippingSectionInfoCommand : public Command {
public:
    const char* name() const override { return "ExportClippingSectionInfo"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_planes = planesIn(ctx, ctx.doc.selected());
        if (!m_planes.empty()) return cont(filePrompt());
        ctx.doc.clearSelection();
        return cont(selectPrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled({});
        if (m_planes.empty()) {
            if (in.kind != Input::Kind::Enter) return cont(selectPrompt(), tr("Select clipping planes, then press Enter."));
            m_planes = planesIn(ctx, ctx.doc.selected());
            if (m_planes.empty()) return cancelled(tr("No clipping plane selected."));
            return cont(filePrompt());
        }
        std::string path = lastPath().empty() ? desktopFile("ClippingSectionInfo.csv") : lastPath();
        if (in.kind == Input::Kind::Text) path = unquoted(in.text);
        else if (in.kind != Input::Kind::Enter) return cont(filePrompt());
        if (lower(path).size() < 4 || lower(path).substr(path.size() - 4) != ".csv") path += ".csv";
        const auto rows = sectionInfo(ctx.doc, m_planes);
        std::ofstream f(path, std::ios::binary);
        if (!f) return cancelled(tr("Could not write %1.", path));
        f << sectionInfoCsv(rows, ctx.doc.units());
        if (!f) return cancelled(tr("Could not write %1.", path));
        lastPath() = path;
        return done(tr("%1 object(s) cut: section areas and perimeters written to %2.", rows.size(), path));
    }

private:
    std::vector<ObjectId> m_planes;
    static std::string& lastPath()
    {
        static std::string p;
        return p;
    }
    static Prompt selectPrompt()
    {
        Prompt p;
        p.text = tr("Select clipping planes to report on. Press Enter when done");
        p.selectObjects = true;
        p.selectKinds = SelectClippingPlanes;
        return p;
    }
    Prompt filePrompt() const
    {
        Prompt p;
        p.text = tr("CSV file to write <%1>", lastPath().empty() ? desktopFile("ClippingSectionInfo.csv") : lastPath());
        return p;
    }
};

// ---------------------------------------------------------------- LinetypeDisplay

class LinetypeDisplayCommand : public Command {
public:
    const char* name() const override { return "LinetypeDisplay"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_on = !shownHere(ctx);
        std::string rest = args;
        for (size_t at = 0; at < rest.size();) {
            const size_t end = std::min(rest.find(' ', at), rest.size());
            const std::string w = rest.substr(at, end - at);
            at = end + 1;
            if (w.empty()) continue;
            if (isOption(w, "Viewport=All") || isOption(w, "All")) m_all = true;
            else if (isOption(w, "Viewport=Current") || isOption(w, "Current")) m_all = false;
            else if (lower(w) == "on" || lower(w) == "yes") return apply(ctx, true);
            else if (lower(w) == "off" || lower(w) == "no") return apply(ctx, false);
        }
        return cont(prompt(ctx));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled({});
        if (in.kind == Input::Kind::Enter) return apply(ctx, m_on);
        if (in.kind != Input::Kind::Text) return cont(prompt(ctx));
        const std::string t = lower(in.text);
        if (t == "on" || t == "yes") return apply(ctx, true);
        if (t == "off" || t == "no") return apply(ctx, false);
        if (isOption(t, "Viewport")) return m_all = !m_all, cont(prompt(ctx));
        if (isOption(t, "All")) return m_all = true, cont(prompt(ctx));
        if (isOption(t, "Current")) return m_all = false, cont(prompt(ctx));
        return cont(prompt(ctx), tr("Unknown input: \"%1\"", in.text));
    }

private:
    bool m_on = true, m_all = false;
    static ON_UUID current(const CommandContext& ctx)
    {
        const int i = ctx.activeViewport ? ctx.activeViewport() : 1;
        const auto& ids = ctx.doc.viewportIds();
        return i >= 0 && i < int(ids.size()) ? ids[size_t(i)] : ON_nil_uuid;
    }
    static bool shownHere(const CommandContext& ctx) { return ctx.doc.linetypeDisplayIn(current(ctx)); }
    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.text = tr("Linetype display <%1>", m_on ? "On" : "Off");
        p.options = {{"On", ""}, {"Off", ""}, {"Viewport", m_all ? "All" : "Current"}};
        (void)ctx;
        return p;
    }
    Step apply(CommandContext& ctx, bool on)
    {
        if (m_all) ctx.doc.setLinetypeDisplay(on);
        else ctx.doc.setLinetypeDisplayIn(current(ctx), on);
        if (m_all) return done(on ? tr("Linetypes shown in every viewport.") : tr("Linetypes off in every viewport: lines drawn solid."));
        return done(on ? tr("Linetypes shown in this viewport.") : tr("Linetypes off in this viewport: lines drawn solid."));
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ClippingDrawings", dn::ClippingDrawingsCommand())
DN_COMMAND("NestedClippingDrawing", dn::ClippingDrawingsCommand(true))
DN_COMMAND("EditClippingDrawings", dn::EditClippingDrawingsCommand())
DN_COMMAND("UpdateClippingDrawings", dn::UpdateClippingDrawingsCommand())
DN_COMMAND("ExportClippingDrawings", dn::ExportClippingDrawingsCommand())
DN_COMMAND("ExportClippingSectionInfo", dn::ExportClippingSectionInfoCommand())
DN_COMMAND("LinetypeDisplay", dn::LinetypeDisplayCommand())
