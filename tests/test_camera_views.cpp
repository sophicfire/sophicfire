// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Cameras (docs/commands/camera_views.md, section 5, the parts that need no viewport: what the commands ask the window
// for, and the viewports' lens, two-point perspective and lock kept in the file; the viewport's own side is in
// test_viewport.cpp).
#include <filesystem>
#include <string>
#include <vector>

#include "core/CameraMath.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {

// A runner with a pretend active viewport: the ops asked for are written down, the camera answered from `cam`.
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandContext::CameraInfo cam;
    std::vector<std::pair<std::string, double>> ops;
    bool switchOn = false;
    std::string said;
    Session()
    {
        cam.perspective = true;
        cam.eye = ON_3dPoint(100, -80, 60);
        cam.target = ON_3dPoint::Origin;
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setCameraInfo([this] { return std::optional<dn::CommandContext::CameraInfo>(cam); });
        run.setViewActions([this](const std::string& op, double v) {
            if (v == -2) return switchOn;  // a switch asked what it is now
            ops.emplace_back(op, v);
            if (op == "showcamera" || op == "twopoint" || op == "linkviews" || op == "lockviewport") switchOn = v == -1 ? !switchOn : v != 0;
            return true;
        });
    }
    bool asked(const std::string& op, double v) const
    {
        for (const auto& o : ops)
            if (o.first == op && std::abs(o.second - v) < 1e-9) return true;
        return false;
    }
    bool askedPrefix(const std::string& prefix) const
    {
        for (const auto& o : ops)
            if (o.first.rfind(prefix, 0) == 0) return true;
        return false;
    }
};

ON_3dmView perspectiveView(const ON_3dPoint& eye, const ON_3dPoint& target, double lens)
{
    ON_3dmView v;
    v.m_vp.SetProjection(ON::perspective_view);
    v.m_vp.SetCameraLocation(eye);
    ON_3dVector dir = target - eye;
    dir.Unitize();
    v.m_vp.SetCameraDirection(dir);
    v.m_vp.SetCameraUp(ON_3dVector::ZAxis);
    // Half the shorter side over the near distance is 12 / lens.
    v.m_vp.SetFrustum(-1.5 * 12 / lens, 1.5 * 12 / lens, -12 / lens, 12 / lens, 1, 1000);
    v.m_vp.SetTargetPoint(target);
    return v;
}

}  // namespace

TEST(camera_lens_angle_tilt_commands)
{
    Session s;
    // Row 1: LensLength 24 and 100; Setlenslength the same.
    s.run.start("LensLength");
    CHECK(s.run.active() && s.run.promptLine().find("50") != std::string::npos);
    s.run.typed("24");
    CHECK(!s.run.active() && s.asked("lens", 24));
    s.run.start("Setlenslength", "100");
    CHECK(s.asked("lens", 100));
    // A parallel view: refused.
    s.cam.perspective = false;
    s.ops.clear();
    s.said.clear();
    s.run.start("LensLength", "35");
    CHECK(s.ops.empty() && s.said.find("Perspective") != std::string::npos);
    s.cam.perspective = true;
    // PerspectiveAngle: the angle across the corners, as a lens.
    s.run.start("PerspectiveAngle");
    s.run.typed("60");
    CHECK(s.asked("lens", dn::lensForViewAngle(60)));
    CHECK(std::abs(dn::viewAngleForLens(dn::lensForViewAngle(60)) - 60) < 1e-9);
    CHECK(std::abs(dn::viewAngleForLens(50) - 46.79) < 0.01);
    // TiltView: added to the tilt there is; Reset levels it.
    s.cam.roll = 10;
    s.run.start("TiltView", "15");
    CHECK(s.asked("roll", 25));
    s.run.start("TiltView");
    s.run.typed("Reset");
    CHECK(s.asked("roll", 0));
    // DollyZoom typed: the lens with the camera moved.
    s.run.start("DollyZoom", "85");
    CHECK(s.asked("dollylens", 85));
    // ZoomLens waits for a drag in the view; Esc gives it up.
    s.run.start("ZoomLens");
    CHECK(s.run.active() && s.askedPrefix("tool:zoomlens"));
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.askedPrefix("tool:none"));
    // Locked: the lens is not changed.
    s.cam.locked = true;
    s.ops.clear();
    s.said.clear();
    s.run.start("LensLength", "70");
    CHECK(s.ops.empty() && s.said.find("locked") != std::string::npos);
}

