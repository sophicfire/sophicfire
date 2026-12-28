// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// VoxelRemesh, RetopoDraw, ProjectToTarget, Polygroups, GroupsToCreases (docs/commands/remesh_retopo.md, batch 18);
// Retopo, staged (the same card, 修正 2026-11-17).
// QuadRemesh's new options (GuideCurves, DensityPaint, KeepPolygroups) are in RemeshNgonsCommands.cpp.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <thread>

#include "core/Command.h"
#include "core/Meshing.h"
#include "core/PointInput.h"
#include "core/Polygroups.h"
#include "core/ProjectToTarget.h"
#include "core/QuadRemesh.h"
#include "core/RetopoDraw.h"
#include "core/RetopoStaged.h"
#include "core/Sculpt.h"
#include "core/SubD.h"
#include "core/VoxelField.h"
#include "core/VoxelRemesh.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }
std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}
std::string count(long n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
std::pair<std::string, std::string> splitOption(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {lower(text), {}};
    return {lower(text.substr(0, eq)), lower(text.substr(eq + 1))};
}
bool is(const std::string& typed, const char* option) { return !typed.empty() && lower(option).rfind(typed, 0) == 0; }
std::optional<bool> yesNo(const std::string& v)
{
    if (v.empty()) return std::nullopt;
    if (is(v, "yes") || v == "true" || v == "1") return true;
    if (is(v, "no") || v == "false" || v == "0") return false;
    return std::nullopt;
}
std::vector<std::string> words(const std::string& s)
{
    std::vector<std::string> out;
    std::string w;
    for (char c : s) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!w.empty()) out.push_back(w), w.clear();
        } else w += c;
    }
    if (!w.empty()) out.push_back(w);
    return out;
}

bool hasSurface(const ON_Geometry& g)
{
    return ON_Mesh::Cast(&g) || ON_SubD::Cast(&g) || ON_Brep::Cast(&g) || ON_Extrusion::Cast(&g) || ON_Surface::Cast(&g);
}
bool meshOrSubD(const ON_Geometry& g) { return ON_Mesh::Cast(&g) || ON_SubD::Cast(&g); }
bool isCurve(const ON_Geometry& g) { return ON_Curve::Cast(&g) != nullptr; }

std::vector<ObjectId> selectedWhere(const CommandContext& ctx, bool (*ok)(const ON_Geometry&))
{
    std::vector<ObjectId> ids;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && o->geometry && ok(*o->geometry)) ids.push_back(id);
    return ids;
}

std::function<bool(double)> progressOf(const CommandContext& ctx, std::string what)
{
    if (!ctx.progress) return {};
    auto f = ctx.progress;
    return [f, what](double x) { return f(what, x); };
}
void progressDone(const CommandContext& ctx)
{
    if (ctx.progress) ctx.progress("", 1);
}
std::string secondsSince(std::chrono::steady_clock::time_point t0)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f s", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    return buf;
}

// The triangles of an object's surface in a tree (a mesh, a SubD's smooth surface, a surface meshed finely).
std::shared_ptr<TriangleTree> treeOf(const ON_Geometry& g)
{
    const ON_Mesh m = meshForRemesh(g);
    return std::make_shared<TriangleTree>(trianglesOfMeshes({&m}));
}

// The edges of faces as preview lines.
void addWire(Preview& pv, const std::vector<ON_3dPoint>& pts, const std::vector<std::vector<int>>& faces)
{
    std::set<std::pair<int, int>> seen;
    for (const auto& f : faces)
        for (size_t a = 0; a < f.size(); ++a) {
            int x = f[a], y = f[(a + 1) % f.size()];
            if (x > y) std::swap(x, y);
            if (seen.insert({x, y}).second) pv.shapes.push_back({pts[size_t(x)], pts[size_t(y)]});
        }
}

// ---------------------------------------------------------------- VoxelRemesh

VoxelRemeshSettings& rememberedVoxel()
{
    static VoxelRemeshSettings s;
    return s;
}

class VoxelRemeshCommand : public Command {
public:
    VoxelRemeshCommand() : m_s(rememberedVoxel()) {}
    ~VoxelRemeshCommand() override { stopWork(); }
    const char* name() const override { return "VoxelRemesh"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        for (const auto& w : words(args)) option(w);
        m_ids = selectedWhere(ctx, hasSurface);
        if (!m_ids.empty()) m_selected = true;
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_work) {
                stopWork();
                return cancelled("VoxelRemesh stopped.");
            }
            return cancelled();
        }
        if (m_work) return cont(prompt());
        if (in.kind == Input::Kind::Text) {
            if (!m_asking.empty()) {
                const std::string n = m_asking;
                m_asking.clear();
                option(n + "=" + in.text);
                return cont(prompt());
            }
            if (option(in.text)) return cont(prompt());
            return cont(prompt(), "Unknown option.");
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (!m_selected) {
            m_ids = selectedWhere(ctx, hasSurface);
            if (m_ids.empty()) return cancelled("Select meshes, SubD objects, surfaces or polysurfaces.");
            m_selected = true;
            return cont(prompt());
        }
        return run(ctx);
    }

    bool poll(std::string& message) override
    {
        if (!m_work) return false;
        const int tenth = int(m_work->fraction.load() * 10);
        if (tenth > m_reported && tenth < 10) {
            m_reported = tenth;
            message = "VoxelRemesh: " + std::to_string(tenth * 10) + "% (Esc stops)";
        }
        return false;
    }

    std::optional<Step> pollStep(CommandContext& ctx) override
    {
        if (!m_work || !m_work->finished.load()) return std::nullopt;
        if (m_work->thread.joinable()) m_work->thread.join();
        VoxelRemeshResult r = std::move(m_work->result);
        m_work.reset();
        return conclude(ctx, std::move(r));
    }

