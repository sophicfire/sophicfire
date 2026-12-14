// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 43A: attributes and groups on geometry values (Attributes.h, docs/commands/nodes_attributes.md).
#include "core/nodes/Attributes.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <unordered_map>

#include "core/SubDNet.h"
#include "core/nodes/Json.h"

namespace dn::nodes::attr {

namespace {

std::atomic<long> g_live{0};

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
    return s.substr(i);
}

// ---- the holder an attributed geometry pointer shares its control block with
struct Holder {
    GeomPtr geom;
    AttrPtr attrs;
};
struct HolderDeleter {
    Holder* h = nullptr;
    void operator()(Holder* p) const { delete p; }
};

const Holder* holderOf(const GeomPtr& g)
{
    if (!g) return nullptr;
    const HolderDeleter* d = std::get_deleter<HolderDeleter>(g);
    return d ? d->h : nullptr;
}

}  // namespace

// ---------------------------------------------------------------- words

const char* domainWord(Domain d)
{
    switch (d) {
    case Domain::Point: return "point";
    case Domain::Vertex: return "corner";
    case Domain::Face: return "face";
    case Domain::Edge: return "edge";
    case Domain::Detail: return "whole";
    }
    return "point";
}

std::optional<Domain> readDomain(const std::string& text)
{
    const std::string t = lower(text);
    if (t == "point" || t == "points" || t == "pt") return Domain::Point;
    if (t == "corner" || t == "corners" || t == "vertex" || t == "vertices") return Domain::Vertex;
    if (t == "face" || t == "faces" || t == "prim" || t == "primitive" || t == "primitives") return Domain::Face;
    if (t == "edge" || t == "edges") return Domain::Edge;
    if (t == "whole" || t == "detail" || t == "object" || t == "global") return Domain::Detail;
    return std::nullopt;
}

const char* typeWord(AType t)
{
    switch (t) {
    case AType::Number: return "number";
    case AType::Integer: return "integer";
    case AType::Vector: return "vector";
    case AType::Text: return "text";
    case AType::Colour: return "colour";
    case AType::Flag: return "group";
    }
    return "number";
}

std::optional<AType> readType(const std::string& text)
{
    const std::string t = lower(text);
    if (t == "number" || t == "float" || t == "double" || t == "real") return AType::Number;
    if (t == "integer" || t == "int") return AType::Integer;
    if (t == "vector" || t == "point" || t == "vec") return AType::Vector;
    if (t == "text" || t == "string") return AType::Text;
    if (t == "colour" || t == "color") return AType::Colour;
    if (t == "group" || t == "flag") return AType::Flag;
    return std::nullopt;
}

// ---------------------------------------------------------------- columns

size_t Column::size() const
{
    switch (type) {
    case AType::Number: return num.size();
    case AType::Integer: return ints.size();
    case AType::Vector: return vec.size();
    case AType::Text: return txt.size();
    case AType::Colour: return col.size();
    case AType::Flag: return flag.size();
    }
    return 0;
}

Value Column::value(size_t i) const
{
    if (i >= size()) return {};
    switch (type) {
    case AType::Number: return Value::number(num[i]);
    case AType::Integer: return Value::integer(ints[i]);
    case AType::Vector: return Value::vector(vec[i]);
    case AType::Text: return Value::text(txt[i]);
    case AType::Colour: return Value::colour(col[i]);
    case AType::Flag: return Value::boolean(flag[i] != 0);
    }
    return {};
}

bool Column::set(size_t i, const Value& v)
{
    if (i >= size()) return false;
    switch (type) {
    case AType::Number: {
        const auto c = convert(v, Type::Number);
        if (!c || !c->asNumber()) return false;
        num[i] = *c->asNumber();
        return true;
    }
    case AType::Integer: {
        if (const double* d = v.asNumber()) {
            ints[i] = (long long)std::llround(*d);
            return true;
        }
        const auto c = convert(v, Type::Integer);
        if (!c || !c->asInteger()) return false;
        ints[i] = *c->asInteger();
        return true;
    }
    case AType::Vector: {
        if (const double* d = v.asNumber()) {
            vec[i] = ON_3dVector(*d, *d, *d);
            return true;
        }
        const auto c = convert(v, Type::Vector);
        if (!c || !c->asVector()) return false;
        vec[i] = *c->asVector();
        return true;
    }
    case AType::Text: txt[i] = toText(v); return true;
    case AType::Colour: {
        if (const ON_Color* c = v.asColour()) {
            col[i] = *c;
            return true;
        }
        const auto c = readColour(toText(v));
        if (!c) return false;
        col[i] = *c;
        return true;
    }
    case AType::Flag: {
        const auto c = convert(v, Type::Boolean);
        if (!c || !c->asBoolean()) return false;
        flag[i] = *c->asBoolean() ? 1 : 0;
        return true;
    }
    }
    return false;
}

void Column::resize(size_t n)
{
    switch (type) {
    case AType::Number: num.resize(n, 0.0); break;
    case AType::Integer: ints.resize(n, 0); break;
    case AType::Vector: vec.resize(n, ON_3dVector::ZeroVector); break;
    case AType::Text: txt.resize(n); break;
    case AType::Colour: col.resize(n, ON_Color(0, 0, 0)); break;
    case AType::Flag: flag.resize(n, 0); break;
    }
}

double Column::numberAt(size_t i) const
{
    if (i >= size()) return 0;
    switch (type) {
    case AType::Number: return num[i];
    case AType::Integer: return double(ints[i]);
    case AType::Vector: return vec[i].Length();
    case AType::Text: return readNumber(txt[i]).value_or(0.0);
    case AType::Colour: return (col[i].Red() + col[i].Green() + col[i].Blue()) / (3.0 * 255.0);
    case AType::Flag: return flag[i] ? 1.0 : 0.0;
    }
    return 0;
}

