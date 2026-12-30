// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Document.h"
#include "core/FileLook.h"
#include "core/GenRecord.h"
#include "core/Balloon.h"

#include "core/Cage.h"
#include "core/CacheRegistry.h"  // card MEM1
#include "core/History.h"
#include "core/Cloner.h"  // card 62E
#include "core/Fields.h"  // card 62D
#include "core/Modifiers.h"  // card 62A
#include "core/ObjectDesign.h"  // batch 32C
#include "core/PartStructure.h"  // card 39L
#include "core/ClippingPlane.h"
#include "core/Blocks.h"
#include "core/ControlPoints.h"
#include "core/Dimension.h"
#include "core/DrawCut.h"  // card DCUT: cutterAfterReplace
#include "core/Conform.h"  // card BASE-A: conformAfterReplace
#include "core/SdfRegion.h"  // card 54B: sdfRegionAfterReplace
#include "core/Hatch.h"
#include "core/SubD.h"
#include "core/SubDPicking.h"
#include "core/Linetypes.h"

#include <algorithm>
#include <utility>
#include <atomic>  // card UNDO1
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace dn {

Document::Document()
{
    m_hatchPatterns = standardHatchPatterns();
    m_linetypes = standardLinetypes();
    m_dimStyles = standardAnnotationStyles();  // docs/commands/annotation_styles.md
    m_currentDimStyle = defaultDimStyle().Id();
    for (int i = 0; i < 4; ++i) m_viewportIds.push_back(ON_CreateId());  // docs/commands/clipping_planes.md
    // The layer set a new document starts with.
    m_layers = {
        {"Default", ON_Color(0, 0, 0)},
        // Red, orange, green, blue, purple: each clear on the grey viewport and on white paper (chosen 2026-11-10).
        {"Layer 01", ON_Color(214, 48, 49)},
        {"Layer 02", ON_Color(232, 130, 23)},
        {"Layer 03", ON_Color(30, 150, 75)},
        {"Layer 04", ON_Color(31, 111, 235)},
        {"Layer 05", ON_Color(142, 68, 173)},
    };
}

void Document::recordLayers(const std::vector<Layer>& before, int currentBefore)
{
    if (!m_recording || m_replaying) return;
    Change c{Change::Kind::Layers, {}, before, m_layers, currentBefore, m_currentLayer};
    m_current.changes.push_back(std::move(c));
}

int Document::addLayer(const Layer& layer)
{
    const auto before = m_layers;
    m_layers.push_back(layer);
    recordLayers(before, m_currentLayer);
    notify();
    return int(m_layers.size()) - 1;
}

void Document::setCurrentLayer(int index)
{
    if (index < 0 || index >= int(m_layers.size()) || (index == m_currentLayer && layerShown(index))) return;
    const auto before = m_layers;
    const int was = m_currentLayer;
    m_currentLayer = index;
    for (int i = index; i >= 0 && i < int(m_layers.size()); i = m_layers[size_t(i)].parent) m_layers[size_t(i)].visible = true;
    recordLayers(before, was);
    notify();
}

bool Document::setLayer(int index, const Layer& layer, std::string* why)
{
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return false;
    };
    if (index < 0 || index >= int(m_layers.size())) return fail("No such layer.");
    if (layer.name.empty()) return fail("A layer needs a name.");
    for (int i = 0; i < int(m_layers.size()); ++i)
        if (i != index && m_layers[size_t(i)].name == layer.name) return fail("Another layer has that name.");
    if (!layer.visible)
        for (int i = m_currentLayer; i >= 0; i = m_layers[size_t(i)].parent)
            if (i == index) return fail("The current layer cannot be turned off.");
    Layer next = layer;
    next.parent = m_layers[size_t(index)].parent;
    if (next == m_layers[size_t(index)]) return true;
    const auto before = m_layers;
    m_layers[size_t(index)] = next;
    // Locked or turned off: its objects (and its sublayers' objects) can no longer be selected.
    for (const Object& o : m_objects)
        if (m_selected.count(o.id) && !isSelectable(o)) m_selected.erase(o.id);
    recordLayers(before, m_currentLayer);
    notify();
    return true;
}

Layer Document::newLayer() const
{
    // The new document's five, then three more in the same manner.
    static const ON_Color colors[] = {ON_Color(214, 48, 49),  ON_Color(232, 130, 23), ON_Color(30, 150, 75),
                                      ON_Color(31, 111, 235), ON_Color(142, 68, 173), ON_Color(0, 150, 160),
                                      ON_Color(200, 70, 130), ON_Color(130, 100, 60)};
    Layer l;
    for (int n = 1;; ++n) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "Layer %02d", n);
        if (std::none_of(m_layers.begin(), m_layers.end(), [&](const Layer& x) { return x.name == buf; })) {
            l.name = buf;
            l.color = colors[size_t(n - 1) % (sizeof colors / sizeof colors[0])];
            // Card 58F: a colour no layer has yet (ChangeLayer New "Walls", "Roof" ... renamed
            // each new layer, so the next one got the same "Layer 06" colour: every new layer the same teal). When every
            // colour is taken, the one fewest layers have.
            const size_t count = sizeof colors / sizeof colors[0];
            auto uses = [&](const ON_Color& c) {
                return std::count_if(m_layers.begin(), m_layers.end(), [&](const Layer& x) { return x.color == c; });
            };
            // Ties go round the palette by how many layers there are, so the next new layer never repeats the last.
            const size_t from = m_layers.size() % count;
            size_t best = from;
            for (size_t k = 0; k < count; ++k) {
                const size_t i = (from + k) % count;
                if (uses(colors[i]) < uses(colors[best])) best = i;
            }
            l.color = colors[best];
            return l;
        }
    }
}

int Document::objectsOnLayer(int index) const
{
    return int(std::count_if(m_objects.begin(), m_objects.end(), [&](const Object& o) { return o.layer == index; }));
}

bool Document::deleteLayer(int index, std::string* why)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    if (index < 0 || index >= int(m_layers.size())) return fail("No such layer.");
    if (m_layers.size() == 1) return fail("The last layer cannot be deleted.");
    if (index == m_currentLayer) return fail("The current layer cannot be deleted; make another layer current first.");
    if (const int n = objectsOnLayer(index))
        return fail("The layer still has " + std::to_string(n) + (n == 1 ? " object" : " objects") + " on it.");
    for (const Layer& l : m_layers)
        if (l.parent == index) return fail("The layer has sublayers; delete those first.");
    for (const BlockDefinition& b : m_blocks)
        for (const BlockMember& m : b.members)
            if (m.object.layer == index) return fail("Objects of block \"" + b.name + "\" are on the layer.");
    if (std::any_of(m_blocks.begin(), m_blocks.end(), [&](const BlockDefinition& b) {
            return std::any_of(b.members.begin(), b.members.end(), [&](const BlockMember& m) { return m.object.layer > index; });
        })) {
        auto table = m_blocks;
        for (BlockDefinition& b : table)
            for (BlockMember& m : b.members)
                if (m.object.layer > index) --m.object.layer;
        setBlocks(std::move(table));
    }
    const auto before = m_layers;
    const int was = m_currentLayer;
    // Objects on later layers move up one index (each recorded as replaced, so undo puts them back).
    for (Object& o : m_objects)
        if (o.layer > index) {
            record(Change::Kind::Removed, o);
            --o.layer;
            record(Change::Kind::Added, o);
        }
    m_layers.erase(m_layers.begin() + index);
    for (Layer& l : m_layers)
        if (l.parent > index) --l.parent;
    if (m_currentLayer > index) --m_currentLayer;
    recordLayers(before, was);
    notify();
    return true;
}

bool Document::moveLayerInTable(int from, int to, std::string* why)
{
    const int n = int(m_layers.size());
    if (from < 0 || from >= n || to < 0 || to >= n) {
        if (why) *why = "No such layer.";
        return false;
    }
    if (from == to) return true;
    // Where each old index goes.
    std::vector<int> map(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        int j = i;
        if (i == from) j = to;
        else if (from < to && i > from && i <= to) j = i - 1;
        else if (from > to && i >= to && i < from) j = i + 1;
        map[size_t(i)] = j;
    }
    auto moved = [&](int i) { return i >= 0 && i < n ? map[size_t(i)] : i; };
    if (std::any_of(m_blocks.begin(), m_blocks.end(), [&](const BlockDefinition& b) {
            return std::any_of(b.members.begin(), b.members.end(), [&](const BlockMember& m) { return moved(m.object.layer) != m.object.layer; });
        })) {
        auto table = m_blocks;
        for (BlockDefinition& b : table)
            for (BlockMember& m : b.members) m.object.layer = moved(m.object.layer);
        setBlocks(std::move(table));
    }
    const auto before = m_layers;
    const int was = m_currentLayer;
    for (Object& o : m_objects)
        if (moved(o.layer) != o.layer) {
            record(Change::Kind::Removed, o);
            o.layer = moved(o.layer);
            record(Change::Kind::Added, o);
        }
    std::vector<Layer> table(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        Layer l = before[size_t(i)];
        l.parent = moved(l.parent);
        table[size_t(map[size_t(i)])] = std::move(l);
    }
    m_layers = std::move(table);
    m_currentLayer = moved(m_currentLayer);
    if (m_dimensionLayer >= 0) m_dimensionLayer = moved(m_dimensionLayer);
    recordLayers(before, was);
    notify();
    return true;
}

bool Document::setLayerParent(int index, int parent, std::string* why)
{
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return false;
    };
    const int n = int(m_layers.size());
    if (index < 0 || index >= n || parent < -1 || parent >= n) return fail("No such layer.");
    for (int p = parent, guard = 0; p >= 0 && guard < 1000; p = m_layers[size_t(p)].parent, ++guard)
        if (p == index) return fail("A layer cannot go under itself or one of its own sublayers.");
    if (m_layers[size_t(index)].parent == parent) return true;
    const auto before = m_layers;
    m_layers[size_t(index)].parent = parent;
    // The current layer stays on: the layers it now sits in are turned on.
    for (int i = m_currentLayer, guard = 0; i >= 0 && i < n && guard < 1000; i = m_layers[size_t(i)].parent, ++guard)
        m_layers[size_t(i)].visible = true;
    for (const Object& o : m_objects)
        if (m_selected.count(o.id) && !isSelectable(o)) m_selected.erase(o.id);
    recordLayers(before, m_currentLayer);
    notify();
    return true;
}

bool Document::setObjectLayer(ObjectId id, int layer)
{
    auto it = locate(id);
    if (it == m_objects.end() || layer < 0 || layer >= int(m_layers.size()) || it->layer == layer) return false;
    record(Change::Kind::Removed, *it);
    it->layer = layer;
    record(Change::Kind::Added, *it);
    if (!isSelectable(*it)) m_selected.erase(id);
    notify();
    return true;
}

bool Document::layerShown(int index) const
{
    for (int i = index, guard = 0; i >= 0 && i < int(m_layers.size()) && guard < 1000; i = m_layers[size_t(i)].parent, ++guard)
        if (!m_layers[size_t(i)].visible) return false;
    return true;
}

bool Document::layerLocked(int index) const
{
    for (int i = index, guard = 0; i >= 0 && i < int(m_layers.size()) && guard < 1000; i = m_layers[size_t(i)].parent, ++guard)
        if (m_layers[size_t(i)].locked) return true;
    return false;
}

ON_Plane transformedFrame(const ON_Plane& frame, const ON_Xform& xf)
{
    ON_Plane out = frame;
    ON_3dPoint o = frame.origin;
    o.Transform(xf);
    ON_3dVector x = xf * frame.xaxis, y = xf * frame.yaxis;  // directions (no translation)
    if (!x.Unitize()) return frame;
    ON_3dVector z = ON_CrossProduct(x, y);
    if (!z.Unitize()) return frame;
    y = ON_CrossProduct(z, x);
    out.origin = o;
    out.xaxis = x;
    out.yaxis = y;
    out.zaxis = z;
    out.UpdateEquation();
    return out;
}

bool Document::anyBroken(const std::vector<ObjectId>& ids) const
{
    for (ObjectId id : ids)
        if (const Object* o = find(id); o && o->broken) return true;
    return false;
}

