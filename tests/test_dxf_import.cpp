// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card DWG-A (docs/commands/dwg_import.md): our own DXF reader, on small DXF files written by hand (tests/data/dxf): each
// entity kind, extrusion directions (OCS), bulges, nested blocks, units, layers and colours, broken files, a binary DXF,
// and a DWG through the converter hook (the real converter program is run in test_dxf_converter.cpp, a Qt test).
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/Annotation.h"
#include "core/Blocks.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/DwgConvert.h"
#include "core/Dxf.h"
#include "core/Import.h"
#include "testing.h"

namespace {
namespace fs = std::filesystem;

std::string data(const char* name) { return std::string(DNURBS_SOURCE_DIR) + "/tests/data/dxf/" + name; }

bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }
bool nearPt(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-6) { return a.DistanceTo(b) <= tol; }

struct Read {
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    dn::DxfReport rep;
    std::string error;
    bool ok = false;
};

void readInto(Read& r, const char* file, bool open = false)
{
    dn::DxfOptions o;
    o.open = open;
    r.ok = dn::importDxf(r.doc, data(file), o, r.ids, r.rep, r.error);
}

template <class T>
std::vector<const dn::Object*> kind(const dn::Document& doc)
{
    std::vector<const dn::Object*> out;
    for (const dn::Object& o : doc.objects())
        if (T::Cast(o.geometry.get())) out.push_back(&o);
    return out;
}

int layerNamed(const dn::Document& doc, const std::string& name)
{
    for (int i = 0; i < int(doc.layers().size()); ++i)
        if (doc.layers()[size_t(i)].name == name) return i;
    return -1;
}

const dn::Object* curveFrom(const dn::Document& doc, const ON_3dPoint& start, double tol = 1e-6)
{
    for (const dn::Object& o : doc.objects())
        if (const ON_Curve* c = ON_Curve::Cast(o.geometry.get()); c && nearPt(c->PointAtStart(), start, tol)) return &o;
    return nullptr;
}

double distanceTo(const ON_Curve& c, const ON_3dPoint& p)
{
    return c.PointAt(dn::closestParameter(c, p)).DistanceTo(p);
}

}  // namespace

TEST(dxf_pieces_aci_ocs_units_bulge)
{
    CHECK(dn::aciColor(1) == ON_Color(255, 0, 0));
    CHECK(dn::aciColor(5) == ON_Color(0, 0, 255));
    CHECK(dn::aciColor(7) == ON_Color(0, 0, 0));  // drawn black on our white
    CHECK(dn::aciColor(10) == ON_Color(255, 0, 0));
    const ON_Color c11 = dn::aciColor(11);  // half saturation: (255, 127, 127)
    CHECK(c11.Red() == 255 && std::abs(c11.Green() - 127) <= 1 && std::abs(c11.Blue() - 127) <= 1);
    CHECK(dn::aciColor(14) == ON_Color(153, 0, 0));
    CHECK(dn::aciColor(30) == ON_Color(255, 128, 0) || dn::aciColor(30) == ON_Color(255, 127, 0));
    CHECK(dn::aciColor(50) == ON_Color(255, 255, 0));
    CHECK(dn::aciColor(250) == ON_Color(51, 51, 51));
    CHECK(dn::dxfUnits(4) == ON::LengthUnitSystem::Millimeters);
    CHECK(dn::dxfUnits(1) == ON::LengthUnitSystem::Inches);
    CHECK(dn::dxfUnits(6) == ON::LengthUnitSystem::Meters);
    CHECK(dn::dxfUnits(0) == ON::LengthUnitSystem::None);
    CHECK(dn::dxfUnits(99) == ON::LengthUnitSystem::None);
    // The arbitrary axis algorithm: +Z is the world; -Z turns x round to -X; +X has OCS x = Y and y = Z.
    CHECK(dn::dxfOcs(ON_3dVector::ZAxis).IsIdentity());
    ON_3dPoint p(1, 0, 0);
    p.Transform(dn::dxfOcs(-ON_3dVector::ZAxis));
    CHECK(nearPt(p, ON_3dPoint(-1, 0, 0)));
    ON_3dPoint q(1, 2, 3);
    q.Transform(dn::dxfOcs(ON_3dVector::XAxis));
    CHECK(nearPt(q, ON_3dPoint(3, 1, 2)));
    // A bulge of 1 is a half circle, counter-clockwise; -1 clockwise.
    auto half = dn::bulgePolyline({ON_3dPoint(1, 0, 0), ON_3dPoint(-1, 0, 0)}, {1, 0}, false);
    CHECK(half && distanceTo(*half, ON_3dPoint(0, 1, 0)) < 1e-9);
    auto cw = dn::bulgePolyline({ON_3dPoint(1, 0, 0), ON_3dPoint(-1, 0, 0)}, {-1, 0}, false);
    CHECK(cw && distanceTo(*cw, ON_3dPoint(0, -1, 0)) < 1e-9);
    auto square = dn::bulgePolyline({ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0)}, {}, true);
    CHECK(square && square->IsClosed() && ON_PolylineCurve::Cast(square.get()));
    CHECK(!dn::bulgePolyline({ON_3dPoint(1, 0, 0), ON_3dPoint(1, 0, 0)}, {}, false));
    CHECK(dn::mtextPlain("{\\fArial|b1;Bold}\\Pnext\\~word \\S1^2; 50\\%") == "Bold\nnext word 1/2 50%" ||
          dn::mtextPlain("{\\fArial|b1;Bold}\\Pnext\\~word \\S1^2; 50\\%").find("Bold\nnext word 1/2") == 0);
    CHECK(dn::mtextPlain("a\\\\b\\{c\\}") == "a\\b{c}");
}

