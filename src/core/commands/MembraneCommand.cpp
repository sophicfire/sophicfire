// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Membrane (docs/commands/membrane.md): a coarse mesh, SubD or surface, then its anchors, held edges, holes, cuts and
// bridges with the cloth between them shown live; what it makes opens again with a double click (GenRecord). The model
// is in core/Membrane.

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <utility>

#include "core/Command.h"
#include "core/GenRecord.h"
#include "core/Membrane.h"
#include "core/Meshing.h"
#include "core/PointInput.h"
#include "core/Tr.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn {

namespace {

constexpr const char* kName = "Membrane";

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

enum class Tool { Anchor, Edge, Hole, Cut, Bridge, Attach };
const char* const kTools[] = {"Anchor", "HoldEdge", "Hole", "Cut", "Bridge", "Attach"};

struct Settings {
    MembraneSettings m;
    int cells = 4;
    int result = 2;  // a SubD result's faces along each coarse face's side (no more than the cloth's)
    double holeSize = 60;
    double thickness = 0;
    double transition = 0;  // 0: a quarter of the size
    bool mesh = false;
    bool join = true;
    bool keep = false;
    bool nodes = true;  // anchors go to the coarse net's crossings
    bool holdRims = true;    // round rims held all along, or at their points
    bool joinHoles = true;   // holes side by side are one opening
    bool wholeFace = false;  // Hole: a click takes the whole flat part
    bool wholeEdge = false;  // HoldEdge, Bridge: a click takes the whole edge, not one section of it
    int bridgeRows = 0;      // Bridge: rows of faces across the gap (0: as many as keep the faces about square)
};
Settings& remembered()
{
    static Settings s;
    return s;
}

bool takes(const ON_Geometry* g) { return g && (ON_Brep::Cast(g) || ON_Surface::Cast(g) || ON_SubD::Cast(g) || ON_Mesh::Cast(g)); }

class MembraneCommand : public Command {
public:
    const char* name() const override { return kName; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_s = m_start = remembered();
        std::vector<ObjectId> ids = ctx.doc.selected();
        if (args.rfind("add ", 0) == 0) {  // come back after something was drawn (comesBack): the membrane, then the new pieces
            std::istringstream in(args.substr(4));
            ObjectId id = 0;
            in >> id;
            take(ctx, id);
            if (m_old.empty()) return {Step::State::Cancelled, {}, {}};
            Step s = begin(ctx);
            if (s.state != Step::State::Continue) return s;
            std::vector<ObjectId> more;
            while (in >> id) more.push_back(id);
            ctx.doc.setSelection(more);
            m_stage = Stage::Add;
            return cont();
        }
        if (!args.empty() && std::all_of(args.begin(), args.end(), [](unsigned char c) { return std::isdigit(c); })) ids = {std::stoull(args)};
        for (ObjectId id : ids) take(ctx, id);
        if (m_sources.empty() && m_old.empty()) return cont();
        return begin(ctx);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (ctx.escapeKey && (m_stage == Stage::Other || m_stage == Stage::Value || m_stage == Stage::Add || m_first || !m_pieces.empty())) {
                m_stage = Stage::Shape;
                m_pieces.clear();
                m_first.reset();
                return cont();
            }
            return {Step::State::Cancelled, {}, {}};
        }
        switch (m_stage) {
        case Stage::Select:
            if (in.kind == Input::Kind::Text) return option(ctx, in.text);
            if (in.kind != Input::Kind::Enter) return cont();
            for (ObjectId id : ctx.doc.selected()) take(ctx, id);
            if (m_sources.empty() && m_old.empty()) return {Step::State::Cancelled, {}, tr("No SubD, mesh or surface selected.")};
            return begin(ctx);
        case Stage::Add: {
            if (in.kind == Input::Kind::Text) {
                m_stage = Stage::Shape;
                return in.text == "Undo" ? cont() : option(ctx, in.text);
            }
            if (in.kind != Input::Kind::Enter) return cont();
            Was before = was(ctx);
            std::string why;
            for (ObjectId id : ctx.doc.selected()) take(ctx, id);
            ctx.doc.clearSelection();
            m_stage = Stage::Shape;
            if (!gather(ctx, why)) return cont(why);
            keep(std::move(before));
            return reshape(ctx);
        }
        case Stage::Value:
            m_stage = Stage::Shape;
            if (in.kind == Input::Kind::Text) return option(ctx, in.text.find('=') == std::string::npos ? m_pending + "=" + in.text : in.text);
            return cont();
        case Stage::Other:
            if (in.kind == Input::Kind::Edge) return attach(ctx, ObjectId(in.object), in.part);
            if (in.kind == Input::Kind::Text) {
                m_stage = Stage::Shape;
                m_first.reset();
                return option(ctx, in.text);
            }
            if (in.kind == Input::Kind::Enter) {
                m_stage = Stage::Shape;
                m_first.reset();
            }
            return cont();
        case Stage::Shape: break;
        }
        if (in.kind == Input::Kind::Text && in.text.find('=') != std::string::npos) return option(ctx, in.text);
        if (m_stale) reshape(ctx, {}, true);
        if (in.kind == Input::Kind::Enter) {
            if (m_first) {
                m_first.reset();
                return cont();
            }
            if (!m_pieces.empty()) return bridgePieces(ctx);
            return make(ctx);
        }
        if (in.kind == Input::Kind::Text) {
            if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return click(ctx, *p, false);
            return option(ctx, in.text);
        }
        if (in.kind == Input::Kind::Drag) return drag(ctx, in);
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) return click(ctx, in.point, bool(ctx.cursorRay));
        return cont();
    }

    // Another command starts: after Add (something is drawn to be added) or with changes made, the membrane is kept as it
    // is, its anchors with it.
    std::optional<Step> interrupted(CommandContext& ctx, const std::string& by) override
    {
        m_kept = 0;
        if (m_stage == Stage::Select || m_shape.empty() || by == "Undo" || by == "Redo" || by == kName) return std::nullopt;
        const bool adding = m_stage == Stage::Add;
        if (!adding && std::none_of(m_undo.begin(), m_undo.end(), [](const Was& w) { return w.mouse || w.option.empty(); })) return std::nullopt;
        if (m_stale) reshape(ctx, {}, true);
        Step s = make(ctx);
        if (s.state != Step::State::Done) return std::nullopt;
        if (adding) m_kept = m_made;
        return s;
    }
    ComeBack comesBack(const Document& doc) const override
    {
        if (!m_kept) return {};
        std::map<ObjectId, const ON_Geometry*> known;
        for (const Object& o : doc.objects()) known[o.id] = o.geometry.get();
        return [known, id = m_kept](const Document& d) -> std::string {
            if (!d.find(id)) return "-";
            std::string pieces;
            for (const Object& o : d.objects()) {  // drawn since, or changed
                const auto was = known.find(o.id);
                if (o.id == id || o.hidden || !takes(o.geometry.get()) || (was != known.end() && was->second == o.geometry.get())) continue;
                pieces += " " + std::to_string(o.id);
            }
            return pieces.empty() ? pieces : "add " + std::to_string(id) + pieces;
        };
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_stage == Stage::Select || m_shape.empty()) return pv;
        if (m_shown) pv.meshes.push_back({m_shown, ON_Color(226, 228, 232)});
        pv.shapes = m_cage;
        PreviewMarks held;
        held.color = ON_Color(31, 111, 235);
        for (const auto& l : m_heldLines) held.curves.push_back(l);
        if (!held.curves.empty()) pv.marks.push_back(held);
        for (size_t i = 0; i < m_model.anchors.size(); ++i) {
            Preview::Handle grip;
            grip.base = grip.tip = m_model.anchors[i].at;
            grip.style = 5;
            grip.active = int(i) == m_dragged;
            pv.moreHandles.push_back(grip);
            if (m_tool != Tool::Anchor || m_stage != Stage::Shape) continue;
            Preview::Handle up = grip;
            up.style = 3, up.color = 2, up.tip = grip.base + m_arrow * ctx.cplane.zaxis;
            up.active = int(i) == m_dragged && m_vertical;
            pv.moreHandles.push_back(up);
        }
        if (m_dragged >= 0) {
            const ON_3dPoint& p = m_model.anchors[size_t(m_dragged)].at;
            pv.readout = num(p.x) + ", " + num(p.y) + ", " + num(p.z);
            return pv;
        }
        PreviewMarks mark;
        mark.color = ON_Color(232, 71, 43);
        if (m_first) addChain(mark, *m_first);
        for (const Rim& r : m_pieces) addChain(mark, r);
        // Bridge: which point of one run goes to which of the other, before it is made (dashed).
        if (m_stage == Stage::Shape && m_tool == Tool::Bridge && !m_shape.empty())
            if (const auto* pairs = pending())
                for (const auto& [a, b] : *pairs) pv.guides.push_back({onCloth(a), onCloth(b)});
        if (m_stage == Stage::Shape && ctx.cursorRay)
            if (const auto s = under(ctx)) {
                if (m_tool == Tool::Anchor) pv.dots.push_back(m_s.nodes ? node(*s, true).at : s->at);
                else if (m_tool == Tool::Hole)
                    for (int f : flatPart(s->cage)) addFace(mark, f);
                else if (m_tool == Tool::Cut) addSides(mark, {cageEdge(*s)});
                else if (m_tool == Tool::Edge) {
                    const EdgeChain c = lineNear(*s, true);
                    std::set<std::pair<int, int>> es;
                    for (size_t i = 0; i + 1 < c.pts.size(); ++i) es.insert(MembraneModel::key(c.pts[i], c.pts[i + 1]));
                    if (c.closed && !c.pts.empty()) es.insert(MembraneModel::key(c.pts.back(), c.pts.front()));
                    addSides(mark, es);
                }
                else if (const auto r = rimNear(s->at, true, pieceMode(), s->cage)) addChain(mark, *r);
            }
        if (!mark.curves.empty()) pv.marks.push_back(mark);
        return pv;
    }

