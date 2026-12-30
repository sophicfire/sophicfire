// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Blocks.h"

#include <algorithm>
#include <functional>
#include <cmath>
#include <cstdio>
#include <map>

namespace dn {

namespace {

constexpr int kMaxDepth = 32;  // nesting deeper than this is taken as a loop and not followed

void addPieces(const Document& doc, const ON_UUID& block, const ON_Xform& xf, const ON_Color& parentColor, int parentLinetype,
               int depth, std::vector<BlockPiece>& out, int parentColorDepth = -1, bool parentFromLayer = false)
{
    const BlockDefinition* def = doc.block(block);
    if (!def || depth > kMaxDepth) return;
    const auto& layers = doc.layers();
    for (const BlockMember& m : def->members) {
        const Object& o = m.object;
        if (!o.geometry || o.hidden) continue;
        const int layer = o.layer >= 0 && o.layer < int(layers.size()) ? o.layer : 0;
        if (!doc.layerShown(layer)) continue;
        const ON_Color color = m.colorByParent                  ? parentColor
                               : o.color != ON_Color::UnsetColor ? o.color
                                                                 : layers[size_t(layer)].color;
        const int linetype = m.linetypeByParent ? parentLinetype : o.linetype >= 0 ? o.linetype : layers[size_t(layer)].linetype;
        // Card 77K: where the colour came from.
        const int colorDepth = m.colorByParent ? parentColorDepth : depth;
        const bool fromLayer = m.colorByParent ? parentFromLayer : o.color == ON_Color::UnsetColor;
        if (const auto* ref = ON_InstanceRef::Cast(o.geometry.get())) {
            addPieces(doc, ref->m_instance_definition_uuid, xf * ref->m_xform, color, linetype, depth + 1, out, colorDepth, fromLayer);
            continue;
        }
        BlockPiece piece{o.geometry, xf, color, linetype, layer};
        piece.colorDepth = colorDepth;
        piece.colorFromLayer = fromLayer;
        out.push_back(std::move(piece));
    }
}

void growBox(const Document& doc, const ON_UUID& block, const ON_Xform& xf, int depth, ON_BoundingBox& box)
{
    const BlockDefinition* def = doc.block(block);
    if (!def || depth > kMaxDepth) return;
    for (const BlockMember& m : def->members) {
        if (!m.object.geometry) continue;
        if (const auto* ref = ON_InstanceRef::Cast(m.object.geometry.get())) {
            growBox(doc, ref->m_instance_definition_uuid, xf * ref->m_xform, depth + 1, box);
            continue;
        }
        ON_BoundingBox b = m.object.geometry->BoundingBox();
        if (!b.IsValid()) continue;
        b.Transform(xf);  // the box of the moved box (a little loose under turning; enough for zooming and depth)
        box.Union(b);
    }
}

// A copy of `g` moved by `xf`; null when it cannot be moved.
std::unique_ptr<ON_Geometry> moved(const ON_Geometry& g, const ON_Xform& xf)
{
    std::unique_ptr<ON_Geometry> c(ON_Geometry::Cast(g.Duplicate()));
    if (!c) return nullptr;
    if (!xf.IsIdentity() && !c->Transform(xf)) return nullptr;
    return c;
}

// A model object turned into a block member placed by `toBlock` (model -> block coordinates).
BlockMember memberFrom(const Object& o, const ON_Xform& toBlock, bool colorByParent = false, bool linetypeByParent = false)
{
    BlockMember m;
    m.object = o;
    m.object.id = 0;
    m.object.groups.clear();
    m.object.hidden = m.object.locked = false;
    if (auto g = moved(*o.geometry, toBlock)) m.object.geometry = std::shared_ptr<const ON_Geometry>(g.release());
    m.object.frame = transformedFrame(o.frame, toBlock);
    m.colorByParent = colorByParent;
    m.linetypeByParent = linetypeByParent;
    return m;
}

// Adds a member to the model placed by `xf`; the new object's id (0 when it could not be added).
ObjectId addMember(Document& doc, const BlockMember& m, const ON_Xform& xf, const Object* parent)
{
    auto g = moved(*m.object.geometry, xf);
    if (!g) return 0;
    const ON_Plane frame = transformedFrame(m.object.frame, xf);
    const ObjectId id = doc.add(*g, m.object.layer, &frame, true);
    if (!id) return 0;
    ON_Color color = m.object.color;
    int linetype = m.object.linetype;
    if (parent && m.colorByParent) color = parent->color;  // the instance's own colour, or its layer's (unset)
    if (parent && m.linetypeByParent) linetype = parent->linetype;
    doc.copyAttributes(id, linetype, m.object.name, color);
    doc.setObjectFileLook(id, m.object.fileLook, &xf);
    return id;
}

}  // namespace

const ON_InstanceRef* instanceRef(const Object& o) { return o.geometry ? ON_InstanceRef::Cast(o.geometry.get()) : nullptr; }

std::size_t blockContentMark(const Document& doc, const Object& o)
{
    const ON_InstanceRef* ref = instanceRef(o);
    const BlockDefinition* def = ref ? doc.block(ref->m_instance_definition_uuid) : nullptr;
    if (!def) return 0;
    std::size_t h = def->members.size() + 1;
    for (const BlockMember& m : def->members)
        h = h * 1000003u ^ std::hash<const void*>{}(m.object.geometry.get());
    return h;
}

std::vector<BlockPiece> blockPieces(const Document& doc, const Object& instance)
{
    std::vector<BlockPiece> out;
    const ON_InstanceRef* ref = instanceRef(instance);
    if (!ref) return out;
    const int lt = instance.linetype >= 0 ? instance.linetype
                   : instance.layer >= 0 && instance.layer < int(doc.layers().size()) ? doc.layers()[size_t(instance.layer)].linetype
                                                                                       : -1;
    addPieces(doc, ref->m_instance_definition_uuid, ref->m_xform, doc.displayColor(instance), lt, 0, out);
    return out;
}

ON_BoundingBox blockBox(const Document& doc, const ON_UUID& block, const ON_Xform& xf)
{
    ON_BoundingBox box;
    growBox(doc, block, xf, 0, box);
    return box;
}

bool isMirrored(const ON_Xform& xf)
{
    const double det = xf.m_xform[0][0] * (xf.m_xform[1][1] * xf.m_xform[2][2] - xf.m_xform[1][2] * xf.m_xform[2][1]) -
                       xf.m_xform[0][1] * (xf.m_xform[1][0] * xf.m_xform[2][2] - xf.m_xform[1][2] * xf.m_xform[2][0]) +
                       xf.m_xform[0][2] * (xf.m_xform[1][0] * xf.m_xform[2][1] - xf.m_xform[1][1] * xf.m_xform[2][0]);
    return det < 0;
}

std::vector<ObjectId> blockInstances(const Document& doc, const ON_UUID& block)
{
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects())
        if (const ON_InstanceRef* r = instanceRef(o); r && r->m_instance_definition_uuid == block) out.push_back(o.id);
    return out;
}