void Column::copyFrom(size_t i, const Column& s, size_t from)
{
    if (s.type != type || i >= size() || from >= s.size()) return;
    switch (type) {
    case AType::Number: num[i] = s.num[from]; break;
    case AType::Integer: ints[i] = s.ints[from]; break;
    case AType::Vector: vec[i] = s.vec[from]; break;
    case AType::Text: txt[i] = s.txt[from]; break;
    case AType::Colour: col[i] = s.col[from]; break;
    case AType::Flag: flag[i] = s.flag[from]; break;
    }
}

Attributes::Attributes() { ++g_live; }
Attributes::Attributes(const Attributes& o) : columns(o.columns) { ++g_live; }
Attributes::~Attributes() { --g_live; }

long liveAttributeSets() { return g_live.load(std::memory_order_relaxed); }

const Column* Attributes::find(const std::string& name) const
{
    for (const ColumnPtr& c : columns)
        if (c && c->name == name) return c.get();
    return nullptr;
}

ColumnPtr Attributes::findPtr(const std::string& name) const
{
    for (const ColumnPtr& c : columns)
        if (c && c->name == name) return c;
    return nullptr;
}

std::shared_ptr<Attributes> Attributes::with(ColumnPtr c) const
{
    auto a = std::make_shared<Attributes>(*this);
    for (ColumnPtr& x : a->columns)
        if (x->name == c->name) {
            x = std::move(c);
            return a;
        }
    a->columns.push_back(std::move(c));
    return a;
}

std::shared_ptr<Attributes> Attributes::without(const std::string& name) const
{
    auto a = std::make_shared<Attributes>(*this);
    a->columns.erase(std::remove_if(a->columns.begin(), a->columns.end(), [&](const ColumnPtr& c) { return c->name == name; }), a->columns.end());
    return a;
}

std::shared_ptr<Column> makeColumn(const std::string& name, Domain d, AType t, size_t n, const Value* fill)
{
    auto c = std::make_shared<Column>();
    c->name = name;
    c->domain = d;
    c->type = t;
    c->resize(n);
    if (fill && !fill->empty() && n > 0) {
        c->set(0, *fill);
        for (size_t i = 1; i < n; ++i) c->copyFrom(i, *c, 0);
    }
    return c;
}

// ---------------------------------------------------------------- the holder

AttrPtr attributesOf(const GeomPtr& g)
{
    if (g_live.load(std::memory_order_relaxed) == 0) return nullptr;
    const Holder* h = holderOf(g);
    return h ? h->attrs : nullptr;
}

AttrPtr attributesOf(const Value& v)
{
    const auto* g = v.asGeometry();
    return g ? attributesOf(*g) : nullptr;
}

GeomPtr bareGeometry(const GeomPtr& g)
{
    const Holder* h = holderOf(g);
    return h ? h->geom : g;
}

GeomPtr withAttributes(const GeomPtr& g, AttrPtr a)
{
    GeomPtr base = bareGeometry(g);
    if (!base || !a) return base;
    auto* h = new Holder{base, std::move(a)};
    std::shared_ptr<Holder> keep(h, HolderDeleter{h});
    return GeomPtr(keep, h->geom.get());
}

Value withAttributes(const Value& v, AttrPtr a)
{
    const auto* g = v.asGeometry();
    if (!g || !*g) return v;
    return Value::geometry(withAttributes(*g, std::move(a)));
}

// ---------------------------------------------------------------- elements

namespace {

// Every geometry as points, faces (point loops) and edges (point pairs), with each face's edges.
struct Net {
    std::vector<ON_3dPoint> pts;
    std::vector<std::vector<int>> faces;
    std::vector<std::pair<int, int>> edges;
    std::vector<std::vector<int>> faceEdges;  // per face, its edges' numbers
    std::vector<ON_3dPoint> faceCentre;       // when not the mean of the points (breps)
    std::vector<ON_3dVector> faceNormal;      // when not the polygon's (breps)
    bool curve = false, closedCurve = false;
    bool valid = false;
};

ON_3dVector newell(const std::vector<ON_3dPoint>& pts, const std::vector<int>& F)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < F.size(); ++i) {
        const ON_3dPoint a = pts[size_t(F[i])], b = pts[size_t(F[(i + 1) % F.size()])];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    n.Unitize();
    return n;
}

// Edges by first meeting, with each face's edges.
void edgesOfFaces(Net& n)
{
    std::unordered_map<unsigned long long, int> at;
    at.reserve(n.faces.size() * 2);
    n.faceEdges.assign(n.faces.size(), {});
    for (size_t f = 0; f < n.faces.size(); ++f) {
        const auto& F = n.faces[f];
        for (size_t i = 0; i < F.size(); ++i) {
            int a = F[i], b = F[(i + 1) % F.size()];
            if (a == b) continue;
            if (a > b) std::swap(a, b);
            const unsigned long long key = (unsigned long long)(unsigned)a << 32 | (unsigned)b;
            auto [it, fresh] = at.emplace(key, int(n.edges.size()));
            if (fresh) n.edges.emplace_back(a, b);
            n.faceEdges[f].push_back(it->second);
        }
    }
}

Net meshNet(const ON_Mesh& m)
{
    Net n;
    n.valid = true;
    const int vc = m.VertexCount();
    n.pts.resize(size_t(vc));
    for (int i = 0; i < vc; ++i) n.pts[size_t(i)] = m.Vertex(i);
    n.faces.reserve(size_t(m.FaceCount()));
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        if (F.IsQuad()) n.faces.push_back({F.vi[0], F.vi[1], F.vi[2], F.vi[3]});
        else n.faces.push_back({F.vi[0], F.vi[1], F.vi[2]});
    }
    edgesOfFaces(n);
    return n;
}

