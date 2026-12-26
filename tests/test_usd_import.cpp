// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card USD-IN (docs/commands/usd_import.md): USD files read. The files read here are written by hand in this test, each
// with sizes whose volume and place can be worked out on paper; one model is written by Sophicfire's own USD writer and
// read back.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include "core/Blocks.h"
#include "core/Document.h"
#include "core/GeometryEval.h"
#include "core/PointsFromObjects.h"
#include "core/Measure.h"
#include "core/SceneExport.h"
#include "core/SubD.h"
#include "core/UsdImport.h"
#include "core/UsdStage.h"
#include "core/UsdText.h"
#include "testing.h"
#include "usd_crate_sample.h"

namespace {

const double kPi = 3.14159265358979323846;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double rel = 1e-6) { return std::abs(a - b) <= rel * std::max(1.0, std::abs(b)); }

// A file in metres with Z up (so that numbers stay as written).
std::string usda(const std::string& body, const char* meta = "metersPerUnit = 1\n    upAxis = \"Z\"")
{
    return std::string("#usda 1.0\n(\n    ") + meta + "\n)\n\n" + body;
}

// A box from (0,0,0) to (x,y,z) as six quads facing out.
std::string boxMesh(const char* name, double x, double y, double z, const std::string& more = "uniform token subdivisionScheme = \"none\"")
{
    char b[900];
    std::snprintf(b, sizeof b,
                  "def Mesh \"%s\"\n{\n    point3f[] points = [(0, 0, 0), (%g, 0, 0), (%g, %g, 0), (0, %g, 0), (0, 0, %g), (%g, 0, %g), (%g, %g, %g), (0, %g, %g)]\n"
                  "    int[] faceVertexCounts = [4, 4, 4, 4, 4, 4]\n"
                  "    int[] faceVertexIndices = [0, 3, 2, 1, 4, 5, 6, 7, 0, 1, 5, 4, 1, 2, 6, 5, 2, 3, 7, 6, 3, 0, 4, 7]\n",
                  name, x, x, y, y, z, x, z, x, y, z, y, z);
    return std::string(b) + "    " + more + "\n}\n";
}

double volumeOf(const ON_Geometry* g)
{
    if (const auto* b = ON_Brep::Cast(g)) return b->IsSolid() ? dn::brepVolume(*b).value : 0;
    if (const auto* m = ON_Mesh::Cast(g)) return m->IsClosed() ? dn::meshVolume(*m) : 0;
    return 0;
}
ON_BoundingBox boxOf(const ON_Geometry* g)
{
    ON_BoundingBox box;
    if (g) g->GetBoundingBox(box, false);
    return box;
}
bool boxIs(const ON_BoundingBox& b, const ON_3dPoint& lo, const ON_3dPoint& hi, double tol = 1e-6)
{
    return b.IsValid() && b.m_min.DistanceTo(lo) <= tol && b.m_max.DistanceTo(hi) <= tol;
}
const dn::UsdPiece* named(const dn::UsdReadResult& r, const char* name)
{
    for (const auto& p : r.pieces)
        if (p.name == name) return &p;
    return nullptr;
}
std::string textOf(const dn::UsdPiece& p, const char* key)
{
    for (const auto& [k, v] : p.strings)
        if (k == key) return v;
    return std::string();
}

std::string tmp(const std::string& name)
{
    const auto dir = std::filesystem::temp_directory_path() / "sf_usd_in";
    std::filesystem::create_directories(dir);
    return (dir / name).string();
}
void spit(const std::string& path, const std::string& text)
{
    std::ofstream out(path, std::ios::binary);
    out << text;
}

struct Model {
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    std::string report;
    bool ok = false;
    explicit Model(ON::LengthUnitSystem u = ON::LengthUnitSystem::Millimeters) { doc.setUnits(u); }
    bool import(const std::string& path)
    {
        doc.beginUndo("Import");
        ok = dn::importUsd(doc, path, ON_Xform::IdentityTransformation, ids, report);
        doc.endUndo();
        return ok;
    }
    bool importText(const std::string& name, const std::string& text)
    {
        const std::string path = tmp(name);
        spit(path, text);
        return import(path);
    }
    const dn::Object* named(const char* name) const
    {
        for (const dn::Object& o : doc.objects())
            if (o.name == name) return &o;
        return nullptr;
    }
    std::string layerPath(const dn::Object& o) const
    {
        std::string p;
        for (int li = o.layer, guard = 0; li >= 0 && li < int(doc.layers().size()) && guard < 32; ++guard) {
            p = p.empty() ? doc.layers()[size_t(li)].name : doc.layers()[size_t(li)].name + "::" + p;
            li = doc.layers()[size_t(li)].parent;
        }
        return p;
    }
    static std::string text(const dn::Object& o, const char* key)
    {
        for (const auto& [k, v] : o.userStrings)
            if (k == key) return v;
        return std::string();
    }
};

// One point at (x, y, z) under a prim with the transform given: where it comes out.
ON_3dPoint placed(const std::string& xformLines, const ON_3dPoint& at, const std::string& parentLines = std::string())
{
    char pt[120];
    std::snprintf(pt, sizeof pt, "(%g, %g, %g)", at.x, at.y, at.z);
    std::string body = "def Xform \"Top\"\n{\n" + parentLines + "    def Xform \"X\"\n    {\n" + xformLines + "        def Points \"Pt\"\n        {\n            point3f[] points = [" + pt +
                       "]\n        }\n    }\n}\n";
    const dn::UsdReadResult r = dn::readUsdText(usda(body));
    if (!r.ok || r.pieces.size() != 1) return ON_3dPoint::UnsetPoint;
    const auto* pc = ON_PointCloud::Cast(r.pieces[0].geometry.get());
    return pc && pc->m_P.Count() == 1 ? pc->m_P[0] : ON_3dPoint::UnsetPoint;
}

}  // namespace

TEST(usd_in_1_text_parser)
{
    using namespace dn::usd;
    const std::string text = R"(#usda 1.0
(
    "a comment string"
    defaultPrim = "World"
    metersPerUnit = 0.01
    upAxis = "Y"
    customLayerData = {
        string creator = "Hand"
        dictionary nested = {
            bool yes = 1
        }
    }
    subLayers = [@./a.usda@, @b.usda@ (offset = 10)]
)

# a comment line
def Xform "World" (
    kind = "assembly"
    prepend references = [@./chair.usda@</Chair>, </Local>]
    variants = {
        string size = "big"
    }
    prepend variantSets = "size"
)
{
    custom string userProperties:note = "say \"hi\""
    double3 xformOp:translate = (1, -2.5, 3e2)
    double3 xformOp:translate.timeSamples = {
        1: (0, 0, 0),
        2.5: (1, 1, 1),
    }
    uniform token[] xformOpOrder = ["xformOp:translate", "!invert!xformOp:rotateX"]
    matrix4d xformOp:transform = ( (1, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0), (5, 6, 7, 1) )
    float3[] extent = [(-inf, 0, 0), (inf, 1, 1)]
    int[] empty = []
    rel material:binding = </World/Looks/Red>
    prepend rel many = [</A>, </B>]
    token outputs:surface.connect = </World/Looks/Red/S.outputs:surface>
    float inputs:x = 1 (
        doc = "one"
        interpolation = "faceVarying"
    )
    asset inputs:file = @tex/wood.png@
    string blocked = None
    reorder nameChildren = ["B", "A"]

    def Mesh "A" (
        active = false
    )
    {
        int[] faceVertexCounts = [3, 4]; int[] faceVertexIndices = [0, 1, 2, 0, 2, 3, 1]
        '''triple'''
    }

    over "B"
    {
    }

    variantSet "size" = {
        "big" (
            doc = "the big one"
        ) {
            double size = 4

            def Cube "G"
            {
            }
        }
        "small" {
            double size = 1
        }
    }
}

class "Proto"
{
}
)";
    // The stray '''triple''' is not a statement: the file is refused there with its line.
    {
        Layer l;
        std::string err;
        CHECK(!parseText(text, l, err));
        CHECK(err.find("a property was expected in prim A (line 52)") != std::string::npos);
    }
    std::string good = text;
    good.erase(good.find("        '''triple'''\n"), std::string("        '''triple'''\n").size());
    Layer l;
    std::string err;
    CHECK(parseText(good, l, err));
    CHECK(err.empty() && l.roots.size() == 2 && l.prims == 5);
    if (l.roots.size() == 2) {
        CHECK(l.metaValue("doc") && l.metaValue("doc")->text == "a comment string");
        CHECK(l.metaValue("metersPerUnit") && l.metaValue("metersPerUnit")->number == 0.01);
        const Value* cld = l.metaValue("customLayerData");
        CHECK(cld && cld->kind == Value::Kind::Dictionary && cld->entry("creator") && cld->entry("creator")->text == "Hand");
        CHECK(cld && cld->entry("nested") && cld->entry("nested")->entry("yes") && cld->entry("nested")->entry("yes")->isTrue());
        const Value* sub = l.metaValue("subLayers");
        CHECK(sub && sub->kind == Value::Kind::List && sub->items.size() == 2 && sub->items[1].text == "b.usda");
        const Prim& w = l.roots[0];
        CHECK(w.spec == "def" && w.type == "Xform" && w.name == "World" && w.kids.size() == 2 && w.variantSets.size() == 1);
        CHECK(l.roots[1].spec == "class" && l.roots[1].type.empty() && l.roots[1].name == "Proto");
        const Value* refs = w.metaValue("references");
        CHECK(refs && refs->kind == Value::Kind::List && refs->items.size() == 2);
        if (refs && refs->items.size() == 2) {
            CHECK(refs->items[0].kind == Value::Kind::Asset && refs->items[0].text == "./chair.usda" && refs->items[0].target == "/Chair");
            CHECK(refs->items[1].kind == Value::Kind::Path && refs->items[1].text == "/Local");
        }
        CHECK(w.metaValue("variants") && w.metaValue("variants")->entry("size") && w.metaValue("variants")->entry("size")->text == "big");
        const Property* note = w.prop("userProperties:note");
        CHECK(note && note->custom && note->value && note->value->text == "say \"hi\"");
        const Property* tr = w.prop("xformOp:translate");
        CHECK(tr && tr->value && tr->value->kind == Value::Kind::Numbers && tr->value->width == 3 && tr->value->numbers[1] == -2.5 && tr->value->numbers[2] == 300);
        CHECK(tr && tr->samples && tr->samples->size() == 2 && (*tr->samples)[1].first == 2.5 && (*tr->samples)[1].second.numbers[2] == 1);
        const Property* order = w.prop("xformOpOrder");
        CHECK(order && order->uniform && order->value && order->value->texts.size() == 2 && order->value->texts[1] == "!invert!xformOp:rotateX");
        const Property* m = w.prop("xformOp:transform");
        CHECK(m && m->value && m->value->numbers.size() == 16 && m->value->numbers[13] == 6);
        const Property* ext = w.prop("extent");
        CHECK(ext && ext->value && ext->value->array && ext->value->count() == 2 && std::isinf(ext->value->numbers[0]) && ext->value->numbers[0] < 0);
        CHECK(w.prop("empty") && w.prop("empty")->value && w.prop("empty")->value->array && w.prop("empty")->value->numbers.empty());
        CHECK(w.prop("material:binding") && w.prop("material:binding")->targets == std::vector<std::string>{"/World/Looks/Red"});
        CHECK(w.prop("many") && w.prop("many")->targets.size() == 2);
        const Property* surf = w.prop("outputs:surface");
        CHECK(surf && surf->targets == std::vector<std::string>{"/World/Looks/Red/S.outputs:surface"} && !surf->value);
        const Property* x = w.prop("inputs:x");
        CHECK(x && x->value && x->value->number == 1 && x->metaValue("interpolation") && x->metaValue("interpolation")->text == "faceVarying");
        CHECK(w.prop("inputs:file") && w.prop("inputs:file")->value->kind == Value::Kind::Asset && w.prop("inputs:file")->value->text == "tex/wood.png");
        CHECK(w.prop("blocked") && w.prop("blocked")->value->kind == Value::Kind::Blocked);
        CHECK(w.kids[0].name == "A" && w.kids[0].metaValue("active") && !w.kids[0].metaValue("active")->isTrue());
        CHECK(w.kids[0].prop("faceVertexIndices") && w.kids[0].prop("faceVertexIndices")->value->numbers.size() == 7);
        CHECK(w.kids[1].spec == "over" && w.kids[1].name == "B");
        const VariantSet& vs = w.variantSets[0];
        CHECK(vs.name == "size" && vs.variants.size() == 2 && vs.variants[0].name == "big" && vs.variants[0].body && vs.variants[0].body->kids.size() == 1);
        CHECK(vs.variants[1].body && vs.variants[1].body->prop("size") && vs.variants[1].body->prop("size")->value->number == 1);
    }
    // What is not USD text, and text that stops early: refused with the reason.
    for (const auto& [bad, why] : std::vector<std::pair<std::string, std::string>>{
             {"hello", "#usda"},
             {"#usda 1.0\ndef Xform \"A\"\n{\n    int[] a = [1, 2\n", "not closed"},
             {"#usda 1.0\ndef Xform \"A\"\n{\n", "not closed"},
             {"#usda 1.0\ndef Xform \"A\n{\n}\n", "string is not closed"},
             {"#usda 1.0\nfoo Xform \"A\"\n{\n}\n", "def, class or over"},
             {"#usda 1.0\n(\n    upAxis = \n", "value was expected"},
             {"#usda 1.0\ndef \"A\"\n{\n    float3[] p = [(1, 2, 3), (4, 5)]\n}\n", "different sizes"}}) {
        Layer x;
        std::string e;
        CHECK(!parseText(bad, x, e));
        if (e.find(why) == std::string::npos) std::printf("    said: %s (wanted: %s)\n", e.c_str(), why.c_str());
        CHECK(e.find(why) != std::string::npos);
    }
    CHECK(isText("#usda 1.0\n") && isText("\xEF\xBB\xBF#usda 1.0\n") && !isText("PXR-USDC") && !isText(""));
}

