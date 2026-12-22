// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "IfcExport.h"

#include <cctype>
#include <cmath>
#include <ctime>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "core/Blocks.h"
#include "core/Export.h"
#include "core/Ifc4Writer.h"
#include "core/IfcGuid.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string userOf(const Object& o, const char* key)
{
    const std::string want = lower(key);
    for (const auto& [k, v] : o.userStrings)
        if (lower(k) == want) return v;
    return {};
}

struct Attrs {
    std::string name, type, description;
};

Attrs readAttrs(const Object& o)
{
    Attrs a;
    a.name = userOf(o, "IfcName");
    if (a.name.empty()) a.name = o.name;
    a.type = userOf(o, "IfcType");
    a.description = userOf(o, "IfcDescription");
    return a;
}

std::string mapClass(const std::string& typeLabel)
{
    const std::string t = lower(typeLabel);
    if (t.find("wall") != std::string::npos) return "IFCWALL";
    if (t.find("column") != std::string::npos) return "IFCCOLUMN";
    if (t.find("beam") != std::string::npos) return "IFCBEAM";
    if (t.find("slab") != std::string::npos) return "IFCSLAB";
    if (t.find("door") != std::string::npos) return "IFCDOOR";
    if (t.find("window") != std::string::npos) return "IFCWINDOW";
    if (t.find("stair") != std::string::npos) return "IFCSTAIR";
    if (t.find("roof") != std::string::npos) return "IFCROOF";
    if (t.find("railing") != std::string::npos) return "IFCRAILING";
    if (t.find("member") != std::string::npos) return "IFCMEMBER";
    if (t.find("plate") != std::string::npos) return "IFCPLATE";
    if (t.find("assembly") != std::string::npos) return "IFCELEMENTASSEMBLY";
    return "IFCBUILDINGELEMENTPROXY";
}

std::string typeEntity(const std::string& ifcClass)
{
    if (ifcClass == "IFCWALL") return "IFCWALLTYPE";
    if (ifcClass == "IFCCOLUMN") return "IFCCOLUMNTYPE";
    if (ifcClass == "IFCBEAM") return "IFCBEAMTYPE";
    if (ifcClass == "IFCSLAB") return "IFCSLABTYPE";
    if (ifcClass == "IFCDOOR") return "IFCDOORTYPE";
    if (ifcClass == "IFCWINDOW") return "IFCWINDOWTYPE";
    if (ifcClass == "IFCSTAIR") return "IFCSTAIRTYPE";
    if (ifcClass == "IFCROOF") return "IFCROOFTYPE";
    if (ifcClass == "IFCRAILING") return "IFCRAILINGTYPE";
    if (ifcClass == "IFCMEMBER") return "IFCMEMBERTYPE";
    if (ifcClass == "IFCPLATE") return "IFCPLATETYPE";
    if (ifcClass == "IFCELEMENTASSEMBLY") return "IFCELEMENTASSEMBLYTYPE";
    return "IFCBUILDINGELEMENTPROXYTYPE";
}

std::string productTail(const std::string& ifcClass)
{
    if (ifcClass == "IFCDOOR" || ifcClass == "IFCWINDOW")
        return ",$,$,$,.NOTDEFINED.,.NOTDEFINED.,$)";
    return ",$,.NOTDEFINED.)";
}

std::string typeTail(const std::string& ifcClass)
{
    if (ifcClass == "IFCDOOR") return ".DOOR.,.NOTDEFINED.,.F.,$)";
    if (ifcClass == "IFCWINDOW") return ".WINDOW.,.NOTDEFINED.,.F.,$)";
    return ".NOTDEFINED.)";
}

