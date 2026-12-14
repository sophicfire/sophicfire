// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 19: the solid / surface menu fixes and the transform / CPlane commands (docs/commands/solid_split_transform.md,
// section 5).
#include <cmath>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

#include "core/CommandRunner.h"
#include "core/SurfaceTools.h"
#include "core/TransformCPlane.h"
#include "core/Untrim.h"
#include "core/commands/AxisNudgeCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) <= tol; }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-9) { return a.DistanceTo(b) <= tol; }

std::string slurp(const std::string& rel)
{
    std::ifstream in(std::string(DNURBS_SOURCE_DIR) + "/" + rel);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

ON_3dPoint centreOf(const dn::Document& doc, dn::ObjectId id) { return dn::objectCentre(doc, id); }

// A window's worth of state for the commands that reach it: two viewports' construction planes, the gumball, MPlanes.
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    std::map<std::string, ON_Plane> planes{{"Top", ON_Plane::World_xy}, {"Front", ON_Plane::World_zx}};
    std::string active = "Top";
    dn::CommandContext::GumballState gumball;
    std::optional<std::pair<dn::ObjectId, ON_Plane>> mplane;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setCPlane(planes[active]);
        run.setCPlaneSetter(
            [this](const ON_Plane& p) {
                planes[active] = p;
                run.setCPlane(p);
            },
            [](int) { return false; });
        run.setTransformCPlaneHooks(
            [] { return std::vector<std::string>{"Top", "Front"}; },
            [this](const std::string& n) -> std::optional<ON_Plane> {
                auto it = planes.find(n.empty() ? active : n);
                if (it == planes.end()) return std::nullopt;
                return it->second;
            },
            [this] { return gumball; }, [this](const dn::CommandContext::GumballState& s) { gumball = s; },
            [this](const std::string& op, std::uint64_t id) -> std::string {
                if (op == "disable") return mplane ? (mplane.reset(), "let go") : "";
                const dn::Object* o = doc.find(op == "update" && mplane ? mplane->first : id);
                if (!o) return {};
                mplane = std::make_pair(o->id, dn::planeInFrame(planes[active], o->frame));
                return "attached";
            });
    }
    dn::ObjectId circle(const ON_3dPoint& c, double r) { return doc.add(ON_ArcCurve(ON_Circle(c, r))); }
};

}  // namespace

// 1-3: the menu items that used to make commands of their own wording.
TEST(solid_split_registry)
{
    const std::string commands = slurp("registry/commands.json");
    for (const char* gone : {"\"solid.edges\"", "\"solid.faces\"", "\"solid.extrude_planar_curve\"", "\"surface.detach_trim\"",
                             "\"surface.detach_border\"", "\"surface.detach_all\"", "\"transform.minimize\"",
                             "\"transform.unnamed\""})
        CHECK(commands.find(gone) == std::string::npos);
    const std::string layout = slurp("registry/layouts/default.json");
    CHECK(layout.find("\"menu.solid_solid_edit_tools_edges\"") != std::string::npos);
    CHECK(layout.find("\"menu.solid_solid_edit_tools_faces\"") != std::string::npos);
    CHECK(layout.find("\"menu.solid_extrude_planar_curve\"") != std::string::npos);
    const std::string actions = slurp("registry/actions.json");
    for (const char* a : {"\"surface.untrim.keep_trim_objects\"", "\"surface.untrim_border.keep_trim_objects\"",
                          "\"surface.untrim_all.keep_trim_objects\"", "\"surface.untrim_holes.keep_trim_objects\""})
        CHECK(actions.find(a) != std::string::npos);
    // The Transform menu's Copy and Mirror run Copy and Mirror.
    CHECK(layout.find("\"action\": \"transform.mirror\",\n     \"label\": \"Mirror\"") != std::string::npos);
    CHECK(layout.find("\"action\": \"transform.copy\",\n     \"label\": \"Copy\"") != std::string::npos);
    CHECK(layout.find("Сору") == std::string::npos);
}

