// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 34D (docs/commands/ai_freeform.md, 硬表面): Groove, Recess, FilletChain (see HardSurfaceCommands.h).
#include "HardSurfaceCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/FilletDrag.h"
#include "core/PointInput.h"
#include "core/SolidKernel.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string num(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}
const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

// The options: remembered between runs (each command its own), typed Name=Value, or the name and then the value.
struct Opt {
    const char* name;
    double* number;      // a number option, or
    EdgeFinish* finish;  // Edge=None|Fillet|Chamfer|Blend
    const char* what;    // said when a value is refused
};

// One typed text against the options: "" taken (or asks for the value: `pending` set), "?" not an option, else why not.
std::string takeOption(const std::string& text, const std::vector<Opt>& opts, std::string& pending)
{
    std::string name = text, value;
    if (const size_t eq = text.find('='); eq != std::string::npos) name = text.substr(0, eq), value = text.substr(eq + 1);
    const std::string n = lower(name);
    if (n.empty()) return "?";
    const Opt* hit = nullptr;
    for (const Opt& o : opts)
        if (n == lower(o.name)) hit = &o;
    if (!hit)
        for (const Opt& o : opts)
            if (n.size() >= 2 && lower(o.name).rfind(n, 0) == 0) {
                if (hit) return "?";
                hit = &o;
            }
    if (!hit) return "?";
    if (value.empty()) {
        if (hit->finish) {  // stepped round
            *hit->finish = EdgeFinish((int(*hit->finish) + 1) % 4);
            return {};
        }
        pending = hit->name;
        return {};
    }
    if (hit->finish) {
        if (!parseEdgeFinish(value, *hit->finish)) return std::string(hit->name) + " is None, Fillet, Chamfer or Blend.";
        return {};
    }
    const auto v = parseNumber(value);
    if (!v) return std::string(hit->name) + ": " + hit->what;
    *hit->number = *v;
    return {};
}

std::vector<OptionState> shown(const std::vector<Opt>& opts)
{
    std::vector<OptionState> out;
    for (const Opt& o : opts) out.push_back({o.name, o.finish ? edgeFinishName(*o.finish) : num(*o.number)});
    return out;
}

// A pending option's value typed on its own.
std::string takePending(const std::string& text, const std::vector<Opt>& opts, std::string& pending)
{
    const std::string name = pending;
    pending.clear();
    for (const Opt& o : opts)
        if (name == o.name) {
            const auto v = parseNumber(text);
            if (!v) return std::string(o.name) + ": " + o.what;
            *o.number = *v;
            return {};
        }
    return {};
}

std::string finishWord(EdgeFinish f)
{
    switch (f) {
    case EdgeFinish::Fillet: return "filleted";
    case EdgeFinish::Chamfer: return "chamfered";
    case EdgeFinish::Blend: return "blended (G2)";
    default: return "left sharp";
    }
}

// ------------------------------------------------------------------------------------------------- Groove
double g_width = 2, g_depth = 1, g_edgeSize = 0, g_floor = 0;
EdgeFinish g_edge = EdgeFinish::None;

std::vector<Opt> grooveOpts(EdgeFinish* edge)
{
    return {{"Width", &g_width, nullptr, "a width greater than 0"},
            {"Depth", &g_depth, nullptr, "a depth greater than 0"},
            {"Edge", nullptr, edge, ""},
            {"EdgeSize", &g_edgeSize, nullptr, "the lips' radius or chamfer, 0 or more"},
            {"FloorRadius", &g_floor, nullptr, "the floor's radius, 0 or more"}};
}

}  // namespace