TEST(usd_in_2_meshes)
{
    // A box 2 x 3 x 4 of six quads.
    {
        const dn::UsdReadResult r = dn::readUsdText(usda(boxMesh("Box", 2, 3, 4)));
        CHECK(r.ok && r.pieces.size() == 1 && r.unitSaid && r.upSaid && r.upAxis == "Z" && r.metersPerUnit == 1);
        const auto* m = r.pieces.empty() ? nullptr : ON_Mesh::Cast(r.pieces[0].geometry.get());
        CHECK(m && m->IsValid() && m->IsClosed() && m->FaceCount() == 6 && m->VertexCount() == 8 && m->QuadCount() == 6);
        CHECK(m && near(volumeOf(m), 24) && boxIs(boxOf(m), P(0, 0, 0), P(2, 3, 4)));
        CHECK(!r.pieces.empty() && r.pieces[0].name == "Box" && r.pieces[0].path == "/Box" && r.pieces[0].type == "Mesh" && r.pieces[0].groups.empty());
        CHECK(r.made.count("mesh") && r.made.at("mesh") == 1 && r.subds == 0 && r.ngons == 0);
    }
    // The same faces turned the other way and said to be left-handed: the same solid.
    {
        std::string b = boxMesh("Box", 2, 3, 4, "uniform token orientation = \"leftHanded\"\n    uniform token subdivisionScheme = \"none\"");
        const std::string was = "[0, 3, 2, 1, 4, 5, 6, 7, 0, 1, 5, 4, 1, 2, 6, 5, 2, 3, 7, 6, 3, 0, 4, 7]";
        const std::string turned = "[1, 2, 3, 0, 7, 6, 5, 4, 4, 5, 1, 0, 5, 6, 2, 1, 6, 7, 3, 2, 7, 4, 0, 3]";
        b.replace(b.find(was), was.size(), turned);
        const dn::UsdReadResult r = dn::readUsdText(usda(b));
        const auto* m = r.pieces.empty() ? nullptr : ON_Mesh::Cast(r.pieces[0].geometry.get());
        CHECK(m && m->IsClosed() && near(volumeOf(m), 24));
    }
    // Normals by corner (flat faces) and texture coordinates by corner with indices: points with two normals are two
    // vertices, the mesh stays closed.
    {
        std::string normals = "normal3f[] normals = [";
        const char* dirs[6] = {"(0, 0, -1)", "(0, 0, 1)", "(0, -1, 0)", "(1, 0, 0)", "(0, 1, 0)", "(-1, 0, 0)"};
        for (int f = 0; f < 6; ++f)
            for (int c = 0; c < 4; ++c) normals += std::string(f + c ? ", " : "") + dirs[f];
        normals += "] (\n        interpolation = \"faceVarying\"\n    )\n";
        std::string st = "    texCoord2f[] primvars:st = [(0, 0), (1, 0), (1, 1), (0, 1)] (\n        interpolation = \"faceVarying\"\n    )\n    int[] primvars:st:indices = [";
        for (int k = 0; k < 24; ++k) st += std::string(k ? ", " : "") + std::to_string(k % 4);
        st += "]\n    uniform token subdivisionScheme = \"none\"";
        const dn::UsdReadResult r = dn::readUsdText(usda(boxMesh("Box", 2, 3, 4, normals + st)));
        const auto* m = r.pieces.empty() ? nullptr : ON_Mesh::Cast(r.pieces[0].geometry.get());
        CHECK(m && m->IsValid() && m->VertexCount() == 24 && m->HasVertexNormals() && m->HasTextureCoordinates() && m->IsClosed());
        CHECK(m && near(volumeOf(m), 24));
        bool flat = m != nullptr;
        for (int f = 0; m && f < m->FaceCount(); ++f) {
            ON_3dVector fn;
            m->m_F[f].ComputeFaceNormal(m->m_V.Array(), fn);
            for (int c = 0; c < 4; ++c) flat = flat && ON_3dVector(m->m_N[m->m_F[f].vi[c]]).IsParallelTo(fn, 1e-3) == 1;
        }
        CHECK(flat);
    }
    // Faces of more sides: a hexagon of radius 1 (area 3 sqrt(3) / 2) and an L of area 3 that a fan from its first
    // corner would get wrong.
    {
        std::string hex = "def Mesh \"Hex\"\n{\n    point3f[] points = [";
        for (int k = 0; k < 6; ++k) {
            char b[80];
            std::snprintf(b, sizeof b, "%s(%.12g, %.12g, 0)", k ? ", " : "", std::cos(k * kPi / 3), std::sin(k * kPi / 3));
            hex += b;
        }
        hex += "]\n    int[] faceVertexCounts = [6]\n    int[] faceVertexIndices = [0, 1, 2, 3, 4, 5]\n}\n";
        const std::string ell = "def Mesh \"Ell\"\n{\n    point3f[] points = [(2, 0, 5), (2, 1, 5), (1, 1, 5), (1, 2, 5), (0, 2, 5), (0, 0, 5)]\n"
                                "    int[] faceVertexCounts = [6]\n    int[] faceVertexIndices = [0, 1, 2, 3, 4, 5]\n}\n";
        const dn::UsdReadResult r = dn::readUsdText(usda(hex + ell));
        const auto* h = named(r, "Hex");
        const auto* e = named(r, "Ell");
        const auto* hm = h ? ON_Mesh::Cast(h->geometry.get()) : nullptr;
        const auto* em = e ? ON_Mesh::Cast(e->geometry.get()) : nullptr;
        CHECK(r.ngons == 2 && hm && hm->FaceCount() == 4 && near(dn::meshArea(*hm), 1.5 * std::sqrt(3.0), 1e-5));
        CHECK(em && em->FaceCount() == 4 && near(dn::meshArea(*em), 3, 1e-5));
        bool up = em != nullptr;
        for (int f = 0; em && f < em->FaceCount(); ++f) {
            ON_3dVector fn;
            up = up && em->m_F[f].ComputeFaceNormal(em->m_V.Array(), fn) && fn.z > 0.99;
        }
        CHECK(up);
        // Neither says what kind of surface it is: meshes (USD's own default would be a subdivision cage).
        CHECK(r.subds == 0 && r.subdAsMesh == 0);
    }
    // A face switched off as a hole is left out; a mesh whose lists do not fit is refused with the reason.
    {
        const dn::UsdReadResult r = dn::readUsdText(usda(boxMesh("Open", 2, 3, 4, "int[] holeIndices = [1]\n    uniform token subdivisionScheme = \"none\"")));
        const auto* m = r.pieces.empty() ? nullptr : ON_Mesh::Cast(r.pieces[0].geometry.get());
        CHECK(m && m->FaceCount() == 5 && !m->IsClosed());
        std::string bad = boxMesh("Bad", 2, 3, 4);
        bad.replace(bad.find("3, 0, 4, 7]"), 11, "3, 0, 4, 9]");
        std::string shortList = boxMesh("Short", 2, 3, 4);
        shortList.replace(shortList.find(", 3, 0, 4, 7]"), 13, "]");
        const dn::UsdReadResult r2 = dn::readUsdText(usda(bad + shortList + boxMesh("Good", 1, 1, 1)));
        CHECK(r2.ok && r2.pieces.size() == 1 && r2.pieces[0].name == "Good" && r2.failed.size() == 2);
        CHECK(r2.failed.count("Mesh: a face names a point that is not there") && r2.failed.count("Mesh: its face list does not fit its corners"));
    }
}

