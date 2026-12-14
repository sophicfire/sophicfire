// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59B (docs/commands/batch59_curved_architecture.md "59B"): the flowing form and sheet commands. Each selects its
// input, shows its options (typed Name=Value, or the name alone: a number asks for its value, a choice steps on), and
// makes its result on Enter. Options start from their defaults every run. Every generator checks what it made (faces,
// continuity, self-intersection, smallest radius) before handing it over: a result that crosses itself or has a kink is
// not added (the message says where), places tighter than the limit are marked with dots on "Flow check::Tight".
//   FlowLoft    sections -> one smooth face (capped when closed)   FlowBlob   blocks -> a SubD mass at their size
//   FlowRibbon  a centre curve -> a band ground-wall-roof           ShellRoof  support points (or a form) + a height
//   RuledSrf    two curves -> the ruled surface between them        Crumple    a form -> a crumpled skin of panels
//   Planarize   a surface -> flat panels, the deviation said        FlowCheck  the quality guard on any surface
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>

#include "core/Annotation.h"
#include "core/Command.h"
#include "core/FlowForms.h"
#include "core/GeometryEval.h"
#include "core/PointInput.h"
#include "core/SubD.h"
#include "core/nodes/ModelContent.h"

namespace dn {

namespace {

namespace fl = dn::flow;

std::string lowerOf(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
std::string g4(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}
std::string unitOf(const Document& doc)
{
    switch (doc.units()) {
    case ON::LengthUnitSystem::Millimeters: return "mm";
    case ON::LengthUnitSystem::Centimeters: return "cm";
    case ON::LengthUnitSystem::Meters: return "m";
    case ON::LengthUnitSystem::Inches: return "in";
    case ON::LengthUnitSystem::Feet: return "ft";
    default: return "units";
    }
}
std::string len(const Document& doc, double v) { return g4(v) + " " + unitOf(doc); }
std::string pct(double share)
{
    char b[24];
    std::snprintf(b, sizeof b, "%.1f%%", share * 100);
    return b;
}
std::string pt(const ON_3dPoint& p)
{
    char b[96];
    std::snprintf(b, sizeof b, "%.6g,%.6g,%.6g", p.x, p.y, p.z);
    return b;
}

const char* kCheckLayer = "Flow check::Tight";
const char* kCrossLayer = "Flow check::Crossing";

void clearLayer(Document& doc, const char* path)
{
    const int layer = nodes::model::findLayer(doc, path);
    if (layer < 0) return;
    std::vector<ObjectId> ids;
    for (const Object& o : doc.objects())
        if (o.layer == layer) ids.push_back(o.id);
    for (ObjectId id : ids) doc.remove(id);
}

// The guard's marks: dots at the tight places ("r 0.42 m") and at crossings. The last run's marks are replaced.
void markQuality(Document& doc, const fl::Quality& q)
{
    clearLayer(doc, kCheckLayer);
    clearLayer(doc, kCrossLayer);
    if (!q.sharp.empty()) {
        const int layer = nodes::model::ensureLayer(doc, kCheckLayer);
        for (const ON_3dPoint& p : q.sharp)
            if (auto dot = makeDot(p, "tight")) {
                const ObjectId id = doc.add(*dot, layer);
                if (id) doc.setObjectColor(id, ON_Color(214, 64, 52)), doc.setObjectUserStrings(id, {{"flow.check", "tight"}});
            }
    }
    if (!q.crossings.empty()) {
        const int layer = nodes::model::ensureLayer(doc, kCrossLayer);
        for (const ON_3dPoint& p : q.crossings)
            if (auto dot = makeDot(p, "crosses")) {
                const ObjectId id = doc.add(*dot, layer);
                if (id) doc.setObjectColor(id, ON_Color(214, 64, 52)), doc.setObjectUserStrings(id, {{"flow.check", "crossing"}});
            }
    }
}

// The quality as the commands say it (in model units).
std::string qualityLine(const Document& doc, const fl::Quality& q)
{
    std::string s = "Check: " + std::to_string(q.faces) + (q.faces == 1 ? " face, " : " faces, ") + q.continuityText + ", ";
    s += q.selfIntersects ? "crosses itself near " + pt(q.crossings.front()) + ", " : std::string("no self-intersection, ");
    s += q.flat ? std::string("flat") : "smallest radius " + len(doc, q.minRadius) + " (limit " + len(doc, q.radiusLimit) + ")";
    if (!q.sharp.empty()) s += ", " + std::to_string(q.sharp.size()) + " place(s) tighter than the limit marked on " + kCheckLayer;
    s += ".";
    return s;
}

// The stored quality on the made object (get_object user_text).
void tagQuality(Document& doc, ObjectId id, const fl::Quality& q, const std::string& made)
{
    doc.setObjectUserStrings(id, {{"flow.made", made},
                                  {"flow.faces", std::to_string(q.faces)},
                                  {"flow.continuity", q.continuity >= 2 ? "G2" : q.continuity == 1 ? "G1" : "G0"},
                                  {"flow.self_intersects", q.selfIntersects ? "yes" : "no"},
                                  {"flow.min_radius", q.flat ? "flat" : g4(q.minRadius)},
                                  {"flow.tight_places", std::to_string(q.sharp.size())}});
}

// ------------------------------------------------------------------------------------------------- the base
// Options: numbers (typed alone: asks for the value), choices (typed alone: the next), Yes/No (typed alone: flips).
struct Opt {
    const char* name;
    enum class Kind { Number, Choice, Bool } kind = Kind::Number;
    double* number = nullptr;
    double lo = 0, hi = 1e300;
    bool whole = false;
    const char* zeroWord = nullptr;  // shown instead of 0 ("Auto")
    int* choice = nullptr;
    std::vector<const char*> choices;
    bool* flag = nullptr;
    const char* help = "";
};

class FlowCommand : public Command {
public:
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) {
            Step s = take(ctx);
            if (s.state == Step::State::Continue && ctx.optionsWaiting) s.prompt.enterAfterOptions = true;
            return s;
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_stage == Stage::Value) {
                m_stage = Stage::Settings;
                return cont(prompt());
            }
            return {Step::State::Cancelled, {}, {}};
        }
        if (m_stage == Stage::Select) {
            if (in.kind == Input::Kind::Enter) return take(ctx);
            if (const auto s = extraInput(ctx, in)) return *s;
            return cont(prompt(), std::string("Select ") + selectWhat() + " in a viewport, then press Enter.");
        }
        if (m_stage == Stage::Value) {
            if (in.kind == Input::Kind::Enter) {
                m_stage = Stage::Settings;
                return cont(prompt());
            }
            if (in.kind != Input::Kind::Text) return cont(prompt());
            const std::string why = setNumber(m_options[m_valueFor], in.text);
            if (!why.empty()) return cont(prompt(), why);
            m_stage = Stage::Settings;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return finish(ctx);
        if (const auto s = extraInput(ctx, in)) return *s;
        if (in.kind != Input::Kind::Text) return cont(prompt());
        std::string name = in.text, value;
        const size_t eq = in.text.find('=');
        if (eq != std::string::npos) name = in.text.substr(0, eq), value = in.text.substr(eq + 1);
        const std::string t = lowerOf(name);
        // An exact name first, then the shortest one it starts.
        int found = -1;
        for (size_t i = 0; i < m_options.size(); ++i)
            if (lowerOf(m_options[i].name) == t) found = int(i);
        if (found < 0 && t.size() >= 2)
            for (size_t i = 0; i < m_options.size(); ++i)
                if (lowerOf(m_options[i].name).rfind(t, 0) == 0) {
                    found = int(i);
                    break;
                }
        if (found < 0) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        Opt& o = m_options[size_t(found)];
        const std::string v = lowerOf(value);
        switch (o.kind) {
        case Opt::Kind::Number:
            if (eq == std::string::npos) {
                m_stage = Stage::Value;
                m_valueFor = size_t(found);
                return cont(prompt());
            }
            if (const std::string why = setNumber(o, value); !why.empty()) return cont(prompt(), why);
            return cont(prompt());
        case Opt::Kind::Choice:
            if (v.empty()) *o.choice = (*o.choice + 1) % int(o.choices.size());
            else {
                int pick = -1;
                for (size_t c = 0; c < o.choices.size(); ++c)
                    if (lowerOf(o.choices[c]).rfind(v, 0) == 0) {
                        pick = int(c);
                        break;
                    }
                if (pick < 0) {
                    std::string list;
                    for (const char* c : o.choices) list += (list.empty() ? "" : ", ") + std::string(c);
                    return cont(prompt(), std::string(o.name) + " is " + list + ".");
                }
                *o.choice = pick;
            }
            return cont(prompt());
        case Opt::Kind::Bool:
            if (v.empty()) *o.flag = !*o.flag;
            else if (v == "yes" || v == "y" || v == "true" || v == "on") *o.flag = true;
            else if (v == "no" || v == "n" || v == "false" || v == "off") *o.flag = false;
            else return cont(prompt(), std::string(o.name) + " is Yes or No.");
            return cont(prompt());
        }
        return cont(prompt());
    }

protected:
    enum class Stage { Select, Settings, Value };
    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_ids;
    std::vector<Opt> m_options;
    size_t m_valueFor = 0;
    fl::QualityOptions m_quality;
    double m_minRadius = 0;

