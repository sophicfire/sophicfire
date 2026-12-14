// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/BalloonLab.h"

#include <algorithm>
#include <cmath>

#include "core/Document.h"
#include "core/Meshing.h"

namespace dn {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr size_t kUndoLimit = 200;

ON_3dVector unit(ON_3dVector v, const ON_3dVector& fallback)
{
    return v.Unitize() ? v : fallback;
}

}  // namespace

// ---------------------------------------------------------------- meshes

std::shared_ptr<DisplayMesh> balloonTubeMesh(const BalloonPath& path, double r, bool capStart, bool capEnd, int sides)
{
    auto m = std::make_shared<DisplayMesh>();
    const double L = path.length();
    if (path.pts.size() < 2 || !(L > 0) || !(r > 0)) return m;
    sides = std::max(6, sides);
    const bool closed = path.closed;
    const int rings = std::clamp(int(std::ceil(L / (0.45 * r))) + 1, 3, 800);
    const int n = closed ? rings - 1 : rings;  // a closed one's last ring is its first
    std::vector<ON_3dPoint> P(static_cast<size_t>(n));
    std::vector<ON_3dVector> T(static_cast<size_t>(n)), N(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        const double s = L * i / (rings - 1);
        P[size_t(i)] = path.pointAt(s);
        T[size_t(i)] = unit(path.tangentAt(s), ON_3dVector::ZAxis);
    }
    // Rotation-minimising frames (double reflection).
    ON_3dVector n0;
    n0.PerpendicularTo(T[0]);
    N[0] = unit(n0, ON_3dVector::XAxis);
    for (int i = 0; i + 1 < n; ++i) {
        const ON_3dVector v1 = P[size_t(i + 1)] - P[size_t(i)];
        const double c1 = v1 * v1;
        if (c1 < 1e-30) {
            N[size_t(i + 1)] = N[size_t(i)];
            continue;
        }
        const ON_3dVector rL = N[size_t(i)] - (2 / c1) * (v1 * N[size_t(i)]) * v1;
        const ON_3dVector tL = T[size_t(i)] - (2 / c1) * (v1 * T[size_t(i)]) * v1;
        const ON_3dVector v2 = T[size_t(i + 1)] - tL;
        const double c2 = v2 * v2;
        ON_3dVector ni = c2 < 1e-30 ? rL : rL - (2 / c2) * (v2 * rL) * v2;
        ni = ni - (ni * T[size_t(i + 1)]) * T[size_t(i + 1)];
        N[size_t(i + 1)] = unit(ni, N[size_t(i)]);
    }
    // A closed one: the frames' twist round the loop spread evenly, so the seam meets.
    std::vector<double> twist(size_t(n), 0.0);
    if (closed && n > 2) {
        ON_3dVector last = N[size_t(n - 1)];
        // Carried one more step to the first point.
        const ON_3dVector v1 = P[0] - P[size_t(n - 1)];
        const double c1 = v1 * v1;
        if (c1 > 1e-30) {
            const ON_3dVector rL = last - (2 / c1) * (v1 * last) * v1;
            const ON_3dVector tL = T[size_t(n - 1)] - (2 / c1) * (v1 * T[size_t(n - 1)]) * v1;
            const ON_3dVector v2 = T[0] - tL;
            const double c2 = v2 * v2;
            last = c2 < 1e-30 ? rL : rL - (2 / c2) * (v2 * rL) * v2;
        }
        last = unit(last - (last * T[0]) * T[0], N[0]);
        const ON_3dVector b0 = ON_CrossProduct(T[0], N[0]);
        const double angle = std::atan2(last * b0, last * N[0]);  // where the carried frame ends, from the first's
        for (int i = 0; i < n; ++i) twist[size_t(i)] = -angle * i / n;
    }
    auto ring = [&](const ON_3dPoint& c, const ON_3dVector& t, const ON_3dVector& nn, double rad, double tw) {
        const ON_3dVector b = ON_CrossProduct(t, nn);
        const int start = int(m->vertices.size());
        for (int k = 0; k < sides; ++k) {
            const double a = 2 * kPi * k / sides + tw;
            const ON_3dVector d = std::cos(a) * nn + std::sin(a) * b;
            m->vertices.push_back(c + rad * d);
            m->normals.push_back(d);
        }
        return start;
    };
    std::vector<int> starts;
    for (int i = 0; i < n; ++i) starts.push_back(ring(P[size_t(i)], T[size_t(i)], N[size_t(i)], r, twist[size_t(i)]));
    auto band = [&](int a, int b) {  // ring a to ring b (b further along)
        for (int k = 0; k < sides; ++k) {
            const int k1 = (k + 1) % sides;
            m->faces.push_back({a + k, a + k1, b + k1, b + k});
        }
    };
    for (int i = 0; i + 1 < n; ++i) band(starts[size_t(i)], starts[size_t(i + 1)]);
    if (closed) band(starts[size_t(n - 1)], starts[0]);
    // Round caps: rings up a half sphere and a pole.
    auto cap = [&](int end) {
        const bool atStart = end == 0;
        const ON_3dPoint c = P[size_t(end)];
        const ON_3dVector t = atStart ? -T[0] : T[size_t(n - 1)];
        const ON_3dVector nn = N[size_t(end)];
        const double tw = twist[size_t(end)];
        constexpr int kLat = 5;
        int prev = starts[size_t(end)];
        for (int j = 1; j < kLat; ++j) {
            const double phi = 0.5 * kPi * j / kLat;
            const int cur = ring(c + r * std::sin(phi) * t, atStart ? T[0] : T[size_t(n - 1)], nn, r * std::cos(phi), tw);
            // Normals of the cap's rings point out of the sphere, not across the tube.
            for (int k = 0; k < sides; ++k) {
                const ON_3dVector d = m->vertices[size_t(cur + k)] - c;
                m->normals[size_t(cur + k)] = unit(d, t);
            }
            if (atStart) band(cur, prev);
            else band(prev, cur);
            prev = cur;
        }
        const int pole = int(m->vertices.size());
        m->vertices.push_back(c + r * t);
        m->normals.push_back(t);
        for (int k = 0; k < sides; ++k) {
            const int k1 = (k + 1) % sides;
            if (atStart) m->faces.push_back({pole, prev + k1, prev + k, prev + k});
            else m->faces.push_back({prev + k, prev + k1, pole, pole});
        }
    };
    if (!closed) {
        if (capStart) cap(0);
        if (capEnd) cap(n - 1);
    }
    return m;
}