Net subdNetOf(const ON_SubD& s)
{
    Net n;
    n.valid = true;
    SubDNet net = subdNet(s);
    n.pts = std::move(net.pts);
    n.faces = std::move(net.faces);
    // The SubD nodes' edge numbers (SubDNet::edges, sorted), each face's edges by them.
    std::map<std::pair<int, int>, int> at;
    for (const auto& F : n.faces)
        for (size_t i = 0; i < F.size(); ++i) at.emplace(SubDNet::key(F[i], F[(i + 1) % F.size()]), 0);
    int k = 0;
    for (auto& [e, idx] : at) {
        idx = k++;
        n.edges.push_back(e);
    }
    n.faceEdges.assign(n.faces.size(), {});
    for (size_t f = 0; f < n.faces.size(); ++f) {
        const auto& F = n.faces[f];
        for (size_t i = 0; i < F.size(); ++i) n.faceEdges[f].push_back(at[SubDNet::key(F[i], F[(i + 1) % F.size()])]);
    }
    return n;
}

Net brepNet(const ON_Brep& b)
{
    Net n;
    n.valid = true;
    n.pts.resize(size_t(b.m_V.Count()));
    for (int i = 0; i < b.m_V.Count(); ++i) n.pts[size_t(i)] = b.m_V[i].point;
    for (int i = 0; i < b.m_E.Count(); ++i) n.edges.emplace_back(b.m_E[i].m_vi[0], b.m_E[i].m_vi[1]);
    n.faces.resize(size_t(b.m_F.Count()));
    n.faceEdges.resize(size_t(b.m_F.Count()));
    n.faceCentre.resize(size_t(b.m_F.Count()));
    n.faceNormal.resize(size_t(b.m_F.Count()));
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const ON_BrepFace& F = b.m_F[f];
        if (const ON_BrepLoop* L = F.OuterLoop())
            for (int t = 0; t < L->m_ti.Count(); ++t) {
                const ON_BrepTrim& T = b.m_T[L->m_ti[t]];
                if (T.m_vi[0] >= 0) n.faces[size_t(f)].push_back(T.m_vi[0]);
            }
        for (int l = 0; l < F.m_li.Count(); ++l) {
            const ON_BrepLoop& L = b.m_L[F.m_li[l]];
            for (int t = 0; t < L.m_ti.Count(); ++t)
                if (const int e = b.m_T[L.m_ti[t]].m_ei; e >= 0) n.faceEdges[size_t(f)].push_back(e);
        }
        const ON_BoundingBox box = F.BoundingBox();
        n.faceCentre[size_t(f)] = box.IsValid() ? box.Center() : ON_3dPoint::Origin;
        ON_3dVector nrm(0, 0, 1);
        if (const ON_Surface* s = F.SurfaceOf()) {
            const ON_Interval u = s->Domain(0), v = s->Domain(1);
            nrm = s->NormalAt(u.Mid(), v.Mid());
            if (F.m_bRev) nrm.Reverse();
        }
        n.faceNormal[size_t(f)] = nrm;
    }
    return n;
}

Net curveNet(const ON_Curve& c)
{
    Net n;
    n.valid = true;
    n.curve = true;
    ON_NurbsCurve nc;
    if (c.GetNurbForm(nc) > 0) {
        n.pts.resize(size_t(nc.CVCount()));
        for (int i = 0; i < nc.CVCount(); ++i) nc.GetCV(i, n.pts[size_t(i)]);
    }
    for (size_t i = 0; i + 1 < n.pts.size(); ++i) n.edges.emplace_back(int(i), int(i + 1));
    n.closedCurve = c.IsClosed();
    return n;
}

Net netOf(const ON_Geometry& g)
{
    if (const ON_Mesh* m = ON_Mesh::Cast(&g)) return meshNet(*m);
    if (const ON_SubD* s = ON_SubD::Cast(&g)) return subdNetOf(*s);
    if (const ON_Brep* b = ON_Brep::Cast(&g)) return brepNet(*b);
    if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) {
        std::unique_ptr<ON_Brep> b(e->BrepForm());
        if (b) return brepNet(*b);
        return {};
    }
    if (const ON_Surface* sf = ON_Surface::Cast(&g)) {  // a surface counts as its one-face brep
        std::unique_ptr<ON_Brep> b(sf->BrepForm());
        if (b) return brepNet(*b);
        return {};
    }
    if (const ON_Curve* c = ON_Curve::Cast(&g)) return curveNet(*c);
    if (const ON_PointCloud* pc = ON_PointCloud::Cast(&g)) {
        Net n;
        n.valid = true;
        n.pts.assign(pc->m_P.Array(), pc->m_P.Array() + pc->m_P.Count());
        return n;
    }
    if (const ON_Point* p = ON_Point::Cast(&g)) {
        Net n;
        n.valid = true;
        n.pts = {p->point};
        return n;
    }
    return {};
}

// Card 43B: a mesh's net is kept (the last few, by the mesh's address and a checksum of its points and faces), so the
// nodes and the element code asking for positions, normals and neighbours of the same mesh build it once.
std::shared_ptr<const Net> sharedNet(const ON_Geometry& g)
{
    const ON_Mesh* m = ON_Mesh::Cast(&g);
    if (!m || m->VertexCount() < 1024) return std::make_shared<const Net>(netOf(g));
    struct Entry {
        const void* at;
        int nv, nf;
        ON__UINT32 crc;
        std::shared_ptr<const Net> net;
    };
    static std::mutex mu;
    static std::vector<Entry> kept;
    ON__UINT32 crc = ON_CRC32(0, sizeof(ON_3fPoint) * size_t(m->m_V.Count()), m->m_V.Array());
    crc = ON_CRC32(crc, sizeof(ON_MeshFace) * size_t(m->m_F.Count()), m->m_F.Array());
    if (m->HasDoublePrecisionVertices()) crc = ON_CRC32(crc, sizeof(ON_3dPoint) * size_t(m->m_dV.Count()), m->m_dV.Array());
    {
        std::lock_guard<std::mutex> lock(mu);
        for (const Entry& e : kept)
            if (e.at == m && e.nv == m->VertexCount() && e.nf == m->FaceCount() && e.crc == crc) return e.net;
    }
    auto net = std::make_shared<const Net>(netOf(g));
    std::lock_guard<std::mutex> lock(mu);
    kept.insert(kept.begin(), Entry{m, m->VertexCount(), m->FaceCount(), crc, net});
    if (kept.size() > 4) kept.pop_back();
    return net;
}