TEST(usd_in_3_subd)
{
    auto creases = [](const ON_SubD* s) {
        int n = 0;
        ON_SubDEdgeIterator it(*s);
        for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge()) n += e->IsCrease() ? 1 : 0;
        return n;
    };
    // A cage the file says is one: a SubD of 6 faces, smooth all over.
    {
        const dn::UsdReadResult r = dn::readUsdText(usda(boxMesh("Cage", 2, 2, 2, "uniform token subdivisionScheme = \"catmullClark\"")));
        const auto* s = r.pieces.empty() ? nullptr : ON_SubD::Cast(r.pieces[0].geometry.get());
        CHECK(r.subds == 1 && s && s->IsValid() && s->FaceCount() == 6 && s->VertexCount() == 8 && creases(s) == 0);
        CHECK(r.made.count("SubD") && r.made.at("SubD") == 1);
    }
    // The four top edges creased, edge by edge and as one closed chain (a sharpness of 3: counted as weaker than full).
    {
        const std::string byEdge = "int[] creaseIndices = [4, 5, 5, 6, 6, 7, 7, 4]\n    int[] creaseLengths = [2, 2, 2, 2]\n    float[] creaseSharpnesses = [10, 10, 10, 10]\n"
                                   "    uniform token subdivisionScheme = \"catmullClark\"";
        const dn::UsdReadResult r = dn::readUsdText(usda(boxMesh("Cage", 2, 2, 2, byEdge)));
        const auto* s = r.pieces.empty() ? nullptr : ON_SubD::Cast(r.pieces[0].geometry.get());
        CHECK(s && s->IsValid() && creases(s) == 4 && r.softCreases == 0);
        const std::string chain = "int[] creaseIndices = [4, 5, 6, 7, 4]\n    int[] creaseLengths = [5]\n    float[] creaseSharpnesses = [3]\n"
                                  "    uniform token subdivisionScheme = \"catmullClark\"";
        const dn::UsdReadResult r2 = dn::readUsdText(usda(boxMesh("Cage", 2, 2, 2, chain)));
        const auto* s2 = r2.pieces.empty() ? nullptr : ON_SubD::Cast(r2.pieces[0].geometry.get());
        CHECK(s2 && s2->IsValid() && creases(s2) == 4 && r2.softCreases == 4);
    }
    // A cage of more faces than the limit comes in as a mesh, and is said.
    {
        const int n = 230;  // 52900 quads
        std::string pts = "point3f[] points = [", counts = "int[] faceVertexCounts = [", idx = "int[] faceVertexIndices = [";
        for (int j = 0; j <= n; ++j)
            for (int i = 0; i <= n; ++i) pts += (i + j ? ", (" : "(") + std::to_string(i) + ", " + std::to_string(j) + ", 0)";
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const int a = j * (n + 1) + i;
                counts += i + j ? ", 4" : "4";
                idx += (i + j ? ", " : "") + std::to_string(a) + ", " + std::to_string(a + 1) + ", " + std::to_string(a + n + 2) + ", " + std::to_string(a + n + 1);
            }
        const std::string body = "def Mesh \"Big\"\n{\n    " + pts + "]\n    " + counts + "]\n    " + idx + "]\n    uniform token subdivisionScheme = \"catmullClark\"\n}\n";
        const auto t0 = std::chrono::steady_clock::now();
        const dn::UsdReadResult r = dn::readUsdText(usda(body));
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        const auto* m = r.pieces.empty() ? nullptr : ON_Mesh::Cast(r.pieces[0].geometry.get());
        CHECK(r.subds == 0 && r.subdAsMesh == 1 && m && m->FaceCount() == n * n && m->VertexCount() == (n + 1) * (n + 1));
        std::printf("    52900 quads of text (%zu bytes) read as a mesh in %.3f s\n", body.size(), s);
        CHECK(s < 5);
    }
}

TEST(usd_in_4_exact_shapes_and_units)
{
    const std::string shapes =
        "def Cube \"Cube\"\n{\n    double size = 3\n}\n"
        "def Sphere \"Ball\"\n{\n    double radius = 2\n}\n"
        "def Cylinder \"Tube\"\n{\n    uniform token axis = \"X\"\n    double height = 4\n    double radius = 1\n}\n"
        "def Cone \"Cone\"\n{\n    double height = 3\n    double radius = 2\n}\n"
        "def Capsule \"Pill\"\n{\n    double height = 2\n    double radius = 1\n}\n"
        "def Plane \"Sheet\"\n{\n    double width = 2\n    double length = 4\n}\n"
        "def Cylinder_1 \"Taper\"\n{\n    double height = 3\n    double radiusBottom = 2\n    double radiusTop = 1\n}\n"
        "def Xform \"Squash\"\n{\n    float3 xformOp:scale = (1, 2, 3)\n    uniform token[] xformOpOrder = [\"xformOp:scale\"]\n    def Sphere \"Egg\"\n    {\n        double radius = 1\n    }\n}\n"
        "def Cube \"Default\"\n{\n}\n";
    const dn::UsdReadResult r = dn::readUsdText(usda(shapes));
    CHECK(r.ok && r.pieces.size() == 9 && r.failed.empty());
    auto brep = [&](const char* name) {
        const auto* p = named(r, name);
        return p ? ON_Brep::Cast(p->geometry.get()) : nullptr;
    };
    const ON_Brep* cube = brep("Cube");
    CHECK(cube && cube->IsValid() && cube->IsSolid() && cube->m_F.Count() == 6 && near(volumeOf(cube), 27) && boxIs(boxOf(cube), P(-1.5, -1.5, -1.5), P(1.5, 1.5, 1.5)));
    const ON_Brep* ball = brep("Ball");
    CHECK(ball && ball->IsValid() && ball->IsSolid() && near(volumeOf(ball), 4.0 / 3 * kPi * 8, 1e-5) && boxIs(boxOf(ball), P(-2, -2, -2), P(2, 2, 2), 1e-6));
    const ON_Brep* tube = brep("Tube");
    CHECK(tube && tube->IsValid() && tube->IsSolid() && near(volumeOf(tube), 4 * kPi, 1e-5) && boxIs(boxOf(tube), P(-2, -1, -1), P(2, 1, 1), 1e-6));
    const ON_Brep* cone = brep("Cone");
    CHECK(cone && cone->IsValid() && cone->IsSolid() && near(volumeOf(cone), 4 * kPi, 1e-5) && boxIs(boxOf(cone), P(-2, -2, -1.5), P(2, 2, 1.5), 1e-6));
    // The cone's point is up.
    if (cone) {
        ON_BoundingBox topHalf;
        for (int i = 0; i < cone->m_V.Count(); ++i)
            if (cone->m_V[i].point.z > 1.4) topHalf.Set(cone->m_V[i].point, true);
        CHECK(topHalf.IsValid() && topHalf.Diagonal().Length() < 1e-9);
    }
    const ON_Brep* pill = brep("Pill");
    CHECK(pill && pill->IsValid() && pill->IsSolid() && near(volumeOf(pill), 2 * kPi + 4.0 / 3 * kPi, 1e-5) && boxIs(boxOf(pill), P(-1, -1, -2), P(1, 1, 2), 1e-6));
    const ON_Brep* sheet = brep("Sheet");
    CHECK(sheet && sheet->IsValid() && !sheet->IsSolid() && sheet->m_F.Count() == 1 && near(dn::brepArea(*sheet).value, 8) && boxIs(boxOf(sheet), P(-1, -2, 0), P(1, 2, 0)));
    const ON_Brep* taper = brep("Taper");
    CHECK(taper && taper->IsValid() && taper->IsSolid() && near(volumeOf(taper), 7 * kPi, 1e-5) && boxIs(boxOf(taper), P(-2, -2, -1.5), P(2, 2, 1.5), 1e-6));
    // A ball scaled unevenly is still a valid closed solid of the right volume. The transform that holds it alone
    // gives its name.
    const ON_Brep* egg = brep("Squash");
    CHECK(egg && egg->IsValid() && egg->IsSolid() && near(volumeOf(egg), 4.0 / 3 * kPi * 6, 1e-4) && boxIs(boxOf(egg), P(-1, -2, -3), P(1, 2, 3), 1e-6));
    const ON_Brep* def = brep("Default");
    CHECK(def && near(volumeOf(def), 8));
    CHECK(r.made.count("solid") && r.made.at("solid") == 8 && r.made.count("surface") && r.made.at("surface") == 1);

    // A file that says neither its unit nor which way is up: USD's own, centimetres and Y up. Into a model in
    // millimetres: ten times, and (x, y, z) becomes (x, -z, y).
    {
        const std::string body = "def Xform \"A\"\n{\n    double3 xformOp:translate = (0, 5, 1)\n    uniform token[] xformOpOrder = [\"xformOp:translate\"]\n\n    def Cube \"C\"\n    {\n        double size = 2\n    }\n}\n";
        Model m;
        CHECK(m.importText("yup.usda", "#usda 1.0\n\n" + body));
        if (!m.ok) std::printf("    %s\n", m.report.c_str());
        const dn::Object* a = m.named("A");
        CHECK(m.ids.size() == 1 && a && near(volumeOf(a->geometry.get()), 8000) && boxIs(boxOf(a->geometry.get()), P(-10, -20, 40), P(10, 0, 60), 1e-6));
        CHECK(m.report.find("does not say its unit") != std::string::npos && m.report.find("scaled by 10 into millimeters") != std::string::npos);
        CHECK(m.report.find("turned Z up") != std::string::npos);
        CHECK(a && Model::text(*a, "usd_path") == "/A/C");
    }
    // Inches, Z up, into metres; and into a model with no unit (nothing scaled).
    {
        const std::string text = usda("def Cube \"C\"\n{\n    double size = 10\n}\n", "metersPerUnit = 0.0254\n    upAxis = \"Z\"");
        Model m(ON::LengthUnitSystem::Meters);
        CHECK(m.importText("inch.usda", text));
        const dn::Object* c = m.named("C");
        CHECK(c && near(volumeOf(c->geometry.get()), std::pow(0.254, 3)) && m.report.find("The file is in inches, scaled by 0.0254 into meters; Z is up.") != std::string::npos);
        Model n(ON::LengthUnitSystem::None);
        CHECK(n.importText("inch.usda", text));
        const dn::Object* c2 = n.named("C");
        CHECK(c2 && near(volumeOf(c2->geometry.get()), 1000) && n.report.find("nothing was scaled") != std::string::npos);
    }
}

