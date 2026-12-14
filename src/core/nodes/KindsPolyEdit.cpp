// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44B (docs/commands/nodes_poly_edit.md): polygon edits on groups (Extrude Faces, Inset Faces, Bevel, Bridge
// Groups, Split Faces), Repair Mesh, and Split by Value. Each takes a mesh or a SubD (its control net) with the groups and
// attributes of card 43A, edits the faces or edges of a group (PolyEdit.h), and hands every new point, face and corner
// the attributes of the element it came from (exactly, not by nearest); edge attributes follow by nearest. The faces an
// edit makes go into groups named on the node (the extruded tops, the sides ...), so the next node can pick them.
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "core/PolyEdit.h"
#include "core/PolyMesh.h"
#include "core/SubDNet.h"
#include "core/Tr.h"
#include "core/nodes/AttrOps.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::nodes::attr;

// ---- in: a mesh or SubD as a PolyEdit, with how the input's elements are numbered
struct EditIn {
    GeomPtr g;
    AttrPtr a;  // never null
    const ON_Mesh* mesh = nullptr;
    const ON_SubD* subd = nullptr;
    PolyEdit e;
    std::vector<int> toPt;                    // input point (element number) -> pm point
    std::vector<std::vector<int>> facePts;    // input face -> its corners as input points (element numbers)
    std::vector<size_t> cornerBase;           // input face -> number of its first corner
    SubDNet net;                              // SubD: the input net (creases, corners)
};

bool readIn(const Data& d, EditIn& in, bool weld, std::string& error)
{
    const Value* v = d.empty() ? nullptr : &d[0];
    const auto* gp = v ? v->asGeometry() : nullptr;
    if (!gp || !*gp) {
        error = tr("Geometry takes a mesh or a SubD.");
        return false;
    }
    in.g = *gp;
    in.a = attributesOf(*gp);
    if (!in.a) in.a = std::make_shared<Attributes>();
    PolyMesh& pm = in.e.pm;
    if ((in.mesh = ON_Mesh::Cast(in.g.get()))) {
        const ON_Mesh& m = *in.mesh;
        const int nv = m.VertexCount();
        in.toPt.assign(size_t(nv), -1);
        std::vector<int> src;
        if (weld) {
            const ON_MeshTopology& top = m.Topology();
            if (top.m_topv_map.Count() != nv) {
                error = tr("The mesh's points could not be read.");
                return false;
            }
            for (int t = 0; t < top.m_topv.Count(); ++t) {
                pm.v.push_back(m.Vertex(top.m_topv[t].m_vi[0]));
                src.push_back(top.m_topv[t].m_vi[0]);
            }
            for (int i = 0; i < nv; ++i) in.toPt[size_t(i)] = top.m_topv_map[i];
        } else {
            for (int i = 0; i < nv; ++i) {
                pm.v.push_back(m.Vertex(i));
                src.push_back(i);
                in.toPt[size_t(i)] = i;
            }
        }
        size_t base = 0;
        for (int f = 0; f < m.FaceCount(); ++f) {
            const ON_MeshFace& F = m.m_F[f];
            std::vector<int> c = F.IsQuad() ? std::vector<int>{F.vi[0], F.vi[1], F.vi[2], F.vi[3]} : std::vector<int>{F.vi[0], F.vi[1], F.vi[2]};
            in.facePts.push_back(c);
            in.cornerBase.push_back(base);
            base += c.size();
            for (int& x : c) x = in.toPt[size_t(x)];
            pm.f.push_back(c);
        }
        in.e.begin();
        in.e.ptSrc = src;
    } else if ((in.subd = ON_SubD::Cast(in.g.get()))) {
        in.net = subdNet(*in.subd);
        pm.v = in.net.pts;
        pm.f = in.net.faces;
        size_t base = 0;
        for (const auto& F : pm.f) {
            in.facePts.push_back(F);
            in.cornerBase.push_back(base);
            base += F.size();
        }
        in.toPt.resize(pm.v.size());
        for (size_t i = 0; i < pm.v.size(); ++i) in.toPt[i] = int(i);
        in.e.begin();
    } else {
        error = tr("Geometry takes a mesh or a SubD (this is a %1).", geometryKind(*in.g));
        return false;
    }
    if (pm.f.empty()) {
        error = tr("The geometry has no faces.");
        return false;
    }
    return true;
}

