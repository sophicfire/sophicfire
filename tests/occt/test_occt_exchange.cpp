// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card STEP-IGES (docs/commands/step_iges.md): STEP and IGES files written and read back through Export and Import as
// the app does it. Built only with OCCT (dnurbs_occt_tests).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <unistd.h>

#include <BRepPrimAPI_MakeBox.hxx>
#include <Interface_Static.hxx>
#include <Quantity_Color.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TDataStd_Name.hxx>
#include <TDocStd_Document.hxx>
#include <TopLoc_Location.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Trsf.hxx>

#include "core/Blocks.h"
#include "core/BoundingBox.h"
#include "core/CadExchange.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/Export.h"
#include "core/Import.h"
#include "core/LayerNames.h"
#include "core/Measure.h"
#include "core/SubD.h"
#include "occt/OcctExchange.h"
#include "occt/OcctFillet.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;
namespace fs = std::filesystem;

namespace {

fs::path folder()
{
    static const fs::path dir = [] {
        const fs::path d = fs::temp_directory_path() / ("sf_exchange_" + std::to_string(::getpid()));
        fs::create_directories(d);
        return d;
    }();
    return dir;
}

std::string file(const std::string& name) { return (folder() / name).string(); }

double now()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::unique_ptr<ON_Brep> torus(double R, double r)
{
    const ON_ArcCurve c(ON_Circle(ON_Plane(P(R, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis), r));
    std::string why;
    return dn::revolveCurve(c, ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, kTol, why);
}

std::unique_ptr<ON_Brep> filletedBox()
{
    auto b = box(0, 0, 0, 10, 20, 5);
    std::vector<int> edges;
    for (int i = 0; b && i < b->m_E.Count(); ++i)
        if (std::abs(b->m_E[i].PointAtStart().z - 5) < 1e-9 && std::abs(b->m_E[i].PointAtEnd().z - 5) < 1e-9) edges.push_back(i);
    if (!b || edges.size() != 4) return nullptr;
    dn::OcctEdgeResult r = dn::occt::roundEdges(*b, edges, 1.5, false, kTol);
    return std::move(r.brep);
}

struct Part {
    const char* name;
    std::unique_ptr<ON_Brep> brep;
    ON_Color colour;
    const char* layer;
};

std::vector<Part> parts()
{
    std::vector<Part> out;
    out.push_back({"box", box(0, 0, 0, 10, 20, 5), ON_Color(200, 30, 30), "Parts"});
    out.push_back({"cylinder", cylinder(ON_Plane(P(30, 0, 0), ON_3dVector::ZAxis), 4, 12), ON_Color(30, 160, 60), "Parts"});
    out.push_back({"sphere", sphere(6, P(50, 0, 6)), ON_Color(40, 80, 220), "Round"});
    out.push_back({"torus", torus(8, 2), ON_Color(230, 200, 20), "Round"});
    out.push_back({"filleted box", filletedBox(), ON_Color(120, 40, 160), "Parts"});
    out.push_back({"plate with hole", plateWithHole(), ON_Color(10, 180, 190), "Parts"});
    out.push_back({"loft", loftSolid(), ON_Color(250, 120, 10), "Free form"});
    out.push_back({"零件 slab", roundedSlab(), ON_Color(90, 90, 90), "Free form"});
    return out;
}

// The parts in a model, each moved apart, named, coloured and on its layer.
std::vector<dn::ObjectId> fill(dn::Document& doc, std::vector<Part>& ps)
{
    std::vector<dn::ObjectId> ids;
    std::map<std::string, int> layers;
    double x = 0;
    for (Part& p : ps) {
        CHECK(p.brep != nullptr);
        if (!p.brep) continue;
        CHECK(p.brep->IsValid() && p.brep->IsSolid());
        p.brep->Transform(ON_Xform::TranslationTransformation(ON_3dVector(x, 40, 0)));
        x += 35;
        if (!layers.count(p.layer)) {
            dn::Layer l;
            l.name = p.layer;
            layers[p.layer] = doc.addLayer(l);
        }
        const dn::ObjectId id = doc.add(*p.brep, layers[p.layer]);
        CHECK(id != 0);
        doc.setObjectName(id, p.name);
        doc.setObjectColor(id, p.colour);
        ids.push_back(id);
    }
    return ids;
}

const dn::Object* named(const dn::Document& doc, const std::string& name)
{
    for (const dn::Object& o : doc.objects())
        if (o.name == name) return &o;
    return nullptr;
}

std::string slurp(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

void install()
{
    dn::occt::installEdgeRounding();
    dn::occt::installCadExchange();
}

}  // namespace

// Acceptance row 1: written and read back, STEP and IGES: the same number, closed, the volume to a millionth, the box,
// the names, colours and layers.
TEST(exchange_solids_there_and_back)
{
    install();
    CHECK(dn::cadExchangeAvailable());
    for (const char* ext : {"step", "stp", "igs", "iges"}) {
        const bool iges = ext[0] == 'i';
        dn::Document doc;
        std::vector<Part> ps = parts();
        const std::vector<dn::ObjectId> ids = fill(doc, ps);
        const std::string path = file(std::string("solids.") + ext);
        std::string report;
        double t = now();
        const bool wrote = dn::exportFile(doc, ids, path, 1, report);
        const double writeTime = now() - t;
        CHECK(wrote);
        CHECK(has(report, "it matches"));
        CHECK(has(report, iges ? "IGES 5.3" : "STEP AP214") && has(report, "millimeters") && has(report, "8 closed polysurfaces"));
        if (!wrote || !has(report, "it matches")) std::printf("  %s\n", report.c_str());
        if (!wrote) continue;

        dn::Document back;
        std::vector<dn::ObjectId> got;
        std::string said;
        t = now();
        const bool read = dn::importFile(back, path, ON_Xform::IdentityTransformation, got, said);
        const double readTime = now() - t;
        CHECK(read);
        CHECK(got.size() == ps.size());
        if (got.size() != ps.size()) std::printf("  %s\n", said.c_str());
        // IGES holds plain ASCII names and numbered levels: the Chinese name is not written (and said), the layers come
        // back as "Level n" with the same objects together.
        CHECK(has(said, "8 closed polysurfaces") && has(said, iges ? "7 names" : "8 names") && has(said, "8 colours") && has(said, "3 layers (3 new)"));
        if (iges) CHECK(has(report, "1 name was not written") && has(report, "numbered levels"));
        double worstVolume = 0, worstBox = 0;
        int faces = 0;
        std::map<std::string, std::string> layerOf;  // the model's layer -> the layer read back
        for (const Part& p : ps) {
            const dn::Object* o = named(back, p.name);
            if (!o && iges && std::string(p.name) == "零件 slab") o = named(back, "");
            CHECK(o != nullptr);
            if (!o) {
                std::printf("  %s: \"%s\" did not come back by name. %s\n", ext, p.name, said.c_str());
                continue;
            }
            const ON_Brep* b = ON_Brep::Cast(o->geometry.get());
            CHECK(b != nullptr && b->IsValid() && b->IsSolid());
            if (!b) continue;
            faces += b->m_F.Count();
            const double v0 = dn::brepVolume(*p.brep).value, v1 = dn::brepVolume(*b).value;
            worstVolume = std::max(worstVolume, std::abs(v1 - v0) / v0);
            const ON_BoundingBox b0 = dn::tightBoxIn({p.brep.get()}, ON_Plane::World_xy), b1 = dn::tightBoxIn({b}, ON_Plane::World_xy);
            worstBox = std::max(worstBox, std::max(b0.m_min.DistanceTo(b1.m_min), b0.m_max.DistanceTo(b1.m_max)) / b0.Diagonal().Length());
            CHECK(o->color == p.colour);
            const std::string layer = dn::layerFullName(back, o->layer);
            if (!iges) CHECK(layer == p.layer);
            else {
                CHECK(layer.rfind("Level ", 0) == 0);
                if (!layerOf.count(p.layer)) layerOf[p.layer] = layer;
                CHECK(layerOf[p.layer] == layer);
            }
        }
        if (iges) {
            std::set<std::string> distinct;
            for (const auto& [from, to] : layerOf) distinct.insert(to);
            CHECK(distinct.size() == 3);
        }
        std::printf("  .%s: 8 solids (%d faces) there and back: volume off by at most %.2e of itself, box by %.2e of its size; written and checked in %.2f s, "
                    "read in %.2f s; %lld bytes\n",
                    ext, faces, worstVolume, worstBox, writeTime, readTime, static_cast<long long>(fs::file_size(path)));
        CHECK(worstVolume <= 1e-6);
        CHECK(worstBox <= 1e-6);
    }
}

// Acceptance row 2: units. A model in inches is written in inches with its numbers as they are; read into a model in
// millimeters every size is 25.4 times as large, into a model in inches the same.
TEST(exchange_units)
{
    install();
    for (const char* ext : {"step", "igs"}) {
        dn::Document doc;
        doc.setUnits(ON::LengthUnitSystem::Inches);
        auto b = box(0, 0, 0, 1, 2, 3);
        const dn::ObjectId id = doc.add(*b);
        const std::string path = file(std::string("inches.") + ext);
        std::string report;
        CHECK(dn::exportFile(doc, {id}, path, 1, report));
        CHECK(has(report, "inches") && has(report, "it matches"));
        const std::string text = slurp(path);
        CHECK(ext[0] == 's' ? has(text, "INCH") : (has(text, "2HIN") || has(text, "4HINCH")));
        for (ON::LengthUnitSystem u : {ON::LengthUnitSystem::Millimeters, ON::LengthUnitSystem::Inches, ON::LengthUnitSystem::Meters}) {
            dn::Document back;
            back.setUnits(u);
            std::vector<dn::ObjectId> got;
            std::string said;
            CHECK(dn::importFile(back, path, ON_Xform::IdentityTransformation, got, said));
            CHECK(got.size() == 1);
            if (got.size() != 1) continue;
            const ON_BoundingBox bb = dn::tightBoxIn({back.find(got[0])->geometry.get()}, ON_Plane::World_xy);
            const double k = u == ON::LengthUnitSystem::Millimeters ? 25.4 : u == ON::LengthUnitSystem::Inches ? 1 : 0.0254;
            const ON_3dVector d = bb.Diagonal();
            CHECK(std::abs(d.x - 1 * k) < 1e-9 * k && std::abs(d.y - 2 * k) < 1e-9 * k && std::abs(d.z - 3 * k) < 1e-9 * k);
            if (u == ON::LengthUnitSystem::Millimeters) std::printf("  .%s, inches read into millimeters: %.6f x %.6f x %.6f. %s\n", ext, d.x, d.y, d.z, said.c_str());
            CHECK(has(said, "The file is in inches"));
            if (u == ON::LengthUnitSystem::Millimeters) CHECK(has(said, "1 inch = 25.4 millimeters"));
            if (u == ON::LengthUnitSystem::Inches) CHECK(has(said, "as the model"));
        }
    }
    // A unit these files cannot name (yards): written in millimeters, and said.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Yards);
    auto b = box(0, 0, 0, 1, 2, 3);
    const dn::ObjectId id = doc.add(*b);
    std::string report;
    CHECK(dn::exportFile(doc, {id}, file("yards.step"), 1, report));
    CHECK(has(report, "written in millimeters") && has(report, "it matches"));
    if (!has(report, "it matches")) std::printf("  %s\n", report.c_str());
    dn::Document back;
    std::vector<dn::ObjectId> got;
    std::string said;
    CHECK(dn::importFile(back, file("yards.step"), ON_Xform::IdentityTransformation, got, said));
    if (got.size() == 1) {
        const ON_BoundingBox bb = dn::tightBoxIn({back.find(got[0])->geometry.get()}, ON_Plane::World_xy);
        CHECK(std::abs(bb.Diagonal().x - 914.4) < 1e-6);
    }
}

// Acceptance row 3: an assembly (written here with OCCT itself, as another program would): one part used in two places,
// the second instance with a colour of its own. Read in as two objects, each in its place.
TEST(exchange_assembly_instances)
{
    install();
    const std::string path = file("assembly.step");
    {
        Handle(TDocStd_Document) doc = new TDocStd_Document("MDTV-XCAF");
        const Handle(XCAFDoc_ShapeTool) st = XCAFDoc_DocumentTool::ShapeTool(doc->Main());
        const Handle(XCAFDoc_ColorTool) ct = XCAFDoc_DocumentTool::ColorTool(doc->Main());
        const TDF_Label part = st->AddShape(BRepPrimAPI_MakeBox(10, 20, 30).Shape(), Standard_False);
        TDataStd_Name::Set(part, TCollection_ExtendedString("bracket"));
        ct->SetColor(part, Quantity_Color(1, 0, 0, Quantity_TOC_sRGB), XCAFDoc_ColorGen);
        const TDF_Label top = st->NewShape();
        TDataStd_Name::Set(top, TCollection_ExtendedString("machine"));
        gp_Trsf a, b;
        a.SetTranslation(gp_Vec(100, 0, 0));
        b.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), M_PI / 2);  // x -> y
        gp_Trsf move;
        move.SetTranslation(gp_Vec(0, 0, 500));
        const TDF_Label i1 = st->AddComponent(top, part, TopLoc_Location(a));
        const TDF_Label i2 = st->AddComponent(top, part, TopLoc_Location(move * b));
        (void)i1;
        ct->SetColor(i2, Quantity_Color(0, 0, 1, Quantity_TOC_sRGB), XCAFDoc_ColorGen);
        st->UpdateAssemblies();
        Interface_Static::SetCVal("write.step.schema", "AP214IS");
        STEPCAFControl_Writer w;
        w.SetColorMode(true);
        w.SetNameMode(true);
        CHECK(w.Transfer(doc, STEPControl_AsIs));
        CHECK(w.Write(path.c_str()) == IFSelect_RetDone);
    }
    dn::Document back;
    std::vector<dn::ObjectId> got;
    std::string said;
    CHECK(dn::importFile(back, path, ON_Xform::IdentityTransformation, got, said));
    CHECK(got.size() == 2);
    std::printf("  assembly: %s\n", said.c_str());
    int first = 0, second = 0;
    for (dn::ObjectId id : got) {
        const dn::Object* o = back.find(id);
        const ON_BoundingBox bb = dn::tightBoxIn({o->geometry.get()}, ON_Plane::World_xy);
        CHECK(o->name == "bracket");
        const ON_Brep* br = ON_Brep::Cast(o->geometry.get());
        CHECK(br && br->IsSolid() && std::abs(dn::brepVolume(*br).value - 6000) < 1e-6);
        if (bb.m_min.DistanceTo(P(100, 0, 0)) < 1e-9 && bb.m_max.DistanceTo(P(110, 20, 30)) < 1e-9) {
            ++first;
            CHECK(o->color == ON_Color(255, 0, 0));
        }
        if (bb.m_min.DistanceTo(P(-20, 0, 500)) < 1e-9 && bb.m_max.DistanceTo(P(0, 10, 530)) < 1e-9) {
            ++second;
            CHECK(o->color == ON_Color(0, 0, 255));
        }
    }
    CHECK(first == 1 && second == 1);
}

