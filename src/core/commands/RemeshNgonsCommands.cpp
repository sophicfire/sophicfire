// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// QuadRemesh, ShrinkWrap, AddNgonsToMesh, DeleteMeshNgons, PackSubDFaces, 3DFace (docs/commands/remesh_ngons.md).
#include <memory>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/Command.h"
#include "core/MeshNgons.h"
#include "core/PointInput.h"
#include "core/Polygroups.h"
#include "core/QuadRemesh.h"
#include "core/ShrinkWrap.h"
#include "core/SubD.h"
#include "core/VoxelField.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

std::string count(long n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// "Name" or "Name=Value": the name and the value (lower case).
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

std::vector<ObjectId> selectedWhere(const CommandContext& ctx, bool (*ok)(const ON_Geometry&))
{
    std::vector<ObjectId> ids;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && o->geometry && ok(*o->geometry)) ids.push_back(id);
    return ids;
}
bool hasSurface(const ON_Geometry& g)
{
    return ON_Mesh::Cast(&g) || ON_SubD::Cast(&g) || ON_Brep::Cast(&g) || ON_Extrusion::Cast(&g) || ON_Surface::Cast(&g);
}
bool wrappable(const ON_Geometry& g) { return hasSurface(g) || ON_PointCloud::Cast(&g) || ON_Point::Cast(&g); }
bool isMesh(const ON_Geometry& g) { return ON_Mesh::Cast(&g) != nullptr; }
bool isSubD(const ON_Geometry& g) { return ON_SubD::Cast(&g) != nullptr; }

// The progress of long work through the window (when it shows any), with what is being done.
std::function<bool(double)> progressOf(const CommandContext& ctx, std::string what)
{
    if (!ctx.progress) return {};
    auto f = ctx.progress;
    return [f, what](double x) { return f(what, x); };
}

// 2026-12-24 (the 0.4.0 use report: no word of progress in a long run): QuadRemesh's progress says what is being made
// ("Remeshing: layouts on the voxel copy ..."), not only that it is remeshing. The settings with the layout's `phase`
// set to keep the text, and the progress that shows it.
struct RemeshProgress {
    std::shared_ptr<std::string> what = std::make_shared<std::string>("Remeshing");
    QuadRemeshSettings with(QuadRemeshSettings s) const
    {
        auto w = what;
        s.phase = [w](const std::string& phase) { *w = "Remeshing: " + phase; };
        return s;
    }
    std::function<bool(double)> progress(const CommandContext& ctx) const
    {
        if (!ctx.progress) return {};
        auto f = ctx.progress;
        auto w = what;
        return [f, w](double x) { return f(*w, x); };
    }
};

// The progress window closed (the work is over, however it ended).
void progressDone(const CommandContext& ctx)
{
    if (ctx.progress) ctx.progress("", 1);
}

std::string secondsSince(std::chrono::steady_clock::time_point t0)
{
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f s", s);
    return buf;
}

// The edges of a mesh's faces as preview lines.
void addWire(Preview& pv, const std::vector<ON_3dPoint>& pts, const std::vector<std::vector<int>>& faces)
{
    std::set<std::pair<int, int>> done;
    for (const auto& f : faces)
        for (size_t a = 0; a < f.size(); ++a) {
            int x = f[a], y = f[(a + 1) % f.size()];
            if (x > y) std::swap(x, y);
            if (done.insert({x, y}).second) pv.shapes.push_back({pts[size_t(x)], pts[size_t(y)]});
        }
}

// ---------------------------------------------------------------- QuadRemesh

QuadRemeshSettings& rememberedRemesh()
{
    static QuadRemeshSettings s = [] {
        QuadRemeshSettings d;
        d.symmetry = kQuadSymmetryAuto;  // the user, 2026-12-22: an even shape came out with uneven quads
        return d;
    }();
    return s;
}

