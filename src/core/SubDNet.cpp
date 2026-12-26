// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDNet.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <map>
#include <numeric>
#include <cstdio>
#include <cctype>

#include "core/SubDSymmetry.h"

namespace dn {

namespace {

int at(const std::vector<int>& f, int k) { return f[size_t((k % int(f.size()) + int(f.size())) % int(f.size()))]; }
int place(const std::vector<int>& f, int v)
{
    for (size_t i = 0; i < f.size(); ++i)
        if (f[i] == v) return int(i);
    return -1;
}

void fail(std::string* why, const char* text)
{
    if (why) *why = text;
}
void fail(std::string* why, const std::string& text) { fail(why, text.c_str()); }

// The faces round each point (face, place of the point in it).
std::vector<std::vector<std::pair<int, int>>> facesAtPoints(const SubDNet& net)
{
    std::vector<std::vector<std::pair<int, int>>> out(net.pts.size());
    for (size_t f = 0; f < net.faces.size(); ++f)
        for (size_t i = 0; i < net.faces[f].size(); ++i) out[size_t(net.faces[f][i])].push_back({int(f), int(i)});
    return out;
}

// The faces round point v in order: each next face follows across the edge from v to the point after v in the last
// one. Starts at a face with an open edge before v when there is one (`closed` false then).
struct Fan {
    std::vector<int> faces;
    std::vector<int> places;
    bool closed = false;
};
Fan fanOf(const SubDNet& net, int v, const std::vector<std::pair<int, int>>& round)
{
    Fan fan;
    if (round.empty()) return fan;
    auto prevOf = [&](int f, int i) { return at(net.faces[size_t(f)], i - 1); };
    auto nextOf = [&](int f, int i) { return at(net.faces[size_t(f)], i + 1); };
    size_t start = 0;
    for (size_t k = 0; k < round.size(); ++k) {
        const int in = prevOf(round[k].first, round[k].second);
        bool before = false;
        for (const auto& [g, j] : round)
            if (nextOf(g, j) == in) before = true;
        if (!before) {
            start = k;
            break;
        }
    }
    std::vector<bool> used(round.size(), false);
    size_t k = start;
    while (true) {
        used[k] = true;
        fan.faces.push_back(round[k].first);
        fan.places.push_back(round[k].second);
        const int out = nextOf(round[k].first, round[k].second);
        size_t next = round.size();
        for (size_t m = 0; m < round.size(); ++m)
            if (prevOf(round[m].first, round[m].second) == out) {
                next = m;
                break;
            }
        if (next == round.size()) break;
        if (next == start) {
            fan.closed = true;
            break;
        }
        if (used[next]) break;  // not a simple fan (a point where pieces touch): as far as it goes
        k = next;
    }
    (void)v;
    return fan;
}

// Turns new faces that run an edge the same way as another face.
void orientNew(SubDNet& net, const std::vector<int>& faces)
{
    std::map<std::pair<int, int>, int> directed;
    std::set<int> fresh(faces.begin(), faces.end());
    for (size_t f = 0; f < net.faces.size(); ++f) {
        if (fresh.count(int(f))) continue;
        const auto& F = net.faces[f];
        for (size_t i = 0; i < F.size(); ++i) directed[{F[i], at(F, int(i) + 1)}] = int(f);
    }
    for (int f : faces) {
        auto& F = net.faces[size_t(f)];
        int same = 0, other = 0;
        for (size_t i = 0; i < F.size(); ++i) {
            if (directed.count({F[i], at(F, int(i) + 1)})) ++same;
            if (directed.count({at(F, int(i) + 1), F[i]})) ++other;
        }
        if (same > other) std::reverse(F.begin(), F.end());
        for (size_t i = 0; i < F.size(); ++i) directed[{F[i], at(F, int(i) + 1)}] = f;
    }
}

}  // namespace

// ---- the net

std::vector<std::pair<int, int>> SubDNet::facesOf(int a, int b) const
{
    std::vector<std::pair<int, int>> out;
    for (size_t f = 0; f < faces.size(); ++f) {
        const auto& F = faces[f];
        for (size_t i = 0; i < F.size(); ++i) {
            const int u = F[i], w = at(F, int(i) + 1);
            if ((u == a && w == b) || (u == b && w == a)) {
                out.push_back({int(f), u == a ? int(i) : (int(i) + 1) % int(F.size())});
                break;
            }
        }
    }
    return out;
}

bool SubDNet::runs(int f, int a, int b) const
{
    const auto& F = faces[size_t(f)];
    const int i = place(F, a);
    return i >= 0 && at(F, i + 1) == b;
}

std::vector<std::pair<std::pair<int, int>, int>> SubDNet::edges() const
{
    std::map<std::pair<int, int>, int> count;
    for (const auto& F : faces)
        for (size_t i = 0; i < F.size(); ++i) ++count[key(F[i], at(F, int(i) + 1))];
    return {count.begin(), count.end()};
}

ON_3dVector SubDNet::normal(int f) const
{
    ON_3dVector n(0, 0, 0);
    const auto& F = faces[size_t(f)];
    for (size_t i = 0; i < F.size(); ++i) {
        const ON_3dPoint a = pts[size_t(F[i])], b = pts[size_t(at(F, int(i) + 1))];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    n.Unitize();
    return n;
}

ON_3dPoint SubDNet::center(int f) const
{
    ON_3dPoint c(0, 0, 0);
    const auto& F = faces[size_t(f)];
    for (int v : F) c += pts[size_t(v)];
    return F.empty() ? c : c / double(F.size());
}

std::vector<int> SubDNet::compact()
{
    std::vector<int> map(pts.size(), -1);
    for (const auto& F : faces)
        for (int v : F) map[size_t(v)] = 0;
    std::vector<ON_3dPoint> kept;
    for (size_t i = 0; i < pts.size(); ++i)
        if (map[i] == 0) {
            map[i] = int(kept.size());
            kept.push_back(pts[i]);
        }
    pts = std::move(kept);
    for (auto& F : faces)
        for (int& v : F) v = map[size_t(v)];
    std::set<std::pair<int, int>> c;
    for (const auto& [a, b] : creases)
        if (a < int(map.size()) && b < int(map.size()) && map[size_t(a)] >= 0 && map[size_t(b)] >= 0) c.insert(key(map[size_t(a)], map[size_t(b)]));
    creases = std::move(c);
    std::set<int> k;
    for (int v : corners)
        if (v < int(map.size()) && map[size_t(v)] >= 0) k.insert(map[size_t(v)]);
    corners = std::move(k);
    return map;
}

int SubDNet::append(const SubDNet& other)
{
    const int off = int(pts.size());
    pts.insert(pts.end(), other.pts.begin(), other.pts.end());
    for (auto F : other.faces) {
        for (int& v : F) v += off;
        faces.push_back(std::move(F));
    }
    for (const auto& [a, b] : other.creases) creases.insert({a + off, b + off});
    for (int v : other.corners) corners.insert(v + off);
    return off;
}

// ---- to and from SubD

namespace {

std::vector<const ON_SubDVertex*> vertexList(const ON_SubD& s)
{
    std::vector<const ON_SubDVertex*> out;
    ON_SubDVertexIterator vit(s);
    for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) out.push_back(v);
    std::sort(out.begin(), out.end(), [](auto* a, auto* b) { return a->m_id < b->m_id; });
    return out;
}

std::vector<const ON_SubDFace*> faceList(const ON_SubD& s)
{
    std::vector<const ON_SubDFace*> out;
    ON_SubDFaceIterator fit(s);
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) out.push_back(f);
    std::sort(out.begin(), out.end(), [](auto* a, auto* b) { return a->m_id < b->m_id; });
    return out;
}

}  // namespace

SubDNet subdNet(const ON_SubD& s)
{
    SubDNet net;
    std::map<const ON_SubDVertex*, int> index;
    for (const ON_SubDVertex* v : vertexList(s)) {
        index[v] = int(net.pts.size());
        net.pts.push_back(v->ControlNetPoint());
        if (v->IsCorner()) net.corners.insert(index[v]);
    }
    for (const ON_SubDFace* f : faceList(s)) {
        std::vector<int> F;
        for (unsigned i = 0; i < f->EdgeCount(); ++i) F.push_back(index[f->Vertex(i)]);
        net.faces.push_back(std::move(F));
    }
    ON_SubDEdgeIterator eit(s);
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge())
        if (e->FaceCount() == 2 && e->IsCrease() && index.count(e->Vertex(0)) && index.count(e->Vertex(1)))
            net.creases.insert(SubDNet::key(index[e->Vertex(0)], index[e->Vertex(1)]));
    return net;
}

std::unique_ptr<ON_SubD> subdOfNet(const SubDNet& given, const ON_SubD* like, std::string* why)
{
    SubDNet net = given;
    // Faces with a point twice in a row, or fewer than three points, cannot be made.
    for (auto& F : net.faces) {
        F.erase(std::unique(F.begin(), F.end()), F.end());
        while (F.size() > 1 && F.front() == F.back()) F.pop_back();
    }
    std::erase_if(net.faces, [](const std::vector<int>& F) { return F.size() < 3; });
    if (net.faces.empty()) {
        fail(why, "Nothing would be left of the SubD.");
        return nullptr;
    }
    for (const auto& F : net.faces) {
        std::set<int> seen(F.begin(), F.end());
        if (seen.size() != F.size()) {
            fail(why, "A face would run through one point twice.");
            return nullptr;
        }
    }
    net.compact();
    const auto edges = net.edges();
    std::map<std::pair<int, int>, int> faceCount(edges.begin(), edges.end());
    std::vector<int> creaseCount(net.pts.size(), 0);
    std::vector<bool> open(net.pts.size(), false);
    for (const auto& [k, n] : edges) {
        const bool crease = n != 2 || net.creases.count(k);
        if (crease) ++creaseCount[size_t(k.first)], ++creaseCount[size_t(k.second)];
        if (n == 1) open[size_t(k.first)] = open[size_t(k.second)] = true;
    }
    auto s = std::make_unique<ON_SubD>();
    std::vector<ON_SubDVertex*> vs;
    for (size_t i = 0; i < net.pts.size(); ++i) {
        const int c = creaseCount[i];
        ON_SubDVertexTag tag = ON_SubDVertexTag::Smooth;
        if (net.corners.count(int(i)) && (open[i] || c >= 2)) tag = ON_SubDVertexTag::Corner;
        else if (c >= 3) tag = ON_SubDVertexTag::Corner;
        else if (c == 2) tag = ON_SubDVertexTag::Crease;
        else if (c == 1) tag = open[i] ? ON_SubDVertexTag::Crease : ON_SubDVertexTag::Dart;
        vs.push_back(s->AddVertex(tag, &net.pts[i].x));
    }
    std::map<std::pair<int, int>, ON_SubDEdge*> made;
    for (const auto& [k, n] : edges) {
        const bool crease = n != 2 || net.creases.count(k);
        made[k] = s->AddEdge(crease ? ON_SubDEdgeTag::Crease : ON_SubDEdgeTag::Smooth, vs[size_t(k.first)], vs[size_t(k.second)]);
    }
    for (const auto& F : net.faces) {
        ON_SimpleArray<ON_SubDEdgePtr> list;
        for (size_t i = 0; i < F.size(); ++i) {
            const int a = F[i], b = at(F, int(i) + 1);
            ON_SubDEdge* e = made[SubDNet::key(a, b)];
            list.Append(ON_SubDEdgePtr::Create(e, e->Vertex(0) == vs[size_t(a)] ? 0 : 1));
        }
        if (!s->AddFace(list)) {
            fail(why, "openNURBS did not take a face of the changed net.");
            return nullptr;
        }
    }
    s->UpdateAllTagsAndSectorCoefficients(true);
    s->ClearEvaluationCache();
    if (!s->IsValid()) {
        // Card FIT-B: openNURBS's own reason, first line (for the AI client and the tests).
        ON_wString said;
        ON_TextLog log(said);
        s->IsValid(&log);
        std::string reason = ON_String(said).Array() ? std::string(ON_String(said).Array()) : std::string();
        if (const size_t nl = reason.find('\n'); nl != std::string::npos) reason.resize(nl);
        if (reason.size() > 160) reason.resize(160);
        fail(why, "The changed SubD would not be valid (faces that do not join edge to edge?)" + (reason.empty() ? std::string(".") : ": " + reason + "."));
        return nullptr;
    }
    if (like) {
        s->SetSubDAppearance(like->SubDAppearance());
        const ON_Symmetry sym = subdSymmetry(*like);
        if (sym.IsSet() && pointsSymmetric(net.pts, sym)) setSubDSymmetry(*s, sym);
    }
    return s;
}

