// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SubD editing (docs/commands/subd_edit.md): InsertEdge, InsertEdgeloop, InsertEdgering, InsertPoint, MergeFaces,
// Bridge, Fill, Stitch, ExtrudeSubD, OffsetSubD, Bevel, subdivide, SubDExpandEdges, Crease, RemoveCrease,
// AlignVertices, AppendtoSubD, SingleSubDface and RepairSubD; and DNURBS's own SubDCap, SubDSplit and SubDLoopCut
// (docs/commands/subd_extrude_cap.md, docs/commands/subd_cut_loopcut.md).
//
// Each changes the SubD's control net (core/SubDNet.h) and puts the SubD made from it in place of the old one; the
// parts are picked with Cmd+Shift before the command, or while it asks for them. With a symmetry on (Reflect,
// Radiate) the parts' copies on the other side are changed alike.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <optional>
#include <set>

#include "core/SubDView.h"
#include "core/AlignShapes.h"
#include "core/BevelSegments.h"
#include "core/CageTopology.h"
#include "core/Command.h"
#include "core/CursorWidth.h"
#include "core/GenRecord.h"
#include "core/PointInput.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDMirrorEdit.h"
#include "core/SubDPicking.h"
#include "core/SubDRelax.h"
#include "core/SubDRegions.h"
#include "core/SubDShape.h"
#include "core/SubDSmoothEdit.h"
#include "core/SubDSymmetry.h"
#include "core/Tr.h"

namespace dn {

namespace {

Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step more(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool startsWith(const std::string& word, const std::string& typed) { return !typed.empty() && lower(word).rfind(lower(typed), 0) == 0; }
std::string plural(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
std::pair<std::string, std::string> keyValue(const std::string& text)
{
    const auto eq = text.find('=');
    return {text.substr(0, eq), eq == std::string::npos ? std::string() : text.substr(eq + 1)};
}

const ON_SubD* subdOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
}

std::string kindsText(unsigned kinds)
{
    std::vector<std::string> w;
    if (kinds & SubDPickFaces) w.push_back("faces");
    if (kinds & SubDPickEdges) w.push_back("edges");
    if (kinds & SubDPickVertices) w.push_back("vertices");
    std::string out;
    for (size_t i = 0; i < w.size(); ++i) out += (i ? (i + 1 == w.size() ? " or " : ", ") : "") + w[i];
    return out;
}

// What a change picks afterwards (net indices of the new net).
struct Picked {
    std::vector<int> faces, points;
    std::vector<std::pair<int, int>> edges;
};

// ---- a command on picked SubD parts: asks for them unless some are picked, then (for some) a distance, then changes
// each SubD.

class PartsCommand : public Command {
public:
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!args.empty()) option(keyValue(args).first, keyValue(args).second);
        if (!partsByObject(ctx.doc, kinds()).empty()) {
            // Batch 27B (docs/commands/mcp_ai_modeling.md): options typed with the name are given before it runs (one
            // asking for a distance shows them there).
            if (!ctx.optionsWaiting || wantsDistance()) return next(ctx);
            Prompt p = selectPrompt();
            p.enterAfterOptions = true;
            return more(p);
        }
        return more(selectPrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            const auto [k, v] = keyValue(in.text);
            if (m_asking) {
                if (const auto d = parseNumber(in.text)) return run(ctx, towardCursor(*d));
            }
            if (!option(k, v)) return more(m_asking ? distancePrompt(ctx) : selectPrompt(), "Unknown option.");
            return more(m_asking ? distancePrompt(ctx) : selectPrompt());
        }
        if (!m_asking) {
            if (in.kind != Input::Kind::Enter) return more(selectPrompt());
            if (partsByObject(ctx.doc, kinds()).empty()) return cancelled("No SubD " + kindsText(kinds()) + " picked.");
            return next(ctx);
        }
        if (in.kind == Input::Kind::Enter) return run(ctx, towardCursor(enterDistance(ctx)));
        if (in.kind == Input::Kind::Point && in.point.IsValid()) return run(ctx, distanceAt(in.point));
        return more(distancePrompt(ctx));
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_asking || !cursor.IsValid()) return pv;
        const double d = distanceAt(cursor);
        pv.highlight = true;
        pv.guides.push_back({guideFrom(), cursor});
        for (const auto& [id, parts] : editParts(ctx.doc, kinds(), symmetric())) {
            const ON_SubD* s = subdOf(ctx.doc, id);
            if (!s) continue;
            SubDNet net = subdNet(*s);
            NetParts np = netParts(*s, parts);
            beforeSymmetry(net, np);
            if (symmetric()) np = withSymmetricCopies(*s, net, np);
            Picked picked;
            std::string why;
            if (!change(net, np, d, picked, why)) continue;
            if (auto r = subdOfNet(net, s))
                for (auto& w : subdWire(*r)) pv.shapes.push_back(std::move(w));
        }
        pv.quiet = {};
        pv.readout = readoutWord() + std::to_string(d).substr(0, std::to_string(d).find('.') + 3);
        return pv;
    }

protected:
    virtual unsigned kinds() const = 0;
    virtual const char* doing() const = 0;  // e.g. "bevel"
    virtual bool wantsDistance() const { return false; }
    virtual std::vector<OptionState> options() const { return {}; }
    virtual bool option(const std::string&, const std::string&) { return false; }
    virtual bool symmetric() const { return true; }
    virtual double& lastDistance() const
    {
        static double d = 1;
        return d;
    }
    // The distance Enter takes (and the prompt shows) when none is typed or picked.
    virtual double enterDistance(const CommandContext&) const { return lastDistance(); }
    // A distance typed (or Enter's): which way it goes when the cursor says so.
    virtual double towardCursor(double d) const { return d; }
    virtual ON_3dPoint guideFrom() const { return m_base; }
    virtual std::string readoutWord() const { return {}; }
    virtual void adjustDistancePrompt(Prompt&) const {}
    // The change to one SubD's net; `picked` gets what to select after it.
    virtual bool change(SubDNet& net, const NetParts& parts, double distance, Picked& picked, std::string& why) const = 0;
    // Where a typed point puts the distance (from the picked parts' middle, or along `m_dir`).
    virtual double distanceAt(const ON_3dPoint& p) const
    {
        if (m_dir.IsValid() && !m_dir.IsZero()) return (p - m_base) * m_dir;
        return p.DistanceTo(m_base);
    }
    // Where the distance is measured from, and along which way (unset: straight distance).
    virtual void setBase(const CommandContext& ctx)
    {
        ON_3dPoint c(0, 0, 0);
        int n = 0;
        for (const auto& [id, parts] : partsByObject(ctx.doc, kinds())) {
            const ON_SubD* s = subdOf(ctx.doc, id);
            const auto pts = subdControlPoints(*s);
            for (int i : subdPartPoints(*s, parts)) c += pts[size_t(i)], ++n;
        }
        m_base = n ? c / double(n) : ON_3dPoint::Origin;
        m_dir = ON_3dVector::UnsetVector;
    }

    Prompt selectPrompt() const
    {
        Prompt p;
        p.text = "Pick SubD " + kindsText(kinds()) + " to " + doing() + " (Enter when done)";
        p.selectObjects = true;
        p.selectKinds = SelectSubD;
        p.subdParts = kinds();
        p.options = options();
        adjustSelectPrompt(p);
        return p;
    }
    // Card MTOOLS: a command may ask for more in the same step (AlignVertices: a mesh's vertices too).
    virtual void adjustSelectPrompt(Prompt&) const {}
    // Card FIT-D: said after the distance prompt (which way a positive distance goes).
    virtual std::string distanceHint() const { return {}; }
    Prompt distancePrompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.text = std::string("Distance to ") + doing() + " (a number, or a point)" + distanceHint();
        p.options = options();
        const std::string shown = std::to_string(enterDistance(ctx));
        p.options.insert(p.options.begin(), {"Distance", shown.substr(0, shown.find('.') + 3)});
        if (m_dir.IsValid() && !m_dir.IsZero()) p.constrainTo = ON_Line(m_base, m_base + m_dir);
        p.orthoFrom = m_base;
        adjustDistancePrompt(p);
        return p;
    }
    Step next(CommandContext& ctx)
    {
        if (!wantsDistance()) return run(ctx, 0);
        m_asking = true;
        setBase(ctx);
        return more(distancePrompt(ctx));
    }
    Step run(CommandContext& ctx, double distance)
    {
        if (wantsDistance()) lastDistance() = distance;
        int missing = 0;  // symmetry editing: parts with no partner across the mirror
        const auto byObject = editParts(ctx.doc, kinds(), symmetric(), &missing);
        int changed = 0;
        std::string why;
        std::vector<SubDPart> after;
        for (const auto& [id, parts] : byObject) {
            const ON_SubD* s = subdOf(ctx.doc, id);
            if (!s) continue;
            SubDNet net = subdNet(*s);
            NetParts np = netParts(*s, parts);
            if (symmetric()) np = withSymmetricCopies(*s, net, np);
            Picked picked;
            std::string w;
            if (!change(net, np, distance, picked, w)) {
                why = w;
                continue;
            }
            const ON_SubD* made = nullptr;
            if (!replaceWithNet(ctx.doc, id, net, w, &made)) {
                why = w;
                continue;
            }
            if (!w.empty()) why = w;
            for (const SubDPart& p : partsFromNet(*made, id, picked.faces, picked.edges, picked.points)) after.push_back(p);
            ++changed;
        }
        ctx.doc.clearPointSelection();
        ctx.doc.setSubDParts(after);
        if (!changed) return cancelled("Nothing changed." + (why.empty() ? std::string() : " " + why));
        // Card 34C (docs/commands/ai_freeform.md): with symmetry editing on, whether each SubD changed is still symmetric.
        std::string symmetry;
        if (symmetric() && mirrorEdit().on())
            for (const auto& [id, parts] : byObject)
                if (const ON_SubD* s = subdOf(ctx.doc, id)) {
                    const auto pts = subdControlPoints(*s);
                    ON_BoundingBox box;
                    for (const auto& p : pts) box.Set(p, box.IsValid());
                    const SymmetryReport r = symmetryOf(pts, mirrorXformFor(ctx.doc, id, mirrorEdit()), 1e-6 * box.Diagonal().Length());
                    symmetry += " Symmetry " + std::string(mirrorAxisName(mirrorEdit().axis)) + ": " + r.text() + ".";
                }
        return done(message(changed) + (why.empty() ? std::string() : " " + why) + mirrorMissingText(missing) + symmetry);
    }
    virtual std::string message(int changed) const
    {
        return std::string("Done: ") + doing() + " in " + plural(size_t(changed), "SubD object.", "SubD objects.");
    }
    // The picked parts turned into what the change works on, before their symmetric copies are added (so a copy is the
    // mirror image of what is worked on, not of what was picked: InsertEdgeloop's side, 2026-11-14).
    virtual void beforeSymmetry(const SubDNet&, NetParts&) const {}

    bool m_asking = false;
    ON_3dPoint m_base = ON_3dPoint::Origin;
    ON_3dVector m_dir = ON_3dVector::UnsetVector;
};

// ---- InsertEdgeloop, InsertEdgering

class InsertLoopCommand : public PartsCommand {
public:
    explicit InsertLoopCommand(bool ring) : m_ring(ring) {}
    const char* name() const override { return m_ring ? "InsertEdgering" : "InsertEdgeloop"; }

protected:
    unsigned kinds() const override { return SubDPickEdges; }
    // Both make a new loop; the names say what is picked (as Rhino's): Loop adds one beside the picked edge's loop,
    // parallel to the picked edge; Ring cuts across the picked edge's ring, crossing the picked edge.
    const char* doing() const override
    {
        return m_ring ? "cut across (a new loop crossing the picked edges)" : "add a loop beside (a new loop parallel to the picked edges)";
    }
    // InsertEdgeloop: each picked edge becomes the edge its new loop cuts across (beside the edge's loop, in a four-sided
    // face next to it). Done before the symmetric copies are added, so the copy across the mirror is cut on the mirrored
    // side (the user, 2026-11-14: at some places the loop had no symmetric twin and the symmetry was dropped).
    void beforeSymmetry(const SubDNet& net, NetParts& parts) const override
    {
        if (m_ring) return;
        std::vector<std::pair<int, int>> across;
        for (auto [a, b] : parts.edges) {
            int f = -1;
            for (const auto& [g, place] : net.facesOf(a, b))
                if (net.faces[size_t(g)].size() == 4) f = g;
            if (f < 0) continue;
            const auto& F = net.faces[size_t(f)];
            const int u = net.runs(f, a, b) ? a : b;
            const int i = int(std::find(F.begin(), F.end(), u) - F.begin());
            across.push_back({u, F[size_t((i + 3) % 4)]});
        }
        parts.edges = std::move(across);
    }
    bool change(SubDNet& net, const NetParts& parts, double, Picked& picked, std::string& why) const override
    {
        bool any = false;
        std::set<std::pair<int, int>> seen;
        for (auto [a, b] : parts.edges) {
            if (net.facesOf(a, b).empty()) continue;  // cut already by an earlier ring
            if (seen.count(SubDNet::key(a, b))) continue;
            const int n = insertEdgeRing(net, a, b, 0.5, true, &why);
            if (n < 0) continue;
            seen.insert(SubDNet::key(a, b));
            picked.points.push_back(n);
            any = true;
        }
        return any;
    }

private:
    bool m_ring;
};

// ---- MergeFaces

class MergeSubDFacesCommand : public PartsCommand {
public:
    const char* name() const override { return "MergeFaces"; }

protected:
    unsigned kinds() const override { return SubDPickFaces; }
    const char* doing() const override { return "merge"; }
    bool symmetric() const override { return false; }  // a face and its mirror copy are not next to each other
    bool change(SubDNet& net, const NetParts& parts, double, Picked& picked, std::string& why) const override
    {
        if (!mergeFaces(net, parts.faces, &why)) return false;
        picked.faces.push_back(int(net.faces.size()) - 1);
        return true;
    }
};

// ---- Fill

class FillCommand : public PartsCommand {
public:
    const char* name() const override { return "Fill"; }

protected:
    unsigned kinds() const override { return SubDPickEdges; }
    const char* doing() const override { return "fill (a closed loop of open edges)"; }
    bool change(SubDNet& net, const NetParts& parts, double, Picked& picked, std::string& why) const override
    {
        const auto chains = openEdgeChains(net, parts.edges, &why);
        bool any = false;
        for (const EdgeChain& c : chains) {
            const auto made = fillChain(net, c, &why);
            picked.faces.insert(picked.faces.end(), made.begin(), made.end());
            any = any || !made.empty();
        }
        return any;
    }
};