private:
    struct Work {
        std::thread thread;
        std::atomic<double> fraction{0};
        std::atomic<bool> stop{false}, finished{false};
        std::vector<ON_Mesh> meshes;
        VoxelRemeshResult result;
    };

    void stopWork()
    {
        if (!m_work) return;
        m_work->stop = true;
        if (m_work->thread.joinable()) m_work->thread.join();
        m_work.reset();
    }

    Prompt prompt() const
    {
        Prompt p;
        if (m_work) {
            p.text = "Remeshing in the background (Esc stops)";
            return p;
        }
        if (!m_selected) {
            p.text = "Meshes, SubD objects, surfaces or polysurfaces to remesh (overlapping ones merge). Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectMeshes | SelectSurfaces | SelectPolysurfaces | SelectSubD;
        } else if (!m_asking.empty()) {
            p.text = m_asking + " <" + (m_asking == "VoxelSize" ? number(m_s.voxelSize) : m_asking == "Smooth" ? std::to_string(m_s.smooth) : std::to_string(m_s.resolution)) + ">";
        } else {
            p.text = "Press Enter to remesh";
        }
        p.options = {{"Resolution", std::to_string(m_s.resolution)},
                     {"VoxelSize", m_s.voxelSize > 0 ? number(m_s.voxelSize) : "Auto"},
                     {"Smooth", std::to_string(m_s.smooth)},
                     {"KeepMask", m_s.keepMask ? "Yes" : "No"},
                     {"Output", m_s.outputSubD ? "SubD" : "Mesh"},
                     {"DeleteInput", m_s.deleteInput ? "Yes" : "No"}};
        return p;
    }

    bool option(const std::string& text)
    {
        const auto [n, v] = splitOption(text);
        if (n.empty()) return false;
        if (is(n, "resolution")) {
            if (v.empty()) m_asking = "Resolution";
            else if (auto x = parseNumber(v); x && *x >= 4) m_s.resolution = std::clamp(int(std::lround(*x)), 4, 2048), m_s.voxelSize = 0;
            return true;
        }
        if (is(n, "voxelsize")) {
            if (v.empty()) m_asking = "VoxelSize";
            else if (is(v, "auto")) m_s.voxelSize = 0;
            else if (auto x = parseNumber(v); x && *x >= 0) m_s.voxelSize = *x;
            return true;
        }
        if (is(n, "smooth")) {
            if (v.empty()) m_asking = "Smooth";
            else if (auto x = parseNumber(v); x && *x >= 0) m_s.smooth = std::clamp(int(std::lround(*x)), 0, 50);
            return true;
        }
        if (is(n, "keepmask")) {
            m_s.keepMask = yesNo(v).value_or(!m_s.keepMask);
            return true;
        }
        if (is(n, "output")) {
            if (v.empty()) m_s.outputSubD = !m_s.outputSubD;
            else m_s.outputSubD = is(v, "subd");
            return true;
        }
        if (is(n, "deleteinput")) {
            m_s.deleteInput = yesNo(v).value_or(!m_s.deleteInput);
            return true;
        }
        return false;
    }

    Step run(CommandContext& ctx)
    {
        rememberedVoxel() = m_s;
        m_t0 = std::chrono::steady_clock::now();
        std::vector<ON_Mesh> meshes;
        ON_BoundingBox box;
        for (ObjectId id : m_ids)
            if (const Object* o = ctx.doc.find(id)) {
                meshes.push_back(meshForRemesh(*o->geometry));
                box.Union(meshes.back().BoundingBox());
            }
        if (meshes.empty()) return cancelled("Nothing to remesh.");
        double voxels = 0;
        voxelRemeshStep(box, m_s, &voxels);
        // Big runs in the background while the window keeps going (only in the app: there is a progress window there).
        if (voxels > kVoxelRemeshBackground && ctx.progress) {
            m_work = std::make_unique<Work>();
            m_work->meshes = std::move(meshes);
            Work* w = m_work.get();
            const VoxelRemeshSettings s = m_s;
            w->thread = std::thread([w, s] {
                std::vector<const ON_Mesh*> ptrs;
                for (const auto& m : w->meshes) ptrs.push_back(&m);
                w->result = voxelRemesh(ptrs, s, [w](double f) {
                    w->fraction = f;
                    return !w->stop.load();
                });
                w->finished = true;
            });
            m_reported = 0;
            return cont(prompt(), "VoxelRemesh: about " + std::to_string(long(voxels / 1e6)) + " million voxels, in the background (Esc stops).");
        }
        std::vector<const ON_Mesh*> ptrs;
        for (const auto& m : meshes) ptrs.push_back(&m);
        VoxelRemeshResult r = voxelRemesh(ptrs, m_s, progressOf(ctx, "Voxel remeshing"));
        progressDone(ctx);
        return conclude(ctx, std::move(r));
    }

    Step conclude(CommandContext& ctx, VoxelRemeshResult r)
    {
        if (!r.ok) return cancelled(r.why.empty() ? "Nothing was remeshed." : r.why);
        int layer = -1;
        if (const Object* o = m_ids.empty() ? nullptr : ctx.doc.find(m_ids.front())) layer = o->layer;
        // KeepMask: the sculpt mask (docs/commands/sculpt.md) goes onto the result, each new point taking the nearest old
        // point's value.
        std::vector<const ON_Geometry*> sources;
        if (m_s.keepMask)
            for (ObjectId id : m_ids)
                if (const Object* o = ctx.doc.find(id)) sources.push_back(o->geometry.get());
        ObjectId made = 0;
        std::string what;
        bool masked = false;
        if (m_s.outputSubD) {
            // A SubD: the triangles laid out again as quads about four voxels across.
            QuadRemeshSettings q;
            const double area = meshFacesArea(r.mesh);
            q.targetQuads = int(std::clamp(area / (16 * r.voxel * r.voxel), 200.0, 20000.0));
            q.detectHardEdges = false;
            q.adaptiveSize = 0;
            const QuadRemeshResult qr = quadRemesh(r.mesh, q, progressOf(ctx, "Quad remeshing"));
            progressDone(ctx);
            if (!qr.ok) return cancelled(qr.why);
            std::string w;
            auto s = quadRemeshSubD(qr, &w);
            if (!s) return cancelled(w.empty() ? "The quads could not be made a SubD." : w);
            if (!sources.empty()) masked = transferSculptMask(sources, *s);
            made = ctx.doc.add(*s, layer);
            what = count(long(s->FaceCount()), "SubD face", "SubD faces");
        } else {
            if (!sources.empty()) masked = transferSculptMask(sources, r.mesh);
            made = ctx.doc.add(r.mesh, layer);
            what = count(r.mesh.m_F.Count(), "triangle", "triangles");
        }
        if (!made) return cancelled("The result could not be added.");
        if (m_s.deleteInput)
            for (ObjectId id : m_ids) ctx.doc.remove(id);
        ctx.doc.setSelection({made});
        char vs[64];
        std::snprintf(vs, sizeof vs, "%g", r.voxel);
        return done("VoxelRemesh: " + what + " (voxel " + vs + ", " + secondsSince(m_t0) + ")" + (masked ? ", mask kept" : "") + ".");
    }

    VoxelRemeshSettings m_s;
    std::vector<ObjectId> m_ids;
    bool m_selected = false;
    std::string m_asking;
    std::unique_ptr<Work> m_work;
    int m_reported = 0;
    std::chrono::steady_clock::time_point m_t0;
};

// ---------------------------------------------------------------- RetopoDraw

struct RetopoValues {
    int mode = 0;  // 0 Lines, 1 Strip, 2 Fill
    int segments = 8;
    double width = 0;  // 0: a twentieth of the reference's size
    bool symmetryX = false;
    bool outputSubD = true;
};
RetopoValues& rememberedRetopo()
{
    static RetopoValues v;
    return v;
}

// Each stroke (a line, a strip's lines, a fill's lines) is an undo step of its own: curves added to the document. Enter
// makes the faces of all the lines (those drawn here and the curves selected when it started) one SubD (or mesh).
class RetopoDrawCommand : public Command {
public:
    RetopoDrawCommand() : m_v(rememberedRetopo()) {}
    const char* name() const override { return "RetopoDraw"; }
    bool recordsUndo() const override { return false; }  // one step a stroke, and one for the result