TEST(usd_in_5_transforms)
{
    const std::string order = "        uniform token[] xformOpOrder = ";
    // Translate, turn, scale as Blender writes them: the point is scaled first, turned next, moved last.
    CHECK(placed("        double3 xformOp:translate = (10, 0, 3)\n        float3 xformOp:rotateXYZ = (0, 0, 90)\n        float3 xformOp:scale = (1, 2, 3)\n" + order +
                     "[\"xformOp:translate\", \"xformOp:rotateXYZ\", \"xformOp:scale\"]\n",
                 P(1, 1, 1))
              .DistanceTo(P(8, 1, 6)) < 1e-9);
    // rotateXYZ turns about X first, rotateZYX about Z first: the same angles, another place.
    CHECK(placed("        float3 xformOp:rotateXYZ = (90, 0, 90)\n" + order + "[\"xformOp:rotateXYZ\"]\n", P(0, 1, 0)).DistanceTo(P(0, 0, 1)) < 1e-9);
    CHECK(placed("        float3 xformOp:rotateZYX = (90, 0, 90)\n" + order + "[\"xformOp:rotateZYX\"]\n", P(0, 1, 0)).DistanceTo(P(-1, 0, 0)) < 1e-9);
    CHECK(placed("        float xformOp:rotateY = 90\n" + order + "[\"xformOp:rotateY\"]\n", P(1, 0, 0)).DistanceTo(P(0, 0, -1)) < 1e-9);
    // A quaternion (real part first): a quarter turn about Z.
    CHECK(placed("        quatf xformOp:orient = (0.7071067811865476, 0, 0, 0.7071067811865476)\n" + order + "[\"xformOp:orient\"]\n", P(1, 0, 0)).DistanceTo(P(0, 1, 0)) < 1e-9);
    // A whole matrix, written for row vectors: the move is in its last row.
    CHECK(placed("        matrix4d xformOp:transform = ( (0, 1, 0, 0), (-1, 0, 0, 0), (0, 0, 1, 0), (5, 6, 7, 1) )\n" + order + "[\"xformOp:transform\"]\n", P(1, 0, 0)).DistanceTo(P(5, 7, 7)) < 1e-9);
    // An op and its inverse (a pivot): nothing; a pivot round which it turns.
    CHECK(placed("        double3 xformOp:translate:pivot = (3, 4, 5)\n" + order + "[\"xformOp:translate:pivot\", \"!invert!xformOp:translate:pivot\"]\n", P(1, 2, 3)).DistanceTo(P(1, 2, 3)) < 1e-9);
    CHECK(placed("        double3 xformOp:translate:pivot = (1, 0, 0)\n        float xformOp:rotateZ = 180\n" + order +
                     "[\"xformOp:translate:pivot\", \"xformOp:rotateZ\", \"!invert!xformOp:translate:pivot\"]\n",
                 P(0, 0, 0))
              .DistanceTo(P(2, 0, 0)) < 1e-9);
    // Ops that are there but not named in the order do nothing; the parent's transform is applied after the prim's
    // own, unless the prim starts over.
    CHECK(placed("        double3 xformOp:translate = (9, 9, 9)\n", P(1, 2, 3)).DistanceTo(P(1, 2, 3)) < 1e-9);
    const std::string parent = "    double3 xformOp:translate = (100, 0, 0)\n    uniform token[] xformOpOrder = [\"xformOp:translate\"]\n";
    CHECK(placed("        float3 xformOp:scale = (2, 2, 2)\n" + order + "[\"xformOp:scale\"]\n", P(1, 0, 0), parent).DistanceTo(P(102, 0, 0)) < 1e-9);
    CHECK(placed("        float3 xformOp:scale = (2, 2, 2)\n" + order + "[\"!resetXformStack!\", \"xformOp:scale\"]\n", P(1, 0, 0), parent).DistanceTo(P(2, 0, 0)) < 1e-9);
    // A value that changes over time: its first value, and counted.
    {
        const std::string body = "def Xform \"X\"\n{\n    double3 xformOp:translate.timeSamples = {\n        1: (4, 0, 0),\n        2: (8, 0, 0),\n    }\n" +
                                 std::string("    uniform token[] xformOpOrder = [\"xformOp:translate\"]\n    def Cube \"C\"\n    {\n        double size = 2\n    }\n}\n");
        const dn::UsdReadResult r = dn::readUsdText(usda(body));
        CHECK(r.animated == 1 && r.pieces.size() == 1 && boxIs(boxOf(r.pieces[0].geometry.get()), P(3, -1, -1), P(5, 1, 1), 1e-9));
    }
    // A mirror (a scale of -1): the mesh is still a closed solid facing out.
    {
        const std::string body = "def Xform \"M\"\n{\n    float3 xformOp:scale = (-1, 1, 1)\n    uniform token[] xformOpOrder = [\"xformOp:scale\"]\n" + boxMesh("Box", 2, 3, 4) + "}\n";
        const dn::UsdReadResult r = dn::readUsdText(usda(body));
        const auto* m = r.pieces.empty() ? nullptr : ON_Mesh::Cast(r.pieces[0].geometry.get());
        CHECK(m && m->IsClosed() && near(volumeOf(m), 24) && boxIs(boxOf(m), P(-2, 0, 0), P(0, 3, 4)));
        const std::string solid = "def Xform \"M\"\n{\n    float3 xformOp:scale = (-1, 2, 1)\n    uniform token[] xformOpOrder = [\"xformOp:scale\"]\n    def Cylinder \"C\"\n    {\n    }\n}\n";
        const dn::UsdReadResult r2 = dn::readUsdText(usda(solid));
        const auto* b = r2.pieces.empty() ? nullptr : ON_Brep::Cast(r2.pieces[0].geometry.get());
        CHECK(b && b->IsValid() && b->IsSolid() && near(volumeOf(b), 4 * kPi, 1e-4) && boxIs(boxOf(b), P(-1, -2, -1), P(1, 2, 1), 1e-6));
    }
}

TEST(usd_in_6_curves_surfaces_points)
{
    const std::string body =
        "def BasisCurves \"Bez\"\n{\n    uniform token type = \"cubic\"\n    uniform token basis = \"bezier\"\n    int[] curveVertexCounts = [4]\n"
        "    point3f[] points = [(0, 0, 0), (1, 2, 0), (3, 2, 0), (4, 0, 0)]\n}\n"
        "def BasisCurves \"Lines\"\n{\n    uniform token type = \"linear\"\n    int[] curveVertexCounts = [3, 2]\n"
        "    point3f[] points = [(0, 0, 0), (3, 0, 0), (3, 4, 0), (0, 0, 9), (0, 0, 10)]\n}\n"
        "def BasisCurves \"Ring\"\n{\n    uniform token type = \"linear\"\n    uniform token wrap = \"periodic\"\n    int[] curveVertexCounts = [4]\n"
        "    point3f[] points = [(0, 0, 0), (2, 0, 0), (2, 2, 0), (0, 2, 0)]\n}\n"
        "def BasisCurves \"Through\"\n{\n    uniform token type = \"cubic\"\n    uniform token basis = \"catmullRom\"\n    int[] curveVertexCounts = [5]\n"
        "    point3f[] points = [(0, 0, 0), (1, 0, 0), (2, 1, 0), (3, 1, 0), (4, 0, 0)]\n}\n"
        "def BasisCurves \"Spline\"\n{\n    uniform token type = \"cubic\"\n    uniform token basis = \"bspline\"\n    int[] curveVertexCounts = [5]\n"
        "    point3f[] points = [(0, 0, 0), (1, 1, 0), (2, 0, 0), (3, 1, 0), (4, 0, 0)]\n}\n"
        "def NurbsCurves \"Arc\"\n{\n    int[] curveVertexCounts = [3]\n    int[] order = [3]\n    double[] knots = [0, 0, 0, 1, 1, 1]\n"
        "    point3f[] points = [(1, 0, 0), (1, 1, 0), (0, 1, 0)]\n    double[] pointWeights = [1, 0.7071067811865476, 1]\n}\n"
        "def NurbsPatch \"Flat\"\n{\n    int uVertexCount = 2\n    int vVertexCount = 2\n    int uOrder = 2\n    int vOrder = 2\n    double[] uKnots = [0, 0, 1, 1]\n"
        "    double[] vKnots = [0, 0, 1, 1]\n    point3f[] points = [(0, 0, 0), (2, 0, 0), (0, 3, 0), (2, 3, 0)]\n    int[] trimCurve:counts = [1]\n}\n"
        "def Points \"Dots\"\n{\n    point3f[] points = [(0, 0, 0), (1, 0, 0), (0, 5, 0)]\n}\n";
    const dn::UsdReadResult r = dn::readUsdText(usda(body));
    if (!r.failed.empty())
        for (const auto& [w, n] : r.failed) std::printf("    failed: %s\n", w.c_str());
    CHECK(r.ok && r.failed.empty() && r.pieces.size() == 9);
    auto curve = [&](const char* name) {
        const auto* p = named(r, name);
        return p ? ON_Curve::Cast(p->geometry.get()) : nullptr;
    };
    const ON_Curve* bez = curve("Bez");
    CHECK(bez && bez->IsValid() && bez->Degree() == 3 && bez->PointAtStart().DistanceTo(P(0, 0, 0)) < 1e-12 && bez->PointAtEnd().DistanceTo(P(4, 0, 0)) < 1e-12);
    CHECK(bez && bez->PointAt(bez->Domain().Mid()).DistanceTo(P(2, 1.5, 0)) < 1e-9);
    // Two polylines from one prim: two objects in one group.
    int lines = 0, group = 0;
    double length = 0;
    for (const auto& p : r.pieces)
        if (p.name == "Lines") {
            ++lines;
            CHECK(p.group > 0 && (group == 0 || group == p.group));
            group = p.group;
            if (const auto* c = ON_Curve::Cast(p.geometry.get())) length += dn::geval::curveLength(*c);
        }
    CHECK(lines == 2 && near(length, 3 + 4 + 1));
    const ON_Curve* ring = curve("Ring");
    CHECK(ring && ring->IsClosed() && near(dn::geval::curveLength(*ring), 8));
    // Catmull-Rom runs through its inner points: from the second to the one before the last.
    const ON_Curve* through = curve("Through");
    CHECK(through && through->IsValid() && through->PointAtStart().DistanceTo(P(1, 0, 0)) < 1e-12 && through->PointAtEnd().DistanceTo(P(3, 1, 0)) < 1e-12);
    if (through) {
        ON_3dPoint on;
        CHECK(dn::closestPointOn(*through, P(2, 1, 0), on) && on.DistanceTo(P(2, 1, 0)) < 1e-6);
    }
    const ON_NurbsCurve* spline = ON_NurbsCurve::Cast(curve("Spline"));
    CHECK(spline && spline->IsValid() && spline->Degree() == 3 && spline->CVCount() == 5);
    // A quarter of a circle of radius 1 as a rational curve: every point of it is 1 from the middle.
    const ON_Curve* arc = curve("Arc");
    CHECK(arc && arc->IsValid() && arc->Degree() == 2);
    for (double t = 0; arc && t <= 1.0001; t += 0.125) CHECK(near(arc->PointAt(arc->Domain().ParameterAt(t)).DistanceTo(P(0, 0, 0)), 1, 1e-12));
    const auto* flat = named(r, "Flat");
    const ON_Brep* fb = flat ? ON_Brep::Cast(flat->geometry.get()) : nullptr;
    CHECK(fb && fb->IsValid() && fb->m_F.Count() == 1 && near(dn::brepArea(*fb).value, 6) && r.trimmed == 1);
    const auto* dots = named(r, "Dots");
    const ON_PointCloud* pc = dots ? ON_PointCloud::Cast(dots->geometry.get()) : nullptr;
    CHECK(pc && pc->m_P.Count() == 3 && pc->m_P[2].DistanceTo(P(0, 5, 0)) < 1e-12);
    CHECK(r.made.count("curve") && r.made.at("curve") == 7 && r.made.count("surface") && r.made.at("surface") == 1 && r.made.count("point cloud") && r.made.at("point cloud") == 1);
}

