// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Clipping drawings (docs/commands/clipping_drawings.md, section 5).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "core/ClippingDrawing.h"
#include "core/ClippingPlane.h"
#include "core/ClippingSection.h"
#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/Hatch.h"
#include "core/LayerNames.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::string tempPath(const char* name)
{
    const char* dir = std::getenv("TMPDIR");
    return std::string(dir ? dir : "/tmp") + "/" + name;
}

std::string slurp(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

int countOf(const std::string& text, const std::string& what)
{
    int n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) ++n;
    return n;
}

struct DSession {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    dn::ObjectId frontLeft = 0, frontRight = 0, lintel = 0, back = 0, left = 0, right = 0;
    DSession()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setActiveViewport([] { return 1; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId box(const ON_3dPoint& lo, const ON_3dPoint& hi)
    {
        ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                           P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        return doc.add(*b);
    }
    // A room 4000 x 3000, walls 200 thick and 2700 high; a door 900 wide and 2100 high in the front wall (y = 0..200).
    void room()
    {
        frontLeft = box(P(0, 0, 0), P(1500, 200, 2700));
        frontRight = box(P(2400, 0, 0), P(4000, 200, 2700));
        lintel = box(P(1500, 0, 2100), P(2400, 200, 2700));
        back = box(P(0, 2800, 0), P(4000, 3000, 2700));
        left = box(P(0, 200, 0), P(200, 2800, 2700));
        right = box(P(3800, 200, 0), P(4000, 2800, 2700));
    }
    // A clipping plane: its own x and y axes given (the drawing's x and y); its normal x × y is the side cut away.
    dn::ObjectId plane(const ON_3dPoint& origin, const ON_3dVector& x, const ON_3dVector& y, const char* name = nullptr)
    {
        ON_Plane p(origin, x, y);
        p.UpdateEquation();
        const dn::ObjectId id = doc.add(dn::makeClippingPlane(p, -500, 4500, -500, 3200, doc.viewportIds()));
        if (name) doc.setObjectName(id, name);
        return id;
    }
    // The front plane: through the front wall (y = 100), looking into the room (cuts away y < 100).
    dn::ObjectId frontPlane(const char* name = nullptr) { return plane(P(0, 100, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis, name); }
    // The side plane: through the door (x = 1950), cutting away x > 1950, looking at the left part; drawing x = world y.
    dn::ObjectId sidePlane() { return plane(P(1950, 0, 0), ON_3dVector::YAxis, ON_3dVector::ZAxis); }
    std::vector<const dn::Object*> role(const dn::ClippingDrawingInfo& d, const char* r) const
    {
        std::vector<const dn::Object*> out;
        for (dn::ObjectId id : d.members) {
            const dn::Object* o = doc.find(id);
            for (const auto& [k, v] : o->userStrings)
                if (k == dn::kDrawingRoleKey && v == r) out.push_back(o);
        }
        return out;
    }
};

ON_BoundingBox boxOf(const std::vector<const dn::Object*>& objs)
{
    ON_BoundingBox b;
    for (const auto* o : objs) o->geometry->GetBoundingBox(b, true);
    return b;
}

}  // namespace

// The options as kept on the drawing.
TEST(clipping_drawings_options_text)
{
    dn::ClippingDrawingOptions o;
    CHECK(dn::clippingDrawingOptionsFromText(dn::clippingDrawingOptionsText(o)) == o);
    o.projected = false, o.depth = 1234.5, o.fill = false, o.place = dn::DrawingPlace::InPlace, o.sectionWeight = 0.7, o.projectedWeight = 0.13;
    CHECK(dn::clippingDrawingOptionsFromText(dn::clippingDrawingOptionsText(o)) == o);
    // Defaults (decisions 2 and 3): Flat, Projected, unlimited depth, filled, 0.5 / 0.18 mm.
    const dn::ClippingDrawingOptions d;
    CHECK(d.place == dn::DrawingPlace::Flat && d.projected && d.depth == 0 && d.fill && d.sectionWeight == 0.5 && d.projectedWeight == 0.18);
}

// 1: the room with a door, a vertical plane through the door wall: flat on XY, one group: closed thick section lines,
// the door a gap between them, the back wall seen through the door (thin), the cut walls filled.
TEST(clipping_drawings_1_room_with_door)
{
    DSession s;
    s.room();
    const dn::ObjectId plane = s.frontPlane("Section A");
    s.doc.setSelection({plane});
    s.type({"ClippingDrawings"});
    CHECK(s.run.prompt().options.size() == 6);
    CHECK(s.run.prompt().options[0].value == "Yes" && s.run.prompt().options[1].value == "Unlimited");
    CHECK(s.run.prompt().options[3].value == "Flat");
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::picked(P(10000, 0, 0)));
    const auto all = dn::clippingDrawings(s.doc);
    CHECK(all.size() == 1);
    if (all.empty()) return;
    const auto& d = all[0];
    // Its layer and group.
    CHECK(dn::layerFullName(s.doc, d.layer) == "ClippingDrawings::Section A");
    int group = -1;
    bool oneGroup = true;
    for (dn::ObjectId id : d.members) {
        const auto* o = s.doc.find(id);
        if (o->groups.size() != 1) oneGroup = false;
        else if (group < 0) group = o->groups[0].id;
        else oneGroup = oneGroup && o->groups[0].id == group;
        CHECK(o->layer == d.layer);
    }
    CHECK(oneGroup);
    CHECK(s.doc.groupMembers(group).size() == d.members.size());
    // The source plane remembered.
    CHECK(d.source == s.doc.find(plane)->uuid);
    // Section lines: the three cut pieces of the front wall, closed, 0.5 mm.
    const auto sections = s.role(d, "Section");
    CHECK(sections.size() == 3);
    for (const auto* o : sections) {
        const auto* c = ON_Curve::Cast(o->geometry.get());
        CHECK(c && c->IsClosed());
        CHECK(o->printWidth == 0.5);
    }
    // Fills: three, together the cut area of the front wall.
    const auto fills = s.role(d, "Fill");
    CHECK(fills.size() == 3);
    double area = 0;
    for (const auto* o : fills)
        if (const auto* h = ON_Hatch::Cast(o->geometry.get())) area += dn::hatchArea(*h);
    CHECK(std::abs(area - (1500 * 2700 + 1600 * 2700 + 900 * 600)) < 1e-6 * area);
    // Flat on XY, its lower left corner at the picked point.
    const ON_BoundingBox b = boxOf(sections);
    CHECK(std::abs(b.m_min.z) < 1e-9 && std::abs(b.m_max.z) < 1e-9);
    CHECK(P(10000, 0, 0).DistanceTo(b.m_min) < 1e-6);
    CHECK(std::abs(b.m_max.x - 14000) < 1e-6 && std::abs(b.m_max.y - 2700) < 1e-6);
    // The door: a gap between the section lines from x 1500 to 2400, below 2100.
    for (const auto* o : sections) {
        const ON_BoundingBox sb = o->geometry->BoundingBox();
        const bool overlapsDoor = sb.m_min.x < 10000 + 2400 - 1 && sb.m_max.x > 10000 + 1500 + 1 && sb.m_min.y < 2100 - 1;
        CHECK(!overlapsDoor);
    }
    // Lines behind: the back wall, seen through the door (thin): its foot from x 1500 to 2400; nothing drawn where the
    // cut walls cover it.
    const auto behind = s.role(d, "Projected");
    CHECK(!behind.empty());
    bool foot = false;
    for (const auto* o : behind) {
        CHECK(o->printWidth == 0.18);
        const ON_BoundingBox pb = o->geometry->BoundingBox();
        if (std::abs(pb.m_min.y) < 1 && std::abs(pb.m_max.y) < 1 && std::abs(pb.m_min.x - 11500) < 2 && std::abs(pb.m_max.x - 12400) < 2)
            foot = true;
        const ON_3dPoint mid = ON_Curve::Cast(o->geometry.get())->PointAt(ON_Curve::Cast(o->geometry.get())->Domain().Mid());
        const bool inCut = (mid.x > 10001 && mid.x < 11499 && mid.y > 1 && mid.y < 2699) || (mid.x > 12401 && mid.x < 13999 && mid.y > 1 && mid.y < 2699);
        CHECK(!inCut);
    }
    CHECK(foot);
    // Selected afterwards; one undo step takes it all away.
    CHECK(s.doc.selected().size() == d.members.size());
    s.type({"Undo"});
    CHECK(dn::clippingDrawings(s.doc).empty());
}

// 2: Projected=No: section lines and fills only. Enter at the placing step puts it beside the model.
TEST(clipping_drawings_2_no_projected)
{
    DSession s;
    s.room();
    const dn::ObjectId plane = s.frontPlane();
    s.doc.setSelection({plane});
    s.type({"ClippingDrawings", "Projected"});
    CHECK(s.run.prompt().options[0].value == "No");
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    const auto all = dn::clippingDrawings(s.doc);
    CHECK(all.size() == 1);
    if (all.empty()) return;
    CHECK(s.role(all[0], "Projected").empty());
    CHECK(s.role(all[0], "Section").size() == 3 && s.role(all[0], "Fill").size() == 3);
    CHECK(dn::layerFullName(s.doc, all[0].layer) == "ClippingDrawings::Clipping plane 01");
    // Beside the model: to the right of it.
    CHECK(boxOf(s.role(all[0], "Section")).m_min.x > 4000);
    // Remembered for the next time; put back.
    s.type({"ClippingDrawings"});
    CHECK(s.run.prompt().options[0].value == "No");
    s.type({"Projected=Yes"});
    CHECK(s.run.prompt().options[0].value == "Yes");
    s.run.input(dn::Input::escape());
    // Fill=No: no fills either.
    s.doc.setSelection({plane});
    s.type({"ClippingDrawings", "Fill", "Projected"});
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    const auto two = dn::clippingDrawings(s.doc);
    CHECK(two.size() == 2);
    if (two.size() == 2) CHECK(s.role(two[1], "Fill").empty() && s.role(two[1], "Section").size() == 3);
    s.type({"ClippingDrawings", "Fill"});
    s.run.input(dn::Input::escape());
}

// 3: the back wall made thicker; UpdateClippingDrawings draws it again with the new thickness, where it was; one undo.
TEST(clipping_drawings_3_update_after_change)
{
    DSession s;
    s.room();
    const dn::ObjectId plane = s.sidePlane();
    s.doc.setSelection({plane});
    s.type({"ClippingDrawings", "Projected=No"});
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::picked(P(0, -5000, 0)));
    auto d0 = dn::clippingDrawings(s.doc).at(0);
    // The back wall's cut: drawing x 2800..3000 (world y), placed with x + 0.
    auto wallCut = [&](const dn::ClippingDrawingInfo& d) {
        ON_BoundingBox best;
        for (const auto* o : s.role(d, "Section")) {
            const ON_BoundingBox b = o->geometry->BoundingBox();
            if (b.m_max.x > best.m_max.x || !best.IsValid()) best = b;
        }
        return best;
    };
    const ON_BoundingBox before = wallCut(d0);
    CHECK(std::abs((before.m_max.x - before.m_min.x) - 200) < 1e-6);
    const std::vector<dn::ObjectId> oldMembers = d0.members;
    // Thicker: 2700..3000.
    {
        ON_3dPoint c[8] = {P(0, 2700, 0), P(4000, 2700, 0), P(4000, 3000, 0), P(0, 3000, 0),
                           P(0, 2700, 2700), P(4000, 2700, 2700), P(4000, 3000, 2700), P(0, 3000, 2700)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        s.doc.replace(s.back, *b);
    }
    s.doc.clearSelection();
    s.type({"UpdateClippingDrawings"});
    s.doc.setSelection({d0.members.front()});
    s.run.input(dn::Input::enter());
    const auto all = dn::clippingDrawings(s.doc);
    CHECK(all.size() == 1);
    if (all.empty()) return;
    const ON_BoundingBox after = wallCut(all[0]);
    CHECK(std::abs((after.m_max.x - after.m_min.x) - 300) < 1e-6);
    // Where it was: the wall's outer face (world y 3000) at the same place in the drawing; same id, options, offset.
    CHECK(std::abs(after.m_max.x - before.m_max.x) < 1e-6);
    CHECK(all[0].id == d0.id && all[0].offset.x == d0.offset.x && all[0].offset.y == d0.offset.y && all[0].options == d0.options);
    CHECK(all[0].layer == d0.layer);
    // One undo step: the old drawing back.
    s.type({"Undo"});
    const auto undone = dn::clippingDrawings(s.doc);
    CHECK(undone.size() == 1);
    if (!undone.empty()) {
        auto a = undone[0].members, b = oldMembers;
        std::sort(a.begin(), a.end()), std::sort(b.begin(), b.end());
        CHECK(a == b);
    }
    // UpdateClippingDrawings All.
    s.type({"Redo"});
    s.type({"UpdateClippingDrawings", "All"});
    CHECK(s.said.find("1 clipping drawing(s) updated.") != std::string::npos);
}

// 4: EditClippingDrawings, Place=InPlace: the drawing moves onto the clipping plane.
TEST(clipping_drawings_4_edit_in_place)
{
    DSession s;
    s.room();
    const dn::ObjectId plane = s.frontPlane();
    s.doc.setSelection({plane});
    s.type({"ClippingDrawings"});
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    const auto d0 = dn::clippingDrawings(s.doc).at(0);
    s.doc.setSelection({d0.members.back()});
    s.type({"EditClippingDrawings"});
    CHECK(s.run.prompt().options.size() == 6 && s.run.prompt().options[3].value == "Flat");
    s.type({"Place"});
    CHECK(s.run.prompt().options[3].value == "InPlace");
    s.run.input(dn::Input::enter());
    const auto all = dn::clippingDrawings(s.doc);
    CHECK(all.size() == 1);
    if (all.empty()) return;
    CHECK(all[0].options.place == dn::DrawingPlace::InPlace);
    // On the plane: y = 100 everywhere; x and z as the room has them.
    ON_BoundingBox b;
    for (dn::ObjectId id : all[0].members) s.doc.find(id)->geometry->GetBoundingBox(b, true);
    CHECK(std::abs(b.m_min.y - 100) < 1e-6 && std::abs(b.m_max.y - 100) < 1e-6);
    CHECK(std::abs(b.m_min.x) < 1e-6 && std::abs(b.m_max.x - 4000) < 1e-6 && std::abs(b.m_max.z - 2700) < 1e-6);
    // And back to Flat: where it was before.
    s.doc.setSelection({all[0].members.front()});
    s.type({"EditClippingDrawings", "Flat"});
    s.run.input(dn::Input::enter());
    const auto flat = dn::clippingDrawings(s.doc).at(0);
    ON_BoundingBox fb;
    for (dn::ObjectId id : flat.members) s.doc.find(id)->geometry->GetBoundingBox(fb, true);
    CHECK(std::abs(fb.m_max.z) < 1e-9 && fb.m_min.x > 4000);
}

// 5: the plane deleted, then Update: says so, the drawing stays as it was.
TEST(clipping_drawings_5_plane_gone)
{
    DSession s;
    s.room();
    const dn::ObjectId plane = s.frontPlane();
    s.doc.setSelection({plane});
    s.type({"ClippingDrawings"});
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    const auto d0 = dn::clippingDrawings(s.doc).at(0);
    s.doc.setSelection({plane});
    s.type({"Delete"});
    CHECK(!s.doc.find(plane));
    s.said.clear();
    s.type({"UpdateClippingDrawings", "All"});
    CHECK(s.said.find("is gone: left as it is") != std::string::npos);
    const auto after = dn::clippingDrawings(s.doc);
    CHECK(after.size() == 1 && after[0].members == d0.members);
}

// 6: ExportClippingDrawings to DXF, read back as text (not with openNURBS): curves and fills count up. SVG and PDF too.
TEST(clipping_drawings_6_export)
{
    DSession s;
    s.room();
    const dn::ObjectId plane = s.frontPlane("Section A");
    s.doc.setSelection({plane});
    s.type({"ClippingDrawings"});
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    const auto d = dn::clippingDrawings(s.doc).at(0);
    const size_t curves = s.role(d, "Section").size() + s.role(d, "Projected").size();
    const size_t fills = s.role(d, "Fill").size();
    const std::string dxf = tempPath("dn_clipping_drawing.dxf");
    std::remove(dxf.c_str());
    s.doc.setSelection({d.members.front()});
    s.type({"ExportClippingDrawings"});
    s.run.input(dn::Input::typed(dxf));
    const std::string text = slurp(dxf);
    CHECK(!text.empty());
    // Entities: group code 0 then the type, each on its own line.
    const int lines = countOf(text, "\n0\nLINE\n"), polylines = countOf(text, "\n0\nLWPOLYLINE\n"), hatches = countOf(text, "\n0\nHATCH\n");
    CHECK(size_t(lines + polylines) == curves);
    CHECK(size_t(hatches) == fills);
    CHECK(countOf(text, "\n8\nSection\n") == int(s.role(d, "Section").size()));
    CHECK(text.find("AC1015") != std::string::npos && text.rfind("EOF") != std::string::npos);
    // 0.5 mm section lines: line weight 50.
    CHECK(countOf(text, "\n370\n50\n") == int(s.role(d, "Section").size()));
    // SVG: a path per curve and fill.
    const std::string svg = tempPath("dn_clipping_drawing.svg");
    s.doc.setSelection({d.members.front()});
    s.type({"ExportClippingDrawings"});
    s.run.input(dn::Input::typed(svg));
    const std::string st = slurp(svg);
    CHECK(size_t(countOf(st, "class=\"line\"")) == curves && size_t(countOf(st, "class=\"fill\"")) == fills);
    // PDF: a page, its objects listed.
    const std::string pdf = tempPath("dn_clipping_drawing.pdf");
    s.doc.setSelection({d.members.front()});
    s.type({"ExportClippingDrawings"});
    s.run.input(dn::Input::typed(pdf));
    const std::string pt = slurp(pdf);
    CHECK(pt.rfind("%PDF-1.4", 0) == 0 && pt.find("/MediaBox") != std::string::npos && pt.find("startxref") != std::string::npos);
    CHECK(size_t(countOf(pt, "\nS\n")) == curves);
    CHECK(size_t(countOf(pt, "\nf*\n")) == fills);
    // Two drawings, Separate: one file each.
    const dn::ObjectId side = s.sidePlane();
    s.doc.setSelection({side});
    s.type({"ClippingDrawings"});
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    const std::string two = tempPath("dn_clipping_two.dxf");
    s.doc.clearSelection();
    s.type({"ExportClippingDrawings", "All", "Separate"});
    s.run.input(dn::Input::typed(two));
    CHECK(!slurp(tempPath("dn_clipping_two-Section A.dxf")).empty());
    CHECK(!slurp(tempPath("dn_clipping_two-Clipping plane 02.dxf")).empty());
    s.type({"ExportClippingDrawings", "All", "OneFile"});
    s.run.input(dn::Input::escape());
}

// 7: ExportClippingSectionInfo: one row per object cut, the area right to 1e-6 (relative).
TEST(clipping_drawings_7_section_info)
{
    DSession s;
    s.room();
    s.doc.setObjectName(s.frontLeft, "Front left");
    const dn::ObjectId plane = s.frontPlane("Section A");
    const auto rows = dn::sectionInfo(s.doc, {plane});
    CHECK(rows.size() == 3);
    double expected[3] = {1500.0 * 2700, 1600.0 * 2700, 900.0 * 600};
    double perims[3] = {2 * (1500.0 + 2700), 2 * (1600.0 + 2700), 2 * (900.0 + 600)};
    for (size_t i = 0; i < rows.size() && i < 3; ++i) {
        CHECK(rows[i].closed);
        CHECK(std::abs(rows[i].area - expected[i]) < 1e-6 * expected[i]);
        CHECK(std::abs(rows[i].perimeter - perims[i]) < 1e-6 * perims[i]);
        CHECK(rows[i].plane == "Section A");
    }
    CHECK(rows[0].object == "Front left");
    // A ring (a hole in it): outer less inner, exact for circles.
    DSession r;
    ON_Cylinder outer(ON_Circle(ON_Plane::World_xy, 100), 50), inner(ON_Circle(ON_Plane::World_xy, 60), 50);
    std::unique_ptr<ON_Brep> a(ON_BrepCylinder(outer, true, true));
    r.doc.add(*a);
    const dn::ObjectId hz = r.plane(P(0, 0, 25), ON_3dVector::XAxis, ON_3dVector::YAxis);
    std::vector<const ON_Curve*> loops;
    ON_ArcCurve c1(ON_Circle(ON_Plane(P(0, 0, 25), ON_3dVector::ZAxis), 100)), c2(ON_Circle(ON_Plane(P(0, 0, 25), ON_3dVector::ZAxis), 60));
    loops = {&c1, &c2};
    ON_Plane at(P(0, 0, 25), ON_3dVector::ZAxis);
    const double ring = dn::enclosedArea(loops, at);
    CHECK(std::abs(ring - ON_PI * (100 * 100 - 60 * 60)) < 1e-9 * ring);
    const auto cyl = dn::sectionInfo(r.doc, {hz});
    CHECK(cyl.size() == 1);
    // A curved cut is as exact as the section curve (fitted within the model's tolerance, 0.001 here): the radius off by
    // at most that, the area by 2 * tol / r relative.
    if (!cyl.empty()) CHECK(std::abs(cyl[0].area - ON_PI * 100 * 100) < 2 * 0.001 / 100 * ON_PI * 100 * 100);
    (void)inner;
    // The command writes the CSV: a header and a row per object.
    const std::string csv = tempPath("dn_section_info.csv");
    s.doc.setSelection({plane});
    s.type({"ExportClippingSectionInfo"});
    s.run.input(dn::Input::typed(csv));
    const std::string text = slurp(csv);
    CHECK(countOf(text, "\n") == 4);
    CHECK(text.rfind("Clipping plane,Object,Layer,Area (mm2),Perimeter (mm)\n", 0) == 0);
    CHECK(text.find("Section A,Front left,Default,4050000,8400\n") != std::string::npos);
}

// 8: LinetypeDisplay Off: this viewport draws dashes solid (the others as they were); On puts it back; All for every one.
TEST(clipping_drawings_8_linetype_display)
{
    DSession s;
    const auto& vps = s.doc.viewportIds();
    CHECK(s.doc.linetypeDisplayIn(vps[1]));
    s.type({"LinetypeDisplay", "Off"});
    CHECK(!s.doc.linetypeDisplayIn(vps[1]));
    CHECK(s.doc.linetypeDisplayIn(vps[0]) && s.doc.linetypeDisplay());
    s.type({"LinetypeDisplay"});
    CHECK(s.run.prompt().text.find("<On>") != std::string::npos);  // offered: turn it back on
    s.run.input(dn::Input::enter());
    CHECK(s.doc.linetypeDisplayIn(vps[1]));
    s.type({"LinetypeDisplay", "Viewport", "Off"});
    for (const auto& v : vps) CHECK(!s.doc.linetypeDisplayIn(v));
    s.type({"LinetypeDisplay", "All", "On"});
    for (const auto& v : vps) CHECK(s.doc.linetypeDisplayIn(v));
}

// 9: saved and opened again: the drawing still knows its plane; Update works; widths read back.
TEST(clipping_drawings_9_save_open_update)
{
    const std::string path = tempPath("dn_clipping_drawings.3dm");
    dn::ClippingDrawingInfo before;
    {
        DSession s;
        s.room();
        const dn::ObjectId plane = s.frontPlane("Section A");
        s.doc.setSelection({plane});
        s.type({"ClippingDrawings", "Depth"});
        s.type({"5000"});
        s.run.input(dn::Input::enter());
        s.run.input(dn::Input::picked(P(0, -4000, 0)));
        before = dn::clippingDrawings(s.doc).at(0);
        CHECK(before.options.depth == 5000);
        CHECK(dn::write3dm(s.doc, path));
    }
    DSession t;
    CHECK(dn::read3dm(t.doc, path));
    const auto all = dn::clippingDrawings(t.doc);
    CHECK(all.size() == 1);
    if (all.empty()) return;
    CHECK(all[0].id == before.id && all[0].source == before.source && all[0].options == before.options);
    CHECK(all[0].members.size() == before.members.size());
    CHECK(t.doc.findUuid(all[0].source) != nullptr);
    CHECK(dn::layerFullName(t.doc, all[0].layer) == "ClippingDrawings::Section A");
    for (const auto* o : t.role(all[0], "Section")) CHECK(o->printWidth == 0.5);
    // Grouped still.
    const auto* first = t.doc.find(all[0].members.front());
    CHECK(first->groups.size() == 1 && t.doc.groupMembers(first->groups[0].id).size() == all[0].members.size());
    t.said.clear();
    t.type({"UpdateClippingDrawings", "All"});
    CHECK(t.said.find("1 clipping drawing(s) updated.") != std::string::npos);
    CHECK(t.said.find("gone") == std::string::npos);
    const auto again = dn::clippingDrawings(t.doc);
    CHECK(again.size() == 1 && again[0].members.size() == before.members.size());
}

// Long work stopped (Esc): nothing made.
TEST(clipping_drawings_stop)
{
    DSession s;
    s.room();
    const dn::ObjectId plane = s.frontPlane();
    int asked = 0;
    s.run.setProgress([&](const std::string&, double f) {
        ++asked;
        return f < 0.3;
    });
    s.doc.setSelection({plane});
    s.type({"ClippingDrawings", "Projected=Yes"});
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    CHECK(asked > 0);
    CHECK(dn::clippingDrawings(s.doc).empty());
    CHECK(s.said.find("Stopped") != std::string::npos);
}

// Depth: lines further behind the plane than the depth are left out.
TEST(clipping_drawings_depth)
{
    DSession s;
    s.room();
    // A box far behind the back wall, seen through the door... and one nearer, inside the room.
    s.box(P(1700, 1500, 0), P(2200, 1700, 800));
    const dn::ObjectId plane = s.frontPlane();
    auto projectedWithDepth = [&](double depth) {
        dn::ClippingDrawingOptions o;
        o.depth = depth;
        auto parts = dn::makeClippingDrawingParts(s.doc, *dn::asClippingPlane(*s.doc.find(plane)->geometry), o);
        return parts.projected.size();
    };
    const size_t all = projectedWithDepth(0), near = projectedWithDepth(1000);
    CHECK(all > near);
    CHECK(projectedWithDepth(2000) > near);  // the box in the room at 1400..1600 behind
}
