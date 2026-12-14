// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Import, Insert, RevertToSaved, ExportAll and CloseAll (docs/commands/file_extras.md, section 5). Files go to a folder
// in the build directory.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Export.h"
#include "core/File3dm.h"
#include "core/Import.h"
#include "testing.h"

namespace {
namespace fs = std::filesystem;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::string tempFile(const char* name)
{
    // Card 56A: this test process's own temporary folder (the build folder was shared by runs at the same time).
    const fs::path dir = fs::temp_directory_path() / "test_files_extras";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return (dir / name).string();
}

int layerNamed(const dn::Document& doc, const std::string& name)
{
    for (size_t i = 0; i < doc.layers().size(); ++i)
        if (doc.layers()[i].name == name) return int(i);
    return -1;
}

// A 2 x 3 grid of welded quads: 12 vertices, 6 faces.
ON_Mesh grid()
{
    ON_Mesh m(6, 12, false, false);
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 4; ++i) m.m_V.Append(ON_3fPoint(float(i), float(j), float(0.1 * i * j)));
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 3; ++i) {
            ON_MeshFace& f = m.m_F.AppendNew();
            f.vi[0] = j * 4 + i, f.vi[1] = j * 4 + i + 1, f.vi[2] = (j + 1) * 4 + i + 1, f.vi[3] = (j + 1) * 4 + i;
        }
    m.ComputeVertexNormals();
    return m;
}

ON_3dPoint pointOf(const dn::Document& doc, dn::ObjectId id)
{
    const auto* p = ON_Point::Cast(doc.find(id)->geometry.get());
    return p ? p->point : ON_3dPoint::UnsetPoint;
}
}  // namespace

TEST(import_3dm_merges_layers_one_undo)
{
    dn::initOpenNurbs();
    // 1: a file with 3 objects on 2 layers, one of them named as a layer the model has.
    dn::Document src;
    dn::Layer shared;
    shared.name = "Walls";
    shared.color = ON_Color(0, 0, 255);
    const int ls = src.addLayer(shared);
    dn::Layer other;
    other.name = "Furniture";
    const int lo = src.addLayer(other);
    src.add(ON_LineCurve(P(0, 0), P(5, 0)), ls);
    src.add(ON_Point(P(1, 1)), ls);
    src.add(ON_ArcCurve(ON_Circle(P(0, 0), 2)), lo);
    const std::string path = tempFile("import_src.3dm");
    CHECK(dn::write3dm(src, path));

    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::Layer mine;
    mine.name = "Walls";
    mine.color = ON_Color(255, 0, 0);
    const int lw = doc.addLayer(mine);
    const auto kept = doc.add(ON_LineCurve(P(0, 10), P(5, 10)), lw);
    const auto keptGeom = doc.find(kept)->geometry;
    const size_t layersBefore = doc.layers().size();
    run.start("Import", "\"" + path + "\"");
    CHECK(!run.active());
    CHECK(doc.objects().size() == 4);
    CHECK(doc.selected().size() == 3);  // the imported objects are selected
    CHECK(!doc.isSelected(kept));
    CHECK(doc.find(kept)->geometry == keptGeom);  // what was there stays as it was
    CHECK(layerNamed(doc, "Walls") == lw);
    CHECK(doc.layers()[size_t(lw)].color == ON_Color(255, 0, 0));  // the model's layer wins
    CHECK(layerNamed(doc, "Furniture") >= 0);
    int walls = 0;
    for (const auto& l : doc.layers()) walls += l.name == "Walls";
    CHECK(walls == 1);  // merged, not doubled
    CHECK(doc.layers().size() > layersBefore);
    CHECK(doc.objectsOnLayer(lw) == 3);
    // One undo takes the whole import back.
    CHECK(doc.undo());
    CHECK(doc.objects().size() == 1);
    CHECK(doc.find(kept) != nullptr);
}

