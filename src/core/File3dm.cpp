// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "File3dm.h"

#include "core/Modifiers.h"  // card 62A
#include "core/ObjectDesign.h"  // batch 32C
#include "core/Pattern.h"  // card 63A
#include "core/GridSnap.h"
#include "core/ViewImages.h"  // batch 19, views_windows card
#include "core/ClippingPlane.h"
#include "core/ClippingSection.h"

#include "core/Blocks.h"
#include "core/Dimension.h"
#include "core/Hatch.h"
#include "core/LayerTools.h"
#include "core/Layouts.h"  // page layouts (docs/commands/layouts_details.md)
#include "core/Linetypes.h"
#include "core/CurveGuidesUV.h"  // batch 19: guides kept in the file
#include "core/Callouts.h"  // card 39I
#include "core/NamedItems.h"  // card 51C
#include "core/Storyboard.h"  // card 39X4
#include "core/TraceryDoc.h"  // card 47A
#include "core/arch/ComponentType.h"  // card 50A
#include "core/FileLook.h"  // 2026-12-30: materials and images of files from elsewhere
#include "core/Provenance.h"  // card PROV: the writer stamp

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include "core/ObjectDisplayMode.h"
#include <map>
#include <set>
#include <sstream>

namespace dn {

namespace {

ON_wString wide(const std::string& utf8)
{
    return ON_wString(utf8.c_str());  // openNURBS converts UTF-8 to wchar_t
}

std::string utf8(const ON_wString& w)
{
    const ON_String s(w);
    return std::string(static_cast<const char*>(s));
}

std::string logText(const ON_wString& log)
{
    std::string s = utf8(log);
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s.empty() ? std::string("unknown openNURBS error") : s;
}

}  // namespace

void initOpenNurbs()
{
    static bool done = false;
    if (!done) {
        ON::Begin();
        done = true;
    }
}

// A named view's picture: a document user string under this followed by the view's id.
const ON_wString kThumbnailKey = L"DNURBS.NamedViewThumbnail.";

// 2026-12-16: DNURBS_IO_TIMING=1 prints how long each stage of reading and writing a file took (a large model's): the
// time since the last stage and since the first.
void ioLap(const char* what)
{
    static const bool on = std::getenv("DNURBS_IO_TIMING") != nullptr;
    if (!on) return;
    static const auto first = std::chrono::steady_clock::now();
    static auto last = first;
    const auto now = std::chrono::steady_clock::now();
    std::fprintf(stderr, "  io %-28s %8.1f ms  (at %9.1f)\n", what, std::chrono::duration<double, std::milli>(now - last).count(),
                 std::chrono::duration<double, std::milli>(now - first).count());
    last = now;
}

bool write3dm(const Document& doc, const std::string& pathUtf8, std::string* error)
{
    ioLap("write: start");
    initOpenNurbs();
    ONX_Model model;
    // The writer stamp (card PROV, docs/legal/provenance.md): the name, as before, and in the details the version, build id,
    // copyright and licence. Readers (Rhino, Audit3dmFile) show them; nothing reads them back.
    model.m_properties.m_Application.m_application_name = L"Sophicfire";
    model.m_properties.m_Application.m_application_details = wide(provenance::fileDetails());
    model.m_settings.m_ModelUnitsAndTolerances.m_unit_system = ON_UnitSystem(doc.units());
    model.m_settings.m_ModelUnitsAndTolerances.m_absolute_tolerance = doc.absoluteTolerance();

    // Named construction planes (docs/commands/cplane.md).
    for (const auto& [name, plane] : doc.namedCPlanes()) {
        ON_3dmConstructionPlane cp(plane);
        cp.m_name = wide(name);
        model.m_settings.m_named_cplanes.Append(cp);
    }

    // Named views (docs/commands/named_views.md): the 3dm table Rhino reads; each one's picture as a document user string
    // of DNURBS's own, under the view's id.
    for (const NamedView& v : doc.namedViews()) {
        ON_3dmView view = v.view;
        view.m_name = wide(v.name);
        if (ON_nil_uuid == view.m_vp.ViewportId()) view.m_vp.SetViewportId(ON_CreateId());
        model.m_settings.m_named_views.Append(view);
        if (!v.thumbnail.empty())
            model.SetDocumentUserString(kThumbnailKey + ON_IdToString(view.m_vp.ViewportId()), wide(toBase64(v.thumbnail)));
    }

    // Saved layer states (docs/commands/layer_tools.md): a document user string of DNURBS's own (Rhino keeps it, unread).
    if (!doc.layerStates().empty()) model.SetDocumentUserString(wide(kLayerStatesKey), wide(encodeLayerStates(doc.layerStates())));
    // BalloonLab's balloons not converted yet (docs/commands/balloon.md, 修正 2026-11-17).
    if (!doc.balloonLab().empty()) model.SetDocumentUserString(L"DNURBS.BalloonLab", wide(doc.balloonLab()));
    // Guides (batch 19, docs/commands/curve_guides_uv.md).
    if (!doc.guides().empty()) model.SetDocumentUserString(L"DNURBS.Guides", wide(guidesText(doc.guides())));
    // Callouts (card 39I, docs/commands/callout.md): not objects; their objects by lasting id. Rhino keeps the string, unread.
    if (!doc.callouts().empty()) {
        CalloutSet set = doc.callouts();
        for (Callout& c : set.items)
            if (const Object* o = doc.find(c.object)) c.objectUuid = o->uuid;
        model.SetDocumentUserString(L"DNURBS.Callouts", wide(calloutsText(set)));
    }
    // The node graph (batch 21, docs/commands/nodes.md): Rhino keeps the string, unread.
    if (!doc.nodeGraph().empty()) model.SetDocumentUserString(L"DNURBS.NodeGraph", wide(doc.nodeGraph()));
    writeNamedItems(doc, model);  // card panels_named: notes, document text, named selections / positions, snapshots
    tracery::writeGraphs(doc, model);  // card 47A: construction step graphs (DNURBS.Tracery.<name>)
    component::writeTypes(doc, model);  // card 50A: component types (DNURBS.ComponentType.<id>): the document's and those its objects use
    board::writeCheckpoints(doc, model);  // card 39X4: the storyboard's checkpoints (only what the model does not hold)
    // Card 51C: DNURBS's own document texts kept as they are (core/NamedItems leaves "DNURBS." keys out of the file's
    // document text): the design options (core/DesignOptions.h), the schedule's site and targets (card 51B) and the live
    // parameters and constraints (card 62C, core/LiveParams.h).
    for (const char* k : {"DNURBS.DesignOptions", "DNURBS.Schedule", "DNURBS.DiagramViews", "DNURBS.LiveParams", "DNURBS.Cloth", "DNURBS.Music", "DNURBS.Generators"}) {
        bool found = false;
        const std::string v = documentTextValue(doc, k, &found);
        if (found && !v.empty()) model.SetDocumentUserString(wide(k), wide(v));
    }
    const FileLookWriter looks(doc, model);  // the materials, images and render settings the file came with
    writeDocSettings(doc, model);  // card document_settings: tolerances, display mesh, location ...

    // The four viewports (docs/commands/clipping_planes.md), when a clipping plane names them: their views under their ids,
    // so Rhino turns each clipping plane on in the same viewports.
    // Also when a viewport's camera has something of its own to keep (docs/commands/camera_views.md): a lens other than
    // 50 mm, two-point perspective, a tilt or a lock.
    auto cameraOfItsOwn = [](const ON_3dmView& v) {
        double lens = 50;
        const bool perspective = v.m_vp.IsPerspectiveProjection();
        if (perspective && v.m_vp.GetCamera35mmLensLength(&lens) && std::abs(lens - 50) > 1e-6) return true;
        if (perspective && v.m_vp.IsTwoPointPerspectiveProjection()) return true;
        if (perspective) {
            // Tilted: the camera's up leans sideways off the upright plane through the line of sight.
            const ON_3dVector dir = v.m_vp.CameraDirection(), up = v.m_vp.CameraUp();
            const ON_3dVector side = ON_CrossProduct(dir, ON_3dVector::ZAxis);
            if (side.Length() > 1e-9 && std::abs(up * side) / side.Length() > 1e-9) return true;
        }
        if (v.m_bLockedProjection) return true;
        // A grid of its own (docs/commands/grid_snap.md): kept on the view's construction plane, as Rhino keeps it.
        // (openNURBS's own defaults, a view made without one, count as none.)
        const GridSettings g = gridFromView(v);
        if (g != GridSettings{} && g != gridFromView(ON_3dmView{})) return true;
        return viewBitmapOf(v).has_value();  // a background bitmap (batch 19, docs/commands/views_windows.md)
    };
    if (std::any_of(doc.objects().begin(), doc.objects().end(), [](const Object& o) { return o.geometry && isClippingPlane(*o.geometry); }) ||
        std::any_of(doc.viewportViews().begin(), doc.viewportViews().end(), cameraOfItsOwn) ||
        !doc.pages().empty()) {  // with page layouts the model's views go too, so a reader tells them apart
        static const wchar_t* const kNames[4] = {L"Top", L"Perspective", L"Front", L"Right"};
        for (size_t i = 0; i < doc.viewportIds().size() && i < 4; ++i) {
            ON_3dmView view;
            if (i < doc.viewportViews().size()) view = doc.viewportViews()[i];
            else {
                view.m_vp = i == 1 ? ON_Viewport::DefaultPerspectiveViewZUp : ON_Viewport::DefaultTopViewYUp;
                if (i == 2) view.m_vp.SetCameraDirection(ON_3dVector(0, 1, 0)), view.m_vp.SetCameraUp(ON_3dVector::ZAxis);
                if (i == 3) view.m_vp.SetCameraDirection(ON_3dVector(-1, 0, 0)), view.m_vp.SetCameraUp(ON_3dVector::ZAxis);
                view.m_name = kNames[i];
            }
            view.m_vp.SetViewportId(doc.viewportIds()[i]);
            view.m_view_type = ON::model_view_type;
            view.m_position.m_wnd_left = (i % 2) * 0.5;
            view.m_position.m_wnd_right = view.m_position.m_wnd_left + 0.5;
            view.m_position.m_wnd_top = (i / 2) * 0.5;
            view.m_position.m_wnd_bottom = view.m_position.m_wnd_top + 0.5;
            view.m_position.m_bMaximized = false;
            // Card 36B: its background bitmap's opacity (the view's viewport carries it; the 3dm's views do not).
            if (ON_wString opacity; view.m_vp.GetUserString(kViewBitmapOpacityKey, opacity) && !opacity.IsEmpty())
                model.SetDocumentUserString(ON_wString(kViewBitmapOpacityKey) + L"." + ON_IdToString(view.m_vp.ViewportId()), opacity);
            model.m_settings.m_views.Append(view);
        }
    }
    // Page layouts (docs/commands/layouts_details.md): each page as a page view, the way Rhino keeps its layouts.
    for (size_t i = 0; i < doc.pages().size(); ++i) model.m_settings.m_views.Append(pageView(doc.pages()[i], int(i)));

    // Linetypes first (layers and objects point at them): the document's table, in order.
    std::vector<int> linetypeIndex;
    for (const ON_Linetype& lt : doc.linetypes()) {
        ON_Linetype copy(lt);
        copy.SetIndex(ON_UNSET_INT_INDEX);
        const ON_ModelComponentReference ref = model.AddModelComponent(copy, true);
        const ON_ModelComponent* mc = ref.ModelComponent();
        linetypeIndex.push_back(mc ? mc->Index() : -1);
    }
    auto fileLinetype = [&](int i) { return i >= 0 && i < int(linetypeIndex.size()) ? linetypeIndex[size_t(i)] : -1; };

    // Layers are written in document order, so a layer's index in the file equals its index here.
    std::vector<int> fileIndex;
    for (const Layer& l : doc.layers()) {
        const int i = model.AddLayer(wide(l.name), l.color);
        fileIndex.push_back(i);
        if (const ON_Layer* written = ON_Layer::Cast(model.LayerFromIndex(i).ModelComponent())) {
            ON_Layer* edit = const_cast<ON_Layer*>(written);
            edit->SetVisible(l.visible);
            edit->SetLocked(l.locked);
            if (const int lt = fileLinetype(l.linetype); lt >= 0) edit->SetLinetypeIndex(lt);
            // Print width and colour (docs/commands/files_print.md): Rhino's plot weight (0 default, -1 no print) and colour.
            edit->SetPlotWeight(l.printWidth);
            if (l.printColor != ON_Color::UnsetColor) edit->SetPlotColor(l.printColor);
            if (const int m = looks.index(l.material); m >= 0) edit->SetRenderMaterialIndex(m);
        }
    }
    // Layers hidden in a detail only (docs/commands/layouts_details.md): off in that detail's viewport, as Rhino keeps it.
    for (const Object& o : doc.objects())
        if (const ON_DetailView* d = asDetail(o.geometry.get()))
            for (const std::string& name : detailHiddenLayers(*d))
                if (const int li = layerByFullName(doc, name); li >= 0)
                    if (auto* l = const_cast<ON_Layer*>(ON_Layer::Cast(model.LayerFromIndex(fileIndex[size_t(li)]).ModelComponent())))
                        l->SetPerViewportVisible(d->m_view.m_vp.ViewportId(), false);
    // Sublayers: each layer's parent by its id (all layers exist by now).
    for (size_t i = 0; i < doc.layers().size(); ++i) {
        const int p = doc.layers()[i].parent;
        if (p < 0 || p >= int(fileIndex.size())) continue;
        const ON_ModelComponent* parent = model.LayerFromIndex(fileIndex[size_t(p)]).ModelComponent();
        const ON_Layer* child = ON_Layer::Cast(model.LayerFromIndex(fileIndex[i]).ModelComponent());
        if (parent && child) const_cast<ON_Layer*>(child)->SetParentLayerId(parent->Id());
    }
    // On and locked as they are in effect (a parent off turns its sublayers off); a sublayer's own switch
    // kept as its "persistent" one, for when the parent is turned on again.
    for (size_t i = 0; i < doc.layers().size(); ++i) {
        auto* l = const_cast<ON_Layer*>(ON_Layer::Cast(model.LayerFromIndex(fileIndex[i]).ModelComponent()));
        if (!l) continue;
        const Layer& d = doc.layers()[i];
        l->SetVisible(doc.layerShown(int(i)));
        l->SetLocked(doc.layerLocked(int(i)));
        if (d.parent >= 0) {
            l->SetPersistentVisibility(d.visible);
            l->SetPersistentLocking(d.locked);
        }
    }
    if (doc.currentLayer() < int(fileIndex.size())) {
        if (const ON_ModelComponent* cur = model.LayerFromIndex(fileIndex[doc.currentLayer()]).ModelComponent())
            model.m_settings.SetCurrentLayerId(cur->Id());
    }

    // Groups: one file group per group, named as here; objects list theirs innermost first.
    std::map<int, int> groupIndex;  // group id -> file group index
    for (const GroupRef& g : doc.groups()) {
        ON_Group group;
        group.SetName(wide(g.name));
        const ON_ModelComponentReference ref = model.AddModelComponent(group, true);
        if (const ON_ModelComponent* mc = ref.ModelComponent()) groupIndex[g.id] = mc->Index();
    }

    model.m_settings.m_AnnotationSettings.EnableModelSpaceAnnotationScaling(doc.modelSpaceAnnotationScaling());
    model.m_settings.SetCurrentDimensionStyleId(doc.currentDimStyleId());  // docs/commands/annotation_styles.md
    // Dimension styles: DNURBS's own, and those read from a file (so their dimensions keep them).
    {
        ON_DimStyle own(defaultDimStyle());
        // The document's own copy of it, as edited (docs/commands/annotation_styles.md), when it has one.
        for (const auto& st : doc.dimStyles())
            if (st && st->Id() == own.Id()) own = *st;
        own.SetIndex(ON_UNSET_INT_INDEX);
        model.AddModelComponent(own, true);
        for (const auto& st : doc.dimStyles()) {
            if (!st || st->Id() == own.Id()) continue;
            ON_DimStyle copy(*st);
            model.AddModelComponent(copy, true);
        }
    }

    // Hatch patterns: the document's table, in order; a hatch's pattern index follows where its pattern landed.
    std::vector<int> patternIndex;
    for (const ON_HatchPattern& p : doc.hatchPatterns()) {
        ON_HatchPattern copy(p);
        copy.SetIndex(ON_UNSET_INT_INDEX);
        const ON_ModelComponentReference ref = model.AddModelComponent(copy, true);
        const ON_ModelComponent* mc = ref.ModelComponent();
        patternIndex.push_back(mc ? mc->Index() : 0);
    }

    // Block definitions (docs/commands/blocks.md): each member written as an instance-definition object, then the
    // definition listing them; instances are written with the other objects.
    for (const BlockDefinition& b : doc.blocks()) {
        ON_SimpleArray<ON_UUID> memberIds;
        for (const BlockMember& m : b.members) {
            if (!m.object.geometry) continue;
            ON_3dmObjectAttributes attrs;
            attrs.m_uuid = ON_CreateId();
            attrs.m_layer_index = m.object.layer >= 0 && m.object.layer < int(fileIndex.size()) ? fileIndex[size_t(m.object.layer)] : 0;
            attrs.SetObjectFrame(ON_COMPONENT_INDEX(), m.object.frame);
            if (!m.object.name.empty()) attrs.SetName(wide(m.object.name), true);
            if (m.colorByParent) attrs.SetColorSource(ON::object_color_source::color_from_parent);
            else if (m.object.color != ON_Color::UnsetColor) {
                attrs.SetColorSource(ON::object_color_source::color_from_object);
                attrs.m_color = m.object.color;
            }
            if (m.linetypeByParent) attrs.SetLinetypeSource(ON::object_linetype_source::linetype_from_parent);
            else if (const int lt = fileLinetype(m.object.linetype); lt >= 0) {
                attrs.SetLinetypeSource(ON::object_linetype_source::linetype_from_object);
                attrs.m_linetype_index = lt;
            }
            looks.toAttributes(m.object.fileLook.get(), attrs);
            attrs.SetMode(ON::object_mode::idef_object);
            // Card 75F (F01): a member hidden (a DXF entity marked invisible) stays hidden: the attributes' visible flag
            // (the mode says it is a definition's object, so it cannot say hidden too).
            if (m.object.hidden) attrs.SetVisible(false);
            const ON_ModelComponentReference ref = model.AddModelGeometryComponent(m.object.geometry.get(), &attrs, true);
            if (const auto* mg = ON_ModelGeometryComponent::Cast(ref.ModelComponent())) memberIds.Append(mg->Id());
        }
        ON_InstanceDefinition idef;
        idef.SetId(b.id);
        idef.SetName(wide(b.name));
        if (!b.description.empty()) idef.SetDescription(wide(b.description));
        idef.SetInstanceGeometryIdList(memberIds);
        if (b.linked && !b.linkedFile.empty())
            idef.SetLinkedFileReference(ON_InstanceDefinition::IDEF_UPDATE_TYPE::LinkedAndEmbedded, wide(b.linkedFile));
        idef.SetBoundingBox(blockBox(doc, b.id, ON_Xform::IdentityTransformation));
        model.AddModelComponent(idef, true);
    }

    // Card 36C: the objects in Hide's sets (Hide A, Hide C), written under the ids they get in the file.
    std::set<ObjectId> inHideSets;
    for (const auto& [set, ids] : doc.hideSets()) inHideSets.insert(ids.begin(), ids.end());
    std::map<ObjectId, ON_UUID> hideSetIds;
    for (const Object& o : doc.objects()) {
        if (doc.inBlockEdit(o)) continue;  // BlockEdit's working copies: the block itself is written
        ON_3dmObjectAttributes attrs;
        if (ON_UuidIsNotNil(o.uuid)) attrs.m_uuid = o.uuid;
        for (const GroupRef& g : o.groups)
            if (auto it = groupIndex.find(g.id); it != groupIndex.end()) attrs.AddToGroup(it->second);
        attrs.m_layer_index = fileIndex.at(o.layer);
        attrs.SetObjectFrame(ON_COMPONENT_INDEX(), o.frame);
        if (!o.name.empty()) attrs.SetName(wide(o.name), true);
        if (o.color != ON_Color::UnsetColor) {
            attrs.SetColorSource(ON::object_color_source::color_from_object);
            attrs.m_color = o.color;
        }
        if (const int lt = fileLinetype(o.linetype); lt >= 0) {
            attrs.SetLinetypeSource(ON::object_linetype_source::linetype_from_object);
            attrs.m_linetype_index = lt;
        }
        looks.toAttributes(o.fileLook.get(), attrs);
        if (o.hidden) attrs.SetMode(ON::object_mode::hidden_object);
        else if (o.locked) attrs.SetMode(ON::object_mode::locked_object);
        attrs.m_display_order = o.drawOrder;
        if (o.printWidth != 0) {  // print width and colour (docs/commands/files_print.md)
            attrs.SetPlotWeightSource(ON::plot_weight_source::plot_weight_from_object);
            attrs.m_plot_weight_mm = o.printWidth;
        }
        if (o.printColor != ON_Color::UnsetColor) {
            attrs.SetPlotColorSource(ON::plot_color_source::plot_color_from_object);
            attrs.m_plot_color = o.printColor;
        }
        if (o.meshPrecision)  // RenderMeshProperties (docs/commands/render_leftovers.md): its own render mesh settings
            attrs.SetCustomRenderMeshParameters(renderMeshParameters(*o.meshPrecision));
        if (ON_UuidIsNotNil(o.space)) {  // on a page (docs/commands/layouts_details.md)
            attrs.m_space = ON::page_space;
            attrs.m_viewport_id = o.space;
        }
        if (!o.displayMode.empty()) {  // SetObjectDisplayMode (docs/commands/display_modes_more.md): every viewport
            ON_DisplayMaterialRef r;
            r.m_viewport_id = ON_nil_uuid;
            r.m_display_material_id = displayModeFileId(o.displayMode);
            if (ON_UuidIsNotNil(r.m_display_material_id)) attrs.AddDisplayMaterialRef(r);
        }
        for (const auto& [key, value] : o.userStrings)  // user text (docs/commands/select_keys_more.md)
            attrs.SetUserString(wide(key), wide(value));
        if (!o.url.empty()) {  // Hyperlink (docs/commands/scripting_extensions.md): openNURBS keeps a URL only;
            attrs.m_url = wide(o.url);  // the description goes in a user string of its own
            if (!o.urlTag.empty()) attrs.SetUserString(L"DNURBS.HyperlinkDescription", wide(o.urlTag));
        }
        sectionStyleToAttributes(*o.geometry, attrs);  // a clipping plane's sections (docs/commands/clipping_sections.md)
        if (o.reference) attrs.SetUserString(L"DNURBS.Reference", L"Yes");  // card 39N
        // Card CMDFIX2 (14): a SubD shown flat (SubDDisplayToggle) stays flat when opened again; openNURBS does not keep
        // the SubD's appearance in the file, so it goes in a user string of its own.
        if (const auto* sd = ON_SubD::Cast(o.geometry.get()); sd && sd->SubDAppearance() == ON_SubDComponentLocation::ControlNet)
            attrs.SetUserString(L"DNURBS.SubDAppearance", L"ControlNet");
        designToAttributes(o, attrs);  // batch 32C: tags, face names and where it came from, as DNURBS's own user data
        patternToAttributes(o, attrs);  // card 63A: a pattern piece (its segments, seams, placement), DNURBS's own user data
        // Card 62A: the result of its modifier stack (worked out when its base is being edited), so Rhino opens the result.
        const std::shared_ptr<const ON_Geometry> kept = fileGeometry(o, doc.absoluteTolerance());
        const ON_Geometry* geometry = kept.get();
        std::unique_ptr<ON_Hatch> remapped;
        if (const auto* h = ON_Hatch::Cast(geometry)) {
            const int i = h->PatternIndex();
            if (i >= 0 && i < int(patternIndex.size()) && patternIndex[size_t(i)] != i) {
                remapped.reset(new ON_Hatch(*h));
                remapped->SetPatternIndex(patternIndex[size_t(i)]);
                geometry = remapped.get();
            }
        }
        const ON_ModelComponentReference added = model.AddModelGeometryComponent(geometry, &attrs);
        if (added.IsEmpty()) {
            if (error) *error = "could not add object " + std::to_string(o.id);
            return false;
        }
        if (inHideSets.count(o.id) && o.hidden)
            if (const ON_ModelComponent* mc = added.ModelComponent(); mc && ON_UuidIsNotNil(mc->Id())) hideSetIds[o.id] = mc->Id();
    }
    // Card 36C: Hide's sets as a document user string of DNURBS's own, one set a line: its letter, then the ids of its
    // objects still hidden ("A 1b2c... 3d4e..."). Other programs keep the string unread and see plain hidden objects.
    {
        std::string text;
        for (const auto& [set, ids] : doc.hideSets()) {
            std::string line;
            for (ObjectId id : ids)
                if (auto it = hideSetIds.find(id); it != hideSetIds.end()) line += " " + utf8(ON_IdToString(it->second));
            if (!line.empty()) text += set + line + "\n";
        }
        if (!text.empty()) model.SetDocumentUserString(L"DNURBS.HideSets", wide(text));
    }

    ON_wString logBuffer;
    ON_TextLog log(logBuffer);
    ioLap("write: model filled");
    // 2026-12-16: written into memory first, then to the file in one go. openNURBS goes back to put each chunk's length
    // in front of it once the chunk is written; on a file each step back sent the buffered bytes to the disk first, so a
    // 190 MB model took 5 s.
    ON_Write3dmBufferArchive archive(0, 0, 0, ON::Version());
    if (!model.Write(archive, 0, &log)) {
        if (error) *error = logText(logBuffer);
        return false;
    }
    ioLap("write: in memory");
    FILE* fp = ON::OpenFile(pathUtf8.c_str(), "wb");
    if (!fp) {
        if (error) *error = "Cannot write to " + pathUtf8;
        return false;
    }
    const size_t size = archive.SizeOfArchive();
    const bool whole = std::fwrite(archive.Buffer(), 1, size, fp) == size;
    const bool closed = ON::CloseFile(fp) == 0;
    if (!whole || !closed) {
        if (error) *error = "Could not write all of " + pathUtf8 + " (the disk full?)";
        return false;
    }
    ioLap("write: written");
    return true;
}

namespace {
// The document filled from what openNURBS read (all of a file, or what could be read of a damaged one).
bool loadModel(Document& doc, ONX_Model& model, const std::string& pathUtf8, int* skipped, int* invalid);
}  // namespace

bool read3dm(Document& doc, const std::string& pathUtf8, std::string* error, int* skipped, int* invalid)
{
    ioLap("read: start");
    initOpenNurbs();
    ONX_Model model;
    ON_wString logBuffer;
    ON_TextLog log(logBuffer);
    if (!model.Read(pathUtf8.c_str(), &log)) {
        if (error) *error = logText(logBuffer);
        return false;
    }
    ioLap("read: openNURBS read");
    const bool ok = loadModel(doc, model, pathUtf8, skipped, invalid);
    ioLap("read: document filled");
    return ok;
}

// Rescue3dmFile (docs/commands/tools_files.md): what openNURBS could read before the file stopped making sense is kept.
bool read3dmDamaged(Document& doc, const std::string& pathUtf8, std::string* error, int* objectsRead, int* skipped,
                    int* invalid)
{
    initOpenNurbs();
    ONX_Model model;
    ON_wString logBuffer;
    ON_TextLog log(logBuffer);
    const bool whole = model.Read(pathUtf8.c_str(), &log);
    if (!whole && error) *error = logText(logBuffer);
    if (objectsRead) *objectsRead = int(model.ActiveComponentCount(ON_ModelComponent::Type::ModelGeometry));
    loadModel(doc, model, pathUtf8, skipped, invalid);
    return whole;
}

namespace {
bool loadModel(Document& doc, ONX_Model& model, const std::string& pathUtf8, int* skipped, int* invalid)
{
    std::vector<Layer> layers;
    std::map<int, int> layerMap;  // file layer index -> document layer index
    int current = 0;
    const ON_UUID currentId = model.m_settings.CurrentLayerId();
    std::vector<ON_UUID> parentIds;
    std::vector<int> layerLinetypes;  // per layer: the file's linetype index
    struct UuidLess {
        bool operator()(const ON_UUID& a, const ON_UUID& b) const { return ON_UuidCompare(a, b) < 0; }
    };
    std::map<ON_UUID, int, UuidLess> byId;  // file layer id -> document layer index
    ONX_ModelComponentIterator lit(model, ON_ModelComponent::Type::Layer);
    for (const ON_ModelComponent* mc = lit.FirstComponent(); mc; mc = lit.NextComponent()) {
        const ON_Layer* l = ON_Layer::Cast(mc);
        if (!l) continue;
        if (l->Id() == currentId) current = int(layers.size());
        layerMap[l->Index()] = int(layers.size());
        byId[l->Id()] = int(layers.size());
        parentIds.push_back(l->ParentLayerId());
        // A layer's own switch (not the one it gets from a parent that is off).
        layers.push_back({utf8(l->Name()), l->Color(), l->PersistentVisibility(), l->PersistentLocking()});
        layers.back().printWidth = l->PlotWeight();  // print width and colour (docs/commands/files_print.md)
        if (l->PlotColor() != ON_Color::UnsetColor && l->PlotColor() != l->Color()) layers.back().printColor = l->PlotColor();
        layers.back().material = fileMaterialId(model, l->RenderMaterialIndex());
        layerLinetypes.push_back(l->LinetypeIndex());
    }
    // Sublayers (docs/commands/layers_panel.md): the layer each sits in.
    for (size_t i = 0; i < layers.size(); ++i)
        if (auto p = byId.find(parentIds[i]); p != byId.end() && p->second != int(i)) layers[i].parent = p->second;
    {
        std::vector<std::pair<std::string, ON_Plane>> named;
        for (int i = 0; i < model.m_settings.m_named_cplanes.Count(); ++i) {
            const ON_3dmConstructionPlane& cp = model.m_settings.m_named_cplanes[i];
            if (cp.m_plane.IsValid()) named.emplace_back(utf8(cp.m_name), cp.m_plane);
        }
        doc.setNamedCPlanes(std::move(named));
    }
    // Linetypes: the file's table (or the standard ones when it has none); file index -> index here.
    std::map<int, int> linetypeMap;
    {
        std::vector<ON_Linetype> table;
        ONX_ModelComponentIterator lit2(model, ON_ModelComponent::Type::LinePattern);
        for (const ON_ModelComponent* mc = lit2.FirstComponent(); mc; mc = lit2.NextComponent())
            if (const ON_Linetype* lt = ON_Linetype::Cast(mc)) {
                linetypeMap[lt->Index()] = int(table.size());
                table.push_back(*lt);
            }
        if (table.empty()) table = standardLinetypes();
        doc.setLinetypes(std::move(table));
    }
    for (size_t i = 0; i < layers.size(); ++i)
        if (auto m = linetypeMap.find(layerLinetypes[i]); m != linetypeMap.end()) layers[i].linetype = m->second;
    doc.reset(std::move(layers), current);
    doc.setFileAssets(readFileAssets(model));
    auto lookOf = [&](const ON_3dmObjectAttributes& a, int layer) {
        const bool byLayer = layer >= 0 && layer < int(doc.layers().size()) && ON_UuidIsNotNil(doc.layers()[size_t(layer)].material);
        return lookFromAttributes(model, a, byLayer, doc.fileAssets());
    };
    {
        ON_wString states;
        if (model.GetDocumentUserString(wide(kLayerStatesKey), states)) doc.layerStates() = decodeLayerStates(utf8(states));
        ON_wString lab;  // BalloonLab's balloons not converted yet (docs/commands/balloon.md)
        if (model.GetDocumentUserString(L"DNURBS.BalloonLab", lab)) doc.setBalloonLab(utf8(lab), false);
        ON_wString guides;  // batch 19, docs/commands/curve_guides_uv.md
        if (model.GetDocumentUserString(L"DNURBS.Guides", guides)) doc.setGuides(readGuides(utf8(guides)), false);
        ON_wString nodeGraph;  // batch 21, docs/commands/nodes.md
        if (model.GetDocumentUserString(L"DNURBS.NodeGraph", nodeGraph)) doc.setNodeGraph(utf8(nodeGraph));
    }
    {
        std::vector<NamedView> views;
        for (int i = 0; i < model.m_settings.m_named_views.Count(); ++i) {
            const ON_3dmView& v = model.m_settings.m_named_views[i];
            if (!v.m_vp.IsValidCamera()) continue;
            NamedView nv;
            nv.name = utf8(v.m_name);
            nv.view = v;
            ON_wString text;
            if (model.GetDocumentUserString(kThumbnailKey + ON_IdToString(v.m_vp.ViewportId()), text)) nv.thumbnail = fromBase64(utf8(text));
            views.push_back(std::move(nv));
        }
        doc.setNamedViews(std::move(views));
    }
    readNamedItems(doc, model);  // card panels_named
    tracery::readGraphs(doc, model);  // card 47A: after the document text it joins
    component::readTypes(doc, model);  // card 50A
    {
        // The viewports' ids (docs/commands/clipping_planes.md): by name where the file's views have DNURBS's names, else in
        // order; viewports the file does not have keep theirs.
        static const wchar_t* const kNames[4] = {L"Top", L"Perspective", L"Front", L"Right"};
        std::vector<ON_UUID> ids = doc.viewportIds();
        std::vector<bool> taken(size_t(model.m_settings.m_views.Count()), false);
        for (size_t i = 0; i < ids.size() && i < 4; ++i)
            for (int k = 0; k < model.m_settings.m_views.Count(); ++k)
                if (!taken[size_t(k)] && model.m_settings.m_views[k].m_view_type != ON::page_view_type &&
                    model.m_settings.m_views[k].m_name.EqualOrdinal(kNames[i], true)) {
                    ids[i] = model.m_settings.m_views[k].m_vp.ViewportId();
                    taken[size_t(k)] = true;
                    break;
                }
        // Views with other names go to the viewports left, in order.
        std::vector<bool> matched(ids.size(), false);
        for (size_t i = 0; i < ids.size(); ++i)
            for (int k = 0; k < model.m_settings.m_views.Count(); ++k)
                if (taken[size_t(k)] && model.m_settings.m_views[k].m_vp.ViewportId() == ids[i]) matched[i] = true;
        size_t next = 0;
        for (int k = 0; k < model.m_settings.m_views.Count(); ++k) {
            if (taken[size_t(k)] || model.m_settings.m_views[k].m_vp.ViewportId() == ON_nil_uuid) continue;
            if (model.m_settings.m_views[k].m_view_type == ON::page_view_type) continue;  // a page layout (below)
            while (next < ids.size() && matched[next]) ++next;
            if (next >= ids.size()) break;
            ids[next] = model.m_settings.m_views[k].m_vp.ViewportId();
            matched[next] = true;
        }
        // The file's views of those viewports, in the same order (docs/commands/camera_views.md: the window puts their lens,
        // two-point perspective, tilt and lock back); an empty view where the file has none.
        std::vector<ON_3dmView> views(ids.size());
        for (size_t i = 0; i < ids.size(); ++i)
            for (int k = 0; k < model.m_settings.m_views.Count(); ++k)
                if (model.m_settings.m_views[k].m_vp.ViewportId() == ids[i] && ids[i] != ON_nil_uuid) {
                    views[i] = model.m_settings.m_views[k];
                    // Card 36B: its background bitmap's opacity, kept by viewport id.
                    if (ON_wString opacity; model.GetDocumentUserString(ON_wString(kViewBitmapOpacityKey) + L"." + ON_IdToString(ids[i]), opacity))
                        views[i].m_vp.SetUserString(kViewBitmapOpacityKey, opacity);
                }
        doc.setViewportIds(std::move(ids));
        doc.setViewportViews(std::move(views));
        // Page layouts (docs/commands/layouts_details.md): the page views, in their page numbers' order.
        std::vector<std::pair<int, Page>> pages;
        for (int k = 0; k < model.m_settings.m_views.Count(); ++k)
            if (const auto p = pageFromView(model.m_settings.m_views[k]))
                pages.emplace_back(model.m_settings.m_views[k].m_page_settings.m_page_number, *p);
        std::stable_sort(pages.begin(), pages.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<Page> list;
        for (auto& [n, p] : pages) list.push_back(std::move(p));
        doc.setPages(std::move(list));
    }
    doc.setUnits(model.m_settings.m_ModelUnitsAndTolerances.m_unit_system.UnitSystem());
    doc.setAbsoluteTolerance(model.m_settings.m_ModelUnitsAndTolerances.m_absolute_tolerance);

    // Dimension styles, kept to show the file's dimensions as they were made and to write them back.
    std::vector<std::shared_ptr<const ON_DimStyle>> styles;
    ONX_ModelComponentIterator dit(model, ON_ModelComponent::Type::DimStyle);
    for (const ON_ModelComponent* mc = dit.FirstComponent(); mc; mc = dit.NextComponent())
        if (const ON_DimStyle* st = ON_DimStyle::Cast(mc)) styles.push_back(std::make_shared<ON_DimStyle>(*st));
    doc.setDimStyles(std::move(styles));
    {
        // The current annotation style (docs/commands/annotation_styles.md): the file's when it is one of its styles.
        const ON_UUID cur = model.m_settings.CurrentDimensionStyleId();
        bool known = false;
        for (const auto& st : doc.dimStyles()) known = known || (st && st->Id() == cur);
        doc.setCurrentDimStyle(known ? cur : defaultDimStyle().Id());
    }
    doc.setModelSpaceAnnotationScaling(model.m_settings.m_AnnotationSettings.IsModelSpaceAnnotationScalingEnabled());
    readDocSettings(doc, model);  // card document_settings (after the named items: the linetype scale)

    // Hatch patterns: the file's table (or the standard ones when it has none); file index -> index here.
    std::map<int, int> patternMap;
    {
        std::vector<ON_HatchPattern> patterns;
        ONX_ModelComponentIterator hit(model, ON_ModelComponent::Type::HatchPattern);
        for (const ON_ModelComponent* mc = hit.FirstComponent(); mc; mc = hit.NextComponent())
            if (const ON_HatchPattern* p = ON_HatchPattern::Cast(mc)) {
                patternMap[p->Index()] = int(patterns.size());
                patterns.push_back(*p);
            }
        if (patterns.empty()) patterns = standardHatchPatterns();
        doc.setHatchPatterns(std::move(patterns));
    }

    // Groups: file group index -> a group of this document, with the file's name.
    std::map<int, GroupRef> groups;
    ONX_ModelComponentIterator grit(model, ON_ModelComponent::Type::Group);
    for (const ON_ModelComponent* mc = grit.FirstComponent(); mc; mc = grit.NextComponent())
        if (const ON_Group* g = ON_Group::Cast(mc)) groups[g->Index()] = {doc.newGroupId(), utf8(g->Name())};

    int skip = 0, bad = 0;
    // Extrusions (how Rhino keeps plain extruded shapes) and loose surfaces become polysurfaces, exactly
    // (docs/commands/open_other_objects.md): then every polysurface command works on them. A hatch's pattern follows
    // where its pattern landed. `keep` holds a converted copy.
    auto prepare = [&](const ON_Geometry* g, std::unique_ptr<ON_Geometry>& keep) -> const ON_Geometry* {
        // A clipping plane (docs/commands/clipping_planes.md) is a surface too, but stays one.
        if (ON_Extrusion::Cast(g) || (ON_Surface::Cast(g) && !ON_Brep::Cast(g) && !isClippingPlane(*g))) {
            std::unique_ptr<ON_Brep> asBrep(g->BrepForm());
            if (asBrep && asBrep->IsValid()) {
                keep = std::move(asBrep);
                return keep.get();
            }
        }
        if (const auto* h = ON_Hatch::Cast(g)) {
            auto pm = patternMap.find(h->PatternIndex());
            const int here = pm != patternMap.end() ? pm->second : (h->PatternIndex() < int(doc.hatchPatterns().size()) ? h->PatternIndex() : 0);
            if (here != h->PatternIndex()) {
                auto* copy = new ON_Hatch(*h);
                copy->SetPatternIndex(here);
                keep.reset(copy);
                return copy;
            }
        }
        return g;
    };

    // Block definitions (docs/commands/blocks.md): their objects are kept in the definitions, not in the model.
    {
        struct IdLess {
            bool operator()(const ON_UUID& a, const ON_UUID& b) const { return ON_UuidCompare(a, b) < 0; }
        };
        std::map<ON_UUID, std::pair<const ON_Geometry*, const ON_3dmObjectAttributes*>, IdLess> idefObjects;
        std::vector<ON_UUID> order;
        ONX_ModelComponentIterator oit(model, ON_ModelComponent::Type::ModelGeometry);
        for (const ON_ModelComponent* mc = oit.FirstComponent(); mc; mc = oit.NextComponent()) {
            const auto* mg = ON_ModelGeometryComponent::Cast(mc);
            const ON_3dmObjectAttributes* a = mg ? mg->Attributes(nullptr) : nullptr;
            if (!a || !a->IsInstanceDefinitionObject()) continue;
            idefObjects[a->m_uuid] = {mg->Geometry(nullptr), a};
            order.push_back(a->m_uuid);
        }
        std::vector<BlockDefinition> table;
        std::vector<std::string> linkedToRead;
        ONX_ModelComponentIterator iit(model, ON_ModelComponent::Type::InstanceDefinition);
        for (const ON_ModelComponent* mc = iit.FirstComponent(); mc; mc = iit.NextComponent()) {
            const auto* idef = ON_InstanceDefinition::Cast(mc);
            if (!idef) continue;
            BlockDefinition def;
            def.id = idef->Id();
            def.name = utf8(idef->Name());
            def.description = utf8(idef->Description());
            if (idef->IsLinkedType()) {
                def.linkedFile = utf8(idef->LinkedFileReference().FullPath());
                def.linked = idef->InstanceDefinitionType() == ON_InstanceDefinition::IDEF_UPDATE_TYPE::Linked;
            }
            const ON_SimpleArray<ON_UUID>& list = idef->InstanceGeometryIdList();
            std::set<ON_UUID, IdLess> wanted;
            for (int i = 0; i < list.Count(); ++i) wanted.insert(list[i]);
            for (const ON_UUID& id : order) {  // in the file's order, not the list's (sorted by id)
                if (!wanted.count(id)) continue;
                const auto [g0, a] = idefObjects[id];
                if (!g0) continue;
                std::unique_ptr<ON_Geometry> keep;
                const ON_Geometry* g = prepare(g0, keep);
                BlockMember m;
                ON_Object* dup = g->Duplicate();
                m.object.geometry.reset(ON_Geometry::Cast(dup));
                if (!m.object.geometry) {
                    delete dup;
                    continue;
                }
                auto lm = layerMap.find(a->m_layer_index);
                m.object.layer = lm == layerMap.end() ? 0 : lm->second;
                const ON_Plane frame = a->ObjectFrame(ON_COMPONENT_INDEX());
                if (frame.IsValid()) m.object.frame = frame;
                m.object.name = utf8(a->Name());
                m.object.fileLook = lookOf(*a, m.object.layer);
                m.object.hidden = !a->IsVisible();  // card 75F (F01)
                m.colorByParent = a->ColorSource() == ON::object_color_source::color_from_parent;
                if (a->ColorSource() == ON::object_color_source::color_from_object) m.object.color = a->m_color;
                m.linetypeByParent = a->LinetypeSource() == ON::object_linetype_source::linetype_from_parent;
                if (a->LinetypeSource() == ON::object_linetype_source::linetype_from_object)
                    if (auto lt = linetypeMap.find(a->m_linetype_index); lt != linetypeMap.end()) m.object.linetype = lt->second;
                m.object.broken = !g->IsValid();
                def.members.push_back(std::move(m));
            }
            table.push_back(std::move(def));
        }
        doc.setBlocks(std::move(table));
        // A linked block whose file keeps only the link: its geometry read from the linked file, when it is there.
        for (const BlockDefinition& b : std::vector<BlockDefinition>(doc.blocks())) {
            if (!b.members.empty() || b.linkedFile.empty() || pathUtf8 == b.linkedFile) continue;
            std::error_code ec;
            if (!std::filesystem::exists(std::filesystem::u8path(b.linkedFile), ec)) continue;
            Document linked;
            if (!read3dm(linked, b.linkedFile)) continue;
            const ON_UUID made = blockFromDocument(doc, linked, b.name + " (linked)");
            if (ON_UuidIsNil(made)) continue;
            auto table2 = doc.blocks();
            BlockDefinition filled;
            for (const BlockDefinition& d : table2)
                if (d.id == made) filled = d;
            std::erase_if(table2, [&](const BlockDefinition& d) { return d.id == made; });
            for (BlockDefinition& d : table2)
                if (d.id == b.id) d.members = filled.members;
            doc.setBlocks(std::move(table2));
        }
    }

    ONX_ModelComponentIterator git(model, ON_ModelComponent::Type::ModelGeometry);
    for (const ON_ModelComponent* mc = git.FirstComponent(); mc; mc = git.NextComponent()) {
        const auto* mg = ON_ModelGeometryComponent::Cast(mc);
        const ON_Geometry* g = mg ? mg->Geometry(nullptr) : nullptr;
        const ON_3dmObjectAttributes* a = mg ? mg->Attributes(nullptr) : nullptr;
        if (a && a->IsInstanceDefinitionObject()) continue;  // kept in its block definition (above)
        if (!g) {
            ++skip;
            continue;
        }
        auto it = a ? layerMap.find(a->m_layer_index) : layerMap.end();
        const ON_Plane frame = a ? a->ObjectFrame(ON_COMPONENT_INDEX()) : ON_Plane::World_xy;
        std::unique_ptr<ON_Geometry> converted;
        g = prepare(g, converted);
        if (a)
            if (auto styled = sectionStyleFromAttributes(*g, *a)) {  // a clipping plane's sections, as Rhino keeps them
                converted = std::move(styled);
                g = converted.get();
            }
        // Broken ones are taken in as they are, marked (docs/commands/open_broken_objects.md): shown, checked, saved back
        // unchanged; only the commands that can work on them safely take them.
        const bool valid = g->IsValid();
        // Card CMDFIX2 (14): a SubD saved shown flat (its own user string; openNURBS does not keep it).
        if (ON_wString look; a && a->GetUserString(L"DNURBS.SubDAppearance", look) && look == L"ControlNet")
            if (const auto* sd = ON_SubD::Cast(g)) sd->SetSubDAppearance(ON_SubDComponentLocation::ControlNet);
        const ObjectId id = doc.add(*g, it == layerMap.end() ? 0 : it->second, frame.IsValid() ? &frame : nullptr, true);
        if (id && !valid) ++bad;
        if (!id) {
            ++skip;
            continue;
        }
        if (a && a->GroupCount() > 0) {
            ON_SimpleArray<int> list;
            a->GetGroupList(list);
            std::vector<GroupRef> gs;
            for (int i = 0; i < list.Count(); ++i)
                if (auto g = groups.find(list[i]); g != groups.end()) {
                    if (g->second.name.empty()) g->second.name = doc.newGroupName();
                    gs.push_back(g->second);
                }
            doc.setGroups(id, gs);
        }
        if (a) doc.setObjectUuid(id, a->m_uuid);
        if (a)
            if (auto look = lookOf(*a, it == layerMap.end() ? 0 : it->second)) doc.setObjectFileLook(id, look);
        if (a && !a->Name().IsEmpty()) doc.setObjectName(id, utf8(a->Name()));
        if (a && a->ColorSource() == ON::object_color_source::color_from_object) doc.setObjectColor(id, a->m_color);
        if (a && a->LinetypeSource() == ON::object_linetype_source::linetype_from_object)
            if (auto m = linetypeMap.find(a->m_linetype_index); m != linetypeMap.end()) doc.setObjectLinetype(id, m->second);
        if (a && a->m_display_order != 0) doc.setObjectDrawOrder(id, a->m_display_order);
        if (a && a->PlotWeightSource() == ON::plot_weight_source::plot_weight_from_object && a->m_plot_weight_mm != 0)
            doc.setObjectPrintWidth(id, a->m_plot_weight_mm);  // print width and colour (docs/commands/files_print.md)
        if (a && a->PlotColorSource() == ON::plot_color_source::plot_color_from_object) doc.setObjectPrintColor(id, a->m_plot_color);
        if (a)  // RenderMeshProperties (docs/commands/render_leftovers.md): its own render mesh settings, when switched on
            if (const ON_MeshParameters* mp = a->CustomRenderMeshParameters(); mp && mp->CustomSettingsEnabled())
                doc.setObjectMeshPrecision(id, precisionOfRenderMesh(*mp));
        if (a)  // its own display mode (docs/commands/display_modes_more.md): the one for every viewport
            for (int i = 0; i < a->m_dmref.Count(); ++i)
                if (ON_UuidIsNil(a->m_dmref[i].m_viewport_id))
                    if (const std::string m = displayModeFromFileId(a->m_dmref[i].m_display_material_id); !m.empty()) {
                        doc.setObjectDisplayMode(id, m);
                        break;
                    }
        if (a && a->UserStringCount() > 0) {  // user text (docs/commands/select_keys_more.md)
            ON_ClassArray<ON_UserString> list;
            a->GetUserStrings(list);
            std::vector<std::pair<std::string, std::string>> strings;
            for (int i = 0; i < list.Count(); ++i) {
                if (utf8(list[i].m_key) == "DNURBS.HyperlinkDescription") continue;  // Hyperlink's (below)
                if (utf8(list[i].m_key) == "DNURBS.Reference") continue;  // card 39N (below)
                if (utf8(list[i].m_key) == "DNURBS.SubDAppearance") continue;  // card CMDFIX2 (14) (above)
                strings.emplace_back(utf8(list[i].m_key), utf8(list[i].m_string_value));
            }
            if (!strings.empty()) doc.setObjectUserStrings(id, std::move(strings));
        }
        if (a && !a->m_url.IsEmpty()) {  // Hyperlink (docs/commands/scripting_extensions.md)
            ON_wString tag;
            a->GetUserString(L"DNURBS.HyperlinkDescription", tag);
            doc.setObjectHyperlink(id, utf8(a->m_url), utf8(tag));
        }
        if (a) designFromAttributes(doc, id, *a);  // batch 32C: tags, face names, where it came from
        if (a) patternFromAttributes(doc, id, *a);  // card 63A: a pattern piece
        if (a && (a->Mode() == ON::object_mode::hidden_object || a->Mode() == ON::object_mode::locked_object))
            doc.setState(id, a->Mode() == ON::object_mode::hidden_object, a->Mode() == ON::object_mode::locked_object);
        if (ON_wString ref; a && a->GetUserString(L"DNURBS.Reference", ref) && ref == L"Yes") doc.setReference(id, true);  // card 39N
        if (a && a->m_space == ON::page_space && doc.page(a->m_viewport_id)) doc.setObjectSpace(id, a->m_viewport_id);
    }
    // Callouts (card 39I): read after the objects, so their objects are found by lasting id.
    if (ON_wString text; model.GetDocumentUserString(L"DNURBS.Callouts", text)) doc.putCallouts(calloutsFromText(utf8(text), &doc));
    // Card 36C: Hide's sets (Hide A, Hide C) as they were saved, for Show A / Show C; only objects still hidden.
    if (ON_wString sets; model.GetDocumentUserString(L"DNURBS.HideSets", sets)) {
        std::istringstream lines(utf8(sets));
        for (std::string line; std::getline(lines, line);) {
            std::istringstream words(line);
            std::string set, uuid;
            if (!(words >> set) || set.empty()) continue;
            std::vector<ObjectId> ids;
            while (words >> uuid) {
                const ON_UUID u = ON_UuidFromString(uuid.c_str());
                if (const Object* o = doc.findUuid(u); o && o->hidden) ids.push_back(o->id);
            }
            if (!ids.empty()) doc.hideSets()[set] = std::move(ids);
        }
    }
    // Layers off in a detail's viewport (docs/commands/layouts_details.md): hidden in that detail.
    for (const Object& o : Objects(doc.objects())) {
        const ON_DetailView* d = asDetail(o.geometry.get());
        if (!d) continue;
        std::vector<std::string> hidden = detailHiddenLayers(*d);
        const size_t before = hidden.size();
        const ON_UUID vid = d->m_view.m_vp.ViewportId();
        ONX_ModelComponentIterator lit2(model, ON_ModelComponent::Type::Layer);
        for (const ON_ModelComponent* mc = lit2.FirstComponent(); mc; mc = lit2.NextComponent()) {
            const ON_Layer* l = ON_Layer::Cast(mc);
            if (!l || !l->HasPerViewportSettings(vid, ON_Layer::PER_VIEWPORT_SETTINGS::per_viewport_visible) || l->PerViewportIsVisible(vid)) continue;
            auto lm = layerMap.find(l->Index());
            if (lm == layerMap.end()) continue;
            const std::string name = layerFullName(doc, lm->second);
            if (std::find(hidden.begin(), hidden.end(), name) == hidden.end()) hidden.push_back(name);
        }
        if (hidden.size() != before) doc.replace(o.id, detailWithHidden(*d, detailHiddenObjects(*d), hidden));
    }
    for (const char* k : {"DNURBS.DesignOptions", "DNURBS.Schedule", "DNURBS.DiagramViews", "DNURBS.LiveParams", "DNURBS.Cloth", "DNURBS.Music", "DNURBS.Generators"})  // cards 51C, 62C, 63A, 64A (written above)
        if (ON_wString v; model.GetDocumentUserString(wide(k), v) && !v.IsEmpty()) setDocumentText(doc, k, utf8(v));
    board::readCheckpoints(doc, model);  // card 39X4: last, after the objects, which its checkpoints find by lasting id
    doc.markOutsideState();  // card 77K: what was read is no change
    if (skipped) *skipped = skip;
    if (invalid) *invalid = bad;
    return true;
}
}  // namespace

std::string notShownSummary(const Document& doc)
{
    std::map<std::string, int> kinds;
    int n = 0;
    for (const Object& o : doc.objects()) {
        const ON_Geometry* g = o.geometry.get();
        if (canShow(*g)) continue;
        ++n;
        const char* k = ON_TextDot::Cast(g)        ? "text dot"
                        : ON_Annotation::Cast(g)   ? "annotation"
                        : ON_Hatch::Cast(g)        ? "hatch"
                        : ON_InstanceRef::Cast(g)  ? "block"
                        : ON_PointCloud::Cast(g)   ? "point cloud"
                        : ON_SubD::Cast(g)         ? "SubD"
                                                   : "other object";
        ++kinds[k];
    }
    if (!n) return {};
    std::string list;
    for (const auto& [k, c] : kinds) {
        if (!list.empty()) list += ", ";
        list += std::to_string(c) + " " + k + (c > 1 ? "s" : "");
    }
    return std::to_string(n) + (n == 1 ? " object" : " objects") + " cannot be shown in this version yet (" + list +
           "); kept, and saved as they are.";
}

}  // namespace dn
