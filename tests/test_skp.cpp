// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SketchUp files (docs/commands/skp.md): files made here with OpenSKP's writer read into a model (faces with holes, soft
// edges, components and groups, tags, colours, scenes, units), models written as .skp and read back, imports into a model
// that has blocks and layers already, damaged and empty files, and the process hook. No file of anyone's is used.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <openskp/create.hpp>
#include <openskp/parser.hpp>

#include "core/Annotation.h"
#include "core/Blocks.h"
#include "core/Document.h"
#include "core/Export.h"
#include "core/File3dm.h"
#include "core/Import.h"
#include "core/SketchModel.h"
#include "core/Skp.h"
#include "testing.h"

namespace {
namespace fs = std::filesystem;
namespace sk = openskp;
using P = sk::Point3;

struct Dir {
    fs::path d;
    Dir()
    {
        char id[64];
        ON_UuidToString(ON_CreateId(), id);
        d = fs::temp_directory_path() / (std::string("dnurbs-skp-test-") + id);
        fs::create_directory(d);
    }
    ~Dir()
    {
        std::error_code ec;
        fs::remove_all(d, ec);
    }
    std::string file(const std::string& n) const { return (d / n).string(); }
};

bool near(double a, double b, double tol = 1e-3) { return std::abs(a - b) <= tol; }

// A closed mesh's volume, positive when its faces look out.
double volume(const ON_Mesh& m)
{
    double v = 0;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& q = m.m_F[f];
        auto tet = [&](int a, int b, int c) {
            return ON_TripleProduct(ON_3dVector(m.Vertex(a)), ON_3dVector(m.Vertex(b)), ON_3dVector(m.Vertex(c))) / 6;
        };
        v += tet(q.vi[0], q.vi[1], q.vi[2]);
        if (q.IsQuad()) v += tet(q.vi[0], q.vi[2], q.vi[3]);
    }
    return v;
}

template <class To> void box(To& to, double w, double d, double h, const sk::FaceOptions& o = {})
{
    const P a{0, 0, 0}, b{w, 0, 0}, c{w, d, 0}, e{0, d, 0}, A{0, 0, h}, B{w, 0, h}, C{w, d, h}, E{0, d, h};
    to.add_face({e, c, b, a}, o);
    to.add_face({A, B, C, E}, o);
    to.add_face({a, b, B, A}, o);
    to.add_face({b, c, C, B}, o);
    to.add_face({c, e, E, C}, o);
    to.add_face({e, a, A, E}, o);
}

const dn::Object* named(const dn::Document& doc, const std::string& n)
{
    for (const auto& o : doc.objects())
        if (o.name == n) return &o;
    return nullptr;
}
int layerNamed(const dn::Document& doc, const std::string& n)
{
    for (size_t i = 0; i < doc.layers().size(); ++i)
        if (doc.layers()[i].name == n) return int(i);
    return -1;
}
std::vector<dn::ObjectId> all(const dn::Document& doc)
{
    std::vector<dn::ObjectId> ids;
    for (const auto& o : doc.objects()) ids.push_back(o.id);
    return ids;
}
ON_BoundingBox tight(const dn::Object& o)
{
    const auto* b = ON_Brep::Cast(o.geometry.get());
    ON_BoundingBox box;
    if (!b) return o.geometry->BoundingBox();
    for (int i = 0; i < b->m_V.Count(); ++i) box.Set(b->m_V[i].point, box.IsValid());
    return box;
}
ON_BoundingBox boxOf(const dn::Document& doc)
{
    ON_BoundingBox b;
    for (const auto& o : doc.objects()) b.Union(tight(o));
    return b;
}