// The group's flags and domain; "" = every face.
bool groupIn(const EditIn& in, const std::string& name, Domain& d, std::vector<unsigned char>& flags, std::string& error)
{
    if (name.empty()) {
        d = Domain::Face;
        flags.assign(in.e.pm.f.size(), 1);
        return true;
    }
    const Column* c = in.a->find(name);
    if (!c) {
        std::string have;
        for (const ColumnPtr& col : in.a->columns)
            if (col->isGroup()) have += (have.empty() ? "" : ", ") + col->name;
        error = have.empty() ? tr("There is no group \"%1\" on this geometry (it has no groups).", name)
                             : tr("There is no group \"%1\" on this geometry (its groups: %2).", name, have);
        return false;
    }
    d = c->domain;
    flags.resize(c->size());
    for (size_t i = 0; i < flags.size(); ++i) flags[i] = c->isGroup() ? c->flag[i] : (c->numberAt(i) != 0 ? 1 : 0);
    return true;
}

// Faces from a group: a face group as it is; a point group: faces whose points are all in it; corners: faces with one in it.
bool faceSelection(const EditIn& in, const std::string& name, std::vector<unsigned char>& sel, std::string& error)
{
    Domain d;
    std::vector<unsigned char> f;
    if (!groupIn(in, name, d, f, error)) return false;
    const size_t nf = in.e.pm.f.size();
    sel.assign(nf, 0);
    if (d == Domain::Face) {
        for (size_t i = 0; i < nf && i < f.size(); ++i) sel[i] = f[i];
    } else if (d == Domain::Point) {
        for (size_t i = 0; i < nf; ++i) {
            bool all = true;
            for (int p : in.facePts[i]) all = all && size_t(p) < f.size() && f[size_t(p)];
            sel[i] = all;
        }
    } else if (d == Domain::Vertex) {
        for (size_t i = 0; i < nf; ++i)
            for (size_t k = 0; k < in.facePts[i].size(); ++k)
                if (in.cornerBase[i] + k < f.size() && f[in.cornerBase[i] + k]) sel[i] = 1;
    } else {
        error = tr("Group \"%1\" is on edges: this node takes a face group (or a point group).", name);
        return false;
    }
    if (std::none_of(sel.begin(), sel.end(), [](unsigned char c) { return c != 0; })) {
        error = tr("Group \"%1\" has no faces in it.", name);
        return false;
    }
    return true;
}

// Edges from a group, as point pairs of the edit's points: an edge group as it is; a face group: the edges round its
// regions (where a face of the group meets one that is not).
bool edgeSelection(const EditIn& in, const std::string& name, std::vector<EdgeKey>& edges, bool facesBorder, std::string& error)
{
    Domain d;
    std::vector<unsigned char> f;
    if (!groupIn(in, name, d, f, error)) return false;
    edges.clear();
    if (d == Domain::Edge) {
        const auto ends = elementPoints(*in.g, Domain::Edge);
        for (size_t i = 0; i < ends.size() && i < f.size(); ++i)
            if (f[i] && ends[i].size() == 2) {
                const int a = in.toPt[size_t(ends[i][0])], b = in.toPt[size_t(ends[i][1])];
                if (a != b) edges.push_back(edgeKey(a, b));
            }
        std::sort(edges.begin(), edges.end());
        edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    } else if (facesBorder) {
        std::vector<unsigned char> sel;
        if (!faceSelection(in, name, sel, error)) return false;
        edges = regionBorderEdges(in.e.pm, sel);
    } else {
        error = tr("Group \"%1\" is not on edges: this takes an edge group.", name);
        return false;
    }
    if (edges.empty()) {
        error = tr("Group \"%1\" gives no edges.", name);
        return false;
    }
    return true;
}

// ---- out: the edited mesh or SubD with its attributes
struct OutMaps {
    std::vector<int> pointOf;  // output point -> pm point
    std::vector<int> faceOf;   // output face -> pm face
    std::vector<std::vector<int>> facePts;  // output face -> its corners as output points
};

