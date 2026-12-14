// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SquishBack.h"

#include <algorithm>
#include <cmath>
#include <functional>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Rebuild.h"
#include "core/SplitIso.h"
#include "core/SurfaceTools.h"

namespace dn {

// What a flat surface or mesh was made from, kept on it and saved with it (docs/commands/squish_back.md).
class SquishSource : public ON_UserData {
    ON_OBJECT_DECLARE(SquishSource);

public:
    SquishSource();
    SquishSource(const SquishSource&) = default;
    SquishSource& operator=(const SquishSource&) = default;

    struct Face {
        std::shared_ptr<const ON_Surface> original;  // where it was when it was made flat
        ON_Interval du, dv;                          // the flat face's surface's domain then
        std::vector<ON_3dPoint> marks;               // the flat surface at 5 x 5 points of it then
    };
    std::vector<Face> faces;
    int meshFaces = -1;                     // a mesh: its face count, the original's vertices, a few flat ones
    std::vector<ON_3dPoint> meshOriginal;
    std::vector<int> meshMarkAt;
    std::vector<ON_3dPoint> meshMarks;

    bool GetDescription(ON_wString& d) override
    {
        d = L"Sophicfire: what a squished or unrolled surface was made from";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override;
    bool Read(ON_BinaryArchive& a) override;
};

ON_OBJECT_IMPLEMENT(SquishSource, ON_UserData, "FF558529-F1A4-418F-B1A3-D021B39AD7C3");

namespace {

const ON_UUID kApplication = ON_UuidFromString("4B4A3E17-6761-4328-8042-2617D7C12029");

}  // namespace

SquishSource::SquishSource()
{
    m_userdata_uuid = ON_CLASS_ID(SquishSource);
    m_application_uuid = kApplication;
    m_userdata_copycount = 1;  // copies (Copy, Mirror, ...) keep it
}

bool SquishSource::Write(ON_BinaryArchive& a) const
{
    if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
    bool ok = a.WriteInt(int(faces.size()));
    for (const Face& f : faces) {
        ok = ok && a.WriteObject(*f.original) && a.WriteInterval(f.du) && a.WriteInterval(f.dv) && a.WriteInt(int(f.marks.size()));
        for (const ON_3dPoint& p : f.marks) ok = ok && a.WritePoint(p);
    }
    ok = ok && a.WriteInt(meshFaces) && a.WriteInt(int(meshOriginal.size()));
    for (const ON_3dPoint& p : meshOriginal) ok = ok && a.WritePoint(p);
    ok = ok && a.WriteInt(int(meshMarkAt.size()));
    for (size_t k = 0; k < meshMarkAt.size(); ++k) ok = ok && a.WriteInt(meshMarkAt[k]) && a.WritePoint(meshMarks[k]);
    return a.EndWrite3dmChunk() && ok;
}

bool SquishSource::Read(ON_BinaryArchive& a)
{
    faces.clear(), meshOriginal.clear(), meshMarkAt.clear(), meshMarks.clear(), meshFaces = -1;
    int major = 0, minor = 0;
    if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
    bool ok = major == 1;
    int n = 0;
    ok = ok && a.ReadInt(&n);
    for (int i = 0; ok && i < n; ++i) {
        Face f;
        ON_Object* o = nullptr;
        ok = a.ReadObject(&o) == 1;
        ON_Surface* s = ON_Surface::Cast(o);
        if (!s) {
            delete o;
            ok = false;
            break;
        }
        f.original.reset(s);
        int m = 0;
        ok = a.ReadInterval(f.du) && a.ReadInterval(f.dv) && a.ReadInt(&m);
        for (int k = 0; ok && k < m; ++k) {
            ON_3dPoint p;
            ok = a.ReadPoint(p);
            f.marks.push_back(p);
        }
        faces.push_back(std::move(f));
    }
    ok = ok && a.ReadInt(&meshFaces) && a.ReadInt(&n);
    for (int k = 0; ok && k < n; ++k) {
        ON_3dPoint p;
        ok = a.ReadPoint(p);
        meshOriginal.push_back(p);
    }
    ok = ok && a.ReadInt(&n);
    for (int k = 0; ok && k < n; ++k) {
        int at = 0;
        ON_3dPoint p;
        ok = a.ReadInt(&at) && a.ReadPoint(p);
        meshMarkAt.push_back(at), meshMarks.push_back(p);
    }
    return a.EndRead3dmChunk() && ok;
}

namespace {

const SquishSource* sourceOf(const ON_Object& o) { return SquishSource::Cast(o.GetUserData(ON_CLASS_ID(SquishSource))); }

SquishSource& sourceFor(ON_Object& o)
{
    if (auto* s = SquishSource::Cast(o.GetUserData(ON_CLASS_ID(SquishSource)))) return *s;
    auto* s = new SquishSource;
    o.AttachUserData(s);
    return *s;
}

std::vector<ON_3dPoint> marksOf(const ON_Surface& s, const ON_Interval& du, const ON_Interval& dv)
{
    std::vector<ON_3dPoint> m;
    for (int i = 0; i <= 4; ++i)
        for (int j = 0; j <= 4; ++j) m.push_back(s.PointAt(du.ParameterAt(i / 4.0), dv.ParameterAt(j / 4.0)));
    return m;
}

// The same shape, up to a move, turn, mirror or even scaling: every distance between them in the same proportion.
bool sameShape(const std::vector<ON_3dPoint>& then, const std::vector<ON_3dPoint>& now)
{
    if (then.size() != now.size() || then.size() < 2) return false;
    double a = 0, b = 0, far = 0;
    for (size_t i = 0; i < then.size(); ++i)
        for (size_t j = i + 1; j < then.size(); ++j) {
            a += then[i].DistanceTo(then[j]), b += now[i].DistanceTo(now[j]);
            far = std::max(far, then[i].DistanceTo(then[j]));
        }
    if (!(a > 0) || !(b > 0)) return false;
    const double scale = b / a;
    for (size_t i = 0; i < then.size(); ++i)
        for (size_t j = i + 1; j < then.size(); ++j)
            if (std::abs(now[i].DistanceTo(now[j]) - scale * then[i].DistanceTo(then[j])) > 1e-7 * scale * far) return false;
    return true;
}

bool sameDomain(const ON_Interval& a, const ON_Interval& b)
{
    const double e = 1e-9 * (1 + std::abs(a.Length()));
    return std::abs(a[0] - b[0]) <= e && std::abs(a[1] - b[1]) <= e;
}

// The original kept for this flat face, if it is still as it was made.
std::shared_ptr<const ON_Surface> originalOf(const SquishSource& src, const ON_Surface& flat)
{
    const ON_Interval du = flat.Domain(0), dv = flat.Domain(1);
    for (const auto& f : src.faces)
        if (sameDomain(du, f.du) && sameDomain(dv, f.dv) && sameShape(f.marks, marksOf(flat, f.du, f.dv))) return f.original;
    return nullptr;
}

bool meshAsMade(const SquishSource& src, const ON_Mesh& m)
{
    if (src.meshFaces < 0 || src.meshFaces != m.FaceCount() || int(src.meshOriginal.size()) != m.VertexCount()) return false;
    std::vector<ON_3dPoint> now;
    for (int at : src.meshMarkAt) {
        if (at < 0 || at >= m.VertexCount()) return false;
        now.push_back(m.Vertex(at));
    }
    return sameShape(src.meshMarks, now);
}

}  // namespace

void markSquished(ON_Brep& flatBrep, int faceIndex, const ON_Surface& original)
{
    const ON_Surface* flat = faceIndex >= 0 && faceIndex < flatBrep.m_F.Count() ? flatBrep.m_F[faceIndex].SurfaceOf() : nullptr;
    if (!flat) return;
    SquishSource::Face f;
    f.original.reset(original.DuplicateSurface());
    f.du = flat->Domain(0), f.dv = flat->Domain(1);
    f.marks = marksOf(*flat, f.du, f.dv);
    sourceFor(flatBrep).faces.push_back(std::move(f));
}

void markSquished(ON_Mesh& flatMesh, const ON_Mesh& original)
{
    SquishSource& s = sourceFor(flatMesh);
    s.faces.clear();
    s.meshFaces = flatMesh.FaceCount();
    s.meshOriginal.clear(), s.meshMarkAt.clear(), s.meshMarks.clear();
    for (int i = 0; i < original.VertexCount(); ++i) s.meshOriginal.push_back(original.Vertex(i));
    const int n = flatMesh.VertexCount();
    for (int k = 0; k < std::min(n, 25); ++k) {
        const int at = int(std::lround(double(k) * (n - 1) / std::max(1, std::min(n, 25) - 1)));
        s.meshMarkAt.push_back(at), s.meshMarks.push_back(flatMesh.Vertex(at));
    }
}

void carrySquished(ON_Brep& to, const std::vector<const ON_Brep*>& from)
{
    for (const ON_Brep* b : from)
        if (const SquishSource* s = b ? sourceOf(*b) : nullptr)
            for (const auto& f : s->faces) sourceFor(to).faces.push_back(f);
}

SquishedState squishedState(const ON_Geometry& g)
{
    const SquishSource* src = sourceOf(g);
    if (!src) return SquishedState::None;
    if (const ON_Brep* b = ON_Brep::Cast(&g)) {
        for (int f = 0; f < b->m_F.Count(); ++f)
            if (const ON_Surface* s = b->m_F[f].SurfaceOf(); s && originalOf(*src, *s)) return SquishedState::Ok;
        return SquishedState::Changed;
    }
    if (const ON_Mesh* m = ON_Mesh::Cast(&g)) return meshAsMade(*src, *m) ? SquishedState::Ok : SquishedState::Changed;
    return SquishedState::None;
}

namespace {

// One flat face or mesh and what it was made from.
struct Sheet {
    const ON_BrepFace* face = nullptr;
    const ON_Surface* flat = nullptr;
    std::shared_ptr<const ON_Surface> original;
    const ON_Mesh* mesh = nullptr;
    const std::vector<ON_3dPoint>* meshOriginal = nullptr;
    double size = 0;  // how far above or below it a point still counts as drawn on it
    double step = 0;  // the longest step taken on the original between two points of a curve (a share of its size)
};

struct Where {
    int sheet = -1;
    double u = 0, v = 0;   // on a flat face
    int fi = -1;           // on a flat mesh: the face, and where in it
    double t[4] = {0, 0, 0, 0};
};

// The point of triangle abc nearest p, and its weights on a, b, c.
ON_3dPoint nearestOnTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, double w[3])
{
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab * ap, d2 = ac * ap;
    auto put = [&](double x, double y, double z) {
        w[0] = x, w[1] = y, w[2] = z;
        return ON_3dPoint(x * ON_3dVector(a) + y * ON_3dVector(b) + z * ON_3dVector(c));
    };
    if (d1 <= 0 && d2 <= 0) return put(1, 0, 0);
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return put(0, 1, 0);
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        const double t = d1 / (d1 - d3);
        return put(1 - t, t, 0);
    }
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return put(0, 0, 1);
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        const double t = d2 / (d2 - d6);
        return put(1 - t, 0, t);
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        const double t = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return put(0, 1 - t, t);
    }
    const double den = 1 / (va + vb + vc);
    const double y = vb * den, z = vc * den;
    return put(1 - y - z, y, z);
}