// A small house: walls in a group (used once), a window component placed three times (one mirrored, one painted, one on a
// tag that is off), a slab with a hole, a loose edge, a scene.
void house(const std::string& path, int unit = 2)
{
    auto b = sk::create();
    sk::DocumentOptions d;
    d.length_unit = unit;
    b->set_document_options(d);
    const int red = b->add_material("Brick", sk::Color4{180, 60, 40, 255});
    const int glass = b->add_material("Glass", sk::Color4{100, 150, 200, 255}, 0.4);
    const int walls = b->add_layer("Walls", {sk::Color4{10, 20, 30, 255}, false});
    const int off = b->add_layer("Off", {sk::Color4{200, 0, 0, 255}, true});
    auto& win = b->add_component_definition("Window");
    box(win, 40, 4, 50);
    win.close();
    auto& wall = b->add_component_definition("Group#1", [] {
        sk::DefinitionOptions o;
        o.is_group = true;
        return o;
    }());
    sk::FaceOptions paint;
    paint.material = red;
    box(wall, 200, 10, 100, paint);
    wall.close();
    sk::FaceOptions slab;
    slab.holes = {{{20, 20, 0}, {20, 40, 0}, {40, 40, 0}, {40, 20, 0}}};
    b->add_face({{0, 0, 0}, {200, 0, 0}, {200, 150, 0}, {0, 150, 0}}, slab);
    b->add_polyline({{0, 0, 200}, {100, 0, 200}, {100, 50, 200}});
    sk::GroupInstanceOptions g;
    g.name = "Front wall";
    g.layer = walls;
    g.translation = {0, 200, 0};
    b->add_group_instance(wall, g);
    sk::InstanceOptions i;
    i.name = "w1";
    i.translation = {10, 200, 20};
    b->add_instance(win, i);
    i.name = "w2";
    i.translation = {190, 200, 20};
    i.matrix3x3 = sk::Matrix3x3{-1, 0, 0, 0, 1, 0, 0, 0, 1};
    i.material = glass;
    b->add_instance(win, i);
    i = {};
    i.name = "w3";
    i.layer = off;
    b->add_instance(win, i);
    sk::SceneOptions s;
    s.eye = {300, -300, 200};
    s.target = {100, 100, 50};
    b->add_scene("Entrance", s);
    b->save(path);
}
}  // namespace

TEST(skp_reads_house)
{
    Dir t;
    house(t.file("house.skp"));
    dn::Document doc;
    dn::SkpReport r;
    std::string error;
    CHECK(dn::readSkp(t.file("house.skp"), {}, doc, r, error));
    CHECK(doc.units() == ON::LengthUnitSystem::Millimeters);
    CHECK(r.faces == 6 + 1 + 3 * 6);
    CHECK(r.blocks == 1 && r.instances == 3 && r.groups == 1 && r.scenes == 1);
    // The slab: one face with its hole, still a Sketch object, in millimeters.
    int slabs = 0;
    for (const auto& o : doc.objects()) {
        const auto m = dn::sketchModelOf(doc, o.id);
        if (!m || o.name == "Front wall" || m->faceCount() == 0) continue;
        ++slabs;
        CHECK(m->faceCount() == 1);
        for (size_t f = 0; f < m->faces().size(); ++f) CHECK(near(m->faceArea(int(f)), (200 * 150 - 20 * 20) * 25.4 * 25.4, 1));
    }
    CHECK(slabs == 1);
    // The wall: in its group, on its tag's layer, its faces red, a closed solid with its outsides out.
    const auto* w = named(doc, "Front wall");
    CHECK(w != nullptr);
    if (w) {
        CHECK(w->layer == layerNamed(doc, "Walls") && w->groups.size() == 1);
        const auto m = dn::sketchModelOf(doc, w->id);
        CHECK(m && m->faceCount() == 6 && m->edgeCount() == 12);
        if (m) CHECK(m->faces()[0].color.Red() == 180);
        const auto* brep = ON_Brep::Cast(w->geometry.get());
        CHECK(brep && brep->IsSolid());
        CHECK(near(tight(*w).m_min.y, 200 * 25.4) && near(tight(*w).m_max.x, 200 * 25.4));
    }
    // The windows.
    const auto *w1 = named(doc, "w1"), *w2 = named(doc, "w2"), *w3 = named(doc, "w3");
    CHECK(w1 && w2 && w3);
    if (w1 && w2 && w3) {
        CHECK(dn::isMirrored(dn::instanceRef(*w2)->m_xform) && !dn::isMirrored(dn::instanceRef(*w1)->m_xform));
        CHECK(near(dn::instanceRef(*w2)->m_xform[0][3], 190 * 25.4) && near(dn::instanceRef(*w2)->m_xform[0][0], -1));
        CHECK(w2->color.Blue() == 200 && near(w2->color.FractionAlpha(), 0.6, 0.01));
        CHECK(w3->hidden || !doc.isVisible(*w3));
        CHECK(doc.isVisible(*w1));
    }
    const int off = layerNamed(doc, "Off");
    CHECK(off > 0 && !doc.layers()[size_t(off)].visible);
    CHECK(doc.namedViews().size() == 1 && doc.namedViews()[0].name == "Entrance");
    if (!doc.namedViews().empty()) CHECK(near(doc.namedViews()[0].view.m_vp.CameraLocation().x, 300 * 25.4));
}

