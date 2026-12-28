// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card IFC (docs/commands/ifc.md): IFC files read and written. The files read here are written by hand in this test,
// each with sizes whose volume and place can be worked out on paper.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "core/Blocks.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/IfcExchange.h"
#include "core/IfcFile.h"
#include "core/Measure.h"
#include "core/arch/ArchObject.h"
#include "core/arch/MassBuilding.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

const double kPi = 3.14159265358979323846;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double rel = 1e-6) { return std::abs(a - b) <= rel * std::max(1.0, std::abs(b)); }

std::string G(int n)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "'%022d'", n);
    return buf;
}

// The start every test file shares: units, the context, a site, a building and two storeys (Ground at 0, First at 3000).
// #6 the world axes, #7 the origin, #8 +Z, #9 +X, #12 Ground (placement #15), #19 First (placement #20), #114 a 2D
// placement at the origin.
std::string prelude(const char* lengthUnit = "IFCSIUNIT(*,.LENGTHUNIT.,.MILLI.,.METRE.)")
{
    std::string s;
    s += "#1=IFCPROJECT(" + G(1) + ",$,'Project',$,$,$,$,(#5),#2);\n";
    s += "#2=IFCUNITASSIGNMENT((#3,#4));\n";
    s += std::string("#3=") + lengthUnit + ";\n";
    s += "#4=IFCSIUNIT(*,.PLANEANGLEUNIT.,$,.RADIAN.);\n";
    s += "#5=IFCGEOMETRICREPRESENTATIONCONTEXT($,'Model',3,1.E-05,#6,$);\n";
    s += "#6=IFCAXIS2PLACEMENT3D(#7,$,$);\n#7=IFCCARTESIANPOINT((0.,0.,0.));\n#8=IFCDIRECTION((0.,0.,1.));\n#9=IFCDIRECTION((1.,0.,0.));\n";
    s += "#10=IFCSITE(" + G(10) + ",$,'Site',$,$,#13,$,$,.ELEMENT.,$,$,$,$,$);\n";
    s += "#11=IFCBUILDING(" + G(11) + ",$,'Building',$,$,#14,$,$,.ELEMENT.,$,$,$);\n";
    s += "#12=IFCBUILDINGSTOREY(" + G(12) + ",$,'Ground',$,$,#15,$,$,.ELEMENT.,0.);\n";
    s += "#13=IFCLOCALPLACEMENT($,#6);\n#14=IFCLOCALPLACEMENT(#13,#6);\n#15=IFCLOCALPLACEMENT(#14,#6);\n";
    s += "#16=IFCRELAGGREGATES(" + G(16) + ",$,$,$,#1,(#10));\n";
    s += "#17=IFCRELAGGREGATES(" + G(17) + ",$,$,$,#10,(#11));\n";
    s += "#18=IFCRELAGGREGATES(" + G(18) + ",$,$,$,#11,(#12,#19));\n";
    s += "#19=IFCBUILDINGSTOREY(" + G(19) + ",$,'First',$,$,#20,$,$,.ELEMENT.,3000.);\n";
    s += "#20=IFCLOCALPLACEMENT(#14,#21);\n#21=IFCAXIS2PLACEMENT3D(#22,$,$);\n#22=IFCCARTESIANPOINT((0.,0.,3000.));\n";
    s += "#114=IFCAXIS2PLACEMENT2D(#115,$);\n#115=IFCCARTESIANPOINT((0.,0.));\n";
    return s;
}

std::string ifcText(const std::string& data, const char* schema = "IFC4")
{
    return std::string("ISO-10303-21;\nHEADER;\nFILE_DESCRIPTION((''),'2;1');\nFILE_NAME('t.ifc','2026-12-24T00:00:00',(''),(''),'','Test writer','');\nFILE_SCHEMA(('") +
           schema + "'));\nENDSEC;\nDATA;\n" + data + "ENDSEC;\nEND-ISO-10303-21;\n";
}

// A wall 4000 long, 200 thick, 3000 high, its middle at its placement #101.
std::string wall(const char* placement = "#101=IFCLOCALPLACEMENT(#15,#6);\n")
{
    std::string s;
    s += "#100=IFCWALLSTANDARDCASE(" + G(100) + ",$,'Wall A',$,'Basic 200',#101,#110,'TAG-7');\n";
    s += placement;
    s += "#110=IFCPRODUCTDEFINITIONSHAPE($,$,(#111,#120));\n";
    s += "#111=IFCSHAPEREPRESENTATION(#5,'Body','SweptSolid',(#112));\n";
    s += "#112=IFCEXTRUDEDAREASOLID(#113,#6,#8,3000.);\n";
    s += "#113=IFCRECTANGLEPROFILEDEF(.AREA.,$,#114,4000.,200.);\n";
    s += "#120=IFCSHAPEREPRESENTATION(#5,'Axis','Curve2D',(#121));\n";
    s += "#121=IFCPOLYLINE((#122,#123));\n#122=IFCCARTESIANPOINT((-2000.,0.));\n#123=IFCCARTESIANPOINT((2000.,0.));\n";
    return s;
}