// Acceptance row 4: loose faces. The six faces of a box written as six separate surfaces come back from IGES sewn into
// one closed polysurface (an IGES file is loose faces by nature). STEP says what is joined and what is not: there six
// separate surfaces stay six.
TEST(exchange_loose_faces_are_sewn)
{
    install();
    for (const char* ext : {"igs", "step"}) {
        dn::Document doc;
        auto b = box(0, 0, 0, 10, 20, 5);
        std::vector<dn::ObjectId> ids;
        for (int i = 0; i < b->m_F.Count(); ++i) {
            std::unique_ptr<ON_Brep> f(b->DuplicateFace(i, false));
            CHECK(f != nullptr);
            ids.push_back(doc.add(*f));
        }
        CHECK(ids.size() == 6);
        const std::string path = file(std::string("loose.") + ext);
        std::string report;
        CHECK(dn::exportFile(doc, ids, path, 1, report));
        dn::Document back;
        std::vector<dn::ObjectId> got;
        std::string said;
        CHECK(dn::importFile(back, path, ON_Xform::IdentityTransformation, got, said));
        std::printf("  loose faces, .%s: %s\n", ext, said.c_str());
        if (ext[0] == 's') {
            CHECK(got.size() == 6 && has(said, "6 open polysurfaces or surfaces"));
            continue;
        }
        CHECK(got.size() == 1);
        if (got.size() != 1) continue;
        const ON_Brep* br = ON_Brep::Cast(back.find(got[0])->geometry.get());
        CHECK(br && br->IsValid() && br->IsSolid() && br->m_F.Count() == 6);
        CHECK(br && std::abs(dn::brepVolume(*br).value - 1000) < 1e-6);
        CHECK(has(said, "6 loose faces were joined"));
        // With no sewing they stay six.
        dn::Document apart;
        std::vector<dn::ObjectId> six;
        dn::CadReadOptions o;
        o.sew = false;
        CHECK(dn::importCad(apart, path, ON_Xform::IdentityTransformation, six, said, o));
        CHECK(six.size() == 6);
    }
}

