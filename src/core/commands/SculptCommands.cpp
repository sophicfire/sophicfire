// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sculpt, MaskClear, MaskInvert, MaskByCavity and SculptSubdividePatch (docs/commands/sculpt.md, batch 18).
//
// Sculpt is a mode: pick meshes, SubDs or surfaces, then press and drag on them with a brush (Prompt::brushDrag). Each
// press-drag-release is one undo step of its own (recordsUndo false): while dragging, the objects are made again from
// their nets at each move and put in without recording (Document::swapGeometry); when the button comes up, only the
// points the stroke changed are recorded (Document::recordPointsDelta with a SculptChange), not a copy of the object.
#include <algorithm>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "core/QuadRemesh.h"
#include "core/PointInput.h"
#include "core/Sculpt.h"
#include "core/SurfaceTools.h"
#include "core/VoxelRemesh.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
// The typed word is the option's name or the start of it.
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}
std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}
std::pair<std::string, std::string> splitOption(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}
std::optional<bool> onOff(const std::string& v)
{
    const std::string t = lower(v);
    if (t == "on" || t == "yes" || t == "true" || t == "1") return true;
    if (t == "off" || t == "no" || t == "false" || t == "0") return false;
    return std::nullopt;
}

constexpr unsigned kSculptKinds = SelectMeshes | SelectSubD | SelectSurfaces | SelectPolysurfaces;

std::vector<ObjectId> selectedSculptable(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && o->geometry &&
                                            (ON_Mesh::Cast(o->geometry.get()) || ON_SubD::Cast(o->geometry.get()) ||
                                             ON_Brep::Cast(o->geometry.get())))
            ids.push_back(id);
    return ids;
}

const char* frameName(SculptSettings::SymmetryFrame f)
{
    return f == SculptSettings::SymmetryFrame::CPlane ? "CPlane" : f == SculptSettings::SymmetryFrame::Object ? "Object" : "World";
}

std::string symmetryText(const SculptSettings& s)
{
    std::string t;
    if (s.symX) t += "X";
    if (s.symY) t += "Y";
    if (s.symZ) t += "Z";
    return t.empty() ? "Off" : t;
}

// The geometry with its mask changed; null when it cannot have one.
std::unique_ptr<ON_Geometry> withMask(const ON_Geometry& g, const std::vector<float>& mask)
{
    std::unique_ptr<ON_Geometry> out(ON_Geometry::Cast(g.Duplicate()));
    if (!out || !setSculptMask(*out, mask)) return nullptr;
    return out;
}
std::vector<float> invertedMask(const ON_Geometry& g)
{
    auto m = sculptMask(g);
    if (m.empty()) m.assign(sculptMaskSize(g), 0.f);
    for (float& v : m) v = 1 - v;
    return m;
}

}  // namespace

// The settings Sculpt and SculptSubdividePatch remember while DNURBS runs.
SculptSettings& rememberedSculpt()
{
    static SculptSettings s;
    return s;
}

namespace {

// ---------------------------------------------------------------- Sculpt

// Buffers given out under shared pointers that come back here when the last holder lets go (a mesh being sculpted is
// made again at every mouse move: half a million faces copied each time took longer than the rest of the move). Each
// remembers the move (`frame`) it showed, so only the vertices changed since need writing into it. Closed when the
// command ends: then they are deleted.
template <class T>
struct Recycler : std::enable_shared_from_this<Recycler<T>> {
    std::mutex lock;
    bool open = true;
    std::vector<std::pair<std::unique_ptr<T>, long>> free;
    std::shared_ptr<T> wrap(std::unique_ptr<T> p, long frame)
    {
        auto self = this->shared_from_this();
        return std::shared_ptr<T>(p.release(), [self, frame](T* q) {
            std::lock_guard<std::mutex> l(self->lock);
            if (self->open && self->free.size() < 2) self->free.emplace_back(std::unique_ptr<T>(q), frame);
            else delete q;
        });
    }
    // The newest one back, with its frame.
    std::optional<std::pair<std::unique_ptr<T>, long>> take()
    {
        std::lock_guard<std::mutex> l(lock);
        if (free.empty()) return std::nullopt;
        auto best = std::max_element(free.begin(), free.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
        auto out = std::move(*best);
        free.erase(best);
        return out;
    }
    void close()
    {
        std::lock_guard<std::mutex> l(lock);
        open = false;
        free.clear();
    }
};

// Runs of a net's points as wire lines.
std::shared_ptr<const std::vector<WireSamples>> wireOf(const SculptNet& net, const std::vector<std::vector<int>>& runs)
{
    auto ws = std::make_shared<std::vector<WireSamples>>();
    ws->reserve(runs.size());
    for (const auto& run : runs) {
        WireSamples w;
        ON_Polyline pl;
        pl.SetCapacity(int(run.size()));
        for (int p : run) pl.Append(net.P[size_t(p)]);
        w.pts.assign(pl.Array(), pl.Array() + pl.Count());
        w.exact = true;
        w.curve = std::make_shared<const ON_PolylineCurve>(pl);
        ws->push_back(std::move(w));
    }
    return ws;
}

struct Target {
    ObjectId id = 0;
    std::shared_ptr<const ON_Geometry> base;     // what the net was read from (a brep is made again from its faces)
    std::shared_ptr<const ON_Geometry> current;  // the object's geometry as last made (or seen)
    SculptNet net;
    // The stroke under way: the geometry as it began, the points as they were, which it touched.
    std::shared_ptr<const ON_Geometry> strokeStart;
    std::vector<ON_3dPoint> startP;
    std::vector<float> startMask;
    std::vector<char> touchedFlag;
    std::vector<int> touched;
    std::vector<int> movedNow;  // in this mouse move
    std::vector<int> slot;
    std::shared_ptr<DisplayMesh> display;  // a mesh's display mesh, kept up to date at each move
    // A mesh's recycled buffers: the moves made (`frame`) and the vertices each changed (the last few).
    std::shared_ptr<Recycler<ON_Mesh>> meshes;
    std::shared_ptr<Recycler<DisplayMesh>> displays;
    // A mesh's open edges and creases as runs of its points (worked out once; drawn from the points as they move).
    std::vector<std::vector<int>> outlineRuns, edgeRuns, allRuns;
    std::shared_ptr<const std::vector<WireSamples>> allWire;  // every edge as last made (carried along while dragging)
    long frame = 0;
    long maskFrame = 0;  // the last move that changed the mask (a buffer shown before it gets the whole mask again)
    std::deque<std::pair<long, std::vector<int>>> history;
    // The vertices changed since move `f` (nothing when the history does not reach back that far).
    std::optional<std::vector<int>> changedSince(long f, size_t count) const
    {
        if (f >= frame) return std::vector<int>{};
        if (history.empty() || history.front().first > f + 1) return std::nullopt;
        std::vector<char> seen(count, 0);
        std::vector<int> out;
        for (const auto& [k, verts] : history)
            if (k > f)
                for (int v : verts)
                    if (!seen[size_t(v)]) seen[size_t(v)] = 1, out.push_back(v);
        return out;
    }
    ~Target()
    {
        if (meshes) meshes->close();
        if (displays) displays->close();
    }
    Target() = default;
    Target(Target&&) = default;
    Target& operator=(Target&&) = default;
    // Move: the points grabbed at the press (by each symmetric copy of the brush), where they were and how much they
    // follow.
    struct Grab {
        int point = 0;
        size_t copy = 0;
        double weight = 0;
    };
    std::vector<Grab> grabs;
    // SymmetryFrame=Object: the object's own frame through its centre, as it was when Sculpt took it.
    ON_Plane symFrame = ON_xy_plane;
    // Dynamic topology (2026-11-18): the object's own detail (its mean edge length when Sculpt took it), whether the
    // stroke under way changed its faces (then each move makes the mesh afresh from the net, and the stroke is recorded
    // as the whole mesh before and after), whether it has double-precision vertices, this move's dab centres.
    double detail = 0;
    bool topo = false;
    bool dbl = false;
    std::vector<ON_3dPoint> topoCentres;
};

class SculptCommand : public Command {
public:
    const char* name() const override { return "Sculpt"; }
    bool recordsUndo() const override { return false; }  // one undo step per stroke, made here
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(ctx, w);
        if (!selectedSculptable(ctx.doc).empty()) return take(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (!m_asking.empty()) return answer(ctx, in);
        if (m_targets.empty()) {
            if (in.kind == Input::Kind::Escape) return cancelled();
            if (in.kind == Input::Kind::Text) return option(ctx, in.text) ? cont(prompt()) : cont(prompt(), "Unknown input: \"" + in.text + "\"");
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            return take(ctx);
        }
        if (in.kind == Input::Kind::Enter || in.kind == Input::Kind::Escape) {
            finishStroke(ctx);
            // Meshes left as plain copies: their lines and display worked out afresh (while sculpting they followed the
            // points), and the recycled buffers let go.
            for (auto& t : m_targets)
                if (const auto* m = ON_Mesh::Cast(t.current.get()); m && t.meshes) {
                    std::shared_ptr<const ON_Geometry> plain = std::make_shared<const ON_Mesh>(*m);
                    if (ctx.doc.find(t.id) && ctx.doc.find(t.id)->geometry == t.current) ctx.doc.swapGeometry(t.id, plain);
                    t.current = plain;
                }
            ctx.doc.setSelection(ids());
            return done(m_strokes ? std::to_string(m_strokes) + (m_strokes == 1 ? " stroke." : " strokes.") : std::string());
        }
        if (in.kind == Input::Kind::Text) {
            if (option(ctx, in.text)) return cont(prompt(), m_said.empty() ? std::string() : std::exchange(m_said, {}));
            return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        }
        if (in.kind == Input::Kind::Drag) return drag(ctx, in);
        if (in.kind == Input::Kind::Point) return cont(prompt(), "Press and drag on the object.");
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_targets.empty()) return pv;
        const SculptSettings& s = rememberedSculpt();
        if (s.frame) pv.frame = ids();  // the polygon frame, live: drawn from the display mesh each move makes
        if (!m_asking.empty()) return pv;
        if (!m_down) reloadIfChanged(ctx.doc);
        pv.readout = std::string(sculptBrushName(s.brush)) + ", radius " + lengthText(ctx.doc, s.radius) + ", strength " + num(s.strength) +
                     (s.invert ? ", inverted" : "") + ", symmetry " + symmetryText(s);
        pv.quiet = ids();
        std::optional<std::pair<ON_3dPoint, ON_3dVector>> at;
        if (m_down) at = std::make_pair(m_tip, m_tipNormal);
        else at = hit(ctx, cursor);
        if (!at) return pv;
        // The brush's circle on the surface, and its copies across the symmetry planes (dashed).
        const ON_Plane own = m_hitTarget < m_targets.size() ? m_targets[m_hitTarget].symFrame : ON_xy_plane;
        const auto copies = sculptSymmetric({at->first, at->second, false}, s, ctx.cplane, own);
        for (size_t k = 0; k < copies.size(); ++k) {
            ON_3dVector n = copies[k].drag;  // the normal, mirrored with the place
            if (!n.Unitize()) n = ON_3dVector::ZAxis;
            ON_3dVector from;
            from.PerpendicularTo(n);
            from.Unitize();
            const ON_3dPoint c = copies[k].centre + n * (0.01 * s.radius);
            (k == 0 ? pv.shapes : pv.guides).push_back(circleGuide(c, n, from, s.radius));
        }
        pv.markers.push_back(at->first);
        if (m_down && s.lazy && m_cursor.IsValid() && m_cursor.DistanceTo(m_tip) > 1e-9 * s.radius) pv.guides.push_back({m_cursor, m_tip});
        return pv;
    }

private:
    mutable std::vector<Target> m_targets;
    std::string m_asking, m_said;
    bool m_explode = false;  // a polysurface: sculpted as one (seams kept closed), or its faces apart
    bool m_down = false;
    bool m_invertStroke = false;
    bool m_topoStroke = false;  // this stroke splits and collapses faces (dynamic topology)
    SculptBrush m_strokeBrush = SculptBrush::Clay;
    ON_3dPoint m_tip = ON_3dPoint::UnsetPoint, m_lastCast = ON_3dPoint::UnsetPoint, m_cursor = ON_3dPoint::UnsetPoint;
    ON_3dVector m_tipNormal = ON_3dVector::ZAxis;
    std::optional<ON_Plane> m_depth;  // Move, SnakeHook: the plane the brush stays in (its depth at the press)
    std::optional<ON_3dPoint> m_lastHit;
    mutable size_t m_hitTarget = 0;  // the object the brush was last over (its own symmetry frame in the preview)
    ON_3dPoint m_grabAt = ON_3dPoint::UnsetPoint;  // Move: where the press was
    int m_strokes = 0;
    // Remesh steps made here (old and new object of each), and the ones undone (for Redo).
    std::vector<std::vector<std::pair<ObjectId, ObjectId>>> m_remeshDone, m_remeshUndone;