GeomPtr makeOut(const EditIn& in, OutMaps& m, std::string& error)
{
    const PolyMesh& pm = in.e.pm;
    if (pm.f.empty()) {
        error = tr("Nothing is left.");
        return nullptr;
    }
    if (in.subd) {
        SubDNet net;
        net.pts = pm.v;
        net.faces = pm.f;
        // Creases and corners stay where their points are the input's own, unmoved.
        std::set<EdgeKey> now;
        for (const auto& F : pm.f)
            for (size_t i = 0; i < F.size(); ++i) now.insert(edgeKey(F[i], F[(i + 1) % F.size()]));
        std::vector<int> origOf(pm.v.size(), -1);
        for (size_t p = 0; p < pm.v.size(); ++p) {
            const int s = in.e.ptSrc[p];
            if (s >= 0 && size_t(s) < in.net.pts.size() && in.net.pts[size_t(s)].DistanceTo(pm.v[p]) < 1e-12) origOf[p] = s;
        }
        std::map<int, std::vector<int>> byOrig;
        for (size_t p = 0; p < pm.v.size(); ++p)
            if (origOf[p] >= 0) byOrig[origOf[p]].push_back(int(p));
        for (const EdgeKey& k : now)
            if (origOf[size_t(k.first)] >= 0 && origOf[size_t(k.second)] >= 0 && in.net.isCrease(origOf[size_t(k.first)], origOf[size_t(k.second)]))
                net.creases.insert(k);
        for (int c : in.net.corners)
            for (int p : byOrig[c]) net.corners.insert(p);
        std::string why;
        std::unique_ptr<ON_SubD> s = subdOfNet(net, in.subd, &why);
        if (!s) {
            error = why.empty() ? tr("The SubD could not be made from the edited net.") : tr("The SubD could not be made from the edited net: %1", why);
            return nullptr;
        }
        for (size_t p = 0; p < pm.v.size(); ++p) m.pointOf.push_back(int(p));
        for (size_t f = 0; f < pm.f.size(); ++f) m.faceOf.push_back(int(f));
        m.facePts = pm.f;
        return GeomPtr(s.release());
    }
    auto mesh = std::make_shared<ON_Mesh>(meshFromPoly(pm));
    for (size_t p = 0; p < pm.v.size(); ++p) m.pointOf.push_back(int(p));
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const auto& F = pm.f[f];
        if (F.size() <= 4) {
            m.faceOf.push_back(int(f));
            continue;
        }
        std::vector<ON_3dPoint> corners;
        for (int c : F) corners.push_back(pm.v[size_t(c)]);
        bool centre = false;
        const auto tris = ngonTriangles(corners, &centre);
        for (size_t t = 0; t < tris.size(); ++t) m.faceOf.push_back(int(f));
        if (centre) m.pointOf.push_back(F[0]);  // the fan's middle point: the face's first corner's values
    }
    if (int(m.faceOf.size()) != mesh->FaceCount() || int(m.pointOf.size()) != mesh->VertexCount()) {
        error = tr("The edited mesh's faces could not be matched to the faces they came from.");
        return nullptr;
    }
    for (int f = 0; f < mesh->FaceCount(); ++f) {
        const ON_MeshFace& F = mesh->m_F[f];
        m.facePts.push_back(F.IsQuad() ? std::vector<int>{F.vi[0], F.vi[1], F.vi[2], F.vi[3]} : std::vector<int>{F.vi[0], F.vi[1], F.vi[2]});
    }
    return mesh;
}