double volumeOf(const ON_Geometry* g)
{
    if (const auto* b = ON_Brep::Cast(g)) return b->IsSolid() ? dn::brepVolume(*b).value : 0;
    if (const auto* m = ON_Mesh::Cast(g)) return m->IsClosed() ? dn::meshVolume(*m) : 0;
    return 0;
}
// The box of a read piece by its corners (all its edges are straight in these tests) or its mesh points.
ON_BoundingBox boxOf(const ON_Geometry* g)
{
    ON_BoundingBox box;
    if (const auto* b = ON_Brep::Cast(g)) {
        for (int i = 0; i < b->m_V.Count(); ++i) box.Set(b->m_V[i].point, true);
        return box;
    }
    g->GetBoundingBox(box, true);
    return box;
}
bool boxIs(const ON_BoundingBox& b, const ON_3dPoint& lo, const ON_3dPoint& hi, double tol = 1e-6)
{
    return b.IsValid() && b.m_min.DistanceTo(lo) <= tol && b.m_max.DistanceTo(hi) <= tol;
}
dn::IfcReadResult read(const std::string& data, const char* schema = "IFC4", ON::LengthUnitSystem units = ON::LengthUnitSystem::Millimeters)
{
    return dn::readIfc(ifcText(data, schema), units, 0.001);
}
const dn::IfcPiece* named(const dn::IfcReadResult& r, const char* name)
{
    for (const auto& p : r.pieces)
        if (p.name == name) return &p;
    return nullptr;
}
std::string property(const dn::IfcPiece& p, const char* key)
{
    for (const auto& [k, v] : p.properties)
        if (k == key) return v;
    return "(none)";
}
std::string userText(const dn::Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return "(none)";
}
std::string scratch(const char* name) { return (std::filesystem::temp_directory_path() / name).string(); }
void writeText(const std::string& path, const std::string& text)
{
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << text;
}
std::string slurp(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
// The export under test. With DNURBS_KEEP_IFC set to a folder, every file written here is also copied there, numbered
// in the order written, so that another program can be asked what it makes of them (tools/ifc_check.py).
dn::IfcExportResult exportKept(const dn::Document& doc, const std::vector<dn::ObjectId>& ids, const std::string& path, const dn::IfcWriteOptions& options = {})
{
    const dn::IfcExportResult r = dn::exportIfc(doc, ids, path, options);
    static int count = 0;
    const char* keep = std::getenv("DNURBS_KEEP_IFC");
    if (!keep || !*keep || !r.ok) return r;
    char number[16];
    std::snprintf(number, sizeof number, "%02d_", ++count);
    std::error_code ec;
    const std::filesystem::path to = std::filesystem::path(keep) / (number + std::filesystem::path(path).filename().string());
    std::filesystem::copy_file(path, to, std::filesystem::copy_options::overwrite_existing, ec);
    // Beside it, what the export said it wrote: the numbers the other program's are compared with.
    std::ostringstream said;
    said.precision(17);
    said << "{\"schema\": \"" << r.schema << "\", \"elements\": " << r.elements << ", \"assemblies\": " << r.assemblies << ", \"parts\": " << r.parts
         << ", \"shared_bodies\": " << r.sharedBodies << ", \"volume\": " << r.volume << ", \"box\": [" << r.box.m_min.x << ", " << r.box.m_min.y << ", "
         << r.box.m_min.z << ", " << r.box.m_max.x << ", " << r.box.m_max.y << ", " << r.box.m_max.z << "], \"classes\": {";
    bool first = true;
    for (const auto& [name, n] : r.classes) {
        said << (first ? "" : ", ") << "\"" << name << "\": " << n;
        first = false;
    }
    // And where Sophicfire's own reader finds each element of the file: its box, by id.
    said << "}, \"where\": {";
    const dn::IfcReadResult back = dn::readIfc(slurp(path), doc.units(), 0.001);
    std::map<std::string, ON_BoundingBox> where;
    for (const dn::IfcPiece& piece : back.pieces) {
        if (!piece.geometry) continue;
        // (A polysurface of flat faces by its corners: a face's own plane may reach past its edges.)
        if (const ON_Brep* b = ON_Brep::Cast(piece.geometry.get()))
            for (int i = 0; i < b->m_V.Count(); ++i) where[piece.guid].Set(b->m_V[i].point, true);
        else
            where[piece.guid].Union(piece.geometry->BoundingBox());
    }
    first = true;
    for (const auto& [guid, box] : where) {
        said << (first ? "" : ", ") << "\"" << guid << "\": [" << box.m_min.x << ", " << box.m_min.y << ", " << box.m_min.z << ", " << box.m_max.x << ", "
             << box.m_max.y << ", " << box.m_max.z << "]";
        first = false;
    }
    said << "}}\n";
    writeText(to.string() + ".json", said.str());
    return r;
}
dn::json::Value J(const char* text)
{
    auto v = dn::json::parse(text);
    return v ? *v : dn::json::Value::object();
}
std::vector<dn::ObjectId> allIds(const dn::Document& doc)
{
    std::vector<dn::ObjectId> ids;
    for (const auto& o : doc.objects()) ids.push_back(o.id);
    return ids;
}

// A box 0..x, 0..y, 0..z as eight points and six outward faces (indices from 0).
const int kBoxFaces[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
std::vector<ON_3dPoint> boxCorners(double x, double y, double z)
{
    return {P(0, 0, 0), P(x, 0, 0), P(x, y, 0), P(0, y, 0), P(0, 0, z), P(x, 0, z), P(x, y, z), P(0, y, z)};
}
std::string num(double v) { return dn::ifc::real(v); }

}  // namespace

TEST(ifc_file_text)
{
    using namespace dn::ifc;
    File f;
    std::string why;
    const std::string text = ifcText(
        "/* a comment */\n"
        "#1=IFCTHING('It''s \\X2\\4E2D6587\\X0\\ \\X\\E9 \\S\\i a\\\\b',$,*,.T.,-12,3.5E2,#7,(1,(2.,#8),()),IFCLABEL('typed'),.NOTDEFINED.);\n"
        "#7 = IFCOTHER ( 'spaced' , ( 1. , 2. ) ) ;\n"
        "#8=IFCEMPTY();\n");
    CHECK(parse(text, f, why) && why.empty());
    CHECK(f.schema == "IFC4" && f.application == "Test writer" && f.entities.size() == 3);
    const Entity* e = f.find(1);
    CHECK(e && e->is("IFCTHING") && e->args.size() == 10);
    if (e && e->args.size() == 10) {
        CHECK(e->arg(0).text() == "It's \xE4\xB8\xAD\xE6\x96\x87 \xC3\xA9 \xC3\xA9 a\\b");  // 中文, é (\X\E9), é (\S\i = i + 128)
        CHECK(e->arg(1).isNull() && e->arg(1).kind == Value::Kind::Null && e->arg(2).kind == Value::Kind::Derived);
        CHECK(e->arg(3).truth(false) && e->arg(4).kind == Value::Kind::Int && e->arg(4).number() == -12 && e->arg(5).number() == 350);
        CHECK(e->arg(6).isRef() && f.find(e->arg(6)) && f.find(e->arg(6))->is("IFCOTHER"));
        CHECK(e->arg(7).size() == 3 && e->arg(7).at(1).size() == 2 && e->arg(7).at(1).at(1).isRef() && e->arg(7).at(2).size() == 0 && e->arg(7).at(9).isNull());
        CHECK(e->arg(8).kind == Value::Kind::Typed && e->arg(8).s == "IFCLABEL" && e->arg(8).text() == "typed" && e->arg(9).text() == "NOTDEFINED");
        CHECK(e->arg(20).isNull());
    }
    CHECK(f.find(7) && f.find(7)->arg(1).at(1).number() == 2 && f.find(8) && f.find(8)->args.empty());

    // Written and read again.
    for (const char* s : {"plain", "It's", "a\\b", "\xE4\xB8\xAD\xE6\x96\x87 wall", "caf\xC3\xA9", "\xF0\x9F\x8F\xA0 house", ""}) CHECK(decode(encode(s)) == s);
    CHECK(encode("\xE4\xB8\xAD\xE6\x96\x87") == "\\X2\\4E2D6587\\X0\\" && encode("It's") == "It''s");
    CHECK(real(3) == "3." && real(0.25) == "0.25" && real(0) == "0." && real(-1500) == "-1500." && real(1e-5) == "1.E-05" && std::strtod(real(0.1 + 0.2).c_str(), nullptr) == 0.1 + 0.2);
    ON_UUID u;
    ON_CreateUuid(u);
    const std::string g = guid(u);
    CHECK(g.size() == 22 && isGuid(g) && guid(u) == g && !isGuid("too short") && !isGuid("9000000000000000000000") && guid(ON_nil_uuid) == "0000000000000000000000");

    // What is not such a file, and a file that was cut off.
    CHECK(!parse("solid cube\nfacet normal 0 0 1\n", f, why) && why.find("ISO-10303-21") != std::string::npos);
    CHECK(!parse(text.substr(0, text.find("#7")), f, why) && why.find("cut off") != std::string::npos);
    CHECK(!parse(text.substr(0, text.find("typed")), f, why) && why.find("cut off") != std::string::npos);
    CHECK(!parse("ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\nENDSEC;\n", f, why) && why.find("schema") != std::string::npos);
}

TEST(ifc_read_wall_with_everything)
{
    // The wall turned a quarter (its length along Y) with its middle at 1000,2000.
    std::string d = prelude() + wall("#101=IFCLOCALPLACEMENT(#15,#102);\n#102=IFCAXIS2PLACEMENT3D(#103,#8,#104);\n#103=IFCCARTESIANPOINT((1000.,2000.,0.));\n#104=IFCDIRECTION((0.,1.,0.));\n");
    d += "#130=IFCRELCONTAINEDINSPATIALSTRUCTURE(" + G(130) + ",$,$,$,(#100),#12);\n";
    d += "#140=IFCPROPERTYSET(" + G(140) + ",$,'Pset_WallCommon',$,(#141,#142,#143));\n";
    d += "#141=IFCPROPERTYSINGLEVALUE('IsExternal',$,IFCBOOLEAN(.T.),$);\n#142=IFCPROPERTYSINGLEVALUE('FireRating',$,IFCLABEL('REI 60'),$);\n";
    d += "#143=IFCPROPERTYSINGLEVALUE('ThermalTransmittance',$,IFCTHERMALTRANSMITTANCEMEASURE(0.35),$);\n";
    d += "#144=IFCRELDEFINESBYPROPERTIES(" + G(144) + ",$,$,$,(#100),#140);\n";
    d += "#145=IFCELEMENTQUANTITY(" + G(145) + ",$,'BaseQuantities',$,$,(#146));\n#146=IFCQUANTITYLENGTH('Length',$,$,4000.);\n";
    d += "#147=IFCRELDEFINESBYPROPERTIES(" + G(147) + ",$,$,$,(#100),#145);\n";
    d += "#150=IFCWALLTYPE(" + G(150) + ",$,'Basic Wall 200',$,$,(#151),$,$,$,.STANDARD.);\n";
    d += "#151=IFCPROPERTYSET(" + G(151) + ",$,'Pset_Type',$,(#152));\n#152=IFCPROPERTYSINGLEVALUE('Maker',$,IFCLABEL('ACME'),$);\n";
    d += "#153=IFCRELDEFINESBYTYPE(" + G(153) + ",$,$,$,(#100),#150);\n";
    d += "#160=IFCMATERIAL('Concrete',$,$);\n#161=IFCRELASSOCIATESMATERIAL(" + G(161) + ",$,$,$,(#100),#160);\n";
    d += "#170=IFCSTYLEDITEM(#112,(#171),$);\n#171=IFCSURFACESTYLE($,.BOTH.,(#172));\n#172=IFCSURFACESTYLESHADING(#173,$);\n#173=IFCCOLOURRGB($,1.,0.5,0.);\n";
    d += "#180=IFCPRESENTATIONLAYERASSIGNMENT('A-WALL',$,(#111),$);\n";
    const dn::IfcReadResult r = read(d);
    CHECK(r.ok && r.schema == "IFC4" && r.application == "Test writer" && r.units == ON::LengthUnitSystem::Millimeters && r.toUnits == 1);
    CHECK(r.pieces.size() == 1 && r.products == 1 && r.noBody == 0 && r.failed == 0 && r.skipped.empty());
    CHECK(r.storeys.size() == 2 && r.storeys[0].name == "Ground" && r.storeys[1].name == "First" && r.storeys[1].elevation == 3000);
    if (r.pieces.size() == 1) {
        const dn::IfcPiece& p = r.pieces[0];
        const ON_Brep* b = ON_Brep::Cast(p.geometry.get());
        CHECK(b && b->IsValid() && b->IsSolid() && b->m_F.Count() == 6);
        CHECK(near(volumeOf(p.geometry.get()), 4000.0 * 200 * 3000));
        CHECK(boxIs(boxOf(p.geometry.get()), P(900, 0, 0), P(1100, 4000, 3000)));
        CHECK(p.cls == "IfcWallStandardCase" && p.name == "Wall A" && p.tag == "TAG-7" && p.storey == "Ground" && p.storeyElevation == 0);
        CHECK(p.type == "Basic Wall 200" && p.material == "Concrete" && p.layer == "A-WALL");
        CHECK(p.guid == G(100).substr(1, 22));
        CHECK(p.colour.Red() == 255 && p.colour.Green() == 128 && p.colour.Blue() == 0);
        CHECK(property(p, "Pset_WallCommon.IsExternal") == "true" && property(p, "Pset_WallCommon.FireRating") == "REI 60");
        CHECK(property(p, "Pset_WallCommon.ThermalTransmittance") == "0.35" && property(p, "BaseQuantities.Length") == "4000" && property(p, "Pset_Type.Maker") == "ACME");
    }
}

TEST(ifc_read_opening_cut_out_of_its_wall)
{
    // A door's opening 900 wide and 2100 high, starting at the wall's foot (its bottom lies in the wall's bottom, as in
    // every file), 500 from the wall's middle; the door in it.
    std::string d = prelude() + wall();
    d += "#200=IFCOPENINGELEMENT(" + G(200) + ",$,'Opening',$,$,#201,#210,$,.OPENING.);\n";
    d += "#201=IFCLOCALPLACEMENT(#101,#202);\n#202=IFCAXIS2PLACEMENT3D(#203,$,$);\n#203=IFCCARTESIANPOINT((500.,0.,0.));\n";
    d += "#210=IFCPRODUCTDEFINITIONSHAPE($,$,(#211));\n#211=IFCSHAPEREPRESENTATION(#5,'Body','SweptSolid',(#212));\n";
    d += "#212=IFCEXTRUDEDAREASOLID(#213,#6,#8,2100.);\n#213=IFCRECTANGLEPROFILEDEF(.AREA.,$,#114,900.,400.);\n";
    d += "#220=IFCRELVOIDSELEMENT(" + G(220) + ",$,$,$,#100,#200);\n";
    d += "#230=IFCDOOR(" + G(230) + ",$,'Door 1',$,$,#231,#240,$,2100.,900.,.DOOR.,.SINGLE_SWING_LEFT.,$);\n";
    d += "#231=IFCLOCALPLACEMENT(#201,#6);\n#240=IFCPRODUCTDEFINITIONSHAPE($,$,(#241));\n#241=IFCSHAPEREPRESENTATION(#5,'Body','SweptSolid',(#242));\n";
    d += "#242=IFCEXTRUDEDAREASOLID(#243,#6,#8,2100.);\n#243=IFCRECTANGLEPROFILEDEF(.AREA.,$,#114,900.,50.);\n";
    d += "#250=IFCRELFILLSELEMENT(" + G(250) + ",$,$,$,#200,#230);\n";
    d += "#251=IFCRELCONTAINEDINSPATIALSTRUCTURE(" + G(251) + ",$,$,$,(#100,#230),#12);\n";
    // A second wall 5000 further along Y with a niche: 900 wide, 1000 high, 500 above the foot, only 100 deep (half the
    // wall's thickness), so it does not go through and is cut as two solids.
    d += "#260=IFCWALL(" + G(260) + ",$,'Wall B',$,$,#261,#264,$,$);\n#261=IFCLOCALPLACEMENT(#15,#262);\n#262=IFCAXIS2PLACEMENT3D(#263,$,$);\n#263=IFCCARTESIANPOINT((0.,5000.,0.));\n";
    d += "#264=IFCPRODUCTDEFINITIONSHAPE($,$,(#265));\n#265=IFCSHAPEREPRESENTATION(#5,'Body','SweptSolid',(#266));\n#266=IFCEXTRUDEDAREASOLID(#113,#6,#8,3000.);\n";
    d += "#270=IFCOPENINGELEMENT(" + G(270) + ",$,'Niche',$,$,#271,#274,$,.RECESS.);\n#271=IFCLOCALPLACEMENT(#261,#272);\n#272=IFCAXIS2PLACEMENT3D(#273,$,$);\n";
    d += "#273=IFCCARTESIANPOINT((0.,200.,500.));\n#274=IFCPRODUCTDEFINITIONSHAPE($,$,(#275));\n#275=IFCSHAPEREPRESENTATION(#5,'Body','SweptSolid',(#276));\n";
    d += "#276=IFCEXTRUDEDAREASOLID(#213,#6,#8,1000.);\n#277=IFCRELVOIDSELEMENT(" + G(277) + ",$,$,$,#260,#270);\n";
    // A third wall with a niche that stands on the floor: its bottom lies in the wall's bottom face.
    d += "#280=IFCWALL(" + G(280) + ",$,'Wall C',$,$,#281,#284,$,$);\n#281=IFCLOCALPLACEMENT(#15,#282);\n#282=IFCAXIS2PLACEMENT3D(#283,$,$);\n#283=IFCCARTESIANPOINT((0.,10000.,0.));\n";
    d += "#284=IFCPRODUCTDEFINITIONSHAPE($,$,(#285));\n#285=IFCSHAPEREPRESENTATION(#5,'Body','SweptSolid',(#286));\n#286=IFCEXTRUDEDAREASOLID(#113,#6,#8,3000.);\n";
    d += "#290=IFCOPENINGELEMENT(" + G(290) + ",$,'Floor niche',$,$,#291,#294,$,.RECESS.);\n#291=IFCLOCALPLACEMENT(#281,#292);\n#292=IFCAXIS2PLACEMENT3D(#293,$,$);\n";
    d += "#293=IFCCARTESIANPOINT((0.,200.,0.));\n#294=IFCPRODUCTDEFINITIONSHAPE($,$,(#295));\n#295=IFCSHAPEREPRESENTATION(#5,'Body','SweptSolid',(#296));\n";
    d += "#296=IFCEXTRUDEDAREASOLID(#213,#6,#8,1000.);\n#297=IFCRELVOIDSELEMENT(" + G(297) + ",$,$,$,#280,#290);\n";
    const dn::IfcReadResult r = read(d);
    const dn::IfcPiece* floorNiche = named(r, "Wall C");
    CHECK(floorNiche && ON_Brep::Cast(floorNiche->geometry.get()) && ON_Brep::Cast(floorNiche->geometry.get())->IsSolid() &&
          near(volumeOf(floorNiche->geometry.get()), 4000.0 * 200 * 3000 - 900.0 * 100 * 1000));
    CHECK(r.ok && r.pieces.size() == 4 && r.products == 4 && r.openingsCut == 3 && r.openingsFailed == 0 && r.openingsQuick == 1);
    const dn::IfcPiece* niche = named(r, "Wall B");
    CHECK(niche && !named(r, "Niche"));
    if (niche) {
        const ON_Brep* nb = ON_Brep::Cast(niche->geometry.get());
        CHECK(nb && nb->IsValid() && nb->IsSolid());
        CHECK(near(volumeOf(niche->geometry.get()), 4000.0 * 200 * 3000 - 900.0 * 100 * 1000));
        CHECK(boxIs(boxOf(niche->geometry.get()), P(-2000, 4900, 0), P(2000, 5100, 3000)));
    }
    const dn::IfcPiece* w = named(r, "Wall A");
    const dn::IfcPiece* door = named(r, "Door 1");
    CHECK(w && door && !named(r, "Opening"));
    if (w && door) {
        const ON_Brep* b = ON_Brep::Cast(w->geometry.get());
        CHECK(b && b->IsValid() && b->IsSolid());
        CHECK(near(volumeOf(w->geometry.get()), 4000.0 * 200 * 3000 - 900.0 * 200 * 2100));
        CHECK(boxIs(boxOf(w->geometry.get()), P(-2000, -100, 0), P(2000, 100, 3000)));
        CHECK(door->cls == "IfcDoor" && door->storey == "Ground" && door->tag.empty());
        CHECK(near(volumeOf(door->geometry.get()), 900.0 * 50 * 2100) && boxIs(boxOf(door->geometry.get()), P(50, -25, 0), P(950, 25, 2100)));
    }
}

TEST(ifc_read_one_shape_used_many_times)
{
    // A block 100 x 200 x 300 described once; three elements show it: as it is, 5000 along Y, and twice the size at
    // 1000 along X.
    std::string d = prelude();
    d += "#300=IFCREPRESENTATIONMAP(#6,#301);\n#301=IFCSHAPEREPRESENTATION(#5,'Body','SweptSolid',(#302));\n";
    d += "#302=IFCEXTRUDEDAREASOLID(#303,#6,#8,300.);\n#303=IFCRECTANGLEPROFILEDEF(.AREA.,$,#114,100.,200.);\n";
    d += "#310=IFCCARTESIANTRANSFORMATIONOPERATOR3D($,$,#7,$,$);\n#311=IFCCARTESIANTRANSFORMATIONOPERATOR3D($,$,#312,2.,$);\n#312=IFCCARTESIANPOINT((1000.,0.,0.));\n";
    d += "#320=IFCMAPPEDITEM(#300,#310);\n#321=IFCMAPPEDITEM(#300,#311);\n";
    d += "#330=IFCFURNISHINGELEMENT(" + G(330) + ",$,'Chair 1',$,$,#331,#332,$);\n#331=IFCLOCALPLACEMENT(#15,#6);\n";
    d += "#332=IFCPRODUCTDEFINITIONSHAPE($,$,(#333));\n#333=IFCSHAPEREPRESENTATION(#5,'Body','MappedRepresentation',(#320));\n";
    d += "#340=IFCFURNISHINGELEMENT(" + G(340) + ",$,'Chair 2',$,$,#341,#342,$);\n#341=IFCLOCALPLACEMENT(#15,#343);\n";
    d += "#343=IFCAXIS2PLACEMENT3D(#344,$,$);\n#344=IFCCARTESIANPOINT((0.,5000.,0.));\n";
    d += "#342=IFCPRODUCTDEFINITIONSHAPE($,$,(#345));\n#345=IFCSHAPEREPRESENTATION(#5,'Body','MappedRepresentation',(#320));\n";
    d += "#350=IFCFURNISHINGELEMENT(" + G(350) + ",$,'Chair big',$,$,#331,#352,$);\n";
    d += "#352=IFCPRODUCTDEFINITIONSHAPE($,$,(#353));\n#353=IFCSHAPEREPRESENTATION(#5,'Body','MappedRepresentation',(#321));\n";
    const dn::IfcReadResult r = read(d);
    CHECK(r.ok && r.pieces.size() == 3 && r.products == 3);
    const dn::IfcPiece *a = named(r, "Chair 1"), *b = named(r, "Chair 2"), *c = named(r, "Chair big");
    CHECK(a && b && c);
    if (a && b && c) {
        CHECK(near(volumeOf(a->geometry.get()), 6e6) && near(volumeOf(b->geometry.get()), 6e6) && near(volumeOf(c->geometry.get()), 4.8e7));
        CHECK(boxIs(boxOf(a->geometry.get()), P(-50, -100, 0), P(50, 100, 300)));
        CHECK(boxIs(boxOf(b->geometry.get()), P(-50, 4900, 0), P(50, 5100, 300)));
        CHECK(boxIs(boxOf(c->geometry.get()), P(900, -200, 0), P(1100, 200, 600)));
        CHECK(a->cls == "IfcFurnishingElement" && a->storey.empty());
    }
}

TEST(ifc_read_clipped_bodies)
{
    // A cube of 1000 (x and y from -500 to 500, z from 0 to 1000). One with everything where x + z > 500 cut off: a
    // wedge, half the cube. One with the corner above 500 over the square 0..2000 cut off: an eighth gone.
    std::string d = prelude();
    d += "#331=IFCLOCALPLACEMENT(#15,#6);\n";
    d += "#400=IFCSLAB(" + G(400) + ",$,'Wedge',$,$,#331,#401,$,.ROOF.);\n#401=IFCPRODUCTDEFINITIONSHAPE($,$,(#402));\n";
    d += "#402=IFCSHAPEREPRESENTATION(#5,'Body','Clipping',(#403));\n#403=IFCBOOLEANCLIPPINGRESULT(.DIFFERENCE.,#404,#406);\n";
    d += "#404=IFCEXTRUDEDAREASOLID(#405,#6,#8,1000.);\n#405=IFCRECTANGLEPROFILEDEF(.AREA.,$,#114,1000.,1000.);\n";
    d += "#406=IFCHALFSPACESOLID(#407,.F.);\n#407=IFCPLANE(#408);\n#408=IFCAXIS2PLACEMENT3D(#409,#410,#9);\n";
    d += "#409=IFCCARTESIANPOINT((0.,0.,500.));\n#410=IFCDIRECTION((1.,0.,1.));\n";
    d += "#420=IFCSLAB(" + G(420) + ",$,'Notched',$,$,#331,#421,$,.FLOOR.);\n#421=IFCPRODUCTDEFINITIONSHAPE($,$,(#422));\n";
    d += "#422=IFCSHAPEREPRESENTATION(#5,'Body','Clipping',(#423));\n#423=IFCBOOLEANCLIPPINGRESULT(.DIFFERENCE.,#424,#426);\n";
    d += "#424=IFCEXTRUDEDAREASOLID(#405,#6,#8,1000.);\n";
    d += "#426=IFCPOLYGONALBOUNDEDHALFSPACE(#427,.F.,#6,#430);\n#427=IFCPLANE(#428);\n#428=IFCAXIS2PLACEMENT3D(#409,#8,#9);\n";
    d += "#430=IFCPOLYLINE((#431,#432,#433,#434,#431));\n#431=IFCCARTESIANPOINT((0.,0.));\n#432=IFCCARTESIANPOINT((2000.,0.));\n";
    d += "#433=IFCCARTESIANPOINT((2000.,2000.));\n#434=IFCCARTESIANPOINT((0.,2000.));\n";
    const dn::IfcReadResult r = read(d);
    CHECK(r.ok && r.pieces.size() == 2 && r.clipsFailed == 0);
    const dn::IfcPiece *w = named(r, "Wedge"), *n = named(r, "Notched");
    CHECK(w && n);
    if (w && n) {
        CHECK(near(volumeOf(w->geometry.get()), 5e8) && boxIs(boxOf(w->geometry.get()), P(-500, -500, 0), P(500, 500, 1000)));
        CHECK(near(volumeOf(n->geometry.get()), 1e9 - 1.25e8) && boxIs(boxOf(n->geometry.get()), P(-500, -500, 0), P(500, 500, 1000)));
        CHECK(w->cls == "IfcSlab");
    }
}

TEST(ifc_read_polygons_and_triangles)
{
    // The same box 1000 x 500 x 200 three ways: six polygons of points (a polysurface of six faces), a triangle set
    // (a mesh), and a polygon set (a polysurface again); and a body of two triangles apart (open: still brought in).
    const auto c = boxCorners(1000, 500, 200);
    std::string d = prelude() + "#331=IFCLOCALPLACEMENT(#15,#6);\n";
    for (int i = 0; i < 8; ++i) d += "#" + std::to_string(500 + i) + "=IFCCARTESIANPOINT((" + num(c[size_t(i)].x) + "," + num(c[size_t(i)].y) + "," + num(c[size_t(i)].z) + "));\n";
    std::string faces;
    for (int f = 0; f < 6; ++f) {
        std::string loop;
        for (int k = 0; k < 4; ++k) loop += (k ? ",#" : "#") + std::to_string(500 + kBoxFaces[f][k]);
        d += "#" + std::to_string(510 + f) + "=IFCPOLYLOOP((" + loop + "));\n";
        d += "#" + std::to_string(520 + f) + "=IFCFACEOUTERBOUND(#" + std::to_string(510 + f) + ",.T.);\n";
        d += "#" + std::to_string(530 + f) + "=IFCFACE((#" + std::to_string(520 + f) + "));\n";
        faces += (f ? ",#" : "#") + std::to_string(530 + f);
    }
    d += "#540=IFCCLOSEDSHELL((" + faces + "));\n#541=IFCFACETEDBREP(#540);\n";
    d += "#542=IFCBUILDINGELEMENTPROXY(" + G(542) + ",$,'Polygons',$,$,#331,#543,$,$);\n#543=IFCPRODUCTDEFINITIONSHAPE($,$,(#544));\n";
    d += "#544=IFCSHAPEREPRESENTATION(#5,'Body','Brep',(#541));\n";
    std::string coords, tris, polys;
    for (int i = 0; i < 8; ++i) coords += std::string(i ? "," : "") + "(" + num(c[size_t(i)].x) + "," + num(c[size_t(i)].y) + "," + num(c[size_t(i)].z) + ")";
    for (int f = 0; f < 6; ++f) {
        const int* q = kBoxFaces[f];
        tris += std::string(f ? "," : "") + "(" + std::to_string(q[0] + 1) + "," + std::to_string(q[1] + 1) + "," + std::to_string(q[2] + 1) + "),(" + std::to_string(q[0] + 1) + "," +
                std::to_string(q[2] + 1) + "," + std::to_string(q[3] + 1) + ")";
        d += "#" + std::to_string(560 + f) + "=IFCINDEXEDPOLYGONALFACE((" + std::to_string(q[0] + 1) + "," + std::to_string(q[1] + 1) + "," + std::to_string(q[2] + 1) + "," +
             std::to_string(q[3] + 1) + "));\n";
        polys += (f ? ",#" : "#") + std::to_string(560 + f);
    }
    d += "#550=IFCCARTESIANPOINTLIST3D((" + coords + "));\n#551=IFCTRIANGULATEDFACESET(#550,$,.T.,(" + tris + "),$);\n";
    d += "#552=IFCBUILDINGELEMENTPROXY(" + G(552) + ",$,'Triangles',$,$,#331,#553,$,$);\n#553=IFCPRODUCTDEFINITIONSHAPE($,$,(#554));\n";
    d += "#554=IFCSHAPEREPRESENTATION(#5,'Body','Tessellation',(#551));\n";
    d += "#570=IFCPOLYGONALFACESET(#550,.T.,(" + polys + "),$);\n";
    d += "#572=IFCBUILDINGELEMENTPROXY(" + G(572) + ",$,'Polygon set',$,$,#331,#573,$,$);\n#573=IFCPRODUCTDEFINITIONSHAPE($,$,(#574));\n";
    d += "#574=IFCSHAPEREPRESENTATION(#5,'Body','Tessellation',(#570));\n";
    d += "#580=IFCTRIANGULATEDFACESET(#550,$,.F.,((1,2,3),(5,6,7)),$);\n";
    d += "#582=IFCBUILDINGELEMENTPROXY(" + G(582) + ",$,'Open',$,$,#331,#583,$,$);\n#583=IFCPRODUCTDEFINITIONSHAPE($,$,(#584));\n";
    d += "#584=IFCSHAPEREPRESENTATION(#5,'Body','Tessellation',(#580));\n";
    // An element with only an axis, and one of a kind this version does not read.
    d += "#590=IFCBEAM(" + G(590) + ",$,'Axis only',$,$,#331,#591,$,$);\n#591=IFCPRODUCTDEFINITIONSHAPE($,$,(#592));\n";
    d += "#592=IFCSHAPEREPRESENTATION(#5,'Axis','Curve3D',(#593));\n#593=IFCPOLYLINE((#500,#501));\n";
    d += "#595=IFCBEAM(" + G(595) + ",$,'Exact',$,$,#331,#596,$,$);\n#596=IFCPRODUCTDEFINITIONSHAPE($,$,(#597));\n";
    d += "#597=IFCSHAPEREPRESENTATION(#5,'Body','AdvancedBrep',(#598));\n#598=IFCADVANCEDBREP(#540);\n";
    const dn::IfcReadResult r = read(d);
    CHECK(r.ok && r.pieces.size() == 4 && r.products == 4 && r.noBody == 1 && r.failed == 1 && r.skipped.size() == 1);
    const dn::IfcPiece *a = named(r, "Polygons"), *b = named(r, "Triangles"), *p = named(r, "Polygon set"), *o = named(r, "Open");
    CHECK(a && b && p && o);
    if (a && b && p && o) {
        const ON_Brep* ab = ON_Brep::Cast(a->geometry.get());
        const ON_Brep* pb = ON_Brep::Cast(p->geometry.get());
        const ON_Mesh* bm = ON_Mesh::Cast(b->geometry.get());
        const ON_Mesh* om = ON_Mesh::Cast(o->geometry.get());
        CHECK(ab && ab->IsValid() && ab->IsSolid() && ab->m_F.Count() == 6 && near(volumeOf(ab), 1e8));
        CHECK(pb && pb->IsValid() && pb->IsSolid() && pb->m_F.Count() == 6 && near(volumeOf(pb), 1e8));
        CHECK(bm && bm->IsValid() && bm->IsClosed() && bm->FaceCount() == 12 && near(volumeOf(bm), 1e8));
        CHECK(om && om->FaceCount() == 2 && !om->IsClosed());
        CHECK(boxIs(boxOf(ab), P(0, 0, 0), P(1000, 500, 200)) && boxIs(boxOf(bm), P(0, 0, 0), P(1000, 500, 200)));
    }
}

TEST(ifc_read_outlines)
{
    // Four extrusions whose outline's area is known: an I section, a tube, a stadium with a square hole (lines and arcs
    // by index) and a half disc (a line and a trimmed circle as a composite curve).
    std::string d = prelude() + "#331=IFCLOCALPLACEMENT(#15,#6);\n";
    auto element = [&](int id, const char* cls, const char* name, const std::string& profile, double depth) {
        const std::string n = std::to_string(id);
        d += "#" + n + "=" + cls + "(" + G(id) + ",$,'" + name + "',$,$,#331,#" + std::to_string(id + 1) + ",$,$);\n";
        d += "#" + std::to_string(id + 1) + "=IFCPRODUCTDEFINITIONSHAPE($,$,(#" + std::to_string(id + 2) + "));\n";
        d += "#" + std::to_string(id + 2) + "=IFCSHAPEREPRESENTATION(#5,'Body','SweptSolid',(#" + std::to_string(id + 3) + "));\n";
        d += "#" + std::to_string(id + 3) + "=IFCEXTRUDEDAREASOLID(#" + std::to_string(id + 4) + ",#6,#8," + num(depth) + ");\n";
        d += "#" + std::to_string(id + 4) + "=" + profile + ";\n";
    };
    element(600, "IFCCOLUMN", "I section", "IFCISHAPEPROFILEDEF(.AREA.,$,#114,200.,400.,10.,15.,$,$,$)", 3000);
    element(610, "IFCCOLUMN", "Tube", "IFCCIRCLEHOLLOWPROFILEDEF(.AREA.,$,#114,100.,10.)", 1000);
    element(620, "IFCSLAB", "Stadium", "IFCARBITRARYPROFILEDEFWITHVOIDS(.AREA.,$,#630,(#632))", 100);
    d += "#630=IFCINDEXEDPOLYCURVE(#631,(IFCLINEINDEX((1,2)),IFCARCINDEX((2,3,4)),IFCLINEINDEX((4,5)),IFCARCINDEX((5,6,1))),.F.);\n";
    d += "#631=IFCCARTESIANPOINTLIST2D(((0.,0.),(1000.,0.),(1500.,500.),(1000.,1000.),(0.,1000.),(-500.,500.)));\n";
    d += "#632=IFCPOLYLINE((#633,#634,#635,#636,#633));\n#633=IFCCARTESIANPOINT((200.,200.));\n#634=IFCCARTESIANPOINT((400.,200.));\n";
    d += "#635=IFCCARTESIANPOINT((400.,400.));\n#636=IFCCARTESIANPOINT((200.,400.));\n";
    element(640, "IFCSLAB", "Half disc", "IFCARBITRARYCLOSEDPROFILEDEF(.AREA.,$,#650)", 10);
    d += "#650=IFCCOMPOSITECURVE((#651,#652),.F.);\n#651=IFCCOMPOSITECURVESEGMENT(.CONTINUOUS.,.T.,#653);\n#652=IFCCOMPOSITECURVESEGMENT(.CONTINUOUS.,.T.,#656);\n";
    d += "#653=IFCPOLYLINE((#654,#655));\n#654=IFCCARTESIANPOINT((-500.,0.));\n#655=IFCCARTESIANPOINT((500.,0.));\n";
    d += "#656=IFCTRIMMEDCURVE(#657,(IFCPARAMETERVALUE(0.)),(IFCPARAMETERVALUE(3.14159265358979)),.T.,.PARAMETER.);\n#657=IFCCIRCLE(#114,500.);\n";
    const dn::IfcReadResult r = read(d);
    CHECK(r.ok && r.pieces.size() == 4 && r.failed == 0 && r.skipped.empty());
    const dn::IfcPiece *i = named(r, "I section"), *t = named(r, "Tube"), *s = named(r, "Stadium"), *h = named(r, "Half disc");
    CHECK(i && t && s && h);
    if (i && t && s && h) {
        CHECK(near(volumeOf(i->geometry.get()), (2 * 200.0 * 15 + 370.0 * 10) * 3000));
        CHECK(near(volumeOf(t->geometry.get()), kPi * (100.0 * 100 - 90.0 * 90) * 1000, 1e-5));
        CHECK(near(volumeOf(s->geometry.get()), (1e6 + kPi * 500 * 500 - 200.0 * 200) * 100, 1e-5));
        CHECK(near(volumeOf(h->geometry.get()), kPi * 500 * 500 / 2 * 10, 1e-5));
        CHECK(ON_Brep::Cast(i->geometry.get()) && ON_Brep::Cast(i->geometry.get())->m_F.Count() == 14);
    }
}

TEST(ifc_import_units_layers_and_user_text)
{
    // The wall in a file in meters (4 x 0.2 x 3), into a model in millimeters; then a file in inches.
    std::string text = prelude("IFCSIUNIT(*,.LENGTHUNIT.,$,.METRE.)") + wall();
    for (const auto& [from, to] : std::vector<std::pair<std::string, std::string>>{{"4000.,200.", "4.,0.2"}, {"#8,3000.)", "#8,3.)"}, {",3000.);", ",3.);"}, {"(0.,0.,3000.)", "(0.,0.,3.)"}})
        for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
    text += "#130=IFCRELCONTAINEDINSPATIALSTRUCTURE(" + G(130) + ",$,$,$,(#100),#19);\n";
    text += "#140=IFCPROPERTYSET(" + G(140) + ",$,'Pset_WallCommon',$,(#141));\n#141=IFCPROPERTYSINGLEVALUE('IsExternal',$,IFCBOOLEAN(.F.),$);\n";
    text += "#144=IFCRELDEFINESBYPROPERTIES(" + G(144) + ",$,$,$,(#100),#140);\n";
    text += "#190=IFCSPACE(" + G(190) + ",$,'101',$,$,#101,#191,'Office',.ELEMENT.,.INTERNAL.,$);\n#191=IFCPRODUCTDEFINITIONSHAPE($,$,(#192));\n";
    text += "#192=IFCSHAPEREPRESENTATION(#5,'Body','SweptSolid',(#193));\n#193=IFCEXTRUDEDAREASOLID(#194,#6,#8,2.5);\n#194=IFCRECTANGLEPROFILEDEF(.AREA.,$,#114,3.,3.);\n";
    text += "#195=IFCRELAGGREGATES(" + G(195) + ",$,$,$,#19,(#190));\n";
    const std::string path = scratch("dnurbs_test_units.ifc");
    writeText(path, ifcText(text));
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    std::vector<dn::ObjectId> ids;
    std::string report;
    CHECK(dn::importIfc(doc, path, ON_Xform::IdentityTransformation, ids, report));
    CHECK(ids.size() == 2);
    CHECK(report.find("Imported 2 elements from dnurbs_test_units.ifc (IFC4, written by Test writer)") != std::string::npos);
    CHECK(report.find("1 IfcWallStandardCase") != std::string::npos && report.find("1 IfcSpace") != std::string::npos);
    CHECK(report.find("The file is in meters, the model in millimeters: every length was converted (1 meter = 1000 millimeters).") != std::string::npos);
    CHECK(report.find("Storeys: Ground at 0, First at 3000.") != std::string::npos);
    CHECK(report.find("1 space (IfcSpace) is on the Space sublayers, which are switched off") != std::string::npos);
    if (ids.size() == 2) {
        const dn::Object* w = doc.find(ids[0]);
        CHECK(w && w->name == "Wall A" && near(volumeOf(w->geometry.get()), 4000.0 * 200 * 3000));
        // The wall stands on the storey First (its placement is the storey's Ground one in this file: at z 0).
        CHECK(boxIs(boxOf(w->geometry.get()), P(-2000, -100, 0), P(2000, 100, 3000), 1e-5));
        CHECK(userText(*w, "ifc_class") == "IfcWallStandardCase" && userText(*w, "ifc_storey") == "First" && userText(*w, "ifc_storey_elevation") == "3000");
        CHECK(userText(*w, "ifc_guid") == G(100).substr(1, 22) && userText(*w, "ifc_type") == "Basic 200" && userText(*w, "ifc_tag") == "TAG-7");
        CHECK(userText(*w, "Pset_WallCommon.IsExternal") == "false");
        const auto& layers = doc.layers();
        const dn::Layer& wl = layers[size_t(w->layer)];
        CHECK(wl.name == "Wall" && wl.parent >= 0 && layers[size_t(wl.parent)].name == "First" && wl.visible);
        const dn::Object* s = doc.find(ids[1]);
        CHECK(s && s->name == "101" && near(volumeOf(s->geometry.get()), 3000.0 * 3000 * 2500));
        const dn::Layer& sl = layers[size_t(s->layer)];
        CHECK(sl.name == "Space" && !sl.visible && sl.parent == wl.parent);
    }
    std::filesystem::remove(path);

    // Inches (a unit by its size in meters): a 100 inch cube.
    std::string in = prelude("IFCCONVERSIONBASEDUNIT(#30,.LENGTHUNIT.,'inch',#31)");
    in += "#30=IFCDIMENSIONALEXPONENTS(1,0,0,0,0,0,0);\n#31=IFCMEASUREWITHUNIT(IFCLENGTHMEASURE(0.0254),#32);\n#32=IFCSIUNIT(*,.LENGTHUNIT.,$,.METRE.);\n";
    in += "#331=IFCLOCALPLACEMENT(#15,#6);\n#600=IFCCOLUMN(" + G(600) + ",$,'Cube',$,$,#331,#601,$,$);\n#601=IFCPRODUCTDEFINITIONSHAPE($,$,(#602));\n";
    in += "#602=IFCSHAPEREPRESENTATION(#5,'Body','SweptSolid',(#603));\n#603=IFCEXTRUDEDAREASOLID(#604,#6,#8,100.);\n#604=IFCRECTANGLEPROFILEDEF(.AREA.,$,#114,100.,100.);\n";
    writeText(path, ifcText(in, "IFC2X3"));
    dn::Document mm;
    mm.setUnits(ON::LengthUnitSystem::Millimeters);
    ids.clear();
    CHECK(dn::importIfc(mm, path, ON_Xform::IdentityTransformation, ids, report) && ids.size() == 1);
    CHECK(report.find("(IFC2X3") != std::string::npos && report.find("1 inch = 25.4 millimeters") != std::string::npos);
    if (ids.size() == 1) CHECK(near(volumeOf(mm.find(ids[0])->geometry.get()), 2540.0 * 2540 * 2540) && boxIs(boxOf(mm.find(ids[0])->geometry.get()), P(-1270, -1270, 0), P(1270, 1270, 2540), 1e-5));
    std::filesystem::remove(path);
}

TEST(ifc_import_refusals_leave_the_model_alone)
{
    dn::Document doc;
    doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const size_t objects = doc.objects().size(), layers = doc.layers().size();
    std::vector<dn::ObjectId> ids;
    std::string report;
    const std::string path = scratch("dnurbs_test_refused.ifc");
    std::filesystem::remove(path);
    CHECK(!dn::importIfc(doc, path, ON_Xform::IdentityTransformation, ids, report) && report.find("There is no file") != std::string::npos);
    writeText(path, "");
    CHECK(!dn::importIfc(doc, path, ON_Xform::IdentityTransformation, ids, report) && report.find("is empty (0 bytes)") != std::string::npos);
    writeText(path, "this is not an ifc file at all\n");
    CHECK(!dn::importIfc(doc, path, ON_Xform::IdentityTransformation, ids, report) && report.find("does not begin with ISO-10303-21") != std::string::npos);
    const std::string whole = ifcText(prelude() + wall());
    writeText(path, whole.substr(0, whole.size() / 2));
    CHECK(!dn::importIfc(doc, path, ON_Xform::IdentityTransformation, ids, report) && report.find("cut off") != std::string::npos);
    writeText(path, ifcText(prelude(), "AUTOMOTIVE_DESIGN"));
    CHECK(!dn::importIfc(doc, path, ON_Xform::IdentityTransformation, ids, report) && report.find("not IFC") != std::string::npos);
    writeText(path, ifcText(prelude()));
    CHECK(!dn::importIfc(doc, path, ON_Xform::IdentityTransformation, ids, report) && report.find("no element with a body") != std::string::npos);
    CHECK(ids.empty() && doc.objects().size() == objects && doc.layers().size() == layers);
    // A file whose properties use the program's own keys: the element comes in, the keys do not.
    std::string d = prelude() + wall();
    d += "#140=IFCPROPERTYSET(" + G(140) + ",$,'dnurbs',$,(#141));\n#141=IFCPROPERTYSINGLEVALUE('room_volume',$,IFCLABEL('0123'),$);\n";
    d += "#142=IFCPROPERTYSET(" + G(142) + ",$,'Sophicfire_UserText',$,(#143,#144,#145));\n#143=IFCPROPERTYSINGLEVALUE('dnurbs.room_volume',$,IFCLABEL('0123'),$);\n";
    d += "#144=IFCPROPERTYSINGLEVALUE('ifc_class',$,IFCLABEL('IfcRoof'),$);\n#145=IFCPROPERTYSINGLEVALUE('note',$,IFCLABEL('kept'),$);\n";
    d += "#146=IFCRELDEFINESBYPROPERTIES(" + G(146) + ",$,$,$,(#100),#140);\n#147=IFCRELDEFINESBYPROPERTIES(" + G(147) + ",$,$,$,(#100),#142);\n";
    writeText(path, ifcText(d));
    CHECK(dn::importIfc(doc, path, ON_Xform::IdentityTransformation, ids, report) && ids.size() == 1);
    if (ids.size() == 1) {
        const dn::Object* w = doc.find(ids[0]);
        CHECK(userText(*w, "dnurbs.room_volume") == "(none)" && userText(*w, "ifc_class") == "IfcWallStandardCase" && userText(*w, "note") == "kept");
        doc.beginUndo("check");
        doc.endUndo();  // what follows every step (room volumes are refreshed): the wall is still there
        CHECK(doc.find(ids[0]) != nullptr);
    }
    std::filesystem::remove(path);
    CHECK(dn::isIfcFile("/a/b/House.IFC") && dn::isIfcFile("x.ifc") && !dn::isIfcFile("x.ifcx") && !dn::isIfcFile("x.step"));
}

TEST(ifc_export_building_objects_and_back)
{
    // A house of four walls on three levels with a door, a window and a slab: written, read back by the export itself,
    // then imported into a new model.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    doc.beginUndo("setup");
    const auto levels = dn::arch::addLevels(doc, 3, 0, 3000);
    const auto walls = dn::arch::addWalls(doc, {P(0, 0), P(10000, 0), P(10000, 6000), P(0, 6000)}, true, J("{\"thickness\": 200}"));
    const dn::ObjectId door = dn::arch::addOpening(doc, dn::arch::Kind::Door, walls[0], J("{\"along\": 3000}"), std::nullopt);
    const dn::ObjectId window = dn::arch::addOpening(doc, dn::arch::Kind::Window, walls[1], J("{\"sill\": 900}"), std::nullopt);
    const dn::ObjectId slab = dn::arch::create(doc, dn::arch::Kind::Slab, J("{\"level\": \"Level 2\"}"), {P(0, 0), P(10000, 0), P(10000, 6000), P(0, 6000)});
    const dn::ObjectId room = dn::arch::create(doc, dn::arch::Kind::Room, J("{\"name\": \"Hall\"}"), {P(100, 100), P(9900, 100), P(9900, 5900), P(100, 5900)});
    doc.endUndo();
    CHECK(levels.size() == 3 && walls.size() == 4 && door && window && slab && room);
    doc.setObjectName(walls[0], "\xE5\x8D\x97\xE5\xA2\x99 South");  // 南墙 South
    double wallVolume = 0;
    for (dn::ObjectId id : walls) wallVolume += volumeOf(doc.find(id)->geometry.get());
    const double slabVolume = volumeOf(doc.find(slab)->geometry.get());
    CHECK(wallVolume > 0 && slabVolume > 0);

    for (const char* schema : {"IFC4", "IFC2X3"}) {
        const std::string path = scratch("dnurbs_test_house.ifc");
        dn::IfcWriteOptions o;
        o.schema = schema;
        const dn::IfcExportResult r = exportKept(doc, allIds(doc), path, o);
        if (!r.differences.empty() || !r.ok) std::printf("  %s\n", r.report.c_str());
        CHECK(r.ok && r.checked && r.differences.empty() && r.report.find("it matches") != std::string::npos);
        CHECK(r.elements == 8 && r.storeys == 3 && r.levels == 3 && r.schema == schema);
        CHECK(r.classes.count("IfcWall") && r.classes.at("IfcWall") == 4 && r.classes.count("IfcDoor") && r.classes.count("IfcWindow") && r.classes.count("IfcSlab"));
        CHECK(r.classes.count("IfcSpace") && r.classes.at("IfcSpace") == 1 && r.leftOut == 0);  // the room: a space with its volume
        CHECK(r.report.find(std::string("(") + schema + ", millimeters") != std::string::npos && r.report.find("Level 1 at 0, Level 2 at 3000, Level 3 at 6000") != std::string::npos);
        const std::string text = slurp(path);
        CHECK(text.find(std::string("FILE_SCHEMA(('") + schema + "'))") != std::string::npos && text.find("IFCSIUNIT(*,.LENGTHUNIT.,.MILLI.,.METRE.)") != std::string::npos);
        CHECK(text.find("\\X2\\53575899\\X0\\ South") != std::string::npos && text.find("'Sophicfire'") != std::string::npos);
        CHECK(text.find("IFCSLAB(") != std::string::npos && text.find(",.FLOOR.)") != std::string::npos);

        dn::Document other;
        other.setUnits(ON::LengthUnitSystem::Millimeters);
        std::vector<dn::ObjectId> ids;
        std::string report;
        CHECK(dn::importIfc(other, path, ON_Xform::IdentityTransformation, ids, report));
        CHECK(report.find("Imported 8 elements") != std::string::npos && report.find("4 IfcWall") != std::string::npos && report.find("1 IfcSpace") != std::string::npos);
        double wallsBack = 0, slabBack = 0, spaceBack = 0;
        std::string spaceName;
        std::set<std::string> storeys, classes;
        bool southNamed = false, thickness = false;
        for (dn::ObjectId id : ids) {
            const dn::Object* ob = other.find(id);
            const std::string cls = userText(*ob, "ifc_class");
            classes.insert(cls);
            storeys.insert(userText(*ob, "ifc_storey"));
            if (cls == "IfcWall") wallsBack += volumeOf(ob->geometry.get());
            if (cls == "IfcSlab") slabBack += volumeOf(ob->geometry.get());
            if (cls == "IfcSpace") spaceBack += volumeOf(ob->geometry.get()), spaceName = ob->name;
            for (const auto& [k, v] : ob->userStrings) CHECK(k.rfind("dnurbs.", 0) != 0);
            southNamed = southNamed || ob->name == "\xE5\x8D\x97\xE5\xA2\x99 South";
            thickness = thickness || (cls == "IfcWall" && userText(*ob, "Sophicfire.thickness") == "200" && userText(*ob, "Sophicfire.kind") == "wall");
        }
        CHECK(near(wallsBack, wallVolume) && near(slabBack, slabVolume));
        CHECK(spaceName == "Hall" && spaceBack > 9800.0 * 5800 * 2000 && spaceBack < 9800.0 * 5800 * 4000);
        CHECK(classes.count("IfcWall") && classes.count("IfcDoor") && classes.count("IfcWindow") && classes.count("IfcSlab"));
        CHECK(storeys.count("Level 1") && storeys.count("Level 2") && !storeys.count("(none)"));
        CHECK(southNamed && thickness);
        std::filesystem::remove(path);
    }
}

TEST(ifc_export_every_kind_of_building_object)
{
    // A stair, a roof, a round column, a beam between two columns and a curtain wall beside the house's walls: each
    // written as its own class, and the file reads back the same (the roof's slanted faces, the stair's steps).
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::CommandRunner run(doc);
    doc.beginUndo("setup");
    dn::arch::addLevels(doc, 2, 0, 3000);
    const auto walls = dn::arch::addWalls(doc, {P(0, 0), P(10000, 0), P(10000, 6000), P(0, 6000)}, true, J("{\"thickness\": 200}"));
    const dn::ObjectId stair = dn::arch::create(doc, dn::arch::Kind::Stair, J("{\"width\": 1000}"), {P(1000, 1000), P(4000, 1000)});
    const dn::ObjectId roof = dn::arch::create(doc, dn::arch::Kind::Roof, J("{\"type\": \"gable\", \"level\": \"Level 2\"}"), {P(0, 0), P(10000, 0), P(10000, 6000), P(0, 6000)});
    const dn::ObjectId round = dn::arch::create(doc, dn::arch::Kind::Column, J("{\"section\": \"round\", \"width\": 500}"), {P(15000, 0)});
    const dn::ObjectId c1 = dn::arch::create(doc, dn::arch::Kind::Column, J("{\"width\": 400, \"depth\": 400}"), {P(20000, 0)});
    const dn::ObjectId c2 = dn::arch::create(doc, dn::arch::Kind::Column, J("{\"width\": 400, \"depth\": 400}"), {P(26000, 0)});
    doc.endUndo();
    CHECK(walls.size() == 4 && stair && roof && round && c1 && c2);
    doc.setSelection({c1, c2});
    for (const char* t : {"ArchBeam", "Width=300", "Depth=600", ""}) run.typed(t);
    int beams = 0;
    for (const auto& o : doc.objects()) beams += dn::arch::kindOf(o) == dn::arch::Kind::Beam;
    CHECK(beams == 1);
    const std::string path = scratch("dnurbs_test_kinds.ifc");
    for (const char* schema : {"IFC4", "IFC2X3"}) {
        dn::IfcWriteOptions o;
        o.schema = schema;
        const dn::IfcExportResult r = exportKept(doc, allIds(doc), path, o);
        if (!r.differences.empty() || !r.ok) std::printf("  %s\n", r.report.c_str());
        CHECK(r.ok && r.differences.empty() && r.leftOut == 0);
        CHECK(r.classes.count("IfcStair") && r.classes.count("IfcRoof") && r.classes.count("IfcBeam") && r.classes.count("IfcColumn") && r.classes.at("IfcColumn") == 3 &&
              r.classes.count("IfcWall") && r.classes.at("IfcWall") == 4);
        const std::string text = slurp(path);
        CHECK(text.find("IFCSTAIR(") != std::string::npos && text.find("IFCROOF(") != std::string::npos && text.find("IFCBEAM(") != std::string::npos);
        dn::Document other;
        other.setUnits(ON::LengthUnitSystem::Millimeters);
        std::vector<dn::ObjectId> ids;
        std::string report;
        CHECK(dn::importIfc(other, path, ON_Xform::IdentityTransformation, ids, report));
        std::map<std::string, double> volume;
        for (dn::ObjectId id : ids) volume[userText(*other.find(id), "ifc_class")] += volumeOf(other.find(id)->geometry.get());
        for (const auto& [id, cls] : std::vector<std::pair<dn::ObjectId, const char*>>{{stair, "IfcStair"}, {roof, "IfcRoof"}}) {
            const double v = volumeOf(doc.find(id)->geometry.get());
            CHECK(v > 0 && near(volume[cls], v));
        }
    }
    std::filesystem::remove(path);
}

// A building made by rule (BuildingFromMass): each piece says which part of the building it is and which storey, and the
// file says the same: walls, slabs, windows, stairs ... instead of proxies, a balcony in the storey it belongs to though
// it hangs below that storey's floor.
TEST(ifc_export_building_from_mass)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    doc.setAbsoluteTolerance(0.001);
    const ON_3dPoint corners[8] = {P(0, 0), P(27, 0), P(27, 16), P(0, 16), P(0, 0, 16.2), P(27, 0, 16.2), P(27, 16, 16.2), P(0, 16, 16.2)};
    const std::unique_ptr<ON_Brep> box(ON_BrepBox(corners));
    CHECK(box != nullptr);
    doc.beginUndo("setup");
    const dn::ObjectId mass = doc.add(*box, 0);
    dn::arch::massbuilding::Options mo;
    mo.function = "residential", mo.facade = "windows", mo.structure = "none", mo.storeys = 5;
    const auto made = dn::arch::massbuilding::make(doc, {mass}, mo);
    doc.endUndo();
    if (!made.ok || made.storeys != 5) std::printf("  %d storeys: %s %s\n", made.storeys, made.why.c_str(), made.said.c_str());
    if (!made.ok || made.storeys != 5) std::printf("  %d storeys: %s %s\n", made.storeys, made.why.c_str(), made.said.c_str());
    CHECK(made.ok && made.storeys == 5);

    std::vector<dn::ObjectId> pieces;
    std::map<std::string, int> parts;
    for (const dn::Object& o : doc.objects())
        if (const std::string part = userText(o, "building.part"); part != "(none)") pieces.push_back(o.id), ++parts[part];
    CHECK(parts["balcony"] > 0 && parts["slab"] == 6 && parts["wall"] == 5 && parts["glass"] == 5 && parts["stair"] == 4 && parts["core"] >= 5 && parts["partition"] > 0);

    for (const char* schema : {"IFC4", "IFC2X3"}) {
        const std::string path = scratch("dnurbs_test_mass_building.ifc");
        dn::IfcWriteOptions o;
        o.schema = schema;
        const dn::IfcExportResult r = exportKept(doc, pieces, path, o);
        if (!r.ok || !r.differences.empty()) std::printf("  %s\n", r.report.c_str());
        CHECK(r.ok && r.checked && r.differences.empty() && r.storeys == 5 && r.elements == int(pieces.size()));
        if (r.classes.count("IfcBuildingElementProxy")) std::printf("  %s\n", r.report.c_str());
        CHECK(!r.classes.count("IfcBuildingElementProxy"));
        CHECK(r.classes.count("IfcWall") && r.classes.count("IfcWindow") && r.classes.at("IfcWindow") == 5 && r.classes.count("IfcStair") && r.classes.at("IfcStair") == 4);
        const std::string text = slurp(path);
        CHECK(text.find(",.FLOOR.)") != std::string::npos && (text.find(".PARTITIONING.") != std::string::npos) == (std::string(schema) == "IFC4"));

        dn::Document other;
        other.setUnits(ON::LengthUnitSystem::Meters);
        std::vector<dn::ObjectId> ids;
        std::string report;
        CHECK(dn::importIfc(other, path, ON_Xform::IdentityTransformation, ids, report) && ids.size() >= pieces.size());  // (a storey's windows come in one by one)
        int wrong = 0;
        std::set<std::string> balconies;
        for (dn::ObjectId id : ids) {
            const dn::Object& ob = *other.find(id);
            const std::string part = userText(ob, "building.part"), cls = userText(ob, "ifc_class"), kind = userText(ob, "building.kind");
            const int storey = std::atoi(userText(ob, "building.storey").c_str());
            wrong += userText(ob, "ifc_storey") != std::to_string(std::min(storey, 4) + 1) + "F";
            if (part == "balcony") balconies.insert(userText(ob, "ifc_storey"));
            if (part == "slab" && kind == "floor") CHECK(cls == "IfcSlab");
            if (part == "balcony") CHECK(cls == "IfcSlab" || cls == "IfcRailing");
            if (part == "wall" && kind == "wall") CHECK(cls == "IfcWall");
            if (part == "partition") CHECK(cls == "IfcWall" && userText(ob, "ifc_type") == kind);
        }
        CHECK(int(balconies.size()) == parts["balcony"] && !balconies.count("1F") && wrong == 0);
        std::filesystem::remove(path);
    }

    // A class or a storey given in user text comes before what the piece says.
    doc.beginUndo("text");
    auto us = doc.find(pieces[0])->userStrings;
    us.push_back({"ifc_class", "IfcFooting"}), us.push_back({"ifc_storey", "3F"});
    doc.setObjectUserStrings(pieces[0], us);
    doc.endUndo();
    const std::string path = scratch("dnurbs_test_mass_building_own.ifc");
    const dn::IfcExportResult r = exportKept(doc, pieces, path, {});
    CHECK(r.ok && r.classes.count("IfcFooting") && r.classes.at("IfcFooting") == 1);
    std::filesystem::remove(path);
}