// Acceptance row 5: curves and points keep their places (and a line stays a line, an arc an arc).
TEST(exchange_curves_and_points)
{
    install();
    for (const char* ext : {"step", "igs"}) {
        dn::Document doc;
        std::vector<dn::ObjectId> ids;
        std::vector<std::unique_ptr<ON_Curve>> curves;
        curves.push_back(std::make_unique<ON_LineCurve>(P(0, 0, 0), P(10, 5, 2)));
        curves.push_back(std::make_unique<ON_ArcCurve>(ON_Arc(P(0, 10, 0), P(5, 15, 1), P(10, 10, 3))));
        curves.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(ON_Plane(P(30, 0, 5), ON_3dVector(1, 1, 1)), 7)));
        {
            ON_3dPointArray pts;
            for (const auto& p : {P(0, 30, 0), P(4, 36, 2), P(9, 31, -3), P(15, 38, 1), P(22, 30, 4), P(27, 35, 0)}) pts.Append(p);
            auto n = std::make_unique<ON_NurbsCurve>();
            n->CreateClampedUniformNurbs(3, 4, pts.Count(), pts.Array());
            curves.push_back(std::move(n));
        }
        {
            ON_Polyline pl;
            for (const auto& p : {P(40, 30, 0), P(45, 30, 0), P(45, 36, 2), P(50, 36, 2)}) pl.Append(p);
            curves.push_back(std::make_unique<ON_PolylineCurve>(pl));
        }
        {
            auto pc = std::make_unique<ON_PolyCurve>();
            pc->Append(new ON_LineCurve(P(60, 0, 0), P(70, 0, 0)));
            pc->Append(new ON_ArcCurve(ON_Arc(P(70, 0, 0), P(73.5, 1.5, 0), P(75, 5, 0))));
            CHECK(pc->IsValid());
            curves.push_back(std::move(pc));
        }
        const char* names[] = {"line", "arc", "circle", "free curve", "polyline", "line and arc"};
        for (size_t i = 0; i < curves.size(); ++i) {
            CHECK(curves[i]->IsValid());
            ids.push_back(doc.add(*curves[i]));
            doc.setObjectName(ids.back(), names[i]);
        }
        ids.push_back(doc.add(ON_Point(P(1, 2, 3))));
        doc.setObjectName(ids.back(), "point");
        const std::string path = file(std::string("curves.") + ext);
        std::string report;
        CHECK(dn::exportFile(doc, ids, path, 1, report));
        CHECK(has(report, "6 curves, 1 point") && has(report, "it matches"));
        if (!has(report, "it matches")) std::printf("  %s\n", report.c_str());
        dn::Document back;
        std::vector<dn::ObjectId> got;
        std::string said;
        CHECK(dn::importFile(back, path, ON_Xform::IdentityTransformation, got, said));
        CHECK(got.size() == 7);
        if (got.size() != 7) std::printf("  %s\n", said.c_str());
        double worst = 0;
        for (size_t i = 0; i < curves.size(); ++i) {
            const dn::Object* o = named(back, names[i]);
            CHECK(o != nullptr);
            if (!o) {
                std::printf("  .%s: \"%s\" did not come back by name\n", ext, names[i]);
                continue;
            }
            const ON_Curve* c = ON_Curve::Cast(o->geometry.get());
            CHECK(c != nullptr);
            if (!c) continue;
            // The same set of points: each sample of one is on the other (the parameters need not match).
            for (int k = 0; k <= 40; ++k) {
                const ON_3dPoint p = curves[i]->PointAt(curves[i]->Domain().ParameterAt(k / 40.0));
                worst = std::max(worst, p.DistanceTo(c->PointAt(dn::closestParameter(*c, p))));
                const ON_3dPoint q = c->PointAt(c->Domain().ParameterAt(k / 40.0));
                worst = std::max(worst, q.DistanceTo(curves[i]->PointAt(dn::closestParameter(*curves[i], q))));
            }
            if (i == 0) CHECK(ON_LineCurve::Cast(c) != nullptr);
            if (i == 1 || i == 2) CHECK(ON_ArcCurve::Cast(c) != nullptr);
            if (i == 2) CHECK(c->IsClosed());
        }
        // A point's name does not go into IGES (said in the report); the point itself does.
        const dn::Object* pnt = named(back, ext[0] == 'i' ? "" : "point");
        if (ext[0] == 'i') CHECK(has(report, "1 point's name was not written"));
        CHECK(pnt && ON_Point::Cast(pnt->geometry.get()) && ON_Point::Cast(pnt->geometry.get())->point.DistanceTo(P(1, 2, 3)) < 1e-12);
        std::printf("  .%s: six curves and a point there and back: off by at most %.2e\n", ext, worst);
        CHECK(worst <= 1e-7);
    }
}

