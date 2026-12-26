// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FilletEdgeCommand.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

#include "core/CurveMath.h"
#include "core/FilletEdge.h"
#include "core/Features.h"
#include "core/Interrupt.h"
#include "core/RemoveFeature.h"
#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

double s_radius = 1;    // kept while the program runs (docs/commands/fillet_edge.md, item 2)
double s_distance = 1;  // ChamferEdge's, kept apart from the radius (docs/commands/chamfer.md, item 3)
double s_blendDistance = 1;  // BlendEdge's (docs/commands/blend_edge.md, item 2)
std::atomic<bool> s_background{false};
// Batch 25D (docs/commands/fillet_variable.md, decision 4): kept while the program runs.
bool s_variable = false;
int s_chamferStyle = 0;  // 0 Equal, 1 TwoDistances, 2 DistanceAngle
double s_distance2 = 2;
double s_angle = 45;
bool s_flip = false;
const char* const kStyles[] = {"Equal", "TwoDistances", "DistanceAngle"};

// The steps a dragged size keeps to (docs/commands/fillet_drag.md, decision 5): Grid Snap's spacing while it is on
// (docs/commands/grid_snap.md, decision 7), else 0.1.
constexpr double kDragStep = 0.1;
double dragStep(const CommandContext& ctx)
{
    const double grid = ctx.gridSnapStep();
    return grid > 0 ? grid : kDragStep;
}

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

std::string number(double r)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", r);
    return buf;
}

std::string fixed(double r)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", r);
    return buf;
}

std::string lowerText(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

std::optional<bool> yesNo(const std::string& v)
{
    const std::string l = lowerText(v);
    if (l == "yes" || l == "y" || l == "on" || l == "true" || l == "1") return true;
    if (l == "no" || l == "n" || l == "off" || l == "false" || l == "0") return false;
    return std::nullopt;
}

// ---------------------------------------------------------------- FilletEdge, edit (card B-A)

// The Solid Tools button's "FilletEdge, edit": fillets already on solids made again with another radius (or taken off
// with 0). Pick one face of each fillet; its tangent chain of fillet faces is taken away and the faces round it extended
// until they meet (RemoveFeature's way, OCCT), and the sharp edges that gives are filleted again with the new radius.
// Card 36C (docs/commands/batch36_gaps.md): several chains in one edit (on one solid or several): click a face of each
// (a chain clicked again is taken out), then Enter or the radius. One undo step. A fillet's faces are recognised from
// the geometry (core/Features), so any fillet counts, not only FilletEdge's.
class FilletEditCommand : public Command {
public:
    const char* name() const override { return "FilletEdge"; }
    Step start(CommandContext&, const std::string&) override
    {
        if (!featureRemovalAvailable())
            return {Step::State::Cancelled, {}, "FilletEdge, edit needs OCCT (Open CASCADE), which this build of Sophicfire does not have."};
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Face || in.kind == Input::Kind::Faces) {
            if (m_asking) return cont(prompt(), "Type the new radius (0 takes the fillets off).");
            std::string said;
            if (in.kind == Input::Kind::Face) said = pick(ctx, ObjectId(in.object), in.part);
            else
                for (const auto& [obj, part] : in.parts) said = pick(ctx, ObjectId(obj), part);
            return cont(prompt(), said);
        }
        if (in.kind == Input::Kind::Enter) {
            // Choosing: on to the radius. Asked for the radius: the radius as it is, nothing to do.
            if (m_chains.empty() || m_asking) return {Step::State::Cancelled, {}, {}};
            m_asking = true;
            return cont(prompt());
        }
        if (m_chains.empty()) return cont(prompt(), "Click a face of the fillet to change.");
        const auto r = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!r || *r < 0) return cont(prompt(), "Type the new radius (0 takes the fillets off).");
        return apply(ctx, *r);
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        // The chosen chains' faces outlined.
        Preview pv;
        pv.highlight = true;
        for (const Chain& c : m_chains)
            if (const ON_Brep* b = brepOf(ctx, c.id))
                for (int f : c.faces)
                    if (f >= 0 && f < b->m_F.Count())
                        if (std::unique_ptr<ON_Brep> one(b->DuplicateFace(f, false)); one)
                            for (auto& piece : wireframe(*one)) pv.shapes.push_back(std::move(piece));
        return pv;
    }