    Step start(CommandContext& ctx, const std::string& args) override
    {
        for (const auto& w : words(args)) option(w);
        const auto refs = selectedWhere(ctx, hasSurface);
        m_lines = selectedWhere(ctx, isCurve);
        if (refs.size() == 1) return chooseReference(ctx, refs.front());
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled(m_strokes ? "RetopoDraw ended; the lines drawn stay." : "");
        if (in.kind == Input::Kind::Text) {
            if (!m_asking.empty()) {
                const std::string n = m_asking;
                m_asking.clear();
                option(n + "=" + in.text);
                return cont(prompt());
            }
            if (option(in.text)) {
                rebuild(ctx);
                return cont(prompt());
            }
            return cont(prompt(), "Unknown option.");
        }
        if (!m_ref) {
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            const auto refs = selectedWhere(ctx, hasSurface);
            if (refs.empty()) return cancelled("Select a mesh, SubD or surface to draw on.");
            return chooseReference(ctx, refs.front());
        }
        if (in.kind == Input::Kind::Drag) return drag(ctx, in);
        if (in.kind == Input::Kind::Enter) return finish(ctx);
        return cont(prompt());
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_stroke.size() >= 2) pv.guides.push_back(m_stroke);
        addWire(pv, m_net.pts, m_net.faces);
        pv.highlight = !pv.shapes.empty();
        for (const auto& h : m_net.holes) {
            PreviewPolyline loop;
            for (int v : h) loop.push_back(m_net.pts[size_t(v)]);
            if (!loop.empty()) loop.push_back(loop.front());
            pv.guides.push_back(loop);
        }
        if (m_v.symmetryX && m_ref) {
            const ON_BoundingBox b = m_ref->box();
            pv.guides.push_back({ON_3dPoint(0, b.m_min.y, b.Center().z), ON_3dPoint(0, b.m_max.y, b.Center().z)});
        }
        pv.markers = m_net.pts;
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (!m_ref) {
            p.text = "Object to draw on (mesh, SubD or surface). Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectMeshes | SelectSurfaces | SelectPolysurfaces | SelectSubD;
            return p;
        }
        if (!m_asking.empty()) {
            p.text = m_asking + " <" + (m_asking == "Width" ? number(width()) : std::to_string(m_v.segments)) + ">";
            return p;
        }
        static const char* modes[] = {"Lines", "Strip", "Fill"};
        p.text = m_v.mode == 0   ? "Drag lines on the object (crossing lines make faces). Press Enter to make the SubD"
                 : m_v.mode == 1 ? "Drag a stroke for a strip of quads. Press Enter to make the SubD"
                                 : "Click inside a hole (a cell of more than four sides) to fill it. Press Enter to make the SubD";
        p.brushDrag = true;
        p.options = {{"Mode", modes[std::clamp(m_v.mode, 0, 2)]},
                     {"Segments", std::to_string(m_v.segments)},
                     {"Width", number(width())},
                     {"SymmetryX", m_v.symmetryX ? "Yes" : "No"},
                     {"Output", m_v.outputSubD ? "SubD" : "Mesh"}};
        return p;
    }

    double width() const
    {
        if (m_v.width > 0) return m_v.width;
        return m_ref ? m_ref->box().Diagonal().Length() / 20 : 1;
    }
    double tol() const { return m_ref ? m_ref->box().Diagonal().Length() / 400 : 0.01; }

    bool option(const std::string& text)
    {
        const auto [n, v] = splitOption(text);
        if (n.empty()) return false;
        if (is(n, "mode")) {
            if (v.empty()) m_v.mode = (m_v.mode + 1) % 3;
            else m_v.mode = is(v, "strip") ? 1 : is(v, "fill") ? 2 : 0;
            return true;
        }
        if (is(n, "segments")) {
            if (v.empty()) m_asking = "Segments";
            else if (auto x = parseNumber(v); x && *x >= 1) m_v.segments = std::clamp(int(std::lround(*x)), 1, 500);
            return true;
        }
        if (is(n, "width")) {
            if (v.empty()) m_asking = "Width";
            else if (auto x = parseNumber(v); x && *x > 0) m_v.width = *x;
            return true;
        }
        if (is(n, "symmetryx")) {
            m_v.symmetryX = yesNo(v).value_or(!m_v.symmetryX);
            return true;
        }
        if (is(n, "output")) {
            if (v.empty()) m_v.outputSubD = !m_v.outputSubD;
            else m_v.outputSubD = !is(v, "mesh");
            return true;
        }
        return false;
    }

    Step chooseReference(CommandContext& ctx, ObjectId id)
    {
        const Object* o = ctx.doc.find(id);
        if (!o) return cancelled();
        m_refId = id;
        m_ref = treeOf(*o->geometry);
        if (m_ref->empty()) return cancelled("The object has no surface to draw on.");
        ctx.doc.clearSelection();
        rebuild(ctx);
        return cont(prompt());
    }

    // The lines as polylines on the reference (the curves drawn here that are still there, and the ones picked).
    std::vector<RetopoLine> lines(const CommandContext& ctx) const
    {
        std::vector<RetopoLine> out;
        for (ObjectId id : m_lines) {
            const Object* o = ctx.doc.find(id);
            const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (!c) continue;
            RetopoLine l;
            if (const auto* pl = ON_PolylineCurve::Cast(c)) {
                for (int i = 0; i < pl->m_pline.Count(); ++i) l.push_back(pl->m_pline[i]);
            } else {
                const ON_Interval d = c->Domain();
                for (int k = 0; k <= 200; ++k) l.push_back(c->PointAt(d.ParameterAt(k / 200.0)));
            }
            out.push_back(std::move(l));
        }
        return out;
    }
    void rebuild(const CommandContext& ctx)
    {
        if (m_ref) m_net = retopoNet(lines(ctx), *m_ref, tol(), m_v.symmetryX);
    }

    std::optional<ON_3dPoint> hit(const CommandContext& ctx) const
    {
        if (!ctx.cursorRay || !m_ref) return std::nullopt;
        const ON_Line r = *ctx.cursorRay;
        double t = 0;
        if (!m_ref->firstAlongLine(r.from, r.to - r.from, t)) return std::nullopt;
        return r.from + t * (r.to - r.from);
    }

    // Lines added to the document as one undo step.
    void addLines(CommandContext& ctx, const std::vector<RetopoLine>& ls)
    {
        Document& d = ctx.doc;
        d.beginUndo(name());
        for (const auto& l : ls) {
            if (l.size() < 2) continue;
            ON_Polyline pl;
            for (const auto& p : l) pl.Append(p);
            ON_PolylineCurve c(pl);
            if (ObjectId id = d.add(c)) m_lines.push_back(id);
        }
        d.endUndo();
        ++m_strokes;
    }

    Step drag(CommandContext& ctx, const Input& in)
    {
        const auto p = hit(ctx);
        if (in.part == 0) {
            m_stroke.clear();
            m_down = p.has_value();
        }
        if (!m_down) return cont(prompt());
        if (p && (m_stroke.empty() || m_stroke.back().DistanceTo(*p) > 0.5 * tol())) m_stroke.push_back(*p);
        if (in.part != 2) return cont(prompt());
        m_down = false;
        const RetopoLine stroke = m_stroke;
        m_stroke.clear();
        rebuild(ctx);
        std::string msg;
        if (m_v.mode == 2) {
            if (stroke.empty()) return cont(prompt());
            std::string why;
            const auto ls = retopoFill(m_net, stroke.front(), *m_ref, &why);
            if (ls.empty()) return cont(prompt(), why);
            addLines(ctx, ls);
            msg = "Filled.";
        } else {
            if (stroke.size() < 2) return cont(prompt());
            const RetopoLine pulled = retopoPull(stroke, *m_ref, 2 * tol());
            if (m_v.mode == 1) addLines(ctx, retopoStrip(pulled, *m_ref, m_v.segments, width()));
            else addLines(ctx, {pulled});
        }
        rebuild(ctx);
        msg += (msg.empty() ? "" : " ") + count(long(m_net.faces.size()), "face", "faces") + " so far";
        if (!m_net.holes.empty()) msg += ", " + count(long(m_net.holes.size()), "hole", "holes") + " to fill";
        return cont(prompt(), msg + ".");
    }

    Step finish(CommandContext& ctx)
    {
        rememberedRetopo() = m_v;
        rebuild(ctx);
        if (m_net.faces.empty()) return cancelled(m_strokes ? "No faces yet: lines must cross to enclose cells of three or four sides." : "");
        int layer = -1;
        if (const Object* o = ctx.doc.find(m_refId)) layer = o->layer;
        Document& d = ctx.doc;
        ObjectId made = 0;
        std::string why;
        d.beginUndo(name());
        if (m_v.outputSubD) {
            if (auto s = retopoSubD(m_net, &why)) made = d.add(*s, layer);
        } else {
            made = d.add(retopoMesh(m_net), layer);
        }
        if (made) d.setSelection({made});
        d.endUndo();
        if (!made) return cancelled(why.empty() ? "The faces could not be made." : why);
        return done("RetopoDraw: " + count(long(m_net.faces.size()), "face", "faces") + " on the object" +
                    (m_net.holes.empty() ? "." : "; " + count(long(m_net.holes.size()), "hole", "holes") + " left open."));
    }

    RetopoValues m_v;
    ObjectId m_refId = 0;
    std::shared_ptr<TriangleTree> m_ref;
    std::vector<ObjectId> m_lines;
    RetopoNet m_net;
    RetopoLine m_stroke;
    bool m_down = false;
    int m_strokes = 0;
    std::string m_asking;
};