TEST(usd_in_7_names_layers_materials_and_what_is_left_out)
{
    // As Blender writes a scene: a root, a transform for each object with its shape inside, materials in a scope.
    const std::string looks =
        "    def Scope \"_materials\"\n    {\n"
        "        def Material \"Red\"\n        {\n            token outputs:surface.connect = </root/_materials/Red/Principled_BSDF.outputs:surface>\n"
        "            def Shader \"Principled_BSDF\"\n            {\n                uniform token info:id = \"UsdPreviewSurface\"\n"
        "                color3f inputs:diffuseColor = (0.8, 0.1, 0.1)\n                float inputs:metallic = 1\n                float inputs:roughness = 0.2\n"
        "                float inputs:opacity = 0.5\n                token outputs:surface\n            }\n        }\n"
        "        def Material \"Wood\"\n        {\n            token outputs:surface.connect = </root/_materials/Wood/S.outputs:surface>\n"
        "            def Shader \"S\"\n            {\n                uniform token info:id = \"UsdPreviewSurface\"\n"
        "                color3f inputs:diffuseColor.connect = </root/_materials/Wood/Tex.outputs:rgb>\n                token outputs:surface\n            }\n"
        "            def Shader \"Tex\"\n            {\n                uniform token info:id = \"UsdUVTexture\"\n                asset inputs:file = @wood.png@\n                float3 outputs:rgb\n            }\n        }\n"
        "    }\n";
    auto object = [](const char* name, const std::string& inside, const std::string& extra = std::string()) {
        return std::string("    def Xform \"") + name + "\"\n    {\n        custom string userProperties:blender:object_name = \"" + name + "\"\n" + extra + inside + "    }\n";
    };
    auto bound = [](const char* shape, const char* material) {
        return std::string("        def Cube \"") + shape + "\" (\n            prepend apiSchemas = [\"MaterialBindingAPI\"]\n        )\n        {\n            double size = 2\n            rel material:binding = </root/_materials/" +
               material + ">\n            custom string userProperties:blender:data_name = \"" + shape + "\"\n            custom int userProperties:count = 7\n        }\n";
    };
    const std::string body =
        "def Xform \"root\"\n{\n" + object("Block", bound("Cube", "Red")) + object("Plank", bound("Cube_001", "Wood")) +
        object("Ghost", "        def Cube \"G\"\n        {\n            double size = 2\n        }\n", "        token visibility = \"invisible\"\n") +
        object("Tinted", "        def Cube \"T\"\n        {\n            double size = 2\n        }\n", "        color3f[] primvars:displayColor = [(0, 1, 0)]\n") +
        "    def Xform \"Set\"\n    {\n" + "        def Cube \"One\"\n        {\n            double size = 1\n        }\n        def Cube \"Two\"\n        {\n            double size = 1\n        }\n" +
        "        def Cube \"Guide\"\n        {\n            uniform token purpose = \"guide\"\n        }\n        def Cube \"Off\" (\n            active = false\n        )\n        {\n        }\n    }\n" +
        "    def Camera \"Cam\"\n    {\n    }\n    def DistantLight \"Sun\"\n    {\n    }\n    def SphereLight \"Lamp\"\n    {\n    }\n" + looks + "}\n";
    const dn::UsdReadResult r = dn::readUsdText(usda(body, "doc = \"Blender v5.1.1\"\n    metersPerUnit = 1\n    upAxis = \"Z\""));
    CHECK(r.ok && r.pieces.size() == 6 && r.writtenBy == "Blender v5.1.1");
    const auto* block = named(r, "Block");
    CHECK(block && block->path == "/root/Block/Cube" && block->groups == std::vector<std::string>{"root"} && block->material == "Red");
    CHECK(block && block->colour == ON_Color(231, 89, 89) && block->metallic == 1 && near(block->roughness, 0.2) && block->opacity == 0.5);
    CHECK(block && textOf(*block, "blender:data_name") == "Cube" && textOf(*block, "blender:object_name") == "Block" && textOf(*block, "count") == "7");
    const auto* plank = named(r, "Plank");
    CHECK(plank && plank->material == "Wood" && plank->colour == ON_Color::UnsetColor && r.textured == 1);
    const auto* ghost = named(r, "Ghost");
    CHECK(ghost && ghost->hidden && r.invisible == 1);
    const auto* tinted = named(r, "Tinted");
    CHECK(tinted && tinted->colour == ON_Color(0, 255, 0) && tinted->material.empty());
    // A prim that holds two objects is their layer, below the root's; the objects keep their own names.
    const auto* one = named(r, "One");
    const std::vector<std::string> rootSet = {"root", "Set"};
    CHECK(one && one->groups == rootSet && named(r, "Two"));
    CHECK(r.guides == 1 && r.inactive == 1 && r.skipped.size() == 3 && r.skipped.count("Camera") && r.skipped.count("DistantLight") && r.skipped.count("SphereLight"));

    Model m;
    CHECK(m.importText("scene.usda", usda(body, "doc = \"Blender v5.1.1\"\n    metersPerUnit = 1\n    upAxis = \"Z\"")));
    const dn::Object* b = m.named("Block");
    CHECK(m.ids.size() == 6 && b && b->color == ON_Color(231, 89, 89) && m.layerPath(*b) == "root" && near(volumeOf(b->geometry.get()), 8e9));
    CHECK(b && Model::text(*b, "usd_material") == "Red" && Model::text(*b, "Metallic") == "1" && Model::text(*b, "Roughness") == "0.2" && Model::text(*b, "Opacity") == "0.5");
    CHECK(b && Model::text(*b, "usd_path") == "/root/Block/Cube" && Model::text(*b, "count") == "7");
    const dn::Object* g = m.named("Ghost");
    CHECK(g && g->hidden && m.named("One") && m.layerPath(*m.named("One")) == "root::Set");
    for (const char* said : {"Imported 6 objects from scene.usda (USD, Blender v5.1.1): 6 solids.", "Not brought in: 1 x Camera; 1 x DistantLight; 1 x SphereLight.",
                             "1 object is invisible in the file and came in hidden.", "1 guide or proxy prim left out.", "1 prim switched off in the file left out.",
                             "1 material takes its colour from a texture", "The file is in meters, scaled by 1000 into millimeters; Z is up."}) {
        if (m.report.find(said) == std::string::npos) std::printf("    not said: %s\n    report: %s\n", said, m.report.c_str());
        CHECK(m.report.find(said) != std::string::npos);
    }
    // A material bound to a prim holds for what is below it, until one below binds another.
    {
        const std::string inherit = "def Xform \"W\"\n{\n    rel material:binding = </W/Looks/A>\n    def Cube \"P\"\n    {\n    }\n    def Cube \"Q\"\n    {\n        rel material:binding = </W/Looks/B>\n    }\n"
                                    "    def Scope \"Looks\"\n    {\n        def Material \"A\"\n        {\n            def Shader \"S\"\n            {\n                color3f inputs:diffuseColor = (1, 1, 1)\n            }\n        }\n"
                                    "        def Material \"B\"\n        {\n            def Shader \"S\"\n            {\n                color3f inputs:base_color = (0, 0, 0)\n            }\n        }\n    }\n}\n";
        const dn::UsdReadResult ri = dn::readUsdText(usda(inherit));
        CHECK(named(ri, "P") && named(ri, "P")->colour == ON_Color(255, 255, 255) && named(ri, "Q") && named(ri, "Q")->colour == ON_Color(0, 0, 0));
    }
}