TEST(skp_units)
{
    Dir t;
    house(t.file("in.skp"), 0);
    dn::Document doc;
    dn::SkpReport r;
    std::string error;
    CHECK(dn::readSkp(t.file("in.skp"), {}, doc, r, error));
    CHECK(doc.units() == ON::LengthUnitSystem::Inches && near(r.box.m_max.x, 200));
    dn::Document m;
    dn::SkpReport r2;
    dn::SkpReadOptions o;
    o.units = ON::LengthUnitSystem::Meters;
    CHECK(dn::readSkp(t.file("in.skp"), o, m, r2, error));
    CHECK(near(r2.box.m_max.x, 200 * 0.0254, 1e-6));
}

TEST(skp_many_faces_become_a_mesh)
{
    Dir t;
    house(t.file("h.skp"));
    dn::Document doc;
    dn::SkpReport r;
    std::string error;
    dn::SkpReadOptions o;
    o.sketchFaces = 0;
    CHECK(dn::readSkp(t.file("h.skp"), o, doc, r, error));
    CHECK(r.sketches == 0 && r.meshes == 3 && r.faces == 25);
    // The slab as a mesh keeps its hole; the wall is a closed mesh turned out.
    for (const auto& ob : doc.objects())
        if (const auto* m = ON_Mesh::Cast(ob.geometry.get())) {
            if (ob.name == "Front wall") {
                ON_Mesh c(*m);
                c.CombineIdenticalVertices(true, true);
                CHECK(c.IsClosed() && near(volume(c), 200 * 10 * 100 * 25.4 * 25.4 * 25.4, 10));
            } else {
                double area = 0;
                for (int f = 0; f < m->FaceCount(); ++f) {
                    const ON_MeshFace& q = m->m_F[f];
                    area += ON_CrossProduct(m->Vertex(q.vi[1]) - m->Vertex(q.vi[0]), m->Vertex(q.vi[2]) - m->Vertex(q.vi[0])).Length() / 2;
                    if (q.IsQuad()) area += ON_CrossProduct(m->Vertex(q.vi[2]) - m->Vertex(q.vi[0]), m->Vertex(q.vi[3]) - m->Vertex(q.vi[0])).Length() / 2;
                }
                CHECK(near(area, (200 * 150 - 20 * 20) * 25.4 * 25.4, 10));
                CHECK(m->NgonCount() >= 1);  // the slab round its hole is one face, not its triangles
            }
        }
}

TEST(skp_import_merges)
{
    Dir t;
    house(t.file("h.skp"));
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    std::vector<dn::ObjectId> ids;
    std::string report;
    const int layers = int(doc.layers().size());
    CHECK(dn::importFile(doc, t.file("h.skp"), ON_Xform::IdentityTransformation, ids, report, false));
    CHECK(doc.units() == ON::LengthUnitSystem::Meters && ids.size() == doc.objects().size());
    CHECK(near(boxOf(doc).m_max.x, 200 * 0.0254, 1e-6));
    CHECK(doc.blocks().size() == 1 && int(doc.layers().size()) > layers && doc.namedViews().size() == 1);
    // Again: its own copy beside the first, block and view under names of their own.
    ids.clear();
    CHECK(dn::importFile(doc, t.file("h.skp"), ON_Xform::IdentityTransformation, ids, report, false));
    CHECK(doc.blocks().size() == 2 && doc.blocks()[0].name != doc.blocks()[1].name);
    CHECK(doc.namedViews().size() == 2 && doc.namedViews()[1].name == "Entrance 2");
    for (const auto& o : doc.objects())
        if (const auto* ref = dn::instanceRef(o)) CHECK(doc.block(ref->m_instance_definition_uuid) != nullptr);
}