// ---- ExtrudeSubD (docs/commands/subd_extrude_cap.md): Mode=Region (faces joined edge to edge go out together, side
// faces only round each group) or Individual (each face on its own); edges go out as one strip: Direction=Auto goes the way the
// mouse pulls, on past the edge (Outward) or along their faces' normals (a number alone: Normal); X, Y, Z or Free else. Enter without a distance takes the suggested one (0.45 of the faces' mean side length, 0.55 of the edges').

class ExtrudeSubDCommand : public PartsCommand {
public:
    const char* name() const override { return "ExtrudeSubD"; }
    static bool& remembered()
    {
        static bool individual = false;  // Region by default
        return individual;
    }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_individual = remembered();
        // The SubD panel's Extrude Region / Individual (2026-12-01, the user: Individual still extruded as one region:
        // the panel's choice went into the shared option store, which this command did not read).
        if (const std::string m = rememberedOption("ExtrudeSubD", "Mode"); !m.empty()) m_individual = m == "Individual";
        m_inset = -1;
        m_splitAngle = 0;
        return PartsCommand::start(ctx, args);
    }

protected:
    unsigned kinds() const override { return SubDPickFaces | SubDPickEdges; }
    const char* doing() const override { return "extrude"; }
    bool wantsDistance() const override { return true; }
    double& lastDistance() const override
    {
        static double d = 1;
        return d;
    }
    double enterDistance(const CommandContext&) const override { return m_suggested > 0 ? m_suggested : lastDistance(); }
    // Card FIT-D: which way positive goes (open edges went the faces' way, not outwards across the edge: not obvious).
    std::string distanceHint() const override
    {
        if (mode() == Way::Free) return "; Direction=Free: by the point picked";
        if (mode() != Way::Normal) return std::string("; Direction=") + kWays[int(mode())];
        return "; faces: positive goes out along their normals, negative pushes in";
    }
    std::vector<OptionState> options() const override
    {
        return {{"Mode", m_individual ? "Individual" : "Region"},
                m_asking && !m_edgesOnly ? OptionState{"Direction", kWays[int(mode())], {"Normal", "X", "Y", "Z", "Free"}, OptionState::Kind::Choice}
                                         : OptionState{"Direction", kWays[int(mode())], {kWays, kWays + 7}, OptionState::Kind::Choice},
                {"Inset", m_inset < 0 ? std::string("Auto") : numberText(m_inset)},
                {"SplitAngle", numberText(m_splitAngle)}};
    }
    static std::string numberText(double v)
    {
        char b[32];
        std::snprintf(b, sizeof b, "%g", v);
        return b;
    }
    bool option(const std::string& k, const std::string& v) override
    {
        // Card 39H2: Inset=W pulls the rim of each region in by W across its faces first (a ring of faces), so a face
        // pushed in (a negative distance) leaves a rim W wide instead of a knife edge; Auto: a fifth of the faces' side
        // when pushing in, none when pulling out. SplitAngle=A keeps faces that turn more than A degrees at their
        // shared edge in separate regions (0: only sharing an edge counts).
        if (startsWith("Inset", k) && k.size() >= 2) {
            if (v.empty() || startsWith("Auto", v)) {
                m_inset = -1;
                return true;
            }
            const auto n = parseNumber(v);
            if (!n || *n < 0) return false;
            m_inset = *n;
            return true;
        }
        if (startsWith("SplitAngle", k) && k.size() >= 2) {
            const auto n = parseNumber(v);
            if (!n || *n < 0 || *n > 180) return false;
            m_splitAngle = *n;
            return true;
        }
        if (startsWith("Mode", k)) {
            if (v.empty()) m_individual = !m_individual;
            else if (startsWith("Individual", v)) m_individual = true;
            else if (startsWith("Region", v)) m_individual = false;
            else return false;
            remembered() = m_individual;
            rememberOption("ExtrudeSubD", "Mode", m_individual ? "Individual" : "Region");  // the panel shows it
            return true;
        }
        if (!startsWith("Direction", k)) return false;
        int w = 0;
        while (w < 7 && !startsWith(kWays[w], v)) ++w;
        if (v.empty() || w == 7) return false;
        m_way = Way(w);
        m_axis = first(), m_behind = false;
        return true;
    }
    void setBase(const CommandContext& ctx) override
    {
        PartsCommand::setBase(ctx);
        // Along the picked faces' (or edges' faces') average normal: the handle to drag.
        ON_3dVector n(0, 0, 0), out(0, 0, 0), firstOut = ON_3dVector::UnsetVector;
        ON_3dPoint firstAt = m_base;
        int outs = 0;
        double faceSides = 0, edgeLengths = 0;
        int faceCount = 0, edgeCount = 0;
        for (const auto& [id, parts] : partsByObject(ctx.doc, kinds())) {
            const ON_SubD* s = subdOf(ctx.doc, id);
            const SubDNet net = subdNet(*s);
            const NetParts np = netParts(*s, parts);
            for (int f : np.faces) {
                n += net.normal(f);
                faceSides += meanEdgeLength(net, {f}), ++faceCount;
            }
            std::set<std::pair<int, int>> picked;
            for (const auto& [a, b] : np.edges) picked.insert(SubDNet::key(a, b));
            for (const auto& [a, b] : np.edges) {
                edgeLengths += net.pts[size_t(a)].DistanceTo(net.pts[size_t(b)]), ++edgeCount;
                for (int v : {a, b})
                    if (const ON_3dVector d = edgeStripDirection(net, v, picked); d.IsValid()) n += d;
                ON_3dVector o = edgeOutwardDirection(net, a, {SubDNet::key(a, b)});
                if (!o.IsValid() || !o.Unitize()) continue;
                if (!outs++) firstOut = o, firstAt = (net.pts[size_t(a)] + net.pts[size_t(b)]) / 2;
                out += o;
            }
        }
        m_dir = m_normal = n.Unitize() ? n : ON_3dVector::ZAxis;
        // Outwards from the edges' middle; a rim all round has no one way out: from its first edge.
        m_out = ON_3dVector::UnsetVector, m_outBase = m_base;
        if (outs) {
            const bool round = out.Length() < 0.3 * outs;
            m_outBase = round ? firstAt : m_base;
            m_out = round || !out.Unitize() ? firstOut : out;
        }
        m_mirrored.reset();
        if (const auto& sym = mirrorEdit(); sym.on())
            for (const auto& [id, parts] : partsByObject(ctx.doc, kinds())) m_mirrored = mirrorXformFor(ctx.doc, id, sym);
        m_edgesOnly = faceCount == 0 && edgeCount > 0;
        m_axis = first(), m_behind = false;
        m_suggested = faceCount ? 0.45 * faceSides / faceCount : edgeCount ? 0.55 * edgeLengths / edgeCount : 0;
    }
    double distanceAt(const ON_3dPoint& p) const override
    {
        if (mode() == Way::Free) {
            m_freeVector = p - m_base;
            return m_freeVector.Length();
        }
        if (mode() == Way::Auto) {  // the point is on one of the lines (Prompt::constrainOr)
            double best = 1e300;
            for (Way w : {Way::Normal, Way::Outward}) {
                if (w == Way::Outward && !m_out.IsValid()) continue;
                const ON_Line l = line(w);
                const double off = p.DistanceTo(l.ClosestPointTo(p));
                if (off < best - 1e-9 * std::max(1.0, p.DistanceTo(l.from))) best = off, m_axis = w;
            }
        }
        const ON_Line l = line(m_axis);
        const double d = (p - l.from) * l.Direction();
        m_behind = d < 0;
        return d;
    }
    // Pointing behind (or the other way along X, Y or Z), a number goes there; a negative one always goes behind.
    double towardCursor(double d) const override
    {
        const bool follows = mode() == Way::Auto || m_axis == Way::X || m_axis == Way::Y || m_axis == Way::Z;
        return follows && m_behind ? -std::abs(d) : d;
    }
    ON_3dPoint guideFrom() const override { return mode() == Way::Free ? m_base : line(m_axis).from; }
    std::string readoutWord() const override
    {
        return m_edgesOnly && mode() != Way::Free ? tr(kWays[int(m_axis)]) + " " : std::string();
    }
    void adjustDistancePrompt(Prompt& p) const override
    {
        if (m_edgesOnly) {
            p.text = mode() == Way::Auto      ? tr("Pull the mouse outwards to carry the surface on, or up for a wall; click, or type a distance. Tab locks a direction")
                     : mode() == Way::Outward ? tr("Distance outwards, carrying the surface on. Tab changes the direction")
                     : mode() == Way::Normal  ? tr("Distance along the faces' normal, a wall on the edge. Tab changes the direction")
                     : mode() == Way::Free    ? tr("Pick the point to extrude to. Tab changes the direction")
                                              : tr("Distance along %1. Tab changes the direction", kWays[int(mode())]);
        }
        int next = int(mode());  // Tab: the next one there is
        do next = (next + 1) % 7;
        while (!m_edgesOnly && (Way(next) == Way::Auto || Way(next) == Way::Outward));
        p.tabTyped = std::string("Direction=") + kWays[next];
        if (mode() == Way::Free) return p.constrainTo.reset();
        p.constrainTo = line(first());
        if (mode() == Way::Auto && m_out.IsValid()) p.constrainOr = {line(Way::Outward)};
    }
    bool change(SubDNet& net, const NetParts& parts, double distance, Picked& picked, std::string& why) const override
    {
        const bool own = m_axis == Way::Normal || m_axis == Way::Outward;  // each point its own way
        const ON_3dVector free = mode() == Way::Free ? m_freeVector : own ? ON_3dVector::UnsetVector : distance * line(m_axis).Direction();
        if (!parts.faces.empty()) {
            if (!extrudeGroups(net, parts.faces, distance, free, why)) return false;
            picked.faces = parts.faces;  // the new tops stay picked: drag them on with the gumball
            return true;
        }
        const auto edges = outerEdges(net, parts.edges);
        std::set<std::pair<int, int>> keys;
        for (const auto& [a, b] : edges) keys.insert(SubDNet::key(a, b));
        std::function<ON_3dVector(int)> way;
        if (m_axis == Way::Outward && mode() != Way::Free) {
            way = [&](int v) {
                const ON_3dVector o = edgeOutwardDirection(net, v, keys);
                return o.IsValid() ? distance * o : o;
            };
        } else if (free.IsValid() && m_mirrored) {  // the copies across the mirror go the mirrored way
            way = [&](int v) {
                const ON_3dPoint p = net.pts[size_t(v)];
                return p.DistanceTo(m_base) <= p.DistanceTo(*m_mirrored * m_base) ? free : *m_mirrored * free;
            };
        }
        const auto made = extrudeEdgeStrip(net, edges, distance, free, &why, way);
        picked.faces = made;
        return !made.empty();
    }
    // Batch 27B (docs/commands/mcp_ai_modeling.md): with every edge of some faces picked (SelSubDEdges on a flat SubD),
    // the edges between two such faces are left out, as Bridge leaves them: only the edges round the set go out.
    static std::vector<std::pair<int, int>> outerEdges(const SubDNet& net, const std::vector<std::pair<int, int>>& edges)
    {
        std::set<std::pair<int, int>> picked;
        for (const auto& [a, b] : edges) picked.insert(SubDNet::key(a, b));
        std::set<int> full;  // faces whose edges are all picked
        for (size_t f = 0; f < net.faces.size(); ++f) {
            const auto& F = net.faces[f];
            bool all = !F.empty();
            for (size_t i = 0; i < F.size() && all; ++i) all = picked.count(SubDNet::key(F[i], F[(i + 1) % F.size()])) > 0;
            if (all) full.insert(int(f));
        }
        std::vector<std::pair<int, int>> out;
        for (const auto& e : edges) {
            const auto faces = net.facesOf(e.first, e.second);
            bool inside = faces.size() == 2;
            for (const auto& [g, place] : faces) inside = inside && full.count(g);
            if (!inside) out.push_back(e);
        }
        return out.empty() ? edges : out;
    }

private:
    // Card 39H2 (docs/commands/batch39_plan.md): the faces in regions (joined edge to edge; faces meeting only at a
    // corner point never go together; SplitAngle splits sharp turns too) or one by one, each inset first when asked
    // (Auto: when pushed in), then extruded. `why` gets what was done and the warnings: a face pushed in with no inset
    // leaves a knife-edge rim (zero thickness, the smooth surface folds), a point that passes through another face of
    // the net (self-intersecting), a distance of 0.
    bool extrudeGroups(SubDNet& net, const std::vector<int>& faces, double distance, const ON_3dVector& free, std::string& why) const
    {
        // Card 39J2: the work moved to extrudeFacesInset (SubDNet), shared with the node and the intents.
        FaceExtrude how;
        how.individual = m_individual;
        how.inset = m_inset;
        how.splitAngle = m_splitAngle;
        FaceExtrudeReport rep;
        if (!extrudeFacesInset(net, faces, distance, free, how, rep, why)) return false;
        why = rep.text();
        return true;
    }

    bool m_individual = false;
    double m_inset = -1;      // Auto
    double m_splitAngle = 0;  // off
    enum class Way { Auto, Normal, Outward, X, Y, Z, Free };
    static constexpr const char* kWays[] = {"Auto", "Normal", "Outward", "X", "Y", "Z", "Free"};
    Way mode() const  // Auto and Outward are for open edges: faces go along their normals
    {
        if (!m_asking) return m_way;
        if (m_way == Way::Outward && !m_out.IsValid()) return Way::Normal;
        return m_way == Way::Auto && !m_edgesOnly ? Way::Normal : m_way;
    }
    Way first() const { return mode() == Way::Auto || mode() == Way::Free ? Way::Normal : mode(); }  // before the mouse says
    ON_Line line(Way w) const
    {
        const ON_3dPoint from = w == Way::Outward ? m_outBase : m_base;
        return ON_Line(from, from + (w == Way::Outward ? m_out : w == Way::X ? ON_3dVector::XAxis : w == Way::Y ? ON_3dVector::YAxis : w == Way::Z ? ON_3dVector::ZAxis : m_normal));
    }

    Way m_way = Way::Auto;
    mutable Way m_axis = Way::Normal;  // the one the mouse (or the option) says now
    mutable bool m_behind = false;
    ON_3dVector m_normal = ON_3dVector::ZAxis, m_out = ON_3dVector::UnsetVector;
    ON_3dPoint m_outBase = ON_3dPoint::Origin;
    std::optional<ON_Xform> m_mirrored;
    bool m_edgesOnly = false;
    double m_suggested = 0;
    mutable ON_3dVector m_freeVector = ON_3dVector::UnsetVector;
};