size_t cornerCount(const Net& n)
{
    size_t k = 0;
    for (const auto& F : n.faces) k += F.size();
    return k;
}

ON_3dPoint faceCentreOf(const Net& n, size_t f)
{
    if (f < n.faceCentre.size()) return n.faceCentre[f];
    ON_3dPoint c(0, 0, 0);
    const auto& F = n.faces[f];
    for (int i : F) c += n.pts[size_t(i)];
    return F.empty() ? c : c / double(F.size());
}

ON_3dVector faceNormalOf(const Net& n, size_t f)
{
    if (f < n.faceNormal.size()) return n.faceNormal[f];
    return newell(n.pts, n.faces[f]);
}

}  // namespace

size_t elementCount(const ON_Geometry& g, Domain d)
{
    if (d == Domain::Detail) return 1;
    // Quick ones without building the net.
    if (const ON_Mesh* m = ON_Mesh::Cast(&g)) {
        if (d == Domain::Point) return size_t(m->VertexCount());
        if (d == Domain::Face) return size_t(m->FaceCount());
        if (d == Domain::Vertex) {
            size_t k = 0;
            for (int f = 0; f < m->FaceCount(); ++f) k += m->m_F[f].IsQuad() ? 4 : 3;
            return k;
        }
    }
    if (const ON_Brep* b = ON_Brep::Cast(&g)) {
        if (d == Domain::Point) return size_t(b->m_V.Count());
        if (d == Domain::Face) return size_t(b->m_F.Count());
        if (d == Domain::Edge) return size_t(b->m_E.Count());
    }
    if (const ON_PointCloud* pc = ON_PointCloud::Cast(&g)) return d == Domain::Point ? size_t(pc->PointCount()) : 0;
    if (ON_Point::Cast(&g)) return d == Domain::Point ? 1 : 0;
    const auto netHeld = sharedNet(g);
    const Net& n = *netHeld;
    if (!n.valid) return 0;
    switch (d) {
    case Domain::Point: return n.pts.size();
    case Domain::Face: return n.faces.size();
    case Domain::Vertex: return cornerCount(n);
    case Domain::Edge: return n.edges.size();
    case Domain::Detail: return 1;
    }
    return 0;
}

bool hasDomain(const ON_Geometry& g, Domain d) { return elementCount(g, d) > 0; }

std::vector<ON_3dPoint> elementPositions(const ON_Geometry& g, Domain d)
{
    std::vector<ON_3dPoint> out;
    if (d == Domain::Detail) {
        ON_BoundingBox box;
        g.GetBoundingBox(box);
        out.push_back(box.IsValid() ? box.Center() : ON_3dPoint::Origin);
        return out;
    }
    if (const ON_Mesh* m = ON_Mesh::Cast(&g); m && d == Domain::Point) {  // card 43B: no net needed
        out.resize(size_t(m->VertexCount()));
        for (int i = 0; i < m->VertexCount(); ++i) out[size_t(i)] = m->Vertex(i);
        return out;
    }
    const auto netHeld = sharedNet(g);
    const Net& n = *netHeld;
    switch (d) {
    case Domain::Point: return n.pts;
    case Domain::Face:
        out.reserve(n.faces.size());
        for (size_t f = 0; f < n.faces.size(); ++f) out.push_back(faceCentreOf(n, f));
        break;
    case Domain::Vertex:
        out.reserve(cornerCount(n));
        for (const auto& F : n.faces)
            for (int i : F) out.push_back(n.pts[size_t(i)]);
        break;
    case Domain::Edge:
        out.reserve(n.edges.size());
        for (const auto& [a, b] : n.edges) out.push_back((n.pts[size_t(a)] + n.pts[size_t(b)]) * 0.5);
        break;
    case Domain::Detail: break;
    }
    return out;
}

std::vector<ON_3dVector> elementNormals(const ON_Geometry& g, Domain d)
{
    if (const ON_Mesh* m = ON_Mesh::Cast(&g); m && d == Domain::Point && m->HasVertexNormals()) {  // card 43B: no net needed
        std::vector<ON_3dVector> out(size_t(m->VertexCount()));
        for (size_t i = 0; i < out.size(); ++i) out[i] = ON_3dVector(m->m_N[int(i)]);
        return out;
    }
    // Card 44A: a point cloud's own normals (a scattered cloud's), when it has them.
    if (const ON_PointCloud* pc = ON_PointCloud::Cast(&g); pc && d == Domain::Point && pc->HasPointNormals()) {
        std::vector<ON_3dVector> out(size_t(pc->PointCount()));
        for (size_t i = 0; i < out.size(); ++i) out[i] = pc->m_N[int(i)];
        return out;
    }
    const auto netHeld = sharedNet(g);
    const Net& n = *netHeld;
    std::vector<ON_3dVector> fn(n.faces.size());
    for (size_t f = 0; f < n.faces.size(); ++f) fn[f] = faceNormalOf(n, f);
    std::vector<ON_3dVector> out;
    switch (d) {
    case Domain::Face: return fn;
    case Domain::Point: {
        out.assign(n.pts.size(), ON_3dVector::ZeroVector);
        if (const ON_Mesh* m = ON_Mesh::Cast(&g); m && m->HasVertexNormals()) {
            for (size_t i = 0; i < out.size(); ++i) out[i] = ON_3dVector(m->m_N[int(i)]);
            return out;
        }
        for (size_t f = 0; f < n.faces.size(); ++f)
            for (int i : n.faces[f]) out[size_t(i)] += fn[f];
        for (auto& v : out) v.Unitize();
        return out;
    }
    case Domain::Vertex:
        for (size_t f = 0; f < n.faces.size(); ++f)
            for (size_t k = 0; k < n.faces[f].size(); ++k) out.push_back(fn[f]);
        return out;
    case Domain::Edge: {
        out.assign(n.edges.size(), ON_3dVector::ZeroVector);
        for (size_t f = 0; f < n.faceEdges.size(); ++f)
            for (int e : n.faceEdges[f]) out[size_t(e)] += fn[f];
        for (auto& v : out) v.Unitize();
        return out;
    }
    case Domain::Detail: {
        ON_3dVector s(0, 0, 0);
        for (const auto& v : fn) s += v;
        s.Unitize();
        out.push_back(s);
        return out;
    }
    }
    return out;
}

