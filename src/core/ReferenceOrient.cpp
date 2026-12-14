// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39Y: a generated mesh put right in one step (see ReferenceOrient.h).
#include "core/ReferenceOrient.h"

#include <cmath>
#include <cstdio>
#include <memory>

#include "core/MeshSkeleton.h"

namespace dn {

namespace {

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}
std::string pt(const ON_3dPoint& p) { return "(" + num(p.x) + ", " + num(p.y) + ", " + num(p.z) + ")"; }

}  // namespace

OrientResult orientReference(Document& doc, const std::vector<ObjectId>& ids, const OrientRequest& req0, double cplaneZ)
{
    OrientResult out;
    OrientRequest req = req0;
    std::vector<std::shared_ptr<const ON_Geometry>> geos;
    ON_BoundingBox box;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        geos.push_back(o->geometry);
        box.Union(o->geometry->BoundingBox());
    }
    if (geos.empty() || !box.IsValid()) {
        out.error = "the objects have no size.";
        return out;
    }
    auto boxAfter = [&](const ON_Xform& xf) {
        ON_BoundingBox b;
        for (const auto& g : geos) {
            std::unique_ptr<ON_Geometry> d(g->Duplicate());
            if (d && d->Transform(xf)) b.Union(d->BoundingBox());
        }
        return b;
    };
    // The meshes among the objects as one, moved by xf (for the level and the mirror plane).
    auto meshAfter = [&](const ON_Xform& xf) {
        ON_Mesh all;
        for (const auto& g : geos)
            if (const auto* m = ON_Mesh::Cast(g.get())) {
                ON_Mesh c(*m);
                c.Transform(xf);
                all.Append(c);
            }
        return all;
    };
    std::string levelText;
    if (req.level > 0) {
        AlignRequest a = req.align;
        a.sizeAlong.clear();
        const AlignResult r0 = alignTransform(box, a, cplaneZ, boxAfter);
        if (!r0.error.empty()) return out.error = r0.error, out;
        const ON_Mesh m = meshAfter(r0.xf);
        const auto u = m.FaceCount() ? upwardLevel(m) : std::nullopt;
        if (!u) return out.error = "Level: no part of the meshes faces up (above their lowest 5%), so there is no level to size by.", out;
        const ON_BoundingBox mb = m.BoundingBox();
        const double was = u->z - mb.m_min.z;
        if (!(was > 0)) return out.error = "Level: the upward-facing area is at the bottom.", out;
        req.align.sizeAlong = "height";
        req.align.size = (mb.m_max.z - mb.m_min.z) * req.level / was;
        levelText = "; its biggest upward-facing area (" + num(100 * u->share) + "% of what faces up) was " + num(was) + " above its bottom, now " +
                    num(req.level);
    }
    AlignResult r = alignTransform(box, req.align, cplaneZ, boxAfter);
    if (!r.error.empty()) return out.error = r.error, out;
    ON_Xform xf = r.xf;
    std::string mirrorText;
    if (req.mirror == "find" || req.mirror == "align") {
        const ON_Mesh m = meshAfter(xf);
        const auto mp = m.FaceCount() ? findVerticalMirror(m) : std::nullopt;
        if (!mp) mirrorText = " No mirror plane looked for (Mirror works on meshes).";
        else {
            const double diag = m.BoundingBox().Diagonal().Length();
            const bool good = mp->relError < 0.01;
            const bool rough = mp->relError < 0.025;
            auto planeText = [&](const ON_3dPoint& p, double angle) {
                if (std::abs(angle) < 0.5 || std::abs(angle - 180) < 0.5) return "x = " + num(p.x);
                if (std::abs(angle - 90) < 0.5) return "y = " + num(p.y);
                return "through " + pt(p) + " across (" + num(std::cos(angle * ON_PI / 180)) + ", " + num(std::sin(angle * ON_PI / 180)) + ", 0)";
            };
            const std::string quality = std::string(good ? "a clear mirror" : rough ? "roughly mirrored" : "not mirrored well") + " (mirrored surface off by " +
                                        num(mp->meanError) + " on average, " + num(100 * mp->relError) + "% of its size; at most " + num(mp->maxError) + ")";
            if (req.mirror == "align" && (good || rough)) {
                const double a = mp->angle;
                const double turn = a <= 90 ? -a : 180 - a;  // the normal onto +x or -x, the smaller turn
                ON_Xform rot = ON_Xform::IdentityTransformation;
                if (std::abs(turn) > 0.05) rot.Rotation(turn * ON_PI / 180, ON_3dVector(0, 0, 1), mp->point);
                ON_3dPoint p = mp->point;
                p.Transform(rot);
                ON_Xform x2 = rot * xf;
                const ON_BoundingBox b2 = boxAfter(x2);
                ON_3dVector mv(-p.x, 0, 0);
                if (req.align.centre) mv.y = req.align.centre->y - b2.Center().y;
                if (req.align.base) mv.z = cplaneZ - b2.m_min.z;
                xf = ON_Xform::TranslationTransformation(mv) * x2;
                mirrorText = " Mirror plane: " + quality + ", was " + planeText(mp->point, a) + "; turned " + num(turn) +
                             " degrees about z and moved so it is x = 0 (Symmetry=X in QuadRemesh and the SubD tools use it).";
            } else
                mirrorText = " Mirror plane: " + quality + ", " + planeText(mp->point, mp->angle) + "." +
                             (req.mirror == "align" ? " Not turned onto x = 0: the mesh is not mirrored well enough." : " Mirror=Align turns it onto x = 0.");
            (void)diag;
        }
    }
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        std::unique_ptr<ON_Geometry> d(o->geometry->Duplicate());
        if (d && d->Transform(xf)) doc.replace(id, *d);
    }
    const ON_BoundingBox after = boxAfter(xf);
    const ON_3dVector s = after.Diagonal();
    out.text = "turned " + r.turned;
    if (!req.align.sizeAlong.empty()) out.text += "; scaled by " + num(r.scale) + (req.level > 0 ? levelText : " (its " + req.align.sizeAlong + " now " + num(req.align.size) + ")");
    else out.text += "; not scaled";
    out.text += ". Now from " + pt(after.m_min) + " to " + pt(after.m_max) + ", size " + num(s.x) + " x " + num(s.y) + " x " + num(s.z) + "." + mirrorText;
    out.ok = true;
    return out;
}

}  // namespace dn