std::shared_ptr<DisplayMesh> balloonSphereMesh(const ON_3dPoint& c, double r, int sides)
{
    auto m = std::make_shared<DisplayMesh>();
    sides = std::max(8, sides);
    const int lat = std::max(4, sides / 2);
    for (int j = 0; j <= lat; ++j) {
        const double v = kPi * j / lat;  // from the south pole
        for (int k = 0; k < sides; ++k) {
            const double u = 2 * kPi * k / sides;
            const ON_3dVector d(std::sin(v) * std::cos(u), std::sin(v) * std::sin(u), -std::cos(v));
            m->vertices.push_back(c + r * d);
            m->normals.push_back(d);
        }
    }
    for (int j = 0; j < lat; ++j)
        for (int k = 0; k < sides; ++k) {
            const int k1 = (k + 1) % sides;
            const int a = j * sides + k, b = j * sides + k1, cc = (j + 1) * sides + k1, d = (j + 1) * sides + k;
            m->faces.push_back({a, b, cc, d});
        }
    return m;
}

// ---------------------------------------------------------------- the scene

const LabBalloon* BalloonLabScene::find(int id) const
{
    for (const LabBalloon& b : m_items)
        if (b.id == id) return &b;
    return nullptr;
}

int BalloonLabScene::add(LabBalloon b)
{
    b.id = m_next++;
    m_items.push_back(std::move(b));
    changed(m_items.back().id);
    return m_items.back().id;
}

bool BalloonLabScene::replace(const LabBalloon& b)
{
    for (LabBalloon& x : m_items)
        if (x.id == b.id) {
            x = b;
            changed(b.id);
            return true;
        }
    return false;
}

bool BalloonLabScene::remove(int id)
{
    const auto it = std::find_if(m_items.begin(), m_items.end(), [id](const LabBalloon& b) { return b.id == id; });
    if (it == m_items.end()) return false;
    m_items.erase(it);
    ++m_revision;
    m_selected.erase(std::remove(m_selected.begin(), m_selected.end(), id), m_selected.end());
    m_cache.erase(id);
    return true;
}

size_t BalloonLabScene::visibleCount() const
{
    return size_t(std::count_if(m_items.begin(), m_items.end(), [](const LabBalloon& b) { return !b.hidden; }));
}