// 修正 2026-12-21: importing a .3dm left its block definitions behind.
TEST(import_3dm_brings_blocks)
{
    Dir t;
    {
        dn::Document from;
        from.setUnits(ON::LengthUnitSystem::Meters);
        ON_LineCurve l(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0));
        const auto id = from.add(l);
        const auto made = dn::makeBlock(from, {id}, ON_3dPoint::Origin, "Post", nullptr);
        CHECK(made != 0);
        std::string error;
        CHECK(dn::write3dm(from, t.file("b.3dm"), &error));
    }
    dn::Document doc;  // millimeters
    std::vector<dn::ObjectId> ids;
    std::string report;
    CHECK(dn::importFile(doc, t.file("b.3dm"), ON_Xform::IdentityTransformation, ids, report, false));
    CHECK(ids.size() == 1 && doc.blocks().size() == 1);
    if (ids.size() == 1 && doc.blocks().size() == 1) {
        const auto pieces = dn::blockPieces(doc, *doc.find(ids[0]));
        CHECK(pieces.size() == 1);
        const ON_BoundingBox b = dn::blockBox(doc, doc.blocks()[0].id, dn::instanceRef(*doc.find(ids[0]))->m_xform);
        CHECK(near(b.m_max.x, 1000));
    }
}

TEST(skp_round_trip)
{
    Dir t;
    house(t.file("a.skp"));
    dn::Document a, b;
    dn::SkpReport ra, rb, rw;
    std::string error;
    CHECK(dn::readSkp(t.file("a.skp"), {}, a, ra, error));
    CHECK(dn::writeSkp(a, all(a), t.file("b.skp"), 1, rw, error));
    CHECK(rw.faces == 25 && rw.instances == 3 && rw.meshes == 0);
    CHECK(rw.notes.size() == 1 && rw.notes[0].find("checked") != std::string::npos);
    CHECK(dn::readSkp(t.file("b.skp"), {}, b, rb, error));
    CHECK(rb.faces == ra.faces && rb.instances == ra.instances && rb.blocks == ra.blocks && rb.scenes == 1);
    CHECK(b.units() == a.units());
    CHECK(rb.box.m_min.DistanceTo(ra.box.m_min) < 0.01 && rb.box.m_max.DistanceTo(ra.box.m_max) < 0.01);
    const auto *w = named(b, "Front wall"), *g = named(b, "w2");
    CHECK(w && g);
    if (w && g) {
        const auto m = dn::sketchModelOf(b, w->id);
        CHECK(m && m->faceCount() == 6 && m->edgeCount() == 12 && m->faces()[0].color.Red() == 180);
        const auto* brep = ON_Brep::Cast(w->geometry.get());
        CHECK(brep && brep->IsSolid());
        CHECK(b.layers()[size_t(w->layer)].name == "Walls");
        CHECK(near(g->color.FractionAlpha(), 0.6, 0.01) && dn::isMirrored(dn::instanceRef(*g)->m_xform));
    }
    if (!b.namedViews().empty() && !a.namedViews().empty()) {
        const ON_Viewport &x = a.namedViews()[0].view.m_vp, &y = b.namedViews()[0].view.m_vp;
        CHECK(x.CameraLocation().DistanceTo(y.CameraLocation()) < 0.1 && x.TargetPoint().DistanceTo(y.TargetPoint()) < 0.1);
        CHECK(near(x.FrustumTop() / x.FrustumNear(), y.FrustumTop() / y.FrustumNear(), 1e-4));
    }
}

