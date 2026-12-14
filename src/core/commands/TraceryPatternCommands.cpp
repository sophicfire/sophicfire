// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47D (docs/commands/tracery.md section 15): the pattern commands.
//   TraceryField  a field of copies of a tracery cell (a design or graph): Symmetry=Rotation|Wallpaper|Roll|Unroll.
//   TraceryCut    cut a field by a closed curve: Mode=Cut|Frame|Whole|Fade|None.
//   TraceryMap    put it on a surface: Mode=Fit|Ring|None.
// Each is one undo step. The pattern stays live: change the cell (TraceryGraph, dn.tracery.root, a drag), the boundary
// curve or the surface, and the field, cut and map are made again at the end of that step.
#include <cmath>
#include <cstdio>
#include <sstream>

#include "core/Command.h"
#include "core/nodes/Json.h"
#include "core/Document.h"
#include "core/PointInput.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryPanels.h"
#include "core/TraceryPattern.h"
#include "core/Tr.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, x) x
#endif

namespace dn {

namespace {

using namespace tracery;

std::string num(double v)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.4f", v);
    std::string s = buf;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}
std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string title(std::string s)
{
    if (!s.empty()) s[0] = char(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed), n = lower(name);
    return !t.empty() && t == n;
}
std::pair<std::string, std::string> splitOption(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}
std::optional<std::string> pickWord(const std::vector<std::string>& names, const std::string& typed)
{
    const std::string t = lower(typed);
    std::optional<std::string> found;
    for (const std::string& n : names) {
        if (n == t) return n;
        if (!t.empty() && n.rfind(t, 0) == 0) {
            if (found) return std::nullopt;
            found = n;
        }
    }
    return found;
}
std::string joined(const std::vector<std::string>& v, bool upper = false)
{
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) {
        std::string w = v[i];
        if (upper) w[0] = char(std::toupper(static_cast<unsigned char>(w[0])));
        else w = title(w);
        s += (i ? (i + 1 == v.size() ? " or " : ", ") : "") + w;
    }
    return s;
}
std::optional<bool> yesNo(const std::string& v)
{
    const std::string l = lower(v);
    if (l == "yes" || l == "y" || l == "on" || l == "1" || l == "true") return true;
    if (l == "no" || l == "n" || l == "off" || l == "0" || l == "false") return false;
    return std::nullopt;
}
std::string groupTitle(const std::string& g)
{
    std::string s = g;
    if (!s.empty()) s[0] = 'P';
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string userString(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

// The tracery graph an object belongs to (a design's curve or bars), or "".
std::string graphOfObject(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o) return {};
    if (std::string g = userString(*o, kBarsKey); !g.empty()) return g;
    return productOf(doc, id).first;
}

// The pattern an object belongs to, or "".
std::string patternOfObject(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o) return {};
    const std::string v = userString(*o, kPatternKey);
    return v.substr(0, v.find('|'));
}

std::string lastPattern(const Document& doc)
{
    const auto n = patternNames(doc);
    return n.empty() ? std::string() : n.back();
}

std::vector<std::string> titles(std::vector<std::string> v)
{
    for (auto& w : v) w = title(w);
    return v;
}

std::vector<std::uint64_t> idsOf(const Document& doc, const std::string& pattern)
{
    std::vector<std::uint64_t> ids;
    for (const auto& [id, key] : patternObjects(doc, pattern)) ids.push_back(id);
    return ids;
}

// How long something is: the diagonal of these objects' box (100 when there is none), for the sliders' ends.
double sizeOf(const Document& doc, const std::vector<std::uint64_t>& ids)
{
    ON_BoundingBox box;
    for (std::uint64_t id : ids)
        if (const Object* o = doc.find(id); o && o->geometry) box.Union(o->geometry->BoundingBox());
    return box.IsValid() && box.Diagonal().Length() > 1e-9 ? box.Diagonal().Length() : 100;
}

// The pattern `s` would make, worked out without changing the document.
void patternGhost(const Document& doc, const PatternSpec& s, Ghost& ghost)
{
    std::string key = json::write(patternJson(s));
    if (key == ghost.key) return;
    ghost.clear();
    ghost.key = std::move(key);
    if (const auto problems = checkPattern(s); !problems.empty()) return void(ghost.why = problems.front());
    const auto in = patternInputs(doc, s, ghost.why);
    if (!in) return;
    const PatternResult r = buildPattern(s, *in, doc.absoluteTolerance());
    if (!r.ok()) return void(ghost.why = r.why);
    if (s.map == "none") return ghost.add(*r.bars, kGhostColor);
    if (r.mappedBars) return ghost.add(*r.mappedBars, kGhostColor);
    ghost.why = r.summary;  // not on the surface: why, and its centre lines when those went on
    for (const auto& c : r.mappedSkeleton) ghost.add(*c);
}

// ---------------------------------------------------------------- TraceryField

struct FieldSettings {
    FieldSpec field;
    double bar = 0;
    int layers = 0;
    double depth = 0;
    bool skeleton = true;
};
FieldSettings& fieldSettings()
{
    static FieldSettings s;
    return s;
}

class TraceryFieldCommand : public Command {
public:
    const char* name() const override { return "TraceryField"; }