private:
    enum class Stage { Select, Shape, Add, Other, Value };
    struct Spot {
        int cage = -1;
        double u = 0, v = 0;
        ON_3dPoint at;
    };
    struct Rim {  // a side of the cloth: a chain of cage edges, or a hole's rim
        EdgeChain chain;
        int hole = -1;
    };

    bool pieceMode() const { return m_tool == Tool::Bridge && !m_s.wholeEdge; }  // Bridge takes an edge a cage edge at a time

    Step cont(std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

    double transition() const { return m_s.transition > 0 ? m_s.transition : m_size / 5; }

    std::vector<OptionState> options() const
    {
        using K = OptionState::Kind;
        std::vector<OptionState> o;
        if (m_stage != Stage::Select) o.push_back({"Tool", kTools[int(m_tool)], {kTools, kTools + 6}, K::Choice});
        else o.push_back({"Cells", std::to_string(m_s.cells), {}, K::Number});
        const MembraneSettings& m = m_stage == Stage::Select ? m_s.m : m_model.s;
        o.push_back({"Density", std::to_string(m.density), {"1", "2", "4", "8", "16", "32"}, K::Choice});
        o.push_back({"Elasticity", num(m.elasticity), {}, K::Number});
        o.push_back({"EdgeTightness", num(m.tightness), {}, K::Number});
        o.push_back({"MinNeck", num(m.neck), {}, K::Number});
        o.push_back({"HoleSize", num(m_s.holeSize), {}, K::Number});
        if (!m_model.seams.empty()) {
            o.push_back({"TransitionWidth", num(transition()), {}, K::Number});
            o.push_back({"Join", m_s.join ? "Yes" : "No", {}, K::Toggle});
        }
        if ((m_tool == Tool::Bridge || m_tool == Tool::Edge) && m_stage != Stage::Select) o.push_back({"WholeEdge", m_s.wholeEdge ? "Yes" : "No", {}, K::Toggle});
        if (m_tool == Tool::Bridge && m_stage != Stage::Select) o.push_back({"BridgeSegments", std::to_string(m_bridged ? m_bridged->rows : m_s.bridgeRows), {}, K::Number});
        if (m_tool == Tool::Hole && m_stage != Stage::Select) {
            o.push_back({"JoinHoles", m_model.joinHoles ? "Yes" : "No", {}, K::Toggle});
            o.push_back({"WholeFace", m_s.wholeFace ? "Yes" : "No", {}, K::Toggle});
        }
        if (m_rings && m_stage != Stage::Select) o.push_back({"HoldRims", m_holdRims ? "Yes" : "No", {}, K::Toggle});
        o.push_back({"SnapToNodes", m_s.nodes ? "Yes" : "No", {}, K::Toggle});
        o.push_back({"Output", m_s.mesh ? "Mesh" : "SubD", {"SubD", "Mesh"}, K::Choice});
        if (!m_s.mesh) o.push_back({"ResultDensity", std::to_string(m_s.result), {"1", "2", "4", "8", "16", "32"}, K::Choice});
        o.push_back({"Thickness", num(m_s.thickness), {}, K::Number});
        o.push_back({"KeepObject", m_s.keep ? "Yes" : "No", {}, K::Toggle});
        if (m_stage != Stage::Select) {
            if (!m_pieces.empty()) o.push_back({"MakeBridge", ""});
            if (m_tool == Tool::Bridge && ((m_bridged && m_bridged->open) || pending())) o.push_back({"FlipBridge", ""});
            o.push_back({"Add", ""});
            o.push_back({"ClearAnchors", ""});
            if (!m_undo.empty() || !m_pieces.empty()) o.push_back({"Undo", ""});
            if (!m_redo.empty()) o.push_back({"Redo", ""});
        }
        return o;
    }

    std::shared_ptr<const PanelSpec> panel() const
    {
        using R = PanelSpec::Row;
        auto p = std::make_shared<PanelSpec>();
        const double size = m_size > 0 ? m_size : 100;
        const int dec = std::clamp(3 - int(std::floor(std::log10(size))), 0, 6);
        p->command = kName;
        p->title = QT_TRANSLATE_NOOP("DNURBS", "Membrane");
        p->icon = ":/assets/icons/surface.membrane.svg";
        p->about = QT_TRANSLATE_NOOP("DNURBS", "A stretched cloth held at anchors, made from a coarse mesh, a SubD or a surface. Holes, cuts and bridges are added with clicks.");
        if (m_stage == Stage::Select) {
            p->step = QT_TRANSLATE_NOOP("DNURBS", "Step 1 of 2: click a coarse mesh, a SubD or an untrimmed surface in a view, then press Continue (or Enter).");
            p->done = QT_TRANSLATE_NOOP("DNURBS", "Continue");
        } else if (m_stage == Stage::Add) {
            p->step = QT_TRANSLATE_NOOP("DNURBS", "Click another mesh, SubD, surface or membrane in a view (or draw one now), then press Continue (or Enter).");
            p->done = QT_TRANSLATE_NOOP("DNURBS", "Continue");
        }
        p->rows = {
            {R::Kind::Slider, "Cells", QT_TRANSLATE_NOOP("DNURBS", "Cells on a surface"), QT_TRANSLATE_NOOP("DNURBS", "A surface is divided into this many coarse faces each way (a mesh or a SubD keeps its own faces)"), 1, 20, 1, 50, 0},
            {R::Kind::Choice, "Tool", QT_TRANSLATE_NOOP("DNURBS", "Clicks"), QT_TRANSLATE_NOOP("DNURBS", "What a click on the membrane does: an anchor, a whole edge held, a hole, a cut, a bridge between two edges, or an edge attached to another object"), 0, 0, 0, 0, 0, {kTools, kTools + 6}},
            {R::Kind::Toggle, "WholeEdge", QT_TRANSLATE_NOOP("DNURBS", "Take whole edges"), QT_TRANSLATE_NOOP("DNURBS", "On: a click takes the whole edge. Off: click the sections you want, one by one")},
            {R::Kind::Toggle, "JoinHoles", QT_TRANSLATE_NOOP("DNURBS", "Join holes side by side"), QT_TRANSLATE_NOOP("DNURBS", "On: holes in faces next to each other are one large hole. Off: each face has its own")},
            {R::Kind::Toggle, "WholeFace", QT_TRANSLATE_NOOP("DNURBS", "Take whole flat areas"), QT_TRANSLATE_NOOP("DNURBS", "On: a click opens all the coarse faces that run on flat from the one clicked, such as the top of a cylinder. Off: one face")},
            {R::Kind::Toggle, "HoldRims", QT_TRANSLATE_NOOP("DNURBS", "Hold round rims all along"), QT_TRANSLATE_NOOP("DNURBS", "On: a tube's rims are held all round. Off: only at their points, the edge hanging in between them")},
            {R::Kind::Toggle, "SnapToNodes", QT_TRANSLATE_NOOP("DNURBS", "Anchors at grid crossings"), QT_TRANSLATE_NOOP("DNURBS", "A new anchor goes to the nearest crossing of the coarse mesh's lines, so the lines run up to its tip evenly. Off: anywhere on the membrane")},
            {R::Kind::Choice, "Density", QT_TRANSLATE_NOOP("DNURBS", "Density"), QT_TRANSLATE_NOOP("DNURBS", "Each face of the coarse mesh is divided this many ways"), 0, 0, 0, 0, 0, {"1", "2", "4", "8", "16", "32"}},
            {R::Kind::Slider, "Elasticity", QT_TRANSLATE_NOOP("DNURBS", "Elasticity %"), QT_TRANSLATE_NOOP("DNURBS", "0: the cloth keeps its size. Higher: it draws together more between the anchors"), 0, 100, 0, 100, 0},
            {R::Kind::Slider, "EdgeTightness", QT_TRANSLATE_NOOP("DNURBS", "Edge tightness %"), QT_TRANSLATE_NOOP("DNURBS", "Higher: the free edges and the rims of holes run straighter"), 0, 100, 0, 1000, 0},
            {R::Kind::Slider, "MinNeck", QT_TRANSLATE_NOOP("DNURBS", "Minimum neck %"), QT_TRANSLATE_NOOP("DNURBS", "No part is drawn narrower than this part of its first width, so the faces do not crowd"), 0, 60, 0, 100, 0},
            {R::Kind::Slider, "HoleSize", QT_TRANSLATE_NOOP("DNURBS", "Hole size %"), QT_TRANSLATE_NOOP("DNURBS", "The last hole's and the next ones' size in its face (100: the whole face)"), 5, 100, 1, 100, 0},
            {R::Kind::Slider, "TransitionWidth", QT_TRANSLATE_NOOP("DNURBS", "Transition width"), QT_TRANSLATE_NOOP("DNURBS", "How far in from an attached edge the membrane bends over from the other surface"), 0, size / 2, 0, 1e9, dec},
            {R::Kind::Toggle, "Join", QT_TRANSLATE_NOOP("DNURBS", "Join into one object"), QT_TRANSLATE_NOOP("DNURBS", "The membrane and what it is attached to become one object")},
            {R::Kind::Choice, "Output", QT_TRANSLATE_NOOP("DNURBS", "Output"), QT_TRANSLATE_NOOP("DNURBS", "A smooth SubD or a mesh"), 0, 0, 0, 0, 0, {"SubD", "Mesh"}},
            {R::Kind::Choice, "ResultDensity", QT_TRANSLATE_NOOP("DNURBS", "SubD faces per grid cell"), QT_TRANSLATE_NOOP("DNURBS", "The finished SubD's faces along each side of a coarse face. Fewer: a light net to edit, its flat and smooth views clearly different. More: closer to the cloth shown here"), 0, 0, 0, 0, 0, {"1", "2", "4", "8", "16", "32"}},
            {R::Kind::Slider, "Thickness", QT_TRANSLATE_NOOP("DNURBS", "Thickness"), QT_TRANSLATE_NOOP("DNURBS", "0: a sheet. Otherwise a solid this thick"), 0, size / 20, 0, 1e9, dec},
            {R::Kind::Toggle, "KeepObject", QT_TRANSLATE_NOOP("DNURBS", "Keep the object shown"), QT_TRANSLATE_NOOP("DNURBS", "Otherwise the coarse mesh is hidden once the membrane is made")},
            {R::Kind::Slider, "BridgeSegments", QT_TRANSLATE_NOOP("DNURBS", "Bridge rows"), QT_TRANSLATE_NOOP("DNURBS", "Rows of faces across the bridge's gap. 0: as many as keep its faces about square. Also changes the bridge just made"), 0, 8, 0, 16, 0},
            {R::Kind::Button, "MakeBridge", QT_TRANSLATE_NOOP("DNURBS", "Bridge the Picked Sections"), QT_TRANSLATE_NOOP("DNURBS", "Joins the sections picked on one edge to those on the other (Enter does the same)")},
            {R::Kind::Button, "FlipBridge", QT_TRANSLATE_NOOP("DNURBS", "Join the Other Way Round"), QT_TRANSLATE_NOOP("DNURBS", "Which end of one edge goes to which end of the other, swapped: for the sections picked (the dashed lines show it) or for the bridge just made")},
            {R::Kind::Button, "Add", QT_TRANSLATE_NOOP("DNURBS", "Add Another Piece..."), QT_TRANSLATE_NOOP("DNURBS", "Another mesh, SubD or membrane taken in, to bridge to")},
            {R::Kind::Button, "ClearAnchors", QT_TRANSLATE_NOOP("DNURBS", "Clear Anchors"), QT_TRANSLATE_NOOP("DNURBS", "Takes out every anchor and held edge")},
            {R::Kind::Button, "Undo", QT_TRANSLATE_NOOP("DNURBS", "Undo Last Change"), QT_TRANSLATE_NOOP("DNURBS", "The last click or drag taken back")},
            {R::Kind::Button, "Redo", QT_TRANSLATE_NOOP("DNURBS", "Redo Change"), QT_TRANSLATE_NOOP("DNURBS", "The change taken back, made again")},
        };
        if (m_stage == Stage::Select || m_stage == Stage::Add) p->hint = QT_TRANSLATE_NOOP("DNURBS", "Esc cancels.");
        else if (pieceMode()) p->hint = QT_TRANSLATE_NOOP("DNURBS", "Click sections next to each other on one edge, then on the other edge; click one again to let it go. Dashed lines show which ends will be joined: Join the Other Way Round swaps them. Enter bridges them; Bridge rows and Join the Other Way Round still change the bridge just made. Holes are taken whole.");
        else p->hint = QT_TRANSLATE_NOOP("DNURBS", "Click on the membrane to add an anchor, click an anchor to take it out, drag it to move it, drag its arrow to lift it. Enter or Done makes it, Esc cancels.");
        return p;
    }

    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Select:
        case Stage::Add:
            p.text = m_stage == Stage::Add ? tr("Select another mesh, SubD, surface or membrane, or draw one now. Press Enter when done")
                                           : tr("Select a coarse mesh, a SubD or a surface. Press Enter when done");
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectSubD | SelectMeshes;
            if (m_stage == Stage::Select) p.options = options();
            p.panel = panel();
            p.startsCommands = m_stage == Stage::Add;
            if (m_stage == Stage::Add) p.backspaceTyped = "Undo";
            return p;
        case Stage::Value: p.text = m_pending; return p;
        case Stage::Other:
            p.text = tr("Pick the open edge of the surface, SubD or mesh to attach it to");
            p.pickEdges = p.subdMeshParts = true;
            return p;
        case Stage::Shape: break;
        }
        switch (m_tool) {
        case Tool::Anchor: p.text = tr("Click to add or take out an anchor, drag one to move it. Press Enter to make the membrane"); break;
        case Tool::Edge: p.text = m_s.wholeEdge ? tr("Click an edge, or a line inside, to hold all of it, or to let it go. Press Enter to make the membrane")
                                                : tr("Click sections of an edge, or of a line inside, to hold them or let them go. Press Enter to make the membrane"); break;
        case Tool::Hole: p.text = tr("Click a face to make a hole, or to close it. Press Enter to make the membrane"); break;
        case Tool::Cut: p.text = tr("Click an edge between faces to cut it open, or to close it. Press Enter to make the membrane"); break;
        case Tool::Bridge:
            if (pieceMode()) {
                p.text = m_pieces.empty() ? tr("Click the sections to bridge, on one edge and then on the other. Press Enter to make the membrane")
                                          : tr("Click more sections, on this edge and on the other. Press Enter to bridge them");
                break;
            }
            p.text = m_first ? tr("Click the edge to bridge it to") : tr("Click the first edge or hole to bridge. Press Enter to make the membrane"); break;
        case Tool::Attach: p.text = tr("Click the edge of the membrane to attach. Press Enter to make the membrane"); break;
        }
        p.wantsRay = true;
        p.noSnap = m_tool != Tool::Anchor;
        p.options = options();
        p.panel = panel();
        p.backspaceTyped = "Undo";
        if (m_tool == Tool::Anchor)
            for (const MembraneAnchor& a : m_model.anchors) {
                Prompt::DragHandle h;
                h.base = h.tip = a.at;
                h.dir = m_up;
                h.style = 5;
                p.moreHandles.push_back(h);
                h.style = 3, h.tip = a.at + m_arrow * m_up;
                p.moreHandles.push_back(h);
            }
        return p;
    }

    // ---- starting

    void take(CommandContext& ctx, ObjectId id)
    {
        const Object* o = ctx.doc.find(id);
        if (!o || !takes(o->geometry.get()) || std::count(m_sources.begin(), m_sources.end(), id) || std::count(m_old.begin(), m_old.end(), id)) return;
        const auto r = genRecordOf(*o->geometry);
        (r && r->command == kName ? m_old : m_sources).push_back(id);
    }

    // What was picked and not yet in the model, into it.
    bool gather(CommandContext& ctx, std::string& why)
    {
        for (; m_oldIn < m_old.size(); ++m_oldIn) {
            const Object* o = ctx.doc.find(m_old[m_oldIn]);
            const GenRecord r = *genRecordOf(*o->geometry);
            MembraneModel m = membraneOfRecord(r);
            if (m.empty()) {
                why = tr("That membrane's settings cannot be read.");
                return false;
            }
            if (m_model.empty()) {
                m_layer = o->layer, m_name = o->name, m_color = o->color;
                m_s.thickness = r.value("thickness"), m_s.mesh = r.value("mesh") > 0, m_s.join = r.value("join", 1) > 0;
                m_s.transition = r.value("transition") * std::cbrt(std::abs(r.moved.Determinant()));
                m_s.holeSize = r.value("hole_size", 60);
                m_s.result = std::clamp(int(r.value("result_density", 2)), 1, 32);
            }
            // What it is attached to: shown again while it is worked on, moved along when the joined object was moved.
            std::vector<int> map;
            for (const ON_UUID& u : r.sources) {
                const Object* x = ctx.doc.findUuid(u);
                int at = -1;
                if (x && takes(x->geometry.get())) {
                    Other t{x->id, x->geometry, false};
                    if (m_s.join && !r.moved.IsIdentity(1e-12)) {
                        std::shared_ptr<ON_Geometry> g(x->geometry->Duplicate());
                        if (g && g->Transform(r.moved)) t.geometry = g, t.moved = true;
                    }
                    at = int(m_others.size());
                    m_others.push_back(t);
                }
                map.push_back(at);
            }
            for (MembraneSeam& s : m.seams) s.object = s.object >= 0 && size_t(s.object) < map.size() ? map[size_t(s.object)] : -1;
            put(std::move(m));
        }
        for (; m_sourcesIn < m_sources.size(); ++m_sourcesIn) {
            const Object* o = ctx.doc.find(m_sources[m_sourcesIn]);
            // A membrane's net that was edited since (GenRecord: membraneNetOf) may have more faces than a coarse mesh.
            const auto net = membraneNetOf(*o->geometry);
            MembraneModel m = membraneOf(*o->geometry, m_s.cells, &why, net ? 40000 : 4000);
            if (m.empty()) {
                m_sources.resize(m_sourcesIn);
                return false;
            }
            if (m_model.empty()) m_layer = o->layer;
            m.s = m_model.empty() ? m_s.m : m_model.s;
            // Each of its faces is one of the result's already, so the result keeps them (ResultDensity 1) and the cloth
            // is as fine as it was. Divided again as a coarse mesh is, it came out with four times the faces each round
            // (the user, 2026-12-26).
            // The grid it was made on is found again where the net still is that grid's cells divided evenly
            // (membraneCoarser; the user, 2026-12-26, second report: with the net itself as the grid, the grid was
            // twice as fine after any SubD command); where it is not, the net is the grid.
            if (net && m_model.empty()) {
                m_net = true;
                int cells = 1;  // the result's faces along a side of a grid cell
                while (cells < net->net && membraneCoarser(m)) cells *= 2;
                if (!m_setDensity) m.s.density = std::max(1, net->cloth * cells / std::max(1, net->net));
                while (m.s.density > 1 && m.faces.size() * size_t(m.s.density) * size_t(m.s.density) > 400000) m.s.density /= 2;
                if (!m_setResult) m_s.result = cells;
                // The user, 2026-12-26 ("从 0 开始"): it was edited by hand, so it is not drawn together again as it is
                // taken. The cloth starts as the net was left and its own size is that shape's (keepShape; the points
                // the grid does not have are in `shape`), and Elasticity and EdgeTightness start at 0 unless typed:
                // nothing pulls, so it stays as it was put until one of them is raised.
                m.keepShape = true;
                if (!m_setElasticity) m.s.elasticity = 0;
                if (!m_setTightness) m.s.tightness = 0;
                if (cells >= net->net)
                    m_note = tr("It is a membrane that was edited: its grid is found again (%1 cells) and its faces are kept as they are (ResultDensity=%2, Density=%3).", std::to_string(m.faces.size()),
                                std::to_string(m_s.result), std::to_string(m.s.density));
                else
                    m_note = tr("It is a membrane that was edited: its faces are kept as they are (ResultDensity=%1, Density=%2). Its grid is finer than it was (%3 cells): the faces no longer make up the old "
                                "grid's cells of %4 by %4 all over (a face added or taken out on its own, a bridge one face wide).",
                                std::to_string(m_s.result), std::to_string(m.s.density), std::to_string(m.faces.size()), std::to_string(net->net / cells));
                if (!m_setElasticity && !m_setTightness) m_note += " " + tr("Elasticity and EdgeTightness start at 0, so it keeps the shape it was given: raise Elasticity to draw it together.");
            }
            m.joinHoles = m_model.empty() ? m_s.joinHoles : m_model.joinHoles;
            anchorCorners(m);
            if (!(m_model.empty() ? m_s.holdRims : m_holdRims)) holdRings(m, false);
            m.tips.clear();
            put(std::move(m));
        }
        ON_BoundingBox box;
        for (const auto& p : m_model.points) box.Set(p, true);
        m_size = box.Diagonal().Length();
        m_arrow = m_size * 0.07;
        lookRings();
        return true;
    }
    // Whether there are rims or rings to hold all along, and whether they are.
    void lookRings()
    {
        const auto edges = membraneRings(m_model);
        m_rings = !edges.empty();
        if (m_rings) m_holdRims = std::all_of(edges.begin(), edges.end(), [&](const auto& e) { return m_model.fixedEdges.count(e) > 0; });
    }
    void put(MembraneModel&& m)
    {
        if (m_model.empty()) m_model = std::move(m);
        else appendMembrane(m_model, m);
    }

    Step begin(CommandContext& ctx)
    {
        m_up = ctx.cplane.zaxis;
        std::string why;
        if (!gather(ctx, why)) return {Step::State::Cancelled, {}, why};
        ctx.doc.clearSelection();
        m_stage = Stage::Shape;
        return reshape(ctx, std::exchange(m_note, {}));
    }

    // ---- working it out

    static bool waiting(const CommandContext& ctx) { return ctx.optionsWaiting || ctx.lineWordsLeft > 0; }

    // ---- its own steps back

    struct Was {
        MembraneModel model;
        double thickness = 0, holeSize = 0, transition = 0;
        std::vector<ObjectId> sources, old;
        bool mouse = false;  // made by hand in a view: a step of the model's Undo too, once the membrane is made
        std::string option;  // the number whose change it is from
    };
    Was was(const CommandContext& ctx, const MembraneModel& model) const
    {
        return {model, m_s.thickness, m_s.holeSize, m_s.transition, m_sources, m_old, ctx.cursorRay.has_value() && !waiting(ctx), {}};
    }
    Was was(const CommandContext& ctx) const { return was(ctx, m_model); }
    void keep(Was w) { m_undo.push_back(std::move(w)), m_redo.clear(), m_bridged.reset(); }
    void back(CommandContext& ctx, Was w)
    {
        m_bridged.reset(), m_otherWay = false;
        m_model = std::move(w.model);
        m_s.thickness = w.thickness, m_s.holeSize = w.holeSize, m_s.transition = w.transition;
        showAfter(ctx, w);
        m_sources = std::move(w.sources), m_old = std::move(w.old);
        m_sourcesIn = m_sources.size(), m_oldIn = m_old.size();
        m_first.reset(), m_pieces.clear(), m_lastHole = -1;
        openCuts();
        lookRings();
    }
    // The tools that work on open edges need a cut's sides as edges.
    bool openCuts() { return (m_tool == Tool::Bridge || m_tool == Tool::Attach || m_tool == Tool::Edge) && bakeCuts(m_model); }
    // Objects taken in after that: seen again.
    void showAfter(CommandContext& ctx, const Was& w)
    {
        for (const auto& [all, then] : {std::pair{&m_sources, &w.sources}, std::pair{&m_old, &w.old}})
            for (ObjectId id : *all)
                if (!std::count(then->begin(), then->end(), id)) hide(ctx, id, false);
    }

    Step reshape(CommandContext& ctx, std::string msg = {}, bool now = false, bool quick = false)
    {
        if (!now && waiting(ctx)) {
            m_stale = true;
            return cont(std::move(msg));
        }
        m_stale = false;
        for (MembraneSeam& s : m_model.seams) s.width = transition();
        m_shape = relaxMembrane(m_model, quick ? &m_shape : nullptr, quick);
        m_shown.reset(), m_cage.clear(), m_heldLines.clear();
        if (m_shape.empty()) return cont(tr("Nothing is left of the membrane."));
        display();
        // The coarse net's lines on the cloth, and the open edges; what is held stands out.
        for (const auto& [a, b] : membraneLines(m_shape)) m_cage.push_back({m_shape.x[size_t(a)], m_shape.x[size_t(b)]});
        for (const auto& [a, b] : m_shape.rim) {
            m_cage.push_back({m_shape.x[size_t(a)], m_shape.x[size_t(b)]});
            if (m_shape.held[size_t(a)] && m_shape.held[size_t(b)]) m_heldLines.push_back(std::make_shared<ON_LineCurve>(m_shape.x[size_t(a)], m_shape.x[size_t(b)]));
        }
        std::set<std::pair<int, int>> inner;  // held lines inside the cloth
        for (const auto& [e, d] : m_model.fixedEdges) inner.insert(e);
        if (!inner.empty())
            for (const auto& [a, b] : sides(inner)) m_heldLines.push_back(std::make_shared<ON_LineCurve>(m_shape.x[size_t(a)], m_shape.x[size_t(b)]));
        for (ObjectId id : m_old) hide(ctx, id, true);
        for (ObjectId id : m_sources) hide(ctx, id, true);
        for (const Other& o : m_others)
            if (!o.moved) hide(ctx, o.id, false);
        return cont(std::move(msg));
    }
    void display() { m_shown = std::make_shared<DisplayMesh>(displayOfMeshObject(membraneMesh(m_shape, m_s.thickness))); }
    static void hide(CommandContext& ctx, ObjectId id, bool hidden)
    {
        if (const Object* o = ctx.doc.find(id); o && o->hidden != hidden) ctx.doc.setState(id, hidden, o->locked);
    }

    // ---- what is under the cursor

    std::optional<Spot> under(const CommandContext& ctx) const
    {
        if (!ctx.cursorRay) return std::nullopt;
        const ON_3dPoint o = ctx.cursorRay->from;
        ON_3dVector d = ctx.cursorRay->Direction();
        if (!d.Unitize()) return std::nullopt;
        double best = 1e300;
        std::optional<Spot> out;
        for (size_t f = 0; f < m_shape.faces.size(); ++f)
            for (size_t half = 0; half < 2; ++half) {
                const size_t c[3] = {0, half + 1, half + 2};
                ON_3dPoint P[3];
                for (int i = 0; i < 3; ++i) P[i] = m_shape.x[size_t(m_shape.faces[f][c[i]])];
                const ON_3dVector e1 = P[1] - P[0], e2 = P[2] - P[0], h = ON_CrossProduct(d, e2);
                const double det = e1 * h;
                if (std::abs(det) < 1e-300) continue;
                const ON_3dVector s = o - P[0], q = ON_CrossProduct(s, e1);
                const double a = s * h / det, b = d * q / det, t = e2 * q / det;
                if (a < 0 || b < 0 || a + b > 1 || t < 0 || t >= best) continue;
                best = t;
                out = spot(f, c, 1 - a - b, a, b, o + t * d);
            }
        if (out || !ctx.pixelSize) return out;
        // Just off it: the open edge within a few pixels, more for the tools that take edges (in a cut's opening, say).
        const double reach = m_tool == Tool::Bridge || m_tool == Tool::Attach || m_tool == Tool::Edge ? 30 : 12;
        const ON_Line ray(o, o + d);
        for (size_t i = 0; i < m_shape.rim.size(); ++i) {
            const ON_3dPoint p = (m_shape.x[size_t(m_shape.rim[i].first)] + m_shape.x[size_t(m_shape.rim[i].second)]) / 2;
            const double r = ray.DistanceTo(p), px = ctx.pixelSize(p);
            if (!(px > 0) || !(r < reach * px + m_shape.x[size_t(m_shape.rim[i].first)].DistanceTo(p)) || !(r < best)) continue;
            best = r, out = nearest(p, nullptr, true);
        }
        return out;
    }
    Spot spot(size_t f, const size_t* c, double w0, double w1, double w2, const ON_3dPoint& at) const
    {
        const auto& uv = m_shape.uv[f];
        return {m_shape.cageFace[f], w0 * uv[c[0]][0] + w1 * uv[c[1]][0] + w2 * uv[c[2]][0], w0 * uv[c[0]][1] + w1 * uv[c[1]][1] + w2 * uv[c[2]][1], at};
    }
    // The place nearest a point: on the cloth as it is, or (a typed point) on it as drawn when that is nearer.
    Spot nearest(const ON_3dPoint& p, double* dist, bool now) const
    {
        double best = 1e300;
        Spot out;
        for (const auto* pts : {&m_shape.x, now ? nullptr : &m_shape.rest})
            for (size_t f = 0; pts && f < m_shape.faces.size(); ++f)
                for (size_t half = 0; half < 2; ++half) {
                    const size_t c[3] = {0, half + 1, half + 2};
                    const ON_3dPoint A = (*pts)[size_t(m_shape.faces[f][c[0]])], B = (*pts)[size_t(m_shape.faces[f][c[1]])], C = (*pts)[size_t(m_shape.faces[f][c[2]])];
                    // The nearest place on the triangle: inside, or on a side.
                    const ON_3dVector e1 = B - A, e2 = C - A, s = p - A;
                    const double a = e1 * e1, b = e1 * e2, g = e2 * e2, u = e1 * s, v = e2 * s, det = a * g - b * b;
                    double w1 = det > 0 ? (g * u - b * v) / det : -1, w2 = det > 0 ? (a * v - b * u) / det : -1;
                    if (w1 < 0 || w2 < 0 || w1 + w2 > 1) {
                        double side = 1e300;
                        auto on = [&](const ON_3dPoint& P, const ON_3dPoint& Q, int which) {
                            const ON_3dVector d = Q - P;
                            const double l = d * d, t = l > 0 ? std::clamp((p - P) * d / l, 0.0, 1.0) : 0, D = (P + t * d).DistanceTo(p);
                            if (D >= side) return;
                            side = D;
                            w1 = which == 0 ? t : which == 1 ? 1 - t : 0, w2 = which == 1 ? t : which == 2 ? 1 - t : 0;
                        };
                        on(A, B, 0), on(B, C, 1), on(C, A, 2);
                    }
                    const double d = (A + w1 * e1 + w2 * e2).DistanceTo(p);
                    if (d < best - 1e-9 * m_size) best = d, out = spot(f, c, 1 - w1 - w2, w1, w2, p);
                }
        if (dist) *dist = best;
        return out;
    }
    // The corner of its cage face nearest the place, where it is now (the place itself when they are all taken out).
    Spot node(const Spot& s, bool now) const
    {
        Spot out = s;
        double best = 1e300;
        for (size_t f = 0; f < m_shape.faces.size(); ++f) {
            if (m_shape.cageFace[f] != s.cage) continue;
            for (size_t k = 0; k < 4; ++k) {
                const auto& uv = m_shape.uv[f][k];
                if (std::min(uv[0], 1 - uv[0]) > 1e-9 || std::min(uv[1], 1 - uv[1]) > 1e-9) continue;
                const double du = uv[0] - s.u, dv = uv[1] - s.v;
                // Clicked: the one that looks nearest on the cloth as it is.
                if (const double d = now ? m_shape.x[size_t(m_shape.faces[f][k])].DistanceTo(s.at) : du * du + dv * dv; d < best - 1e-12) best = d, out = {s.cage, std::round(uv[0]), std::round(uv[1]), m_shape.x[size_t(m_shape.faces[f][k])]};
            }
        }
        return out;
    }
    std::pair<int, int> cageEdge(const Spot& s) const  // the side of the cage face nearest the place
    {
        const auto& f = m_model.faces[size_t(s.cage)];
        const double d[4] = {s.v, 1 - s.u, 1 - s.v, s.u};
        size_t k = 4;
        for (size_t i = 0; i < 4; ++i)
            if (f[i] != f[(i + 1) % 4] && (k > 3 || d[i] < d[k])) k = i;
        return MembraneModel::key(f[k], f[(k + 1) % 4]);
    }
    // What HoldEdge takes: the open edge, or the line of edges inside the cloth, whichever is nearer.
    EdgeChain lineNear(const Spot& s, bool now) const
    {
        const auto r = rimNear(s.at, now, !m_s.wholeEdge, s.cage);
        const auto e = cageEdge(s);
        EdgeChain in = membraneInnerChain(m_model, e.first, e.second);
        if (!in.pts.empty() && !m_s.wholeEdge) in = {{e.first, e.second}, false};
        if (in.pts.empty()) return r && r->hole < 0 ? r->chain : EdgeChain{};
        if (!r || r->hole >= 0) return in;
        double rim = 1e300, inner = 1e300;
        for (const auto* pts : {&m_shape.x, now ? nullptr : &m_shape.rest}) {
            if (!pts) continue;
            auto far = [&](int a, int b) { return ON_Line((*pts)[size_t(a)], (*pts)[size_t(b)]).MinimumDistanceTo(s.at); };
            for (const auto& [a, b] : m_shape.rim) rim = std::min(rim, far(a, b));
            for (const auto& [a, b] : sides({e})) inner = std::min(inner, far(a, b));
        }
        return inner < rim - 1e-9 * m_size ? in : r->chain;
    }
    // The cloth's own edges along cage edges.
    std::vector<std::pair<int, int>> sides(const std::set<std::pair<int, int>>& es) const
    {
        std::vector<std::pair<int, int>> out;
        for (size_t f = 0; f < m_shape.faces.size(); ++f) {
            const auto& q = m_model.faces[size_t(m_shape.cageFace[f])];
            for (size_t side = 0; side < 4; ++side) {
                if (!es.count(MembraneModel::key(q[side], q[(side + 1) % 4]))) continue;
                const size_t c = side % 2 == 0 ? 1 : 0;
                const double v = side == 1 || side == 2 ? 1 : 0;
                for (size_t k = 0; k < 4; ++k)
                    if (std::abs(m_shape.uv[f][k][c] - v) < 1e-9 && std::abs(m_shape.uv[f][(k + 1) % 4][c] - v) < 1e-9 && m_shape.faces[f][k] != m_shape.faces[f][(k + 1) % 4])
                        out.push_back({m_shape.faces[f][k], m_shape.faces[f][(k + 1) % 4]});
            }
        }
        return out;
    }
    void addSides(PreviewMarks& m, const std::set<std::pair<int, int>>& es) const
    {
        for (const auto& [a, b] : sides(es)) m.curves.push_back(std::make_shared<ON_LineCurve>(m_shape.x[size_t(a)], m_shape.x[size_t(b)]));
    }
    // `piece`: the cage edge alone. `face`: the cage face pointed at, whose side counts where two lie on each other (a cut).
    std::optional<Rim> rimNear(const ON_3dPoint& p, bool now, bool piece = false, int face = -1) const
    {
        double best = 1e300;
        size_t at = 0;
        for (const auto* pts : {&m_shape.x, now ? nullptr : &m_shape.rest})
            for (size_t i = 0; pts && i < m_shape.rim.size(); ++i) {
                const ON_3dPoint a = (*pts)[size_t(m_shape.rim[i].first)], b = (*pts)[size_t(m_shape.rim[i].second)];
                const double l = (b - a) * (b - a), t = l > 0 ? std::clamp((p - a) * (b - a) / l, 0.0, 1.0) : 0;
                if (const double d = (a + t * (b - a)).DistanceTo(p) - (m_shape.rimFace[i] == face ? 1e-6 * m_size : 0); d < best - 1e-9 * m_size) best = d, at = i;
            }
        if (best > 1e299) return std::nullopt;
        Rim r;
        const auto [a, b] = m_shape.rimCage[at];
        if (a < 0) {
            const auto all = membraneHole(m_model, m_shape.rimFace[at]);  // one opening: the first of its faces
            r.hole = all.empty() ? m_shape.rimFace[at] : *all.begin();
            return r;
        }
        r.chain = membraneEdgeChain(m_model, a, b);
        if (r.chain.pts.empty()) return std::nullopt;  // a cut's side, or a whole face taken out
        if (piece) r.chain = {{std::min(a, b), std::max(a, b)}, false};
        return r;
    }

    void addChain(PreviewMarks& m, const Rim& r) const
    {
        std::set<std::pair<int, int>> on;
        for (size_t i = 0; i + 1 < r.chain.pts.size(); ++i) on.insert(MembraneModel::key(r.chain.pts[i], r.chain.pts[i + 1]));
        if (r.chain.closed) on.insert(MembraneModel::key(r.chain.pts.back(), r.chain.pts.front()));
        const std::set<int> hole = membraneHole(m_model, r.hole);
        for (size_t i = 0; i < m_shape.rim.size(); ++i) {
            const auto c = m_shape.rimCage[i];
            if (r.hole >= 0 ? c.first < 0 && hole.count(m_shape.rimFace[i]) : c.first >= 0 && on.count(MembraneModel::key(c.first, c.second)))
                m.curves.push_back(std::make_shared<ON_LineCurve>(m_shape.x[size_t(m_shape.rim[i].first)], m_shape.x[size_t(m_shape.rim[i].second)]));
        }
    }
    // What a click with the Hole tool takes: the face, or with WholeFace all that run on flat from it (up to a held line).
    std::set<int> flatPart(int face) const
    {
        std::set<int> in{face};
        if (!m_s.wholeFace) return in;
        std::map<std::pair<int, int>, std::vector<int>> sides;
        std::vector<ON_3dVector> n;
        for (size_t f = 0; f < m_model.faces.size(); ++f) {
            const auto& q = m_model.faces[f];
            auto P = [&](size_t k) { return m_model.points[size_t(q[k])]; };
            n.push_back(ON_CrossProduct(P(2) - P(0), P(3) - P(1)));
            n.back().Unitize();
            for (size_t k = 0; k < 4; ++k)
                if (q[k] != q[(k + 1) % 4]) sides[MembraneModel::key(q[k], q[(k + 1) % 4])].push_back(int(f));
        }
        std::vector<int> todo{face};
        while (!todo.empty()) {
            const int f = todo.back();
            todo.pop_back();
            const auto& q = m_model.faces[size_t(f)];
            for (size_t k = 0; k < 4; ++k) {
                const auto e = MembraneModel::key(q[k], q[(k + 1) % 4]);
                if (q[k] == q[(k + 1) % 4] || m_model.fixedEdges.count(e) || m_model.cuts.count(e)) continue;
                for (int g : sides[e])
                    if (n[size_t(f)] * n[size_t(g)] > std::cos(15 * ON_PI / 180) && in.insert(g).second) todo.push_back(g);
            }
        }
        return in;
    }
    void addFace(PreviewMarks& m, int f) const
    {
        const auto& q = m_model.faces[size_t(f)];
        for (size_t k = 0; k < 4; ++k)
            if (q[k] != q[(k + 1) % 4]) addSides(m, {MembraneModel::key(q[k], q[(k + 1) % 4])});
    }

    // ---- clicks and drags

    Step click(CommandContext& ctx, const ON_3dPoint& given, bool mouse)
    {
        if (m_shape.empty()) return cont();
        std::optional<Spot> s;
        // Clicked: what is under the cursor. The point given with it lies on the construction plane, where the net as drawn
        // may well lie too, so it says nothing about the cloth; only one right on the cloth (a snap) is used.
        if (mouse) s = under(ctx);
        if (!s && given.IsValid()) {
            double d = 0;
            const Spot n = nearest(given, &d, mouse);
            if (d < (mouse ? 1e-4 : 0.25) * m_size) s = n;
        }
        if (!s) return cont(tr("Click on the membrane."));
        const MembraneModel before = m_model;
        auto changed = [&](std::string msg = {}) {
            keep(was(ctx, before));
            return reshape(ctx, std::move(msg));
        };
        switch (m_tool) {
        case Tool::Anchor: {
            const double px = mouse && ctx.pixelSize ? ctx.pixelSize(s->at) : 0;
            const double reach = px > 0 && std::isfinite(px) ? 9 * px : 1e-4 * m_size;
            for (size_t i = 0; i < m_model.anchors.size(); ++i)
                if (m_model.anchors[i].at.DistanceTo(s->at) <= reach) {
                    m_model.anchors.erase(m_model.anchors.begin() + long(i));
                    return changed();
                }
            if (m_s.nodes) {
                const Spot n = node(*s, mouse);
                for (size_t i = 0; i < m_model.anchors.size(); ++i)
                    if (size_t(i) < m_shape.anchorPoint.size() && m_shape.anchorPoint[i] >= 0 && m_shape.x[size_t(m_shape.anchorPoint[i])].DistanceTo(n.at) <= 1e-9 * m_size)
                        return cont(tr("The nearest crossing has an anchor already: click nearer another one, or set SnapToNodes=No."));
                const ON_3dPoint at = mouse ? n.at : s->at;  // typed: held at the very point
                s = n, s->at = at;
            }
            // A corner of the coarse net is taken exactly.
            const double near = 0.5 / m_model.s.density;
            for (double* c : {&s->u, &s->v}) *c = *c < near ? 0 : *c > 1 - near ? 1 : *c;
            m_model.anchors.push_back({s->cage, s->u, s->v, s->at});
            return changed();
        }
        case Tool::Edge: {
            const EdgeChain line = lineNear(*s, mouse);
            if (line.pts.empty()) return cont(tr("Click an edge of the membrane."));
            std::vector<int> c = line.pts;
            if (line.closed) c.push_back(c.front());
            bool held = true;  // all of it
            for (size_t i = 0; i + 1 < c.size(); ++i) held = held && m_model.fixedEdges.count(MembraneModel::key(c[i], c[i + 1]));
            for (size_t i = 0; i + 1 < c.size(); ++i) {
                const auto e = MembraneModel::key(c[i], c[i + 1]);
                if (held) m_model.fixedEdges.erase(e);
                else m_model.fixedEdges[e] = {ON_3dVector::ZeroVector, ON_3dVector::ZeroVector};
            }
            const std::set<std::pair<int, int>> own = [&] {
                std::set<std::pair<int, int>> x;
                for (size_t i = 0; i + 1 < c.size(); ++i) x.insert(MembraneModel::key(c[i], c[i + 1]));
                return x;
            }();
            std::erase_if(m_model.seams, [&](const MembraneSeam& q) { return q.chain.size() > 1 && own.count(MembraneModel::key(q.chain[0], q.chain[1])); });
            spreadAll();
            return changed();
        }
        case Tool::Hole:
            if (const std::set<int> part = flatPart(s->cage); m_model.holes.count(s->cage)) {
                for (int f : part) m_model.holes.erase(f);
                if (!m_model.holes.count(m_lastHole)) m_lastHole = -1;
            } else {
                if (part.size() >= m_model.faces.size()) return cont(tr("That would open all of the membrane: set WholeFace=No to take one face."));
                for (int f : part) m_model.holes[f] = m_s.holeSize;
                m_lastHole = s->cage;
                for (int f : membraneHole(m_model, m_lastHole)) m_model.holes[f] = m_s.holeSize;  // one opening, one size
            }
            return changed();
        case Tool::Cut: {
            const auto e = cageEdge(*s);
            int faces = 0;
            for (const auto& f : m_model.faces)
                for (size_t k = 0; k < 4; ++k) faces += f[k] != f[(k + 1) % 4] && MembraneModel::key(f[k], f[(k + 1) % 4]) == e;
            if (faces < 2) return cont(tr("That edge is open already: click one between two faces."));
            if (!m_model.cuts.erase(e)) m_model.cuts.insert(e);
            return changed();
        }
        case Tool::Bridge:
        case Tool::Attach: {
            const auto r = rimNear(s->at, mouse, pieceMode(), s->cage);
            if (!r && !m_model.cuts.empty()) return cont(tr("A cut of one section has no edges of its own yet: cut the section next to it too, or one that runs out to the edge."));
            if (!r) return cont(tr("Click an open edge or a hole of the membrane."));
            if (m_tool == Tool::Attach) {
                m_first = r;
                m_stage = Stage::Other;
                return cont();
            }
            if (pieceMode()) {
                const auto is = std::find_if(m_pieces.begin(), m_pieces.end(), [&](const Rim& q) { return q.hole == r->hole && q.chain.pts == r->chain.pts; });
                if (m_pieces.empty()) m_otherWay = false;
                m_bridged.reset();  // the next bridge is begun: the last is no longer "the bridge just made"
                if (is != m_pieces.end()) m_pieces.erase(is);
                else m_pieces.push_back(*r);
                if (m_pieces.size() == 2 && m_pieces[0].hole >= 0 && m_pieces[1].hole >= 0) return bridgePieces(ctx);
                return cont();
            }
            if (!m_first) {
                m_first = r;
                return cont();
            }
            const Rim a = *std::exchange(m_first, std::nullopt);
            if (a.hole >= 0 && a.hole == r->hole) return cont(tr("Those are the same edge."));
            return bridge(ctx, a, *r);
        }
        }
        return cont();
    }

    // The sections picked, as two runs (or holes), bridged.
    Step bridgePieces(CommandContext& ctx)
    {
        std::vector<Rim> sides;
        std::vector<std::pair<int, int>> edges;
        for (const Rim& r : m_pieces)
            if (r.hole >= 0) sides.push_back(r);
            else edges.push_back({r.chain.pts[0], r.chain.pts[1]});
        std::string why;
        if (!edges.empty()) {
            SubDNet net;
            net.pts = m_model.points;
            for (const auto& f : m_model.faces) {
                net.faces.push_back({f[0], f[1], f[2]});
                if (f[3] != f[2]) net.faces.back().push_back(f[3]);
            }
            const auto chains = openEdgeChains(net, edges, &why);
            if (chains.empty()) return cont(why);
            for (const EdgeChain& c : chains) sides.push_back({c, -1});
        }
        if (sides.size() < 2) return cont(tr("Pick sections on a second edge too (Esc lets go of those picked)."));
        if (sides.size() > 2) return cont(tr("The sections picked make %1 separate runs: pick two, each without a gap.", std::to_string(sides.size())));
        return bridge(ctx, sides[0], sides[1]);
    }
    // The two sides bridged in m_model (as it was when they were picked): `rows` 0 for as many as keep the coarse faces
    // about square, `other` for the other way round. Gives the rows made (0 with `why`: m_model is as it was).
    int bridgeSides(const Rim& a, const Rim& b, int rows, bool other, bool* usedOther, bool* open, std::string& why)
    {
        const MembraneModel before = m_model;
        std::map<int, int> to;
        const EdgeChain ca = a.hole >= 0 ? bakeHole(m_model, a.hole, &to) : a.chain;
        const EdgeChain cb = b.hole >= 0 ? bakeHole(m_model, to.count(b.hole) ? to[b.hole] : b.hole) : b.chain;
        if (ca.pts.size() < 2 || cb.pts.size() < 2) {
            m_model = before;
            why = tr("Click an open edge or a hole of the membrane.");
            return 0;
        }
        if (rows <= 0) {
            ON_3dPoint ma = ON_3dPoint::Origin, mb = ON_3dPoint::Origin;
            double side = 0;
            for (int v : ca.pts) ma += m_model.points[size_t(v)];
            for (int v : cb.pts) mb += m_model.points[size_t(v)];
            for (size_t i = 0; i + 1 < ca.pts.size(); ++i) side += m_model.points[size_t(ca.pts[i])].DistanceTo(m_model.points[size_t(ca.pts[i + 1])]);
            side /= double(std::max<size_t>(1, ca.pts.size() - 1));
            const double gap = (ma / double(ca.pts.size())).DistanceTo(mb / double(cb.pts.size()));
            rows = std::clamp(int(std::lround(gap / std::max(side, 1e-9))), 1, 8);
        }
        if (!bridgeMembrane(m_model, ca, cb, rows, &why, other, usedOther)) {
            m_model = before;
            return 0;
        }
        if (open) *open = !ca.closed && !cb.closed;
        return rows;
    }
    static std::string bridgedSaid(int rows, bool open)
    {
        return open ? tr("Bridged with %1 rows of faces. BridgeSegments changes how many, FlipBridge joins the two edges the other way round (both while it is the last change).", std::to_string(rows))
                    : tr("Bridged with %1 rows of faces. BridgeSegments changes how many (while it is the last change).", std::to_string(rows));
    }
    Step bridge(CommandContext& ctx, const Rim& a, const Rim& b)
    {
        MembraneModel before = m_model;
        std::string why;
        bool used = false, open = false;
        const int rows = bridgeSides(a, b, m_s.bridgeRows, m_otherWay, &used, &open, why);
        if (!rows) return cont(why);
        m_pieces.clear();
        m_otherWay = false;
        keep(was(ctx, before));
        m_bridged = Bridged{std::move(before), a, b, used, rows, open};
        return reshape(ctx, bridgedSaid(rows, open));
    }
    // The bridge just made, made again with other rows or the other way round: the same step, not a new one.
    Step bridgeAgain(CommandContext& ctx, int rows, bool other)
    {
        Bridged b = *m_bridged;
        const MembraneModel after = m_model;
        m_model = b.before;
        std::string why;
        bool used = other;
        const int made = bridgeSides(b.a, b.b, rows, other, &used, nullptr, why);
        if (!made) {
            m_model = after;
            return cont(why);
        }
        const bool same = used == b.other && other != b.other;  // asked the other way round, and it could not be
        b.other = used, b.rows = made;
        m_bridged = std::move(b);
        return reshape(ctx, same ? tr("These two edges are of one cloth: they join this way round only (the other would twist it so that it has no two sides).") : bridgedSaid(made, m_bridged->open));
    }
    // The sections picked so far, when they are two runs of open edge: the points that would be joined, as pairs of cage
    // points (first to first ... last to last), the way round they would be. Kept until the picks change.
    const std::vector<std::pair<int, int>>* pending() const
    {
        std::vector<int> key{m_otherWay ? 1 : 0, int(m_model.faces.size())};
        for (const Rim& r : m_pieces) key.insert(key.end(), {r.hole, r.chain.pts.empty() ? -1 : r.chain.pts.front(), r.chain.pts.empty() ? -1 : r.chain.pts.back()});
        if (key != m_pendingKey) {
            m_pendingKey = key;
            m_pending2.clear();
            std::vector<std::pair<int, int>> edges;
            bool holes = false;
            for (const Rim& r : m_pieces)
                if (r.hole >= 0 || r.chain.pts.size() < 2) holes = true;
                else edges.push_back({r.chain.pts[0], r.chain.pts[1]});
            if (!holes && edges.size() >= 2) {
                SubDNet net;
                net.pts = m_model.points;
                for (const auto& f : m_model.faces) {
                    net.faces.push_back({f[0], f[1], f[2]});
                    if (f[3] != f[2]) net.faces.back().push_back(f[3]);
                }
                const auto chains = openEdgeChains(net, edges, nullptr);
                if (chains.size() == 2 && !chains[0].closed && !chains[1].closed) {
                    MembraneModel trial = m_model;
                    bool used = m_otherWay;
                    if (bridgeMembrane(trial, chains[0], chains[1], 1, nullptr, m_otherWay, &used)) {
                        const std::vector<int>& P = chains[0].pts;
                        const std::vector<int> Q = bridgeOrder(m_model.points, chains[0], chains[1], used);
                        if (P.size() == Q.size())
                            for (size_t i = 0; i < P.size(); ++i) m_pending2.push_back({P[i], Q[i]});
                        else m_pending2 = {{P.front(), Q.front()}, {P.back(), Q.back()}};
                    }
                }
            }
        }
        return m_pending2.empty() ? nullptr : &m_pending2;
    }
    // Where a point of the cage's open edge is on the cloth as it is drawn.
    ON_3dPoint onCloth(int cagePoint) const
    {
        const ON_3dPoint at = m_model.points[size_t(cagePoint)];
        ON_3dPoint best = at;
        double d = 1e300;
        for (size_t i = 0; i < m_shape.rim.size(); ++i) {
            if (m_shape.rimCage[i].first != cagePoint && m_shape.rimCage[i].second != cagePoint) continue;
            for (int v : {m_shape.rim[i].first, m_shape.rim[i].second})
                if (const double x = m_shape.rest[size_t(v)].DistanceTo(at); x < d) d = x, best = m_shape.x[size_t(v)];
        }
        return best;
    }

    EdgeChain baked(const Rim& r) { return r.hole >= 0 ? bakeHole(m_model, r.hole) : r.chain; }

    // A held edge's points between its ends follow them: each end's move carried along it evenly.
    void spread(const std::vector<int>& c)
    {
        auto moved = [&](int p) -> std::optional<ON_3dVector> {
            for (const MembraneAnchor& a : m_model.anchors) {
                const bool u = a.u > 1 - 1e-6, v = a.v > 1 - 1e-6;
                if ((!u && a.u > 1e-6) || (!v && a.v > 1e-6)) continue;
                if (m_model.faces[size_t(a.face)][size_t(v ? (u ? 2 : 3) : (u ? 1 : 0))] == p) return a.at - m_model.points[size_t(p)];
            }
            return std::nullopt;
        };
        std::vector<double> l{0};
        for (size_t i = 1; i < c.size(); ++i) l.push_back(l.back() + m_model.points[size_t(c[i])].DistanceTo(m_model.points[size_t(c[i - 1])]));
        std::vector<std::pair<size_t, ON_3dVector>> known;
        for (size_t i = 0; i < c.size(); ++i)
            if (const auto d = moved(c[i])) known.push_back({i, *d});
        auto at = [&](size_t i) {
            if (known.empty()) return ON_3dVector::ZeroVector;
            if (i <= known.front().first) return known.front().second;
            for (size_t k = 1; k < known.size(); ++k)
                if (i <= known[k].first) {
                    const double a = l[known[k - 1].first], b = l[known[k].first], t = b > a ? (l[i] - a) / (b - a) : 0;
                    return (1 - t) * known[k - 1].second + t * known[k].second;
                }
            return known.back().second;
        };
        for (size_t i = 0; i + 1 < c.size(); ++i) {
            const auto it = m_model.fixedEdges.find(MembraneModel::key(c[i], c[i + 1]));
            if (it == m_model.fixedEdges.end()) continue;
            it->second = c[i] < c[i + 1] ? std::make_pair(at(i), at(i + 1)) : std::make_pair(at(i + 1), at(i));
        }
    }
    void spreadAll()
    {
        std::set<std::pair<int, int>> done;
        const auto edges = m_model.fixedEdges;
        for (const auto& [e, d] : edges) {
            if (done.count(e)) continue;
            EdgeChain c = membraneEdgeChain(m_model, e.first, e.second);
            if (c.pts.empty()) c = membraneInnerChain(m_model, e.first, e.second);
            if (c.pts.empty()) continue;
            std::vector<int> p = c.pts;
            if (c.closed) p.push_back(p.front());
            for (size_t i = 0; i + 1 < p.size(); ++i) done.insert(MembraneModel::key(p[i], p[i + 1]));
            // Each held stretch of it on its own.
            auto held = [&](size_t i) { return edges.count(MembraneModel::key(p[i], p[i + 1])) > 0; };
            if (c.closed) {
                size_t gap = 0;
                while (gap + 1 < p.size() && held(gap)) ++gap;
                if (gap + 1 < p.size()) {
                    p.pop_back();
                    std::rotate(p.begin(), p.begin() + long((gap + 1) % p.size()), p.end());
                    p.push_back(p.front());
                }
            }
            for (size_t i = 0; i + 1 < p.size();) {
                size_t j = i;
                while (j + 1 < p.size() && held(j)) ++j;
                if (j > i) spread({p.begin() + long(i), p.begin() + long(j) + 1});
                i = j + 1;
            }
        }
    }

    Step drag(CommandContext& ctx, const Input& in)
    {
        if (in.part == 0) {
            const int n = in.text.rfind("arrow ", 0) == 0 ? std::atoi(in.text.c_str() + 6) : -1;
            m_dragged = n >= 0 && size_t(n / 2) < m_model.anchors.size() ? n / 2 : -1;
            m_vertical = n % 2 == 1;
            m_moved = false;
            if (m_dragged < 0 || !ctx.cursorRay) return cont();
            m_before = m_model;
            m_from = m_model.anchors[size_t(m_dragged)].at;
            m_up = ctx.cplane.zaxis;
            const auto p = dragPoint(ctx);
            m_grab = p ? *p : m_from;
            m_pressRay = *ctx.cursorRay;
            return cont();
        }
        if (m_dragged < 0) return cont();
        MembraneAnchor& a = m_model.anchors[size_t(m_dragged)];
        if (ctx.cursorRay && !m_moved) {
            const double px = ctx.pixelSize ? ctx.pixelSize(m_from) : 0, d = std::abs(ctx.cursorRay->DistanceTo(m_pressRay.ClosestPointTo(m_from)) - m_pressRay.DistanceTo(m_pressRay.ClosestPointTo(m_from)));
            m_moved = d > (px > 0 && std::isfinite(px) ? 2.5 * px : 1e-6 * m_size);
        }
        if (m_moved && in.part == 1) {
            if (in.point.IsValid() && !m_vertical) a.at = in.point;
            else if (const auto p = dragPoint(ctx)) a.at = m_from + (*p - m_grab);
            spreadAll();
            return reshape(ctx, {}, true, true);
        }
        if (in.part != 2) return cont();
        const int which = std::exchange(m_dragged, -1);
        if (m_moved) {
            keep(was(ctx, m_before));
            return reshape(ctx);
        }
        if (m_vertical) return cont();
        keep(was(ctx, m_before));
        m_model.anchors.erase(m_model.anchors.begin() + which);
        return reshape(ctx);
    }
    // Where the mouse ray puts the anchor: up and down its arrow, or in the plane through it (the construction plane's
    // way, or facing the viewer when that is seen edge on).
    std::optional<ON_3dPoint> dragPoint(const CommandContext& ctx) const
    {
        if (!ctx.cursorRay) return std::nullopt;
        ON_3dVector d = ctx.cursorRay->Direction();
        if (!d.Unitize()) return std::nullopt;
        if (m_vertical) {
            double a = 0, b = 0;
            if (std::abs(d * m_up) > 0.999 || !ON_Intersect(ON_Line(m_from, m_from + m_up), *ctx.cursorRay, &a, &b)) return std::nullopt;
            return m_from + a * m_up;
        }
        const ON_3dVector n = std::abs(d * m_up) > 0.2 ? m_up : d;
        const double t = (m_from - ctx.cursorRay->from) * n / (d * n);
        return ctx.cursorRay->from + t * d;
    }

    Step attach(CommandContext& ctx, ObjectId id, int part)
    {
        const Object* o = ctx.doc.find(id);
        if (!o || !takes(o->geometry.get())) return cont(tr("Pick an open edge of a surface, SubD or mesh."));
        MembraneSeam seam;
        std::string why;
        if (!seamOfEdge(*o->geometry, part, seam, &why)) return cont(why);
        const MembraneModel before = m_model;
        int at = -1;
        for (size_t i = 0; i < m_others.size(); ++i)
            if (m_others[i].id == id) at = int(i);
        if (at < 0) at = int(m_others.size()), m_others.push_back({id, o->geometry, false});
        seam.object = at, seam.part = part;
        m_stage = Stage::Shape;
        const EdgeChain c = baked(*std::exchange(m_first, std::nullopt));
        if (!attachMembrane(m_model, c, seam, &why)) {
            m_model = before;
            return cont(why);
        }
        keep(was(ctx, before));
        return reshape(ctx);
    }

    // ---- options

    Step option(CommandContext& ctx, const std::string& text)
    {
        const auto eq = text.find('=');
        const std::string key = text.substr(0, eq), value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        static const char* names[] = {"Tool", "Cells", "Density", "Elasticity", "EdgeTightness", "MinNeck", "HoleSize", "TransitionWidth", "Join", "SnapToNodes", "WholeEdge", "WholeFace", "JoinHoles", "HoldRims",
                                      "Output", "Thickness", "KeepObject", "MakeBridge", "Add", "ClearAnchors", "Undo", "Redo", "ResultDensity", "BridgeSegments", "FlipBridge"};
        std::string n;
        for (const char* x : names)
            if (n.empty() && starts(x, key)) n = x;
        if (n.empty()) return cont(tr("Unknown input: \"%1\"", text));
        const bool shaping = m_stage == Stage::Shape;
        if (n == "Add" || n == "ClearAnchors" || n == "Undo" || n == "Redo" || n == "MakeBridge" || n == "FlipBridge") {
            if (!shaping) return cont();
            if (n == "MakeBridge") return m_pieces.empty() ? cont(tr("Pick the sections to bridge first.")) : bridgePieces(ctx);
            if (n == "FlipBridge") {
                if (m_pieces.empty() && m_bridged && m_bridged->open) return bridgeAgain(ctx, m_bridged->rows, !m_bridged->other);
                if (m_pieces.empty()) return cont(tr("Bridge two open edges first, or pick the sections to bridge."));
                m_otherWay = !m_otherWay;  // for the sections picked: the dashed lines show it
                return cont();
            }
            if (n == "Add") {
                m_stage = Stage::Add;
                return cont();
            }
            if (n == "Undo") {
                if (!m_pieces.empty()) {  // the last section picked
                    m_pieces.pop_back();
                    if (m_pieces.empty()) m_otherWay = false;
                    return cont();
                }
                if (m_undo.empty()) return cont(tr("Nothing to undo."));
                m_redo.push_back(was(ctx));
                back(ctx, std::move(m_undo.back()));
                m_undo.pop_back();
                return reshape(ctx);
            }
            if (n == "Redo") {
                if (m_redo.empty()) return cont(tr("Nothing to redo."));
                m_undo.push_back(was(ctx));
                back(ctx, std::move(m_redo.back()));
                m_redo.pop_back();
                return reshape(ctx);
            }
            keep(was(ctx));
            m_model.anchors.clear(), m_model.fixedEdges.clear();
            return reshape(ctx);
        }
        if (n == "Join" || n == "KeepObject" || n == "SnapToNodes" || n == "WholeEdge" || n == "WholeFace" || n == "JoinHoles" || n == "HoldRims") {
            Was before = was(ctx);
            bool& b = n == "WholeFace" ? m_s.wholeFace : n == "JoinHoles" ? m_s.joinHoles : n == "HoldRims" ? m_s.holdRims : n == "Join" ? m_s.join : n == "KeepObject" ? m_s.keep : n == "WholeEdge" ? m_s.wholeEdge : m_s.nodes;
            if (n == "WholeEdge") m_first.reset(), m_pieces.clear();
            if (n == "HoldRims" && shaping) b = m_holdRims;
            b = value.empty() ? !b : starts("Yes", value) || starts("On", value) || value == "1";
            if (n == "HoldRims" && shaping && holdRings(m_model, b)) {
                m_holdRims = b;
                spreadAll();
                before.option = n;
                stepped(ctx, std::move(before));
                return reshape(ctx);
            }
            if (n == "JoinHoles" && m_model.joinHoles != b) {
                m_model.joinHoles = b;
                if (shaping && !m_model.holes.empty()) {
                    before.option = n;
                    stepped(ctx, std::move(before));
                    return reshape(ctx);
                }
            }
            return cont();
        }
        if (value.empty()) {
            if (shaping) m_pending = n, m_stage = Stage::Value;
            return cont();
        }
        if (n == "Tool") {
            for (int i = 0; i < 6; ++i)
                if (starts(kTools[i], value)) {
                    m_tool = Tool(i);
                    m_pieces.clear();
                    m_first.reset();
                    return openCuts() ? reshape(ctx) : cont();
                }
            return cont(tr("Type Anchor, HoldEdge, Hole, Cut, Bridge or Attach."));
        }
        if (n == "Output") {
            if (!starts("SubD", value) && !starts("Mesh", value)) return cont(tr("Type SubD or Mesh."));
            m_s.mesh = starts("Mesh", value);
            return cont();
        }
        const auto v = parseNumber(value);
        if (!v) return cont(tr("Type a number."));
        auto within = [&](double lo, double hi, std::string& no) {
            if (*v >= lo && *v <= hi) return true;
            no = tr("Type a number from %1 to %2.", num(lo), num(hi));
            return false;
        };
        if (n == "ResultDensity") {
            if (!(*v >= 1 && *v <= 32)) return cont(tr("Type a number from %1 to %2.", "1", "32"));
            m_s.result = 1;
            while (m_s.result < *v - 1e-9) m_s.result *= 2;
            m_setResult = true;
            return cont();
        }
        if (n == "BridgeSegments") {
            if (!(*v >= 0 && *v <= 16)) return cont(tr("Type a number from %1 to %2.", "0", "16"));
            m_s.bridgeRows = int(std::lround(*v));
            if (shaping && m_bridged) return bridgeAgain(ctx, m_s.bridgeRows, m_bridged->other);
            return cont();
        }
        std::string no;
        MembraneSettings& m = shaping ? m_model.s : m_s.m;
        Was before = was(ctx);
        before.option = n;
        if (n == "Cells") {
            if (!within(1, 50, no)) return cont(no);
            if (shaping) return cont(tr("Cells is set before the object is picked."));
            m_s.cells = int(std::lround(*v));
            return cont();
        }
        if (n == "Density") {
            if (!within(1, 32, no)) return cont(no);
            int d = 1;
            while (d < *v - 1e-9) d *= 2;
            if (m_model.faces.size() * size_t(d) * size_t(d) > 400000) return cont(tr("That would make more than 400000 faces: use a lower Density."));
            m.density = d;
            m_setDensity = true;
        } else if (n == "Elasticity") {
            if (!within(0, 100, no)) return cont(no);
            m.elasticity = *v;
            m_setElasticity = true;
        } else if (n == "EdgeTightness") {
            if (!within(0, 1000, no)) return cont(no);
            m.tightness = *v;
            m_setTightness = true;
        } else if (n == "MinNeck") {
            if (!within(0, 100, no)) return cont(no);
            m.neck = *v;
        } else if (n == "HoleSize") {
            if (!within(1, 100, no)) return cont(no);
            m_s.holeSize = *v;
            const auto h = m_model.holes.find(m_lastHole);
            if (h == m_model.holes.end()) return cont();
            for (int f : membraneHole(m_model, m_lastHole)) m_model.holes[f] = *v;
        } else if (n == "TransitionWidth") {
            if (!(*v >= 0)) return cont(tr("The width cannot be below 0."));
            m_s.transition = std::max(*v, 1e-9);
        } else if (n == "Thickness") {
            if (!(*v >= 0)) return cont(tr("The thickness cannot be below 0."));
            m_s.thickness = *v;
            if (shaping && !waiting(ctx) && !m_stale && !m_shape.empty()) {  // the cloth itself stays as it is
                stepped(ctx, std::move(before));
                display();
                return cont();
            }
        }
        if (!shaping) return cont();
        stepped(ctx, std::move(before));
        return reshape(ctx);
    }
    // A number changed over and over (its slider dragged) is one step.
    void stepped(const CommandContext& ctx, Was before)
    {
        if (waiting(ctx)) return;  // given with the command's name: no step of its own
        m_bridged.reset();
        if (!m_undo.empty() && m_undo.back().option == before.option) return m_redo.clear();
        keep(std::move(before));
    }

    // ---- making it

    Step make(CommandContext& ctx)
    {
        if (m_shape.empty()) return cont(tr("Nothing is left of the membrane."));
        std::unique_ptr<ON_Geometry> g;
        std::string why, note;
        // Only the objects still attached.
        std::vector<Other> others;
        std::vector<int> map(m_others.size(), -1);
        for (MembraneSeam& s : m_model.seams) {
            if (s.object < 0) continue;
            int& to = map[size_t(s.object)];
            if (to < 0) to = int(others.size()), others.push_back(m_others[size_t(s.object)]);
            s.object = to;
        }
        const MembraneShape shape = m_s.mesh ? m_shape : membraneResult(m_model, m_shape, m_s.result);
        bool joined = false;
        if (m_s.join && !others.empty()) {
            std::vector<std::shared_ptr<const ON_Geometry>> gs;
            for (const Other& o : others) gs.push_back(o.geometry);
            g = joinMembrane(m_model, shape, gs, m_s.mesh, ctx.doc.absoluteTolerance(), &why);
            joined = g != nullptr;
            if (!joined) note = tr("Not joined: %1", why);
            else if (m_s.thickness > 0) note = tr("Joined as a sheet: the thickness is left out (Join=No keeps it).");
        }
        if (!g) {
            if (m_s.mesh) g = std::make_unique<ON_Mesh>(membraneMesh(shape, m_s.thickness));
            else g = membraneSubD(shape, m_s.thickness, &why);
        }
        if (!g) return cont(why.empty() ? tr("The membrane could not be made.") : why);
        if (joined)  // a joined object that was moved: what it was joined to goes along as a hidden copy
            for (Other& o : others)
                if (o.moved) {
                    const Object* was = ctx.doc.find(o.id);
                    if (const ObjectId copy = ctx.doc.add(*o.geometry, was ? was->layer : m_layer)) o.id = copy;
                }
        GenRecord r = membraneRecord(m_model);
        ON_CreateUuid(r.run);
        for (const Other& o : others) r.sources.push_back(ctx.doc.find(o.id)->uuid);
        r.values["thickness"] = m_s.thickness, r.values["mesh"] = m_s.mesh, r.values["join"] = joined || (m_s.join && others.empty());
        r.values["transition"] = m_s.transition, r.values["hole_size"] = m_s.holeSize, r.values["result_density"] = m_s.result;
        keepMembraneLines(r, *g, shape, joined ? 0 : m_s.thickness);
        setGenRecord(*g, r);
        const ObjectId id = put(ctx, *g, steps(ctx));
        if (!id) return cont(tr("The membrane could not be made."));
        m_made = id;
        for (ObjectId x : m_old) ctx.doc.remove(x);
        for (ObjectId x : m_sources) hide(ctx, x, !m_s.keep);
        for (const Other& o : others) hide(ctx, o.id, joined);
        Settings kept = m_s;
        kept.m = m_model.s;
        kept.thickness = kept.transition = 0;
        kept.bridgeRows = 0;  // a bridge of the next membrane: as many rows as fit again
        // What was set for an edited net alone is not what the next coarse mesh starts with.
        if (m_net && !m_setDensity) kept.m.density = m_start.m.density;
        if (m_net && !m_setResult) kept.result = m_start.result;
        if (m_net && !m_setElasticity) kept.m.elasticity = m_start.m.elasticity;
        if (m_net && !m_setTightness) kept.m.tightness = m_start.m.tightness;
        remembered() = kept;
        std::string msg = tr("A membrane on %1 anchors.", std::to_string(m_model.anchors.size()));
        if (!note.empty()) msg += " " + note;
        return {Step::State::Done, {}, msg + " " + tr("Double-click it to edit it again.")};
    }

    // The object: new, or `id` with another shape.
    ObjectId put(CommandContext& ctx, const ON_Geometry& g, ObjectId id)
    {
        if (id) return ctx.doc.replace(id, g) ? id : 0;
        id = ctx.doc.add(g, m_layer);
        if (!id) return 0;
        ctx.doc.setObjectName(id, m_name.empty() ? "Membrane" : m_name);
        if (m_color != ON_Color::UnsetColor) ctx.doc.setObjectColor(id, m_color);
        return id;
    }

    // What was done by hand in the views goes into the model's Undo step by step: the membrane as it was after each, the
    // last ones when there are many. Gives the object so far (0: none).
    ObjectId steps(CommandContext& ctx)
    {
        if (std::none_of(m_undo.begin(), m_undo.end(), [](const Was& w) { return w.mouse; })) return 0;
        size_t first = m_old.empty() || m_undo[0].old.empty() ? 0 : 1;  // edited again: it began as the object there is
        if (m_undo.size() > first + 30) first = m_undo.size() - 30;
        ObjectId id = 0;
        const auto start = std::chrono::steady_clock::now();
        for (size_t i = first; i < m_undo.size(); ++i) {
            const Was& w = m_undo[i];
            if (!w.model.seams.empty()) continue;  // joined to something else: not on its own
            if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(600)) break;
            MembraneShape s = relaxMembrane(w.model);
            if (s.empty()) continue;
            if (!m_s.mesh) s = membraneResult(w.model, s, m_s.result);
            std::unique_ptr<ON_Geometry> g;
            if (m_s.mesh) g = std::make_unique<ON_Mesh>(membraneMesh(s, w.thickness));
            else g = membraneSubD(s, w.thickness);
            if (!g) continue;
            GenRecord r = membraneRecord(w.model);
            ON_CreateUuid(r.run);
            r.values["thickness"] = w.thickness, r.values["mesh"] = m_s.mesh, r.values["join"] = m_s.join;
            r.values["transition"] = w.transition, r.values["hole_size"] = w.holeSize, r.values["result_density"] = m_s.result;
            keepMembraneLines(r, *g, s, w.thickness);
            setGenRecord(*g, r);
            const ObjectId made = put(ctx, *g, id);
            if (!made) continue;
            id = made;
            for (ObjectId x : w.old) ctx.doc.remove(x);
            for (ObjectId x : w.sources) hide(ctx, x, !m_s.keep);
            showAfter(ctx, w);
            ctx.doc.endUndo();
            ctx.doc.beginUndo(kName);
        }
        return id;
    }

    struct Other {
        ObjectId id = 0;
        std::shared_ptr<const ON_Geometry> geometry;
        bool moved = false;
    };

    Settings m_s, m_start;  // m_start: as remembered when it began
    bool m_net = false, m_setDensity = false, m_setResult = false, m_setElasticity = false, m_setTightness = false;  // made from an edited membrane's net; set by hand in this run
    std::string m_note;
    std::vector<ObjectId> m_sources, m_old;
    size_t m_sourcesIn = 0, m_oldIn = 0;
    std::vector<Other> m_others;
    MembraneModel m_model, m_before;
    std::vector<Was> m_undo, m_redo;
    MembraneShape m_shape;
    int m_layer = -1;
    ObjectId m_made = 0, m_kept = 0;
    std::string m_name;
    ON_Color m_color = ON_Color::UnsetColor;
    double m_size = 0, m_arrow = 1;
    ON_3dVector m_up = ON_3dVector::ZAxis;
    std::shared_ptr<const DisplayMesh> m_shown;
    std::vector<PreviewPolyline> m_cage;
    std::vector<std::shared_ptr<const ON_Curve>> m_heldLines;
    Tool m_tool = Tool::Anchor;
    Stage m_stage = Stage::Select;
    std::optional<Rim> m_first;
    bool m_rings = false, m_holdRims = true;  // there are rims or rings to hold all along; they are
    std::vector<Rim> m_pieces;  // Bridge: the sections (and holes) picked so far
    // The user, 2026-12-26: "Membrane 在bridge的时候，怎么选segments? 还有确定两个边的方向一致？" The bridge just made
    // (until anything else changes): its rows and which way round are changed on it.
    struct Bridged {
        MembraneModel before;
        Rim a, b;
        bool other = false;  // joined the other way round than the points meet best
        int rows = 1;
        bool open = true;    // two open runs (a hole's rim has no other way round)
    };
    std::optional<Bridged> m_bridged;
    bool m_otherWay = false;  // for the sections picked now
    mutable std::vector<int> m_pendingKey;
    mutable std::vector<std::pair<int, int>> m_pending2;
    int m_lastHole = -1, m_dragged = -1;
    bool m_vertical = false, m_moved = false, m_stale = false;
    ON_3dPoint m_from, m_grab;
    ON_Line m_pressRay;
    std::string m_pending;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Membrane", dn::MembraneCommand())