std::string defaultTypeName(const std::string& ifcClass)
{
    if (ifcClass == "IFCWALL") return "IfcWall";
    if (ifcClass == "IFCCOLUMN") return "IfcColumn";
    if (ifcClass == "IFCBEAM") return "IfcBeam";
    if (ifcClass == "IFCSLAB") return "IfcSlab";
    if (ifcClass == "IFCDOOR") return "IfcDoor";
    if (ifcClass == "IFCWINDOW") return "IfcWindow";
    if (ifcClass == "IFCSTAIR") return "IfcStair";
    if (ifcClass == "IFCROOF") return "IfcRoof";
    if (ifcClass == "IFCRAILING") return "IfcRailing";
    if (ifcClass == "IFCMEMBER") return "IfcMember";
    if (ifcClass == "IFCPLATE") return "IfcPlate";
    if (ifcClass == "IFCELEMENTASSEMBLY") return "IfcElementAssembly";
    return "IfcBuildingElementProxy";
}

bool shown(const Document& doc, const Object& o)
{
    if (o.hidden || o.reference) return false;
    if (!ON_UuidIsNil(o.space)) return false;
    return doc.layerShown(o.layer);
}

void resolveLengthUnit(ON::LengthUnitSystem system, std::string& unitEntity, double& scale, std::string& label)
{
    // Coordinates stay in the document's numbers for mm / cm / m. Other units are written as millimetres.
    // IFCSIUNIT has four slots: Dimensions, UnitType, Prefix, Name.
    scale = 1.0;
    switch (system) {
    case ON::LengthUnitSystem::Millimeters:
        unitEntity = "IFCSIUNIT(*,.LENGTHUNIT.,.MILLI.,.METRE.)";
        label = "MILLI.METRE";
        return;
    case ON::LengthUnitSystem::Centimeters:
        unitEntity = "IFCSIUNIT(*,.LENGTHUNIT.,.CENTI.,.METRE.)";
        label = "CENTI.METRE";
        return;
    case ON::LengthUnitSystem::Meters:
        unitEntity = "IFCSIUNIT(*,.LENGTHUNIT.,$,.METRE.)";
        label = "METRE";
        return;
    default:
        scale = ON::UnitScale(system, ON::LengthUnitSystem::Millimeters);
        unitEntity = "IFCSIUNIT(*,.LENGTHUNIT.,.MILLI.,.METRE.)";
        label = "MILLI.METRE";
        return;
    }
}

struct Meta {
    Ifc4Writer& w;
    int ownerHistory = 0;
    int bodyContext = 0;
    int storey = 0;
    double scale = 1.0;
    std::string unitLabel = "MILLI.METRE";
    std::vector<int> spatial;
    std::map<std::string, int> typeProducts;
    std::map<int, std::vector<int>> typeOccurrences;
    int typeProductCount = 0;
    int assemblies = 0;
    int elements = 0;

    explicit Meta(Ifc4Writer& writer) : w(writer) {}

    std::string R(int id) const { return w.ref(id); }