    std::vector<ObjectId> ids() const
    {
        std::vector<ObjectId> out;
        for (const auto& t : m_targets) out.push_back(t.id);
        return out;
    }

    static bool load(Target& t, const Document& doc)
    {
        const Object* o = doc.find(t.id);
        if (!o || !o->geometry) return false;
        auto net = sculptNetOf(*o->geometry);
        if (!net) return false;
        t.net = std::move(*net);
        prepare(t, o->geometry);
        return true;
    }
    // Everything else Sculpt keeps for an object whose net is read (or, after a stroke that changed a mesh's faces, made
    // compact as the new mesh is): its display mesh, recycled buffers, lines, detail size.
    static void prepare(Target& t, const std::shared_ptr<const ON_Geometry>& geometry, bool fromNet = false)
    {
        t.base = t.current = geometry;
        t.display.reset();
        if (t.meshes) t.meshes->close();
        if (t.displays) t.displays->close();
        t.meshes.reset(), t.displays.reset();
        t.frame = 0;
        t.maskFrame = 0;
        t.history.clear();
        t.outlineRuns.clear(), t.edgeRuns.clear(), t.allRuns.clear();
        t.allWire.reset();
        t.topo = false;
        t.topoCentres.clear();
        if (const auto* m = ON_Mesh::Cast(geometry.get())) {
            t.dbl = m->HasDoublePrecisionVertices();
            if (!(t.detail > 0)) t.detail = sculptMeanEdgeLength(t.net);
            if (fromNet) t.display = displayFromNet(t.net);  // the net is the mesh, vertex for vertex
            else t.display = std::make_shared<DisplayMesh>(displayOf(*m));
            t.meshes = std::make_shared<Recycler<ON_Mesh>>();
            t.displays = std::make_shared<Recycler<DisplayMesh>>();
            // Its outline, creases and edges as runs of the net's points (the net's points are the mesh's vertices joined
            // where they share a place, as its topology joins them).
            auto sets = sculptEdgeRunSets(t.net, std::cos(30.0 * ON_PI / 180.0));
            t.outlineRuns = std::move(sets.outline);
            t.edgeRuns = std::move(sets.creases);
            t.allRuns = std::move(sets.all);
            t.allWire = wireOf(t.net, t.allRuns);
        }
        t.slot.assign(t.net.P.size(), -1);
    }
    void reloadIfChanged(const Document& doc) const
    {
        for (auto it = m_targets.begin(); it != m_targets.end();) {
            const Object* o = doc.find(it->id);
            if (o && o->geometry == it->current) {
                ++it;
                continue;
            }
            if (!o || !load(*it, doc)) it = m_targets.erase(it);
            else ++it;
        }
    }

