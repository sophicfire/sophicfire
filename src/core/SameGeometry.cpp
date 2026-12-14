// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SameGeometry.h"

#include <vector>

#include "core/Annotation.h"
#include "core/CurveMath.h"

namespace dn {

namespace {

bool sameBox(const ON_Geometry& a, const ON_Geometry& b, double tol)
{
    ON_BoundingBox ba, bb;
    if (!a.GetTightBoundingBox(ba)) ba = a.BoundingBox();
    if (!b.GetTightBoundingBox(bb)) bb = b.BoundingBox();
    return ba.m_min.DistanceTo(bb.m_min) <= 10 * tol && ba.m_max.DistanceTo(bb.m_max) <= 10 * tol;
}

// Every point of `pa` within tol of one of `pb`, and the other way round.
bool samePointSets(const std::vector<ON_3dPoint>& pa, const std::vector<ON_3dPoint>& pb, double tol)
{
    if (pa.size() != pb.size()) return false;
    auto covered = [&](const std::vector<ON_3dPoint>& x, const std::vector<ON_3dPoint>& y) {
        for (const auto& p : x) {
            bool found = false;
            for (const auto& q : y) found = found || p.DistanceTo(q) <= tol;
            if (!found) return false;
        }
        return true;
    };
    return covered(pa, pb) && covered(pb, pa);
}

// Points along a curve: on the other one, both ways, and the same length (a shorter curve on a longer one is not the same).
bool sameCurve(const ON_Curve& a, const ON_Curve& b, double tol)
{
    if (a.IsClosed() != b.IsClosed()) return false;
    const bool ends = (a.PointAtStart().DistanceTo(b.PointAtStart()) <= tol && a.PointAtEnd().DistanceTo(b.PointAtEnd()) <= tol) ||
                      (a.PointAtStart().DistanceTo(b.PointAtEnd()) <= tol && a.PointAtEnd().DistanceTo(b.PointAtStart()) <= tol);
    if (!a.IsClosed() && !ends) return false;
    auto onOther = [&](const ON_Curve& x, const ON_Curve& y) {
        for (int i = 0; i <= 24; ++i) {
            const ON_3dPoint p = x.PointAt(x.Domain().ParameterAt(i / 24.0));
            if (y.PointAt(closestParameter(y, p)).DistanceTo(p) > tol) return false;
        }
        return true;
    };
    return onOther(a, b) && onOther(b, a);
}

}  // namespace

bool sameGeometry(const ON_Geometry& a, const ON_Geometry& b, double tol)
{
    if (a.ObjectType() != b.ObjectType()) return false;
    if (!sameBox(a, b, tol)) return false;
    if (const auto* pa = ON_Point::Cast(&a)) return pa->point.DistanceTo(ON_Point::Cast(&b)->point) <= tol;
    if (const auto* ca = ON_Curve::Cast(&a)) {
        const auto* cb = ON_Curve::Cast(&b);
        return cb && sameCurve(*ca, *cb, tol);
    }
    if (const auto* ba = ON_Brep::Cast(&a)) {
        const auto* bb = ON_Brep::Cast(&b);
        if (!bb || ba->m_F.Count() != bb->m_F.Count() || ba->m_E.Count() != bb->m_E.Count() || ba->m_V.Count() != bb->m_V.Count()) return false;
        std::vector<ON_3dPoint> va, vb, ea, eb, fa, fb;
        for (int i = 0; i < ba->m_V.Count(); ++i) va.push_back(ba->m_V[i].point), vb.push_back(bb->m_V[i].point);
        for (int i = 0; i < ba->m_E.Count(); ++i) {
            ea.push_back(ba->m_E[i].PointAt(ba->m_E[i].Domain().Mid()));
            eb.push_back(bb->m_E[i].PointAt(bb->m_E[i].Domain().Mid()));
        }
        // A face is known by a point inside it: the middle of its first trim's edge moved a little in is not reliable;
        // its surface's middle is enough to tell faces apart when corners and edges already match.
        for (int i = 0; i < ba->m_F.Count(); ++i) {
            const ON_Surface* sa = ba->m_F[i].SurfaceOf();
            const ON_Surface* sb = bb->m_F[i].SurfaceOf();
            fa.push_back(sa->PointAt(sa->Domain(0).Mid(), sa->Domain(1).Mid()));
            fb.push_back(sb->PointAt(sb->Domain(0).Mid(), sb->Domain(1).Mid()));
        }
        return samePointSets(va, vb, tol) && samePointSets(ea, eb, tol) && samePointSets(fa, fb, 10 * tol);
    }
    if (const auto* ma = ON_Mesh::Cast(&a)) {
        const auto* mb = ON_Mesh::Cast(&b);
        if (!mb || ma->VertexCount() != mb->VertexCount() || ma->FaceCount() != mb->FaceCount()) return false;
        std::vector<ON_3dPoint> pa, pb;
        for (int i = 0; i < ma->VertexCount(); ++i) pa.push_back(ma->Vertex(i)), pb.push_back(mb->Vertex(i));
        return samePointSets(pa, pb, tol);
    }
    if (isTextAnnotation(a)) return annotationText(a) == annotationText(b);
    return true;  // other kinds: the same kind in the same box
}

}  // namespace dn
