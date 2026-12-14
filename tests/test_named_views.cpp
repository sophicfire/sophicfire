// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// NamedView and NamedCPlane Import (docs/commands/named_views.md, section 5, the parts that need no viewport; the
// viewport's own side is in test_viewport.cpp).
#include <filesystem>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/NamedViews.h"
#include "testing.h"

namespace {

// A perspective view looking from `eye` at `target`, as a 3dm view.
ON_3dmView perspectiveView(const ON_3dPoint& eye, const ON_3dPoint& target)
{
    ON_3dmView v;
    v.m_vp.SetProjection(ON::perspective_view);
    v.m_vp.SetCameraLocation(eye);
    ON_3dVector dir = target - eye;
    dir.Unitize();
    v.m_vp.SetCameraDirection(dir);
    v.m_vp.SetCameraUp(ON_3dVector::ZAxis);
    v.m_vp.SetFrustum(-0.4, 0.4, -0.3, 0.3, 1, 1000);
    v.m_vp.SetTargetPoint(target);
    return v;
}

// A runner whose "active viewport" is a 3dm view (the window gives it from the viewport).
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    ON_3dmView current = perspectiveView(ON_3dPoint(100, -80, 60), ON_3dPoint::Origin);
    ON_3dmView restored;
    bool animated = false;
    int restores = 0;
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said = m; });
        run.setNamedViewHooks(
            [this](const std::string&, ON_3dmView& v, std::vector<unsigned char>& png) {
                v = current;
                png = {0x89, 'P', 'N', 'G', 1, 2, 3};
                return true;
            },
            [this](const ON_3dmView& v, bool animate) {
                restored = v;
                animated = animate;
                ++restores;
                return true;
            });
    }
};

bool sameCamera(const ON_3dmView& a, const ON_3dmView& b)
{
    return a.m_vp.CameraLocation().DistanceTo(b.m_vp.CameraLocation()) < 1e-9 &&
           (a.m_vp.CameraDirection() - b.m_vp.CameraDirection()).Length() < 1e-9 &&
           a.m_vp.IsPerspectiveProjection() == b.m_vp.IsPerspectiveProjection();
}

}  // namespace

TEST(named_view_save_restore_delete_rename_undo)
{
    Session s;
    const ON_3dmView a = s.current;
    // Row 1: saved as "A", the view moved, restored (animated unless Animate=No).
    s.run.typed("NamedView");
    s.run.typed("Save");
    s.run.typed("A");
    CHECK(s.doc.namedViews().size() == 1 && s.doc.namedViews()[0].name == "A" && !s.doc.namedViews()[0].thumbnail.empty());
    CHECK(s.doc.canUndo());  // saving is a model undo step
    s.current = perspectiveView(ON_3dPoint(-50, 30, 10), ON_3dPoint(5, 5, 0));
    s.run.start("NamedView", "Restore");
    CHECK(s.run.active() && s.run.prompt().options.size() == 2 && s.run.prompt().options[0].name == "Animate" &&
          s.run.prompt().options[0].value == "Yes" && s.run.prompt().options[1].name == "A");
    s.run.typed("A");
    CHECK(!s.run.active() && s.restores == 1 && s.animated && sameCamera(s.restored, a));
    s.run.start("NamedView", "Restore");
    s.run.typed("Animate");
    CHECK(s.run.prompt().options[0].value == "No");
    s.run.typed("a");  // any case
    CHECK(s.restores == 2 && !s.animated);
    // The default name, then the same name again: asked whether to replace.
    s.run.start("NamedView", "Save");
    s.run.typed("");
    CHECK(s.doc.namedViews().size() == 2 && s.doc.namedViews()[1].name == "View 01");
    s.run.start("NamedView", "Save");
    s.run.typed("A");
    CHECK(s.run.active() && s.run.prompt().text.find("Replace") != std::string::npos);
    s.run.typed("No");
    CHECK(s.run.active() && sameCamera(s.doc.namedViews()[0].view, a));  // asked for another name
    s.run.typed("A");
    s.run.typed("Yes");
    CHECK(!s.run.active() && s.doc.namedViews().size() == 2 && sameCamera(s.doc.namedViews()[0].view, s.current));
    // Rename, refusing a name in use; Delete; each undone.
    s.run.start("NamedView", "Rename");
    s.run.typed("View_01");
    s.run.typed("a");
    CHECK(s.run.active());  // "A" is taken
    s.run.typed("Garden");
    CHECK(!s.run.active() && s.doc.namedViews()[1].name == "Garden");
    s.run.start("NamedView", "Delete");
    s.run.typed("Garden");
    CHECK(s.doc.namedViews().size() == 1);
    CHECK(s.doc.undo() && s.doc.namedViews().size() == 2 && s.doc.namedViews()[1].name == "Garden");
    CHECK(s.doc.undo() && s.doc.namedViews()[1].name == "View 01");
    CHECK(s.doc.redo() && s.doc.namedViews()[1].name == "Garden");
    // Restoring changes no model: no undo step for it.
    const std::string before = s.doc.undoName();
    s.run.start("NamedView", "Restore A");
    CHECK(s.restores == 3 && s.doc.undoName() == before);
}