void BalloonLabScene::select(const std::vector<int>& ids)
{
    m_selected.clear();
    for (int id : ids)
        if (find(id) && !isSelected(id)) m_selected.push_back(id);
}

void BalloonLabScene::toggle(int id)
{
    if (isSelected(id)) m_selected.erase(std::remove(m_selected.begin(), m_selected.end(), id), m_selected.end());
    else if (find(id)) m_selected.push_back(id);
}

bool BalloonLabScene::isSelected(int id) const { return std::find(m_selected.begin(), m_selected.end(), id) != m_selected.end(); }

std::vector<int> BalloonLabScene::selectedTubes() const
{
    std::vector<int> out;
    for (int id : m_selected)
        if (const LabBalloon* b = find(id); b && !b->sphere) out.push_back(id);
    return out;
}

void BalloonLabScene::record()
{
    m_undo.push_back({m_items, m_selected});
    if (m_undo.size() > kUndoLimit) m_undo.erase(m_undo.begin());
    m_redo.clear();
}

bool BalloonLabScene::undo()
{
    if (m_undo.empty()) return false;
    m_redo.push_back({m_items, m_selected});
    m_items = std::move(m_undo.back().items);
    m_selected = std::move(m_undo.back().selected);
    m_undo.pop_back();
    for (const LabBalloon& b : m_items) changed(b.id);
    return true;
}

bool BalloonLabScene::redo()
{
    if (m_redo.empty()) return false;
    m_undo.push_back({m_items, m_selected});
    m_items = std::move(m_redo.back().items);
    m_selected = std::move(m_redo.back().selected);
    m_redo.pop_back();
    for (const LabBalloon& b : m_items) changed(b.id);
    return true;
}

void BalloonLabScene::changed(int id)
{
    ++m_version[id];
    ++m_revision;
}

const BalloonLabScene::Cache& BalloonLabScene::cached(const LabBalloon& b) const
{
    Cache& c = m_cache[b.id];
    const auto v = m_version.find(b.id);
    const int version = v == m_version.end() ? 0 : v->second;
    // A cache is good while the balloon is the same version; undo and redo change every version (cheap to remake).
    if (c.version == version && c.mesh) return c;
    c.version = version;
    if (b.sphere) {
        c.path = BalloonPath{};
        c.mesh = balloonSphereMesh(b.center, b.radius);
    } else {
        auto curve = centerline(b);
        c.path = curve ? balloonPath(*curve) : balloonPath(b.points, b.closed);
        c.mesh = balloonTubeMesh(c.path, b.radius, b.capStart, b.capEnd);
    }
    return c;
}

std::unique_ptr<ON_NurbsCurve> BalloonLabScene::centerline(const LabBalloon& b) const
{
    if (b.sphere) return nullptr;
    return balloonCenterline(b.points, b.closed && b.points.size() >= 3, b.kind);
}

const BalloonPath& BalloonLabScene::path(const LabBalloon& b) const { return cached(b).path; }

BalloonInfo BalloonLabScene::info(const LabBalloon& b) const
{
    BalloonInfo i;
    i.sphere = b.sphere;
    i.radius = b.radius;
    i.center = b.center;
    if (!b.sphere) {
        i.closed = b.closed;
        i.capStart = b.capStart;
        i.capEnd = b.capEnd;
        i.kind = b.kind;
        i.through = b.points;
        i.path = path(b).pts;
    }
    return i;
}

std::shared_ptr<const DisplayMesh> BalloonLabScene::mesh(const LabBalloon& b) const { return cached(b).mesh; }

std::optional<BalloonHit> BalloonLabScene::hit(const ON_Line& ray, double offset) const
{
    std::vector<BalloonShape> shapes;
    for (const LabBalloon& b : m_items)
        if (!b.hidden) shapes.push_back({std::uint64_t(b.id), info(b)});
    return balloonRayHit(shapes, ray, offset);
}

ON_BoundingBox BalloonLabScene::box(const std::vector<int>& ids) const
{
    ON_BoundingBox bb;
    for (const LabBalloon& b : m_items) {
        if (b.hidden || (!ids.empty() && std::find(ids.begin(), ids.end(), b.id) == ids.end())) continue;
        const double r = b.radius;
        if (b.sphere) {
            bb.Union(ON_BoundingBox(b.center - ON_3dVector(r, r, r), b.center + ON_3dVector(r, r, r)));
        } else {
            for (const ON_3dPoint& p : path(b).pts) bb.Union(ON_BoundingBox(p - ON_3dVector(r, r, r), p + ON_3dVector(r, r, r)));
        }
    }
    return bb;
}