// One mesh of two boxes that share an edge, turned inside out (as the members of a frame could be): two closed solids with
// their faces outward in the file, and the volume read back is the one written.
TEST(ifc_export_mesh_of_solids_that_touch)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    ON_Mesh mesh;
    for (int b = 0; b < 2; ++b) {
        const double x = b * 2.0, y = b * 2.0;
        const int at = mesh.m_V.Count();
        for (int i = 0; i < 8; ++i) mesh.m_V.Append(ON_3fPoint(float(x + (i & 1) * 2), float(y + ((i >> 1) & 1) * 2), float((i >> 2) * 3)));
        const int f[6][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 5, 7, 3}};  // looking inward
        for (const auto& q : f) mesh.SetQuad(mesh.m_F.Count(), at + q[0], at + q[1], at + q[2], at + q[3]);
    }
    const dn::ObjectId id = doc.add(mesh, 0);
    for (const char* schema : {"IFC4", "IFC2X3"}) {
        const std::string path = scratch("dnurbs_test_touching.ifc");
        dn::IfcWriteOptions o;
        o.schema = schema;
        const dn::IfcExportResult r = exportKept(doc, {id}, path, o);
        if (!r.ok || !r.differences.empty()) std::printf("  %s\n", r.report.c_str());
        CHECK(r.ok && r.checked && r.differences.empty() && r.elements == 1 && near(r.volume, 24));
        std::filesystem::remove(path);
    }
}