// 4: Detach Border keeps the trim curves (UntrimBorder, KeepTrimObjects); a plain UntrimBorder afterwards does not.
TEST(solid_split_detach_border)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    // A square plate with a round hole: a single trimmed face.
    ON_Polyline sqp;
    for (auto q : {P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}) sqp.Append(q);
    ON_PolylineCurve sq(sqp);
    ON_ArcCurve hole(ON_Circle(ON_Plane(P(5, 5), ON_3dVector::ZAxis), 2));
    auto ps = dn::planarSurfaces({&sq, &hole}, ON_3dVector::ZAxis, 1e-3);
    CHECK(ps.breps.size() == 1);
    if (ps.breps.size() != 1) return;
    const auto id = doc.add(*ps.breps[0]);
    const int top = 0;
    const size_t before = doc.objects().size();
    run.start("UntrimAll", "KeepTrimObjects");
    CHECK(run.active() && run.prompt().pickFaces);
    bool shown = false;
    for (const auto& o : run.prompt().options) shown |= o.name == "KeepTrimObjects" && o.value == "Yes";
    CHECK(shown);
    run.input(dn::Input::pickedFace(id, top, P(1, 1, 0)));
    run.typed("");
    CHECK(!run.active());
    CHECK(doc.objects().size() >= before + 1);  // the hole's circle kept as a curve
    // Not remembered: UntrimAll alone starts with KeepTrimObjects=No.
    run.typed("UntrimAll");
    bool off = false;
    for (const auto& o : run.prompt().options) off |= o.name == "KeepTrimObjects" && o.value == "No";
    CHECK(off);
    run.input(dn::Input::escape());
}

// 5-6: Gumball's switch and alignment.
TEST(solid_split_gumball_command)
{
    Session s;
    s.run.start("Gumball", "Off");
    CHECK(!s.run.active() && !s.gumball.on);
    s.run.typed("Gumball");
    CHECK(s.run.active());
    s.run.typed("Enabled");
    CHECK(s.gumball.on);
    s.run.typed("Align");
    CHECK(s.gumball.align == 1);
    s.run.typed("Align=World");
    CHECK(s.gumball.align == 2);
    s.run.typed("");
    CHECK(!s.run.active());
    s.run.start("Gumball", "Toggle");
    CHECK(!s.gumball.on);
    s.run.start("Gumball", "Object");
    CHECK(s.gumball.align == 0);
}

// 7: ScaleByPlane ×2 along X and ×3 along Y in the Top plane: Z untouched.
TEST(solid_split_scale_by_plane)
{
    const ON_Xform xf = dn::scaleByPlaneXform(ON_Plane(P(1, 1, 0), ON_3dVector::ZAxis), 2, 3);
    CHECK(near(xf * P(2, 2, 5), P(3, 4, 5)));
    // In the Front plane (x, z): y untouched.
    const ON_Xform fr = dn::scaleByPlaneXform(ON_Plane::World_zx, 2, 3);  // World_zx: x along z, y along x
    CHECK(near(fr * P(1, 7, 1), P(3, 7, 2)));
    Session s;
    const auto id = s.circle(P(0, 0, 2), 1);
    s.doc.select(id);
    s.run.typed("ScaleByPlane");
    s.run.input(dn::Input::picked(P(0, 0, 0)));
    s.run.typed("2");
    s.run.typed("3");
    CHECK(!s.run.active());
    const ON_BoundingBox b = s.doc.find(id)->geometry->BoundingBox();
    CHECK(near(b.Diagonal().x, 4, 1e-6) && near(b.Diagonal().y, 6, 1e-6) && near(b.Center().z, 2, 1e-9));
    // Reference points, Enter for the same along Y; Undo is one step.
    s.run.typed("Undo");
    s.doc.select(id);
    s.run.typed("ScaleByPlane");
    s.run.input(dn::Input::picked(P(0, 0, 0)));
    s.run.input(dn::Input::picked(P(1, 0, 0)));
    s.run.input(dn::Input::picked(P(3, 0, 0)));
    s.run.input(dn::Input::enter());
    const ON_BoundingBox b2 = s.doc.find(id)->geometry->BoundingBox();
    CHECK(near(b2.Diagonal().x, 6, 1e-6) && near(b2.Diagonal().y, 6, 1e-6) && near(b2.Diagonal().z, 0, 1e-9));
}