// ---------------------------------------------------------------- edits

bool BalloonLabScene::breakAt(int id, const ON_3dPoint& near, std::string* why)
{
    const LabBalloon* b = find(id);
    if (!b || b->sphere) {
        if (why) *why = "Click on a balloon tube to break it.";
        return false;
    }
    auto curve = centerline(*b);
    if (!curve) return false;
    const double at = path(*b).nearest(near);
    const auto pieces = balloonBreak(*curve, b->radius, at, why);
    if (pieces.empty()) return false;
    const LabBalloon old = *b;
    record();
    remove(id);
    std::vector<int> made;
    for (size_t k = 0; k < pieces.size(); ++k) {
        LabBalloon n = old;
        n.points = pieces[k];
        n.closed = false;
        // The cut ends round; the old ends as they were.
        n.capStart = old.closed || k > 0 ? true : old.capStart;
        n.capEnd = old.closed || k + 1 < pieces.size() ? true : old.capEnd;
        made.push_back(add(std::move(n)));
    }
    select(made);
    return true;
}

bool BalloonLabScene::joinSelected(BalloonBridge bridge, std::string* why)
{
    const auto tubes = selectedTubes();
    std::optional<BalloonJoined> j;
    if (tubes.size() == 1) j = balloonClose(info(*find(tubes[0])), bridge, why);
    else if (tubes.size() == 2) j = balloonJoin(info(*find(tubes[0])), info(*find(tubes[1])), bridge, why);
    else {
        if (why) *why = "Select two open tubes to join, or one to close into a loop.";
        return false;
    }
    if (!j) return false;
    LabBalloon n = *find(tubes[0]);
    n.points = j->points;
    n.closed = j->closed;
    n.kind = j->kind;
    n.radius = j->radius;
    n.capStart = j->capStart;
    n.capEnd = j->capEnd;
    record();
    for (int id : tubes) remove(id);
    select({add(std::move(n))});
    return true;
}

int BalloonLabScene::rebuildSelected(int count)
{
    const auto tubes = selectedTubes();
    if (tubes.empty()) return 0;
    record();
    int done = 0;
    for (int id : tubes) {
        LabBalloon b = *find(id);
        auto curve = centerline(b);
        if (!curve) continue;
        b.points = balloonRebuild(*curve, count);
        if (b.points.size() >= 2) replace(b), ++done;
    }
    return done;
}

int BalloonLabScene::tweenSelected(int count, std::string* why)
{
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return 0;
    };
    if (m_selected.size() != 2) return fail("Select two balloons (two tubes or two spheres) to tween.");
    const LabBalloon a = *find(m_selected[0]), b = *find(m_selected[1]);
    if (a.sphere != b.sphere) return fail("Tween takes two tubes or two spheres.");
    if (!a.sphere && a.closed != b.closed) return fail("Both tubes must be open, or both loops.");
    count = std::clamp(count, 1, 32);
    std::vector<std::vector<ON_3dPoint>> rows;
    if (!a.sphere) {
        auto ca = centerline(a), cb = centerline(b);
        if (!ca || !cb) return fail("A tube's centerline could not be made.");
        rows = balloonTweenPoints(*ca, *cb, a.closed, count);
        if (int(rows.size()) != count) return fail("The tubes could not be blended.");
    }
    auto blend = [](const ON_Color& p, const ON_Color& q, double t) {
        if (p == ON_Color::UnsetColor) return q;
        if (q == ON_Color::UnsetColor) return p;
        return ON_Color(int(std::lround((1 - t) * p.Red() + t * q.Red())), int(std::lround((1 - t) * p.Green() + t * q.Green())),
                        int(std::lround((1 - t) * p.Blue() + t * q.Blue())));
    };
    record();
    std::vector<int> made;
    for (int k = 1; k <= count; ++k) {
        const double t = double(k) / (count + 1);
        LabBalloon n = t <= 0.5 ? a : b;
        n.radius = (1 - t) * a.radius + t * b.radius;
        n.color = blend(a.color, b.color, t);
        n.hidden = false;
        if (n.sphere) n.center = (1 - t) * a.center + t * b.center;
        else {
            n.points = rows[size_t(k - 1)];
            n.kind = a.kind;
            n.capStart = a.capStart || b.capStart;
            n.capEnd = a.capEnd || b.capEnd;
        }
        made.push_back(add(std::move(n)));
    }
    select(made);
    return int(made.size());
}

