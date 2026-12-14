// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66E: MakeReady as a whole (core/MakeReady.h makeReady): the command and the node share it. The scale's steps
// (or the process asked for), each from MakeReady.cpp's plain geometry functions; the results laid out beside the
// objects, left to right: print beds, a casting tree, cast parts with their gating, cutting sheets.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <cstdlib>
#include <map>

#include "core/Boolean.h"
#include "core/Document.h"
#include "core/Export.h"
#include "core/Jewelry.h"
#include "core/JewelryFit.h"
#include "core/JewelryPiece.h"
#include "core/JewelryReady.h"
#include "core/MakeReady.h"
#include "core/ModelCheck.h"
#include "core/ScaleToolsDoc.h"

namespace dn::production {
namespace {

namespace jr = dn::jewelry::ready;

std::string num(double v, int d = 2)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", d, v);
    std::string s = b;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

const ON_Color kPattern(214, 170, 92), kWax(92, 156, 168), kSupport(176, 176, 182), kMetal(196, 120, 74), kBed(120, 120, 128), kSheet(150, 128, 96),
    kCut(200, 60, 40), kThin(220, 30, 30);

bool solidLike(const ON_Geometry* g) { return ON_Brep::Cast(g) || ON_Extrusion::Cast(g) || ON_Mesh::Cast(g) || ON_SubD::Cast(g); }
bool flatCurve(const ON_Geometry* g)
{
    const auto* c = ON_Curve::Cast(g);
    return c && c->IsClosed() && c->IsPlanar();
}
std::string userOf(const ReadyInput& in, const std::string& key)
{
    for (const auto& [k, v] : in.user)
        if (k == key) return v;
    return {};
}
ON_Mesh meshOf(const ON_Geometry& g)
{
    if (const auto* e = ON_Extrusion::Cast(&g)) {
        std::unique_ptr<ON_Brep> b(e->BrepForm());
        return b ? exportMesh(*b, 1) : ON_Mesh();
    }
    return exportMesh(g, 1);
}
std::unique_ptr<ON_Brep> brepOf(const ON_Geometry& g)
{
    if (const auto* b = ON_Brep::Cast(&g)) return std::make_unique<ON_Brep>(*b);
    if (const auto* e = ON_Extrusion::Cast(&g)) return std::unique_ptr<ON_Brep>(e->BrepForm());
    return nullptr;
}

// A planar face's outer loop (and its holes) in its plane.
bool faceOutline(const ON_BrepFace& f, double tol, std::vector<ON_2dPoint>& outer, std::vector<std::vector<ON_2dPoint>>& holes)
{
    ON_Plane plane;
    if (!f.IsPlanar(&plane, tol)) return false;
    const ON_Surface* srf = f.SurfaceOf();
    if (!srf) return false;
    if (f.m_bRev) plane.Flip();
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* loop = f.Loop(li);
        if (!loop) continue;
        std::vector<ON_2dPoint> pts;
        for (int ti = 0; ti < loop->TrimCount(); ++ti) {
            const ON_BrepTrim* t = loop->Trim(ti);
            const ON_Curve* c2 = t ? t->TrimCurveOf() : nullptr;
            if (!c2) continue;
            const int n = c2->IsLinear() ? 1 : 24;
            for (int i = 0; i < n; ++i) {
                const ON_3dPoint uv = c2->PointAt(c2->Domain().ParameterAt(double(i) / n));
                double s = 0, tt = 0;
                plane.ClosestPointTo(srf->PointAt(uv.x, uv.y), &s, &tt);
                pts.push_back(ON_2dPoint(s, tt));
            }
        }
        if (pts.size() < 3) continue;
        if (loop->m_type == ON_BrepLoop::outer) outer = std::move(pts);
        else holes.push_back(std::move(pts));
    }
    return outer.size() >= 3;
}

// One thing to make: a jewelry piece (its metal parts together) or a solid.
struct Item {
    std::string name;
    std::vector<size_t> inputs;
    ON_Mesh mesh;  // metal only, model units, at the model scale
    std::shared_ptr<const ON_Geometry> big;
    bool jewel = false, checked = false;
    jr::Report check;
    ON_3dPoint sprueAt = ON_3dPoint::UnsetPoint;
    ON_3dVector sprueOut = -ON_3dVector::ZAxis;
    double sprueDia = 0;  // model units
    double grams = 0;
};

struct Maker {
    const std::vector<ReadyInput>& in;
    const ReadyRequest& rq;
    ReadyResult& res;
    void mesh(const ON_Mesh& m, const std::string& name, const ON_Color& c)
    {
        if (m.FaceCount() == 0) return;
        res.made.push_back({std::make_shared<ON_Mesh>(m), name, c, true});
    }
    void curve(const ON_Curve& crv, const std::string& name, const ON_Color& c)
    {
        res.made.push_back({std::shared_ptr<ON_Geometry>(crv.DuplicateCurve()), name, c, false});
    }
    void point(const ON_3dPoint& p, const std::string& name, const ON_Color& c) { res.made.push_back({std::make_shared<ON_Point>(p), name, c, false}); }
    void rect(double x0, double y0, double x1, double y1, double z, const std::string& name, const ON_Color& c)
    {
        ON_Polyline pl;
        pl.Append(ON_3dPoint(x0, y0, z)), pl.Append(ON_3dPoint(x1, y0, z)), pl.Append(ON_3dPoint(x1, y1, z)), pl.Append(ON_3dPoint(x0, y1, z));
        pl.Append(ON_3dPoint(x0, y0, z));
        curve(ON_PolylineCurve(pl), name, c);
    }
};

}  // namespace