// ---- SubDCap (DNURBS's own, docs/commands/subd_extrude_cap.md): a closed loop of open edges closed by one face; one
// edge picked stands for its whole loop.

class SubDCapCommand : public PartsCommand {
public:
    const char* name() const override { return "SubDCap"; }

protected:
    unsigned kinds() const override { return SubDPickEdges; }
    const char* doing() const override { return "cap (open edges, or one edge of each opening)"; }
    bool change(SubDNet& net, const NetParts& parts, double, Picked& picked, std::string& why) const override
    {
        std::vector<std::pair<int, int>> open;
        for (const auto& e : parts.edges)
            if (net.facesOf(e.first, e.second).size() == 1) open.push_back(e);
        if (open.empty()) {
            why = "Pick open edges (with a face on one side only).";
            return false;
        }
        std::set<std::set<int>> capped;
        auto cap = [&](const EdgeChain& c) {
            const std::set<int> key(c.pts.begin(), c.pts.end());
            if (capped.count(key)) return;
            const int f = capChain(net, c, &why);
            if (f < 0) return;
            capped.insert(key);
            picked.faces.push_back(f);
        };
        std::string chainWhy;
        auto chains = openEdgeChains(net, open, &chainWhy);
        if (chains.empty()) chains.push_back({});  // branching picks: go by each edge's own loop below
        for (const EdgeChain& c : chains)
            if (c.closed) cap(c);
        for (const auto& [a, b] : open) {
            if (net.facesOf(a, b).size() != 1) continue;  // capped already
            const EdgeChain loop = openLoopThrough(net, a, b);
            if (loop.pts.empty()) {
                why = "Those open edges do not close into one loop.";
                continue;
            }
            cap(loop);
        }
        return !picked.faces.empty();
    }
};

// ---- SubDSplit, SubDLoopCut (DNURBS's own, docs/commands/subd_cut_loopcut.md)

CutDirection& cutDirection()
{
    static CutDirection d = CutDirection::Auto;  // shared by both, remembered
    return d;
}
const char* cutDirectionName(CutDirection d)
{
    return d == CutDirection::Vertical ? "Vertical" : d == CutDirection::Horizontal ? "Horizontal" : "Auto";
}

class CutCommand : public PartsCommand {
public:
    explicit CutCommand(bool loop) : m_loop(loop) {}
    const char* name() const override { return m_loop ? "SubDLoopCut" : "SubDSplit"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_dir = cutDirection();
        // The SubD panel's Cut direction (shared option store; the same fix as ExtrudeSubD's Mode, 2026-12-01).
        if (const std::string d = rememberedOption(name(), "Direction"); !d.empty())
            m_dir = d == "Vertical" ? CutDirection::Vertical : d == "Horizontal" ? CutDirection::Horizontal : CutDirection::Auto;
        takeView(ctx);
        return PartsCommand::start(ctx, args);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        takeView(ctx);
        return PartsCommand::input(ctx, in);
    }

protected:
    unsigned kinds() const override { return m_loop ? SubDPickFaces : SubDPickAll; }
    const char* doing() const override { return m_loop ? "loop cut from" : "split"; }
    std::vector<OptionState> options() const override { return {{"Direction", cutDirectionName(m_dir)}}; }
    bool option(const std::string& k, const std::string& v) override
    {
        if (!startsWith("Direction", k)) return false;
        if (v.empty()) m_dir = CutDirection((int(m_dir) + 1) % 3);
        else if (startsWith("Auto", v)) m_dir = CutDirection::Auto;
        else if (startsWith("Vertical", v)) m_dir = CutDirection::Vertical;
        else if (startsWith("Horizontal", v)) m_dir = CutDirection::Horizontal;
        else return false;
        cutDirection() = m_dir;
        rememberOption("SubDSplit", "Direction", cutDirectionName(m_dir));  // the panel shows it (both share it)
        rememberOption("SubDLoopCut", "Direction", cutDirectionName(m_dir));
        return true;
    }
    bool change(SubDNet& net, const NetParts& parts, double, Picked& picked, std::string& why) const override
    {
        if (m_loop) {
            picked.faces = loopCut(net, parts.faces, m_dir, m_view, &why);
            return !picked.faces.empty();
        }
        // Faces: each cut at its middle (indices stay: the first part keeps the face's).
        for (int f : parts.faces) {
            const int other = splitFaceMiddle(net, f, m_dir, m_view);
            if (other < 0) continue;
            picked.faces.push_back(f);
            picked.faces.push_back(other);
        }
        // Edges: a point at the middle of each.
        for (const auto& [a, b] : parts.edges) {
            if (net.facesOf(a, b).empty()) continue;
            picked.points.push_back(splitEdge(net, a, b, 0.5));
        }
        // Points: two on one face (not next to each other) joined by an edge; with a symmetry, the copies too.
        std::vector<int> pts = parts.points;
        std::vector<bool> used(pts.size(), false);
        auto joinOn = [&](int a, int b) {
            for (size_t f = 0; f < net.faces.size(); ++f) {
                const auto& F = net.faces[f];
                if (std::find(F.begin(), F.end(), a) == F.end() || std::find(F.begin(), F.end(), b) == F.end()) continue;
                const int other = splitFace(net, int(f), a, b);
                if (other < 0) continue;
                picked.faces.push_back(int(f));
                picked.faces.push_back(other);
                return true;
            }
            return false;
        };
        for (size_t i = 0; i < pts.size(); ++i)
            for (size_t j = i + 1; j < pts.size() && !used[i]; ++j)
                if (!used[j] && joinOn(pts[i], pts[j])) used[i] = used[j] = true;
        if (!parts.points.empty() && std::find(used.begin(), used.end(), true) == used.end() && picked.faces.empty() &&
            picked.points.empty())
            why = "The two points must lie on one face, not next to each other.";
        if (picked.faces.empty() && picked.points.empty() && why.empty())
            why = "Nothing to cut there (three-sided faces are not cut).";
        return !picked.faces.empty() || !picked.points.empty();
    }
    std::string message(int changed) const override
    {
        return std::string(m_loop ? "Loop cut" : "Split") + " (" + cutDirectionName(m_dir) + ") in " +
               plural(size_t(changed), "SubD object.", "SubD objects.");
    }

private:
    void takeView(const CommandContext& ctx)
    {
        if (!ctx.viewNamed) return;
        if (const auto v = ctx.viewNamed("")) m_view = {v->right, v->up};
    }
    bool m_loop;
    CutDirection m_dir = CutDirection::Auto;
    CutView m_view;
};

// ---- Bevel

class BevelCommand : public PartsCommand {
public:
    const char* name() const override { return "Bevel"; }

protected:
    unsigned kinds() const override { return SubDPickEdges | SubDPickVertices; }
    const char* doing() const override { return "bevel"; }
    bool wantsDistance() const override { return true; }
    double& lastDistance() const override
    {
        static double d = 0.5;
        return d;
    }
    // The width follows the mouse on the line of sight (core/CursorWidth.h), from what is picked, where it is seen.
    void setBase(const CommandContext& ctx) override
    {
        m_anchors.clear();
        m_most = 0;
        for (const auto& [id, parts] : partsByObject(ctx.doc, kinds())) {
            const ON_SubD* s = subdOf(ctx.doc, id);
            if (!s) continue;
            const SubDNet net = subdNet(*s);
            const NetParts np = netParts(*s, parts);
            std::vector<ON_3dPoint> seen = net.pts;
            if (subdView().showSmooth && subdView().level != 0)
                if (const LimitPoints L = limitPoints(*s); L.p.size() == seen.size()) seen = L.p;
            for (const auto& [a, b] : np.edges) m_anchors.emplace_back(seen[size_t(a)], seen[size_t(b)]);
            if (!np.edges.empty()) continue;  // edges win over points (change)
            for (int v : np.points) m_anchors.emplace_back(seen[size_t(v)], seen[size_t(v)]);
            for (const auto& [e, n] : net.edges())
                for (int v : np.points)
                    if (e.first == v || e.second == v)
                        m_most = std::max(m_most, 0.45 * net.pts[size_t(e.first)].DistanceTo(net.pts[size_t(e.second)]));
        }
        m_base = m_anchors.empty() ? ON_3dPoint::Origin : m_anchors.front().from;
        m_dir = ON_3dVector::UnsetVector;
    }
    // The distance prompt's point is the mouse's, never a snap's: a snap far off would only give the widest bevel.
    void byMouse(const CommandContext& ctx, const ON_3dPoint& p) const
    {
        m_at = widthAtCursor(m_anchors, ctx.cursorRay, p);
        if (m_at && m_most > 0) m_at->width = std::min(m_at->width, m_most);  // bevelPoints stops at 0.45 of an edge
    }
    double distanceAt(const ON_3dPoint& p) const override { return m_at ? m_at->width : PartsCommand::distanceAt(p); }
    Step mouse(Step s) const
    {
        if (s.state == Step::State::Continue && m_asking) {
            s.prompt.wantsRay = s.prompt.noSnap = true;
            s.prompt.orthoFrom = {};
            s.prompt.text = "Bevel width: move the mouse and click, or type a number";
        }
        return s;
    }

public:
    Step start(CommandContext& ctx, const std::string& args) override { return mouse(PartsCommand::start(ctx, args)); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (m_asking && in.kind == Input::Kind::Point) byMouse(ctx, in.point);
        return mouse(PartsCommand::input(ctx, in));
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        if (!m_asking) return PartsCommand::preview(ctx, cursor);
        byMouse(ctx, cursor);
        if (!m_at) return {};
        Preview pv;
        pv.highlight = true;
        pv.guides = {{m_at->from, m_at->to}};
        pv.readout = std::to_string(m_at->width).substr(0, std::to_string(m_at->width).find('.') + 3);
        const bool smooth = subdView().showSmooth && subdView().level != 0;
        for (const auto& [id, parts] : editParts(ctx.doc, kinds(), symmetric())) {
            const ON_SubD* s = subdOf(ctx.doc, id);
            if (!s) continue;
            SubDNet net = subdNet(*s);
            const NetParts np = withSymmetricCopies(*s, net, netParts(*s, parts));
            Picked picked;
            std::string why;
            if (!change(net, np, m_at->width, picked, why)) continue;
            // Only what the bevel made: its new faces' edges and the edges running into them, as they will lie.
            std::set<int> at;
            for (int f : picked.faces) at.insert(net.faces[size_t(f)].begin(), net.faces[size_t(f)].end());
            std::vector<std::pair<int, int>> edges;
            for (const auto& [e, n] : net.edges())
                if (at.count(e.first) || at.count(e.second)) edges.push_back(e);
            if (smooth)
                for (auto& l : netLimit(net, edges, 3).lines) {
                    if (l.size() > 1) pv.shapes.push_back(std::move(l));
                }
            else
                for (const auto& [u, v] : edges) pv.shapes.push_back({net.pts[size_t(u)], net.pts[size_t(v)]});
        }
        if (m_most > 0 && m_at->width >= m_most) pv.readout += " (widest)";
        return pv;
    }

protected:
    std::vector<ON_Line> m_anchors;
    double m_most = 0;  // the widest bevel the picked points take (0: not known)
    mutable std::optional<CursorWidth> m_at;
    std::vector<OptionState> options() const override { return {{"Segments", std::to_string(segments())}}; }
    bool option(const std::string& k, const std::string& v) override
    {
        if (!startsWith("Segments", k)) return false;
        const auto n = parseNumber(v);
        if (!n || *n < 1 || *n > 16) return false;
        segments() = int(*n);
        return true;
    }
    bool change(SubDNet& net, const NetParts& parts, double distance, Picked& picked, std::string& why) const override
    {
        distance = std::abs(distance);
        if (!parts.edges.empty()) {
            picked.faces = bevelEdges(net, parts.edges, distance, segments(), &why);
            if (picked.faces.empty()) return false;
        }
        if (!parts.points.empty() && parts.edges.empty() && segments() > 1) {
            // Card MTOOLS: a rounded corner patch in rings of quads (core/BevelSegments.h). A SubD's surface is already
            // round where its cage has a corner, and new cage points near that corner pull the surface out into a knob
            // (the card's first pictures). So the patch is shaped on the surface itself: the same bevel on a net of the
            // limit points gives where the surface should pass (a convex patch, tangent to the surface round it), and the
            // cage is fitted until its limit points are there (all of them: the rest of the shape stays where it was).
            SubDNet limitNet = net;
            if (const auto before = subdOfNet(net)) {
                const LimitPoints L = limitPoints(*before);
                if (L.p.size() == net.pts.size()) limitNet.pts = L.p;
            }
            picked.faces = bevelVerticesRound(net.pts, net.faces, parts.points, distance, segments(), &why);
            if (picked.faces.empty()) return false;
            std::string ignored;
            bevelVerticesRound(limitNet.pts, limitNet.faces, parts.points, distance, segments(), &ignored);
            for (int v : parts.points) {
                net.corners.erase(v);
                std::erase_if(net.creases, [&](const std::pair<int, int>& e) { return e.first == v || e.second == v; });
            }
            const std::vector<int> renumber = net.compact();
            (void)renumber;
            limitNet.creases.clear(), limitNet.corners.clear();
            limitNet.compact();
            if (limitNet.pts.size() == net.pts.size() && limitNet.faces == net.faces) {
                ON_BoundingBox box;
                for (const auto& p : net.pts) box.Set(p, true);
                fitLimitPoints(net, limitNet.pts, std::vector<char>(net.pts.size(), 1), 30, 1e-5 * box.Diagonal().Length());
            }
        } else if (!parts.points.empty() && parts.edges.empty()) {
            picked.faces = bevelPoints(net, parts.points, distance, &why);
            if (picked.faces.empty()) return false;
        }
        return !picked.faces.empty();
    }

public:
    static int& segments()
    {
        static int n = 1;
        return n;
    }
};