class QuadRemeshCommand : public Command {
public:
    QuadRemeshCommand() : m_s(rememberedRemesh()) {}
    const char* name() const override { return "QuadRemesh"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_s.guides.clear();
        m_s.paintRequested = false;
        m_s.thinParts = false;  // card 39Y: asked for each time (ThinParts=Yes), not remembered
        m_deleteInput = false;  // card 77I: asked for each time (DeleteInput=Yes), as ThinParts
        // Options given with the command (a macro, a script) run it without the window.
        for (const auto& word : splitWords(args))
            if (option(word)) m_noWindow = true;
        m_ids = selectedWhere(ctx, hasSurface);
        // Batch 18: curves selected with the objects are guide curves.
        m_guideIds = selectedWhere(ctx, isCurve);
        if (m_ids.empty()) return cont(prompt());
        if (m_mode != Mode::Normal) {
            m_selected = true;
            return cont(prompt());
        }
        return chosen(ctx);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_mode != Mode::Normal && m_selected) return back(ctx);
            return cancelled();
        }
        if (in.kind == Input::Kind::Drag && m_mode == Mode::Paint) return paint(ctx, in);
        if (in.kind == Input::Kind::Text) {
            if (!m_asking.empty()) {
                const std::string name = m_asking;
                m_asking.clear();
                option(name + "=" + in.text);
                return cont(prompt());
            }
            if (option(in.text)) {
                if (m_mode == Mode::Guides) ctx.doc.setSelection(m_guideIds);
                return cont(prompt());
            }
            return cont(prompt(), "Unknown option.");
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (!m_selected) {
            m_ids = selectedWhere(ctx, hasSurface);
            m_guideIds = selectedWhere(ctx, isCurve);
            if (m_ids.empty()) return cancelled("Select meshes, surfaces, polysurfaces or SubD objects.");
            if (m_mode != Mode::Normal) {
                m_selected = true;
                if (m_mode == Mode::Guides) ctx.doc.setSelection(m_guideIds);
                return cont(prompt());
            }
            return chosen(ctx);
        }
        if (m_mode == Mode::Guides) m_guideIds = selectedWhere(ctx, isCurve);
        if (m_mode != Mode::Normal) return back(ctx);
        return finish(ctx);
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        for (const auto& r : m_preview) addWire(pv, r.pts, r.faces);
        pv.highlight = !pv.shapes.empty();
        pv.quiet = std::vector<std::uint64_t>(m_ids.begin(), m_ids.end());
        if (pv.shapes.empty()) pv.quiet.clear();
        // Batch 18: the painted density as dots, red denser, blue sparser.
        if (!m_paint.empty()) {
            PreviewMarks dense, sparse;
            dense.color = ON_Color(225, 40, 40);
            sparse.color = ON_Color(40, 90, 230);
            dense.width = sparse.width = 5;
            for (const auto& [id, cols] : m_paint) {
                const auto it = m_paintMesh.find(id);
                if (it == m_paintMesh.end()) continue;
                for (size_t v = 0; v < cols.size(); ++v) {
                    const double d = (double(cols[v].Red()) - double(cols[v].Blue())) / 255.0;
                    if (d > 0.15) dense.dots.push_back(it->second.Vertex(int(v)));
                    else if (d < -0.15) sparse.dots.push_back(it->second.Vertex(int(v)));
                }
            }
            if (!dense.dots.empty()) pv.marks.push_back(dense);
            if (!sparse.dots.empty()) pv.marks.push_back(sparse);
        }
        return pv;
    }

