// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FaceOps.h"

#include <mutex>

#include "core/SurfaceQuality.h"
#include "core/Tr.h"

namespace dn {

namespace {

struct Ops {
    FaceOffsetFn offset;
    FaceDraftFn draft;
    ThickenFn thicken;
};

std::mutex& opsLock()
{
    static std::mutex m;
    return m;
}

Ops& ops()
{
    static Ops o;
    return o;
}

Ops current()
{
    std::lock_guard<std::mutex> g(opsLock());
    return ops();
}

MoveFacesResult missing(const char* command)
{
    MoveFacesResult r;
    r.why = faceOpsMissing(command);
    return r;
}

}  // namespace

void setFaceOps(FaceOffsetFn offset, FaceDraftFn draft, ThickenFn thicken)
{
    std::lock_guard<std::mutex> g(opsLock());
    ops() = {std::move(offset), std::move(draft), std::move(thicken)};
}

bool faceOpsAvailable()
{
    const Ops o = current();
    return o.offset && o.draft && o.thicken;
}

std::string faceOpsMissing(const std::string& command)
{
    return tr("%1 needs Sophicfire built with OCCT (Open CASCADE), which this copy was built without.", command);
}

bool isFaceOpCommand(const std::string& command)
{
    return command == "OffsetFace" || command == "DraftFace" || command == "Thicken";
}

MoveFacesResult offsetFacesBy(const ON_Brep& b, const std::vector<int>& faces, double distance, double tol)
{
    const Ops o = current();
    if (!o.offset) return missing("OffsetFace");
    return o.offset(b, faces, std::vector<double>(faces.size(), distance), tol);
}

MoveFacesResult draftFaces(const ON_Brep& b, const std::vector<int>& faces, const ON_3dVector& pull, const ON_Plane& neutral,
                           double angle, double tol)
{
    const Ops o = current();
    if (!o.draft) return missing("DraftFace");
    return o.draft(b, faces, pull, neutral, angle, tol);
}

MoveFacesResult thickenBrep(const ON_Brep& b, double thickness, int side, double tol)
{
    const Ops o = current();
    if (!o.thicken) return missing("Thicken");
    // Card 58G (item 12): Side=Out and In are the shape's outside and inside, not its normals': a vase whose normals point
    // in grew outward with Side=In.
    if (side != 0 && thicknessSideFlip(b) < 0) side = -side;
    MoveFacesResult r = o.thicken(b, thickness, side, tol);
    if (!r.brep && b.m_F.Count() > 1)
        r.why += tr(" It has %1 faces: the offset also fails where they meet at a crease (a bottom joined to the wall at "
                    "an angle) or at a seam that is not tangent; check continuity shows them. Thicken the faces one at a "
                    "time (ExtractSrf) and join, or Shell a closed solid instead.",
                    b.m_F.Count());
    return r;
}

int thicknessSideFlip(const ON_Brep& b) { return b.IsSolid() ? 1 : outwardSign(b); }

FacePoint faceMiddleNormal(const ON_Brep& b, int face)
{
    FacePoint fp;
    if (face < 0 || face >= b.m_F.Count()) return fp;
    const ON_BrepFace& f = b.m_F[face];
    ON_2dPoint mid(0, 0);
    int n = 0;
    if (const ON_BrepLoop* lp = f.OuterLoop())
        for (int t = 0; t < lp->TrimCount(); ++t)
            if (const ON_BrepTrim* tr = lp->Trim(t))
                for (int k = 0; k < 8; ++k) mid += ON_2dVector(tr->PointAt(tr->Domain().ParameterAt(k / 8.0))), ++n;
    double u = f.Domain(0).Mid(), v = f.Domain(1).Mid();
    if (n) u = mid.x / n, v = mid.y / n;
    fp.point = f.PointAt(u, v);
    ON_3dVector nrm = f.NormalAt(u, v);
    if (f.m_bRev) nrm = -nrm;
    if (nrm.Unitize()) fp.normal = nrm;
    return fp;
}

}  // namespace dn