TEST(usd_in_8_references_variants_layers)
{
    std::map<std::string, std::string> disk;
    const dn::UsdFiles files = [&](const std::string& path, std::string& bytes) {
        const auto it = disk.find(path);
        if (it == disk.end()) return false;
        bytes = it->second;
        return true;
    };
    // A chair in a file of its own (its material inside it), used three times: twice moved, once with another choice of
    // its size. The paths inside it follow it to where it is used.
    disk["/job/assets/chair.usda"] = usda(
        "def Xform \"Chair\" (\n    variants = {\n        string size = \"small\"\n    }\n    prepend variantSets = \"size\"\n)\n{\n"
        "    rel material:binding = </Chair/Looks/Paint>\n"
        "    variantSet \"size\" = {\n        \"small\" {\n            def Cube \"Seat\"\n            {\n                double size = 1\n            }\n        }\n"
        "        \"big\" {\n            def Cube \"Seat\"\n            {\n                double size = 4\n            }\n        }\n    }\n"
        "    def Scope \"Looks\"\n    {\n        def Material \"Paint\"\n        {\n            def Shader \"S\"\n            {\n                color3f inputs:diffuseColor = (0, 0, 1)\n            }\n        }\n    }\n}\n",
        "defaultPrim = \"Chair\"\n    metersPerUnit = 1\n    upAxis = \"Z\"");
    auto moved = [](const char* name, const char* how, double x) {
        char b[400];
        std::snprintf(b, sizeof b, "    def Xform \"%s\" (\n        %s\n    )\n    {\n        double3 xformOp:translate = (%g, 0, 0)\n        uniform token[] xformOpOrder = [\"xformOp:translate\"]\n    }\n", name, how, x);
        return std::string(b);
    };
    const std::string root = usda("def Xform \"Room\"\n{\n" + moved("A", "prepend references = @./assets/chair.usda@", 10) + moved("B", "references = @assets/chair.usda@</Chair>", 20) +
                                  moved("C", "payload = @./assets/chair.usda@\n        variants = {\n            string size = \"big\"\n        }", 40) + "}\n");
    {
        const dn::UsdReadResult r = dn::readUsdText(root, "/job/room.usda", files);
        CHECK(r.ok && r.pieces.size() == 3 && r.layers == 2 && r.missing.empty() && r.variantsChosen == 2);  // the chair as it chooses itself (used twice), and with the choice from outside
        const auto* a = named(r, "A");
        const auto* b = named(r, "B");
        const auto* c = named(r, "C");
        CHECK(a && boxIs(boxOf(a->geometry.get()), P(9.5, -0.5, -0.5), P(10.5, 0.5, 0.5), 1e-9) && a->path == "/Room/A/Seat" && a->material == "Paint" && a->colour == ON_Color(0, 0, 255));
        CHECK(b && boxIs(boxOf(b->geometry.get()), P(19.5, -0.5, -0.5), P(20.5, 0.5, 0.5), 1e-9));
        CHECK(c && boxIs(boxOf(c->geometry.get()), P(38, -2, -2), P(42, 2, 2), 1e-9) && c->colour == ON_Color(0, 0, 255));
    }
    // The same three as instances: one block (two for the two sizes), the chair made once for each.
    {
        std::string inst = root;
        for (const char* how : {"prepend references = @./assets/chair.usda@", "references = @assets/chair.usda@</Chair>", "payload = @./assets/chair.usda@"}) {
            const size_t at = inst.find(how);
            inst.insert(at, "instanceable = true\n        ");
        }
        const dn::UsdReadResult r = dn::readUsdText(inst, "/job/room.usda", files);
        CHECK(r.ok && r.pieces.size() == 3 && r.protos.size() == 2 && r.instances == 3);
        const auto* a = named(r, "A");
        const auto* b = named(r, "B");
        const auto* c = named(r, "C");
        CHECK(a && b && c && a->proto >= 0 && a->proto == b->proto && c->proto >= 0 && c->proto != a->proto && !a->geometry);
        CHECK(a && a->xf * P(0, 0, 0) == P(10, 0, 0) && c && c->xf * P(0, 0, 0) == P(40, 0, 0));
        if (a && c && a->proto >= 0 && c->proto >= 0) {
            CHECK(r.protos[size_t(a->proto)].pieces.size() == 1 && near(volumeOf(r.protos[size_t(a->proto)].pieces[0].geometry.get()), 1) && r.protos[size_t(a->proto)].name == "Chair");
            CHECK(r.protos[size_t(c->proto)].pieces.size() == 1 && near(volumeOf(r.protos[size_t(c->proto)].pieces[0].geometry.get()), 64));
        }
    }
    // Prototypes in the file itself (as a flattened file has them): class prims that are not drawn themselves; one that
    // is not instanceable is copied.
    {
        const std::string body = "class Xform \"Leg\"\n{\n    def Cube \"Wood\"\n    {\n        double size = 2\n    }\n}\n\n"
                                 "def Xform \"Table\"\n{\n" +
                                 moved("L1", "instanceable = true\n        prepend references = </Leg>", 0) + moved("L2", "instanceable = true\n        prepend references = </Leg>", 10) +
                                 moved("L3", "inherits = </Leg>", 20) + moved("L4", "specializes = </Leg>", 30) + "}\n";
        Model m;
        CHECK(m.importText("table.usda", usda(body)));
        if (!m.ok) std::printf("    %s\n", m.report.c_str());
        CHECK(m.ids.size() == 4 && m.doc.blocks().size() == 1 && m.doc.blocks()[0].name == "Leg" && m.doc.blocks()[0].members.size() == 1);
        const dn::Object* l1 = m.named("L1");
        const dn::Object* l2 = m.named("L2");
        const dn::Object* l3 = m.named("L3");
        const dn::Object* l4 = m.named("L4");
        CHECK(l1 && l2 && dn::instanceRef(*l1) && dn::instanceRef(*l2) && boxIs(boxOf(l2->geometry.get()), P(9000, -1000, -1000), P(11000, 1000, 1000), 1e-6));
        CHECK(l3 && l4 && ON_Brep::Cast(l3->geometry.get()) && boxIs(boxOf(l3->geometry.get()), P(19000, -1000, -1000), P(21000, 1000, 1000), 1e-6) &&
              boxIs(boxOf(l4->geometry.get()), P(29000, -1000, -1000), P(31000, 1000, 1000), 1e-6));
        CHECK(m.report.find("2 solids, 2 block instances") != std::string::npos && m.report.find("1 block made (1 object inside)") != std::string::npos);
        // Undo takes all of it back, the block too.
        m.doc.undo();
        CHECK(m.doc.objects().empty() && m.doc.blocks().empty());
    }
    // A layer under the file's own: what the file says of a prim is laid over what the layer below says.
    {
        disk["/job/base.usda"] = usda("def Cube \"Box\"\n{\n    double size = 2\n}\ndef Cube \"Only\"\n{\n    double size = 1\n}\n");
        const std::string over = usda("over \"Box\"\n{\n    double size = 6\n    double3 xformOp:translate = (3, 0, 0)\n    uniform token[] xformOpOrder = [\"xformOp:translate\"]\n}\n",
                                      "subLayers = [@./base.usda@]\n    metersPerUnit = 1\n    upAxis = \"Z\"");
        const dn::UsdReadResult r = dn::readUsdText(over, "/job/shot.usda", files);
        const auto* box = named(r, "Box");
        CHECK(r.ok && r.pieces.size() == 2 && r.layers == 2 && box && boxIs(boxOf(box->geometry.get()), P(0, -3, -3), P(6, 3, 3), 1e-9) && named(r, "Only"));
    }
    // A variant set with no choice gives nothing of its variants; what a prim inherits colours it.
    {
        const std::string body = "class \"_look\"\n{\n    color3f[] primvars:displayColor = [(1, 0, 0)]\n}\n"
                                 "def Cube \"K\" (\n    inherits = </_look>\n)\n{\n}\n"
                                 "def Xform \"V\" (\n    prepend variantSets = \"lod\"\n)\n{\n    variantSet \"lod\" = {\n        \"high\" {\n            def Cube \"G\"\n            {\n            }\n        }\n    }\n}\n";
        const dn::UsdReadResult r = dn::readUsdText(usda(body));
        CHECK(r.ok && r.pieces.size() == 1 && r.pieces[0].name == "K" && r.pieces[0].colour == ON_Color(255, 0, 0) && r.variantsUnset == 1 && r.variantsChosen == 0);
    }
    // An asset as Houdini writes it: the choice made at the top reaches pieces that are referred to two files down, each
    // with one variant of its own; a piece without the chosen variant adds nothing. A file named with USD's own
    // arguments after it is found.
    {
        auto piece = [](int k, const char* size, double edge) {
            char b[700];
            std::snprintf(b, sizeof b, "over \"PIECE_%d\"\n{\n    def Xform \"ASSET\" (\n        variants = {\n            string geo = \"%s\"\n        }\n        prepend variantSets = \"geo\"\n    )\n    {\n"
                          "        variantSet \"geo\" = {\n            \"%s\" {\n                def Cube \"shape\"\n                {\n                    double size = %g\n                }\n            }\n        }\n    }\n}\n", k, size, size, edge);
            return std::string(b);
        };
        const char* const meta = "defaultPrim = \"pig\"\n    metersPerUnit = 1\n    upAxis = \"Z\"";
        disk["/job/geo.usda"] = usda(piece(0, "easy", 1) + piece(1, "medium", 2) + piece(2, "hard", 3) +
                                     "def \"pig\" (\n    prepend references = [</PIECE_2/ASSET>, </PIECE_1/ASSET>, </PIECE_0/ASSET>]\n)\n{\n}\n", meta);
        disk["/job/payload.usda"] = usda("def \"pig\" (\n    prepend references = @./geo.usda@\n)\n{\n}\n", meta);
        for (const auto& [choice, edge] : std::vector<std::pair<std::string, double>>{{"easy", 1}, {"medium", 2}, {"hard", 3}}) {
            const dn::UsdReadResult r = dn::readUsdText(usda("def Xform \"pig\" (\n    prepend payload = @./payload.usda:SDF_FORMAT_ARGS:format=usda@\n    variants = {\n        string geo = \"" + choice + "\"\n    }\n)\n{\n}\n", meta), "/job/pig.usda", files);
            CHECK(r.ok && r.pieces.size() == 1 && r.missing.empty() && r.notes.empty() && near(volumeOf(r.pieces[0].geometry.get()), edge * edge * edge));
        }
    }
    // The order of strength: the prim, inherits, variants, references, payloads, specializes. Each place gives a size;
    // the strongest is taken away one after another.
    {
        const char* arcs[5] = {"    inherits = </I>\n", "    variants = {\n        string v = \"on\"\n    }\n    prepend variantSets = \"v\"\n", "    references = </R>\n", "    payload = </P>\n", "    specializes = </S>\n"};
        for (int from = 0; from <= 5; ++from) {
            std::string body;
            const char* names[4] = {"I", "R", "P", "S"};
            const double sizes[4] = {2, 4, 5, 6};
            for (int k = 0; k < 4; ++k) body += std::string("class \"") + names[k] + "\"\n{\n    double size = " + std::to_string(sizes[k]) + "\n}\n";
            body += "def Cube \"C\" (\n";
            for (int k = 4; k >= std::max(0, from - 1); --k) body += arcs[k];  // the order they are written in does not matter
            body += ")\n{\n" + std::string(from == 0 ? "    double size = 1\n" : "") + (from <= 2 ? "    variantSet \"v\" = {\n        \"on\" {\n            double size = 3\n        }\n    }\n" : "") + "}\n";
            const dn::UsdReadResult r = dn::readUsdText(usda(body));
            CHECK(r.ok && r.pieces.size() == 1 && near(volumeOf(r.pieces[0].geometry.get()), std::pow(from + 1, 3)));
        }
    }
    // A child that refers to its own parent ends there; so do two that refer to each other's parents.
    {
        const dn::UsdReadResult r = dn::readUsdText(usda("def Xform \"A\"\n{\n    def Cube \"K\"\n    {\n    }\n    def \"B\" (\n        references = </A>\n    )\n    {\n    }\n}\n"
                                                         "def Xform \"X\"\n{\n    def \"D\" (\n        references = </Y>\n    )\n    {\n    }\n}\ndef Xform \"Y\"\n{\n    def \"E\" (\n        references = </X>\n    )\n    {\n    }\n}\n"));
        CHECK(r.ok && r.pieces.size() == 1 && !r.notes.empty());
    }
    // What is not there is said, what refers to itself ends, the rest still comes in.
    {
        const std::string body = "def \"Gone\" (\n    references = @./nope.usda@\n)\n{\n}\ndef \"Lost\" (\n    references = </Nowhere>\n)\n{\n}\n"
                                 "def \"Loop\" (\n    references = </Loop>\n)\n{\n}\ndef \"Ping\" (\n    references = </Pong>\n)\n{\n}\ndef \"Pong\" (\n    references = </Ping>\n)\n{\n}\n"
                                 "def Cube \"Here\"\n{\n}\n";
        const dn::UsdReadResult r = dn::readUsdText(usda(body), "/job/broken.usda", files);
        CHECK(r.ok && r.pieces.size() == 1 && r.pieces[0].name == "Here" && r.missing.size() >= 2);
        CHECK(std::find(r.missing.begin(), r.missing.end(), "nope.usda") != r.missing.end() && std::find(r.missing.begin(), r.missing.end(), "/Nowhere") != r.missing.end());
    }
    // A binary layer that is damaged: said, and the USD tool may be asked; the rest still comes in.
    {
        disk["/job/bin.usdc"] = std::string("PXR-USDC\0\0\0\0\0\0\0\0", 16);
        const dn::UsdReadResult r = dn::readUsdText(usda("def \"A\" (\n    references = @./bin.usdc@\n)\n{\n}\ndef Cube \"Here\"\n{\n}\n"), "/job/top.usda", files);
        CHECK(r.ok && r.needsTool && r.pieces.size() == 1 && !r.notes.empty() && r.notes[0].find("bin.usdc could not be read") != std::string::npos);
    }
}