// A building in a style (ArchStyle): its pieces carry their part and storey as attributes, and the model has no levels:
// the file's storeys are the building's, each at its floor.
namespace {
void styledBuilding(const char* style)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    doc.setAbsoluteTolerance(0.001);
    const ON_3dPoint corners[8] = {P(0, 0), P(24, 0), P(24, 15), P(0, 15), P(0, 0, 14), P(24, 0, 14), P(24, 15, 14), P(0, 15, 14)};
    const std::unique_ptr<ON_Brep> box(ON_BrepBox(corners));
    dn::CommandRunner run{doc};
    doc.setSelection({doc.add(*box, 0)});
    run.start("ArchStyle", std::string("Style=") + style + " Typology=Keep");
    CHECK(!run.active());
    std::vector<dn::ObjectId> pieces;
    int storeys = 0;
    for (const dn::Object& o : doc.objects())
        if (o.name.rfind("Building 1 / ", 0) == 0) pieces.push_back(o.id), storeys = std::max(storeys, std::atoi(o.name.c_str() + 13));
    CHECK(pieces.size() > 10 && storeys >= 3);
    const std::string path = scratch("dnurbs_test_styled_building.ifc");
    const dn::IfcExportResult r = exportKept(doc, pieces, path, {});
    if (!r.ok || !r.differences.empty()) std::printf("  %s\n", r.report.c_str());
    CHECK(r.ok && r.checked && r.differences.empty() && r.levels == 0 && r.storeys >= storeys);
    CHECK(r.classes.count("IfcWall") && r.classes.count("IfcSlab") && r.classes.count("IfcRoof"));
    dn::Document other;
    other.setUnits(ON::LengthUnitSystem::Meters);
    std::vector<dn::ObjectId> ids;
    std::string report;
    CHECK(dn::importIfc(other, path, ON_Xform::IdentityTransformation, ids, report));
    int wrong = 0;
    for (dn::ObjectId id : ids) {
        const dn::Object& ob = *other.find(id);  // "Building 1 / 2F / wall"
        const size_t from = ob.name.find(" / ") + 3;
        wrong += userText(ob, "ifc_storey") != ob.name.substr(from, ob.name.find(" / ", from) - from);
    }
    std::map<std::string, double> at;  // each storey's height, in the file
    for (dn::ObjectId id : ids) at[userText(*other.find(id), "ifc_storey")] = std::atof(userText(*other.find(id), "ifc_storey_elevation").c_str());
    for (int i = 2; i <= storeys; ++i) CHECK(at.at(std::to_string(i) + "F") > at.at(std::to_string(i - 1) + "F") + 2);
    if (at.count("RF")) CHECK(at["RF"] > at.at(std::to_string(storeys) + "F") + 2);
    if (wrong) std::printf("  %d in another storey\n%s\n", wrong, report.c_str());
    CHECK(wrong == 0);
    std::filesystem::remove(path);
}
}  // namespace
TEST(ifc_export_styled_building) { styledBuilding("modernist"); }
TEST(ifc_export_styled_building_roof_without_slab) { styledBuilding("classical"); }