    virtual const char* selectWhat() const = 0;
    virtual unsigned selectKinds() const = 0;
    virtual bool takes(const ON_Geometry& g) const = 0;
    virtual int fewest() const { return 1; }
    virtual int most() const { return 1 << 20; }
    virtual const char* readyText() const = 0;
    virtual Step run(CommandContext& ctx) = 0;
    // Points typed or clicked (ShellRoof's supports): handled when this gives a step.
    virtual std::optional<Step> extraInput(CommandContext&, const Input&) { return std::nullopt; }
    // Whether the command can run with nothing selected (ShellRoof on typed points).
    virtual bool runsWithoutSelection() const { return false; }

    void addMinRadius() { m_options.push_back({"MinRadius", Opt::Kind::Number, &m_minRadius, 0, 1e300, false, "Auto", nullptr, {}, nullptr, ""}); }

    Prompt prompt() const
    {
        Prompt p;
        if (m_stage == Stage::Select) {
            p.text = std::string("Select ") + selectWhat() + ". Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = selectKinds();
            return p;
        }
        if (m_stage == Stage::Value) {
            const Opt& o = m_options[m_valueFor];
            p.text = std::string(o.name) + " <" + shownValue(o) + ">" + (o.zeroWord ? std::string(" (0: ") + o.zeroWord + ")" : std::string());
            return p;
        }
        p.text = readyText();
        for (const Opt& o : m_options) p.options.push_back({o.name, shownValue(o)});
        return p;
    }
    static std::string shownValue(const Opt& o)
    {
        switch (o.kind) {
        case Opt::Kind::Number: return o.zeroWord && *o.number == 0 ? std::string(o.zeroWord) : g4(*o.number);
        case Opt::Kind::Choice: return o.choices[size_t(*o.choice)];
        case Opt::Kind::Bool: return *o.flag ? "Yes" : "No";
        }
        return {};
    }
    static std::string setNumber(Opt& o, const std::string& text)
    {
        std::string t = text;
        if (o.zeroWord && lowerOf(t) == lowerOf(o.zeroWord)) {
            *o.number = 0;
            return {};
        }
        if (!t.empty() && t.back() == '%') t.pop_back();
        const auto n = parseNumber(t);
        if (!n || *n < o.lo || *n > o.hi || (o.whole && *n != std::floor(*n)))
            return std::string(o.name) + ": " + (o.whole ? "a whole number" : "a number") + " from " + g4(o.lo) + (o.hi < 1e299 ? " to " + g4(o.hi) : std::string(" up")) +
                   (o.zeroWord ? std::string(" (0: ") + o.zeroWord + ")" : std::string()) + (o.help[0] ? std::string(" ") + o.help : std::string()) + ".";
        *o.number = *n;
        return {};
    }