    void buildSpatial(const Document& doc)
    {
        const int origin = w.add("IFCCARTESIANPOINT((0.,0.,0.))");
        const int worldAxis = w.add("IFCAXIS2PLACEMENT3D(" + R(origin) + ",$,$)");
        const int sitePlace = w.add("IFCLOCALPLACEMENT($," + R(worldAxis) + ")");
        const int buildingPlace = w.add("IFCLOCALPLACEMENT(" + R(sitePlace) + "," + R(worldAxis) + ")");
        const int storeyPlace = w.add("IFCLOCALPLACEMENT(" + R(buildingPlace) + "," + R(worldAxis) + ")");

        const int org = w.add("IFCORGANIZATION($,'Sophicfire',$,$,$)");
        const int app = w.add("IFCAPPLICATION(" + R(org) + ",'0.4.0','Sophicfire','Sophicfire')");
        const int person = w.add("IFCPERSON($,$,'Sophicfire',$,$,$,$,$)");
        const int personOrg = w.add("IFCPERSONANDORGANIZATION(" + R(person) + "," + R(org) + ",$)");
        const int created = int(std::time(nullptr));
        ownerHistory = w.add("IFCOWNERHISTORY(" + R(personOrg) + "," + R(app) + ",$,.ADDED.,$,$,$," + std::to_string(created) + ")");

        std::string unitLine;
        resolveLengthUnit(doc.units(), unitLine, scale, unitLabel);
        const int unitLength = w.add(unitLine);
        const int unitArea = w.add("IFCSIUNIT(*,.AREAUNIT.,$,.SQUARE_METRE.)");
        const int unitVolume = w.add("IFCSIUNIT(*,.VOLUMEUNIT.,$,.CUBIC_METRE.)");
        const int unitAngle = w.add("IFCSIUNIT(*,.PLANEANGLEUNIT.,$,.RADIAN.)");
        const int unitSolid = w.add("IFCSIUNIT(*,.SOLIDANGLEUNIT.,$,.STERADIAN.)");
        const int units = w.add("IFCUNITASSIGNMENT((" + R(unitLength) + "," + R(unitArea) + "," + R(unitVolume) + "," +
                                R(unitAngle) + "," + R(unitSolid) + "))");

        const int context = w.add("IFCGEOMETRICREPRESENTATIONCONTEXT('Model','Model',3,1.E-5," + R(worldAxis) + ",$)");
        bodyContext = w.add("IFCGEOMETRICREPRESENTATIONSUBCONTEXT('Body','Model',*,*,*,*," + R(context) + ",$,.MODEL_VIEW.,$)");

        const int project = w.add("IFCPROJECT(" + w.guidStr(newIfcGuid()) + "," + R(ownerHistory) +
                                  ",'Sophicfire Project',$,$,'Sophicfire Project',$,(" + R(context) + ")," + R(units) + ")");
        const int site = w.add("IFCSITE(" + w.guidStr(newIfcGuid()) + "," + R(ownerHistory) +
                               ",'Site',$,$," + R(sitePlace) + ",$,'Site',.ELEMENT.,$,$,$,$,$)");
        const int building = w.add("IFCBUILDING(" + w.guidStr(newIfcGuid()) + "," + R(ownerHistory) +
                                   ",'Building',$,$," + R(buildingPlace) + ",$,'Building',.ELEMENT.,$,$,$)");
        storey = w.add("IFCBUILDINGSTOREY(" + w.guidStr(newIfcGuid()) + "," + R(ownerHistory) +
                       ",'Floor',$,$," + R(storeyPlace) + ",$,'Floor',.ELEMENT.,0.)");
        w.add("IFCRELAGGREGATES(" + w.guidStr(newIfcGuid()) + "," + R(ownerHistory) + ",$,$," + R(project) + ",(" + R(site) + "))");
        w.add("IFCRELAGGREGATES(" + w.guidStr(newIfcGuid()) + "," + R(ownerHistory) + ",$,$," + R(site) + ",(" + R(building) + "))");
        w.add("IFCRELAGGREGATES(" + w.guidStr(newIfcGuid()) + "," + R(ownerHistory) + ",$,$," + R(building) + ",(" + R(storey) + "))");
    }

    int placementIdentity()
    {
        const int pt = w.add("IFCCARTESIANPOINT((0.,0.,0.))");
        const int axis = w.add("IFCAXIS2PLACEMENT3D(" + R(pt) + ",$,$)");
        return w.add("IFCLOCALPLACEMENT($," + R(axis) + ")");
    }