TEST(camera_place_target_switches_and_running)
{
    Session s;
    // Row 2: PlaceCameraAndTarget: the camera, then the target.
    s.run.start("PlaceCameraAndTarget");
    s.run.input(dn::Input::picked(ON_3dPoint(10, -50, 20)));
    CHECK(s.run.active());
    s.run.input(dn::Input::picked(ON_3dPoint(0, 0, 5)));
    CHECK(!s.run.active() && s.askedPrefix("placecamera:10,-50,20,0,0,5"));
    s.run.start("PlaceTarget");
    s.run.input(dn::Input::picked(ON_3dPoint(1, 2, 3)));
    CHECK(s.askedPrefix("placetarget:1,2,3"));
    // MoveTargetToObjects: the middle of the selection's box.
    ON_LineCurve line(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 20, 30));
    const dn::ObjectId id = s.doc.add(line);
    s.doc.setSelection({id});
    s.run.start("MoveTargetToObjects");
    CHECK(s.askedPrefix("placetarget:5,10,15"));
    // OrientCameraToSrf: from along the surface's normal at the point, as far away as the camera was.
    ON_PlaneSurface plane(ON_xy_plane);
    plane.SetExtents(0, ON_Interval(-10, 10));
    plane.SetExtents(1, ON_Interval(-10, 10));
    ON_Brep brep;
    ON_Surface* srf = plane.Duplicate();
    brep.Create(srf);
    const dn::ObjectId sid = s.doc.add(brep);
    s.ops.clear();
    s.run.start("OrientCameraToSrf");
    s.run.input(dn::Input::pickedFace(sid, 0, ON_3dPoint(2, 3, 0)));
    const double d = ON_3dPoint(100, -80, 60).DistanceTo(ON_3dPoint::Origin);
    bool along = false;
    for (const auto& o : s.ops)
        if (o.first.rfind("placecamera:", 0) == 0) {
            double v[6] = {};
            std::sscanf(o.first.c_str() + 12, "%lf,%lf,%lf,%lf,%lf,%lf", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]);
            along = std::abs(v[0] - 2) < 1e-6 && std::abs(v[1] - 3) < 1e-6 && std::abs(std::abs(v[2]) - d) < 1e-6 && std::abs(v[3] - 2) < 1e-6;
        }
    CHECK(along);
    // Switches: Camera and LockViewport at once; Set2-PointPerspective and LinkedViewports ask On / Off / Toggle.
    s.run.start("Camera");
    CHECK(s.asked("showcamera", -1) && s.said.find("Camera display on.") != std::string::npos);
    s.run.start("Set2-PointPerspective");
    CHECK(s.run.active());
    s.run.typed("Off");
    CHECK(s.asked("twopoint", 0) && s.said.find("Two-point perspective off.") != std::string::npos);
    s.run.start("LinkedViewports", "On");
    CHECK(s.asked("linkviews", 1));
    s.run.start("Togglelinkedviews");
    CHECK(s.asked("linkviews", -1));
    s.run.start("LockViewport");
    CHECK(s.asked("lockviewport", -1));
    s.run.start("SynchronizeViews");
    CHECK(s.asked("synchronize", 0));
    // Turntable and WalkAbout run until Esc.
    s.run.start("Turntable");
    CHECK(s.run.active() && s.asked("turntable:start", 0));
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.asked("turntable:stop", 0));
    s.run.start("WalkAbout");
    CHECK(s.run.active() && s.asked("walk:start", 0));
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.asked("walk:stop", 0));
}

TEST(camera_viewport_views_in_the_file)
{
    // Row 6: a 35 mm two-point view, locked, saved with the viewports and read back.
    dn::Document doc;
    std::vector<ON_3dmView> views(4);
    for (size_t i = 0; i < 4; ++i) views[i].m_vp = ON_Viewport::DefaultTopViewYUp;
    ON_3dmView p = perspectiveView(ON_3dPoint(100, -80, 60), ON_3dPoint(0, 0, 20), 35);
    p.m_vp.SetCameraDirection(ON_3dVector(-100, 80, 0).UnitVector());
    p.m_vp.SetFrustum(-12.0 / 35, 12.0 / 35, -0.3 * 12 / 35, 1.0 * 12 / 35, 1, 1000);  // two-point: the lens across
    p.m_vp.SetCameraUpLock(true);
    p.m_vp.SetFrustumLeftRightSymmetry(true);
    p.m_vp.SetFrustumTopBottomSymmetry(false);
    p.m_bLockedProjection = true;
    views[1] = p;
    doc.setViewportViews(views);
    const auto dir = std::filesystem::temp_directory_path();
    const std::string file = (dir / "dnurbs_test_camera_views.3dm").string();
    std::string error;
    CHECK(dn::write3dm(doc, file, &error));
    dn::Document back;
    CHECK(dn::read3dm(back, file, &error));
    CHECK(back.viewportViews().size() == 4);
    if (back.viewportViews().size() == 4) {
        const ON_3dmView& v = back.viewportViews()[1];
        double lens = 0;
        CHECK(v.m_vp.GetCamera35mmLensLength(&lens) && std::abs(lens - 35) < 1e-6);
        CHECK(v.m_vp.IsTwoPointPerspectiveProjection());
        CHECK(v.m_bLockedProjection);
        CHECK(v.m_vp.ViewportId() == back.viewportIds()[1]);
    }
    std::filesystem::remove(file);
    // Nothing of their own (50 mm, not locked) and no clipping plane: no viewports written, as before.
    dn::Document plain;
    std::vector<ON_3dmView> standard(4);
    for (size_t i = 0; i < 4; ++i) standard[i].m_vp = ON_Viewport::DefaultTopViewYUp;
    standard[1] = perspectiveView(ON_3dPoint(100, -80, 60), ON_3dPoint::Origin, 50);
    plain.setViewportViews(standard);
    CHECK(dn::write3dm(plain, file, &error));
    ONX_Model model;
    CHECK(model.Read(file.c_str()));
    CHECK(model.m_settings.m_views.Count() == 0);
    std::filesystem::remove(file);
}