    Step take(CommandContext& ctx)
    {
        m_ids.clear();
        size_t other = 0;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (o && o->geometry && takes(*o->geometry)) m_ids.push_back(id);
            else ++other;
        }
        if ((int(m_ids.size()) < fewest() || int(m_ids.size()) > most()) && !(m_ids.empty() && runsWithoutSelection())) {
            const std::string n = fewest() == most() ? std::to_string(fewest()) : fewest() > 1 ? std::to_string(fewest()) + " or more" : "";
            return {Step::State::Cancelled, {}, std::string(name()) + " takes " + (n.empty() ? "" : n + " ") + selectWhat() + "; " +
                                                    std::to_string(m_ids.size()) + " selected" + (other ? " (" + std::to_string(other) + " other objects skipped)" : "") + "."};
        }
        ctx.doc.clearSelection();
        m_stage = Stage::Settings;
        return cont(prompt(), other ? std::to_string(other) + " object(s) skipped: not " + selectWhat() + "." : std::string());
    }

    Step finish(CommandContext& ctx)
    {
        m_quality.minRadius = m_minRadius;
        return run(ctx);
    }

    const ON_Geometry* geometryOf(const CommandContext& ctx, ObjectId id) const
    {
        const Object* o = ctx.doc.find(id);
        return o ? o->geometry.get() : nullptr;
    }
    int layerOf(const CommandContext& ctx, ObjectId id) const
    {
        const Object* o = ctx.doc.find(id);
        return o ? o->layer : -1;
    }

    // Hands over one result after its check: a crossing or a kink is said and not added.
    Step handOver(CommandContext& ctx, const ON_Geometry& g, const fl::Quality& q, const std::string& made, const std::string& said, int layer)
    {
        if (!q.ok()) {
            std::string why;
            for (const std::string& p : q.problems) why += (why.empty() ? "" : "; ") + p;
            return {Step::State::Cancelled, {}, std::string(name()) + ": not handed over: " + why + ". " + qualityLine(ctx.doc, q) +
                                                    (q.crossings.size() > 1 ? " Other crossings near " + [&] {
                                                        std::string c;
                                                        for (size_t i = 1; i < q.crossings.size(); ++i) c += (i > 1 ? "; " : "") + pt(q.crossings[i]);
                                                        return c;
                                                    }() + "." : std::string()) +
                                                    " Fewer or gentler changes (sections further apart, a smaller twist, a thinner shell) usually help."};
        }
        markQuality(ctx.doc, q);
        const ObjectId id = ctx.doc.add(g, layer);
        if (!id) return {Step::State::Cancelled, {}, std::string(name()) + ": the result came out invalid."};
        tagQuality(ctx.doc, id, q, made);
        ctx.doc.setSelection({id});
        return {Step::State::Done, {}, said + " " + qualityLine(ctx.doc, q)};
    }
};

bool isCurve(const ON_Geometry& g) { return ON_Curve::Cast(&g) != nullptr; }
bool isSurfaceLike(const ON_Geometry& g) { return ON_Brep::Cast(&g) || ON_Extrusion::Cast(&g) || ON_Surface::Cast(&g); }
std::unique_ptr<ON_Brep> brepOf(const ON_Geometry& g)
{
    if (const auto* b = ON_Brep::Cast(&g)) return std::unique_ptr<ON_Brep>(b->Duplicate());
    if (const auto* x = ON_Extrusion::Cast(&g)) return std::unique_ptr<ON_Brep>(x->BrepForm());
    if (const auto* s = ON_Surface::Cast(&g)) {
        auto b = std::make_unique<ON_Brep>();
        ON_Surface* copy = static_cast<ON_Surface*>(s->Duplicate());
        b->Create(copy);
        return b;
    }
    if (const auto* sd = ON_SubD::Cast(&g)) return subdToBrep(*sd, 0.001 * std::max(1e-9, sd->BoundingBox().Diagonal().Length()));
    return nullptr;
}

