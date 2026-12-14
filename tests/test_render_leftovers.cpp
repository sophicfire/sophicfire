// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 20, render_leftovers card (docs/commands/render_leftovers.md, section 5): ShowSafeFrame (toggle, size, aspect,
// undo, kept in the 3dm, the frame's rectangle) and RenderMeshProperties (an object's own display mesh: coarser or finer
// than the file's, undo, kept in the 3dm, meshes left alone). The overlay and the capture are checked in the running
// program.
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/DocSettings.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
namespace fs = std::filesystem;

fs::path scratchFile(const char* name)
{
    const fs::path dir = fs::temp_directory_path() / "dnurbs_render_leftovers";
    std::error_code ec;
    fs::create_directories(dir, ec);
    fs::remove(dir / name, ec);
    return dir / name;
}

bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) <= tol; }

// A sphere of radius 10 as a polysurface (curved all over, so the mesh density shows).
ON_Brep* sphere()
{
    ON_Sphere s(ON_3dPoint::Origin, 10);
    return ON_BrepSphere(s);
}

size_t facesOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    const auto m = o ? dn::objectDisplayMesh(*o) : nullptr;
    return m ? m->faces.size() : 0;
}

}  // namespace

TEST(render_leftovers_safe_frame_rect)
{
    // A wide view, a square frame: as tall as the view, in its middle.
    dn::FrameRect r = dn::safeFrameRect(800, 400, 1024, 1024);
    CHECK(near(r.width, 400) && near(r.height, 400) && near(r.x, 200) && near(r.y, 0));
    // A tall view, a 16:9 frame: as wide as the view.
    r = dn::safeFrameRect(400, 800, 1920, 1080);
    CHECK(near(r.width, 400) && near(r.height, 225) && near(r.x, 0) && near(r.y, (800 - 225) / 2.0));
    // Nothing to frame.
    r = dn::safeFrameRect(0, 400, 10, 10);
    CHECK(r.width == 0 && r.height == 0);
    CHECK(near(dn::parseAspect("16:9"), 16.0 / 9) && near(dn::parseAspect("4x3"), 4.0 / 3) && near(dn::parseAspect("1.5"), 1.5));
    CHECK(dn::parseAspect("wide") == 0 && dn::parseAspect("0:9") == 0 && dn::parseAspect("16:") == 0);
}

// Rows 1 to 3: toggled, sized, one undo step, kept in the file.
TEST(render_leftovers_show_safe_frame)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    CHECK(!doc.docExtras().safeFrame.on);
    run.start("ShowSafeFrame");
    CHECK(!run.active());
    CHECK(doc.docExtras().safeFrame.on && doc.docExtras().safeFrame.width == 1024 && doc.docExtras().safeFrame.height == 1024);
    run.start("ShowSafeFrame");
    CHECK(!doc.docExtras().safeFrame.on);
    // A size given shows it; Aspect sets the height from the width.
    run.start("ShowSafeFrame", "Width=1920 Aspect=16:9");
    CHECK(doc.docExtras().safeFrame.on && doc.docExtras().safeFrame.width == 1920 && doc.docExtras().safeFrame.height == 1080);
    CHECK(doc.undo());
    CHECK(!doc.docExtras().safeFrame.on && doc.docExtras().safeFrame.width == 1024);
    CHECK(doc.redo());
    CHECK(doc.docExtras().safeFrame.height == 1080);
    run.start("ShowSafeFrame", "Off PerspectiveOnly=Yes");
    CHECK(!doc.docExtras().safeFrame.on && doc.docExtras().safeFrame.perspectiveOnly);
    run.start("ShowSafeFrame", "On Height=900");
    CHECK(doc.docExtras().safeFrame.on && doc.docExtras().safeFrame.height == 900);
    // A bad value changes nothing.
    run.start("ShowSafeFrame", "Width=0");
    CHECK(doc.docExtras().safeFrame.width == 1920);
    run.start("ShowSafeFrame", "Aspect=wide");
    CHECK(doc.docExtras().safeFrame.height == 900);

    const fs::path file = scratchFile("safe_frame.3dm");
    CHECK(dn::write3dm(doc, file.string()));
    dn::Document back;
    CHECK(dn::read3dm(back, file.string()));
    const dn::SafeFrame& f = back.docExtras().safeFrame;
    CHECK(f.on && f.perspectiveOnly && f.width == 1920 && f.height == 900);
    // A file that never had one: off, 1024 x 1024.
    dn::Document plain;
    const fs::path plainFile = scratchFile("no_safe_frame.3dm");
    CHECK(dn::write3dm(plain, plainFile.string()));
    dn::Document plainBack;
    CHECK(dn::read3dm(plainBack, plainFile.string()));
    CHECK(plainBack.docExtras().safeFrame == dn::SafeFrame{});
}

