// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sculpt, MaskClear, MaskInvert, MaskByCavity and SculptSubdividePatch (docs/commands/sculpt.md, batch 18).
//
// Sculpt is a mode: pick meshes, SubDs or surfaces, then press and drag on them with a brush (Prompt::brushDrag). Each
// press-drag-release is one undo step of its own (recordsUndo false): while dragging, the objects are made again from
// their nets at each move and put in without recording (Document::swapGeometry); when the button comes up, only the
// points the stroke changed are recorded (Document::recordPointsDelta with a SculptChange), not a copy of the object.
#include <algorithm>
#include <atomic>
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
#include <thread>
#include <vector>

#include "core/Command.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "core/QuadRemesh.h"
#include "core/PointInput.h"
#include "core/Sculpt.h"
#include "core/SculptLevels.h"
#include "core/SculptMaskRules.h"
#include "core/SubDFollow.h"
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

// Symmetry and SymmetryFrame, for Sculpt and SculptSubdividePatch: whether the value was one; nothing for another option.
std::optional<bool> symmetryOption(SculptSettings& s, const std::string& name, const std::string& value)
{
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
    return std::nullopt;
}

// Where the brush at `at` and its symmetric copies are.
std::vector<ON_3dPoint> symmetricCentres(const ON_3dPoint& at, const SculptSettings& s, const ON_Plane& cplane, const ON_Plane& object)
{
    std::vector<ON_3dPoint> out;
    for (const auto& d : sculptSymmetric({at, ON_3dVector::ZeroVector, false}, s, cplane, object)) out.push_back(d.centre);
    return out;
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
constexpr double kSculptCreaseDegrees = 30.0;  // a mesh's edges turning more than this are drawn as its creases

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
    // (Roadmap 15: a mesh whose faces stay through the stroke does not keep `strokeStart` nor `startP`, see `lazy`.)
    std::shared_ptr<const ON_Geometry> strokeStart;
    std::vector<ON_3dPoint> startP;
    bool stroke = false;  // a stroke is under way
    // Roadmap 15, the buffers of a stroke (docs/commands/sculpt_ai.md 11.3). A mesh whose faces stay as they are
    // through the stroke (no dynamic topology) used to hold the whole mesh as the stroke began, only to read from it at
    // the end what the changed vertices had been: that kept one more mesh and one more display mesh in memory than the
    // moves need (2 million faces: 104 MB and 80 MB). Now each vertex's place and normal are noted the first time a move
    // changes it (`beforeSlot`: a vertex's place in the lists, -1 while untouched), and nothing else is held.
    bool lazy = false;
    std::vector<int> beforeSlot, beforeIndex;
    std::vector<ON_3dPoint> before;
    std::vector<ON_3fPoint> before32;
    std::vector<ON_3fVector> beforeN;
    void forgetBefore()
    {
        for (int v : beforeIndex)
            if (size_t(v) < beforeSlot.size()) beforeSlot[size_t(v)] = -1;
        beforeIndex.clear(), before.clear(), before32.clear(), beforeN.clear();
    }
    // Card SCULPT-AI-H, a Line stroke: the surface and its normals as the stroke began (the groove is measured from
    // them, so going over a place again does not cut it deeper).
    std::vector<ON_3dPoint> startS;
    std::vector<ON_3dVector> startN;
    std::vector<float> startMask;
    std::vector<char> touchedFlag;
    std::vector<int> touched;
    std::vector<int> movedNow;  // in this mouse move
    std::vector<int> slot;
    // A mesh's display mesh as Sculpt took it: given to the first move as its buffer (roadmap 15: it used to stay here as
    // a master copy that every move wrote into and the buffers were brought up to date from; they are brought up to date
    // from the move's mesh itself now, and the copy is not kept). `series`: these faces' own number, 0 for what is not a
    // mesh. `shownNow`: the display mesh of `current` (the next is copied from it when no buffer has come back).
    std::shared_ptr<DisplayMesh> display;
    std::uint64_t series = 0;
    std::shared_ptr<const DisplayMesh> shownNow;
    // A mesh's recycled buffers: the moves made (`frame`) and the vertices each changed (the last few).
    std::shared_ptr<Recycler<ON_Mesh>> meshes;
    std::shared_ptr<Recycler<DisplayMesh>> displays;
    // A mesh's open edges and creases as runs of its points (worked out once; drawn from the points as they move).
    std::vector<std::vector<int>> outlineRuns, edgeRuns, allRuns;
    std::shared_ptr<const std::vector<WireSamples>> allWire;  // every edge as last made (carried along while dragging)
    SculptLiveEdges liveEdges;  // a dense mesh's edges while a stroke is under way
    long frame = 0;
    // A SubD: what it shows, kept up to date as its points move (SubDFollow.h); null: subdivided whole at each move.
    std::shared_ptr<SubDFollower> follower;
    std::vector<unsigned> followerIds;
    long maskFrame = 0;  // the last move that changed the mask (a buffer shown before it gets the whole mask again)
    std::deque<std::pair<long, std::vector<int>>> history;
    // Card SCULPT-AI-P: the same for the views (DisplayMesh::liveChanges): the last moves' vertices, shared with the
    // display meshes handed out, so the graphics card gets only the points a move changed.
    DisplayMesh::LiveChanges live;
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
                    // Roadmap 15: its outline (its open edges) is the one Sculpt has drawn all along, from the net's
                    // points where they are now. Left to the views it is found again through the mesh's whole topology:
                    // 0.47 s at two million faces, most of what leaving Sculpt took. (A stroke that changed the faces
                    // has made the mesh and its runs anew by now; the creases are not handed on: the strokes changed
                    // where the surface turns.)
                    if (m->NgonCount() == 0) seedMeshWires(plain, 0, wireOf(t.net, t.outlineRuns));
                    if (ctx.doc.find(t.id) && ctx.doc.find(t.id)->geometry == t.current) ctx.doc.swapGeometry(t.id, plain);
                    t.current = plain;
                    t.shownNow.reset();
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
    bool m_strokePlane = false;  // Trim, Planar: this stroke's plane
    ON_3dPoint m_planeAt = ON_3dPoint::Origin;
    ON_3dVector m_planeN = ON_3dVector::ZAxis;
    static bool topoBrush(SculptBrush b)
    {
        return b == SculptBrush::Clay || b == SculptBrush::Standard || b == SculptBrush::Inflate || b == SculptBrush::Crease || b == SculptBrush::Trim ||
               b == SculptBrush::Line;
    }
    ON_3dPoint m_tip = ON_3dPoint::UnsetPoint, m_lastCast = ON_3dPoint::UnsetPoint, m_cursor = ON_3dPoint::UnsetPoint;
    ON_3dVector m_tipNormal = ON_3dVector::ZAxis;
    std::optional<ON_Plane> m_depth;  // Move, SnakeHook: the plane the brush stays in (its depth at the press)
    std::optional<ON_3dPoint> m_lastHit;
    mutable size_t m_hitTarget = 0;  // the object the brush was last over (its own symmetry frame in the preview)
    ON_3dPoint m_grabAt = ON_3dPoint::UnsetPoint;  // Move: where the press was
    int m_strokes = 0;
    // Remesh steps made here (the objects each remeshed), and the ones undone (for Redo).
    std::vector<std::vector<ObjectId>> m_remeshDone, m_remeshUndone;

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
        // Roadmap 15 (entering Sculpt on millions of faces): a mesh's edge runs are worked out on a thread of their own
        // while the tree the brushes find faces by is built here: both only read the net, and at eight million faces
        // each took about 0.65 s, one after the other.
        const bool together = ON_Mesh::Cast(o->geometry.get()) != nullptr;
        auto net = sculptNetOf(*o->geometry, !together);
        if (!net) return false;
        if (together) {
            SculptEdgeRunSets sets;
            std::thread side([&] { sets = sculptEdgeRunSets(*net, std::cos(kSculptCreaseDegrees * ON_PI / 180.0)); });
            sculptBuildTree(*net);
            side.join();
            t.net = std::move(*net);
            prepare(t, o->geometry, false, &sets);
        } else {
            t.net = std::move(*net);
            prepare(t, o->geometry);
        }
        return true;
    }
    // A SubD made at this move shown from its follower.
    static void showFollowed(Target& t, const std::shared_ptr<const ON_Geometry>& g)
    {
        if (!t.follower || !t.follower->valid() || !t.follower->moveTo(t.net.P)) return;
        seedSubDShown(g, t.follower->shown());
        seedDisplayMesh(g, t.follower->display());
    }
    // Everything else Sculpt keeps for an object whose net is read (or, after a stroke that changed a mesh's faces, made
    // compact as the new mesh is): its display mesh, recycled buffers, lines, detail size.
    // (`ready`: the net's edge runs where they have been worked out already; they are taken from it.)
    static void prepare(Target& t, const std::shared_ptr<const ON_Geometry>& geometry, bool fromNet = false,
                        SculptEdgeRunSets* ready = nullptr)
    {
        // The geometry the net was read from is kept only where it is needed again (a brep is made again from its faces):
        // a mesh's stayed in memory through the whole of Sculpt beside the buffers (roadmap 15).
        t.current = geometry;
        t.base = ON_Brep::Cast(geometry.get()) ? geometry : nullptr;
        t.display.reset();
        t.shownNow.reset();
        t.series = 0;
        t.stroke = false, t.lazy = false;
        t.forgetBefore();
        t.beforeSlot.clear();
        if (t.meshes) t.meshes->close();
        if (t.displays) t.displays->close();
        t.meshes.reset(), t.displays.reset();
        t.frame = 0;
        t.maskFrame = 0;
        t.history.clear();
        t.live.clear();
        t.outlineRuns.clear(), t.edgeRuns.clear(), t.allRuns.clear();
        t.allWire.reset();
        t.liveEdges.clear();
        t.topo = false;
        t.topoCentres.clear();
        // The same net as before (after an Undo, say): the follower goes on with the points where they are now.
        if (const auto* sub = ON_SubD::Cast(geometry.get())) {
            if (!t.follower || !t.follower->valid() || t.followerIds != t.net.subdIds) {
                t.follower = SubDFollower::make(*sub);
                t.followerIds = t.net.subdIds;
            }
            showFollowed(t, geometry);
        } else {
            t.follower.reset();
        }
        if (const auto* m = ON_Mesh::Cast(geometry.get())) {
            t.dbl = m->HasDoublePrecisionVertices();
            if (!(t.detail > 0)) t.detail = sculptMeanEdgeLength(t.net);
            if (fromNet) t.display = displayFromNet(t.net);  // the net is the mesh, vertex for vertex
            else t.display = std::make_shared<DisplayMesh>(displayOf(*m));
            // Card SCULPT-AI-P: these faces' own number (the faces stay as they are until the display mesh is made again).
            static std::atomic<std::uint64_t> series{0};
            t.display->liveSeries = t.series = ++series;
            t.meshes = std::make_shared<Recycler<ON_Mesh>>();
            t.displays = std::make_shared<Recycler<DisplayMesh>>();
            // Its outline, creases and edges as runs of the net's points (the net's points are the mesh's vertices joined
            // where they share a place, as its topology joins them).
            auto sets = ready ? std::move(*ready) : sculptEdgeRunSets(t.net, std::cos(kSculptCreaseDegrees * ON_PI / 180.0));
            t.outlineRuns = std::move(sets.outline);
            t.edgeRuns = std::move(sets.creases);
            t.allRuns = std::move(sets.all);
            // Roadmap 15, item 4: a mesh of millions of faces keeps its lines to a budget, as the views do (Picking.h).
            if (m->FaceCount() > kDenseMeshFaces) {
                const size_t before = t.allRuns.size();
                thinDenseRuns(t.allRuns);
                if (t.allRuns.size() != before) t.allRuns.insert(t.allRuns.end(), t.outlineRuns.begin(), t.outlineRuns.end());
            }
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
                     {"DynamicTopology", !s.dynTopo ? "Off" : s.dynTopoAll ? "All" : "On"},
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
        if (const auto ok = symmetryOption(s, name, value)) return *ok;
        if (isOption(name, "Frame") && name.size() >= 2) {  // the polygon frame shown or not
            if (value.empty()) return s.frame = !s.frame, true;
            const auto b = onOff(value);
            return b ? (s.frame = *b, true) : false;
        }
        if (isOption(name, "DynamicTopology") && name.size() >= 2) {  // SnakeHook adds and merges faces as it pulls
            // All (card SCULPT-AI-H): Clay, Standard, Inflate, Crease, Trim and Line add and merge faces under the brush too.
            if (value.empty()) return s.dynTopo = !s.dynTopo, s.dynTopoAll = s.dynTopo && s.dynTopoAll, true;
            if (lower(value) == "all") return s.dynTopo = s.dynTopoAll = true, true;
            const auto b = onOff(value);
            return b ? (s.dynTopo = *b, s.dynTopoAll = false, true) : false;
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
            // Remesh gave the objects another mesh: Sculpt takes them afresh as they are now (before it, or after).
            if (step == kRemeshStep) {
                auto& from = undo ? m_remeshDone : m_remeshUndone;
                auto& to = undo ? m_remeshUndone : m_remeshDone;
                if (!from.empty()) {
                    retarget(d, from.back());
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
            if (auto out = sculptSubdividePatch(*o->geometry, symmetricCentres(*m_lastHit, s, ctx.cplane, t.symFrame), s.radius, s.edgeLength, added, why)) {
                d.replace(t.id, *out);
                total += added;
            }
        }
        d.endUndo();
        reloadIfChanged(d);
        m_said = total ? std::to_string(total) + " points added." : why;
    }

    // Remesh without leaving Sculpt (like ZBrush's DynaMesh; the user, 2026-11-17): each object voxel-remeshed into an
    // even closed mesh, one voxel size for all, the mask carried over (KeepMask), as one undo step that Undo inside
    // Sculpt takes back; Sculpt goes on with the new meshes. Each object stays the object it was (card SCULPT-AI-E): its
    // id, name, colour, layer and groups are kept, only its geometry is the new mesh (a SubD or a surface becomes a mesh).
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
        v.keepMask = true;
        std::vector<ObjectId> swaps;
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
            keepSculptLevels(*o->geometry, made[k]);  // card SCULPT-AI-F: they say that the faces changed
            if (!d.replace(m_targets[k].id, made[k])) continue;  // the same object, its geometry the new mesh
            triangles += made[k].m_F.Count();
            swaps.push_back(m_targets[k].id);
        }
        d.endUndo();
        if (swaps.empty()) {
            m_said = why.empty() ? "Nothing was remeshed." : why;
            return;
        }
        m_remeshDone.push_back(swaps);
        m_remeshUndone.clear();
        retarget(d, swaps);
        m_said = "Remeshed: " + std::to_string(triangles) + " triangles (voxel " + num(v.voxelSize) + ")" +
                 (why.empty() ? "." : ". " + why);
    }
    // The remeshed targets loaded afresh as the document has them now (after a Remesh, its undo or its redo); each
    // keeps its own symmetry frame (the remeshed object is the same shape).
    void retarget(Document& d, const std::vector<ObjectId>& remeshed)
    {
        for (auto& t : m_targets)
            if (std::find(remeshed.begin(), remeshed.end(), t.id) != remeshed.end()) {
                t.detail = 0;  // the object's own, as it is now
                load(t, d);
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
        m_topoStroke = s.dynTopo && (m_strokeBrush == SculptBrush::SnakeHook || (s.dynTopoAll && topoBrush(m_strokeBrush)));
        // Card SCULPT-AI-H: Trim and Planar work against one plane for the whole stroke, that of the surface where it
        // began (Trim's a fifth of the radius under it at strength 50, less or more with the strength).
        m_strokePlane = false;
        if (m_strokeBrush == SculptBrush::Polish) {
            // Polish: the plane that fits the face where the stroke began, for the whole stroke.
            for (const auto& t : m_targets)
                if (sculptPolishPlane(t.net, {at.first}, s.radius, s.polishAngle, nullptr, m_planeAt, m_planeN)) {
                    m_strokePlane = true;
                    break;
                }
        } else if (m_strokeBrush == SculptBrush::Trim || m_strokeBrush == SculptBrush::Planar) {
            for (const auto& t : m_targets) {
                ON_3dPoint mid;
                ON_3dVector n;
                if (!sculptRegionPlane(t.net, at.first, s.radius, mid, n)) continue;
                const double in = m_strokeBrush == SculptBrush::Trim ? 0.2 * s.radius * std::clamp(s.strength, 0.0, kSculptMaxStrength) / 50.0 : 0.0;
                m_strokePlane = true;
                m_planeAt = at.first - n * (m_invertStroke ? -in : in);
                m_planeN = n;
                break;
            }
        }
        m_tip = m_lastCast = m_cursor = at.first;
        m_tipNormal = at.second;
        m_lastHit = at.first;
        m_depth.reset();
        if (ctx.cursorRay) {
            ON_3dVector dir = ctx.cursorRay->to - ctx.cursorRay->from;
            if (dir.Unitize()) m_depth = ON_Plane(at.first, dir);
        }
        for (auto& t : m_targets) {
            // Roadmap 15: a mesh whose faces stay keeps neither the mesh as it was nor every point's place (see `lazy`);
            // Move reads the places of the points it holds.
            t.lazy = t.net.kind == SculptNet::Kind::Mesh && t.meshes && !m_topoStroke;
            t.stroke = true;
            t.forgetBefore();
            t.strokeStart = t.lazy ? nullptr : t.current;
            if (t.lazy && m_strokeBrush != SculptBrush::Move) std::vector<ON_3dPoint>().swap(t.startP);
            else t.startP = t.net.P;
            t.startMask = t.net.mask;
            t.startS.clear(), t.startN.clear();
            if (m_strokeBrush == SculptBrush::Line) t.startS = t.net.S, t.startN = t.net.N;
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
        if (m_topoStroke && m_strokeBrush == SculptBrush::SnakeHook && s.falloff == SculptFalloff::Brush) s.falloff = SculptFalloff::Smooth;
        for (auto& t : m_targets) {
            // Each object's own copies (SymmetryFrame=Object mirrors about each one's own centre and axes).
            SculptDab first{c, drag, false};
            if (m_strokePlane) first.hasPlane = true, first.planeAt = m_planeAt, first.planeNormal = m_planeN;
            if (!t.startS.empty()) first.base = &t.startS, first.baseN = &t.startN;
            const auto copies = sculptSymmetric(first, s, ctx.cplane, t.symFrame);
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
                        // A Line stroke's start surface, for the new points: halfway between the two they were put between.
                        if (!t.startS.empty())
                            for (const auto& ab : r.parents) {
                                const size_t a = size_t(ab[0]), b = size_t(ab[1]);
                                if (a >= t.startS.size() || b >= t.startS.size()) {
                                    t.startS.clear(), t.startN.clear();
                                    break;
                                }
                                t.startS.push_back(0.5 * (t.startS[a] + t.startS[b]));
                                ON_3dVector n = t.startN[a] + t.startN[b];
                                if (!n.Unitize()) n = t.startN[a];
                                t.startN.push_back(n);
                            }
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
                if (t.net.kind == SculptNet::Kind::SubD) showFollowed(t, g);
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

    // A mesh with at most this many faces has all its edge lines made again at each move; a denser one, up to what the
    // views draw the edges of, those under the brush (the user, 2026-12-22: after a remesh the brush seemed to do nothing
    // until it was let go, the lines still where they were); a denser one still, when the stroke ends.
    static constexpr int kAllEdgesUpTo = 20000;
    static void showLiveEdges(Target& t, const std::shared_ptr<const ON_Geometry>& g, int faces)
    {
        if (!t.allWire || faces <= kAllEdgesUpTo || faces > kMeshWiresUpTo) return;
        t.liveEdges.update(t.net, t.movedNow);
        seedMeshWirePieces(g, t.liveEdges.pieces());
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
        if (m->m_F.Count() <= kAllEdgesUpTo) {
            const auto sets = sculptEdgeRunSets(t.net, std::cos(30.0 * ON_PI / 180.0));
            seedMeshWires(g, 0, wireOf(t.net, sets.outline));
            seedMeshWires(g, 1, wireOf(t.net, sets.creases));
            if (t.allWire) seedMeshWires(g, 2, t.allWire = wireOf(t.net, sets.all));
        } else {
            seedMeshWires(g, 0, wireOf(t.net, t.outlineRuns));
            seedMeshWires(g, 1, wireOf(t.net, t.edgeRuns));
            if (t.allWire) seedMeshWires(g, 2, t.allWire);
            showLiveEdges(t, g, m->m_F.Count());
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
        // What these vertices were before the stroke, noted the first time a move changes them (`last` still has it).
        if (t.lazy) {
            if (t.beforeSlot.size() != size_t(last->VertexCount())) t.forgetBefore(), t.beforeSlot.assign(size_t(last->VertexCount()), -1);
            const bool dbl = last->HasDoublePrecisionVertices(), normals = last->HasVertexNormals();
            for (int v : verts) {
                if (t.beforeSlot[size_t(v)] >= 0) continue;
                t.beforeSlot[size_t(v)] = int(t.beforeIndex.size());
                t.beforeIndex.push_back(v);
                if (dbl) t.before.push_back(last->Vertex(v));
                else t.before32.push_back(last->m_V[v]);
                if (normals) t.beforeN.push_back(last->m_N[v]);
            }
        }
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
                // Its box: the last mesh's (known) and this move's points (the moves before are in the last mesh's).
                if (auto* live = dynamic_cast<SculptLiveMesh*>(buf.get())) {
                    live->startFrom(last->BoundingBox());
                    for (int v : verts) live->grow(buf->Vertex(v));
                }
            }
        if (!buf) {
            // Roadmap 15, item 4: its box kept as it grows (SculptLiveMesh), not found again from every vertex.
            auto live = std::make_unique<SculptLiveMesh>(*last);
            sculptUpdateMesh(*live, t.net, verts, mask);
            for (int v : verts) live->grow(live->Vertex(v));
            buf = std::move(live);
        }
        // Card SCULPT-AI-P: what this move changed, for the views (the last eight moves kept).
        std::shared_ptr<const DisplayMesh::LiveChanges> changes;
        if (t.series) {
            t.live.emplace_back(t.frame, std::make_shared<const std::vector<int>>(verts));
            if (t.live.size() > 8) t.live.erase(t.live.begin());
            changes = std::make_shared<const DisplayMesh::LiveChanges>(t.live);
        }
        // The display mesh's points and normals are the move's mesh's (written below from `shownFrom`).
        const ON_Mesh* shownFrom = buf.get();
        std::shared_ptr<const ON_Geometry> g = t.meshes->wrap(std::move(buf), t.frame);
        // Its outline and creases from the runs (not worked out again from the mesh). Every edge: made again at each move
        // on a light mesh, so they stay on the surface (the user, 2026-11-18: on a coarse sphere the lines and the surface
        // drifted apart while sculpting); on a denser one those under the brush (showLiveEdges). Past what the views draw
        // the edges of in Shaded, they (wireframe views) stay as they were when the stroke began and are made again when
        // it ends.
        seedMeshWires(g, 0, wireOf(t.net, t.outlineRuns));
        seedMeshWires(g, 1, wireOf(t.net, t.edgeRuns));
        if (t.allWire && last->FaceCount() <= kAllEdgesUpTo) t.allWire = wireOf(t.net, t.allRuns);
        if (t.allWire) seedMeshWires(g, 2, t.allWire);
        showLiveEdges(t, g, last->FaceCount());
        if (t.series) {
            // The display mesh for this move: a buffer that came back, brought up to date with what changed since it was
            // shown; else the one Sculpt made when it took the mesh (the first move), else a copy of the one shown now;
            // these two with this move's changes written in. (Roadmap 15: no master copy beside them.)
            const size_t count = size_t(shownFrom->VertexCount());
            std::unique_ptr<DisplayMesh> shown;
            std::optional<std::vector<int>> since;
            const std::vector<int>* write = &verts;
            forgetGoneDisplayMeshes();  // the display mesh of the move before last comes back now, not after this one's
            if (auto back = t.displays->take())
                if (back->first->vertices.size() == count && (since = t.changedSince(back->second, count))) {
                    shown = std::move(back->first);
                    write = &*since;
                }
            if (!shown && t.display && t.display.use_count() == 1 && t.display->vertices.size() == count) {
                shown = std::make_unique<DisplayMesh>(std::move(*t.display));
            } else if (!shown) {
                if (t.shownNow && t.shownNow->vertices.size() == count) shown = std::make_unique<DisplayMesh>(*t.shownNow);
                else shown = std::make_unique<DisplayMesh>(displayOf(*shownFrom)), write = nullptr;
            }
            t.display.reset();
            if (write) {
                const bool normals = shownFrom->HasVertexNormals();
                for (int v : *write) {
                    shown->vertices[size_t(v)] = shownFrom->Vertex(v);
                    if (normals) shown->normals[size_t(v)] = ON_3dVector(shownFrom->m_N[v]);
                }
            }
            shown->liveSeries = t.series, shown->liveFrame = t.frame, shown->liveChanges = changes;
            std::shared_ptr<DisplayMesh> kept = t.displays->wrap(std::move(shown), t.frame);
            t.shownNow = kept;
            seedDisplayMesh(g, kept);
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
            // The stroke is over: the mesh left in the document finds its box from its vertices again (exactly).
            if (const auto* live = dynamic_cast<const SculptLiveMesh*>(t.current.get())) live->exact();
            if (t.topo && t.strokeStart) {
                // Its faces changed: the step keeps the whole mesh before (the geometry as the stroke began, exactly) and
                // after (made compact: points without faces left out).
                if (!any) d.beginUndo("Sculpt");
                any = true;
                sculptCompact(t.net);
                const auto made = sculptMeshFromNet(t.net, false, t.dbl);
                keepSculptLevels(*t.strokeStart, *made);  // card SCULPT-AI-F: they say that the faces changed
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
            if (t.touched.empty() || !t.stroke) continue;
            auto change = std::make_shared<SculptChange>();
            change->kind = t.net.kind;
            bool maskChanged = false;
            if (t.net.kind == SculptNet::Kind::Mesh) {
                // `lazy` (roadmap 15): no mesh kept from the stroke's start; what a vertex was is in the lists the moves
                // filled (a vertex no move changed is as it was), its mask the point's as the stroke began.
                const auto* before = ON_Mesh::Cast(t.strokeStart.get());
                const auto* after = ON_Mesh::Cast(t.current.get());
                if (!after) continue;
                if (!t.lazy && (!before || before->VertexCount() != after->VertexCount())) continue;
                if (t.lazy && (t.net.vertexPoint.size() != size_t(after->VertexCount()) || t.startMask.size() != t.net.P.size())) continue;
                // The touched points' vertices and those whose normals changed with them.
                std::vector<char> seen(size_t(after->VertexCount()), 0);
                std::vector<int> verts;
                for (int p : t.touched)
                    for (int k = t.net.faceStart[size_t(p)]; k < t.net.faceEnd[size_t(p)]; ++k)
                        for (int v : after->m_F[t.net.faceOf[size_t(k)]].vi)
                            if (!seen[size_t(v)]) seen[size_t(v)] = 1, verts.push_back(v);
                std::sort(verts.begin(), verts.end());
                const auto mb = t.lazy ? std::vector<float>() : sculptMask(*before);
                const auto ma = sculptMask(*after);
                const bool normals = (t.lazy || before->HasVertexNormals()) && after->HasVertexNormals();
                const bool dbl = (!t.lazy && before->HasDoublePrecisionVertices()) || after->HasDoublePrecisionVertices();
                for (int v : verts) {
                    change->index.push_back(v);
                    const int k = t.lazy && size_t(v) < t.beforeSlot.size() ? t.beforeSlot[size_t(v)] : -1;
                    if (t.lazy) {
                        if (dbl) change->before.push_back(k >= 0 ? t.before[size_t(k)] : after->Vertex(v)), change->after.push_back(after->Vertex(v));
                        else change->before32.push_back(k >= 0 ? t.before32[size_t(k)] : after->m_V[v]), change->after32.push_back(after->m_V[v]);
                        if (normals) change->normalBefore.push_back(k >= 0 ? t.beforeN[size_t(k)] : after->m_N[v]), change->normalAfter.push_back(after->m_N[v]);
                    } else {
                        if (dbl) change->before.push_back(before->Vertex(v)), change->after.push_back(after->Vertex(v));
                        else change->before32.push_back(before->m_V[v]), change->after32.push_back(after->m_V[v]);
                        if (normals) change->normalBefore.push_back(before->m_N[v]), change->normalAfter.push_back(after->m_N[v]);
                    }
                    const float b = t.lazy ? t.startMask[size_t(t.net.vertexPoint[size_t(v)])] : mb.empty() ? 0.f : mb[size_t(v)];
                    const float a = ma.empty() ? 0.f : ma[size_t(v)];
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
                seedMeshWirePieces(t.current, {});
            }
            t.touched.clear();
            t.strokeStart.reset();
        }
        // Nothing of the stroke is held on to the next one (a press that changed nothing used to leave the mesh held).
        for (auto& t : m_targets) {
            t.strokeStart.reset();
            t.stroke = false;
            t.forgetBefore();
            if (t.beforeIndex.capacity() > 4096) {  // a stroke over much of the mesh: its lists are not kept
                std::vector<int>().swap(t.beforeIndex);
                std::vector<ON_3dPoint>().swap(t.before);
                std::vector<ON_3fPoint>().swap(t.before32);
                std::vector<ON_3fVector>().swap(t.beforeN);
            }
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
            p.enterAfterOptions = m_enterComing = true;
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
        if (in.kind == Input::Kind::Text) {
            if (!option(in.text)) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            // Card SCULPT-AI-G: the objects named by Id=, nothing more to wait for (the last option typed with the name).
            if (!m_ids.empty() && !m_asking && !ctx.optionsWaiting && !m_enterComing) return apply(ctx);
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        return apply(ctx);
    }

private:
    Kind m_kind;
    double m_amount = 1;
    bool m_asking = false;
    bool m_enterComing = false;   // the selection was ready and options came with the name: Enter follows them
    std::vector<ObjectId> m_ids;  // Id=3 or Id=3,5: these objects, not the selected ones
    bool option(const std::string& text)
    {
        const auto [name, value] = splitOption(text);
        if (isOption(name, "Id") && !value.empty()) {
            std::vector<ObjectId> ids;
            std::istringstream parts(value);
            for (std::string part; std::getline(parts, part, ',');) {
                const auto v = parseNumber(part);
                if (!v || *v < 0) return false;
                ids.push_back(ObjectId(*v));
            }
            m_ids = ids;
            return !m_ids.empty();
        }
        if (m_kind != Kind::Cavity) return false;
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
        const auto ids = m_ids.empty() ? selectedSculptable(ctx.doc) : m_ids;
        if (ids.empty()) return cancelled("Nothing selected that can have a mask.");
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            if (!o || !o->geometry) return cancelled(std::string(name()) + ": no object with id " + std::to_string(id) + " (get_scene lists them). Nothing was changed.");
            if (!sculptNetOf(*o->geometry)) return cancelled(std::string(name()) + ": object " + std::to_string(id) + " is not a mesh, SubD, surface or polysurface. Nothing was changed.");
        }
        int n = 0;
        std::string now;  // card SCULPT-AI-G: what is masked on each afterwards
        for (ObjectId id : ids) {
            const Object* o = ctx.doc.find(id);
            if (!o || !o->geometry) continue;
            const ON_Geometry& g = *o->geometry;
            if (m_kind == Kind::Clear && !hasSculptMask(g)) continue;
            const std::vector<float> mask = m_kind == Kind::Clear ? std::vector<float>{} : m_kind == Kind::Invert ? invertedMask(g)
                                                                                                                 : sculptCavityMask(g, m_amount);
            auto out = withMask(g, mask);
            if (!out || !ctx.doc.replace(id, *out)) continue;
            ++n;
            if (m_kind == Kind::Clear) continue;
            if (const auto s = maskSurfaceOf(*out)) now += "\n  object " + std::to_string(id) + ": " + maskReportText(maskReport(*s, s->net.mask)) + ".";
        }
        const char* what = m_kind == Kind::Clear ? "cleared" : m_kind == Kind::Invert ? "inverted" : "made by cavity";
        return done(n ? "Mask " + std::string(what) + " on " + std::to_string(n) + (n == 1 ? " object." : " objects.") + now : "No mask to clear.");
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
        for (size_t k = 0; k < m_ids.size(); ++k) {
            const ObjectId id = m_ids[k];
            const Object* o = ctx.doc.find(id);
            if (!o || !o->geometry) continue;
            int added = 0;
            if (auto out = sculptSubdividePatch(*o->geometry, symmetricCentres(*at, s, ctx.cplane, m_frames[k]), s.radius, s.edgeLength, added, why)) {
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
        // The circle, and its copies across the symmetry planes (dashed), as in Sculpt.
        const auto copies = sculptSymmetric({*at, m_normal, false}, rememberedSculpt(), ctx.cplane, m_frames[m_hitObject]);
        for (size_t k = 0; k < copies.size(); ++k) {
            const ON_3dVector n = copies[k].drag;
            ON_3dVector from;
            from.PerpendicularTo(n);
            from.Unitize();
            (k == 0 ? pv.shapes : pv.guides).push_back(circleGuide(copies[k].centre, n, from, r));
        }
        pv.markers.push_back(*at);
        pv.readout = "radius " + lengthText(ctx.doc, r);
        return pv;
    }

private:
    std::vector<ObjectId> m_ids;
    std::vector<ON_Plane> m_frames;  // each object's own frame (SymmetryFrame=Object), as it was when taken
    mutable size_t m_hitObject = 0;  // the object under the cursor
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
        m_frames.clear();
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            m_frames.push_back(sculptObjectFrame(*o->geometry, o->frame));
        }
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
        if (const auto ok = symmetryOption(rememberedSculpt(), name, value)) return *ok;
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
        p.options = {{"Radius", num(s.radius)}, {"EdgeLength", s.edgeLength > 0 ? num(s.edgeLength) : "Auto"},
                     {"Symmetry", symmetryText(s)}, {"SymmetryFrame", frameName(s.symFrame)}};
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
            for (size_t k = 0; k < m_nets.size(); ++k)
                if (const auto h = sculptRayHit(m_nets[k].second, *ctx.cursorRay); h && h->t < best)
                    best = h->t, out = h->point, m_normal = h->normal, m_hitObject = k;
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