int SubDIndex::point(unsigned id) const
{
    const auto it = std::lower_bound(vertexIds.begin(), vertexIds.end(), id);
    return it != vertexIds.end() && *it == id ? int(it - vertexIds.begin()) : -1;
}

int SubDIndex::face(unsigned id) const
{
    const auto it = std::lower_bound(faceIds.begin(), faceIds.end(), id);
    return it != faceIds.end() && *it == id ? int(it - faceIds.begin()) : -1;
}

std::pair<int, int> SubDIndex::edge(unsigned id) const
{
    for (const auto& [eid, ab] : edges)
        if (eid == id) return ab;
    return {-1, -1};
}

unsigned SubDIndex::edgeId(int a, int b) const
{
    for (const auto& [eid, ab] : edges)
        if ((ab.first == a && ab.second == b) || (ab.first == b && ab.second == a)) return eid;
    return 0;
}

SubDIndex subdIndex(const ON_SubD& s)
{
    SubDIndex x;
    for (const ON_SubDVertex* v : vertexList(s)) x.vertexIds.push_back(v->m_id);
    for (const ON_SubDFace* f : faceList(s)) x.faceIds.push_back(f->m_id);
    ON_SubDEdgeIterator eit(s);
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge())
        if (e->Vertex(0) && e->Vertex(1)) x.edges.push_back({e->m_id, {x.point(e->Vertex(0)->m_id), x.point(e->Vertex(1)->m_id)}});
    return x;
}

std::vector<int> neighboursInOrder(const SubDNet& net, int v, bool& closed)
{
    std::vector<std::pair<int, int>> round;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const int i = place(net.faces[f], v);
        if (i >= 0) round.push_back({int(f), i});
    }
    const Fan fan = fanOf(net, v, round);
    closed = fan.closed;
    std::vector<int> out;
    if (fan.faces.empty()) return out;
    if (!fan.closed) out.push_back(at(net.faces[size_t(fan.faces[0])], fan.places[0] - 1));
    for (size_t j = 0; j < fan.faces.size(); ++j) out.push_back(at(net.faces[size_t(fan.faces[j])], fan.places[j] + 1));
    return out;
}

// ---- changes

int splitEdge(SubDNet& net, int a, int b, double t)
{
    const int n = int(net.pts.size());
    net.pts.push_back((1 - t) * net.pts[size_t(a)] + t * net.pts[size_t(b)]);
    for (auto& F : net.faces) {
        for (size_t i = 0; i < F.size(); ++i) {
            const int u = F[i], w = at(F, int(i) + 1);
            if ((u == a && w == b) || (u == b && w == a)) {
                F.insert(F.begin() + long(i) + 1, n);
                break;
            }
        }
    }
    if (net.creases.erase(SubDNet::key(a, b))) {
        net.creases.insert(SubDNet::key(a, n));
        net.creases.insert(SubDNet::key(n, b));
    }
    return n;
}

int insertEdgeRing(SubDNet& net, int a, int b, double t, bool ring, std::string* why)
{
    const auto first = net.facesOf(a, b);
    if (first.empty()) {
        fail(why, "That is not an edge of the SubD.");
        return -1;
    }
    struct Cut {
        int u, w;
        double t;
    };
    std::vector<Cut> cuts{{a, b, t}};
    std::set<std::pair<int, int>> cut{SubDNet::key(a, b)};
    struct Split {
        int face;
        std::pair<int, int> e1, e2;
    };
    std::vector<Split> splits;
    std::set<int> splitFaces;
    auto walk = [&](int u, int w, double tt, int f) {
        while (f >= 0 && !splitFaces.count(f)) {
            const auto& F = net.faces[size_t(f)];
            if (F.size() != 4) return;
            const int i = place(F, u);
            int nu, nw;
            if (at(F, i + 1) == w) nu = at(F, i + 3), nw = at(F, i + 2);
            else nu = at(F, i + 1), nw = at(F, i + 2);
            splits.push_back({f, SubDNet::key(u, w), SubDNet::key(nu, nw)});
            splitFaces.insert(f);
            if (cut.count(SubDNet::key(nu, nw))) return;  // round the ring and back
            cuts.push_back({nu, nw, tt});
            cut.insert(SubDNet::key(nu, nw));
            if (!ring) return;
            int next = -1;
            for (const auto& [g, p] : net.facesOf(nu, nw))
                if (g != f) next = g;
            u = nu, w = nw, f = next;
        }
    };
    for (const auto& [f, p] : first) walk(a, b, t, f);
    if (splits.empty()) {
        fail(why, "There is no four-sided face next to that edge to cut across.");
        return -1;
    }
    std::map<std::pair<int, int>, int> made;
    for (const Cut& c : cuts) made[SubDNet::key(c.u, c.w)] = splitEdge(net, c.u, c.w, c.t);
    for (const Split& s : splits) {
        const int p1 = made[s.e1], p2 = made[s.e2];
        auto F = net.faces[size_t(s.face)];
        const int i1 = place(F, p1), i2 = place(F, p2);
        if (i1 < 0 || i2 < 0) continue;
        std::vector<int> A, B;
        for (int k = i1;; ++k) {
            A.push_back(at(F, k));
            if (at(F, k) == p2) break;
        }
        for (int k = i2;; ++k) {
            B.push_back(at(F, k));
            if (at(F, k) == p1) break;
        }
        net.faces[size_t(s.face)] = A;
        net.faces.push_back(B);
    }
    return made[SubDNet::key(a, b)];
}

bool mergeFaces(SubDNet& net, const std::vector<int>& faceList, std::string* why)
{
    std::set<int> S(faceList.begin(), faceList.end());
    if (S.size() < 2) {
        fail(why, "Pick two or more faces next to each other.");
        return false;
    }
    std::map<std::pair<int, int>, int> uses;
    for (int f : S) {
        const auto& F = net.faces[size_t(f)];
        for (size_t i = 0; i < F.size(); ++i) ++uses[SubDNet::key(F[i], at(F, int(i) + 1))];
    }
    std::map<int, int> next;
    for (int f : S) {
        const auto& F = net.faces[size_t(f)];
        for (size_t i = 0; i < F.size(); ++i) {
            const int u = F[i], w = at(F, int(i) + 1);
            if (uses[SubDNet::key(u, w)] != 1) continue;
            if (next.count(u)) {
                fail(why, "The faces do not make one outline.");
                return false;
            }
            next[u] = w;
        }
    }
    if (next.empty()) {
        fail(why, "The faces do not make one outline.");
        return false;
    }
    std::vector<int> loop{next.begin()->first};
    while (true) {
        const auto it = next.find(loop.back());
        if (it == next.end()) {
            fail(why, "The faces do not make one outline.");
            return false;
        }
        if (it->second == loop.front()) break;
        loop.push_back(it->second);
        if (loop.size() > next.size()) {
            fail(why, "The faces do not make one outline.");
            return false;
        }
    }
    if (loop.size() != next.size()) {
        fail(why, "The faces are not all next to each other (or leave a hole).");
        return false;
    }
    std::vector<std::vector<int>> kept;
    for (size_t f = 0; f < net.faces.size(); ++f)
        if (!S.count(int(f))) kept.push_back(net.faces[f]);
    kept.push_back(loop);
    net.faces = std::move(kept);
    net.compact();
    return true;
}

void deleteFaces(SubDNet& net, const std::vector<int>& faceList)
{
    std::set<int> S(faceList.begin(), faceList.end());
    std::vector<std::vector<int>> kept;
    for (size_t f = 0; f < net.faces.size(); ++f)
        if (!S.count(int(f))) kept.push_back(net.faces[f]);
    net.faces = std::move(kept);
    net.compact();
}

std::array<bool, 3> halfModelPlanes(const SubDNet& net, double* tolOut)
{
    std::array<bool, 3> out{false, false, false};
    ON_BoundingBox box;
    for (const auto& p : net.pts) box.Set(p, box.IsValid());
    if (!box.IsValid()) return out;
    const double tol = 1e-6 * box.Diagonal().Length() + 1e-9;
    if (tolOut) *tolOut = tol;
    std::array<int, 3> on{0, 0, 0};
    for (const auto& [e, n] : net.edges()) {
        if (n != 1) continue;
        for (int k = 0; k < 3; ++k)
            if (std::abs(net.pts[size_t(e.first)][k]) < tol && std::abs(net.pts[size_t(e.second)][k]) < tol) ++on[size_t(k)];
    }
    for (int k = 0; k < 3; ++k) out[size_t(k)] = on[size_t(k)] >= 1 && (box.m_min[k] >= -tol || box.m_max[k] <= tol);
    return out;
}

std::vector<int> extrudeFaces(SubDNet& net, const std::vector<int>& faceList, double distance, const ON_3dVector& free,
                              std::string* why, bool mirrorOpen, int* mirrorEdges)
{
    // Card FIT-D: a half model's mirror planes (no walls there; points on them stay in them).
    double tol = 0;
    const std::array<bool, 3> half = mirrorOpen ? halfModelPlanes(net, &tol) : std::array<bool, 3>{false, false, false};
    auto planeOfEdge = [&](int a, int b) {
        for (int k = 0; k < 3; ++k)
            if (half[size_t(k)] && std::abs(net.pts[size_t(a)][k]) < tol && std::abs(net.pts[size_t(b)][k]) < tol && net.facesOf(a, b).size() == 1)
                return k;
        return -1;
    };
    std::map<int, int> keepAxis;  // point -> the mirror axis it stays on
    std::set<int> S(faceList.begin(), faceList.end());
    if (S.empty()) {
        fail(why, "Pick faces to extrude.");
        return {};
    }
    std::map<std::pair<int, int>, int> uses;
    for (int f : S) {
        const auto& F = net.faces[size_t(f)];
        for (size_t i = 0; i < F.size(); ++i) ++uses[SubDNet::key(F[i], at(F, int(i) + 1))];
    }
    std::vector<std::pair<int, int>> rim;  // edges round the picked faces, as those faces run them
    std::set<int> onRim;
    for (int f : S) {
        const auto& F = net.faces[size_t(f)];
        for (size_t i = 0; i < F.size(); ++i)
            if (uses[SubDNet::key(F[i], at(F, int(i) + 1))] == 1) {
                if (const int k = planeOfEdge(F[i], at(F, int(i) + 1)); k >= 0) {
                    keepAxis[F[i]] = keepAxis[at(F, int(i) + 1)] = k;
                    if (mirrorEdges) ++*mirrorEdges;
                    continue;
                }
                rim.push_back({F[i], at(F, int(i) + 1)});
                onRim.insert(F[i]);
                onRim.insert(at(F, int(i) + 1));
            }
    }
    std::map<int, ON_3dVector> dir;
    for (int f : S) {
        const ON_3dVector n = net.normal(f);
        for (int v : net.faces[size_t(f)]) dir[v] = dir.count(v) ? dir[v] + n : n;
    }
    const bool byFree = free.IsValid() && !free.IsZero();
    std::map<int, int> copy;
    for (auto& [v, n] : dir) {
        n.Unitize();
        ON_3dVector move = byFree ? free : distance * n;
        if (const auto k = keepAxis.find(v); k != keepAxis.end()) move[k->second] = 0;
        const ON_3dPoint to = net.pts[size_t(v)] + move;
        if (onRim.count(v)) {
            copy[v] = int(net.pts.size());
            net.pts.push_back(to);
        } else {
            net.pts[size_t(v)] = to;
        }
    }
    for (int f : S)
        for (int& v : net.faces[size_t(f)])
            if (copy.count(v)) v = copy[v];
    std::vector<int> sides;
    for (const auto& [u, w] : rim) {
        sides.push_back(int(net.faces.size()));
        net.faces.push_back({u, w, copy[w], copy[u]});
    }
    // Creases go along with the faces (the user, 2026-12-14: a cylinder's cap drawn out left its crease behind in the
    // middle of the wall, a hard line where a bridge met it). The outline's crease is the new outline's; where it was it
    // stays only when the new side turns there. A crease that ran up to the outline runs on along the new side.
    if (!net.creases.empty()) {
        auto moved = [&](int v) { const auto c = copy.find(v); return c == copy.end() ? v : c->second; };
        const auto before = net.creases;
        std::set<int> turns;  // points where the outline's crease stays too
        std::set<std::pair<int, int>> outline;
        for (size_t i = 0; i < rim.size(); ++i) {
            const auto [u, w] = rim[i];
            const auto k = SubDNet::key(u, w);
            outline.insert(k);
            if (!before.count(k)) continue;
            net.creases.insert(SubDNet::key(copy[u], copy[w]));
            bool on = false;
            for (const auto& [f, place] : net.facesOf(u, w))
                if (f != sides[i] && net.normal(f) * net.normal(sides[i]) > std::cos(30 * ON_PI / 180)) on = true;
            if (on) net.creases.erase(k);
            else turns.insert(u), turns.insert(w);
        }
        for (const auto& k : before) {
            if (outline.count(k)) continue;
            if (uses.count(k)) {  // between two of the faces taken along
                net.creases.erase(k);
                net.creases.insert(SubDNet::key(moved(k.first), moved(k.second)));
                continue;
            }
            for (const auto& [from, v] : {k, std::make_pair(k.second, k.first)}) {
                if (!copy.count(v)) continue;
                ON_3dVector a = net.pts[size_t(v)] - net.pts[size_t(from)], b = net.pts[size_t(copy[v])] - net.pts[size_t(v)];
                if (a.Unitize() && b.Unitize() && a * b > std::cos(30 * ON_PI / 180)) net.creases.insert(SubDNet::key(v, copy[v]));
            }
        }
        for (const auto& [v, c] : copy)
            if (net.corners.count(v)) {
                net.corners.insert(c);
                if (!turns.count(v)) net.corners.erase(v);
            }
    }
    return sides;
}