int BalloonLabScene::copySelected(const std::vector<ON_Xform>& moves)
{
    if (m_selected.empty() || moves.empty()) return 0;
    record();
    const std::vector<int> from = m_selected;
    std::vector<int> made;
    for (const ON_Xform& x : moves)
        for (int id : from) {
            LabBalloon n = *find(id);
            n.hidden = false;
            if (n.sphere) n.center = x * n.center;
            for (ON_3dPoint& p : n.points) p = x * p;
            made.push_back(add(std::move(n)));
        }
    return int(made.size());
}

int BalloonLabScene::arrayLinear(const ON_3dVector& step, int count)
{
    std::vector<ON_Xform> moves;
    for (int i = 1; i < std::clamp(count, 2, 64); ++i) moves.push_back(ON_Xform::TranslationTransformation(double(i) * step));
    return copySelected(moves);  // the originals stay selected, as in the tool
}

int BalloonLabScene::arrayPolar(const ON_Line& axis, int count)
{
    count = std::clamp(count, 2, 64);
    const ON_3dVector dir = axis.Direction();
    if (dir.IsTiny()) return 0;
    std::vector<ON_Xform> moves;
    for (int i = 1; i < count; ++i) {
        ON_Xform r;
        r.Rotation(2 * kPi * i / count, dir, axis.from);
        moves.push_back(r);
    }
    return copySelected(moves);
}

int BalloonLabScene::mirror(const ON_Plane& plane)
{
    const size_t before = m_items.size();
    const int n = copySelected({ON_Xform::MirrorTransformation(plane.plane_equation)});
    std::vector<int> made;
    for (size_t i = before; i < m_items.size(); ++i) made.push_back(m_items[i].id);
    if (n) select(made);  // the tool selects the mirrored copies
    return n;
}

int BalloonLabScene::duplicate(const ON_3dVector& offset)
{
    const size_t before = m_items.size();
    const int n = copySelected({ON_Xform::TranslationTransformation(offset)});
    std::vector<int> made;
    for (size_t i = before; i < m_items.size(); ++i) made.push_back(m_items[i].id);
    if (n) select(made);
    return n;
}

int BalloonLabScene::moveSelected(const ON_Xform& x, bool rec)
{
    if (m_selected.empty()) return 0;
    if (rec) record();
    int n = 0;
    for (int id : m_selected) {
        LabBalloon b = *find(id);
        if (b.sphere) b.center = x * b.center;
        for (ON_3dPoint& p : b.points) p = x * p;
        replace(b), ++n;
    }
    return n;
}

int BalloonLabScene::deleteSelected()
{
    if (m_selected.empty()) return 0;
    record();
    const std::vector<int> ids = m_selected;
    for (int id : ids) remove(id);
    return int(ids.size());
}

int BalloonLabScene::hideSelected()
{
    if (m_selected.empty()) return 0;
    record();
    int n = 0;
    for (int id : m_selected) {
        LabBalloon b = *find(id);
        b.hidden = true;
        replace(b), ++n;
    }
    m_selected.clear();
    return n;
}

int BalloonLabScene::showAll()
{
    const bool any = std::any_of(m_items.begin(), m_items.end(), [](const LabBalloon& b) { return b.hidden; });
    if (!any) return 0;
    record();
    int n = 0;
    for (LabBalloon b : m_items)
        if (b.hidden) b.hidden = false, replace(b), ++n;
    return n;
}

int BalloonLabScene::colorSelected(const ON_Color& c)
{
    if (m_selected.empty()) return 0;
    record();
    for (int id : m_selected) {
        LabBalloon b = *find(id);
        b.color = c;
        replace(b);
    }
    return int(m_selected.size());
}

int BalloonLabScene::styleSelected(double radius, const ON_Color& c)
{
    if (m_selected.empty() || !(radius > 0)) return 0;
    record();
    for (int id : m_selected) {
        LabBalloon b = *find(id);
        b.radius = radius;
        if (c != ON_Color::UnsetColor) b.color = c;
        replace(b);
    }
    return int(m_selected.size());
}