// ------------------------------------------------------------------------------------------------- FlowLoft
class FlowLoftCommand : public FlowCommand {
public:
    FlowLoftCommand()
    {
        m_options = {{"Points", Opt::Kind::Number, &m_points, 0, 80, true, "Auto", nullptr, {}, nullptr, "(control points each section is rebuilt with)"},
                     {"MaxDeviation", Opt::Kind::Number, &m_maxDev, 0, 1e300, false, "Auto", nullptr, {}, nullptr, ""},
                     {"Cap", Opt::Kind::Bool, nullptr, 0, 0, false, nullptr, nullptr, {}, &m_cap, ""},
                     {"Order", Opt::Kind::Choice, nullptr, 0, 0, false, nullptr, &m_order, {"Auto", "AsSelected"}, nullptr, ""}};
        addMinRadius();
    }
    const char* name() const override { return "FlowLoft"; }

protected:
    double m_points = 0, m_maxDev = 0;
    bool m_cap = true;
    int m_order = 0;
    const char* selectWhat() const override { return "the sections (two or more curves)"; }
    unsigned selectKinds() const override { return SelectCurves; }
    bool takes(const ON_Geometry& g) const override { return isCurve(g); }
    int fewest() const override { return 2; }
    const char* readyText() const override { return "Press Enter to make the flowing form"; }
    Step run(CommandContext& ctx) override
    {
        std::vector<const ON_Curve*> cs;
        for (ObjectId id : m_ids)
            if (const auto* c = ON_Curve::Cast(geometryOf(ctx, id))) cs.push_back(c);
        fl::FlowLoftOptions o;
        o.points = int(m_points), o.maxDeviation = m_maxDev, o.cap = m_cap, o.keepOrder = m_order == 1, o.quality = m_quality;
        const fl::FlowLoftResult r = fl::flowLoft(cs, o, ctx.doc.absoluteTolerance());
        if (!r.brep) return {Step::State::Cancelled, {}, "FlowLoft: " + r.error};
        std::string said = "FlowLoft: " + std::to_string(r.sections) + " sections rebuilt to one structure (cubic, " + std::to_string(r.points) +
                           " control points each, deviation " + len(ctx.doc, r.deviation) + ")";
        if (r.reordered) said += ", put in order along them";
        if (r.reversed || r.seamsMoved) said += ", directions" + std::string(r.seamsMoved ? " and seams" : "") + " lined up";
        said += "; one face, C2 across the sections" + std::string(r.capped ? ", capped: a closed solid" : r.closedSections && m_cap ? " (the ends are not flat: not capped)" : "") + ".";
        return handOver(ctx, *r.brep, r.quality, "FlowLoft", said, layerOf(ctx, m_ids.front()));
    }
};

// ------------------------------------------------------------------------------------------------- FlowBlob
class FlowBlobCommand : public FlowCommand {
public:
    FlowBlobCommand()
    {
        m_options = {{"Segments", Opt::Kind::Number, &m_segments, 1, 8, true, nullptr, nullptr, {}, nullptr, "(faces along each block side)"},
                     {"FitSize", Opt::Kind::Bool, nullptr, 0, 0, false, nullptr, nullptr, {}, &m_fit, ""},
                     {"DeleteInput", Opt::Kind::Bool, nullptr, 0, 0, false, nullptr, nullptr, {}, &m_delete, ""}};
        addMinRadius();
    }
    const char* name() const override { return "FlowBlob"; }

protected:
    double m_segments = 2;
    bool m_fit = true, m_delete = false;
    const char* selectWhat() const override { return "the blocks (boxes and upright cylinders: closed polysurfaces or extrusions)"; }
    unsigned selectKinds() const override { return SelectPolysurfaces | SelectSurfaces; }
    bool takes(const ON_Geometry& g) const override { return ON_Brep::Cast(&g) || ON_Extrusion::Cast(&g); }
    const char* readyText() const override { return "Press Enter to make the SubD mass"; }
    Step run(CommandContext& ctx) override
    {
        std::vector<Block> blocks;
        int cylinders = 0;
        for (ObjectId id : m_ids) {
            const ON_Geometry* g = geometryOf(ctx, id);
            if (!g) continue;
            Block b;
            b.box = g->BoundingBox();
            // An upright (axis-along x, y or z) cylinder: a face that is a cylinder with its axis along one of them.
            if (const auto brep = brepOf(*g))
                for (int f = 0; f < brep->m_F.Count(); ++f) {
                    ON_Cylinder cyl;
                    const ON_Surface* s = brep->m_F[f].SurfaceOf();
                    if (!s || !s->IsCylinder(&cyl, ctx.doc.absoluteTolerance())) continue;
                    const ON_3dVector ax = cyl.Axis();
                    for (int a = 0; a < 3; ++a)
                        if (std::fabs(std::fabs(ax[a]) - 1) < 1e-6) {
                            b.cylinder = true, b.axis = a, b.radius = cyl.circle.Radius(), b.centre = cyl.circle.Center();
                            ++cylinders;
                        }
                    break;
                }
            blocks.push_back(b);
        }
        fl::BlobOptions o;
        o.segments = int(m_segments), o.fitSize = m_fit, o.quality = m_quality;
        const fl::BlobResult r = fl::flowBlob(blocks, o, ctx.doc.absoluteTolerance());
        if (!r.subd) return {Step::State::Cancelled, {}, "FlowBlob: " + r.error};
        char b[320];
        std::snprintf(b, sizeof b, "FlowBlob: %zu blocks (%d cylinders) to a SubD of %d faces; its smooth surface %.0f%% x %.0f%% x %.0f%% of the blocks' size (the cage alone: %.0f%% at least)",
                      blocks.size(), cylinders, r.faces, r.sizeShare[0] * 100, r.sizeShare[1] * 100, r.sizeShare[2] * 100, (1 - r.shrinkBefore) * 100);
        std::string said = b;
        if (m_fit && r.fitShare < 1) said += " (only " + g4(r.fitShare * 100) + "% of the size fit kept: the full fit folded over; more Segments let it go further)";
        said += r.bulgeAfter > 1e-9 ? ", at most " + len(ctx.doc, r.bulgeAfter) + " past the blocks (concave corners rounded inside)." : ", nowhere past the blocks.";
        const int layer = layerOf(ctx, m_ids.front());
        Step s = handOver(ctx, *r.subd, r.quality, "FlowBlob", said, layer);
        if (s.state == Step::State::Done && m_delete)
            for (ObjectId id : m_ids) ctx.doc.remove(id);
        return s;
    }
};