TEST(dxf_entities_layers_colours)
{
    Read r;
    readInto(r, "entities.dxf");
    CHECK(r.ok);
    CHECK(r.rep.read["LINE"] == 5);
    CHECK(r.rep.read["POINT"] == 1);
    CHECK(r.rep.read["CIRCLE"] == 1);
    CHECK(r.rep.read["ARC"] == 1);
    CHECK(r.rep.read["ELLIPSE"] == 2);
    CHECK(r.rep.read["LWPOLYLINE"] == 1);
    CHECK(r.rep.read["SPLINE"] == 3);
    CHECK(r.rep.read["TEXT"] == 1);
    CHECK(r.rep.read["MTEXT"] == 1);
    CHECK(r.rep.read["3DFACE"] == 2);
    CHECK(r.rep.read["SOLID"] == 1);
    CHECK(r.rep.skipped["3DSOLID"] == 1);
    CHECK(r.rep.skipped["IMAGE"] == 1);
    CHECK(r.rep.paperSpace == 1);
    CHECK(r.rep.hidden == 1);
    CHECK(r.rep.units == ON::LengthUnitSystem::Millimeters && near(r.rep.scale, 1));
    CHECK(r.rep.version == "AC1027");
    // 5 + 1 + 1 + 1 + 2 + 1 + 3 + 1 + 1 objects, and two meshes (the loose faces on 0, the solid on Walls).
    CHECK(r.ids.size() == 18);
    CHECK(r.doc.objects().size() == 18);
    const std::string text = r.rep.text("entities.dxf");
    CHECK(text.find("5 LINE") != std::string::npos);
    CHECK(text.find("Left out: 1 3DSOLID, 1 IMAGE") != std::string::npos);
    CHECK(text.find("paper-space") != std::string::npos);

    // Layers: the table's five and "Notes" (met only on an entity), merged into the model's.
    CHECK(r.rep.layers == 6);
    CHECK(r.rep.newLayers == 6);
    const int walls = layerNamed(r.doc, "Walls"), off = layerNamed(r.doc, "Off"), frozen = layerNamed(r.doc, "Frozen");
    const int truecolour = layerNamed(r.doc, "Truecolour"), notes = layerNamed(r.doc, "Notes");
    CHECK(walls >= 0 && off >= 0 && frozen >= 0 && truecolour >= 0 && notes >= 0);
    if (walls >= 0) CHECK(r.doc.layers()[size_t(walls)].color == ON_Color(255, 0, 0) && r.doc.layers()[size_t(walls)].locked);
    if (off >= 0) CHECK(!r.doc.layers()[size_t(off)].visible && r.doc.layers()[size_t(off)].color == dn::aciColor(3));
    if (frozen >= 0) CHECK(!r.doc.layers()[size_t(frozen)].visible);
    if (truecolour >= 0) CHECK(r.doc.layers()[size_t(truecolour)].color == ON_Color(255, 128, 0));
    if (notes >= 0) CHECK(r.doc.layers()[size_t(notes)].visible);

    // Lines: on their layers, with their own colours (an index, a true colour), one hidden.
    const dn::Object* first = curveFrom(r.doc, ON_3dPoint(0, 0, 0));
    CHECK(first && first->layer == walls && first->color == ON_Color::UnsetColor);
    const dn::Object* red = curveFrom(r.doc, ON_3dPoint(0, 10, 0));
    CHECK(red && red->color == ON_Color(255, 0, 0));
    if (red) CHECK(nearPt(ON_Curve::Cast(red->geometry.get())->PointAtEnd(), ON_3dPoint(50, 10, 5)));
    const dn::Object* tc = curveFrom(r.doc, ON_3dPoint(0, 20, 0));
    CHECK(tc && tc->color == ON_Color(0x12, 0x34, 0x56));
    const dn::Object* hid = curveFrom(r.doc, ON_3dPoint(0, -10, 0));
    CHECK(hid && hid->hidden);
    CHECK(!curveFrom(r.doc, ON_3dPoint(0, 0, 0), 1e-9) || curveFrom(r.doc, ON_3dPoint(0, 0, 0))->layer == walls);

    // The point.
    const auto points = kind<ON_Point>(r.doc);
    CHECK(points.size() == 1 && nearPt(ON_Point::Cast(points[0]->geometry.get())->point, ON_3dPoint(5, 6, 7)));

    // The circle and the arc.
    const dn::Object* circle = curveFrom(r.doc, ON_3dPoint(60, 50, 0));
    CHECK(circle && circle->geometry && ON_Curve::Cast(circle->geometry.get())->IsClosed());
    ON_Arc arc;
    const dn::Object* arcObj = curveFrom(r.doc, ON_3dPoint(20, 0, 0));
    CHECK(arcObj && ON_Curve::Cast(arcObj->geometry.get())->IsArc(nullptr, &arc));
    CHECK(near(arc.Radius(), 20) && near(arc.AngleDegrees(), 90));
    if (arcObj) CHECK(nearPt(ON_Curve::Cast(arcObj->geometry.get())->PointAtEnd(), ON_3dPoint(0, 20, 0)));

    // Ellipses: a quarter from the major axis' end (t 0 to pi/2), and a whole one standing along y.
    const dn::Object* quarter = curveFrom(r.doc, ON_3dPoint(240, 0, 0));
    CHECK(quarter != nullptr);
    if (quarter) {
        const ON_Curve* c = ON_Curve::Cast(quarter->geometry.get());
        CHECK(nearPt(c->PointAtEnd(), ON_3dPoint(200, 20, 0)));
        CHECK(distanceTo(*c, ON_3dPoint(200 + 40 * std::cos(0.5), 20 * std::sin(0.5), 0)) < 1e-6);
    }
    bool wholeEllipse = false;
    for (const dn::Object& o : r.doc.objects()) {
        const ON_Curve* c = ON_Curve::Cast(o.geometry.get());
        if (!c || !c->IsClosed()) continue;
        const ON_BoundingBox b = c->BoundingBox();
        if (near(b.m_min.x, 285, 1e-6) && near(b.m_max.x, 315, 1e-6) && near(b.m_min.y, -30, 1e-6) && near(b.m_max.y, 30, 1e-6))
            wholeEllipse = true;
    }
    CHECK(wholeEllipse);

    // The polyline: closed, its bulged side half a circle out to x = 15.
    const dn::Object* pl = curveFrom(r.doc, ON_3dPoint(0, 100, 0));
    CHECK(pl && pl->layer == walls);
    if (pl) {
        const ON_Curve* c = ON_Curve::Cast(pl->geometry.get());
        CHECK(c->IsClosed());
        CHECK(near(c->BoundingBox().m_max.x, 15, 1e-9));
        CHECK(distanceTo(*c, ON_3dPoint(15, 105, 0)) < 1e-9);
    }

    // Splines: control points with clamped knots; a rational quarter circle; fit points only (through each).
    const dn::Object* s1 = curveFrom(r.doc, ON_3dPoint(0, 200, 0));
    CHECK(s1 != nullptr);
    if (s1) {
        const ON_NurbsCurve* nc = ON_NurbsCurve::Cast(s1->geometry.get());
        CHECK(nc && nc->Order() == 4 && nc->CVCount() == 4 && nearPt(nc->PointAtEnd(), ON_3dPoint(30, 200, 0)));
    }
    const dn::Object* s2 = curveFrom(r.doc, ON_3dPoint(10, 300, 0));
    CHECK(s2 != nullptr);
    if (s2) {
        const ON_NurbsCurve* nc = ON_NurbsCurve::Cast(s2->geometry.get());
        CHECK(nc && nc->IsRational());
        if (nc) CHECK(near(nc->PointAt(nc->Domain().Mid()).DistanceTo(ON_3dPoint(0, 300, 0)), 10, 1e-9));
    }
    const dn::Object* s3 = curveFrom(r.doc, ON_3dPoint(0, 400, 0));
    CHECK(s3 != nullptr);
    if (s3) {
        const ON_Curve* c = ON_Curve::Cast(s3->geometry.get());
        CHECK(distanceTo(*c, ON_3dPoint(10, 405, 0)) < 1e-6 && distanceTo(*c, ON_3dPoint(20, 400, 0)) < 1e-6);
        CHECK(nearPt(c->PointAtEnd(), ON_3dPoint(30, 405, 0)));
    }

    // Text: TEXT's codes and \U+ written out; MTEXT's formatting taken off, its lines kept.
    const auto texts = kind<ON_Text>(r.doc);
    CHECK(texts.size() == 2);
    bool sawText = false, sawMtext = false;
    for (const dn::Object* o : texts) {
        const ON_Text* t = ON_Text::Cast(o->geometry.get());
        const ON_wString w = t->PlainText();
        if (w.Find(L"Plan") >= 0) {
            sawText = true;
            CHECK(w.Find(L"\x2300" L"20") >= 0);
            CHECK(w.Find(L"\x00E9") >= 0);
            CHECK(nearPt(t->Plane().origin, ON_3dPoint(0, 500, 0)));
        }
        if (w.Find(L"First") >= 0) {
            sawMtext = true;
            CHECK(w.Find(L"Second line") >= 0);
            CHECK(w.Find(L"Arial") < 0);
            CHECK(nearPt(t->Plane().origin, ON_3dPoint(0, 520, 0)));  // attached at its bottom left
        }
    }
    CHECK(sawText && sawMtext);

    // Faces: the two 3D faces one mesh (a quad and a triangle sharing an edge: 5 corners), the solid another.
    const auto meshes = kind<ON_Mesh>(r.doc);
    CHECK(meshes.size() == 2);
    bool faces = false, solid = false;
    for (const dn::Object* o : meshes) {
        const ON_Mesh* m = ON_Mesh::Cast(o->geometry.get());
        if (o->layer == walls) {
            solid = m->FaceCount() == 1 && m->VertexCount() == 4 && near(m->BoundingBox().m_max.y, 710);
        } else {
            faces = m->FaceCount() == 2 && m->VertexCount() == 5;
        }
    }
    CHECK(faces && solid);
}