TEST(skp_writes_solids_and_curves)
{
    Dir t;
    dn::Document doc;
    // A box: six whole faces. A cylinder: its two ends whole, its side in soft-edged pieces.
    ON_3dPoint c[8];
    for (int i = 0; i < 8; ++i) c[i] = ON_3dPoint(((i & 3) == 1 || (i & 3) == 2) ? 100 : 0, (i & 2) ? 60 : 0, i > 3 ? 40 : 0);
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    const auto boxId = doc.add(*b);
    ON_Cylinder cyl(ON_Circle(ON_3dPoint(300, 0, 0), 50), 80);
    std::unique_ptr<ON_Brep> y(ON_BrepCylinder(cyl, true, true));
    const auto cylId = doc.add(*y);
    doc.setObjectColor(cylId, ON_Color(20, 120, 220));
    doc.setObjectName(cylId, "Column");
    const auto arc = doc.add(ON_ArcCurve(ON_Circle(ON_3dPoint(0, 300, 0), 30)));
    const auto point = doc.add(ON_Point(0, 0, 0));
    CHECK(boxId && cylId && arc && point);
    std::string report;
    CHECK(dn::exportFile(doc, all(doc), t.file("s.skp"), 1, report));
    CHECK(report.find("s.skp") != std::string::npos && report.find("checked") != std::string::npos);
    CHECK(report.find("1 object has no kind") != std::string::npos);
    const auto m = sk::SkpFile::open(t.file("s.skp")).parse({});
    int groups = 0, wholeEnds = 0, soft = 0;
    for (const auto& i : m.root().instances) {
        ++groups;
        const auto& d = m.definitions.at(*i.ref_idx);
        if (d.name == "Column") {
            for (const auto& [k, f] : d.faces) wholeEnds += f.loops.size() == 1 && f.loops[0].size() > 8;
            for (const auto& [k, e] : d.edges) soft += e.soft && e.smooth;
            CHECK(d.faces.size() == size_t(soft) + 2);
        } else {
            CHECK(d.faces.size() == 6 && d.edges.size() == 12 && d.vertices.size() == 8);
        }
    }
    CHECK(groups == 2 && wholeEnds == 2 && soft >= 12);
    CHECK(!m.root().edges.empty() && m.root().faces.empty());  // the circle, lying loose
    CHECK(m.materials.size() == 1);
    // A hidden object goes out hidden and comes back hidden (each in its own group, the circle too).
    CHECK(doc.setState(cylId, true, false) && doc.setState(arc, true, false));
    CHECK(dn::exportFile(doc, {boxId, cylId, arc}, t.file("h.skp"), 1, report));
    dn::Document back;
    dn::SkpReport r;
    std::string error;
    CHECK(dn::readSkp(t.file("h.skp"), {}, back, r, error) && r.hidden == 2);
    int shown = 0;
    for (const auto& o : back.objects()) shown += !o.hidden;
    CHECK(shown == 1 && back.objects().size() == 3);
}

TEST(skp_dimensions_and_texts)
{
    // docs/commands/skp.md, section 10. A wall's width and height, a width between corners not level, one in inches, a radius,
    // a leader, a text and a dot.
    Dir t;
    dn::Document doc;
    const ON_Plane front(ON_3dPoint(0, 0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1));
    ON_3dPoint c[8];
    for (int i = 0; i < 8; ++i) c[i] = ON_3dPoint(((i & 3) == 1 || (i & 3) == 2) ? 220 : 0, (i & 2) ? 5 : 0, i > 3 ? 160 : 0);
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    CHECK(doc.add(*b));
    const auto width = dn::makeLinearDimension(dn::DimKind::Aligned, front, ON_3dPoint(0, 0, 160), ON_3dPoint(220, 0, 160), ON_3dPoint(100, 0, 180));
    const auto step = dn::makeLinearDimension(dn::DimKind::Horizontal, front, ON_3dPoint(0, 0, 160), ON_3dPoint(300, 0, 100), ON_3dPoint(100, 0, 200));
    CHECK(width && step);
    CHECK(doc.add(*width) && doc.add(*step));
    auto named = std::make_unique<ON_DimLinear>(*width);
    named->SetDimensionStyleId(dn::standardAnnotationStyles()[2]->Id());  // inches, in a model in millimetres
    CHECK(doc.add(*named));
    CHECK(doc.add(*dn::makeRadialDimension(false, ON_Circle(front, ON_3dPoint(110, 0, 80), 30), ON_3dPoint(160, 0, 100))));
    CHECK(doc.add(*dn::makeLeader({ON_3dPoint(0, 0, 0), ON_3dPoint(-40, 0, 30)}, front, "Oak")));
    CHECK(doc.add(*dn::makeText("Wall A", front)));
    const auto dot = doc.add(*dn::makeDot(ON_3dPoint(10, 0, 10), "1"));
    CHECK(dot);
    std::string report;
    CHECK(dn::exportFile(doc, all(doc), t.file("d.skp"), 1, report));
    CHECK(report.find("3 dimensions") != std::string::npos && report.find("4 texts") != std::string::npos);
    CHECK(report.find("no kind") == std::string::npos && report.find("CHECK IT") == std::string::npos);
    const auto m = sk::SkpFile::open(t.file("d.skp")).parse({});
    std::vector<sk::Dimension> dims = m.root().dimensions;
    std::set<std::string> words;
    for (const auto& w : m.root().texts) words.insert(w.text);
    for (const auto& [id, d] : m.definitions) {
        dims.insert(dims.end(), d.dimensions.begin(), d.dimensions.end());
        for (const auto& w : d.texts) words.insert(w.text);
    }
    CHECK(words.count("Oak") && words.count("Wall A") && words.count("1") && words.size() == 4);
    std::multiset<int> lengths;
    int own = 0;
    for (const auto& d : dims) {
        CHECK(d.a && d.b);
        if (!d.a || !d.b) continue;
        lengths.insert(int(std::lround(25.4 * std::hypot((*d.b)[0] - (*d.a)[0], (*d.b)[1] - (*d.a)[1], (*d.b)[2] - (*d.a)[2]))));
        own += d.text.empty();
        if (!d.text.empty()) CHECK(d.text[0] == '8');  // 8 21/32", as Sophicfire shows it
    }
    CHECK((lengths == std::multiset<int>{220, 220, 300}) && own == 2);
    // Only a dimension: a file of its own all the same.
    dn::Document one;
    CHECK(one.add(*width));
    CHECK(dn::exportFile(one, all(one), t.file("one.skp"), 1, report) && report.find("1 dimension") != std::string::npos);
    // A model in metres: the number is the one shown there, whatever unit was drawn last.
    dn::Document metres;
    metres.setUnits(ON::LengthUnitSystem::Meters);
    CHECK(metres.add(*width));
    dn::setDimensionModelUnits(ON::LengthUnitSystem::Meters);
    const std::string shown = dn::dimensionText(*width, dn::defaultDimStyle());
    dn::setDimensionModelUnits(ON::LengthUnitSystem::Millimeters);
    CHECK(dn::exportFile(metres, all(metres), t.file("m.skp"), 1, report));
    dn::setDimensionModelUnits(ON::LengthUnitSystem::Millimeters);
    const auto mm = sk::SkpFile::open(t.file("m.skp")).parse({});
    CHECK(mm.root().dimensions.size() == 1);
    if (!mm.root().dimensions.empty()) {
        const std::string& w = mm.root().dimensions[0].text;
        CHECK(w == shown || (w.empty() && std::abs(std::stod(shown) - 220) < 0.01));
    }
}