TEST(usd_in_9_point_instancer)
{
    const std::string body = "def Xform \"W\"\n{\n    double3 xformOp:translate = (0, 100, 0)\n    uniform token[] xformOpOrder = [\"xformOp:translate\"]\n"
                             "    def PointInstancer \"Trees\"\n    {\n        rel prototypes = [</W/Trees/Protos/Cone>, </W/Trees/Protos/Ball>]\n        int[] protoIndices = [0, 1, 0]\n"
                             "        point3f[] positions = [(0, 0, 0), (10, 0, 0), (20, 0, 0)]\n        float3[] scales = [(1, 1, 1), (2, 2, 2), (1, 1, 3)]\n"
                             "        quath[] orientations = [(1, 0, 0, 0), (1, 0, 0, 0), (0.7071067811865476, 0.7071067811865476, 0, 0)]\n"
                             "        def Scope \"Protos\"\n        {\n            def Cone \"Cone\"\n            {\n                double height = 2\n                double radius = 1\n            }\n"
                             "            def Sphere \"Ball\"\n            {\n                double radius = 1\n            }\n        }\n    }\n}\n";
    const dn::UsdReadResult r = dn::readUsdText(usda(body));
    CHECK(r.ok && r.pieces.size() == 3 && r.protos.size() == 2 && r.instances == 3 && r.made.empty());
    if (r.pieces.size() == 3) {
        CHECK(r.pieces[0].proto == r.pieces[2].proto && r.pieces[1].proto != r.pieces[0].proto && r.pieces[0].name == "W" && r.pieces[0].group > 0 && r.pieces[0].group == r.pieces[2].group);
        CHECK((r.pieces[1].xf * P(1, 0, 0)).DistanceTo(P(12, 100, 0)) < 1e-9);
        // The third: three times as tall, then a quarter turn about X (its top comes to -Y... +Z turns to -Y? no: +Y turns to +Z, +Z to -Y).
        CHECK((r.pieces[2].xf * P(0, 0, 1)).DistanceTo(P(20, 100 - 3, 0)) < 1e-9);
    }
    Model m;
    CHECK(m.importText("trees.usda", usda(body)));
    CHECK(m.ids.size() == 3 && m.doc.blocks().size() == 2 && m.report.find("3 block instances") != std::string::npos && m.report.find("2 blocks made (2 objects inside)") != std::string::npos);
    ON_BoundingBox all;
    for (const dn::Object& o : m.doc.objects())
        if (dn::instanceRef(o)) all.Union(dn::blockBox(m.doc, dn::instanceRef(o)->m_instance_definition_uuid, dn::instanceRef(o)->m_xform));
    // Cone at x 0 (radius 1, z -1..1), ball of radius 2 at x 10, cone lying at x 20 (its 6 of height along -Y..+Y).
    CHECK(boxIs(all, P(-1000, 97000, -2000), P(21000, 103000, 2000), 1e-3));
    // The three are one group.
    std::set<std::string> groups;
    for (const dn::Object& o : m.doc.objects()) CHECK(o.groups.size() == 1);
}

TEST(usd_in_10_files_refused_and_our_own_files_back)
{
    // Files that cannot be read: refused with the reason, the model as it was.
    {
        Model m;
        const dn::ObjectId before = m.doc.add(ON_LineCurve(P(0, 0, 0), P(1, 0, 0)));
        CHECK(before != 0);
        CHECK(!m.import(tmp("not_there.usda")) && m.report.find("There is no file") != std::string::npos);
        CHECK(!m.importText("empty.usda", "") && m.report.find("is empty (0 bytes)") != std::string::npos);
        CHECK(!m.importText("garbage.usd", "hello, this is not USD\n") && m.report.find("it is not a USD file") != std::string::npos);
        CHECK(!m.importText("cut.usda", "#usda 1.0\ndef Xform \"A\"\n{\n    def Cube \"C\"\n    {\n        double size = ") && m.report.find("(line ") != std::string::npos);
        CHECK(!m.importText("nothing.usda", usda("def Xform \"A\"\n{\n    def Camera \"Cam\"\n    {\n    }\n}\n")) && m.report.find("it holds no geometry that could be brought in. Not brought in: 1 x Camera.") != std::string::npos);
        CHECK(!m.import(tmp("x.txt")) && m.report.find("Not a USD") != std::string::npos);
        // A damaged binary file and no USD tool: refused, saying why and what to do.
        setenv("DNURBS_USDCAT", "none", 1);
        CHECK(dn::usdConverter().empty());
        CHECK(!m.importText("crate.usdc", std::string("PXR-USDC\0\0\0\0\0\0\0\0", 16)) && m.report.find("it is cut short") != std::string::npos && m.report.find("usdcat") != std::string::npos && m.report.find(".usda") != std::string::npos);
        unsetenv("DNURBS_USDCAT");
        CHECK(m.doc.objects().size() == 1 && m.doc.blocks().empty() && m.ids.empty());
    }
    // A model written by Sophicfire's own USD writer and read back: the same objects, names, layers, block and SubD.
    {
        dn::Document doc;
        doc.setUnits(ON::LengthUnitSystem::Millimeters);
        doc.beginUndo("scene");
        dn::Layer a;
        a.name = "Mass";
        a.color = ON_Color(255, 0, 0);
        const int la = doc.addLayer(a);
        dn::Layer b;
        b.name = "Parts";
        b.color = ON_Color(0, 0, 255);
        b.parent = la;
        const int lb = doc.addLayer(b);
        auto boxBrep = [](const ON_3dPoint& lo, const ON_3dPoint& hi) {
            const ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z), P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
            return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
        };
        auto boxM = [](const ON_3dPoint& lo, const ON_3dPoint& hi) {
            ON_Mesh m;
            const ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z), P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
            for (const auto& p : c) m.m_V.Append(ON_3fPoint(p));
            const int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
            for (int i = 0; i < 6; ++i) m.SetQuad(i, f[i][0], f[i][1], f[i][2], f[i][3]);
            m.ComputeVertexNormals();
            return m;
        };
        const dn::ObjectId box = doc.add(*boxBrep(P(0, 0, 0), P(100, 200, 300)), la);
        doc.setObjectName(box, "Box");
        doc.setObjectUserStrings(box, {{"Storey", "L2"}});
        const auto sd = dn::subdFromMesh(boxM(P(800, 0, 0), P(900, 100, 100)), false);
        const dn::ObjectId pebble = doc.add(*sd, lb);
        doc.setObjectName(pebble, "Pebble");
        const dn::ObjectId scan = doc.add(boxM(P(0, 500, 0), P(50, 550, 50)), lb);
        doc.setObjectName(scan, "Scan");
        doc.setObjectColor(scan, ON_Color(0, 255, 0));
        const dn::ObjectId member = doc.add(*boxBrep(P(0, 0, 0), P(10, 10, 10)), lb);
        const dn::ObjectId first = dn::makeBlock(doc, {member}, P(0, 0, 0), "Chair");
        const auto* def = doc.blockNamed("Chair");
        const dn::ObjectId second = dn::addInstance(doc, def->id, ON_Xform::TranslationTransformation(ON_3dVector(0, 1000, 0)), lb);
        doc.endUndo();
        for (const char* ext : {".usda", ".usdz"}) {
            const std::string path = tmp(std::string("own") + ext);
            const dn::SceneExportResult w = dn::exportScene(doc, {box, pebble, scan, first, second}, path);
            CHECK(w.ok);
            Model m;
            // The package holds USD text: read without the USD tool.
            setenv("DNURBS_USDCAT", "none", 1);
            CHECK(m.import(path));
            unsetenv("DNURBS_USDCAT");
            if (!m.ok) std::printf("    %s\n", m.report.c_str());
            const dn::Object* rb = m.named("Box");
            const dn::Object* rp = m.named("Pebble");
            const dn::Object* rs = m.named("Scan");
            CHECK(m.ids.size() == 5 && rb && rp && rs);
            if (m.ids.size() != 5 || !rb || !rp || !rs) {
                std::printf("    %s\n", m.report.c_str());
                continue;
            }
            const auto* bm = ON_Mesh::Cast(rb->geometry.get());
            CHECK(bm && bm->IsClosed() && near(volumeOf(bm), 100.0 * 200 * 300, 1e-5) && boxIs(boxOf(bm), P(0, 0, 0), P(100, 200, 300), 1e-3) && m.layerPath(*rb) == "Mass");
            CHECK(Model::text(*rb, "Storey") == "L2" && Model::text(*rb, "sophicfire_id").empty() && Model::text(*rb, "uuid").empty() && Model::text(*rb, "layer").empty());
            const auto* ps = ON_SubD::Cast(rp->geometry.get());
            CHECK(ps && ps->IsValid() && ps->FaceCount() == 6 && m.layerPath(*rp) == "Mass::Parts" && boxIs(boxOf(ps), boxOf(sd.get()).m_min, boxOf(sd.get()).m_max, 1e-3));
            CHECK(rs->color == ON_Color(0, 255, 0) && m.layerPath(*rs) == "Mass::Parts");
            int instances = 0;
            ON_BoundingBox ib;
            for (const dn::Object& o : m.doc.objects())
                if (const auto* ref = dn::instanceRef(o)) {
                    ++instances;
                    ib.Union(dn::blockBox(m.doc, ref->m_instance_definition_uuid, ref->m_xform));
                }
            CHECK(instances == 2 && m.doc.blocks().size() == 1 && m.doc.blocks()[0].name == "Chair" && boxIs(ib, P(0, 0, 0), P(10, 1010, 10), 1e-3));
            CHECK(m.report.find("The file is in meters, scaled by 1000 into millimeters; Z is up.") != std::string::npos);
        }
    }
    // The same file as binary USD (written by the USD tool, where the computer has it) comes in the same.
    if (!dn::usdConverter().empty()) {
        const std::string text = tmp("tool.usda"), bin = tmp("tool.usdc");
        spit(text, usda("def Xform \"root\"\n{\n" + std::string("    def Xform \"A\"\n    {\n        double3 xformOp:translate = (5, 0, 0)\n        uniform token[] xformOpOrder = [\"xformOp:translate\"]\n") +
                            boxMesh("Box", 2, 3, 4) + "    }\n    def Sphere \"Ball\"\n    {\n        double radius = 1\n    }\n}\n"));
        std::filesystem::remove(bin);
        const std::string cmd = "\"" + dn::usdConverter() + "\" -o \"" + bin + "\" \"" + text + "\" > /dev/null 2>&1";
        if (std::system(cmd.c_str()) == 0 && std::filesystem::exists(bin)) {
            Model m;
            CHECK(m.import(bin));
            if (!m.ok) std::printf("    %s\n", m.report.c_str());
            const dn::Object* a = m.named("A");
            const dn::Object* ball = m.named("Ball");
            CHECK(m.ids.size() == 2 && a && ball && near(volumeOf(a->geometry.get()), 24e9) && boxIs(boxOf(a->geometry.get()), P(5000, 0, 0), P(7000, 3000, 4000), 1e-3));
            CHECK(ball && near(volumeOf(ball->geometry.get()), 4.0 / 3 * kPi * 1e9, 1e-5) && m.report.find("; binary") != std::string::npos && m.report.find("read through") == std::string::npos);
        } else {
            std::printf("    %s could not write a binary file here: it was not tried\n", dn::usdConverter().c_str());
        }
    } else {
        std::printf("    no usdcat on this computer: a file of its own writing was not tried\n");
    }
}