int nestedUses(const Document& doc, const ON_UUID& block)
{
    int n = 0;
    for (const BlockDefinition& b : doc.blocks())
        for (const BlockMember& m : b.members)
            if (const ON_InstanceRef* r = instanceRef(m.object); r && r->m_instance_definition_uuid == block) ++n;
    return n;
}

namespace {
bool uses(const Document& doc, const ON_UUID& outer, const ON_UUID& inner, int depth)
{
    if (outer == inner) return true;
    const BlockDefinition* def = doc.block(outer);
    if (!def || depth > kMaxDepth) return false;
    for (const BlockMember& m : def->members)
        if (const ON_InstanceRef* r = instanceRef(m.object); r && uses(doc, r->m_instance_definition_uuid, inner, depth + 1))
            return true;
    return false;
}
}  // namespace

bool blockUses(const Document& doc, const ON_UUID& outer, const ON_UUID& inner) { return uses(doc, outer, inner, 0); }

std::string uniqueBlockName(const Document& doc, const std::string& base)
{
    const std::string b = base.empty() ? std::string("Block") : base;
    if (!doc.blockNamed(b)) return b;
    for (int i = 2;; ++i) {
        char buf[16];
        std::snprintf(buf, sizeof buf, " %02d", i);
        if (!doc.blockNamed(b + buf)) return b + buf;
    }
}