// ------------------------------------------------------------------------------------------------- FlowRibbon
class FlowRibbonCommand : public FlowCommand {
public:
    FlowRibbonCommand()
    {
        m_options = {{"Width", Opt::Kind::Number, &m_width, 0, 1e300, false, "Auto", nullptr, {}, nullptr, "(Auto: a tenth of the curve's length)"},
                     {"EndWidth", Opt::Kind::Number, &m_end, 0, 1e300, false, "Same", nullptr, {}, nullptr, ""},
                     {"Thickness", Opt::Kind::Number, &m_thick, 0, 1e300, false, "Surface", nullptr, {}, nullptr, ""},
                     {"Twist", Opt::Kind::Number, &m_twist, -1080, 1080, false, nullptr, nullptr, {}, nullptr, "(degrees)"},
                     {"Points", Opt::Kind::Number, &m_points, 0, 100, true, "Auto", nullptr, {}, nullptr, ""}};
        addMinRadius();
    }
    const char* name() const override { return "FlowRibbon"; }

protected:
    double m_width = 0, m_end = 0, m_thick = 0, m_twist = 0, m_points = 0;
    const char* selectWhat() const override { return "the centre curve"; }
    unsigned selectKinds() const override { return SelectCurves; }
    bool takes(const ON_Geometry& g) const override { return isCurve(g); }
    int most() const override { return 1; }
    const char* readyText() const override { return "Press Enter to make the ribbon"; }
    Step run(CommandContext& ctx) override
    {
        const auto* c = ON_Curve::Cast(geometryOf(ctx, m_ids.front()));
        if (!c) return {Step::State::Cancelled, {}, "FlowRibbon: the curve is gone."};
        const double length = geval::curveLength(*c);
        fl::RibbonOptions o;
        o.width = m_width > 0 ? m_width : 0.1 * length;
        o.endWidth = m_end, o.thickness = m_thick, o.twist = m_twist, o.points = int(m_points), o.quality = m_quality;
        const fl::RibbonResult r = fl::flowRibbon(*c, o, ctx.doc.absoluteTolerance());
        if (!r.brep) return {Step::State::Cancelled, {}, "FlowRibbon: " + r.error};
        std::string said = "FlowRibbon: a band " + len(ctx.doc, o.width) + (m_end > 0 ? " to " + len(ctx.doc, m_end) : std::string()) + " wide along " +
                           len(ctx.doc, r.length) + (m_twist != 0 ? ", twisted " + g4(m_twist) + " degrees" : std::string()) + "; edges cubic with " +
                           std::to_string(r.points) + " control points (within " + len(ctx.doc, r.deviation) + ")" +
                           (m_thick > 0 ? ", " + len(ctx.doc, m_thick) + " thick: a closed solid of " + std::to_string(r.brep->m_F.Count()) + " faces." : ": one face.");
        return handOver(ctx, *r.brep, r.quality, "FlowRibbon", said, layerOf(ctx, m_ids.front()));
    }
};

// ------------------------------------------------------------------------------------------------- ShellRoof
class ShellRoofCommand : public FlowCommand {
public:
    ShellRoofCommand()
    {
        m_options = {{"Height", Opt::Kind::Number, &m_height, 0, 1e300, false, "Auto", nullptr, {}, nullptr, "(Auto: a quarter of the span)"},
                     {"EdgeRise", Opt::Kind::Number, &m_rise, 0, 100, false, nullptr, nullptr, {}, nullptr, "(% of the height the edges arch up)"},
                     {"Nudge", Opt::Kind::Number, &m_nudge, 0, 100, false, nullptr, nullptr, {}, nullptr, "(% of the way toward the compression-only form)"},
                     {"Thickness", Opt::Kind::Number, &m_thick, 0, 1e300, false, "Surface", nullptr, {}, nullptr, ""},
                     {"Density", Opt::Kind::Number, &m_density, 100, 4000, true, nullptr, nullptr, {}, nullptr, "(the funicular net's points)"}};
        addMinRadius();
    }
    const char* name() const override { return "ShellRoof"; }
    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        pv.markers = m_points;
        return pv;
    }