    Step take(CommandContext& ctx)
    {
        auto picked = selectedSculptable(ctx.doc);
        if (picked.empty()) return cancelled("Nothing to sculpt: select meshes, SubDs or surfaces.");
        Document& d = ctx.doc;
        if (m_explode) {  // polysurfaces taken apart first, one undo step
            std::vector<ObjectId> out;
            bool any = false;
            for (ObjectId id : picked) {
                const Object* o = d.find(id);
                const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
                if (!b || b->m_F.Count() < 2) {
                    out.push_back(id);
                    continue;
                }
                if (!any) d.beginUndo("Sculpt");
                any = true;
                const int layer = o->layer;
                auto faces = explodeBrep(*b);
                for (auto& f : faces) out.push_back(d.add(*f, layer));
                d.remove(id);
            }
            if (any) d.endUndo();
            picked = out;
        }
        m_targets.clear();
        std::string skipped;
        for (ObjectId id : picked) {
            Target t;
            t.id = id;
            if (load(t, d)) {
                const Object* o = d.find(id);
                t.symFrame = sculptObjectFrame(*o->geometry, o->frame);
                m_targets.push_back(std::move(t));
            }
            else skipped = "Some objects cannot be sculpted (a face without a NURBS form).";
        }
        if (m_targets.empty()) return cancelled(skipped.empty() ? "Nothing to sculpt." : skipped);
        d.clearSelection();  // drawn plainly while sculpted
        SculptSettings& s = rememberedSculpt();
        if (!(s.radius > 0)) {
            double size = 0;
            for (const auto& t : m_targets) size = std::max(size, t.net.size);
            s.radius = 0.1 * size;
        }
        return cont(prompt(), skipped);
    }

    Prompt prompt() const
    {
        Prompt p;
        const SculptSettings& s = rememberedSculpt();
        if (!m_asking.empty()) {
            p.text = m_asking + " <" +
                     num(m_asking == "Radius" ? s.radius : m_asking == "Strength" ? s.strength : m_asking == "Spacing" ? s.spacing
                         : m_asking == "LazyAmount"                                ? s.lazyAmount
                         : m_asking == "RemeshResolution"                          ? double(s.remeshResolution)
                         : m_asking == "Detail"                                    ? s.detail
                                                                                   : s.edgeLength) +
                     ">";
            return p;
        }
        if (m_targets.empty()) {
            p.selectObjects = true;
            p.selectKinds = kSculptKinds;
            p.text = "Select meshes, SubDs or surfaces to sculpt. Press Enter when done";
            p.options = {{"Polysurface", m_explode ? "Explode" : "KeepSeams"}};
            return p;
        }
        p.brushDrag = true;
        p.sculpt = true;
        p.noSnap = true;
        p.text = "Drag on the object to sculpt (Shift smooths, Option inverts, [ ] radius). Press Enter when done";
        p.options = {{"Brush", sculptBrushName(s.brush)},
                     {"Radius", num(s.radius)},
                     {"Strength", num(s.strength)},
                     {"Falloff", sculptFalloffName(s.falloff)},
                     {"Invert", s.invert ? "Yes" : "No"},
                     {"Symmetry", symmetryText(s)},
                     {"SymmetryFrame", frameName(s.symFrame)},
                     {"LazyMouse", s.lazy ? "On" : "Off"},
                     {"Frame", s.frame ? "On" : "Off"},
                     {"Spacing", num(s.spacing)},
                     {"DynamicTopology", s.dynTopo ? "On" : "Off"},
                     {"Detail", s.detail > 0 ? num(s.detail) : "Auto"},
                     {"MaskClear", ""},
                     {"MaskInvert", ""},
                     {"MaskByCavity", ""},
                     {"Subdivide", ""},
                     {"Remesh", ""},
                     {"RemeshResolution", std::to_string(s.remeshResolution)}};
        return p;
    }

    bool option(CommandContext& ctx, const std::string& text)
    {
        SculptSettings& s = rememberedSculpt();
        const auto [name, value] = splitOption(text);
        if (name.size() > 5 && isOption(name, "BrushSmaller")) return s.radius /= 1.25, true;
        if (name.size() > 5 && isOption(name, "BrushLarger")) return s.radius *= 1.25, true;
        if (m_targets.empty() && name.size() >= 2 && isOption(name, "Polysurface")) {
            if (value.empty()) return m_explode = !m_explode, true;
            if (isOption(value, "Explode")) return m_explode = true, true;
            if (isOption(value, "KeepSeams")) return m_explode = false, true;
            return false;
        }
        if (isOption(name, "Brush") && name.size() >= 2) {
            if (value.empty()) return s.brush = SculptBrush((int(s.brush) + 1) % kSculptBrushCount), true;
            const auto b = sculptBrushNamed(value);
            return b ? (s.brush = *b, true) : false;
        }
        if (name.size() >= 2 && value.empty() && !isOption(name, "Strength") && !isOption(name, "Spacing") && !isOption(name, "Symmetry") &&
            !isOption(name, "SymmetryFrame") && !isOption(name, "Subdivide") && !isOption(name, "Smaller"))
            if (const auto b = sculptBrushNamed(name)) return s.brush = *b, true;
        if (isOption(name, "Falloff") && name.size() >= 2) {
            if (value.empty()) return s.falloff = SculptFalloff((int(s.falloff) + 1) % 5), true;
            const auto f = sculptFalloffNamed(value);
            return f ? (s.falloff = *f, true) : false;
        }
        if (isOption(name, "Invert") && name.size() >= 2) {
            if (value.empty()) return s.invert = !s.invert, true;
            const auto b = onOff(value);
            return b ? (s.invert = *b, true) : false;
        }
        if (isOption(name, "SymmetryFrame") && name.size() >= 9) {
            using F = SculptSettings::SymmetryFrame;
            if (value.empty()) return s.symFrame = F((int(s.symFrame) + 1) % 3), true;  // World, CPlane, Object, World ...
            if (isOption(value, "World")) return s.symFrame = F::World, true;
            if (isOption(value, "CPlane")) return s.symFrame = F::CPlane, true;
            if (isOption(value, "Object")) return s.symFrame = F::Object, true;
            return false;
        }
        if (isOption(name, "Symmetry") && name.size() >= 3) {
            if (value.empty()) {  // Off, X, XY, XYZ, then off again
                const int now = int(s.symX) + int(s.symY) + int(s.symZ);
                const int next = (now + 1) % 4;
                s.symX = next >= 1, s.symY = next >= 2, s.symZ = next >= 3;
                return true;
            }
            const std::string v = lower(value);
            if (v == "off" || v == "none") return s.symX = s.symY = s.symZ = false, true;
            if (v.find_first_not_of("xyz") != std::string::npos) return false;
            s.symX = v.find('x') != std::string::npos, s.symY = v.find('y') != std::string::npos, s.symZ = v.find('z') != std::string::npos;
            return true;
        }
        if (isOption(name, "Frame") && name.size() >= 2) {  // the polygon frame shown or not
            if (value.empty()) return s.frame = !s.frame, true;
            const auto b = onOff(value);
            return b ? (s.frame = *b, true) : false;
        }
        if (isOption(name, "DynamicTopology") && name.size() >= 2) {  // SnakeHook adds and merges faces as it pulls
            if (value.empty()) return s.dynTopo = !s.dynTopo, true;
            const auto b = onOff(value);
            return b ? (s.dynTopo = *b, true) : false;
        }
        if (isOption(name, "Detail") && name.size() >= 3) {  // 0 or Auto: each object's own
            if (value.empty()) return m_asking = "Detail", true;
            if (isOption(value, "Auto") && value.size() >= 1) return s.detail = 0, true;
            return setNumber("Detail", value);
        }
        if (isOption(name, "LazyMouse") && name.size() >= 2 && !isOption(name, "LazyAmount")) {
            if (value.empty()) return s.lazy = !s.lazy, true;
            const auto b = onOff(value);
            return b ? (s.lazy = *b, true) : false;
        }
        if (isOption(name, "RemeshResolution") && name.size() >= 7) {
            if (value.empty()) return m_asking = "RemeshResolution", true;
            return setNumber("RemeshResolution", value);
        }
        for (const char* o : {"Radius", "Strength", "Spacing", "LazyAmount", "EdgeLength"})
            if (isOption(name, o) && name.size() >= 2 && !(std::string(o) == "Strength" && isOption(name, "Spacing") && name.size() < 3) &&
                !(std::string(o) == "Spacing" && isOption(name, "Strength") && name.size() < 3) &&
                !(std::string(o) == "LazyAmount" && name.size() < 5)) {
                if (value.empty()) return m_asking = o, true;
                return setNumber(o, value);
            }
        // Undo / Redo inside the mode (the user, 2026-11-17: Cmd+Z ended Sculpt): the strokes and mask steps made here are
        // taken back or made again and Sculpt goes on; steps from before Sculpt are left for Undo after it.
        if (value.empty() && (lower(name) == "undo" || lower(name) == "redo")) return undoRedo(ctx, lower(name) == "undo"), true;
        if (!m_targets.empty()) {
            if (isOption(name, "MaskClear") && name.size() >= 5) return maskAll(ctx, "MaskClear"), true;
            if (isOption(name, "MaskInvert") && name.size() >= 5) return maskAll(ctx, "MaskInvert"), true;
            if (isOption(name, "MaskByCavity") && name.size() >= 5) return maskAll(ctx, "MaskByCavity"), true;
            if (isOption(name, "Subdivide") && name.size() >= 3) return subdivideHere(ctx), true;
            if (lower(name) == "remesh") return remeshHere(ctx), true;
        }
        return false;
    }
    bool setNumber(const std::string& which, const std::string& text)
    {
        SculptSettings& s = rememberedSculpt();
        const auto v = parseNumber(text);
        if (!v) return false;
        if (which == "Radius") {
            if (*v <= 0) return false;
            s.radius = *v;
        } else if (which == "Strength") {
            if (*v < 1 || *v > kSculptMaxStrength) return false;
            s.strength = *v;
        } else if (which == "Spacing") {
            if (*v < 0.01 || *v > 2) return false;
            s.spacing = *v;
        } else if (which == "RemeshResolution") {
            if (*v < 16 || *v > 1024) return false;
            s.remeshResolution = int(std::lround(*v));
        } else if (which == "Detail") {
            if (*v < 0) return false;
            s.detail = *v;
        } else if (which == "LazyAmount") {
            if (*v < 0 || *v > 0.99) return false;
            s.lazyAmount = *v;
        } else {
            if (*v < 0) return false;
            s.edgeLength = *v;
        }
        return true;
    }
    Step answer(CommandContext&, const Input& in)
    {
        if (in.kind == Input::Kind::Enter || in.kind == Input::Kind::Escape) return m_asking.clear(), cont(prompt());
        if (in.kind != Input::Kind::Text || !setNumber(m_asking, in.text)) {
            const char* why = m_asking == "Radius"       ? "The radius is a length more than 0."
                              : m_asking == "Strength"   ? "Type a number from 1 to 500."
                              : m_asking == "Spacing"    ? "Type a part of the radius from 0.01 to 2."
                              : m_asking == "LazyAmount" ? "Type a number from 0 to 0.99."
                              : m_asking == "RemeshResolution" ? "Type a number of voxels from 16 to 1024."
                              : m_asking == "Detail" ? "Type a length, 0 or more (0: each object's own)."
                                                         : "Type a length, 0 or more (0: a sixth of the radius).";
            return cont(prompt(), why);
        }
        m_asking.clear();
        return cont(prompt());
    }