private:
    enum class Mode { Normal, Guides, Paint };

    static bool isCurve(const ON_Geometry& g) { return ON_Curve::Cast(&g) != nullptr; }

    static std::vector<std::string> splitWords(const std::string& s)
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

    Prompt prompt() const
    {
        Prompt p;
        static const char* sym[] = {"None", "X", "Y", "Z", "Auto"};
        if (!m_selected) {
            p.text = "Meshes, surfaces, polysurfaces or SubD objects to remesh (curves picked with them are guides). Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectMeshes | SelectSurfaces | SelectPolysurfaces | SelectSubD | SelectCurves;
        } else if (!m_asking.empty()) {
            p.text = m_asking + " <" + current(m_asking) + ">";
        } else if (m_mode == Mode::Guides) {
            p.text = "Guide curves (the quads run along them). Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectCurves;
            return p;
        } else if (m_mode == Mode::Paint) {
            p.text = "Drag on the mesh to paint density (red smaller quads, blue larger). Press Enter when done";
            p.brushDrag = true;
            static const char* brushes[] = {"Dense", "Sparse", "Erase"};
            p.options = {{"Brush", brushes[std::clamp(m_brush, 0, 2)]}, {"Radius", number(m_radius)}};
            return p;
        } else {
            p.text = "Press Enter to remesh";
        }
        p.options = {{"TargetQuadCount", std::to_string(m_s.targetQuads)},
                     {"AdaptiveSize", number(m_s.adaptiveSize)},
                     {"DetectHardEdges", m_s.detectHardEdges ? "Yes" : "No"},
                     {"Symmetry", sym[std::clamp(m_s.symmetry, 0, 4)]},
                     {"Output", m_s.outputSubD ? "SubD" : "Mesh"},
                     {"GuideCurves", std::to_string(m_guideIds.size())},
                     {"KeepPolygroups", m_s.keepPolygroups ? "Yes" : "No"},
                     {"DensityPaint", m_s.densityPaint ? "Yes" : "No"},
                     {"ThinParts", m_s.thinParts ? "Yes" : "No"},
                     {"DeleteInput", m_deleteInput ? "Yes" : "No"},
                     {"PaintDensity", ""}};
        return p;
    }
    std::string current(const std::string& name) const
    {
        if (name == "Radius") return number(m_radius);
        return name == "TargetQuadCount" ? std::to_string(m_s.targetQuads) : number(m_s.adaptiveSize);
    }

    bool option(const std::string& text)
    {
        const auto [n, v] = splitOption(text);
        if (n.empty()) return false;
        if (m_mode == Mode::Paint) {
            if (is(n, "brush")) {
                if (v.empty()) m_brush = (m_brush + 1) % 3;
                else m_brush = is(v, "sparse") ? 1 : is(v, "erase") ? 2 : 0;
                return true;
            }
            if (is(n, "radius")) {
                if (v.empty()) m_asking = "Radius";
                else if (auto x = parseNumber(v); x && *x > 0) m_radius = *x;
                return true;
            }
        }
        if (is(n, "targetquadcount")) {
            if (v.empty()) m_asking = "TargetQuadCount";
            else if (auto x = parseNumber(v); x && *x >= 8) m_s.targetQuads = int(std::lround(*x));
            return true;
        }
        if (is(n, "adaptivesize")) {
            if (v.empty()) m_asking = "AdaptiveSize";
            else if (auto x = parseNumber(v)) m_s.adaptiveSize = std::clamp(*x, 0.0, 100.0);
            return true;
        }
        if (is(n, "detecthardedges")) {
            m_s.detectHardEdges = yesNo(v).value_or(!m_s.detectHardEdges);
            return true;
        }
        if (is(n, "symmetry")) {
            if (v.empty()) m_s.symmetry = (m_s.symmetry + 1) % 5;
            else m_s.symmetry = v == "x" ? 1 : v == "y" ? 2 : v == "z" ? 3 : v == "auto" ? kQuadSymmetryAuto : 0;
            return true;
        }
        if (is(n, "output")) {
            if (v.empty()) m_s.outputSubD = !m_s.outputSubD;
            else m_s.outputSubD = !is(v, "mesh");
            return true;
        }
        // ---- batch 18 (docs/commands/remesh_retopo.md)
        if (is(n, "keeppolygroups")) {
            m_s.keepPolygroups = yesNo(v).value_or(!m_s.keepPolygroups);
            return true;
        }
        // Card 77I (the tutorial's mesh chapter, sf08/mesh_quad.png): the input mesh was always kept, so the remeshed
        // quads lay over the old triangles. DeleteInput=Yes takes it away (one undo step with the result), as Mesh's.
        if (is(n, "deleteinput")) {
            m_deleteInput = yesNo(v).value_or(!m_deleteInput);
            return true;
        }
        if (is(n, "thinparts")) {  // card 39Y
            m_s.thinParts = yesNo(v).value_or(!m_s.thinParts);
            return true;
        }
        if (is(n, "densitypaint")) {
            m_s.densityPaint = yesNo(v).value_or(!m_s.densityPaint);
            return true;
        }
        if (is(n, "guidecurves")) {
            m_mode = Mode::Guides;
            return true;
        }
        if (is(n, "paintdensity")) {
            m_mode = Mode::Paint;
            m_s.densityPaint = true;
            return true;
        }
        return false;
    }

    // Back from picking guides or painting: to the window (when it is used) or the options.
    Step back(CommandContext& ctx)
    {
        m_mode = Mode::Normal;
        ctx.doc.setSelection(m_ids);
        if (ctx.askQuadRemesh && !m_noWindow && ctx.windows()) return chosen(ctx);
        return cont(prompt());
    }

    // The mesh remeshed from an object: with its painted density when painted here.
    ON_Mesh meshOf(const CommandContext& ctx, ObjectId id) const
    {
        const Object* o = ctx.doc.find(id);
        if (!o) return ON_Mesh();
        ON_Mesh m = meshForRemesh(*o->geometry);
        auto it = m_paint.find(id);
        if (it != m_paint.end() && it->second.size() == size_t(m.m_V.Count())) {
            m.m_C.SetCount(0);
            for (const ON_Color& c : it->second) m.m_C.Append(c);
        }
        return m;
    }
    std::vector<ON_Mesh> meshes(const CommandContext& ctx) const
    {
        std::vector<ON_Mesh> out;
        for (ObjectId id : m_ids) out.push_back(meshOf(ctx, id));
        return out;
    }

    // The settings for one object: the guide curves, and its polygroups' borders when kept.
    QuadRemeshSettings settingsFor(const CommandContext& ctx, ObjectId id) const
    {
        QuadRemeshSettings s = m_s;
        s.guides.clear();
        for (ObjectId g : m_guideIds)
            if (const Object* o = ctx.doc.find(g))
                if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
                    std::vector<ON_3dPoint> pl;
                    const ON_Interval d = c->Domain();
                    const int n = 400;
                    for (int k = 0; k <= n; ++k) pl.push_back(c->PointAt(d.ParameterAt(double(k) / n)));
                    s.guides.push_back(std::move(pl));
                }
        if (s.keepPolygroups)
            if (const Object* o = ctx.doc.find(id))
                for (auto& b : polygroupBorders(*o->geometry)) s.guides.push_back(std::move(b));
        return s;
    }

    Step chosen(CommandContext& ctx)
    {
        m_selected = true;
        if (!ctx.askQuadRemesh || m_noWindow || !ctx.windows()) return cont(prompt());
        long faces = 0;
        const auto ms = meshes(ctx);
        for (const auto& m : ms) faces += m.m_F.Count();
        QuadRemeshSettings start = m_s;
        start.guides.assign(m_guideIds.size(), {});
        const auto got = ctx.askQuadRemesh(start, faces, [this, &ctx](const QuadRemeshSettings& s) {
            m_s = s;
            m_preview.clear();
            for (ObjectId id : m_ids) {
                const RemeshProgress shown;
                QuadRemeshResult r = quadRemesh(meshOf(ctx, id), shown.with(settingsFor(ctx, id)), shown.progress(ctx));
                progressDone(ctx);
                if (r.ok) m_preview.push_back(std::move(r));
                else if (r.why == "Cancelled.") break;
            }
        });
        m_preview.clear();
        if (!got) return cancelled();
        m_s = *got;
        m_s.guides.clear();
        if (m_s.paintRequested) {
            m_s.paintRequested = false;
            m_mode = Mode::Paint;
            return cont(prompt());
        }
        return finish(ctx);
    }

    // ---- painting density (batch 18): a press-drag-release paints the mesh objects' points under the brush.
    Step paint(CommandContext& ctx, const Input& in)
    {
        if (!ctx.cursorRay) return cont(prompt());
        const ON_Line ray = *ctx.cursorRay;
        ObjectId hitId = 0;
        ON_3dPoint hit;
        double best = 1e300;
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            if (!o || !ON_Mesh::Cast(o->geometry.get())) continue;
            auto& tree = m_trees[id];
            if (!tree) {
                const ON_Mesh* m = ON_Mesh::Cast(o->geometry.get());
                tree = std::make_shared<TriangleTree>(trianglesOfMeshes({m}));
                m_paintMesh[id] = meshForRemesh(*o->geometry);
                if (m_radius <= 0) m_radius = m->BoundingBox().Diagonal().Length() / 15;
            }
            double t = 0;
            ON_3dVector dir = ray.to - ray.from;
            if (tree->firstAlongLine(ray.from, dir, t) && t < best) best = t, hitId = id, hit = ray.from + t * dir;
        }
        if (!hitId) return cont(prompt());
        const ON_Mesh& m = m_paintMesh[hitId];
        auto& cols = m_paint[hitId];
        if (cols.size() != size_t(m.m_V.Count())) {
            cols.assign(size_t(m.m_V.Count()), ON_Color(255, 255, 255));
            if (m.HasVertexColors() && m.m_C.Count() == m.m_V.Count())
                for (int v = 0; v < m.m_V.Count(); ++v) cols[size_t(v)] = m.m_C[v];
        }
        const ON_Color target = m_brush == 0 ? ON_Color(255, 0, 0) : m_brush == 1 ? ON_Color(0, 0, 255) : ON_Color(255, 255, 255);
        for (int v = 0; v < m.m_V.Count(); ++v) {
            const double d = m.Vertex(v).DistanceTo(hit);
            if (d > m_radius) continue;
            const double w = 0.5 * (1 - d / m_radius);
            ON_Color& c = cols[size_t(v)];
            c = ON_Color(int(std::lround(c.Red() + w * (target.Red() - c.Red()))), int(std::lround(c.Green() + w * (target.Green() - c.Green()))),
                         int(std::lround(c.Blue() + w * (target.Blue() - c.Blue()))));
        }
        (void)in;
        return cont(prompt());
    }

    Step finish(CommandContext& ctx)
    {
        rememberedRemesh() = m_s;
        rememberedRemesh().guides.clear();
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<ObjectId> made;
        std::string why;
        long quads = 0, tris = 0, inFaces = 0;
        std::string note, times, poor;
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            const ON_Mesh m = meshOf(ctx, id);
            inFaces += m.m_F.Count();
            const RemeshProgress shown;
            QuadRemeshResult r = quadRemesh(m, shown.with(settingsFor(ctx, id)), shown.progress(ctx));
            progressDone(ctx);
            // 2026-12-23: where the time went (the first object's, when several), said when the command took 5 s or more.
            if (times.empty()) times = quadRemeshTimeLine(r);
            if (!r.ok) {
                if (why.empty()) why = r.why;
                if (r.why == "Cancelled.") break;
                continue;
            }
            quads += r.quads;
            tris += r.triangles;
            if (!r.note.empty() && note.empty()) note = r.note;  // remeshed from a voxel copy (the user, 2026-11-17)
            if (!r.poor.empty() && poor.empty()) poor = r.poor;  // 2026-12-23: said first, before the counts
            const int layer = o->layer;
            // The painted density kept on the mesh (its vertex colours) for next time.
            if (m_paint.count(id))
                if (const auto* om = ON_Mesh::Cast(o->geometry.get()); om && om->m_V.Count() == m.m_V.Count()) {
                    ON_Mesh painted(*om);
                    painted.m_C = m.m_C;
                    ctx.doc.replace(id, painted);
                }
            if (m_s.outputSubD) {
                std::string w;
                auto s = quadRemeshSubD(r, &w);
                if (!s) {
                    if (why.empty()) why = w.empty() ? "The quads could not be made a SubD." : w;
                    continue;
                }
                if (ObjectId k = ctx.doc.add(*s, layer)) made.push_back(k);
            } else if (ObjectId k = ctx.doc.add(quadRemeshMesh(r), layer)) {
                made.push_back(k);
            } else {
                continue;
            }
            if (m_deleteInput) ctx.doc.remove(id);
        }
        if (made.empty()) return cancelled(why.empty() ? "Nothing was remeshed." : why);
        ctx.doc.setSelection(made);
        std::string msg = (poor.empty() ? std::string() : poor + "\n") + "Remeshed " + count(long(made.size()), "object", "objects") + ": " +
                          count(quads, "quad", "quads");
        if (tris) msg += ", " + count(tris, "triangle", "triangles");
        msg += " (from " + count(inFaces, "face", "faces") + ", " + secondsSince(t0) + ").";
        if (!why.empty()) msg += " " + why;
        if (!note.empty()) msg += " " + note;
        if (!times.empty() && std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() >= 5) msg += "\n" + times;
        return {Step::State::Done, {}, msg};
    }

    QuadRemeshSettings m_s;
    std::vector<ObjectId> m_ids;
    bool m_selected = false;
    std::string m_asking;
    bool m_noWindow = false;
    bool m_deleteInput = false;
    std::vector<QuadRemeshResult> m_preview;
    // Batch 18.
    Mode m_mode = Mode::Normal;
    std::vector<ObjectId> m_guideIds;
    int m_brush = 0;
    double m_radius = 0;
    std::map<ObjectId, std::shared_ptr<TriangleTree>> m_trees;
    std::map<ObjectId, ON_Mesh> m_paintMesh;
    std::map<ObjectId, std::vector<ON_Color>> m_paint;
};

