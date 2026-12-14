// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card document_settings (docs/commands/document_settings.md): the file's settings as one undo step, the display mesh
// precision, and each setting kept in the 3dm where Rhino reads it.
#include <filesystem>
#include <memory>

#include "core/DocSettings.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
std::string tempFile(const char* name)
{
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_document_settings";
    std::filesystem::create_directories(dir);
    return (dir / name).string();
}

// The settings window's OK: one undo step.
void apply(dn::Document& d, const dn::DocSettings& s)
{
    d.beginUndo("DocumentProperties");
    d.changeSettings(s);
    d.endUndo();
}
}  // namespace

TEST(document_settings_tolerance_one_undo_step)
{
    // Row 2: absolute tolerance 0.01, then Undo: back to what it was in one step.
    dn::Document d;
    const double was = d.absoluteTolerance();
    dn::DocSettings s = d.settings();
    s.absoluteTolerance = 0.01;
    s.extras.angleTolerance = 2.5;
    s.notes = "a note";
    apply(d, s);
    CHECK(d.absoluteTolerance() == 0.01);
    CHECK(d.docExtras().angleTolerance == 2.5 && d.named().notes.text == "a note");
    CHECK(d.undoName() == "DocumentProperties");
    CHECK(d.undo());
    CHECK(d.absoluteTolerance() == was);
    CHECK(d.docExtras().angleTolerance == 1.0 && d.named().notes.text.empty());
    CHECK(!d.canUndo());
    CHECK(d.redo());
    CHECK(d.absoluteTolerance() == 0.01 && d.docExtras().angleTolerance == 2.5);
    // The same settings again: no step.
    apply(d, d.settings());
    CHECK(d.undoNames().size() == 1);
}

TEST(document_settings_coarse_mesh_coarser)
{
    // Row 3: Coarse gives a coarser display mesh than Smooth.
    ON_Sphere sp(ON_3dPoint::Origin, 10);
    auto b = std::shared_ptr<const ON_Geometry>(ON_BrepSphere(sp));
    dn::setDisplayPrecision({});
    const auto smooth = dn::cachedMesh(b);
    dn::DisplayPrecision coarse;
    coarse.style = dn::MeshPrecision::Coarse;
    dn::setDisplayPrecision(coarse);
    const auto rough = dn::cachedMesh(b);
    CHECK(smooth && rough && rough != smooth);
    CHECK(rough->vertices.size() * 2 < smooth->vertices.size());
    // Custom: a 2 unit longest cell side makes it finer than Smooth.
    dn::DisplayPrecision custom;
    custom.style = dn::MeshPrecision::Custom;
    custom.maxEdge = 0.2;  // Smooth has cells about 0.4 across here
    dn::setDisplayPrecision(custom);
    const auto fine = dn::cachedMesh(b);
    CHECK(fine->vertices.size() > smooth->vertices.size());
    dn::setDisplayPrecision({});
    CHECK(dn::cachedMesh(b)->vertices.size() == smooth->vertices.size());
}

TEST(document_settings_saved_in_3dm)
{
    // Rows 3 and 4: Coarse, the notes and the rest saved and read back; and where Rhino reads them in the file.
    dn::Document d;
    dn::DocSettings s = d.settings();
    s.absoluteTolerance = 0.01;
    s.notes = "文件备注：第一版";
    s.notesOnOpen = true;
    s.linetypeScale = 2.5;
    s.modelSpaceScaling = false;
    s.extras.angleTolerance = 0.5;
    s.extras.distanceDisplay = 1;
    s.extras.displayPrecision = 4;
    s.extras.mesh.style = dn::MeshPrecision::Coarse;
    s.extras.layoutSpaceScaling = false;
    s.extras.pageLinetypeScale = 0.5;
    s.extras.location = {true, 31.23, 121.47, 4, 100};
    apply(d, s);
    const std::string path = tempFile("settings.3dm");
    CHECK(dn::write3dm(d, path));

    dn::Document e;
    CHECK(dn::read3dm(e, path));
    const dn::DocSettings r = e.settings();
    CHECK(r.absoluteTolerance == 0.01 && r.notes == s.notes && r.notesOnOpen && r.linetypeScale == 2.5 && !r.modelSpaceScaling);
    CHECK(std::fabs(r.extras.angleTolerance - 0.5) < 1e-9);
    CHECK(r.extras.distanceDisplay == 1 && r.extras.displayPrecision == 4);
    CHECK(r.extras.mesh.style == dn::MeshPrecision::Coarse);
    CHECK(!r.extras.layoutSpaceScaling && r.extras.pageLinetypeScale == 0.5);
    CHECK(r.extras.location.set && std::fabs(r.extras.location.latitude - 31.23) < 1e-9 &&
          std::fabs(r.extras.location.longitude - 121.47) < 1e-9 && std::fabs(r.extras.location.elevation - 4) < 1e-9 &&
          std::fabs(r.extras.location.north - 100) < 1e-6);

    // Read the way any openNURBS reader (Rhino) does: the values sit in the file's own places.
    ONX_Model model;
    CHECK(model.Read(path.c_str()));
    CHECK(ON_String(model.m_properties.m_Notes.m_notes) == ON_String(s.notes.c_str()));
    CHECK(model.m_settings.m_ModelUnitsAndTolerances.m_absolute_tolerance == 0.01);
    CHECK(std::fabs(model.m_settings.m_ModelUnitsAndTolerances.m_angle_tolerance - 0.5 * ON_PI / 180) < 1e-12);
    CHECK(model.m_settings.RenderMeshStyle(ON_MeshParameters::MESH_STYLE::unset_mesh_style) ==
          ON_MeshParameters::MESH_STYLE::render_mesh_fast);
    CHECK(model.m_settings.m_linetype_display_scale == 2.5);
    CHECK(model.m_settings.m_earth_anchor_point.EarthLocationIsSet());

    // Custom mesh settings go to the custom slot and come back.
    dn::DocSettings c = e.settings();
    c.extras.mesh = {dn::MeshPrecision::Custom, 15, 0.2, 5, 0.1};
    apply(e, c);
    CHECK(dn::write3dm(e, path));
    dn::Document f;
    CHECK(dn::read3dm(f, path));
    const dn::DisplayPrecision& m = f.docExtras().mesh;
    CHECK(m.style == dn::MeshPrecision::Custom && std::fabs(m.maxAngle - 15) < 1e-9 && std::fabs(m.maxDeviation - 0.2) < 1e-12 &&
          std::fabs(m.maxEdge - 5) < 1e-12 && std::fabs(m.minEdge - 0.1) < 1e-12);

    // A file without these: the defaults (Smooth, no location).
    dn::Document blank;
    CHECK(dn::write3dm(blank, path));
    CHECK(dn::read3dm(f, path));
    CHECK(f.docExtras().mesh.style == dn::MeshPrecision::Smooth && !f.docExtras().location.set);
    CHECK(f.docExtras().angleTolerance > 0.99 && f.docExtras().angleTolerance < 1.01);
}

TEST(document_settings_distance_text)
{
    dn::DocExtras e;
    CHECK(dn::formatDistance(e, 1.23456) == "1.235");
    e.displayPrecision = 1;
    CHECK(dn::formatDistance(e, 1.26) == "1.3");
    e.distanceDisplay = 1;
    e.displayPrecision = 3;  // eighths
    CHECK(dn::formatDistance(e, 2.25) == "2 1/4");
    CHECK(dn::formatDistance(e, 3) == "3");
    e.distanceDisplay = 2;  // feet and inches
    CHECK(dn::formatDistance(e, 30.5) == "2'-6 1/2\"");
}