TEST(ifc_export_plain_objects)
{
    // A box (flat faces: exact), a cylinder (curved: triangles), a mesh, a curve (left out); classes and properties from
    // user text; the ids kept from one export to the next.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    for (const char* t : {"Box", "0,0", "4,3", "2.5"}) run.typed(t);
    const dn::ObjectId box = doc.objects().back().id;
    for (const char* t : {"Cylinder", "10,0,0", "0.3", "3"}) run.typed(t);
    const dn::ObjectId cyl = doc.objects().back().id;
    ON_Mesh mesh;
    {
        const auto c = boxCorners(1, 1, 1);
        for (const auto& p : c) mesh.m_V.Append(ON_3fPoint(float(p.x + 20), float(p.y), float(p.z)));
        for (const auto& q : kBoxFaces) {
            ON_MeshFace& f = mesh.m_F.AppendNew();
            f.vi[0] = q[0], f.vi[1] = q[1], f.vi[2] = q[2], f.vi[3] = q[3];
        }
        mesh.ComputeVertexNormals();
    }
    const dn::ObjectId meshId = doc.add(mesh);
    const dn::ObjectId line = doc.add(ON_LineCurve(P(0, 20), P(5, 20)));
    doc.setObjectName(cyl, "Column C1");
    doc.setObjectUserStrings(cyl, {{"ifc_class", "IfcColumn"}, {"Pset_ColumnCommon.LoadBearing", "true"}, {"Pset_ColumnCommon.Reference", "C-30"}, {"note", "check 12.50"}, {"count", "7"},
                                   {"ifc_storey", "Podium"}, {"ifc_storey_elevation", "0"}, {"ifc_material", "Concrete C30"}, {"ifc_tag", "C1"}});
    doc.setObjectUserStrings(box, {{"ifc_class", "IfcLamp"}});
    doc.setObjectColor(box, ON_Color(200, 60, 20));  // its own colour: written; the others have only their layer's black: none written
    const std::string path = scratch("dnurbs_test_plain.ifc");
    const dn::IfcExportResult r = exportKept(doc, {box, cyl, meshId, line}, path);
    if (!r.differences.empty() || !r.ok) std::printf("  %s\n", r.report.c_str());
    CHECK(r.ok && r.differences.empty() && r.elements == 3 && r.exact == 1 && r.faceted == 1 && r.meshes == 1 && r.leftOut == 1);
    CHECK(r.classes.count("IfcLamp") && r.classes.count("IfcColumn") && r.classes.count("IfcBuildingElementProxy"));
    CHECK(r.report.find("(IFC4, meters,") != std::string::npos && r.report.find("Left out: 1 x a curve") != std::string::npos && r.report.find("it matches") != std::string::npos);
    CHECK(r.report.find("1 body as its own flat faces, exactly") != std::string::npos && r.report.find("1 curved body as triangles (medium") != std::string::npos);
    // The closed volume written: the box and the mesh exactly, the cylinder a little under (triangles inside the circle).
    const double exact = 4 * 3 * 2.5 + 1 + kPi * 0.3 * 0.3 * 3;
    CHECK(r.volume < exact && r.volume > exact - 0.01 * kPi * 0.3 * 0.3 * 3);
    const std::string text = slurp(path);
    CHECK(text.find("IFCSIUNIT(*,.LENGTHUNIT.,$,.METRE.)") != std::string::npos && text.find("IFCTRIANGULATEDFACESET(") != std::string::npos && text.find("IFCFACETEDBREP(") != std::string::npos);
    {
        size_t colours = 0;
        for (size_t at = text.find("IFCCOLOURRGB("); at != std::string::npos; at = text.find("IFCCOLOURRGB(", at + 1)) ++colours;
        CHECK(colours == 1);
    }
    CHECK(text.find("IFCMATERIAL('Concrete C30'") != std::string::npos && text.find("IFCBUILDINGSTOREY(") != std::string::npos && text.find("'Podium'") != std::string::npos);

    dn::Document other;
    other.setUnits(ON::LengthUnitSystem::Meters);
    std::vector<dn::ObjectId> ids;
    std::string report;
    CHECK(dn::importIfc(other, path, ON_Xform::IdentityTransformation, ids, report) && ids.size() == 3);
    const dn::Object* col = nullptr;
    const dn::Object* lamp = nullptr;
    for (dn::ObjectId id : ids) {
        const dn::Object* o = other.find(id);
        if (userText(*o, "ifc_class") == "IfcColumn") col = o;
        if (userText(*o, "ifc_class") == "IfcLamp") lamp = o;
    }
    CHECK(col && lamp);
    if (col && lamp) {
        CHECK(col->name == "Column C1" && userText(*col, "Pset_ColumnCommon.LoadBearing") == "true" && userText(*col, "Pset_ColumnCommon.Reference") == "C-30");
        CHECK(userText(*col, "note") == "check 12.50" && userText(*col, "count") == "7" && userText(*col, "ifc_storey") == "Podium");
        CHECK(userText(*col, "ifc_material") == "Concrete C30" && userText(*col, "ifc_tag") == "C1");
        CHECK(ON_Mesh::Cast(col->geometry.get()) && near(volumeOf(col->geometry.get()), kPi * 0.3 * 0.3 * 3, 0.01));
        CHECK(lamp->color.Red() == 200 && lamp->color.Green() == 60 && lamp->color.Blue() == 20 && col->color == ON_Color::UnsetColor);
        const ON_Brep* lb = ON_Brep::Cast(lamp->geometry.get());
        CHECK(lb && lb->IsSolid() && lb->m_F.Count() == 6 && near(volumeOf(lb), 30) && boxIs(boxOf(lb), P(0, 0, 0), P(4, 3, 2.5), 1e-9));
        // Written again from the imported model: the same ids.
        const std::string path2 = scratch("dnurbs_test_plain2.ifc");
        const dn::IfcExportResult r2 = exportKept(other, ids, path2);
        CHECK(r2.ok && r2.differences.empty());
        const std::string again = slurp(path2);
        CHECK(again.find("'" + userText(*col, "ifc_guid") + "'") != std::string::npos && again.find("'" + userText(*lamp, "ifc_guid") + "'") != std::string::npos);
        // IFC2X3 has no IfcLamp: written as the general class with the class asked for as its object type, and said.
        dn::IfcWriteOptions o;
        o.schema = "ifc2x3";
        const dn::IfcExportResult r3 = exportKept(other, ids, path2, o);
        CHECK(r3.ok && r3.differences.empty() && r3.classes.count("IfcFlowTerminal") && r3.report.find("IfcLamp as IfcFlowTerminal") != std::string::npos);
        CHECK(slurp(path2).find("IFCTRIANGULATEDFACESET") == std::string::npos);
        std::filesystem::remove(path2);
    }
    std::filesystem::remove(path);

    // Through the commands.
    doc.setSelection({box, cyl});
    for (const char* t : {"-Export", path.c_str()}) run.typed(t);
    CHECK(said.find("Exported 2 objects to dnurbs_test_plain.ifc (IFC4, meters") != std::string::npos && said.find("it matches") != std::string::npos);
    const size_t before = doc.objects().size();
    for (const char* t : {"-Import", path.c_str()}) run.typed(t);
    CHECK(said.find("Imported 2 elements from dnurbs_test_plain.ifc") != std::string::npos && doc.objects().size() == before + 2);
    doc.undo();
    CHECK(doc.objects().size() == before);
    std::filesystem::remove(path);

    // What cannot be written.
    dn::IfcWriteOptions bad;
    bad.schema = "IFC5";
    CHECK(!exportKept(doc, {box}, path, bad).ok && exportKept(doc, {box}, path, bad).report.find("IFC4 (the default) or IFC2X3") != std::string::npos);
    const dn::IfcExportResult none = exportKept(doc, {line}, path);
    CHECK(!none.ok && none.report.find("Nothing to write") != std::string::npos && none.report.find("a curve") != std::string::npos && !std::filesystem::exists(path));
}