private:
    struct Chain {
        ObjectId id = 0;
        std::vector<int> faces;
        double radius = 0;
        // Card 39C1: a variable fillet: its radius near each end (ra at pa, rb at pb); `radius` is the larger.
        bool variable = false;
        double ra = 0, rb = 0;
        ON_3dPoint pa, pb;
        // Its radius by a point (along pa -> pb), scaled.
        double radiusNear(const ON_3dPoint& p, double scale) const
        {
            const ON_3dVector d = pb - pa;
            const double t = d.LengthSquared() > 0 ? std::clamp(((p - pa) * d) / d.LengthSquared(), -0.25, 1.25) : 0.0;  // (a little past the ends, where the edge ends)
            return scale * (ra + t * (rb - ra));
        }
    };

    // A face clicked: its chain added, or taken out when it was chosen already. Returns what to say.
    std::string pick(CommandContext& ctx, ObjectId id, int part)
    {
        const double tol = ctx.doc.absoluteTolerance();
        const ON_Brep* b = brepOf(ctx, id);
        if (!b || part < 0 || part >= b->m_F.Count()) return "Click a face of a solid.";
        for (auto it = m_chains.begin(); it != m_chains.end(); ++it)
            if (it->id == id && std::find(it->faces.begin(), it->faces.end(), part) != it->faces.end()) {
                m_chains.erase(it);
                return "That fillet is taken out of the edit (" + chainsText() + " chosen).";
            }
        const std::vector<char> fillets = filletFaces(*b, tol);
        if (size_t(part) >= fillets.size() || !fillets[size_t(part)]) return "That face is not a fillet; click a rounded face.";
        Chain c;
        c.id = id;
        c.faces = filletChain(*b, part, tol);
        for (const Feature& f : recognizeFeatures(*b, tol).features)
            if (f.type == "fillet" && std::find(f.faces.begin(), f.faces.end(), part) != f.faces.end()) {
                for (const char* key : {"radius", "radius_max", "radius_start"})
                    if (const Info* r = f.info.get(key); r && c.radius <= 0) c.radius = r->number;
                // Card 39C1 (39C item 4): a variable one keeps its radius near each end, so the edit keeps it variable.
                const Info *ra = f.info.get("radius_start"), *rb = f.info.get("radius_end"), *pa = f.info.get("start"), *pb = f.info.get("end");
                if (ra && rb && pa && pb && pa->list.size() == 3 && pb->list.size() == 3) {
                    c.variable = true;
                    c.ra = ra->number, c.rb = rb->number;
                    c.pa = ON_3dPoint(pa->list[0].number, pa->list[1].number, pa->list[2].number);
                    c.pb = ON_3dPoint(pb->list[0].number, pb->list[1].number, pb->list[2].number);
                    c.radius = std::max(c.ra, c.rb);
                }
            }
        m_chains.push_back(std::move(c));
        return m_chains.size() == 1 ? std::string() : chainsText() + " chosen.";
    }

    std::string chainsText() const
    {
        if (m_chains.empty()) return "no fillets";
        return std::to_string(m_chains.size()) + (m_chains.size() == 1 ? " fillet" : " fillets");
    }

    // The radii as they were: "R 1" or "R 1, R 2" (each different one once).
    std::string oldRadii() const
    {
        std::vector<double> seen;
        std::string text;
        for (const Chain& c : m_chains) {
            if (std::any_of(seen.begin(), seen.end(), [&](double r) { return std::abs(r - c.radius) <= 1e-9; })) continue;
            seen.push_back(c.radius);
            text += (text.empty() ? "R " : ", R ") + (c.variable ? number(c.ra) + " to " + number(c.rb) : number(c.radius));
        }
        return text;
    }

    Step apply(CommandContext& ctx, double r)
    {
        const double tol = ctx.doc.absoluteTolerance();
        // Each solid's chosen chains taken off together.
        std::vector<ObjectId> ids;
        for (const Chain& c : m_chains)
            if (std::find(ids.begin(), ids.end(), c.id) == ids.end()) ids.push_back(c.id);
        std::map<ObjectId, std::unique_ptr<ON_Brep>> off;
        size_t faceCount = 0;
        FilletEdgeCommand::Request req;
        for (ObjectId id : ids) {
            const ON_Brep* b = brepOf(ctx, id);
            if (!b) return {Step::State::Cancelled, {}, "The solid is gone."};
            std::vector<int> faces;
            double before = 0;
            for (const Chain& c : m_chains)
                if (c.id == id) {
                    for (int f : c.faces)
                        if (std::find(faces.begin(), faces.end(), f) == faces.end()) faces.push_back(f);
                    before = std::max(before, c.radius);
                }
            std::sort(faces.begin(), faces.end());
            faceCount += faces.size();
            RemoveFeatureResult removed = removeFeatures(*b, faces, tol);
            if (!removed.brep) return {Step::State::Cancelled, {}, "The fillets could not be taken off: " + removed.why};
            if (r > tol) {
                // The sharp edges the removal made: those not lying along any edge the solid had, near where the fillets were.
                std::vector<int> sharp;
                const double reach = 3 * std::max(before, r);
                for (int ei = 0; ei < removed.brep->m_E.Count(); ++ei) {
                    const ON_BrepEdge& e = removed.brep->m_E[ei];
                    const ON_3dPoint mid = e.PointAt(e.Domain().Mid());
                    bool old = false;
                    for (int k = 0; k < b->m_E.Count() && !old; ++k) {
                        const ON_BrepEdge& o = b->m_E[k];
                        old = o.PointAt(closestParameter(o, mid)).DistanceTo(mid) <= 10 * tol;
                    }
                    if (old) continue;
                    bool near = false;
                    for (int f : faces) {
                        const ON_BrepFace& face = b->m_F[f];
                        for (int t = 0; t < face.m_li.Count() && !near; ++t) {
                            const ON_BrepLoop* loop = face.Loop(t);
                            for (int j = 0; loop && j < loop->m_ti.Count() && !near; ++j) {
                                const ON_BrepEdge* fe = loop->Trim(j)->Edge();
                                if (fe) near = fe->PointAt(closestParameter(*fe, mid)).DistanceTo(mid) <= reach;
                            }
                        }
                    }
                    if (near) sharp.push_back(ei);
                }
                if (sharp.empty())
                    return {Step::State::Cancelled, {}, "The fillets were taken off, but no sharp edge was found to fillet again."};
                req.edges[id] = sharp;
                for (int e : sharp) req.order.emplace_back(id, e);
                // Card 39C1 (39C item 4): a variable fillet made again variable: the typed radius is its largest, the
                // radius at each end scaled with it (edges near no variable chain get the typed radius all along).
                if (std::any_of(m_chains.begin(), m_chains.end(), [&](const Chain& c) { return c.id == id && c.variable; })) {
                    req.shaped = true;
                    for (int e : sharp) {
                        const ON_BrepEdge& edge = removed.brep->m_E[e];
                        const ON_3dPoint mid = edge.PointAt(edge.Domain().Mid());
                        const Chain* best = nullptr;
                        double bestD = 3 * std::max(before, r);
                        for (const Chain& c : m_chains) {
                            if (c.id != id || !c.variable) continue;
                            const ON_Line along(c.pa, c.pb);
                            double t = 0;
                            along.ClosestPointTo(mid, &t);
                            const double dd = along.PointAt(std::clamp(t, 0.0, 1.0)).DistanceTo(mid);
                            if (dd < bestD) bestD = dd, best = &c;
                        }
                        EdgeShape sh;
                        sh.edge = e;
                        const ON_3dPoint ends[2] = {edge.PointAtStart(), edge.PointAtEnd()};
                        if (!best) {
                            for (const ON_3dPoint& p : ends) sh.radii.emplace_back(p, r);
                        } else {
                            // At the edge's ends (the law run on past where the feature read it, a little inside).
                            const double oa = best->radiusNear(ends[0], 1), ob = best->radiusNear(ends[1], 1);
                            const double s = r / std::max({oa, ob, 1e-12});
                            sh.radii.emplace_back(ends[0], std::max(oa * s, 0.05 * r));
                            sh.radii.emplace_back(ends[1], std::max(ob * s, 0.05 * r));
                            m_oldEnds = {oa, ob}, m_newEnds = {sh.radii[0].second, sh.radii[1].second};
                        }
                        req.shapes[id].push_back(std::move(sh));
                    }
                }
            }
            off[id] = std::move(removed.brep);
        }
        // (Shaped for one solid: the others' edges shaped too, with the typed radius all along.)
        if (req.shaped)
            for (const auto& [id, edges] : req.edges) {
                if (req.shapes.count(id)) continue;
                for (int e : edges) {
                    EdgeShape sh;
                    sh.edge = e;
                    const ON_BrepEdge& edge = off.at(id)->m_E[e];
                    sh.radii = {{edge.PointAtStart(), r}, {edge.PointAtEnd(), r}};
                    req.shapes[id].push_back(std::move(sh));
                }
            }
        const std::string faces = std::to_string(faceCount) + (faceCount == 1 ? " face" : " faces");
        if (r <= tol) {
            for (auto& [id, brep] : off) ctx.doc.replace(id, *brep);
            if (m_chains.size() == 1) return {Step::State::Done, {}, "Fillet taken off (" + faces + ")."};
            return {Step::State::Done, {}, std::to_string(m_chains.size()) + " fillets taken off (" + faces + ")."};
        }
        for (auto& [id, brep] : off) req.breps[id] = std::shared_ptr<const ON_Brep>(brep.release());
        req.size = r;
        req.tol = tol;
        req.kernel = solidKernel();
        const FilletEdgeCommand::Outcome out = FilletEdgeCommand::compute(req);
        for (ObjectId id : ids) {
            const auto it = out.results.find(id);
            if (it == out.results.end() || !it->second || !out.good)
                return cont(prompt(), "The fillet could not be made with radius " + number(r) + (out.message.empty() ? "." : ": " + out.message));
        }
        for (ObjectId id : ids) ctx.doc.replace(id, *out.results.at(id));
        // Card 39C1: a variable one says its radii at both ends, before and after.
        std::string oldR = oldRadii(), newR = "R " + number(r);
        if (m_newEnds.first > 0) {
            auto g3 = [](double v) {
                char buf[32];
                std::snprintf(buf, sizeof buf, "%.3g", v);
                return std::string(buf);
            };
            if (m_chains.size() == 1) oldR = "R " + g3(m_oldEnds.first) + " to " + g3(m_oldEnds.second);
            newR = "R " + g3(m_newEnds.first) + " to " + g3(m_newEnds.second) + " (variable, the largest end " + number(r) + ")";
        }
        if (m_chains.size() == 1) return {Step::State::Done, {}, "Fillet changed from " + oldR + " to " + newR + "."};
        return {Step::State::Done, {}, std::to_string(m_chains.size()) + " fillets changed from " + oldR + " to " + newR +
                                           (ids.size() > 1 ? " (on " + std::to_string(ids.size()) + " solids)." : ".")};
    }

    Prompt prompt() const
    {
        Prompt p;
        if (m_chains.empty()) {
            p.text = "Select the fillets to change (click one face of each)";
            p.pickFaces = true;
        } else if (!m_asking) {
            p.text = "Select more fillets to change (" + chainsText() + " chosen), or type the new radius <" + number(m_chains[0].radius) +
                     ">. Press Enter for the radius";
            p.pickFaces = true;
        } else {
            p.text = "New radius <" + number(m_chains[0].radius) + ">. Type 0 to take the fillet" + (m_chains.size() > 1 ? "s" : "") + " off";
        }
        return p;
    }
    std::vector<Chain> m_chains;
    bool m_asking = false;  // the faces chosen (Enter): only the radius now
    std::pair<double, double> m_oldEnds{0, 0}, m_newEnds{0, 0};  // card 39C1: a variable fillet's end radii, before and after
};

}  // namespace