TEST(dxf_ocs_extrusion)
{
    Read r;
    readInto(r, "ocs.dxf");
    CHECK(r.ok && r.ids.size() == 3);
    bool arcOk = false, circleOk = false, lineOk = false;
    for (const dn::Object& o : r.doc.objects()) {
        const ON_Curve* c = ON_Curve::Cast(o.geometry.get());
        if (!c) continue;
        ON_Arc a;
        if (c->IsClosed() && c->IsArc(nullptr, &a)) {
            // Centre (1, 2, 3) in the OCS of +X: (3, 1, 2) in the world; on the plane x = 3.
            circleOk = nearPt(a.Center(), ON_3dPoint(3, 1, 2)) && near(a.Radius(), 4) && near(std::abs(a.Normal().x), 1);
        } else if (c->IsArc(nullptr, &a)) {
            // Seen from below: centre (10, 0) -> (-10, 0); its start at OCS angle 0 -> (-15, 0).
            arcOk = nearPt(a.Center(), ON_3dPoint(-10, 0, 0)) && near(a.Radius(), 5) &&
                    nearPt(c->PointAtStart(), ON_3dPoint(-15, 0, 0)) && nearPt(c->PointAtEnd(), ON_3dPoint(-10, 5, 0));
        } else {
            // A polyline at elevation 7 seen from below: (1, 0, 7) -> (-1, 0, -7).
            lineOk = nearPt(c->PointAtStart(), ON_3dPoint(-1, 0, -7)) && nearPt(c->PointAtEnd(), ON_3dPoint(-2, 0, -7));
        }
    }
    CHECK(arcOk);
    CHECK(circleOk);
    CHECK(lineOk);
}