TEST(skp_bad_files)
{
    Dir t;
    dn::Document doc;
    std::string report;
    CHECK(!dn::loadSkp(doc, t.file("none.skp"), ON::LengthUnitSystem::None, report) && report.find("no file") != std::string::npos);
    std::ofstream(t.file("junk.skp"), std::ios::binary) << "this is not a model";
    CHECK(!dn::loadSkp(doc, t.file("junk.skp"), ON::LengthUnitSystem::None, report) && report.find("Could not read junk.skp") == 0);
    house(t.file("h.skp"));
    fs::resize_file(t.file("h.skp"), fs::file_size(t.file("h.skp")) / 2);
    dn::loadSkp(doc, t.file("h.skp"), ON::LengthUnitSystem::None, report);  // no crash; whatever it says
    CHECK(!report.empty());
    CHECK(!dn::saveSkp(doc, {}, t.file("e.skp"), 1, report) && !fs::exists(t.file("e.skp")));
}

TEST(skp_worker_hook)
{
    Dir t;
    house(t.file("h.skp"));
    std::vector<std::string> asked;
    dn::setSkpWorker([&](const std::vector<std::string>& a, std::string& why) {
        asked = a;
        why = "it stopped.";
        return false;
    });
    dn::Document doc;
    std::string report;
    CHECK(!dn::loadSkp(doc, t.file("h.skp"), ON::LengthUnitSystem::None, report));
    CHECK(report == "Could not read h.skp: it stopped." && asked.size() == 5 && asked[0] == "read");
    dn::setSkpWorker([&](const std::vector<std::string>& a, std::string&) { return dn::skpWorkerMain(a) == 0; });
    CHECK(dn::loadSkp(doc, t.file("h.skp"), ON::LengthUnitSystem::None, report));
    CHECK(doc.objects().size() >= 5 && doc.blocks().size() == 1 && report.find("25 faces") != std::string::npos);
    CHECK(!fs::exists(fs::path(asked[2]).parent_path()));  // the file in between is gone
    dn::setSkpWorker({});
}