ObjectId Document::add(const ON_Geometry& geometry, int layer, const ON_Plane* frame, bool keepBroken)
{
    const bool valid = geometry.IsValid();
    if (!valid && !keepBroken) return 0;
    ON_Object* dup = geometry.Duplicate();
    auto* geo = ON_Geometry::Cast(dup);
    if (!geo) {
        delete dup;
        return 0;
    }
    Object obj;
    obj.id = m_nextId++;
    cageBeforeStore(*this, nullptr, *geo);  // docs/commands/cage_edit.md
    obj.geometry.reset(geo);
    obj.layer = (layer >= 0 && layer < int(m_layers.size())) ? layer : m_currentLayer;
    if (auto* a = ON_Annotation::Cast(geo); a && !m_replaying) {
        // docs/commands/annotation_styles.md: a new annotation in DNURBS's own style takes the current style (its own
        // settings kept), and goes on the dimension layer when one is set and no layer was asked for.
        if (a->DimensionStyleId() == defaultDimStyle().Id() && ON_UuidIsNotNil(m_currentDimStyle) && m_currentDimStyle != a->DimensionStyleId())
            a->SetDimensionStyleIdForExperts(m_currentDimStyle, true);
        if (layer < 0 && dimensionLayer() >= 0) obj.layer = dimensionLayer();
    }
    if (frame && frame->IsValid()) obj.frame = *frame;
    obj.broken = !valid;
    obj.uuid = ON_CreateId();
    // docs/commands/layouts_details.md: drawn on a page (not in one of its details), it goes on that page.
    if (!m_replaying && !m_activeDetail) obj.space = currentPage();
    if (auto* ref = ON_InstanceRef::Cast(geo)) ref->m_bbox = blockBox(*this, ref->m_instance_definition_uuid, ref->m_xform);
    m_objects.push_back(std::move(obj));
    record(Change::Kind::Added, m_objects.back());
    notify();
    return m_objects.back().id;
}

void Document::restore(const Object& object)
{
    if (!object.id || find(object.id)) return;
    m_objects.push_back(object);
    m_nextId = std::max(m_nextId, object.id + 1);
    for (const GroupRef& g : object.groups) m_groupSeq = std::max(m_groupSeq, g.id);
    record(Change::Kind::Added, object);
    forgetStaleHiddenPoints(object.id);
    notify();
}

Object Document::remove(ObjectId id)
{
    auto it = locate(id);
    if (it == m_objects.end()) return {};
    Object out = std::move(*it);
    std::move(std::next(it), m_objects.end(), it);  // those after it one place on, those before it stay (erase may move either)
    m_objects.pop_back();
    m_selected.erase(id);
    record(Change::Kind::Removed, out);
    notify();
    return out;
}

bool Document::replace(ObjectId id, const ON_Geometry& geometry, const ON_Xform* xf)
{
    auto it = locate(id);
    if (it == m_objects.end()) return false;
    const bool valid = geometry.IsValid();
    if (!valid && !it->broken) return false;
    auto* geo = ON_Geometry::Cast(geometry.Duplicate());
    if (!geo) return false;
    // Recorded as "removed the old object, added the new one with the same id", so undo and redo
    // need no special case.
    cageBeforeStore(*this, it->geometry.get(), *geo);  // docs/commands/cage_edit.md
    const std::shared_ptr<const ON_Geometry> before = it->geometry;
    if (!xf && it->geometry) genRecordAfterEdit(*it->geometry, *geo);  // docs/commands/membrane.md
    record(Change::Kind::Removed, *it);
    if (auto* ref = ON_InstanceRef::Cast(geo)) ref->m_bbox = blockBox(*this, ref->m_instance_definition_uuid, ref->m_xform);
    it->geometry.reset(geo);
    it->broken = !valid;
    if (xf) it->frame = transformedFrame(it->frame, *xf);
    if (xf) it->fileLook = movedLook(it->fileLook, *xf);  // its texture mappings go with it
    const std::shared_ptr<const ModifierStack> stackBefore = it->modifiers;  // card 62B: for the other reference copies
    if (it->modifiers) {  // card 62A: a transform takes the stack along; the base edited goes to the base; else baked
        it->modifiers = stackAfterReplace(*it->modifiers, *geo, xf, m_absTol);
        if (!it->modifiers) noteBakedByEdit(id);
        // Card BASE-A: a detail conformed to a guide, moved: put on the guide again where it is now.
        else if (xf && !it->modifiers->editingBase && stackFollowsGuide(*it->modifiers))
            if (StackResult r = evaluateStack(*it->modifiers, m_absTol, true); r.geometry) it->geometry = r.geometry;
    }
    if (xf) carrySubDShown(before, it->geometry, *xf);  // moved or turned: what shows it moves along
    record(Change::Kind::Added, *it);
    forgetStaleHiddenPoints(id);
    notify();
    cageAfterReplace(*this, id);  // a cage's captives follow it
    if (stackBefore) syncSharers(*this, id, stackBefore.get());  // card 62B: a shared base edited: every sharer follows
    if (const Object* f = find(id); f && f->geometry && isField(*f->geometry)) fieldAfterReplace(*this, id);  // card 62D: the modifier layers a field masks follow it
    clonerAfterReplace(*this, id);  // card 62E: a cloner moved is laid out again; the cloners using this object follow it
    cutterAfterReplace(*this, id, xf);  // card DCUT: the Boolean layers using this cutter follow it
    sdfRegionAfterReplace(*this, id);   // card 54B: the SdfRegion layers using this SDF object follow it
    conformAfterReplace(*this, id);     // card BASE-A: the Conform layers using this guide follow it
    return true;
}

const Object* Document::findUuid(const ON_UUID& uuid) const
{
    if (ON_UuidIsNil(uuid)) return nullptr;
    for (const Object& o : m_objects)
        if (o.uuid == uuid) return &o;
    return nullptr;
}

void Document::setObjectUuid(ObjectId id, const ON_UUID& uuid)
{
    if (ON_UuidIsNil(uuid) || findUuid(uuid)) return;  // two objects never share one
    for (Object& o : m_objects)
        if (o.id == id) o.uuid = uuid;
}

Objects::const_iterator Document::locate(ObjectId id) const
{
    auto it = std::lower_bound(m_objects.begin(), m_objects.end(), id, [](const Object& o, ObjectId v) { return o.id < v; });
    if (it != m_objects.end() && it->id == id) return it;
    return std::find_if(m_objects.begin(), m_objects.end(), [id](const Object& o) { return o.id == id; });
}

Objects::iterator Document::locate(ObjectId id)
{
    const auto it = std::as_const(*this).locate(id);
    return m_objects.begin() + (it - m_objects.cbegin());
}

const Object* Document::find(ObjectId id) const
{
    auto it = locate(id);
    return it == m_objects.end() ? nullptr : &*it;
}

void Document::reset(std::vector<Layer> layers, int currentLayer)
{
    m_layers = std::move(layers);
    if (m_layers.empty()) m_layers.push_back({"Default", ON_Color(0, 0, 0)});
    m_currentLayer = std::clamp(currentLayer, 0, int(m_layers.size()) - 1);
    m_objects.clear();
    m_selected.clear();
    m_hiddenPoints.clear();
    m_namedViews.clear();
    m_isolateLocked.clear();
    m_hideSets.clear();  // card B-A: Hide A / Show A ...
    m_layerStates.clear();
    m_balloonLab.clear();  // BalloonLab's balloons (docs/commands/balloon.md)
    m_balloonLabSession.reset();
    m_balloonLabReturned = false;
    m_labHidden.clear();
    m_fileAssets.reset();  // core/FileLook.h
    m_nodeGraph.clear();  // batch 21, nodes card
    m_guides.clear();  // batch 19, curve_guides_uv card
    m_callouts = CalloutSet();  // card 39I
    ++m_calloutsVersion;
    m_named = NamedItems();  // card panels_named
    m_currentDimStyle = defaultDimStyle().Id();  // docs/commands/annotation_styles.md
    m_dimensionLayer = -1;
    m_blocks.clear();
    m_blockEdit.reset();
    m_pages.clear();  // docs/commands/layouts_details.md
    m_currentPage = ON_nil_uuid;
    m_activeDetail = 0;
    m_detailReveal = false;
    m_frameCheckpoints.clear();  // card 39X4: a file read brings its own
    ++m_blocksVersion;
    clearUndo();  // a different model: the old history no longer applies
    bumpRevision("a new or opened file");  // card 60C
    markOutsideState();  // card 77K (a file read marks again once it has read its texts)
    notify();
}

bool Document::isVisible(const Object& o) const
{
    if (!inSpace(o)) return false;  // another page, or hidden in this detail (docs/commands/layouts_details.md)
    if (m_layerOverride && (m_layerOverride->hide.count(o.layer) || m_layerOverride->hideObjects.count(o.id))) return false;  // card 51C
    if (!(m_layerOverride && m_layerOverride->show.count(o.layer)) && !layerShown(o.layer)) return false;
    if (m_blockEdit && o.id == m_blockEdit->instance) return false;  // its objects are shown, being edited, instead
    if (m_stepHidden.count(o.id)) return false;  // batch 23, bricks card: BricksSteps' layers above
    if (m_labHidden.count(o.id)) return false;   // BalloonLab draws it, being edited, instead
    return !o.hidden || m_reveal == Reveal::Hidden;
}

const ON_DimStyle& Document::dimStyle(const ON_UUID& id) const
{
    for (const auto& s : m_dimStyles)
        if (s && s->Id() == id) return *s;
    return defaultDimStyle();
}

void Document::changeUnits(ON::LengthUnitSystem u, double absoluteTolerance)
{
    if (m_recording && !m_replaying) {
        Change c{Change::Kind::Units};
        c.unitsBefore = m_units, c.unitsAfter = u;
        c.tolBefore = m_absTol, c.tolAfter = absoluteTolerance;
        m_current.changes.push_back(std::move(c));
    }
    m_units = u;
    m_absTol = absoluteTolerance;
    notify();
}

void Document::changeDimStyles(std::vector<std::shared_ptr<const ON_DimStyle>> list)
{
    if (m_recording && !m_replaying) {
        Change c{Change::Kind::DimStyles};
        c.stylesBefore = m_dimStyles;
        c.stylesAfter = list;
        m_current.changes.push_back(std::move(c));
    }
    m_dimStyles = std::move(list);
    notify();
}

void Document::setCurrentDimStyle(const ON_UUID& id)
{
    m_currentDimStyle = id;
    notify();
}

const ON_DimStyle& Document::effectiveDimStyle(const ON_Annotation& a) const
{
    for (const auto& s : m_dimStyles)
        if (s && s->Id() == a.DimensionStyleId()) return a.DimensionStyle(*s);  // only with its own parent: another would drop the overrides
    // One of openNURBS's built-in styles (a file may use Rhino's "Default" without writing it out).
    if (a.DimensionStyleId() != defaultDimStyle().Id()) {
        const ON_DimStyle& system = ON_DimStyle::SystemDimstyleFromId(a.DimensionStyleId());
        if (system.Id() == a.DimensionStyleId() && ON_UuidIsNotNil(system.Id())) return a.DimensionStyle(system);
    }
    return a.HasDimensionStyleOverrides() ? a.DimensionStyle(defaultDimStyle()) : defaultDimStyle();
}

void Document::saveCPlane(const std::string& name, const ON_Plane& plane)
{
    for (auto& [n, p] : m_namedCPlanes)
        if (n == name) {
            p = plane;
            return;
        }
    m_namedCPlanes.emplace_back(name, plane);
}

void Document::setNamedViews(std::vector<NamedView> list)
{
    if (m_recording && !m_replaying) {
        Change c{Change::Kind::NamedViews, {}, {}, {}, 0, 0, m_namedViews, list};
        m_current.changes.push_back(std::move(c));
    }
    m_namedViews = std::move(list);
    notify();
}

// Card 39I (docs/commands/callout.md).
void Document::setCallouts(CalloutSet s)
{
    if (m_recording && !m_replaying) {
        Change c{Change::Kind::Callouts};
        c.calloutsBefore = std::make_shared<const CalloutSet>(m_callouts);
        c.calloutsAfter = std::make_shared<const CalloutSet>(s);
        m_current.changes.push_back(std::move(c));
    }
    m_callouts = std::move(s);
    ++m_calloutsVersion;
    notify();
}

// 修正 2026-12-29 (docs/commands/balloon.md).
void Document::convertBalloonLab(std::string was)
{
    if (m_recording && !m_replaying && !was.empty()) {
        Change c{Change::Kind::BalloonLab};
        c.textBefore = std::make_shared<const std::string>(std::move(was));
        m_current.changes.push_back(std::move(c));
    }
    m_balloonLab.clear();
    notify();
}

bool Document::redoConvertsBalloonLab() const
{
    if (m_redo.empty()) return false;
    const auto& changes = m_redo.back().changes;
    return std::any_of(changes.begin(), changes.end(), [](const Change& c) { return c.kind == Change::Kind::BalloonLab; }) && !redoLabChanged();
}

bool Document::redoLabChanged() const
{
    if (m_redo.empty()) return false;
    for (const Change& c : m_redo.back().changes)
        if (c.kind == Change::Kind::BalloonLab && *c.textBefore != m_balloonLab) return true;
    return false;
}

void Document::changeCallouts(CalloutSet s, const std::string& step)
{
    if (m_recording) {
        setCallouts(std::move(s));
        return;
    }
    beginUndo(step);
    setCallouts(std::move(s));
    endUndo();
}