// Rows 5 and 6: one object coarser, another finer, the rest as the file; undo; kept in the file.
TEST(render_leftovers_render_mesh_properties)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::unique_ptr<ON_Brep> s(sphere());
    const dn::ObjectId a = doc.add(*s), b = doc.add(*s), c = doc.add(*s);
    const size_t asFile = facesOf(doc, a);
    CHECK(asFile > 0 && facesOf(doc, b) == asFile && facesOf(doc, c) == asFile);

    doc.setSelection({a});
    run.start("RenderMeshProperties", "Mesh=Coarse");
    CHECK(!run.active());
    CHECK(doc.find(a)->meshPrecision && doc.find(a)->meshPrecision->style == dn::MeshPrecision::Coarse);
    CHECK(facesOf(doc, a) < asFile);
    CHECK(facesOf(doc, b) == asFile && !doc.find(b)->meshPrecision);

    // Interactive: a number makes it Custom; Enter applies.
    doc.setSelection({b});
    run.start("RenderMeshProperties");
    CHECK(run.active());
    run.input(dn::Input::typed("MaxAngle=2"));
    CHECK(run.active() && run.promptLine().find("Mesh=Custom") != std::string::npos);
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(doc.find(b)->meshPrecision && doc.find(b)->meshPrecision->style == dn::MeshPrecision::Custom &&
          near(doc.find(b)->meshPrecision->maxAngle, 2));
    CHECK(facesOf(doc, b) > asFile);

    // Undo: back to the file's.
    CHECK(doc.undo());
    CHECK(!doc.find(b)->meshPrecision && facesOf(doc, b) == asFile);
    CHECK(doc.redo());
    CHECK(doc.find(b)->meshPrecision);

    // Saved and read back: the same settings, so the same meshes.
    const size_t coarse = facesOf(doc, a), fine = facesOf(doc, b);
    const fs::path file = scratchFile("render_mesh.3dm");
    CHECK(dn::write3dm(doc, file.string()));
    dn::Document back;
    CHECK(dn::read3dm(back, file.string()));
    CHECK(back.objects().size() == 3);
    int coarseN = 0, customN = 0, fileN = 0;
    for (const dn::Object& o : back.objects()) {
        if (!o.meshPrecision) {
            ++fileN;
        } else if (o.meshPrecision->style == dn::MeshPrecision::Coarse) {
            ++coarseN;
            CHECK(facesOf(back, o.id) == coarse);
        } else if (o.meshPrecision->style == dn::MeshPrecision::Custom) {
            ++customN;
            CHECK(near(o.meshPrecision->maxAngle, 2, 1e-6) && facesOf(back, o.id) == fine);
        }
    }
    CHECK(coarseN == 1 && customN == 1 && fileN == 1);

    // UseDocument takes it back to the file's.
    doc.setSelection({a});
    run.start("RenderMeshProperties", "UseDocument");
    CHECK(!doc.find(a)->meshPrecision && facesOf(doc, a) == asFile);
    // A bad option changes nothing.
    doc.setSelection({c});
    run.start("RenderMeshProperties", "MaxAngle=200");
    CHECK(!run.active() && !doc.find(c)->meshPrecision);
}

// A mesh object keeps its own faces: the setting is not put on it.
TEST(render_leftovers_render_mesh_properties_skips_meshes)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    ON_Mesh m;
    m.m_V.Append(ON_3fPoint(0, 0, 0));
    m.m_V.Append(ON_3fPoint(1, 0, 0));
    m.m_V.Append(ON_3fPoint(1, 1, 0));
    ON_MeshFace& f = m.m_F.AppendNew();
    f.vi[0] = 0, f.vi[1] = 1, f.vi[2] = 2, f.vi[3] = 2;
    const dn::ObjectId id = doc.add(m);
    CHECK(id != 0);
    doc.setSelection({id});
    run.start("RenderMeshProperties", "Coarse");
    CHECK(!run.active() && !doc.find(id)->meshPrecision);
}