Prompt GrooveCommand::prompt() const
{
    Prompt p;
    p.options = shown(grooveOpts(const_cast<EdgeFinish*>(&m_edge)));
    if (!m_pending.empty()) {
        p.text = m_pending + " <" + num(m_pending == "Width" ? g_width : m_pending == "Depth" ? g_depth : m_pending == "EdgeSize" ? g_edgeSize : g_floor) + ">";
        p.options.clear();
        return p;
    }
    switch (m_stage) {
    case Stage::Solid:
        p.text = "Select the solid to cut the groove in";
        p.selectObjects = true;
        p.selectKinds = SelectPolysurfaces | SelectSurfaces;
        break;
    case Stage::Curve:
        p.text = "Select the curve the groove runs along (on the solid's surface)";
        p.pickCurve = true;
        break;
    case Stage::Settings: p.text = "Press Enter to cut the groove"; break;
    }
    return p;
}

Step GrooveCommand::start(CommandContext& ctx, const std::string&)
{
    m_edge = g_edge;
    for (ObjectId id : ctx.doc.selected()) {
        if (const ON_Brep* b = brepOf(ctx, id); b && b->IsSolid() && !m_solid) m_solid = id;
        else if (curveOf(ctx, id)) m_curves.push_back(id);
    }
    ctx.doc.clearSelection();
    if (m_solid && !m_curves.empty()) {
        m_stage = Stage::Settings;
        if (!ctx.optionsWaiting) return run(ctx);
        Prompt p = prompt();
        p.enterAfterOptions = true;
        return cont(p);
    }
    m_stage = m_solid ? Stage::Curve : Stage::Solid;
    return cont(prompt());
}

Step GrooveCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (!m_pending.empty()) {
            m_pending.clear();
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    const auto opts = grooveOpts(const_cast<EdgeFinish*>(&m_edge));
    if (!m_pending.empty() && in.kind == Input::Kind::Text) return cont(prompt(), takePending(in.text, opts, m_pending));
    if (!m_pending.empty() && in.kind == Input::Kind::Enter) {
        m_pending.clear();
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text) {
        const std::string why = takeOption(in.text, opts, m_pending);
        if (why == "?") return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt(), why);
    }
    switch (m_stage) {
    case Stage::Solid:
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select a closed solid, then press Enter.");
        for (ObjectId id : ctx.doc.selected()) {
            if (const ON_Brep* b = brepOf(ctx, id); b && b->IsSolid() && !m_solid) m_solid = id;
            else if (curveOf(ctx, id)) m_curves.push_back(id);
        }
        ctx.doc.clearSelection();
        if (!m_solid) return {Step::State::Cancelled, {}, "Groove needs a closed solid (a closed polysurface)."};
        m_stage = m_curves.empty() ? Stage::Curve : Stage::Settings;
        return cont(prompt());
    case Stage::Curve:
        if (in.kind == Input::Kind::Curve && in.object && curveOf(ctx, ObjectId(in.object))) {
            m_curves.push_back(ObjectId(in.object));
            m_stage = Stage::Settings;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter && !m_curves.empty()) {
            m_stage = Stage::Settings;
            return cont(prompt());
        }
        return cont(prompt(), "Pick the curve the groove runs along.");
    case Stage::Settings:
        if (in.kind == Input::Kind::Enter) return run(ctx);
        return cont(prompt());
    }
    return cont(prompt());
}

