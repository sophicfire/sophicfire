// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card ALIGN: windows and doors lined up with the openings already on their wall (core/arch/OpeningAlign.h).
#include "core/arch/OpeningAlign.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/Command.h"
#include "core/SketchModel.h"
#include "core/arch/Placement.h"
#include "core/arch/PlacementModel.h"

namespace dn::place {

namespace {

// x level across a standing face (left to right seen from outside), y up its face, z its normal.
ON_Plane wallFrame(const ON_3dPoint& origin, ON_3dVector n)
{
    n.Unitize();
    ON_3dVector x = std::abs(n.z) > 0.999 ? ON_3dVector::XAxis : ON_CrossProduct(ON_3dVector::ZAxis, n);
    x = x - (x * n) * n;
    x.Unitize();
    ON_3dVector y = ON_CrossProduct(n, x);
    y.Unitize();
    ON_Plane pl(origin, x, y);
    pl.zaxis = n;
    pl.UpdateEquation();
    return pl;
}

std::string lowered(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

std::vector<OpeningBox> openingsOn(const Document& doc, ObjectId host, ObjectId except)
{
    std::vector<OpeningBox> out;
    for (ObjectId id : componentsOn(doc, host)) {
        if (id == except) continue;
        const Object* o = doc.find(id);
        const auto i = o && o->geometry ? detail::instanceOf(*o->geometry) : std::nullopt;
        if (!i || !i->landed || i->h <= 0 || i->u1 <= i->u0) continue;
        OpeningBox b;
        b.frame = i->frame, b.u0 = i->u0, b.u1 = i->u1, b.h = i->h, b.id = id;
        out.push_back(b);
    }
    // The holes in a Sketch host's standing faces (windows made with Attach=No, or cut some other way).
    const Object* h = doc.find(host);
    if (h && isSketchObject(*h))
        if (const auto m = sketchModelOf(doc, host)) {
            for (const auto& F : m->faces()) {
                if (!F.alive || std::abs(F.normal.z) > 0.2) continue;
                for (const auto& hole : F.holes) {
                    if (hole.size() < 3) continue;
                    const ON_Plane fr = wallFrame(m->point(hole.front()), F.normal);
                    double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
                    for (int v : hole) {
                        const ON_3dVector d = m->point(v) - fr.origin;
                        u0 = std::min(u0, d * fr.xaxis), u1 = std::max(u1, d * fr.xaxis);
                        v0 = std::min(v0, d * fr.yaxis), v1 = std::max(v1, d * fr.yaxis);
                    }
                    OpeningBox b;
                    b.frame = fr;
                    b.frame.origin = fr.origin + v0 * fr.yaxis;
                    b.frame.UpdateEquation();
                    b.u0 = u0, b.u1 = u1, b.h = v1 - v0;
                    // The same as a component's outline already listed: once.
                    bool dup = false;
                    for (const OpeningBox& c : out)
                        dup = dup || (c.at(c.centre(), 0).DistanceTo(b.at(b.centre(), 0)) < 10 * m->tolerance() &&
                                      std::abs((c.u1 - c.u0) - (b.u1 - b.u0)) < 10 * m->tolerance() && std::abs(c.h - b.h) < 10 * m->tolerance());
                    if (!dup) out.push_back(b);
                }
            }
        }
    return out;
}

bool sameWall(const OpeningBox& a, const OpeningBox& b, double tol)
{
    if (a.frame.zaxis * b.frame.zaxis < 0.999) return false;
    return std::abs((b.frame.origin - a.frame.origin) * a.frame.zaxis) <= std::max(tol, 1e-9);
}

Snapped snapOpening(const OpeningBox& me, double dx, double dy, bool rises, const std::vector<OpeningBox>& others, double tol)
{
    Snapped s;
    s.dx = dx, s.dy = dy;
    if (!(tol > 0)) return s;
    // Across: my left, right, centre against theirs (same wall plane only).
    struct Hit {
        double d = 1e300;
        double shift = 0;
        const OpeningBox* o = nullptr;
        double mine = 0, theirs = 0;  // across positions (mine in my frame, before the shift)
        const char* what = "";
    } across, up;
    const double mineU[3] = {me.u0 + dx, me.u1 + dx, me.centre() + dx};
    const char* nameU[3] = {"left side", "right side", "centre line"};
    for (const OpeningBox& o : others) {
        if (!sameWall(me, o, tol)) continue;
        // Their lines in my frame's across coordinate.
        const double base = (o.frame.origin - me.frame.origin) * me.frame.xaxis;
        const double sign = o.frame.xaxis * me.frame.xaxis >= 0 ? 1.0 : -1.0;
        const double theirU[3] = {base + sign * o.u0, base + sign * o.u1, base + sign * o.centre()};
        const double tLo = std::min(theirU[0], theirU[1]), tHi = std::max(theirU[0], theirU[1]);
        // Do their heights overlap mine? Then lining up across would put one opening on the other.
        const double myB = me.bottomZ() + dy * me.frame.yaxis.z, myT = me.topZ() + dy * me.frame.yaxis.z;
        const bool sameBand = std::min(myT, o.topZ()) - std::max(myB, o.bottomZ()) > tol;
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b) {
                if ((a == 2) != (b == 2)) continue;  // sides with sides, centres with centres
                const double shift = theirU[b] - mineU[a];
                if (sameBand && std::min(mineU[1] + shift, tHi) - std::max(mineU[0] + shift, tLo) > tol) continue;
                const double d = std::abs(theirU[b] - mineU[a]);
                if (d <= tol && d < across.d) across = {d, theirU[b] - mineU[a], &o, mineU[a], theirU[b], nameU[a]};
            }
    }
    if (rises) {
        // Up: my bottom and top against theirs, in world heights (any wall of the host).
        const double myB = me.bottomZ() + dy * me.frame.yaxis.z, myT = me.topZ() + dy * me.frame.yaxis.z;
        for (const OpeningBox& o : others) {
            const double tb = o.bottomZ(), tt = o.topZ();
            const std::pair<double, const char*> cand[4] = {{tb - myB, "sill"}, {tt - myT, "head"}, {tt - myB, "sill"}, {tb - myT, "head"}};
            for (int k = 0; k < 2; ++k) {  // sill to sill, head to head (the others are rarely wanted)
                const double d = std::abs(cand[k].first);
                if (d <= tol && d < up.d) up = {d, cand[k].first, &o, 0, 0, cand[k].second};
            }
        }
    }
    if (across.o) {
        s.dx += across.shift;
        // A line through both, along the wall's up direction, from the lower bottom to the higher top.
        const ON_3dPoint p = me.frame.origin + across.theirs * me.frame.xaxis + dy * me.frame.yaxis;
        const double z0 = std::min(me.bottomZ() + dy * me.frame.yaxis.z, across.o->bottomZ()) - 0.15 * me.h;
        const double z1 = std::max(me.topZ() + dy * me.frame.yaxis.z, across.o->topZ()) + 0.15 * me.h;
        const double k0 = (z0 - p.z) / std::max(me.frame.yaxis.z, 1e-9), k1 = (z1 - p.z) / std::max(me.frame.yaxis.z, 1e-9);
        s.guides.push_back(ON_Line(p + k0 * me.frame.yaxis, p + k1 * me.frame.yaxis));
        s.said.push_back(std::string("its ") + across.what + " in line with " + (across.o->id ? "#" + std::to_string(across.o->id) : std::string("the opening")) + "'s");
    }
    if (up.o) {
        s.dy += up.shift / std::max(me.frame.yaxis.z, 1e-9);
        const bool head = std::string(up.what) == "head";
        const double z = head ? up.o->topZ() : up.o->bottomZ();
        // A level line from the other opening to this one.
        const ON_3dPoint a = up.o->at(up.o->centre(), head ? up.o->h : 0);
        const ON_3dPoint b0 = me.at(me.centre() + s.dx, (head ? me.h : 0) + s.dy);
        ON_3dPoint b = b0;
        b.z = z;
        ON_3dVector run = b - a;
        run.z = 0;
        const double L = run.Length();
        if (L > 1e-9) {
            run = run / L;
            const double half = std::max(me.u1 - me.u0, up.o->u1 - up.o->u0) * 0.75;
            ON_3dPoint a2 = a - half * run, b2 = b + half * run;
            a2.z = b2.z = z;
            s.guides.push_back(ON_Line(a2, b2));
        }
        s.said.push_back(std::string("its ") + up.what + " level with " + (up.o->id ? "#" + std::to_string(up.o->id) : std::string("the opening")) + "'s");
    }
    return s;
}

std::optional<AlignWhat> alignWhatOf(const std::string& word)
{
    const std::string w = lowered(word);
    if (w == "none" || w.empty()) return AlignWhat::None;
    if (w == "heights" || w == "height") return AlignWhat::Heights;
    if (w == "centre" || w == "center") return AlignWhat::Centre;
    if (w == "both") return AlignWhat::Both;
    return std::nullopt;
}

const OpeningBox* nearestOpening(const OpeningBox& me, const std::vector<OpeningBox>& others, bool sameWallOnly, double tol)
{
    const OpeningBox* best = nullptr;
    double bd = 1e300;
    const ON_3dPoint c = me.at(me.centre(), me.h / 2);
    for (const OpeningBox& o : others) {
        if (sameWallOnly && !sameWall(me, o, tol)) continue;
        const double d = c.DistanceTo(o.at(o.centre(), o.h / 2));
        if (d < bd) bd = d, best = &o;
    }
    return best;
}

std::vector<std::pair<ON_3dPoint, std::string>> gapLabels(const Document& doc, const OpeningBox& me, const std::vector<OpeningBox>& others,
                                                          double lo, double hi, double floorZ, bool window, double tol)
{
    std::vector<std::pair<ON_3dPoint, std::string>> out;
    // Across, along my bottom (a door) or my middle height (a window): the nearest edge on each side.
    double leftEdge = lo, rightEdge = hi;  // in my across coordinate (lo, hi: the wall's ends; may be +-inf)
    for (const OpeningBox& o : others) {
        if (!sameWall(me, o, tol)) continue;
        const double base = (o.frame.origin - me.frame.origin) * me.frame.xaxis;
        const double sign = o.frame.xaxis * me.frame.xaxis >= 0 ? 1.0 : -1.0;
        const double a = base + sign * o.u0, b = base + sign * o.u1;
        const double l = std::min(a, b), r = std::max(a, b);
        // Overlapping in height with me only.
        const double ob = o.bottomZ(), ot = o.topZ();
        if (ot < me.bottomZ() + tol || ob > me.topZ() - tol) continue;
        if (r <= me.u0 + tol) leftEdge = std::max(leftEdge, r);
        if (l >= me.u1 - tol) rightEdge = std::min(rightEdge, l);
    }
    const double v = window ? me.h / 2 : std::min(me.h * 0.1, me.h);
    if (std::isfinite(leftEdge) && leftEdge > -1e299 && me.u0 - leftEdge > tol)
        out.push_back({me.at((leftEdge + me.u0) / 2, v), lengthText(doc, me.u0 - leftEdge)});
    if (std::isfinite(rightEdge) && rightEdge < 1e299 && rightEdge - me.u1 > tol)
        out.push_back({me.at((me.u1 + rightEdge) / 2, v), lengthText(doc, rightEdge - me.u1)});
    if (window && me.bottomZ() - floorZ > tol) {
        ON_3dPoint p = me.at(me.centre(), 0);
        p.z = (me.bottomZ() + floorZ) / 2;
        out.push_back({p, lengthText(doc, me.bottomZ() - floorZ)});
    }
    return out;
}

std::optional<DragAligned> dragOpening(const Document& doc, ObjectId id, const ON_Xform& xf, double tol)
{
    const Object* o = doc.find(id);
    const auto i = o && o->geometry ? detail::instanceOf(*o->geometry) : std::nullopt;
    if (!i || !i->landed || i->h <= 0) return std::nullopt;
    const ObjectId host = hostOf(doc, *o);
    if (!host) return std::nullopt;
    // A move only: the axes unchanged.
    ON_3dVector ax = ON_3dVector::XAxis, ay = ON_3dVector::YAxis;
    ax.Transform(xf), ay.Transform(xf);
    if ((ax - ON_3dVector::XAxis).Length() > 1e-9 || (ay - ON_3dVector::YAxis).Length() > 1e-9) return std::nullopt;
    ON_3dPoint moved = ON_3dPoint::Origin;
    moved.Transform(xf);
    const ON_3dVector v = moved - ON_3dPoint::Origin;
    OpeningBox me;
    me.frame = i->frame, me.u0 = i->u0, me.u1 = i->u1, me.h = i->h, me.id = id;
    const bool door = lowered(i->type).find("door") != std::string::npos;
    double dx = v * me.frame.xaxis, dy = door ? 0.0 : v * me.frame.yaxis;
    const std::vector<OpeningBox> others = openingsOn(doc, host, id);
    const Snapped s = snapOpening(me, dx, dy, !door, others, tol);
    DragAligned out;
    out.xf = ON_Xform::TranslationTransformation(s.dx * me.frame.xaxis + s.dy * me.frame.yaxis);
    out.guides = s.guides;
    out.said = s.said;
    OpeningBox at = me;
    at.frame.origin = me.frame.origin + s.dx * me.frame.xaxis + s.dy * me.frame.yaxis;
    at.frame.UpdateEquation();
    const Object* h = doc.find(host);
    const double floorZ = h && h->geometry ? h->geometry->BoundingBox().m_min.z : -1e300;
    out.labels = gapLabels(doc, at, others, -1e300, 1e300, floorZ, !door, std::max(tol, doc.absoluteTolerance()));
    return out;
}

std::optional<OpeningBox> openingOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    const auto i = o && o->geometry ? detail::instanceOf(*o->geometry) : std::nullopt;
    if (!i || !i->landed || i->h <= 0 || i->u1 <= i->u0) return std::nullopt;
    OpeningBox b;
    b.frame = i->frame, b.u0 = i->u0, b.u1 = i->u1, b.h = i->h, b.id = id;
    return b;
}

AlignPatch alignPatch(const Document& doc, ObjectId id, ObjectId to, AlignWhat what)
{
    AlignPatch r;
    const auto me = openingOf(doc, id), ref = openingOf(doc, to);
    if (!me) return r.why = "#" + std::to_string(id) + " is no placed window or door", r;
    if (!ref) return r.why = "#" + std::to_string(to) + " is no placed window or door to line up with", r;
    if (id == to) return r.why = "it cannot line up with itself", r;
    const Object* o = doc.find(id);
    const bool door = o && o->geometry && lowered(detail::instanceOf(*o->geometry)->type).find("door") != std::string::npos;
    if (what == AlignWhat::Heights || what == AlignWhat::Both) {
        r.up = true;
        if (door) {
            r.height = ref->topZ() - me->bottomZ();
            if (r.height <= 0) return r.why = "#" + std::to_string(to) + "'s head is below the door's bottom", r;
        } else {
            r.dz = ref->bottomZ() - me->bottomZ();
            r.height = ref->h;
        }
    }
    if (what == AlignWhat::Centre || what == AlignWhat::Both) {
        if (!sameWall(*me, *ref, std::max(10 * doc.absoluteTolerance(), 1e-6)))
            return r.why = "#" + std::to_string(to) + " is not on the same wall plane (its centre line cannot be taken)", r;
        r.across = true;
        const double base = (ref->frame.origin - me->frame.origin) * me->frame.xaxis;
        const double sign = ref->frame.xaxis * me->frame.xaxis >= 0 ? 1.0 : -1.0;
        r.ds = base + sign * ref->centre() - me->centre();
    }
    r.ok = r.up || r.across;
    if (!r.ok) r.why = "AlignTo needs Align=Heights, Centre or Both";
    return r;
}

}  // namespace dn::place