ObjectId addInstance(Document& doc, const ON_UUID& block, const ON_Xform& xf, int layer)
{
    ON_InstanceRef ref;
    ref.m_instance_definition_uuid = block;
    ref.m_xform = xf;
    ref.m_bbox = blockBox(doc, block, xf);
    return doc.add(ref, layer);
}

ObjectId makeBlock(Document& doc, const std::vector<ObjectId>& ids, const ON_3dPoint& base, const std::string& name,
                   std::string* why)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return ObjectId(0);
    };
    std::string trimmed = name;
    while (!trimmed.empty() && trimmed.back() == ' ') trimmed.pop_back();
    while (!trimmed.empty() && trimmed.front() == ' ') trimmed.erase(trimmed.begin());
    if (trimmed.empty()) return fail("A block needs a name.");
    if (doc.blockNamed(trimmed)) return fail("There is a block named \"" + trimmed + "\" already.");
    BlockDefinition def;
    def.id = ON_CreateId();
    def.name = trimmed;
    const ON_Xform toBlock = ON_Xform::TranslationTransformation(ON_origin - base);
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id)) def.members.push_back(memberFrom(*o, toBlock));
    if (def.members.empty()) return fail("No objects to make the block from.");
    for (ObjectId id : ids) doc.remove(id);
    doc.setBlock(def);
    return addInstance(doc, def.id, ON_Xform::TranslationTransformation(base - ON_origin));
}

ON_UUID blockFromDocument(Document& doc, const Document& src, const std::string& name, double scale)
{
    // Layers by name: the model's where the name is there, otherwise a new one like the file's.
    std::map<int, int> layerMap;
    for (size_t i = 0; i < src.layers().size(); ++i) {
        const Layer& l = src.layers()[i];
        int here = -1;
        for (size_t j = 0; j < doc.layers().size() && here < 0; ++j)
            if (doc.layers()[j].name == l.name) here = int(j);
        if (here < 0) {
            Layer copy = l;
            copy.parent = -1;
            copy.linetype = -1;
            here = doc.addLayer(copy);
        }
        layerMap[int(i)] = here;
    }
    auto mapLayer = [&](BlockMember& m) {
        auto it = layerMap.find(m.object.layer);
        m.object.layer = it != layerMap.end() ? it->second : 0;
        m.object.linetype = -1;  // the file's linetype table is not brought along
    };
    // The file's own blocks: kept under their ids (one already here is used as it is), renamed when a name is taken.
    for (const BlockDefinition& b : src.blocks()) {
        if (doc.block(b.id)) continue;
        BlockDefinition copy = b;
        copy.name = uniqueBlockName(doc, b.name);
        for (BlockMember& m : copy.members) mapLayer(m);
        doc.setBlock(copy);
    }
    BlockDefinition def;
    def.id = ON_CreateId();
    def.name = uniqueBlockName(doc, name);
    const ON_Xform s = ON_Xform::DiagonalTransformation(scale);
    for (const Object& o : src.objects()) {
        if (!o.geometry) continue;
        BlockMember m = memberFrom(o, s);
        if (!m.object.geometry) continue;
        mapLayer(m);
        def.members.push_back(std::move(m));
    }
    if (def.members.empty()) return ON_nil_uuid;
    doc.setBlock(def);
    return def.id;
}