// ---- BevelVertex (the user, 2026-12-12: Bevel does points too, but nobody finds it by typing "vertex"): Bevel on points
// only, a SubD's and a mesh's in the same pick; the width is the cursor's distance from the nearest picked point.

class BevelVertexCommand : public BevelCommand {
public:
    const char* name() const override { return "BevelVertex"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        // A mesh's points selected with PointsOn count as picked.
        for (const auto& [id, idx] : ctx.doc.selectedPoints())
            for (int i : idx) add(ctx.doc, id, i, false);
        if (m_mesh.empty()) return BevelCommand::start(ctx, args);
        if (!args.empty()) option(keyValue(args).first, keyValue(args).second);
        return ask(ctx);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (!m_asking && (in.kind == Input::Kind::Edge || in.kind == Input::Kind::Edges)) {
            if (in.kind == Input::Kind::Edge) add(ctx.doc, ObjectId(in.object), in.part, true);
            else
                for (const auto& [id, i] : in.parts) add(ctx.doc, ObjectId(id), i, false);
            return more(selectPrompt());
        }
        if (m_mesh.empty()) return BevelCommand::input(ctx, in);
        if (!m_asking && in.kind == Input::Kind::Enter) return ask(ctx);
        if (m_asking) {
            std::optional<double> d;
            if (in.kind == Input::Kind::Text) d = parseNumber(in.text);
            if (in.kind == Input::Kind::Enter) d = enterDistance(ctx);
            if (in.kind == Input::Kind::Point) {
                byMouse(ctx, in.point);
                if (m_at) d = m_at->width;
            }
            if (d) return runBoth(ctx, std::abs(*d));
        }
        return BevelCommand::input(ctx, in);
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv = BevelCommand::preview(ctx, cursor);
        PreviewMarks marks;
        marks.color = ON_Color(31, 111, 235);
        for (const auto& [id, vertices] : m_mesh)
            if (const ON_Mesh* m = meshOf(ctx.doc, id))
                for (int v : vertices)
                    if (v < m->Topology().m_topv.Count()) marks.dots.push_back(m->Topology().TopVertexPoint(v));
        if (!marks.dots.empty()) pv.marks.push_back(std::move(marks));
        if (!m_asking || !m_at) return pv;
        std::string why;
        for (const auto& [id, r] : bevelled(ctx.doc, m_at->width, why)) {
            for (const ON_Line& l : bevelPreviewEdges(*meshOf(ctx.doc, id), r.mesh)) pv.shapes.push_back({l.from, l.to});
        }
        return pv;
    }

protected:
    unsigned kinds() const override { return SubDPickVertices; }
    const char* doing() const override { return "bevel"; }
    void adjustSelectPrompt(Prompt& p) const override
    {
        p.pickMeshVertices = true;
        p.text = "Pick SubD or mesh vertices to bevel (Enter when done)";
    }
    void setBase(const CommandContext& ctx) override
    {
        BevelCommand::setBase(ctx);
        for (const auto& [id, vertices] : m_mesh) {
            const ON_Mesh* m = meshOf(ctx.doc, id);
            if (!m) continue;
            const ON_MeshTopology& top = m->Topology();
            for (int v : vertices) {
                if (v >= top.m_topv.Count()) continue;
                const ON_3dPoint at = top.TopVertexPoint(v);
                m_anchors.emplace_back(at, at);
                const ON_MeshTopologyVertex& tv = top.m_topv[v];
                for (int k = 0; k < tv.m_tope_count; ++k) {
                    const ON_MeshTopologyEdge& e = top.m_tope[tv.m_topei[k]];
                    m_most = std::max(m_most, 0.45 * top.TopVertexPoint(e.m_topvi[0]).DistanceTo(top.TopVertexPoint(e.m_topvi[1])));
                }
            }
        }
        m_base = m_anchors.empty() ? ON_3dPoint::Origin : m_anchors.front().from;
    }

private:
    std::map<ObjectId, std::vector<int>> m_mesh;  // topology vertices

    static const ON_Mesh* meshOf(const Document& doc, ObjectId id)
    {
        const Object* o = doc.find(id);
        return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
    }
    void add(const Document& doc, ObjectId id, int vertex, bool toggle)
    {
        const ON_Mesh* m = meshOf(doc, id);
        if (!m || vertex < 0 || vertex >= m->Topology().m_topv.Count()) return;
        auto& list = m_mesh[id];
        const auto it = std::find(list.begin(), list.end(), vertex);
        if (it == list.end()) list.push_back(vertex);
        else if (toggle) list.erase(it);
        if (list.empty()) m_mesh.erase(id);
    }
    Step ask(CommandContext& ctx)
    {
        m_asking = true;
        setBase(ctx);
        return mouse(more(distancePrompt(ctx)));
    }
    std::map<ObjectId, MeshBevelResult> bevelled(const Document& doc, double distance, std::string& why) const
    {
        std::map<ObjectId, MeshBevelResult> out;
        for (const auto& [id, vertices] : m_mesh) {
            const ON_Mesh* m = meshOf(doc, id);
            if (!m) continue;
            MeshBevelResult r = bevelMeshVertices(*m, vertices, distance, segments());
            if (r.ok) out.emplace(id, std::move(r));
            else why = r.why;
        }
        return out;
    }
    Step runBoth(CommandContext& ctx, double distance)
    {
        lastDistance() = distance;
        std::string why;
        const auto made = bevelled(ctx.doc, distance, why);
        int n = 0;
        for (const auto& [id, r] : made) {
            ctx.doc.replace(id, r.mesh);
            n += r.done;
        }
        std::string said = made.empty() ? "Mesh: nothing bevelled." : "Mesh: " + plural(size_t(n), "vertex bevelled.", "vertices bevelled.");
        if (!why.empty()) said += " " + why;
        if (partsByObject(ctx.doc, kinds()).empty()) {
            ctx.doc.clearPointSelection();
            return made.empty() ? cancelled(said) : done(said);
        }
        Step s = run(ctx, distance);  // the SubD points picked with them
        if (s.state == Step::State::Cancelled && !made.empty()) s.state = Step::State::Done;
        s.message = said + " SubD: " + s.message;
        return s;
    }
};

// ---- SubDExpandEdges

class ExpandEdgesCommand : public PartsCommand {
public:
    const char* name() const override { return "SubDExpandEdges"; }

protected:
    unsigned kinds() const override { return SubDPickEdges; }
    const char* doing() const override { return "tighten with a narrow loop either side"; }
    bool change(SubDNet& net, const NetParts& parts, double, Picked& picked, std::string& why) const override
    {
        if (!expandEdges(net, parts.edges, 0.1, &why)) return false;
        picked.edges = parts.edges;
        return true;
    }
};

// ---- Crease, RemoveCrease (picked edges; or all edges of selected SubD objects for RemoveCrease)

class CreaseCommand : public PartsCommand {
public:
    explicit CreaseCommand(bool on) : m_on(on) {}
    const char* name() const override { return m_on ? "Crease" : "RemoveCrease"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!m_on && partsByObject(ctx.doc, kinds()).empty() && !selectedSubDs(ctx.doc).empty()) {
            // Whole objects: every crease off.
            int changed = 0;
            std::string why;
            for (ObjectId id : selectedSubDs(ctx.doc)) {
                SubDNet net = subdNet(*subdOf(ctx.doc, id));
                if (net.creases.empty()) continue;
                net.creases.clear();
                net.corners.clear();
                if (replaceWithNet(ctx.doc, id, net, why)) ++changed;
            }
            if (!changed) return cancelled("No creases to remove.");
            return done("Creases removed from " + plural(size_t(changed), "SubD object.", "SubD objects."));
        }
        return PartsCommand::start(ctx, args);
    }

protected:
    unsigned kinds() const override { return SubDPickEdges; }
    const char* doing() const override { return m_on ? "crease" : "make smooth again"; }
    bool change(SubDNet& net, const NetParts& parts, double, Picked& picked, std::string& why) const override
    {
        bool any = false;
        for (const auto& [a, b] : parts.edges) {
            if (net.facesOf(a, b).size() != 2) continue;  // open edges are always creases
            const auto k = SubDNet::key(a, b);
            if (m_on) any = net.creases.insert(k).second || any;
            else if (net.creases.erase(k)) {
                any = true;
                // A corner kept by the creases goes with them.
                for (int v : {a, b}) net.corners.erase(v);
            }
        }
        if (!any) why = m_on ? "Those edges are creases already (or open edges)." : "Those edges are not creases.";
        // Batch 33C: the edges are let go when done (list_edges listed them as picked after the command): nothing new to
        // drag on, unlike an extrusion's faces. Refused, they stay picked to choose again.
        if (!any) picked.edges = parts.edges;
        return any;
    }

private:
    bool m_on;
};

// ---- AlignVertices
// Card MTOOLS (docs/commands/model_tools.md): besides a line or a plane, the picked vertices (a loop or a run of them) laid
// onto a circle, an ellipse, a regular polygon, a wave or a zigzag (core/AlignShapes.h); a mesh's vertices too.