    static bool madeInSculpt(const std::string& step)
    {
        return step.rfind("Sculpt", 0) == 0 || step == "MaskClear" || step == "MaskInvert" || step == "MaskByCavity";
    }
    void undoRedo(CommandContext& ctx, bool undo)
    {
        finishStroke(ctx);
        Document& d = ctx.doc;
        const std::string step = undo ? d.undoName() : d.redoName();
        if (step.empty() || !madeInSculpt(step)) {
            m_said = undo ? "Nothing more to undo in Sculpt (Enter ends it; Undo then goes on further back)."
                          : "Nothing to redo in Sculpt.";
            return;
        }
        if (undo ? d.undo() : d.redo()) {
            m_said = (undo ? "Undo " : "Redo ") + step;
            // Remesh replaced the objects: Sculpt goes back to (or on with) the ones the step took away (or made).
            if (step == kRemeshStep) {
                auto& from = undo ? m_remeshDone : m_remeshUndone;
                auto& to = undo ? m_remeshUndone : m_remeshDone;
                if (!from.empty()) {
                    retarget(d, from.back(), undo);
                    to.push_back(std::move(from.back()));
                    from.pop_back();
                }
            }
        }
        reloadIfChanged(d);
    }

    // MaskClear, MaskInvert, MaskByCavity from inside the mode: one undo step for all the objects.
    void maskAll(CommandContext& ctx, const std::string& what)
    {
        finishStroke(ctx);
        Document& d = ctx.doc;
        d.beginUndo(what);
        for (auto& t : m_targets) {
            const Object* o = d.find(t.id);
            if (!o || !o->geometry) continue;
            const auto& g = *o->geometry;
            std::vector<float> mask = what == "MaskClear" ? std::vector<float>{} : what == "MaskInvert" ? invertedMask(g) : sculptCavityMask(g, 1.0);
            if (auto out = withMask(g, mask)) d.replace(t.id, *out);
        }
        d.endUndo();
        reloadIfChanged(d);
    }
    void subdivideHere(CommandContext& ctx)
    {
        finishStroke(ctx);
        if (!m_lastHit) {
            m_said = "Move the brush over the place to subdivide first.";
            return;
        }
        const SculptSettings& s = rememberedSculpt();
        Document& d = ctx.doc;
        int total = 0;
        std::string why;
        d.beginUndo("SculptSubdividePatch");
        for (auto& t : m_targets) {
            const Object* o = d.find(t.id);
            if (!o || !o->geometry) continue;
            int added = 0;
            if (auto out = sculptSubdividePatch(*o->geometry, *m_lastHit, s.radius, s.edgeLength, added, why)) {
                d.replace(t.id, *out);
                total += added;
            }
        }
        d.endUndo();
        reloadIfChanged(d);
        m_said = total ? std::to_string(total) + " points added." : why;
    }

    // Remesh without leaving Sculpt (like ZBrush's DynaMesh; the user, 2026-11-17): each object voxel-remeshed into an
    // even closed mesh, one voxel size for all, the mask carried over (KeepMask) and the old objects deleted
    // (DeleteInput), as one undo step that Undo inside Sculpt takes back; Sculpt goes on with the new meshes.
    static constexpr const char* kRemeshStep = "Sculpt Remesh";
    void remeshHere(CommandContext& ctx)
    {
        finishStroke(ctx);
        Document& d = ctx.doc;
        const SculptSettings& s = rememberedSculpt();
        std::vector<ON_Mesh> meshes(m_targets.size());
        ON_BoundingBox box;
        for (size_t k = 0; k < m_targets.size(); ++k)
            if (const Object* o = d.find(m_targets[k].id); o && o->geometry) {
                meshes[k] = meshForRemesh(*o->geometry);
                box.Union(meshes[k].BoundingBox());
            }
        if (!box.IsValid()) {
            m_said = "Nothing to remesh.";
            return;
        }
        VoxelRemeshSettings v;
        v.resolution = s.remeshResolution;
        v.voxelSize = voxelRemeshStep(box, v);
        v.keepMask = v.deleteInput = true;
        std::vector<std::pair<ObjectId, ObjectId>> swaps;
        std::vector<ON_Mesh> made(m_targets.size());
        long triangles = 0;
        std::string why;
        for (size_t k = 0; k < m_targets.size(); ++k) {
            if (meshes[k].m_V.Count() == 0) continue;
            const ON_Mesh* piece = &meshes[k];
            std::function<bool(double)> progress;
            if (ctx.progress) {
                auto f = ctx.progress;
                const double a = double(k) / double(m_targets.size()), b = 1.0 / double(m_targets.size());
                progress = [f, a, b](double x) { return f("Remeshing", a + b * x); };
            }
            VoxelRemeshResult r = voxelRemesh({piece}, v, progress);
            if (!r.ok) {
                why = r.why.empty() ? "An object could not be remeshed." : r.why;
                if (why == "Cancelled.") break;
                continue;
            }
            made[k] = std::move(r.mesh);
        }
        if (ctx.progress) ctx.progress("", 1);
        if (why == "Cancelled.") {
            m_said = "Remesh stopped.";
            return;
        }
        d.beginUndo(kRemeshStep);
        for (size_t k = 0; k < m_targets.size(); ++k) {
            const Object* o = d.find(m_targets[k].id);
            if (!o || made[k].m_V.Count() == 0) continue;
            transferSculptMask({o->geometry.get()}, made[k]);  // KeepMask
            const ObjectId id = d.add(made[k], o->layer);
            if (!id) continue;
            triangles += made[k].m_F.Count();
            d.remove(m_targets[k].id);  // DeleteInput
            swaps.push_back({m_targets[k].id, id});
        }
        d.endUndo();
        if (swaps.empty()) {
            m_said = why.empty() ? "Nothing was remeshed." : why;
            return;
        }
        m_remeshDone.push_back(swaps);
        m_remeshUndone.clear();
        retarget(d, swaps, false);
        m_said = "Remeshed: " + std::to_string(triangles) + " triangles (voxel " + num(v.voxelSize) + ")" +
                 (why.empty() ? "." : ". " + why);
    }
    // The targets swapped for the other side of each pair (back: the first ones), loaded afresh; each keeps its own
    // symmetry frame (the remeshed object is the same shape).
    void retarget(Document& d, const std::vector<std::pair<ObjectId, ObjectId>>& swaps, bool back)
    {
        for (auto& t : m_targets)
            for (const auto& [before, after] : swaps)
                if (t.id == (back ? after : before)) {
                    t.id = back ? before : after;
                    t.detail = 0;  // the remeshed object's own
                    load(t, d);
                    break;
                }
        m_lastHit.reset();
    }