TEST(dxf_blocks_nested_scaled_turned)
{
    Read r;
    readInto(r, "blocks.dxf");
    CHECK(r.ok);
    // Made: Leg, Table and Loop (its use of itself left out); "Unused" and the dimension's own block not made.
    CHECK(r.rep.blocks == 3);
    CHECK(r.doc.blocks().size() == 3);
    CHECK(r.doc.blockNamed("Leg") && r.doc.blockNamed("Table") && r.doc.blockNamed("Loop"));
    CHECK(!r.doc.blockNamed("Unused") && !r.doc.blockNamed("D1"));
    CHECK(r.rep.skipped["INSERT"] == 2);  // Loop inside Loop, and the missing block
    CHECK(r.rep.skipped["ATTDEF"] == 1);
    CHECK(r.rep.read["DIMENSION"] == 1);
    // A leg drawn in its block's colour ("by block").
    if (const dn::BlockDefinition* leg = r.doc.blockNamed("Leg")) {
        CHECK(leg->members.size() == 1 && leg->members[0].colorByParent);
        // The base point (1, 1) is the block's origin.
        const ON_Curve* c = ON_Curve::Cast(leg->members[0].object.geometry.get());
        CHECK(c && nearPt(c->PointAtStart(), ON_3dPoint(0, 0, 0)) && nearPt(c->PointAtEnd(), ON_3dPoint(0, 0, 10)));
    }
    if (const dn::BlockDefinition* table = r.doc.blockNamed("Table")) {
        int nested = 0;
        for (const auto& m : table->members) nested += ON_InstanceRef::Cast(m.object.geometry.get()) ? 1 : 0;
        CHECK(nested == 2 && table->members.size() == 3);
    }
    // Model: the table, its attribute's text, six legs in an array, the dimension's line and text, the loop.
    CHECK(r.ids.size() == 11);
    const auto refs = kind<ON_InstanceRef>(r.doc);
    CHECK(refs.size() == 8);
    const int furniture = layerNamed(r.doc, "Furniture");
    bool table = false;
    std::vector<ON_3dPoint> legs;
    for (const dn::Object* o : refs) {
        const ON_InstanceRef* ref = ON_InstanceRef::Cast(o->geometry.get());
        const ON_BoundingBox b = dn::blockBox(r.doc, ref->m_instance_definition_uuid, ref->m_xform);
        if (o->layer == furniture) {
            // Twice as big and turned a quarter: x 80 ... 100, y 0 ... 40, z 0 ... 20.
            table = nearPt(b.m_min, ON_3dPoint(80, 0, 0)) && nearPt(b.m_max, ON_3dPoint(100, 40, 20)) &&
                    o->color == ON_Color(0, 255, 0);
        } else if (r.doc.block(ref->m_instance_definition_uuid) == r.doc.blockNamed("Leg")) {
            legs.push_back(b.m_min);
        }
    }
    CHECK(table);
    CHECK(legs.size() == 6);
    for (int row = 0; row < 2; ++row)
        for (int col = 0; col < 3; ++col)
            CHECK(std::any_of(legs.begin(), legs.end(), [&](const ON_3dPoint& p) { return nearPt(p, ON_3dPoint(col * 5, 100 + row * 7, 0)); }));
    // The dimension: its block's line and its text, as they are; its definition point left out.
    CHECK(kind<ON_Point>(r.doc).empty());
    CHECK(curveFrom(r.doc, ON_3dPoint(0, -5, 0)) != nullptr);
    bool attrib = false, dimText = false;
    for (const dn::Object* o : kind<ON_Text>(r.doc)) {
        const ON_wString w = ON_Text::Cast(o->geometry.get())->PlainText();
        attrib = attrib || (w == L"Oak" && o->layer == furniture);
        if (w == L"20") {  // attached at its middle (71 = 5): centred across on its point
            dimText = true;
            CHECK(ON_Text::Cast(o->geometry.get())->TextHorizontalAlignment(&dn::defaultDimStyle()) ==
                  ON::TextHorizontalAlignment::Center);
        }
    }
    CHECK(attrib && dimText);
    // Explode works on what came in.
    const dn::Object* first = nullptr;
    for (const dn::Object* o : refs)
        if (o->layer == furniture) first = o;
    if (first) CHECK(dn::explodeInstance(r.doc, first->id).size() == 3);
}

