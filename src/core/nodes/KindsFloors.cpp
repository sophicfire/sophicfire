// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51A (docs/commands/batch51_light_bim.md, "51A 切片楼层"): the Floors From Mass node (arch.floors) in the
// Architecture category: closed masses (polysurfaces, extrusions, SubD, meshes) cut at each floor's height plus Cut,
// giving each floor's outlines (holes inside), the parts lower than Headroom, areas, perimeters and the elevations
// giving nothing. The geometry is core/arch/Floors.h (the same cut as the FloorsFromMass command's live slabs).
#include <algorithm>
#include <cmath>
#include <limits>

#include "core/Tr.h"
#include "core/arch/Floors.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Lengths.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace fl = dn::arch::floors;

constexpr const char* kCat = "Architecture";

[[maybe_unused]] const char* const kFloorsWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Floors From Mass"), QT_TRANSLATE_NOOP("DNURBS", "Elevations"), QT_TRANSLATE_NOOP("DNURBS", "Ground"),
    QT_TRANSLATE_NOOP("DNURBS", "First"), QT_TRANSLATE_NOOP("DNURBS", "Typical"), QT_TRANSLATE_NOOP("DNURBS", "Count"),
    QT_TRANSLATE_NOOP("DNURBS", "Cut"), QT_TRANSLATE_NOOP("DNURBS", "Headroom"), QT_TRANSLATE_NOOP("DNURBS", "Thickness"),
    QT_TRANSLATE_NOOP("DNURBS", "Outlines"), QT_TRANSLATE_NOOP("DNURBS", "Low"), QT_TRANSLATE_NOOP("DNURBS", "Areas"),
    QT_TRANSLATE_NOOP("DNURBS", "Low Areas"), QT_TRANSLATE_NOOP("DNURBS", "Perimeters"), QT_TRANSLATE_NOOP("DNURBS", "Floor Elevations"),
    QT_TRANSLATE_NOOP("DNURBS", "Empty"),
};

Value ringCurve(const urban::Ring& r, double z)
{
    ON_Polyline pl;
    for (const auto& q : r) pl.Append(ON_3dPoint(q.x, q.y, z));
    if (!r.empty()) pl.Append(ON_3dPoint(r[0].x, r[0].y, z));
    return geometry(std::make_unique<ON_PolylineCurve>(pl));
}