class AlignVerticesCommand : public PartsCommand {
public:
    const char* name() const override { return "AlignVertices"; }

protected:
    static constexpr int kTargets = 10;
    static const char* targetName(int i)
    {
        static const char* names[] = {"Line", "Plane", "X", "Y", "Z", "Circle", "Ellipse", "Polygon", "Wave", "ZigZag"};
        return names[i];
    }
    bool shaped() const { return m_target >= 5; }
    AlignShape shape() const { return AlignShape(m_target - 5); }
    unsigned kinds() const override { return SubDPickVertices | SubDPickEdges | SubDPickFaces; }  // faces: card FIT-B (Target=Plane flattens a region)
    const char* doing() const override { return shaped() ? "lay onto the shape (a loop or a run of them)" : "line up"; }
    // A shape's points are not mirrored (the copies across would join the loop).
    bool symmetric() const override { return !shaped(); }
    std::vector<OptionState> options() const override
    {
        std::vector<OptionState> out;
        std::vector<std::string> all;
        for (int i = 0; i < kTargets; ++i) all.push_back(targetName(i));
        out.push_back({"Target", targetName(m_target), all, OptionState::Kind::Choice});
        if (!shaped()) return out;
        auto number = [](double v) {
            char buf[32];
            std::snprintf(buf, sizeof buf, "%g", v);
            return std::string(buf);
        };
        const AlignShape k = shape();
        out.push_back({"Even", m_opt.even ? "Yes" : "No", {}, OptionState::Kind::Toggle});
        out.push_back({"Radius", m_opt.radius > 0 ? number(m_opt.radius) : "Fit", {}, OptionState::Kind::Text});
        if (k != AlignShape::Wave && k != AlignShape::ZigZag)  // card 76L-1: the centre given rather than fitted
            out.push_back({"Center", m_opt.hasCentre ? number(m_opt.centre.x) + "," + number(m_opt.centre.y) + "," + number(m_opt.centre.z) : "Fit", {},
                           OptionState::Kind::Text});
        if (k != AlignShape::Wave && k != AlignShape::ZigZag)  // card FIT-D: the plane's normal given rather than fitted
            out.push_back({"Normal", m_opt.hasNormal ? number(m_opt.normal.x) + "," + number(m_opt.normal.y) + "," + number(m_opt.normal.z) : "Fit", {},
                           OptionState::Kind::Text});
        if (k == AlignShape::Ellipse) out.push_back({"Ratio", m_opt.ratio > 0 ? number(m_opt.ratio) : "Fit", {}, OptionState::Kind::Text});
        if (k == AlignShape::Polygon) out.push_back({"Sides", std::to_string(m_opt.sides), {}, OptionState::Kind::Number});
        if (k == AlignShape::Polygon || k == AlignShape::Ellipse) out.push_back({"Rotate", number(m_opt.rotate), {}, OptionState::Kind::Number});
        if (k == AlignShape::Wave || k == AlignShape::ZigZag) {
            out.push_back({"Count", m_opt.count > 0 ? std::to_string(m_opt.count) : "Auto", {}, OptionState::Kind::Text});
            out.push_back({"Amplitude", m_opt.amplitude != 0 ? number(m_opt.amplitude) : "Auto", {}, OptionState::Kind::Text});
            out.push_back({"Direction", m_opt.alongNormal ? "Normal" : "Plane", {"Plane", "Normal"}, OptionState::Kind::Choice});
        }
        return out;
    }
    bool option(const std::string& k, const std::string& v) override
    {
        auto numberOrAuto = [&](double& out, bool positive) {
            const std::string t = lower(v);
            if (t == "fit" || t == "auto" || t.empty()) return out = 0, true;
            const auto n = parseNumber(v);
            if (!n || (positive && !(*n > 0))) return false;
            out = *n;
            return true;
        };
        if (startsWith("Even", k) && k.size() >= 2) {
            const std::string t = lower(v);
            m_opt.even = t.empty() ? !m_opt.even : (t == "yes" || t == "y" || t == "true" || t == "1" || t == "on");
            return true;
        }
        if (startsWith("Radius", k) && k.size() >= 3) return numberOrAuto(m_opt.radius, true);
        if ((startsWith("Center", k) || startsWith("Centre", k)) && k.size() >= 4) {
            const std::string t = lower(v);
            if (t == "fit" || t == "auto" || t.empty()) return m_opt.hasCentre = false, true;
            const auto p = parsePoint(v, ON_Plane::World_xy, std::nullopt);
            if (!p) return false;
            m_opt.hasCentre = true, m_opt.centre = *p;
            return true;
        }
        // Card FIT-D: Normal=x|y|z|a,b,c fixes the round shape's plane (Fit: fitted to the points).
        if (startsWith("Normal", k) && k.size() >= 3) {
            const std::string t = lower(v);
            if (t == "fit" || t == "auto" || t.empty()) return m_opt.hasNormal = false, true;
            ON_3dVector n = t == "x" ? ON_3dVector::XAxis : t == "y" ? ON_3dVector::YAxis : t == "z" ? ON_3dVector::ZAxis : ON_3dVector::ZeroVector;
            if (n.IsZero()) {
                const auto p = parsePoint(v, ON_Plane::World_xy, std::nullopt);
                if (!p) return false;
                n = ON_3dVector(p->x, p->y, p->z);
            }
            if (!n.Unitize()) return false;
            m_opt.hasNormal = true, m_opt.normal = n;
            return true;
        }
        if (startsWith("Ratio", k) && k.size() >= 3) return numberOrAuto(m_opt.ratio, true);
        if (startsWith("Sides", k) && k.size() >= 2) {
            const auto n = parseNumber(v);
            if (!n || *n < 3 || *n > 64) return false;
            m_opt.sides = int(*n);
            if (m_target < 5) m_target = 7;
            return true;
        }
        if (startsWith("Rotate", k) && k.size() >= 3) {
            const auto n = parseNumber(v);
            if (!n) return false;
            m_opt.rotate = *n;
            return true;
        }
        if (startsWith("Count", k) && k.size() >= 2) {
            double c = 0;
            if (!numberOrAuto(c, true)) return false;
            m_opt.count = int(std::lround(c));
            return true;
        }
        if (startsWith("Amplitude", k) && k.size() >= 2) return numberOrAuto(m_opt.amplitude, false);
        if (startsWith("Direction", k) && k.size() >= 3) {
            const std::string t = lower(v);
            if (t.empty()) return m_opt.alongNormal = !m_opt.alongNormal, true;
            if (startsWith("Normal", t)) return m_opt.alongNormal = true, true;
            if (startsWith("Plane", t) || t == "inplane") return m_opt.alongNormal = false, true;
            return false;
        }
        const std::string val = startsWith("Target", k) && k.size() >= 2 ? v : k;
        if (lower(val) == "hexagon") {
            m_target = 7, m_opt.sides = 6;
            return true;
        }
        for (int i = 0; i < kTargets; ++i)
            if (!val.empty() && (lower(val) == lower(targetName(i)) || (val.size() >= 2 && startsWith(targetName(i), val)))) {
                m_target = i;
                return true;
            }
        return false;
    }
    // The points picked (vertices, and the ends of picked edges), each once.
    static std::vector<int> pointsOf(const NetParts& parts)
    {
        std::vector<int> pts = parts.points;
        for (auto [a, b] : parts.edges) pts.push_back(a), pts.push_back(b);
        std::sort(pts.begin(), pts.end());
        pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
        return pts;
    }
    // The shape laid onto points `P` joined by `links` (indices into P); false with `why`.
    bool shapeOnto(std::vector<ON_3dPoint>& P, const std::vector<std::pair<int, int>>& links, std::string& why,
                   const ON_3dVector& rowNormal = ON_3dVector::ZeroVector) const
    {
        bool closed = false;
        const std::vector<int> order = orderPoints(P, links, closed);
        std::vector<ON_3dPoint> ordered;
        for (int i : order) ordered.push_back(P[size_t(i)]);
        AlignShapeOptions opt = m_opt;
        opt.shape = AlignShape(m_target - 5);  // Circle, Ellipse, Polygon, Wave, ZigZag after Line, Plane, X, Y, Z
        opt.rowNormal = rowNormal;
        const AlignShapeResult r = alignToShape(ordered, closed, opt, m_cplane.zaxis);
        if (!r.ok) {
            why = r.why;
            return false;
        }
        for (size_t i = 0; i < order.size(); ++i) P[size_t(order[i])] = r.points[i];
        m_last = r;
        return true;
    }
    bool change(SubDNet& net, const NetParts& parts, double, Picked& picked, std::string& why) const override
    {
        std::vector<int> pts = pointsOf(parts);
        // Card FIT-B: picked faces give their corners (Target=Plane flattens the region onto its best plane).
        if (!parts.faces.empty()) {
            if (shaped()) {
                why = "A shape takes a loop or a run of vertices or edges, not faces (Target=Plane flattens faces).";
                return false;
            }
            for (int f : parts.faces)
                if (f >= 0 && size_t(f) < net.faces.size()) pts.insert(pts.end(), net.faces[size_t(f)].begin(), net.faces[size_t(f)].end());
            std::sort(pts.begin(), pts.end());
            pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
        }
        if (pts.size() < 2) {
            why = "Pick two or more vertices.";
            return false;
        }
        if (shaped()) {
            std::map<int, int> local;
            std::vector<ON_3dPoint> P;
            for (int v : pts) local[v] = int(P.size()), P.push_back(net.pts[size_t(v)]);
            std::vector<std::pair<int, int>> links;
            for (const auto& [e, n] : net.edges())
                if (local.count(e.first) && local.count(e.second)) links.emplace_back(local[e.first], local[e.second]);
            // The surface's normal at the points (their faces' normals summed): a straight run's wave direction.
            ON_3dVector rowNormal(0, 0, 0);
            for (size_t f = 0; f < net.faces.size(); ++f)
                for (int v : net.faces[f])
                    if (local.count(v)) rowNormal += net.normal(int(f));
            if (!shapeOnto(P, links, why, rowNormal)) return false;
            for (int v : pts) net.pts[size_t(v)] = P[size_t(local[v])];
            picked.points = pts;
            return true;
        }
        ON_3dPoint c(0, 0, 0);
        for (int v : pts) c += net.pts[size_t(v)];
        c = c / double(pts.size());
        if (m_target >= 2) {
            const ON_3dVector axis = m_target == 2 ? m_cplane.xaxis : m_target == 3 ? m_cplane.yaxis : m_cplane.zaxis;
            for (int v : pts) net.pts[size_t(v)] -= ((net.pts[size_t(v)] - c) * axis) * axis;
        } else {
            // The spread of the points: its main direction (a line) and its thinnest (a plane's normal).
            double xx = 0, yy = 0, zz = 0, xy = 0, yz = 0, zx = 0;
            for (int v : pts) {
                const ON_3dVector d = net.pts[size_t(v)] - c;
                xx += d.x * d.x, yy += d.y * d.y, zz += d.z * d.z, xy += d.x * d.y, yz += d.y * d.z, zx += d.z * d.x;
            }
            double e[3];
            ON_3dVector E[3];
            if (!ON_Sym3x3EigenSolver(xx, yy, zz, xy, yz, zx, &e[0], E[0], &e[1], E[1], &e[2], E[2])) return false;
            int lo = 0, hi = 0;
            for (int k = 1; k < 3; ++k) {
                if (e[k] < e[lo]) lo = k;
                if (e[k] > e[hi]) hi = k;
            }
            if (m_target == 0) {
                ON_3dVector dir = E[hi];
                if (!dir.Unitize()) return false;
                for (int v : pts) net.pts[size_t(v)] = c + ((net.pts[size_t(v)] - c) * dir) * dir;
            } else {
                ON_3dVector n = E[lo];
                if (pts.size() < 3 || !n.Unitize()) {
                    why = "Three or more vertices are needed for a plane.";
                    return false;
                }
                for (int v : pts) net.pts[size_t(v)] -= ((net.pts[size_t(v)] - c) * n) * n;
            }
        }
        picked.points = pts;
        return true;
    }
    void setBase(const CommandContext& ctx) override { m_cplane = ctx.cplane; }
    void adjustSelectPrompt(Prompt& p) const override
    {
        // A mesh's vertices are picked too (a click, a box; select_parts gives them).
        p.pickMeshVertices = true;
        p.text = std::string("Pick SubD or mesh vertices (or SubD edges) to ") + doing() + " (Enter when done)";
    }
    std::string message(int changed) const override
    {
        return "Done: " + std::string(targetName(m_target)) + " in " + plural(size_t(changed), "SubD object.", "SubD objects.") + shapeText();
    }
    std::string shapeText() const
    {
        if (!shaped() || !m_last.ok) return {};
        char buf[200];
        const AlignShape k = shape();
        const char* run = m_last.closed ? "Loop of" : "Run of";
        if (k == AlignShape::Ellipse)
            std::snprintf(buf, sizeof buf, " %s %zu points, half axes %.4g and %.4g.", run, m_last.points.size(), m_last.radius, m_last.radius2);
        else if (k == AlignShape::Wave || k == AlignShape::ZigZag)
            std::snprintf(buf, sizeof buf, " %s %zu points, %d periods, amplitude %.4g.", run, m_last.points.size(), m_last.count, m_last.amplitude);
        else if (k == AlignShape::Polygon)
            std::snprintf(buf, sizeof buf, " %s %zu points, %d sides, radius %.4g.", run, m_last.points.size(), m_last.count, m_last.radius);
        else
            std::snprintf(buf, sizeof buf, " %s %zu points, radius %.4g, centre %.4g,%.4g,%.4g.", run, m_last.points.size(), m_last.radius,
                          m_last.plane.origin.x, m_last.plane.origin.y, m_last.plane.origin.z);
        return buf;
    }

    // ---- a mesh's vertices (picked while asked, or selected with PointsOn)
    struct MeshPick {
        ObjectId id;
        int vertex;  // topology vertex
    };
    bool takeMeshInput(const CommandContext& ctx, const Input& in)
    {
        const bool click = in.kind == Input::Kind::Edge, box = in.kind == Input::Kind::Edges;
        if (!click && !box) return false;
        const auto parts = click ? std::vector<std::pair<std::uint64_t, int>>{{in.object, in.part}} : in.parts;
        bool any = false;
        for (const auto& [id, i] : parts) {
            const Object* o = ctx.doc.find(ObjectId(id));
            const ON_Mesh* m = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
            if (!m || i < 0 || i >= m->Topology().m_topv.Count()) continue;
            auto it = std::find_if(m_mesh.begin(), m_mesh.end(), [&](const MeshPick& p) { return p.id == ObjectId(id) && p.vertex == i; });
            if (it == m_mesh.end()) m_mesh.push_back({ObjectId(id), i});
            else if (click) m_mesh.erase(it);
            any = true;
        }
        return any;
    }
    // Each mesh with its picked vertices moved (not put in the document).
    bool alignMeshes(const Document& doc, std::map<ObjectId, ON_Mesh>& out, std::string& why) const
    {
        std::map<ObjectId, std::vector<int>> byMesh;
        for (const MeshPick& p : m_mesh) byMesh[p.id].push_back(p.vertex);
        for (auto& [id, tvs] : byMesh) {
            const Object* o = doc.find(id);
            const ON_Mesh* m0 = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
            if (!m0) continue;
            ON_Mesh m(*m0);
            const ON_MeshTopology& top = m.Topology();
            std::sort(tvs.begin(), tvs.end());
            tvs.erase(std::unique(tvs.begin(), tvs.end()), tvs.end());
            std::map<int, int> local;
            std::vector<ON_3dPoint> P;
            for (int tv : tvs) local[tv] = int(P.size()), P.push_back(top.TopVertexPoint(tv));
            if (P.size() < 2) {
                why = "Pick two or more vertices of the mesh.";
                continue;
            }
            if (shaped()) {
                std::vector<std::pair<int, int>> links;
                for (int e = 0; e < top.m_tope.Count(); ++e) {
                    const int a = top.m_tope[e].m_topvi[0], b = top.m_tope[e].m_topvi[1];
                    if (local.count(a) && local.count(b)) links.emplace_back(local[a], local[b]);
                }
                ON_3dVector rowNormal(0, 0, 0);  // the mesh's normal at the points (their faces' normals summed)
                for (int f = 0; f < m.m_F.Count(); ++f) {
                    const ON_MeshFace& F = m.m_F[f];
                    bool at = false;
                    for (int k = 0; k < 4; ++k) at = at || local.count(top.m_topv_map[F.vi[k]]);
                    ON_3dVector n;
                    if (at && F.ComputeFaceNormal(m.m_V.Array(), n)) rowNormal += n;
                }
                if (!shapeOnto(P, links, why, rowNormal)) continue;
            } else {
                // Line, Plane, X, Y, Z as on a SubD: through a net of the points alone.
                SubDNet net;
                net.pts = P;
                NetParts np;
                for (size_t i = 0; i < P.size(); ++i) np.points.push_back(int(i));
                Picked picked;
                if (!change(net, np, 0, picked, why)) continue;
                P = net.pts;
            }
            std::vector<std::pair<int, ON_3dPoint>> moves;
            for (int tv : tvs) {
                const ON_MeshTopologyVertex& v = top.m_topv[tv];
                for (int k = 0; k < v.m_v_count; ++k) moves.emplace_back(v.m_vi[k], P[size_t(local[tv])]);
            }
            for (const auto& [vi, p] : moves) m.SetVertex(vi, p);
            m.DestroyTopology();
            m.m_N.Destroy();
            m.m_FN.Destroy();
            m.ComputeFaceNormals();
            m.ComputeVertexNormals();
            out.emplace(id, std::move(m));
        }
        return !out.empty();
    }
    Step runMeshes(CommandContext& ctx)
    {
        std::map<ObjectId, ON_Mesh> made;
        std::string why;
        if (!alignMeshes(ctx.doc, made, why)) return cancelled("Nothing changed." + (why.empty() ? std::string() : " " + why));
        for (auto& [id, m] : made) ctx.doc.replace(id, m);
        ctx.doc.clearPointSelection();
        return done("Done: " + std::string(targetName(m_target)) + " in " + plural(made.size(), "mesh.", "meshes.") + shapeText());
    }

public:
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_cplane = ctx.cplane;
        // A mesh's vertices selected with PointsOn (and no SubD parts picked): those.
        if (partsByObject(ctx.doc, kinds()).empty())
            for (const auto& [id, idx] : ctx.doc.selectedPoints())
                if (const Object* o = ctx.doc.find(id); o && ON_Mesh::Cast(o->geometry.get())) {
                    const int count = ON_Mesh::Cast(o->geometry.get())->Topology().m_topv.Count();
                    for (int i : idx)
                        if (i >= 0 && i < count) m_mesh.push_back({id, i});
                }
        if (!m_mesh.empty()) {
            if (!args.empty()) option(keyValue(args).first, keyValue(args).second);
            if (!ctx.optionsWaiting) return runMeshes(ctx);
            Prompt p = selectPrompt();
            p.enterAfterOptions = true;
            return more(p);
        }
        return PartsCommand::start(ctx, args);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        m_cplane = ctx.cplane;
        if (takeMeshInput(ctx, in)) return more(selectPrompt());
        if (in.kind == Input::Kind::Enter && !m_mesh.empty()) return runMeshes(ctx);
        return PartsCommand::input(ctx, in);
    }
    // While picking and choosing: the new places drawn (SubD wires; a mesh's moved points).
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        if (m_asking) return PartsCommand::preview(ctx, cursor);
        Preview pv;
        for (const auto& [id, parts] : editParts(ctx.doc, kinds(), symmetric())) {
            const ON_SubD* s = subdOf(ctx.doc, id);
            if (!s) continue;
            SubDNet net = subdNet(*s);
            NetParts np = netParts(*s, parts);
            if (symmetric()) np = withSymmetricCopies(*s, net, np);
            Picked picked;
            std::string why;
            if (!change(net, np, 0, picked, why)) continue;
            if (auto r = subdOfNet(net, s))
                for (auto& w : subdWire(*r)) pv.shapes.push_back(std::move(w));
            for (int v : picked.points) pv.markers.push_back(net.pts[size_t(v)]);
        }
        if (!m_mesh.empty()) {
            std::map<ObjectId, ON_Mesh> made;
            std::string why;
            PreviewMarks marks;
            marks.color = ON_Color(31, 111, 235);
            alignMeshes(ctx.doc, made, why);
            for (const MeshPick& p : m_mesh) {
                if (auto it = made.find(p.id); it != made.end()) {
                    marks.dots.push_back(it->second.Topology().TopVertexPoint(p.vertex));
                } else if (const Object* o = ctx.doc.find(p.id)) {
                    if (const ON_Mesh* m = ON_Mesh::Cast(o->geometry.get())) marks.dots.push_back(m->Topology().TopVertexPoint(p.vertex));
                }
            }
            for (auto& [id, m] : made) {
                // The moved mesh's wires.
                const ON_MeshTopology& top = m.Topology();
                for (int e = 0; e < top.m_tope.Count(); ++e)
                    marks.curves.push_back(std::make_shared<ON_LineCurve>(top.TopVertexPoint(top.m_tope[e].m_topvi[0]), top.TopVertexPoint(top.m_tope[e].m_topvi[1])));
            }
            if (!marks.dots.empty()) pv.marks.push_back(std::move(marks));
        }
        return pv;
    }