// What of a model is written and what is left out: a SubD as NURBS patches, a block instance as its objects in place,
// a mesh not at all (and said).
TEST(exchange_subd_block_mesh)
{
    install();
    dn::Document doc;
    ON_Mesh cube;
    for (int i = 0; i < 8; ++i) cube.SetVertex(i, ON_3dPoint((i & 1) ? 10 : 0, (i & 2) ? 10 : 0, (i & 4) ? 10 : 0));
    const int q[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (int i = 0; i < 6; ++i) cube.SetQuad(i, q[i][0], q[i][1], q[i][2], q[i][3]);
    const dn::ObjectId mesh = doc.add(cube);
    std::string why;
    auto sd = dn::subdFromMesh(cube, false, &why);
    CHECK(sd != nullptr);
    if (!sd) return;
    sd->Transform(ON_Xform::TranslationTransformation(ON_3dVector(30, 0, 0)));
    const dn::ObjectId subd = doc.add(*sd);
    auto b = box(0, 0, 0, 2, 3, 4);
    const dn::ObjectId a = doc.add(*b);
    doc.setObjectName(a, "member");
    const dn::ObjectId inst = dn::makeBlock(doc, {a}, P(0, 0, 0), "widget");
    CHECK(inst != 0);
    // A second instance of the block, moved.
    dn::ObjectId inst2 = 0;
    if (const ON_InstanceRef* r = dn::instanceRef(*doc.find(inst))) {
        ON_InstanceRef moved(*r);
        moved.m_xform = ON_Xform::TranslationTransformation(ON_3dVector(0, 50, 0)) * r->m_xform;
        inst2 = doc.add(moved);
    }
    CHECK(inst2 != 0);
    std::string report;
    CHECK(dn::exportFile(doc, {mesh, subd, inst, inst2}, file("mixed.step"), 1, report));
    std::printf("  mixed: %s\n", report.c_str());
    CHECK(has(report, "Exported 3 objects") && has(report, "1 SubD was written as NURBS patches") && has(report, "2 block instances were written") &&
          has(report, "Left out: 1 x a mesh") && has(report, "it matches"));
    dn::Document back;
    std::vector<dn::ObjectId> got;
    std::string said;
    CHECK(dn::importFile(back, file("mixed.step"), ON_Xform::IdentityTransformation, got, said));
    CHECK(got.size() == 3);
    int boxes = 0;
    for (dn::ObjectId id : got) {
        const ON_BoundingBox bb = dn::tightBoxIn({back.find(id)->geometry.get()}, ON_Plane::World_xy);
        if (bb.m_min.DistanceTo(P(0, 0, 0)) < 1e-9 && bb.m_max.DistanceTo(P(2, 3, 4)) < 1e-9) ++boxes;
        if (bb.m_min.DistanceTo(P(0, 50, 0)) < 1e-9 && bb.m_max.DistanceTo(P(2, 53, 4)) < 1e-9) ++boxes;
    }
    CHECK(boxes == 2);
    // Only a mesh: nothing is written and no file is made.
    fs::remove(file("mesh.step"));
    CHECK(!dn::exportFile(doc, {mesh}, file("mesh.step"), 1, report));
    CHECK(has(report, "a mesh") && has(report, "Nothing was written") && !fs::exists(file("mesh.step")));
}

// Acceptance rows 6 and 7: what cannot be read says why and leaves the model alone; a build with no OCCT says so.
TEST(exchange_refusals)
{
    install();
    dn::Document doc;
    auto b = box(0, 0, 0, 10, 20, 5);
    const dn::ObjectId id = doc.add(*b);
    std::string report;
    CHECK(dn::exportFile(doc, {id}, file("good.step"), 1, report));
    const std::string good = slurp(file("good.step"));
    CHECK(good.size() > 1000);
    auto write = [](const std::string& path, const std::string& text) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << text;
    };
    write(file("empty.step"), "");
    write(file("garbage.step"), "this is not a STEP file at all\nnor is this line\n");
    write(file("garbage.igs"), "neither is this an IGES file\n");
    write(file("cut.step"), good.substr(0, good.size() / 2));
    write(file("header_only.step"), good.substr(0, good.find("DATA;")) + "DATA;\nENDSEC;\nEND-ISO-10303-21;\n");
    struct Case {
        const char* name;
        const char* says;
    } cases[] = {{"missing.step", "There is no file"},
                 {"empty.step", "is empty"},
                 {"garbage.step", "Nothing was imported"},
                 {"garbage.igs", "Nothing was imported"},
                 {"cut.step", "Nothing was imported"},
                 {"header_only.step", "Nothing was imported"}};
    for (const Case& c : cases) {
        const size_t before = doc.objects().size(), layersBefore = doc.layers().size();
        std::vector<dn::ObjectId> got;
        std::string said;
        const bool ok = dn::importFile(doc, file(c.name), ON_Xform::IdentityTransformation, got, said);
        std::printf("  %s: %s\n", c.name, said.c_str());
        CHECK(!ok && got.empty() && has(said, c.says));
        CHECK(doc.objects().size() == before && doc.layers().size() == layersBefore);
    }
    // A folder that is not there.
    CHECK(!dn::exportFile(doc, {id}, (folder() / "nowhere" / "x.step").string(), 1, report));
    CHECK(has(report, "not written"));
    std::printf("  no such folder: %s\n", report.c_str());
    // A schema it does not write.
    const dn::CadExportResult r = dn::exportCad(doc, {id}, file("x.step"), "AP999");
    CHECK(!r.ok && has(r.report, "AP214"));
    // AP242 and AP203 are written and read.
    for (const char* schema : {"AP242", "AP203"}) {
        const dn::CadExportResult w = dn::exportCad(doc, {id}, file(std::string(schema) + ".step"), schema);
        CHECK(w.ok && w.differences.empty() && has(w.report, schema));
        if (!w.ok || !w.differences.empty()) std::printf("  %s: %s\n", schema, w.report.c_str());
    }
    // No OCCT installed in the core: said, nothing done.
    dn::setCadExchange({}, {});
    std::vector<dn::ObjectId> got;
    std::string said;
    CHECK(!dn::importFile(doc, file("good.step"), ON_Xform::IdentityTransformation, got, said));
    CHECK(has(said, "needs OCCT"));
    CHECK(!dn::exportFile(doc, {id}, file("none.igs"), 1, report));
    CHECK(has(report, "needs OCCT") && !fs::exists(file("none.igs")));
    install();
}