std::vector<int> extrudeEdges(SubDNet& net, const std::vector<std::pair<int, int>>& edgeList, double distance,
                              const ON_3dVector& free, std::string* why)
{
    std::vector<std::pair<int, int>> directed;
    std::map<int, ON_3dVector> dir;
    for (const auto& [a, b] : edgeList) {
        const auto fs = net.facesOf(a, b);
        if (fs.size() != 1) continue;
        const int f = fs[0].first;
        const int u = net.runs(f, a, b) ? a : b, w = u == a ? b : a;
        directed.push_back({u, w});
        ON_3dVector out = ON_CrossProduct(net.pts[size_t(w)] - net.pts[size_t(u)], net.normal(f));
        out.Unitize();
        dir[u] = dir.count(u) ? dir[u] + out : out;
        dir[w] = dir.count(w) ? dir[w] + out : out;
    }
    if (directed.empty()) {
        fail(why, "Only open edges (with a face on one side) can be extruded on their own.");
        return {};
    }
    const bool byFree = free.IsValid() && !free.IsZero();
    std::map<int, int> copy;
    for (auto& [v, n] : dir) {
        n.Unitize();
        copy[v] = int(net.pts.size());
        net.pts.push_back(net.pts[size_t(v)] + (byFree ? free : distance * n));
        net.corners.erase(v);
    }
    std::vector<int> made;
    for (const auto& [u, w] : directed) {
        made.push_back(int(net.faces.size()));
        net.faces.push_back({w, u, copy[u], copy[w]});
    }
    return made;
}

bool offsetNet(SubDNet& net, double distance, const std::vector<ON_3dVector>& normals, bool solid, std::string* why)
{
    if (normals.size() != net.pts.size()) {
        fail(why, "No normal for every point.");
        return false;
    }
    SubDNet moved = net;
    for (size_t i = 0; i < moved.pts.size(); ++i) moved.pts[i] += distance * normals[i];
    if (!solid) {
        net.pts = moved.pts;
        return true;
    }
    for (auto& F : moved.faces) std::reverse(F.begin(), F.end());
    std::vector<std::pair<int, int>> rim;
    for (const auto& [k, n] : net.edges())
        if (n == 1) {
            const auto fs = net.facesOf(k.first, k.second);
            const int u = net.runs(fs[0].first, k.first, k.second) ? k.first : k.second;
            rim.push_back({u, u == k.first ? k.second : k.first});
        }
    const int off = net.append(moved);
    for (const auto& [u, w] : rim) net.faces.push_back({w, u, u + off, w + off});
    // Card CMDFIX2 (13): the moved copy was always the one turned over, so a shell offset out along the faces' own
    // normals came out inside out (each side facing into the shell; a thin shell's flat display then folded its quads
    // through each other). Turned over whole when its volume comes out negative.
    double volume = 0;
    for (const auto& F : net.faces)
        for (size_t i = 1; i + 1 < F.size(); ++i) {
            const ON_3dVector a = net.pts[size_t(F[0])] - ON_3dPoint::Origin, b = net.pts[size_t(F[i])] - ON_3dPoint::Origin,
                              c = net.pts[size_t(F[i + 1])] - ON_3dPoint::Origin;
            volume += a * ON_CrossProduct(b, c);
        }
    if (volume < 0)
        for (auto& F : net.faces) std::reverse(F.begin(), F.end());
    return true;
}

namespace {

ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}

}  // namespace

std::vector<int> bevelEdges(SubDNet& net, const std::vector<std::pair<int, int>>& edgeList, double distance, int segments,
                            std::string* why)
{
    std::set<std::pair<int, int>> sel;
    for (const auto& [a, b] : edgeList)
        if (net.facesOf(a, b).size() == 2) sel.insert(SubDNet::key(a, b));
    if (sel.empty()) {
        fail(why, "Pick edges with a face on each side.");
        return {};
    }
    if (distance <= 0) {
        fail(why, "The distance must be more than 0.");
        return {};
    }
    std::set<int> touched;
    for (const auto& [a, b] : sel) touched.insert(a), touched.insert(b);
    const auto round = facesAtPoints(net);
    std::map<std::pair<int, int>, int> cornerTo;  // (point, face) -> the new point the face uses there
    std::vector<std::vector<int>> extra;          // caps where three or more beveled edges meet, gaps at chain ends
    for (int v : touched) {
        const Fan fan = fanOf(net, v, round[size_t(v)]);
        const size_t k = fan.faces.size();
        if (k == 0) continue;
        auto outOf = [&](size_t j) { return at(net.faces[size_t(fan.faces[j])], fan.places[j] + 1); };
        auto inOf = [&](size_t j) { return at(net.faces[size_t(fan.faces[j])], fan.places[j] - 1); };
        // Edge j lies between face j and face j+1 (round to face 0 when closed).
        const size_t between = fan.closed ? k : k - 1;
        std::vector<size_t> splits;
        for (size_t j = 0; j < between; ++j)
            if (sel.count(SubDNet::key(v, outOf(j)))) splits.push_back(j);
        int virtualFar = -1;
        size_t virtualAt = 0;
        if (fan.closed && splits.size() == 1 && k >= 3) {
            // The end of a chain of beveled edges: split also along the edge going on most straight, and fill the gap.
            const ON_3dVector d0 = unit(net.pts[size_t(outOf(splits[0]))] - net.pts[size_t(v)]);
            double best = 2;
            for (size_t j = 0; j < between; ++j) {
                if (j == splits[0]) continue;
                const double c = unit(net.pts[size_t(outOf(j))] - net.pts[size_t(v)]) * d0;
                if (c < best) best = c, virtualAt = j;
            }
            virtualFar = outOf(virtualAt);
            splits.push_back(virtualAt);
            std::sort(splits.begin(), splits.end());
        }
        if (splits.empty() || (fan.closed && splits.size() < 2)) continue;
        // Sectors: runs of faces between splits.
        std::vector<std::vector<size_t>> sectors;
        if (fan.closed) {
            for (size_t m = 0; m < splits.size(); ++m) {
                std::vector<size_t> sec;
                const size_t from = splits[m] + 1, to = splits[(m + 1) % splits.size()];
                for (size_t j = from;; ++j) {
                    sec.push_back(j % k);
                    if (j % k == to) break;
                }
                sectors.push_back(sec);
            }
        } else {
            size_t from = 0;
            for (size_t s : splits) {
                std::vector<size_t> sec;
                for (size_t j = from; j <= s; ++j) sec.push_back(j);
                sectors.push_back(sec);
                from = s + 1;
            }
            std::vector<size_t> sec;
            for (size_t j = from; j < k; ++j) sec.push_back(j);
            sectors.push_back(sec);
        }
        std::vector<int> made;
        std::map<size_t, int> sectorOfFace;
        for (size_t m = 0; m < sectors.size(); ++m) {
            const auto& sec = sectors[m];
            const ON_3dPoint p = net.pts[size_t(v)];
            // Rails: edges inside the sector, and the open edges at the ends of an open fan.
            std::vector<int> rails;
            if (!fan.closed && sec.front() == 0) rails.push_back(inOf(0));
            for (size_t q = 0; q + 1 < sec.size(); ++q) rails.push_back(outOf(sec[q]));
            if (!fan.closed && sec.back() == k - 1) rails.push_back(outOf(k - 1));
            ON_3dPoint to;
            if (!rails.empty()) {
                const int r = rails[rails.size() / 2];
                const ON_3dVector d = net.pts[size_t(r)] - p;
                to = p + std::min(distance, 0.45 * d.Length()) * unit(d);
            } else {
                const ON_3dVector da = net.pts[size_t(inOf(sec.front()))] - p, db = net.pts[size_t(outOf(sec.back()))] - p;
                const ON_3dVector bis = unit(unit(da) + unit(db));
                const double half = 0.5 * std::acos(std::clamp(unit(da) * unit(db), -1.0, 1.0));
                const double reach = std::min(distance / std::max(0.1, std::sin(half)), 0.9 * std::min(da.Length(), db.Length()));
                to = bis.IsZero() ? p : p + reach * bis;
            }
            const int n = int(net.pts.size());
            net.pts.push_back(to);
            made.push_back(n);
            for (size_t j : sec) {
                cornerTo[{v, fan.faces[j]}] = n;
                sectorOfFace[j] = int(m);
            }
        }
        if (fan.closed && splits.size() >= 3 && virtualFar < 0) extra.push_back(made);
        if (virtualFar >= 0) {
            const int left = made[size_t(sectorOfFace[virtualAt])], right = made[size_t(sectorOfFace[(virtualAt + 1) % k])];
            extra.push_back({left, right, virtualFar});
        }
        net.corners.erase(v);
    }
    // The faces take their new corners.
    for (const auto& [vf, n] : cornerTo) {
        auto& F = net.faces[size_t(vf.second)];
        const int i = place(F, vf.first);
        if (i >= 0) F[size_t(i)] = n;
    }
    std::vector<int> made;
    std::vector<std::pair<int, int>> shortEdges;
    for (const auto& [a, b] : sel) {
        const auto fs = net.facesOf(a, b);  // faces no longer have a and b ... look them up from the corners
        (void)fs;
        int f1 = -1, f2 = -1;
        for (const auto& [vf, n] : cornerTo)
            if (vf.first == a) {
                const auto& F = net.faces[size_t(vf.second)];
                const int i = place(F, n);
                if (i < 0) continue;
                // The face had a -> b (b now its own new point) or b -> a.
                auto bIs = [&](int x) { return x == b || (cornerTo.count({b, vf.second}) && x == cornerTo.at({b, vf.second})); };
                if (bIs(at(F, i + 1))) f1 = vf.second;
                if (bIs(at(F, i - 1))) f2 = vf.second;
            }
        if (f1 < 0 || f2 < 0) continue;
        auto corner = [&](int p, int f) { return cornerTo.count({p, f}) ? cornerTo.at({p, f}) : p; };
        std::vector<int> strip{corner(a, f1), corner(a, f2), corner(b, f2), corner(b, f1)};
        strip.erase(std::unique(strip.begin(), strip.end()), strip.end());
        if (strip.size() >= 3) {
            made.push_back(int(net.faces.size()));
            net.faces.push_back(strip);
            if (strip.size() == 4) shortEdges.push_back({strip[0], strip[1]});
        }
        net.creases.erase({a, b});
    }
    for (auto& F : extra) {
        made.push_back(int(net.faces.size()));
        net.faces.push_back(F);
    }
    orientNew(net, made);
    // Creases that ran to a beveled point are left off (the point is gone).
    std::erase_if(net.creases, [&](const std::pair<int, int>& e) { return touched.count(e.first) || touched.count(e.second); });
    for (const auto& [p, q] : shortEdges) {
        int cur = p;
        for (int s = 1; s < segments; ++s) {
            if (net.facesOf(cur, q).empty()) break;  // cut already, along another face of the same strip
            const int n = insertEdgeRing(net, cur, q, 1.0 / double(segments - s + 1), true);
            if (n < 0) break;
            cur = n;
        }
    }
    net.compact();
    return made;
}

