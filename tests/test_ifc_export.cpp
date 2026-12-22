// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ExportIfc: IFC4 with the document's units, a full Project/Site/Building/Storey tree, a block instance as one
// IfcElementAssembly, and IfcName / IfcType / IfcDescription user text.
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/Blocks.h"
#include "core/Command.h"
#include "core/Document.h"
#include "core/IfcExport.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_Mesh boxMesh(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    ON_Mesh m;
    const ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                             P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    for (const auto& p : c) m.m_V.Append(ON_3fPoint(p));
    const int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (int i = 0; i < 6; ++i) m.SetQuad(i, f[i][0], f[i][1], f[i][2], f[i][3]);
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}

std::string tmp(const std::string& name)
{
    const auto dir = std::filesystem::temp_directory_path() / "sf_ifc";
    std::filesystem::create_directories(dir);
    return (dir / std::filesystem::u8path(name)).string();
}

std::string slurp(const std::string& path)
{
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

size_t countOf(const std::string& s, const std::string& what)
{
    size_t n = 0;
    for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + 1)) ++n;
    return n;
}

}  // namespace

TEST(ifc_export_units_tree_and_block)
{
    dn::Document doc;
    CHECK(doc.units() == ON::LengthUnitSystem::Millimeters);

    const dn::ObjectId wallId = doc.add(boxMesh(P(0, 0, 0), P(1000, 200, 3000)));
    doc.setObjectName(wallId, "Wall A");
    doc.setObjectUserStrings(wallId, {{"IfcName", "Wall A"}, {"IfcType", "Wall"}, {"IfcDescription", "north wall"}});

    const dn::ObjectId memberId = doc.add(boxMesh(P(0, 0, 0), P(100, 100, 100)));
    doc.setObjectName(memberId, "Brick");
    const dn::ObjectId first = dn::makeBlock(doc, {memberId}, P(0, 0, 0), "Pier");
    CHECK(first != 0);
    const auto* def = doc.blockNamed("Pier");
    CHECK(def != nullptr);
    const dn::ObjectId inst = def ? dn::addInstance(doc, def->id, ON_Xform::TranslationTransformation(5000, 0, 0)) : 0;
    CHECK(inst != 0);
    doc.setObjectUserStrings(inst, {{"IfcName", "Pier 1"}, {"IfcType", "IfcElementAssembly"}});

    const std::string path = tmp("wall_block.ifc");
    std::string report;
    CHECK(dn::exportIfc(doc, {wallId, first, inst}, path, 1, report));
    const std::string text = slurp(path);
    CHECK(text.find("ISO-10303-21;") != std::string::npos);
    CHECK(text.find("FILE_SCHEMA(('IFC4'));") != std::string::npos);
    CHECK(text.find("IFCSIUNIT(*,.LENGTHUNIT.,.MILLI.,.METRE.)") != std::string::npos);
    CHECK(text.find("IFCSIUNIT(*,.LENGTHUNIT.,$,$,.METRE.)") == std::string::npos);
    CHECK(text.find("IFCPROJECT(") != std::string::npos);
    CHECK(text.find("IFCSITE(") != std::string::npos);
    CHECK(text.find("IFCBUILDING(") != std::string::npos);
    CHECK(text.find("IFCBUILDINGSTOREY(") != std::string::npos);
    CHECK(countOf(text, "IFCELEMENTASSEMBLY(") == 2);
    CHECK(text.find("IFCWALL(") != std::string::npos);
    CHECK(text.find("'Wall A'") != std::string::npos);
    CHECK(text.find("'north wall'") != std::string::npos);
    CHECK(text.find("'Pier 1'") != std::string::npos);
    CHECK(text.find("IFCRELCONTAINEDINSPATIALSTRUCTURE(") != std::string::npos);
    CHECK(text.find("IFCTRIANGULATEDFACESET(") != std::string::npos);
    CHECK(text.find("1000.") != std::string::npos || text.find("1000,") != std::string::npos);
    CHECK(report.find("IFC4") != std::string::npos);
    CHECK(report.find("MILLI.METRE") != std::string::npos);

    doc.setUnits(ON::LengthUnitSystem::Meters);
    const std::string metres = tmp("metres.ifc");
    CHECK(dn::exportIfc(doc, {wallId}, metres, 1, report));
    const std::string mtext = slurp(metres);
    CHECK(mtext.find("IFCSIUNIT(*,.LENGTHUNIT.,$,.METRE.)") != std::string::npos);
    CHECK(report.find("METRE") != std::string::npos);

    std::filesystem::remove(path);
    std::filesystem::remove(metres);
}

TEST(ifc_export_command_registered)
{
    CHECK(dn::createCommand("ExportIfc") != nullptr);
}