std::vector<std::vector<int>> elementPoints(const ON_Geometry& g, Domain d)
{
    const auto netHeld = sharedNet(g);
    const Net& n = *netHeld;
    std::vector<std::vector<int>> out;
    switch (d) {
    case Domain::Point:
        out.resize(n.pts.size());
        for (size_t i = 0; i < out.size(); ++i) out[i] = {int(i)};
        break;
    case Domain::Face: return n.faces;
    case Domain::Vertex:
        for (const auto& F : n.faces)
            for (int i : F) out.push_back({i});
        break;
    case Domain::Edge:
        for (const auto& [a, b] : n.edges) out.push_back({a, b});
        break;
    case Domain::Detail: {
        std::vector<int> all(n.pts.size());
        for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
        out.push_back(std::move(all));
        break;
    }
    }
    return out;
}

std::vector<std::vector<int>> elementNeighbours(const ON_Geometry& g, Domain d)
{
    const auto netHeld = sharedNet(g);
    const Net& n = *netHeld;
    std::vector<std::vector<int>> out;
    auto addPair = [&](int a, int b) {
        if (a == b) return;
        auto& A = out[size_t(a)];
        if (std::find(A.begin(), A.end(), b) == A.end()) A.push_back(b);
        auto& B = out[size_t(b)];
        if (std::find(B.begin(), B.end(), a) == B.end()) B.push_back(a);
    };
    switch (d) {
    case Domain::Point:
        out.resize(n.pts.size());
        for (const auto& [a, b] : n.edges) addPair(a, b);
        if (n.curve && n.closedCurve && n.pts.size() > 2) addPair(0, int(n.pts.size() - 1));
        if (n.edges.empty() && !n.curve && n.pts.size() > 1) {  // a point cloud: its six nearest
            NearestPoints near(n.pts);
            for (size_t i = 0; i < n.pts.size(); ++i)
                for (int j : near.nearestK(n.pts[i], 7))
                    if (j != int(i)) addPair(int(i), j);
        }
        break;
    case Domain::Face: {
        out.resize(n.faces.size());
        std::vector<std::vector<int>> facesOfEdge(n.edges.size());
        for (size_t f = 0; f < n.faceEdges.size(); ++f)
            for (int e : n.faceEdges[f]) facesOfEdge[size_t(e)].push_back(int(f));
        for (const auto& fs : facesOfEdge)
            for (size_t i = 0; i < fs.size(); ++i)
                for (size_t j = i + 1; j < fs.size(); ++j) addPair(fs[i], fs[j]);
        break;
    }
    case Domain::Edge: {
        out.resize(n.edges.size());
        std::vector<std::vector<int>> edgesOfPoint(n.pts.size());
        for (size_t e = 0; e < n.edges.size(); ++e) {
            edgesOfPoint[size_t(n.edges[e].first)].push_back(int(e));
            edgesOfPoint[size_t(n.edges[e].second)].push_back(int(e));
        }
        for (const auto& es : edgesOfPoint)
            for (size_t i = 0; i < es.size(); ++i)
                for (size_t j = i + 1; j < es.size(); ++j) addPair(es[i], es[j]);
        break;
    }
    case Domain::Vertex: {
        out.resize(cornerCount(n));
        std::vector<std::vector<int>> cornersOfPoint(n.pts.size());
        int k = 0;
        for (const auto& F : n.faces)
            for (int i : F) cornersOfPoint[size_t(i)].push_back(k++);
        for (const auto& cs : cornersOfPoint)
            for (size_t i = 0; i < cs.size(); ++i)
                for (size_t j = i + 1; j < cs.size(); ++j) addPair(cs[i], cs[j]);
        break;
    }
    case Domain::Detail: out.resize(1); break;
    }
    return out;
}

std::vector<unsigned char> boundaryElements(const ON_Geometry& g, Domain d)
{
    const auto netHeld = sharedNet(g);
    const Net& n = *netHeld;
    std::vector<int> faceCount(n.edges.size(), 0);
    for (const auto& fe : n.faceEdges)
        for (int e : fe) ++faceCount[size_t(e)];
    std::vector<unsigned char> edgeOpen(n.edges.size(), 0);
    for (size_t e = 0; e < n.edges.size(); ++e) edgeOpen[e] = n.curve ? 0 : (faceCount[e] == 1 ? 1 : 0);
    std::vector<unsigned char> out;
    switch (d) {
    case Domain::Edge: return edgeOpen;
    case Domain::Point:
        out.assign(n.pts.size(), 0);
        for (size_t e = 0; e < n.edges.size(); ++e)
            if (edgeOpen[e]) out[size_t(n.edges[e].first)] = out[size_t(n.edges[e].second)] = 1;
        if (n.curve && !n.closedCurve && !out.empty()) out.front() = out.back() = 1;
        return out;
    case Domain::Face:
        out.assign(n.faces.size(), 0);
        for (size_t f = 0; f < n.faceEdges.size(); ++f)
            for (int e : n.faceEdges[f])
                if (edgeOpen[size_t(e)]) out[f] = 1;
        return out;
    case Domain::Vertex: {
        std::vector<unsigned char> pt(n.pts.size(), 0);
        for (size_t e = 0; e < n.edges.size(); ++e)
            if (edgeOpen[e]) pt[size_t(n.edges[e].first)] = pt[size_t(n.edges[e].second)] = 1;
        for (const auto& F : n.faces)
            for (int i : F) out.push_back(pt[size_t(i)]);
        return out;
    }
    case Domain::Detail: {
        bool any = false;
        for (unsigned char c : edgeOpen) any = any || c;
        out.push_back(any ? 1 : 0);
        return out;
    }
    }
    return out;
}

