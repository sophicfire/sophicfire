// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66S-1: the scale-free tools on a document's objects. See ScaleToolsDoc.h.
#include "core/ScaleToolsDoc.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/Blocks.h"
#include "core/Measure.h"
#include "core/SubD.h"
#include "core/Units.h"

namespace dn::scaletools {

namespace {

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool worldAxes(const ON_Plane& f)
{
    return std::abs(f.xaxis * ON_3dVector::XAxis - 1) < 1e-9 && std::abs(f.yaxis * ON_3dVector::YAxis - 1) < 1e-9;
}

}  // namespace

const scales::Scale& resolveScale(const std::string& name, double diagonalModel, ON::LengthUnitSystem units, bool* guessed)
{
    if (const scales::Scale* s = scales::find(name)) {
        if (guessed) *guessed = false;
        return *s;
    }
    if (guessed) *guessed = true;
    const double mm = diagonalModel * ON::UnitScale(units, ON::LengthUnitSystem::Millimeters);
    const bool metres = units == ON::LengthUnitSystem::Meters || units == ON::LengthUnitSystem::Kilometers ||
                        units == ON::LengthUnitSystem::Feet || units == ON::LengthUnitSystem::Yards;
    return scales::guessFromSize(mm, metres);
}

const scales::Scale& resolveScale(const std::string& name, const Document& doc, const std::vector<ObjectId>& ids, bool* guessed)
{
    const ON_BoundingBox box = objectsBox(doc, ids);
    return resolveScale(name, box.IsValid() ? box.Diagonal().Length() : 0, doc.units(), guessed);
}

std::string scaleWords(const scales::Scale& s, bool guessed, double diagonalModel, ON::LengthUnitSystem units)
{
    if (!guessed) return "Scale=" + s.id;
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.3g", diagonalModel);
    return "Scale=" + s.id + " (Auto, from what it works on, " + buf + " " + unitsShort(units) + " across)";
}

std::vector<std::shared_ptr<const ON_Geometry>> objectParts(const Document& doc, ObjectId id)
{
    std::vector<std::shared_ptr<const ON_Geometry>> out;
    const Object* o = doc.find(id);
    if (!o || !o->geometry) return out;
    if (instanceRef(*o)) {
        for (const BlockPiece& p : blockPieces(doc, *o)) {
            if (!p.geometry) continue;
            std::shared_ptr<ON_Geometry> g(p.geometry->Duplicate());
            if (g && g->Transform(p.xf)) out.push_back(g);
        }
        return out;
    }
    out.push_back(o->geometry);
    return out;
}

std::vector<ON_3dPoint> objectPoints(const Document& doc, ObjectId id, size_t most)
{
    std::vector<ON_3dPoint> pts;
    const double tol = std::max(doc.absoluteTolerance(), 1e-6);
    for (const auto& g : objectParts(doc, id))
        for (const auto& p : pointsOf(*g, tol, most)) pts.push_back(p);
    return pts;
}

ON_BoundingBox objectsBox(const Document& doc, const std::vector<ObjectId>& ids)
{
    ON_BoundingBox box;
    for (ObjectId id : ids)
        for (const auto& g : objectParts(doc, id)) {
            ON_BoundingBox b;
            if (g->GetTightBoundingBox(b)) box.Union(b);
        }
    return box;
}

std::optional<PieceShape> objectShape(const Document& doc, ObjectId id, const ON_Plane& axes)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry) return std::nullopt;
    if (const auto gem = gemOf(*o->geometry)) return shapeOfGem(*gem);
    const std::vector<ON_3dPoint> pts = objectPoints(doc, id);
    const ON_Plane* frame = worldAxes(o->frame) ? nullptr : &o->frame;
    return shapeOf(pts, frame, axes);
}

std::optional<PieceSource> sourceFromObject(const Document& doc, ObjectId id, const ON_Plane& axes)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry) return std::nullopt;
    PieceSource src;
    if (const auto gem = gemOf(*o->geometry)) {
        src.kind = PieceSource::Kind::Gem;
        src.gem = gem->spec;
        src.mmScale = gem->scale;
        src.shape = shapeOfGem(*gem);
        return src;
    }
    const auto shape = objectShape(doc, id, axes);
    if (!shape) return std::nullopt;
    src.kind = PieceSource::Kind::Object;
    src.shape = *shape;
    if (const ON_InstanceRef* ref = instanceRef(*o)) {
        src.block = ref->m_instance_definition_uuid;
        src.blockXf = ref->m_xform;
    }
    src.parts = objectParts(doc, id);
    return src;
}

PieceSource defaultSource(const scales::Scale& s, double mmToModel, std::optional<PieceSource::Kind> kind)
{
    PieceSource src;
    src.kind = kind ? *kind : pieceKindNamed(s.piece).value_or(PieceSource::Kind::Disc);
    src.heightRatio = s.pieceHeight;
    src.sink = s.sink;
    src.mmScale = mmToModel;
    src.gem = standardGem(GemCut::Round, s.size * s.toMm);
    return src;
}