// The attributes of the result: points, faces and corners from the elements they came from; edges by nearest; the
// whole as it was; `groups` (role -> group name) as new face groups; `leave`: a face group that keeps only the faces
// it had (the faces an edit made leave it).
AttrPtr outAttributes(const EditIn& in, const GeomPtr& outG, const OutMaps& m, const std::vector<std::pair<std::string, std::string>>& groups,
                      const std::string& leave)
{
    const PolyEdit& e = in.e;
    auto out = std::make_shared<Attributes>();
    auto edgesOnly = std::make_shared<Attributes>();
    const size_t nf = m.faceOf.size();
    std::vector<unsigned char> made(e.pm.f.size(), 0);
    for (const auto& [name, flags] : e.roles)
        if (name != "top" && name != "inner")
            for (size_t f = 0; f < flags.size(); ++f) made[f] = made[f] || flags[f];
    for (const ColumnPtr& c : in.a->columns) {
        switch (c->domain) {
        case Domain::Detail: out->columns.push_back(c); break;
        case Domain::Edge: edgesOnly->columns.push_back(c); break;
        case Domain::Point: {
            auto n = makeColumn(c->name, c->domain, c->type, m.pointOf.size());
            for (size_t i = 0; i < m.pointOf.size(); ++i) {
                const int s = e.ptSrc[size_t(m.pointOf[i])];
                if (s >= 0 && size_t(s) < c->size()) n->copyFrom(i, *c, size_t(s));
            }
            out->columns.push_back(n);
            break;
        }
        case Domain::Face: {
            auto n = makeColumn(c->name, c->domain, c->type, nf);
            for (size_t i = 0; i < nf; ++i) {
                const int pf = m.faceOf[i];
                const int s = e.pm.parent[size_t(pf)];
                if (s >= 0 && size_t(s) < c->size()) n->copyFrom(i, *c, size_t(s));
                if (c->isGroup() && c->name == leave && made[size_t(pf)]) n->flag[i] = 0;
            }
            out->columns.push_back(n);
            break;
        }
        case Domain::Vertex: {
            size_t total = 0;
            for (const auto& F : m.facePts) total += F.size();
            auto n = makeColumn(c->name, c->domain, c->type, total);
            size_t k = 0;
            for (size_t i = 0; i < nf; ++i) {
                const int s = e.pm.parent[size_t(m.faceOf[i])];
                for (int op : m.facePts[i]) {
                    const int pmPoint = m.pointOf[size_t(op)];
                    const int srcPt = e.ptSrc[size_t(pmPoint)];
                    long long from = -1;
                    if (s >= 0 && size_t(s) < in.facePts.size()) {
                        const auto& IF = in.facePts[size_t(s)];
                        const int want = srcPt >= 0 && size_t(srcPt) < in.toPt.size() ? in.toPt[size_t(srcPt)] : -1;
                        double best = 1e300;
                        for (size_t j = 0; j < IF.size(); ++j) {
                            if (in.toPt[size_t(IF[j])] == want) {
                                from = (long long)(in.cornerBase[size_t(s)] + j);
                                break;
                            }
                            // Not one of its face's corners (a new point): the nearest corner of that face.
                            const ON_3dPoint q = in.mesh ? ON_3dPoint(in.mesh->Vertex(IF[j])) : in.net.pts[size_t(IF[j])];
                            const double dist = q.DistanceTo(e.pm.v[size_t(pmPoint)]);
                            if (dist < best) {
                                best = dist;
                                from = (long long)(in.cornerBase[size_t(s)] + j);
                            }
                        }
                    }
                    if (from >= 0 && size_t(from) < c->size()) n->copyFrom(k, *c, size_t(from));
                    ++k;
                }
            }
            out->columns.push_back(n);
            break;
        }
        }
    }
    if (!edgesOnly->columns.empty()) {
        bool near = false;
        std::vector<std::string> dropped;
        if (AttrPtr ea = carry({withAttributes(bareGeometry(in.g), edgesOnly)}, size_t(-1), *outG, near, dropped, false))
            for (const ColumnPtr& c : ea->columns)
                if (c->domain == Domain::Edge) out->columns.push_back(c);
    }
    for (const auto& [role, name] : groups) {
        if (name.empty()) continue;
        const auto* flags = e.flags(role);
        auto g = makeColumn(name, Domain::Face, AType::Flag, nf);
        for (size_t i = 0; i < nf; ++i) g->flag[i] = flags ? (*flags)[size_t(m.faceOf[i])] : 0;
        AttrPtr next = out->with(g);
        out = std::make_shared<Attributes>(*next);
    }
    return out;
}

// The edit's result, as the node's output.
bool give(RunArgs& a, size_t port, const EditIn& in, const std::vector<std::pair<std::string, std::string>>& groups, const std::string& leave,
          std::string& error)
{
    OutMaps m;
    GeomPtr g = makeOut(in, m, error);
    if (!g) return false;
    AttrPtr at = outAttributes(in, g, m, groups, leave);
    a.out[port].push_back(Value::geometry(withAttributes(g, at)));
    return true;
}

std::vector<double> perFaceValues(const EditIn& in, const std::string& attrName, double base, std::string& error)
{
    std::vector<double> d(in.e.pm.f.size(), base);
    if (attrName.empty()) return d;
    const Column* c = in.a->find(attrName);
    if (!c) {
        error = tr("There is no attribute \"%1\" on this geometry.", attrName);
        return {};
    }
    if (c->domain == Domain::Face) {
        for (size_t f = 0; f < d.size() && f < c->size(); ++f) d[f] = base * c->numberAt(f);
    } else if (c->domain == Domain::Point) {
        for (size_t f = 0; f < d.size(); ++f) {
            double s = 0;
            for (int p : in.facePts[f]) s += size_t(p) < c->size() ? c->numberAt(size_t(p)) : 0;
            d[f] = base * (in.facePts[f].empty() ? 0 : s / double(in.facePts[f].size()));
        }
    } else if (c->domain == Domain::Detail) {
        for (double& x : d) x = base * c->numberAt(0);
    } else {
        error = tr("Scale By takes a face, point or whole attribute; \"%1\" is on %2.", attrName, domainWord(c->domain));
        return {};
    }
    return d;
}