std::string ReadyResult::text() const
{
    std::string s;
    for (const auto& l : report) s += (s.empty() ? "" : "\n") + l;
    return s.empty() ? why : s;
}

ReadyResult makeReady(const std::vector<ReadyInput>& in, const ReadyRequest& rq)
{
    ReadyResult res;
    Maker out{in, rq, res};
    const bool debug = std::getenv("DNURBS_66E_DEBUG") != nullptr;
    auto lap = [debug, last = std::chrono::steady_clock::now()](const char* what) mutable {
        const auto now = std::chrono::steady_clock::now();
        if (debug) std::fprintf(stderr, "  makeReady %s %.2f s\n", what, std::chrono::duration<double>(now - last).count());
        last = now;
    };
    ON_BoundingBox box;
    for (const auto& x : in)
        if (x.geometry) box.Union(x.geometry->BoundingBox());
    if (!box.IsValid()) {
        res.why = "MakeReady: nothing to make ready.";
        return res;
    }
    const double diag = box.Diagonal().Length();
    bool guessed = false;
    const scales::Scale& sc = scaletools::resolveScale(rq.scale, diag, rq.units, &guessed);
    res.scale = sc.id;
    const ReadyDefaults D = readyDefaults(sc);
    const double mm = ON::UnitScale(ON::LengthUnitSystem::Millimeters, rq.units);  // model units per mm
    const double ms = rq.modelScale > 0 ? rq.modelScale : D.modelScale;
    const double fab = mm;  // a millimetre of the made thing, in model units (it is made at 1:ms)
    const double tol = std::max(rq.tol, 1e-9);
    const int copies = std::max(1, rq.copies);
    // The steps.
    std::vector<std::string>& steps = res.steps;
    if (rq.process == "Auto" || rq.process.empty()) steps = D.steps;
    else if (rq.process == "Cast") steps = sc.id == "Jewelry" ? std::vector<std::string>{"tree"} : std::vector<std::string>{"split", "hollow", "gating"};
    else if (rq.process == "Print" || rq.process == "MetalPrint") steps = {"print"};
    else if (rq.process == "Cut") steps = {"cut"};
    else {
        res.why = "MakeReady: Process is Auto, Cast, Print, MetalPrint or Cut.";
        return res;
    }
    auto has = [&](const char* s) { return std::find(steps.begin(), steps.end(), s) != steps.end(); };
    if (rq.hollow == "No") steps.erase(std::remove(steps.begin(), steps.end(), "hollow"), steps.end());
    if (rq.hollow == "Yes" && !has("hollow")) steps.insert(std::find(steps.begin(), steps.end(), "gating"), "hollow");
    if (steps.empty()) {
        res.why = "MakeReady: no step to do.";
        return res;
    }
    const bool casting = has("tree") || has("gating");
    const double minWallFab = rq.wall > 0 ? rq.wall : casting ? D.minWallCast : D.minWallPrint;
    std::string head = "MakeReady: " + scaletools::scaleWords(sc, guessed, diag, rq.units) + (ms != 1 ? ", a 1:" + num(ms) + " model" : std::string()) + "; steps: ";
    for (size_t i = 0; i < steps.size(); ++i) head += (i ? ", " : "") + steps[i];
    res.report.push_back(head + ".");

    // The model scale: everything made at 1:ms about the objects' base.
    const ON_3dPoint base(box.Center().x, box.Center().y, box.m_min.z);
    const ON_Xform toModel = ON_Xform::TranslationTransformation(ON_3dVector(base)) * ON_Xform::DiagonalTransformation(1 / ms) *
                             ON_Xform::TranslationTransformation(-ON_3dVector(base));

    // ---- what to make: jewelry pieces (by piece id; at the Jewelry scale everything is one piece) and solids
    std::vector<Item> items;
    std::vector<size_t> curves;
    std::map<std::string, std::vector<size_t>> pieces;
    for (size_t i = 0; i < in.size(); ++i) {
        const ON_Geometry* g = in[i].geometry.get();
        if (!g) continue;
        if (flatCurve(g)) {
            curves.push_back(i);
            continue;
        }
        if (!solidLike(g)) continue;
        const bool jewel = gemOf(*g) || !userOf(in[i], jewelry::fit::kRoleKey).empty() || sc.id == "Jewelry";
        if (jewel) {
            std::string key = userOf(in[i], jewelry::piece::kIdKey);
            pieces[key.empty() ? std::string("selection") : key].push_back(i);
        } else {
            Item it;
            it.inputs = {i};
            it.name = in[i].name.empty() ? "part " + std::to_string(items.size() + 1) : in[i].name;
            items.push_back(std::move(it));
        }
    }
    // Solids that touch are made as one (an L bracket, a building's masses): one print, one casting.
    if (items.size() > 1) {
        std::vector<SolidMesh> sm;
        for (const Item& it : items) sm.push_back(SolidMesh::of(*in[it.inputs.front()].geometry, 0));
        std::vector<const SolidMesh*> ptr;
        for (const auto& m : sm) ptr.push_back(&m);
        const double touchTol = 1e-3 * std::max(diag, 1e-9);
        std::vector<Item> merged;
        for (const auto& g : touchingGroups(ptr, touchTol)) {
            Item it = items[size_t(g.front())];
            for (size_t k = 1; k < g.size(); ++k) {
                const Item& o = items[size_t(g[k])];
                it.inputs.insert(it.inputs.end(), o.inputs.begin(), o.inputs.end());
            }
            if (g.size() > 1) it.name += " and " + std::to_string(g.size() - 1) + (g.size() == 2 ? " more" : " more");
            merged.push_back(std::move(it));
        }
        // Solids no mesh could be made of stay as they were.
        for (size_t i = 0; i < items.size(); ++i)
            if (sm[i].empty()) merged.push_back(items[i]);
        items = std::move(merged);
    }
    const jr::Standard* jstd = jr::standard(rq.process == "MetalPrint" ? "metal_print" : casting ? "casting" : "resin_print");
    int pieceN = 0;
    for (auto& [key, idx] : pieces) {
        Item it;
        it.jewel = true, it.inputs = idx, it.name = "piece " + std::to_string(++pieceN);
        // A scratch document so the piece is read as check jewelry_ready reads one (roles, faces, band).
        Document tmp;
        tmp.setUnits(rq.units);
        std::vector<const Object*> objs;
        jr::Options o;
        o.process = jstd ? jstd->id : std::string();
        for (size_t i : idx) {
            const ObjectId id = tmp.add(*in[i].geometry, -1, nullptr, true);
            if (!id) continue;
            tmp.setObjectName(id, in[i].name);
            tmp.setObjectUserStrings(id, in[i].user);
            o.partNames.push_back(in[i].id ? "#" + std::to_string(in[i].id) + (in[i].name.empty() ? std::string() : " " + in[i].name) : in[i].name);
        }
        for (const Object& x : tmp.objects()) objs.push_back(&x);
        jewelry::Piece p = jewelry::fit::fromDocument(tmp, objs);
        jr::findBand(p);
        std::string why;
        it.checked = jr::check(p, o, it.check, why);
        if (it.checked && !it.check.sprues.empty()) {
            const jr::Sprue& s = it.check.sprues.front();
            it.sprueAt = s.at, it.sprueOut = s.out, it.sprueDia = s.diameter * mm;
        }
        it.grams = it.check.grams;
        items.push_back(std::move(it));
    }
    // Meshes (metal only) at the model scale, repaired.
    int repaired = 0, stillOpen = 0;
    std::string repairNotes;
    for (Item& it : items) {
        std::vector<ON_Mesh> parts;
        double bigSize = 0;
        for (size_t i : it.inputs) {
            const ON_Geometry* g = in[i].geometry.get();
            if (!g || gemOf(*g)) continue;
            ON_Mesh m = meshOf(*g);
            if (m.FaceCount() == 0) continue;
            const double sz = g->BoundingBox().Diagonal().Length();
            if (sz > bigSize) bigSize = sz, it.big = in[i].geometry;
            m.Transform(toModel);
            const RepairReport rr = repairMesh(m, tol / ms);
            if (rr.holesFilled || rr.facesTurned || rr.degenerateRemoved || rr.turnedOut || !rr.closed) {
                ++repaired;
                if (!rr.closed) ++stillOpen;
                if (repairNotes.size() < 240) repairNotes += (repairNotes.empty() ? "" : "; ") + it.name + ": " + rr.text();
            }
            parts.push_back(std::move(m));
        }
        std::vector<const ON_Mesh*> ptrs;
        for (const auto& m : parts) ptrs.push_back(&m);
        it.mesh = appendMeshes(ptrs);
        if (it.sprueAt.IsValid()) it.sprueAt.Transform(toModel);
    }
    items.erase(std::remove_if(items.begin(), items.end(), [](const Item& i) { return i.mesh.FaceCount() == 0; }), items.end());
    if (items.empty() && curves.empty()) {
        res.why = "MakeReady: nothing that can be meshed among the objects.";
        return res;
    }
    res.report.push_back(std::to_string(items.size()) + (items.size() == 1 ? " thing" : " things") + " to make" +
                         (curves.empty() ? std::string() : ", " + std::to_string(curves.size()) + " flat curves to cut") +
                         (repaired ? "; " + std::to_string(repaired) + (repaired == 1 ? " mesh" : " meshes") + " repaired (" + repairNotes +
                                         (repairNotes.size() >= 240 ? " ..." : "") + ")" + (stillOpen ? ", " + std::to_string(stillOpen) + " still open" : std::string())
                                   : "; meshes closed and sound") +
                         ".");

    lap("meshes");
    // ---- checks: the jewelry check on pieces, the walls on the rest
    for (const Item& it : items) {
        if (it.jewel && it.checked) {
            res.report.push_back(it.name + ", check jewelry_ready: " + it.check.summary());
            res.jewelFails += it.check.fails;
            int n = 0;
            for (const auto& x : it.check.items)
                if ((x.level == "fail" || x.level == "warn") && n++ < 4) {
                    res.report.push_back("  [" + x.level + "] " + x.check + ": " + x.text);
                    if (x.hasAt) out.point(x.at, x.check + " " + num(x.value, 2), kThin);
                }
            continue;
        }
        if (it.jewel) continue;
        for (size_t i : it.inputs) {
            const double limit = minWallFab * mm * ms;  // in the original's units
            const std::string partName = in[i].name.empty() ? "solid " + std::to_string(i + 1) : in[i].name;
            const SolidMesh sm = SolidMesh::of(*in[i].geometry, 1);
            const WallStats w = wallStats(wallRays(sm, 4000), limit, 0.03 * mm * ms);
            if (!w.measured) {
                res.report.push_back("  " + partName + ": walls not measured (not a closed solid).");
                continue;
            }
            const double atModel = w.thinnest / ms / mm;  // mm of the made thing
            if (w.thinnest < limit) {
                ++res.thin;
                res.report.push_back("  " + partName + ": a wall " + num(atModel) + " mm" +
                                     (ms != 1 ? " at 1:" + num(ms) + " (" + scales::lengthText(w.thinnest, rq.units) + " full size)" : std::string()) + " at " +
                                     num(w.at.x, 3) + "," + num(w.at.y, 3) + "," + num(w.at.z, 3) + ", " + num(minWallFab - atModel) + " under the " + num(minWallFab) +
                                     " mm " + (casting ? "a casting" : "a print") + " needs (" + num(100 * w.thinShare, 1) + " % of it).");
                out.point(w.at, "thin wall " + num(atModel) + " mm", kThin);
            } else {
                res.report.push_back("  " + partName + ": walls at least " + num(atModel) + " mm" + (ms != 1 ? " at 1:" + num(ms) : std::string()) + " (" + num(minWallFab) +
                                     " needed).");
            }
        }
    }

    lap("checks");
    // ---- where the results go: beside the objects, left to right
    const double gapModel = std::max(0.15 * diag / ms, 10 * fab);
    double cursorX = box.m_max.x + std::max(0.15 * diag, 10 * fab);
    const double floorZ = box.m_min.z, baseY = box.Center().y;
    const double density = D.density > 0 ? D.density : sc.density;
    const double cm3 = 1.0 / (fab * fab * fab) / 1000;

    // ---- print
    if (has("print") && !items.empty()) {
        // Each laid the way it needs least support (the scale's "orient": a product part, not a building or a ring).
        std::vector<ON_Mesh> printed;
        int turned = 0;
        for (const Item& it : items) {
            ON_Mesh best(it.mesh);
            if (D.orient) {
                double bestCost = INFINITY;
                const ON_3dVector ups[6] = {ON_3dVector::ZAxis, -ON_3dVector::ZAxis, ON_3dVector::XAxis, -ON_3dVector::XAxis, ON_3dVector::YAxis, -ON_3dVector::YAxis};
                for (int k = 0; k < 6; ++k) {
                    ON_Xform r;
                    if (k == 0) r = ON_Xform::IdentityTransformation;
                    else if (k == 1) r.Rotation(ON_PI, ON_3dVector::XAxis, ON_3dPoint::Origin);
                    else r.Rotation(ups[k], ON_3dVector::ZAxis, ON_3dPoint::Origin);
                    ON_Mesh m(it.mesh);
                    m.Transform(r);
                    SolidMesh sm(m);
                    sm.faceOut();
                    const Overhang o = overhangs(sm, ON_3dVector::ZAxis, D.overhang, 0.05 * fab);
                    // The area hanging over, then (a little) the height: lower prints are quicker and steadier.
                    const double cost = o.area + 1e-3 * sm.box().Diagonal().z * sm.totalArea() / std::max(sm.box().Diagonal().Length(), 1e-9);
                    if (cost < bestCost * (1 - 1e-6)) bestCost = cost, best = m;  // as it lies when no better
                }
                ON_BoundingBox a, b;
                it.mesh.GetBoundingBox(a), best.GetBoundingBox(b);
                if ((a.Diagonal() - b.Diagonal()).Length() > 1e-6 * a.Diagonal().Length()) ++turned;
            }
            printed.push_back(std::move(best));
        }
        std::vector<PlateItem> pis;
        for (const ON_Mesh& pm : printed) {
            ON_BoundingBox b;
            pm.GetBoundingBox(b);
            pis.push_back({b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y, copies});
        }
        PlateSettings ps;
        ps.bedX = D.bedX * fab, ps.bedY = D.bedY * fab, ps.gap = D.bedGap * fab, ps.margin = D.bedGap * fab;
        const PlateLayout lay = plateLayout(pis, ps);
        const double lift = D.lift * fab;
        std::vector<std::vector<SolidMesh>> onPlate(size_t(std::max(lay.plates, 0)));
        int placed = 0;
        for (int pl = 0; pl < lay.plates; ++pl) {
            const double ox = cursorX + pl * (ps.bedX + gapModel), oy = baseY - 0.5 * ps.bedY;
            out.rect(ox, oy, ox + ps.bedX, oy + ps.bedY, floorZ, "print bed " + std::to_string(pl + 1), kBed);
            for (const PlatePlace& p : lay.places) {
                if (p.plate != pl) continue;
                const Item& it = items[size_t(p.item)];
                ON_Mesh m(printed[size_t(p.item)]);
                if (p.turned) {
                    ON_Xform r;
                    r.Rotation(ON_PI / 2, ON_3dVector::ZAxis, ON_3dPoint::Origin);
                    m.Transform(r);
                }
                ON_BoundingBox b;
                m.GetBoundingBox(b);
                m.Transform(ON_Xform::TranslationTransformation(ox + p.x - b.m_min.x, oy + p.y - b.m_min.y, floorZ + lift - b.m_min.z));
                out.mesh(m, "print / " + it.name + (copies > 1 ? " " + std::to_string(p.copy + 1) : std::string()), kPattern);
                onPlate[size_t(pl)].push_back(SolidMesh(m));
                ++placed;
            }
        }
        res.plates = lay.plates;
        double supportVol = 0;
        if (rq.supports)
            for (int pl = 0; pl < lay.plates; ++pl) {
                std::vector<const SolidMesh*> ptr;
                for (auto& s : onPlate[size_t(pl)]) ptr.push_back(&s);
                const SupportMeshes sup = supports(ptr, D.overhang, D.supportSpacing * fab, D.supportTip * fab, D.supportColumn * fab, floorZ,
                                                   std::max(0.3 * fab, 0.5 * lift));
                std::vector<const ON_Mesh*> mp;
                for (const auto& m : sup.meshes) mp.push_back(&m);
                if (!mp.empty()) out.mesh(appendMeshes(mp), "supports " + std::to_string(pl + 1), kSupport);
                res.supports += sup.count, supportVol += sup.volume;
            }
        double partVol = 0;
        for (const Item& it : items) partVol += std::abs(SolidMesh(it.mesh).volume()) * copies;
        std::string line = "Print (" + D.printer + "): " + std::to_string(placed) + (placed == 1 ? " part" : " parts") + " on " + std::to_string(lay.plates) +
                           (lay.plates == 1 ? " bed" : " beds") + " of " + num(D.bedX) + " x " + num(D.bedY) + " mm";
        for (size_t i = 0; i < lay.fill.size(); ++i) line += (i ? ", " : " (") + num(100 * lay.fill[i], 0) + " %" + (i + 1 == lay.fill.size() ? " of the bed)" : "");
        if (lift > 0) line += ", lifted " + num(D.lift) + " mm";
        if (turned) line += ", " + std::to_string(turned) + (turned == 1 ? " part" : " parts") + " turned to need the least support";
        line += rq.supports ? "; " + std::to_string(res.supports) + " supports (overhangs past " + num(D.overhang) + " degrees, every " + num(D.supportSpacing) + " mm, tips " +
                                  num(D.supportTip) + " mm)"
                            : std::string("; no supports");
        line += "; " + num(partVol * cm3, 2) + " cm3 of parts" + (res.supports ? " and " + num(supportVol * cm3, 2) + " cm3 of supports" : std::string());
        if (lay.unplaced) {
            line += "; " + std::to_string(lay.unplaced) + " too large for the bed";
            // The scale it would fit at (a model), or how much smaller it must be.
            double over = 1;
            for (const ON_Mesh& pm : printed) {
                ON_BoundingBox b;
                pm.GetBoundingBox(b);
                const double w = std::max(b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y), h = std::min(b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y);
                over = std::max({over, w / std::max(ps.bedX - 2 * ps.margin, 1e-9), h / std::max(ps.bedY - 2 * ps.margin, 1e-9)});
            }
            if (ms > 1) {
                double fit = ms * over;
                for (double nice : {250.0, 300.0, 400.0, 500.0, 750.0, 1000.0, 1250.0, 2000.0, 2500.0, 5000.0})
                    if (nice >= fit) {
                        fit = nice;
                        break;
                    }
                line += " (at 1:" + num(fit, 0) + " it fits: ModelScale=" + num(fit, 0) + ")";
            } else {
                line += " (" + num(100 / over, 0) + " % of its size would fit, or cut it into parts)";
            }
        }
        res.report.push_back(line + ".");
        cursorX += lay.plates * (ps.bedX + gapModel);
    }

    lap("print");
    // ---- tree (a jewelry casting)
    if (has("tree") && !items.empty()) {
        std::vector<TreePiece> tps;
        for (const Item& it : items) {
            TreePiece tp;
            tp.mesh = it.mesh, tp.copies = copies, tp.name = it.name;
            tp.sprueAt = it.sprueAt, tp.sprueOut = it.sprueOut, tp.sprueDiameter = it.sprueDia > 0 ? it.sprueDia : D.sprueMin * fab;
            if (!tp.sprueAt.IsValid()) {
                const auto spots = sprueSpots(SolidMesh(it.mesh), -ON_3dVector::ZAxis, 1, 0);
                if (!spots.empty()) {
                    tp.sprueAt = spots[0].at, tp.sprueOut = spots[0].out;  // on the mesh already at the model scale
                    tp.sprueDiameter = std::clamp(spots[0].wall * 1.2, D.sprueMin * fab, D.sprueMax * fab);
                } else {
                    ON_BoundingBox b;
                    it.mesh.GetBoundingBox(b);
                    tp.sprueAt = ON_3dPoint(b.Center().x, b.Center().y, b.m_min.z);
                }
            }
            tps.push_back(std::move(tp));
        }
        TreeSettings ts;
        ts.trunk = D.trunk * fab, ts.button = D.button * fab, ts.buttonHeight = D.buttonHeight * fab;
        ts.sprueLength = D.sprueLength * fab, ts.angleDeg = D.sprueAngle, ts.gap = D.treeGap * fab;
        double reach = 0;
        for (const Item& it : items) {
            ON_BoundingBox b;
            it.mesh.GetBoundingBox(b);
            reach = std::max(reach, b.Diagonal().Length());
        }
        const double radius = 0.5 * ts.trunk + ts.sprueLength + reach;
        ts.base = ON_3dPoint(cursorX + std::max(radius, 0.5 * ts.button), baseY, floorZ);
        const CastingTree tree = castingTree(tps, ts);
        for (size_t i = 0; i < tree.pieces.size(); ++i) out.mesh(tree.pieces[i], "tree / " + tree.names[i], kPattern);
        std::vector<const ON_Mesh*> wax{&tree.trunk, &tree.button};
        for (const auto& s : tree.sprues) wax.push_back(&s);
        out.mesh(appendMeshes(wax), "tree / trunk and sprues", kWax);
        res.treePieces = int(tree.pieces.size()), res.tiers = tree.tiers, res.treeHeight = tree.height;
        double grams = 0;
        for (const Item& it : items) grams += it.grams * copies;
        const jr::Standard* cs = jr::standard("casting");
        const Density* metal = items.empty() || !items.front().checked ? nullptr : findDensity(metalDensities(), items.front().check.metalName);
        const double treeGrams = metal ? tree.treeVolume * cm3 * metal->density : 0;
        res.report.push_back("Casting tree: " + std::to_string(tree.pieces.size()) + (tree.pieces.size() == 1 ? " piece" : " pieces") + " in " + std::to_string(tree.tiers) +
                             (tree.tiers == 1 ? " tier" : " tiers") + " of up to " + std::to_string(tree.perTier) + ", " + num(tree.height / fab, 0) + " mm tall on a " +
                             num(D.button) + " mm button, sprues at " + num(D.sprueAngle) + " degrees into each piece's thickest wall; " + num(grams) + " g of pieces" +
                             (treeGrams > 0 ? " and " + num(treeGrams, 1) + " g in the tree (it comes back as scrap)" : std::string()) +
                             (cs && cs->loss > 0 && grams > 0 ? "; order " + num((grams + treeGrams) * (1 + cs->loss / 100), 1) + " g with " + num(cs->loss, 0) + " % lost"
                                                              : std::string()) +
                             ".");
        cursorX = ts.base.x + radius + gapModel;
    }

    lap("tree");
    // ---- split, hollow, gating (a large casting)
    if ((has("split") || has("hollow") || has("gating")) && !items.empty()) {
        struct Cast {
            std::string name;
            ON_Mesh mesh;
            std::shared_ptr<const ON_Geometry> geom;  // at the model scale (thickness, sprues)
        };
        std::vector<Cast> casts;
        int splitN = 0;
        for (const Item& it : items) {
            if (it.jewel) continue;
            const double maxPart = D.maxPart * fab;
            std::unique_ptr<ON_Brep> b = brepOf(*in[it.inputs.front()].geometry);
            if (b) b->Transform(toModel);
            ON_BoundingBox mb;
            it.mesh.GetBoundingBox(mb);
            if (has("split") && maxPart > 0 && mb.m_max.z - mb.m_min.z > maxPart * 1.05 && b) {
                const int parts = int(std::ceil((mb.m_max.z - mb.m_min.z) / maxPart));
                std::vector<double> zs;
                for (int i = 1; i < parts; ++i) zs.push_back(mb.m_min.z + i * (mb.m_max.z - mb.m_min.z) / parts);
                std::string why;
                auto split = splitAtHeights(*b, zs, tol / ms, why);
                if (!split.empty()) {
                    ++splitN;
                    for (size_t i = 0; i < split.size(); ++i) {
                        Cast c;
                        c.name = it.name + " part " + std::to_string(i + 1);
                        c.mesh = meshOf(*split[i].brep);
                        repairMesh(c.mesh, tol / ms);
                        c.geom = std::shared_ptr<const ON_Geometry>(split[i].brep.release());
                        casts.push_back(std::move(c));
                    }
                    continue;
                }
                res.report.push_back("  " + it.name + ": could not be cut into parts (" + why + "); cast whole.");
            }
            Cast c;
            c.name = it.name, c.mesh = it.mesh;
            c.geom = b ? std::shared_ptr<const ON_Geometry>(b.release()) : std::make_shared<ON_Mesh>(it.mesh);
            casts.push_back(std::move(c));
        }
        res.castParts = int(casts.size());
        if (splitN)
            res.report.push_back("Split: " + std::to_string(splitN) + (splitN == 1 ? " casting" : " castings") + " cut across into " + std::to_string(casts.size()) +
                                 " parts no taller than " + num(D.maxPart) + " mm (the foundry's flask), welded back after casting.");
        double x = cursorX, solidVol = 0, shellVol = 0;
        int drained = 0;
        std::string notes;
        for (Cast& c : casts) {
            ON_BoundingBox b;
            c.mesh.GetBoundingBox(b);
            // Each part stands on the floor, a little apart from the one before.
            const ON_Xform mv = ON_Xform::TranslationTransformation(x - b.m_min.x, baseY - b.Center().y, floorZ - b.m_min.z);
            solidVol += std::abs(SolidMesh(c.mesh).volume());
            ON_Mesh made = c.mesh;
            if (has("hollow")) {
                const double shell = (rq.wall > 0 ? rq.wall : D.shell > 0 ? D.shell : 2.5 * D.minWallCast) * fab;
                const WallStats w = wallStats(wallRays(SolidMesh(c.mesh), 2000), shell);
                if (w.measured && w.thickest > 2.5 * shell) {
                    const Hollow h = hollowMesh(c.mesh, shell, D.drain * fab);
                    if (h.mesh.FaceCount() > 0) {
                        made = h.mesh, ++res.hollowed, drained += h.drained;
                        if (!h.why.empty() && notes.size() < 200) notes += " " + c.name + ": " + h.why + ".";
                    } else if (notes.size() < 200) {
                        notes += " " + c.name + " not hollowed: " + h.why + ".";
                    }
                }
            }
            lap("hollow");
            shellVol += std::abs(SolidMesh(made).volume());
            made.Transform(mv);
            out.mesh(made, "cast / " + c.name, kMetal);
            double right = 0;
            if (has("gating")) {
                const ON_BoundingBox bb = c.geom->BoundingBox();
                const int n = std::clamp(int(std::ceil((bb.m_max.z - bb.m_min.z) / (0.3 * std::max(D.maxPart * fab, 1e-9)))), 1, 3);
                std::vector<std::pair<ON_3dPoint, ON_3dVector>> feeds;
                for (const auto& s : sprueSpots(SolidMesh(c.mesh), ON_3dVector::XAxis, n, 0.25 * bb.Diagonal().Length())) {
                    ON_3dPoint p = s.at;
                    p.Transform(mv);
                    feeds.push_back({p, s.out});
                }
                GatingSettings gs;
                gs.pourCup = D.pourCup * fab, gs.runner = D.runner * fab, gs.gate = D.gate * fab, gs.vent = D.vent * fab;
                const Gating g = gating(SolidMesh(made), feeds, gs);
                std::vector<const ON_Mesh*> gm;
                for (const auto& m : g.meshes) gm.push_back(&m);
                out.mesh(appendMeshes(gm), "gating / " + c.name, kWax);
                res.gates += g.gates, res.vents += g.vents;
                lap("gating");
                right = 2.5 * gs.runner + 0.5 * gs.pourCup;
            }
            ON_BoundingBox nb;
            made.GetBoundingBox(nb);
            x = nb.m_max.x + right + 0.2 * gapModel;
        }
        const std::string material = D.material.empty() ? sc.material : D.material;
        if (has("hollow"))
            res.report.push_back("Hollow: " + std::to_string(res.hollowed) + " of " + std::to_string(casts.size()) + " parts made a " +
                                 num(rq.wall > 0 ? rq.wall : D.shell) + " mm shell" + (drained ? " with a " + num(D.drain) + " mm drain" : std::string()) + " (" +
                                 num(scales::gramsToWeightUnit(sc, solidVol * cm3 * density), 1) + " " + sc.weightUnit + " solid, " +
                                 num(scales::gramsToWeightUnit(sc, shellVol * cm3 * density), 1) + " " + sc.weightUnit + " as cast in " + material + ")." + notes);
        if (has("gating"))
            res.report.push_back("Gating: each part with a pour cup, a runner down its side, " + std::to_string(res.gates) + " gates into its thickest walls and " +
                                 std::to_string(res.vents) + " vents from its high points (a sketch for the foundry).");
        cursorX = x + gapModel;
    }

    lap("casting");
    // ---- cut: flat faces (a mass's every flat face, a plate's largest) and closed flat curves, nested on sheets
    if (has("cut")) {
        std::vector<NestPart> parts;
        int curved = 0;
        for (const Item& it : items) {
            if (it.jewel) continue;
            for (size_t i : it.inputs) {
                std::unique_ptr<ON_Brep> b = brepOf(*in[i].geometry);
                if (!b) continue;
                b->Transform(toModel);
                const ON_3dVector d = b->BoundingBox().Diagonal();
                const double thin = std::min({d.x, d.y, d.z}), wide = std::max({d.x, d.y, d.z});
                const bool plate = thin <= std::max(3 * D.sheetThickness * fab, 0.08 * wide);
                std::vector<NestPart> faces;
                for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                    NestPart np;
                    if (!faceOutline(b->m_F[fi], tol / ms, np.outline, np.holes)) {
                        ++curved;
                        continue;
                    }
                    np.copies = copies, np.name = it.name;
                    faces.push_back(std::move(np));
                }
                if (plate && !faces.empty()) {
                    auto big = std::max_element(faces.begin(), faces.end(), [](const NestPart& a, const NestPart& c) {
                        return std::abs(polygonArea(a.outline)) < std::abs(polygonArea(c.outline));
                    });
                    parts.push_back(*big);
                } else {
                    for (auto& f : faces) parts.push_back(std::move(f));
                }
            }
        }
        for (size_t i : curves) {
            const auto* c = ON_Curve::Cast(in[i].geometry.get());
            ON_Plane pl;
            if (!c || !c->IsPlanar(&pl)) continue;
            NestPart np;
            np.copies = copies, np.name = in[i].name.empty() ? "curve" : in[i].name;
            for (int k = 0; k < 96; ++k) {
                ON_3dPoint q = c->PointAt(c->Domain().ParameterAt(k / 96.0));
                q.Transform(toModel);
                double s = 0, t = 0;
                pl.ClosestPointTo(q, &s, &t);
                np.outline.push_back(ON_2dPoint(s, t));
            }
            parts.push_back(std::move(np));
        }
        if (parts.size() > 600) parts.resize(600);
        NestSettings ns;
        ns.sheetX = D.sheetX * fab, ns.sheetY = D.sheetY * fab, ns.gap = D.cutGap * fab, ns.kerf = D.kerf * fab, ns.margin = D.cutMargin * fab;
        const SheetNest nest = nestSheets(parts, ns);
        const double y0 = baseY - 0.5 * ns.sheetY;
        for (int s = 0; s < nest.sheets; ++s) {
            const double ox = cursorX + s * (ns.sheetX + gapModel);
            out.rect(ox, y0, ox + ns.sheetX, y0 + ns.sheetY, floorZ, "sheet " + std::to_string(s + 1), kSheet);
        }
        for (const auto& p : nest.places) {
            const NestPart& np = parts[size_t(p.part)];
            const ON_Xform xf = ON_Xform::TranslationTransformation(cursorX + p.sheet * (ns.sheetX + gapModel), y0, floorZ) * p.xform();
            auto loop = [&](const std::vector<ON_2dPoint>& pts, const std::string& what) {
                ON_Polyline pl;
                for (const auto& q : pts) pl.Append(ON_3dPoint(q.x, q.y, 0));
                pl.Append(pl[0]);
                pl.Transform(xf);
                out.curve(ON_PolylineCurve(pl), "cut / " + np.name + what, kCut);
            };
            loop(np.outline, "");
            for (const auto& h : np.holes) loop(h, " (hole)");
        }
        res.sheets = nest.sheets, res.nested = int(nest.places.size());
        std::string use;
        for (size_t i = 0; i < nest.use.size(); ++i) use += (i ? ", " : "") + num(100 * nest.use[i], 0) + " %";
        res.report.push_back("Cut: " + std::to_string(nest.places.size()) + " flat parts nested on " + std::to_string(nest.sheets) + " " + num(D.sheetX) + " x " +
                             num(D.sheetY) + " mm " + D.sheetMaterial + (nest.sheets == 1 ? " sheet " : " sheets ") + num(D.sheetThickness) + " mm thick (" +
                             (use.empty() ? std::string("none") : use) + " used), " + num(D.cutGap) + " mm apart with " + num(D.kerf) + " mm kerf" +
                             (curved ? "; " + std::to_string(curved) + " curved faces left out (print or bend them)" : std::string()) +
                             (nest.unplaced ? "; " + std::to_string(nest.unplaced) + " larger than a sheet" : std::string()) + ".");
    }
    lap("cut");
    return res;
}

}  // namespace dn::production