    // Where the brush is: the mouse ray's nearest hit on the objects; without a ray (typed or tested), the point given,
    // if it lies within the radius of one of them.
    std::optional<std::pair<ON_3dPoint, ON_3dVector>> hit(const CommandContext& ctx, const ON_3dPoint& p) const
    {
        std::optional<std::pair<ON_3dPoint, ON_3dVector>> best;
        if (ctx.cursorRay) {
            double t = 1e300;
            for (size_t k = 0; k < m_targets.size(); ++k)
                if (const auto h = sculptRayHit(m_targets[k].net, *ctx.cursorRay); h && h->t < t)
                    t = h->t, best = std::make_pair(h->point, h->normal), m_hitTarget = k;
            return best;
        }
        if (!p.IsValid()) return best;
        const double r = rememberedSculpt().radius;
        double d2 = 1e300;
        for (size_t k = 0; k < m_targets.size(); ++k)
            for (int i : sculptPointsNear(m_targets[k].net, p, r))
                if (const double e = m_targets[k].net.S[size_t(i)].DistanceToSquared(p); e < d2)
                    d2 = e, best = std::make_pair(p, m_targets[k].net.N[size_t(i)]), m_hitTarget = k;
        return best;
    }

    bool dragBrush(SculptBrush b) const { return b == SculptBrush::Move || b == SculptBrush::SnakeHook || b == SculptBrush::Twist; }

    Step drag(CommandContext& ctx, const Input& in)
    {
        if (in.part == 2) {
            if (m_down) moveTo(ctx, in);
            finishStroke(ctx);
            return cont(prompt());
        }
        if (!m_down) reloadIfChanged(ctx.doc);
        if (m_targets.empty()) return cancelled("The objects are gone.");
        if (!m_down) {
            const auto at = hit(ctx, in.point);
            if (!at) return cont(prompt(), in.part == 0 ? "Press on the object." : std::string());
            beginStroke(ctx, in, *at);
            return cont(prompt());
        }
        moveTo(ctx, in);
        return cont(prompt());
    }

    void beginStroke(CommandContext& ctx, const Input& in, const std::pair<ON_3dPoint, ON_3dVector>& at)
    {
        const SculptSettings& s = rememberedSculpt();
        m_down = true;
        const unsigned held = ctx.held();
        m_strokeBrush = (held & CommandContext::HeldShift) ? SculptBrush::Smooth : s.brush;
        m_invertStroke = s.invert != ((held & CommandContext::HeldOption) != 0 || in.text == "invert");
        m_topoStroke = s.dynTopo && m_strokeBrush == SculptBrush::SnakeHook;
        m_tip = m_lastCast = m_cursor = at.first;
        m_tipNormal = at.second;
        m_lastHit = at.first;
        m_depth.reset();
        if (ctx.cursorRay) {
            ON_3dVector dir = ctx.cursorRay->to - ctx.cursorRay->from;
            if (dir.Unitize()) m_depth = ON_Plane(at.first, dir);
        }
        for (auto& t : m_targets) {
            t.strokeStart = t.current;
            t.startP = t.net.P;
            t.startMask = t.net.mask;
            t.touchedFlag.assign(t.net.P.size(), 0);
            t.touched.clear();
        }
        m_grabAt = at.first;
        if (m_strokeBrush == SculptBrush::Move) {
            // ZBrush-like Move: the points under the brush at the press are held and follow the cursor, each by its
            // falloff (the middle one exactly at strength 50).
            for (auto& t : m_targets) {
                const auto copies = sculptSymmetric({at.first, ON_3dVector::ZeroVector, false}, s, ctx.cplane, t.symFrame);
                t.grabs.clear();
                std::vector<double> sum(t.net.P.size(), 0);
                for (size_t k = 0; k < copies.size(); ++k)
                    for (int p : sculptPointsNear(t.net, copies[k].centre, s.radius)) {
                        const double tt = 1 - t.net.S[size_t(p)].DistanceTo(copies[k].centre) / s.radius;
                        const double u = std::clamp((1 - tt) / 0.6, 0.0, 1.0);
                        const double f = s.falloff == SculptFalloff::Linear ? tt
                                         : s.falloff == SculptFalloff::Smooth ? tt * tt * (3 - 2 * tt)
                                         : s.falloff == SculptFalloff::Sharp  ? tt * tt * tt * tt
                                                                              : 1 - u * u * (3 - 2 * u);
                        const double w = f * std::min(s.strength, 100.0) / 50 * (1 - std::clamp(double(t.net.mask[size_t(p)]), 0.0, 1.0));
                        if (w > 0) t.grabs.push_back({p, k, w});
                    }
            }
        }
        if (!dragBrush(m_strokeBrush)) {
            dabAt(ctx, at.first, ON_3dVector::ZeroVector);
            commitMove(ctx);
        }
    }

    // Move: every grabbed point where it was at the press plus its share of the way the cursor went since (each
    // symmetric copy mirrored).
    void grabTo(CommandContext& ctx)
    {
        const SculptSettings& s = rememberedSculpt();
        for (auto& t : m_targets) {
            if (t.grabs.empty()) continue;
            const auto copies = sculptSymmetric({m_grabAt, m_tip - m_grabAt, false}, s, ctx.cplane, t.symFrame);
            std::vector<ON_3dVector> want(t.net.P.size(), ON_3dVector::ZeroVector);
            std::vector<int> pts;
            std::vector<char> has(t.net.P.size(), 0);
            for (const auto& g : t.grabs) {
                if (!has[size_t(g.point)]) has[size_t(g.point)] = 1, pts.push_back(g.point);
                want[size_t(g.point)] += copies[g.copy].drag * g.weight;
            }
            SculptStep step;
            for (int p : pts) {
                step.points.push_back(p);
                step.delta.push_back((t.startP[size_t(p)] + want[size_t(p)]) - t.net.P[size_t(p)]);
                step.maskDelta.push_back(0.f);
            }
            for (int p : sculptApply(t.net, step)) {
                if (!t.touchedFlag[size_t(p)]) t.touchedFlag[size_t(p)] = 1, t.touched.push_back(p);
                t.movedNow.push_back(p);
            }
        }
    }

    void moveTo(CommandContext& ctx, const Input& in)
    {
        const SculptSettings& s = rememberedSculpt();
        std::optional<ON_3dPoint> to;
        if (dragBrush(m_strokeBrush) && m_strokeBrush != SculptBrush::Twist) {
            // Locked to the depth it began at: it keeps dragging off the object's outline.
            if (m_depth && ctx.cursorRay) {
                double t = 0;
                if (ON_Intersect(*ctx.cursorRay, *m_depth, &t)) to = ctx.cursorRay->PointAt(t);
            } else if (in.point.IsValid()) to = in.point;
        } else if (const auto at = hit(ctx, in.point)) {
            to = at->first;
            m_tipNormal = at->second;
        }
        if (!to) return;
        m_cursor = *to;
        m_lastHit = *to;
        // LazyMouse: the tip follows part of the way.
        if (s.lazy && !dragBrush(m_strokeBrush)) m_tip = m_tip + (*to - m_tip) * (1 - s.lazyAmount);
        else m_tip = *to;
        if (m_strokeBrush == SculptBrush::Move) {
            grabTo(ctx);
            m_lastCast = m_tip;
        } else if (dragBrush(m_strokeBrush)) {
            const ON_3dVector delta = m_tip - m_lastCast;
            if (delta.Length() <= 1e-12 * (1 + s.radius)) return;
            // DONG CLAY: the whole move at once, centred between the last place and this one.
            dabAt(ctx, m_lastCast + 0.5 * delta, delta);
            m_lastCast = m_tip;
        } else {
            // Dabs along the way, one every `spacing` of the radius (at most 64 a move).
            const double step = std::max(1e-9, s.spacing * s.radius);
            double dist = m_tip.DistanceTo(m_lastCast);
            int n = 0;
            while (dist >= step && n < 64) {
                m_lastCast = m_lastCast + (m_tip - m_lastCast) * (step / dist);
                dist -= step;
                dabAt(ctx, m_lastCast, ON_3dVector::ZeroVector);
                ++n;
            }
        }
        commitMove(ctx);
    }

    // One dab and its symmetric copies on every object: worked out from the same state, then applied together.
    void dabAt(CommandContext& ctx, const ON_3dPoint& c, const ON_3dVector& drag)
    {
        SculptSettings s = rememberedSculpt();
        // Dynamic topology: SnakeHook's own curve (t^4) moves only the points next to the brush's middle, and with new
        // points made there at every move what it pulls out narrows to a hair; a smooth curve pulls a tube about the
        // brush's size (2026-11-18). A Falloff chosen in the panel still wins.
        if (m_topoStroke && s.falloff == SculptFalloff::Brush) s.falloff = SculptFalloff::Smooth;
        for (auto& t : m_targets) {
            // Each object's own copies (SymmetryFrame=Object mirrors about each one's own centre and axes).
            const auto copies = sculptSymmetric({c, drag, false}, s, ctx.cplane, t.symFrame);
            SculptStep step;
            for (const auto& d : copies) sculptDab(t.net, s, m_strokeBrush, m_invertStroke, d, step, t.slot);
            if (m_topoStroke && t.net.kind == SculptNet::Kind::Mesh)
                for (const auto& d : copies) t.topoCentres.push_back(d.centre), t.topoCentres.push_back(d.centre + 0.5 * d.drag);
            for (int p : step.points) t.slot[size_t(p)] = -1;
            for (int p : sculptApply(t.net, step)) {
                if (!t.touchedFlag[size_t(p)]) t.touchedFlag[size_t(p)] = 1, t.touched.push_back(p);
                t.movedNow.push_back(p);
            }
        }
    }

    // The objects made again from their nets and put in (not recorded).
    void commitMove(CommandContext& ctx)
    {
        for (auto& t : m_targets) {
            if (t.movedNow.empty()) continue;
            std::sort(t.movedNow.begin(), t.movedNow.end());
            t.movedNow.erase(std::unique(t.movedNow.begin(), t.movedNow.end()), t.movedNow.end());
            std::shared_ptr<const ON_Geometry> g;
            if (t.net.kind == SculptNet::Kind::Mesh) {
                sculptRefresh(t.net, &t.movedNow);
                sculptRefit(t.net, &t.movedNow);
                // Dynamic topology: the faces under the brush split and collapsed to the detail size.
                if (!t.topoCentres.empty()) {
                    const SculptSettings& s = rememberedSculpt();
                    const auto r = sculptDynamicTopology(t.net, t.topoCentres, s.radius, detailOf(t), &t.movedNow);
                    if (r.changed()) {
                        t.topo = true;
                        t.touchedFlag.resize(t.net.P.size(), 0);
                        t.slot.resize(t.net.P.size(), -1);
                        for (int p = r.firstNewPoint; p < int(t.net.P.size()); ++p) t.touchedFlag[size_t(p)] = 1, t.touched.push_back(p);
                    }
                    t.topoCentres.clear();
                }
                g = t.topo ? topoMesh(t) : remadeMesh(t);
            } else {
                auto made = sculptRebuild(t.net.kind == SculptNet::Kind::Brep ? *t.base : *t.current, t.net);
                if (made) sculptRefresh(t.net, nullptr, made.get());
                g = std::shared_ptr<const ON_Geometry>(std::move(made));
                sculptRefit(t.net, &t.movedNow);
            }
            if (g) {
                t.current = g;
                ctx.doc.swapGeometry(t.id, g);
            }
            t.movedNow.clear();
        }
    }

    // A mesh net's display mesh, vertex for point (as sculptMeshFromNet makes the mesh without `compact`).
    static std::shared_ptr<DisplayMesh> displayFromNet(const SculptNet& net)
    {
        auto shown = std::make_shared<DisplayMesh>();
        shown->vertices = net.P;
        shown->normals = net.N;
        shown->faces.reserve(net.faces.size());
        for (const auto& F : net.faces)
            if (F[0] >= 0) shown->faces.push_back({F[0], F[1], F[2], F[3] < 0 ? F[2] : F[3]});
        return shown;
    }

    // The detail size dynamic topology keeps an object's faces to: Detail when given, else the object's own mean edge
    // length, at most half the radius (the brush could not shape what it pulls out with fewer faces across it).
    static double detailOf(const Target& t)
    {
        const SculptSettings& s = rememberedSculpt();
        if (s.detail > 0) return s.detail;
        return t.detail > 0 ? std::min(t.detail, 0.5 * s.radius) : 0.5 * s.radius;
    }

    // A mesh whose faces changed in this stroke, made afresh from its net at each move (one vertex per point; points
    // left without faces stay in until the stroke ends), with its display mesh and lines.
    std::shared_ptr<const ON_Geometry> topoMesh(Target& t)
    {
        std::shared_ptr<const ON_Geometry> g(sculptMeshFromNet(t.net, false, t.dbl).release());
        const auto* m = ON_Mesh::Cast(g.get());
        seedDisplayMesh(g, displayFromNet(t.net));
        // Lines: a light mesh's worked out from its net (its edges change at every move); a dense one's outline and creases
        // from the runs as the stroke began (an outline is never collapsed; a split on it shows when the stroke ends).
        constexpr int kLiveEdgesUpTo = 20000;
        if (m->m_F.Count() <= kLiveEdgesUpTo) {
            const auto sets = sculptEdgeRunSets(t.net, std::cos(30.0 * ON_PI / 180.0));
            seedMeshWires(g, 0, wireOf(t.net, sets.outline));
            seedMeshWires(g, 1, wireOf(t.net, sets.creases));
            if (t.allWire) seedMeshWires(g, 2, t.allWire = wireOf(t.net, sets.all));
        } else {
            seedMeshWires(g, 0, wireOf(t.net, t.outlineRuns));
            seedMeshWires(g, 1, wireOf(t.net, t.edgeRuns));
            if (t.allWire) seedMeshWires(g, 2, t.allWire);
        }
        return g;
    }

    // A mesh made again for this move: a recycled buffer brought up to date (only the vertices changed since it was
    // shown), else a copy of the last one; its display mesh the same way, seeded into the display cache.
    std::shared_ptr<const ON_Geometry> remadeMesh(Target& t)
    {
        const auto* last = ON_Mesh::Cast(t.current.get());
        if (!last) return nullptr;
        const std::vector<int> verts = sculptMeshVertices(t.net, *last, t.movedNow);
        ++t.frame;
        t.history.emplace_back(t.frame, verts);
        while (t.history.size() > 4) t.history.pop_front();
        const bool mask = m_strokeBrush == SculptBrush::Mask;
        if (mask) t.maskFrame = t.frame;
        std::unique_ptr<ON_Mesh> buf;
        if (auto back = t.meshes->take())
            if (auto since = t.changedSince(back->second, size_t(last->VertexCount())); since && back->first->VertexCount() == last->VertexCount()) {
                buf = std::move(back->first);
                sculptUpdateMesh(*buf, t.net, *since, mask || back->second < t.maskFrame);
            }
        if (!buf) {
            buf = std::make_unique<ON_Mesh>(*last);
            sculptUpdateMesh(*buf, t.net, verts, mask);
        }
        // The display mesh: the master copy kept up to date, a recycled one brought up to date from it.
        if (t.display) {
            for (int v : verts) {
                t.display->vertices[size_t(v)] = buf->Vertex(v);
                if (buf->HasVertexNormals()) t.display->normals[size_t(v)] = ON_3dVector(buf->m_N[v]);
            }
        }
        std::shared_ptr<const ON_Geometry> g = t.meshes->wrap(std::move(buf), t.frame);
        // Its outline and creases from the runs (not worked out again from the mesh). Every edge: a mesh light enough for
        // the views to draw all its edges over its faces (ViewportWidget's kMeshWiresUpTo) has them made again at each
        // move, so they stay on the surface (the user, 2026-11-18: on a coarse sphere the lines and the surface drifted
        // apart while sculpting); a denser one shows only its outline in Shaded, so its edges (wireframe views) stay as
        // they were when the stroke began and are made again when it ends.
        constexpr int kLiveEdgesUpTo = 20000;
        seedMeshWires(g, 0, wireOf(t.net, t.outlineRuns));
        seedMeshWires(g, 1, wireOf(t.net, t.edgeRuns));
        if (t.allWire && last->FaceCount() <= kLiveEdgesUpTo) t.allWire = wireOf(t.net, t.allRuns);
        if (t.allWire) seedMeshWires(g, 2, t.allWire);
        if (t.display) {
            std::unique_ptr<DisplayMesh> shown;
            if (auto back = t.displays->take())
                if (auto since = t.changedSince(back->second, t.display->vertices.size())) {
                    shown = std::move(back->first);
                    for (int v : *since) shown->vertices[size_t(v)] = t.display->vertices[size_t(v)], shown->normals[size_t(v)] = t.display->normals[size_t(v)];
                }
            if (!shown) shown = std::make_unique<DisplayMesh>(*t.display);
            seedDisplayMesh(g, t.displays->wrap(std::move(shown), t.frame));
        }
        return g;
    }