    Step start(CommandContext& ctx, const std::string& given) override
    {
        std::string args = given;
        if (args.rfind("Edit=", 0) == 0) {  // a pattern opened again (a double click on it)
            const std::string name = args.substr(5, args.find(' ') - 5);
            args = args.find(' ') == std::string::npos ? std::string() : args.substr(args.find(' ') + 1);
            if (!edit(ctx, name)) return {Step::State::Cancelled, {}, "No tracery pattern " + name + "."};
        } else
        for (ObjectId id : ctx.doc.selected())
            if (std::string g = graphOfObject(ctx.doc, id); !g.empty()) {
                m_cell = g;
                break;
            }
        std::istringstream words(args);
        std::string msg;
        for (std::string w; words >> w;)
            if (!option(ctx, w)) msg = trArgs("Unknown option \"%1\".", {w});
        if (m_cell.empty()) {
            const auto d = designNames(ctx.doc);
            if (!d.empty()) m_cell = d.back();
            else if (const auto g = graphNames(ctx.doc); !g.empty()) m_cell = g.back();
        }
        sizes(ctx.doc);
        return again(ctx, msg.empty() ? m_why : msg);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text && m_edit.empty()) {
            if (const auto [name, value] = splitOption(in.text); isOption(name, "Edit"))  // typed: TraceryField Edit=Field1
                return edit(ctx, value) ? again(ctx, {}) : Step{Step::State::Cancelled, {}, "No tracery pattern " + value + "."};
        }
        if (in.kind == Input::Kind::Text && option(ctx, in.text)) return again(ctx, m_why);
        if (!m_edit.empty()) {
            if (in.kind == Input::Kind::Enter) return change(ctx);
            return cont(prompt(), in.kind == Input::Kind::Text ? "Unknown input: \"" + in.text + "\"" : std::string());
        }
        if (in.kind == Input::Kind::Enter) return make(ctx, std::nullopt);
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p || !p->IsValid()) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return make(ctx, *p);
    }

    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_example.empty()) return pv;
        if (!m_edit.empty() || !cursor.IsValid()) return m_ghost.show(pv), pv;
        const ON_Xform move = ON_Xform::TranslationTransformation(cursor - m_origin);
        m_ghost.show(pv, &move);
        return pv;
    }