Step GrooveCommand::run(CommandContext& ctx)
{
    const double tol = ctx.doc.absoluteTolerance();
    if (!(g_width > tol) || !(g_depth > tol)) return cont(prompt(), "Give the groove a Width and a Depth greater than 0.");
    if (m_edge != EdgeFinish::None && !(g_edgeSize > tol)) return cont(prompt(), "Give EdgeSize= (the lips' radius or chamfer) for Edge=" + std::string(edgeFinishName(m_edge)) + ".");
    const ON_Brep* body = brepOf(ctx, m_solid);
    if (!body) return {Step::State::Cancelled, {}, "The solid is gone."};
    GrooveOptions o;
    o.width = g_width, o.depth = g_depth, o.lips = m_edge, o.lipSize = g_edgeSize, o.floorRadius = g_floor;
    std::unique_ptr<ON_Brep> cur(new ON_Brep(*body));
    std::string msg;
    int n = 0;
    for (ObjectId cid : m_curves) {
        const ON_Curve* c = curveOf(ctx, cid);
        if (!c) continue;
        GrooveResult r = cutGroove(*cur, *c, o, tol);
        if (!r.brep) return {Step::State::Cancelled, {}, "No groove was cut: " + r.why + " Nothing was changed."};
        ++n;
        msg += (msg.empty() ? "" : " ") + std::string("Groove ") + std::to_string(n) + ": " + r.text() + ".";
        if (r.lipEdges) {
            msg += " Lips: " + std::to_string(r.lipEdges) + " edges " + finishWord(o.lips);
            if (o.lips != EdgeFinish::None) msg += " " + num(o.lipSize);
            // Card 37B (a_hard_15): what the chamfer made, measured (flat or not, how wide, at what angle).
            if (o.lips == EdgeFinish::Chamfer && r.chamfer.faces) msg += ": " + r.chamfer.text();
            msg += ".";
        }
        if (o.floorRadius > 0) msg += " Floor: " + std::to_string(r.floorEdges) + " edges filleted " + num(o.floorRadius) + ".";
        if (r.rounding.faces)
            msg += std::string(o.lips == EdgeFinish::Chamfer && !(o.floorRadius > 0) ? " Chamfer (" : " Rounding (") + r.kernel + "): " + r.rounding.text() + ".";
        for (const auto& note : r.notes) msg += " Note: " + note + ".";
        cur = std::move(r.brep);
    }
    if (!n) return {Step::State::Cancelled, {}, "No curve to cut along."};
    g_edge = m_edge;  // remembered once it has run
    ctx.doc.replace(m_solid, *cur);
    ctx.doc.setSelection({m_solid});
    return {Step::State::Done, {}, msg};
}

// ------------------------------------------------------------------------------------------------- Recess
namespace {
double r_depth = 1, r_margin = 1, r_draft = 0, r_edgeSize = 0, r_floor = 0;
EdgeFinish r_edge = EdgeFinish::None;

std::vector<Opt> recessOpts(EdgeFinish* edge)
{
    return {{"Depth", &r_depth, nullptr, "a number (negative: a pad raised)"},
            {"Margin", &r_margin, nullptr, "how far inside the face's border, more than 0"},
            {"Draft", &r_draft, nullptr, "degrees the walls lean, 0 to 60"},
            {"Edge", nullptr, edge, ""},
            {"EdgeSize", &r_edgeSize, nullptr, "the rim's radius or chamfer, 0 or more"},
            {"FloorRadius", &r_floor, nullptr, "the floor's radius, 0 or more"}};
}
}  // namespace

Prompt RecessCommand::prompt() const
{
    Prompt p;
    if (!m_pending.empty()) {
        p.text = m_pending + " <" +
                 num(m_pending == "Depth" ? r_depth : m_pending == "Margin" ? r_margin : m_pending == "Draft" ? r_draft : m_pending == "EdgeSize" ? r_edgeSize : r_floor) + ">";
        return p;
    }
    p.text = m_region ? "Select the flat face the outline lies on" : "Select a flat face to recess";
    p.pickFaces = true;
    p.options = shown(recessOpts(const_cast<EdgeFinish*>(&m_edge)));
    return p;
}

Step RecessCommand::start(CommandContext& ctx, const std::string&)
{
    m_edge = r_edge;
    for (ObjectId id : ctx.doc.selected())
        if (const ON_Curve* c = curveOf(ctx, id); c && c->IsClosed()) m_region = id;
    ctx.doc.clearSelection();
    return cont(prompt());
}