// ---------------------------------------------------------------- ShrinkWrap

struct WrapValues {
    double edge = 0;  // 0: a fortieth of the selection's size (batch 29B)
    double offset = 0;
    bool fillHoles = true;
    int smoothing = 3;
};
WrapValues& rememberedWrap()
{
    static WrapValues v;
    return v;
}

class ShrinkWrapCommand : public Command {
public:
    ShrinkWrapCommand() : m_v(rememberedWrap()) {}
    const char* name() const override { return "ShrinkWrap"; }

    Step start(CommandContext& ctx, const std::string&) override
    {
        m_ids = selectedWhere(ctx, wrappable);
        if (!m_ids.empty()) chosen(ctx);
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            if (!m_asking.empty()) {
                const std::string name = m_asking;
                m_asking.clear();
                option(name + "=" + in.text);
                return cont(prompt());
            }
            if (option(in.text)) return cont(prompt());
            return cont(prompt(), "Unknown option.");
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (!m_selected) {
            m_ids = selectedWhere(ctx, wrappable);
            if (m_ids.empty()) return cancelled("Select meshes, surfaces, SubD objects or points.");
            chosen(ctx);
            return cont(prompt());
        }
        return finish(ctx);
    }

private:
    void chosen(CommandContext& ctx)
    {
        m_selected = true;
        m_box = ON_BoundingBox();
        for (ObjectId id : m_ids)
            if (const Object* o = ctx.doc.find(id)) m_box.Union(o->geometry->BoundingBox());
    }
    double edge() const { return m_v.edge > 0 ? m_v.edge : shrinkWrapDefaultEdge(m_box); }

