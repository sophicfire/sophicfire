// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/TraceryPanels.h"

#include <algorithm>
#include <cmath>

#include "core/Document.h"
#include "core/Meshing.h"
#include "core/TraceryArches.h"
#include "core/TraceryBars.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryMotifs.h"
#include "core/TraceryMouldings.h"
#include "core/TraceryPattern.h"
#include "core/TracerySolid.h"

namespace dn::tracery {

namespace {

// A curve's points for a picture or a ghost: a line's two ends, others close enough to read as smooth.
std::vector<ON_3dPoint> pointsAlong(const ON_Curve& c, int arcSteps)
{
    std::vector<ON_3dPoint> out;
    const int spans = c.SpanCount();
    std::vector<double> t(size_t(std::max(spans, 0)) + 1);
    if (spans < 1 || !c.GetSpanVector(t.data())) return out;
    ON_NurbsCurve n;
    for (int i = 0; i < spans; ++i) {
        const ON_3dPoint a = c.PointAt(t[size_t(i)]), b = c.PointAt(t[size_t(i) + 1]), m = c.PointAt((t[size_t(i)] + t[size_t(i) + 1]) / 2);
        const bool straight = ON_Line(a, b).DistanceTo(m) <= 1e-6 * std::max(a.DistanceTo(b), 1e-12);
        const int steps = straight ? 1 : arcSteps;
        for (int k = i ? 1 : 0; k <= steps; ++k) out.push_back(c.PointAt(t[size_t(i)] + (t[size_t(i) + 1] - t[size_t(i)]) * k / steps));
    }
    return out;
}

panel::Row::Picture barsPicture(const MotifSpec& s)
{
    panel::Row::Picture p;
    p.fill = true;
    const auto g = motifGraph(s, "Picture");
    if (!g) return p;
    const Evaluation e = evaluate(*g);
    std::string why;
    if (const auto b = makeBars(*g, e, 1e-3, why))
        for (int i = 0; i < b->m_L.Count(); ++i) {
            std::vector<ON_2dPoint> loop;
            const ON_BrepLoop& l = b->m_L[i];
            for (int k = 0; k < l.m_ti.Count(); ++k) {
                const ON_BrepTrim& tr = b->m_T[l.m_ti[k]];
                if (tr.m_ei < 0) continue;
                auto pts = pointsAlong(b->m_E[tr.m_ei], 10);
                if (tr.m_bRev3d) std::reverse(pts.begin(), pts.end());
                for (const auto& q : pts) loop.emplace_back(q.x, q.y);
            }
            if (loop.size() > 2) p.lines.push_back(std::move(loop));
        }
    return p;
}

panel::Row::Picture graphPicture(const std::optional<Graph>& g, const char* only = nullptr)
{
    panel::Row::Picture p;
    if (!g) return p;
    for (const ProductResult& r : evaluate(*g).products) {
        if (only && r.name != only) continue;
        for (const ProductCurve& c : r.curves) {
            std::vector<ON_2dPoint> l;
            for (const auto& q : pointsAlong(toNurbs(*g, c), 10)) l.emplace_back(q.x, q.y);
            p.lines.push_back(std::move(l));
        }
    }
    return p;
}

MotifSpec pictureSpec()
{
    MotifSpec s;
    s.size = 100, s.bar = 9, s.depth = 0, s.layers = 1;
    return s;
}

}  // namespace

namespace panel {

Row slider(const char* option, const char* label, const char* tip, double lo, double hi, int decimals, const char* zero)
{
    Row r;
    r.kind = Row::Kind::Slider, r.option = option, r.label = label, r.tip = tip;
    r.lo = r.min = lo, r.hi = hi, r.max = 1e9, r.decimals = decimals, r.zero = zero;
    if (decimals == 0) r.max = std::max(hi, lo);
    return r;
}

Row length(const char* option, const char* label, const char* tip, double most, bool zeroOk, const char* zero)
{
    most = std::max(most, 1e-6);
    const int decimals = std::clamp(2 - int(std::floor(std::log10(most))) + 0, 0, 6);
    Row r = slider(option, label, tip, zeroOk ? 0 : most / 100, most, std::max(decimals, 1), zero);
    if (!zeroOk) r.min = most / 10000;
    r.max = 1e9;
    return r;
}

Row choice(const char* option, const char* label, const char* tip, std::vector<std::string> choices, std::vector<std::string> names)
{
    Row r;
    r.kind = Row::Kind::Choice, r.option = option, r.label = label, r.tip = tip, r.choices = std::move(choices), r.names = std::move(names);
    return r;
}

Row toggle(const char* option, const char* label, const char* tip)
{
    Row r;
    r.kind = Row::Kind::Toggle, r.option = option, r.label = label, r.tip = tip;
    return r;
}

Row gallery(const char* option, const char* label, const char* tip, std::vector<std::string> choices, std::shared_ptr<const std::vector<Row::Picture>> pictures, std::vector<std::string> names)
{
    Row r = choice(option, label, tip, std::move(choices), std::move(names));
    r.kind = Row::Kind::Gallery, r.pictures = std::move(pictures);
    return r;
}

std::shared_ptr<const PanelSpec> panel(const char* command, const char* title, const char* icon, std::vector<Row> rows, std::string hint)
{
    auto p = std::make_shared<PanelSpec>();
    p->command = command, p->title = title, p->icon = std::string(":/assets/icons/") + icon + ".svg";
    p->rows = std::move(rows), p->hint = std::move(hint);
    return p;
}

std::shared_ptr<const std::vector<Row::Picture>> framePictures()
{
    static const auto all = [] {
        auto v = std::make_shared<std::vector<Row::Picture>>();
        for (const std::string& f : frameNames()) {
            MotifSpec s = pictureSpec();
            s.frame = f, s.motif = "none";
            if (f == "rectangle") s.height = 130;
            v->push_back(barsPicture(s));
        }
        return v;
    }();
    return all;
}

std::shared_ptr<const std::vector<Row::Picture>> motifPictures()
{
    static const auto all = [] {
        auto v = std::make_shared<std::vector<Row::Picture>>();
        for (const std::string& m : motifNames()) {
            MotifSpec s = pictureSpec();
            s.motif = m;
            s.count = m == "mouchettes" ? 3 : m == "star" || m == "petals" ? 6 : m == "fill" ? 3 : 4;
            if (m == "fill") s.levels = 1, s.bar = 6;
            v->push_back(barsPicture(s));
        }
        return v;
    }();
    return all;
}

std::shared_ptr<const std::vector<Row::Picture>> motifExamplePictures()
{
    static const auto all = [] {
        auto v = std::make_shared<std::vector<Row::Picture>>();
        for (const std::string& n : motifExampleNames()) {
            MotifSpec s = motifExample(n).value_or(pictureSpec());
            s.depth = 0, s.layers = 1;
            v->push_back(barsPicture(s));
        }
        return v;
    }();
    return all;
}

std::shared_ptr<const std::vector<Row::Picture>> archPictures()
{
    static const auto all = [] {
        auto v = std::make_shared<std::vector<Row::Picture>>();
        for (const std::string& t : archTypes()) {
            ArchSpec s;
            s.type = t;
            v->push_back(graphPicture(archGraph(s, "Picture")));
        }
        return v;
    }();
    return all;
}

std::shared_ptr<const std::vector<Row::Picture>> mouldingPictures()
{
    static const auto all = [] {
        auto v = std::make_shared<std::vector<Row::Picture>>();
        for (const std::string& n : mouldingProfiles()) {
            MouldingSpec s;
            s.profile = n;
            v->push_back(graphPicture(mouldingGraph(s, "Picture"), "section"));
            v->back().fill = true;
        }
        return v;
    }();
    return all;
}

}  // namespace panel

void Ghost::add(const ON_Brep& b, const ON_Color& color)
{
    MeshSettings m;  // coarser than the object will be: it is made again at every change
    if (const ON_BoundingBox box = b.BoundingBox(); box.IsValid()) m.maxDeviation = std::max(m.maxDeviation, 4e-4 * box.Diagonal().Length());
    meshes.push_back({std::make_shared<DisplayMesh>(meshBrep(b, m)), color});
    for (int i = 0; i < b.m_E.Count(); ++i) add(static_cast<const ON_Curve&>(b.m_E[i]));
}

void Ghost::add(const ON_Mesh& m, const ON_Color& color)
{
    auto d = std::make_shared<DisplayMesh>();
    for (int i = 0; i < m.VertexCount(); ++i) d->vertices.push_back(m.Vertex(i));
    const bool normals = m.HasVertexNormals();
    d->normals.resize(d->vertices.size(), ON_3dVector::ZeroVector);
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        d->faces.push_back({f.vi[0], f.vi[1], f.vi[2], f.vi[3]});
        if (!normals) {
            const ON_3dVector n = ON_CrossProduct(d->vertices[size_t(f.vi[2])] - d->vertices[size_t(f.vi[0])], d->vertices[size_t(f.vi[3])] - d->vertices[size_t(f.vi[1])]);
            for (int k = 0; k < (f.IsQuad() ? 4 : 3); ++k) d->normals[size_t(f.vi[k])] += n;
        }
    }
    for (int i = 0; i < m.VertexCount(); ++i) {
        if (normals) d->normals[size_t(i)] = ON_3dVector(m.m_N[i]);
        else d->normals[size_t(i)].Unitize();
    }
    meshes.push_back({std::move(d), color});
}