Step RecessCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (!m_pending.empty()) {
            m_pending.clear();
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    const auto opts = recessOpts(const_cast<EdgeFinish*>(&m_edge));
    if (!m_pending.empty() && in.kind == Input::Kind::Text) return cont(prompt(), takePending(in.text, opts, m_pending));
    if (in.kind == Input::Kind::Text) {
        const std::string why = takeOption(in.text, opts, m_pending);
        if (why == "?") return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt(), why);
    }
    if (in.kind == Input::Kind::Face && in.object && in.part >= 0) return run(ctx, ObjectId(in.object), in.part);
    if (in.kind == Input::Kind::Enter) {
        m_pending.clear();
        return cont(prompt(), "Pick the face to recess.");
    }
    return cont(prompt());
}

Step RecessCommand::run(CommandContext& ctx, ObjectId id, int face)
{
    const double tol = ctx.doc.absoluteTolerance();
    const ON_Brep* body = brepOf(ctx, id);
    if (!body) return cont(prompt(), "Pick a face of a solid.");
    RecessOptions o;
    o.depth = r_depth, o.margin = r_margin, o.draft = r_draft, o.rim = m_edge, o.rimSize = r_edgeSize, o.floorRadius = r_floor;
    if (o.rim != EdgeFinish::None && !(o.rimSize > tol)) return cont(prompt(), "Give EdgeSize= for Edge=" + std::string(edgeFinishName(o.rim)) + ".");
    const ON_Curve* region = m_region ? curveOf(ctx, m_region) : nullptr;
    RecessResult r = recessFace(*body, face, region, o, tol);
    if (!r.brep) return {Step::State::Cancelled, {}, "No recess was made: " + r.why + " Nothing was changed."};
    r_edge = m_edge;  // remembered once it has run
    ctx.doc.replace(id, *r.brep);
    ctx.doc.setSelection({id});
    std::string msg = std::string(o.depth < 0 ? "Pad raised " : "Recess pressed in ") + num(std::abs(o.depth)) + " on face " + std::to_string(face) +
                      (region ? " inside the curve" : " inside its border inset " + num(o.margin)) + (o.draft > 0 ? ", walls drafted " + num(o.draft) + " deg" : "") +
                      ": " + r.text() + ". Rim: " + std::to_string(r.rimEdges) + " edges " + finishWord(o.rim) + (o.rim != EdgeFinish::None ? " " + num(o.rimSize) : "") +
                      (o.rim == EdgeFinish::Chamfer && r.chamfer.faces ? ": " + r.chamfer.text() : std::string()) + ".";
    if (o.floorRadius > 0) msg += " Floor: " + std::to_string(r.floorEdges) + " edges filleted " + num(o.floorRadius) + ".";
    if (r.rounding.faces)
        msg += std::string(o.rim == EdgeFinish::Chamfer && !(o.floorRadius > 0) ? " Chamfer (" : " Rounding (") + r.kernel + "): " + r.rounding.text() + ".";
    for (const auto& n : r.notes) msg += " Note: " + n + ".";
    return {Step::State::Done, {}, msg};
}

// ------------------------------------------------------------------------------------------------- FilletChain
namespace {
double c_radius = 1, c_end = 0;
EdgeFinish c_type = EdgeFinish::Fillet;

std::vector<Opt> chainOpts(EdgeFinish* type)
{
    return {{"Radius", &c_radius, nullptr, "a radius greater than 0"},
            {"EndRadius", &c_end, nullptr, "the radius at the chain's end (0: the same as Radius)"},
            {"Type", nullptr, type, ""}};
}
}  // namespace

Prompt FilletChainCommand::prompt() const
{
    Prompt p;
    if (!m_pending.empty()) {
        p.text = m_pending + " <" + num(m_pending == "Radius" ? c_radius : c_end) + ">";
        return p;
    }
    p.options = shown(chainOpts(const_cast<EdgeFinish*>(&m_type)));
    if (!m_preEdges.empty()) {
        p.text = "Press Enter to finish " + m_preWhat + " (" + std::to_string(m_preEdges.size()) + " edges)";
        return p;
    }
    p.text = "Select an edge (it and the edges tangent to it) or a face (the edges round it)";
    p.pickEdges = true;
    p.pickFaces = true;
    return p;
}