TEST(ifc_read_assembly_and_its_parts)
{
    // A truss (an IfcElementAssembly with no body) on the First storey, at 1000,0 and turned a quarter: two chords placed
    // from it, and a node (an assembly in the assembly) with one plate; a wall beside it that is no part of anything.
    auto bar = [](int id, const char* cls, const char* name, const char* from, double up, double x, double y, double h) {
        const std::string n = std::to_string(id);
        auto ref = [&](int k) { return "#" + std::to_string(id + k); };
        std::string s = "#" + n + "=" + cls + "(" + G(id) + ",$,'" + name + "',$,$," + ref(1) + "," + ref(4) + ",$,$);\n";
        s += ref(1) + "=IFCLOCALPLACEMENT(" + from + "," + ref(2) + ");\n" + ref(2) + "=IFCAXIS2PLACEMENT3D(" + ref(3) + ",$,$);\n";
        s += ref(3) + "=IFCCARTESIANPOINT((0.,0.," + num(up) + "));\n";
        s += ref(4) + "=IFCPRODUCTDEFINITIONSHAPE($,$,(" + ref(5) + "));\n" + ref(5) + "=IFCSHAPEREPRESENTATION(#5,'Body','SweptSolid',(" + ref(6) + "));\n";
        s += ref(6) + "=IFCEXTRUDEDAREASOLID(" + ref(7) + ",#6,#8," + num(h) + ");\n" + ref(7) + "=IFCRECTANGLEPROFILEDEF(.AREA.,$,#114," + num(x) + "," + num(y) + ");\n";
        return s;
    };
    std::string d = prelude() + wall();
    d += "#200=IFCELEMENTASSEMBLY(" + G(200) + ",$,'Truss T1',$,'Truss',#201,$,'T-1',.SITE.,.TRUSS.);\n";
    d += "#201=IFCLOCALPLACEMENT(#20,#202);\n#202=IFCAXIS2PLACEMENT3D(#203,#8,#204);\n#203=IFCCARTESIANPOINT((1000.,0.,0.));\n#204=IFCDIRECTION((0.,1.,0.));\n";
    d += bar(210, "IFCMEMBER", "Chord", "#201", 0, 2000, 100, 100);
    d += bar(220, "IFCMEMBER", "Chord 2", "#201", 500, 2000, 100, 100);
    d += "#230=IFCELEMENTASSEMBLY(" + G(230) + ",$,'Node N1',$,$,#231,$,$,$,.USERDEFINED.);\n#231=IFCLOCALPLACEMENT(#201,#6);\n";
    d += bar(240, "IFCPLATE", "Gusset", "#231", 1000, 200, 200, 10);
    d += "#250=IFCRELAGGREGATES(" + G(250) + ",$,$,$,#200,(#210,#220,#230));\n";
    d += "#251=IFCRELAGGREGATES(" + G(251) + ",$,$,$,#230,(#240));\n";
    d += "#252=IFCRELCONTAINEDINSPATIALSTRUCTURE(" + G(252) + ",$,$,$,(#200,#100),#19);\n";
    const dn::IfcReadResult r = read(d);
    CHECK(r.ok && r.pieces.size() == 4 && r.products == 4 && r.noBody == 0 && r.failed == 0);
    CHECK(r.assemblies.size() == 2);
    if (r.assemblies.size() == 2) {
        const dn::IfcAssembly& truss = r.assemblies[0];
        const dn::IfcAssembly& node = r.assemblies[1];
        CHECK(truss.name == "Truss T1" && truss.type == "Truss" && truss.tag == "T-1" && truss.guid == G(200).substr(1, 22) && truss.parent == -1 && !truss.body && truss.parts == 2);
        CHECK(node.name == "Node N1" && node.parent == 0 && !node.body && node.parts == 1);
    }
    const dn::IfcPiece* chord = named(r, "Chord");
    const dn::IfcPiece* chord2 = named(r, "Chord 2");
    const dn::IfcPiece* gusset = named(r, "Gusset");
    const dn::IfcPiece* wallA = named(r, "Wall A");
    CHECK(chord && chord2 && gusset && wallA);
    if (chord && chord2 && gusset && wallA) {
        CHECK(chord->assembly == 0 && chord2->assembly == 0 && gusset->assembly == 1 && wallA->assembly == -1);
        // A part is in its assembly's storey (the plate through two assemblies), and stands where the assembly puts it:
        // the truss's X runs along the world's Y.
        CHECK(chord->storey == "First" && gusset->storey == "First" && wallA->storey == "First");
        CHECK(boxIs(boxOf(chord->geometry.get()), P(950, -1000, 3000), P(1050, 1000, 3100)));
        CHECK(boxIs(boxOf(chord2->geometry.get()), P(950, -1000, 3500), P(1050, 1000, 3600)));
        CHECK(boxIs(boxOf(gusset->geometry.get()), P(900, -100, 4000), P(1100, 100, 4010)));
    }

    // Imported: the truss's three parts are one group with its name; each part names its assembly.
    const std::string path = scratch("dnurbs_test_assembly_read.ifc");
    writeText(path, ifcText(d));
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    std::vector<dn::ObjectId> ids;
    std::string report;
    CHECK(dn::importIfc(doc, path, ON_Xform::IdentityTransformation, ids, report) && ids.size() == 4);
    CHECK(report.find("2 assemblies (IfcElementAssembly) came in as their parts, each a group") != std::string::npos);
    int inTruss = 0;
    for (dn::ObjectId id : ids) {
        const dn::Object* o = doc.find(id);
        if (o->name == "Wall A") {
            CHECK(o->groups.empty() && userText(*o, "ifc_assembly") == "(none)");
            continue;
        }
        ++inTruss;
        CHECK(o->groups.size() == 1 && o->groups[0].name == "Truss T1");  // (the node has one part: no group of its own)
        CHECK(userText(*o, "ifc_assembly") == (o->name == "Gusset" ? "Node N1" : "Truss T1"));
        CHECK(userText(*o, "ifc_assembly_guid") == (o->name == "Gusset" ? G(230) : G(200)).substr(1, 22));
    }
    CHECK(inTruss == 3);
    std::filesystem::remove(path);
}