// ---------------------------------------------------------------- ProjectToTarget

ProjectToTargetSettings& rememberedProject()
{
    static ProjectToTargetSettings s;
    return s;
}

class ProjectToTargetCommand : public Command {
public:
    ProjectToTargetCommand() : m_s(rememberedProject())
    {
        m_s.remesh = 0;  // Remesh starts from Auto at every run: a No left from an earlier run would bring the fans back
    }
    const char* name() const override { return "ProjectToTarget"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        for (const auto& w : words(args)) option(w);
        m_ids = selectedWhere(ctx, meshOrSubD);
        if (!m_ids.empty()) {
            m_stage = 1;
            ctx.doc.clearSelection();
            // Card FIT-D: Target= given with the name: run at once.
            if (!m_targets.empty() && !ctx.optionsWaiting) return finish(ctx);
        }
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return stopped(ctx, {});
        if (in.kind == Input::Kind::Text) {
            if (!m_asking.empty()) {
                const std::string n = m_asking;
                m_asking.clear();
                option(n + "=" + in.text);
                return cont(prompt());
            }
            for (const auto& w : words(in.text))
                if (!option(w)) return cont(prompt(), "Unknown option.");
            // Card FIT-D: the objects taken and Target= given (typed with the name: the last of them): run at once.
            if (m_stage == 1 && !m_targets.empty() && !ctx.optionsWaiting) return finish(ctx);
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (m_stage == 0) {
            m_ids = selectedWhere(ctx, meshOrSubD);
            if (m_ids.empty()) return cancelled("Select SubD objects or meshes to project.");
            m_stage = 1;
            ctx.doc.clearSelection();
            return cont(prompt());
        }
        return finish(ctx);
    }

private:
    // 2026-12-23 (the user: after "Nothing was projected." the same command typed again stopped at its first prompt):
    // a run that ends without projecting leaves the objects it was given selected again, as they were when it began
    // (it takes the selection off them to ask for the target).
    Step stopped(CommandContext& ctx, const std::string& why)
    {
        if (m_stage == 1 && !m_ids.empty()) ctx.doc.setSelection(m_ids);
        return why.empty() ? cancelled() : cancelled(why);
    }

    // The targets: Target= ids, else the selected objects, else (card FIT-D) the model's references (locked, maybe
    // hidden: they cannot be selected).
    Step finish(CommandContext& ctx)
    {
        std::vector<ObjectId> targets;
        std::string said;
        for (ObjectId id : m_targets) {
            const Object* o = ctx.doc.find(id);
            if (!o || !o->geometry || !hasSurface(*o->geometry)) return stopped(ctx, "Target " + std::to_string(id) + " is not a mesh, SubD or surface.");
            if (std::find(m_ids.begin(), m_ids.end(), id) == m_ids.end()) targets.push_back(id);
        }
        if (targets.empty())
            for (ObjectId id : selectedWhere(ctx, hasSurface))
                if (std::find(m_ids.begin(), m_ids.end(), id) == m_ids.end()) targets.push_back(id);
        if (targets.empty()) {
            for (const Object& o : ctx.doc.objects())
                if (o.reference && o.geometry && hasSurface(*o.geometry) && std::find(m_ids.begin(), m_ids.end(), o.id) == m_ids.end())
                    targets.push_back(o.id);
            if (!targets.empty()) said = " onto the model's reference" + std::string(targets.size() == 1 ? "" : "s");
        }
        if (targets.empty())
            return stopped(ctx, "Select the object to project onto (or give Target=5, a list Target=5,6; a reference is taken when none is selected).");
        return run(ctx, targets, said);
    }

    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking + " <" + (m_asking == "Smooth" ? number(m_s.smooth) : m_asking == "Fair" ? number(m_s.fair) : std::to_string(m_s.iterations)) + ">";
            return p;
        }
        p.selectObjects = true;
        if (m_stage == 0) {
            p.text = "SubD objects or meshes to project. Press Enter when done";
            p.selectKinds = SelectMeshes | SelectSubD;
        } else {
            p.text = "Object to project onto (mesh, SubD or surface; Enter with none: Target= or the references). Press Enter when done";
            p.selectKinds = SelectMeshes | SelectSubD | SelectSurfaces | SelectPolysurfaces;
        }
        std::string targets, hold;
        for (ObjectId id : m_targets) targets += (targets.empty() ? "" : ",") + std::to_string(id);
        for (ObjectId id : m_hold) hold += (hold.empty() ? "" : ",") + std::to_string(id);
        p.options = {{"Iterations", std::to_string(m_s.iterations)},
                     {"Smooth", number(m_s.smooth)},
                     {"Direction", m_s.alongNormal ? "Normal" : "ClosestPoint"},
                     {"Remesh", m_s.remesh > 0 ? "Yes" : m_s.remesh < 0 ? "No" : "Auto"},
                     {"Fair", number(m_s.fair)},
                     {"KeepCreases", m_s.keepCreases ? "Yes" : "No"},
                     {"KeepMirror", m_s.keepMirrorPlane ? "Yes" : "No"},
                     {"Target", targets.empty() ? "Pick" : targets},
                     {"Hold", hold.empty() ? "None" : hold}};
        return p;
    }

    static std::vector<ObjectId> idList(const std::string& v)
    {
        std::vector<ObjectId> out;
        std::string t = v;
        for (char& c : t)
            if (c == ',' || c == ';' || c == '[' || c == ']') c = ' ';
        for (const auto& w : words(t))
            if (auto x = parseNumber(w); x && *x >= 1) out.push_back(ObjectId(std::llround(*x)));
        return out;
    }

    bool option(const std::string& text)
    {
        const bool ok = setOption(text);
        // Card FIT-D: remembered as soon as typed, so a run cancelled at Enter (no target) keeps them for the next.
        if (ok) {
            ProjectToTargetSettings keep = m_s;
            keep.keepOn.clear();
            rememberedProject() = keep;
        }
        return ok;
    }
    bool setOption(const std::string& text)
    {
        const auto [n, v] = splitOption(text);
        if (n.empty()) return false;
        if (is(n, "iterations")) {
            if (v.empty()) m_asking = "Iterations";
            else if (auto x = parseNumber(v); x && *x >= 1) m_s.iterations = std::clamp(int(std::lround(*x)), 1, 5);
            return true;
        }
        if (is(n, "smooth")) {
            if (v.empty()) m_asking = "Smooth";
            else if (auto x = parseNumber(v); x && *x >= 0) m_s.smooth = std::clamp(*x, 0.0, 1.0);
            return true;
        }
        if (n.size() >= 2 && is(n, "fair")) {
            if (v.empty()) m_asking = "Fair";
            else if (auto x = parseNumber(v); x && *x >= 0) m_s.fair = std::clamp(*x, 0.0, 1.0);
            return true;
        }
        if (n.size() >= 5 && is(n, "keepcreases")) {
            const auto y = yesNo(v);
            m_s.keepCreases = y ? *y : !m_s.keepCreases;
            return true;
        }
        if (n.size() >= 5 && is(n, "keepmirror")) {
            const auto y = yesNo(v);
            m_s.keepMirrorPlane = y ? *y : !m_s.keepMirrorPlane;
            return true;
        }
        if (n.size() >= 2 && (is(n, "target") || is(n, "targets"))) {
            m_targets = (v == "pick" || v == "none") ? std::vector<ObjectId>{} : idList(v);
            return true;
        }
        if (n.size() >= 2 && (is(n, "hold") || n == "keepon")) {
            m_hold = v == "none" ? std::vector<ObjectId>{} : idList(v);
            return true;
        }
        if (is(n, "direction")) {
            if (v.empty()) m_s.alongNormal = !m_s.alongNormal;
            else m_s.alongNormal = is(v, "normal");
            return true;
        }
        if (n.size() >= 3 && is(n, "remesh")) {
            if (v.empty()) m_s.remesh = m_s.remesh == 0 ? 1 : m_s.remesh > 0 ? -1 : 0;
            else if (const auto y = yesNo(v)) m_s.remesh = *y ? 1 : -1;
            else m_s.remesh = 0;
            return true;
        }
        return false;
    }

    Step run(CommandContext& ctx, const std::vector<ObjectId>& targets, const std::string& said)
    {
        {
            ProjectToTargetSettings keep = m_s;
            keep.keepOn.clear();
            rememberedProject() = keep;
        }
        // Card FIT-D: several targets: their triangles in one tree (the nearest of them all is taken).
        std::vector<ON_Mesh> meshes;
        meshes.reserve(targets.size());
        for (ObjectId id : targets)
            if (const Object* t = ctx.doc.find(id); t && t->geometry) meshes.push_back(meshForRemesh(*t->geometry));
        std::vector<const ON_Mesh*> mp;
        for (const auto& m : meshes) mp.push_back(&m);
        const auto tree = std::make_shared<TriangleTree>(trianglesOfMeshes(mp));
        if (tree->empty()) return stopped(ctx, "The target has no surface.");
        // Card FIT-B: Hold= curves (feature lines a loop was snapped onto): points on them stay on them.
        ProjectToTargetSettings settings = m_s;
        for (ObjectId id : m_hold) {
            const Object* o = ctx.doc.find(id);
            const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (!c) return stopped(ctx, "Hold " + std::to_string(id) + " is not a curve (Hold= takes the curves loops were snapped onto).");
            std::vector<ON_3dPoint> line;
            const ON_Interval d = c->Domain();
            for (int k = 0; k <= 400; ++k) line.push_back(c->PointAt(d.ParameterAt(k / 400.0)));
            settings.keepOn.push_back(std::move(line));
        }
        const auto t0 = std::chrono::steady_clock::now();
        int changed = 0;
        std::string why, kept;
        bool startedFar = false;  // a mesh was let down from far: the answer ends with what is better done (see below)
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            if (const auto* s = ON_SubD::Cast(o->geometry.get())) {
                std::string w;
                ProjectToTargetReport rep;
                auto r = projectSubDToTarget(*s, *tree, settings, &w, progressOf(ctx, "Projecting"), &rep);
                progressDone(ctx);
                if (!r) {
                    if (why.empty()) why = w;
                    if (w == "Cancelled.") break;
                    continue;
                }
                if (ctx.doc.replace(id, *r)) {
                    ++changed;
                    kept += " SubD " + std::to_string(id) + ": creased edges " + std::to_string(rep.creasesBefore) + " before, " +
                            std::to_string(rep.creasesAfter) + " after" + (settings.iterations > 1 ? " (each subdivision doubles them)" : "") + "; " +
                            std::to_string(rep.fixedPoints) + " control points held" +
                            (settings.keepCreases || !settings.keepOn.empty() ? std::string(" (on creases or Hold lines)") : std::string()) +
                            (!settings.keepCreases && rep.creasesBefore > 0 ? std::string(" (KeepCreases=No, remembered from an earlier run: creases not held)")
                                                                           : std::string()) +
                            (rep.mirrorPlanes.empty() ? std::string() : "; " + std::to_string(rep.mirrorPoints) + " open-edge points kept on " + rep.mirrorPlanes) +
                            ".";
                }
            } else if (const auto* m = ON_Mesh::Cast(o->geometry.get())) {
                ProjectMeshReport rep;
                ON_Mesh r = projectMeshToTarget(*m, *tree, settings, progressOf(ctx, "Projecting"), &rep);
                progressDone(ctx);
                if (r.m_F.Count() == 0) {
                    why = "Cancelled.";
                    break;
                }
                if (!ctx.doc.replace(id, r)) {
                    // What comes back from the projection has no face without area any more; should the mesh still not
                    // be one the model takes, say which object and what is wrong with it (it used to end as "Nothing was
                    // projected." with no reason).
                    ON_wString text;
                    ON_TextLog log(text);
                    r.IsValid(&log);
                    ON_String utf8(text);
                    std::string reason(utf8.Array() ? utf8.Array() : "");
                    while (!reason.empty() && (reason.back() == '\n' || reason.back() == ' ')) reason.pop_back();
                    if (const size_t nl = reason.find('\n'); nl != std::string::npos) reason.resize(nl);
                    if (why.empty())
                        why = "Mesh " + std::to_string(id) + " could not be kept as projected" + (reason.empty() ? std::string(".") : ": " + reason) +
                              " It is as it was.";
                    continue;
                }
                ++changed;
                const std::string name = " Mesh " + std::to_string(id) + ": ";
                if (rep.far) {
                    startedFar = true;
                    kept += name + "it started far from the target (95 of 100 of its points more than " + number(rep.startedOff) + " away, its edges " +
                            number(rep.edge) + " long), so it was let down onto it in " + std::to_string(rep.steps) + " steps" +
                            (rep.remeshed ? " and made of even triangles again on the way (Remesh=Auto; Remesh=No keeps its faces and only moves its points): " +
                                                count(rep.faces, "face", "faces") + ", " + std::to_string(rep.facesIn) + " before"
                                          : std::string(", every face kept")) +
                            "; " + std::to_string(rep.longAfter) + " of them more than six times as long as wide (" + std::to_string(rep.longBefore) + " before).";
                } else if (rep.remeshed)
                    kept += name + "made of even triangles again on the target (Remesh=Yes): " + count(rep.faces, "face", "faces") + ", " +
                            std::to_string(rep.facesIn) + " before.";
                else if (rep.longAfter > rep.longBefore + rep.faces / 200)
                    kept += name + std::to_string(rep.longAfter) + " of its " + std::to_string(rep.faces) + " faces came out more than six times as long as wide (" +
                            std::to_string(rep.longBefore) + " before): it has too few points where the target needs them. Remesh=Yes makes it of even triangles again on the target.";
                if (!rep.spans.empty()) {
                    // 2026-12-27: skins over the target's openings (ProjectMeshReport::spans): where, how wide, what to do.
                    std::string where;
                    for (size_t i = 0; i < rep.spans.size() && i < 12; ++i)
                        where += (i ? "; " : "") + number(rep.spans[i].centre.x) + "," + number(rep.spans[i].centre.y) + "," + number(rep.spans[i].centre.z) +
                                 " about " + number(rep.spans[i].across) + " across";
                    if (rep.spans.size() > 12) where += "; and " + std::to_string(rep.spans.size() - 12) + " smaller";
                    kept += name + "the target has " + count(long(rep.spans.size()), "opening", "openings") + " (a hole through it or a deep hollow) that the mesh has a skin over: " +
                            where + ". Moving points cannot open a hole" +
                            (rep.held > 0 ? ", so the skin was left where it was there (" + count(long(rep.held), "point", "points") + " not projected) instead of being pulled across the opening"
                                          : ", and the faces there are pulled across the opening") +
                            ". Open the mesh at each (a ball there, MeshBooleanDifference), then project again.";
                }
                if (rep.collapsed > 0)
                    kept += name + count(rep.collapsed, "face", "faces") + " that came out without area " + (rep.collapsed == 1 ? "was" : "were") +
                            " taken out (their points landed on one place).";
            }
        }
        if (!changed) return stopped(ctx, why.empty() ? "Nothing was projected." : why);
        ctx.doc.setSelection(m_ids);
        std::string onto;
        for (ObjectId id : targets) onto += (onto.empty() ? "" : ", ") + std::to_string(id);
        // 2026-12-24 (the user: a ball projected straight onto a reference is not the way; the big form first, and
        // projected once it is near): a mesh that started far is still let down, and the answer says what is better.
        if (startedFar)
            kept += " A mesh is better brought near its target first (the big form: Sculpt's large brushes, or scaled to the target's size) and "
                    "projected then: started far it only takes the target's form, and faces can come out stretched or folded where the target turns sharply.";
        return done("Projected " + count(changed, "object", "objects") + said + " (target " + onto + ", " + secondsSince(t0) + ")." + kept +
                    (why.empty() || why == "Cancelled." ? std::string() : " " + why));
    }

    ProjectToTargetSettings m_s;
    std::vector<ObjectId> m_ids, m_targets, m_hold;
    int m_stage = 0;
    std::string m_asking;
};

