// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Core tests: run with `ctest --test-dir build` or build/dnurbs_tests directly.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/Document.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {

std::string tempPath(const char* name)
{
    return (std::filesystem::temp_directory_path() / name).string();
}

bool samePoint(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 0.0)
{
    return a.DistanceTo(b) <= tol;
}

}  // namespace

TEST(new_document_has_default_layers)
{
    dn::Document doc;
    CHECK(doc.layers().size() == 6);
    CHECK(doc.layers()[0].name == "Default");
    CHECK(doc.currentLayer() == 0);
    CHECK(doc.units() == ON::LengthUnitSystem::Millimeters);
    CHECK(doc.objects().empty());
}

TEST(add_and_remove_object)
{
    dn::Document doc;
    int changes = 0;
    doc.setChangedCallback([&] { ++changes; });
    ON_LineCurve line(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0));
    const dn::ObjectId id = doc.add(line);
    CHECK(id != 0);
    CHECK(doc.objects().size() == 1);
    CHECK(doc.find(id) && doc.find(id)->layer == 0);
    CHECK(changes == 1);
    const dn::Object removed = doc.remove(id);
    CHECK(removed.id == id);
    CHECK(doc.objects().empty());
    doc.restore(removed);
    CHECK(doc.find(id) != nullptr);
    CHECK(doc.add(line) != id);  // ids are never reused
}

TEST(invalid_geometry_is_rejected)
{
    dn::Document doc;
    ON_LineCurve degenerate(ON_3dPoint(1, 1, 1), ON_3dPoint(1, 1, 1));
    CHECK(doc.add(degenerate) == 0);
    CHECK(doc.objects().empty());
}

TEST(line_round_trips_through_3dm)
{
    dn::initOpenNurbs();
    dn::Document doc;
    doc.setCurrentLayer(2);
    const ON_3dPoint a(1.25, -2.5, 3.0), b(10.125, 7.75, -4.5);
    doc.add(ON_LineCurve(a, b));
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0, 1)), 4);
    const std::string path = tempPath("dnurbs_test_roundtrip.3dm");
    std::string err;
    CHECK(dn::write3dm(doc, path, &err));
    if (!err.empty()) std::printf("  write error: %s\n", err.c_str());

    dn::Document back;
    int skipped = -1;
    CHECK(dn::read3dm(back, path, &err, &skipped));
    CHECK(skipped == 0);
    CHECK(back.layers().size() == 6);
    CHECK(back.layers()[2].name == "Layer 02");
    CHECK(back.currentLayer() == 2);
    CHECK(back.objects().size() == 2);
    if (back.objects().size() == 2) {
        const auto* l0 = ON_LineCurve::Cast(back.objects()[0].geometry.get());
        CHECK(l0 != nullptr);
        if (l0) {
            CHECK(samePoint(l0->m_line.from, a));  // exact: no rounding on the way through the file
            CHECK(samePoint(l0->m_line.to, b));
        }
        CHECK(back.objects()[0].layer == 2);
        CHECK(back.objects()[1].layer == 4);
    }
    std::filesystem::remove(path);
}

TEST(file_written_by_dnurbs_reads_with_plain_opennurbs)
{
    // Acceptance 10 of the Line card: an independent reader (plain ONX_Model) accepts the file.
    dn::initOpenNurbs();
    dn::Document doc;
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(3, 4, 0)));
    const std::string path = tempPath("dnurbs_test_plain.3dm");
    CHECK(dn::write3dm(doc, path));
    ONX_Model model;
    CHECK(model.Read(path.c_str()));
    int curves = 0;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
    for (const ON_ModelComponent* mc = it.FirstComponent(); mc; mc = it.NextComponent()) {
        const auto* mg = ON_ModelGeometryComponent::Cast(mc);
        const auto* c = mg ? ON_Curve::Cast(mg->Geometry(nullptr)) : nullptr;
        ON_wString logBuffer;
        ON_TextLog log(logBuffer);
        CHECK(c && c->IsValid(&log));
        if (c && std::abs(c->PointAtEnd().DistanceTo(c->PointAtStart()) - 5.0) < 1e-12) ++curves;
    }
    CHECK(curves == 1);
    std::filesystem::remove(path);
}

TEST(reading_a_missing_file_fails_cleanly)
{
    dn::Document doc;
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
    std::string err;
    CHECK(!dn::read3dm(doc, tempPath("dnurbs_does_not_exist.3dm"), &err));
    CHECK(doc.objects().size() == 1);  // a failed read leaves the document untouched
}
