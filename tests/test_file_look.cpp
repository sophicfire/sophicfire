// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// 2026-12-30, a user's report (docs/commands/feedback_0_5_0.md): materials and embedded images of a file from elsewhere kept
// through open, change and save (core/FileLook.h); faces with no area judged the same in every unit.
#include <filesystem>
#include <memory>
#include <string>

#include "core/Clipboard.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/FileLook.h"
#include "core/ViewImages.h"
#include "testing.h"

namespace {
std::string scratch(const char* name)
{
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_file_look";
    std::filesystem::create_directories(dir);
    return (dir / name).string();
}

struct Seen {
    int objects = 0, materials = 0, files = 0, mappings = 0;
    size_t bytes = 0;
    std::vector<std::string> ofObject;  // each object's material's name ("-": none), with its first texture's file
    std::string layerMaterial;
    double mappingX = -1e9;
};
std::string narrow(const ON_wString& w) { return std::string(static_cast<const char*>(ON_String(w))); }

Seen look(const std::string& path)
{
    Seen s;
    ONX_Model m;
    if (!m.Read(path.c_str())) return s;
    s.materials = int(m.ActiveComponentCount(ON_ModelComponent::Type::Material));
    s.files = int(m.ActiveComponentCount(ON_ModelComponent::Type::EmbeddedFile));
    s.mappings = int(m.ActiveComponentCount(ON_ModelComponent::Type::TextureMapping));
    ONX_ModelComponentIterator fit(m, ON_ModelComponent::Type::EmbeddedFile);
    for (auto* c = fit.FirstComponent(); c; c = fit.NextComponent())
        if (auto* f = ON_EmbeddedFile::Cast(c)) s.bytes += f->Length();
    auto named = [&](int i) {
        const ON_Material* mat = i < 0 ? nullptr : ON_Material::Cast(m.MaterialFromIndex(i).ModelComponent());
        if (!mat || mat->Index() < 0) return std::string("-");
        return narrow(mat->Name()) + (mat->m_textures.Count() ? "+" + narrow(mat->m_textures[0].m_image_file_reference.FullPath()) : "");
    };
    ONX_ModelComponentIterator it(m, ON_ModelComponent::Type::ModelGeometry);
    for (auto* c = it.FirstComponent(); c; c = it.NextComponent()) {
        const auto* mg = ON_ModelGeometryComponent::Cast(c);
        const auto* a = mg->Attributes(nullptr);
        ++s.objects;
        s.ofObject.push_back(a->MaterialSource() == ON::material_from_object ? named(a->m_material_index) : "layer");
        for (int i = 0; i < a->m_rendering_attributes.m_mappings.Count(); ++i)
            for (int k = 0; k < a->m_rendering_attributes.m_mappings[i].m_mapping_channels.Count(); ++k)
                s.mappingX = a->m_rendering_attributes.m_mappings[i].m_mapping_channels[k].m_object_xform.m_xform[0][3];
    }
    ONX_ModelComponentIterator lit(m, ON_ModelComponent::Type::Layer);
    for (auto* c = lit.FirstComponent(); c; c = lit.NextComponent())
        if (const auto* l = ON_Layer::Cast(c); l && l->RenderMaterialIndex() >= 0) s.layerMaterial = named(l->RenderMaterialIndex());
    return s;
}

// As the report's sample: a Brep and a SubD, three materials, `images` embedded.
std::string sample(const char* name, int images)
{
    dn::initOpenNurbs();
    ONX_Model m;
    const int layer = m.AddLayer(L"Bridge", ON_Color(10, 20, 30));
    ON_UUID ids[3];
    int index[3];
    for (int i = 0; i < 3; ++i) {
        ON_Material mat;
        mat.SetName(ON_wString::FormatToString(L"Mat %d", i));
        mat.SetDiffuse(ON_Color(50 * i, 90, 200));
        if (i < images) mat.AddTexture(ON_wString::FormatToString(L"C:\\work\\tex%d.png", i), ON_Texture::TYPE::bitmap_texture);
        const auto r = m.AddModelComponent(mat, true);
        ids[i] = r.ModelComponent()->Id();
        index[i] = r.ModelComponent()->Index();
    }
    for (int i = 0; i < images; ++i) {
        ON_EmbeddedFile f;
        ON_Buffer b;
        const std::string data = std::string("\x89PNG image ") + std::to_string(i) + std::string(size_t(500 + i), 'x');
        b.Write(data.size(), data.data());
        b.SeekFromStart(0);
        f.LoadFromBuffer(b);
        f.SetFilename(ON_wString::FormatToString(L"C:\\work\\tex%d.png", i));
        m.AddModelComponent(f, true);
    }
    if (auto* l = const_cast<ON_Layer*>(ON_Layer::Cast(m.LayerFromIndex(layer).ModelComponent()))) l->SetRenderMaterialIndex(index[1]);
    ON_TextureMapping tm;
    tm.SetPlaneMapping(ON_xy_plane, ON_Interval(0, 1), ON_Interval(0, 1), ON_Interval(0, 1));
    const ON_UUID mapping = m.AddModelComponent(tm, true).ModelComponent()->Id();

    ON_3dPoint c[8];
    for (int i = 0; i < 8; ++i) c[i] = ON_3dPoint(((i + 1) & 2) ? 10 : 0, (i & 2) ? 10 : 0, i > 3 ? 10 : 0);
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    ON_3dmObjectAttributes a;
    a.m_layer_index = layer;
    a.m_material_index = index[2];
    a.SetMaterialSource(ON::material_from_object);
    a.SetColorSource(ON::object_color_source::color_from_object);
    a.m_color = ON_Color(200, 0, 0);
    a.m_rendering_attributes.AddMappingChannel(ON_nil_uuid, 1, mapping);
    m.AddModelGeometryComponent(box.get(), &a);
    ON_Mesh cage;
    cage.SetVertex(0, ON_3dPoint(20, 0, 0)), cage.SetVertex(1, ON_3dPoint(30, 0, 0)), cage.SetVertex(2, ON_3dPoint(30, 10, 0)), cage.SetVertex(3, ON_3dPoint(20, 10, 0));
    cage.SetQuad(0, 0, 1, 2, 3);
    std::unique_ptr<ON_SubD> sub(ON_SubD::CreateFromMesh(&cage, nullptr, nullptr));
    ON_3dmObjectAttributes b;
    b.m_layer_index = layer;
    b.m_material_index = index[0];
    b.SetMaterialSource(ON::material_from_object);
    m.AddModelGeometryComponent(sub.get(), &b);
    const std::string path = scratch(name);
    m.Write(path.c_str(), 0);
    return path;
}
}  // namespace