std::vector<int> bevelPoints(SubDNet& net, const std::vector<int>& points, double distance, std::string* why)
{
    if (distance <= 0) {
        fail(why, "The distance must be more than 0.");
        return {};
    }
    std::vector<int> made;
    for (int v : points) {
        const auto round = facesAtPoints(net);
        const Fan fan = fanOf(net, v, round[size_t(v)]);
        if (fan.faces.size() < 2) continue;
        std::map<int, int> on;  // neighbour -> the new point on the edge to it
        auto pointTo = [&](int w) {
            if (on.count(w)) return on[w];
            const ON_3dVector d = net.pts[size_t(w)] - net.pts[size_t(v)];
            const int n = int(net.pts.size());
            net.pts.push_back(net.pts[size_t(v)] + std::min(distance, 0.45 * d.Length()) * unit(d));
            on[w] = n;
            return n;
        };
        std::vector<int> cap;
        for (size_t j = 0; j < fan.faces.size(); ++j) {
            auto& F = net.faces[size_t(fan.faces[j])];
            const int i = place(F, v);
            const int in = at(F, i - 1), out = at(F, i + 1);
            const int a = pointTo(in), b = pointTo(out);
            F[size_t(i)] = a;
            F.insert(F.begin() + i + 1, b);
            if (cap.empty() || cap.back() != a) cap.push_back(a);
            if (cap.back() != b) cap.push_back(b);
        }
        while (cap.size() > 1 && cap.front() == cap.back()) cap.pop_back();
        if (cap.size() >= 3) {
            made.push_back(int(net.faces.size()));
            net.faces.push_back(cap);
        }
        net.corners.erase(v);
        std::erase_if(net.creases, [&](const std::pair<int, int>& e) { return e.first == v || e.second == v; });
    }
    if (made.empty()) {
        fail(why, "Pick points with two or more faces round them.");
        return {};
    }
    orientNew(net, made);
    net.compact();
    return made;
}

bool expandEdges(SubDNet& net, const std::vector<std::pair<int, int>>& edgeList, double fraction, std::string* why)
{
    std::set<int> fresh;
    bool any = false;
    for (const auto& [a, b] : edgeList) {
        for (int side = 0; side < 2; ++side) {
            const auto fs = net.facesOf(a, b);
            if (size_t(side) >= fs.size()) break;
            const int f = fs[size_t(side)].first;
            const auto F = net.faces[size_t(f)];
            if (F.size() != 4) continue;
            bool touched = false;
            for (int v : F) touched = touched || fresh.count(v);
            if (touched) continue;
            const int u = net.runs(f, a, b) ? a : b;
            const int y = at(F, place(F, u) - 1);
            const size_t before = net.pts.size();
            if (insertEdgeRing(net, u, y, fraction, true) < 0) continue;
            for (size_t i = before; i < net.pts.size(); ++i) fresh.insert(int(i));
            any = true;
        }
    }
    if (!any) fail(why, "No four-sided faces next to those edges to tighten.");
    return any;
}

std::vector<EdgeChain> openEdgeChains(const SubDNet& net, const std::vector<std::pair<int, int>>& edgeList, std::string* why)
{
    std::map<int, int> next;
    std::set<int> hasIn;
    for (const auto& [a, b] : edgeList) {
        const auto fs = net.facesOf(a, b);
        if (fs.size() != 1) continue;
        const int u = net.runs(fs[0].first, a, b) ? a : b, w = u == a ? b : a;
        if (next.count(u)) {
            fail(why, "The open edges branch.");
            return {};
        }
        next[u] = w;
        hasIn.insert(w);
    }
    if (next.empty()) {
        fail(why, "Pick open edges (with a face on one side only).");
        return {};
    }
    std::vector<EdgeChain> out;
    std::set<int> used;
    auto follow = [&](int start) {
        EdgeChain c;
        c.pts.push_back(start);
        used.insert(start);
        int cur = start;
        while (next.count(cur)) {
            const int w = next[cur];
            if (w == start) {
                c.closed = true;
                break;
            }
            if (used.count(w)) break;
            c.pts.push_back(w);
            used.insert(w);
            cur = w;
        }
        out.push_back(c);
    };
    for (const auto& [u, w] : next)
        if (!hasIn.count(u) && !used.count(u)) follow(u);
    for (const auto& [u, w] : next)
        if (!used.count(u)) follow(u);
    return out;
}

namespace {

// Lengths along a chain, 0 to 1 (the closing edge counted for a closed one).
std::vector<double> along(const SubDNet& net, const std::vector<int>& p)
{
    std::vector<double> s{0};
    for (size_t i = 1; i < p.size(); ++i) s.push_back(s.back() + net.pts[size_t(p[i])].DistanceTo(net.pts[size_t(p[i - 1])]));
    const double total = s.back() > 0 ? s.back() : 1;
    for (double& x : s) x /= total;
    return s;
}

}  // namespace

std::vector<int> bridgeOrder(const std::vector<ON_3dPoint>& pts, const EdgeChain& A, const EdgeChain& B, bool otherWay)
{
    const std::vector<int>& P = A.pts;
    auto cost = [&](const std::vector<int>& q) {
        double c = 0;
        const size_t n = std::min(P.size(), q.size());
        for (size_t i = 0; i < n; ++i) c += pts[size_t(P[i * P.size() / n])].DistanceTo(pts[size_t(q[i * q.size() / n])]);
        return c;
    };
    // Each way round, and (for loops) from where on b the points across meet best.
    std::vector<int> way[2];
    double wayCost[2] = {1e300, 1e300};
    for (int flip = 0; flip < 2; ++flip) {
        std::vector<int> q = B.pts;
        if (flip) std::reverse(q.begin(), q.end());
        const size_t starts = B.closed ? q.size() : 1;
        for (size_t s = 0; s < starts; ++s) {
            std::vector<int> r(q.begin() + long(s), q.end());
            r.insert(r.end(), q.begin(), q.begin() + long(s));
            const double c = cost(r);
            if (c < wayCost[flip]) wayCost[flip] = c, way[flip] = r;
        }
    }
    const int best = wayCost[1] < wayCost[0] ? 1 : 0;
    return way[otherWay ? 1 - best : best];
}

std::vector<int> bridgeChains(SubDNet& net, const EdgeChain& A, const EdgeChain& B, int segments, std::string* why, bool otherWay)
{
    if (A.closed != B.closed) {
        fail(why, "Bridge both open edge chains or both closed loops.");
        return {};
    }
    if (A.pts.size() < 2 || B.pts.size() < 2) {
        fail(why, "Each side needs at least one edge.");
        return {};
    }
    // Which way round and (for loops) where to start B so the points across meet best.
    std::vector<int> P = A.pts, Q = bridgeOrder(net.pts, A, B, otherWay);
    if (A.closed) {
        P.push_back(P.front());
        Q.push_back(Q.front());
    }
    std::vector<int> made;
    auto face = [&](std::vector<int> F) {
        F.erase(std::unique(F.begin(), F.end()), F.end());
        if (F.size() >= 3) {
            made.push_back(int(net.faces.size()));
            net.faces.push_back(F);
        }
    };
    if (P.size() == Q.size()) {
        segments = std::max(1, segments);
        std::vector<std::vector<int>> rows{P};
        for (int k = 1; k < segments; ++k) {
            std::vector<int> row;
            const double t = double(k) / segments;
            for (size_t i = 0; i < P.size(); ++i) {
                if (A.closed && i + 1 == P.size()) {
                    row.push_back(row.front());
                    continue;
                }
                row.push_back(int(net.pts.size()));
                net.pts.push_back((1 - t) * net.pts[size_t(P[i])] + t * net.pts[size_t(Q[i])]);
            }
            rows.push_back(row);
        }
        rows.push_back(Q);
        for (size_t k = 0; k + 1 < rows.size(); ++k)
            for (size_t i = 0; i + 1 < P.size(); ++i) face({rows[k][i], rows[k][i + 1], rows[k + 1][i + 1], rows[k + 1][i]});
    } else {
        // Matched by length along each: both step where they meet, else the one that is behind.
        const auto sp = along(net, P), sq = along(net, Q);
        size_t i = 0, j = 0;
        const double close = 0.25 * std::min(1.0 / double(P.size() - 1), 1.0 / double(Q.size() - 1));
        while (i + 1 < P.size() || j + 1 < Q.size()) {
            if (i + 1 == P.size()) {
                face({P[i], Q[j + 1], Q[j]});
                ++j;
            } else if (j + 1 == Q.size()) {
                face({P[i], P[i + 1], Q[j]});
                ++i;
            } else if (std::abs(sp[i + 1] - sq[j + 1]) < close) {
                face({P[i], P[i + 1], Q[j + 1], Q[j]});
                ++i, ++j;
            } else if (sp[i + 1] < sq[j + 1]) {
                face({P[i], P[i + 1], Q[j]});
                ++i;
            } else {
                face({P[i], Q[j + 1], Q[j]});
                ++j;
            }
        }
    }
    // Smooth where the band meets the two sides: creases there (the edge of a cylinder's cap, say) are taken off.
    for (const EdgeChain* c : {&A, &B})
        for (size_t i = 0; i + (c->closed ? 0 : 1) < c->pts.size(); ++i) net.creases.erase(SubDNet::key(c->pts[i], c->pts[(i + 1) % c->pts.size()]));
    for (int v : A.pts) net.corners.erase(v);
    for (int v : B.pts) net.corners.erase(v);
    orientFaces(net);
    return made;
}

std::vector<int> fillChain(SubDNet& net, const EdgeChain& c, std::string* why)
{
    if (!c.closed || c.pts.size() < 3) {
        fail(why, "Fill needs a closed loop of open edges.");
        return {};
    }
    std::vector<int> made;
    const auto& p = c.pts;
    const size_t n = p.size();
    if (n <= 4) {
        made.push_back(int(net.faces.size()));
        net.faces.push_back(p);
    } else {
        ON_3dPoint mid(0, 0, 0);
        for (int v : p) mid += net.pts[size_t(v)];
        mid = mid / double(n);
        const int m = int(net.pts.size());
        net.pts.push_back(mid);
        for (size_t i = 0; i + 1 < n; i += 2) {
            made.push_back(int(net.faces.size()));
            if (i + 2 <= n) net.faces.push_back({m, p[i], p[i + 1], p[(i + 2) % n]});
        }
        if (n % 2) {
            made.push_back(int(net.faces.size()));
            net.faces.push_back({m, p[n - 1], p[0]});
        }
    }
    for (int v : p) net.corners.erase(v);
    orientFaces(net);
    return made;
}

bool stitchChains(SubDNet& net, const EdgeChain& A, const EdgeChain& B, std::string* why)
{
    if (A.pts.size() != B.pts.size() || A.closed != B.closed) {
        fail(why, "Stitch needs the same number of open edges on each side.");
        return false;
    }
    std::vector<int> best;
    double bestCost = 1e300;
    for (int flip = 0; flip < 2; ++flip) {
        std::vector<int> q = B.pts;
        if (flip) std::reverse(q.begin(), q.end());
        const size_t starts = B.closed ? q.size() : 1;
        for (size_t s = 0; s < starts; ++s) {
            std::vector<int> r(q.begin() + long(s), q.end());
            r.insert(r.end(), q.begin(), q.begin() + long(s));
            double c = 0;
            for (size_t i = 0; i < r.size(); ++i) c += net.pts[size_t(A.pts[i])].DistanceTo(net.pts[size_t(r[i])]);
            if (c < bestCost) bestCost = c, best = r;
        }
    }
    std::map<int, int> to;
    for (size_t i = 0; i < best.size(); ++i) {
        const int a = A.pts[i], b = best[i];
        if (a == b) continue;
        net.pts[size_t(a)] = 0.5 * (net.pts[size_t(a)] + net.pts[size_t(b)]);
        to[b] = a;
        net.corners.erase(a);
    }
    for (auto& F : net.faces)
        for (int& v : F)
            if (to.count(v)) v = to[v];
    std::set<std::pair<int, int>> c;
    for (auto [a, b] : net.creases) c.insert(SubDNet::key(to.count(a) ? to[a] : a, to.count(b) ? to[b] : b));
    net.creases = std::move(c);
    net.compact();
    orientFaces(net);
    return true;
}