TEST(dxf_units_and_open)
{
    {
        // Inches into a model in millimetres: 25.4 times.
        Read r;
        r.doc.setUnits(ON::LengthUnitSystem::Millimeters);
        readInto(r, "inches.dxf");
        CHECK(r.ok && r.ids.size() == 1);
        CHECK(near(r.rep.scale, 25.4));
        double len = 0;
        if (!r.doc.objects().empty()) {
            const ON_Curve* c = ON_Curve::Cast(r.doc.objects()[0].geometry.get());
            len = c->PointAtStart().DistanceTo(c->PointAtEnd());
        }
        CHECK(near(len, 25.4));
        CHECK(r.rep.text("inches.dxf").find("scaled by 25.4") != std::string::npos);
    }
    {
        // Opened: the model takes the file's inches; nothing is scaled.
        Read r;
        r.doc.setUnits(ON::LengthUnitSystem::Millimeters);
        readInto(r, "inches.dxf", true);
        CHECK(r.ok && r.doc.units() == ON::LengthUnitSystem::Inches && near(r.rep.scale, 1));
        double len = 0;
        if (!r.doc.objects().empty()) {
            const ON_Curve* c = ON_Curve::Cast(r.doc.objects()[0].geometry.get());
            len = c->PointAtStart().DistanceTo(c->PointAtEnd());
        }
        CHECK(near(len, 1));
    }
    {
        // Opened with its layer table: the file's layers only, the current one "0".
        Read r;
        readInto(r, "entities.dxf", true);
        CHECK(r.ok);
        CHECK(r.doc.layers().size() == 6);
        CHECK(r.doc.layers()[size_t(r.doc.currentLayer())].name == "0");
        CHECK(r.rep.newLayers == 0 && r.rep.layers == 6);
        CHECK(r.doc.objects().size() == 18);
    }
    {
        // No header, no tables (an R12-like file): no units (taken as the model's), the layer made from the entity.
        Read r;
        readInto(r, "minimal.dxf");
        CHECK(r.ok && r.ids.size() == 1 && r.rep.units == ON::LengthUnitSystem::None && near(r.rep.scale, 1));
        CHECK(layerNamed(r.doc, "Lines") >= 0);
        CHECK(r.rep.text("minimal.dxf").find("no units") != std::string::npos);
    }
}