    int meshRepresentation(const std::vector<ON_Mesh>& meshes)
    {
        std::vector<ON_3dPoint> vertices;
        std::map<std::tuple<long, long, long>, int> index;
        std::vector<std::tuple<int, int, int>> tris;
        auto vertexIndex = [&](ON_3dPoint p) {
            if (scale != 1.0) {
                p.x *= scale;
                p.y *= scale;
                p.z *= scale;
            }
            const auto key = std::make_tuple(long(std::llround(p.x * 10000.0)), long(std::llround(p.y * 10000.0)),
                                             long(std::llround(p.z * 10000.0)));
            auto it = index.find(key);
            if (it != index.end()) return it->second;
            const int id = int(vertices.size());
            vertices.push_back(p);
            index[key] = id;
            return id;
        };
        auto emit = [&](ON_Mesh& mesh, int a, int b, int c, const ON_3dVector& n) {
            const ON_3dPoint pa = mesh.Vertex(a), pb = mesh.Vertex(b), pc = mesh.Vertex(c);
            ON_3dVector cross = ON_CrossProduct(pb - pa, pc - pa);
            if (n.Length() > 0 && cross * n < 0) std::swap(b, c);
            const int ia = vertexIndex(mesh.Vertex(a));
            const int ib = vertexIndex(mesh.Vertex(b));
            const int ic = vertexIndex(mesh.Vertex(c));
            if (ia == ib || ib == ic || ia == ic) return;
            tris.push_back({ia + 1, ib + 1, ic + 1});
        };
        for (ON_Mesh mesh : meshes) {
            if (!mesh.HasFaceNormals()) mesh.ComputeFaceNormals();
            for (int f = 0; f < mesh.FaceCount(); ++f) {
                const ON_MeshFace& q = mesh.m_F[f];
                ON_3dVector n = ON_3dVector::ZeroVector;
                if (mesh.HasFaceNormals() && f < mesh.m_FN.Count()) n = mesh.m_FN[f];
                emit(mesh, q.vi[0], q.vi[1], q.vi[2], n);
                if (q.IsQuad()) emit(mesh, q.vi[0], q.vi[2], q.vi[3], n);
            }
        }
        if (tris.empty() || vertices.empty()) return 0;
        std::string pts = "IFCCARTESIANPOINTLIST3D((";
        for (size_t i = 0; i < vertices.size(); ++i) {
            if (i) pts += ",";
            pts += w.point3(vertices[i].x, vertices[i].y, vertices[i].z);
        }
        pts += "))";
        const int coord = w.add(pts);
        std::string faces = "(";
        for (size_t i = 0; i < tris.size(); ++i) {
            if (i) faces += ",";
            faces += "(" + std::to_string(std::get<0>(tris[i])) + "," + std::to_string(std::get<1>(tris[i])) + "," +
                     std::to_string(std::get<2>(tris[i])) + ")";
        }
        faces += ")";
        const int faceSet = w.add("IFCTRIANGULATEDFACESET(" + R(coord) + ",$,.F.," + faces + ",$)");
        return w.add("IFCSHAPEREPRESENTATION(" + R(bodyContext) + ",'Body','Tessellation',(" + R(faceSet) + "))");
    }

    int createType(const std::string& ifcClass, const std::string& typeName)
    {
        ++typeProductCount;
        return w.add(typeEntity(ifcClass) + "(" + w.guidStr(newIfcGuid()) + "," + R(ownerHistory) + "," + w.str(typeName) +
                     ",$,$,$,$,$,$," + typeTail(ifcClass));
    }

    void assignType(const std::string& ifcClass, const std::string& typeLabel, int productId)
    {
        const std::string typeName = typeLabel.empty() ? defaultTypeName(ifcClass) : typeLabel;
        const std::string key = ifcClass + "|" + lower(typeName);
        int typeId = 0;
        auto it = typeProducts.find(key);
        if (it == typeProducts.end()) {
            typeId = createType(ifcClass, typeName);
            typeProducts[key] = typeId;
        } else {
            typeId = it->second;
        }
        typeOccurrences[typeId].push_back(productId);
    }

    int createProduct(const Attrs& attrs, const std::string& fallback, int shapeRep, bool assembly)
    {
        const std::string name = !attrs.name.empty() ? attrs.name : fallback;
        const std::string ifcClass = assembly ? "IFCELEMENTASSEMBLY" : mapClass(attrs.type);
        const std::string typeLabel = attrs.type.empty() && assembly ? "IfcElementAssembly" : attrs.type;
        const int place = placementIdentity();
        std::string shapeRef = "$";
        if (shapeRep > 0) {
            const int shape = w.add("IFCPRODUCTDEFINITIONSHAPE($,$,(" + R(shapeRep) + "))");
            shapeRef = R(shape);
        }
        int id = 0;
        if (assembly) {
            id = w.add("IFCELEMENTASSEMBLY(" + w.guidStr(newIfcGuid()) + "," + R(ownerHistory) + "," + w.str(name) + "," +
                       w.str(attrs.description) + "," + w.str(typeLabel) + "," + R(place) + "," + shapeRef +
                       ",$,.NOTDEFINED.,.ELEMENT.)");
            ++assemblies;
        } else {
            id = w.add(ifcClass + "(" + w.guidStr(newIfcGuid()) + "," + R(ownerHistory) + "," + w.str(name) + "," +
                       w.str(attrs.description) + "," + w.str(typeLabel) + "," + R(place) + "," + shapeRef + productTail(ifcClass));
        }
        assignType(ifcClass, typeLabel, id);
        spatial.push_back(id);
        ++elements;
        return id;
    }

