// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDSymmetry.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace dn {

namespace {

// The record kept on the SubD: an ON_Symmetry, transformed with the SubD and saved with it.
class DnSubDSymmetryData : public ON_UserData {
    ON_OBJECT_DECLARE(DnSubDSymmetryData);

public:
    DnSubDSymmetryData()
    {
        m_userdata_uuid = ON_CLASS_ID(DnSubDSymmetryData);
        m_application_uuid = ON_UuidFromString("6b0a3f6e-6a5d-4d43-9c2e-2f3f5e0d6b71");
        m_userdata_copycount = 1;
    }
    ON_Symmetry symmetry = ON_Symmetry::Unset;

    bool GetDescription(ON_wString& description) override
    {
        description = L"Sophicfire SubD symmetry";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override
    {
        if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
        const bool ok = symmetry.Write(a);
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        const bool ok = major == 1 && symmetry.Read(a);
        return a.EndRead3dmChunk() && ok;
    }
    bool Transform(const ON_Xform& xf) override
    {
        if (symmetry.IsSet()) symmetry = symmetry.TransformUnconditionally(xf);
        return ON_UserData::Transform(xf);
    }
};

ON_OBJECT_IMPLEMENT(DnSubDSymmetryData, ON_UserData, "0e7c5f8a-31d4-4b8e-a2c1-7d9b6a54e3f2");

}  // namespace

ON_Symmetry subdSymmetry(const ON_SubD& s)
{
    const auto* d = DnSubDSymmetryData::Cast(s.GetUserData(ON_CLASS_ID(DnSubDSymmetryData)));
    return d ? d->symmetry : ON_Symmetry::Unset;
}

void setSubDSymmetry(ON_SubD& s, const ON_Symmetry& sym)
{
    auto* d = DnSubDSymmetryData::Cast(s.GetUserData(ON_CLASS_ID(DnSubDSymmetryData)));
    if (!sym.IsSet()) {
        if (d) {
            s.DetachUserData(d);
            delete d;
        }
        return;
    }
    if (!d) {
        d = new DnSubDSymmetryData;
        if (!s.AttachUserData(d)) {
            delete d;
            return;
        }
    }
    d->symmetry = sym;
}

double symmetryTolerance(const std::vector<ON_3dPoint>& pts)
{
    ON_BoundingBox box;
    for (const ON_3dPoint& p : pts) box.Set(p, true);
    const double size = box.IsValid() ? box.Diagonal().Length() : 1.0;
    return std::max(1e-7, size * 1e-6);
}

std::vector<std::vector<int>> symmetryPartners(const std::vector<ON_3dPoint>& pts, const ON_Symmetry& sym)
{
    std::vector<std::vector<int>> out(pts.size());
    if (!sym.IsSet()) return out;
    const unsigned n = sym.MotifCount();
    const double tol = symmetryTolerance(pts);
    // Points sorted by x, so each search looks only near x.
    std::vector<int> order(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) order[i] = int(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return pts[size_t(a)].x < pts[size_t(b)].x; });
    auto find = [&](const ON_3dPoint& q) {
        auto lo = std::lower_bound(order.begin(), order.end(), q.x - tol, [&](int i, double x) { return pts[size_t(i)].x < x; });
        int best = -1;
        double bestD = tol;
        for (auto it = lo; it != order.end() && pts[size_t(*it)].x <= q.x + tol; ++it) {
            const double d = pts[size_t(*it)].DistanceTo(q);
            if (d <= bestD) bestD = d, best = *it;
        }
        return best;
    };
    for (size_t i = 0; i < pts.size(); ++i)
        for (unsigned k = 1; k < n; ++k) out[i].push_back(find(sym.MotifTransformation(int(k)) * pts[i]));
    return out;
}

bool onSymmetryFixed(const ON_Symmetry& sym, const ON_3dPoint& p, double tol)
{
    return sym.IsSet() && ontoSymmetryFixed(sym, p).DistanceTo(p) <= tol;
}

ON_3dPoint ontoSymmetryFixed(const ON_Symmetry& sym, const ON_3dPoint& p)
{
    if (sym.IsReflect()) {
        const ON_PlaneEquation e = sym.ReflectionPlane();
        const ON_3dVector n(e.x, e.y, e.z);
        const double len2 = n * n;
        return len2 > 0 ? p - (e.ValueAt(p) / len2) * n : p;
    }
    const ON_Line axis = sym.RotationAxis();
    if (axis.IsValid()) return axis.ClosestPointTo(p);
    return p;
}

std::vector<ON_3dPoint> symmetricPoints(const ON_Symmetry& sym, const std::vector<ON_3dPoint>& before, std::vector<ON_3dPoint> after)
{
    if (!sym.IsSet() || before.size() != after.size()) return after;
    const auto partners = symmetryPartners(before, sym);
    const double tol = symmetryTolerance(before);
    std::vector<bool> changed(before.size());
    for (size_t i = 0; i < before.size(); ++i) changed[i] = before[i].DistanceTo(after[i]) > 1e-12;
    for (size_t i = 0; i < before.size(); ++i) {
        if (!changed[i]) continue;
        if (onSymmetryFixed(sym, before[i], tol)) after[i] = ontoSymmetryFixed(sym, after[i]);
        for (size_t k = 0; k < partners[i].size(); ++k) {
            const int j = partners[i][k];
            if (j < 0 || j == int(i) || changed[size_t(j)]) continue;
            after[size_t(j)] = sym.MotifTransformation(int(k + 1)) * after[i];
        }
    }
    return after;
}

bool pointsSymmetric(const std::vector<ON_3dPoint>& pts, const ON_Symmetry& sym)
{
    if (!sym.IsSet()) return false;
    for (const auto& list : symmetryPartners(pts, sym))
        for (int j : list)
            if (j < 0) return false;
    return true;
}

}  // namespace dn