// Acceptance row 8: how long files of hundreds and of thousands of faces take.
TEST(exchange_speed)
{
    install();
    auto one = plateWithHole();
    CHECK(one != nullptr);
    if (!one) return;
    for (int n : {100, 600}) {
        dn::Document doc;
        std::vector<dn::ObjectId> ids;
        for (int i = 0; i < n; ++i) {
            ON_Brep b(*one);
            b.Transform(ON_Xform::TranslationTransformation(ON_3dVector(25.0 * (i % 25), 15.0 * (i / 25), 0)));
            ids.push_back(doc.add(b));
        }
        for (const char* ext : {"step", "igs"}) {
            const std::string path = file("many_" + std::to_string(n) + "." + ext);
            dn::CadWriteItem dummy;
            (void)dummy;
            double t = now();
            const dn::CadExportResult w = dn::exportCad(doc, ids, path);
            const double writeAndCheck = now() - t;
            CHECK(w.ok && w.differences.empty());
            if (!w.differences.empty()) std::printf("  %s\n", w.report.c_str());
            dn::Document back;
            std::vector<dn::ObjectId> got;
            std::string said;
            t = now();
            CHECK(dn::importFile(back, path, ON_Xform::IdentityTransformation, got, said));
            const double read = now() - t;
            CHECK(int(got.size()) == n);
            std::printf("  %d plates with a hole (%d faces), .%s: written and checked in %.2f s, read in %.2f s, %lld bytes\n", n, n * one->m_F.Count(), ext,
                        writeAndCheck, read, w.bytes);
        }
    }
    std::error_code ec;
    fs::remove_all(folder(), ec);
}