std::vector<NodeKind> floorKinds()
{
    std::vector<NodeKind> ks;
    NodeKind k = kind("arch.floors", "Floors From Mass", kCat);
    Port masses = whole("Masses", Type::Geometry), elev = whole("Elevations", Type::Number);
    elev = maybe(elev);
    k.inputs = {masses,
                elev,
                in("Ground", Type::Number, num(0)),
                in("First", Type::Number, num(-1)),
                in("Typical", Type::Number, num(-1)),
                in("Count", Type::Integer, integer(0)),
                in("Cut", Type::Number, num(-1)),
                in("Headroom", Type::Number, num(-1)),
                in("Thickness", Type::Number, num(-1))};
    Port o = out("Outlines", Type::Geometry), lo = out("Low", Type::Geometry), ar = out("Areas", Type::Number), la = out("Low Areas", Type::Number),
         pe = out("Perimeters", Type::Number), fe = out("Floor Elevations", Type::Number), em = out("Empty", Type::Number);
    for (Port* p : {&o, &lo, &ar, &la, &pe, &fe, &em}) p->list = true;
    k.outputs = {o, lo, ar, la, pe, fe, em};
    k.run = [](RunArgs& a, std::string& error) {
        std::vector<const ON_Geometry*> ms;
        int skipped = 0;
        for (const Value& v : a.in[0]) {
            const ON_Geometry* g = geometryOf(v);
            if (g && fl::isMass(*g)) ms.push_back(g);
            else ++skipped;
        }
        if (skipped) a.warnings.push_back(tr("%1 items that are not closed masses were skipped.", std::to_string(skipped)));
        if (ms.empty()) {
            error = tr("Masses takes closed polysurfaces, extrusions, SubD or meshes.");
            return false;
        }
        const Lengths& L = lengths();
        fl::CutSettings s;
        s.unit = L.metre;
        s.cut = number(a.in[6]);
        s.headroom = number(a.in[7]);
        s.thickness = std::max(0.0, number(a.in[8]));
        const double first = number(a.in[3]), typical = number(a.in[4]);
        if (!(s.cut > 0) || !(s.headroom > 0)) {
            error = tr("Cut and Headroom are heights above the floor (more than 0).");
            return false;
        }
        // Elevations given, else stacked from Ground: First, then Typical (Count of them; 0: up into the masses' top).
        std::vector<double> zs;
        for (const Value& v : a.in[1]) {
            if (const double* d = v.asNumber()) zs.push_back(*d);
            else if (const long long* i = v.asInteger()) zs.push_back(double(*i));
        }
        ON_BoundingBox box;
        for (const ON_Geometry* g : ms) box.Union(g->BoundingBox());
        if (zs.empty()) {
            if (!(first > 0) || !(typical > 0)) {
                error = tr("First and Typical are storey heights (more than 0).");
                return false;
            }
            const long long count = integerOf(a.in[5]);
            double e = number(a.in[2]);
            for (long long i = 0; i < (count > 0 ? std::min<long long>(count, 300) : 300); ++i) {
                const double st = i == 0 ? first : typical;
                if (count <= 0 && e + std::max(s.headroom, std::min(s.cut, st / 2)) >= box.m_max.z) break;
                zs.push_back(e);
                e += st;
            }
        }
        std::sort(zs.begin(), zs.end());
        const double tol = tolerance(a.ctx);
        for (size_t i = 0; i < zs.size(); ++i) {
            const double zNext = i + 1 < zs.size() ? zs[i + 1] : std::numeric_limits<double>::infinity();
            const fl::FloorCut fc = fl::cutFloor(ms, zs[i], zNext, s, tol);
            if (!fc.why.empty()) a.warnings.push_back(fc.why);
            if (fc.pieces.empty()) {
                a.out[6].push_back(Value::number(zs[i]));
                continue;
            }
            for (const auto& p : fc.pieces) {
                a.out[0].push_back(ringCurve(p.region.outer, zs[i]));
                for (const auto& h : p.region.holes) a.out[0].push_back(ringCurve(h, zs[i]));
                for (const auto& g : p.low) {
                    a.out[1].push_back(ringCurve(g.outer, zs[i]));
                    for (const auto& h : g.holes) a.out[1].push_back(ringCurve(h, zs[i]));
                }
                a.out[2].push_back(Value::number(p.counted()));
                a.out[3].push_back(Value::number(p.lowArea));
                a.out[4].push_back(Value::number(p.perimeter));
                a.out[5].push_back(Value::number(zs[i]));
            }
        }
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Floors cut out of closed masses (polysurfaces, extrusions, SubD, meshes): each floor (Elevations, else Ground, First, Typical, Count; Count 0 goes up to the masses' top) cut at Cut above it (-1: 1.2 m), giving its outlines with holes, the parts with less clear height than Headroom (-1: 2.2 m; the slab above, Thickness, taken off the storey) on Low, the counted Areas (the low parts left out), Low Areas, Perimeters and the elevation of each piece; Empty lists the elevations where the masses give nothing. Lengths in the model's units. The FloorsFromMass command makes the same floors as live 35A slabs"));
    withLengths(k, {LengthMode::Model, {{"First", 4.5}, {"Typical", 3.6}, {"Cut", 1.2}, {"Headroom", 2.2}, {"Thickness", 0.2}}});
    ks.push_back(std::move(k));
    return ks;
}

[[maybe_unused]] const bool floorKindsAdded = addKindSource([] { return floorKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib
