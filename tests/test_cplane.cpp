// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// CPlane (docs/commands/cplane.md, section 5).
#include <cmath>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/commands/CPlaneCommand.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(const ON_3dVector& a, const ON_3dVector& b) { return (a - b).Length() < 1e-9; }
bool nearP(const ON_3dPoint& a, const ON_3dPoint& b) { return a.DistanceTo(b) < 1e-9; }

// A runner whose "active viewport" is this plane with its history (as the window gives it).
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    ON_Plane plane = ON_xy_plane;
    std::vector<ON_Plane> back, forward;
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said = m; });
        run.setCPlane(plane);
        run.setCPlaneSetter(
            [this](const ON_Plane& p) {
                back.push_back(plane);
                forward.clear();
                plane = p;
                run.setCPlane(p);
            },
            [this](int step) {
                auto& from = step < 0 ? back : forward;
                auto& to = step < 0 ? forward : back;
                if (from.empty()) return false;
                to.push_back(plane);
                plane = from.back();
                from.pop_back();
                run.setCPlane(plane);
                return true;
            });
    }
};
}  // namespace

TEST(cplane_origin_elevation_threepoint_rotate)
{
    Session s;
    // 1: a new origin, the directions kept.
    s.run.typed("CPlane");
    s.run.typed("10,5,0");
    CHECK(!s.run.active() && nearP(s.plane.origin, P(10, 5)) && near(s.plane.xaxis, ON_3dVector::XAxis));
    // 2: up 5.
    s.run.typed("CPlane");
    s.run.typed("Elevation");
    s.run.typed("5");
    CHECK(nearP(s.plane.origin, P(10, 5, 5)) && near(s.plane.zaxis, ON_3dVector::ZAxis));
    // A point typed now lies on the raised plane.
    // 3: three points: tilted 45 degrees.
    s.run.typed("CPlaneTop");  // points typed are in CPlane coordinates: from the world's again
    s.run.typed("CPlane");
    s.run.typed("3Point");
    for (const char* t : {"0,0,0", "10,0,0", "0,10,10"}) s.run.typed(t);
    const double c = std::cos(ON_PI / 4);
    CHECK(nearP(s.plane.origin, P(0, 0, 0)) && near(s.plane.xaxis, ON_3dVector::XAxis) && near(s.plane.yaxis, ON_3dVector(0, c, c)));
    // A circle drawn now lies on it.
    s.run.typed("Circle");
    s.run.typed("0,0,0");
    s.run.typed("5");
    if (!s.doc.objects().empty()) {
        ON_Plane cp;
        const auto* crv = ON_Curve::Cast(s.doc.objects().back().geometry.get());
        CHECK(crv && crv->IsPlanar(&cp, 1e-9) && std::abs(std::abs(cp.zaxis * s.plane.zaxis) - 1) < 1e-9);
    }
    // 4: back to Top, then turned 45 about z.
    s.run.typed("CPlaneTop");
    CHECK(nearP(s.plane.origin, P(0, 0)) && near(s.plane.zaxis, ON_3dVector::ZAxis));
    s.run.typed("CPlane");
    s.run.typed("Rotate");
    s.run.typed("45");
    CHECK(near(s.plane.xaxis, ON_3dVector(c, c, 0)));
}

TEST(cplane_object_surface_curve_world_history)
{
    Session s;
    // 5: a rectangle standing in the Front plane: the CPlane on it.
    ON_Polyline pl;
    for (const auto& p : {P(0, 0, 0), P(10, 0, 0), P(10, 0, 5), P(0, 0, 5), P(0, 0, 0)}) pl.Append(p);
    const auto rect = s.doc.add(ON_PolylineCurve(pl));
    s.run.typed("CPlane");
    s.run.typed("Object");
    s.run.input(dn::Input::pickedCurve(rect, P(5, 0, 0)));
    CHECK(!s.run.active() && std::abs(std::abs(s.plane.zaxis.y) - 1) < 1e-9 && std::abs(s.plane.origin.y) < 1e-9);
    // 6: on a sphere: z along the normal there.
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 10)));
    const auto sphere = s.doc.add(*ball);
    s.run.typed("CPlane");
    s.run.typed("Surface");
    const ON_3dPoint on = P(0, 0, 10) + ON_3dVector(6, 0, 0);  // near the top, then onto the sphere
    ON_3dVector n(on - ON_3dPoint::Origin);
    n.Unitize();
    s.run.input(dn::Input::pickedFace(sphere, 0, ON_3dPoint::Origin + n * 10));
    CHECK(!s.run.active() && (s.plane.zaxis - n).Length() < 1e-4 && s.plane.origin.DistanceTo(ON_3dPoint::Origin + n * 10) < 1e-4);
    // 7: across a line: z along it.
    const auto line = s.doc.add(ON_LineCurve(P(0, 0), P(0, 20)));
    s.run.typed("CPlane");
    s.run.typed("Curve");
    s.run.input(dn::Input::pickedCurve(line, P(0, 8)));
    CHECK(!s.run.active() && near(s.plane.zaxis, ON_3dVector::YAxis) && nearP(s.plane.origin, P(0, 8)));
    // 8: World Front, and from a button's args ("World Top").
    s.run.typed("CPlane");
    s.run.typed("World");
    s.run.typed("Front");
    CHECK(near(s.plane.zaxis, -ON_3dVector::YAxis) && near(s.plane.yaxis, ON_3dVector::ZAxis));
    s.run.start("CPlane", "World Top");
    CHECK(near(s.plane.zaxis, ON_3dVector::ZAxis));
    // 9: back and forward.
    s.run.typed("UndoCPlaneChange");
    CHECK(near(s.plane.zaxis, -ON_3dVector::YAxis));
    s.run.typed("RedoCPlaneChange");
    CHECK(near(s.plane.zaxis, ON_3dVector::ZAxis));
    s.run.typed("CPlane");
    s.run.typed("Undo");
    CHECK(near(s.plane.zaxis, -ON_3dVector::YAxis));
    // 11: the model's undo leaves the CPlane alone (CPlane is no undo step: Undo takes back the line drawn instead).
    s.run.typed("Line");
    s.run.typed("0,0,0");
    s.run.typed("5,0,0");
    const ON_Plane before = s.plane;
    const size_t objects = s.doc.objects().size();
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == objects - 1 && nearP(s.plane.origin, before.origin) && near(s.plane.zaxis, before.zaxis));
}