std::vector<ObjectId> explodeInstance(Document& doc, ObjectId instance)
{
    std::vector<ObjectId> out;
    const Object* o = doc.find(instance);
    const ON_InstanceRef* ref = o ? instanceRef(*o) : nullptr;
    const BlockDefinition* def = ref ? doc.block(ref->m_instance_definition_uuid) : nullptr;
    if (!def) return out;
    const Object parent = *o;
    const ON_Xform xf = ref->m_xform;
    const BlockDefinition copy = *def;  // the table may change while adding
    for (const BlockMember& m : copy.members)
        if (const ObjectId id = addMember(doc, m, xf, &parent)) out.push_back(id);
    doc.remove(instance);
    return out;
}

bool addObjectsToBlock(Document& doc, ObjectId instance, const std::vector<ObjectId>& ids, std::string* why)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    const Object* o = doc.find(instance);
    const ON_InstanceRef* ref = o ? instanceRef(*o) : nullptr;
    const BlockDefinition* def = ref ? doc.block(ref->m_instance_definition_uuid) : nullptr;
    if (!def) return fail("That is not a block instance.");
    ON_Xform toBlock = ref->m_xform;
    if (!toBlock.Invert()) return fail("The instance's transform cannot be undone.");
    BlockDefinition next = *def;
    std::vector<ObjectId> taken;
    for (ObjectId id : ids) {
        const Object* a = doc.find(id);
        if (!a || id == instance) continue;
        if (const ON_InstanceRef* r = instanceRef(*a); r && blockUses(doc, r->m_instance_definition_uuid, def->id))
            return fail("A block cannot hold an instance of itself.");
        BlockMember m = memberFrom(*a, toBlock);
        if (!m.object.geometry) continue;
        next.members.push_back(std::move(m));
        taken.push_back(id);
    }
    if (taken.empty()) return fail("No objects to add.");
    for (ObjectId id : taken) doc.remove(id);
    doc.setBlock(next);
    return true;
}

bool resetBlockScale(Document& doc, ObjectId instance)
{
    const Object* o = doc.find(instance);
    const ON_InstanceRef* ref = o ? instanceRef(*o) : nullptr;
    if (!ref) return false;
    const ON_Xform& x = ref->m_xform;
    // The columns of the linear part made unit and square to each other (Gram-Schmidt), so the scaling goes and the
    // turning stays; a mirrored one stays mirrored (the third column keeps its side).
    ON_3dVector c[3];
    for (int j = 0; j < 3; ++j) c[j] = ON_3dVector(x.m_xform[0][j], x.m_xform[1][j], x.m_xform[2][j]);
    if (!c[0].Unitize()) return false;
    c[1] = c[1] - (c[1] * c[0]) * c[0];
    if (!c[1].Unitize()) return false;
    const ON_3dVector n = ON_CrossProduct(c[0], c[1]);
    c[2] = (c[2] * n) < 0 ? -n : n;
    ON_Xform y = ON_Xform::IdentityTransformation;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) y.m_xform[i][j] = c[j][i];
        y.m_xform[i][3] = x.m_xform[i][3];
    }
    bool same = true;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) same = same && std::abs(y.m_xform[i][j] - x.m_xform[i][j]) < 1e-12;
    if (same) return false;
    ON_InstanceRef next(*ref);
    next.m_xform = y;
    return doc.replace(instance, next);
}

std::string makeUniqueBlock(Document& doc, ObjectId instance)
{
    const Object* o = doc.find(instance);
    const ON_InstanceRef* ref = o ? instanceRef(*o) : nullptr;
    const BlockDefinition* def = ref ? doc.block(ref->m_instance_definition_uuid) : nullptr;
    if (!def) return {};
    BlockDefinition copy = *def;
    copy.id = ON_CreateId();
    copy.name = uniqueBlockName(doc, def->name + " unique");
    copy.linked = false;
    copy.linkedFile.clear();
    ON_InstanceRef next(*ref);
    next.m_instance_definition_uuid = copy.id;
    doc.setBlock(copy);
    doc.replace(instance, next);
    return copy.name;
}