TEST(named_view_file_round_trip_and_rhino_table)
{
    // Row 2: in the file and back, with its picture.
    Session s;
    s.run.start("NamedView", "Save Front door");
    const auto dir = std::filesystem::temp_directory_path();
    const std::string file = (dir / "dnurbs_test_named_views.3dm").string();
    CHECK(dn::write3dm(s.doc, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file));
    CHECK(back.namedViews().size() == 1 && back.namedViews()[0].name == "Front door" &&
          sameCamera(back.namedViews()[0].view, s.current) && back.namedViews()[0].thumbnail == s.doc.namedViews()[0].thumbnail);
    std::filesystem::remove(file);

    // Row 3: a file written by another program (only the 3dm named view table, no pictures): names and cameras read.
    {
        ONX_Model model;
        model.m_properties.m_Application.m_application_name = L"another modeler";
        ON_3dmView p = perspectiveView(ON_3dPoint(10, 20, 30), ON_3dPoint(1, 2, 3));
        p.m_name = L"Bird's eye";
        p.m_vp.ChangeViewportId(ON_CreateId());
        model.m_settings.m_named_views.Append(p);
        ON_3dmView top;
        top.m_vp.SetProjection(ON::parallel_view);
        top.m_vp.SetCameraLocation(ON_3dPoint(5, 5, 100));
        top.m_vp.SetCameraDirection(-ON_3dVector::ZAxis);
        top.m_vp.SetCameraUp(ON_3dVector::YAxis);
        top.m_vp.SetFrustum(-20, 20, -15, 15, 1, 200);
        top.m_name = L"Plan";
        top.m_vp.ChangeViewportId(ON_CreateId());
        model.m_settings.m_named_views.Append(top);
        const std::string other = (dir / "dnurbs_test_named_views_other.3dm").string();
        CHECK(model.Write(other.c_str(), 0));
        dn::Document doc;
        CHECK(dn::read3dm(doc, other));
        CHECK(doc.namedViews().size() == 2 && doc.namedViews()[0].name == "Bird's eye" && doc.namedViews()[1].name == "Plan");
        if (doc.namedViews().size() == 2) {
            CHECK(sameCamera(doc.namedViews()[0].view, p) && doc.namedViews()[0].thumbnail.empty());
            CHECK(doc.namedViews()[1].view.m_vp.IsParallelProjection() && sameCamera(doc.namedViews()[1].view, top));
        }
        // Row 5 (Import): NamedCPlane Import reads another file's named CPlanes.
        ONX_Model withPlanes;
        ON_3dmConstructionPlane cp(ON_Plane(ON_3dPoint(1, 2, 3), ON_3dVector::ZAxis));
        cp.m_name = L"wall";
        withPlanes.m_settings.m_named_cplanes.Append(cp);
        const std::string planes = (dir / "dnurbs_test_named_cplanes_import.3dm").string();
        CHECK(withPlanes.Write(planes.c_str(), 0));
        Session t;
        t.doc.saveCPlane("wall", ON_xy_plane);
        t.run.start("NamedCPlane", "Import");
        t.run.typed(planes);
        CHECK(!t.run.active() && t.doc.namedCPlanes().size() == 1 && t.doc.namedCPlanes()[0].first == "wall" &&
              t.doc.namedCPlanes()[0].second.origin.DistanceTo(ON_3dPoint(1, 2, 3)) < 1e-9);
        CHECK(t.said.find("1 CPlane imported") != std::string::npos);
        std::filesystem::remove(other);
        std::filesystem::remove(planes);
    }
    // Base64 both ways.
    const std::vector<unsigned char> bytes = {0, 1, 2, 250, 251, 252, 253};
    CHECK(dn::fromBase64(dn::toBase64(bytes)) == bytes && dn::toBase64({'M', 'a'}) == "TWE=");
}