private:
    int m_target = 1;
    AlignShapeOptions m_opt;
    mutable AlignShapeResult m_last;
    std::vector<MeshPick> m_mesh;
    ON_Plane m_cplane = ON_xy_plane;
};

// ---- subdivide: picked faces once more (LocalSubdivide), or whole selected SubD objects (GlobalSubdivide; the shape
// stays the same).

class SubdivideCommand : public PartsCommand {
public:
    const char* name() const override { return "Subdivide"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (partsByObject(ctx.doc, kinds()).empty() && !selectedSubDs(ctx.doc).empty()) return whole(ctx);
        return PartsCommand::start(ctx, args);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (!m_asking && in.kind == Input::Kind::Enter && partsByObject(ctx.doc, kinds()).empty() && !selectedSubDs(ctx.doc).empty())
            return whole(ctx);
        return PartsCommand::input(ctx, in);
    }

protected:
    unsigned kinds() const override { return SubDPickFaces; }
    const char* doing() const override { return "subdivide (or select whole SubD objects)"; }
    bool symmetric() const override { return true; }
    bool change(SubDNet&, const NetParts&, double, Picked&, std::string&) const override { return false; }
    Step whole(CommandContext& ctx)
    {
        int changed = 0;
        for (ObjectId id : selectedSubDs(ctx.doc)) {
            ON_SubD s(*subdOf(ctx.doc, id));
            if (!s.GlobalSubdivide(1)) continue;
            s.ClearLowerSubdivisionLevels(1);
            std::string why;
            if (replaceWithNet(ctx.doc, id, subdNet(s), why)) ++changed;
        }
        if (!changed) return cancelled("Nothing was subdivided.");
        return done(plural(size_t(changed), "SubD object", "SubD objects") + " subdivided once (four times the faces, the same shape).");
    }
    Step runFaces(CommandContext& ctx)
    {
        int changed = 0;
        for (const auto& [id, parts] : partsByObject(ctx.doc, kinds())) {
            const ON_SubD* old = subdOf(ctx.doc, id);
            ON_SubD s(*old);
            const SubDNet net = subdNet(s);
            NetParts np = withSymmetricCopies(s, net, netParts(s, parts));
            ON_SimpleArray<ON_COMPONENT_INDEX> faces;
            const SubDIndex x = subdIndex(s);
            for (int f : np.faces) faces.Append(ON_COMPONENT_INDEX(ON_COMPONENT_INDEX::subd_face, int(x.faceIds[size_t(f)])));
            if (!s.LocalSubdivide(faces)) continue;
            std::string why;
            if (replaceWithNet(ctx.doc, id, subdNet(s), why)) ++changed;
        }
        ctx.doc.clearPointSelection();
        if (!changed) return cancelled("Nothing was subdivided.");
        return done("Picked faces subdivided in " + plural(size_t(changed), "SubD object.", "SubD objects."));
    }

public:
    // The parts step runs LocalSubdivide instead of a net change.
    Step input2(CommandContext& ctx) { return runFaces(ctx); }
};

class SubdivideFacesCommand : public SubdivideCommand {
public:
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (partsByObject(ctx.doc, kinds()).empty() && !selectedSubDs(ctx.doc).empty()) return whole(ctx);
        if (!partsByObject(ctx.doc, kinds()).empty()) return runFaces(ctx);
        return SubdivideCommand::start(ctx, args);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return more(selectPrompt());
        if (!partsByObject(ctx.doc, kinds()).empty()) return runFaces(ctx);
        if (!selectedSubDs(ctx.doc).empty()) return whole(ctx);
        return cancelled("No SubD faces or objects picked.");
    }
};

// ---- Bridge, Stitch: two chains of open edges, in one SubD or two (the second is joined into the first).

class TwoChainsCommand : public PartsCommand {
public:
    explicit TwoChainsCommand(bool stitch) : m_stitch(stitch) {}
    const char* name() const override { return m_stitch ? "Stitch" : "Bridge"; }

protected:
    // Bridge takes faces too (the user, 2026-11-14: a closed SubD has no open edges): the faces are taken out and the
    // openings they leave bridged, as in polygon modelers.
    // Stitch takes any edges, and two points (docs/commands/subd_stitch_relax.md).
    unsigned kinds() const override { return m_stitch ? (SubDPickEdges | SubDPickVertices) : (SubDPickEdges | SubDPickFaces); }
    const char* doing() const override
    {
        return m_stitch ? "stitch (two runs of edges, or two points)" : "bridge (two runs of open edges, or two faces)";
    }
    bool symmetric() const override { return false; }
    std::vector<OptionState> options() const override
    {
        if (m_stitch) return {};
        return {{"Segments", std::to_string(segments())}};
    }
    bool option(const std::string& k, const std::string& v) override
    {
        if (m_stitch || !startsWith("Segments", k)) return false;
        const auto n = parseNumber(v);
        if (!n || *n < 1 || *n > 32) return false;
        segments() = int(*n);
        return true;
    }
    bool change(SubDNet&, const NetParts&, double, Picked&, std::string&) const override { return false; }

public:
    static int& segments()
    {
        static int n = 1;
        return n;
    }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_segmentsStep = false;
        if (!args.empty()) option(keyValue(args).first, keyValue(args).second);
        if (!partsByObject(ctx.doc, kinds()).empty()) return afterPicking(ctx);
        return more(selectPrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            // At the segments step a plain number is the count (the user, 2026-11-14: Bridge with segments).
            if (m_segmentsStep)
                if (const auto n = parseNumber(in.text)) {
                    if (*n < 1 || *n > 32) return more(segmentsPrompt(), "Segments go from 1 to 32.");
                    segments() = int(*n);
                    return more(segmentsPrompt());
                }
            const auto [k, v] = keyValue(in.text);
            const bool ok = option(k, v);
            return more(m_segmentsStep ? segmentsPrompt() : selectPrompt(), ok ? std::string() : "Unknown option.");
        }
        if (in.kind != Input::Kind::Enter) return more(m_segmentsStep ? segmentsPrompt() : selectPrompt());
        if (m_segmentsStep) return join(ctx);
        return afterPicking(ctx);
    }
    // The segments step: the bridge as it would be, its smooth surface's lines.
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (!m_segmentsStep) return pv;
        Built b;
        if (!build(ctx.doc, b)) return pv;
        if (auto r = subdOfNet(b.net, subdOf(ctx.doc, b.first)))
            for (auto& w : subdWire(*r)) pv.shapes.push_back(std::move(w));
        pv.highlight = true;
        pv.readout = std::to_string(segments()) + (segments() == 1 ? " segment" : " segments");
        return pv;
    }

private:
    bool m_stitch;
    bool m_segmentsStep = false;

    struct Built {
        SubDNet net;
        ObjectId first = 0, second = 0;
        std::vector<int> faces;  // the bridging faces
        std::string why;
        std::string said;  // Stitch: what it did
    };

    Prompt segmentsPrompt() const
    {
        Prompt p;
        p.text = "Segments across the bridge (a number), Enter to make it";
        p.options = options();
        return p;
    }

    // Bridge: check the picks make a bridge, then ask the segments with a preview; Stitch: at once.
    Step afterPicking(CommandContext& ctx)
    {
        if (m_stitch) return join(ctx);
        Built b;
        if (!build(ctx.doc, b)) return cancelled(b.why);
        m_segmentsStep = true;
        return more(segmentsPrompt());
    }

    // The picked parts made into the joined net, without touching the document.
    bool build(const Document& doc, Built& out) const
    {
        if (m_stitch) return buildStitch(doc, out);
        const auto byObject = partsByObject(doc, kinds());
        if (byObject.empty()) return out.why = "No SubD edges picked.", false;
        if (byObject.size() > 2) return out.why = "Pick open edges (or faces) on one or two SubD objects.", false;
        // One net holding both (the second object's points numbered after the first's).
        const ObjectId first = byObject.begin()->first;
        SubDNet net = subdNet(*subdOf(doc, first));
        const NetParts parts1 = netParts(*subdOf(doc, first), byObject.begin()->second);
        std::vector<std::pair<int, int>> edges = parts1.edges;
        std::vector<int> faces = m_stitch ? std::vector<int>() : parts1.faces;
        ObjectId second = 0;
        std::vector<std::pair<int, int>> edges2;
        if (byObject.size() == 2) {
            second = std::next(byObject.begin())->first;
            const ON_SubD* s2 = subdOf(doc, second);
            const int faceOff = int(net.faces.size());
            const int off = net.append(subdNet(*s2));
            const NetParts parts2 = netParts(*s2, std::next(byObject.begin())->second);
            for (auto [a, b] : parts2.edges) edges2.push_back({a + off, b + off});
            if (!m_stitch)
                for (int f : parts2.faces) faces.push_back(f + faceOff);
        }
        std::string& why = out.why;
        // Picked faces: the edges round each picked region (those whose face on the other side is not picked) become
        // open when the faces are taken out; each region gives one run.
        std::vector<std::pair<int, int>> around;
        if (!faces.empty()) {
            const std::set<int> picked(faces.begin(), faces.end());
            // Batch 31C (docs/commands/ai_native_plan_check.md): two picked regions side by side in one plane, facing
            // the same way, would be bridged by a band folded over itself: refused with the reason.
            {
                std::map<int, int> region;  // face -> its region (picked faces joined across shared edges)
                int regions = 0;
                for (int f : picked) {
                    if (region.count(f)) continue;
                    std::vector<int> todo{f};
                    region[f] = regions;
                    while (!todo.empty()) {
                        const int g = todo.back();
                        todo.pop_back();
                        const auto& G = net.faces[size_t(g)];
                        for (size_t i = 0; i < G.size(); ++i)
                            for (const auto& [h, place] : net.facesOf(G[i], G[(i + 1) % G.size()]))
                                if (picked.count(h) && !region.count(h)) region[h] = regions, todo.push_back(h);
                    }
                    ++regions;
                }
                if (regions == 2) {
                    ON_3dVector n[2] = {ON_3dVector::ZeroVector, ON_3dVector::ZeroVector};
                    ON_3dVector c[2] = {ON_3dVector::ZeroVector, ON_3dVector::ZeroVector};
                    int k[2] = {0, 0};
                    for (const auto& [f, r] : region) {
                        n[r] += net.normal(f);
                        c[r] += ON_3dVector(net.center(f));
                        ++k[r];
                    }
                    for (int r = 0; r < 2; ++r) {
                        n[r].Unitize();
                        c[r] = c[r] / double(k[r]);
                    }
                    const ON_3dVector d = c[1] - c[0];
                    const double apart = d.Length();
                    if (apart > 0 && n[0] * n[1] > 0.9 && std::abs(d * n[0]) < 0.1 * apart && std::abs(d * n[1]) < 0.1 * apart) {
                        why = "The two picked faces lie side by side facing the same way: a bridge between them would fold "
                              "over itself. Pick faces that face each other (extrude both first, then pick the extruded "
                              "faces' sides that face each other).";
                        return false;
                    }
                }
            }
            for (int f : picked) {
                const auto& F = net.faces[size_t(f)];
                for (size_t i = 0; i < F.size(); ++i) {
                    const int a = F[i], b = F[(i + 1) % F.size()];
                    bool inside = false;
                    for (const auto& [g, place] : net.facesOf(a, b))
                        if (g != f && picked.count(g)) inside = true;
                    if (!inside) around.push_back({a, b});
                }
            }
            std::vector<std::vector<int>> kept;  // taken out without renumbering the points
            for (size_t f = 0; f < net.faces.size(); ++f)
                if (!picked.count(int(f))) kept.push_back(net.faces[f]);
            net.faces = std::move(kept);
        }
        std::vector<EdgeChain> chains = openEdgeChains(net, edges, &why);
        if (second) {
            const auto more2 = openEdgeChains(net, edges2, &why);
            chains.insert(chains.end(), more2.begin(), more2.end());
        }
        if (!around.empty()) {
            const auto holes = openEdgeChains(net, around, &why);
            chains.insert(chains.end(), holes.begin(), holes.end());
        }
        if (chains.size() != 2) {
            why = "Pick two separate runs of open edges, or two faces (" + std::to_string(chains.size()) + " found).";
            return false;
        }
        if (m_stitch) {
            if (!stitchChains(net, chains[0], chains[1], &why)) return false;
        } else {
            // Card 35L-B: loops of different point counts are joined with some three-sided faces; said, with how to even them.
            if (chains[0].closed && chains[1].closed && chains[0].pts.size() != chains[1].pts.size())
                out.said = " Some of them are three-sided: " + bridgeCountAdvice(int(chains[0].pts.size()), int(chains[1].pts.size())) + ".";
            // On a membrane (or its net edited since) a grid cell is `net` faces along its side: a bridge fewer faces
            // long leaves faces that are part of no cell, and Membrane run on it again then has to take the net itself
            // as its grid, twice as fine (the user, 2026-12-26: "用了subd的bridge，再点回Membrane 就会被细分一次").
            // The bridge is made a whole number of cells long.
            int rows = segments();
            if (const Object* o = doc.find(first); o && o->geometry)
                if (const auto grid = membraneGridOf(*o->geometry); grid && grid->net > 1 && rows % grid->net) {
                    const int fit = (rows / grid->net + 1) * grid->net;
                    out.said += " It is a membrane: the bridge is " + std::to_string(fit) + " faces long, not " + std::to_string(rows) + ", so that it makes whole cells of the membrane's grid (" +
                                std::to_string(grid->net) + " by " + std::to_string(grid->net) + " faces a cell) and Membrane keeps that grid.";
                    rows = fit;
                }
            out.faces = bridgeChains(net, chains[0], chains[1], rows, &why);
            if (out.faces.empty()) {
                why = "Nothing was bridged." + (why.empty() ? std::string() : " " + why);
                return false;
            }
            if (!faces.empty()) net.compact();  // the points inside the faces taken out
        }
        out.net = std::move(net);
        out.first = first;
        out.second = second;
        return true;
    }

    // Stitch (docs/commands/subd_stitch_relax.md): two runs of edges, open or not, or two points, on one SubD or two (the
    // second joined into the first); faces facing the other run taken off, the points welded, the seam relaxed.
    bool buildStitch(const Document& doc, Built& out) const
    {
        const auto byObject = partsByObject(doc, kinds());
        if (byObject.empty()) return out.why = "No SubD edges or points picked.", false;
        if (byObject.size() > 2) return out.why = "Pick edges or points on one or two SubD objects.", false;
        const ObjectId first = byObject.begin()->first;
        SubDNet net = subdNet(*subdOf(doc, first));
        NetParts parts = netParts(*subdOf(doc, first), byObject.begin()->second);
        ObjectId second = 0;
        if (byObject.size() == 2) {
            second = std::next(byObject.begin())->first;
            const ON_SubD* s2 = subdOf(doc, second);
            const int off = net.append(subdNet(*s2));
            const NetParts p2 = netParts(*s2, std::next(byObject.begin())->second);
            for (auto [a, b] : p2.edges) parts.edges.push_back({a + off, b + off});
            for (int v : p2.points) parts.points.push_back(v + off);
        }
        if (!parts.edges.empty() && !parts.points.empty())
            return out.why = "Pick either edges or points to stitch, not both.", false;
        if (!stitchNet(net, parts.edges, parts.points, out.said, &out.why)) return false;
        out.net = std::move(net);
        out.first = first;
        out.second = second;
        return true;
    }

    Step join(CommandContext& ctx)
    {
        // Symmetry editing (docs/commands/subd_symmetry_edit.md): Bridge does the parts across the mirror afterwards,
        // found again by where they are (the first bridge renumbers the SubD).
        std::vector<PartPlace> mirrored;
        int missing = 0;
        if (!m_stitch && mirrorEdit().on()) {
            std::vector<SubDPart> picked;
            for (const auto& [id, parts] : partsByObject(ctx.doc, kinds())) picked.insert(picked.end(), parts.begin(), parts.end());
            const MirrorFound found = mirrorPartners(ctx.doc, picked, mirrorEdit());
            mirrored = partPlaces(ctx.doc, found.partners);
            missing = found.missing;
        }
        Built b;
        if (!build(ctx.doc, b)) return cancelled(b.why);
        const ON_SubD* made = nullptr;
        std::string why;
        if (!replaceWithNet(ctx.doc, b.first, b.net, why, &made)) return cancelled(why);
        if (b.second) ctx.doc.remove(b.second);
        ctx.doc.clearPointSelection();
        Picked picked;
        picked.faces = b.faces;
        ctx.doc.setSubDParts(partsFromNet(*made, b.first, picked.faces));
        const std::string joined = b.second ? " The two SubD objects are one now." : "";
        if (m_stitch) return done(b.said + joined);
        size_t count = picked.faces.size();
        std::string across;
        if (!mirrored.empty()) {
            ctx.doc.setSubDParts(partsAtPlaces(ctx.doc, mirrored));
            Built m;
            const ON_SubD* made2 = nullptr;
            std::string why2;
            if (build(ctx.doc, m) && replaceWithNet(ctx.doc, m.first, m.net, why2, &made2)) {
                if (m.second) ctx.doc.remove(m.second);
                count += m.faces.size();
                across = " The mirror side was bridged too.";
                ctx.doc.clearPointSelection();
            } else {
                across = " The mirror side could not be bridged: " + (m.why.empty() ? why2 : m.why);
                ctx.doc.clearPointSelection();
            }
        }
        return done(plural(count, "face", "faces") + " bridging the open edges." + b.said + joined + across + mirrorMissingText(missing));
    }
};