protected:
    double m_height = 0, m_rise = 30, m_nudge = 50, m_thick = 0, m_density = 700;
    std::vector<ON_3dPoint> m_points;
    const char* selectWhat() const override { return "the support points (point objects; or type or click them after Enter), or a surface to nudge"; }
    unsigned selectKinds() const override { return SelectPoints | SelectSurfaces; }
    bool takes(const ON_Geometry& g) const override { return ON_Point::Cast(&g) || (ON_Brep::Cast(&g) && ON_Brep::Cast(&g)->m_F.Count() == 1) || ON_Surface::Cast(&g); }
    bool runsWithoutSelection() const override { return true; }
    const char* readyText() const override { return "Type or click more support points, or press Enter to make the shell"; }
    std::optional<Step> extraInput(CommandContext& ctx, const Input& in) override
    {
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text && in.text.find('=') == std::string::npos && in.text.find(',') != std::string::npos)
            p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return std::nullopt;
        m_points.push_back(*p);
        if (m_stage == Stage::Select) m_stage = Stage::Settings;
        return cont(prompt(), std::to_string(m_points.size()) + " support point(s).");
    }
    Step run(CommandContext& ctx) override
    {
        std::vector<ON_3dPoint> supports = m_points;
        const ON_Brep* form = nullptr;
        std::unique_ptr<ON_Brep> owned;
        for (ObjectId id : m_ids) {
            const ON_Geometry* g = geometryOf(ctx, id);
            if (const auto* p = ON_Point::Cast(g)) supports.push_back(p->point);
            else if (g && !form) owned = brepOf(*g), form = owned.get();
        }
        fl::ShellRoofOptions o;
        o.edgeRise = m_rise / 100, o.nudge = m_nudge / 100, o.thickness = m_thick, o.density = int(m_density), o.quality = m_quality;
        o.metersPerUnit = ON::UnitScale(ctx.doc.units(), ON::LengthUnitSystem::Meters);
        fl::ShellRoofResult r;
        if (form) {
            r = fl::shellRoofFrom(*form, supports, o, ctx.doc.absoluteTolerance());
        } else {
            if (supports.size() < 3) return cont(prompt(), "ShellRoof needs three or more support points (type x,y,z or click), or a surface selected first.");
            double span = 0;
            for (const auto& a : supports)
                for (const auto& b : supports) span = std::max(span, ON_2dVector(a.x - b.x, a.y - b.y).Length());
            o.height = m_height > 0 ? m_height : 0.25 * span;
            r = fl::shellRoof(supports, o, ctx.doc.absoluteTolerance());
        }
        if (!r.brep) return {Step::State::Cancelled, {}, "ShellRoof: " + r.error};
        std::string said = "ShellRoof: " + std::string(form ? "the form (kept as it is) " : "a shell on " + std::to_string(supports.size()) + " supports, " + len(ctx.doc, o.height) + " high, ") +
                           "moved " + g4(m_nudge) + "% toward the compression-only form on the same supports: its deviation (90% of the area within) " + pct(r.p90Before) +
                           " -> " + pct(r.p90After) + " of the rise, the largest " + pct(r.maxBefore) + " -> " + pct(r.maxAfter) + " (" + r.readingBefore + " -> " +
                           r.readingAfter + ")" + (m_thick > 0 && r.brep->m_F.Count() > 1 ? "; " + len(ctx.doc, m_thick) + " thick" : std::string()) + ".";
        for (const std::string& n : r.notes) said += " Note: " + n + ".";
        said += " Concept only, to be confirmed by a structural engineer.";
        const int layer = m_ids.empty() ? -1 : layerOf(ctx, m_ids.front());
        Step s = handOver(ctx, *r.brep, r.quality, "ShellRoof", said, layer);
        if (s.state == Step::State::Done && !ctx.doc.selected().empty()) {
            const ObjectId id = ctx.doc.selected().front();
            auto strings = ctx.doc.find(id)->userStrings;
            strings.push_back({"flow.funicular_p90_before", pct(r.p90Before)});
            strings.push_back({"flow.funicular_p90_after", pct(r.p90After)});
            strings.push_back({"flow.nudge", g4(m_nudge) + "%"});
            ctx.doc.setObjectUserStrings(id, strings);
        }
        return s;
    }
};

// ------------------------------------------------------------------------------------------------- RuledSrf
class RuledSrfCommand : public FlowCommand {
public:
    const char* name() const override { return "RuledSrf"; }
    Step start(CommandContext& ctx, const std::string& a) override
    {
        Step s = FlowCommand::start(ctx, a);
        if (s.state == Step::State::Continue && m_stage == Stage::Settings && !ctx.optionsWaiting) return run(ctx);
        return s;
    }

protected:
    const char* selectWhat() const override { return "two curves"; }
    unsigned selectKinds() const override { return SelectCurves; }
    bool takes(const ON_Geometry& g) const override { return isCurve(g); }
    int fewest() const override { return 2; }
    int most() const override { return 2; }
    const char* readyText() const override { return "Press Enter to make the ruled surface"; }
    Step run(CommandContext& ctx) override
    {
        const auto* a = ON_Curve::Cast(geometryOf(ctx, m_ids[0]));
        const auto* b = ON_Curve::Cast(geometryOf(ctx, m_ids[1]));
        if (!a || !b) return {Step::State::Cancelled, {}, "RuledSrf: a curve is gone."};
        const fl::RuledResult r = fl::ruledSurface(*a, *b, ctx.doc.absoluteTolerance());
        if (!r.brep) return {Step::State::Cancelled, {}, "RuledSrf: " + r.error};
        const ObjectId id = ctx.doc.add(*r.brep, layerOf(ctx, m_ids[0]));
        if (!id) return {Step::State::Cancelled, {}, "RuledSrf: the surface came out invalid."};
        ctx.doc.setObjectUserStrings(id, {{"flow.made", "RuledSrf"}, {"flow.developable", r.developable ? "yes" : "no"}, {"flow.twist_deg", g4(r.twistDeg)}});
        ctx.doc.setSelection({id});
        std::string said = "RuledSrf: the ruled surface between the two curves";
        if (r.reversed || r.seamMoved) said += std::string(" (the second ") + (r.reversed ? "turned round" : "") + (r.reversed && r.seamMoved ? " and " : "") + (r.seamMoved ? "its seam moved" : "") + " to line up)";
        said += r.developable ? "; developable: it unrolls flat (a sheet bent one way, no twist)."
                              : "; not developable: the normal turns up to " + g4(r.twistDeg) + " degrees along a ruling (a twisted sheet: cold bent if gentle, else panels).";
        return {Step::State::Done, {}, said};
    }
};