int BalloonLabScene::addSphere(const ON_3dPoint& center, double radius, const ON_Color& c)
{
    if (!center.IsValid() || !(radius > 0)) return 0;
    record();
    LabBalloon s;
    s.sphere = true;
    s.center = center;
    s.radius = radius;
    s.color = c;
    const int id = add(std::move(s));
    select({id});
    return id;
}

int BalloonLabScene::importJson(const std::string& text, std::string* why)
{
    std::vector<DongBalloon> in;
    std::string w;
    if (!readDongBalloons(text, in, w)) {
        if (why) *why = w;
        return 0;
    }
    record();
    std::vector<int> made;
    for (const DongBalloon& d : in) {
        LabBalloon b;
        b.sphere = d.sphere;
        b.points = d.points;
        b.center = d.center;
        b.radius = d.radius;
        b.closed = d.closed;
        b.kind = d.kind;
        b.capStart = d.capStart;
        b.capEnd = d.capEnd;
        b.color = d.color;
        b.material = d.material;
        b.hidden = d.hidden;
        if (!b.sphere && b.points.size() < (b.closed ? 3u : 2u)) continue;
        made.push_back(add(std::move(b)));
    }
    select({});
    return int(made.size());
}

// ---------------------------------------------------------------- kept, exported

std::string BalloonLabScene::toJson() const
{
    std::vector<DongBalloon> out;
    for (const LabBalloon& b : m_items) {
        DongBalloon d;
        d.sphere = b.sphere;
        d.points = b.points;
        d.center = b.center;
        d.radius = b.radius;
        d.closed = b.closed;
        d.kind = b.kind;
        d.capStart = b.capStart;
        d.capEnd = b.capEnd;
        d.color = b.color;
        d.material = b.material;
        d.hidden = b.hidden;
        out.push_back(std::move(d));
    }
    return writeDongBalloons(out);
}

void BalloonLabScene::clear()
{
    m_items.clear();
    m_selected.clear();
    m_undo.clear();
    m_redo.clear();
    m_cache.clear();
    ++m_revision;
}

bool BalloonLabScene::load(const std::string& json, std::string* why)
{
    clear();
    if (json.empty()) return true;
    const int n = importJson(json, why);
    m_undo.clear();
    m_redo.clear();
    return n > 0;
}

// ---------------------------------------------------------------- Convert

std::vector<std::uint64_t> BalloonLabScene::convert(Document& doc, bool nurbs, std::string* report) const
{
    std::vector<std::uint64_t> ids;
    int tubes = 0, spheres = 0, failed = 0;
    for (const LabBalloon& b : m_items) {
        std::vector<ObjectId> made;
        if (b.sphere) {
            const ObjectId id = addBalloonSphere(doc, b.center, b.radius);
            if (!id) {
                ++failed;
                continue;
            }
            made.push_back(id), ++spheres;
        } else {
            BalloonTubeOptions o;
            o.radius = b.radius;
            o.capStart = b.capStart;
            o.capEnd = b.capEnd;
            o.nurbs = nurbs;
            const BalloonAdded a = addBalloonTube(doc, b.points, b.closed && b.points.size() >= 3, b.kind, o);
            if (!a.tube) {
                ++failed;
                continue;
            }
            made = {a.curve, a.tube};
            ++tubes;
        }
        if (!b.material.empty())
            if (const Object* t = doc.find(made.back())) {
                auto g = std::unique_ptr<ON_Geometry>(t->geometry->Duplicate());
                g->SetUserString(L"DNURBS.Balloon.Material", ON_wString(b.material.c_str()));
                doc.replace(made.back(), *g);
            }
        for (ObjectId id : made) {
            if (b.color != ON_Color::UnsetColor) doc.setObjectColor(id, b.color);
            if (b.hidden) doc.setState(id, true, false);
            ids.push_back(id);
        }
    }
    if (report) {
        *report = std::to_string(tubes) + (tubes == 1 ? " balloon tube" : " balloon tubes") + " (each with its centerline, History) and " +
                  std::to_string(spheres) + (spheres == 1 ? " sphere" : " spheres") + " made" + (nurbs ? " (NURBS)." : " (SubD).");
        if (failed) *report += " " + std::to_string(failed) + " could not be made.";
    }
    return ids;
}

}  // namespace dn