// 8: ScalePositions ×2 about the origin: circles move apart, keep their size; Copy leaves the originals.
TEST(solid_split_scale_positions)
{
    CHECK(near(dn::scalePositionMove(P(2, 0, 0), P(0, 0, 0), 3) * P(2, 0, 0), P(6, 0, 0)));
    Session s;
    const auto a = s.circle(P(1, 0, 0), 0.5), b = s.circle(P(0, 2, 0), 0.25);
    s.doc.setSelection({a, b});
    s.run.typed("ScalePositions");
    s.run.input(dn::Input::picked(P(0, 0, 0)));
    s.run.typed("2");
    CHECK(!s.run.active());
    CHECK(near(centreOf(s.doc, a), P(2, 0, 0), 1e-9) && near(centreOf(s.doc, b), P(0, 4, 0), 1e-9));
    CHECK(near(s.doc.find(a)->geometry->BoundingBox().Diagonal().x, 1, 1e-6));  // same size
    const size_t n = s.doc.objects().size();
    s.doc.setSelection({a});
    s.run.typed("ScalePositions");
    s.run.typed("Copy");
    s.run.input(dn::Input::picked(P(0, 0, 0)));
    s.run.input(dn::Input::picked(P(1, 0, 0)));
    s.run.input(dn::Input::picked(P(3, 0, 0)));  // ×3
    CHECK(!s.run.active() && s.doc.objects().size() == n + 1);
    CHECK(near(centreOf(s.doc, a), P(2, 0, 0), 1e-9));
    CHECK(near(centreOf(s.doc, s.doc.objects().back().id), P(6, 0, 0), 1e-9));
}

// 9: NudgeCPlane moves the plane one step along its own axes.
TEST(solid_split_nudge_cplane)
{
    Session s;
    dn::nudgeSteps().distance = 2.5;
    s.run.start("NudgeCPlane", "Up");
    CHECK(near(s.planes["Top"].origin, P(0, 0, 2.5)));
    s.run.typed("NudgeCPlane");
    s.run.typed("Right");
    s.run.typed("Step=1");
    s.run.typed("Back");
    s.run.typed("");
    CHECK(!s.run.active() && near(s.planes["Top"].origin, P(2.5, -1, 2.5)));
    CHECK(near(dn::nudgedCPlane(ON_Plane::World_zx, 2, -1).origin, P(0, -1, 0)));  // World_zx's z is the world's +y
    dn::nudgeSteps().distance = 1;
}

