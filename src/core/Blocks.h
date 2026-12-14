// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Blocks (docs/commands/blocks.md): what an instance draws, making and taking apart blocks, and editing one in place.
// The definitions live in the Document (Document::blocks()); an instance is an object whose geometry is an
// ON_InstanceRef naming its definition and carrying its transform.

#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

// One thing an instance draws: a member's geometry in its block's own coordinates (shared by every instance, so what is
// worked out for drawing it is kept once) and the transform that puts it in the model, with its colour, linetype and
// layer worked out (nested blocks followed down; "by parent" takes the instance's).
struct BlockPiece {
    std::shared_ptr<const ON_Geometry> geometry;
    ON_Xform xf = ON_Xform::IdentityTransformation;
    ON_Color color = ON_Color::Black;
    int linetype = -1;  // index into Document::linetypes(), or -1: continuous
    int layer = 0;
    // Card 77K: where the colour came from. colorDepth: the nesting depth of the member that set it (0: a member of the
    // instance's own block, 1: of a block inside it ...); -1: the instance's own colour all the way down. colorFromLayer:
    // that member's colour is its layer's. The viewport shades instances in their members' colours with these (Rendered),
    // and a cloner's clones in the colours its effectors gave them (depth 0, in Shaded too).
    int colorDepth = -1;
    bool colorFromLayer = false;
};

const ON_InstanceRef* instanceRef(const Object& o);
// Card 39M2d: a mark that changes when the block an instance shows changes (members added, removed or edited); 0 for
// anything else. The MCP reply's change stamps and the command structure count such an instance as changed
// (AddObjectsToBlock).
std::size_t blockContentMark(const Document& doc, const Object& o);
// The pieces of an instance (empty for anything else). Members on layers that are off are left out.
std::vector<BlockPiece> blockPieces(const Document& doc, const Object& instance);
// The box round a block's geometry placed by `xf` (an empty box for an unknown or empty block).
ON_BoundingBox blockBox(const Document& doc, const ON_UUID& block, const ON_Xform& xf);
// Whether a transform turns things inside out (a mirror): its determinant is negative.
bool isMirrored(const ON_Xform& xf);
// The model's instances of a block (not those inside other blocks), in document order.
std::vector<ObjectId> blockInstances(const Document& doc, const ON_UUID& block);
// How many times a block is used inside other blocks' definitions.
int nestedUses(const Document& doc, const ON_UUID& block);
// Whether block `outer`'s geometry uses block `inner` (itself, or at any depth).
bool blockUses(const Document& doc, const ON_UUID& outer, const ON_UUID& inner);
// `base` when no block has that name, else `base` with the first free number after it ("Chair 02").
std::string uniqueBlockName(const Document& doc, const std::string& base);

// Adds an instance of a block at `xf` on `layer` (-1: the current one).
ObjectId addInstance(Document& doc, const ON_UUID& block, const ON_Xform& xf, int layer = -1);
// Block: the objects become a new block named `name`, its base point at `base`; they are replaced by one instance of
// it. 0 with `why` when refused (no objects, an empty or taken name).
ObjectId makeBlock(Document& doc, const std::vector<ObjectId>& ids, const ON_3dPoint& base, const std::string& name,
                   std::string* why = nullptr);
// A new block holding `src`'s whole model (Insert As=Block): its layers are matched by name (made when missing), its
// own blocks brought along (renamed when a name is taken). Scaled by `scale`. The new block's id (nil when `src` is
// empty).
ON_UUID blockFromDocument(Document& doc, const Document& src, const std::string& name, double scale = 1);
// Explode: the instance replaced by its members, one level (a nested instance stays an instance). The new objects.
std::vector<ObjectId> explodeInstance(Document& doc, ObjectId instance);
// AddObjectsToBlock: the objects taken into the instance's block (where they are now, so every instance shows them in
// the same place relative to it), and removed from the model. False with `why` when refused.
bool addObjectsToBlock(Document& doc, ObjectId instance, const std::vector<ObjectId>& ids, std::string* why = nullptr);
// BlockResetScale: the instance's transform without its scaling (position, turning and any mirroring kept).
bool resetBlockScale(Document& doc, ObjectId instance);
// CreateUniqueBlock: the instance's block copied under a new name; only this instance uses the copy. The new name, or
// "" when refused.
std::string makeUniqueBlock(Document& doc, ObjectId instance);
// BlockManager's rename and delete. Delete also deletes the block's instances; refused while another block uses it.
bool renameBlock(Document& doc, const ON_UUID& block, const std::string& name, std::string* why = nullptr);
bool deleteBlock(Document& doc, const ON_UUID& block, std::string* why = nullptr);

// BlockEdit (in place): the instance's block taken out as model objects where the instance is; the others fade. The
// edit is open until finishBlockEdit. Call inside an undo step (the BlockEdit command's).
bool beginBlockEdit(Document& doc, ObjectId instance, std::string* why = nullptr);
// Ends BlockEdit (outside any undo step): `keep` puts what is there now back into the block (every instance changes)
// and makes the whole edit one undo step; otherwise everything done since it began is taken back. False with `why` when
// keeping would leave the block empty.
bool finishBlockEdit(Document& doc, bool keep, std::string* why = nullptr);

}  // namespace dn