    Prompt prompt() const
    {
        Prompt p;
        if (!m_selected) {
            p.text = "Objects to wrap. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectMeshes | SelectSurfaces | SelectPolysurfaces | SelectSubD | SelectPoints;
        } else if (!m_asking.empty()) {
            p.text = m_asking + " <" + number(m_asking == "Offset" ? m_v.offset : m_asking == "SmoothingIterations" ? double(m_v.smoothing) : edge()) + ">";
        } else {
            p.text = "Press Enter to wrap";
        }
        if (m_selected)
            p.options = {{"TargetEdgeLength", number(edge())},
                         {"Offset", number(m_v.offset)},
                         {"FillHoles", m_v.fillHoles ? "Yes" : "No"},
                         {"SmoothingIterations", std::to_string(m_v.smoothing)}};
        return p;
    }

    bool option(const std::string& text)
    {
        const auto [n, v] = splitOption(text);
        if (n.empty()) return false;
        auto num = [&](const char* name, auto set) {
            if (v.empty()) m_asking = name;
            else if (auto x = parseNumber(v)) set(*x);
            return true;
        };
        if (is(n, "targetedgelength")) return num("TargetEdgeLength", [&](double x) { if (x > 0) m_v.edge = x; });
        if (is(n, "offset")) return num("Offset", [&](double x) { m_v.offset = std::max(0.0, x); });
        if (is(n, "smoothingiterations")) return num("SmoothingIterations", [&](double x) { m_v.smoothing = std::clamp(int(std::lround(x)), 0, 50); });
        if (is(n, "fillholes")) {
            m_v.fillHoles = yesNo(v).value_or(!m_v.fillHoles);
            return true;
        }
        return false;
    }