std::vector<ObjectId> addPieces(Document& doc, const PieceSource& src, const std::vector<Placement>& places, const std::string& name)
{
    std::vector<ObjectId> ids;
    int n = 0;
    for (const Placement& p : places) {
        ObjectId id = 0;
        if (src.kind == PieceSource::Kind::Object && ON_UuidIsNotNil(src.block)) {
            id = addInstance(doc, src.block, placementXform(src, p) * src.blockXf);
        } else {
            auto made = makePiece(src, p);
            if (made.size() == 1) {
                const ON_Plane f = placedFrame(src, p);
                id = doc.add(*made.front(), -1, &f);
            } else {
                for (const auto& g : made) {
                    const ON_Plane f = placedFrame(src, p);
                    if (const ObjectId one = doc.add(*g, -1, &f)) {
                        ids.push_back(one);
                        if (!name.empty()) doc.setObjectName(one, name + " / " + std::to_string(++n));
                    }
                }
                continue;
            }
        }
        if (!id) continue;
        ids.push_back(id);
        if (!name.empty()) doc.setObjectName(id, name + " / " + std::to_string(++n));
    }
    return ids;
}

bool objectVolume(const Document& doc, ObjectId id, double& volume, ON_3dPoint& centroid)
{
    MassProperties all;
    bool any = false;
    for (const auto& g : objectParts(doc, id)) {
        std::unique_ptr<ON_Brep> fromExt;
        const ON_Brep* b = ON_Brep::Cast(g.get());
        if (const auto* e = ON_Extrusion::Cast(g.get())) fromExt.reset(e->BrepForm()), b = fromExt.get();
        if (b && b->IsSolid()) {
            MassProperties m = brepVolumeProperties(*b);
            if (m.size < 0) {
                m.size = -m.size;
                m.first = -m.first;
            }
            all.add(m), any = true;
        } else if (const auto* m = ON_Mesh::Cast(g.get()); m && m->IsClosed()) {
            MassProperties mp = meshVolumeProperties(*m);
            if (mp.size < 0) mp.size = -mp.size, mp.first = -mp.first;
            all.add(mp), any = true;
        } else if (const auto* sd = ON_SubD::Cast(g.get())) {
            const ON_Mesh m = subdSurfaceMesh(*sd);
            if (m.IsClosed()) {
                MassProperties mp = meshVolumeProperties(m);
                if (mp.size < 0) mp.size = -mp.size, mp.first = -mp.first;
                all.add(mp), any = true;
            }
        }
    }
    if (!any || !(all.size > 0)) return false;
    volume = all.size;
    centroid = all.centroid();
    return centroid.IsValid();
}

double objectArea(const Document& doc, ObjectId id)
{
    double a = 0;
    for (const auto& g : objectParts(doc, id)) {
        std::unique_ptr<ON_Brep> fromExt;
        const ON_Brep* b = ON_Brep::Cast(g.get());
        if (const auto* e = ON_Extrusion::Cast(g.get())) fromExt.reset(e->BrepForm()), b = fromExt.get();
        if (b) a += brepArea(*b).value;
        else if (const auto* m = ON_Mesh::Cast(g.get())) a += meshArea(*m);
    }
    return a;
}

double footprintArea(const std::vector<ON_3dPoint>& points, const ON_Plane& plane)
{
    std::vector<ON_2dPoint> flat;
    for (const auto& p : points) {
        const ON_3dVector v = p - plane.origin;
        flat.emplace_back(v * plane.xaxis, v * plane.yaxis);
    }
    const auto h = hull2d(flat);
    double a = 0;
    for (size_t i = 0; i < h.size(); ++i) a += h[i].x * h[(i + 1) % h.size()].y - h[(i + 1) % h.size()].x * h[i].y;
    return 0.5 * std::abs(a);
}

double objectDensity(const Document& doc, ObjectId id, double fallback)
{
    const Object* o = doc.find(id);
    if (o && o->geometry)
        if (const auto gem = gemOf(*o->geometry))
            if (const Density* d = findDensity(gemMaterials(), gem->spec.material)) return d->density;
    return fallback;
}

std::unique_ptr<ON_Geometry> transformed(const ON_Geometry& g, const ON_Xform& xf)
{
    std::unique_ptr<ON_Geometry> c(g.Duplicate());
    if (!c) return nullptr;
    // An arc in its own plane scaled the same both ways stays an arc; anything else stretched goes NURBS.
    if (c->Transform(xf) && c->IsValid()) return c;
    std::unique_ptr<ON_Geometry> d;
    if (const auto* e = ON_Extrusion::Cast(&g)) d.reset(e->BrepForm());
    else if (const auto* cv = ON_Curve::Cast(&g)) d.reset(cv->NurbsCurve());
    else d.reset(g.Duplicate());
    if (!d) return nullptr;
    d->MakeDeformable();
    if (d->Transform(xf) && d->IsValid()) return d;
    return nullptr;
}

bool nameHasWord(const std::string& name, const std::vector<std::string>& words)
{
    const std::string n = lower(name);
    for (const auto& w : words)
        if (!w.empty() && n.find(lower(w)) != std::string::npos) return true;
    return false;
}

}  // namespace dn::scaletools