void FilletEdgeCommand::setBackground(bool on) { s_background = on; }

void FilletEdgeCommand::resetOptions()
{
    s_variable = false;
    s_chamferStyle = 0;
    s_distance2 = 2;
    s_angle = 45;
    s_flip = false;
}

FilletEdgeCommand::~FilletEdgeCommand()
{
    // The future's destructor waits for a computation still running; the request waiting is dropped.
    m_pending.reset();
}

double FilletEdgeCommand::rememberedSize(bool chamfer) { return chamfer ? s_distance : s_radius; }
void FilletEdgeCommand::setRememberedSize(bool chamfer, double size) { (chamfer ? s_distance : s_radius) = size; }

double& FilletEdgeCommand::size() const { return m_blend ? s_blendDistance : m_chamfer ? s_distance : s_radius; }

bool FilletEdgeCommand::variable() const { return live() && !m_chamfer && m_variable; }
int FilletEdgeCommand::chamferStyle() const { return m_style; }

double FilletEdgeCommand::arrowValue(const Arrow& a) const
{
    if (a.point >= 0 && size_t(a.point) < m_points.size()) return m_points[size_t(a.point)].r;
    return a.which == 1 ? s_distance2 : s_distance;
}

void FilletEdgeCommand::setArrowValue(const Arrow& a, double v)
{
    if (a.point >= 0 && size_t(a.point) < m_points.size()) m_points[size_t(a.point)].r = v;
    else if (a.which == 1) s_distance2 = v;
    else s_distance = v;
}

std::string FilletEdgeCommand::arrowText(const Arrow& a) const
{
    if (a.point >= 0) return "R " + fixed(arrowValue(a));
    if (chamferStyle() == 2) return "D " + fixed(s_distance) + " / " + number(s_angle) + "\u00b0";
    return std::string(a.which == 1 ? "D2 " : "D1 ") + fixed(arrowValue(a));
}

void FilletEdgeCommand::syncPoints(const CommandContext& ctx)
{
    std::vector<VarPoint> kept;
    for (const auto& [id, ei] : m_edges) {
        const ON_Brep* b = brepOf(ctx, id);
        if (!b || ei < 0 || ei >= b->m_E.Count()) continue;
        const ON_BrepEdge& e = b->m_E[ei];
        for (int end = 0; end < 2; ++end) {
            const int v = e.m_vi[end];
            if (v < 0) continue;
            if (std::any_of(kept.begin(), kept.end(), [&](const VarPoint& p) { return p.id == id && p.vertex == v; })) continue;
            VarPoint p;
            p.id = id;
            p.edge = ei;
            p.vertex = v;
            p.t = end;
            p.r = s_radius;
            for (const auto& old : m_points)
                if (old.id == id && old.vertex == v) p.r = old.r;
            kept.push_back(p);
        }
    }
    for (const auto& old : m_points)
        if (old.vertex < 0 && std::find(m_edges.begin(), m_edges.end(), std::make_pair(old.id, old.edge)) != m_edges.end())
            kept.push_back(old);
    m_points = std::move(kept);
}

double FilletEdgeCommand::radiusAt(const CommandContext& ctx, ObjectId id, int edge, double t) const
{
    const ON_Brep* b = brepOf(ctx, id);
    if (!b || edge < 0 || edge >= b->m_E.Count()) return s_radius;
    const ON_BrepEdge& e = b->m_E[edge];
    std::vector<std::pair<double, double>> known;
    for (const auto& p : m_points) {
        if (p.id != id) continue;
        if (p.vertex >= 0) {
            if (p.vertex == e.m_vi[0]) known.emplace_back(0.0, p.r);
            if (p.vertex == e.m_vi[1]) known.emplace_back(1.0, p.r);
        } else if (p.edge == edge) {
            known.emplace_back(p.t, p.r);
        }
    }
    if (known.empty()) return s_radius;
    std::sort(known.begin(), known.end());
    if (t <= known.front().first) return known.front().second;
    for (size_t i = 1; i < known.size(); ++i)
        if (t <= known[i].first) {
            const double span = known[i].first - known[i - 1].first;
            return span > 0 ? known[i - 1].second + (known[i].second - known[i - 1].second) * (t - known[i - 1].first) / span
                            : known[i].second;
        }
    return known.back().second;
}

Prompt FilletEdgeCommand::prompt() const
{
    const std::string v = verb();
    const double s_radius = size();
    Prompt p;
    switch (m_stage) {
    case Stage::Edges:
        if (live()) {
            p.text = m_edges.empty() ? "Select edges to " + v
                                     : "Select edges to " + v + ", drag the arrow or type a " + (m_chamfer ? "distance" : "radius") +
                                           ". Press Enter to " + v;
            p.options = {{sizeName(), number(s_radius)}, {"Type", m_chamfer ? "Chamfer" : "Fillet"}};
            // Batch 25D (docs/commands/fillet_variable.md).
            if (!m_chamfer) {
                p.options.push_back({"Variable", m_variable ? "Yes" : "No"});
                if (m_variable) {
                    p.options.push_back({"AddPoint", ""});
                    p.options.push_back({"Reset", ""});
                    if (!m_edges.empty()) {
                        // Batch 30C: the ends' radii typed as well as dragged.
                        p.options.push_back({"StartRadius", ""});
                        p.options.push_back({"EndRadius", ""});
                        p.text = "Select edges to fillet, drag the arrows at their ends, type a radius, or StartRadius=r EndRadius=r "
                                 "(each edge's start and end, as list_edges gives them). Press Enter to fillet";
                    }
                }
            } else {
                p.options.push_back({"Style", kStyles[m_style]});
                if (m_style == 1) p.options.push_back({"Distance2", number(s_distance2)});
                if (m_style == 2) p.options.push_back({"Angle", number(s_angle)});
                if (m_style != 0) p.options.push_back({"Flip", ""});
            }
            p.tabTyped = "Type";
            p.edgeChains = true;
            std::vector<std::uint64_t> skip;
            for (const auto& e : m_edges)
                if (std::find(skip.begin(), skip.end(), e.first) == skip.end()) skip.push_back(e.first);
            if (shaped()) {
                for (const auto& a : m_arrows)
                    p.moreHandles.push_back({a.base, a.base + arrowValue(a) * a.dir, a.dir, skip});
            } else if (m_handle.valid()) {
                Prompt::DragHandle h{m_handle.base, m_handle.tip(s_radius), m_handle.dir, {}};
                for (const auto& e : m_edges)
                    if (std::find(h.skipSnaps.begin(), h.skipSnaps.end(), e.first) == h.skipSnaps.end()) h.skipSnaps.push_back(e.first);
                p.dragHandle = std::move(h);
            }
        } else {
            p.text = m_edges.empty() ? "Select edges to " + v : "Select edges to " + v + ". Press Enter when done";
            p.options = {{sizeName(), number(s_radius)}};
        }
        p.pickEdges = true;
        p.enterAfterOptions = m_deferFinish;  // card 39H3: the runner's Enter once the options typed with the name are given
        break;
    case Stage::Radius:
        if (m_asking == Asking::Distance2) p.text = "Second chamfer distance <" + number(s_distance2) + ">";
        else if (m_asking == Asking::Angle) p.text = "Chamfer angle in degrees <" + number(s_angle) + ">";
        else p.text = std::string(m_blend ? "Blend distance <" : m_chamfer ? "Chamfer distance <" : "Fillet radius <") + number(s_radius) + ">";
        break;
    case Stage::AddPoint:
        p.text = "Point on a chosen edge to set a radius at";
        p.curveUnderCursor = true;
        break;
    case Stage::Confirm:
        p.text = "Press Enter to " + v;
        p.options = {{sizeName(), number(s_radius)}};
        break;
    }
    return p;
}