private:
    std::string m_edit;  // the pattern opened again, and as it was
    PatternSpec m_was;
    Covered m_covered;
    Ghost m_ghost;
    ON_3dPoint m_origin = ON_3dPoint::Origin;
    double m_big = 100;  // the cell's size
    bool m_many = false;  // too many copies to show as they change

    bool edit(CommandContext& ctx, const std::string& name)
    {
        const auto s = loadPattern(ctx.doc, name);
        if (!s) return false;
        m_edit = name, m_was = *s, m_cell = s->cell;
        m_set.field = s->field, m_set.bar = s->bar, m_set.layers = s->layers, m_set.depth = s->depth, m_set.skeleton = s->skeleton;
        ctx.doc.clearSelection();
        m_covered.hide(ctx.doc, idsOf(ctx.doc, name));
        sizes(ctx.doc);
        return true;
    }
    void sizes(const Document& doc)
    {
        std::vector<std::uint64_t> ids;
        for (const auto& [id, key] : productObjects(doc, m_cell)) ids.push_back(id);
        m_big = sizeOf(doc, ids);
    }
    double copies() const
    {
        const FieldSpec& f = m_set.field;
        if (f.symmetry == "wallpaper") return double(f.nx) * f.ny * groupOrder(f.group);
        if (f.symmetry == "roll") return double(f.count) * f.ny * groupOrder(f.group);
        return double(f.count) * (f.mirror ? 2 : 1) * std::max(1, f.rings * (f.rings + 1) / 2);
    }
    // The spec these options give; nothing without its cell.
    std::optional<PatternSpec> spec(const Document& doc) const
    {
        const auto g = loadGraph(doc, m_cell);
        if (!g) return std::nullopt;
        PatternSpec s = m_edit.empty() ? PatternSpec() : m_was;
        s.cell = m_cell;
        s.field = m_set.field, s.bar = m_set.bar, s.layers = m_set.layers, s.depth = m_set.depth, s.skeleton = m_set.skeleton;
        if (m_edit.empty()) s.plane = g->plane;
        return s;
    }
    Step again(CommandContext& ctx, const std::string& msg)
    {
        if (!ctx.optionsWaiting && m_example.empty()) {
            m_many = copies() > kMostCopiesShown;
            const auto s = spec(ctx.doc);
            if (s && !m_many) patternGhost(ctx.doc, *s, m_ghost), m_origin = s->plane.origin;
            else m_ghost.clear();
        }
        return cont(prompt(), msg);
    }
    Step change(CommandContext& ctx)
    {
        const auto s = spec(ctx.doc);
        if (!s) return cont(prompt(), "No tracery graph " + m_cell + ".");
        if (const auto problems = checkPattern(*s); !problems.empty()) return cont(prompt(), trArgs("Not taken: %1.", {problems.front()}));
        m_covered.show(ctx.doc);
        const PatternApplied a = applyPattern(ctx.doc, m_edit, *s, "TraceryField");
        if (!a.ok) return {Step::State::Cancelled, {}, a.summary};
        return {Step::State::Done, {}, a.summary};
    }

    std::shared_ptr<const PanelSpec> panel() const
    {
        using namespace tracery::panel;
        const double z = m_big;
        std::vector<std::string> groups = groupNames(), examples = titles(patternExampleNames());
        for (auto& g : groups) g = groupTitle(g);
        examples.insert(examples.begin(), std::string());
        std::string hint = !m_why.empty() ? m_why : m_cell.empty() ? tr("No tracery to repeat yet: make one with Tracery first, or choose an example.") : m_ghost.why;
        if (m_many) hint = tr("Too many copies to show while they change: they are made when you finish.");
        if (!hint.empty()) hint += "\n\n";
        hint += !m_example.empty() ? tr("Click in the view where the example goes (Done: at the origin).")
                : m_edit.empty()   ? tr("Click in the view where it goes (Done: on its cell). Double-click it later to change it.")
                                   : tr("Done or Enter keeps the changes, Esc cancels.");
        return tracery::panel::panel("TraceryField", QT_TRANSLATE_NOOP("DNURBS", "Tracery Field"), "curve.tracery_field", {
            choice("Example", QT_TRANSLATE_NOOP("DNURBS", "Example"), QT_TRANSLATE_NOOP("DNURBS", "A whole pattern made for you, with its cell"), examples,
                   {"", QT_TRANSLATE_NOOP("DNURBS", "Whole rose window"), QT_TRANSLATE_NOOP("DNURBS", "Rose fading outwards"), QT_TRANSLATE_NOOP("DNURBS", "Strip rolled round"), QT_TRANSLATE_NOOP("DNURBS", "Band round a ring")}),
            choice("Symmetry", QT_TRANSLATE_NOOP("DNURBS", "Symmetry"), QT_TRANSLATE_NOOP("DNURBS", "Rotation: round a centre. Wallpaper: in rows. Roll: a strip rolled into a ring. Unroll: a ring opened out"), titles(symmetryNames()),
                   {QT_TRANSLATE_NOOP("DNURBS", "Round a centre"), QT_TRANSLATE_NOOP("DNURBS", "Rows and columns"), QT_TRANSLATE_NOOP("DNURBS", "Strip rolled into a ring"), QT_TRANSLATE_NOOP("DNURBS", "Ring opened into a strip")}),
            choice("Group", QT_TRANSLATE_NOOP("DNURBS", "Pattern group"), QT_TRANSLATE_NOOP("DNURBS", "How neighbours are turned or mirrored: P1 only shifts them, P4m turns by quarters and mirrors"), groups),
            slider("CountX", QT_TRANSLATE_NOOP("DNURBS", "Across"), QT_TRANSLATE_NOOP("DNURBS", "Cells from left to right"), 1, 20, 0),
            slider("CountY", QT_TRANSLATE_NOOP("DNURBS", "Number of rows"), QT_TRANSLATE_NOOP("DNURBS", "Rows of cells"), 1, 20, 0),
            slider("Count", QT_TRANSLATE_NOOP("DNURBS", "Number round"), QT_TRANSLATE_NOOP("DNURBS", "Copies round the centre"), 1, 48, 0),
            slider("Rings", QT_TRANSLATE_NOOP("DNURBS", "Rings"), QT_TRANSLATE_NOOP("DNURBS", "Rings of copies round the centre"), 0, 12, 0),
            toggle("Mirror", QT_TRANSLATE_NOOP("DNURBS", "Mirrored copies too"), QT_TRANSLATE_NOOP("DNURBS", "Each copy has its mirror image beside it")),
            toggle("Centre", QT_TRANSLATE_NOOP("DNURBS", "One in the middle"), QT_TRANSLATE_NOOP("DNURBS", "Copies at the centre as well")),
            length("Spacing", QT_TRANSLATE_NOOP("DNURBS", "Ring spacing"), QT_TRANSLATE_NOOP("DNURBS", "From ring to ring (left end: the cell's size)"), 2 * z, true, "Cell"),
            length("SpacingX", QT_TRANSLATE_NOOP("DNURBS", "Spacing across"), QT_TRANSLATE_NOOP("DNURBS", "From cell to cell (left end: the cell's size)"), 2 * z, true, "Cell"),
            length("SpacingY", QT_TRANSLATE_NOOP("DNURBS", "Spacing up"), QT_TRANSLATE_NOOP("DNURBS", "From row to row (left end: the cell's size)"), 2 * z, true, "Cell"),
            length("Inner", QT_TRANSLATE_NOOP("DNURBS", "Inner radius"), QT_TRANSLATE_NOOP("DNURBS", "The ring's inner edge"), 4 * z, true, "Auto"),
            length("Outer", QT_TRANSLATE_NOOP("DNURBS", "Outer radius"), QT_TRANSLATE_NOOP("DNURBS", "The ring's outer edge"), 8 * z, true, "Auto"),
            slider("Angle", QT_TRANSLATE_NOOP("DNURBS", "Angle"), QT_TRANSLATE_NOOP("DNURBS", "The whole field turned, in degrees"), 0, 360, 1),
            length("BarWidth", QT_TRANSLATE_NOOP("DNURBS", "Bar width"), QT_TRANSLATE_NOOP("DNURBS", "How wide the bars are (left end: the cell's)"), z / 6, true, "Cell"),
            slider("Layers", QT_TRANSLATE_NOOP("DNURBS", "Moulding layers"), QT_TRANSLATE_NOOP("DNURBS", "Bars stepped like a stone moulding"), 0, 6, 0, "Cell"),
            length("Depth", QT_TRANSLATE_NOOP("DNURBS", "Depth"), QT_TRANSLATE_NOOP("DNURBS", "0: flat. Above 0: a solid this deep"), z / 2, true),
            toggle("Skeleton", QT_TRANSLATE_NOOP("DNURBS", "Centre lines too"), QT_TRANSLATE_NOOP("DNURBS", "The bars' centre lines as curves on their own layer")),
        }, std::move(hint));
    }

    static constexpr double kMostCopiesShown = 200;
    FieldSettings m_set = fieldSettings();  // this run's own options (two runs at once don't share them)
    std::string m_cell, m_why, m_example;

    Prompt prompt() const
    {
        const FieldSettings& s = m_set;
        const FieldSpec& f = s.field;
        Prompt p;
        if (!m_example.empty()) {
            p.text = trArgs("Where the example %1 goes (Enter: at the origin)", {title(m_example)});
            p.options = {{"Example", title(m_example)}};
            p.panel = panel();
            return p;
        }
        p.text = m_cell.empty() ? tr("No tracery cell: make one with Tracery first (Escape)")
                : !m_edit.empty() ? trArgs("Change %1, then press Enter", {m_edit})
                                : trArgs("Field origin (Enter: on the cell %1)", {m_cell});
        p.options = {{"Cell", m_cell}, {"Symmetry", title(f.symmetry)}};
        if (f.symmetry == "wallpaper" || f.symmetry == "roll") p.options.push_back({"Group", groupTitle(f.group)});
        p.options.push_back({"Count", std::to_string(f.count)});
        if (f.symmetry == "rotation" || f.symmetry == "unroll") {
            p.options.push_back({"Mirror", f.mirror ? "Yes" : "No"});
            p.options.push_back({"Rings", std::to_string(f.rings)});
            p.options.push_back({"Centre", f.centre ? "Yes" : "No"});
            p.options.push_back({"Spacing", f.spacing > 0 ? num(f.spacing) : std::string("Cell")});
        }
        if (f.symmetry == "wallpaper") p.options.push_back({"CountX", std::to_string(f.nx)});
        if (f.symmetry == "wallpaper" || f.symmetry == "roll") {
            p.options.push_back({"CountY", std::to_string(f.ny)});
            p.options.push_back({"SpacingX", f.dx > 0 ? num(f.dx) : std::string("Cell")});
            p.options.push_back({"SpacingY", f.dy > 0 ? num(f.dy) : std::string("Cell")});
        }
        if (f.symmetry == "roll" || f.symmetry == "unroll") p.options.push_back({"Inner", f.inner > 0 ? num(f.inner) : std::string("Auto")});
        if (f.symmetry == "unroll") p.options.push_back({"Outer", f.outer > 0 ? num(f.outer) : std::string("Auto")});
        p.options.push_back({"Angle", num(f.angle)});
        p.options.push_back({"BarWidth", s.bar > 0 ? num(s.bar) : std::string("Cell")});
        p.options.push_back({"Layers", s.layers > 0 ? std::to_string(s.layers) : std::string("Cell")});
        p.options.push_back({"Depth", num(s.depth)});
        p.options.push_back({"Skeleton", s.skeleton ? "Yes" : "No"});
        if (m_edit.empty()) p.options.push_back({"Example", ""});
        p.panel = panel();
        return p;
    }

    bool option(CommandContext& ctx, const std::string& text)
    {
        m_why.clear();
        const auto [name, value] = splitOption(text);
        FieldSettings next = m_set;
        FieldSpec& f = next.field;
        auto number = [&](const char* opt, double& field, bool autoWord) {
            if (value.empty()) return m_why = std::string(opt) + "=value", true;
            if (autoWord && (lower(value) == "cell" || lower(value) == "auto")) return field = 0, true;
            auto v = parseNumber(value);
            if (!v || *v < 0) return m_why = std::string(opt) + " must be a number not below 0.", true;
            field = *v;
            return true;
        };
        auto count = [&](const char* opt, int& field, int lo, int hi) {
            auto v = parseNumber(value);
            if (lower(value) == "cell" && lo == 0) return field = 0, true;
            if (!v || *v < lo || *v > hi) return m_why = std::string(opt) + " must be " + std::to_string(lo) + " to " + std::to_string(hi) + ".", true;
            field = int(std::lround(*v));
            return true;
        };
        auto flag = [&](const char* opt, bool& field) {
            if (value.empty()) return field = !field, true;
            auto b = yesNo(value);
            if (!b) return m_why = std::string(opt) + ": Yes or No.", true;
            field = *b;
            return true;
        };
        bool taken = true;
        if (isOption(name, "Example")) {
            auto w = pickWord(patternExampleNames(), value);
            if (!w) m_why = "Example: " + joined(patternExampleNames()) + ".";
            else {
                m_example = *w;
                m_why = title(*w) + ": " + patternExampleNote(*w) + ".";
            }
            return true;
        }
        if (isOption(name, "Cell")) {
            if (!loadGraph(ctx.doc, value)) m_why = "No tracery graph " + value + ".";
            else m_cell = value;
            return true;
        } else if (isOption(name, "Symmetry")) {
            auto w = pickWord(symmetryNames(), value);
            if (!w) m_why = "Symmetry: " + joined(symmetryNames()) + ".";
            else f.symmetry = *w;
        } else if (isOption(name, "Group")) {
            auto w = pickWord(groupNames(), value);
            if (!w || lower(value) != *w) m_why = "Group: " + joined(groupNames(), true) + ".";
            else f.group = *w;
        } else if (isOption(name, "Count")) taken = count("Count", f.count, 1, 96);
        else if (isOption(name, "Mirror")) taken = flag("Mirror", f.mirror);
        else if (isOption(name, "Rings")) taken = count("Rings", f.rings, 0, 12);
        else if (isOption(name, "Centre") || isOption(name, "Center")) taken = flag("Centre", f.centre);
        else if (isOption(name, "Spacing")) taken = number("Spacing", f.spacing, true);
        else if (isOption(name, "CountX")) taken = count("CountX", f.nx, 1, 60);
        else if (isOption(name, "CountY")) taken = count("CountY", f.ny, 1, 60);
        else if (isOption(name, "SpacingX")) taken = number("SpacingX", f.dx, true);
        else if (isOption(name, "SpacingY")) taken = number("SpacingY", f.dy, true);
        else if (isOption(name, "Inner")) taken = number("Inner", f.inner, true);
        else if (isOption(name, "Outer")) taken = number("Outer", f.outer, true);
        else if (isOption(name, "Angle")) {
            auto v = parseNumber(value);
            if (!v) m_why = "Angle: degrees.";
            else f.angle = *v;
        } else if (isOption(name, "BarWidth")) taken = number("BarWidth", next.bar, true);
        else if (isOption(name, "Layers")) taken = count("Layers", next.layers, 0, 6);
        else if (isOption(name, "Depth")) taken = number("Depth", next.depth, false);
        else if (isOption(name, "Skeleton")) taken = flag("Skeleton", next.skeleton);
        else return false;
        if (m_why.empty()) {
            m_set = next;
            if (m_edit.empty()) fieldSettings() = next;
        }
        return taken;
    }

    Step make(CommandContext& ctx, std::optional<ON_3dPoint> at)
    {
        if (!m_example.empty()) {
            std::string why;
            PatternApplied a;
            const std::string name = makePatternExample(ctx.doc, m_example, at ? *at : ctx.cplane.origin, "TraceryField", why, &a);
            if (name.empty()) return {Step::State::Done, {}, why};
            ctx.doc.setSelection({a.mappedBars ? a.mappedBars : a.bars});
            return {Step::State::Done, {}, a.summary + " " + trArgs("Cut it with TraceryCut, put it on a surface with TraceryMap (Pattern=%1).", {name})};
        }
        if (m_cell.empty()) return cont(prompt(), tr("No tracery cell: make one with Tracery, or name one with Cell=."));
        auto g = loadGraph(ctx.doc, m_cell);
        if (!g) return cont(prompt(), "No tracery graph " + m_cell + ".");
        const FieldSettings& fs = m_set;
        PatternSpec s;
        s.cell = m_cell;
        s.field = fs.field;
        s.bar = fs.bar;
        s.layers = fs.layers;
        s.depth = fs.depth;
        s.skeleton = fs.skeleton;
        s.plane = g->plane;
        if (at) {
            s.plane.origin = *at;
            s.plane.UpdateEquation();
        }
        if (const auto problems = checkPattern(s); !problems.empty()) return cont(prompt(), trArgs("Not taken: %1.", {problems.front()}));
        const std::string name = nextPatternName(ctx.doc);
        const PatternApplied a = applyPattern(ctx.doc, name, s, "TraceryField");
        if (!a.ok) return {Step::State::Done, {}, a.summary};
        ctx.doc.setSelection({a.bars});
        std::string msg = a.summary + " " + trArgs("Cut it with TraceryCut, put it on a surface with TraceryMap (Pattern=%1).", {name});
        if (!a.result.exact) msg += " " + tr("The log-polar map bends arcs into general curves: edit the cell, not these.");
        return {Step::State::Done, {}, msg};
    }
};