TEST(ifc_export_block_instances_as_assemblies)
{
    // A block "Table": a top (a furniture element with its own name, colour and a property), four instances of the
    // block "Leg" (one box each) and a line. Two instances of Table, one of them turned and raised; a third that says
    // itself what it is (ifc_class IfcFurniture); a plain box.
    auto solid = [](double x, double y, double z, const ON_3dPoint& at) {
        std::vector<ON_3dPoint> c = boxCorners(x, y, z);
        for (ON_3dPoint& p : c) p += at - ON_3dPoint::Origin;
        return std::shared_ptr<ON_Brep>(ON_BrepBox(c.data()));
    };
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    dn::BlockDefinition leg;
    leg.id = ON_CreateId();
    leg.name = "Leg";
    {
        dn::BlockMember m;
        m.object.geometry = solid(0.1, 0.1, 0.7, P(0, 0, 0));
        leg.members = {m};
    }
    doc.setBlock(leg);
    dn::BlockDefinition table;
    table.id = ON_CreateId();
    table.name = "Table";
    {
        dn::BlockMember top;
        top.object.geometry = solid(1.2, 0.8, 0.05, P(0, 0, 0.7));
        top.object.name = "Top";
        top.object.color = ON_Color(150, 100, 50);
        top.object.userStrings = {{"ifc_class", "IfcFurniture"}, {"Finish.Coat", "oil"}, {"ifc_material", "Oak"}};
        table.members.push_back(top);
        for (const ON_3dPoint& at : {P(0, 0), P(1.1, 0), P(1.1, 0.7), P(0, 0.7)}) {
            auto ref = std::make_shared<ON_InstanceRef>();
            ref->m_instance_definition_uuid = leg.id;
            ref->m_xform = ON_Xform::TranslationTransformation(at.x, at.y, 0);
            dn::BlockMember m;
            m.object.geometry = ref;
            table.members.push_back(m);
        }
        dn::BlockMember line;
        line.object.geometry = std::make_shared<ON_LineCurve>(P(0, 0), P(1.2, 0.8));
        table.members.push_back(line);
    }
    doc.setBlock(table);
    ON_Xform quarter;
    quarter.Rotation(kPi / 2, ON_3dVector::ZAxis, ON_3dPoint::Origin);
    const dn::ObjectId a = dn::addInstance(doc, table.id, ON_Xform::TranslationTransformation(5, 0, 0));
    const dn::ObjectId b = dn::addInstance(doc, table.id, ON_Xform::TranslationTransformation(0, 10, 3) * quarter);
    const dn::ObjectId one = dn::addInstance(doc, table.id, ON_Xform::TranslationTransformation(20, 0, 0));
    const dn::ObjectId plain = doc.add(*solid(1, 1, 1, P(30, 0, 0)));
    doc.setObjectName(a, "Table A");
    doc.setObjectUserStrings(a, {{"Room.Number", "101"}, {"ifc_tag", "T-A"}});
    doc.setObjectUserStrings(one, {{"ifc_class", "IfcFurniture"}});
    const double tableVolume = 1.2 * 0.8 * 0.05 + 4 * 0.1 * 0.1 * 0.7;

    const std::string path = scratch("dnurbs_test_assemblies.ifc");
    const dn::IfcExportResult r = exportKept(doc, {a, b, one, plain}, path);
    if (!r.differences.empty() || !r.ok) std::printf("  %s\n", r.report.c_str());
    CHECK(r.ok && r.differences.empty());
    // Two tables and their eight legs are assemblies; their parts are two tops and eight leg boxes.
    CHECK(r.objects == 4 && r.assemblies == 10 && r.parts == 10 && r.instances == 1 && r.elements == 22);
    CHECK(r.classes.count("IfcElementAssembly") && r.classes.at("IfcElementAssembly") == 10 && r.classes.at("IfcFurniture") == 3 && r.classes.at("IfcBuildingElementProxy") == 9);
    CHECK(near(r.volume, 3 * tableVolume + 1));
    CHECK(r.report.find("Exported 4 objects") != std::string::npos && r.report.find("it matches") != std::string::npos);
    CHECK(r.report.find("10 block instances were written as assemblies (IfcElementAssembly), the objects of their blocks as their parts: 10 parts.") != std::string::npos);
    CHECK(r.report.find("1 block instance that names a class of its own (user text ifc_class) was written as one element each") != std::string::npos);
    CHECK(r.report.find("Left out: 3 x a curve") != std::string::npos);

    const std::string text = slurp(path);
    auto lines = [&](const char* what) {
        std::vector<std::string> out;
        std::istringstream in(text);
        for (std::string l; std::getline(in, l);)
            if (l.find(what) != std::string::npos) out.push_back(l);
        return out;
    };
    auto refs = [](const std::string& list) { return list.empty() ? 0 : int(std::count(list.begin(), list.end(), '#')); };
    // A proxy has to have a name (the schema's rule; IfcOpenShell's check found the files without): the legs and the
    // plain box, given none, are named by what they are.
    const auto proxies = lines("=IFCBUILDINGELEMENTPROXY(");
    CHECK(proxies.size() == 9);
    for (const std::string& l : proxies) CHECK(l.find(",'Solid',$,") != std::string::npos);
    const auto assemblies = lines("=IFCELEMENTASSEMBLY(");
    CHECK(assemblies.size() == 10);
    std::set<std::string> guids;
    std::string tableA, tableB;
    for (const std::string& l : assemblies) {
        const size_t q = l.find('\'');
        guids.insert(l.substr(q + 1, 22));
        // No body of its own: its seventh value, the shape, is not given (no value here holds a comma).
        std::vector<std::string> values;
        std::istringstream in(l.substr(l.find('(') + 1));
        for (std::string v; std::getline(in, v, ',');) values.push_back(v);
        CHECK(values.size() == 10 && values[5][0] == '#' && values[6] == "$");
        if (l.find("'Table A',$,'Table',") != std::string::npos) tableA = l;
        else if (l.find("'Table',$,'Table',") != std::string::npos) tableB = l;
    }
    CHECK(guids.size() == 10 && !tableA.empty() && !tableB.empty());
    CHECK(tableA.find(",$,'T-A',$,$);") != std::string::npos && tableB.find(",$,$,$,$);") != std::string::npos);
    // The storey holds the two tables, the third table and the box; the parts are in their assemblies only.
    const auto contained = lines("=IFCRELCONTAINEDINSPATIALSTRUCTURE(");
    CHECK(contained.size() == 1 && refs(contained.empty() ? std::string() : contained[0].substr(contained[0].find(",(") + 1)) == 5);
    CHECK(lines("=IFCRELAGGREGATES(").size() == 3 + 10);
    CHECK(lines("=IFCPROPERTYSINGLEVALUE('Number'").size() == 1 && lines("=IFCPROPERTYSINGLEVALUE('Coat'").size() == 2);
    CHECK(lines("=IFCMATERIAL('Oak'").size() == 1);
    // One body for the eight legs and one for the two tops, each in the file once; the turned table's assembly says its
    // turn (the others stand in the model's axes: no direction written for them).
    CHECK(r.sharedBodies == 2 && r.sharedUses == 10 && r.scaled == 0);
    CHECK(lines("=IFCREPRESENTATIONMAP(").size() == 2 && lines("=IFCMAPPEDITEM(").size() == 10 && lines("'MappedRepresentation'").size() == 10);
    CHECK(lines("=IFCDIRECTION(").size() == 2);
    CHECK(r.report.find("2 bodies of blocks are in the file once each and used by 10 parts.") != std::string::npos);

    // Written again: the same ids (an assembly's from the instance, a part's from its assembly's and its place in the block).
    {
        const std::string path2 = scratch("dnurbs_test_assemblies2.ifc");
        const dn::IfcExportResult r2 = exportKept(doc, {plain, b, a, one}, path2);
        CHECK(r2.ok && r2.differences.empty());
        const std::string again = slurp(path2);
        std::istringstream in(text);
        int same = 0, all = 0;
        for (std::string l; std::getline(in, l);) {
            const size_t eq = l.find("=IFC"), q = l.find("('");
            if (eq == std::string::npos || q == std::string::npos) continue;
            const std::string cls = l.substr(eq + 1, q - eq - 1);
            if (cls != "IFCELEMENTASSEMBLY" && cls != "IFCFURNITURE" && cls != "IFCBUILDINGELEMENTPROXY") continue;
            ++all;
            same += again.find(cls + l.substr(q, 25)) != std::string::npos ? 1 : 0;
        }
        CHECK(all == 22 && same == 22);
        // IFC2X3: the same, with that schema's assembly.
        dn::IfcWriteOptions o;
        o.schema = "IFC2X3";
        const dn::IfcExportResult r3 = exportKept(doc, {a, b, one, plain}, path2, o);
        if (!r3.differences.empty() || !r3.ok) std::printf("  %s\n", r3.report.c_str());
        CHECK(r3.ok && r3.differences.empty() && r3.assemblies == 10 && r3.parts == 10);
        CHECK(slurp(path2).find(",$,.NOTDEFINED.);") != std::string::npos);
        std::filesystem::remove(path2);
    }

    // Read into another model: every part where its instance puts it, with its own name, class, colour and properties;
    // a table's top and legs are one group.
    dn::Document other;
    other.setUnits(ON::LengthUnitSystem::Meters);
    std::vector<dn::ObjectId> ids;
    std::string report;
    CHECK(dn::importIfc(other, path, ON_Xform::IdentityTransformation, ids, report));
    CHECK(report.find("10 assemblies (IfcElementAssembly) came in as their parts, each a group") != std::string::npos);
    int parts = 0, tops = 0, legsOfA = 0;
    for (dn::ObjectId id : ids) {
        const dn::Object* o = other.find(id);
        const std::string in = userText(*o, "ifc_assembly");
        if (in == "(none)") continue;
        ++parts;
        const ON_BoundingBox box = boxOf(o->geometry.get());
        if (o->name == "Top") {
            ++tops;
            CHECK(userText(*o, "ifc_class") == "IfcFurniture" && userText(*o, "Finish.Coat") == "oil" && userText(*o, "ifc_material") == "Oak");
            CHECK(o->color.Red() == 150 && o->color.Green() == 100 && o->color.Blue() == 50);
            CHECK(near(volumeOf(o->geometry.get()), 1.2 * 0.8 * 0.05));
            CHECK(o->groups.size() == 1);
            if (in == "Table A") CHECK(boxIs(box, P(5, 0, 0.7), P(6.2, 0.8, 0.75), 1e-9) && o->groups[0].name == "Table A");
            else CHECK(in == "Table" && boxIs(box, P(-0.8, 10, 3.7), P(0, 11.2, 3.75), 1e-9));  // turned a quarter, then moved
        } else {
            CHECK(in == "Leg" && userText(*o, "ifc_class") == "IfcBuildingElementProxy" && near(volumeOf(o->geometry.get()), 0.1 * 0.1 * 0.7));
            CHECK(o->groups.size() == 1);  // (a leg's own assembly has one part: the group is its table's)
            if (!o->groups.empty() && o->groups[0].name == "Table A") {
                ++legsOfA;
                CHECK(box.m_min.x > 5 - 1e-9 && box.m_max.x < 6.2 + 1e-9 && near(box.m_min.z, 0) && near(box.m_max.z, 0.7));
            }
        }
    }
    CHECK(parts == 10 && tops == 2 && legsOfA == 4);
    std::filesystem::remove(path);

    // The imported model written again: the parts name their assemblies, so the tables are assemblies again, with their
    // legs' assemblies in them and the ids they had.
    {
        const dn::IfcExportResult back = exportKept(other, ids, path);
        if (!back.differences.empty() || !back.ok) std::printf("  %s\n", back.report.c_str());
        CHECK(back.ok && back.differences.empty() && back.assemblies == 10 && back.named == 10 && back.parts == 10 && back.namedParts == 10);
        CHECK(back.report.find("10 assemblies were written for the objects that name them (user text ifc_assembly): 10 parts.") != std::string::npos);
        const std::string again = slurp(path);
        const size_t q = tableA.find('\'');
        const std::string guidA = tableA.substr(q + 1, 22);
        const size_t at = again.find("=IFCELEMENTASSEMBLY('" + guidA + "'");
        CHECK(at != std::string::npos && again.find("'Table A'") != std::string::npos);
        if (at != std::string::npos) {
            // Table A's parts: its top and its four legs' assemblies.
            const size_t start = again.rfind('#', at);
            const std::string id = again.substr(start, at - start);
            const size_t rel = again.find("," + id + ",(");
            CHECK(rel != std::string::npos);
            if (rel != std::string::npos) {
                const std::string list = again.substr(rel + id.size() + 2, again.find(')', rel) - rel - id.size() - 2);
                CHECK(std::count(list.begin(), list.end(), '#') == 5);
            }
        }
        std::filesystem::remove(path);
    }

    // A scaled instance: its parts are written with bodies of their own, eight times the volume; the one beside it
    // still shares its legs' body.
    {
        const dn::ObjectId big = dn::addInstance(doc, table.id, ON_Xform::TranslationTransformation(40, 0, 0) * ON_Xform::DiagonalTransformation(2));
        const dn::IfcExportResult s = exportKept(doc, {a, big}, path);
        if (!s.differences.empty() || !s.ok) std::printf("  %s\n", s.report.c_str());
        CHECK(s.ok && s.differences.empty() && s.assemblies == 10 && s.parts == 10 && s.scaled == 1 && s.sharedBodies == 1 && s.sharedUses == 4);
        CHECK(near(s.volume, 9 * tableVolume));
        CHECK(s.report.find("1 block instance is scaled, mirrored or sheared: its parts have bodies of their own.") != std::string::npos);
        doc.remove(big);
        std::filesystem::remove(path);
    }

    // Plain objects that name an assembly (no block, no file they came from): one assembly, the objects its parts.
    {
        const dn::ObjectId p1 = doc.add(*solid(1, 1, 2, P(50, 0, 0)));
        const dn::ObjectId p2 = doc.add(*solid(1, 1, 2, P(52, 0, 0)));
        doc.setObjectUserStrings(p1, {{"ifc_assembly", "Rack R1"}, {"ifc_class", "IfcMember"}});
        doc.setObjectUserStrings(p2, {{"ifc_assembly", "Rack R1"}});
        const dn::IfcExportResult n = exportKept(doc, {p1, p2, plain}, path);
        if (!n.differences.empty() || !n.ok) std::printf("  %s\n", n.report.c_str());
        CHECK(n.ok && n.differences.empty() && n.objects == 3 && n.assemblies == 1 && n.named == 1 && n.parts == 2 && n.elements == 4);
        CHECK(n.report.find("1 assembly was written for the objects that name it (user text ifc_assembly): 2 parts.") != std::string::npos);
        const std::string rack = slurp(path);
        CHECK(rack.find("'Rack R1'") != std::string::npos && rack.find("IFCMEMBER(") != std::string::npos);
        dn::Document third;
        third.setUnits(ON::LengthUnitSystem::Meters);
        std::vector<dn::ObjectId> in;
        std::string said;
        CHECK(dn::importIfc(third, path, ON_Xform::IdentityTransformation, in, said) && in.size() == 3);
        int inRack = 0;
        for (dn::ObjectId id : in) {
            const dn::Object* o = third.find(id);
            if (userText(*o, "ifc_assembly") != "Rack R1") continue;
            ++inRack;
            CHECK(o->groups.size() == 1 && o->groups[0].name == "Rack R1" && near(volumeOf(o->geometry.get()), 2));
        }
        CHECK(inRack == 2);
        doc.remove(p1);
        doc.remove(p2);
        std::filesystem::remove(path);
    }

    // A block with nothing in it that has a body: nothing to write, and no assembly without parts.
    dn::BlockDefinition marks;
    marks.id = ON_CreateId();
    marks.name = "Marks";
    {
        dn::BlockMember line;
        line.object.geometry = std::make_shared<ON_LineCurve>(P(0, 0), P(1, 0));
        marks.members = {line};
    }
    doc.setBlock(marks);
    const dn::ObjectId m = dn::addInstance(doc, marks.id, ON_Xform::IdentityTransformation);
    const dn::IfcExportResult none = exportKept(doc, {m}, path);
    CHECK(!none.ok && none.report.find("Nothing to write") != std::string::npos && !std::filesystem::exists(path));
    const dn::IfcExportResult some = exportKept(doc, {m, plain}, path);
    CHECK(some.ok && some.differences.empty() && some.assemblies == 0 && some.elements == 1 && some.report.find("Left out: 1 x a curve") != std::string::npos);
    std::filesystem::remove(path);
}