Step FilletChainCommand::start(CommandContext& ctx, const std::string&)
{
    m_type = c_type;
    // Card 37B (a_hard_12): edges and faces picked before the command (select_parts, Ctrl+Shift click) are its chains:
    // each edge with the edges tangent to it, each face's edges round it; several separate chains in one go.
    const auto edges = ctx.doc.edgeParts();
    const auto faces = ctx.doc.faceParts();
    if (edges.empty() && faces.empty()) return cont(prompt());
    const ObjectId id = !edges.empty() ? edges[0].first : faces[0].first;
    const ON_Brep* b = brepOf(ctx, id);
    ctx.doc.clearSelection();
    if (!b) return cont(prompt(), "The picked parts are not on a polysurface: pick an edge or a face.");
    std::vector<int> all;
    int nEdges = 0, nFaces = 0, other = 0;
    auto add = [&](const std::vector<int>& chain) {
        for (int e : chain)
            if (std::find(all.begin(), all.end(), e) == all.end()) all.push_back(e);
    };
    for (const auto& [oid, e] : edges) {
        if (oid != id) { ++other; continue; }
        if (e < 0 || e >= b->m_E.Count()) continue;
        add(tangentEdgeChain(*b, e));
        ++nEdges;
    }
    for (const auto& [oid, f] : faces) {
        if (oid != id) { ++other; continue; }
        if (f < 0 || f >= b->m_F.Count()) continue;
        add(faceLoopEdges(*b, f));
        ++nFaces;
    }
    if (all.empty()) return cont(prompt(), "There are no edges between two faces there.");
    m_preId = id;
    m_preEdges = all;
    m_preWhat.clear();
    if (nEdges) m_preWhat = "the tangent chains of " + std::to_string(nEdges) + (nEdges == 1 ? " picked edge" : " picked edges");
    if (nFaces) m_preWhat += (m_preWhat.empty() ? "" : " and ") + std::string("the edges round ") + std::to_string(nFaces) + (nFaces == 1 ? " picked face" : " picked faces");
    std::string note;
    if (other) note = "Only object " + std::to_string(id) + "'s parts are taken (" + std::to_string(other) + " on other objects left out).";
    if (!ctx.optionsWaiting) {
        Prompt p = prompt();
        return cont(p, note);
    }
    Prompt p = prompt();
    p.enterAfterOptions = true;  // options typed with the name, then it runs
    return cont(p, note);
}

Step FilletChainCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (!m_pending.empty()) {
            m_pending.clear();
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    const auto opts = chainOpts(const_cast<EdgeFinish*>(&m_type));
    if (!m_pending.empty() && in.kind == Input::Kind::Text) return cont(prompt(), takePending(in.text, opts, m_pending));
    if (in.kind == Input::Kind::Text) {
        std::string why = takeOption(in.text, opts, m_pending);
        if (why == "?") return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        if (m_type == EdgeFinish::None) m_type = EdgeFinish::Fillet;  // stepping round: there is no "None" here
        return cont(prompt(), why);
    }
    if (!m_preEdges.empty() && in.kind == Input::Kind::Enter) return run(ctx, m_preId, m_preEdges, m_preWhat);
    if ((in.kind == Input::Kind::Edge || in.kind == Input::Kind::Face) && in.object && in.part >= 0) {
        const ON_Brep* b = brepOf(ctx, ObjectId(in.object));
        if (!b) return cont(prompt(), "Pick an edge or a face of a polysurface.");
        if (in.kind == Input::Kind::Edge) {
            if (in.part >= b->m_E.Count()) return cont(prompt());
            return run(ctx, ObjectId(in.object), tangentEdgeChain(*b, in.part), "the tangent chain of edge " + std::to_string(in.part));
        }
        if (in.part >= b->m_F.Count()) return cont(prompt());
        return run(ctx, ObjectId(in.object), faceLoopEdges(*b, in.part), "the edges round face " + std::to_string(in.part));
    }
    if (in.kind == Input::Kind::Enter) return cont(prompt(), "Pick an edge or a face.");
    return cont(prompt());
}