TEST(dxf_polylines_and_meshes)
{
    Read r;
    readInto(r, "polylines.dxf");
    CHECK(r.ok);
    CHECK(r.rep.read["POLYLINE"] == 4);
    // The 2D polyline at elevation 5, its first side bulged clockwise (out to y = -5... seen as +y: -1 is clockwise).
    const dn::Object* p2 = curveFrom(r.doc, ON_3dPoint(0, 0, 5));
    CHECK(p2 != nullptr);
    if (p2) {
        const ON_Curve* c = ON_Curve::Cast(p2->geometry.get());
        CHECK(distanceTo(*c, ON_3dPoint(5, 5, 5)) < 1e-9);
        CHECK(nearPt(c->PointAtEnd(), ON_3dPoint(10, 10, 5)));
    }
    // The closed 3D polyline.
    const dn::Object* p3 = curveFrom(r.doc, ON_3dPoint(0, 0, 0));
    CHECK(p3 && ON_Curve::Cast(p3->geometry.get())->IsClosed() && distanceTo(*ON_Curve::Cast(p3->geometry.get()), ON_3dPoint(1, 1, 2)) < 1e-9);
    // The polyface mesh (two faces) and the 2 x 3 polygon mesh (two quads): two meshes.
    const auto meshes = kind<ON_Mesh>(r.doc);
    CHECK(meshes.size() == 2);
    int faces = 0;
    for (const dn::Object* o : meshes) faces += ON_Mesh::Cast(o->geometry.get())->FaceCount();
    CHECK(faces == 4);
}