// ---------------------------------------------------------------- Polygroups

struct PolygroupValues {
    int by = 0;  // 0 Angle, 1 Connectivity, 2 Selection, 3 Mask, 4 Clear
    double angle = 30;
};
PolygroupValues& rememberedPolygroups()
{
    static PolygroupValues v;
    return v;
}

class PolygroupsCommand : public Command {
public:
    PolygroupsCommand() : m_v(rememberedPolygroups()) {}
    const char* name() const override { return "Polygroups"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        for (const auto& w : words(args)) option(w);
        m_ids = selectedWhere(ctx, meshOrSubD);
        // SubD faces picked on their own: their objects.
        for (const SubDPart& part : ctx.doc.subdParts())
            if (part.kind == SubDPartFace && std::find(m_ids.begin(), m_ids.end(), part.id) == m_ids.end()) m_ids.push_back(part.id);
        if (!m_ids.empty()) m_selected = true;
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            if (!m_asking.empty()) {
                m_asking.clear();
                option("Angle=" + in.text);
                return cont(prompt());
            }
            if (option(in.text)) return cont(prompt());
            return cont(prompt(), "Unknown option.");
        }
        if ((in.kind == Input::Kind::Face || in.kind == Input::Kind::Faces) && m_selected && m_v.by == 2) {
            if (in.kind == Input::Kind::Face) m_faces[in.object].insert(in.part);
            for (const auto& [id, f] : in.parts) m_faces[id].insert(f);
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (!m_selected) {
            m_ids = selectedWhere(ctx, meshOrSubD);
            if (m_ids.empty()) return cancelled("Select meshes or SubD objects.");
            m_selected = true;
            return cont(prompt());
        }
        return apply(ctx);
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        // Mesh faces picked for a group, outlined.
        for (const auto& [id, fs] : m_faces) {
            const Object* o = ctx.doc.find(id);
            const auto* m = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
            if (!m) continue;
            for (int f : fs) {
                if (f < 0 || f >= m->m_F.Count()) continue;
                const ON_MeshFace& F = m->m_F[f];
                PreviewPolyline l;
                for (int k = 0; k < (F.IsQuad() ? 4 : 3); ++k) l.push_back(m->Vertex(F.vi[k]));
                l.push_back(l.front());
                pv.shapes.push_back(l);
            }
        }
        pv.highlight = !pv.shapes.empty();
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (!m_selected) {
            p.text = "Meshes or SubD objects to group. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectMeshes | SelectSubD;
        } else if (!m_asking.empty()) {
            p.text = "Angle <" + number(m_v.angle) + ">";
            return p;
        } else if (m_v.by == 2) {
            p.text = "Pick the faces of the new group (SubD faces picked before the command count). Press Enter when done";
            p.pickFaces = true;
            p.pickMeshFaces = true;
        } else {
            p.text = "Press Enter to group";
        }
        static const char* by[] = {"Angle", "Connectivity", "Selection", "Mask", "Clear"};
        p.options = {{"By", by[std::clamp(m_v.by, 0, 4)]}, {"Angle", number(m_v.angle)}};
        return p;
    }