// Reading kept to some folders (a headless Sophicfire started with --files): a USD file there must not bring in a file
// from elsewhere on the machine, in text or in binary.
TEST(usd_in_12_reading_kept_to_folders)
{
    const std::string open = tmp("allowed"), closed = tmp("elsewhere");
    std::filesystem::create_directories(open);
    std::filesystem::create_directories(closed);
    spit(closed + "/secret.usda", usda("def Cube \"Secret\"\n{\n    double size = 7\n}\n", "defaultPrim = \"Secret\"\n    metersPerUnit = 1\n    upAxis = \"Z\""));
    spit(open + "/part.usda", usda("def Xform \"Part\"\n{\n    def Cube \"Body\"\n    {\n        double size = 2\n    }\n}\n", "defaultPrim = \"Part\"\n    metersPerUnit = 1\n    upAxis = \"Z\""));
    const std::string top = usda("def Xform \"Room\"\n{\n    def \"Mine\" (\n        references = @./part.usda@\n    )\n    {\n    }\n    def \"Theirs\" (\n        references = @" + closed +
                                 "/secret.usda@\n    )\n    {\n    }\n    def \"Up\" (\n        references = @../elsewhere/secret.usda@\n    )\n    {\n    }\n    def Sphere \"Here\"\n    {\n    }\n}\n");
    spit(open + "/top.usda", top);
    // No limit: all of it comes in (the user's own Sophicfire reads what the user's files refer to).
    {
        Model m;
        CHECK(m.import(open + "/top.usda"));
        CHECK(m.ids.size() == 4 && m.named("Mine") && m.named("Theirs") && m.named("Up") && m.named("Here"));
    }
    dn::setUsdReadFolders({open});
    CHECK(dn::usdReadFolders().size() == 1);
    {
        Model m;
        CHECK(m.import(open + "/top.usda"));
        if (!m.ok) std::printf("    %s\n", m.report.c_str());
        CHECK(m.ids.size() == 2 && m.named("Mine") && m.named("Here") && !m.named("Theirs") && !m.named("Up"));
        CHECK(m.report.find("Not read, outside the folders this Sophicfire reads files from: secret.usda") != std::string::npos);
        CHECK(m.report.find("Referred to but not there") == std::string::npos);
        // The file itself outside: refused.
        Model n;
        CHECK(!n.import(closed + "/secret.usda") && n.report.find("outside the folders this Sophicfire reads files from") != std::string::npos && n.doc.objects().empty());
        // A link inside the allowed folder that points outside is followed before it is judged.
        std::error_code ec;
        std::filesystem::remove(std::filesystem::path(open + "/link.usda"), ec);
        std::filesystem::create_symlink(std::filesystem::path(closed + "/secret.usda"), std::filesystem::path(open + "/link.usda"), ec);
        if (!ec) {
            Model l;
            CHECK(!l.import(open + "/link.usda") && l.doc.objects().empty());
            spit(open + "/vialink.usda", usda("def \"L\" (\n    references = @./link.usda@\n)\n{\n}\ndef Cube \"Own\"\n{\n}\n"));
            Model v;
            CHECK(v.import(open + "/vialink.usda") && v.ids.size() == 1 && v.named("Own"));
        }
    }
    // The same in binary: its references are followed by the same rule.
    if (!dn::usdConverter().empty()) {
        const std::string bin = open + "/top.usdc", part = open + "/part.usdc";
        std::error_code ec;
        std::filesystem::remove(std::filesystem::path(bin), ec);
        const bool made = std::system(("\"" + dn::usdConverter() + "\" -o \"" + bin + "\" \"" + open + "/top.usda\" > /dev/null 2>&1").c_str()) == 0 && std::filesystem::exists(bin);
        if (made) {
            Model m;
            CHECK(m.import(bin));
            if (!m.ok) std::printf("    %s\n", m.report.c_str());
            CHECK(m.ids.size() == 2 && m.named("Mine") && m.named("Here") && !m.named("Theirs") && !m.named("Up"));
            CHECK(m.report.find("; binary") != std::string::npos && m.report.find("Not read, outside the folders") != std::string::npos);
            // A text file that refers to a binary layer in the folder: read as well.
            std::filesystem::remove(std::filesystem::path(part), ec);
            if (std::system(("\"" + dn::usdConverter() + "\" -o \"" + part + "\" \"" + open + "/part.usda\" > /dev/null 2>&1").c_str()) == 0) {
                spit(open + "/mixed.usda", usda("def \"Mine\" (\n    references = @./part.usdc@\n)\n{\n}\n"));
                Model x;
                CHECK(x.import(open + "/mixed.usda") && x.ids.size() == 1 && x.named("Mine") && near(volumeOf(x.named("Mine")->geometry.get()), 8e9));
            }
            // Without the limit every reference is followed.
            dn::setUsdReadFolders({});
            Model all;
            CHECK(all.import(bin) && all.ids.size() == 4);
            dn::setUsdReadFolders({open});
        }
        // Our own package (text inside) and one with binary layers inside.
        const std::string zipped = open + "/pack.usdz";
        std::filesystem::remove(std::filesystem::path(zipped), ec);
        if (std::system(("/usr/bin/usdzip \"" + zipped + "\" \"" + part + "\" > /dev/null 2>&1").c_str()) == 0 && std::filesystem::exists(zipped)) {
            Model z;
            CHECK(z.import(zipped));
            if (!z.ok) std::printf("    %s\n", z.report.c_str());
            CHECK(z.ids.size() == 1 && z.report.find("; binary") != std::string::npos);
        } else {
            std::printf("    usdzip is not here: a package with binary layers was not tried under the limit\n");
        }
    }
    dn::setUsdReadFolders({});
    CHECK(dn::usdReadFolders().empty());
}

// Binary USD, read here with no USD tool: a small scene kept in the tests as text and as the binary file the macOS tool
// made of it; both come in the same. Then the binary damaged in many ways: refused or read, never past its end.
TEST(usd_in_13_binary_without_a_tool)
{
    const std::string bin(reinterpret_cast<const char*>(kUsdSampleBinary), sizeof kUsdSampleBinary);
    CHECK(dn::usd::isBinary(bin) && !dn::usd::isText(bin));
    dn::usd::Layer a, b;
    std::string error;
    CHECK(dn::usd::parseBinary(bin, a, error) && dn::usd::parseText(kUsdSampleText, b, error));
    CHECK(a.prims == b.prims && a.roots.size() == 2 && a.roots[0].spec == "class" && a.metaValue("upAxis") && a.metaValue("upAxis")->text == "Y" && a.metaValue("metersPerUnit")->number == 0.01);
    const dn::UsdReadResult t = dn::readUsdText(kUsdSampleText), r = dn::readUsdText(bin);
    CHECK(t.ok && r.ok && !r.needsTool && t.pieces.size() == 6 && r.pieces.size() == 6 && r.protos.size() == 1 && t.protos.size() == 1);
    for (size_t k = 0; k < std::min(t.pieces.size(), r.pieces.size()); ++k)
        CHECK(t.pieces[k].name == r.pieces[k].name && t.pieces[k].proto == r.pieces[k].proto && t.pieces[k].strings == r.pieces[k].strings && std::memcmp(&t.pieces[k].xf, &r.pieces[k].xf, sizeof t.pieces[k].xf) == 0);
    setenv("DNURBS_USDCAT", "none", 1);
    Model m, x;
    CHECK(m.importText("sample.usdc", bin) && x.importText("sample_text.usda", kUsdSampleText));
    if (!m.ok) std::printf("    %s\n", m.report.c_str());
    unsetenv("DNURBS_USDCAT");
    CHECK(m.ids.size() == 6 && x.ids.size() == 6 && m.doc.blocks().size() == 1 && m.report.find("; binary") != std::string::npos && m.report.find("1 x Camera") != std::string::npos);
    const dn::Object* wall = m.named("Wall");
    const dn::Object* cushion = m.named("Cushion");
    CHECK(wall && boxIs(boxOf(wall->geometry.get()), P(0, -200, 0), P(4000, 0, 2500), 1e-3) && Model::text(*wall, "storey") == "L1 一层");
    CHECK(cushion && ON_SubD::Cast(cushion->geometry.get()));
    for (const char* name : {"Wall", "Cushion", "Moving"}) {
        const dn::Object *p = m.named(name), *q = x.named(name);
        CHECK(p && q && p->color == q->color && m.layerPath(*p) == x.layerPath(*q) && boxIs(boxOf(p->geometry.get()), boxOf(q->geometry.get()).m_min, boxOf(q->geometry.get()).m_max, 1e-9));
    }
    // Cut at every length, and bytes changed one after another.
    int read = 0, refused = 0;
    for (size_t n = 0; n < bin.size(); n += 7) {
        dn::usd::Layer l;
        CHECK(!dn::usd::parseBinary(bin.substr(0, n), l, error) && !error.empty());
    }
    unsigned seed = 5;
    for (int k = 0; k < 4000; ++k) {
        std::string bad = bin;
        for (int j = 0; j < 1 + k % 3; ++j) {
            seed = seed * 1103515245u + 12345u;
            bad[(seed >> 8) % bad.size()] = char(seed >> 24);
        }
        dn::usd::Layer l;
        if (dn::usd::parseBinary(bad, l, error)) ++read;
        else ++refused;
    }
    CHECK(read > 0 && refused > 0 && read + refused == 4000);
}

// Files written by other programs: DNURBS_USD_SAMPLES names a folder; every USD file in it is imported into an empty
// model in millimetres and its report printed. Without the folder nothing is tried.
TEST(usd_in_11_files_of_other_programs)
{
    const char* dir = std::getenv("DNURBS_USD_SAMPLES");
    if (!dir || !*dir || !std::filesystem::is_directory(dir)) {
        std::printf("    DNURBS_USD_SAMPLES is not set: no file of another program was tried\n");
        return;
    }
    std::vector<std::string> files;
    for (const auto& e : std::filesystem::directory_iterator(dir))
        if (e.is_regular_file() && dn::isUsdFile(e.path().string())) files.push_back(e.path().string());
    std::sort(files.begin(), files.end());
    for (const std::string& f : files) {
        Model m;
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = m.import(f);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        CHECK(ok);
        std::printf("    %s (%.3f s): %s\n", std::filesystem::path(f).filename().string().c_str(), s, m.report.c_str());
        int shown = 0;
        for (const dn::Object& o : m.doc.objects()) {
            if (++shown > 8) break;
            const ON_BoundingBox b = boxOf(o.geometry.get());
            std::printf("      %-12s %-14s layer %-16s vol %.6g  box (%g %g %g)-(%g %g %g) colour %d,%d,%d%s\n", o.name.c_str(), o.geometry ? o.geometry->ClassId()->ClassName() : "-", m.layerPath(o).c_str(),
                        volumeOf(o.geometry.get()), b.m_min.x, b.m_min.y, b.m_min.z, b.m_max.x, b.m_max.y, b.m_max.z, o.color.Red(), o.color.Green(), o.color.Blue(), o.hidden ? " hidden" : "");
        }
    }
}