int weldPoints(SubDNet& net, double tol, bool all)
{
    std::vector<int> cand;
    if (all) {
        cand.resize(net.pts.size());
        std::iota(cand.begin(), cand.end(), 0);
    } else {
        std::set<int> open;
        for (const auto& [k, n] : net.edges())
            if (n == 1) open.insert(k.first), open.insert(k.second);
        cand.assign(open.begin(), open.end());
    }
    std::sort(cand.begin(), cand.end(), [&](int a, int b) { return net.pts[size_t(a)].x < net.pts[size_t(b)].x; });
    std::vector<int> to(net.pts.size());
    std::iota(to.begin(), to.end(), 0);
    std::function<int(int)> root = [&](int v) { return to[size_t(v)] == v ? v : to[size_t(v)] = root(to[size_t(v)]); };
    int joined = 0;
    for (size_t i = 0; i < cand.size(); ++i)
        for (size_t j = i + 1; j < cand.size() && net.pts[size_t(cand[j])].x - net.pts[size_t(cand[i])].x <= tol; ++j)
            if (net.pts[size_t(cand[i])].DistanceTo(net.pts[size_t(cand[j])]) <= tol) {
                const int a = root(cand[i]), b = root(cand[j]);
                if (a != b) to[size_t(std::max(a, b))] = std::min(a, b), ++joined;
            }
    if (!joined) return 0;
    for (auto& F : net.faces) {
        for (int& v : F) v = root(v);
        F.erase(std::unique(F.begin(), F.end()), F.end());
        while (F.size() > 1 && F.front() == F.back()) F.pop_back();
    }
    std::erase_if(net.faces, [](const std::vector<int>& F) { return F.size() < 3; });
    std::set<std::pair<int, int>> c;
    for (auto [a, b] : net.creases)
        if (root(a) != root(b)) c.insert(SubDNet::key(root(a), root(b)));
    net.creases = std::move(c);
    std::set<int> k;
    for (int v : net.corners) k.insert(root(v));
    net.corners = std::move(k);
    net.compact();
    return joined;
}

int orientFaces(SubDNet& net)
{
    std::map<std::pair<int, int>, std::vector<int>> byEdge;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const auto& F = net.faces[f];
        for (size_t i = 0; i < F.size(); ++i) byEdge[SubDNet::key(F[i], at(F, int(i) + 1))].push_back(int(f));
    }
    std::vector<bool> seen(net.faces.size(), false);
    int turned = 0;
    for (size_t root = 0; root < net.faces.size(); ++root) {
        if (seen[root]) continue;
        seen[root] = true;
        std::deque<int> todo{int(root)};
        while (!todo.empty()) {
            const int f = todo.front();
            todo.pop_front();
            const auto F = net.faces[size_t(f)];
            for (size_t i = 0; i < F.size(); ++i) {
                const int u = F[i], w = at(F, int(i) + 1);
                for (int g : byEdge[SubDNet::key(u, w)]) {
                    if (g == f || seen[size_t(g)]) continue;
                    seen[size_t(g)] = true;
                    if (net.runs(g, u, w)) {
                        std::reverse(net.faces[size_t(g)].begin(), net.faces[size_t(g)].end());
                        ++turned;
                    }
                    todo.push_back(g);
                }
            }
        }
    }
    return turned;
}

bool repairNet(SubDNet& net, double tol, std::string& report)
{
    std::vector<std::string> said;
    const size_t pointsBefore = net.pts.size();
    if (const int w = weldPoints(net, tol, true)) said.push_back(std::to_string(w) + " point(s) at one place joined");
    int bad = 0;
    for (auto& F : net.faces) {
        const size_t n = F.size();
        F.erase(std::unique(F.begin(), F.end()), F.end());
        while (F.size() > 1 && F.front() == F.back()) F.pop_back();
        std::set<int> seen(F.begin(), F.end());
        if (seen.size() != F.size() || F.size() < 3) F.clear();
        if (F.size() != n) ++bad;
    }
    std::erase_if(net.faces, [](const std::vector<int>& F) { return F.size() < 3; });
    if (bad) said.push_back(std::to_string(bad) + " face(s) with repeated or too few corners fixed or dropped");
    std::set<std::vector<int>> seenFaces;
    int dup = 0;
    std::vector<std::vector<int>> kept;
    for (auto& F : net.faces) {
        std::vector<int> s = F;
        std::sort(s.begin(), s.end());
        if (!seenFaces.insert(s).second) {
            ++dup;
            continue;
        }
        kept.push_back(F);
    }
    net.faces = std::move(kept);
    if (dup) said.push_back(std::to_string(dup) + " repeated face(s) dropped");
    const size_t pointsNow = net.pts.size();
    net.compact();
    if (net.pts.size() < pointsNow) said.push_back(std::to_string(pointsNow - net.pts.size()) + " unused point(s) dropped");
    if (const int t = orientFaces(net)) said.push_back(std::to_string(t) + " face(s) turned to agree with their neighbours");
    (void)pointsBefore;
    report.clear();
    for (size_t i = 0; i < said.size(); ++i) report += (i ? "; " : "") + said[i];
    return !net.faces.empty();
}

// ---- after the user's three.js SubD tool (docs/commands/subd_extrude_cap.md, docs/commands/subd_cut_loopcut.md)

namespace {

// The points joined to each point by an edge.
std::vector<std::set<int>> pointNeighbours(const SubDNet& net)
{
    std::vector<std::set<int>> out(net.pts.size());
    for (const auto& F : net.faces)
        for (size_t i = 0; i < F.size(); ++i) {
            const int u = F[i], w = at(F, int(i) + 1);
            out[size_t(u)].insert(w);
            out[size_t(w)].insert(u);
        }
    return out;
}

// How upright (1) or flat (0) the link p-q lies on the screen.
double uprightness(const ON_3dPoint& p, const ON_3dPoint& q, const CutView& view)
{
    const ON_3dVector d = q - p;
    const double x = std::abs(d * view.right), y = std::abs(d * view.up);
    return y / (x + y + 1e-12);
}

}  // namespace

std::vector<std::vector<int>> faceRegions(const SubDNet& net, const std::vector<int>& faceList)
{
    std::vector<int> order;
    std::set<int> picked;
    for (int f : faceList)
        if (f >= 0 && size_t(f) < net.faces.size() && picked.insert(f).second) order.push_back(f);
    std::map<std::pair<int, int>, std::vector<int>> byEdge;
    for (int f : order) {
        const auto& F = net.faces[size_t(f)];
        for (size_t i = 0; i < F.size(); ++i) byEdge[SubDNet::key(F[i], at(F, int(i) + 1))].push_back(f);
    }
    std::map<int, std::set<int>> joined;
    for (const auto& [e, fs] : byEdge)
        for (size_t i = 0; i < fs.size(); ++i)
            for (size_t j = i + 1; j < fs.size(); ++j) joined[fs[i]].insert(fs[j]), joined[fs[j]].insert(fs[i]);
    std::vector<std::vector<int>> out;
    std::set<int> seen;
    for (int start : order) {
        if (seen.count(start)) continue;
        std::vector<int> group, todo{start};
        seen.insert(start);
        while (!todo.empty()) {
            const int f = todo.back();
            todo.pop_back();
            group.push_back(f);
            for (int g : joined[f])
                if (seen.insert(g).second) todo.push_back(g);
        }
        std::sort(group.begin(), group.end(), [&](int x, int y) {
            return std::find(order.begin(), order.end(), x) < std::find(order.begin(), order.end(), y);
        });
        out.push_back(group);
    }
    return out;
}

double meanEdgeLength(const SubDNet& net, const std::vector<int>& faceList, const std::vector<std::pair<int, int>>& edgeList)
{
    double sum = 0;
    int n = 0;
    for (int f : faceList) {
        const auto& F = net.faces[size_t(f)];
        for (size_t i = 0; i < F.size(); ++i) sum += net.pts[size_t(F[i])].DistanceTo(net.pts[size_t(at(F, int(i) + 1))]), ++n;
    }
    for (const auto& [a, b] : edgeList) sum += net.pts[size_t(a)].DistanceTo(net.pts[size_t(b)]), ++n;
    return n ? sum / n : 0;
}

std::vector<int> extrudeFaceRegions(SubDNet& net, const std::vector<int>& faceList, double distance, const ON_3dVector& free,
                                    std::string* why)
{
    std::vector<int> sides;
    for (const auto& group : faceRegions(net, faceList)) {
        const auto made = extrudeFaces(net, group, distance, free, why);
        sides.insert(sides.end(), made.begin(), made.end());
    }
    if (sides.empty() && why && why->empty()) *why = "Pick faces to extrude.";
    return sides;
}

std::vector<int> extrudeFacesEach(SubDNet& net, const std::vector<int>& faceList, double distance, const ON_3dVector& free,
                                  std::string* why)
{
    std::vector<int> sides;
    std::set<int> done;
    for (int f : faceList) {
        if (f < 0 || size_t(f) >= net.faces.size() || !done.insert(f).second) continue;
        const auto made = extrudeFaces(net, {f}, distance, free, why);
        sides.insert(sides.end(), made.begin(), made.end());
    }
    if (sides.empty() && why && why->empty()) *why = "Pick faces to extrude.";
    return sides;
}

ON_3dVector edgeStripDirection(const SubDNet& net, int v, const std::set<std::pair<int, int>>& picked)
{
    ON_3dVector sum(0, 0, 0);
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const auto& F = net.faces[f];
        const int i = place(F, v);
        if (i < 0) continue;
        if (picked.count(SubDNet::key(v, at(F, i + 1))) || picked.count(SubDNet::key(at(F, i - 1), v)))
            sum += net.normal(int(f));
    }
    return sum.Unitize() ? sum : ON_3dVector::UnsetVector;
}

