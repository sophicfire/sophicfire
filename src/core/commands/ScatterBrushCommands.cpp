// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45F (docs/commands/procedural_architecture.md, "45F 一键配方"): ScatterBrush, a density brushed in the viewport
// onto a mesh (a site, a plaza, a terrain baked to a mesh) and kept as the face attribute `density` (0..1, in the mesh's
// attributes, card 43A: Pick from Model and Scatter on Surface read it), shown while painting as the mesh's colours
// (pale where nothing is painted, green where it is dense). Enter finishes; with Scatter=Yes (the default) trees and
// people are then scattered by it straight away (two mesh objects, Trees and People, made again each time the same
// mesh is finished), trees where it is dense, people more thinly across everything painted. Shift wipes paint off;
// [ and ] change the size. Each drag is one undo step (as TerrainPaint's), the scatter one more.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <list>
#include <map>
#include <mutex>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/ScatterBrush.h"
#include "core/VoxelField.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/RecipeMesh.h"

namespace dn {

namespace {

namespace at = dn::nodes::attr;
using dn::nodes::recipe::MeshBuilder;

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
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

constexpr const char* kScatterOf = "Sophicfire.ScatterOf";  // the Trees / People objects: the mesh they were scattered on

struct BrushChoice {
    double size = 0;       // radius (0: from the first mesh)
    double strength = 0.5;
    bool scatter = true;
    unsigned seed = 1;
};
BrushChoice& remembered()
{
    static BrushChoice b;
    return b;
}

ON_Color densityColour(double d)
{
    // pale stone -> yellow green -> deep green
    d = std::clamp(d, 0.0, 1.0);
    const double a[3] = {232, 228, 218}, b[3] = {196, 214, 120}, c[3] = {74, 138, 70};
    double out[3];
    for (int k = 0; k < 3; ++k) out[k] = d < 0.5 ? a[k] + (b[k] - a[k]) * d * 2 : b[k] + (c[k] - b[k]) * (d - 0.5) * 2;
    return ON_Color(int(out[0]), int(out[1]), int(out[2]));
}

struct BrushMesh : ON_Mesh {
    bool IsValid(ON_TextLog* = nullptr) const override { return m_V.Count() >= 3 && m_F.Count() > 0; }
};

std::uint64_t mix64(std::uint64_t x)
{
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}
double unit(std::uint64_t a, std::uint64_t b) { return double(mix64(mix64(a) ^ b) >> 11) * (1.0 / 9007199254740992.0); }

}  // namespace

// The scattering, made testable: trees and people on a mesh by its face density (`density`, 0..1), `perMetre` model
// units a metre. Points by dart throwing (candidates in a fixed order from the seed, each kept when none kept is nearer
// than the spacing); trees about 5 m apart where it is dense, people about 2.5 m apart, fewer, wherever it is painted.
ScatterResult scatterByDensity(const ON_Mesh& mesh, const std::vector<double>& density, double perMetre, unsigned seed)
{
    ScatterResult res;
    struct Tri {
        ON_3dPoint a, b, c;
        double w;
    };
    std::vector<Tri> tris;
    double total = 0;
    for (int f = 0; f < mesh.m_F.Count(); ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        const double d = f < int(density.size()) ? std::clamp(density[size_t(f)], 0.0, 1.0) : 0.0;
        const int n = F.IsQuad() ? 2 : 1;
        for (int k = 0; k < n; ++k) {
            const ON_3dPoint a(mesh.m_V[F.vi[0]]), b(mesh.m_V[F.vi[k + 1]]), c(mesh.m_V[F.vi[k + 2]]);
            const double ar = 0.5 * ON_CrossProduct(b - a, c - a).Length();
            if (d <= 0 || ar <= 0) continue;
            tris.push_back({a, b, c, ar * d});
            total += ar * d;
        }
    }
    if (tris.empty() || total <= 0) return res;
    std::vector<double> cum;
    double s = 0;
    for (const Tri& t : tris) cum.push_back(s += t.w);
    // The density at a point: the face it was drawn from carries it; draw by it, then thin by it once more for trees
    // (so trees gather where it is densest).
    auto throwDarts = [&](std::uint64_t stream, double spacing, double keepPower, int most, std::vector<ON_3dPoint>& kept,
                          const std::vector<ON_3dPoint>& avoid, double avoidDist) {
        const double expected = total / (spacing * spacing * 1.1);
        const long long tries = std::min<long long>(200000, (long long)(expected * 12) + 200);
        for (long long i = 0; i < tries && int(kept.size()) < most; ++i) {
            const double x = unit(seed ^ stream, std::uint64_t(i) * 3) * total;
            const size_t k = size_t(std::lower_bound(cum.begin(), cum.end(), x) - cum.begin());
            const Tri& t = tris[std::min(k, tris.size() - 1)];
            double u = unit(seed ^ stream, std::uint64_t(i) * 3 + 1), v = unit(seed ^ stream, std::uint64_t(i) * 3 + 2);
            if (u + v > 1) u = 1 - u, v = 1 - v;
            const ON_3dPoint p = t.a + u * (t.b - t.a) + v * (t.c - t.a);
            const double triArea = 0.5 * ON_CrossProduct(t.b - t.a, t.c - t.a).Length();
            const double d = triArea > 0 ? t.w / triArea : 0;
            if (unit(seed ^ stream ^ 0xabcdef, std::uint64_t(i)) > std::pow(d, keepPower)) continue;
            bool ok = true;
            for (const ON_3dPoint& q : kept)
                if (q.DistanceTo(p) < spacing) {
                    ok = false;
                    break;
                }
            for (size_t j = 0; ok && j < avoid.size(); ++j)
                if (avoid[j].DistanceTo(p) < avoidDist) ok = false;
            if (ok) kept.push_back(p);
        }
    };
    std::vector<ON_3dPoint> treePts, peoplePts;
    throwDarts(0x73ee, 5.0 * perMetre, 1.5, 4000, treePts, {}, 0);
    throwDarts(0x9e09, 2.4 * perMetre, 0.3, 3000, peoplePts, treePts, 1.4 * perMetre);
    // Fewer people than places for them: every third, by the seed.
    std::vector<ON_3dPoint> walkers;
    for (size_t i = 0; i < peoplePts.size(); ++i)
        if (unit(seed ^ 0x51, i) < 0.4) walkers.push_back(peoplePts[i]);

    // Card 46C: trees of three species with smooth crowns, people standing (recipe::tree3d, person3d).
    MeshBuilder tb;
    for (size_t i = 0; i < treePts.size(); ++i) {
        const double sz = perMetre * (0.75 + 0.5 * unit(seed ^ 0x51ce, i));
        ON_Xform f = ON_Xform::TranslationTransformation(treePts[i] - ON_3dPoint::Origin);
        const double kind = unit(seed ^ 0x5bec, i);
        const int species = kind < 0.6 ? 0 : kind < 0.82 ? 2 : 1;  // broadleaf mostly, some columnar, a few conifers
        dn::nodes::recipe::tree3d(tb, f, sz, species, std::uint64_t(unit(seed ^ 0x70e, i) * 4294967295.0) * 2654435761ULL + i);
    }
    MeshBuilder pb;
    const ON_Color body[4] = {ON_Color(70, 74, 82), ON_Color(150, 70, 60), ON_Color(60, 90, 120), ON_Color(196, 186, 168)};
    for (size_t i = 0; i < walkers.size(); ++i) {
        const double hgt = perMetre * (1.62 + 0.2 * unit(seed ^ 0x4e1, i));
        const double turn = 2 * ON_PI * unit(seed ^ 0x7a, i);
        ON_Xform spin;
        spin.Rotation(turn, ON_3dVector::ZAxis, ON_3dPoint::Origin);
        ON_Xform f = ON_Xform::TranslationTransformation(walkers[i] - ON_3dPoint::Origin) * spin;
        dn::nodes::recipe::person3d(pb, f, hgt, body[i % 4]);
    }
    if (tb.mesh.m_F.Count()) tb.finish(), res.trees = tb.mesh;
    if (pb.mesh.m_F.Count()) pb.finish(), res.people = pb.mesh;
    res.treeCount = int(treePts.size()), res.peopleCount = int(walkers.size());
    return res;
}

const wchar_t* const kShowVertexColours = L"Sophicfire.ShowVertexColours";

std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>> vertexColourPieces(const std::shared_ptr<const ON_Geometry>& g)
{
    using Pieces = std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>>;
    const auto* mesh = g ? ON_Mesh::Cast(g.get()) : nullptr;
    if (!mesh || mesh->m_C.Count() != mesh->m_V.Count() || mesh->m_V.Count() == 0) return {};
    ON_wString probe;
    if (!g->GetUserString(kShowVertexColours, probe) || probe != L"1") return {};
    static std::mutex lock;
    static std::list<std::pair<std::weak_ptr<const ON_Geometry>, Pieces>> cache;
    {
        std::lock_guard<std::mutex> l(lock);
        for (const auto& [w, p] : cache)
            if (!w.expired() && w.lock() == g) return p;
    }
    std::map<unsigned, std::shared_ptr<ON_Mesh>> by;
    std::map<unsigned, ON_Color> colourOf;
    for (int f = 0; f < mesh->m_F.Count(); ++f) {
        const ON_Color c = mesh->m_C[mesh->m_F[f].vi[0]];
        const unsigned key = (unsigned(c.Red()) >> 3) << 10 | (unsigned(c.Green()) >> 3) << 5 | (unsigned(c.Blue()) >> 3);
        auto& m = by[key];
        if (!m) {
            m = std::make_shared<ON_Mesh>();
            m->m_V = mesh->m_V;
            if (mesh->HasVertexNormals()) m->m_N = mesh->m_N;
            colourOf[key] = c;
        }
        m->m_F.Append(mesh->m_F[f]);
    }
    Pieces out;
    for (auto& [k, m] : by) {
        m->Compact();
        if (!m->HasVertexNormals()) m->ComputeVertexNormals();
        out.push_back({colourOf[k], m});
    }
    std::lock_guard<std::mutex> l(lock);
    cache.push_front({g, out});
    while (cache.size() > 32) cache.pop_back();
    return out;
}

namespace {

class ScatterBrushCommand : public Command {
public:
    const char* name() const override { return "ScatterBrush"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        const auto ids = selectedMeshes(ctx.doc);
        if (ids.size() == 1) return take(ctx, ids[0]);
        if (ids.size() > 1) ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || (in.kind == Input::Kind::Enter && m_asking.empty() && m_id)) {
            if (!m_asking.empty() && in.kind == Input::Kind::Escape) return m_asking.clear(), cont(prompt());
            finishDrag(ctx);
            if (!m_id) return cancelled();
            std::string msg = m_strokes ? std::to_string(m_strokes) + (m_strokes == 1 ? " stroke." : " strokes.") : std::string();
            if (in.kind == Input::Kind::Enter && remembered().scatter) msg += (msg.empty() ? "" : " ") + scatter(ctx);
            return done(msg);
        }
        if (!m_asking.empty()) return answer(in);
        if (!m_id) {
            if (in.kind == Input::Kind::Text) return option(in.text) ? cont(prompt()) : cont(prompt(), "Unknown input: \"" + in.text + "\"");
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            const auto ids = selectedMeshes(ctx.doc);
            if (ids.empty()) return cancelled("No mesh selected.");
            if (ids.size() > 1) return cont(prompt(), "Select one mesh.");
            return take(ctx, ids[0]);
        }
        if (in.kind == Input::Kind::Text) {
            if (option(in.text)) return cont(prompt());
            // a typed point ("x,y,z"): one dab there
            if (const auto p = parsePoint(in.text, ON_Plane::World_xy, std::nullopt)) {
                Input d = Input::picked(*p);
                return input(ctx, d);
            }
            return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        }
        if (in.kind == Input::Kind::Drag) return drag(ctx, in);
        if (in.kind == Input::Kind::Point) {  // a typed or tested point: one dab there
            Input d = in;
            d.kind = Input::Kind::Drag;
            d.part = 0;
            m_typed = true;
            drag(ctx, d);
            d.part = 2;
            const Step s = drag(ctx, d);
            m_typed = false;
            return s;
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_id || !m_asking.empty() || !m_tree) return pv;
        const double r = remembered().size;
        pv.readout = "Density brush, size " + lengthText(ctx.doc, r) + ", strength " + num(remembered().strength);
        const auto hit = place(ctx, cursor);
        if (!hit) return pv;
        ON_3dVector n = m_tree->normal(hit->second);
        if (!n.Unitize()) n = ON_3dVector::ZAxis;
        ON_Plane pl(hit->first + n * (0.01 * r), n);
        PreviewPolyline ring;
        for (int k = 0; k <= 64; ++k) ring.push_back(pl.PointAt(r * std::cos(2 * ON_PI * k / 64), r * std::sin(2 * ON_PI * k / 64)));
        pv.shapes.push_back(ring);
        pv.markers.push_back(hit->first);
        return pv;
    }

private:
    ObjectId m_id = 0;
    std::shared_ptr<TriangleTree> m_tree;
    std::vector<int> m_faceOf;  // triangle -> face
    std::vector<ON_3dPoint> m_centres;
    BrushMesh m_mesh;
    std::vector<double> m_density;
    std::shared_ptr<const ON_Geometry> m_before;
    bool m_down = false, m_changed = false;
    ON_3dPoint m_last;
    int m_strokes = 0;
    bool m_typed = false;  // a typed or picked point: painted where it is, not under the mouse
    std::string m_asking;