    Step finish(CommandContext& ctx)
    {
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<ON_Mesh> owned;
        std::vector<ON_3dPoint> points;
        long inFaces = 0;
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            if (const auto* pc = ON_PointCloud::Cast(o->geometry.get())) {
                for (int i = 0; i < pc->m_P.Count(); ++i) points.push_back(pc->m_P[i]);
            } else if (const auto* pt = ON_Point::Cast(o->geometry.get())) {
                points.push_back(pt->point);
            } else {
                owned.push_back(meshForRemesh(*o->geometry));
                inFaces += owned.back().m_F.Count();
            }
        }
        std::vector<const ON_Mesh*> meshes;
        for (const auto& m : owned) meshes.push_back(&m);
        ShrinkWrapSettings s;
        s.targetEdgeLength = edge();
        s.offset = m_v.offset;
        s.fillHoles = m_v.fillHoles;
        s.smoothing = m_v.smoothing;
        std::string why;
        const ON_Mesh w = shrinkWrap(meshes, points, s, why, progressOf(ctx, "Wrapping"));
        progressDone(ctx);
        // The edge length typed is kept for next time; the size-based one is worked out again.
        rememberedWrap() = m_v;
        if (w.m_F.Count() == 0) return cancelled(why);
        const ObjectId k = ctx.doc.add(w);
        if (!k) return cancelled("The wrap could not be added.");
        ctx.doc.setSelection({k});
        return {Step::State::Done, {},
                "Wrapped in a " + std::string(w.IsClosed() ? "closed" : "open") + " mesh of " + count(w.m_F.Count(), "face", "faces") +
                    " (from " + count(inFaces, "face", "faces") + (points.empty() ? "" : " and " + count(long(points.size()), "point", "points")) +
                    ", " + secondsSince(t0) + ")."};
    }

    WrapValues m_v;
    std::vector<ObjectId> m_ids;
    bool m_selected = false;
    std::string m_asking;
    ON_BoundingBox m_box;
};