void Document::changeDocumentText(const std::string& key, const std::string& value, const std::string& step)
{
    bool found = false;
    std::string was = documentTextValue(*this, key, &found);
    if (!found) was.clear();
    if (was == value) return;
    const bool own = !m_recording;
    if (own) beginUndo(step);
    if (!m_replaying) {
        Change c{Change::Kind::DocText};
        c.textKey = key;
        c.textBefore = std::make_shared<const std::string>(std::move(was));
        c.textAfter = std::make_shared<const std::string>(value);
        m_current.changes.push_back(std::move(c));
    }
    setDocumentText(*this, key, value);
    notify();
    if (own) endUndo();
}

// Card 39X4 (batch39_plan.md): the storyboard's checkpoints, part of the open undo step.
void Document::setFrameCheckpoints(FrameCheckpoints c)
{
    if (m_recording && !m_replaying) {
        Change ch{Change::Kind::Checkpoints};
        ch.checkpointsBefore = std::make_shared<const FrameCheckpoints>(m_frameCheckpoints);
        ch.checkpointsAfter = std::make_shared<const FrameCheckpoints>(c);
        m_current.changes.push_back(std::move(ch));
    }
    m_frameCheckpoints = std::move(c);
}

void Document::changeLayerTable(std::vector<Layer> layers, int currentLayer)
{
    if (layers.empty()) return;
    const auto before = m_layers;
    const int was = m_currentLayer;
    m_layers = std::move(layers);
    m_currentLayer = std::clamp(currentLayer, 0, int(m_layers.size()) - 1);
    recordLayers(before, was);
    notify();
}

const BlockDefinition* Document::block(const ON_UUID& id) const
{
    for (const BlockDefinition& b : m_blocks)
        if (b.id == id) return &b;
    return nullptr;
}

const BlockDefinition* Document::blockNamed(const std::string& name) const
{
    const ON_wString want(name.c_str());
    for (const BlockDefinition& b : m_blocks)
        if (ON_wString::EqualOrdinal(ON_wString(b.name.c_str()), want, true)) return &b;
    return nullptr;
}

void Document::setBlocks(std::vector<BlockDefinition> table)
{
    if (m_recording && !m_replaying) {
        Change c{Change::Kind::Blocks, {}};
        c.blocksBefore = std::make_shared<const std::vector<BlockDefinition>>(m_blocks);
        c.blocksAfter = std::make_shared<const std::vector<BlockDefinition>>(table);
        m_current.changes.push_back(std::move(c));
    }
    m_blocks = std::move(table);
    blocksChanged();
}

void Document::setBlock(const BlockDefinition& def)
{
    // Card PERF-DWG: a new block nothing uses yet (a drawing's blocks read one by one): added without working out every
    // instance's box again (no instance or block can show it yet).
    const bool isNew = std::none_of(m_blocks.begin(), m_blocks.end(), [&](const BlockDefinition& b) { return b.id == def.id; });
    const auto uses = [&](const Object& o) {
        const auto* ref = ON_InstanceRef::Cast(o.geometry.get());
        return ref && ref->m_instance_definition_uuid == def.id;
    };
    if (isNew && std::none_of(m_objects.begin(), m_objects.end(), uses) &&
        std::none_of(m_blocks.begin(), m_blocks.end(), [&](const BlockDefinition& b) {
            return std::any_of(b.members.begin(), b.members.end(), [&](const BlockMember& m) { return uses(m.object); });
        })) {
        if (m_recording && !m_replaying) {
            Change c{Change::Kind::Blocks, {}};
            c.blocksBefore = std::make_shared<const std::vector<BlockDefinition>>(m_blocks);
            auto after = m_blocks;
            after.push_back(def);
            c.blocksAfter = std::make_shared<const std::vector<BlockDefinition>>(std::move(after));
            m_current.changes.push_back(std::move(c));
        }
        m_blocks.push_back(def);
        ++m_blocksVersion;
        notify();
        return;
    }
    auto table = m_blocks;
    auto it = std::find_if(table.begin(), table.end(), [&](const BlockDefinition& b) { return b.id == def.id; });
    if (it != table.end()) *it = def;
    else table.push_back(def);
    setBlocks(std::move(table));
}

void Document::blocksChanged()
{
    ++m_blocksVersion;
    // An instance's box follows its definition (the box is a cache in the geometry, not part of what it is).
    for (Object& o : m_objects)
        if (const auto* ref = ON_InstanceRef::Cast(o.geometry.get()))
            const_cast<ON_InstanceRef*>(ref)->m_bbox = blockBox(*this, ref->m_instance_definition_uuid, ref->m_xform);
    notify();
}

namespace {
// Card 60C: how many objects an undo step touched (each id once).
template <class Change>
int stepObjects(const std::vector<Change>& changes)
{
    std::set<ObjectId> ids;
    for (const auto& c : changes) ids.insert(c.object.id);
    return int(ids.size());
}
}  // namespace

void Document::mergeUndoSince(size_t mark, const std::string& name)
{
    mark = mark > m_undoDropped ? mark - m_undoDropped : 0;  // card UNDO1: marks count the dropped steps too
    if (m_recording || m_undo.size() <= mark) return;
    UndoStep merged{name, {}};
    for (size_t i = mark; i < m_undo.size(); ++i)
        for (Change& c : m_undo[i].changes) merged.changes.push_back(std::move(c));
    m_undo.resize(mark);
    if (!merged.changes.empty()) {
        merged.bytes = stepOwnBytes(merged);
        m_undo.push_back(std::move(merged));
    }
    m_redo.clear();
}

void Document::rollbackUndoSince(size_t mark)
{
    if (m_recording) return;
    mark = mark > m_undoDropped ? mark - m_undoDropped : 0;  // card UNDO1
    int objects = 0;
    const bool any = m_undo.size() > mark;
    while (m_undo.size() > mark) {
        UndoStep step = std::move(m_undo.back());
        m_undo.pop_back();
        objects += stepObjects(step.changes);
        revert(step);
    }
    if (any) bumpRevision("steps taken back", objects);  // card 60C
    m_redo.clear();
    m_lastResult.clear();
}

void Document::bumpRevision(const std::string& what, int objects)
{
    m_revisions.bump(what, objects, m_changeByAi && m_changeByAi());
}

// Card 77K: the state kept outside the undo history, one fingerprint a part.
std::array<std::uint64_t, 6> Document::outsideState() const
{
    auto h = [](const std::string& s) { return std::uint64_t(std::hash<std::string>{}(s)) ^ (std::uint64_t(s.size()) << 1); };
    std::array<std::uint64_t, 6> out{};
    out[0] = h(m_balloonLab);
    std::string g;
    for (const ON_Line& l : m_guides)
        for (const ON_3dPoint& p : {l.from, l.to}) g += std::to_string(p.x) + "," + std::to_string(p.y) + "," + std::to_string(p.z) + ";";
    out[1] = h(g);
    out[2] = h(nodeGraph());
    std::string n = encodeNamedSelections(m_named.selections) + "\x1f" + encodeNamedPositions(m_named.positions) + "\x1f" +
                    encodeSnapshots(m_named.snapshots) + "\x1f" + m_named.notes.text + (m_named.notes.showOnOpen ? "1" : "0") + "\x1f" +
                    std::to_string(m_named.linetypeScale);
    out[3] = h(n);  // (document texts are undo steps of their own: changeDocumentText)
    std::string ls;
    for (const LayerState& st : m_layerStates) {
        ls += st.name + "\x1f";
        for (const auto& e : st.layers) ls += e.layer + (e.visible ? "1" : "0") + (e.locked ? "1" : "0") + ";";
    }
    out[4] = h(ls);
    std::string hs;
    for (const auto& [k, ids] : m_hideSets) {
        hs += k + ":";
        for (ObjectId id : ids) hs += std::to_string(id) + ",";
    }
    out[5] = h(hs);
    return out;
}

void Document::markOutsideState() { m_outsideMark = outsideState(); }

bool Document::noteOutsideChanges()
{
    if (m_recording) return false;  // within a step: looked at after it
    const auto now = outsideState();
    if (m_outsideMark == std::array<std::uint64_t, 6>{}) {  // never marked (a new document): taken as it is
        m_outsideMark = now;
        return false;
    }
    if (now == m_outsideMark) return false;
    static const char* const kParts[6] = {"BalloonLab", "guides", "node graph", "named items", "layer states", "hide sets"};
    std::string what;
    for (int i = 0; i < 6; ++i)
        if (now[size_t(i)] != m_outsideMark[size_t(i)]) what += (what.empty() ? "" : ", ") + std::string(kParts[i]);
    m_outsideMark = now;
    bumpRevision(what);
    return true;
}

void Document::restoreFrom(const Document& copy)
{
    if (&copy == this) return;
    // Card 60C: the revision goes back with the content; the log and the highest number so far are kept from now.
    RevisionLog revisions = std::move(m_revisions);
    std::function<bool()> byAi = std::move(m_changeByAi);
    // Kept from now: who is told of changes, and the counters that only go up (the command runner compares change
    // counts; the viewports cache instances' boxes by the blocks' version).
    std::function<void()> changed = std::move(m_changed);
    const unsigned long count = m_changeCount;
    const unsigned blocks = std::max(m_blocksVersion, copy.m_blocksVersion);
    const int hold = m_notifyHold;
    *this = copy;
    m_changed = std::move(changed);
    m_changeCount = count;
    m_blocksVersion = blocks + 1;
    m_notifyHold = hold;
    m_notifyMissed = false;
    m_changeByAi = std::move(byAi);
    revisions.restore(copy.m_revisions.current());
    m_revisions = std::move(revisions);
    markOutsideState();  // card 77K: put back with the content, no change of its own
    notify();
}

void Document::adoptFrom(Document&& other)
{
    if (&other == this) return;
    RevisionLog revisions = std::move(m_revisions);
    std::function<bool()> byAi = std::move(m_changeByAi);
    std::function<void()> changed = std::move(m_changed);
    const unsigned long count = m_changeCount;
    const unsigned blocks = std::max(m_blocksVersion, other.m_blocksVersion);
    const int hold = m_notifyHold;
    std::vector<ON_UUID> viewports = std::move(m_viewportIds);
    *this = std::move(other);
    m_changed = std::move(changed);
    m_changeCount = count;
    m_blocksVersion = blocks + 1;
    m_notifyHold = hold;
    m_notifyMissed = false;
    m_changeByAi = std::move(byAi);
    m_revisions = std::move(revisions);
    if (!viewports.empty()) m_viewportIds = std::move(viewports);
    m_recording = false;
    m_replaying = false;
    m_current = UndoStep{};
    m_selected.clear();
    m_order.clear();
    clearUndo();
    bumpRevision("a new or opened file");
    markOutsideState();  // card 77K
    notify();
}

void Document::setLinetypes(std::vector<ON_Linetype> t)
{
    m_linetypes = std::move(t);
    for (size_t i = 0; i < m_linetypes.size(); ++i) m_linetypes[i].SetIndex(int(i));
}

void Document::changeLinetypes(std::vector<ON_Linetype> t)
{
    if (m_recording && !m_replaying) {
        Change c{Change::Kind::Linetypes};
        c.linetypesBefore = m_linetypes;
        setLinetypes(std::move(t));
        c.linetypesAfter = m_linetypes;
        m_current.changes.push_back(std::move(c));
    } else {
        setLinetypes(std::move(t));
    }
    notify();
}

int Document::linetypeIndex(const std::wstring& name)
{
    const ON_wString want(name.c_str());
    for (size_t i = 0; i < m_linetypes.size(); ++i)
        if (ON_wString::EqualOrdinal(m_linetypes[i].Name(), want, true)) return int(i);
    for (const ON_Linetype& l : standardLinetypes())
        if (ON_wString::EqualOrdinal(l.Name(), want, true)) {
            ON_Linetype c(l);
            c.SetIndex(int(m_linetypes.size()));
            m_linetypes.push_back(c);
            return c.Index();
        }
    return -1;
}

const ON_Linetype* Document::effectiveLinetype(const Object& o) const
{
    int i = o.linetype;
    if (i < 0 && o.layer >= 0 && o.layer < int(m_layers.size())) i = m_layers[size_t(o.layer)].linetype;
    if (i < 0 || i >= int(m_linetypes.size())) return nullptr;
    return &m_linetypes[size_t(i)];
}