TEST(import_stl_obj_round_trip)
{
    dn::initOpenNurbs();
    // 2: our own STL and OBJ read back as meshes with the same number of vertices.
    dn::Document doc;
    const auto id = doc.add(grid());
    const std::string stl = tempFile("round.stl"), obj = tempFile("round.obj");
    std::string report;
    CHECK(dn::exportFile(doc, {id}, stl, 1, report));
    CHECK(dn::exportFile(doc, {id}, obj, 1, report));
    ON_Mesh m;
    CHECK(dn::readStl(stl, m));
    CHECK(m.VertexCount() == 12);
    CHECK(m.FaceCount() == 12);  // each quad came as two triangles
    std::vector<std::pair<std::string, ON_Mesh>> parts;
    CHECK(dn::readObj(obj, parts));
    CHECK(parts.size() == 1);
    CHECK(parts.size() == 1 && parts[0].second.VertexCount() == 12);

    dn::Document into;
    dn::CommandRunner run{into};
    run.start("Import", stl);
    run.start("Import", obj);
    CHECK(into.objects().size() == 2);
    for (const dn::Object& o : into.objects()) {
        const auto* mesh = ON_Mesh::Cast(o.geometry.get());
        CHECK(mesh && mesh->VertexCount() == 12 && mesh->IsValid());
    }
    // A text STL too.
    const std::string ascii = tempFile("text.stl");
    {
        std::ofstream f(ascii);
        f << "solid t\n facet normal 0 0 1\n  outer loop\n   vertex 0 0 0\n   vertex 1 0 0\n   vertex 1 1 0\n  endloop\n endfacet\n"
             " facet normal 0 0 1\n  outer loop\n   vertex 0 0 0\n   vertex 1 1 0\n   vertex 0 1 0\n  endloop\n endfacet\nendsolid t\n";
    }
    ON_Mesh t;
    CHECK(dn::readStl(ascii, t));
    CHECK(t.VertexCount() == 4 && t.FaceCount() == 2);
    // Import refuses other kinds.
    run.start("Import", tempFile("nothing.step"));
    CHECK(into.objects().size() == 2);
}

TEST(insert_point_scale_rotation)
{
    dn::initOpenNurbs();
    // 3: inserted at (10,0,0), scale 2, rotation 90: (1,0,0) of the file lands at (10,2,0).
    dn::Document src;
    src.add(ON_Point(P(1, 0)));
    src.add(ON_LineCurve(P(0, 0), P(3, 0)));
    const std::string path = tempFile("insert_src.3dm");
    CHECK(dn::write3dm(src, path));
    dn::Document doc;
    dn::CommandRunner run{doc};
    run.start("Insert", path);
    CHECK(run.active());
    run.typed("Scale");
    run.typed("2");
    run.typed("Rotation=90");
    run.input(dn::Input::picked(P(10, 0, 0)));
    CHECK(!run.active());
    CHECK(doc.objects().size() == 2);
    bool pointOk = false, lineOk = false;
    for (const dn::Object& o : doc.objects()) {
        if (ON_Point::Cast(o.geometry.get())) pointOk = pointOf(doc, o.id).DistanceTo(P(10, 2)) < 1e-9;
        if (const auto* c = ON_Curve::Cast(o.geometry.get())) {
            const double len = c->PointAtStart().DistanceTo(c->PointAtEnd());
            lineOk = std::abs(len - 6) < 1e-9 && c->PointAtStart().DistanceTo(P(10, 0)) < 1e-9 &&
                     c->PointAtEnd().DistanceTo(P(10, 6)) < 1e-9;
        }
    }
    CHECK(pointOk);
    CHECK(lineOk);
    CHECK(doc.selected().size() == 2);
    CHECK(doc.undo());  // one step
    CHECK(doc.objects().empty());
    // Insert takes only .3dm.
    run.start("Insert", tempFile("round.stl"));
    CHECK(!run.active());
}