// ---------------------------------------------------------------- TraceryCut

struct CutSettings {
    CutSpec cut;
};
CutSettings& cutSettings()
{
    static CutSettings s = [] {
        CutSettings c;
        c.cut.mode = "frame";
        return c;
    }();
    return s;
}

class TraceryCutCommand : public Command {
public:
    const char* name() const override { return "TraceryCut"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_pattern = lastPattern(ctx.doc);
        for (ObjectId id : ctx.doc.selected()) {
            if (std::string p = patternOfObject(ctx.doc, id); !p.empty()) {
                m_pattern = p;
                continue;
            }
            const Object* o = ctx.doc.find(id);
            const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (c && c->IsClosed() && graphOfObject(ctx.doc, id).empty()) m_boundary = id;  // the last closed curve that is not a cell's
        }
        std::istringstream words(args);
        std::string msg;
        for (std::string w; words >> w;)
            if (!option(ctx, w)) msg = trArgs("Unknown option \"%1\".", {w});
        if (m_pattern.empty()) return {Step::State::Done, {}, tr("No tracery pattern: make one with TraceryField first.")};
        if (!ctx.optionsWaiting && ctx.windows()) {
            // In the window it stays open with its panel and a preview; a pattern already cut starts from its own cut.
            if (const auto s = loadPattern(ctx.doc, m_pattern)) {
                if (s->cut.mode != "none" && args.empty()) m_set.cut = s->cut;
                m_big = sizeOf(ctx.doc, idsOf(ctx.doc, m_pattern));
            }
            return again(ctx, msg.empty() ? m_why : msg);
        }
        if (m_boundary) {
            if (!ctx.optionsWaiting) return apply(ctx);
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return cont(p, msg);
        }
        // typed with options and the pattern has its boundary already: the options, then it runs with that one
        if (ctx.optionsWaiting) {
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return cont(p, msg);
        }
        return cont(prompt(), msg.empty() ? m_why : msg);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text && option(ctx, in.text)) return again(ctx, m_why);
        if (in.kind == Input::Kind::Enter) return apply(ctx);
        if (in.kind == Input::Kind::Curve && in.object) {
            const Object* o = ctx.doc.find(in.object);
            const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (!c || !c->IsClosed()) return cont(prompt(), tr("The boundary must be a closed curve."));
            m_boundary = in.object;
            return ctx.windows() ? again(ctx, {}) : apply(ctx);  // in the window: shown first, Enter makes it
        }
        return cont(prompt(), tr("Pick a closed curve, or press Enter."));
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        m_ghost.show(pv);
        return pv;
    }