// ---- InsertEdge, InsertPoint: a click on an edge.

class InsertOnEdgeCommand : public Command {
public:
    explicit InsertOnEdgeCommand(bool point) : m_point(point) {}
    const char* name() const override { return m_point ? "InsertPoint" : "InsertEdge"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_height.reset();
        if (!args.empty()) option(args);
        // Batch 27B (docs/commands/mcp_ai_modeling.md): InsertEdge cuts across SubD edges picked before it (at their
        // middles), as InsertEdgering does; options typed with the name are given first. Card 39J2: Height=H (or Z=H)
        // cuts them where they reach height H instead of at their middles (loops at measured heights, not evenly).
        if (!m_point && !partsByObject(ctx.doc, SubDPickEdges).empty()) {
            if (!ctx.optionsWaiting) return cutPicked(ctx);
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return more(p);
        }
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Enter && !m_point && !m_done && !partsByObject(ctx.doc, SubDPickEdges).empty())
            return cutPicked(ctx);
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter)
            return m_done ? done(plural(size_t(m_done), m_point ? "point" : "cut", m_point ? "points" : "cuts") + " made.") : cancelled();
        if (in.kind == Input::Kind::Text) return more(prompt(), option(in.text) ? std::string() : "Unknown option.");
        if (in.kind != Input::Kind::Edge || !in.object) return more(prompt());
        const ON_SubD* s = subdOf(ctx.doc, in.object);
        if (!s) return more(prompt());
        SubDNet net = subdNet(*s);
        const SubDIndex x = subdIndex(*s);
        const auto [a, b] = x.edge(unsigned(in.part));
        if (a < 0) return more(prompt());
        const double t = paramOn(net, a, b, in.point);
        // With a symmetry, the copies of the edge are cut at the same place.
        std::vector<std::tuple<int, int, double>> cuts{{a, b, t}};
        NetParts np = withSymmetricCopies(*s, net, NetParts{{}, {{a, b}}, {}});
        const ON_Symmetry sym = subdSymmetry(*s);
        if (sym.IsSet()) {
            const auto partners = symmetryPartners(net.pts, sym);
            for (size_t k = 0; k < partners[size_t(a)].size(); ++k) {
                const int pa = partners[size_t(a)][k], pb = partners[size_t(b)][k];
                if (pa >= 0 && pb >= 0 && SubDNet::key(pa, pb) != SubDNet::key(a, b)) cuts.push_back({pa, pb, t});
            }
        }
        // Symmetry editing (the status bar's Sym X/Y/Z): the partner edges found across the mirror in this SubD, cut where
        // the mirror image of the cut lies (the user, 2026-11-14: some inserted edges had no symmetric twin).
        if (mirrorEdit().on()) {
            const ON_Xform m = mirrorXformFor(ctx.doc, ObjectId(in.object), mirrorEdit());
            ON_3dPoint at = net.pts[size_t(a)] + t * (net.pts[size_t(b)] - net.pts[size_t(a)]);
            at.Transform(m);
            for (auto [u, w] : np.edges) {
                if (SubDNet::key(u, w) == SubDNet::key(a, b)) continue;
                bool listed = false;
                for (const auto& c : cuts)
                    if (SubDNet::key(std::get<0>(c), std::get<1>(c)) == SubDNet::key(u, w)) listed = true;
                if (listed) continue;
                const ON_3dVector d = net.pts[size_t(w)] - net.pts[size_t(u)];
                const double len2 = d * d;
                if (!(len2 > 0)) continue;
                const double tw = std::clamp(((at - net.pts[size_t(u)]) * d) / len2, 0.02, 0.98);
                cuts.push_back({u, w, tw});
            }
        }
        std::string why;
        bool any = false;
        for (const auto& [u, w, tt] : cuts) {
            if (net.facesOf(u, w).empty()) continue;  // cut already by the ring through another copy
            if (m_point) any = splitEdge(net, u, w, tt) >= 0 || any;
            else any = insertEdgeRing(net, u, w, tt, m_ring, &why) >= 0 || any;
        }
        if (!any) return more(prompt(), why.empty() ? "Nothing to cut there." : why);
        if (!replaceWithNet(ctx.doc, in.object, net, why)) return more(prompt(), why);
        ++m_done;
        return more(prompt(), m_point ? "Point added." : "Edge inserted.");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        (void)ctx;
        (void)cursor;
        return pv;
    }

private:
    bool m_point, m_ring = true;
    int m_done = 0;
    std::optional<double> m_height;  // card 39J2: Height=H cuts the picked edges at that height
    // The picked SubD edges (and their symmetric copies) each cut across at the middle.
    Step cutPicked(CommandContext& ctx)
    {
        int missing = 0, changed = 0;
        std::string why;
        std::vector<std::string> outside;
        std::vector<SubDPart> after;
        for (const auto& [id, parts] : editParts(ctx.doc, SubDPickEdges, true, &missing)) {
            const ON_SubD* s = subdOf(ctx.doc, id);
            if (!s) continue;
            SubDNet net = subdNet(*s);
            const NetParts np = withSymmetricCopies(*s, net, netParts(*s, parts));
            std::vector<int> made;
            std::set<std::pair<int, int>> seen;
            for (auto [a, b] : np.edges) {
                if (net.facesOf(a, b).empty() || !seen.insert(SubDNet::key(a, b)).second) continue;  // cut already by a ring
                double t = 0.5;
                if (m_height) {
                    const double za = net.pts[size_t(a)].z, zb = net.pts[size_t(b)].z;
                    if (std::abs(zb - za) < 1e-12 || (*m_height - za) * (*m_height - zb) > 0) {
                        char b2[160];
                        std::snprintf(b2, sizeof b2, "an edge from z %g to %g does not reach height %g (left uncut)", za, zb, *m_height);
                        outside.push_back(b2);
                        continue;
                    }
                    t = std::clamp((*m_height - za) / (zb - za), 0.02, 0.98);
                }
                const int n = insertEdgeRing(net, a, b, t, m_ring, &why);
                if (n >= 0) made.push_back(n);
            }
            if (made.empty()) continue;
            const ON_SubD* result = nullptr;
            if (!replaceWithNet(ctx.doc, id, net, why, &result)) continue;
            for (const SubDPart& p : partsFromNet(*result, id, {}, {}, made)) after.push_back(p);
            ++changed;
        }
        ctx.doc.clearPointSelection();
        ctx.doc.setSubDParts(after);
        std::string notCut;
        if (!outside.empty()) notCut = " Not cut: " + outside.front() + (outside.size() > 1 ? " (and " + std::to_string(outside.size() - 1) + " more)." : ".");
        if (!changed) return cancelled(why.empty() ? std::string("Nothing to cut there.") + notCut : why + notCut);
        std::string at;
        if (m_height) {
            char b[64];
            std::snprintf(b, sizeof b, " at height %g", *m_height);
            at = b;
        }
        return done("Edge inserted" + at + " in " + plural(size_t(changed), "SubD object.", "SubD objects.") + mirrorMissingText(missing) + notCut);
    }
    bool option(const std::string& text)
    {
        if (m_point) return false;
        const auto [k, v] = keyValue(text);
        if ((lower(k) == "z" || (k.size() >= 2 && startsWith("Height", k))) && !v.empty()) {
            const auto n = parseNumber(v);
            if (!n) return false;
            m_height = *n;
            return true;
        }
        const std::string val = startsWith("Type", k) ? v : k;
        if (val.empty()) m_ring = !m_ring;
        else if (startsWith("Ring", val)) m_ring = true;
        else if (startsWith("Single", val)) m_ring = false;
        else return false;
        return true;
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_point ? "Click on a SubD edge where to add a point (Enter when done)"
                         : "Click on a SubD edge where to cut across (Enter when done)";
        p.subdParts = SubDPickEdges;
        if (!m_point) p.options = {{"Type", m_ring ? "Ring" : "Single"}};
        return p;
    }
    // Where on the control edge a-b the clicked point (on the limit curve, or the edge itself) lies.
    static double paramOn(const SubDNet& net, int a, int b, const ON_3dPoint& at)
    {
        if (!at.IsValid()) return 0.5;
        const ON_Line l(net.pts[size_t(a)], net.pts[size_t(b)]);
        double t = 0.5;
        l.ClosestPointTo(at, &t);
        return std::clamp(t, 0.05, 0.95);
    }
};

// ---- OffsetSubD

class OffsetSubDCommand : public Command {
public:
    const char* name() const override { return "OffsetSubD"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!selectedSubDs(ctx.doc).empty()) return asking();
        return more(selectPrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_asking) {
            if (in.kind == Input::Kind::Text) {
                // Batch 33C: the option set first, so the prompt shows it (made in the same call, it showed the old value).
                const bool known = option(in.text);
                return more(selectPrompt(), known ? "" : "Unknown option.");
            }
            if (in.kind != Input::Kind::Enter) return more(selectPrompt());
            if (selectedSubDs(ctx.doc).empty()) return cancelled("No SubD objects selected.");
            return asking();
        }
        if (in.kind == Input::Kind::Enter) return run(ctx, distance());
        if (in.kind == Input::Kind::Text) {
            if (const auto d = parseNumber(in.text)) return run(ctx, *d);
            const auto [k, v] = keyValue(in.text);
            if (startsWith("Distance", k))
                if (const auto d = parseNumber(v)) {
                    distance() = *d;
                    return more(distancePrompt());
                }
            const bool known = option(in.text);  // batch 33C: before the prompt that shows it
            return more(distancePrompt(), known ? "" : "Unknown option.");
        }
        return more(distancePrompt());
    }
    static double& distance()
    {
        static double d = 1;
        return d;
    }
    static bool& solid()
    {
        static bool s = false;
        return s;
    }