    // The stroke's changes as one undo step (only the points it changed).
    void finishStroke(CommandContext& ctx)
    {
        if (!m_down) return;
        m_down = false;
        Document& d = ctx.doc;
        bool any = false;
        for (auto& t : m_targets) {
            if (t.topo && t.strokeStart) {
                // Its faces changed: the step keeps the whole mesh before (the geometry as the stroke began, exactly) and
                // after (made compact: points without faces left out).
                if (!any) d.beginUndo("Sculpt");
                any = true;
                sculptCompact(t.net);
                const auto made = sculptMeshFromNet(t.net, false, t.dbl);
                const auto last = t.current;
                d.swapGeometry(t.id, t.strokeStart);
                const bool ok = d.replace(t.id, *made);
                if (!ok) d.swapGeometry(t.id, last);  // not valid: kept as it is, not recorded
                t.touched.clear();
                t.strokeStart.reset();
                if (ok) prepare(t, d.find(t.id)->geometry, true);  // the net is the new mesh's already
                else load(t, d);
                continue;
            }
            if (t.touched.empty() || !t.strokeStart) continue;
            auto change = std::make_shared<SculptChange>();
            change->kind = t.net.kind;
            bool maskChanged = false;
            if (t.net.kind == SculptNet::Kind::Mesh) {
                const auto* before = ON_Mesh::Cast(t.strokeStart.get());
                const auto* after = ON_Mesh::Cast(t.current.get());
                if (!before || !after || before->VertexCount() != after->VertexCount()) continue;
                // The touched points' vertices and those whose normals changed with them.
                std::vector<char> seen(size_t(after->VertexCount()), 0);
                std::vector<int> verts;
                for (int p : t.touched)
                    for (int k = t.net.faceStart[size_t(p)]; k < t.net.faceEnd[size_t(p)]; ++k)
                        for (int v : after->m_F[t.net.faceOf[size_t(k)]].vi)
                            if (!seen[size_t(v)]) seen[size_t(v)] = 1, verts.push_back(v);
                std::sort(verts.begin(), verts.end());
                const auto mb = sculptMask(*before), ma = sculptMask(*after);
                const bool normals = before->HasVertexNormals() && after->HasVertexNormals();
                const bool dbl = before->HasDoublePrecisionVertices() || after->HasDoublePrecisionVertices();
                for (int v : verts) {
                    change->index.push_back(v);
                    if (dbl) change->before.push_back(before->Vertex(v)), change->after.push_back(after->Vertex(v));
                    else change->before32.push_back(before->m_V[v]), change->after32.push_back(after->m_V[v]);
                    if (normals) change->normalBefore.push_back(before->m_N[v]), change->normalAfter.push_back(after->m_N[v]);
                    const float b = mb.empty() ? 0.f : mb[size_t(v)], a = ma.empty() ? 0.f : ma[size_t(v)];
                    change->maskBefore.push_back(b);
                    change->maskAfter.push_back(a);
                    maskChanged = maskChanged || a != b;
                }
            } else {
                for (int p : t.touched) {
                    change->index.push_back(t.net.kind == SculptNet::Kind::SubD ? int(t.net.subdIds[size_t(p)]) : p);
                    change->before.push_back(t.startP[size_t(p)]);
                    change->after.push_back(t.net.P[size_t(p)]);
                    change->maskBefore.push_back(t.startMask[size_t(p)]);
                    change->maskAfter.push_back(t.net.mask[size_t(p)]);
                    maskChanged = maskChanged || t.startMask[size_t(p)] != t.net.mask[size_t(p)];
                }
            }
            if (!maskChanged) {
                change->maskBefore.clear(), change->maskAfter.clear();
                change->maskBefore.shrink_to_fit(), change->maskAfter.shrink_to_fit();
            }
            for (auto* v : {&change->before, &change->after}) v->shrink_to_fit();
            for (auto* v : {&change->before32, &change->after32}) v->shrink_to_fit();
            for (auto* v : {&change->normalBefore, &change->normalAfter}) v->shrink_to_fit();
            change->index.shrink_to_fit();
            if (!any) d.beginUndo(m_strokeBrush == SculptBrush::Mask ? "Sculpt Mask" : "Sculpt");
            any = true;
            d.recordPointsDelta(t.id, std::make_shared<const SculptPointsDelta>(change));
            if (!t.allRuns.empty()) {  // the wireframe views' lines caught up with the stroke
                t.allWire = wireOf(t.net, t.allRuns);
                seedMeshWires(t.current, 2, t.allWire);
            }
            t.touched.clear();
            t.strokeStart.reset();
        }
        if (any) {
            d.endUndo();
            ++m_strokes;
        }
    }

    // The undo record: a SculptChange put on whatever the object is then.
    struct SculptPointsDelta : PointsDelta {
        explicit SculptPointsDelta(std::shared_ptr<const SculptChange> c) : change(std::move(c)) {}
        std::shared_ptr<const SculptChange> change;
        std::unique_ptr<ON_Geometry> apply(const ON_Geometry& g, bool forward) const override { return change->apply(g, forward); }
        size_t bytes() const override { return sizeof(*this) + change->bytes(); }
    };
};

// ---------------------------------------------------------------- MaskClear, MaskInvert, MaskByCavity

class MaskCommand : public Command {
public:
    enum class Kind { Clear, Invert, Cavity };
    explicit MaskCommand(Kind k) : m_kind(k) {}
    const char* name() const override
    {
        return m_kind == Kind::Clear ? "MaskClear" : m_kind == Kind::Invert ? "MaskInvert" : "MaskByCavity";
    }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        if (!selectedSculptable(ctx.doc).empty()) {
            // Batch 29B (docs/commands/mcp_ai_round3.md): options typed with the name are given first.
            if (!ctx.optionsWaiting) return apply(ctx);
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return cont(p);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_asking) {
            m_asking = false;
            if (in.kind == Input::Kind::Text) {
                const auto v = parseNumber(in.text);
                if (!v || *v < 0 || *v > 4) return m_asking = true, cont(prompt(), "Type a number from 0 to 4.");
                m_amount = *v;
            }
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text) return option(in.text) ? cont(prompt()) : cont(prompt(), "Unknown input: \"" + in.text + "\"");
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        return apply(ctx);
    }

private:
    Kind m_kind;
    double m_amount = 1;
    bool m_asking = false;
    bool option(const std::string& text)
    {
        if (m_kind != Kind::Cavity) return false;
        const auto [name, value] = splitOption(text);
        if (!isOption(name, "Amount")) return false;
        if (value.empty()) return m_asking = true, true;
        const auto v = parseNumber(value);
        if (!v || *v < 0 || *v > 4) return false;
        m_amount = *v;
        return true;
    }
    Prompt prompt() const
    {
        Prompt p;
        if (m_asking) {
            p.text = "Amount <" + num(m_amount) + ">";
            return p;
        }
        p.selectObjects = true;
        p.selectKinds = kSculptKinds;
        p.text = std::string("Select objects to ") +
                 (m_kind == Kind::Clear ? "clear the mask of" : m_kind == Kind::Invert ? "invert the mask of" : "mask by cavity") +
                 ". Press Enter when done";
        if (m_kind == Kind::Cavity) p.options = {{"Amount", num(m_amount)}};
        return p;
    }
    Step apply(CommandContext& ctx)
    {
        const auto ids = selectedSculptable(ctx.doc);
        if (ids.empty()) return cancelled("Nothing selected that can have a mask.");
        int n = 0;
        for (ObjectId id : ids) {
            const Object* o = ctx.doc.find(id);
            if (!o || !o->geometry) continue;
            const ON_Geometry& g = *o->geometry;
            if (m_kind == Kind::Clear && !hasSculptMask(g)) continue;
            const std::vector<float> mask = m_kind == Kind::Clear ? std::vector<float>{} : m_kind == Kind::Invert ? invertedMask(g)
                                                                                                                 : sculptCavityMask(g, m_amount);
            if (auto out = withMask(g, mask); out && ctx.doc.replace(id, *out)) ++n;
        }
        const char* what = m_kind == Kind::Clear ? "cleared" : m_kind == Kind::Invert ? "inverted" : "made by cavity";
        return done(n ? "Mask " + std::string(what) + " on " + std::to_string(n) + (n == 1 ? " object." : " objects.") : "No mask to clear.");
    }
};