Step FilletEdgeCommand::start(CommandContext& ctx, const std::string& args)
{
    // Card B-A: "edit", a fillet already made changed (FilletEditCommand above).
    if (!m_chamfer && !m_blend && lowerText(args) == "edit") {
        m_editSub = std::make_unique<FilletEditCommand>();
        return m_editSub->start(ctx, args);
    }
    // The options as last left (batch 25D): taken now, written back as they change.
    m_variable = s_variable;
    m_style = s_chamferStyle;
    m_flip = s_flip;
    // Edges picked before the command (Ctrl+Shift click, docs/commands/fillet_drag.md) are its first edges; BlendEdge's too
    // since card 34D (select_parts then BlendEdge, as an AI client does).
    const auto before = ctx.doc.edgeParts();
    ctx.doc.clearSelection();
    if (!before.empty()) {
        addEdges(ctx, before);
        // Card 39H3: with a size given next (Radius=2 with the name, or a number) it finishes without another Enter.
        m_prepicked = !m_edges.empty();
        m_deferFinish = m_prepicked && ctx.optionsWaiting;
        if (m_deferFinish) return cont(prompt());  // the preview once the options are given
        return cont(prompt(), refresh(ctx, true));
    }
    return cont(prompt());
}

std::optional<Step> FilletEdgeCommand::finishIfReady(CommandContext& ctx)
{
    m_sizeGiven = true;
    if (!m_prepicked || m_edges.empty() || m_stage == Stage::AddPoint) return std::nullopt;
    if (m_deferFinish) {  // the other options first: the runner's Enter after them finishes (no preview made meanwhile)
        m_stage = Stage::Edges;
        return cont(prompt());
    }
    if (shaped()) return std::nullopt;
    m_stage = Stage::Edges;
    refresh(ctx, false);
    wait();
    const std::string did = m_lastMessage;
    Step s = apply(ctx);
    if (s.state == Step::State::Done && !did.empty()) s.message = did + " " + s.message;
    return s;
}

FilletEdgeCommand::Request FilletEdgeCommand::request(const CommandContext& ctx) const
{
    Request r;
    r.size = size();
    r.chamfer = m_chamfer;
    r.blend = m_blend;
    r.tol = ctx.doc.absoluteTolerance();
    r.kernel = solidKernel();
    for (const auto& [id, ei] : m_edges) {
        const Object* o = ctx.doc.find(id);
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b) continue;
        // The document's own brep, kept alive (and unchanged: geometry is replaced, never edited) while it is worked on.
        if (!r.breps.count(id)) r.breps[id] = std::shared_ptr<const ON_Brep>(o->geometry, b);
        r.edges[id].push_back(ei);
        r.order.emplace_back(id, ei);
        if (!shaped() || ei < 0 || ei >= b->m_E.Count()) continue;
        // Batch 25D: the edge as OCCT is to shape it.
        r.shaped = true;
        EdgeShape sh;
        sh.edge = ei;
        const ON_BrepEdge& e = b->m_E[ei];
        if (variable()) {
            for (const auto& p : m_points) {
                if (p.id != id) continue;
                if (p.vertex >= 0 && (p.vertex == e.m_vi[0] || p.vertex == e.m_vi[1]))
                    sh.radii.emplace_back(b->m_V[p.vertex].point, p.r);
                else if (p.vertex < 0 && p.edge == ei)
                    sh.radii.emplace_back(e.PointAt(e.Domain().ParameterAt(p.t)), p.r);
            }
            if (sh.radii.empty()) sh.radii.emplace_back(e.PointAtStart(), s_radius);
        } else {
            int face = firstChamferFace(*b, ei);
            if (face >= 0 && m_flip && e.m_ti.Count() == 2) {
                const int slot = edgeFaceSlot(*b, ei, face);
                face = b->m_T[e.m_ti[1 - std::max(slot, 0)]].FaceIndexOf();
            }
            if (face < 0 && e.m_ti.Count() > 0) face = b->m_T[e.m_ti[0]].FaceIndexOf();
            sh.face = face;
            sh.d1 = s_distance;
            sh.d2 = m_style == 1 ? s_distance2 : s_distance;
            sh.angle = m_style == 2 ? s_angle : 0;
        }
        r.shapes[id].push_back(std::move(sh));
    }
    return r;
}

FilletEdgeCommand::Outcome FilletEdgeCommand::compute(const Request& r)
{
    const auto t0 = std::chrono::steady_clock::now();
    Outcome o;
    o.size = r.size;
    o.chamfer = r.chamfer;
    size_t done = 0, asked = 0;
    std::string why, fallback;
    std::vector<std::string> notes;
    std::set<std::string> kernels;
    for (const auto& [id, edges] : r.edges) {
        auto it = r.breps.find(id);
        if (it == r.breps.end()) continue;
        const ON_Brep& b = *it->second;
        asked += edges.size();
        EdgeRoundResult f;
        if (r.blend) {
            static_cast<FilletResult&>(f) = blendEdges(b, edges, r.size, r.tol);
            f.kernel = "Sophicfire";
        } else if (r.shaped) {
            const auto sh = r.shapes.find(id);
            f = shapeEdges(b, sh != r.shapes.end() ? sh->second : std::vector<EdgeShape>{}, r.chamfer, r.tol);
        } else {
            f = roundEdges(b, edges, r.size, r.chamfer, r.tol, r.kernel);
        }
        kernels.insert(f.kernel);
        if (fallback.empty()) fallback = f.fallback;
        for (const auto& n : f.notes) notes.push_back(n);
        for (int e : f.failed) o.failed.emplace_back(id, e);
        done += edges.size() - std::min(edges.size(), f.failed.size());
        if (!f.why.empty() && why.empty()) why = f.why[0];
        if (f.brep) o.results[id] = std::shared_ptr<const ON_Brep>(f.brep.release());
    }
    o.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    o.good = asked > 0 && o.failed.empty() && o.results.size() == r.edges.size();
    for (const auto& k : kernels) o.kernel += (o.kernel.empty() ? "" : "+") + k;
    const std::string past = r.blend ? "blended" : r.chamfer ? "chamfered" : "filleted";
    std::string msg = std::to_string(done) + (done == 1 ? " edge " : " edges ") + past;
    if (!o.failed.empty()) {
        if (!why.empty() && why.back() == '.') why.pop_back();
        msg += ", " + std::to_string(o.failed.size()) + " could not be: " + why;
        // Which of the edges as chosen (batch 25D, docs/commands/fillet_variable.md).
        std::string which;
        for (size_t i = 0; i < r.order.size(); ++i)
            if (std::find(o.failed.begin(), o.failed.end(), r.order[i]) != o.failed.end())
                which += (which.empty() ? "" : ", ") + std::to_string(i + 1);
        if (!which.empty() && r.order.size() > 1)
            msg += std::string(" (chosen edge") + (o.failed.size() > 1 ? "s " : " ") + which + ")";
    }
    msg += ".";
    if (r.shaped && why == kShapingNeedsOcct) {
        o.message = "Variable radii and chamfers with two distances or an angle need OCCT, which is not in this build.";
        return o;
    }
    if (!r.blend && !o.kernel.empty()) {
        char ms[32];
        std::snprintf(ms, sizeof ms, "%.0f ms", o.ms);
        msg += " Kernel: " + o.kernel + " (" + ms + (fallback.empty() ? "" : "; " + fallback) + ").";
    }
    if (!o.failed.empty() && !r.blend) msg += " Those edges are shown in red.";
    if (!notes.empty()) msg += " Note: " + notes[0];
    o.message = msg;
    return o;
}

