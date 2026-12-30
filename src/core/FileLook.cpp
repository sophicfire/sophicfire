// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/FileLook.h"

#include <algorithm>
#include <set>
#include <string>

#include "core/Document.h"

namespace dn {

namespace {
// In the order they are written: what a material points at first.
constexpr ON_ModelComponent::Type kKinds[] = {ON_ModelComponent::Type::Image, ON_ModelComponent::Type::TextureMapping,
                                              ON_ModelComponent::Type::Material, ON_ModelComponent::Type::RenderContent,
                                              ON_ModelComponent::Type::EmbeddedFile};

struct IdLess {
    bool operator()(const ON_UUID& a, const ON_UUID& b) const { return ON_UuidCompare(a, b) < 0; }
};
using IdSet = std::set<ON_UUID, IdLess>;

// The last part of a path written on either system.
std::wstring tail(const ON_wString& path)
{
    const std::wstring s(static_cast<const wchar_t*>(path));
    const size_t cut = s.find_last_of(L"/\\");
    return cut == std::wstring::npos ? s : s.substr(cut + 1);
}
}  // namespace

std::shared_ptr<const FileAssets> readFileAssets(const ONX_Model& model)
{
    auto a = std::make_shared<FileAssets>();
    for (const auto kind : kKinds) {
        ONX_ModelComponentIterator it(model, kind);
        for (ON_ModelComponentReference r = it.FirstComponentReference(); !r.IsEmpty(); r = it.NextComponentReference())
            a->components.push_back(r);
    }
    if (a->components.empty()) return nullptr;
    a->render = model.m_settings.m_RenderSettings;
    return a;
}

ON_UUID fileMaterialId(const ONX_Model& model, int index)
{
    if (index < 0) return ON_nil_uuid;
    const ON_ModelComponentReference r = model.ComponentFromIndex(ON_ModelComponent::Type::Material, index);
    const ON_Material* m = ON_Material::Cast(r.ModelComponent());
    return m ? m->Id() : ON_nil_uuid;
}

std::shared_ptr<const FileLook> lookFromAttributes(const ONX_Model& model, const ON_3dmObjectAttributes& a, bool layerHasMaterial,
                                                   const std::shared_ptr<const FileAssets>& assets)
{
    if (!assets) return nullptr;
    auto look = std::make_shared<FileLook>();
    look->assets = assets;
    look->material = fileMaterialId(model, a.m_material_index);
    look->source = a.MaterialSource();
    look->rendering = a.m_rendering_attributes;
    const bool own = ON_UuidIsNotNil(look->material) || look->source != ON::material_from_layer ||
                     look->rendering.m_mappings.Count() > 0 || look->rendering.m_materials.Count() > 0;
    return own || layerHasMaterial ? look : nullptr;
}

std::shared_ptr<const FileLook> movedLook(const std::shared_ptr<const FileLook>& look, const ON_Xform& xf)
{
    if (!look || look->rendering.m_mappings.Count() == 0) return look;
    auto moved = std::make_shared<FileLook>(*look);
    return moved->rendering.Transform(xf) ? moved : look;
}

FileLookWriter::FileLookWriter(const Document& doc, ONX_Model& model)
{
    IdSet written;
    std::set<std::pair<std::wstring, size_t>> files;  // embedded files get a new id at every reading: known by name and size
    auto add = [&](const ON_ModelComponent& c) {
        if (const auto* f = ON_EmbeddedFile::Cast(&c)) {
            if (!files.insert({std::wstring(static_cast<const wchar_t*>(f->Filename())), f->Length()}).second) return;
        } else if (!written.insert(c.Id()).second) {
            return;
        }
        const ON_ModelComponentReference r = model.AddModelComponent(c, true);
        if (const ON_Material* m = ON_Material::Cast(r.ModelComponent())) m_index.push_back({c.Id(), m->Index()});
    };
    const std::shared_ptr<const FileAssets>& own = doc.fileAssets();
    if (own) {
        model.m_settings.m_RenderSettings = own->render;
        // The safe frame and the picture's size are the document's (writeDocSettings, after this).
        model.m_settings.m_RenderSettings.SafeFrame().SetEnabled(false);
        model.m_settings.m_RenderSettings.m_bCustomImageSize = false;
        for (const auto& r : own->components)
            if (const ON_ModelComponent* c = r.ModelComponent()) add(*c);
    }

    // Objects that came from another file: of its tables, what they use.
    std::vector<std::pair<const FileAssets*, IdSet>> others;
    auto use = [&](const Object& o) {
        if (!o.fileLook || !o.fileLook->assets || o.fileLook->assets == own) return;
        const FileAssets* a = o.fileLook->assets.get();
        auto it = std::find_if(others.begin(), others.end(), [a](const auto& p) { return p.first == a; });
        if (it == others.end()) it = others.insert(others.end(), {a, {}});
        it->second.insert(o.fileLook->material);
        if (o.layer >= 0 && o.layer < int(doc.layers().size())) it->second.insert(doc.layers()[size_t(o.layer)].material);
        const ON_ObjectRenderingAttributes& ra = o.fileLook->rendering;
        for (int i = 0; i < ra.m_materials.Count(); ++i) it->second.insert(ra.m_materials[i].m_material_id);
        for (int i = 0; i < ra.m_mappings.Count(); ++i)
            for (int k = 0; k < ra.m_mappings[i].m_mapping_channels.Count(); ++k)
                it->second.insert(ra.m_mappings[i].m_mapping_channels[k].m_mapping_id);
    };
    for (const Object& o : doc.objects()) use(o);
    for (const BlockDefinition& b : doc.blocks())
        for (const BlockMember& m : b.members) use(m.object);
    for (auto& [assets, wanted] : others) {
        std::wstring names;  // every path and content text of the materials used: an embedded file named there goes too
        for (const auto& r : assets->components)
            if (const ON_Material* m = ON_Material::Cast(r.ModelComponent()); m && wanted.count(m->Id())) {
                wanted.insert(m->RdkMaterialInstanceId());
                for (int i = 0; i < m->m_textures.Count(); ++i) {
                    wanted.insert(m->m_textures[i].m_image_file_reference.EmbeddedFileId());
                    names += static_cast<const wchar_t*>(m->m_textures[i].m_image_file_reference.FullPath());
                    names += L'\n';
                }
            }
        wanted.erase(ON_nil_uuid);
        for (const auto& r : assets->components)
            if (const auto* c = ON_RenderContent::Cast(r.ModelComponent()); c && wanted.count(c->Id())) {
                names += static_cast<const wchar_t*>(c->XML(true));
                names += L'\n';
            }
        for (const auto& r : assets->components) {
            const ON_ModelComponent* c = r.ModelComponent();
            if (!c) continue;
            const auto* f = ON_EmbeddedFile::Cast(c);
            const std::wstring name = f ? tail(f->Filename()) : std::wstring();
            if (f ? !name.empty() && names.find(name) != std::wstring::npos : wanted.count(c->Id()) > 0) add(*c);
        }
    }
}

int FileLookWriter::index(const ON_UUID& material) const
{
    if (ON_UuidIsNil(material)) return -1;
    for (const auto& [id, i] : m_index)
        if (id == material) return i;
    return -1;
}

void FileLookWriter::toAttributes(const FileLook* look, ON_3dmObjectAttributes& attrs) const
{
    if (!look) return;
    attrs.m_material_index = index(look->material);
    attrs.SetMaterialSource(look->source);
    attrs.m_rendering_attributes = look->rendering;
}

}  // namespace dn