// ---------------------------------------------------------------- AddNgonsToMesh, DeleteMeshNgons

double& rememberedNgonAngle()
{
    static double a = 1;
    return a;
}

class AddNgonsCommand : public Command {
public:
    const char* name() const override { return "AddNgonsToMesh"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!selectedWhere(ctx, isMesh).empty()) {
            // Batch 29B (docs/commands/mcp_ai_round3.md): options typed with the name are given first.
            if (!ctx.optionsWaiting) return run(ctx);
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return cont(p);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            const auto [n, v] = splitOption(in.text);
            if (is(n, "angletolerance")) {
                if (auto x = parseNumber(v)) rememberedNgonAngle() = std::clamp(*x, 0.0, 89.0);
                else m_asking = true;
                return cont(prompt());
            }
            if (m_asking) {
                m_asking = false;
                if (auto x = parseNumber(in.text)) rememberedNgonAngle() = std::clamp(*x, 0.0, 89.0);
                return cont(prompt());
            }
            return cont(prompt(), "Unknown option.");
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        return run(ctx);
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_asking ? "Angle tolerance <" + number(rememberedNgonAngle()) + ">"
                          : "Meshes to add n-gons to. Press Enter when done";
        p.selectObjects = !m_asking;
        p.selectKinds = SelectMeshes;
        p.options = {{"AngleTolerance", number(rememberedNgonAngle())}};
        return p;
    }
    Step run(CommandContext& ctx)
    {
        const auto ids = selectedWhere(ctx, isMesh);
        if (ids.empty()) return cancelled("Select meshes.");
        int added = 0, changed = 0;
        for (ObjectId id : ids) {
            ON_Mesh m(*ON_Mesh::Cast(ctx.doc.find(id)->geometry.get()));
            const int n = addNgonsToMesh(m, rememberedNgonAngle());
            if (n > 0) {
                ctx.doc.replace(id, m);
                added += n;
                ++changed;
            }
        }
        if (added == 0) return {Step::State::Done, {}, "No faces lie flat together; no n-gons added."};
        return {Step::State::Done, {}, count(added, "n-gon", "n-gons") + " added to " + count(changed, "mesh", "meshes") + "."};
    }
    bool m_asking = false;
};

class DeleteNgonsCommand : public Command {
public:
    const char* name() const override { return "DeleteMeshNgons"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!selectedWhere(ctx, isMesh).empty()) return run(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        return run(ctx);
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Meshes to take the n-gons off. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectMeshes;
        return p;
    }
    Step run(CommandContext& ctx)
    {
        const auto ids = selectedWhere(ctx, isMesh);
        if (ids.empty()) return cancelled("Select meshes.");
        int removed = 0;
        for (ObjectId id : ids) {
            ON_Mesh m(*ON_Mesh::Cast(ctx.doc.find(id)->geometry.get()));
            const int n = deleteMeshNgons(m);
            if (n > 0) {
                ctx.doc.replace(id, m);
                removed += n;
            }
        }
        if (removed == 0) return {Step::State::Done, {}, "The meshes have no n-gons."};
        return {Step::State::Done, {}, count(removed, "n-gon", "n-gons") + " taken off; the faces stay."};
    }
};

// ---------------------------------------------------------------- PackSubDFaces