// ------------------------------------------------------------------------------------------------- Crumple, Planarize
const char* kPanelLayers[3] = {"Flow panels::Flat", "Flow panels::Bendable", "Flow panels::Fold"};

class CrumpleCommand : public FlowCommand {
public:
    CrumpleCommand()
    {
        m_options = {{"Amount", Opt::Kind::Number, &m_amount, 0, 100, false, nullptr, nullptr, {}, nullptr, "(% crumpled)"},
                     {"Size", Opt::Kind::Number, &m_size, 0, 1e300, false, "Auto", nullptr, {}, nullptr, "(the panel side; Auto: a twelfth of the form)"},
                     {"BendLimit", Opt::Kind::Number, &m_bend, 0, 20, false, nullptr, nullptr, {}, nullptr, "(% of a panel's diagonal its corners may be off flat to be cold bent)"},
                     {"Gap", Opt::Kind::Number, &m_gap, 0, 1e300, false, "Auto", nullptr, {}, nullptr, ""},
                     {"Seed", Opt::Kind::Number, &m_seed, 0, 1e6, true, nullptr, nullptr, {}, nullptr, ""}};
    }
    const char* name() const override { return "Crumple"; }

protected:
    double m_amount = 50, m_size = 0, m_bend = 1.5, m_gap = 0, m_seed = 1;
    const char* selectWhat() const override { return "the rough form (a surface, polysurface or SubD)"; }
    unsigned selectKinds() const override { return SelectSurfaces | SelectPolysurfaces | SelectSubD; }
    bool takes(const ON_Geometry& g) const override { return isSurfaceLike(g) || ON_SubD::Cast(&g); }
    int most() const override { return 1; }
    const char* readyText() const override { return "Press Enter to make the crumpled skin"; }
    Step run(CommandContext& ctx) override
    {
        const ON_Geometry* g = geometryOf(ctx, m_ids.front());
        const auto form = g ? brepOf(*g) : nullptr;
        if (!form) return {Step::State::Cancelled, {}, "Crumple: the form is gone."};
        fl::CrumpleOptions o;
        o.amount = m_amount / 100, o.size = m_size, o.bendLimit = m_bend / 100, o.gap = m_gap > 0 ? m_gap : -1, o.seed = int(m_seed);
        const fl::CrumpleResult r = fl::crumple(*form, o, ctx.doc.absoluteTolerance());
        if (!r.error.empty()) return {Step::State::Cancelled, {}, "Crumple: " + r.error};
        const GroupRef group{ctx.doc.newGroupId(), ctx.doc.newGroupName()};
        std::vector<ObjectId> made;
        for (const fl::SkinPanel& p : r.panels) {
            const int layer = nodes::model::ensureLayer(ctx.doc, kPanelLayers[int(p.kind)]);
            const ObjectId id = ctx.doc.add(*p.brep, layer);
            if (!id) continue;
            ctx.doc.setObjectColor(id, fl::panelKindColor(p.kind));
            ctx.doc.setGroups(id, {group});
            ctx.doc.setObjectUserStrings(id, {{"flow.panel", fl::panelKindKey(p.kind)}, {"flow.panel.warp_pct", pct(p.warp)}, {"flow.panel.fold_deg", g4(p.foldDeg)}});
            made.push_back(id);
        }
        ctx.doc.setSelection(made);
        return {Step::State::Done, {},
                "Crumple: " + std::to_string(made.size()) + " panels about " + len(ctx.doc, r.size) + " (one group): " + std::to_string(r.bendable) +
                    " cold-bendable (ruled, warp within " + g4(m_bend) + "% of the diagonal), " + std::to_string(r.fold) + " folded along a diagonal (two flat triangles, folds up to " +
                    g4(r.maxFold) + " degrees), " + std::to_string(r.flat) + " flat; the creases up to " + len(ctx.doc, r.maxOffset) +
                    " off the form (which stays). Coloured and layered by kind (Flow panels::Bendable, ::Fold, ::Flat); each panel's flow.panel user text says which."};
    }
};