void Ghost::add(const ON_Curve& c)
{
    if (auto p = pointsAlong(c, 12); p.size() > 1) lines.push_back(std::move(p));
}

void Ghost::show(Preview& pv, const ON_Xform* move) const
{
    for (const Preview::Mesh& m : meshes) {
        if (!move) {
            pv.meshes.push_back(m);
            continue;
        }
        auto d = std::make_shared<DisplayMesh>(*m.mesh);
        for (auto& q : d->vertices) q.Transform(*move);
        for (auto& n : d->normals) n.Transform(*move), n.Unitize();
        pv.meshes.push_back({std::move(d), m.color, m.line});
    }
    for (PreviewPolyline l : lines) {
        if (move)
            for (auto& q : l) q.Transform(*move);
        pv.shapes.push_back(std::move(l));
    }
}

void Covered::hide(Document& doc, const std::vector<std::uint64_t>& ids)
{
    for (std::uint64_t id : ids)
        if (const Object* o = doc.find(id); o && !o->hidden) {
            const bool locked = o->locked;
            m_ids.emplace_back(id, locked);
            doc.setState(id, true, locked);
        }
}

void Covered::show(Document& doc)
{
    for (const auto& [id, locked] : m_ids)
        if (doc.find(id)) doc.setState(id, false, locked);
    m_ids.clear();
}

std::optional<std::pair<std::string, std::string>> traceryAgainCommand(const Document& doc, std::uint64_t id)
{
    const Object* o = doc.find(id);
    if (!o) return std::nullopt;
    auto note = [&](const char* key) {
        for (const auto& [k, v] : o->userStrings)
            if (k == key) return v;
        return std::string();
    };
    if (const std::string n = note(kSolidKey); !n.empty()) return std::pair<std::string, std::string>{"TracerySolid", "Solid=" + n};
    if (std::string n = note(kPatternKey); !n.empty()) return std::pair<std::string, std::string>{"TraceryField", "Edit=" + n.substr(0, n.find('|'))};
    std::string g = note(kBarsKey);
    if (g.empty()) g = productOf(doc, id).first;
    if (g.empty() || !barsOf(doc, g)) return std::nullopt;
    const auto graph = loadGraph(doc, g);
    if (!graph || !specOf(*graph)) return std::nullopt;
    return std::pair<std::string, std::string>{"Tracery", "Edit=" + g};
}

}  // namespace dn::tracery