    bool option(const std::string& text)
    {
        const auto [n, v] = splitOption(text);
        if (n.empty()) return false;
        if (is(n, "by")) {
            if (v.empty()) m_v.by = (m_v.by + 1) % 5;
            else m_v.by = is(v, "connectivity") ? 1 : is(v, "selection") ? 2 : is(v, "mask") ? 3 : is(v, "clear") ? 4 : 0;
            return true;
        }
        if (is(n, "angle")) {
            if (v.empty()) m_asking = "Angle";
            else if (auto x = parseNumber(v); x && *x >= 0) m_v.angle = std::clamp(*x, 0.0, 180.0);
            return true;
        }
        return false;
    }

    Step apply(CommandContext& ctx)
    {
        rememberedPolygroups() = m_v;
        if (m_v.by == 3) return cancelled("Nothing is masked on these objects (masks come with the sculpt brushes).");
        int changed = 0;
        long groups = 0;
        std::map<std::uint64_t, std::set<unsigned>> subdFaces;
        for (const SubDPart& part : ctx.doc.subdParts())
            if (part.kind == SubDPartFace) subdFaces[part.id].insert(part.comp);
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            if (const auto* m0 = ON_Mesh::Cast(o->geometry.get())) {
                ON_Mesh m(*m0);
                std::vector<int> g;
                if (m_v.by == 0) g = meshGroupsByAngle(m, m_v.angle);
                else if (m_v.by == 1) g = meshGroupsByConnection(m);
                else if (m_v.by == 2) {
                    auto it = m_faces.find(id);
                    if (it == m_faces.end()) continue;
                    g = meshPolygroups(m);
                    if (g.empty()) g.assign(size_t(m.m_F.Count()), 0);
                    const int next = *std::max_element(g.begin(), g.end()) + 1;
                    for (int f : it->second)
                        if (f >= 0 && f < m.m_F.Count()) g[size_t(f)] = next;
                    renumberPolygroups(g);
                }
                setMeshPolygroups(m, g);
                if (ctx.doc.replace(id, m)) ++changed, groups += polygroupCount(g);
            } else if (const auto* s0 = ON_SubD::Cast(o->geometry.get())) {
                ON_SubD s(*s0);
                std::map<unsigned, int> g;
                if (m_v.by == 0) g = subdGroupsByAngle(s, m_v.angle);
                else if (m_v.by == 1) g = subdGroupsByConnection(s);
                else if (m_v.by == 2) {
                    auto it = subdFaces.find(id);
                    if (it == subdFaces.end()) continue;
                    g = subdPolygroups(s);
                    ON_SubDFaceIterator fit(s);
                    int next = 0;
                    for (const auto& [f, k] : g) next = std::max(next, k + 1);
                    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) {
                        if (!g.count(f->m_id)) g[f->m_id] = 0;
                        if (it->second.count(f->m_id)) g[f->m_id] = next;
                    }
                    std::vector<unsigned> keys;
                    std::vector<int> vals;
                    for (const auto& [f, k] : g) keys.push_back(f), vals.push_back(k);
                    renumberPolygroups(vals);
                    for (size_t i = 0; i < keys.size(); ++i) g[keys[i]] = vals[i];
                }
                setSubDPolygroups(s, g);
                std::set<int> distinct;
                for (const auto& [f, k] : g) distinct.insert(k);
                if (ctx.doc.replace(id, s)) ++changed, groups += long(distinct.size());
            }
        }
        if (!changed) return cancelled(m_v.by == 2 ? "No faces were picked." : "Nothing was grouped.");
        if (m_v.by == 4) return done("Polygroups cleared on " + count(changed, "object", "objects") + ".");
        return done("Polygroups: " + count(groups, "group", "groups") + " on " + count(changed, "object", "objects") + ".");
    }

    PolygroupValues m_v;
    std::vector<ObjectId> m_ids;
    bool m_selected = false;
    std::string m_asking;
    std::map<std::uint64_t, std::set<int>> m_faces;  // mesh faces picked (By=Selection)
};