// The point of the mesh nearest p: its face, its weights on the face's four corners (a triangle's fourth is its third),
// the point and the face's normal. False for a mesh with no faces.
bool nearestOnMesh(const ON_Mesh& m, const ON_3dPoint& p, int& fi, double t[4], ON_3dPoint& at, ON_3dVector& normal)
{
    double best = ON_DBL_MAX;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const int tris = F.IsQuad() ? 2 : 1;
        for (int k = 0; k < tris; ++k) {
            const int i0 = 0, i1 = k == 0 ? 1 : 2, i2 = k == 0 ? 2 : 3;
            const ON_3dPoint a = m.Vertex(F.vi[i0]), b = m.Vertex(F.vi[i1]), c = m.Vertex(F.vi[i2]);
            double w[3];
            const ON_3dPoint q = nearestOnTriangle(p, a, b, c, w);
            const double d = q.DistanceTo(p);
            if (d < best) {
                best = d, fi = f, at = q;
                t[0] = t[1] = t[2] = t[3] = 0;
                t[i0] += w[0], t[i1] += w[1], t[i2] += w[2];
                normal = ON_CrossProduct(b - a, c - a);
                normal.Unitize();
            }
        }
    }
    return best < ON_DBL_MAX;
}

// Whether p lies on sheet s (straight above or below it, not beside its edge), and where. A flat face that was pressed
// hard (a torus) can come near itself, so one flat point may have two (u, v): from a seed (the point before it along a
// curve) the one nearest that is taken first, so a curve is followed without jumping.
bool locate(const std::vector<Sheet>& sheets, int s, const ON_3dPoint& p, double tol, Where& w, const Where* seed = nullptr)
{
    const Sheet& sh = sheets[size_t(s)];
    if (sh.flat) {
        auto accept = [&](double u, double v) {
            const ON_3dPoint c = sh.flat->PointAt(u, v);
            const ON_3dVector n = sh.flat->NormalAt(u, v);
            const ON_3dVector d = p - c;
            const double along = d * n;
            if ((d - along * n).Length() > tol || std::abs(along) > sh.size || !insideTrims(*sh.face, u, v)) return false;
            w.sheet = s, w.u = u, w.v = v;
            return true;
        };
        if (seed && seed->sheet == s) {
            double u = seed->u, v = seed->v;
            nearestOnSurfaceSeeded(*sh.flat, p, u, v);
            if (accept(u, v)) return true;
        }
        double u = 0, v = 0;
        nearestOnSurface(*sh.flat, p, u, v);
        return accept(u, v);
    }
    int fi = -1;
    double t[4];
    ON_3dPoint q;
    ON_3dVector n;
    if (!nearestOnMesh(*sh.mesh, p, fi, t, q, n)) return false;
    const ON_3dVector d = p - q;
    if ((d - (d * n) * n).Length() > tol || std::abs(d * n) > sh.size) return false;
    w.sheet = s, w.fi = fi;
    for (int k = 0; k < 4; ++k) w.t[k] = t[k];
    return true;
}