std::vector<std::vector<int>> concaveParts(const std::vector<ON_3dPoint>& polygon, bool triangles)
{
    const int n = int(polygon.size());
    if (n < 4) return {};
    ON_3dVector up = ON_3dVector::ZeroVector;
    double size = 0;
    for (int i = 0; i < n; ++i) {
        up += ON_CrossProduct(polygon[size_t(i)] - polygon[0], polygon[size_t((i + 1) % n)] - polygon[0]);
        size = std::max(size, polygon[size_t(i)].DistanceTo(polygon[0]));
    }
    if (!up.Unitize() || !(size > 0)) return {};
    const ON_Plane plane(polygon[0], up);
    std::vector<ON_2dPoint> p;
    for (const auto& q : polygon) {
        double x = 0, y = 0;
        plane.ClosestPointTo(q, &x, &y);
        p.emplace_back(x / size, y / size);
    }
    auto turn = [&](int a, int b, int c) {
        const ON_2dVector u = p[size_t(b)] - p[size_t(a)], v = p[size_t(c)] - p[size_t(b)];
        return u.x * v.y - u.y * v.x;
    };
    const double eps = 1e-9;
    bool concave = false;
    for (int i = 0; i < n; ++i) concave = concave || turn((i + n - 1) % n, i, (i + 1) % n) < -eps;
    if (!concave) return {};
    for (int i = 0; i < n; ++i)  // sides that cross
        for (int j = i + 2; j < n; ++j) {
            if (i == 0 && j == n - 1) continue;
            const int a = i, b = (i + 1) % n, c = j, d = (j + 1) % n;
            if (turn(a, b, c) * turn(a, b, d) < 0 && turn(c, d, a) * turn(c, d, b) < 0) return {};
        }
    // Ears cut off one by one, of those there are the best shaped.
    std::vector<int> left;
    for (int i = 0; i < n; ++i) left.push_back(i);
    std::vector<std::vector<int>> parts;
    while (left.size() > 3) {
        const size_t m = left.size();
        double best = -1;
        size_t ear = m;
        for (size_t i = 0; i < m; ++i) {
            const int a = left[(i + m - 1) % m], b = left[i], c = left[(i + 1) % m];
            const double area = turn(a, b, c);
            if (area <= eps) continue;
            bool empty = true;
            for (int q : left)
                if (q != a && q != b && q != c && turn(a, b, q) >= -eps && turn(b, c, q) >= -eps && turn(c, a, q) >= -eps) empty = false;
            if (!empty) continue;
            const double l = std::max({(p[size_t(b)] - p[size_t(a)]).LengthSquared(), (p[size_t(c)] - p[size_t(b)]).LengthSquared(), (p[size_t(a)] - p[size_t(c)]).LengthSquared()});
            if (area / l > best) best = area / l, ear = i;
        }
        if (ear == m) {  // only corners in line left
            for (size_t i = 0; i < m && ear == m; ++i)
                if (std::abs(turn(left[(i + m - 1) % m], left[i], left[(i + 1) % m])) <= eps) ear = i;
            if (ear == m) return {};
        }
        parts.push_back({left[(ear + m - 1) % m], left[ear], left[(ear + 1) % m]});
        left.erase(left.begin() + long(ear));
    }
    parts.push_back(left);
    if (triangles) return parts;
    // Parts side by side put together again wherever the two stay convex.
    for (bool more = true; more;) {
        more = false;
        for (size_t i = 0; i < parts.size() && !more; ++i)
            for (size_t j = i + 1; j < parts.size() && !more; ++j)
                for (size_t x = 0; x < parts[i].size() && !more; ++x) {
                    const auto &A = parts[i], &B = parts[j];
                    const int a = A[x], b = A[(x + 1) % A.size()];
                    for (size_t y = 0; y < B.size() && !more; ++y) {
                        if (B[y] != b || B[(y + 1) % B.size()] != a) continue;
                        std::vector<int> both;
                        for (size_t k = 1; k <= A.size(); ++k) both.push_back(A[(x + k) % A.size()]);          // b ... a
                        for (size_t k = 2; k < B.size(); ++k) both.push_back(B[(y + k) % B.size()]);  // after a, up to b
                        bool convex = true;
                        for (size_t k = 0; k < both.size(); ++k) convex = convex && turn(both[(k + both.size() - 1) % both.size()], both[k], both[(k + 1) % both.size()]) >= -eps;
                        if (convex) parts[i] = both, parts.erase(parts.begin() + long(j)), more = true;
                    }
                }
    }
    return parts;
}

ON_3dVector edgeOutwardDirection(const SubDNet& net, int v, const std::set<std::pair<int, int>>& picked)
{
    std::vector<ON_3dVector> outs;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const auto& F = net.faces[f];
        const int i = place(F, v);
        if (i < 0) continue;
        for (const auto& [a, b] : {std::pair{v, at(F, i + 1)}, std::pair{at(F, i - 1), v}}) {
            if (!picked.count(SubDNet::key(a, b)) || net.facesOf(a, b).size() != 1) continue;
            ON_3dVector o = ON_CrossProduct(net.pts[size_t(b)] - net.pts[size_t(a)], net.normal(int(f)));
            if (o.Unitize()) outs.push_back(o);
        }
    }
    ON_3dVector sum(0, 0, 0);
    for (const auto& o : outs) sum += o;
    if (!sum.Unitize()) return ON_3dVector::UnsetVector;
    return sum / std::max(0.5, sum * outs[0]);  // no more than twice as far at a sharp corner
}

std::vector<int> extrudeEdgeStrip(SubDNet& net, const std::vector<std::pair<int, int>>& edgeList, double distance,
                                  const ON_3dVector& free, std::string* why, const std::function<ON_3dVector(int)>& way)
{
    std::set<std::pair<int, int>> picked;
    std::vector<std::pair<int, int>> directed;
    for (const auto& [a, b] : edgeList) {
        const auto fs = net.facesOf(a, b);
        if (fs.empty() || !picked.insert(SubDNet::key(a, b)).second) continue;
        // The new face runs the edge against its (first) face, so the strip faces the same way.
        const int u = net.runs(fs[0].first, a, b) ? a : b, w = u == a ? b : a;
        directed.push_back({u, w});
    }
    if (directed.empty()) {
        fail(why, "Pick edges of the SubD to extrude.");
        return {};
    }
    const bool byFree = free.IsValid() && !free.IsZero();
    std::map<int, int> copy;
    for (const auto& [u, w] : directed)
        for (int v : {u, w}) {
            if (copy.count(v)) continue;
            ON_3dVector by = byFree ? free : ON_3dVector::UnsetVector;
            if (way) by = way(v);
            if (!by.IsValid()) {
                const ON_3dVector n = edgeStripDirection(net, v, picked);
                by = distance * (n.IsValid() ? n : ON_3dVector::ZAxis);
            }
            copy[v] = int(net.pts.size());
            net.pts.push_back(net.pts[size_t(v)] + by);
        }
    for (const auto& [v, c] : copy) net.corners.erase(v);
    std::vector<int> made;
    for (const auto& [u, w] : directed) {
        made.push_back(int(net.faces.size()));
        net.faces.push_back({w, u, copy[u], copy[w]});
    }
    return made;
}

EdgeChain openLoopThrough(const SubDNet& net, int a, int b)
{
    EdgeChain none;
    const auto fs = net.facesOf(a, b);
    if (fs.size() != 1) return none;
    const int u0 = net.runs(fs[0].first, a, b) ? a : b, w0 = u0 == a ? b : a;
    std::map<int, std::vector<int>> next;
    for (const auto& [e, n] : net.edges()) {
        if (n != 1) continue;
        const auto f = net.facesOf(e.first, e.second);
        const int u = net.runs(f[0].first, e.first, e.second) ? e.first : e.second;
        next[u].push_back(u == e.first ? e.second : e.first);
    }
    EdgeChain c;
    c.pts = {u0};
    int cur = w0;
    while (cur != u0) {
        if (c.pts.size() > next.size() + 1) return none;
        c.pts.push_back(cur);
        const auto it = next.find(cur);
        if (it == next.end() || it->second.size() != 1) return none;  // ends, or two openings meet here
        cur = it->second[0];
    }
    c.closed = true;
    return c;
}

int capChain(SubDNet& net, const EdgeChain& c, std::string* why)
{
    if (!c.closed || c.pts.size() < 3) {
        fail(why, "SubDCap needs a closed loop of open edges.");
        return -1;
    }
    for (size_t i = 0; i < c.pts.size(); ++i)
        if (net.facesOf(c.pts[i], c.pts[(i + 1) % c.pts.size()]).size() != 1) {
            fail(why, "SubDCap needs a closed loop of open edges.");
            return -1;
        }
    std::vector<int> face(c.pts.rbegin(), c.pts.rend());
    for (int v : face) net.corners.erase(v);
    net.faces.push_back(face);
    return int(net.faces.size()) - 1;
}

std::vector<int> faceCorners(const SubDNet& net, int f)
{
    const auto& F = net.faces[size_t(f)];
    std::vector<int> out;
    for (size_t i = 0; i < F.size(); ++i) {
        const ON_3dPoint p = net.pts[size_t(at(F, int(i) - 1))], x = net.pts[size_t(F[i])], q = net.pts[size_t(at(F, int(i) + 1))];
        ON_3dVector d1 = x - p, d2 = q - x;
        // On the line between its neighbours (turning less than about 3 degrees, going on the same way): no corner.
        if (d1.Unitize() && d2.Unitize() && d1 * d2 > 0 && ON_CrossProduct(d1, d2).Length() < 0.05) continue;
        out.push_back(F[i]);
    }
    if (out.size() < 3) return F;
    return out;
}

int quadCutPair(const SubDNet& net, const std::vector<int>& q, CutDirection d, const CutView& view)
{
    auto mid = [&](int i, int j) { return 0.5 * (net.pts[size_t(q[size_t(i)])] + net.pts[size_t(q[size_t(j)])]); };
    const ON_3dPoint a0 = mid(0, 1), a1 = mid(2, 3), b0 = mid(1, 2), b1 = mid(3, 0);
    const double la = a0.DistanceTo(a1), lb = b0.DistanceTo(b1);
    if (d == CutDirection::Vertical) {
        const double ua = uprightness(a0, a1, view), ub = uprightness(b0, b1, view);
        if (std::abs(ua - ub) > 1e-9) return ua >= ub ? 0 : 1;
    } else if (d == CutDirection::Horizontal) {
        const double ua = uprightness(a0, a1, view), ub = uprightness(b0, b1, view);
        if (std::abs(ua - ub) > 1e-9) return ua <= ub ? 0 : 1;
    }
    return la <= lb ? 0 : 1;
}

int existingMidpoint(const SubDNet& net, int a, int b)
{
    const ON_3dPoint A = net.pts[size_t(a)];
    const ON_3dVector ab = net.pts[size_t(b)] - A;
    const double len2 = ab * ab;
    if (len2 < 1e-24) return -1;
    const auto nb = pointNeighbours(net);
    int best = -1;
    double bestScore = 0.22;  // the user's tool: |t - 0.5| plus the distance off the line over the length, below this
    for (int c : nb[size_t(a)]) {
        if (c == b || !nb[size_t(b)].count(c)) continue;
        const ON_3dPoint P = net.pts[size_t(c)];
        const double t = ((P - A) * ab) / len2;
        if (t <= 0.15 || t >= 0.85) continue;
        const double score = std::abs(t - 0.5) + P.DistanceTo(A + t * ab) / std::sqrt(len2);
        if (score < bestScore) bestScore = score, best = c;
    }
    return best;
}

int midpointOnSide(SubDNet& net, int f, int a, int b)
{
    const auto& F = net.faces[size_t(f)];
    const int ia = place(F, a), ib = place(F, b);
    if (ia < 0 || ib < 0) return -1;
    // The points from a to b along the face, whichever way round does not pass another corner.
    const auto corners = faceCorners(net, f);
    std::vector<int> run;
    for (int dir : {1, -1}) {
        run = {a};
        bool side = true;
        for (int k = ia + dir;; k += dir) {
            const int v = at(F, k);
            if (v == b) break;
            if (std::find(corners.begin(), corners.end(), v) != corners.end() || run.size() > F.size()) {
                side = false;
                break;
            }
            run.push_back(v);
        }
        run.push_back(b);
        if (side) break;
        run.clear();
    }
    if (run.empty()) return -1;
    if (run.size() == 2) return splitEdge(net, a, b, 0.5);
    // A point already on the side near its middle (as existingMidpoint) is used again.
    const ON_3dPoint A = net.pts[size_t(a)];
    const ON_3dVector ab = net.pts[size_t(b)] - A;
    const double len2 = ab * ab;
    if (len2 < 1e-24) return -1;
    auto tOf = [&](int v) { return ((net.pts[size_t(v)] - A) * ab) / len2; };
    int best = -1;
    double bestScore = 0.22;
    for (size_t k = 1; k + 1 < run.size(); ++k) {
        const double t = tOf(run[k]);
        if (t <= 0.15 || t >= 0.85) continue;
        const double score = std::abs(t - 0.5) + net.pts[size_t(run[k])].DistanceTo(A + t * ab) / std::sqrt(len2);
        if (score < bestScore) bestScore = score, best = run[k];
    }
    if (best >= 0) return best;
    // None near the middle: a new point on the piece the middle falls in.
    for (size_t k = 0; k + 1 < run.size(); ++k) {
        const double t0 = tOf(run[k]), t1 = tOf(run[k + 1]);
        if ((t0 - 0.5) * (t1 - 0.5) <= 0 && std::abs(t1 - t0) > 1e-12)
            return splitEdge(net, run[k], run[k + 1], (0.5 - t0) / (t1 - t0));
    }
    return -1;
}

int splitFace(SubDNet& net, int f, int a, int b)
{
    const auto F = net.faces[size_t(f)];
    const int ia = place(F, a), ib = place(F, b);
    const int n = int(F.size());
    if (ia < 0 || ib < 0 || ia == ib) return -1;
    const int gap = std::abs(ia - ib);
    if (gap == 1 || gap == n - 1) return -1;
    std::vector<int> A, B;
    for (int k = ia;; ++k) {
        A.push_back(at(F, k));
        if (at(F, k) == b) break;
    }
    for (int k = ib;; ++k) {
        B.push_back(at(F, k));
        if (at(F, k) == a) break;
    }
    net.faces[size_t(f)] = A;
    net.faces.push_back(B);
    return int(net.faces.size()) - 1;
}