    static std::vector<ObjectId> selectedMeshes(const Document& doc)
    {
        std::vector<ObjectId> ids;
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && ON_Mesh::Cast(o->geometry.get())) ids.push_back(id);
        return ids;
    }

    Step take(CommandContext& ctx, ObjectId id)
    {
        const Object* o = ctx.doc.find(id);
        const auto* m = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
        if (!m || m->m_F.Count() == 0) return cancelled("That is not a mesh.");
        m_id = id;
        ctx.doc.clearSelection();
        static_cast<ON_Mesh&>(m_mesh) = *m;
        // the density it already has, if any
        m_density.assign(size_t(m->m_F.Count()), 0.0);
        if (auto a = at::loadFromGeometry(*m))
            if (const at::Column* c = a->find("density"); c && c->domain == at::Domain::Face)
                for (size_t f = 0; f < m_density.size() && f < c->size(); ++f) m_density[f] = std::clamp(c->numberAt(f), 0.0, 1.0);
        std::vector<Triangle3> tris;
        m_faceOf.clear(), m_centres.clear();
        for (int f = 0; f < m->m_F.Count(); ++f) {
            const ON_MeshFace& F = m->m_F[f];
            const ON_3dPoint a(m->m_V[F.vi[0]]), b(m->m_V[F.vi[1]]), c(m->m_V[F.vi[2]]), d(m->m_V[F.vi[3]]);
            tris.push_back({a, b, c}), m_faceOf.push_back(f);
            if (F.IsQuad()) tris.push_back({a, c, d}), m_faceOf.push_back(f);
            m_centres.push_back(F.IsQuad() ? (a + b + c + d) / 4 : (a + b + c) / 3);
        }
        m_tree = std::make_shared<TriangleTree>(std::move(tris));
        if (!(remembered().size > 0)) {
            const ON_BoundingBox bb = m->BoundingBox();
            remembered().size = std::max(bb.Diagonal().Length() * 0.06, 1e-6);
        }
        colour();
        return cont(prompt());
    }

    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking + " <" + num(m_asking == "Size" ? remembered().size : m_asking == "Strength" ? remembered().strength : double(remembered().seed)) + ">";
            return p;
        }
        if (!m_id) {
            p.selectObjects = true;
            p.selectKinds = SelectMeshes;
            p.text = "Select the mesh to paint a density on (a site, a plaza). Press Enter when done";
            return p;
        }
        p.brushDrag = true;
        p.noSnap = true;
        p.text = "Drag on the mesh to paint where trees and people go (Shift wipes it off; [ and ] change the size). Press Enter to finish";
        p.options = {{"Size", num(remembered().size)}, {"Strength", num(remembered().strength)},
                     {"Scatter", remembered().scatter ? "Yes" : "No"}, {"Seed", std::to_string(remembered().seed)}};
        return p;
    }
    bool option(const std::string& text)
    {
        const auto eq = text.find('=');
        const std::string name = text.substr(0, eq), value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        if (isOption(name, "BrushSmaller") && name.size() > 5) return remembered().size /= 1.25, true;
        if (isOption(name, "BrushLarger") && name.size() > 5) return remembered().size *= 1.25, true;
        if (isOption(name, "Scatter") && name.size() >= 2) {
            if (value.empty()) remembered().scatter = !remembered().scatter;
            else if (isOption(value, "Yes")) remembered().scatter = true;
            else if (isOption(value, "No")) remembered().scatter = false;
            else return false;
            return true;
        }
        for (const char* o : {"Size", "Strength", "Seed"})
            if (isOption(name, o) && name.size() >= 2) {
                if (value.empty()) return m_asking = o, true;
                return setNumber(o, value);
            }
        return false;
    }
    bool setNumber(const std::string& which, const std::string& text)
    {
        const auto v = parseNumber(text);
        if (!v) return false;
        if (which == "Size") {
            if (!(*v > 0)) return false;
            remembered().size = *v;
        } else if (which == "Strength") {
            if (*v < 0 || *v > 1) return false;
            remembered().strength = *v;
        } else {
            if (*v < 0 || *v > 4e9) return false;
            remembered().seed = unsigned(*v);
        }
        return true;
    }
    Step answer(const Input& in)
    {
        if (in.kind == Input::Kind::Enter) return m_asking.clear(), cont(prompt());
        if (in.kind != Input::Kind::Text || !setNumber(m_asking, in.text))
            return cont(prompt(), m_asking == "Strength" ? "Type a number from 0 to 1." : "Type a number more than 0.");
        m_asking.clear();
        return cont(prompt());
    }

    // Where the brush is: the mouse ray's first hit on the mesh, else (typed or tested) the mesh's nearest point.
    std::optional<std::pair<ON_3dPoint, int>> place(const CommandContext& ctx, const ON_3dPoint& p) const
    {
        if (!m_tree) return std::nullopt;
        if (ctx.cursorRay && !m_typed) {
            double t = 0;
            int tri = -1;
            const ON_3dVector dir = ctx.cursorRay->to - ctx.cursorRay->from;
            if (m_tree->firstAlongLine(ctx.cursorRay->from, dir, t, &tri) && tri >= 0) return std::make_pair(ctx.cursorRay->from + t * dir, tri);
            return std::nullopt;
        }
        if (!p.IsValid()) return std::nullopt;
        const auto n = m_tree->nearest(p);
        if (n.triangle < 0) return std::nullopt;
        return std::make_pair(n.point, n.triangle);
    }

    // Paints along from -> to: every face whose centre is within the brush, softly towards its edge.
    bool dab(const ON_3dPoint& from, const ON_3dPoint& to, bool wipe)
    {
        const double r = remembered().size, s = remembered().strength;
        bool changed = false;
        const ON_Line seg(from, to);
        for (size_t f = 0; f < m_centres.size(); ++f) {
            double t = 0;
            seg.ClosestPointTo(m_centres[f], &t);
            const double d = m_centres[f].DistanceTo(seg.PointAt(std::clamp(t, 0.0, 1.0)));
            if (d >= r) continue;
            const double q = 1 - (d / r) * (d / r);
            const double amount = s * q * q;
            double& v = m_density[f];
            const double nv = std::clamp(wipe ? v - amount : v + amount * (1 - v) + amount * 0.25, 0.0, 1.0);
            if (nv != v) v = nv, changed = true;
        }
        return changed;
    }
    // The mesh's colours from the density (each point the mean of its faces) and the attribute written into it.
    void colour()
    {
        ON_Mesh& m = m_mesh;
        std::vector<double> sum(size_t(m.m_V.Count()), 0.0), cnt(size_t(m.m_V.Count()), 0.0);
        for (int f = 0; f < m.m_F.Count(); ++f) {
            const ON_MeshFace& F = m.m_F[f];
            const int n = F.IsQuad() ? 4 : 3;
            for (int k = 0; k < n; ++k) sum[size_t(F.vi[k])] += m_density[size_t(f)], cnt[size_t(F.vi[k])] += 1;
        }
        m.m_C.SetCount(0);
        for (int v = 0; v < m.m_V.Count(); ++v) m.m_C.Append(densityColour(cnt[size_t(v)] > 0 ? sum[size_t(v)] / cnt[size_t(v)] : 0));
        at::AttrPtr attrs = at::loadFromGeometry(m);
        auto col = at::makeColumn("density", at::Domain::Face, at::AType::Number, m_density.size());
        col->num = m_density;
        std::shared_ptr<const at::Attributes> a = attrs ? attrs->with(col) : std::make_shared<at::Attributes>()->with(col);
        at::storeInGeometry(m, a.get());
        m.SetUserString(kShowVertexColours, L"1");
    }

    Step drag(CommandContext& ctx, const Input& in)
    {
        if (in.part == 2) {
            finishDrag(ctx);
            return cont(prompt());
        }
        const auto hit = place(ctx, in.point);
        if (!hit) return cont(prompt(), in.part == 0 ? "Press on the mesh." : std::string());
        const bool wipe = (ctx.held() & CommandContext::HeldShift) != 0;
        if (!m_down) {
            const Object* o = ctx.doc.find(m_id);
            if (!o) return cancelled("The mesh is gone.");
            m_before = o->geometry;
            m_down = true, m_changed = false;
            m_last = hit->first;
        }
        if (dab(m_last, hit->first, wipe)) {
            m_changed = true;
            colour();
            ctx.doc.replace(m_id, m_mesh);  // not recorded (see finishDrag)
        }
        m_last = hit->first;
        return cont(prompt());
    }
    void finishDrag(CommandContext& ctx)
    {
        if (!m_down) return;
        m_down = false;
        if (!m_changed) return;
        Document& d = ctx.doc;
        if (m_before) d.replace(m_id, *m_before);
        d.beginUndo(name());
        d.replace(m_id, m_mesh);
        d.endUndo();
        m_before.reset();
        ++m_strokes;
    }

    std::string scatter(CommandContext& ctx)
    {
        Document& d = ctx.doc;
        const double perMetre = 1.0 / ON::UnitScale(d.units(), ON::LengthUnitSystem::Meters);
        ScatterResult r = scatterByDensity(m_mesh, m_density, perMetre, remembered().seed);
        d.beginUndo("ScatterBrush scatter");
        // the trees and people this mesh had from before go
        const std::string tag = std::to_string(m_id);
        std::vector<ObjectId> old;
        for (const Object& o : d.objects())
            for (const auto& kv : o.userStrings)
                if (kv.first == kScatterOf && kv.second == tag) old.push_back(o.id);
        for (ObjectId id : old) d.remove(id);
        const int layer = d.find(m_id) ? d.find(m_id)->layer : -1;
        auto put = [&](ON_Mesh& m, const char* nm) {
            if (m.m_F.Count() == 0) return;
            m.SetUserString(kShowVertexColours, L"1");
            const ObjectId id = d.add(m, layer);
            if (!id) return;
            d.setObjectName(id, nm);
            d.setObjectUserStrings(id, {{kScatterOf, tag}});
        };
        put(r.trees, "Trees");
        put(r.people, "People");
        d.endUndo();
        return std::to_string(r.treeCount) + " trees and " + std::to_string(r.peopleCount) + " people scattered by the painted density.";
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ScatterBrush", dn::ScatterBrushCommand())