// On any of them, the one the seed is on tried first.
bool locateAny(const std::vector<Sheet>& sheets, const ON_3dPoint& p, double tol, const Where* seed, Where& w)
{
    const int first = seed ? seed->sheet : -1;
    if (first >= 0 && locate(sheets, first, p, tol, w, seed)) return true;
    for (int s = 0; s < int(sheets.size()); ++s)
        if (s != first && locate(sheets, s, p, tol, w)) return true;
    return false;
}

ON_3dPoint backOn(const std::vector<Sheet>& sheets, const Where& w)
{
    const Sheet& sh = sheets[size_t(w.sheet)];
    if (sh.original) return sh.original->PointAt(w.u, w.v);
    const ON_MeshFace& f = sh.mesh->m_F[w.fi];
    ON_3dVector sum(0, 0, 0);
    for (int k = 0; k < 4; ++k)
        if (w.t[k] != 0) sum += w.t[k] * ON_3dVector((*sh.meshOriginal)[size_t(f.vi[k])]);
    return ON_3dPoint(sum);
}

struct Run {
    int sheet;
    double a, b;
    Where start;  // where it comes onto the sheet: the seed for following it
};

// The parameter between lo (on sheet s) and hi (not) where the curve leaves it.
double edgeBetween(const std::vector<Sheet>& sheets, const Where& at, const ON_Curve& c, double lo, double hi, double tol)
{
    Where w;
    for (int k = 0; k < 50 && std::abs(hi - lo) > 1e-12 * (1 + std::abs(lo)); ++k) {
        const double mid = 0.5 * (lo + hi);
        (locate(sheets, at.sheet, c.PointAt(mid), tol, w, &at) ? lo : hi) = mid;
    }
    return lo;
}