class PackSubDFacesCommand : public Command {
public:
    const char* name() const override { return "PackSubDFaces"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!selectedWhere(ctx, isSubD).empty()) return run(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        return run(ctx);
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "SubD objects to pack the faces of. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectSubD;
        return p;
    }
    Step run(CommandContext& ctx)
    {
        const auto ids = selectedWhere(ctx, isSubD);
        if (ids.empty()) return cancelled("Select SubD objects.");
        std::vector<std::string> parts;
        std::string why;
        int done = 0;
        for (ObjectId id : ids) {
            PackResult r = packSubDFaces(*ON_SubD::Cast(ctx.doc.find(id)->geometry.get()));
            if (!r.subd) {
                if (why.empty()) why = r.why;
                continue;
            }
            ctx.doc.replace(id, *r.subd);
            parts.push_back(count(r.pieces, "piece", "pieces"));
            ++done;
        }
        if (!done) return cancelled(why.empty() ? "Nothing was packed." : why);
        std::string msg = "Packed the faces of " + count(done, "SubD", "SubDs") + ": ";
        for (size_t i = 0; i < parts.size(); ++i) msg += (i ? ", " : "") + parts[i];
        return {Step::State::Done, {}, msg + "."};
    }
};

// ---------------------------------------------------------------- 3DFace

class ThreeDFaceCommand : public Command {
public:
    const char* name() const override { return "3DFace"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return finish(ctx);
        ON_3dPoint p = ON_3dPoint::UnsetPoint;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) {
            if (auto q = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) p = *q;
            else return cont(prompt(), "Type a point.");
        } else if (in.kind == Input::Kind::Enter) {
            if (m_corners.empty()) return finish(ctx);
            if (m_corners.size() == 3) return closeFace(ctx, cont(prompt()));
            return cont(prompt(), "A face needs 3 or 4 corners.");
        }
        if (!p.IsValid()) return cont(prompt());
        // A click near a drawn point is that point (within the file's tolerance).
        for (const ON_3dPoint& q : m_drawing.pts)
            if (q.DistanceTo(p) <= ctx.doc.absoluteTolerance()) p = q;
        m_corners.push_back(p);
        ctx.lastPoint = p;
        if (m_corners.size() == 4) return closeFace(ctx, cont(prompt()));
        return cont(prompt());
    }
    std::vector<PreviewPolyline> snapTargets() const override
    {
        std::vector<PreviewPolyline> out;
        for (const auto& f : m_drawing.faces) {
            PreviewPolyline pl;
            for (int v : f) pl.push_back(m_drawing.pts[size_t(v)]);
            pl.push_back(pl.front());
            out.push_back(pl);
        }
        return out;
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        addWire(pv, m_drawing.pts, m_drawing.faces);
        PreviewPolyline open(m_corners.begin(), m_corners.end());
        if (cursor.IsValid() && !m_corners.empty()) open.push_back(cursor);
        if (open.size() >= 3) open.push_back(open.front());
        if (open.size() >= 2) pv.guides.push_back(open);
        pv.markers = m_corners;
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        static const char* nth[] = {"First", "Second", "Third", "Fourth"};
        p.text = std::string(nth[std::min<size_t>(m_corners.size(), 3)]) + " corner of the face";
        if (m_corners.size() == 3) p.text += " (Enter: a triangle)";
        else if (m_corners.empty() && !m_drawing.faces.empty()) p.text += ". Press Enter when done";
        return p;
    }
    Step closeFace(CommandContext& ctx, Step next)
    {
        const bool ok = m_drawing.add(m_corners, ctx.doc.absoluteTolerance());
        m_corners.clear();
        if (!ok) next.message = "Corners fall together; no face made.";
        next.prompt = prompt();
        return next;
    }
    Step finish(CommandContext& ctx)
    {
        if (m_drawing.faces.empty()) return cancelled();
        const ObjectId id = ctx.doc.add(m_drawing.mesh());
        if (!id) return cancelled("The faces could not be added.");
        ctx.doc.setSelection({id});
        return {Step::State::Done, {},
                "A mesh of " + count(long(m_drawing.faces.size()), "face", "faces") + " and " +
                    count(long(m_drawing.pts.size()), "point", "points") + " made."};
    }
    std::vector<ON_3dPoint> m_corners;
    FaceDrawing m_drawing;
};

}  // namespace

}  // namespace dn

DN_COMMAND("QuadRemesh", dn::QuadRemeshCommand())
DN_COMMAND("ShrinkWrap", dn::ShrinkWrapCommand())
DN_COMMAND("AddNgonsToMesh", dn::AddNgonsCommand())
DN_COMMAND("DeleteMeshNgons", dn::DeleteNgonsCommand())
DN_COMMAND("PackSubDFaces", dn::PackSubDFacesCommand())
DN_COMMAND("3DFace", dn::ThreeDFaceCommand())