private:
    Covered m_covered;
    Ghost m_ghost;
    double m_big = 100;

    std::optional<PatternSpec> spec(const Document& doc) const
    {
        auto s = loadPattern(doc, m_pattern);
        if (!s) return s;
        s->cut = m_set.cut;
        if (m_fadePoint3) {
            const ON_3dVector d = *m_fadePoint3 - s->plane.origin;
            s->cut.fadePoint = {d * s->plane.xaxis, d * s->plane.yaxis};
        }
        if (m_boundary) s->boundary = m_boundary;
        return s;
    }
    static bool needsBoundary(const PatternSpec& s)
    {
        return s.cut.mode == "cut" || s.cut.mode == "frame" || s.cut.mode == "whole" || (s.cut.mode == "fade" && s.cut.fadeFrom != "point");
    }
    Step again(CommandContext& ctx, const std::string& msg)
    {
        if (!ctx.optionsWaiting) {
            const auto s = spec(ctx.doc);
            if (s && (s->boundary || !needsBoundary(*s))) {
                patternGhost(ctx.doc, *s, m_ghost);
                if (!m_ghost.empty()) m_covered.hide(ctx.doc, idsOf(ctx.doc, m_pattern));
            }
        }
        return cont(prompt(), msg);
    }
    std::shared_ptr<const PanelSpec> panel() const
    {
        using namespace tracery::panel;
        const double z = m_big;
        std::string hint = !m_why.empty() ? m_why : m_ghost.why;
        if (!hint.empty()) hint += "\n\n";
        hint += m_ghost.empty() && m_set.cut.mode != "none" ? tr("Click the closed curve to cut the pattern by.") : tr("Done or Enter cuts it like this. Click another closed curve to cut by that one.");
        return tracery::panel::panel("TraceryCut", QT_TRANSLATE_NOOP("DNURBS", "Tracery Cut"), "curve.tracery_field", {
            choice("Mode", QT_TRANSLATE_NOOP("DNURBS", "Cut"), QT_TRANSLATE_NOOP("DNURBS", "Cut: bars cut off at the curve. Frame: a bar along the curve too. Whole: only cells wholly inside. Fade: bars thinner towards it. None: the cut taken off"), titles(cutModeNames()),
                   {QT_TRANSLATE_NOOP("DNURBS", "No cut"), QT_TRANSLATE_NOOP("DNURBS", "Cut off at the curve"), QT_TRANSLATE_NOOP("DNURBS", "Cut with a frame"), QT_TRANSLATE_NOOP("DNURBS", "Whole cells only"), QT_TRANSLATE_NOOP("DNURBS", "Fade towards it")}),
            length("FrameWidth", QT_TRANSLATE_NOOP("DNURBS", "Frame width"), QT_TRANSLATE_NOOP("DNURBS", "The bar along the curve (left end: as wide as the others)"), z / 10, true, "Bar"),
            choice("FadeFrom", QT_TRANSLATE_NOOP("DNURBS", "Fade towards"), QT_TRANSLATE_NOOP("DNURBS", "Where the bars are thinnest: at the cut curve, or at the pattern's middle (Point)"), {"Boundary", "Point"}, {QT_TRANSLATE_NOOP("DNURBS", "Cut curve"), QT_TRANSLATE_NOOP("DNURBS", "Pattern's middle")}),
            length("FadeDistance", QT_TRANSLATE_NOOP("DNURBS", "Fade distance"), QT_TRANSLATE_NOOP("DNURBS", "How far from there the bars are at full width"), z, true, "Auto"),
            slider("FadeMin", QT_TRANSLATE_NOOP("DNURBS", "Thinnest kept"), QT_TRANSLATE_NOOP("DNURBS", "Bars thinner than this part of the full width are left out"), 0, 0.95, 2),
        }, std::move(hint));
    }

    CutSettings m_set = cutSettings();  // this run's own options (two runs at once don't share them)
    std::string m_pattern, m_why;
    ObjectId m_boundary = 0;

    Prompt prompt() const
    {
        const CutSpec& c = m_set.cut;
        Prompt p;
        p.text = c.mode == "none" ? tr("Press Enter to take the cut off") : tr("Closed boundary curve (Enter: the one it has)");
        p.pickCurve = c.mode != "none";
        p.options = {{"Pattern", m_pattern}, {"Mode", title(c.mode)}};
        if (c.mode == "frame") p.options.push_back({"FrameWidth", c.frame > 0 ? num(c.frame) : std::string("Bar")});
        if (c.mode == "fade") {
            p.options.push_back({"FadeFrom", title(c.fadeFrom)});
            p.options.push_back({"FadeDistance", c.fadeDistance > 0 ? num(c.fadeDistance) : std::string("Auto")});
            p.options.push_back({"FadeMin", num(c.fadeMin)});
        }
        p.panel = panel();
        return p;
    }

    bool option(CommandContext& ctx, const std::string& text)
    {
        m_why.clear();
        const auto [name, value] = splitOption(text);
        CutSpec next = m_set.cut;
        if (isOption(name, "Pattern")) {
            if (!patternBars(ctx.doc, value)) m_why = "No tracery pattern " + value + ".";
            else m_pattern = value;
            return true;
        }
        if (isOption(name, "Boundary")) {
            auto v = parseNumber(value);
            const Object* o = v ? ctx.doc.find(ObjectId(*v)) : nullptr;
            const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (!c || !c->IsClosed()) m_why = "Boundary: the id of a closed curve.";
            else m_boundary = ObjectId(*v);
            return true;
        }
        if (isOption(name, "Mode")) {
            auto w = pickWord(cutModeNames(), value);
            if (!w) m_why = "Mode: " + joined(cutModeNames()) + ".";
            else next.mode = *w;
        } else if (isOption(name, "FrameWidth")) {
            auto v = parseNumber(value);
            if (lower(value) == "bar") next.frame = 0;
            else if (!v || *v < 0) m_why = "FrameWidth: a width (Bar: the bars').";
            else next.frame = *v;
        } else if (isOption(name, "FadeFrom")) {
            auto w = pickWord({"boundary", "point"}, value);
            if (!w) m_why = "FadeFrom: Boundary or Point.";
            else next.fadeFrom = *w;
        } else if (isOption(name, "FadeDistance")) {
            auto v = parseNumber(value);
            if (lower(value) == "auto") next.fadeDistance = 0;
            else if (!v || *v < 0) m_why = "FadeDistance: a length (Auto).";
            else next.fadeDistance = *v;
        } else if (isOption(name, "FadeMin")) {
            auto v = parseNumber(value);
            if (!v || *v < 0 || *v >= 1) m_why = "FadeMin: a part of the bar width, 0 to 1.";
            else next.fadeMin = *v;
        } else if (isOption(name, "FadePoint")) {
            auto p = parsePoint(value, ctx.cplane, ctx.lastPoint);
            if (!p) m_why = "FadePoint: a point x,y,z.";
            else {
                m_fadePoint3 = *p;
                next.fadeFrom = "point";
            }
        } else
            return false;
        if (m_why.empty()) m_set.cut = next, cutSettings().cut = next;
        return true;
    }
    std::optional<ON_3dPoint> m_fadePoint3;

    Step apply(CommandContext& ctx)
    {
        const auto s = spec(ctx.doc);
        if (!s) return {Step::State::Done, {}, "No tracery pattern " + m_pattern + "."};
        if (needsBoundary(*s) && !s->boundary) return cont(prompt(), tr("Pick the closed boundary curve."));
        if (const auto problems = checkPattern(*s); !problems.empty()) return cont(prompt(), trArgs("Not taken: %1.", {problems.front()}));
        m_covered.show(ctx.doc);
        const PatternApplied a = applyPattern(ctx.doc, m_pattern, *s, "TraceryCut");
        if (!a.ok) return {Step::State::Done, {}, a.summary};
        ctx.doc.setSelection({a.bars});
        return {Step::State::Done, {}, a.summary};
    }
};