// The part of the run from a to b (the curve smooth between them) taken back: a cubic through enough points of it to
// keep within tol of where its points go.
// `seed`: where the part before it was found (updated to where this one ends). The points to go through are found by
// halving: a step whose middle, taken back, is off the straight line between its ends by more than a share of tol is
// halved again (where the original was pressed hard, a short step on the flat face is a long way on it); the cubic
// through them is checked against those middles, and the share made smaller until it keeps within tol.
// Where the flat face is torn (the original's seam pressed into a slit or a point: one flat place, two far apart on the
// original), a step never gets short on the original however it is halved: the curve is cut there, and the pieces
// come back in order.
std::vector<std::unique_ptr<ON_Curve>> smoothBack(const std::vector<Sheet>& sheets, int s, const ON_Curve& c, double a, double b,
                                                  bool closed, double tol, Where& seed)
{
    struct Sample {
        double t;
        ON_3dPoint q;
        Where w;
        bool torn = false;  // the step to it crosses a tear
    };
    auto find = [&](double t, const Where* from, Sample& out) {
        if (!locate(sheets, s, c.PointAt(t), 4 * tol, out.w, from)) return false;
        out.t = t, out.q = backOn(sheets, out.w);
        return true;
    };
    std::vector<std::unique_ptr<ON_Curve>> best;
    Where end = seed;
    for (double share = 0.25; share >= 0.25 / 256; share /= 4) {
        std::vector<Sample> pts;
        std::vector<ON_3dPoint> mids;  // mids[k]: the middle of the step from pts[k] to pts[k + 1]
        Sample first;
        if (!find(a, seed.sheet == s ? &seed : nullptr, first)) {
            // Its very start may be a hair off the face (cut there): from just inside.
            if (!find(a + 1e-9 * (b - a), seed.sheet == s ? &seed : nullptr, first)) return best;
        }
        pts.push_back(first);
        // Depth first, left to right, each point found from the one before it.
        std::function<void(const Sample&, double, int)> step = [&](const Sample& from, double tb, int depth) {
            Sample m, e;
            const double tm = 0.5 * (from.t + tb);
            if (!find(tm, &from.w, m) || !find(tb, &m.w, e)) {
                // Not found (a hair off the face): leave the step as it is.
                if (find(tb, &from.w, e)) pts.push_back(e), mids.push_back(0.5 * (from.q + e.q));
                return;
            }
            const ON_Line chord(from.q, e.q);
            const double off = chord.Length() > 0 ? chord.DistanceTo(m.q) : m.q.DistanceTo(from.q);
            if (depth >= 30 && chord.Length() > 100 * tol) {
                e.torn = true;
                pts.push_back(e);
                mids.push_back(m.q);
                return;
            }
            if (depth < 30 && (off > share * tol || chord.Length() > sheets[size_t(s)].step)) {
                step(from, tm, depth + 1);
                step(pts.back(), tb, depth + 1);
                return;
            }
            pts.push_back(e);
            mids.push_back(m.q);
        };
        const int starts = 16;
        for (int i = 1; i <= starts; ++i) step(pts.back(), a + (b - a) * i / starts, 0);
        end = pts.back().w;
        // Pieces between tears; in each the points without repeats (and without the last when closed: it is the first
        // again).
        bool torn = false;
        for (const Sample& p : pts) torn = torn || p.torn;
        const bool loop = closed && !torn;
        std::vector<std::unique_ptr<ON_Curve>> made;
        double off = 0;
        size_t from = 0;
        while (from < pts.size()) {
            size_t to = from + 1;
            while (to < pts.size() && !pts[to].torn) ++to;  // pts[from .. to - 1]
            std::vector<ON_3dPoint> through;
            std::vector<int> spanOf(pts.size(), -1);  // pts[k] is the start of span spanOf[k]
            for (size_t k = from; k < to; ++k) {
                if (loop && k + 1 == pts.size()) break;
                if (!through.empty() && pts[k].q.DistanceTo(through.back()) <= 1e-9) continue;
                spanOf[k] = int(through.size());
                through.push_back(pts[k].q);
            }
            if (through.size() >= 2)
                if (auto k = curveThroughPoints(through, through.size() >= 4 ? 3 : 1, loop && through.size() >= 3)) {
                    const int spans = k->SpanCount();
                    std::vector<double> sv(static_cast<size_t>(spans + 1));
                    k->GetSpanVector(sv.data());
                    for (size_t i = from; i + 1 < to; ++i) {
                        const ON_3dPoint q = mids[i];
                        double t = 0;
                        if (spanOf[i] >= 0 && spanOf[i] < spans) {
                            const double lo = sv[size_t(spanOf[i])], hi = sv[size_t(spanOf[i] + 1)];
                            t = 0.5 * (lo + hi);
                            for (int it = 0; it < 8; ++it) {
                                ON_3dPoint p;
                                ON_3dVector d1, d2;
                                k->Ev2Der(t, p, d1, d2);
                                const ON_3dVector e = p - q;
                                const double den = d1 * d1 + e * d2;
                                if (!(den > 0)) break;
                                t = std::clamp(t - (e * d1) / den, lo, hi);
                            }
                        } else
                            t = closestParameter(*k, q);
                        off = std::max(off, q.DistanceTo(k->PointAt(t)));
                    }
                    made.push_back(std::move(k));
                }
            from = to;
        }
        best = std::move(made);
        if (off <= tol) break;
    }
    seed = end;
    return best;
}