// ---------------------------------------------------------------- GroupsToCreases

class GroupsToCreasesCommand : public Command {
public:
    const char* name() const override { return "GroupsToCreases"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_ids = selectedWhere(ctx, [](const ON_Geometry& g) { return ON_SubD::Cast(&g) != nullptr; });
        if (!m_ids.empty()) return apply(ctx);
        Prompt p;
        p.text = "SubD objects whose polygroup borders become creases. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectSubD;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return cont(Prompt{"SubD objects whose polygroup borders become creases. Press Enter when done", {}, true, SelectSubD});
        m_ids = selectedWhere(ctx, [](const ON_Geometry& g) { return ON_SubD::Cast(&g) != nullptr; });
        if (m_ids.empty()) return cancelled("Select SubD objects with polygroups.");
        return apply(ctx);
    }

private:
    Step apply(CommandContext& ctx)
    {
        int edges = 0, objects = 0;
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            const auto* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
            if (!s) continue;
            int n = 0;
            auto r = subdGroupsToCreases(*s, &n);
            if (!r || n == 0) continue;
            if (ctx.doc.replace(id, *r)) edges += n, ++objects;
        }
        if (!objects) return cancelled("No polygroup borders to crease (run Polygroups first).");
        return done("Creased " + count(edges, "edge", "edges") + " on " + count(objects, "SubD", "SubD objects") + ".");
    }
    std::vector<ObjectId> m_ids;
};

// ---------------------------------------------------------------- Retopo (staged; the user, 2026-11-17)

RetopoStagedSettings& rememberedStaged()
{
    static RetopoStagedSettings s;
    return s;
}

// Retopology in levels. First the target's groups (its own, or made by Kind) and the density the cage will follow are shown
// on it (Show=Groups|Density), so one sees why the loops will run where they run; Enter (or Build) makes the coarse cage,
// level 0, and each NextLevel subdivides and fits again, Back steps down (from level 0 back to the groups), Enter or
// Done keeps the level shown as a SubD (or mesh). Levels made are kept while the command runs.
class RetopoCommand : public Command {
public:
    RetopoCommand() : m_s(rememberedStaged()) {}
    const char* name() const override { return "Retopo"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        for (const auto& w : words(args)) option(ctx, w);
        const auto refs = selectedWhere(ctx, hasSurface);
        if (refs.size() == 1) return choose(ctx, refs.front());
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled(m_prepared ? "Retopo cancelled; nothing was added." : "");
        if (in.kind == Input::Kind::Text) {
            if (!m_asking.empty()) {
                const std::string n = m_asking;
                m_asking.clear();
                std::string msg;
                if (!option(ctx, n + "=" + in.text, &msg)) return cont(prompt(), "Unknown option.");
                return cont(prompt(), msg);
            }
            const auto [n, v] = splitOption(in.text);
            if (m_r.started() && is(n, "done") && n.size() >= 2) return finish(ctx);
            std::string msg;
            if (option(ctx, in.text, &msg)) return cont(prompt(), msg);
            return cont(prompt(), "Unknown option.");
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (!m_prepared) {
            const auto refs = selectedWhere(ctx, hasSurface);
            if (refs.empty()) return cancelled("Select a mesh, SubD or surface to retopologize.");
            return choose(ctx, refs.front());
        }
        if (!m_r.started()) {
            std::string msg;
            build(ctx, &msg);
            return cont(prompt(), msg);
        }
        return finish(ctx);
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        if (!m_prepared) return pv;
        if (m_target) pv.quiet.push_back(m_target);
        if (!m_r.started()) {
            // The groups or the density, in colours on the target; the group borders as lines.
            for (const auto& [c, m] : m_pieces) pv.meshes.push_back({m, c});
            if (!m_showDensity)
                for (const auto& line : m_prep.borders) pv.guides.push_back(line);
            return pv;
        }
        std::vector<ON_3dPoint> pts;
        std::vector<std::vector<int>> faces;
        for (int i = 0; i < m_wire.m_V.Count(); ++i) pts.push_back(m_wire.Vertex(i));
        for (int f = 0; f < m_wire.m_F.Count(); ++f) {
            const ON_MeshFace& F = m_wire.m_F[f];
            if (F.IsQuad()) faces.push_back({F.vi[0], F.vi[1], F.vi[2], F.vi[3]});
            else faces.push_back({F.vi[0], F.vi[1], F.vi[2]});
        }
        addWire(pv, pts, faces);
        pv.highlight = true;
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking + " <" +
                     (m_asking == "TargetQuads" ? std::to_string(m_s.targetQuads)
                      : m_asking == "Levels"    ? std::to_string(m_s.levels)
                                                : number(m_s.smooth)) +
                     ">";
            return p;
        }
        if (!m_prepared) {
            p.text = "Object to retopologize (mesh, SubD or surface). Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectMeshes | SelectSurfaces | SelectPolysurfaces | SelectSubD;
        } else if (!m_r.started()) {
            const int groups = polygroupCount(m_prep.groups);
            p.text = std::string(m_showDensity ? "Density shown (red: smaller quads, blue: larger)" : "Groups shown") + ": " +
                     (m_prep.ownGroups ? "the object's own groups" : groups > 1 ? count(groups, "group", "groups") : "one group") +
                     ". Press Enter to build the base cage";
            p.options.push_back({"Build", ""});
            p.options.push_back({"Show", m_showDensity ? "Density" : "Groups"});
            p.options.push_back({"Kind", retopoKindName(m_s.kind)});
            p.options.push_back({"AutoGroups", m_s.autoGroups ? "Yes" : "No"});
        } else {
            const int l = m_r.level();
            p.text = "Level " + std::to_string(l) + " of " + std::to_string(m_r.maxLevel()) + ": " +
                     count(long(m_r.current() ? m_r.current()->FaceCount() : 0), "quad", "quads") +
                     (l < m_r.maxLevel() ? ". NextLevel refines it" : "") + ", Back steps down. Press Enter to keep this level";
            if (l < m_r.maxLevel()) p.options.push_back({"NextLevel", ""});
            p.options.push_back({"Back", ""});
            p.options.push_back({"Done", ""});
            p.options.push_back({"Kind", retopoKindName(m_s.kind)});
        }
        p.options.push_back({"TargetQuads", std::to_string(m_s.targetQuads)});
        p.options.push_back({"Levels", std::to_string(m_s.levels)});
        p.options.push_back({"KeepPolygroups", m_s.keepPolygroups ? "Yes" : "No"});
        p.options.push_back({"Smooth", number(m_s.smooth)});
        p.options.push_back({"Output", m_outputSubD ? "SubD" : "Mesh"});
        return p;
    }