private:
    bool m_asking = false;
    bool m_solid = solid();  // this run's; kept for the next when it finishes
    // Card CMDFIX2 (11): Fast=Yes offsets the control net only (no fitting of the smooth surface); No each run.
    bool m_fast = false;
    Step asking()
    {
        m_asking = true;
        return more(distancePrompt());
    }
    bool option(const std::string& text)
    {
        const auto [k, v] = keyValue(text);
        if (startsWith("Fast", k) && k.size() >= 2) {  // card CMDFIX2 (11)
            m_fast = v.empty() ? !m_fast : startsWith("Yes", v);
            return true;
        }
        if (!startsWith("Solid", k)) return false;
        m_solid = v.empty() ? !m_solid : startsWith("Yes", v);
        return true;
    }
    Prompt selectPrompt() const
    {
        Prompt p;
        p.text = "Select SubD objects to offset (Enter when done)";
        p.selectObjects = true;
        p.selectKinds = SelectSubD;
        p.options = {{"Solid", m_solid ? "Yes" : "No"}, {"Fast", m_fast ? "Yes" : "No"}};
        return p;
    }
    Prompt distancePrompt() const
    {
        Prompt p;
        p.text = "Offset distance (out along the surface's normals; less than 0 inward)";
        std::string d = std::to_string(distance());
        p.options = {{"Distance", d.substr(0, d.find('.') + 3)}, {"Solid", m_solid ? "Yes" : "No"}, {"Fast", m_fast ? "Yes" : "No"}};
        return p;
    }
    Step run(CommandContext& ctx, double d)
    {
        distance() = d;
        solid() = m_solid;
        int changed = 0;
        std::string why, measuredText;
        for (ObjectId id : selectedSubDs(ctx.doc)) {
            const ON_SubD* s = subdOf(ctx.doc, id);
            // Card 34C (docs/commands/ai_freeform.md): offset on the smooth surface. Moving the control points by the
            // distance moved the smooth surface less (300 gave walls of about 230): the points are fitted until the new
            // smooth surface lies the distance off the old one, and that distance is measured.
            OffsetMeasure m;
            auto made = m_fast ? subdOffsetNetOnly(*s, d, m_solid, &m, &why) : subdOffsetTrue(*s, d, m_solid, &m, &why);
            if (!made) continue;
            setSubDSymmetry(*made, ON_Symmetry::Unset);
            // A new object; the original stays (as the NURBS Offset commands do).
            const Object o = *ctx.doc.find(id);
            if (ctx.doc.add(*made, o.layer, &o.frame)) {
                ++changed;
                measuredText = m.text();
            }
        }
        if (!changed) return cancelled("Nothing was offset." + (why.empty() ? std::string() : " " + why));
        return done(plural(size_t(changed), "SubD object", "SubD objects") + " offset" + (m_solid ? " as solid shells" : "") +
                    (m_fast ? " (Fast: the control net moved, not fitted)." : ".") +
                    (changed == 1 && !measuredText.empty() ? " The smooth surface lies " + measuredText + " off the old one." : std::string()));
    }
};

// ---- AppendtoSubD: meshes and other SubD objects joined into one SubD (welded where open edges meet).

class AppendToSubDCommand : public Command {
public:
    const char* name() const override { return "AppendtoSubD"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        // Picked beforehand: the first SubD picked is the one added to.
        if (ctx.doc.selected().size() > 1)
            for (const auto& [id, batch] : ctx.doc.selectionOrder())
                if (const Object* o = ctx.doc.find(id); o && ON_SubD::Cast(o->geometry.get())) {
                    m_target = id;
                    return run(ctx);
                }
        ctx.doc.clearSelection();
        return more(targetPrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return more(m_target ? addPrompt() : targetPrompt());
        if (!m_target) {
            const auto subds = selectedSubDs(ctx.doc);
            if (subds.empty()) return cancelled("No SubD object picked.");
            m_target = subds[0];
            ctx.doc.clearSelection();
            return more(addPrompt());
        }
        return run(ctx);
    }

private:
    ObjectId m_target = 0;
    static Prompt targetPrompt()
    {
        Prompt p;
        p.text = "Select the SubD object to add to";
        p.selectObjects = true;
        p.selectKinds = SelectSubD;
        return p;
    }
    static Prompt addPrompt()
    {
        Prompt p;
        p.text = "Select meshes or SubD objects to add to it (Enter when done)";
        p.selectObjects = true;
        p.selectKinds = SelectSubD | SelectMeshes;
        return p;
    }
    Step run(CommandContext& ctx)
    {
        const ON_SubD* target = subdOf(ctx.doc, m_target);
        if (!target) return cancelled("The SubD to add to is gone.");
        SubDNet net = subdNet(*target);
        std::vector<ObjectId> used;
        for (ObjectId id : ctx.doc.selected()) {
            if (id == m_target) continue;
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            if (const auto* s = ON_SubD::Cast(o->geometry.get())) net.append(subdNet(*s));
            else if (const auto* m = ON_Mesh::Cast(o->geometry.get())) {
                auto s = subdFromMesh(*m, true);
                if (!s) continue;
                net.append(subdNet(*s));
            } else continue;
            used.push_back(id);
        }
        if (used.empty()) return cancelled("No meshes or SubD objects to add.");
        const int welded = weldPoints(net, std::max(ctx.doc.absoluteTolerance(), 1e-9), false);
        orientFaces(net);
        std::string why;
        if (!replaceWithNet(ctx.doc, m_target, net, why)) return cancelled(why);
        for (ObjectId id : used) ctx.doc.remove(id);
        ctx.doc.setSelection({m_target});
        return done(plural(used.size(), "object", "objects") + " added to the SubD" +
                    (welded ? ", joined at " + plural(size_t(welded), "point.", "points.") : "."));
    }
};

// ---- SingleSubDface: a polygon of points, one SubD face.

class SingleSubDFaceCommand : public Command {
public:
    const char* name() const override { return "SingleSubDface"; }
    Step start(CommandContext&, const std::string&) override
    {
        m_sharp = rememberedOption(name(), "Corners") == "Sharp";
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            if (const std::string t = lower(in.text); t.rfind("corners", 0) == 0) {
                const std::string v = t.size() > 8 ? t.substr(8) : std::string();
                if (v.empty()) m_sharp = !m_sharp;
                else if (std::string("sharp").rfind(v, 0) == 0) m_sharp = true;
                else if (std::string("round").rfind(v, 0) == 0) m_sharp = false;
                else return more(prompt(), "Corners is Round or Sharp.");
                rememberOption(name(), "Corners", m_sharp ? "Sharp" : "Round");
                return more(prompt());
            }
            if (const auto p = parsePoint(in.text, ctx.cplane, m_pts.empty() ? ctx.lastPoint : std::optional(m_pts.back()))) return add(ctx, *p);
            return more(prompt(), "Type a point.");
        }
        if (in.kind == Input::Kind::Point) return add(ctx, in.point);
        if (in.kind == Input::Kind::Enter) return make(ctx);
        return more(prompt());
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        PreviewPolyline pl(m_pts.begin(), m_pts.end());
        if (cursor.IsValid()) pl.push_back(cursor);
        if (!pl.empty()) pl.push_back(pl.front());
        if (pl.size() >= 2) pv.shapes.push_back(pl);
        pv.markers = m_pts;
        return pv;
    }
    std::vector<PreviewPolyline> snapTargets() const override { return {PreviewPolyline(m_pts.begin(), m_pts.end())}; }

private:
    std::vector<ON_3dPoint> m_pts;
    bool m_sharp = false;  // corners kept sharp in the smooth form too (before 2026-12-14 always: smooth then showed no change)
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_pts.size() < 3 ? "Corner of the face" : "Next corner (Enter to finish)";
        p.options.push_back({"Corners", m_sharp ? "Sharp" : "Round", {"Round", "Sharp"}, OptionState::Kind::Choice});
        if (!m_pts.empty()) p.orthoFrom = m_pts.back();
        return p;
    }
    Step add(CommandContext& ctx, const ON_3dPoint& p)
    {
        if (!m_pts.empty() && p.DistanceTo(m_pts.back()) <= ctx.doc.absoluteTolerance()) return more(prompt(), "That point is where the last one is.");
        if (m_pts.size() >= 3 && p.DistanceTo(m_pts.front()) <= ctx.doc.absoluteTolerance()) return make(ctx);
        m_pts.push_back(p);
        return more(prompt());
    }
    Step make(CommandContext& ctx)
    {
        if (m_pts.size() < 3) return cancelled("A face needs three or more corners.");
        SubDNet net;
        net.pts = m_pts;
        std::vector<int> F;
        for (size_t i = 0; i < m_pts.size(); ++i) {
            F.push_back(int(i));
            if (m_sharp) net.corners.insert(int(i));
        }
        // Facing up from the construction plane.
        net.faces.push_back(F);
        if (net.normal(0) * ctx.cplane.zaxis < 0) std::reverse(net.faces[0].begin(), net.faces[0].end());
        // A SubD's face is divided from its middle: with corners that turn inwards it would fold over its own edge, so it
        // is cut there into convex faces.
        std::vector<ON_3dPoint> loop;
        for (int v : net.faces[0]) loop.push_back(net.pts[size_t(v)]);
        const auto parts = concaveParts(loop, false);
        if (!parts.empty()) {
            const std::vector<int> whole = net.faces[0];
            net.faces.clear();
            for (const auto& part : parts) {
                net.faces.emplace_back();
                for (int i : part) net.faces.back().push_back(whole[size_t(i)]);
                // With sharp corners the cuts are creases: smooth, they would move over the polygon's edge at a narrow corner.
                const auto& f = net.faces.back();
                for (size_t i = 0; m_sharp && i < f.size(); ++i) net.creases.insert(SubDNet::key(f[i], f[(i + 1) % f.size()]));
            }
        }
        std::string why;
        auto s = subdOfNet(net, nullptr, &why);
        if (!s) return cancelled(why);
        const ObjectId id = ctx.doc.add(*s);
        if (!id) return cancelled("The face could not be added.");
        ctx.doc.setSelection({id});
        if (!parts.empty()) return done(tr("A polygon of %1 corners made of %2 SubD faces: it turns inwards, where one face would fold over.", std::to_string(m_pts.size()), std::to_string(parts.size())));
        return done("A SubD face of " + std::to_string(m_pts.size()) + " corners made.");
    }
};

// ---- RepairSubD

class RepairSubDCommand : public Command {
public:
    const char* name() const override { return "RepairSubD"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!selectedSubDs(ctx.doc).empty()) return run(ctx);
        Prompt p;
        p.text = "Select SubD objects to check and repair (Enter when done)";
        p.selectObjects = true;
        p.selectKinds = SelectSubD;
        return more(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return start(ctx, {});
        if (selectedSubDs(ctx.doc).empty()) return cancelled("No SubD objects selected.");
        return run(ctx);
    }

private:
    Step run(CommandContext& ctx)
    {
        std::string out;
        int fixed = 0, fine = 0;
        for (ObjectId id : selectedSubDs(ctx.doc)) {
            const ON_SubD* s = subdOf(ctx.doc, id);
            SubDNet net = subdNet(*s);
            std::string report;
            if (!repairNet(net, std::max(ctx.doc.absoluteTolerance() * 1e-3, 1e-9), report)) continue;
            if (report.empty() && s->IsValid()) {
                ++fine;
                continue;
            }
            std::string why;
            if (!replaceWithNet(ctx.doc, id, net, why)) {
                out += " #" + std::to_string(id) + ": " + why;
                continue;
            }
            ++fixed;
            out += " #" + std::to_string(id) + ": " + (report.empty() ? "made valid again" : report) + ".";
        }
        if (!fixed) return done(fine ? plural(size_t(fine), "SubD object checked: nothing to repair.", "SubD objects checked: nothing to repair.") + out
                                     : "Nothing could be repaired." + out);
        return done("Repaired " + plural(size_t(fixed), "SubD object.", "SubD objects.") + out);
    }
};

}  // namespace

// Batch 30C (docs/commands/ai_native_schema.md): OffsetSubD's remembered Solid, which Thicken (handing it a SubD with
// Solid=Yes) puts back after, so OffsetSubD's own next run is as the user left it. Declared in FaceOpsCommands.cpp.
bool& offsetSubDSolid() { return OffsetSubDCommand::solid(); }

}  // namespace dn

DN_COMMAND("InsertEdge", dn::InsertOnEdgeCommand(false))
DN_COMMAND("InsertPoint", dn::InsertOnEdgeCommand(true))
DN_COMMAND("InsertEdgeloop", dn::InsertLoopCommand(false))
DN_COMMAND("InsertEdgering", dn::InsertLoopCommand(true))
DN_COMMAND("MergeFaces", dn::MergeSubDFacesCommand())
DN_COMMAND("Bridge", dn::TwoChainsCommand(false))
DN_COMMAND("Stitch", dn::TwoChainsCommand(true))
DN_COMMAND("Fill", dn::FillCommand())
DN_COMMAND("ExtrudeSubD", dn::ExtrudeSubDCommand())
DN_COMMAND("SubDCap", dn::SubDCapCommand())
DN_COMMAND("SubDSplit", dn::CutCommand(false))
DN_COMMAND("SubDLoopCut", dn::CutCommand(true))
DN_COMMAND("OffsetSubD", dn::OffsetSubDCommand())
DN_COMMAND("Bevel", dn::BevelCommand())
DN_COMMAND("BevelVertex", dn::BevelVertexCommand())
DN_COMMAND("Subdivide", dn::SubdivideFacesCommand())
DN_COMMAND("SubDExpandEdges", dn::ExpandEdgesCommand())
DN_COMMAND("Crease", dn::CreaseCommand(true))
DN_COMMAND("RemoveCrease", dn::CreaseCommand(false))
DN_COMMAND("AlignVertices", dn::AlignVerticesCommand())
DN_COMMAND("AppendtoSubD", dn::AppendToSubDCommand())
DN_COMMAND("SingleSubDface", dn::SingleSubDFaceCommand())
DN_COMMAND("RepairSubD", dn::RepairSubDCommand())