TEST(file_materials_and_images_survive_save)
{
    for (int images : {2, 4}) {
        const std::string in = sample("in.3dm", images), out = scratch("out.3dm"), again = scratch("again.3dm");
        const Seen a = look(in);
        CHECK(a.objects == 2 && a.materials == 3 && a.files == images && a.bytes > 900);
        dn::Document doc;
        CHECK(dn::read3dm(doc, in));
        CHECK(dn::write3dm(doc, out));
        dn::Document second;
        CHECK(dn::read3dm(second, out) && dn::write3dm(second, again));
        for (const std::string& f : {out, again}) {
            const Seen b = look(f);
            CHECK(b.objects == 2 && b.materials == 3 && b.files == images && b.mappings == a.mappings && b.bytes == a.bytes);
            CHECK(b.ofObject == a.ofObject);
            CHECK(b.layerMaterial == a.layerMaterial && b.layerMaterial.rfind("Mat 1", 0) == 0);
        }
    }
}

TEST(file_materials_follow_edits_and_copies)
{
    const std::string in = sample("in2.3dm", 4), out = scratch("out2.3dm");
    dn::Document doc;
    CHECK(dn::read3dm(doc, in));
    const dn::ObjectId box = doc.objects().front().id;
    const Seen before = look(in);
    // Moved: its material stays, its texture mapping goes with it; undone: back.
    const ON_Xform by = ON_Xform::TranslationTransformation(100, 0, 0);
    std::unique_ptr<ON_Geometry> g(doc.find(box)->geometry->Duplicate());
    g->Transform(by);
    doc.beginUndo("Move");
    CHECK(doc.replace(box, *g, &by));
    doc.endUndo();
    CHECK(dn::write3dm(doc, out));
    const Seen moved = look(out);
    CHECK(moved.ofObject == before.ofObject && moved.mappingX != before.mappingX);
    doc.undo();
    CHECK(dn::write3dm(doc, out) && look(out).mappingX == before.mappingX);
    // Pasted into an empty model, and imported: the materials it uses and their images come too, those of other objects do not.
    dn::Document other;
    CHECK(dn::objectsFromBytes(other, dn::objectsToBytes(doc, {box})).size() == 1);
    CHECK(dn::write3dm(other, out));
    const Seen pasted = look(out);
    CHECK(pasted.objects == 1 && pasted.ofObject.size() == 1 && pasted.ofObject[0] == before.ofObject[0]);
    // Its own material and its layer's, each with its image; not the other two images nor the SubD's material.
    CHECK(pasted.materials == 2 && pasted.files == 2 && pasted.layerMaterial == before.layerMaterial);
    // A model with nothing of the kind stays without.
    dn::Document plain;
    plain.add(ON_Point(1, 2, 3));
    CHECK(dn::write3dm(plain, out));
    CHECK(look(out).materials == 0 && look(out).files == 0);
}

TEST(no_area_faces_same_in_every_unit)
{
    // A closed-off sheet with one small sound face and one real sliver, in centimetres and the same in millimetres.
    int found[2];
    for (int k = 0; k < 2; ++k) {
        const double s = k ? 10 : 1;
        ON_Mesh m;
        const double e = 1e-3;
        const double p[9][3] = {{0, 0, 0}, {100, 0, 0}, {0, 100, 0}, {50, 60, 5}, {50 + e, 60, 5}, {50, 60 + e, 5}, {0, 0, 9}, {50, 0, 9}, {100, 0, 9}};
        for (int i = 0; i < 9; ++i) m.SetVertex(i, s * ON_3dPoint(p[i]));
        m.SetTriangle(0, 0, 1, 2);
        m.SetTriangle(1, 3, 4, 5);
        m.SetTriangle(2, 6, 7, 8);  // on a line
        const dn::MeshRepairReport r = dn::meshRepairReport(m);
        found[k] = r.degenerateFaces;
        CHECK(r.degenerateList == std::vector<int>{2});
        CHECK(r.firstDegenerate.DistanceTo(s * ON_3dPoint(p[6])) < 1e-6);
        CHECK(r.degenerateHeight > 0 && r.degenerateHeight < 1e-4 * s);
    }
    CHECK(found[0] == 1 && found[1] == 1);
}