// A run taken back: one curve, or more where the flat face is torn.
std::vector<std::unique_ptr<ON_Curve>> runBack(const std::vector<Sheet>& sheets, const Run& r, const ON_Curve& c, bool closed,
                                               double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (sheets[size_t(r.sheet)].mesh) {
        // A polyline on the mesh, a point every 1/256 of the run.
        ON_Polyline pl;
        for (int i = 0; i <= 256; ++i) {
            Where w;
            if (locate(sheets, r.sheet, c.PointAt(r.a + (r.b - r.a) * i / 256), 4 * tol, w)) {
                const ON_3dPoint q = backOn(sheets, w);
                if (pl.Count() == 0 || q.DistanceTo(*pl.Last()) > 1e-9) pl.Append(q);
            }
        }
        if (closed && pl.Count() > 2) pl.Append(pl[0]);
        if (pl.Count() >= 2) out.push_back(std::make_unique<ON_PolylineCurve>(pl));
        return out;
    }
    // Smooth parts between the curve's corners, joined (and cut where torn).
    std::vector<double> cuts{r.a};
    double t = r.a;
    int hint = 0;
    while (c.GetNextDiscontinuity(ON::continuity::G1_locus_continuous, t, r.b, &t, &hint) && t < r.b) cuts.push_back(t);
    cuts.push_back(r.b);
    const bool smoothClosed = closed && cuts.size() == 2;
    Where seed = r.start;
    std::unique_ptr<ON_PolyCurve> chain;
    auto finish = [&] {
        if (!chain) return;
        if (chain->Count() == 1) out.emplace_back(chain->HarvestSegment(0));
        else out.push_back(std::move(chain));
        chain.reset();
    };
    for (size_t i = 0; i + 1 < cuts.size(); ++i) {
        if (!(cuts[i + 1] > cuts[i])) continue;
        auto pieces = smoothBack(sheets, r.sheet, c, cuts[i], cuts[i + 1], smoothClosed, tol, seed);
        for (size_t k = 0; k < pieces.size(); ++k) {
            if (k > 0) finish();  // torn between them
            if (!chain) chain = std::make_unique<ON_PolyCurve>();
            if (chain->Count() > 0) pieces[k]->SetStartPoint(chain->PointAtEnd());  // the corner the same point on both sides
            chain->AppendAndMatch(pieces[k].release());
        }
    }
    finish();
    return out;
}

}  // namespace