    void finalize()
    {
        if (!spatial.empty()) {
            std::string list = "(";
            for (size_t i = 0; i < spatial.size(); ++i) {
                if (i) list += ",";
                list += R(spatial[i]);
            }
            list += ")";
            w.add("IFCRELCONTAINEDINSPATIALSTRUCTURE(" + w.guidStr(newIfcGuid()) + "," + R(ownerHistory) + ",$,$," + list + "," +
                  R(storey) + ")");
        }
        for (const auto& [typeId, occ] : typeOccurrences) {
            if (occ.empty()) continue;
            std::string list = "(";
            for (size_t i = 0; i < occ.size(); ++i) {
                if (i) list += ",";
                list += R(occ[i]);
            }
            list += ")";
            w.add("IFCRELDEFINESBYTYPE(" + w.guidStr(newIfcGuid()) + "," + R(ownerHistory) + ",$,$," + list + "," + R(typeId) + ")");
        }
    }
};

void collectMeshes(const Document& doc, const Object& o, int quality, std::vector<ON_Mesh>& out)
{
    if (instanceRef(o)) {
        for (const BlockPiece& piece : blockPieces(doc, o)) {
            if (!piece.geometry) continue;
            ON_Mesh m = exportMesh(*piece.geometry, quality);
            if (m.FaceCount() == 0) continue;
            if (!piece.xf.IsIdentity()) m.Transform(piece.xf);
            out.push_back(std::move(m));
        }
        return;
    }
    if (!o.geometry) return;
    ON_Mesh m = exportMesh(*o.geometry, quality);
    if (m.FaceCount() > 0) out.push_back(std::move(m));
}

}  // namespace

bool exportIfc(const Document& doc, const std::vector<ObjectId>& ids, const std::string& path, int quality, std::string& report)
{
    Ifc4Writer w;
    Meta meta(w);
    meta.buildSpatial(doc);

    std::set<ObjectId> seen;
    for (ObjectId id : ids) {
        if (!seen.insert(id).second) continue;
        const Object* o = doc.find(id);
        if (!o || !shown(doc, *o)) continue;
        std::vector<ON_Mesh> meshes;
        collectMeshes(doc, *o, quality, meshes);
        if (meshes.empty()) continue;
        const int rep = meta.meshRepresentation(meshes);
        if (rep <= 0) continue;
        Attrs attrs = readAttrs(*o);
        const bool assembly = instanceRef(*o) != nullptr;
        std::string fallback = o->name;
        if (fallback.empty() && assembly) {
            if (const BlockDefinition* b = doc.block(instanceRef(*o)->m_instance_definition_uuid)) fallback = b->name;
        }
        if (fallback.empty()) fallback = assembly ? "Block" : "Object";
        meta.createProduct(attrs, fallback, rep, assembly);
    }

    if (meta.elements == 0) {
        report = "Nothing to export as IFC: pick surfaces, polysurfaces, meshes or block instances.";
        return false;
    }
    meta.finalize();
    const auto slash = path.find_last_of("/\\");
    const std::string fileName = slash == std::string::npos ? path : path.substr(slash + 1);
    if (!w.write(path, fileName, "Sophicfire")) {
        report = "The file could not be written: " + path;
        return false;
    }
    report = "Exported " + std::to_string(meta.elements) + (meta.elements == 1 ? " object" : " objects") + " to " + path +
             " (IFC4, " + meta.unitLabel + ", " + std::to_string(meta.assemblies) +
             (meta.assemblies == 1 ? " block assembly" : " block assemblies") + ", " + std::to_string(meta.typeProductCount) +
             " types).";
    return true;
}

}  // namespace dn