AttrPtr fitted(const ON_Geometry& g, const AttrPtr& a, std::vector<std::string>* dropped)
{
    if (!a) return a;
    size_t count[5] = {0, 0, 0, 0, 0};
    bool known[5] = {false, false, false, false, false};
    bool all = true;
    for (const ColumnPtr& c : a->columns) {
        const int d = int(c->domain);
        if (!known[d]) {
            count[d] = elementCount(g, c->domain);
            known[d] = true;
        }
        if (c->size() != count[d] || count[d] == 0) all = false;
    }
    if (all) return a;
    auto out = std::make_shared<Attributes>();
    for (const ColumnPtr& c : a->columns) {
        if (c->size() == count[int(c->domain)] && count[int(c->domain)] > 0) out->columns.push_back(c);
        else if (dropped) dropped->push_back(c->name);
    }
    return out;
}

// ---------------------------------------------------------------- carrying over

AttrPtr carry(const std::vector<GeomPtr>& sources, size_t pairWith, const ON_Geometry& dst, bool& byNearest, std::vector<std::string>& dropped,
              bool share)
{
    byNearest = false;
    // Only geometry with elements takes attributes (not a transform's holder, text, an annotation ...).
    if (!ON_Mesh::Cast(&dst) && !ON_SubD::Cast(&dst) && !ON_Brep::Cast(&dst) && !ON_Extrusion::Cast(&dst) && !ON_Surface::Cast(&dst) &&
        !ON_Curve::Cast(&dst) && !ON_PointCloud::Cast(&dst) && !ON_Point::Cast(&dst))
        return nullptr;
    std::vector<std::pair<const ON_Geometry*, AttrPtr>> src;
    for (const GeomPtr& g : sources)
        if (AttrPtr a = attributesOf(g); a && !a->empty()) src.emplace_back(g.get(), std::move(a));
    if (src.empty()) return nullptr;
    // The same elements: shared as they are.
    const std::pair<const ON_Geometry*, AttrPtr>* pair = pairWith < src.size() ? &src[pairWith] : src.size() == 1 ? &src[0] : nullptr;
    if (share && pair && pair->first->ObjectType() == dst.ObjectType()) {
        size_t count[5];
        bool known[5] = {false, false, false, false, false};
        bool same = true;
        for (const ColumnPtr& c : pair->second->columns) {
            const int d = int(c->domain);
            if (!known[d]) {
                count[d] = elementCount(dst, c->domain);
                known[d] = true;
            }
            if (count[d] != c->size()) {
                same = false;
                break;
            }
        }
        if (same) return pair->second;
    }
    // Else from the nearest element of any source, domain by domain.
    struct Want {
        std::string name;
        Domain domain;
        AType type;
    };
    // Between kinds of geometry (a mesh's edges as curves, a solid's bounding box as points) only the whole's attributes
    // go, and the points' into a point cloud; within a kind (surfaces, meshes, SubDs and solids are one) all of them.
    auto family = [](const ON_Geometry& g) {
        if (ON_Curve::Cast(&g)) return 1;
        if (ON_PointCloud::Cast(&g) || ON_Point::Cast(&g)) return 2;
        return 0;
    };
    const int dstFamily = family(dst);
    std::vector<Want> wants;
    for (const auto& [g, a] : src)
        for (const ColumnPtr& c : a->columns) {
            if (family(*g) != dstFamily && c->domain != Domain::Detail && !(dstFamily == 2 && c->domain == Domain::Point)) continue;
            if (std::none_of(wants.begin(), wants.end(), [&](const Want& w) { return w.name == c->name; }))
                wants.push_back({c->name, c->domain, c->type});
        }
    if (wants.empty()) return nullptr;
    auto out = std::make_shared<Attributes>();
    for (int di = 0; di < 5; ++di) {
        const Domain d = Domain(di);
        std::vector<const Want*> here;
        for (const Want& w : wants)
            if (w.domain == d) here.push_back(&w);
        if (here.empty()) continue;
        const size_t n = elementCount(dst, d);
        if (n == 0) {
            for (const Want* w : here) dropped.push_back(w->name);
            continue;
        }
        std::vector<std::shared_ptr<Column>> cols;
        for (const Want* w : here) cols.push_back(makeColumn(w->name, d, w->type, n));
        if (d == Domain::Detail) {
            for (auto& c : cols)
                for (const auto& [g, a] : src)
                    if (const Column* s = a->find(c->name); s && s->type == c->type && s->domain == d) {
                        c->copyFrom(0, *s, 0);
                        break;
                    }
        } else {
            std::vector<ON_3dPoint> pts;
            std::vector<std::pair<int, int>> owner;  // (source, element)
            for (size_t s = 0; s < src.size(); ++s) {
                bool has = false;
                for (const Want* w : here)
                    if (const Column* c = src[s].second->find(w->name); c && c->domain == d) has = true;
                if (!has) continue;
                std::vector<ON_3dPoint> p = elementPositions(*src[s].first, d);
                for (size_t i = 0; i < p.size(); ++i) {
                    pts.push_back(p[i]);
                    owner.emplace_back(int(s), int(i));
                }
            }
            const NearestPoints near(pts);
            const std::vector<ON_3dPoint> at = elementPositions(dst, d);
            std::vector<std::vector<const Column*>> srcCols(src.size(), std::vector<const Column*>(cols.size(), nullptr));
            for (size_t s = 0; s < src.size(); ++s)
                for (size_t k = 0; k < cols.size(); ++k)
                    if (const Column* c = src[s].second->find(cols[k]->name); c && c->domain == d && c->type == cols[k]->type) srcCols[s][k] = c;
            for (size_t i = 0; i < at.size() && i < n; ++i) {
                const int j = near.nearest(at[i]);
                if (j < 0) continue;
                const auto [s, e] = owner[size_t(j)];
                for (size_t k = 0; k < cols.size(); ++k)
                    if (const Column* c = srcCols[size_t(s)][k]) cols[k]->copyFrom(i, *c, size_t(e));
            }
        }
        for (auto& c : cols) out->columns.push_back(std::move(c));
    }
    // Keep the sources' column order.
    std::vector<ColumnPtr> ordered;
    for (const Want& w : wants)
        if (ColumnPtr c = out->findPtr(w.name)) ordered.push_back(std::move(c));
    out->columns = std::move(ordered);
    byNearest = true;
    return out;
}

