// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Units.h"

#include <cmath>
#include <cstdio>

#include "core/Document.h"

namespace dn {

std::string unitsName(ON::LengthUnitSystem u)
{
    switch (u) {
    case ON::LengthUnitSystem::Millimeters: return "Millimeters";
    case ON::LengthUnitSystem::Centimeters: return "Centimeters";
    case ON::LengthUnitSystem::Meters: return "Meters";
    case ON::LengthUnitSystem::Inches: return "Inches";
    case ON::LengthUnitSystem::Feet: return "Feet";
    default: break;
    }
    const ON_String s(ON_UnitSystem(u).UnitSystemName());
    return s.IsEmpty() ? std::string("Units") : std::string(static_cast<const char*>(s));
}

std::string unitsShort(ON::LengthUnitSystem u)
{
    switch (u) {
    case ON::LengthUnitSystem::Millimeters: return "mm";
    case ON::LengthUnitSystem::Centimeters: return "cm";
    case ON::LengthUnitSystem::Meters: return "m";
    case ON::LengthUnitSystem::Inches: return "in";
    case ON::LengthUnitSystem::Feet: return "ft";
    default: return unitsName(u);
    }
}

const std::vector<ON::LengthUnitSystem>& offeredUnits()
{
    static const std::vector<ON::LengthUnitSystem> u = {ON::LengthUnitSystem::Millimeters, ON::LengthUnitSystem::Centimeters,
                                                        ON::LengthUnitSystem::Meters, ON::LengthUnitSystem::Inches,
                                                        ON::LengthUnitSystem::Feet};
    return u;
}

std::string unitsNumber(double v)
{
    // %.12g loses the last bits a unit conversion leaves (0.0010000000000000002 reads 0.001).
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.12g", v);
    std::string s = buf;
    // No exponent: 1e-06 is typed and read as 0.000001.
    if (s.find('e') != std::string::npos && std::abs(v) < 1 && v != 0) {
        std::snprintf(buf, sizeof buf, "%.15f", v);
        s = buf;
        while (s.size() > 1 && s.back() == '0') s.pop_back();
        if (s.back() == '.') s.pop_back();
    }
    return s;
}

int changeModelUnits(Document& doc, ON::LengthUnitSystem to, bool scale)
{
    const ON::LengthUnitSystem from = doc.units();
    if (from == to) return 0;
    const double f = scale ? ON::UnitScale(from, to) : 1.0;
    int scaled = 0;
    doc.beginUndo("Units");
    doc.changeUnits(to, scale ? doc.absoluteTolerance() * f : doc.absoluteTolerance());
    if (scale && f > 0 && f != 1.0) scaled = scaleAllObjects(doc, f);
    doc.endUndo();
    return scaled;
}

int scaleAllObjects(Document& doc, double f)
{
    if (!(f > 0) || f == 1.0) return 0;
    int scaled = 0;
    const ON_Xform xf = ON_Xform::DiagonalTransformation(f);
    std::vector<ObjectId> ids;
    for (const Object& o : doc.objects()) ids.push_back(o.id);
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(o->geometry->Duplicate()));
        if (!g || !g->Transform(xf)) continue;
        doc.replace(id, *g, &xf);
        ++scaled;
    }
    return scaled;
}

}  // namespace dn