bool renameBlock(Document& doc, const ON_UUID& block, const std::string& name, std::string* why)
{
    const BlockDefinition* def = doc.block(block);
    if (!def) return false;
    if (name.empty()) {
        if (why) *why = "A block needs a name.";
        return false;
    }
    if (const BlockDefinition* other = doc.blockNamed(name); other && other->id != block) {
        if (why) *why = "There is a block named \"" + name + "\" already.";
        return false;
    }
    BlockDefinition copy = *def;
    copy.name = name;
    doc.setBlock(copy);
    return true;
}

bool deleteBlock(Document& doc, const ON_UUID& block, std::string* why)
{
    for (const BlockDefinition& b : doc.blocks())
        if (b.id != block && blockUses(doc, b.id, block)) {
            if (why) *why = "Block \"" + b.name + "\" uses it; delete or explode that first.";
            return false;
        }
    for (ObjectId id : blockInstances(doc, block)) doc.remove(id);
    auto table = doc.blocks();
    std::erase_if(table, [&](const BlockDefinition& b) { return b.id == block; });
    doc.setBlocks(std::move(table));
    return true;
}

bool beginBlockEdit(Document& doc, ObjectId instance, std::string* why)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    if (doc.blockEdit()) return fail("A block is being edited already; finish that first.");
    const Object* o = doc.find(instance);
    const ON_InstanceRef* ref = o ? instanceRef(*o) : nullptr;
    const BlockDefinition* def = ref ? doc.block(ref->m_instance_definition_uuid) : nullptr;
    if (!def) return fail("That is not a block instance.");
    Document::BlockEditState st;
    st.instance = instance;
    st.block = def->id;
    st.xf = ref->m_xform;
    st.undoMark = doc.undoCount();
    st.firstId = doc.nextObjectId();
    const BlockDefinition copy = *def;
    for (const BlockMember& m : copy.members)
        if (const ObjectId id = addMember(doc, m, st.xf, nullptr)) st.byParent[id] = {m.colorByParent, m.linetypeByParent};
    doc.clearSelection();
    doc.setBlockEdit(std::move(st));
    return true;
}

bool finishBlockEdit(Document& doc, bool keep, std::string* why)
{
    if (!doc.blockEdit()) {
        if (why) *why = "No block is being edited.";
        return false;
    }
    const Document::BlockEditState st = *doc.blockEdit();
    if (!keep) {
        doc.setBlockEdit(std::nullopt);
        doc.rollbackUndoSince(st.undoMark);
        return true;
    }
    ON_Xform toBlock = st.xf;
    toBlock.Invert();
    const BlockDefinition* def = doc.block(st.block);
    if (!def) {
        doc.setBlockEdit(std::nullopt);
        doc.rollbackUndoSince(st.undoMark);
        return true;
    }
    BlockDefinition next = *def;
    next.members.clear();
    std::vector<ObjectId> taken;
    for (const Object& o : doc.objects()) {
        if (o.id < st.firstId) continue;
        if (const ON_InstanceRef* r = instanceRef(o); r && blockUses(doc, r->m_instance_definition_uuid, st.block)) continue;
        auto bp = st.byParent.find(o.id);
        BlockMember m = memberFrom(o, toBlock, bp != st.byParent.end() && bp->second.first, bp != st.byParent.end() && bp->second.second);
        if (!m.object.geometry) continue;
        next.members.push_back(std::move(m));
        taken.push_back(o.id);
    }
    if (next.members.empty()) {
        if (why) *why = "The block would be empty; add something to it, or finish with Discard.";
        return false;
    }
    doc.setBlockEdit(std::nullopt);
    doc.beginUndo("BlockEdit");
    for (ObjectId id : taken) doc.remove(id);
    doc.setBlock(next);
    doc.endUndo();
    doc.mergeUndoSince(st.undoMark, "BlockEdit");
    doc.clearSelection();
    return true;
}

}  // namespace dn