TEST(ifc_assemblies_one_body_for_many_instances)
{
    // 300 instances of a block of a top and four cylinders (curved: triangles), each turned a little more: the block's
    // bodies are in the file once. The same 300 scaled by a millionth more than 1 (so not "turned and moved only") are
    // written the way every instance was before: each with bodies of its own.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::CommandRunner run(doc);
    for (const char* t : {"Box", "0,0,700", "1200,800", "50"}) run.typed(t);
    for (const char* at : {"50,50,0", "1150,50,0", "1150,750,0", "50,750,0"})
        for (const char* t : {"Cylinder", at, "30", "700"}) run.typed(t);
    dn::BlockDefinition table;
    table.id = ON_CreateId();
    table.name = "Table";
    for (const dn::Object& o : doc.objects()) {
        dn::BlockMember m;
        m.object.geometry = o.geometry;
        table.members.push_back(m);
    }
    CHECK(table.members.size() == 5);
    doc.setBlock(table);
    std::vector<dn::ObjectId> turned, scaled;
    for (int i = 0; i < 300; ++i) {
        ON_Xform turn;
        turn.Rotation(0.02 * i, ON_3dVector::ZAxis, ON_3dPoint::Origin);
        const ON_Xform to = ON_Xform::TranslationTransformation(3000.0 * (i % 20), 3000.0 * (i / 20), 0) * turn;
        turned.push_back(dn::addInstance(doc, table.id, to));
        scaled.push_back(dn::addInstance(doc, table.id, to * ON_Xform::DiagonalTransformation(1.000001)));
    }
    const std::string path = scratch("dnurbs_test_many_instances.ifc");
    const dn::IfcExportResult shared = exportKept(doc, turned, path);
    if (!shared.differences.empty() || !shared.ok) std::printf("  %s\n", shared.report.c_str());
    const dn::IfcExportResult own = exportKept(doc, scaled, path);
    if (!own.differences.empty() || !own.ok) std::printf("  %s\n", own.report.c_str());
    std::filesystem::remove(path);
    CHECK(shared.ok && shared.differences.empty() && shared.assemblies == 300 && shared.parts == 1500 && shared.sharedBodies == 5 && shared.sharedUses == 1500 && shared.scaled == 0);
    CHECK(own.ok && own.differences.empty() && own.assemblies == 300 && own.parts == 1500 && own.sharedBodies == 0 && own.scaled == 300);
    CHECK(near(shared.volume, own.volume, 1e-5));
    CHECK(shared.bytes * 5 < own.bytes);
    std::printf("  ifc_assemblies: 300 instances of a block of 5 objects (1500 parts): one body for each object %.2f MB in %.2f s; a body for each part %.2f MB in %.2f s (written and read back)\n",
                shared.bytes / 1e6, shared.seconds, own.bytes / 1e6, own.seconds);
}

TEST(ifc_speed)
{
    // 2000 walls in one file, read without openings and with one in every tenth wall; then 2000 boxes written and read back.
    double plainS = 0;
    std::string d;
    for (const bool openings : {false, true}) {
    d = prelude();
    int id = 1000;
    d += "#900=IFCRECTANGLEPROFILEDEF(.AREA.,$,#114,4000.,200.);\n#901=IFCRECTANGLEPROFILEDEF(.AREA.,$,#114,900.,400.);\n";
    for (int i = 0; i < 2000; ++i, id += 20) {
        const std::string n = std::to_string(id);
        auto at = [&](int k) { return "#" + std::to_string(id + k); };
        d += at(0) + "=IFCWALL(" + G(id) + ",$,'W" + std::to_string(i) + "',$,$," + at(1) + "," + at(4) + ",$,$);\n";
        d += at(1) + "=IFCLOCALPLACEMENT(#15," + at(2) + ");\n" + at(2) + "=IFCAXIS2PLACEMENT3D(" + at(3) + ",$,$);\n";
        d += at(3) + "=IFCCARTESIANPOINT((" + num(5000.0 * (i % 50)) + "," + num(1000.0 * (i / 50)) + ",0.));\n";
        d += at(4) + "=IFCPRODUCTDEFINITIONSHAPE($,$,(" + at(5) + "));\n" + at(5) + "=IFCSHAPEREPRESENTATION(#5,'Body','SweptSolid',(" + at(6) + "));\n";
        d += at(6) + "=IFCEXTRUDEDAREASOLID(#900,#6,#8,3000.);\n";
        if (openings && i % 10 == 0) {
            d += at(7) + "=IFCOPENINGELEMENT(" + G(id + 7) + ",$,$,$,$," + at(1) + "," + at(8) + ",$,$);\n";
            d += at(8) + "=IFCPRODUCTDEFINITIONSHAPE($,$,(" + at(9) + "));\n" + at(9) + "=IFCSHAPEREPRESENTATION(#5,'Body','SweptSolid',(" + at(10) + "));\n";
            d += at(10) + "=IFCEXTRUDEDAREASOLID(#901,#6,#8,2100.);\n";
            d += at(11) + "=IFCRELVOIDSELEMENT(" + G(id + 11) + ",$,$,$," + at(0) + "," + at(7) + ");\n";
        }
    }
    if (!openings) {
        const auto t1 = std::chrono::steady_clock::now();
        const dn::IfcReadResult plain = dn::readIfc(ifcText(d), ON::LengthUnitSystem::Millimeters, 0.001);
        plainS = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
        CHECK(plain.ok && plain.pieces.size() == 2000 && plain.openingsCut == 0);
    }
    }
    const std::string text = ifcText(d);
    auto t0 = std::chrono::steady_clock::now();
    const dn::IfcReadResult r = dn::readIfc(text, ON::LengthUnitSystem::Millimeters, 0.001);
    const double readS = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.ok && r.pieces.size() == 2000 && r.openingsCut == 200 && r.openingsFailed == 0);
    CHECK(r.openingsQuick == 200);  // every one goes straight through its wall: cut as two flat outlines
    double v = 0;
    for (const auto& p : r.pieces) v += volumeOf(p.geometry.get());
    CHECK(near(v, 2000 * 2.4e9 - 200 * 3.78e8));

    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    std::vector<dn::ObjectId> ids;
    for (int i = 0; i < 2000; ++i) {
        const double x = 1500.0 * (i % 50), y = 1500.0 * (i / 50);
        const ON_3dPoint c[8] = {P(x, y, 0), P(x + 1000, y, 0), P(x + 1000, y + 1000, 0), P(x, y + 1000, 0), P(x, y, 1000), P(x + 1000, y, 1000), P(x + 1000, y + 1000, 1000), P(x, y + 1000, 1000)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        ids.push_back(doc.add(*b));
    }
    const std::string path = scratch("dnurbs_test_speed.ifc");
    const dn::IfcExportResult w = exportKept(doc, ids, path);
    CHECK(w.ok && w.differences.empty() && w.elements == 2000 && near(w.volume, 2000 * 1e9));
    std::printf("  ifc_speed: 2000 walls read in %.2f s, with 200 openings in %.2f s (%.1f MB; %.0f ms an opening); 2000 boxes written and read back in %.2f s (%.1f MB)\n", plainS,
                readS, text.size() / 1e6, (readS - plainS) * 1000 / 200, w.seconds, w.bytes / 1e6);
    CHECK(readS < 60 && w.seconds < 60);
    std::filesystem::remove(path);
}