TEST(dxf_hatch_boundaries)
{
    Read r;
    readInto(r, "hatch.dxf");
    CHECK(r.ok);
    CHECK(r.rep.read["HATCH"] == 2);  // two boundary curves
    int closed = 0;
    for (const dn::Object& o : r.doc.objects())
        if (const ON_Curve* c = ON_Curve::Cast(o.geometry.get()); c && c->IsClosed() && near(c->PointAtStart().z, 2)) ++closed;
    CHECK(closed == 2);
    // The edge path: a line and a half circle over it.
    bool half = false;
    for (const dn::Object& o : r.doc.objects())
        if (const ON_Curve* c = ON_Curve::Cast(o.geometry.get()); c && distanceTo(*c, ON_3dPoint(25, 5, 2)) < 1e-9) half = true;
    CHECK(half);
}

TEST(dxf_malformed_truncated_binary)
{
    {
        Read r;
        readInto(r, "garbage.dxf");
        CHECK(!r.ok && r.error.find("not a DXF") != std::string::npos && r.doc.objects().empty());
    }
    {
        Read r;
        readInto(r, "truncated.dxf");
        CHECK(r.ok && r.ids.size() == 1 && !r.rep.brokeOff.empty());
        CHECK(r.rep.text("truncated.dxf").find("Reading stopped early") != std::string::npos);
    }
    {
        Read r;
        dn::DxfOptions o;
        CHECK(!dn::importDxf(r.doc, data("no_such_file.dxf"), o, r.ids, r.rep, r.error));
    }
    {
        // A binary DXF, written here: the sentinel, then pairs (2-byte code, value by the code's kind).
        std::string b("AutoCAD Binary DXF\r\n\x1a", 21);
        b += '\0';
        auto code = [&](int c) {
            b += char(c & 255);
            b += char((c >> 8) & 255);
        };
        auto text = [&](int c, const char* s) {
            code(c);
            b += s;
            b += '\0';
        };
        auto real = [&](int c, double v) {
            code(c);
            char bytes[8];
            std::memcpy(bytes, &v, 8);
            b.append(bytes, 8);
        };
        auto int16 = [&](int c, int16_t v) {
            code(c);
            char bytes[2];
            std::memcpy(bytes, &v, 2);
            b.append(bytes, 2);
        };
        text(0, "SECTION");
        text(2, "HEADER");
        text(9, "$INSUNITS");
        int16(70, 6);
        text(0, "ENDSEC");
        text(0, "SECTION");
        text(2, "ENTITIES");
        text(0, "LINE");
        text(8, "Bin");
        int16(62, 1);
        real(10, 1);
        real(20, 2);
        real(30, 0);
        real(11, 4);
        real(21, 6);
        real(31, 0);
        text(0, "ENDSEC");
        text(0, "EOF");
        Read r;
        r.doc.setUnits(ON::LengthUnitSystem::Meters);
        dn::DxfOptions o;
        r.ok = dn::importDxfData(r.doc, b, o, r.ids, r.rep, r.error);
        CHECK(r.ok && r.rep.binary && r.ids.size() == 1);
        CHECK(r.rep.units == ON::LengthUnitSystem::Meters);
        const dn::Object* l = curveFrom(r.doc, ON_3dPoint(1, 2, 0));
        CHECK(l && l->color == ON_Color(255, 0, 0) && nearPt(ON_Curve::Cast(l->geometry.get())->PointAtEnd(), ON_3dPoint(4, 6, 0)));
    }
}