class PlanarizeCommand : public FlowCommand {
public:
    PlanarizeCommand()
    {
        m_options = {{"Mode", Opt::Kind::Choice, nullptr, 0, 0, false, nullptr, &m_mode, {"Auto", "Quad", "Triangle"}, nullptr, ""},
                     {"Size", Opt::Kind::Number, &m_size, 0, 1e300, false, "Auto", nullptr, {}, nullptr, "(the panel side; Auto: a twelfth of the surface)"},
                     {"Tolerance", Opt::Kind::Number, &m_tol, 0, 1e300, false, "Auto", nullptr, {}, nullptr, "(how close to one plane a quad's corners must come)"},
                     // Card 72D: the plane-fit rounds done by the shared physics solver (Co-planar and On Surface goals).
                     {"Solver", Opt::Kind::Choice, nullptr, 0, 0, false, nullptr, &m_solver, {"Rounds", "Goals"}, nullptr, ""}};
    }
    const char* name() const override { return "Planarize"; }

protected:
    double m_size = 0, m_tol = 0;
    int m_mode = 0, m_solver = 0;
    const char* selectWhat() const override { return "a curved surface or polysurface"; }
    unsigned selectKinds() const override { return SelectSurfaces | SelectPolysurfaces | SelectSubD; }
    bool takes(const ON_Geometry& g) const override { return isSurfaceLike(g) || ON_SubD::Cast(&g); }
    int most() const override { return 1; }
    const char* readyText() const override { return "Press Enter to make the flat panels"; }
    Step run(CommandContext& ctx) override
    {
        const ON_Geometry* g = geometryOf(ctx, m_ids.front());
        const auto form = g ? brepOf(*g) : nullptr;
        if (!form) return {Step::State::Cancelled, {}, "Planarize: the surface is gone."};
        fl::PlanarizeOptions o;
        o.mode = fl::PlanarMode(m_mode), o.size = m_size, o.tolerance = m_tol, o.goals = m_solver == 1;
        const fl::PlanarizeResult r = fl::planarize(*form, o, ctx.doc.absoluteTolerance());
        if (!r.error.empty()) return {Step::State::Cancelled, {}, "Planarize: " + r.error};
        const GroupRef group{ctx.doc.newGroupId(), ctx.doc.newGroupName()};
        std::vector<ObjectId> made;
        for (const fl::SkinPanel& p : r.panels) {
            const bool tri = p.kind == fl::PanelKind::Flat && p.corners == 3;
            const char* layerName = p.kind == fl::PanelKind::Fold ? "Flat panels::Folded" : tri ? "Flat panels::Triangles" : "Flat panels::Quads";
            const int layer = nodes::model::ensureLayer(ctx.doc, layerName);
            const ObjectId id = ctx.doc.add(*p.brep, layer);
            if (!id) continue;
            ctx.doc.setObjectColor(id, p.kind == fl::PanelKind::Fold ? fl::panelKindColor(fl::PanelKind::Fold) : tri ? ON_Color(168, 190, 214) : fl::panelKindColor(fl::PanelKind::Flat));
            ctx.doc.setGroups(id, {group});
            ctx.doc.setObjectUserStrings(id, {{"flow.panel", p.kind == fl::PanelKind::Fold ? "folded" : tri ? "triangles" : "planar"}, {"flow.panel.fold_deg", g4(p.foldDeg)}});
            made.push_back(id);
        }
        ctx.doc.setSelection(made);
        std::string said = "Planarize: " + std::to_string(made.size()) + " flat panels about " + len(ctx.doc, r.size) + " (one group): " + std::to_string(r.quads) + " planar quads, " +
                           std::to_string(r.folded) + " quads folded into two triangles (they cannot be flat within " + len(ctx.doc, r.tolerance) + "), " +
                           std::to_string(r.triangles) + " triangles. Largest deviation from the surface " + len(ctx.doc, r.maxDeviation) + " at " + pt(r.maxAt) +
                           ", mean " + len(ctx.doc, r.meanDeviation) + ".";
        if (m_mode == 1) said += " Quad: every quad flattened onto its plane; the corners moved up to " + len(ctx.doc, r.maxWarpLeft) + " to do it (small gaps between neighbours).";
        said += " The surface stays.";
        return {Step::State::Done, {}, said};
    }
};

// ------------------------------------------------------------------------------------------------- FlowCheck
class FlowCheckCommand : public FlowCommand {
public:
    FlowCheckCommand() { addMinRadius(); }
    const char* name() const override { return "FlowCheck"; }

protected:
    const char* selectWhat() const override { return "surfaces, polysurfaces or SubD to check"; }
    unsigned selectKinds() const override { return SelectSurfaces | SelectPolysurfaces | SelectSubD; }
    bool takes(const ON_Geometry& g) const override { return isSurfaceLike(g) || ON_SubD::Cast(&g); }
    const char* readyText() const override { return "Press Enter to check"; }
    Step run(CommandContext& ctx) override
    {
        std::string said;
        fl::Quality all;
        for (ObjectId id : m_ids) {
            const ON_Geometry* g = geometryOf(ctx, id);
            if (!g) continue;
            const fl::Quality q = fl::checkQuality(*g, m_quality, ctx.doc.absoluteTolerance());
            said += (said.empty() ? "" : " ") + std::string("Object ") + std::to_string(id) + ": " + qualityLine(ctx.doc, q).substr(7) +
                    (q.ok() ? std::string(" Fine.") : " Problems: " + [&] {
                        std::string p;
                        for (const std::string& s : q.problems) p += (p.empty() ? "" : "; ") + s;
                        return p;
                    }() + ".");
            all.sharp.insert(all.sharp.end(), q.sharp.begin(), q.sharp.end());
            all.crossings.insert(all.crossings.end(), q.crossings.begin(), q.crossings.end());
        }
        markQuality(ctx.doc, all);
        if (!all.crossings.empty()) said += std::string(" Crossings marked on ") + kCrossLayer + ".";
        return {Step::State::Done, {}, "FlowCheck: " + said};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("FlowLoft", dn::FlowLoftCommand())
DN_COMMAND("FlowBlob", dn::FlowBlobCommand())
DN_COMMAND("FlowRibbon", dn::FlowRibbonCommand())
DN_COMMAND("ShellRoof", dn::ShellRoofCommand())
DN_COMMAND("RuledSrf", dn::RuledSrfCommand())
DN_COMMAND("Crumple", dn::CrumpleCommand())
DN_COMMAND("Planarize", dn::PlanarizeCommand())
DN_COMMAND("FlowCheck", dn::FlowCheckCommand())