TEST(cplane_axes_vertical)
{
    Session s;
    // ZAxis: z up a slope.
    s.run.typed("CPlane");
    s.run.typed("ZAxis");
    s.run.typed("0,0,0");
    s.run.typed("0,10,10");
    const double c = std::cos(ON_PI / 4);
    CHECK(near(s.plane.zaxis, ON_3dVector(0, c, c)) && near(s.plane.xaxis, ON_3dVector::XAxis));
    // XAxis from Top: x along (1,1,0), z kept up.
    s.run.typed("CPlaneTop");
    s.run.typed("CPlane");
    s.run.typed("XAxis");
    s.run.typed("0,0,0");
    s.run.typed("10,10,0");
    CHECK(near(s.plane.xaxis, ON_3dVector(c, c, 0)) && near(s.plane.zaxis, ON_3dVector::ZAxis));
    // Vertical: standing up along the direction picked.
    s.run.typed("CPlaneTop");
    s.run.typed("CPlane");
    s.run.typed("Vertical");
    s.run.typed("0,0,0");
    s.run.typed("10,0,0");
    CHECK(near(s.plane.xaxis, ON_3dVector::XAxis) && near(s.plane.yaxis, ON_3dVector::ZAxis));
}

#include <cstdlib>
#include <filesystem>

#include "core/File3dm.h"

TEST(cplane_named_save_restore)
{
    // Saved by name, restored after other changes; kept in the file.
    Session s;
    s.run.typed("CPlane");
    s.run.typed("3Point");
    for (const char* t : {"0,0,0", "10,0,0", "0,10,10"}) s.run.typed(t);
    const ON_Plane tilted = s.plane;
    s.run.typed("NamedCPlane");
    s.run.typed("Save");
    s.run.typed("roof slope");
    CHECK(s.doc.namedCPlanes().size() == 1 && s.doc.namedCPlanes()[0].first == "roof slope");
    // The button's own way in: args straight to Save; an empty name takes the next free one.
    s.run.start("NamedCPlane", "Save");
    s.run.typed("");
    CHECK(s.doc.namedCPlanes().size() == 2 && s.doc.namedCPlanes()[1].first == "CPlane 01");
    s.run.typed("CPlaneFront");
    s.run.typed("CPlane");
    s.run.typed("20,0,5");
    // Restore: the names offered (spaces as underscores), one chosen.
    s.run.start("NamedCPlane", "Restore");
    CHECK(s.run.active() && s.run.prompt().options.size() == 3 && s.run.prompt().options[0].name == "Default" &&
          s.run.prompt().options[1].name == "roof_slope");
    s.run.typed("roof_slope");
    CHECK(!s.run.active() && nearP(s.plane.origin, tilted.origin) && near(s.plane.zaxis, tilted.zaxis));
    // Delete.
    s.run.start("NamedCPlane", "Delete");
    s.run.typed("CPlane_01");
    CHECK(s.doc.namedCPlanes().size() == 1);
    // In the file and back.
    const char* keep = std::getenv("DNURBS_NCP_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_named_cplane.3dm").string();
    CHECK(dn::write3dm(s.doc, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file));
    CHECK(back.namedCPlanes().size() == 1 && back.namedCPlanes()[0].first == "roof slope" &&
          near(back.namedCPlanes()[0].second.zaxis, tilted.zaxis));
    if (!keep) std::filesystem::remove(file);
    // Nothing saved: Restore goes back to the view's own CPlane (the window's "resetcplane").
    Session t;
    std::string asked;
    t.run.setViewActions([&](const std::string& op, double) {
        asked = op;
        return true;
    });
    t.run.start("NamedCPlane", "Restore");
    CHECK(!t.run.active() && asked == "resetcplane" && t.said.find("back to this view's own CPlane") != std::string::npos);
    // Default chosen from the list does the same.
    asked.clear();
    t.doc.saveCPlane("a", ON_xy_plane);
    t.run.start("NamedCPlane", "Restore");
    t.run.typed("Default");
    CHECK(!t.run.active() && asked == "resetcplane");
}