// ---------------------------------------------------------------- nearest points

NearestPoints::NearestPoints(std::vector<ON_3dPoint> pts) : m_pts(std::move(pts))
{
    m_idx.resize(m_pts.size());
    for (size_t i = 0; i < m_idx.size(); ++i) m_idx[i] = int(i);
    build(0, int(m_idx.size()), 0);
}

void NearestPoints::build(int lo, int hi, int depth)
{
    if (hi - lo <= 8) return;
    const int axis = depth % 3, mid = (lo + hi) / 2;
    std::nth_element(m_idx.begin() + lo, m_idx.begin() + mid, m_idx.begin() + hi,
                     [&](int a, int b) { return m_pts[size_t(a)][axis] < m_pts[size_t(b)][axis]; });
    build(lo, mid, depth + 1);
    build(mid + 1, hi, depth + 1);
}

void NearestPoints::search(int lo, int hi, int depth, const ON_3dPoint& p, int& best, double& bestD) const
{
    if (hi - lo <= 8) {
        for (int i = lo; i < hi; ++i) {
            const double d = p.DistanceToSquared(m_pts[size_t(m_idx[size_t(i)])]);
            if (d < bestD || (d == bestD && m_idx[size_t(i)] < best)) {
                bestD = d;
                best = m_idx[size_t(i)];
            }
        }
        return;
    }
    const int axis = depth % 3, mid = (lo + hi) / 2;
    const ON_3dPoint& m = m_pts[size_t(m_idx[size_t(mid)])];
    const double dm = p.DistanceToSquared(m);
    if (dm < bestD || (dm == bestD && m_idx[size_t(mid)] < best)) {
        bestD = dm;
        best = m_idx[size_t(mid)];
    }
    const double diff = p[axis] - m[axis];
    const bool left = diff < 0;
    if (left) search(lo, mid, depth + 1, p, best, bestD);
    else search(mid + 1, hi, depth + 1, p, best, bestD);
    if (diff * diff <= bestD) {
        if (left) search(mid + 1, hi, depth + 1, p, best, bestD);
        else search(lo, mid, depth + 1, p, best, bestD);
    }
}

int NearestPoints::nearest(const ON_3dPoint& p) const
{
    if (m_pts.empty()) return -1;
    int best = -1;
    double bestD = ON_DBL_MAX;
    search(0, int(m_idx.size()), 0, p, best, bestD);
    return best;
}

// Card 43B: the k nearest by the tree (it was a sort of every point: point-cloud neighbours were quadratic). The order is
// the same as that sort's: by distance, then by number.
void NearestPoints::searchK(int lo, int hi, int depth, const ON_3dPoint& p, size_t k, std::vector<std::pair<double, int>>& heap, double bound) const
{
    auto offer = [&](int idx) {
        const double d = p.DistanceToSquared(m_pts[size_t(idx)]);
        if (d > bound) return;
        const std::pair<double, int> e(d, idx);
        if (heap.size() < k) {
            heap.push_back(e);
            std::push_heap(heap.begin(), heap.end());
        } else if (e < heap.front()) {
            std::pop_heap(heap.begin(), heap.end());
            heap.back() = e;
            std::push_heap(heap.begin(), heap.end());
        }
    };
    if (hi - lo <= 8) {
        for (int i = lo; i < hi; ++i) offer(m_idx[size_t(i)]);
        return;
    }
    const int axis = depth % 3, mid = (lo + hi) / 2;
    const ON_3dPoint& m = m_pts[size_t(m_idx[size_t(mid)])];
    offer(m_idx[size_t(mid)]);
    const double diff = p[axis] - m[axis];
    const bool left = diff < 0;
    if (left) searchK(lo, mid, depth + 1, p, k, heap, bound);
    else searchK(mid + 1, hi, depth + 1, p, k, heap, bound);
    const double worst = heap.size() < k ? bound : std::min(bound, heap.front().first);
    if (diff * diff <= worst) {
        if (left) searchK(mid + 1, hi, depth + 1, p, k, heap, bound);
        else searchK(lo, mid, depth + 1, p, k, heap, bound);
    }
}

std::vector<int> NearestPoints::nearestK(const ON_3dPoint& p, int k) const { return within(p, ON_DBL_MAX, k); }

std::vector<int> NearestPoints::within(const ON_3dPoint& p, double radius, int k) const
{
    std::vector<int> out;
    if (k <= 0 || m_pts.empty()) return out;
    std::vector<std::pair<double, int>> heap;
    heap.reserve(size_t(std::min<size_t>(size_t(k), m_pts.size())));
    const double bound = radius >= ON_DBL_MAX / 2 ? ON_DBL_MAX : radius * radius;
    searchK(0, int(m_idx.size()), 0, p, size_t(k), heap, bound);
    std::sort(heap.begin(), heap.end());
    out.reserve(heap.size());
    for (const auto& e : heap) out.push_back(e.second);
    return out;
}

// ---------------------------------------------------------------- file text

