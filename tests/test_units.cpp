// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The status bar's units (2026-11-14): changing the model's units with or without scaling it.
#include <cmath>
#include <cstdlib>
#include <string>

#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Units.h"
#include "testing.h"

namespace {

dn::ObjectId addBox(dn::Document& doc)
{
    const ON_3dPoint corners[8] = {ON_3dPoint(0, 0, 0),    ON_3dPoint(100, 0, 0),  ON_3dPoint(100, 50, 0),  ON_3dPoint(0, 50, 0),
                                   ON_3dPoint(0, 0, 20),   ON_3dPoint(100, 0, 20), ON_3dPoint(100, 50, 20), ON_3dPoint(0, 50, 20)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(corners));
    return doc.add(*b);
}

}  // namespace

TEST(units_scale_model)
{
    dn::Document doc;
    const dn::ObjectId id = addBox(doc);
    CHECK(dn::unitsName(doc.units()) == "Millimeters");
    const double tol = doc.absoluteTolerance();
    CHECK(dn::changeModelUnits(doc, ON::LengthUnitSystem::Meters, true) == 1);
    CHECK(doc.units() == ON::LengthUnitSystem::Meters && dn::unitsName(doc.units()) == "Meters");
    const ON_BoundingBox b = doc.find(id)->geometry->BoundingBox();
    CHECK(std::abs(b.m_max.x - 0.1) < 1e-12 && std::abs(b.m_max.z - 0.02) < 1e-12);
    CHECK(std::abs(doc.absoluteTolerance() - tol * 0.001) < 1e-15);
    // One undo step puts back the units, the tolerance and the size.
    CHECK(doc.undo());
    CHECK(doc.units() == ON::LengthUnitSystem::Millimeters && std::abs(doc.absoluteTolerance() - tol) < 1e-15);
    CHECK(std::abs(doc.find(id)->geometry->BoundingBox().m_max.x - 100) < 1e-9);
    CHECK(doc.redo() && doc.units() == ON::LengthUnitSystem::Meters);
}

TEST(units_keep_numbers)
{
    dn::Document doc;
    const dn::ObjectId id = addBox(doc);
    CHECK(dn::changeModelUnits(doc, ON::LengthUnitSystem::Centimeters, false) == 0);
    CHECK(doc.units() == ON::LengthUnitSystem::Centimeters);
    CHECK(std::abs(doc.find(id)->geometry->BoundingBox().m_max.x - 100) < 1e-9);
    // Saved and read back: the file says centimetres.
    const char* dir = std::getenv("TMPDIR");
    const std::string path = std::string(dir ? dir : "/tmp") + "/dnurbs_units_test.3dm";
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.units() == ON::LengthUnitSystem::Centimeters);
}