Step FilletChainCommand::run(CommandContext& ctx, ObjectId id, const std::vector<int>& edges, const std::string& what)
{
    const double tol = ctx.doc.absoluteTolerance();
    const ON_Brep* b = brepOf(ctx, id);
    if (!b || edges.empty()) return cont(prompt(), "There are no edges between two faces there.");
    if (!(c_radius > tol)) return cont(prompt(), "The radius must be greater than 0.");
    const bool variable = c_end > tol && std::abs(c_end - c_radius) > tol;
    if (variable && m_type != EdgeFinish::Fillet) return cont(prompt(), "EndRadius (a variable size) goes with Type=Fillet only.");
    EdgeRoundResult f;
    const auto chains = separateChains(*b, edges);  // card 37B: several separate chains in one go
    if (variable) {
        std::vector<EdgeShape> shapes;
        for (const auto& ch : chains)
            for (auto& sh : chainShapes(*b, ch, {c_radius, c_end})) shapes.push_back(std::move(sh));
        f = shapeEdges(*b, shapes, false, tol);
    } else {
        f = finishEdges(*b, edges, m_type, c_radius, tol);
    }
    const double L = chainLength(*b, edges);
    if (!f.brep || !f.failed.empty()) {
        const std::string why = f.why.empty() ? "the kernel made nothing" : f.why[0];
        return {Step::State::Cancelled, {}, "The chain (" + std::to_string(edges.size()) + " edges, " + what + ") could not be " +
                                                finishWord(m_type) + ": " + why + " Nothing was changed."};
    }
    const RoundingReport rep = roundingReport(*b, *f.brep, tol);
    c_type = m_type;  // remembered once it has run
    ctx.doc.replace(id, *f.brep);
    ctx.doc.setSelection({id});
    std::string msg = std::to_string(edges.size()) + (edges.size() == 1 ? " edge (" : " edges (") + what +
                      (chains.size() > 1 ? ", " + std::to_string(chains.size()) + " separate chains" : std::string()) + ", " + num(L) + " long) " +
                      finishWord(m_type) + " " + (variable ? "from " + num(c_radius) + " to " + num(c_end) + (chains.size() > 1 ? " along each chain" : "") : num(c_radius)) +
                      ". Kernel: " + f.kernel + ". " + rep.text() + ".";
    for (const auto& n : f.notes) msg += " Note: " + n + ".";
    return {Step::State::Done, {}, msg};
}

// ------------------------------------------------------------------------------------------------- MirrorFeature
namespace {
int s_plane = 0;  // 0 X (the YZ plane), 1 Y, 2 Z: remembered (taken at the start, kept when it runs)
double m_margin = 0;  // 0: 2 % of the feature's size
const char* planeName(int p) { return p == 0 ? "X" : p == 1 ? "Y" : "Z"; }
}  // namespace

Prompt MirrorFeatureCommand::prompt() const
{
    Prompt p;
    if (!m_pending.empty()) {
        p.text = "Margin <" + num(m_margin) + "> (0: 2 % of the feature's size)";
        return p;
    }
    p.text = m_faces.empty() ? "Select the faces of the feature to mirror (a rib, a boss and its hole)"
                             : "Select more faces of the feature, or press Enter to mirror it";
    p.pickFaces = true;
    p.options = {{"Plane", planeName(m_planeSel)}, {"Margin", num(m_margin)}};
    return p;
}

Step MirrorFeatureCommand::start(CommandContext& ctx, const std::string&)
{
    m_planeSel = s_plane;
    ctx.doc.clearSelection();
    return cont(prompt());
}