// ---------------------------------------------------------------- SculptSubdividePatch

class SubdividePatchCommand : public Command {
public:
    const char* name() const override { return "SculptSubdividePatch"; }
    bool recordsUndo() const override { return false; }  // a step per click, made here
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        if (!selected(ctx.doc).empty()) return take(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt());
            return m_added ? done(std::to_string(m_added) + " points added.") : cancelled();
        }
        if (!m_asking.empty()) {
            if (in.kind == Input::Kind::Enter) return m_asking.clear(), cont(prompt());
            const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
            if (!v || *v < 0 || (m_asking == "Radius" && *v <= 0)) return cont(prompt(), "Type a length more than 0.");
            (m_asking == "Radius" ? rememberedSculpt().radius : rememberedSculpt().edgeLength) = *v;
            m_asking.clear();
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text) return option(in.text) ? cont(prompt()) : cont(prompt(), "Unknown input: \"" + in.text + "\"");
        if (m_ids.empty()) {
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            return take(ctx);
        }
        if (in.kind == Input::Kind::Enter) return m_added ? done(std::to_string(m_added) + " points added.") : cancelled();
        if (in.kind == Input::Kind::Drag && in.part != 0) return cont(prompt());
        if (in.kind != Input::Kind::Drag && in.kind != Input::Kind::Point) return cont(prompt());
        const auto at = where(ctx, in.point);
        if (!at) return cont(prompt(), "Press on the object.");
        const SculptSettings& s = rememberedSculpt();
        int total = 0;
        std::string why;
        ctx.doc.beginUndo(name());
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            if (!o || !o->geometry) continue;
            int added = 0;
            if (auto out = sculptSubdividePatch(*o->geometry, *at, s.radius, s.edgeLength, added, why)) {
                ctx.doc.replace(id, *out);
                total += added;
            }
        }
        ctx.doc.endUndo();
        m_nets.clear();
        m_added += total;
        return cont(prompt(), total ? std::to_string(total) + " points added." : why);
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_ids.empty() || !m_asking.empty()) return pv;
        const auto at = where(ctx, cursor);
        if (!at) return pv;
        const double r = rememberedSculpt().radius;
        ON_3dVector n = m_normal, from;
        from.PerpendicularTo(n);
        from.Unitize();
        pv.shapes.push_back(circleGuide(*at, n, from, r));
        pv.markers.push_back(*at);
        pv.readout = "radius " + lengthText(ctx.doc, r);
        return pv;
    }

private:
    std::vector<ObjectId> m_ids;
    mutable std::vector<std::pair<std::shared_ptr<const ON_Geometry>, SculptNet>> m_nets;
    mutable ON_3dVector m_normal = ON_3dVector::ZAxis;
    std::string m_asking;
    int m_added = 0;

    static std::vector<ObjectId> selected(const Document& doc)
    {
        std::vector<ObjectId> out;
        for (ObjectId id : selectedSculptable(doc))
            if (const Object* o = doc.find(id); ON_Mesh::Cast(o->geometry.get()) || ON_SubD::Cast(o->geometry.get())) out.push_back(id);
        return out;
    }
    Step take(CommandContext& ctx)
    {
        m_ids = selected(ctx.doc);
        if (m_ids.empty()) return cancelled("Select meshes or SubDs.");
        ctx.doc.clearSelection();
        if (!(rememberedSculpt().radius > 0)) {
            ON_BoundingBox box;
            for (ObjectId id : m_ids)
                if (const Object* o = ctx.doc.find(id)) box.Union(o->geometry->BoundingBox());
            rememberedSculpt().radius = 0.1 * box.Diagonal().Length();
        }
        return cont(prompt());
    }
    bool option(const std::string& text)
    {
        const auto [name, value] = splitOption(text);
        for (const char* o : {"Radius", "EdgeLength"})
            if (isOption(name, o)) {
                if (value.empty()) return m_asking = o, true;
                const auto v = parseNumber(value);
                if (!v || *v < 0 || (std::string(o) == "Radius" && *v <= 0)) return false;
                (std::string(o) == "Radius" ? rememberedSculpt().radius : rememberedSculpt().edgeLength) = *v;
                return true;
            }
        if (name.size() > 5 && isOption(name, "BrushSmaller")) return rememberedSculpt().radius /= 1.25, true;
        if (name.size() > 5 && isOption(name, "BrushLarger")) return rememberedSculpt().radius *= 1.25, true;
        return false;
    }
    Prompt prompt() const
    {
        Prompt p;
        const SculptSettings& s = rememberedSculpt();
        if (!m_asking.empty()) {
            p.text = m_asking + " <" + num(m_asking == "Radius" ? s.radius : s.edgeLength) + ">";
            return p;
        }
        if (m_ids.empty()) {
            p.selectObjects = true;
            p.selectKinds = SelectMeshes | SelectSubD;
            p.text = "Select meshes or SubDs to subdivide in patches. Press Enter when done";
            return p;
        }
        p.brushDrag = true;
        p.noSnap = true;
        p.text = "Click where to add points. Press Enter when done";
        p.options = {{"Radius", num(s.radius)}, {"EdgeLength", s.edgeLength > 0 ? num(s.edgeLength) : "Auto"}};
        return p;
    }
    std::optional<ON_3dPoint> where(const CommandContext& ctx, const ON_3dPoint& p) const
    {
        // The nets, read again when the objects changed.
        if (m_nets.size() != m_ids.size()) m_nets.assign(m_ids.size(), {});
        for (size_t k = 0; k < m_ids.size(); ++k) {
            const Object* o = ctx.doc.find(m_ids[k]);
            if (!o || !o->geometry) continue;
            if (m_nets[k].first != o->geometry) {
                auto net = sculptNetOf(*o->geometry);
                m_nets[k] = {o->geometry, net ? std::move(*net) : SculptNet{}};
            }
        }
        if (ctx.cursorRay) {
            double best = 1e300;
            std::optional<ON_3dPoint> out;
            for (const auto& [g, net] : m_nets)
                if (const auto h = sculptRayHit(net, *ctx.cursorRay); h && h->t < best) best = h->t, out = h->point, m_normal = h->normal;
            return out;
        }
        if (p.IsValid()) return p;
        return std::nullopt;
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Sculpt", dn::SculptCommand())
DN_COMMAND("MaskClear", dn::MaskCommand(dn::MaskCommand::Kind::Clear))
DN_COMMAND("MaskInvert", dn::MaskCommand(dn::MaskCommand::Kind::Invert))
DN_COMMAND("MaskByCavity", dn::MaskCommand(dn::MaskCommand::Kind::Cavity))
DN_COMMAND("SculptSubdividePatch", dn::SubdividePatchCommand())