// ---------------------------------------------------------------- TraceryMap

struct MapSettings {
    std::string mode = "fit";
    int periods = 0;
    bool rims = true, swap = false, flip = false;
    int face = -1;
};
MapSettings& mapSettings()
{
    static MapSettings s;
    return s;
}

class TraceryMapCommand : public Command {
public:
    const char* name() const override { return "TraceryMap"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_pattern = lastPattern(ctx.doc);
        for (ObjectId id : ctx.doc.selected()) {
            if (std::string p = patternOfObject(ctx.doc, id); !p.empty()) {
                m_pattern = p;
                continue;
            }
            const Object* o = ctx.doc.find(id);
            if (o && (ON_Brep::Cast(o->geometry.get()) || ON_Surface::Cast(o->geometry.get()) || ON_Extrusion::Cast(o->geometry.get())) && graphOfObject(ctx.doc, id).empty())
                m_surface = id;
        }
        std::istringstream words(args);
        std::string msg;
        for (std::string w; words >> w;)
            if (!option(ctx, w)) msg = trArgs("Unknown option \"%1\".", {w});
        if (m_pattern.empty()) return {Step::State::Done, {}, tr("No tracery pattern: make one with TraceryField first.")};
        if (!ctx.optionsWaiting && ctx.windows()) {
            // In the window it stays open with its panel and a preview; a pattern already on a surface starts from that.
            if (const auto s = loadPattern(ctx.doc, m_pattern); s && s->map != "none" && args.empty())
                m_set.mode = s->map, m_set.periods = s->periods, m_set.rims = s->rims, m_set.swap = s->swap, m_set.flip = s->flip;
            return again(ctx, msg.empty() ? m_why : msg);
        }
        if (m_surface) {
            if (!ctx.optionsWaiting) return apply(ctx);
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return cont(p, msg);
        }
        if (ctx.optionsWaiting) {
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return cont(p, msg);
        }
        return cont(prompt(), msg.empty() ? m_why : msg);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text && option(ctx, in.text)) return again(ctx, m_why);
        if (in.kind == Input::Kind::Enter) return apply(ctx);
        if (in.kind == Input::Kind::Face && in.object) {
            m_surface = in.object;
            m_face = std::max(0, in.part);
            return ctx.windows() ? again(ctx, {}) : apply(ctx);
        }
        return cont(prompt(), tr("Pick a face of a surface, or press Enter."));
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        m_ghost.show(pv);
        return pv;
    }