void FilletEdgeCommand::adopt(Outcome o) const
{
    m_haveOutcome = true;
    m_lastMs = o.ms;
    m_kernel = o.kernel;
    m_lastMessage = o.message;
    m_failed = o.failed;
    m_bad = !o.good;
    // A size that cannot be made keeps the last preview that could (docs/commands/fillet_drag.md).
    if (o.good || !live()) m_results = std::move(o.results);
}

void FilletEdgeCommand::wait() const
{
    while (m_running) {
        Outcome o = m_running->get();
        m_running.reset();
        adopt(std::move(o));
        if (m_pending) {
            m_running = std::async(std::launch::async, &FilletEdgeCommand::compute, std::move(*m_pending));
            m_pending.reset();
        }
    }
}

bool FilletEdgeCommand::poll(std::string& message)
{
    if (!m_running || m_running->wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
    Outcome o = m_running->get();
    m_running.reset();
    adopt(std::move(o));
    if (m_pending) {
        m_running = std::async(std::launch::async, &FilletEdgeCommand::compute, std::move(*m_pending));
        m_pending.reset();
    } else if (m_sayWhenDone) {
        message = previewLine();
        m_sayWhenDone = false;
    }
    return true;
}

std::string FilletEdgeCommand::refresh(CommandContext& ctx, bool say)
{
    if (m_edges.empty()) {
        m_pending.reset();
        m_results.clear();
        m_failed.clear();
        m_bad = false;
        m_haveOutcome = false;
        return {};
    }
    Request r = request(ctx);
    // In the background for a person dragging the radius; a step run under a time limit (a form language's fillet: 25 s a
    // step) computes here, on the thread whose limit it is: on the other thread the kernels never saw the limit and one
    // fillet ran 52 s (OCCT to its own 30 s, then ours), three tries of it 100 s.
    if (live() && s_background && !interruptScopeOpen()) {
        m_sayWhenDone = say;
        if (m_running) m_pending = std::move(r);
        else m_running = std::async(std::launch::async, &FilletEdgeCommand::compute, std::move(r));
        return {};
    }
    wait();
    adopt(compute(r));
    return say ? previewLine() : std::string();
}

// Batch 31C (docs/commands/ai_native_plan_check.md): what the preview would do, said so: while the command still waits
// the history must not read as if the edges were already filleted ("Preview: 4 edges filleted ... Enter applies it.").
std::string FilletEdgeCommand::previewLine() const
{
    if (m_lastMessage.empty() || m_results.empty()) return m_lastMessage;
    return "Preview: " + m_lastMessage + " Enter applies it.";
}

void FilletEdgeCommand::updateHandle(const CommandContext& ctx)
{
    m_handle = {};
    // On the last edge picked that has two faces.
    for (auto it = m_edges.rbegin(); it != m_edges.rend(); ++it)
        if (const ON_Brep* b = brepOf(ctx, it->first)) {
            m_handle = edgeHandle(*b, it->second);
            if (m_handle.valid()) break;
        }
    // Batch 25D: Variable's arrows (one at each point), ChamferEdge's along the faces of the last edge picked.
    syncPoints(ctx);
    m_arrows.clear();
    if (variable()) {
        for (size_t i = 0; i < m_points.size(); ++i) {
            const VarPoint& p = m_points[i];
            const ON_Brep* b = brepOf(ctx, p.id);
            if (!b) continue;
            const EdgeHandle h = edgeHandleAt(*b, p.edge, p.t);
            if (!h.valid()) continue;
            Arrow a;
            a.base = p.vertex >= 0 ? b->m_V[p.vertex].point : h.base;
            a.dir = h.dir;
            a.id = p.id;
            a.edge = p.edge;
            a.point = int(i);
            m_arrows.push_back(a);
        }
    } else if (shaped()) {
        for (auto it = m_edges.rbegin(); it != m_edges.rend(); ++it) {
            const ON_Brep* b = brepOf(ctx, it->first);
            ON_3dPoint at;
            ON_3dVector in[2];
            if (!b || !edgeFaceDirections(*b, it->second, 0.5, at, in)) continue;
            int slot = std::max(0, edgeFaceSlot(*b, it->second, firstChamferFace(*b, it->second)));
            if (m_flip) slot = 1 - slot;
            Arrow a;
            a.base = at;
            a.dir = in[slot];
            a.id = it->first;
            a.edge = it->second;
            m_arrows.push_back(a);
            if (m_style == 1) {
                a.dir = in[1 - slot];
                a.which = 1;
                m_arrows.push_back(a);
            }
            break;
        }
    }
    if (m_active >= int(m_arrows.size())) m_active = -1;
}

void FilletEdgeCommand::addEdges(const CommandContext& ctx, const std::vector<std::pair<ObjectId, int>>& edges)
{
    for (const auto& [id, ei] : edges) {
        const ON_Brep* b = brepOf(ctx, id);
        const auto key = std::make_pair(ObjectId(id), ei);
        if (b && ei >= 0 && ei < b->m_E.Count() && std::find(m_edges.begin(), m_edges.end(), key) == m_edges.end())
            m_edges.push_back(key);
    }
    updateHandle(ctx);
}

Step FilletEdgeCommand::apply(CommandContext& ctx)
{
    wait();
    if (live() && (m_bad || m_results.empty())) {
        const std::string what = m_chamfer ? "chamfer" : "fillet";
        return cont(prompt(), "Cannot " + what + " with this " + (m_chamfer ? "distance" : "radius") + ": " + m_lastMessage);
    }
    if (m_results.empty())
        return cont(prompt(), m_blend     ? "Nothing to blend with these edges and this distance."
                              : m_chamfer ? "Nothing to chamfer with these edges and this distance."
                                          : "Nothing to fillet with these edges and this radius.");
    std::vector<ObjectId> made;
    for (const auto& [id, b] : m_results)
        if (ctx.doc.replace(id, *b)) made.push_back(id);
    ctx.doc.setSelection(made);
    std::string msg = std::to_string(made.size()) + (made.size() == 1 ? " object " : " objects ") +
                      (m_blend ? "blended." : m_chamfer ? "chamfered." : "filleted.");
    if (live() && !m_kernel.empty()) msg += " Kernel: " + m_kernel + ".";
    return {Step::State::Done, {}, msg};
}

Step FilletEdgeCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_editSub) return m_editSub->input(ctx, in);
    if (in.kind == Input::Kind::Escape) {
        if (m_stage == Stage::AddPoint) {
            m_stage = Stage::Edges;
            return cont(prompt());
        }
        if (m_stage == Stage::Radius) {
            m_stage = live() || m_results.empty() ? Stage::Edges : Stage::Confirm;
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    switch (m_stage) {
    case Stage::Edges:
        if (in.kind == Input::Kind::Edge) {
            const ON_Brep* b = in.object ? brepOf(ctx, in.object) : nullptr;
            if (!b || in.part < 0 || in.part >= b->m_E.Count()) return cont(prompt());
            const auto key = std::make_pair(ObjectId(in.object), in.part);
            m_prepicked = false;  // card 39H3: edges chosen here: Enter applies, as before
            if (live() && in.text == "chain") {
                // A double click: the edge and those tangent to it end to end (docs/commands/fillet_drag.md).
                std::vector<std::pair<ObjectId, int>> chain;
                for (int e : tangentEdgeChain(*b, in.part)) chain.emplace_back(ObjectId(in.object), e);
                addEdges(ctx, chain);
                return cont(prompt(), refresh(ctx, true));
            }
            auto it = std::find(m_edges.begin(), m_edges.end(), key);
            if (it == m_edges.end()) m_edges.push_back(key);
            else m_edges.erase(it);
            m_active = -1;
            updateHandle(ctx);
            if (!live()) {
                m_failed.clear();
                return cont(prompt());
            }
            return cont(prompt(), refresh(ctx, true));
        }
        if (in.kind == Input::Kind::Edges) {
            // A box: its edges are added (none dropped).
            m_prepicked = false;
            std::vector<std::pair<ObjectId, int>> boxed;
            for (const auto& [id, ei] : in.parts) boxed.emplace_back(ObjectId(id), ei);
            addEdges(ctx, boxed);
            if (!live()) {
                m_failed.clear();
                return cont(prompt());
            }
            return cont(prompt(), refresh(ctx, true));
        }
        if (in.kind == Input::Kind::Drag && live() && (shaped() ? !m_arrows.empty() : m_handle.valid())) {
            // The arrow dragged (docs/commands/fillet_drag.md): the size follows along the arrow's line, in steps of 0.1 (Grid
            // Snap's spacing while it is on) unless Option (Alt) is held; an object snap gives its distance from the edge.
            // Batch 25D: with several arrows (`text` "arrow N"), the one pressed sets its own value.
            const bool free = ctx.held() & CommandContext::HeldOption;
            const double least = std::max(10 * ctx.doc.absoluteTolerance(), 1e-6);
            if (in.part == 0) {
                m_prepicked = false;  // card 39H3: the size dragged: Enter applies
                m_dragArrow = -1;
                if (shaped()) {
                    int n = 0;
                    if (in.text.rfind("arrow ", 0) == 0) n = std::atoi(in.text.c_str() + 6);
                    if (n < 0 || n >= int(m_arrows.size())) return cont(prompt());
                    m_dragArrow = n;
                    m_active = n;
                }
            }
            const Arrow* arrow = shaped() && m_dragArrow >= 0 && m_dragArrow < int(m_arrows.size()) ? &m_arrows[size_t(m_dragArrow)] : nullptr;
            if (shaped() && !arrow) return cont(prompt());
            EdgeHandle h = m_handle;
            if (arrow) {
                h.base = arrow->base;
                h.dir = arrow->dir;
            }
            const auto value = [&]() { return arrow ? arrowValue(*arrow) : size(); };
            if (in.part == 0) {
                m_dragging = true;
                m_grabSize = value();
                m_grabAlong = ctx.cursorRay ? alongHandle(h, *ctx.cursorRay) : 0;
                return cont(prompt());
            }
            if (!m_dragging) return cont(prompt());
            double s = value();
            if (in.point.IsValid()) {
                const auto [id, ei] = arrow ? std::make_pair(arrow->id, arrow->edge) : m_edges.back();
                if (const ON_Brep* b = brepOf(ctx, id)) s = distanceToEdge(*b, ei, in.point);
                s = std::max(s, least);
            } else if (ctx.cursorRay) {
                s = snapSize(m_grabSize + alongHandle(h, *ctx.cursorRay) - m_grabAlong, free ? 0 : dragStep(ctx), least);
            }
            const bool changed = std::abs(s - value()) > 1e-12;
            if (arrow) setArrowValue(*arrow, s);
            else size() = s;
            if (in.part == 2) {
                m_dragging = false;
                if (changed || !m_haveOutcome) return cont(prompt(), refresh(ctx, true));
                // The size of the last move: its line once its work is done (said now if it is).
                if (m_running || m_pending) {
                    m_sayWhenDone = true;
                    return cont(prompt());
                }
                return cont(prompt(), m_lastMessage);
            }
            if (changed) refresh(ctx, false);
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text && live()) {
            // Batch 25D: the options, also as Name=Value.
            const size_t eq = in.text.find('=');
            bool handled = false;
            Step st = option(ctx, eq == std::string::npos ? in.text : in.text.substr(0, eq),
                             eq == std::string::npos ? std::string() : in.text.substr(eq + 1), handled);
            if (handled) return st;
        }
        if (in.kind == Input::Kind::Text && isOption(in.text, sizeName())) {
            m_stage = Stage::Radius;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text && live())
            if (auto r = parseNumber(in.text); r && *r > ctx.doc.absoluteTolerance()) {
                // A number typed (while dragging, or any time): the size; with several arrows, the current one's (Variable
                // with none current: every point's).
                if (shaped() && m_active >= 0 && m_active < int(m_arrows.size())) {
                    setArrowValue(m_arrows[size_t(m_active)], *r);
                } else {
                    size() = *r;
                    // Batch 30C: every point's, Variable on or not (points made while it was off kept the radius remembered from
                    // the last run, so "Radius=2 Variable=Yes" filleted with that one).
                    for (auto& p : m_points) p.r = *r;
                    if (auto done = finishIfReady(ctx)) return *done;
                }
                return cont(prompt(), refresh(ctx, true));
            }
        if (in.kind == Input::Kind::Text && !live()) {
            // Card 39H3: BlendEdge takes its size at the edge prompt too (Radius=r, or a number), and with edges picked
            // before it, finishes then.
            const size_t eq = in.text.find('=');
            const bool named = eq != std::string::npos && isOption(in.text.substr(0, eq), sizeName());
            const auto r = parseNumber(named ? in.text.substr(eq + 1) : in.text);
            if ((named || r) && !(r && *r > ctx.doc.absoluteTolerance()))
                return cont(prompt(), "The distance must be a positive number.");
            if (r) {
                const bool same = std::abs(size() - *r) < 1e-12;
                size() = *r;
                m_failed.clear();
                if (auto done = finishIfReady(ctx)) return *done;
                if (!same || !named) return cont(prompt(), std::string("Blend distance ") + number(*r) + ".");
                return cont(prompt());
            }
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_edges.empty()) return {Step::State::Cancelled, {}, {}};
            if (m_deferFinish) {
                // Card 39H3: the runner's Enter after the options typed with the name. A size among them finishes the
                // command; without one it stops here and asks (as does a shaped one: its arrows' values come next).
                m_deferFinish = false;
                if (!m_sizeGiven) {
                    const std::string seen = refresh(ctx, true);
                    return cont(prompt(), (seen.empty() ? std::string() : seen + " ") + "The picked edges are chosen: type the " + (m_chamfer ? "distance" : "radius") +
                                              " (" + sizeName() + "=r or a number) to " + verb() + " them, or press Enter for " + number(size()) + ".");
                }
                if (shaped()) return cont(prompt(), refresh(ctx, true));
                if (auto done = finishIfReady(ctx)) return *done;
                return cont(prompt());
            }
            if (live()) return apply(ctx);
            const std::string msg = refresh(ctx, true);
            // Card 34D (docs/commands/ai_freeform.md, gap 3): nothing could be blended: the command ends (it used to wait
            // for more edges, holding the command line), saying why; the solid is unchanged.
            if (!m_failed.empty() && m_results.empty())
                return {Step::State::Cancelled, {}, (msg.empty() ? std::string("Nothing could be made.") : msg) + " Nothing was changed."};
            if (m_results.empty()) return cont(prompt(), msg);
            m_stage = Stage::Confirm;
            return cont(prompt(), msg);
        }
        return cont(prompt(), live() ? "Click edges of polysurfaces (or drag a box over them), drag the arrow or type a size, then press Enter."
                                     : "Click edges of polysurfaces (or drag a box over them), then press Enter.");
    case Stage::Radius: {
        if (in.kind == Input::Kind::Enter) {
            m_asking = Asking::Size;
            m_stage = live() || m_results.empty() ? Stage::Edges : Stage::Confirm;
            return cont(prompt());
        }
        const auto r = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (m_asking == Asking::Angle) {
            if (!r || !(*r > 0 && *r < 90)) return cont(prompt(), "The angle must be between 0 and 90 degrees.");
            s_angle = *r;
            m_asking = Asking::Size;
            m_stage = Stage::Edges;
            updateHandle(ctx);
            return cont(prompt(), refresh(ctx, true));
        }
        if (!r || !(*r > ctx.doc.absoluteTolerance()))
            return cont(prompt(), m_chamfer ? "The distance must be a positive number." : "The radius must be a positive number.");
        if (m_asking == Asking::Distance2) {
            s_distance2 = *r;
            m_asking = Asking::Size;
            m_stage = Stage::Edges;
            return cont(prompt(), refresh(ctx, true));
        }
        size() = *r;
        // Batch 30C: every point's, Variable on or not (points made while it was off kept the radius remembered from
        // the last run, so "Radius=2 Variable=Yes" filleted with that one).
        for (auto& p : m_points) p.r = *r;
        if (auto done = finishIfReady(ctx)) return *done;
        if (live()) {
            m_stage = Stage::Edges;
            return cont(prompt(), refresh(ctx, true));
        }
        if (m_results.empty()) {
            m_stage = Stage::Edges;
            return cont(prompt());
        }
        m_stage = Stage::Confirm;
        return cont(prompt(), refresh(ctx, true));
    }
    case Stage::AddPoint: {
        // Batch 25D: a point on a chosen edge (clicked on it, or typed) gets its own radius.
        if (in.kind == Input::Kind::Enter) {
            m_stage = Stage::Edges;
            return cont(prompt());
        }
        ObjectId id = 0;
        int edge = -1;
        ON_3dPoint at = in.point;
        Input::Kind kind = in.kind;
        if (in.kind == Input::Kind::Text)
            if (auto typed = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
                at = *typed;
                kind = Input::Kind::Point;
            }
        if (in.kind == Input::Kind::Edge && std::find(m_edges.begin(), m_edges.end(), std::make_pair(ObjectId(in.object), in.part)) != m_edges.end()) {
            id = in.object;
            edge = in.part;
        } else if (kind == Input::Kind::Point && at.IsValid()) {
            double best = ON_DBL_MAX;
            for (const auto& [oid, ei] : m_edges)
                if (const ON_Brep* b = brepOf(ctx, oid)) {
                    const double d = distanceToEdge(*b, ei, at);
                    if (d < best) best = d, id = oid, edge = ei;
                }
            const ON_Brep* b = id ? brepOf(ctx, id) : nullptr;
            const double near = b ? std::max(1e-3 * b->BoundingBox().Diagonal().Length(), 10 * ctx.doc.absoluteTolerance()) : 0;
            if (!(best <= near)) edge = -1;
        }
        const ON_Brep* b = edge >= 0 ? brepOf(ctx, id) : nullptr;
        if (!b || !at.IsValid()) return cont(prompt(), "Click on one of the chosen edges (or type a point on one).");
        const ON_BrepEdge& e = b->m_E[edge];
        const double te = closestParameter(e, at);
        const double t = e.Domain().NormalizedParameterAt(te);
        m_stage = Stage::Edges;
        // At an end: that end's arrow becomes the current one.
        for (int end = 0; end < 2; ++end)
            if (std::abs(t - end) < 1e-3)
                for (size_t i = 0; i < m_arrows.size(); ++i)
                    if (m_arrows[i].point >= 0 && m_points[size_t(m_arrows[i].point)].vertex == e.m_vi[end] &&
                        m_points[size_t(m_arrows[i].point)].id == id) {
                        m_active = int(i);
                        return cont(prompt(), "That is the end of the edge: drag its arrow or type its radius.");
                    }
        VarPoint p;
        p.id = id;
        p.edge = edge;
        p.t = t;
        p.r = radiusAt(ctx, id, edge, t);
        m_points.push_back(p);
        updateHandle(ctx);
        for (size_t i = 0; i < m_arrows.size(); ++i)
            if (m_arrows[i].point == int(m_points.size()) - 1) m_active = int(i);
        const std::string msg = refresh(ctx, true);
        return cont(prompt(), "Point added (R " + fixed(p.r) + "): drag its arrow or type its radius." + (msg.empty() ? "" : " " + msg));
    }
    case Stage::Confirm:
        if (in.kind == Input::Kind::Enter) return apply(ctx);
        if (in.kind == Input::Kind::Text && isOption(in.text, sizeName())) {
            m_stage = Stage::Radius;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text)
            if (auto r = parseNumber(in.text); r && *r > ctx.doc.absoluteTolerance()) {
                size() = *r;
                return cont(prompt(), refresh(ctx, true));
            }
        return cont(prompt(), m_chamfer ? "Press Enter to chamfer, or change the distance." : "Press Enter to fillet, or change the radius.");
    }
    return cont(prompt());
}