int splitFaceMiddle(SubDNet& net, int f, CutDirection d, const CutView& view)
{
    const auto q = faceCorners(net, f);
    if (q.size() < 4) return -1;
    if (q.size() == 4) {
        const int pair = quadCutPair(net, q, d, view);
        const int m1 = midpointOnSide(net, f, q[size_t(pair)], q[size_t(pair + 1)]);
        const int m2 = midpointOnSide(net, f, q[size_t(pair + 2)], q[size_t((pair + 3) % 4)]);
        if (m1 < 0 || m2 < 0) return -1;
        return splitFace(net, f, m1, m2);
    }
    const size_t n = q.size(), half = n / 2;
    size_t start = 0;
    if (d != CutDirection::Auto) {
        double best = -1;
        for (size_t i = 0; i < n; ++i) {
            const double u = uprightness(net.pts[size_t(q[i])], net.pts[size_t(q[(i + half) % n])], view);
            const double score = d == CutDirection::Vertical ? u : 1 - u;
            if (score > best + 1e-9) best = score, start = i;
        }
    }
    return splitFace(net, f, q[start], q[(start + half) % n]);
}

std::vector<int> loopCut(SubDNet& net, const std::vector<int>& faceList, CutDirection d, const CutView& view, std::string* why)
{
    struct Plan {
        int face;
        std::pair<int, int> e1, e2;
    };
    std::vector<Plan> plan;
    std::set<int> planned;
    for (int start : faceList) {
        if (start < 0 || size_t(start) >= net.faces.size() || planned.count(start) || net.faces[size_t(start)].size() != 4) continue;
        const int pair = quadCutPair(net, net.faces[size_t(start)], d, view);
        std::deque<std::pair<int, int>> todo{{start, pair}};  // face, the place of the first side cut
        while (!todo.empty()) {
            const auto [f, slot] = todo.front();
            todo.pop_front();
            const auto& F = net.faces[size_t(f)];
            if (planned.count(f) || F.size() != 4) continue;
            planned.insert(f);
            const std::pair<int, int> e1{at(F, slot), at(F, slot + 1)}, e2{at(F, slot + 2), at(F, slot + 3)};
            plan.push_back({f, e1, e2});
            for (const auto& [u, w] : {e1, e2}) {
                const auto fs = net.facesOf(u, w);
                if (fs.size() != 2) continue;
                for (const auto& [g, i] : fs) {
                    if (g == f || planned.count(g) || net.faces[size_t(g)].size() != 4) continue;
                    const auto& G = net.faces[size_t(g)];
                    const int s = at(G, i + 1) == w ? i : i - 1;  // i: the place of u in g
                    todo.push_back({g, ((s % 4) + 4) % 4});
                }
            }
        }
    }
    if (plan.empty()) {
        fail(why, "SubDLoopCut starts from four-sided faces.");
        return {};
    }
    std::map<std::pair<int, int>, int> mids;
    for (const Plan& p : plan)
        for (const auto& [u, w] : {p.e1, p.e2}) {
            const auto k = SubDNet::key(u, w);
            if (mids.count(k)) continue;
            int m = existingMidpoint(net, u, w);
            if (m < 0 && !net.facesOf(u, w).empty()) m = splitEdge(net, u, w, 0.5);
            mids[k] = m;
        }
    std::vector<int> cut;
    for (const Plan& p : plan) {
        const int m1 = mids[SubDNet::key(p.e1.first, p.e1.second)], m2 = mids[SubDNet::key(p.e2.first, p.e2.second)];
        if (m1 < 0 || m2 < 0 || m1 == m2) continue;
        const int other = splitFace(net, p.face, m1, m2);
        if (other < 0) continue;
        cut.push_back(p.face);
        cut.push_back(other);
    }
    if (cut.empty()) fail(why, "Nothing to cut there.");
    return cut;
}

// ---- card 39H2

std::vector<std::vector<int>> faceRegions(const SubDNet& net, const std::vector<int>& faceList, double splitAngle)
{
    if (!(splitAngle > 0 && splitAngle < 180)) return faceRegions(net, faceList);
    const double cosLimit = std::cos(splitAngle * ON_PI / 180.0);
    std::vector<std::vector<int>> out;
    for (const auto& group : faceRegions(net, faceList)) {
        // Within each edge-joined group, join again only across edges where the faces turn less than the angle.
        std::map<std::pair<int, int>, std::vector<int>> byEdge;
        for (int f : group) {
            const auto& F = net.faces[size_t(f)];
            for (size_t i = 0; i < F.size(); ++i) byEdge[SubDNet::key(F[i], at(F, int(i) + 1))].push_back(f);
        }
        std::map<int, std::set<int>> joined;
        for (const auto& [e, fs] : byEdge)
            for (size_t i = 0; i < fs.size(); ++i)
                for (size_t j = i + 1; j < fs.size(); ++j)
                    if (net.normal(fs[i]) * net.normal(fs[j]) >= cosLimit) joined[fs[i]].insert(fs[j]), joined[fs[j]].insert(fs[i]);
        std::set<int> seen;
        for (int start : group) {
            if (seen.count(start)) continue;
            std::vector<int> part, todo{start};
            seen.insert(start);
            while (!todo.empty()) {
                const int f = todo.back();
                todo.pop_back();
                part.push_back(f);
                for (int g : joined[f])
                    if (seen.insert(g).second) todo.push_back(g);
            }
            std::sort(part.begin(), part.end(), [&](int x, int y) {
                return std::find(group.begin(), group.end(), x) < std::find(group.begin(), group.end(), y);
            });
            out.push_back(part);
        }
    }
    return out;
}

namespace {

// How a region's rim is pulled in: the rim's edges (as their faces run them) and how each rim point moves for each unit
// of width (a mitre, so it stays that far off both sides).
struct InsetWay {
    std::set<int> faces;
    std::map<int, ON_3dVector> normals;  // each face's before
    std::vector<std::pair<int, int>> rim;
    std::map<int, ON_3dVector> way;
};
InsetWay insetWay(const SubDNet& net, const std::vector<int>& faceList)
{
    InsetWay out;
    for (int f : faceList)
        if (f >= 0 && size_t(f) < net.faces.size()) out.faces.insert(f);
    std::map<std::pair<int, int>, int> uses;
    for (int f : out.faces) {
        const auto& F = net.faces[size_t(f)];
        for (size_t i = 0; i < F.size(); ++i) ++uses[SubDNet::key(F[i], at(F, int(i) + 1))];
    }
    for (int f : out.faces) out.normals[f] = net.normal(f);
    // Each rim edge u -> w (as its face runs it) has its inward side n x (w - u) across its face.
    std::map<int, ON_3dVector> inSide, outSide;  // at w: of the edge coming in; at u: of the edge going out
    for (int f : out.faces) {
        const auto& F = net.faces[size_t(f)];
        for (size_t i = 0; i < F.size(); ++i) {
            const int u = F[i], w = at(F, int(i) + 1);
            if (uses[SubDNet::key(u, w)] != 1) continue;
            out.rim.push_back({u, w});
            ON_3dVector p = ON_CrossProduct(out.normals[f], net.pts[size_t(w)] - net.pts[size_t(u)]);
            if (!p.Unitize()) continue;
            outSide[u] = outSide.count(u) ? outSide[u] + p : p;
            inSide[w] = inSide.count(w) ? inSide[w] + p : p;
        }
    }
    for (const auto& [u, w] : out.rim)
        for (int v : {u, w}) {
            if (out.way.count(v)) continue;
            ON_3dVector p1 = inSide.count(v) ? inSide[v] : ON_3dVector::ZeroVector;
            ON_3dVector p2 = outSide.count(v) ? outSide[v] : ON_3dVector::ZeroVector;
            if (!p1.Unitize()) p1 = p2;
            if (!p2.Unitize()) p2 = p1;
            const double d = 1 + p1 * p2;  // the mitre: the point stays `width` off both sides
            ON_3dVector off = d > 0.25 ? (1 / d) * (p1 + p2) : p1;
            if (off.Length() > 3) off = (3 / off.Length()) * off;
            out.way[v] = off;
        }
    return out;
}

// How many faces and rim edges that width turns over or squeezes to nothing.
int insetTurned(const SubDNet& net, const InsetWay& in, double width)
{
    int turned = 0;
    auto moved = [&](int v) {
        const auto it = in.way.find(v);
        return it == in.way.end() ? net.pts[size_t(v)] : net.pts[size_t(v)] + width * it->second;
    };
    for (int f : in.faces) {
        const auto& F = net.faces[size_t(f)];
        ON_3dVector n(0, 0, 0);
        for (size_t i = 0; i < F.size(); ++i) {
            const ON_3dPoint a = moved(F[i]), b = moved(at(F, int(i) + 1));
            n.x += (a.y - b.y) * (a.z + b.z);
            n.y += (a.z - b.z) * (a.x + b.x);
            n.z += (a.x - b.x) * (a.y + b.y);
        }
        n.Unitize();
        if (n.IsZero() || n * in.normals.at(f) < 0.2) ++turned;
    }
    for (const auto& [u, w] : in.rim)  // a rim edge whose inset copy runs the other way (or is gone): turned over
        if ((moved(w) - moved(u)) * (net.pts[size_t(w)] - net.pts[size_t(u)]) <= 0) ++turned;
    return turned;
}

}  // namespace

double insetWidthLimit(const SubDNet& net, const std::vector<int>& faces)
{
    const InsetWay in = insetWay(net, faces);
    if (in.rim.empty()) return 0;
    ON_BoundingBox box;
    for (int f : in.faces)
        for (int v : net.faces[size_t(f)]) box.Set(net.pts[size_t(v)], box.IsValid());
    double high = std::max(box.Diagonal().Length(), 1e-12);
    for (const auto& [u, w] : in.rim) {  // where an edge's copy shrinks to nothing: linear in the width
        const ON_3dVector e = net.pts[size_t(w)] - net.pts[size_t(u)];
        const double shrink = -((in.way.at(w) - in.way.at(u)) * e);
        if (shrink > 0) high = std::min(high, (e * e) / shrink);
    }
    // The first width at which a face turns over: looked for in steps, then closed in on.
    double low = 0;
    const int steps = 32;
    for (int k = 1; k <= steps; ++k) {
        const double w = high * k / steps;
        if (insetTurned(net, in, w * (1 - 1e-9))) {
            high = w;
            for (int i = 0; i < 40; ++i) {
                const double mid = 0.5 * (low + high);
                (insetTurned(net, in, mid) ? high : low) = mid;
            }
            return low;
        }
        low = w;
    }
    return high;
}

std::vector<int> insetRegion(SubDNet& net, const std::vector<int>& faceList, double width, std::string* note)
{
    if (!(width > 0)) return {};
    const InsetWay in = insetWay(net, faceList);
    if (in.rim.empty()) return {};
    const int turned = note ? insetTurned(net, in, width) : 0;
    std::map<int, int> copy;
    for (const auto& [u, w] : in.rim)
        for (int v : {u, w}) {
            if (copy.count(v)) continue;
            copy[v] = int(net.pts.size());
            net.pts.push_back(net.pts[size_t(v)] + width * in.way.at(v));
        }
    // Creases inside the region go with its faces (card 77P: they were left behind at the points the faces no longer
    // use), and on across the ring to the old rim, so a crease running out of the region is not broken.
    std::set<std::pair<int, int>> rimEdges;
    for (const auto& [u, w] : in.rim) rimEdges.insert(SubDNet::key(u, w));
    std::set<std::pair<int, int>> moved;
    if (!net.creases.empty())
        for (int f : in.faces) {
            const auto& F = net.faces[size_t(f)];
            for (size_t i = 0; i < F.size(); ++i)
                if (const auto k = SubDNet::key(F[i], at(F, int(i) + 1)); net.creases.count(k) && !rimEdges.count(k)) moved.insert(k);
        }
    for (const auto& [a, b] : moved) {
        const int ca = copy.count(a) ? copy[a] : a, cb = copy.count(b) ? copy[b] : b;
        if (ca == a && cb == b) continue;
        net.creases.erase({a, b});
        net.creases.insert(SubDNet::key(ca, cb));
        if (ca != a) net.creases.insert(SubDNet::key(a, ca));
        if (cb != b) net.creases.insert(SubDNet::key(b, cb));
    }
    for (int f : in.faces)
        for (int& v : net.faces[size_t(f)])
            if (copy.count(v)) v = copy[v];
    std::vector<int> ring;
    for (const auto& [u, w] : in.rim) {
        ring.push_back(int(net.faces.size()));
        net.faces.push_back({u, w, copy[w], copy[u]});
    }
    if (turned)
        *note = "the inset (" + std::to_string(width).substr(0, std::to_string(width).find('.') + 3) +
                ") is wider than the faces allow: " + std::to_string(turned) +
                (turned == 1 ? " face turned over or squeezed to nothing; give a smaller Inset"
                             : " faces turned over or squeezed to nothing; give a smaller Inset");
    return ring;
}