private:
    Covered m_covered;
    Ghost m_ghost;

    std::optional<PatternSpec> spec(const Document& doc) const
    {
        auto s = loadPattern(doc, m_pattern);
        if (!s) return s;
        const MapSettings& m = m_set;
        s->map = m.mode;
        s->periods = m.periods;
        s->rims = m.rims;
        s->swap = m.swap;
        s->flip = m.flip;
        if (m_surface) {
            s->surface = m_surface;
            s->face = std::max(0, m_face);
            if (m_face < 0 && m.mode == "ring")  // a cylinder's round face, not a cap
                if (const int f = roundFace(doc, m_surface); f >= 0) s->face = f;
        }
        else if (m_face >= 0) s->face = m_face;
        return s;
    }
    Step again(CommandContext& ctx, const std::string& msg)
    {
        if (!ctx.optionsWaiting) {
            const auto s = spec(ctx.doc);
            if (s && s->map != "none" && s->surface) {
                patternGhost(ctx.doc, *s, m_ghost);
                std::vector<std::uint64_t> mapped;  // what is on the surface now; the flat pattern stays
                for (const auto& [id, key] : patternObjects(ctx.doc, m_pattern))
                    if (key[0] == 'm') mapped.push_back(id);
                if (!m_ghost.empty()) m_covered.hide(ctx.doc, mapped);
            } else
                m_ghost.clear();
        }
        return cont(prompt(), msg);
    }
    std::shared_ptr<const PanelSpec> panel() const
    {
        using namespace tracery::panel;
        std::string hint = !m_why.empty() ? m_why : m_ghost.why;
        if (!hint.empty()) hint += "\n\n";
        hint += m_ghost.empty() && m_set.mode != "none" ? tr("Click the surface to put the pattern on.") : tr("Done or Enter puts it on like this. Click another surface to use that one.");
        return tracery::panel::panel("TraceryMap", QT_TRANSLATE_NOOP("DNURBS", "Tracery Map"), "curve.tracery_map", {
            choice("Mode", QT_TRANSLATE_NOOP("DNURBS", "Put it on"), QT_TRANSLATE_NOOP("DNURBS", "Fit: spread over the whole surface. Ring: whole copies round a closed one. None: taken off the surface"), titles(mapModeNames()),
                   {QT_TRANSLATE_NOOP("DNURBS", "Off the surface"), QT_TRANSLATE_NOOP("DNURBS", "Over the whole surface"), QT_TRANSLATE_NOOP("DNURBS", "Round a closed surface")}),
            slider("Periods", QT_TRANSLATE_NOOP("DNURBS", "Copies round"), QT_TRANSLATE_NOOP("DNURBS", "Whole copies round the surface (left end: as near the cell's own size as fits)"), 0, 60, 0, "Auto"),
            toggle("Rims", QT_TRANSLATE_NOOP("DNURBS", "A bar along each edge"), QT_TRANSLATE_NOOP("DNURBS", "Closes the band at its two edges")),
            toggle("Swap", QT_TRANSLATE_NOOP("DNURBS", "Turned a quarter"), QT_TRANSLATE_NOOP("DNURBS", "The pattern's width runs along the surface's other direction")),
            toggle("Flip", QT_TRANSLATE_NOOP("DNURBS", "Runs the other way"), QT_TRANSLATE_NOOP("DNURBS", "Mirrored along the surface")),
        }, std::move(hint));
    }

    MapSettings m_set = mapSettings();  // this run's own options (two runs at once don't share them)
    std::string m_pattern, m_why;
    ObjectId m_surface = 0;
    int m_face = -1;

    Prompt prompt() const
    {
        const MapSettings& m = m_set;
        Prompt p;
        p.text = m.mode == "none" ? tr("Press Enter to take it off the surface") : tr("Surface to put the pattern on (Enter: the one it has)");
        p.pickFaces = m.mode != "none";
        p.options = {{"Pattern", m_pattern}, {"Mode", title(m.mode)}};
        if (m.mode == "ring") {
            p.options.push_back({"Periods", m.periods > 0 ? std::to_string(m.periods) : std::string("Auto")});
            p.options.push_back({"Rims", m.rims ? "Yes" : "No"});
        }
        if (m.mode == "fit") p.options.push_back({"Swap", m.swap ? "Yes" : "No"});
        if (m.mode != "none") p.options.push_back({"Flip", m.flip ? "Yes" : "No"});
        p.panel = panel();
        return p;
    }

    bool option(CommandContext& ctx, const std::string& text)
    {
        m_why.clear();
        const auto [name, value] = splitOption(text);
        MapSettings next = m_set;
        auto flag = [&](const char* opt, bool& field) {
            if (value.empty()) return void(field = !field);
            auto b = yesNo(value);
            if (!b) m_why = std::string(opt) + ": Yes or No.";
            else field = *b;
        };
        if (isOption(name, "Pattern")) {
            if (!patternBars(ctx.doc, value)) m_why = "No tracery pattern " + value + ".";
            else m_pattern = value;
            return true;
        }
        if (isOption(name, "Surface")) {
            auto v = parseNumber(value);
            if (!v || !ctx.doc.find(ObjectId(*v))) m_why = "Surface: the id of a surface or polysurface.";
            else m_surface = ObjectId(*v);
            return true;
        }
        if (isOption(name, "Face")) {
            auto v = parseNumber(value);
            if (!v || *v < 0) m_why = "Face: the face's index (list_faces).";
            else m_face = int(std::lround(*v));
            return true;
        }
        if (isOption(name, "Mode")) {
            auto w = pickWord(mapModeNames(), value);
            if (!w) m_why = "Mode: " + joined(mapModeNames()) + ".";
            else next.mode = *w;
        } else if (isOption(name, "Periods")) {
            auto v = parseNumber(value);
            if (lower(value) == "auto" || (v && *v == 0)) next.periods = 0;
            else if (!v || *v < 1 || *v > 400) m_why = "Periods: copies round, 1 to 400 (Auto).";
            else next.periods = int(std::lround(*v));
        } else if (isOption(name, "Rims")) flag("Rims", next.rims);
        else if (isOption(name, "Swap")) flag("Swap", next.swap);
        else if (isOption(name, "Flip")) flag("Flip", next.flip);
        else
            return false;
        if (m_why.empty()) m_set = next, mapSettings() = next;
        return true;
    }

    Step apply(CommandContext& ctx)
    {
        const auto s = spec(ctx.doc);
        if (!s) return {Step::State::Done, {}, "No tracery pattern " + m_pattern + "."};
        if (s->map != "none" && !s->surface) return cont(prompt(), tr("Pick the surface."));
        if (const auto problems = checkPattern(*s); !problems.empty()) return cont(prompt(), trArgs("Not taken: %1.", {problems.front()}));
        m_covered.show(ctx.doc);
        const PatternApplied a = applyPattern(ctx.doc, m_pattern, *s, "TraceryMap");
        if (!a.ok) return {Step::State::Done, {}, a.summary};
        ctx.doc.setSelection({a.mappedBars ? a.mappedBars : a.bars});
        return {Step::State::Done, {}, a.summary};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("TraceryField", dn::TraceryFieldCommand())
DN_COMMAND("TraceryCut", dn::TraceryCutCommand())
DN_COMMAND("TraceryMap", dn::TraceryMapCommand())