TEST(dxf_import_file_and_dwg_hook)
{
    // Import (importFile) reads a .dxf as any other file.
    {
        dn::Document doc;
        std::vector<dn::ObjectId> ids;
        std::string report;
        CHECK(dn::importFile(doc, data("entities.dxf"), ON_Xform::IdentityTransformation, ids, report));
        CHECK(ids.size() == 18 && report.find("Read entities.dxf") != std::string::npos);
    }
    const fs::path dir = fs::temp_directory_path() / "dnurbs_dxf_hook";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    const std::string dwg = (dir / "plan.dwg").string();
    std::ofstream(dwg) << "not really a DWG";
    // No converter: the explanation (what to install), as the MCP reply gives it.
    dn::setDwgToDxf(nullptr);
    {
        dn::Document doc;
        std::vector<dn::ObjectId> ids;
        std::string report;
        bool none = false;
        CHECK(!dn::importDrawing(doc, dwg, {}, ids, report, &none));
        CHECK(none && report.find("ODA File Converter") != std::string::npos && report.find("dwg2dxf") != std::string::npos);
        CHECK(!dn::importFile(doc, dwg, ON_Xform::IdentityTransformation, ids, report));
        CHECK(report.find("converter") != std::string::npos);
    }
    // A converter (here a stand-in): its DXF read, the report naming it and its time.
    dn::setDwgToDxf([](const std::string&, const std::function<void(const std::string&)>& use) {
        dn::DwgConversion c;
        c.ok = true;
        c.converter = "Test Converter";
        c.seconds = 0.25;
        use(data("blocks.dxf"));
        return c;
    });
    {
        dn::Document doc;
        std::vector<dn::ObjectId> ids;
        std::string report;
        CHECK(dn::importFile(doc, dwg, ON_Xform::IdentityTransformation, ids, report));
        CHECK(ids.size() == 11 && doc.blocks().size() == 3);
        CHECK(report.find("Read plan.dwg") != std::string::npos && report.find("Test Converter in 0.2") != std::string::npos);
    }
    // One that fails says why.
    dn::setDwgToDxf([](const std::string&, const std::function<void(const std::string&)>&) {
        dn::DwgConversion c;
        c.converter = "Test Converter";
        c.error = "it stopped after 1 s";
        return c;
    });
    {
        dn::Document doc;
        std::vector<dn::ObjectId> ids;
        std::string report;
        CHECK(!dn::importFile(doc, dwg, ON_Xform::IdentityTransformation, ids, report));
        CHECK(report.find("it stopped after 1 s") != std::string::npos);
    }
    dn::setDwgToDxf(nullptr);
    // The ODA command line, in its one place.
    const auto args = dn::odaArguments("/in", "/out");
    CHECK(args.size() == 7 && args[0] == "/in" && args[1] == "/out" && args[2] == "ACAD2018" && args[3] == "DXF" &&
          args[4] == "0" && args[5] == "1" && args[6] == "*.DWG");
    const auto lib = dn::dwg2dxfArguments("/a.dwg", "/b.dxf");
    CHECK(lib.size() == 4 && lib[2] == "/b.dxf" && lib[3] == "/a.dwg");
    fs::remove_all(dir, ec);
}