Step FilletEdgeCommand::option(CommandContext& ctx, const std::string& name, const std::string& value, bool& handled)
{
    handled = true;
    const double tol = ctx.doc.absoluteTolerance();
    const auto positive = [&]() -> std::optional<double> {
        auto r = parseNumber(value);
        if (r && *r > tol) return r;
        return std::nullopt;
    };
    if (isOption(name, sizeName())) {
        if (value.empty()) {
            m_asking = Asking::Size;
            m_stage = Stage::Radius;
            return cont(prompt());
        }
        const auto r = positive();
        if (!r) return cont(prompt(), m_chamfer ? "The distance must be a positive number." : "The radius must be a positive number.");
        size() = *r;
        // Batch 30C: every point's, Variable on or not (points made while it was off kept the radius remembered from
        // the last run, so "Radius=2 Variable=Yes" filleted with that one).
        for (auto& p : m_points) p.r = *r;
        if (auto done = finishIfReady(ctx)) return *done;
        return cont(prompt(), refresh(ctx, true));
    }
    if (isOption(name, "Type")) {
        // Tab: fillet <-> chamfer, the size carried over (docs/commands/fillet_drag.md, decision 4).
        const double s = size();
        m_chamfer = !m_chamfer;
        size() = s;
        m_active = -1;
        updateHandle(ctx);
        return cont(prompt(), refresh(ctx, true));
    }
    if (!m_chamfer && isOption(name, "Variable")) {
        bool on = !m_variable;
        if (!value.empty()) {
            const auto yn = yesNo(value);
            if (!yn) return cont(prompt(), "Variable is Yes or No.");
            on = *yn;
        }
        m_variable = s_variable = on;
        m_active = -1;
        updateHandle(ctx);
        std::string msg = refresh(ctx, true);
        if (on && !occtShapingAvailable())
            msg = "Variable radii need OCCT, which is not in this build: nothing can be made with Variable=Yes.";
        return cont(prompt(), msg);
    }
    // Batch 30C (docs/commands/ai_native_schema.md): the ends' radii typed, for every chosen edge at once: its start and its
    // end as list_edges gives them (an MCP client or a script cannot drag the arrows).
    if (!m_chamfer && m_variable && (isOption(name, "StartRadius") || isOption(name, "EndRadius")) && name.size() >= 2) {
        const bool atStart = isOption(name, "StartRadius");
        if (m_edges.empty()) return cont(prompt(), "Choose the edges first.");
        const auto r = positive();
        if (!r) return cont(prompt(), std::string(atStart ? "StartRadius" : "EndRadius") + "=<radius>: a positive number.");
        syncPoints(ctx);
        for (const auto& [id, ei] : m_edges) {
            const ON_Brep* b = brepOf(ctx, id);
            if (!b || ei < 0 || ei >= b->m_E.Count()) continue;
            const int v = b->m_E[ei].m_vi[atStart ? 0 : 1];
            for (auto& p : m_points)
                if (p.id == id && p.vertex == v) p.r = *r;
        }
        m_active = -1;
        updateHandle(ctx);
        return cont(prompt(), refresh(ctx, true));
    }
    if (!m_chamfer && m_variable && isOption(name, "AddPoint")) {
        if (m_edges.empty()) return cont(prompt(), "Choose the edges first.");
        m_stage = Stage::AddPoint;
        return cont(prompt());
    }
    if (!m_chamfer && m_variable && isOption(name, "Reset")) {
        m_points.erase(std::remove_if(m_points.begin(), m_points.end(), [](const VarPoint& p) { return p.vertex < 0; }), m_points.end());
        for (auto& p : m_points) p.r = s_radius;
        m_active = -1;
        updateHandle(ctx);
        return cont(prompt(), refresh(ctx, true));
    }
    if (m_chamfer && isOption(name, "Style")) {
        int style = (m_style + 1) % 3;
        if (!value.empty()) {
            style = -1;
            for (int i = 0; i < 3; ++i)
                if (isOption(value, kStyles[i])) style = i;
            if (style < 0) return cont(prompt(), "Style is Equal, TwoDistances or DistanceAngle.");
        }
        m_style = s_chamferStyle = style;
        m_active = -1;
        updateHandle(ctx);
        std::string msg = refresh(ctx, true);
        if (style != 0 && !occtShapingAvailable())
            msg = "Chamfers with two distances or an angle need OCCT, which is not in this build.";
        return cont(prompt(), msg);
    }
    if (m_chamfer && m_style == 1 && isOption(name, "Distance2")) {
        if (value.empty()) {
            m_asking = Asking::Distance2;
            m_stage = Stage::Radius;
            return cont(prompt());
        }
        const auto r = positive();
        if (!r) return cont(prompt(), "The distance must be a positive number.");
        s_distance2 = *r;
        return cont(prompt(), refresh(ctx, true));
    }
    if (m_chamfer && m_style == 2 && isOption(name, "Angle")) {
        if (value.empty()) {
            m_asking = Asking::Angle;
            m_stage = Stage::Radius;
            return cont(prompt());
        }
        const auto r = parseNumber(value);
        if (!r || !(*r > 0 && *r < 90)) return cont(prompt(), "The angle must be between 0 and 90 degrees.");
        s_angle = *r;
        updateHandle(ctx);
        return cont(prompt(), refresh(ctx, true));
    }
    if (m_chamfer && m_style != 0 && isOption(name, "Flip")) {
        bool on = !m_flip;
        if (!value.empty()) {
            const auto yn = yesNo(value);
            if (!yn) return cont(prompt(), "Flip is Yes or No.");
            on = *yn;
        }
        m_flip = s_flip = on;
        updateHandle(ctx);
        return cont(prompt(), refresh(ctx, true));
    }
    handled = false;
    return cont(prompt());
}