Step MirrorFeatureCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (!m_pending.empty()) {
            m_pending.clear();
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    if (!m_pending.empty() && in.kind == Input::Kind::Text) {
        m_pending.clear();
        const auto v = parseNumber(in.text);
        if (!v || *v < 0) return cont(prompt(), "The margin is 0 or more.");
        m_margin = *v;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text) {
        std::string name = in.text, value;
        if (const size_t eq = in.text.find('='); eq != std::string::npos) name = in.text.substr(0, eq), value = in.text.substr(eq + 1);
        const std::string n = lower(name), v = lower(value);
        if (n.size() >= 2 && std::string("plane").rfind(n, 0) == 0) {
            if (v.empty()) m_planeSel = (m_planeSel + 1) % 3;
            else if (v == "x" || v == "yz") m_planeSel = 0;
            else if (v == "y" || v == "zx" || v == "xz") m_planeSel = 1;
            else if (v == "z" || v == "xy") m_planeSel = 2;
            else return cont(prompt(), "Plane is X (the YZ plane, across x), Y or Z, through the solid's middle.");
            return cont(prompt());
        }
        if (n.size() >= 2 && std::string("margin").rfind(n, 0) == 0) {
            if (value.empty()) {
                m_pending = "Margin";
                return cont(prompt());
            }
            const auto x = parseNumber(value);
            if (!x || *x < 0) return cont(prompt(), "The margin is 0 or more.");
            m_margin = *x;
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    auto add = [&](ObjectId id, int face) -> std::string {
        const ON_Brep* b = brepOf(ctx, id);
        if (!b || face < 0 || face >= b->m_F.Count()) return "Pick faces of a solid.";
        if (m_id && id != m_id) return "The faces must all be of one solid.";
        m_id = id;
        if (std::find(m_faces.begin(), m_faces.end(), face) == m_faces.end()) m_faces.push_back(face);
        return {};
    };
    if (in.kind == Input::Kind::Face && in.object) return cont(prompt(), add(ObjectId(in.object), in.part));
    if (in.kind == Input::Kind::Faces) {
        std::string why;
        for (const auto& [obj, f] : in.parts)
            if (const std::string w = add(ObjectId(obj), f); !w.empty() && why.empty()) why = w;
        return cont(prompt(), why);
    }
    if (in.kind == Input::Kind::Enter) {
        if (m_faces.empty()) return {Step::State::Cancelled, {}, "No faces were picked: nothing was mirrored."};
        return run(ctx);
    }
    return cont(prompt());
}

Step MirrorFeatureCommand::run(CommandContext& ctx)
{
    const double tol = ctx.doc.absoluteTolerance();
    const ON_Brep* b = brepOf(ctx, m_id);
    if (!b) return {Step::State::Cancelled, {}, "The solid is gone."};
    ON_BoundingBox box = facesBox(*b, m_faces, 0);
    const double margin = m_margin > 0 ? m_margin : std::max(10 * tol, 0.02 * box.Diagonal().Length());
    box = facesBox(*b, m_faces, margin);
    const ON_3dPoint mid = b->BoundingBox().Center();
    ON_3dVector n(m_planeSel == 0, m_planeSel == 1, m_planeSel == 2);
    const ON_Plane plane(mid, n);
    MirrorRegionResult r = mirrorRegion(*b, box, plane, tol);
    if (!r.brep) return {Step::State::Cancelled, {}, "The feature was not mirrored: " + r.why + " Nothing was changed."};
    s_plane = m_planeSel;  // remembered once it has run
    ctx.doc.replace(m_id, *r.brep);
    ctx.doc.setSelection({m_id});
    return {Step::State::Done, {}, std::to_string(m_faces.size()) + (m_faces.size() == 1 ? " face" : " faces") + " mirrored across the plane " +
                                       planeName(m_planeSel) + " = " + num(m_planeSel == 0 ? mid.x : m_planeSel == 1 ? mid.y : mid.z) + ": " + r.text() + "."};
}

}  // namespace dn