TEST(import_inch_file_into_millimeters)
{
    dn::initOpenNurbs();
    // 4: an inch file in a millimeter model: sizes times 25.4.
    dn::Document src;
    src.setUnits(ON::LengthUnitSystem::Inches);
    src.add(ON_Point(P(1, 2, 0)));
    const std::string path = tempFile("inches.3dm");
    CHECK(dn::write3dm(src, path));
    dn::Document doc;  // millimeters
    std::vector<dn::ObjectId> ids;
    std::string report;
    CHECK(dn::importFile(doc, path, ON_Xform::IdentityTransformation, ids, report));
    CHECK(ids.size() == 1);
    CHECK(pointOf(doc, ids[0]).DistanceTo(P(25.4, 50.8)) < 1e-9);
    CHECK(report.find("25.4") != std::string::npos);  // the command history says so
    CHECK(dn::unitScale(ON::LengthUnitSystem::Millimeters, ON::LengthUnitSystem::Millimeters) == 1);
    // Our own STL names its units: an inch STL comes in scaled too.
    dn::Document inch;
    inch.setUnits(ON::LengthUnitSystem::Inches);
    const auto m = inch.add(grid());
    const std::string stl = tempFile("inches.stl");
    CHECK(dn::exportFile(inch, {m}, stl, 1, report));
    ids.clear();
    CHECK(dn::importFile(doc, stl, ON_Xform::IdentityTransformation, ids, report));
    ON_BoundingBox box;
    if (!ids.empty()) box = doc.find(ids[0])->geometry->BoundingBox();
    CHECK(std::abs(box.m_max.x - 3 * 25.4) < 1e-3);
}

TEST(revert_to_saved_asks_once)
{
    dn::initOpenNurbs();
    // 5: after changes, RevertToSaved asks once and brings back the file as saved.
    dn::Document doc;
    doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    const std::string path = tempFile("revert.3dm");
    CHECK(dn::write3dm(doc, path));
    doc.add(ON_Point(P(9, 9)));
    doc.add(ON_Point(P(8, 8)));
    int asked = 0;
    std::string report;
    CHECK(!dn::revertToSaved(doc, path, [&] { return ++asked, false; }, report));  // "no": kept
    CHECK(asked == 1 && doc.objects().size() == 3);
    asked = 0;
    CHECK(dn::revertToSaved(doc, path, [&] { return ++asked, true; }, report));
    CHECK(asked == 1);
    CHECK(doc.objects().size() == 1);
    // Never saved: said so, nothing asked.
    asked = 0;
    CHECK(!dn::revertToSaved(doc, "", [&] { return ++asked, true; }, report));
    CHECK(asked == 0 && !report.empty());
}

TEST(export_all_without_selection)
{
    dn::initOpenNurbs();
    // 6: ExportAll writes everything shown, nothing selected.
    dn::Document doc;
    dn::CommandRunner run{doc};
    doc.add(grid());
    ON_Mesh second = grid();
    second.Translate(ON_3dVector(0, 0, 5));
    doc.add(second);
    ON_Mesh third = grid();
    third.Translate(ON_3dVector(0, 0, 10));
    const auto hidden = doc.add(third);
    doc.setState(hidden, true, false);
    CHECK(doc.selected().empty());
    CHECK(dn::shownObjects(doc).size() == 2);
    const std::string obj = tempFile("all.obj");
    std::error_code ec;
    std::filesystem::remove(obj, ec);
    std::string said;
    run.onMessage([&](const std::string& l) { said += l + "\n"; });
    run.start("-ExportAll", obj);
    CHECK(!run.active());
    if (!std::filesystem::exists(obj)) std::printf("%s", said.c_str());
    std::vector<std::pair<std::string, ON_Mesh>> parts;
    CHECK(dn::readObj(obj, parts));
    CHECK(parts.size() == 2);
}

TEST(close_all_stops_at_cancel)
{
    // 7: two windows with changes; the first is let go, the second's Cancel stops: the first closes, the second stays.
    bool closed[2] = {false, false};
    int asked = 0;
    const size_t n = dn::closeInTurn(
        2, [](size_t) { return true; },
        [&](size_t i) { return ++asked, i == 0 ? dn::SaveAnswer::Discard : dn::SaveAnswer::Cancel; },
        [](size_t) { return true; }, [&](size_t i) { closed[i] = true; });
    CHECK(n == 1);
    CHECK(closed[0] && !closed[1]);
    CHECK(asked == 2);
    // Windows without changes close without asking; a failed save stops.
    asked = 0;
    bool c2[3] = {};
    CHECK(dn::closeInTurn(3, [](size_t i) { return i == 1; }, [&](size_t) { return ++asked, dn::SaveAnswer::Save; },
                          [](size_t) { return false; }, [&](size_t i) { c2[i] = true; }) == 1);
    CHECK(c2[0] && !c2[1] && !c2[2] && asked == 1);
}