std::vector<NodeKind> polyEditKinds()
{
    std::vector<NodeKind> ks;
    const char* cat = "Mesh";
    auto geomPort = [] { return in("Geometry", Type::Geometry); };
    auto groupPort = [](const char* name = "Group", const char* def = "") { return in(name, Type::Text, text(def)); };
    {
        NodeKind k = kind("poly.extrude", "Extrude Faces", cat);
        k.inputs = {geomPort(), groupPort(), in("Distance", Type::Number, num(1)), in("Direction", Type::Vector, vector(0, 0, 0)),
                    in("Each Face", Type::Boolean, boolean(false)), groupPort("Scale By"), groupPort("Top Group", "extruded"), groupPort("Side Group", "sides")};
        k.outputs = {out("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            EditIn in;
            if (!readIn(a.in[0], in, true, error)) return false;
            const std::string group = words(a.in[1]);
            std::vector<unsigned char> sel;
            if (!faceSelection(in, group, sel, error)) return false;
            const double dist = number(a.in[2]);
            if (!finite(dist, error)) return false;
            const std::vector<double> d = perFaceValues(in, words(a.in[5]), dist, error);
            if (!error.empty()) return false;
            if (!extrudeFaces(in.e, sel, d, vectorOf(a.in[3]), yes(a.in[4]), error)) return false;
            return give(a, 0, in, {{"top", words(a.in[6])}, {"side", words(a.in[7])}}, group, error);
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Moves the faces of a group out along their normals (or along Direction) and joins them to where they were with side faces; Each Face: every face on its own, else touching faces move as one piece; Scale By: a face or point attribute that scales Distance per face. The moved faces go into Top Group, the new ones into Side Group; every new face carries the attributes of the face it came from"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("poly.inset", "Inset Faces", cat);
        k.inputs = {geomPort(), groupPort(), in("Width", Type::Number, num(0.2)), in("Depth", Type::Number, num(0)), in("Each Face", Type::Boolean, boolean(true)),
                    groupPort("Inner Group", "inset"), groupPort("Ring Group", "inset_ring")};
        k.outputs = {out("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            EditIn in;
            if (!readIn(a.in[0], in, true, error)) return false;
            const std::string group = words(a.in[1]);
            std::vector<unsigned char> sel;
            if (!faceSelection(in, group, sel, error)) return false;
            const double w = number(a.in[2]), depth = number(a.in[3]);
            if (!finite(w, error) || !finite(depth, error)) return false;
            if (w < 0) {
                error = tr("Width must be 0 or more.");
                return false;
            }
            int clamped = 0;
            if (!insetFaces(in.e, sel, w, depth, yes(a.in[4]), &clamped, error)) return false;
            if (clamped > 0) a.warnings.push_back(tr("%1 corners would have passed their face's centre: they stop short of it.", clamped));
            return give(a, 0, in, {{"inner", words(a.in[5])}, {"ring", words(a.in[6])}}, group, error);
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Shrinks the faces of a group by Width in their own plane and moves them Depth along their normal, a ring of faces joining each to where it was (a window reveal, a panel's border); Each Face: every face on its own, else touching faces shrink as one region. The shrunk faces go into Inner Group, the ring into Ring Group"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("poly.bevel", "Bevel", cat);
        k.inputs = {geomPort(), groupPort(), in("Width", Type::Number, num(0.1)), groupPort("Strip Group", "bevel")};
        k.outputs = {out("Geometry", Type::Geometry), out("Edges", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            EditIn in;
            if (!readIn(a.in[0], in, true, error)) return false;
            const std::string group = words(a.in[1]);
            std::vector<EdgeKey> edges;
            if (group.empty()) {
                // No group: every edge between two faces whose normals differ (the sharp edges).
                const auto pe = polyEdges(in.e.pm);
                for (size_t i = 0; i < pe.ends.size(); ++i)
                    if (pe.faces[i].size() == 2) {
                        const ON_3dVector n0 = faceNormalOf(in.e.pm, pe.faces[i][0]), n1 = faceNormalOf(in.e.pm, pe.faces[i][1]);
                        if (n0 * n1 < std::cos(ON_PI / 6)) edges.push_back(edgeKey(pe.ends[i].first, pe.ends[i].second));
                    }
                if (edges.empty()) {
                    error = tr("No group given and no sharp edges (faces meeting at more than 30 degrees) to bevel.");
                    return false;
                }
            } else if (!edgeSelection(in, group, edges, true, error)) return false;
            const double w = number(a.in[2]);
            if (!finite(w, error)) return false;
            if (w <= 0) {
                error = tr("Width must be more than 0.");
                return false;
            }
            int done = 0;
            if (!bevelEdges(in.e, edges, w, &done, error)) return false;
            a.out[1].push_back(Value::integer(done));
            return give(a, 0, in, {{"strip", words(a.in[3])}, {"corner", words(a.in[3])}}, group, error);
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Cuts each edge of an edge group into a flat strip Width wide (a chamfer), a small face closing each corner where three strips meet; a face group bevels the edges round its regions; no group: every sharp edge (faces at more than 30 degrees). The strips and corners go into Strip Group and carry the attributes of the face beside them"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("poly.bridge", "Bridge Groups", cat);
        k.inputs = {geomPort(), groupPort("Group A", "a"), groupPort("Group B", "b"), groupPort("Bridge Group", "bridge")};
        k.outputs = {out("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            EditIn in;
            if (!readIn(a.in[0], in, true, error)) return false;
            const std::string ga = words(a.in[1]), gb = words(a.in[2]);
            if (ga.empty() || gb.empty()) {
                error = tr("Bridge needs two groups (Group A and Group B).");
                return false;
            }
            Domain da, db;
            std::vector<unsigned char> fa, fb;
            if (!groupIn(in, ga, da, fa, error) || !groupIn(in, gb, db, fb, error)) return false;
            std::string why;
            if (da == Domain::Edge && db == Domain::Edge) {
                std::vector<EdgeKey> ea, eb;
                if (!edgeSelection(in, ga, ea, false, error) || !edgeSelection(in, gb, eb, false, error)) return false;
                if (!bridgeEdgeLoops(in.e, ea, eb, why)) {
                    error = tr("Bridge: %1.", why);
                    return false;
                }
            } else {
                std::vector<unsigned char> sa, sb;
                if (!faceSelection(in, ga, sa, error) || !faceSelection(in, gb, sb, error)) return false;
                if (!bridgeFaceRegions(in.e, sa, sb, why)) {
                    error = tr("Bridge: %1.", why);
                    return false;
                }
            }
            return give(a, 0, in, {{"bridge", words(a.in[3])}}, "", error);
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Joins two groups with a band of quads: two face groups (their faces are taken out and their borders joined, a tunnel through a wall or a link between two boxes) or two edge groups on the open border (each one loop or one chain, with as many points). The band starts where the two are nearest and goes into Bridge Group"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("poly.split", "Split Faces", cat);
        k.inputs = {geomPort(), groupPort()};
        k.outputs = {out("Geometry", Type::Geometry), out("Pieces", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            EditIn in;
            if (!readIn(a.in[0], in, true, error)) return false;
            const std::string group = words(a.in[1]);
            Domain d;
            std::vector<unsigned char> f;
            if (!groupIn(in, group, d, f, error)) return false;
            int made = 0;
            if (d == Domain::Edge) {
                std::vector<EdgeKey> edges;
                if (!edgeSelection(in, group, edges, false, error)) return false;
                cutAlongEdges(in.e, edges, &made);
            } else {
                std::vector<unsigned char> sel;
                if (!faceSelection(in, group, sel, error)) return false;
                detachFaces(in.e, sel, &made);
            }
            if (made == 0) a.warnings.push_back(tr("Nothing was split: the group is already apart from the rest."));
            OutMaps m;
            GeomPtr g = makeOut(in, m, error);
            if (!g) return false;
            AttrPtr at = outAttributes(in, g, m, {}, "");
            GeomPtr whole = withAttributes(g, at);
            a.out[0].push_back(Value::geometry(whole));
            // Each connected piece on its own (attributes following, as For Each's pieces do).
            std::vector<int> piece;
            const int n = facePieces(in.e.pm, piece);
            if (n == 1) {
                a.out[1].push_back(Value::geometry(whole));
                return true;
            }
            const size_t outFaces = m.faceOf.size();
            for (int p = 0; p < n; ++p) {
                std::vector<unsigned char> keep(outFaces, 0);
                for (size_t i = 0; i < outFaces; ++i) keep[i] = piece[size_t(m.faceOf[i])] == p;
                std::string why;
                GeomPtr part = keepOnly(whole, Domain::Face, keep, why);
                if (!why.empty()) {
                    error = why;
                    return false;
                }
                if (part) a.out[1].push_back(Value::geometry(part));
            }
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Parts the mesh along a group: a face group's faces get points of their own (detached from the rest), an edge group's edges are cut open; Pieces gives each connected piece on its own, attributes following"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("poly.repair", "Repair Mesh", cat);
        k.inputs = {in("Mesh", Type::Geometry), in("Tolerance", Type::Number, num(0.001)), in("Fill Holes", Type::Boolean, boolean(true)),
                    in("Max Hole Edges", Type::Integer, integer(64)), in("Unify Normals", Type::Boolean, boolean(true)),
                    in("Remove Duplicates", Type::Boolean, boolean(true)), in("Min Faces", Type::Integer, integer(1)), in("Min Share", Type::Number, num(0.01)),
                    groupPort("Fill Group", "filled")};
        k.outputs = {out("Mesh", Type::Geometry), out("Report", Type::Text), out("Counts", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            EditIn in;
            if (!readIn(a.in[0], in, false, error)) return false;
            if (!in.mesh) {
                error = tr("Repair Mesh takes a mesh.");
                return false;
            }
            RepairOptions o;
            o.tolerance = number(a.in[1]);
            if (!finite(o.tolerance, error)) return false;
            o.fuse = o.tolerance > 0;
            o.fillHoles = yes(a.in[2]);
            o.maxHoleEdges = int(std::max(0LL, integerOf(a.in[3])));
            o.unifyNormals = yes(a.in[4]);
            o.dropDuplicates = yes(a.in[5]);
            o.minFaces = int(std::max(0LL, integerOf(a.in[6])));
            o.minShare = number(a.in[7]);
            if (!finite(o.minShare, error)) return false;
            o.dropSmall = o.minFaces > 1 || o.minShare > 0;
            RepairReport r;
            repairMesh(in.e, o, r);
            for (const std::string& line : r.lines()) a.out[1].push_back(Value::text(line));
            for (int c : {r.fused, r.degenerate, r.duplicates, r.pieces, r.flipped, r.holes, r.holesLeft, r.nonManifold}) a.out[2].push_back(Value::integer(c));
            return give(a, 0, in, {{"fill", words(a.in[8])}}, "", error);
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Mends a mesh (an imported one, say) and says what it fixed: points within Tolerance fused, faces with no area or on the same points as another removed, pieces with fewer than Min Faces faces or less than Min Share of the whole area removed, faces turned to agree with their neighbours (closed pieces facing out), and holes with at most Max Hole Edges edges filled (into Fill Group). Counts: fused points, degenerate faces, duplicates, pieces, faces turned, holes filled, holes left, edges with more than two faces"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("attr.split_value", "Split by Value", "Attributes");
        k.inputs = {geomPort(), in("Name", Type::Text, text("value"))};
        k.outputs = {out("Pieces", Type::Geometry), out("Values", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const Value* v = a.in[0].empty() ? nullptr : &a.in[0][0];
            const auto* gp = v ? v->asGeometry() : nullptr;
            if (!gp || !*gp) {
                error = tr("Geometry takes a mesh, SubD, surface, polysurface or point cloud.");
                return false;
            }
            const std::string name = words(a.in[1]);
            const AttrPtr at = attributesOf(*gp);
            const Column* c = at ? at->find(name) : nullptr;
            if (!c) {
                error = tr("There is no attribute \"%1\" on this geometry.", name);
                return false;
            }
            Domain d = c->domain;
            std::vector<std::string> keys(c->size());
            for (size_t i = 0; i < keys.size(); ++i) keys[i] = toText(c->value(i));
            if (d != Domain::Point && d != Domain::Face) {
                if (d != Domain::Vertex && d != Domain::Edge) {
                    error = tr("Split by Value takes a point, face, corner or edge attribute; \"%1\" is on the whole.", name);
                    return false;
                }
                // Corners and edges: each face goes with the value of its first corner (or first edge).
                const auto facePts = elementPoints(**gp, Domain::Face);
                std::vector<std::string> fk(facePts.size());
                if (d == Domain::Vertex) {
                    size_t base = 0;
                    for (size_t f = 0; f < facePts.size(); ++f) {
                        fk[f] = base < keys.size() ? keys[base] : std::string();
                        base += facePts[f].size();
                    }
                } else {
                    const auto edgePts = elementPoints(**gp, Domain::Edge);
                    std::map<EdgeKey, size_t> at2;
                    for (size_t i = 0; i < edgePts.size(); ++i)
                        if (edgePts[i].size() == 2) at2.emplace(edgeKey(edgePts[i][0], edgePts[i][1]), i);
                    for (size_t f = 0; f < facePts.size(); ++f)
                        if (facePts[f].size() >= 2)
                            if (const auto it = at2.find(edgeKey(facePts[f][0], facePts[f][1])); it != at2.end() && it->second < keys.size()) fk[f] = keys[it->second];
                }
                keys = std::move(fk);
                d = Domain::Face;
                a.warnings.push_back(tr("\"%1\" is on %2: each face goes with the value of its first one.", name, domainWord(c->domain)));
            }
            std::vector<std::string> order;
            std::map<std::string, size_t> first;
            for (size_t i = 0; i < keys.size(); ++i)
                if (first.emplace(keys[i], i).second) order.push_back(keys[i]);
            if (order.size() > 1000) {
                error = tr("\"%1\" has %2 different values: Split by Value makes at most 1000 pieces (round the values first, or use groups).", name, (long long)order.size());
                return false;
            }
            for (const std::string& key : order) {
                std::vector<unsigned char> keep(keys.size(), 0);
                for (size_t i = 0; i < keys.size(); ++i) keep[i] = keys[i] == key;
                std::string why;
                GeomPtr part = keepOnly(*gp, d, keep, why);
                if (!why.empty()) {
                    error = why;
                    return false;
                }
                if (!part) continue;
                a.out[0].push_back(Value::geometry(part));
                const size_t i0 = first[key];
                a.out[1].push_back(c->domain == d ? c->value(i0) : Value::text(key));
            }
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The geometry cut into one piece for each different value of a point or face attribute (no groups needed first), each piece keeping its attributes; Values gives each piece's value"));
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool polyEditKindsAdded = addKindSource([] { return polyEditKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib

// Card 44B: a corner or edge flag per element as a flag per face (a face is flagged when any of its corners, or edges,
// is): Delete by Group, Split by Group and the element code's remove() on corners and edges (AttrOps.h).
std::vector<unsigned char> dn::nodes::attr::facesTouching(const ON_Geometry& g, Domain d, const std::vector<unsigned char>& flags)
{
    const auto facePts = elementPoints(g, Domain::Face);
    std::vector<unsigned char> out(facePts.size(), 0);
    if (d == Domain::Face) {
        for (size_t f = 0; f < out.size() && f < flags.size(); ++f) out[f] = flags[f];
    } else if (d == Domain::Vertex) {
        size_t base = 0;
        for (size_t f = 0; f < facePts.size(); ++f) {
            for (size_t k = 0; k < facePts[f].size(); ++k)
                if (base + k < flags.size() && flags[base + k]) out[f] = 1;
            base += facePts[f].size();
        }
    } else if (d == Domain::Edge) {
        const auto edgePts = elementPoints(g, Domain::Edge);
        std::set<std::pair<int, int>> on;
        for (size_t i = 0; i < edgePts.size() && i < flags.size(); ++i)
            if (flags[i] && edgePts[i].size() == 2) on.insert(dn::edgeKey(edgePts[i][0], edgePts[i][1]));
        for (size_t f = 0; f < facePts.size(); ++f)
            for (size_t k = 0; k < facePts[f].size(); ++k)
                if (on.count(dn::edgeKey(facePts[f][k], facePts[f][(k + 1) % facePts[f].size()]))) out[f] = 1;
    } else if (d == Domain::Point) {
        for (size_t f = 0; f < facePts.size(); ++f)
            for (int p : facePts[f])
                if (p >= 0 && size_t(p) < flags.size() && flags[size_t(p)]) out[f] = 1;
    }
    return out;
}