Preview FilletEdgeCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    if (m_editSub) return m_editSub->preview(ctx, cursor);
    Preview pv;
    if (!live()) {
        if (m_stage == Stage::Confirm || (m_stage == Stage::Radius && !m_results.empty())) {
            for (const auto& [id, b] : m_results)
                for (auto& piece : wireframe(*b)) pv.shapes.push_back(std::move(piece));
            return pv;
        }
        // The chosen edges stand out (those meeting at a corner, after Enter, as well).
        for (const auto& [id, ei] : m_edges)
            if (const ON_Brep* b = brepOf(ctx, id); b && ei >= 0 && ei < b->m_E.Count())
                if (ON_Curve* c = b->m_E[ei].DuplicateCurve()) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c));
        pv.highlight = true;
        return pv;
    }
    // FilletEdge, ChamferEdge: the result as it would be (the last that could be made), the chosen edges called out (those
    // that cannot be done in red), and the arrow with the size beside it.
    for (const auto& [id, b] : m_results)
        for (auto& piece : wireframe(*b)) pv.shapes.push_back(std::move(piece));
    PreviewMarks chosen, failed;
    chosen.color = ON_Color(31, 111, 235);
    chosen.width = 2.4f;
    failed.color = ON_Color(220, 30, 30);
    for (const auto& [id, ei] : m_edges)
        if (const ON_Brep* b = brepOf(ctx, id); b && ei >= 0 && ei < b->m_E.Count())
            if (ON_Curve* c = b->m_E[ei].DuplicateCurve()) {
                const bool bad = std::find(m_failed.begin(), m_failed.end(), std::make_pair(id, ei)) != m_failed.end();
                (bad ? failed : chosen).curves.push_back(std::shared_ptr<const ON_Curve>(c));
            }
    if (!chosen.curves.empty()) pv.marks.push_back(std::move(chosen));
    if (!failed.curves.empty()) pv.marks.push_back(std::move(failed));
    if (shaped() && !m_edges.empty() && !m_arrows.empty()) {
        // Batch 25D: an arrow at each of Variable's points, or along each face for ChamferEdge's distances.
        for (size_t i = 0; i < m_arrows.size(); ++i) {
            const Arrow& a = m_arrows[i];
            Preview::Handle h;
            h.base = a.base;
            h.tip = a.base + arrowValue(a) * a.dir;
            h.text = arrowText(a);
            h.bad = m_bad;
            h.active = int(i) == m_active;
            pv.moreHandles.push_back(h);
        }
        const size_t shown = m_active >= 0 ? size_t(m_active) : 0;
        pv.readout = pv.moreHandles[shown].text + (m_kernel.empty() ? std::string() : "  " + m_kernel) +
                     (m_running ? std::string("  …") : m_haveOutcome ? "  " + fixed(m_lastMs) + " ms" : std::string());
    } else if (m_handle.valid() && !m_edges.empty()) {
        Preview::Handle h;
        h.base = m_handle.base;
        h.tip = m_handle.tip(size());
        h.text = std::string(m_chamfer ? "D " : "R ") + fixed(size());
        h.bad = m_bad;
        pv.handle = h;
        pv.readout = h.text + (m_kernel.empty() ? std::string() : "  " + m_kernel) +
                     (m_running ? std::string("  …") : m_haveOutcome ? "  " + fixed(m_lastMs) + " ms" : std::string());
    }
    return pv;
}

}  // namespace dn