bool Document::setObjectLinetype(ObjectId id, int linetype)
{
    auto it = locate(id);
    if (it == m_objects.end() || linetype < -1 || linetype >= int(m_linetypes.size()) || it->linetype == linetype) return false;
    record(Change::Kind::Removed, *it);
    it->linetype = linetype;
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

bool Document::setObjectName(ObjectId id, const std::string& name)
{
    auto it = locate(id);
    if (it == m_objects.end() || it->name == name) return false;
    record(Change::Kind::Removed, *it);
    it->name = name;
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

bool Document::setObjectColor(ObjectId id, const ON_Color& color)
{
    auto it = locate(id);
    if (it == m_objects.end() || it->color == color) return false;
    record(Change::Kind::Removed, *it);
    it->color = color;
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

// files_print card (docs/commands/files_print.md)
bool Document::setObjectPrintWidth(ObjectId id, double mm)
{
    auto it = locate(id);
    if (it == m_objects.end() || !std::isfinite(mm) || it->printWidth == mm) return false;
    record(Change::Kind::Removed, *it);
    it->printWidth = mm;
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

// Batch 20, render_leftovers card (docs/commands/render_leftovers.md)
bool Document::setObjectMeshPrecision(ObjectId id, const std::optional<DisplayPrecision>& p)
{
    auto it = locate(id);
    if (it == m_objects.end() || it->meshPrecision == p) return false;
    record(Change::Kind::Removed, *it);
    it->meshPrecision = p;
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

bool Document::setObjectPrintColor(ObjectId id, const ON_Color& color)
{
    auto it = locate(id);
    if (it == m_objects.end() || it->printColor == color) return false;
    record(Change::Kind::Removed, *it);
    it->printColor = color;
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

bool Document::setObjectDrawOrder(ObjectId id, int order)
{
    auto it = locate(id);
    if (it == m_objects.end() || it->drawOrder == order) return false;
    record(Change::Kind::Removed, *it);
    it->drawOrder = order;
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

bool Document::setObjectUserStrings(ObjectId id, std::vector<std::pair<std::string, std::string>> strings)
{
    auto it = locate(id);
    if (it == m_objects.end() || it->userStrings == strings) return false;
    record(Change::Kind::Removed, *it);
    it->userStrings = std::move(strings);
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

// ---- Batch 32C (docs/commands/ai_native_features.md): tags, face labels, where an object came from ---------------------

bool Document::setObjectTags(ObjectId id, std::vector<std::string> tags)
{
    auto it = locate(id);
    if (it == m_objects.end()) return false;
    tags = normalTags(tags);
    if (it->tags == tags) return false;
    record(Change::Kind::Removed, *it);
    it->tags = std::move(tags);
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

bool Document::setObjectPattern(ObjectId id, std::shared_ptr<const PatternPiece> piece)
{
    auto it = locate(id);
    if (it == m_objects.end()) return false;
    if (it->pattern == piece) return false;
    record(Change::Kind::Removed, *it);
    it->pattern = std::move(piece);
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

bool Document::setFaceLabels(ObjectId id, std::map<int, FaceLabel> labels)
{
    auto it = locate(id);
    if (it == m_objects.end()) return false;
    for (auto l = labels.begin(); l != labels.end();) {
        l->second.tags = normalTags(l->second.tags);
        l = l->first < 0 || (l->second.name.empty() && l->second.tags.empty()) ? labels.erase(l) : std::next(l);
    }
    if (it->faceLabels == labels) return false;
    record(Change::Kind::Removed, *it);
    it->faceLabels = std::move(labels);
    if (m_recording) m_labelsGiven[id] = it->geometry;  // card 36B: not followed again from the step's first geometry
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

bool Document::setObjectMadeBy(ObjectId id, std::shared_ptr<const MadeBy> madeBy)
{
    auto it = locate(id);
    if (it == m_objects.end()) return false;
    if (m_recording) m_madeByGiven.insert(id);
    if (it->madeBy == madeBy) return false;
    record(Change::Kind::Removed, *it);
    it->madeBy = std::move(madeBy);
    record(Change::Kind::Added, *it);
    return true;
}

bool Document::setObjectModifiers(ObjectId id, std::shared_ptr<const ModifierStack> stack, std::shared_ptr<const ON_Geometry> geometry)
{
    auto it = locate(id);
    if (it == m_objects.end()) return false;
    if (geometry && !geometry->IsValid()) return false;
    if (it->modifiers == stack && (!geometry || geometry == it->geometry)) return false;
    record(Change::Kind::Removed, *it);
    it->modifiers = std::move(stack);
    const bool reshaped = geometry != nullptr;
    if (geometry) it->geometry = std::move(geometry);
    record(Change::Kind::Added, *it);
    forgetStaleHiddenPoints(id);
    notify();
    if (reshaped) clonerAfterReplace(*this, id);  // card 62E: a source with a stack (a 62B reference copy too) changed: its cloners follow
    if (reshaped) conformAfterReplace(*this, id);  // card BASE-A: a guide with a stack changed: its details follow
    return true;
}

bool Document::setObjectPartNames(ObjectId id, std::shared_ptr<const PartNames> names)
{
    auto it = locate(id);
    if (it == m_objects.end()) return false;
    if (m_recording) m_namesGiven.insert(id);
    if (it->partNames == names) return false;
    record(Change::Kind::Removed, *it);
    it->partNames = std::move(names);
    record(Change::Kind::Added, *it);
    return true;
}

void Document::notePartHint(ObjectId id, const PartHint& hint)
{
    PartHint& h = m_partHints[id];
    for (const auto& [f, x] : hint.moved) h.moved[f] = x;
    for (const auto& [f, d] : hint.offset) h.offset[f] = d;
    if (hint.shell != 0) h.shell = hint.shell;
}

// Card 60A (core/PartNames.h): the faces of what the step made or changed named, after what they came from (the object
// as it was, what the step used up, what it was given) and what the step said it did to them (m_partHints).
void Document::nameStepParts(const std::vector<ObjectId>& made, const std::vector<ObjectId>& changed, const std::vector<const Object*>& gone,
                             const std::vector<ObjectId>& picked, const std::function<void(ObjectId, const std::function<void(Object&)>&)>& stamp)
{
    NameStep step;
    step.command = stepCommandWord(m_current.name);
    step.revision = m_revisions.next();
    std::vector<NameSource> used;  // what the step used up (solids only)
    auto sourceOf = [&](const Object& o, bool same) {
        NameSource s;
        s.id = o.id;
        s.geometry = o.geometry;
        s.names = o.partNames;
        s.madeBy = o.madeBy ? stepCommandWord(o.madeBy->command) : std::string();
        if (const auto h = m_partHints.find(o.id); h != m_partHints.end()) s.hint = h->second;
        s.sameObject = same;
        s.areas = std::make_shared<std::map<int, double>>();  // card 77N
        return s;
    };
    auto isSolidish = [](const ON_Geometry* g) { return g && (ON_Brep::Cast(g) || ON_Extrusion::Cast(g) || ON_Surface::Cast(g)); };
    for (const Object* g : gone)
        if (isSolidish(g->geometry.get())) used.push_back(sourceOf(*g, false));
    std::vector<NameSource> pickedSolids;
    for (ObjectId id : picked) {
        if (std::find(made.begin(), made.end(), id) != made.end()) continue;
        const Object* o = find(id);
        if (!o) continue;
        if (ON_Curve::Cast(o->geometry.get())) step.curves.emplace_back(o->id, o->geometry);
        else if (isSolidish(o->geometry.get()) && std::find(changed.begin(), changed.end(), id) == changed.end()) pickedSolids.push_back(sourceOf(*o, false));
    }
    // Card 74F: a step that replaces a whole building (ArchStyle, apply_move, intent op=design: 129 pieces made, 129
    // used up on a 24-storey tower) matched every new piece against every old piece's faces: over 60 s naming. With
    // many sources, a piece is matched only against those near it (bounding boxes touching) or moved by a hint; a
    // face can only take the name of a face where it lies.
    std::vector<ON_BoundingBox> usedBoxes;
    const bool many = used.size() > 8;
    if (many)
        for (const NameSource& s : used) usedBoxes.push_back(s.geometry ? s.geometry->BoundingBox() : ON_BoundingBox());
    auto nearOnes = [&](const Object& o) {
        if (!many) return used;
        ON_BoundingBox box = o.geometry->BoundingBox();
        const double pad = m_absTol * 10 + (box.IsValid() ? 1e-3 * box.Diagonal().Length() : 0);
        box.m_min -= ON_3dVector(pad, pad, pad), box.m_max += ON_3dVector(pad, pad, pad);
        std::vector<NameSource> near;
        for (size_t i = 0; i < used.size(); ++i) {
            const PartHint& h = used[i].hint;
            const bool hinted = !h.moved.empty() || !h.offset.empty() || h.shell != 0;
            ON_BoundingBox both;
            if (hinted || !usedBoxes[i].IsValid() || !box.IsValid() || both.Intersection(box, usedBoxes[i])) near.push_back(used[i]);
        }
        return near;
    };
    for (ObjectId id : made) {
        if (m_namesGiven.count(id)) continue;
        const Object* o = find(id);
        if (!o || !isSolidish(o->geometry.get())) continue;
        std::vector<NameSource> sources = nearOnes(*o);
        if (used.empty()) sources = pickedSolids;
        auto names = nameParts(*o->geometry, step, sources, m_absTol);
        stamp(id, [&](Object& x) { x.partNames = names; });
    }
    for (ObjectId id : changed) {
        if (m_namesGiven.count(id)) continue;
        const Object* o = find(id);
        if (!o || !isSolidish(o->geometry.get())) continue;
        const Object* before = nullptr;
        for (const Change& c : m_current.changes)
            if (c.object.id == id && c.kind == Change::Kind::Removed) {
                before = &c.object;
                break;
            }
        std::vector<NameSource> sources;
        if (before) sources.push_back(sourceOf(*before, true));
        for (const NameSource& s : nearOnes(*o)) sources.push_back(s);
        auto names = nameParts(*o->geometry, step, sources, m_absTol);
        stamp(id, [&](Object& x) { x.partNames = names; });
    }
}

// At the end of a step: each object it made gets its MadeBy (the step's command, what was typed and picked, the objects
// it came from); each object it changed gets the step's name added to its changedBy, and its face labels followed when
// its faces changed. Written into the object and into the step's record of it (so redo brings it back the same).
void Document::stampStep(size_t fromChange)
{
    const StepDetails details = std::move(m_stepDetails);
    m_stepDetails = {};
    if (m_current.changes.size() <= fromChange || m_replaying) return;
    std::map<ObjectId, size_t> first, lastAdded;
    std::vector<ObjectId> order;
    for (size_t i = fromChange; i < m_current.changes.size(); ++i) {
        const Change& c = m_current.changes[i];
        if (c.kind != Change::Kind::Added && c.kind != Change::Kind::Removed) continue;
        if (first.emplace(c.object.id, i).second) order.push_back(c.object.id);
        if (c.kind == Change::Kind::Added) lastAdded[c.object.id] = i;
    }
    std::vector<ObjectId> made, changed;
    std::vector<const Object*> gone;  // as they were before the step
    for (ObjectId id : order) {
        const Change& c0 = m_current.changes[first[id]];
        const Object* now = find(id);
        if (c0.kind == Change::Kind::Added) {
            if (now) made.push_back(id);
        } else if (!now) {
            gone.push_back(&c0.object);
        } else if (now->geometry != c0.object.geometry) {
            changed.push_back(id);
        }
    }
    // Card 39L (core/PartStructure.h): an object's part goes to what the step made from it (a boolean's result,
    // DeleteInput's extrusion); used up with nothing made from it, its part has lost it, and that is said.
    std::vector<std::string> goneParts;
    for (const Object* g : gone)
        for (const std::string& p : partsOfObject(*g))
            if (std::find(goneParts.begin(), goneParts.end(), p) == goneParts.end()) goneParts.push_back(p);
    if (!goneParts.empty() && made.empty())
        for (const Object* g : gone)
            for (const std::string& p : partsOfObject(*g)) noteLostFaceName(*this, g->id, "part '" + p + "'", m_current.name.empty() ? "?" : m_current.name);
    if (made.empty() && changed.empty()) {
        m_partHints.clear();
        m_namesGiven.clear();
        return;
    }
    const std::string name = m_current.name.empty() ? std::string("?") : m_current.name;
    auto stamp = [&](ObjectId id, const std::function<void(Object&)>& f) {
        auto it = locate(id);
        if (it == m_objects.end()) return;
        f(*it);
        if (auto a = lastAdded.find(id); a != lastAdded.end()) m_current.changes[a->second].object = *it;
    };
    nameStepParts(made, changed, gone, details.picked, stamp);  // card 60A
    m_partHints.clear();
    m_namesGiven.clear();
    if (!made.empty()) {
        auto m = std::make_shared<MadeBy>();
        m->command = name;
        m->input = details.input;
        m->options = details.options;
        std::set<ObjectId> seen(made.begin(), made.end());
        auto from = [&](const Object& o) {
            if (!seen.insert(o.id).second || ON_UuidIsNil(o.uuid)) return;
            m->from.push_back(o.uuid);
            m->fromCommand.push_back(o.madeBy ? o.madeBy->command : std::string());
        };
        for (ObjectId id : details.picked) {
            if (const Object* o = find(id)) from(*o);
            else
                for (const Object* g : gone)
                    if (g->id == id) from(*g);
        }
        for (const Object* g : gone) from(*g);  // what the command used up (BooleanUnion's inputs ...)
        std::shared_ptr<const MadeBy> shared = m;
        for (ObjectId id : made)
            if (!m_madeByGiven.count(id)) stamp(id, [&](Object& o) { o.madeBy = shared; });
        if (!goneParts.empty())  // card 39L
            for (ObjectId id : made)
                stamp(id, [&](Object& o) {
                    if (partsOfObject(o).empty()) o.userStrings = withObjectParts(o.userStrings, goneParts);
                });
        // Card 39J3: the face names of what the step used up go to the faces of what it made on the same surfaces (a
        // boolean's result keeps the named top of the solid it was made from); one found nowhere is lost, and said.
        for (const Object* g : gone) {
            if (g->faceLabels.empty() || !g->geometry) continue;
            std::map<int, FaceLabel> left = g->faceLabels;
            for (ObjectId id : made) {
                if (left.empty()) break;
                const Object* o = find(id);
                if (!o || !o->geometry || !o->faceLabels.empty() || m_labelsGiven.count(id)) continue;
                std::vector<std::string> missing;
                std::map<int, FaceLabel> got = followFaceLabels(*g->geometry, *o->geometry, left, m_absTol, &missing, false);
                if (got.empty()) continue;
                for (auto it = left.begin(); it != left.end();)
                    it = std::none_of(missing.begin(), missing.end(), [&](const std::string& w) { return w == faceLabelWords(it->first, it->second); })
                             ? left.erase(it)
                             : std::next(it);
                stamp(id, [&](Object& x) { x.faceLabels = std::move(got); });
            }
            for (const auto& [f, l] : left) noteLostFaceName(*this, g->id, faceLabelWords(f, l), name);
        }
    }
    for (ObjectId id : changed) {
        const Object& before = m_current.changes[first[id]].object;
        stamp(id, [&](Object& o) {
            auto m = std::make_shared<MadeBy>(o.madeBy ? *o.madeBy : MadeBy{});
            if (m->changedBy.empty() || m->changedBy.back() != name || !o.madeBy) m->changedBy.push_back(name);
            if (m->changedBy.size() > 8) m->changedBy.erase(m->changedBy.begin(), m->changedBy.end() - 8);
            o.madeBy = std::move(m);
            // Card 36B: labels set during the step are for the geometry they were set on.
            const auto given = m_labelsGiven.find(id);
            const ON_Geometry* from = given != m_labelsGiven.end() ? given->second.get() : before.geometry.get();
            if (!o.faceLabels.empty() && from && o.geometry && from != o.geometry.get()) {
                std::vector<std::string> missing;  // card 39J3: said, not silently dropped
                o.faceLabels = followFaceLabels(*from, *o.geometry, o.faceLabels, m_absTol, &missing);
                for (const std::string& w : missing) noteLostFaceName(*this, id, w, name);
            }
        });
    }
    m_madeByGiven.clear();
    m_labelsGiven.clear();
}

bool Document::setObjectHyperlink(ObjectId id, const std::string& url, const std::string& description)
{
    auto it = locate(id);
    const std::string tag = url.empty() ? std::string() : description;
    if (it == m_objects.end() || (it->url == url && it->urlTag == tag)) return false;
    record(Change::Kind::Removed, *it);
    it->url = url;
    it->urlTag = tag;
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

bool Document::setObjectFileLook(ObjectId id, const std::shared_ptr<const FileLook>& look, const ON_Xform* xf)
{
    auto it = locate(id);
    if (it == m_objects.end() || it->fileLook == look) return false;
    record(Change::Kind::Removed, *it);
    it->fileLook = xf ? movedLook(look, *xf) : look;
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

bool Document::setObjectDisplayMode(ObjectId id, const std::string& mode)
{
    auto it = locate(id);
    if (it == m_objects.end() || it->displayMode == mode) return false;
    record(Change::Kind::Removed, *it);
    it->displayMode = mode;
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

bool Document::anyObjectDisplayMode() const
{
    return std::any_of(m_objects.begin(), m_objects.end(), [](const Object& o) { return !o.displayMode.empty(); });
}

ON_Color Document::displayColor(const Object& o) const
{
    if (o.color != ON_Color::UnsetColor) return o.color;
    return o.layer >= 0 && o.layer < int(m_layers.size()) ? m_layers[size_t(o.layer)].color : ON_Color::Black;
}

void Document::setHatchPatterns(std::vector<ON_HatchPattern> p)
{
    m_hatchPatterns = std::move(p);
    for (size_t i = 0; i < m_hatchPatterns.size(); ++i) m_hatchPatterns[i].SetIndex(int(i));
}

const ON_HatchPattern& Document::hatchPattern(int index) const
{
    if (index >= 0 && index < int(m_hatchPatterns.size())) return m_hatchPatterns[size_t(index)];
    return ON_HatchPattern::Solid;
}

int Document::hatchPatternIndex(const std::wstring& name)
{
    const ON_wString want(name.c_str());
    for (size_t i = 0; i < m_hatchPatterns.size(); ++i)
        if (ON_wString::EqualOrdinal(m_hatchPatterns[i].Name(), want, true)) return int(i);
    for (const ON_HatchPattern& p : standardHatchPatterns())
        if (ON_wString::EqualOrdinal(p.Name(), want, true)) {
            ON_HatchPattern c(p);
            c.SetIndex(int(m_hatchPatterns.size()));
            m_hatchPatterns.push_back(c);
            return c.Index();
        }
    return -1;
}

bool canShow(const ON_Geometry& g)
{
    if (isClippingPlane(g) || isCage(g)) return true;  // docs/commands/clipping_planes.md, cage_edit.md
    if (ON_DetailView::Cast(&g)) return true;  // a page's detail, drawn as its rectangle (docs/commands/layouts_details.md)
    return ON_Curve::Cast(&g) || ON_Point::Cast(&g) || ON_PointCloud::Cast(&g) || ON_Brep::Cast(&g) || ON_Mesh::Cast(&g) ||
           isShownDimension(g) || ON_TextDot::Cast(&g) || ON_Hatch::Cast(&g) || ON_InstanceRef::Cast(&g) ||
           ON_SubD::Cast(&g);  // docs/commands/subd_basics.md
}

bool Document::isSelectable(const Object& o) const
{
    if (!o.geometry || !canShow(*o.geometry)) return false;
    if (!layerShown(o.layer) || layerLocked(o.layer)) return false;
    if (fadedForBlockEdit(o)) return false;  // BlockEdit: only the block's objects can be picked
    // docs/commands/layouts_details.md: only what is in the space worked in; ShowSelectedInDetail: only those hidden there.
    if (!inSpace(o)) return false;
    if (m_detailReveal && space().detail && !hiddenInDetail(o, space().detail)) return false;
    switch (m_reveal) {
    case Reveal::Hidden: return o.hidden;
    case Reveal::Locked: return o.locked && !o.hidden;
    case Reveal::None: break;
    }
    return !o.hidden && !o.locked;
}

void Document::setReveal(Reveal r)
{
    if (r == m_reveal) return;
    m_reveal = r;
    clearSelection();
    notify();
}

bool Document::setState(ObjectId id, bool hidden, bool locked)
{
    auto it = locate(id);
    if (it == m_objects.end()) return false;
    if (it->hidden == hidden && it->locked == locked) return true;
    // As with replace(): "removed the old object, added the changed one", so undo needs no special case.
    record(Change::Kind::Removed, *it);
    it->hidden = hidden;
    it->locked = locked;
    record(Change::Kind::Added, *it);
    if (hidden || locked) m_selected.erase(id);
    notify();
    return true;
}

bool Document::setReference(ObjectId id, bool on)
{
    auto it = locate(id);
    if (it == m_objects.end()) return false;
    if (it->reference == on && it->locked == on) return true;
    record(Change::Kind::Removed, *it);  // as setState
    it->reference = on;
    it->locked = on;
    record(Change::Kind::Added, *it);
    if (on) m_selected.erase(id);
    notify();
    return true;
}

bool Document::setGroups(ObjectId id, std::vector<GroupRef> groups)
{
    auto it = locate(id);
    if (it == m_objects.end()) return false;
    if (it->groups == groups) return true;
    record(Change::Kind::Removed, *it);  // as setState: the old object out, the changed one in
    it->groups = std::move(groups);
    for (const GroupRef& g : it->groups) m_groupSeq = std::max(m_groupSeq, g.id);
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

std::string Document::newGroupName() const
{
    std::set<std::string> used;
    for (const GroupRef& g : groups()) used.insert(g.name);
    for (int n = 1;; ++n) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "Group%02d", n);
        if (!used.count(buf)) return buf;
    }
}

std::vector<ObjectId> Document::groupMembers(int group) const
{
    std::vector<ObjectId> out;
    for (const Object& o : m_objects)
        if (std::any_of(o.groups.begin(), o.groups.end(), [group](const GroupRef& g) { return g.id == group; }))
            out.push_back(o.id);
    return out;
}

std::vector<GroupRef> Document::groups() const
{
    std::vector<GroupRef> out;
    std::set<int> seen;
    for (const Object& o : m_objects)
        for (const GroupRef& g : o.groups)
            if (seen.insert(g.id).second) out.push_back(g);
    return out;
}

std::vector<ObjectId> Document::withGroups(const std::vector<ObjectId>& ids) const
{
    std::vector<ObjectId> out;
    std::set<ObjectId> seen;
    auto put = [&](ObjectId id) {
        if (seen.insert(id).second) out.push_back(id);
    };
    for (ObjectId id : ids) {
        put(id);
        const Object* o = find(id);
        if (!o || o->groups.empty()) continue;
        for (ObjectId m : groupMembers(o->groups.back().id))
            if (const Object* mo = find(m); mo && isSelectable(*mo)) put(m);
    }
    return out;
}

void Document::copyGroups(const std::vector<std::pair<ObjectId, ObjectId>>& copies)
{
    std::map<int, GroupRef> fresh;  // original group -> the copies' group
    for (const auto& [orig, copy] : copies) {
        const Object* o = find(orig);
        if (!o || o->groups.empty() || !find(copy)) continue;
        std::vector<GroupRef> gs;
        for (const GroupRef& g : o->groups) {
            auto it = fresh.find(g.id);
            if (it == fresh.end()) {
                GroupRef n{newGroupId(), {}};
                it = fresh.emplace(g.id, n).first;
            }
            gs.push_back(it->second);
        }
        setGroups(copy, gs);
    }
    // Names after all are made, so each new group gets its own next free name.
    for (auto& [orig, g] : fresh) {
        g.name = newGroupName();
        for (ObjectId m : groupMembers(g.id)) {
            const Object* mo = find(m);
            std::vector<GroupRef> gs = mo->groups;
            for (GroupRef& r : gs)
                if (r.id == g.id) r.name = g.name;
            setGroups(m, gs);
        }
    }
}

void Document::dissolveLoneGroups()
{
    std::map<int, int> count;
    for (const Object& o : m_objects)
        for (const GroupRef& g : o.groups) ++count[g.id];
    for (const Object& o : Objects(m_objects)) {
        std::vector<GroupRef> gs;
        for (const GroupRef& g : o.groups)
            if (count[g.id] >= 2) gs.push_back(g);
        if (gs.size() != o.groups.size()) setGroups(o.id, gs);
    }
}

void Document::select(ObjectId id, bool on)
{
    ++m_selTouch;  // card 37B
    const Object* o = find(id);
    if (!o) return;
    const bool changed = on ? (isSelectable(*o) && m_selected.insert(id).second) : (m_selected.erase(id) != 0);
    if (changed && on) m_order[id] = {++m_orderSeq, ++m_orderBatch};
    if (changed) notify();
}

void Document::selectBatch(const std::vector<ObjectId>& ids)
{
    ++m_selTouch;  // card 37B
    bool changed = false;
    ++m_orderBatch;
    for (ObjectId id : ids)
        if (const Object* o = find(id); o && isSelectable(*o) && m_selected.insert(id).second) {
            m_order[id] = {++m_orderSeq, m_orderBatch};
            changed = true;
        }
    if (changed) notify();
}

std::vector<std::pair<ObjectId, long>> Document::selectionOrder() const
{
    ++m_selectionReads;  // batch 32C
    std::vector<std::pair<ObjectId, long>> out;
    for (ObjectId id : selectedIds()) {
        auto it = m_order.find(id);
        out.push_back({id, it == m_order.end() ? -1 : it->second.second});
    }
    std::stable_sort(out.begin(), out.end(), [this](const auto& a, const auto& b) {
        auto ia = m_order.find(a.first), ib = m_order.find(b.first);
        const long sa = ia == m_order.end() ? 0 : ia->second.first, sb = ib == m_order.end() ? 0 : ib->second.first;
        return sa < sb;
    });
    return out;
}

void Document::setSelection(const std::vector<ObjectId>& ids)
{
    ++m_selTouch;  // card 37B
    std::set<ObjectId> next;
    for (ObjectId id : ids)
        if (const Object* o = find(id); o && isSelectable(*o)) next.insert(id);
    if (next != m_selected) {
        if (!m_selected.empty()) m_prevSelection = selectedIds();
        ++m_orderBatch;
        for (ObjectId id : ids)  // newly selected ones are one batch, in the given order
            if (next.count(id) && !m_selected.count(id)) m_order[id] = {++m_orderSeq, m_orderBatch};
        m_selected = std::move(next);
        notify();
    }
}

void Document::setSketchParts(const std::vector<SketchPart>& parts)
{
    std::set<SketchPart> next(parts.begin(), parts.end());
    std::map<std::uint64_t, const ON_Geometry*> of;
    for (const SketchPart& p : next)
        if (const Object* o = find(p.id)) of[p.id] = o->geometry.get();
    if (next == m_sketchParts && of == m_sketchPartsOf) return;
    m_sketchParts = std::move(next);
    m_sketchPartsOf = std::move(of);
    notify();
}

std::vector<Document::SketchPart> Document::sketchParts() const
{
    std::vector<SketchPart> out;
    for (const SketchPart& p : m_sketchParts) {
        const Object* o = find(p.id);
        auto it = m_sketchPartsOf.find(p.id);
        if (o && it != m_sketchPartsOf.end() && it->second == o->geometry.get() && isVisible(*o)) out.push_back(p);
    }
    return out;
}

void Document::setEdgeParts(const std::vector<std::pair<ObjectId, int>>& edges)
{
    std::map<ObjectId, const ON_Geometry*> of;
    for (const auto& e : edges)
        if (const Object* o = find(e.first)) of[e.first] = o->geometry.get();
    if (edges == m_edgeParts && of == m_edgePartsOf) return;
    m_edgeParts = edges;
    m_edgePartsOf = std::move(of);
    notify();
}

std::vector<std::pair<ObjectId, int>> Document::edgeParts() const
{
    std::vector<std::pair<ObjectId, int>> out;
    for (const auto& e : m_edgeParts) {
        const Object* o = find(e.first);
        auto it = m_edgePartsOf.find(e.first);
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (b && it != m_edgePartsOf.end() && it->second == o->geometry.get() && isVisible(*o) && e.second >= 0 &&
            e.second < b->m_E.Count())
            out.push_back(e);
    }
    return out;
}

void Document::setFaceParts(const std::vector<std::pair<ObjectId, int>>& faces)
{
    std::map<ObjectId, const ON_Geometry*> of;
    for (const auto& f : faces)
        if (const Object* o = find(f.first)) of[f.first] = o->geometry.get();
    if (faces == m_faceParts && of == m_facePartsOf) return;
    m_faceParts = faces;
    m_facePartsOf = std::move(of);
    notify();
}

std::vector<std::pair<ObjectId, int>> Document::faceParts() const
{
    std::vector<std::pair<ObjectId, int>> out;
    for (const auto& f : m_faceParts) {
        const Object* o = find(f.first);
        auto it = m_facePartsOf.find(f.first);
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (b && it != m_facePartsOf.end() && it->second == o->geometry.get() && isVisible(*o) && f.second >= 0 &&
            f.second < b->m_F.Count())
            out.push_back(f);
    }
    return out;
}

void Document::setMeshFaceParts(const std::vector<std::pair<ObjectId, int>>& faces)
{
    std::map<ObjectId, const ON_Geometry*> of;
    for (const auto& f : faces)
        if (const Object* o = find(f.first)) of[f.first] = o->geometry.get();
    if (faces == m_meshFaceParts && of == m_meshFacePartsOf) return;
    m_meshFaceParts = faces;
    m_meshFacePartsOf = std::move(of);
    notify();
}

std::vector<std::pair<ObjectId, int>> Document::meshFaceParts() const
{
    std::vector<std::pair<ObjectId, int>> out;
    for (const auto& f : m_meshFaceParts) {
        const Object* o = find(f.first);
        auto it = m_meshFacePartsOf.find(f.first);
        const ON_Mesh* m = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
        if (m && it != m_meshFacePartsOf.end() && it->second == o->geometry.get() && isVisible(*o) && f.second >= 0 &&
            f.second < m->m_F.Count())
            out.push_back(f);
    }
    return out;
}

void Document::clearSelection()
{
    ++m_selTouch;  // card 37B
    if (!m_meshFaceParts.empty()) {  // batch 30C: a mesh's faces picked on their own go too
        m_meshFaceParts.clear();
        m_meshFacePartsOf.clear();
        if (m_selected.empty() && m_sketchParts.empty() && m_edgeParts.empty() && m_faceParts.empty()) notify();
    }
    if (!m_faceParts.empty()) {  // batch 25: faces picked on their own go too (docs/commands/direct_pick_drag.md)
        m_faceParts.clear();
        m_facePartsOf.clear();
        if (m_selected.empty() && m_sketchParts.empty() && m_edgeParts.empty()) notify();
    }
    if (!m_edgeParts.empty()) {  // batch 16: edges picked on their own go too (docs/commands/fillet_drag.md)
        m_edgeParts.clear();
        m_edgePartsOf.clear();
        if (m_selected.empty() && m_sketchParts.empty()) notify();
    }
    if (!m_sketchParts.empty()) {  // Sketch parts picked on their own go too (docs/commands/sketch_groups_paint.md)
        m_sketchParts.clear();
        m_sketchPartsOf.clear();
        if (m_selected.empty()) notify();
    }
    if (m_selected.empty()) return;
    m_prevSelection = selectedIds();
    m_selected.clear();
    notify();
}

std::vector<ObjectId> Document::selected() const
{
    ++m_selectionReads;  // batch 32C: a read from outside (a command taking the selection)
    return selectedIds();
}

std::vector<ObjectId> Document::selectedIds() const
{
    std::vector<ObjectId> out;
    for (const Object& o : m_objects)
        if (m_selected.count(o.id)) out.push_back(o.id);
    return out;
}

void Document::record(Change::Kind kind, const Object& o)
{
    if (m_recording && !m_replaying) m_current.changes.push_back({kind, o});
}

void Document::beginUndo(const std::string& name)
{
    if (m_undoHeld && m_recording) {  // batch 23, plugins card: joins the plugin's step
        ++m_heldDepth;
        return;
    }
    if (m_recording) endUndo();
    m_recording = true;
    m_current = {name, {}};
    m_stepDetails = {};  // batch 32C
    m_madeByGiven.clear();
    m_labelsGiven.clear();
    m_partHints.clear();  // card 60A
    m_namesGiven.clear();
}

void Document::endUndo()
{
    if (!m_recording) return;
    if (m_heldDepth > 0) {
        --m_heldDepth;
        return;
    }
    dissolveLoneGroups();  // a group needs two members: deleting or taking out the rest ends it
    // ---- construction history (docs/commands/history.md): the children of what changed in the step follow it, as part
    // of the same step; children changed on their own lose their history.
    {
        std::vector<HistoryStepChange> hist;
        std::set<ObjectId> seen;
        for (const Change& c : m_current.changes) {
            if ((c.kind != Change::Kind::Added && c.kind != Change::Kind::Removed) || !seen.insert(c.object.id).second) continue;
            if (c.kind != Change::Kind::Removed) continue;  // made in this step
            const Object* now = find(c.object.id);
            if (now && now->geometry == c.object.geometry) continue;  // only its attributes changed
            hist.push_back({c.object.id, c.object.uuid, c.object.geometry, now == nullptr});
        }
        historyStepEnd(*this, hist);  // also forgets what history itself changed in the step
    }
    // Card 77J (62C): the step's own changes are stamped (MadeBy, card 60A's face names) before the step-end hooks run, so a
    // constraint naming a face this step made or renamed sees it; what the hooks change is stamped after them.
    const StepDetails details = m_stepDetails;
    stampStep();  // batch 32C: where what the step made came from
    const size_t stamped = m_current.changes.size();
    if (!m_current.changes.empty()) runStepEndHooks(*this);  // card 35A: architecture objects follow, in this step
    if (m_current.changes.size() > stamped) {
        m_stepDetails = details;
        stampStep(stamped);
    }
    m_recording = false;
    if (m_current.changes.empty()) return;
    // What it made or changed (a change is recorded as the old object removed and the new one added under its id).
    std::vector<ObjectId> made;
    for (const Change& c : m_current.changes)
        if ((c.kind == Change::Kind::Added || c.kind == Change::Kind::Points) && find(c.object.id) && std::find(made.begin(), made.end(), c.object.id) == made.end())
            made.push_back(c.object.id);
    if (!made.empty()) m_lastResult = std::move(made), m_selTouchAtResult = m_selTouch;  // card 37B
    m_current.bytes = stepOwnBytes(m_current);
    // Card 60C; card 77K: who made it asked once, when it closes (the window answers by the request's source, a running
    // command keeping the source it started with), and kept with the step.
    m_current.byAi = m_changeByAi && m_changeByAi();
    m_revisions.bump(m_current.name, stepObjects(m_current.changes), m_current.byAi);
    m_undo.push_back(std::move(m_current));
    m_redo.clear();
    enforceUndoCap();  // card UNDO1
}

std::vector<std::pair<ObjectId, std::shared_ptr<const ON_Geometry>>> Document::openStepObjects() const
{
    std::vector<std::pair<ObjectId, std::shared_ptr<const ON_Geometry>>> out;
    if (!m_recording) return out;
    std::set<ObjectId> seen;
    for (const Change& c : m_current.changes) {
        if ((c.kind != Change::Kind::Added && c.kind != Change::Kind::Removed) || !seen.insert(c.object.id).second) continue;
        const Object* now = find(c.object.id);
        if (!now || !now->geometry) continue;
        if (c.kind == Change::Kind::Removed) {
            if (now->geometry == c.object.geometry) continue;  // only its attributes changed
            out.emplace_back(c.object.id, c.object.geometry);
        } else {
            out.emplace_back(c.object.id, nullptr);
        }
    }
    return out;
}

void Document::joinLastUndo(const std::string& name, const std::function<void()>& change)
{
    if (m_recording) {  // a step is open: the change belongs to it
        change();
        return;
    }
    if (m_undo.empty() || !m_redo.empty()) {
        beginUndo(name);
        change();
        endUndo();
        return;
    }
    m_recording = true;
    m_current = {name, {}};
    change();
    m_recording = false;
    UndoStep joined = std::move(m_current);
    m_current = {};
    for (Change& c : joined.changes) m_undo.back().changes.push_back(std::move(c));
    m_undo.back().bytes = stepOwnBytes(m_undo.back());
    enforceUndoCap();  // card UNDO1
}

void Document::cancelUndo()
{
    if (!m_recording) return;
    if (m_heldDepth > 0) {
        --m_heldDepth;
        return;
    }
    historyStepCancelled();  // docs/commands/history.md
    m_stepDetails = {};      // batch 32C
    m_madeByGiven.clear();
    m_labelsGiven.clear();
    m_partHints.clear();  // card 60A
    m_namesGiven.clear();
    m_recording = false;
    revert(m_current);
    m_current = {};
}

void Document::keepSelection(const std::set<ObjectId>& ids, const std::set<std::pair<ObjectId, int>>& points)
{
    bool changed = false;
    for (ObjectId id : ids)
        if (find(id) && m_selected.insert(id).second) changed = true;
    for (const auto& p : points)
        if (find(p.first) && m_pointsOn.count(p.first) && m_selectedPoints.insert(p).second) changed = true;
    if (changed) notify();
}

void Document::revert(const UndoStep& step)
{
    // Objects changed in place (removed and put back with the same id) stay selected.
    const auto selected = m_selected;
    const auto points = m_selectedPoints;
    m_replaying = true;
    for (auto it = step.changes.rbegin(); it != step.changes.rend(); ++it) {
        if (it->kind == Change::Kind::Layers) {
            m_layers = it->layersBefore;
            m_currentLayer = it->currentBefore;
            notify();
        } else if (it->kind == Change::Kind::NamedViews) {
            m_namedViews = it->viewsBefore;
            notify();
        } else if (it->kind == Change::Kind::DimStyles) {
            m_dimStyles = it->stylesBefore;
            notify();
        } else if (it->kind == Change::Kind::Linetypes) {
            m_linetypes = it->linetypesBefore;
            notify();
        } else if (it->kind == Change::Kind::Units) {
            m_units = it->unitsBefore;
            m_absTol = it->tolBefore;
            notify();
        } else if (it->kind == Change::Kind::Blocks) {
            m_blocks = *it->blocksBefore;
            blocksChanged();
        } else if (it->kind == Change::Kind::Settings) {  // card document_settings
            putSettings(*it->settingsBefore);
        } else if (it->kind == Change::Kind::Pages) {  // docs/commands/layouts_details.md
            m_pages = it->pagesBefore;
            notify();
        } else if (it->kind == Change::Kind::DocText) {  // card 39X3
            setDocumentText(*this, it->textKey, *it->textBefore);
            notify();
        } else if (it->kind == Change::Kind::Checkpoints) {  // card 39X4
            m_frameCheckpoints = *it->checkpointsBefore;
        } else if (it->kind == Change::Kind::Callouts) {  // card 39I
            m_callouts = *it->calloutsBefore;
            ++m_calloutsVersion;
            notify();
        } else if (it->kind == Change::Kind::BalloonLab) {
            m_balloonLab = m_balloonLab.empty() ? *it->textBefore : joinedDongBalloons(*it->textBefore, m_balloonLab);
            m_balloonLabReturned = true;
            notify();
        } else if (it->kind == Change::Kind::Points) {  // batch 18, sculpt card
            applyPoints(*it, false);
        } else if (it->kind == Change::Kind::Added) remove(it->object.id);
        else restore(it->object);
    }
    m_replaying = false;
    blocksChanged();  // instances put back after the table changed get their boxes
    keepSelection(selected, points);
}

void Document::reapply(const UndoStep& step)
{
    const auto selected = m_selected;
    const auto points = m_selectedPoints;
    m_replaying = true;
    for (const Change& c : step.changes) {
        if (c.kind == Change::Kind::Layers) {
            m_layers = c.layersAfter;
            m_currentLayer = c.currentAfter;
            notify();
        } else if (c.kind == Change::Kind::NamedViews) {
            m_namedViews = c.viewsAfter;
            notify();
        } else if (c.kind == Change::Kind::DimStyles) {
            m_dimStyles = c.stylesAfter;
            notify();
        } else if (c.kind == Change::Kind::Linetypes) {
            m_linetypes = c.linetypesAfter;
            notify();
        } else if (c.kind == Change::Kind::Units) {
            m_units = c.unitsAfter;
            m_absTol = c.tolAfter;
            notify();
        } else if (c.kind == Change::Kind::Blocks) {
            m_blocks = *c.blocksAfter;
            blocksChanged();
        } else if (c.kind == Change::Kind::Settings) {  // card document_settings
            putSettings(*c.settingsAfter);
        } else if (c.kind == Change::Kind::Pages) {  // docs/commands/layouts_details.md
            m_pages = c.pagesAfter;
            notify();
        } else if (c.kind == Change::Kind::DocText) {  // card 39X3
            setDocumentText(*this, c.textKey, *c.textAfter);
            notify();
        } else if (c.kind == Change::Kind::Checkpoints) {  // card 39X4
            m_frameCheckpoints = *c.checkpointsAfter;
        } else if (c.kind == Change::Kind::Callouts) {  // card 39I
            m_callouts = *c.calloutsAfter;
            ++m_calloutsVersion;
            notify();
        } else if (c.kind == Change::Kind::BalloonLab) {
            m_balloonLab.clear();
            m_balloonLabReturned = false;
            notify();
        } else if (c.kind == Change::Kind::Points) {  // batch 18, sculpt card
            applyPoints(c, true);
        } else if (c.kind == Change::Kind::Added) restore(c.object);
        else remove(c.object.id);
    }
    m_replaying = false;
    blocksChanged();
    keepSelection(selected, points);
}

// ---- batch 18, sculpt card (docs/commands/sculpt.md)
bool Document::swapGeometry(ObjectId id, std::shared_ptr<const ON_Geometry> g)
{
    auto it = locate(id);
    if (it == m_objects.end() || !g) return false;
    it->geometry = std::move(g);
    forgetStaleHiddenPoints(id);
    notify();
    return true;
}

void Document::recordPointsDelta(ObjectId id, std::shared_ptr<const PointsDelta> delta)
{
    if (!m_recording || m_replaying || !delta) return;
    const Object* o = find(id);
    if (!o) return;
    Change c{Change::Kind::Points};
    c.object.id = id;
    c.points = std::move(delta);
    m_current.changes.push_back(std::move(c));
}

void Document::applyPoints(const Change& c, bool forward)
{
    auto it = std::find_if(m_objects.begin(), m_objects.end(), [&c](const Object& o) { return o.id == c.object.id; });
    if (it == m_objects.end() || !it->geometry || !c.points) return;
    auto g = c.points->apply(*it->geometry, forward);
    if (!g) return;
    it->geometry = std::shared_ptr<const ON_Geometry>(std::move(g));
    forgetStaleHiddenPoints(it->id);
    notify();
}

size_t Document::lastUndoBytes() const
{
    if (m_undo.empty()) return 0;
    size_t n = 0;
    for (const Change& c : m_undo.back().changes) {
        if (c.kind == Change::Kind::Points && c.points) n += c.points->bytes();
        if (c.kind != Change::Kind::Removed || !c.object.geometry) continue;
        const Object* now = find(c.object.id);
        if (!now || now->geometry != c.object.geometry) n += c.object.geometry->SizeOf();
    }
    return n;
}

bool Document::undo()
{
    if (m_recording || m_undo.empty()) return false;
    // Card 39R2: back at the start of a BlockEdit, one more undo leaves it, as BlockEditClose Discard does (the working
    // copies go; nothing was changed in the block). Redo cannot bring the edit back.
    if (m_blockEdit && undoCount() <= m_blockEdit->undoMark + 1) {
        const size_t mark = m_blockEdit->undoMark;
        m_blockEdit.reset();
        rollbackUndoSince(mark);
        notify();
        return true;
    }
    UndoStep step = std::move(m_undo.back());
    m_undo.pop_back();
    m_lastResult.clear();
    holdNotify(true);  // card PERF-DWG: the window told once, not once per object put back
    revert(step);
    holdNotify(false);
    bumpRevision("undo " + step.name, stepObjects(step.changes));  // card 60C
    m_redo.push_back(std::move(step));
    runUndoRedoHooks(*this);  // card 77J: sliders driven by parameters go back too
    return true;
}

bool Document::redo()
{
    if (m_recording || m_redo.empty()) return false;
    if (redoLabChanged()) {  // the balloons it converted are other ones now: converting would lose those changes
        std::vector<UndoStep>().swap(m_redo);
        return false;
    }
    UndoStep step = std::move(m_redo.back());
    m_redo.pop_back();
    m_lastResult.clear();
    holdNotify(true);  // card PERF-DWG
    reapply(step);
    holdNotify(false);
    bumpRevision("redo " + step.name, stepObjects(step.changes));  // card 60C
    m_undo.push_back(std::move(step));
    runUndoRedoHooks(*this);  // card 77J
    return true;
}

void Document::clearUndo()
{
    // Card MEM1: swapped out, not cleared, so the vectors' own room goes too; then the caches kept for geometry that only
    // the history held let go (they stayed until each cache next made something new).
    std::vector<UndoStep>().swap(m_undo);
    std::vector<UndoStep>().swap(m_redo);
    m_undoDropped = 0;
    m_current = {};
    m_recording = false;
    sweepCaches();
}

size_t Document::undoBytes(size_t* objects) const
{
    std::set<const ON_Geometry*> inModel, counted;
    for (const Object& o : m_objects) inModel.insert(o.geometry.get());
    size_t bytes = 0, n = 0;
    for (const auto* steps : {&m_undo, &m_redo})
        for (const UndoStep& st : *steps)
            for (const Change& c : st.changes) {
                const ON_Geometry* g = c.object.geometry.get();
                if (!g || inModel.count(g) || !counted.insert(g).second) continue;
                bytes += geometryBytes(g), ++n;
            }
    if (objects) *objects = n;
    return bytes;
}

// ---- Card UNDO1 (docs/commands/batch59_curved_architecture.md, UNDO1 撤销内存上限)
namespace {
std::atomic<size_t> g_undoCap{Document::kDefaultUndoMemoryCap};
std::atomic<unsigned long> g_dropSeq{0};
}  // namespace

size_t Document::undoMemoryCap() { return g_undoCap.load(); }
void Document::setUndoMemoryCap(size_t bytes) { g_undoCap.store(bytes); }

size_t Document::stepOwnBytes(const UndoStep& step) const
{
    // What the step keeps that the model does not: an object's old geometry (removed, or replaced by an edit) and a
    // point change's points. Counted once each.
    std::unordered_set<const ON_Geometry*> inModel, counted;
    bool any = false;
    for (const Change& c : step.changes) any = any || (c.kind == Change::Kind::Removed && c.object.geometry);
    if (any)
        for (const Object& o : m_objects) inModel.insert(o.geometry.get());
    size_t n = 0;
    for (const Change& c : step.changes) {
        if (c.kind == Change::Kind::Points && c.points) n += c.points->bytes();
        const ON_Geometry* g = c.object.geometry.get();
        if (c.kind != Change::Kind::Removed || !g || inModel.count(g) || !counted.insert(g).second) continue;
        n += geometryBytes(g);
    }
    return n;
}

size_t Document::undoBytesQuick() const
{
    size_t n = 0;
    for (const UndoStep& st : m_undo) n += st.bytes;
    return n;
}

size_t Document::enforceUndoCap()
{
    const size_t cap = undoMemoryCap();
    if (!cap || m_recording || m_undo.size() < 2 || undoBytesQuick() <= cap) return 0;
    // Worked out exactly now: a geometry kept by several steps goes only with the newest of them; one the redo steps or
    // the model hold does not go at all.
    std::unordered_set<const ON_Geometry*> held;
    for (const Object& o : m_objects) held.insert(o.geometry.get());
    for (const UndoStep& st : m_redo)
        for (const Change& c : st.changes)
            if (c.object.geometry) held.insert(c.object.geometry.get());
    std::unordered_map<const ON_Geometry*, size_t> newest;
    std::vector<size_t> freed(m_undo.size(), 0);  // what dropping step i (with the ones before it) gives back
    for (size_t i = 0; i < m_undo.size(); ++i)
        for (const Change& c : m_undo[i].changes) {
            if (c.kind == Change::Kind::Points && c.points) freed[i] += c.points->bytes();
            const ON_Geometry* g = c.object.geometry.get();
            if (g && !held.count(g)) newest[g] = i;
        }
    size_t total = 0;
    for (size_t b : freed) total += b;
    for (const auto& [g, i] : newest) {
        const size_t b = geometryBytes(g);
        freed[i] += b, total += b;
    }
    if (total <= cap) return 0;
    size_t limit = m_undo.size() - 1;  // the newest stays, however big
    if (m_blockEdit) limit = std::min(limit, m_blockEdit->undoMark > m_undoDropped ? m_blockEdit->undoMark - m_undoDropped : size_t(0));
    size_t k = 0, left = total;
    while (k < limit && left > cap) left -= freed[k++];
    if (!k) return 0;
    m_undo.erase(m_undo.begin(), m_undo.begin() + std::ptrdiff_t(k));
    m_undoDropped += k;
    m_lastDrop = {k, total, left, ++g_dropSeq};
    sweepCaches();  // the caches of the geometry now gone (display meshes, wires ...)
    notify();
    return k;
}

// ---- Card undo_edit_more (docs/commands/undo_edit_more.md)
std::vector<std::string> Document::undoNames() const
{
    std::vector<std::string> out;
    for (auto it = m_undo.rbegin(); it != m_undo.rend(); ++it) out.push_back(it->name);
    return out;
}

std::vector<std::string> Document::redoNames() const
{
    std::vector<std::string> out;
    for (auto it = m_redo.rbegin(); it != m_redo.rend(); ++it) out.push_back(it->name);
    return out;
}

bool Document::objectBeforeLastChange(ObjectId id, bool& existed, Object& before, std::string& stepName) const
{
    for (auto step = m_undo.rbegin(); step != m_undo.rend(); ++step)
        for (const Change& c : step->changes) {  // the first change of it in the step says how it was before
            if ((c.kind != Change::Kind::Added && c.kind != Change::Kind::Removed) || c.object.id != id) continue;
            existed = c.kind == Change::Kind::Removed;
            if (existed) before = c.object;
            stepName = step->name;
            return true;
        }
    return false;
}

void Document::setEditPointsOn(ObjectId id, bool on)
{
    const bool changed = on ? m_editPoints.insert(id).second : m_editPoints.erase(id) != 0;
    if (on) m_pointsOn.insert(id);
    if (!changed) return;
    for (auto it = m_selectedPoints.begin(); it != m_selectedPoints.end();)  // control and edit points differ
        it = it->first == id ? m_selectedPoints.erase(it) : std::next(it);
    notify();
}

void Document::setShowDir(ObjectId id, bool on)
{
    const bool changed = on ? m_showDir.insert(id).second : m_showDir.erase(id) != 0;
    if (changed) notify();
}

void Document::setZebra(ObjectId id, bool on)
{
    if (on) m_curvatureAnalysis.erase(id), m_draftAngle.erase(id), m_thickness.erase(id);
    const bool wasEMap = emap(id);
    m_emap.erase(id);  // batch 19: stripes instead of the environment (or off)
    const bool changed = (on ? m_zebra.insert(id).second : m_zebra.erase(id) != 0) || wasEMap;
    if (changed) notify();
}

void Document::allZebraOff()
{
    // Batch 19 (analysis_annotation card): EMap objects are zebra objects too; ZebraOff leaves them on.
    bool changed = false;
    for (auto it = m_zebra.begin(); it != m_zebra.end();)
        if (m_emap.count(*it)) ++it;
        else it = m_zebra.erase(it), changed = true;
    if (changed) notify();
}

std::vector<ObjectId> Document::objectsWithZebra() const
{
    std::vector<ObjectId> out;
    for (const Object& o : m_objects)
        if (m_zebra.count(o.id)) out.push_back(o.id);
    return out;
}

// ---- batch 19, analysis_annotation card (docs/commands/analysis_annotation.md): EMap
void Document::setEMap(ObjectId id, bool on)
{
    if (on == emap(id)) return;
    if (on) {
        m_curvatureAnalysis.erase(id), m_draftAngle.erase(id), m_thickness.erase(id);
        m_zebra.insert(id);
        m_emap.insert(id);
    } else {
        m_zebra.erase(id);
        m_emap.erase(id);
    }
    notify();
}

void Document::allEMapOff()
{
    bool changed = false;
    for (ObjectId id : m_emap) changed = m_zebra.erase(id) != 0 || changed;
    m_emap.clear();
    if (changed) notify();
}

std::vector<ObjectId> Document::objectsWithEMap() const
{
    std::vector<ObjectId> out;
    for (const Object& o : m_objects)
        if (emap(o.id)) out.push_back(o.id);
    return out;
}

void Document::setEMapStyle(int style)
{
    if (style == m_emapStyle) return;
    m_emapStyle = style;
    notify();
}

void Document::setCurvatureAnalysis(ObjectId id, bool on)
{
    if (on) m_zebra.erase(id), m_draftAngle.erase(id), m_thickness.erase(id);
    const bool changed = on ? m_curvatureAnalysis.insert(id).second : m_curvatureAnalysis.erase(id) != 0;
    if (changed) notify();
}

void Document::allCurvatureAnalysisOff()
{
    if (m_curvatureAnalysis.empty()) return;
    m_curvatureAnalysis.clear();
    notify();
}

std::vector<ObjectId> Document::objectsWithCurvatureAnalysis() const
{
    std::vector<ObjectId> out;
    for (const Object& o : m_objects)
        if (m_curvatureAnalysis.count(o.id)) out.push_back(o.id);
    return out;
}

void Document::setDraftAngleAnalysis(ObjectId id, bool on)
{
    if (on) m_zebra.erase(id), m_curvatureAnalysis.erase(id), m_thickness.erase(id);
    const bool changed = on ? m_draftAngle.insert(id).second : m_draftAngle.erase(id) != 0;
    if (changed) notify();
}

void Document::allDraftAngleAnalysisOff()
{
    if (m_draftAngle.empty()) return;
    m_draftAngle.clear();
    notify();
}

std::vector<ObjectId> Document::objectsWithDraftAngleAnalysis() const
{
    std::vector<ObjectId> out;
    for (const Object& o : m_objects)
        if (m_draftAngle.count(o.id)) out.push_back(o.id);
    return out;
}

void Document::setThicknessAnalysis(ObjectId id, bool on)
{
    if (on) m_zebra.erase(id), m_curvatureAnalysis.erase(id), m_draftAngle.erase(id);
    const bool changed = on ? m_thickness.insert(id).second : m_thickness.erase(id) != 0;
    if (changed) notify();
}

void Document::allThicknessAnalysisOff()
{
    if (m_thickness.empty()) return;
    m_thickness.clear();
    notify();
}

std::vector<ObjectId> Document::objectsWithThicknessAnalysis() const
{
    std::vector<ObjectId> out;
    for (const Object& o : m_objects)
        if (m_thickness.count(o.id)) out.push_back(o.id);
    return out;
}

void Document::setThicknessRange(double lo, double hi)
{
    m_thicknessMin = lo;
    m_thicknessMax = hi;
    notify();
}

void Document::setDraftStyle(const ON_3dVector& direction, double lo, double hi)
{
    ON_3dVector d = direction;
    if (!d.Unitize()) d = ON_3dVector::ZAxis;
    m_draftDirection = d;
    m_draftMin = lo;
    m_draftMax = hi;
    notify();
}

void Document::setCurvatureAnalysisStyle(int style)
{
    if (style == m_curvatureStyle) return;
    m_curvatureStyle = style;
    notify();
}

void Document::setCurvatureRange(double lo, double hi, bool typed)
{
    m_curvatureMin = lo;
    m_curvatureMax = hi;
    m_curvatureRangeTyped = typed;
    notify();
}

void Document::setCurvatureGraph(ObjectId id, bool on)
{
    const bool changed = on ? m_curvatureGraph.insert(id).second : m_curvatureGraph.erase(id) != 0;
    if (changed) notify();
}

void Document::allCurvatureGraphOff()
{
    m_curvatureGraphFactor = 0;
    if (m_curvatureGraph.empty()) return;
    m_curvatureGraph.clear();
    notify();
}

std::vector<ObjectId> Document::objectsWithCurvatureGraph() const
{
    std::vector<ObjectId> out;
    for (const Object& o : m_objects)
        if (m_curvatureGraph.count(o.id)) out.push_back(o.id);
    return out;
}

void Document::setCurvatureGraphStyle(const CurvatureGraphStyle& style)
{
    m_curvatureGraphStyle = style;
    notify();
}

void Document::setCurvatureGraphFactor(double factor)
{
    if (factor == m_curvatureGraphFactor) return;
    m_curvatureGraphFactor = factor;
    notify();
}

void Document::setZebraStyle(bool horizontal, int width)
{
    if (horizontal == m_zebraHorizontal && width == m_zebraWidth) return;
    m_zebraHorizontal = horizontal;
    m_zebraWidth = width;
    notify();
}

void Document::setShowEdges(ObjectId id, int kind)
{
    bool changed;
    if (kind < 0) changed = m_showEdges.erase(id) != 0;
    else {
        auto it = m_showEdges.find(id);
        changed = it == m_showEdges.end() || it->second != kind;
        m_showEdges[id] = kind;
    }
    if (changed) notify();
}

std::vector<ObjectId> Document::objectsWithShowEdges() const
{
    std::vector<ObjectId> out;
    for (const Object& o : m_objects)
        if (m_showEdges.count(o.id)) out.push_back(o.id);
    return out;
}

std::vector<ObjectId> Document::objectsWithShowDir() const
{
    std::vector<ObjectId> out;
    for (const Object& o : m_objects)
        if (m_showDir.count(o.id)) out.push_back(o.id);
    return out;
}

void Document::setPointsOn(ObjectId id, bool on)
{
    bool changed = on ? m_pointsOn.insert(id).second : m_pointsOn.erase(id) != 0;
    // Card undo_edit_more: PointsOn (and PointsOff) shows control points again instead of edit points (EditPtOn); the
    // points picked were edit points, so they go.
    const bool wasEdit = m_editPoints.erase(id) != 0;
    changed = changed || wasEdit;
    if (!on || wasEdit)
        for (auto it = m_selectedPoints.begin(); it != m_selectedPoints.end();)
            it = it->first == id ? m_selectedPoints.erase(it) : std::next(it);
    if (changed) notify();
}

void Document::allPointsOff()
{
    if (m_pointsOn.empty() && m_selectedPoints.empty()) return;
    m_pointsOn.clear();
    m_editPoints.clear();  // card undo_edit_more
    m_selectedPoints.clear();
    notify();
}

std::vector<ObjectId> Document::objectsWithPointsOn() const
{
    std::vector<ObjectId> out;
    for (const Object& o : m_objects)
        if (m_pointsOn.count(o.id) && isSelectable(o)) out.push_back(o.id);
    return out;
}

void Document::selectPoint(ObjectId id, int index, bool on)
{
    if (!m_pointsOn.count(id)) return;
    if (on && isPointHidden(id, index)) return;  // a hidden point cannot be picked
    const bool changed = on ? m_selectedPoints.insert({id, index}).second : m_selectedPoints.erase({id, index}) != 0;
    if (changed) notify();
}

bool Document::isPointHidden(ObjectId id, int index) const
{
    const auto it = m_hiddenPoints.find(id);
    return it != m_hiddenPoints.end() && it->second.second.count(index) != 0;
}

bool Document::hasHiddenPoints(ObjectId id) const
{
    const auto it = m_hiddenPoints.find(id);
    return it != m_hiddenPoints.end() && !it->second.second.empty();
}

void Document::hidePoint(ObjectId id, int index)
{
    const Object* o = find(id);
    if (!o || index < 0) return;
    auto it = m_hiddenPoints.find(id);
    if (it == m_hiddenPoints.end()) it = m_hiddenPoints.insert({id, {controlPoints(*o->geometry).size(), {}}}).first;
    if (index >= int(it->second.first)) return;
    const bool changed = it->second.second.insert(index).second;
    m_selectedPoints.erase({id, index});
    if (changed) notify();
}

std::vector<int> Document::showPoints(ObjectId id)
{
    const auto it = m_hiddenPoints.find(id);
    if (it == m_hiddenPoints.end()) return {};
    std::vector<int> out(it->second.second.begin(), it->second.second.end());
    m_hiddenPoints.erase(it);
    if (!out.empty()) notify();
    return out;
}

void Document::forgetStaleHiddenPoints(ObjectId id)
{
    const auto it = m_hiddenPoints.find(id);
    if (it == m_hiddenPoints.end()) return;
    const Object* o = find(id);
    if (!o || controlPoints(*o->geometry).size() != it->second.first) m_hiddenPoints.erase(it);
}

void Document::clearPointSelection()
{
    if (m_selectedPoints.empty() && m_subdParts.empty()) return;
    m_selectedPoints.clear();
    m_subdParts.clear();
    notify();
}

std::map<ObjectId, std::vector<int>> Document::selectedPoints() const
{
    std::map<ObjectId, std::vector<int>> out;
    for (const auto& [id, i] : m_selectedPoints)
        if (m_pointsOn.count(id))
            if (const Object* o = find(id); o && isSelectable(*o)) out[id].push_back(i);
    // SubD parts picked on their own: their control points (docs/commands/subd_select.md).
    if (!m_subdParts.empty()) {
        std::map<ObjectId, std::vector<SubDPart>> byObject;
        for (const SubDPart& p : m_subdParts) byObject[p.id].push_back(p);
        for (const auto& [id, parts] : byObject) {
            const Object* o = find(id);
            const auto* s = o && isSelectable(*o) ? ON_SubD::Cast(o->geometry.get()) : nullptr;
            if (!s) continue;
            auto& list = out[id];
            for (int i : subdPartPoints(*s, parts)) list.push_back(i);
            std::sort(list.begin(), list.end());
            list.erase(std::unique(list.begin(), list.end()), list.end());
            if (list.empty()) out.erase(id);
        }
    }
    return out;
}

void Document::selectSubDPart(const SubDPart& part, bool on)
{
    const bool changed = on ? m_subdParts.insert(part).second : m_subdParts.erase(part) != 0;
    if (changed) notify();
}

void Document::setSubDParts(const std::vector<SubDPart>& parts)
{
    std::set<SubDPart> next(parts.begin(), parts.end());
    if (next == m_subdParts) return;
    m_subdParts = std::move(next);
    notify();
}

std::vector<SubDPart> Document::subdParts() const
{
    std::vector<SubDPart> out;
    for (const SubDPart& p : m_subdParts) {
        const Object* o = find(p.id);
        const auto* s = o && isSelectable(*o) ? ON_SubD::Cast(o->geometry.get()) : nullptr;
        if (s && subdPartExists(*s, p)) out.push_back(p);
    }
    return out;
}

void Document::notify() const
{
    ++m_changeCount;
    if (m_notifyHold > 0) {  // batch 23, bricks card: told once when the hold ends
        m_notifyMissed = true;
        return;
    }
    if (!m_changed) return;
    // Batch 33C: what the listeners read of the selection while told (the gumball, the panels) is not the command
    // reading it, so not counted as the command using the selection (MadeBy's from).
    const unsigned long reads = m_selectionReads;
    m_changed();
    m_selectionReads = reads;
}

}  // namespace dn