// 10: RemapCPlane from Top to Front: a point at (1, 2, 3) on Top goes to Front's own (1, 2, 3).
TEST(solid_split_remap_cplane)
{
    const ON_Xform xf = dn::remapXform(ON_Plane::World_xy, ON_Plane::World_zx);
    const ON_3dPoint to = ON_Plane::World_zx.PointAt(1, 2, 3);
    CHECK(near(xf * P(1, 2, 3), to, 1e-9));
    Session s;
    s.planes["Front"] = ON_Plane(P(0, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis);  // x along x, y up, z towards -y
    const auto id = s.doc.add(ON_Point(P(1, 2, 0)));
    s.doc.select(id);
    s.run.typed("RemapCPlane");
    CHECK(s.run.active());
    bool listed = false;
    for (const auto& o : s.run.prompt().options) listed |= o.name == "Front";
    CHECK(listed);
    s.run.typed("Front");
    CHECK(!s.run.active());
    CHECK(near(ON_Point::Cast(s.doc.find(id)->geometry.get())->point, P(1, 0, 2), 1e-9));
    s.run.typed("RemapCPlane");
    s.run.typed("Nowhere");
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
}

// 11-12: AutoAlignCPlane's switches and the plane a selection gives.
TEST(solid_split_auto_align)
{
    Session s;
    bool called = false;
    dn::onAutoAlignCPlaneChanged() = [&] { called = true; };
    dn::autoAlignCPlane() = {};
    s.run.start("AutoAlignCPlane", "Enabled");
    CHECK(called && dn::autoAlignCPlane().enabled && !dn::autoAlignCPlane().sticky);
    s.run.typed("AutoAlignCPlane");
    s.run.typed("Sticky");
    s.run.typed("Enabled=No");
    s.run.typed("");
    CHECK(!dn::autoAlignCPlane().enabled && dn::autoAlignCPlane().sticky);
    dn::onAutoAlignCPlaneChanged() = nullptr;
    dn::autoAlignCPlane() = {};
    // A circle standing in the Front plane: z along -y or y, through its centre.
    ON_Circle front(ON_Plane(P(5, 3, 2), ON_3dVector::YAxis), 1);
    const auto id = s.doc.add(ON_ArcCurve(front));
    CHECK(!dn::autoAlignPlane(s.doc, ON_Plane::World_xy));  // nothing selected
    s.doc.select(id);
    const auto p = dn::autoAlignPlane(s.doc, ON_Plane::World_xy);
    CHECK(p && near(p->origin, P(5, 3, 2), 1e-9) && near(std::abs(p->zaxis.y), 1, 1e-9));
    // A line: no plane. Two objects: none.
    const auto line = s.doc.add(ON_LineCurve(P(0, 0, 0), P(1, 1, 1)));
    s.doc.setSelection({line});
    CHECK(!dn::autoAlignPlane(s.doc, ON_Plane::World_xy));
    s.doc.setSelection({id, line});
    CHECK(!dn::autoAlignPlane(s.doc, ON_Plane::World_xy));
}

// 13-14: MPlane: a plane kept in an object's frame follows it; Disable lets it go.
TEST(solid_split_mplane)
{
    // The sums: a plane written in a frame and put back gives the same plane; moved with the frame, it moves.
    const ON_Plane frame(P(1, 2, 3), ON_3dVector::YAxis, -ON_3dVector::XAxis);
    const ON_Plane cp(P(4, 0, 1), ON_3dVector::XAxis, ON_3dVector::ZAxis);
    CHECK(dn::samePlane(dn::planeFromFrame(dn::planeInFrame(cp, frame), frame), cp, 1e-9));
    ON_Plane moved = frame;
    moved.Transform(ON_Xform::TranslationTransformation(10, 0, 0));
    CHECK(near(dn::planeFromFrame(dn::planeInFrame(cp, frame), moved).origin, cp.origin + ON_3dVector(10, 0, 0), 1e-9));
    Session s;
    const auto id = s.circle(P(0, 0, 0), 1);
    s.doc.select(id);
    s.run.typed("MPlane");
    CHECK(!s.run.active() && s.mplane && s.mplane->first == id);
    // Moved 5 along x: the object's frame went with it, so the plane would too.
    s.run.typed("Move");
    s.run.input(dn::Input::picked(P(0, 0, 0)));
    s.run.input(dn::Input::picked(P(5, 0, 0)));
    const ON_Plane follows = dn::planeFromFrame(s.mplane->second, s.doc.find(id)->frame);
    CHECK(near(follows.origin, P(5, 0, 0), 1e-9));
    s.run.start("MPlane", "Disable");
    CHECK(!s.mplane);
    s.run.start("MPlane", "Update");  // nothing attached
    CHECK(!s.run.active() && s.said.find("No mobile construction plane") != std::string::npos);
}