    bool option(CommandContext& ctx, const std::string& text, std::string* msg = nullptr)
    {
        const auto [n, v] = splitOption(text);
        if (n.empty()) return false;
        if (is(n, "build") && n.size() >= 2) {
            if (m_prepared && !m_r.started()) build(ctx, msg);
            return true;
        }
        if (is(n, "nextlevel") && n.size() >= 2) {
            if (!m_r.started()) return true;
            std::string why;
            const auto t0 = std::chrono::steady_clock::now();
            const bool ok = m_r.next(&why, progressOf(ctx, "Retopo: fitting level " + std::to_string(m_r.level() + 1)));
            progressDone(ctx);
            refresh();
            if (msg) *msg = ok ? describe() + " (" + secondsSince(t0) + ")." : why;
            return true;
        }
        if (is(n, "back") && n.size() >= 2) {
            if (m_r.started() && m_r.back()) {
                refresh();
                if (msg) *msg = describe() + ".";
            } else if (m_r.started()) {
                // From the base cage back to the groups and the density.
                m_r = StagedRetopo();
                if (msg) *msg = "Back to the groups and the density.";
            }
            return true;
        }
        if (is(n, "show")) {
            if (v.empty()) m_showDensity = !m_showDensity;
            else m_showDensity = is(v, "density");
            showPieces();
            return true;
        }
        if (is(n, "kind")) {
            if (const auto k = retopoKindNamed(v)) m_s.kind = *k;
            else if (v.empty()) m_s.kind = RetopoKind((int(m_s.kind) + 1) % 3);
            else return false;
            const RetopoPreset pre = retopoPreset(m_s.kind);
            m_s.detectHardEdges = pre.hardEdges;
            m_s.smooth = pre.smooth;
            if (m_target) redo(ctx, msg);
            return true;
        }
        if (is(n, "autogroups")) {
            m_s.autoGroups = yesNo(v).value_or(!m_s.autoGroups);
            if (m_target) redo(ctx, msg);
            return true;
        }
        if (is(n, "targetquads")) {
            if (v.empty()) m_asking = "TargetQuads";
            else if (auto x = parseNumber(v); x && *x >= 8) {
                m_s.targetQuads = std::clamp(int(std::lround(*x)), 8, 50000);
                if (m_target) redo(ctx, msg);
            }
            return true;
        }
        if (is(n, "levels")) {
            if (v.empty()) m_asking = "Levels";
            else if (auto x = parseNumber(v); x && *x >= 0) {
                m_s.levels = std::clamp(int(std::lround(*x)), 0, 6);
                m_r.setLevels(m_s.levels);
                if (m_r.started()) refresh();
            }
            return true;
        }
        if (is(n, "keeppolygroups")) {
            m_s.keepPolygroups = yesNo(v).value_or(!m_s.keepPolygroups);
            if (m_target) redo(ctx, msg);
            return true;
        }
        if (is(n, "smooth")) {
            if (v.empty()) m_asking = "Smooth";
            else if (auto x = parseNumber(v); x && *x >= 0) {
                m_s.smooth = std::clamp(*x, 0.0, 1.0);
                m_r.setSmooth(m_s.smooth);
            }
            return true;
        }
        if (is(n, "output")) {
            if (v.empty()) m_outputSubD = !m_outputSubD;
            else m_outputSubD = is(v, "subd");
            return true;
        }
        return false;
    }

    std::string describe() const
    {
        if (!m_r.started()) return {};
        const auto q = m_r.quality(m_r.level());
        const auto [mean, worst] = m_r.distance(m_r.level());
        (void)worst;
        char buf[160];
        std::snprintf(buf, sizeof buf, "Retopo level %d: %d quads, %.0f %% of points with four edges, off the target %.3g on average",
                      m_r.level(), q.quads, 100 * q.valence4Share, mean);
        return buf;
    }

    void refresh() { m_wire = m_r.mesh(m_r.level()); }

    void showPieces()
    {
        m_pieces.clear();
        // Lifted off the target a little along the normals, so the colours do not flicker against its own faces.
        const double lift = 0.002 * m_prep.target.BoundingBox().Diagonal().Length();
        for (auto& [c, m] : m_showDensity ? retopoDensityPieces(m_prep) : retopoGroupPieces(m_prep)) {
            DisplayMesh d = displayOf(m);
            for (size_t i = 0; i < d.vertices.size() && i < d.normals.size(); ++i) d.vertices[i] += lift * d.normals[i];
            m_pieces.emplace_back(c, std::make_shared<const DisplayMesh>(std::move(d)));
        }
    }

    // The groups and the density of the target (again, after Kind, AutoGroups, TargetQuads or KeepPolygroups changed);
    // back to that first stage.
    bool prepare(CommandContext& ctx, std::string* msg)
    {
        const Object* o = ctx.doc.find(m_target);
        if (!o) {
            if (msg) *msg = "The object is gone; select it again.";
            return false;
        }
        rememberedStaged() = m_s;
        const ON_Mesh target = meshForRemesh(*o->geometry);
        if (target.m_F.Count() == 0) {
            if (msg) *msg = "The object has no surface.";
            return false;
        }
        // Its own groups: a mesh's are per face of the mesh itself; a SubD's borders are taken from it (shown as lines).
        std::vector<int> own;
        const auto* om = ON_Mesh::Cast(o->geometry.get());
        if (om && om->m_F.Count() == target.m_F.Count()) own = meshPolygroups(*om);
        m_prep = retopoPrepare(target, m_s.kind, own, m_s.autoGroups, m_s.targetQuads);
        if (own.empty())
            if (auto b = polygroupBorders(*o->geometry); !b.empty()) {
                m_prep.borders = std::move(b);
                m_prep.ownGroups = true;
            }
        m_prepared = true;
        m_r = StagedRetopo();
        showPieces();
        if (msg) {
            const int groups = polygroupCount(m_prep.groups);
            *msg = std::string("Retopo (") + retopoKindName(m_s.kind) + "): " +
                   (m_prep.ownGroups ? "the object's own groups" : groups > 1 ? count(groups, "group", "groups") : "one group") +
                   " and the density shown; Enter builds the base cage.";
        }
        return true;
    }

    bool build(CommandContext& ctx, std::string* msg)
    {
        rememberedStaged() = m_s;
        std::string why;
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = m_r.begin(m_prep, m_s, &why, progressOf(ctx, "Retopo: the base cage"));
        progressDone(ctx);
        if (ok) refresh();
        if (msg) *msg = ok ? describe() + " (" + secondsSince(t0) + ")." : why;
        return ok;
    }

    // Kind, groups, size changed: the groups and density again; when the cage was built, built again too.
    void redo(CommandContext& ctx, std::string* msg)
    {
        const bool wasBuilt = m_r.started();
        if (!prepare(ctx, msg) || !wasBuilt) return;
        build(ctx, msg);
    }

    Step choose(CommandContext& ctx, ObjectId id)
    {
        m_target = id;
        const RetopoPreset pre = retopoPreset(m_s.kind);
        m_s.detectHardEdges = pre.hardEdges;
        std::string msg;
        if (!prepare(ctx, &msg)) return cancelled(msg);
        ctx.doc.clearSelection();
        return cont(prompt(), msg);
    }

    Step finish(CommandContext& ctx)
    {
        rememberedStaged() = m_s;
        const ON_SubD* s = m_r.current();
        if (!s) return cancelled("Nothing to keep.");
        // The target may have been made again meanwhile (Sculpt ended by the panel's button gives a new object): the
        // result does not need it, only its layer when it is still there.
        const Object* o = ctx.doc.find(m_target);
        const int layer = o ? o->layer : -1;
        ObjectId made = 0;
        if (m_outputSubD) made = ctx.doc.add(*s, layer);
        else made = ctx.doc.add(m_r.mesh(m_r.level()), layer);
        if (!made) return cancelled("The result could not be added.");
        ctx.doc.setSelection({made});
        return done(describe() + (m_outputSubD ? "; added as a SubD." : "; added as a mesh."));
    }

    RetopoStagedSettings m_s;
    bool m_outputSubD = true;
    bool m_showDensity = false;
    bool m_prepared = false;
    ObjectId m_target = 0;
    RetopoPrep m_prep;
    std::vector<std::pair<ON_Color, std::shared_ptr<const DisplayMesh>>> m_pieces;
    StagedRetopo m_r;
    ON_Mesh m_wire;
    std::string m_asking;
};

}  // namespace

}  // namespace dn

DN_COMMAND("VoxelRemesh", dn::VoxelRemeshCommand())
DN_COMMAND("RetopoDraw", dn::RetopoDrawCommand())
DN_COMMAND("ProjectToTarget", dn::ProjectToTargetCommand())
DN_COMMAND("Polygroups", dn::PolygroupsCommand())
DN_COMMAND("GroupsToCreases", dn::GroupsToCreasesCommand())
DN_COMMAND("Retopo", dn::RetopoCommand())