double netRayHit(const SubDNet& net, const ON_3dPoint& p, const ON_3dVector& d, const std::set<int>& skip)
{
    double best = -1;
    double size = 0;
    for (const auto& q : net.pts) size = std::max(size, q.DistanceTo(p));
    const double eps = 1e-9 * std::max(1.0, size);
    for (size_t f = 0; f < net.faces.size(); ++f) {
        if (skip.count(int(f))) continue;
        const auto& F = net.faces[f];
        for (size_t i = 1; i + 1 < F.size(); ++i) {
            const ON_3dPoint a = net.pts[size_t(F[0])], b = net.pts[size_t(F[i])], c = net.pts[size_t(F[i + 1])];
            const ON_3dVector e1 = b - a, e2 = c - a;
            const ON_3dVector h = ON_CrossProduct(d, e2);
            const double det = e1 * h;
            if (std::abs(det) < 1e-14 * std::max(1.0, e1.Length() * e2.Length())) continue;
            const ON_3dVector s = p - a;
            const double u = (s * h) / det;
            if (u < -1e-9 || u > 1 + 1e-9) continue;
            const ON_3dVector q = ON_CrossProduct(s, e1);
            const double v = (d * q) / det;
            if (v < -1e-9 || u + v > 1 + 1e-9) continue;
            const double t = (e2 * q) / det;
            if (t > eps && (best < 0 || t < best)) best = t;
        }
    }
    return best;
}



// ---- card 39J2: ExtrudeSubD's face extrusion with 39H2's inset and warnings (moved here from the command)

namespace {
std::string extrudeNumber(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}
}  // namespace

std::string FaceExtrudeReport::text(bool regionNote) const
{
    std::vector<std::string> notes;
    if (regionNote && !individual) {
        std::string r = std::to_string(regions) + (regions == 1 ? " region" : " regions") + " (faces joined edge to edge go together";
        if (splitAngle > 0 && splitAngle < 180) r += ", split where they turn more than " + extrudeNumber(splitAngle) + " degrees";
        if (cornerOnly)
            r += "; " + std::to_string(cornerOnly) + (cornerOnly == 1 ? " pair meets" : " pairs meet") + " only at a corner point, extruded separately";
        notes.push_back(r + ")");
    }
    if (mirrorEdges)
        notes.push_back(std::to_string(mirrorEdges) + (mirrorEdges == 1 ? " edge" : " edges") +
                        " on the half model's mirror plane left open (no side face there, its points kept in the plane, so Reflect joins it)");
    if (insetUsed > 0) notes.push_back("inset " + extrudeNumber(insetUsed) + " first (a ring of faces round each region)");
    if (inward)
        notes.push_back("pushed in " + extrudeNumber(depth) +
                        (knife == inward ? std::string(": a recess") : ": a recess with a rim " + extrudeNumber(insetUsed) + " wide"));
    std::string s = notes.empty() ? std::string() : notes[0];
    for (size_t i = 1; i < notes.size(); ++i) s += "; " + notes[i];
    if (!s.empty()) {
        s[0] = char(std::toupper(static_cast<unsigned char>(s[0])));
        s += ".";
    }
    for (const auto& w : warnings) s += (s.empty() ? "" : " ") + std::string("Warning: ") + w + ".";
    return s;
}

bool extrudeFacesInset(SubDNet& net, const std::vector<int>& faces, double distance, const ON_3dVector& free, const FaceExtrude& how,
                       FaceExtrudeReport& rep, std::string& why)
{
    rep = FaceExtrudeReport();
    rep.individual = how.individual;
    rep.splitAngle = how.splitAngle;
    std::vector<std::vector<int>> groups;
    if (how.individual) {
        std::set<int> seen;
        for (int f : faces)
            if (f >= 0 && size_t(f) < net.faces.size() && seen.insert(f).second) groups.push_back({f});
    } else {
        groups = faceRegions(net, faces, how.splitAngle);
    }
    if (groups.empty()) {
        why = "Pick faces to extrude.";
        return false;
    }
    rep.regions = int(groups.size());
    {
        std::vector<std::set<int>> groupPts(groups.size());
        std::vector<std::set<std::pair<int, int>>> groupEdges(groups.size());
        for (size_t g = 0; g < groups.size(); ++g)
            for (int f : groups[g]) {
                const auto& F = net.faces[size_t(f)];
                for (size_t i = 0; i < F.size(); ++i) {
                    groupPts[g].insert(F[i]);
                    groupEdges[g].insert(SubDNet::key(F[i], F[(i + 1) % F.size()]));
                }
            }
        for (size_t a = 0; a < groups.size(); ++a)
            for (size_t b = a + 1; b < groups.size(); ++b) {
                bool point = false, edge = false;
                for (int v : groupPts[a]) point = point || groupPts[b].count(v);
                for (const auto& e : groupEdges[a]) edge = edge || groupEdges[b].count(e);
                if (point && !edge) ++rep.cornerOnly;
            }
    }
    const bool byFree = free.IsValid() && !free.IsZero();
    double size = 1;
    {
        ON_BoundingBox box;
        for (const auto& p : net.pts) box.Set(p, box.IsValid());
        if (box.IsValid() && box.Diagonal().Length() > 0) size = box.Diagonal().Length();
    }
    const bool checkCrossing = net.faces.size() < 20000;
    for (const auto& g : groups) {
        ON_3dVector n(0, 0, 0);
        for (int f : g) n += net.normal(f);
        n.Unitize();
        const bool in = byFree ? free * n < 0 : distance < 0;
        const double inset = how.inset >= 0 ? how.inset : (in ? 0.2 * meanEdgeLength(net, g) : 0);
        if (inset > 0) {
            std::string note;
            insetRegion(net, g, inset, &note);
            if (!note.empty()) rep.warnings.push_back(note);
            rep.insetUsed = inset;
        }
        if (in) {
            ++rep.inward;
            rep.depth = byFree ? std::abs(free * n) : std::abs(distance);
            if (!(inset > 0)) ++rep.knife;
        }
        std::map<int, ON_3dVector> dir;
        for (int f : g)
            for (int v : net.faces[size_t(f)]) dir[v] = dir.count(v) ? dir[v] + net.normal(f) : net.normal(f);
        if (checkCrossing) {
            std::map<int, std::set<int>> facesAt;
            for (size_t f = 0; f < net.faces.size(); ++f)
                for (int v : net.faces[f])
                    if (dir.count(v)) facesAt[v].insert(int(f));
            for (auto& [v, d] : dir) {
                d.Unitize();
                ON_3dVector move = byFree ? free : distance * d;
                const double len = move.Length();
                if (!(len > 1e-9 * size)) continue;
                move = move / len;
                std::set<int> skip(g.begin(), g.end());
                skip.insert(facesAt[v].begin(), facesAt[v].end());
                const double t = netRayHit(net, net.pts[size_t(v)], move, skip);
                if (t > 0 && t < len * (1 - 1e-6)) {
                    ++rep.crossing;
                    rep.clearance = rep.clearance < 0 ? t : std::min(rep.clearance, t);
                }
            }
        }
        rep.sides += int(extrudeFaces(net, g, distance, free, &why, how.mirrorOpen, &rep.mirrorEdges).size());
        rep.topFaces.insert(rep.topFaces.end(), g.begin(), g.end());
    }
    if (!rep.sides) {
        if (why.empty()) why = "Nothing to extrude.";
        return false;
    }
    why.clear();
    if (!(std::abs(distance) > 1e-9 * size) && !byFree)
        rep.warnings.push_back("the distance is 0: the side faces have no height (zero-thickness faces); undo, or give a distance");
    if (rep.knife)
        rep.warnings.push_back("pushed in with no inset: the outer side and the recess wall meet at the rim with no wall between "
                               "(zero thickness; the smooth surface folds there); undo and give Inset=W (the wall's width, e.g. "
                               "ExtrudeSubD Inset=2 -10), or leave Inset=Auto");
    if (rep.crossing)
        rep.warnings.push_back(std::to_string(rep.crossing) + (rep.crossing == 1 ? " point passes" : " points pass") +
                               " through another face of the SubD (self-intersecting): the nearest is " + extrudeNumber(rep.clearance) +
                               " away; undo and give less than that");
    return true;
}

std::vector<int> socketEndFaces(const SubDNet& net, const std::vector<int>& faces, std::vector<int>* left)
{
    std::vector<int> keep, out;
    for (const auto& region : faceRegions(net, faces)) {
        ON_3dVector way(0, 0, 0);  // area-weighted: twice each face's area along its normal (Newell)
        for (int f : region) {
            const auto& F = net.faces[size_t(f)];
            for (size_t i = 0; i < F.size(); ++i) {
                const ON_3dPoint a = net.pts[size_t(F[i])], b = net.pts[size_t(F[(i + 1) % F.size()])];
                way.x += (a.y - b.y) * (a.z + b.z);
                way.y += (a.z - b.z) * (a.x + b.x);
                way.z += (a.x - b.x) * (a.y + b.y);
            }
        }
        if (!way.Unitize()) {  // no way out (a closed band): kept as given
            keep.insert(keep.end(), region.begin(), region.end());
            continue;
        }
        const double cosMax = std::cos(ON_PI / 4);
        double far = -1e300;
        for (int f : region)
            if (net.normal(f) * way >= cosMax) far = std::max(far, ON_3dVector(net.center(f)) * way);
        const double slack = 0.5 * meanEdgeLength(net, region);
        for (int f : region)
            (net.normal(f) * way >= cosMax && ON_3dVector(net.center(f)) * way >= far - slack ? keep : out).push_back(f);
    }
    std::sort(keep.begin(), keep.end());
    std::sort(out.begin(), out.end());
    if (left) *left = out;
    return keep;
}

bool socketFaces(SubDNet& net, const std::vector<int>& faces, double wall, double depth, bool through, FaceExtrudeReport& rep,
                 std::string& why)
{
    rep = FaceExtrudeReport();
    std::vector<int> list;
    for (int f : faces)
        if (f >= 0 && size_t(f) < net.faces.size()) list.push_back(f);
    std::sort(list.begin(), list.end());
    list.erase(std::unique(list.begin(), list.end()), list.end());
    if (list.empty()) {
        why = "Give the end faces for the socket.";
        return false;
    }
    if (wall < 0 || depth < 0) {
        why = "wall and depth are lengths (0 or more).";
        return false;
    }
    if (wall == 0) {
        // Open end: the faces taken out, their rim an open edge (zero thickness there).
        rep.regions = int(faceRegions(net, list).size());
        deleteFaces(net, list);
        rep.knife = 1;
        rep.warnings.push_back("wall=0: the end faces were taken out and the end left open, its rim a single sheet (zero thickness)");
        return true;
    }
    if (!(depth > 0)) {
        why = "depth is the socket's depth (more than 0); for an open end with no depth give wall=0.";
        return false;
    }
    FaceExtrude how;
    how.inset = wall;
    if (!extrudeFacesInset(net, list, -depth, ON_3dVector::UnsetVector, how, rep, why)) return false;
    if (through) {
        // The floors taken out: a real hole (an open rim in the surface) at the bottom of each socket.
        std::vector<int> floor = rep.topFaces;
        std::sort(floor.begin(), floor.end());
        deleteFaces(net, floor);
        rep.topFaces.clear();
    }
    return true;
}

}  // namespace dn