SquishBackResult squishBack(const std::vector<const ON_Geometry*>& flats, const std::vector<const ON_Curve*>& curves,
                            const std::vector<ON_3dPoint>& points, double tol)
{
    SquishBackResult r;
    std::vector<Sheet> sheets;
    for (const ON_Geometry* g : flats) {
        const SquishSource* src = g ? sourceOf(*g) : nullptr;
        if (!src) continue;
        const ON_BoundingBox bb = g->BoundingBox();
        const double size = 0.1 * bb.Diagonal().Length();
        if (const ON_Brep* b = ON_Brep::Cast(g)) {
            for (int f = 0; f < b->m_F.Count(); ++f) {
                const ON_Surface* s = b->m_F[f].SurfaceOf();
                if (auto o = s ? originalOf(*src, *s) : nullptr) {
                    Sheet sh;
                    sh.face = &b->m_F[f], sh.flat = s, sh.original = o, sh.size = size;
                    sh.step = 0.02 * o->BoundingBox().Diagonal().Length();
                    sheets.push_back(sh);
                }
            }
        } else if (const ON_Mesh* m = ON_Mesh::Cast(g); m && meshAsMade(*src, *m)) {
            Sheet sh;
            sh.mesh = m, sh.meshOriginal = &src->meshOriginal, sh.size = size;
            sheets.push_back(sh);
        }
    }
    for (size_t i = 0; i < points.size(); ++i) {
        Where w;
        if (!locateAny(sheets, points[i], tol, nullptr, w)) {
            ++r.pointsSkipped;
            continue;
        }
        r.points.push_back(backOn(sheets, w));
        r.pointFrom.push_back(i);
    }
    for (size_t ci = 0; ci < curves.size(); ++ci) {
        const ON_Curve& c = *curves[ci];
        const ON_Interval dom = c.Domain();
        const int n = 256;
        std::vector<Run> runs;
        bool cut = false;
        int cur = -1;  // the sheet the run so far is on
        Where last;    // where its last point was found there
        double prev = dom[0];
        for (int i = 0; i <= n; ++i) {
            const double t = dom.ParameterAt(double(i) / n);
            Where w;
            const bool on = locateAny(sheets, c.PointAt(t), tol, cur >= 0 ? &last : nullptr, w);
            if (cur >= 0 && (!on || w.sheet != cur)) {
                runs.back().b = edgeBetween(sheets, last, c, prev, t, tol);
                cut = true;
                cur = -1;
            }
            if (on && cur < 0) {
                // Where it comes onto this sheet (from the start, from off it, or from another one).
                double a = t;
                if (i > 0) {
                    Where pw;
                    if (locate(sheets, w.sheet, c.PointAt(prev), tol, pw)) a = prev;
                    else {
                        double lo = t, hi = prev;
                        for (int k = 0; k < 50 && std::abs(hi - lo) > 1e-12 * (1 + std::abs(lo)); ++k) {
                            const double mid = 0.5 * (lo + hi);
                            (locate(sheets, w.sheet, c.PointAt(mid), tol, pw) ? lo : hi) = mid;
                        }
                        a = lo;
                    }
                    cut = true;
                }
                Where start = w;
                locate(sheets, w.sheet, c.PointAt(a), 4 * tol, start, &w);
                runs.push_back({w.sheet, a, t, start});
                cur = w.sheet;
            }
            if (cur >= 0) runs.back().b = t, last = w;
            prev = t;
        }
        if (runs.empty()) {
            ++r.curvesSkipped;
            continue;
        }
        const bool closed = !cut && runs.size() == 1 && c.IsClosed();
        bool made = false;
        for (const Run& run : runs) {
            if (!(run.b > run.a)) continue;
            ON_Interval part(run.a, run.b);
            ON_3dPoint p0 = c.PointAt(run.a), p1 = c.PointAt(run.b);
            if (!closed && p0.DistanceTo(p1) <= tol && c.PointAt(part.ParameterAt(0.5)).DistanceTo(p0) <= tol) continue;  // a speck
            auto ks = runBack(sheets, run, c, closed, tol);
            if (ks.size() > 1) cut = true;
            for (auto& k : ks) {
                r.curves.push_back(std::move(k));
                r.curveFrom.push_back(ci);
                made = true;
            }
        }
        if (!made) ++r.curvesSkipped;
        else if (cut) ++r.curvesCut;
    }
    return r;
}

}  // namespace dn