namespace {

const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string b64(const void* data, size_t n)
{
    const unsigned char* p = static_cast<const unsigned char*>(data);
    std::string out;
    out.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        const unsigned v = unsigned(p[i]) << 16 | (i + 1 < n ? unsigned(p[i + 1]) << 8 : 0) | (i + 2 < n ? unsigned(p[i + 2]) : 0);
        out += kB64[(v >> 18) & 63];
        out += kB64[(v >> 12) & 63];
        out += i + 1 < n ? kB64[(v >> 6) & 63] : '=';
        out += i + 2 < n ? kB64[v & 63] : '=';
    }
    return out;
}

bool unb64(const std::string& s, std::vector<unsigned char>& out)
{
    int map[256];
    std::fill(std::begin(map), std::end(map), -1);
    for (int i = 0; i < 64; ++i) map[(unsigned char)kB64[i]] = i;
    out.clear();
    unsigned v = 0;
    int bits = 0;
    for (char ch : s) {
        if (ch == '=') break;
        const int x = map[(unsigned char)ch];
        if (x < 0) return false;
        v = (v << 6) | unsigned(x);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((unsigned char)((v >> bits) & 0xff));
        }
    }
    return true;
}

template <class T>
bool fromBytes(const std::vector<unsigned char>& b, std::vector<T>& out, size_t n)
{
    if (b.size() != n * sizeof(T)) return false;
    out.resize(n);
    if (n) std::memcpy(out.data(), b.data(), b.size());
    return true;
}

}  // namespace

std::string toFileText(const Attributes& a)
{
    json::Value root = json::Value::object();
    root.set("version", json::Value::number(1));
    json::Value cols = json::Value::array();
    for (const ColumnPtr& c : a.columns) {
        json::Value o = json::Value::object();
        o.set("name", json::Value::string(c->name));
        o.set("domain", json::Value::string(domainWord(c->domain)));
        o.set("type", json::Value::string(typeWord(c->type)));
        o.set("count", json::Value::number(double(c->size())));
        switch (c->type) {
        case AType::Number: o.set("data", json::Value::string(b64(c->num.data(), c->num.size() * sizeof(double)))); break;
        case AType::Integer: o.set("data", json::Value::string(b64(c->ints.data(), c->ints.size() * sizeof(long long)))); break;
        case AType::Vector: {
            std::vector<double> d;
            d.reserve(c->vec.size() * 3);
            for (const auto& v : c->vec) d.insert(d.end(), {v.x, v.y, v.z});
            o.set("data", json::Value::string(b64(d.data(), d.size() * sizeof(double))));
            break;
        }
        case AType::Colour: {
            std::vector<unsigned> d;
            for (const auto& v : c->col) d.push_back(unsigned(v));
            o.set("data", json::Value::string(b64(d.data(), d.size() * sizeof(unsigned))));
            break;
        }
        case AType::Flag: o.set("data", json::Value::string(b64(c->flag.data(), c->flag.size()))); break;
        case AType::Text: {
            json::Value t = json::Value::array();
            for (const auto& s : c->txt) t.push(json::Value::string(s));
            o.set("data", std::move(t));
            break;
        }
        }
        cols.push(std::move(o));
    }
    root.set("columns", std::move(cols));
    return json::write(root);
}

AttrPtr fromFileText(const std::string& text, std::string* why)
{
    const auto root = json::parse(text, why);
    if (!root || !root->isObject()) return nullptr;
    const json::Value* cols = root->get("columns");
    if (!cols || !cols->isArray()) {
        if (why) *why = "no columns";
        return nullptr;
    }
    auto out = std::make_shared<Attributes>();
    for (const json::Value& o : cols->items) {
        const auto d = readDomain(o.str("domain"));
        const auto t = readType(o.str("type"));
        const double cn = o.num("count", -1);
        if (!d || !t || cn < 0) continue;
        const size_t n = size_t(cn);
        auto c = makeColumn(o.str("name"), *d, *t, 0);
        const json::Value* data = o.get("data");
        if (!data) continue;
        bool ok = false;
        if (*t == AType::Text) {
            if (data->isArray() && data->items.size() == n) {
                for (const auto& s : data->items) c->txt.push_back(s.s);
                ok = true;
            }
        } else if (data->isString()) {
            std::vector<unsigned char> b;
            if (unb64(data->s, b)) switch (*t) {
                case AType::Number: ok = fromBytes(b, c->num, n); break;
                case AType::Integer: ok = fromBytes(b, c->ints, n); break;
                case AType::Flag: ok = fromBytes(b, c->flag, n); break;
                case AType::Vector: {
                    std::vector<double> v;
                    ok = fromBytes(b, v, n * 3);
                    if (ok)
                        for (size_t i = 0; i < n; ++i) c->vec.emplace_back(v[3 * i], v[3 * i + 1], v[3 * i + 2]);
                    break;
                }
                case AType::Colour: {
                    std::vector<unsigned> v;
                    ok = fromBytes(b, v, n);
                    if (ok)
                        for (unsigned x : v) c->col.push_back(ON_Color(x));
                    break;
                }
                case AType::Text: break;
                }
        }
        if (ok && !c->name.empty()) out->columns.push_back(std::move(c));
    }
    return out;
}

void storeInGeometry(ON_Geometry& g, const Attributes* a)
{
    if (!a || a->empty()) {
        g.SetUserString(kUserStringKey, nullptr);
        return;
    }
    const std::string t = toFileText(*a);
    g.SetUserString(kUserStringKey, ON_wString(t.c_str()));
}

AttrPtr loadFromGeometry(const ON_Geometry& g, std::vector<std::string>* dropped)
{
    ON_wString w;
    if (!g.GetUserString(kUserStringKey, w) || w.IsEmpty()) return nullptr;
    const ON_String s(w);
    AttrPtr a = fromFileText(std::string(s.Array(), size_t(s.Length())));
    if (!a || a->empty()) return nullptr;
    return fitted(g, a, dropped);
}

}  // namespace dn::nodes::attr
