// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The model document: layers and objects, independent of any UI.
// Geometry is stored as openNURBS objects so it maps 1:1 to the .3dm format.

#include <cstdint>
#include <deque>
#include <array>
#include <functional>
#include <utility>
#include <map>
#include <optional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/Callouts.h"  // card 39I
#include "core/NamedViews.h"
#include "core/NamedItems.h"
#include "core/DocSettings.h"  // card document_settings
#include "core/PartNames.h"    // card 60A
#include "core/Revision.h"     // card 60C

namespace dn {

struct BalloonLabSession;  // core/BalloonLab.h

using ObjectId = std::uint64_t;  // unique within one document session; 0 means "none"
struct ModifierStack;            // card 62A (core/Modifiers.h)
struct PatternPiece;             // card 63A (core/Pattern.h)
struct FileAssets;               // 2026-12-30 (core/FileLook.h)
struct FileLook;

struct Layer {
    std::string name;  // UTF-8
    ON_Color color = ON_Color::Black;
    bool visible = true;
    bool locked = false;
    int parent = -1;  // index of the layer it sits in (a sublayer), or -1 (docs/commands/layers_panel.md)
    int linetype = -1;  // index into Document::linetypes(), or -1: continuous (docs/commands/linetypes.md)
    // Batch 17, files_print card (docs/commands/files_print.md): what its objects print with by default. Width in mm (0:
    // the default 0.18 mm, below 0: not printed); colour (UnsetColor: the layer's display colour).
    double printWidth = 0;
    ON_Color printColor = ON_Color::UnsetColor;
    ON_UUID material = ON_nil_uuid;  // the material the file gave it, in Document::fileAssets() (core/FileLook.h)
    bool operator==(const Layer& o) const
    {
        return name == o.name && color == o.color && visible == o.visible && locked == o.locked && parent == o.parent &&
               linetype == o.linetype && printWidth == o.printWidth && printColor == o.printColor && material == o.material;
    }
};

// A saved layer state (docs/commands/layer_tools.md, LayerStateManager): each layer's on and lock by its full name
// ("Parent::Child"), so it survives layers being added or reordered. Kept in the 3dm file as a document user string.
struct LayerState {
    struct Entry {
        std::string layer;  // full name
        bool visible = true;
        bool locked = false;
        bool operator==(const Entry&) const = default;
    };
    std::string name;
    std::vector<Entry> layers;
    bool operator==(const LayerState&) const = default;
};

// A group an object belongs to (docs/commands/group.md). Groups live on their members: a group exists
// while two or more objects carry its id. All members carry the same name.
struct GroupRef {
    int id = 0;
    std::string name;
    bool operator==(const GroupRef& o) const { return id == o.id && name == o.name; }
};

// A part of a SubD picked on its own (docs/commands/subd_select.md: Cmd+Shift click): one of its control net's vertices,
// edges or faces, by its openNURBS component id.
enum SubDPartKind { SubDPartVertex = 0, SubDPartEdge = 1, SubDPartFace = 2 };
struct SubDPart {
    std::uint64_t id = 0;  // the object
    int kind = SubDPartVertex;
    unsigned comp = 0;     // the vertex's, edge's or face's id
    auto operator<=>(const SubDPart&) const = default;
};

// ---- Batch 32C (docs/commands/ai_native_features.md, pillar 2): where an object came from, and the names and tags AI
// and the user give it and its faces. Kept on the object (undo keeps them), saved in the 3dm file as DNURBS's own user
// data on the object's attributes (core/ObjectDesign.h); Rhino keeps it unread.
struct MadeBy {
    std::string command;                                       // the command (or the undo step's name: "[AI] push_face")
    std::vector<std::string> input;                            // what was typed and picked, as the command history shows it
    std::vector<std::pair<std::string, std::string>> options;  // the options as its last prompt showed them
    std::vector<ON_UUID> from;                                 // the objects it was made from (their lasting ids)
    std::vector<std::string> fromCommand;                      // what made each of those (empty: unknown)
    std::vector<std::string> changedBy;                        // the commands that changed it since, oldest first (the last 8)
};
// A face's name and tags (by the face's index; kept across a change that keeps the number of faces, found again by
// position when it changes).
struct FaceLabel {
    std::string name;
    std::vector<std::string> tags;
    ON_3dPoint where = ON_3dPoint::UnsetPoint;  // the face's middle when labelled (to find it again)
    ON_3dVector normal = ON_3dVector::ZeroVector;
    bool operator==(const FaceLabel&) const = default;
};
// What the step's command gave besides its changes (CommandRunner: the lines typed, the options, the objects picked).
struct StepDetails {
    std::vector<std::string> input;
    std::vector<std::pair<std::string, std::string>> options;
    std::vector<ObjectId> picked;
};

struct Object {
    ObjectId id = 0;
    std::shared_ptr<const ON_Geometry> geometry;  // immutable once added; edits replace it
    int layer = 0;                                // index into Document::layers()
    // The object's own directions (its "frame"): world axes when made; turned with it by rotations and
    // mirrors, moved with it by moves. The gumball can follow it. Saved in the file.
    ON_Plane frame = ON_Plane::World_xy;
    // Hidden: not drawn, picked or snapped to. Locked: drawn (greyed) and snapped to, but not picked
    // or changed. Both apart from the layer's own switches; saved in the file.
    bool hidden = false;
    bool locked = false;
    // Its linetype (docs/commands/linetypes.md): an index into Document::linetypes(), or -1: its layer's.
    int linetype = -1;
    // Its name and display colour (docs/commands/properties_panel.md): a colour of ON_Color::UnsetColor is its layer's.
    std::string name;
    ON_Color color = ON_Color::UnsetColor;
    // The groups it is in, innermost first: the last one is its outermost group (the one picking selects).
    std::vector<GroupRef> groups;
    // Not valid (docs/commands/open_broken_objects.md): read so from a file, kept as it is; only the commands that
    // can work on it safely take it.
    bool broken = false;
    // Draw order (docs/commands/draw_order.md): larger is drawn later, on top, where drawing does not go by depth; 0 is
    // unset (drawn in the order added). Saved in the file as openNURBS's display order.
    int drawOrder = 0;
    // Its ID (docs/commands/select_more.md, SelID): made when it is added, read from and written to the file (so Rhino
    // shows the same one); a change keeps it, a copy gets a new one.
    ON_UUID uuid = ON_nil_uuid;
    // Its user text (docs/commands/select_keys_more.md, SelKey): the key = value pairs a file's object attributes carry
    // (IFC and Rhino files bring many), in their order; read from and written to the file. Geometry user strings stay on
    // the geometry itself.
    std::vector<std::pair<std::string, std::string>> userStrings;
    // ---- batch 14, layouts_details card (docs/commands/layouts_details.md): the page it is on (page space: drawn on that
    // page only, in its millimetres), or nil: the model. Read from and written to the file as Rhino keeps it.
    ON_UUID space = ON_nil_uuid;
    // Its own display mode (docs/commands/display_modes_more.md, SetObjectDisplayMode): drawn so in every viewport; a
    // name from dn::objectDisplayModeNames(), empty for the viewport's. Read from and written to the file.
    std::string displayMode;
    // Batch 17, files_print card (docs/commands/files_print.md): its print width in mm (0: its layer's, below 0: not
    // printed) and print colour (UnsetColor: its layer's). Read from and written to the file as Rhino keeps them.
    double printWidth = 0;
    ON_Color printColor = ON_Color::UnsetColor;
    // Batch 20, render_leftovers card (docs/commands/render_leftovers.md, RenderMeshProperties): its own display mesh
    // precision (a surface or polysurface), or none: the file's. Read from and written to the file as the object's custom
    // render mesh settings, which Rhino reads.
    std::optional<DisplayPrecision> meshPrecision;
    // Batch 20, scripting_extensions card (docs/commands/scripting_extensions.md, Hyperlink): a link and its description,
    // empty for none. Read from and written to the file as the object attributes' URL and URL tag.
    std::string url, urlTag;
    // Batch 32C: where it came from (null: unknown, e.g. read from a file Rhino wrote), its tags (its name is `name`
    // above, 3dm's own), and its faces' names and tags by index.
    std::shared_ptr<const MadeBy> madeBy;
    std::vector<std::string> tags;
    std::map<int, FaceLabel> faceLabels;
    // Card 60A (core/PartNames.h): its faces' lasting names (a polysurface's), set when the step that made or changed it
    // ends; null: none kept (named on the spot by where its faces face when asked).
    std::shared_ptr<const PartNames> partNames;
    // Card 39N (docs/commands/batch39_plan.md): only a reference (a mesh from an image-to-3D service, a scan): drawn
    // see-through and locked (snapped to and measured, not picked or changed); left out of check, relations, ExportAll and
    // scoring. Saved in the file (user text DNURBS.Reference).
    bool reference = false;
    // Card 62A (core/Modifiers.h): its modifier stack (null: none): the base and the layers; `geometry` is their result
    // (the base while the base is edited). Kept by undo; saved in the 3dm file inside DesignData 1.2.
    std::shared_ptr<const ModifierStack> modifiers;
    // Card 63A (core/Pattern.h): a pattern piece's data (null: not a piece): its name, properties, segments, seams kept on
    // it and its 3D placement. Kept by undo; saved in the 3dm as DNURBS's own user data (PatternData).
    std::shared_ptr<const PatternPiece> pattern;
    // 2026-12-30 (core/FileLook.h): the material and texture mappings a 3dm file from elsewhere gave it (null: none), kept
    // to be written back; not drawn.
    std::shared_ptr<const FileLook> fileLook;
};

// The model's objects in order. Not a vector: adding one leaves the others where they are in memory, so the address of
// an object stays good while a command adds others (it is taken before, its layer asked after). Taking one out moves
// those after it one place on.
using Objects = std::deque<Object>;

// The display mesh an object is drawn with: at its own precision when it has one (render_leftovers card), else the file's.
inline std::shared_ptr<const DisplayMesh> objectDisplayMesh(const Object& o)
{
    return cachedMesh(o.geometry, o.meshPrecision ? &*o.meshPrecision : nullptr);
}

// A page layout (docs/commands/layouts_details.md): a sheet of paper with its own objects and details (windows on the
// model), in millimetres. Kept in the 3dm file as a page view, the way Rhino keeps its layouts.
struct Page {
    ON_UUID id = ON_nil_uuid;  // the page view's viewport id; its objects carry it as Object::space
    std::string name;
    double width = 297, height = 210;                 // mm, as laid (landscape: wider than tall)
    double left = 0, right = 0, top = 0, bottom = 0;  // margins, mm
    bool operator==(const Page& o) const
    {
        return id == o.id && name == o.name && width == o.width && height == o.height && left == o.left && right == o.right &&
               top == o.top && bottom == o.bottom;
    }
};

// A block definition (docs/commands/blocks.md): named geometry that instances (ON_InstanceRef objects) draw where their
// transform puts it. Its members are kept in the block's own coordinates (the base point at the origin); a member can be
// an instance of another block (nested). A member's colour can come from the instance it is drawn for ("by parent").
struct BlockMember {
    Object object;               // id unused; layer, colour, linetype and name as for a model object
    bool colorByParent = false;  // drawn in the colour of the instance it is shown for
    bool linetypeByParent = false;
};
struct BlockDefinition {
    ON_UUID id = ON_nil_uuid;
    std::string name;
    std::string description;
    std::string linkedFile;  // a linked block: the file it was read from (shown; not updated)
    bool linked = false;     // the file keeps only the link, not the geometry
    std::vector<BlockMember> members;
};

// `frame` after `xf`, kept orthonormal (scaling changes no direction).
ON_Plane transformedFrame(const ON_Plane& frame, const ON_Xform& xf);

// Kinds of geometry DNURBS shows and lets you pick: curves, points, surfaces and polysurfaces, meshes, dimensions (linear,
// radius, diameter, angle).
// Others read from a file (other annotations, blocks, point clouds, SubD, ...) are kept but not shown.
bool canShow(const ON_Geometry& g);

// ---- batch 18, sculpt card (docs/commands/sculpt.md): a change to some of an object's points, kept as only those points
// (a sculpt stroke). Undo and redo apply it to whatever geometry the object has then.
struct PointsDelta {
    virtual ~PointsDelta() = default;
    // The geometry with the change made (forward) or taken back; null when it no longer fits.
    virtual std::unique_ptr<ON_Geometry> apply(const ON_Geometry& g, bool forward) const = 0;
    virtual size_t bytes() const = 0;  // about how much memory it keeps
};

// Card 39X4 (batch39_plan.md): a storyboard checkpoint, the model as it was after a frame was built (core/Storyboard.h):
// its objects (geometry shared, so it costs little memory), the layer table and the named views. Kept in the file.
struct FrameCheckpoint {
    Objects objects;
    std::vector<Layer> layers;
    int currentLayer = 0;
    std::vector<NamedView> namedViews;
};
// By frame: -1 the model before the first frame.
using FrameCheckpoints = std::map<int, std::shared_ptr<const FrameCheckpoint>>;

class Document {
public:
    Document();  // a new document: millimeters, default layer set

    // ---- settings
    double absoluteTolerance() const { return m_absTol; }
    void setAbsoluteTolerance(double t) { m_absTol = t; }
    ON::LengthUnitSystem units() const { return m_units; }
    void setUnits(ON::LengthUnitSystem u) { m_units = u; }
    // The units and tolerance changed as one undoable change (the status bar's units, 2026-11-14).
    void changeUnits(ON::LengthUnitSystem u, double absoluteTolerance);

    // ---- layers (docs/commands/layers_panel.md). Changes made inside an undo step are part of it.
    const std::vector<Layer>& layers() const { return m_layers; }
    int addLayer(const Layer& layer);
    int currentLayer() const { return m_currentLayer; }
    // The current layer is always on: setting it turns it (and the layers it sits in) on.
    void setCurrentLayer(int index);
    // A layer's name, colour, on/off and lock (its parent stays). False with `why` when refused: an empty
    // name or one another layer has, or turning the current layer (or one it sits in) off.
    bool setLayer(int index, const Layer& layer, std::string* why = nullptr);
    // A new layer at the end, named "Layer NN" (the first number no layer has), colours taking turns.
    Layer newLayer() const;
    // Deletes a layer with no objects and no sublayers that is not the current one nor the last one;
    // later layers move up one (objects keep their layers). False with `why` otherwise.
    bool deleteLayer(int index, std::string* why = nullptr);
    // Card B-B (docs/commands/buttons_finish.md): the layer at `from` moved to place `to` in the table (the layers between
    // shift one place); objects, block members, parents and the current layer follow (undoable). The Layers panel shows
    // sublayers in table order, so this is how a layer moves among its siblings. False with `why` for a bad index.
    bool moveLayerInTable(int from, int to, std::string* why = nullptr);
    // The layer it sits in changed (-1: top level), undoable. Refused for a layer under itself or under one of its own
    // sublayers, or one that is not there.
    bool setLayerParent(int index, int parent, std::string* why = nullptr);
    // How many objects are on the layer.
    int objectsOnLayer(int index) const;
    // Moves an object to a layer (undoable).
    bool setObjectLayer(ObjectId id, int layer);
    // On, and every layer it sits in on; locked, or a layer it sits in locked.
    bool layerShown(int index) const;
    bool layerLocked(int index) const;

    // ---- objects
    // Adds a copy of the geometry on the given layer (-1 = current layer). Returns 0 if the geometry is invalid, unless
    // keepBroken (a broken object read from a file, or a piece or copy of one): then it is added marked broken.
    ObjectId add(const ON_Geometry& geometry, int layer = -1, const ON_Plane* frame = nullptr, bool keepBroken = false);
    // Whether any of these objects is broken.
    bool anyBroken(const std::vector<ObjectId>& ids) const;
    // Adds an existing object again with its original id (used by undo).
    void restore(const Object& object);
    // Replaces an object's geometry, keeping its id, layer and selection (undoable). False if the id is
    // unknown or the geometry is invalid (for a broken object, a broken geometry is taken: moved, it is still broken).
    // With `xf` (the transform that made the new geometry), the object's frame is transformed too.
    bool replace(ObjectId id, const ON_Geometry& geometry, const ON_Xform* xf = nullptr);
    // Removes and returns the object; the returned object is empty if the id is unknown.
    Object remove(ObjectId id);
    const Object* find(ObjectId id) const;
    const Object* findUuid(const ON_UUID& uuid) const;
    // An object's ID as read from a file (not undoable: for reading).
    void setObjectUuid(ObjectId id, const ON_UUID& uuid);
    const Objects& objects() const { return m_objects; }

    // Sets an object's hidden and locked states (undoable). Hidden or locked objects are deselected.
    bool setState(ObjectId id, bool hidden, bool locked);
    // Card 39N: marks an object as only a reference (and locks it), or not (and unlocks it); undoable.
    bool setReference(ObjectId id, bool on);
    // ---- dimension styles (docs/commands/dim_linear.md): those read from a file, kept to be written back. A dimension's
    // style by its id, DNURBS's own (defaultDimStyle) when it is not one of these.
    const std::vector<std::shared_ptr<const ON_DimStyle>>& dimStyles() const { return m_dimStyles; }
    void setDimStyles(std::vector<std::shared_ptr<const ON_DimStyle>> s) { m_dimStyles = std::move(s); }
    const ON_DimStyle& dimStyle(const ON_UUID& id) const;
    // How a dimension is drawn: its style with its own overrides (a dimension can carry some), DNURBS's own style for a
    // style this document does not have.
    const ON_DimStyle& effectiveDimStyle(const ON_Annotation& a) const;
    // ---- annotation styles (docs/commands/annotation_styles.md). The style list changed as one undo step (inside a
    // command's step, or the window's own); the current style (new annotations in DNURBS's own style take it); the layer
    // new annotations go on (-1: the current layer); hatch patterns sized by the view (Togglehatchscaling).
    void changeDimStyles(std::vector<std::shared_ptr<const ON_DimStyle>> list);
    const ON_UUID& currentDimStyleId() const { return m_currentDimStyle; }
    void setCurrentDimStyle(const ON_UUID& id);
    int dimensionLayer() const { return m_dimensionLayer >= 0 && m_dimensionLayer < int(m_layers.size()) ? m_dimensionLayer : -1; }
    void setDimensionLayer(int layer) { m_dimensionLayer = layer; }
    bool hatchScaledByView() const { return m_hatchByView; }
    void setHatchScaledByView(bool on)
    {
        m_hatchByView = on;
        notify();
    }
    // Whether dimension styles' model space scale applies (a file's setting; on by default).
    // ---- named construction planes (docs/commands/cplane.md, NamedCPlane): saved by name, kept in the file.
    const std::vector<std::pair<std::string, ON_Plane>>& namedCPlanes() const { return m_namedCPlanes; }
    // Saves `plane` as `name` (replacing one of that name).
    void saveCPlane(const std::string& name, const ON_Plane& plane);
    void setNamedCPlanes(std::vector<std::pair<std::string, ON_Plane>> list) { m_namedCPlanes = std::move(list); }
    // ---- named views (docs/commands/named_views.md, NamedView): kept in the file; changing the list is undoable.
    const std::vector<NamedView>& namedViews() const { return m_namedViews; }
    void setNamedViews(std::vector<NamedView> list);
    // ---- linetypes (docs/commands/linetypes.md): the table objects and layers point into. A new document has the
    // standard ones; a file read brings its own table.
    const std::vector<ON_Linetype>& linetypes() const { return m_linetypes; }
    void setLinetypes(std::vector<ON_Linetype> t);
    // Purge (docs/commands/tools_files.md): the table changed as an undoable change (objects and layers already pointing
    // at the new indices).
    void changeLinetypes(std::vector<ON_Linetype> t);
    // The index of the linetype named so (a standard one is added when the table lacks it); -1 for no such.
    int linetypeIndex(const std::wstring& name);
    // The linetype an object is drawn with: its own, otherwise its layer's; null for continuous lines.
    const ON_Linetype* effectiveLinetype(const Object& o) const;
    bool setObjectLinetype(ObjectId id, int linetype);
    // Properties (docs/commands/properties_panel.md): an object's name, and its display colour (UnsetColor: ByLayer).
    bool setObjectName(ObjectId id, const std::string& name);
    bool setObjectColor(ObjectId id, const ON_Color& color);
    // Print width and colour (docs/commands/files_print.md): undoable; 0 / UnsetColor: the layer's.
    bool setObjectPrintWidth(ObjectId id, double mm);
    // Batch 20, render_leftovers card: an object's own display mesh precision (none: the file's); false when unchanged.
    bool setObjectMeshPrecision(ObjectId id, const std::optional<DisplayPrecision>& p);
    bool setObjectPrintColor(ObjectId id, const ON_Color& color);
    // Draw order (docs/commands/draw_order.md): undoable.
    bool setObjectDrawOrder(ObjectId id, int order);
    // User text on the object's attributes (docs/commands/select_keys_more.md): undoable.
    bool setObjectUserStrings(ObjectId id, std::vector<std::pair<std::string, std::string>> strings);
    // Hyperlink (docs/commands/scripting_extensions.md): undoable; empty url for none.
    bool setObjectHyperlink(ObjectId id, const std::string& url, const std::string& description);
    // 2026-12-30 (core/FileLook.h): the file's material and mappings on an object (`xf`: it is a copy moved so), and the
    // file's tables they are in.
    bool setObjectFileLook(ObjectId id, const std::shared_ptr<const FileLook>& look, const ON_Xform* xf = nullptr);
    const std::shared_ptr<const FileAssets>& fileAssets() const { return m_fileAssets; }
    void setFileAssets(std::shared_ptr<const FileAssets> a) { m_fileAssets = std::move(a); }
    // SetObjectDisplayMode (docs/commands/display_modes_more.md): undoable; empty for the viewport's mode.
    bool setObjectDisplayMode(ObjectId id, const std::string& mode);
    // Batch 32C: an object's tags (lower-cased, trimmed, each once; undoable), its faces' labels (an empty label takes
    // the face's off), and where it came from (read from a file). False when nothing changed.
    bool setObjectTags(ObjectId id, std::vector<std::string> tags);
    bool setFaceLabels(ObjectId id, std::map<int, FaceLabel> labels);
    bool setObjectMadeBy(ObjectId id, std::shared_ptr<const MadeBy> madeBy);
    // Card 60A: its faces' names as read from a file (not stamped over when the step ends); false when unchanged.
    bool setObjectPartNames(ObjectId id, std::shared_ptr<const PartNames> names);
    // Card 62A (core/Modifiers.h): the object's modifier stack and its geometry set together (`geometry` null: kept), as
    // one undoable change. A stack of null takes the stack off (the geometry stays: baked).
    bool setObjectModifiers(ObjectId id, std::shared_ptr<const ModifierStack> stack, std::shared_ptr<const ON_Geometry> geometry);
    // Card 63A (core/Pattern.h): the object's pattern piece data (null: not a piece any more), undoable.
    bool setObjectPattern(ObjectId id, std::shared_ptr<const PatternPiece> piece);
    // Card 60A: what the open step did to a solid's faces (a push, a move, an offset, a shell), so their names follow
    // them (core/PartNames.h); merged with what the step said before. Forgotten when the step ends.
    void notePartHint(ObjectId id, const PartHint& hint);
    // Batch 32C: what the open step's command gave (typed lines, options, picks): kept with what the step makes when it
    // ends (endUndo stamps every new object's MadeBy, and adds the step's name to every changed object's changedBy).
    void setStepDetails(StepDetails d) { m_stepDetails = std::move(d); }
    // Whether any object has a display mode of its own (the viewports then look at each one).
    bool anyObjectDisplayMode() const;
    // A copy takes its original's linetype, name and colour (Copy, Array, the gumball's copies).
    void copyAttributes(ObjectId to, int linetype, const std::string& name, const ON_Color& color)
    {
        setObjectLinetype(to, linetype);
        setObjectName(to, name);
        setObjectColor(to, color);
    }
    // The colour an object is drawn in: its own, otherwise its layer's.
    ON_Color displayColor(const Object& o) const;
    // Whether linetypes are drawn (Togglelinetypedisplay); off: every line solid.
    bool linetypeDisplay() const { return m_linetypeDisplay; }
    void setLinetypeDisplay(bool on)
    {
        m_linetypeDisplay = on;
        m_linetypeDisplayIn.clear();
        notify();
    }
    // LinetypeDisplay (docs/commands/clipping_drawings.md): one viewport (by its id) set apart from the rest; drawn with
    // linetypes when this says so (the document's switch for the viewports not set apart). Not saved; not undoable.
    bool linetypeDisplayIn(const ON_UUID& viewport) const
    {
        for (const auto& [id, on] : m_linetypeDisplayIn)
            if (id == viewport) return on;
        return m_linetypeDisplay;
    }
    void setLinetypeDisplayIn(const ON_UUID& viewport, bool on)
    {
        for (auto& [id, v] : m_linetypeDisplayIn)
            if (id == viewport) {
                v = on;
                notify();
                return;
            }
        m_linetypeDisplayIn.push_back({viewport, on});
        notify();
    }
    // ---- hatch patterns (docs/commands/hatch.md): a hatch names its pattern by its index here. A new document has the
    // standard ones; a file read brings its own table.
    const std::vector<ON_HatchPattern>& hatchPatterns() const { return m_hatchPatterns; }
    void setHatchPatterns(std::vector<ON_HatchPattern> p);
    // The pattern at `index` (Solid when there is none).
    const ON_HatchPattern& hatchPattern(int index) const;
    // The index of the pattern named so (one of the standard ones is added when the table lacks it); -1 for no such.
    int hatchPatternIndex(const std::wstring& name);
    bool modelSpaceAnnotationScaling() const { return m_annotationScaling; }
    void setModelSpaceAnnotationScaling(bool on) { m_annotationScaling = on; }
    // ---- groups (docs/commands/group.md)
    // Sets an object's groups (undoable).
    bool setGroups(ObjectId id, std::vector<GroupRef> groups);
    int newGroupId() { return ++m_groupSeq; }
    // "Group01", "Group02" ...: the first such name no group has.
    std::string newGroupName() const;
    // The objects in a group, in document order.
    std::vector<ObjectId> groupMembers(int group) const;
    // Every group (each once), in order of first appearance.
    std::vector<GroupRef> groups() const;
    // `ids` and the selectable members of each one's outermost group (picking a member picks its group).
    std::vector<ObjectId> withGroups(const std::vector<ObjectId>& ids) const;
    // After copying (original, copy) pairs made together: the copies get groups of their own, built
    // like the originals' (each original group becomes one new group, newly named).
    void copyGroups(const std::vector<std::pair<ObjectId, ObjectId>>& copies);

    // ---- viewports (docs/commands/clipping_planes.md): the lasting ids of the window's four viewports, in its order (Top,
    // Perspective, Front, Right), which clipping planes name. New ones for each document; a file with views brings its own.
    const std::vector<ON_UUID>& viewportIds() const { return m_viewportIds; }
    void setViewportIds(std::vector<ON_UUID> ids) { m_viewportIds = std::move(ids); }
    // The viewports' views as the window last gave them (before saving), written to the file with the ids above.
    const std::vector<ON_3dmView>& viewportViews() const { return m_viewportViews; }
    void setViewportViews(std::vector<ON_3dmView> v) { m_viewportViews = std::move(v); }
    // ---- blocks (docs/commands/blocks.md). Changing the table is undoable.
    const std::vector<BlockDefinition>& blocks() const { return m_blocks; }
    const BlockDefinition* block(const ON_UUID& id) const;
    const BlockDefinition* blockNamed(const std::string& name) const;  // any case
    void setBlocks(std::vector<BlockDefinition> table);
    // Adds the definition, or replaces the one with its id.
    void setBlock(const BlockDefinition& def);
    // Goes up whenever the table changes (drawing caches key on it).
    unsigned blocksVersion() const { return m_blocksVersion; }
    // BlockEdit (in place): while it runs, the objects made from the definition (and anything added meanwhile: ids from
    // `firstId` on) are the only ones that can be picked; the others are drawn faded and the instance being edited is
    // not drawn. `undoMark`: how many undo steps there were before it began.
    struct BlockEditState {
        ObjectId instance = 0;
        ON_UUID block = ON_nil_uuid;
        ON_Xform xf = ON_Xform::IdentityTransformation;
        ObjectId firstId = 0;
        size_t undoMark = 0;
        std::map<ObjectId, std::pair<bool, bool>> byParent;  // members' "by parent" colour and linetype, by object
    };
    const std::optional<BlockEditState>& blockEdit() const { return m_blockEdit; }
    void setBlockEdit(std::optional<BlockEditState> s)
    {
        m_blockEdit = std::move(s);
        notify();
    }
    // Inside the block being edited (picked and drawn as usual); false when no BlockEdit runs.
    bool inBlockEdit(const Object& o) const { return m_blockEdit && o.id >= m_blockEdit->firstId; }
    // Drawn faded: a BlockEdit runs and the object is not part of it.
    bool fadedForBlockEdit(const Object& o) const
    {
        return (m_blockEdit && o.id < m_blockEdit->firstId) || (m_sketchGroupEdit && o.id != m_sketchGroupEdit && find(m_sketchGroupEdit)) ||
               m_stepFaded.count(o.id) != 0;  // batch 23, bricks card: BricksSteps' layers below
    }
    // ---- batch 23, bricks card (docs/commands/bricks.md): BricksSteps shows one layer of bricks at a time: the layers above
    // hidden, the ones below faded (as for BlockEdit). Not part of the undo history; cleared when BricksSteps ends.
    void setStepView(std::set<ObjectId> hidden, std::set<ObjectId> faded)
    {
        m_stepHidden = std::move(hidden);
        m_stepFaded = std::move(faded);
        notify();
    }
    bool stepHidden(ObjectId id) const { return m_stepHidden.count(id) != 0; }
    // BalloonLab (docs/commands/balloon.md, 修正 2026-12-27): the converted balloons it is working on again, not shown as
    // objects meanwhile (the lab draws them). Not part of the undo history; cleared when the lab ends.
    void setLabHidden(std::set<ObjectId> ids)
    {
        if (ids == m_labHidden) return;
        m_labHidden = std::move(ids);
        notify();
    }
    // The same when the command is dropped (another command, closing the window): the window is not told, the next
    // drawing sees the change.
    void clearLabHidden()
    {
        if (m_labHidden.empty()) return;
        m_labHidden.clear();
        ++m_changeCount;
    }
    const std::set<ObjectId>& labHidden() const { return m_labHidden; }
    // SketchEditGroup (docs/commands/sketch_groups_paint.md): the Sketch group being edited (0: none). The rest of the model
    // is drawn faded and cannot be picked (as for BlockEdit); drawing goes into the group. Not part of the undo history.
    std::uint64_t sketchGroupEdit() const { return m_sketchGroupEdit && find(m_sketchGroupEdit) ? m_sketchGroupEdit : 0; }
    void setSketchGroupEdit(std::uint64_t id)
    {
        if (id == m_sketchGroupEdit) return;
        m_sketchGroupEdit = id;
        notify();
    }
    // Faces and edges of Sketch objects picked on their own (single, double and triple clicks on a Sketch object): by
    // their index in the model read from the object's geometry, so only while that geometry stays (an edit drops them).
    struct SketchPart {
        std::uint64_t id = 0;
        int kind = 0;  // 0 an edge, 1 a face
        int index = -1;
        auto operator<=>(const SketchPart&) const = default;
    };
    void setSketchParts(const std::vector<SketchPart>& parts);
    std::vector<SketchPart> sketchParts() const;
    // ---- batch 16, fillet_drag card (docs/commands/fillet_drag.md): polysurface edges picked on their own (Ctrl+Shift
    // click with no command running), for FilletEdge and ChamferEdge to start with: (object, index into its m_E). Kept only
    // while that object's geometry stays (an edit drops them); cleared with the selection.
    void setEdgeParts(const std::vector<std::pair<ObjectId, int>>& edges);
    std::vector<std::pair<ObjectId, int>> edgeParts() const;
    // ---- batch 25, direct_pick_drag card (docs/commands/direct_pick_drag.md): polysurface faces picked on their own
    // (Ctrl+Shift click, or a click in the Face or Edge mode), dragged with the gumball: (object, index into its m_F). Kept only while that
    // object's geometry stays; cleared with the selection.
    void setFaceParts(const std::vector<std::pair<ObjectId, int>>& faces);
    std::vector<std::pair<ObjectId, int>> faceParts() const;
    // ---- batch 30C (docs/commands/ai_native_schema.md): a mesh's faces picked on their own (Ctrl+Shift click with no
    // command running, or select_parts): (object, index into its m_F). Delete and DeleteMeshFaces delete only them,
    // ExtractMeshFaces starts with them. Kept only while that object's geometry stays; cleared with the selection.
    void setMeshFaceParts(const std::vector<std::pair<ObjectId, int>>& faces);
    std::vector<std::pair<ObjectId, int>> meshFaceParts() const;
    ObjectId nextObjectId() const { return m_nextId; }
    // How many undo steps there are, counted from the document's start: card UNDO1's dropped oldest steps still count, so
    // a mark taken from it (BlockEdit, a plan, a script) stays on the same step after older ones are dropped.
    size_t undoCount() const { return m_undo.size() + m_undoDropped; }
    // The undo steps made since `mark` merged into one named `name` (BlockEdit is one step).
    void mergeUndoSince(size_t mark, const std::string& name);
    // The undo steps made since `mark` taken back and dropped (a BlockEdit given up).
    void rollbackUndoSince(size_t mark);
    // Batch 31A (docs/commands/ai_native_plan_check.md): MCP's plan keeps a copy of the whole document (a plain copy: the
    // geometry is shared, it never changes once added) and puts it back after a preview or a failed plan: objects, ids,
    // layers, selection, the undo and redo history, everything as it was. The window is told (one change).
    void restoreFrom(const Document& copy);
    // Card PERF-DWG (docs/commands/dwg_import.md): a model read on its own (a DXF or DWG opened) becomes this one, as
    // a file read does (its own history only: undo starts empty; the viewports keep their ids), with no file in between.
    // The window is told once.
    void adoptFrom(Document&& other);
    // ---- card 60C (core/Revision.h): the document's revision, up by one at every change (an undo step kept, undo, redo,
    // steps taken back, a new or opened file); restoreFrom puts it back with the content. Card 60A's entry point:
    // revision() the number, revisions() what changed after a given one, bumpRevision() a change made outside an undo
    // step. setChangeByAi: asked at each change whether an AI client made it (the window: a request through MCP).
    unsigned long revision() const { return m_revisions.current(); }
    const RevisionLog& revisions() const { return m_revisions; }
    void bumpRevision(const std::string& what, int objects = 0);
    void setChangeByAi(std::function<bool()> byAi) { m_changeByAi = std::move(byAi); }
    // Card 77K: changes kept outside the undo history counted as revisions too: BalloonLab's balloons, the guides, the
    // node graph (its edits and its own undo), the named selections, positions, snapshots, notes and linetype scale,
    // the layer states and the hide sets. The window calls noteOutsideChanges() after each command, before and after each
    // control request and after each node graph edit: what changed since the last call takes the revision up by one,
    // named after it ("guides, node graph"); true when it did. markOutsideState() takes the state as it is without
    // counting (a file read, a restore).
    bool noteOutsideChanges();
    void markOutsideState();

    // Isolate: the objects it hid, for Unisolate to show again (not part of the undo history).
    std::vector<ObjectId>& isolated() { return m_isolated; }
    // IsolateLock (docs/commands/layer_tools.md): the objects it locked, for UnisolateLock to unlock again (only those).
    std::vector<ObjectId>& isolateLocked() { return m_isolateLocked; }
    // Card B-A (docs/commands/buttons_finish.md): the objects hidden into a named set (Hide A, Hide C on the Visibility
    // toolbar), for Show A / Show C to show again (only those). Not in the undo history; card 36C: saved in the 3dm (a
    // document user string DNURBS.HideSets naming the objects by their ids) and read back on open.
    std::map<std::string, std::vector<ObjectId>>& hideSets() { return m_hideSets; }
    const std::map<std::string, std::vector<ObjectId>>& hideSets() const { return m_hideSets; }
    // LayerStateManager: the saved layer states (not part of the undo history; restoring one is a layer change).
    std::vector<LayerState>& layerStates() { return m_layerStates; }
    const std::vector<LayerState>& layerStates() const { return m_layerStates; }
    // Batch 18, balloon card, 修正 2026-11-17 (docs/commands/balloon.md): BalloonLab's balloons not converted yet, as a
    // DONG BALLOON LAB scene (JSON); kept in the file (DNURBS.BalloonLab), not part of the undo history. `notify` false
    // while a drag goes on (the window is told once it ends).
    const std::string& balloonLab() const { return m_balloonLab; }
    void setBalloonLab(std::string json, bool notifyChange = true)
    {
        m_balloonLab = std::move(json);
        if (notifyChange) notify();
    }
    // 修正 2026-12-29 (the user: balloons could not be undone). Convert empties the lab as part of the open undo step: its
    // undo puts `was` (the lab's balloons as they were converted) back beside what the lab has got since, and
    // takeBalloonLabReturned() says so once (the window opens the lab again, else nothing of them would be seen).
    void convertBalloonLab(std::string was);
    bool takeBalloonLabReturned() { return std::exchange(m_balloonLabReturned, false); }
    // Whether the next redo converts the lab again. Such a redo is only for the very balloons that were converted:
    // changed since, there is nothing to redo.
    bool redoConvertsBalloonLab() const;
    // The lab as it was left, its undo and redo with it (core/BalloonLab.h): the next BalloonLab goes on from there.
    const std::shared_ptr<const BalloonLabSession>& balloonLabSession() const { return m_balloonLabSession; }
    void setBalloonLabSession(std::shared_ptr<const BalloonLabSession> s) { m_balloonLabSession = std::move(s); }

    // ---- batch 19, curve_guides_uv card (docs/commands/curve_guides_uv.md): guides (AddGuide), infinite construction lines
    // through `from` along `to - from`, drawn dashed in every viewport and snapped to (Near, Int, Perp). Kept in the file
    // (DNURBS.Guides), not objects, not part of the undo history.
    const std::vector<ON_Line>& guides() const { return m_guides; }
    void setGuides(std::vector<ON_Line> g, bool notifyChange = true)
    {
        m_guides = std::move(g);
        if (notifyChange) notify();
    }

    // ---- card 39I (docs/commands/callout.md): callouts, notes put in the scene; not objects. Kept in the file
    // (DNURBS.Callouts). setCallouts is part of the open undo step; changeCallouts makes its own step named `step` when
    // none is open (each add, text, kind, done, delete, region drag is one step). putCallouts: no undo (reading a file).
    const CalloutSet& callouts() const { return m_callouts; }
    unsigned calloutsVersion() const { return m_calloutsVersion; }
    void setCallouts(CalloutSet s);
    void changeCallouts(CalloutSet s, const std::string& step);
    // Card 39X3 (batch39_plan.md): one document text (core/NamedItems' documentText; the storyboard's DNURBS.Storyboard)
    // changed as an undoable change: part of the open undo step, or its own step named `step` when none is open. An empty
    // value removes the key. Nothing is recorded when the value is already so.
    void changeDocumentText(const std::string& key, const std::string& value, const std::string& step);
    // Card 39X4: the storyboard's checkpoints. setFrameCheckpoints is part of the open undo step (undoing a frame_done takes
    // its checkpoint away again); with none open it is no undo step. putFrameCheckpoints: no undo (reading a file). A new or
    // opened document has none.
    const FrameCheckpoints& frameCheckpoints() const { return m_frameCheckpoints; }
    void setFrameCheckpoints(FrameCheckpoints c);
    void putFrameCheckpoints(FrameCheckpoints c) { m_frameCheckpoints = std::move(c); }
    // Card 39X4: the whole layer table and the current layer put back as they were (part of the open undo step); objects
    // keep their layer indices.
    void changeLayerTable(std::vector<Layer> layers, int currentLayer);
    // Card 39X4: an object id no object has nor will get (for objects kept outside the model, put back later).
    ObjectId reserveObjectId() { return m_nextId++; }
    void putCallouts(CalloutSet s)
    {
        m_callouts = std::move(s);
        ++m_calloutsVersion;
        notify();
    }

    // ---- Card panels_named (docs/commands/panels_named.md): named selections and positions, snapshots, notes, document
    // text, the linetype scale; kept in the file (core/NamedItems). Saving them is no undo step.
    NamedItems& named() { return m_named; }
    const NamedItems& named() const { return m_named; }

    // ---- Card document_settings (docs/commands/document_settings.md): the file's settings as one value (units, tolerances,
    // display mesh, annotation scaling, linetype scales, notes, location), changed as one undoable change; the ones kept
    // nowhere else (DocExtras), set without undo when a file is read. Implemented in core/DocSettings.cpp.
    DocSettings settings() const;
    void changeSettings(const DocSettings& s);
    const DocExtras& docExtras() const { return m_docExtras; }
    void setDocExtras(const DocExtras& e) { m_docExtras = e; }
    // ---- Batch 21, nodes card (docs/commands/nodes.md): the node graph as its JSON text (core/nodes/NodeFile.h), kept in
    // the file as the document user string DNURBS.NodeGraph. Not in the undo history (the graph has its own).
    // Card NODEDRAG: while a node's value is dragged the editor writes the text later; it leaves here how to write it
    // now, and reading the text does so first (saving mid-drag saves the value being dragged). A copy of the document
    // does not take it over.
    const std::string& nodeGraph() const
    {
        if (m_nodeGraphPending.flush) std::exchange(m_nodeGraphPending.flush, {})();
        return m_nodeGraph;
    }
    void setNodeGraph(std::string json) { m_nodeGraph = std::move(json); }
    void setNodeGraphPending(std::function<void()> flush) { m_nodeGraphPending.flush = std::move(flush); }

    // ---- what is shown and what can be picked
    // Shown: on a visible layer and not hidden (or hidden while ShowSelected reveals them).
    bool isVisible(const Object& o) const;
    // Only shown objects on unlocked layers that are not locked themselves can be selected. While hidden
    // or locked objects are revealed for picking (ShowSelected, UnlockSelected), only those can.
    // Shown, not locked, on a shown and unlocked layer, and of a kind DNURBS shows (canShow).
    bool isSelectable(const Object& o) const;
    enum class Reveal { None, Hidden, Locked };
    void setReveal(Reveal r);
    Reveal reveal() const { return m_reveal; }

    // ---- selection (not part of the undo history)
    // Adds these to the selection as one batch (a box, or several picked at once).
    void selectBatch(const std::vector<ObjectId>& ids);
    // The selected objects in the order they were selected, each with the number of the batch it came in
    // (one click is a batch of one; a box is one batch). Objects whose order is unknown come first, -1.
    std::vector<std::pair<ObjectId, long>> selectionOrder() const;
    bool isSelected(ObjectId id) const { return m_selected.count(id) != 0; }
    void select(ObjectId id, bool on = true);
    void setSelection(const std::vector<ObjectId>& ids);
    void clearSelection();
    std::vector<ObjectId> selected() const;
    // Batch 32C: how many times the selection was read (selected, selectionOrder), so the command runner can tell
    // whether a command took the selection it started with (it is then what the result was made from).
    unsigned long selectionReads() const { return m_selectionReads; }
    // SelPrev (docs/commands/select_last_prev_name.md): the selection as it was before it was last cleared or replaced as
    // a whole (picking one more or one fewer does not count).
    const std::vector<ObjectId>& previousSelection() const { return m_prevSelection; }
    // SelLast: what the last command that changed objects made or changed (still there); empty after an undo or redo.
    const std::vector<ObjectId>& lastResult() const { return m_lastResult; }  // in document order
    // Card 37B: true while nothing has selected or deselected anything since the last command that changed objects ended
    // (what is selected now is what that command left selected, not a choice made since). Sweep1 asks for its rail then.
    bool selectionLeftByLastCommand() const { return m_selTouch == m_selTouchAtResult; }

    // ---- direction shown with ShowDir (not part of the undo history or the file)
    bool showDir(ObjectId id) const { return m_showDir.count(id) != 0; }
    void setShowDir(ObjectId id, bool on);
    std::vector<ObjectId> objectsWithShowDir() const;  // existing objects only, in document order

    // ---- edges kept shown after ShowEdges (Keep=Yes) until ShowEdgesOff (docs/commands/edge_trim_repair.md; not part
    // of the undo history or the file). kind: 0 naked, 1 non-manifold, 2 all; -1 turns it off.
    int showEdgesKind(ObjectId id) const
    {
        auto it = m_showEdges.find(id);
        return it == m_showEdges.end() ? -1 : it->second;
    }
    void setShowEdges(ObjectId id, int kind);
    std::vector<ObjectId> objectsWithShowEdges() const;  // existing objects only, in document order

    // ---- zebra stripes (docs/commands/zebra.md; not part of the undo history or the file)
    bool zebra(ObjectId id) const { return m_zebra.count(id) != 0; }
    void setZebra(ObjectId id, bool on);
    void allZebraOff();
    std::vector<ObjectId> objectsWithZebra() const;  // existing objects only, in document order
    bool anyZebra() const { return !objectsWithZebra().empty(); }
    bool zebraHorizontal() const { return m_zebraHorizontal; }
    int zebraWidth() const { return m_zebraWidth; }  // 0 thin, 1 medium, 2 thick
    void setZebraStyle(bool horizontal, int width);
    // ---- batch 19, analysis_annotation card (docs/commands/analysis_annotation.md): EMap, an environment reflected in
    // the object instead of stripes. Drawn by the zebra pass (an EMap object is a zebra object marked so): turning zebra
    // on clears the mark, ZebraOff leaves EMap objects alone, EMapOff turns only them off. Style: 0 Studio, 1 Horizon.
    bool emap(ObjectId id) const { return m_emap.count(id) != 0 && m_zebra.count(id) != 0; }
    void setEMap(ObjectId id, bool on);
    void allEMapOff();
    std::vector<ObjectId> objectsWithEMap() const;  // existing objects only, in document order
    bool anyEMap() const { return !objectsWithEMap().empty(); }
    int emapStyle() const { return m_emapStyle; }
    void setEMapStyle(int style);

    // ---- curvature colours (docs/commands/curvature_analysis.md; not part of the undo history or the file). An object
    // shows either these or zebra stripes: turning one on turns the other off.
    bool curvatureAnalysis(ObjectId id) const { return m_curvatureAnalysis.count(id) != 0; }
    void setCurvatureAnalysis(ObjectId id, bool on);
    void allCurvatureAnalysisOff();
    std::vector<ObjectId> objectsWithCurvatureAnalysis() const;  // existing objects only, in document order
    bool anyCurvatureAnalysis() const { return !objectsWithCurvatureAnalysis().empty(); }
    int curvatureAnalysisStyle() const { return m_curvatureStyle; }  // CurvatureStyle
    void setCurvatureAnalysisStyle(int style);
    // The colour range; `typed` once the user gave it (then it is no longer worked out again).
    double curvatureRangeMin() const { return m_curvatureMin; }
    double curvatureRangeMax() const { return m_curvatureMax; }
    bool curvatureRangeTyped() const { return m_curvatureRangeTyped; }
    void setCurvatureRange(double lo, double hi, bool typed);

    // ---- draft angle colours (docs/commands/draft_angle.md; not part of the undo history or the file). An object shows
    // one of these, the curvature colours or zebra stripes: turning one on turns the others off.
    bool draftAngleAnalysis(ObjectId id) const { return m_draftAngle.count(id) != 0; }
    void setDraftAngleAnalysis(ObjectId id, bool on);
    void allDraftAngleAnalysisOff();
    std::vector<ObjectId> objectsWithDraftAngleAnalysis() const;  // existing objects only, in document order
    bool anyDraftAngleAnalysis() const { return !objectsWithDraftAngleAnalysis().empty(); }
    // The pull direction (unit) and the colour range in degrees: red below `lo`, green above `hi`.
    const ON_3dVector& draftDirection() const { return m_draftDirection; }
    double draftMin() const { return m_draftMin; }
    double draftMax() const { return m_draftMax; }
    void setDraftStyle(const ON_3dVector& direction, double lo, double hi);

    // ---- thickness colours (docs/commands/thickness.md; not part of the undo history or the file). One of zebra,
    // curvature, draft angle and thickness per object.
    bool thicknessAnalysis(ObjectId id) const { return m_thickness.count(id) != 0; }
    void setThicknessAnalysis(ObjectId id, bool on);
    void allThicknessAnalysisOff();
    std::vector<ObjectId> objectsWithThicknessAnalysis() const;
    bool anyThicknessAnalysis() const { return !objectsWithThicknessAnalysis().empty(); }
    double thicknessMin() const { return m_thicknessMin; }
    double thicknessMax() const { return m_thicknessMax; }
    void setThicknessRange(double lo, double hi);

    // ---- curvature graph (docs/commands/curvature_graph.md; not part of the undo history or the file)
    struct CurvatureGraphStyle {
        double scale = 100;  // percent
        int density = 2;     // 1 to 10
        bool hair = true;    // the teeth as well as the line through their tips
        int surface = 0;     // lines on surfaces: 0 both directions, 1 along U, 2 along V
    };
    bool curvatureGraph(ObjectId id) const { return m_curvatureGraph.count(id) != 0; }
    void setCurvatureGraph(ObjectId id, bool on);
    void allCurvatureGraphOff();
    std::vector<ObjectId> objectsWithCurvatureGraph() const;  // existing objects only, in document order
    const CurvatureGraphStyle& curvatureGraphStyle() const { return m_curvatureGraphStyle; }
    void setCurvatureGraphStyle(const CurvatureGraphStyle& style);
    // Shared by every object shown, so tooth heights compare; set once when the graph is first turned on.
    double curvatureGraphFactor() const { return m_curvatureGraphFactor; }
    void setCurvatureGraphFactor(double factor);

    // ---- control points (shown with PointsOn; not part of the undo history or the file)
    bool pointsOn(ObjectId id) const { return m_pointsOn.count(id) != 0; }
    void setPointsOn(ObjectId id, bool on);
    void allPointsOff();
    std::vector<ObjectId> objectsWithPointsOn() const;  // existing objects only, in document order
    bool anyPointsOn() const { return !objectsWithPointsOn().empty(); }
    bool isPointSelected(ObjectId id, int index) const { return m_selectedPoints.count({id, index}) != 0; }
    void selectPoint(ObjectId id, int index, bool on = true);
    void clearPointSelection();
    // Selected control points per object (existing objects with points on only), indices sorted.
    std::map<ObjectId, std::vector<int>> selectedPoints() const;
    bool hasSelectedPoints() const { return !selectedPoints().empty(); }
    // Control points hidden with HidePt (docs/commands/point_stepping.md): not drawn, picked or snapped to. Kept for this
    // session only (not in the file or the undo history); all shown again once the object's number of control points
    // changes (Rebuild, inserting a knot ...).
    bool isPointHidden(ObjectId id, int index) const;
    // Hides a control point (and takes it out of the selection).
    void hidePoint(ObjectId id, int index);
    // Shows an object's hidden control points again; gives the ones that were hidden, sorted.
    std::vector<int> showPoints(ObjectId id);
    bool hasHiddenPoints(ObjectId id) const;

    // ---- SubD parts picked on their own (docs/commands/subd_select.md; not in the undo history or the file). Their
    // control points count as selected points (selectedPoints), so Move, Rotate, Scale and the gumball move them.
    // Cleared with the point selection.
    void selectSubDPart(const SubDPart& part, bool on = true);
    void setSubDParts(const std::vector<SubDPart>& parts);
    bool isSubDPartSelected(const SubDPart& part) const { return m_subdParts.count(part) != 0; }
    // The picked parts of existing SubD objects that still have them.
    std::vector<SubDPart> subdParts() const;
    bool hasSubDParts() const { return !subdParts().empty(); }

    // ---- batch 18, sculpt card (docs/commands/sculpt.md). Puts `g` in as the object's geometry as it is (no copy, no
    // validity check, nothing recorded for undo): a brush changing an object at every mouse move. False when there is no
    // such object.
    bool swapGeometry(ObjectId id, std::shared_ptr<const ON_Geometry> g);
    // Records in the open undo step that some of the object's points changed (the geometry is already changed): the
    // step keeps only `delta`, not a copy of the object.
    void recordPointsDelta(ObjectId id, std::shared_ptr<const PointsDelta> delta);
    // About how much memory the latest undo step keeps of its own: a point change's points, and the old geometry of
    // objects changed or removed (0 when there is no step).
    size_t lastUndoBytes() const;

    // ---- undo
    // A command's changes form one undo step: begin when it starts, end when it finishes.
    // Changes made outside a step are not undoable. A new step clears the redo history.
    void beginUndo(const std::string& name);
    void endUndo();     // keeps the step if it changed anything
    void cancelUndo();  // reverts the step's changes and drops it (a cancelled command)
    // Card 52C: changes made by `change` (a structure redrawn a second after the form changed) joined to the latest undo
    // step, so one undo takes the form's change and what followed it together. Only when no step is open and nothing
    // was undone since (else it is a step of its own named `name`). Step-end hooks do not run again for it.
    void joinLastUndo(const std::string& name, const std::function<void()>& change);
    bool recording() const { return m_recording; }
    // Card SK-ROUND: the objects the open undo step changed or added that are still there, each with its geometry before
    // the step (null: added in it), and the step's name. Empty when no step is open.
    std::vector<std::pair<ObjectId, std::shared_ptr<const ON_Geometry>>> openStepObjects() const;
    std::string openStepName() const { return m_recording ? m_current.name : std::string(); }
    // Batch 23, plugins card (docs/commands/plugins.md): while held (a plugin's run), a step begun inside the open one
    // joins it: begin, end and cancel inside do nothing, so the commands a plugin runs are part of its one step.
    void holdUndo(bool on) { m_undoHeld = on; m_heldDepth = 0; }
    bool canUndo() const { return !m_undo.empty(); }
    bool canRedo() const { return !m_redo.empty() && !redoLabChanged(); }
    std::string undoName() const { return m_undo.empty() ? std::string() : m_undo.back().name; }
    std::string redoName() const { return m_redo.empty() ? std::string() : m_redo.back().name; }
    bool undo();
    bool redo();
    // Card MEM1: the history let go of, and with it the caches of the geometry only it kept (display meshes, wires ...).
    void clearUndo();
    // Card MEM1: about how much memory the geometry kept only by the undo and redo steps takes (not in the model now);
    // `objects`: how many such objects' copies.
    size_t undoBytes(size_t* objects = nullptr) const;
    // ---- Card UNDO1 (docs/commands/batch59_curved_architecture.md, UNDO1 撤销内存上限): a cap on the memory the undo
    // history keeps of its own (geometry no longer in the model, sculpt points; as undoBytes counts it). When a new step
    // takes it over the cap, the oldest steps go until it is under (never the newest step; not past an open BlockEdit's
    // start). 0: no limit. One cap for the whole program (Settings > General); 500 MB by default.
    static size_t undoMemoryCap();
    static void setUndoMemoryCap(size_t bytes);
    static constexpr size_t kDefaultUndoMemoryCap = size_t(500) << 20;
    // The latest dropping: how many steps went, the history's own bytes before and after; `seq` grows with each dropping
    // (program-wide), so a window tells each once.
    struct UndoDrop {
        size_t steps = 0, bytesBefore = 0, bytesAfter = 0;
        unsigned long seq = 0;
    };
    const UndoDrop& lastUndoDrop() const { return m_lastDrop; }
    size_t undoStepsDropped() const { return m_undoDropped; }  // in all, since the document started (or was cleared)
    // About how much the undo steps keep of their own, as worked out when each was made (cheap; undoBytes is exact).
    size_t undoBytesQuick() const;
    // The cap applied now (endUndo does it after each new step); the number of steps dropped. Caches of the geometry let
    // go are released and the window told (one change).
    size_t enforceUndoCap();
    // ---- Card undo_edit_more (docs/commands/undo_edit_more.md). The names of the undo steps, the latest first, and of
    // the redo steps, the next first (UndoMultiple's list).
    std::vector<std::string> undoNames() const;
    std::vector<std::string> redoNames() const;
    // UndoSelected: the latest undo step that changed `id`. False when none did. `existed`: whether the object was there
    // before that step; `before`: it as it was then (when it existed); `stepName`: the step's name.
    bool objectBeforeLastChange(ObjectId id, bool& existed, Object& before, std::string& stepName) const;
    // EditPtOn: an object whose shown points (PointsOn's) are its edit points, the points on a curve its control points
    // pull at (not in the file or the undo history). PointsOn and PointsOff turn it off again.
    bool editPointsOn(ObjectId id) const { return m_editPoints.count(id) != 0 && m_pointsOn.count(id) != 0; }
    void setEditPointsOn(ObjectId id, bool on);

    // ---- page layouts (batch 14, layouts_details card, docs/commands/layouts_details.md). The pages in their tab order;
    // changing the list is undoable (inside a command's step).
    const std::vector<Page>& pages() const { return m_pages; }
    const Page* page(const ON_UUID& id) const;
    void setPages(std::vector<Page> list);
    // The page shown (nil: the model) and the detail on it being worked in (0: none). Not in the undo history or the
    // file; a page or detail that is gone reads as none.
    ON_UUID currentPage() const;
    void setCurrentPage(const ON_UUID& id);
    ObjectId activeDetail() const;
    void setActiveDetail(ObjectId detail);
    // The space worked in or drawn: the model (page nil), a page, or the model through one of a page's details.
    struct Space {
        ON_UUID page = ON_nil_uuid;
        ObjectId detail = 0;
    };
    // The space of the viewport being drawn while one is set (a page or a detail draws itself in its own), otherwise
    // the current page and detail.
    Space space() const;
    void setDrawingSpace(std::optional<Space> s) const { m_drawingSpace = s; }  // drawing state only
    // Card 51C (core/DesignOptions.h): while one design option is drawn alone (the side-by-side window), these layers are
    // shown or hidden whatever their own and their parents' switches. Drawing state only (set round a capture).
    struct LayerOverride {
        std::set<int> show, hide;
        std::set<ObjectId> hideObjects;  // these objects not drawn either
    };
    void setDrawingLayerOverride(std::optional<LayerOverride> o) const { m_layerOverride = std::move(o); }
    // Whether an object belongs in the space: the model's objects in the model and in a detail (but those hidden in that
    // detail or on a layer hidden there); a page's objects (and details) on that page only.
    bool inSpace(const Object& o) const;
    // Moves an object to a page's space (nil: the model), undoable.
    bool setObjectSpace(ObjectId id, const ON_UUID& page);
    // ShowSelectedInDetail: while on, the objects hidden in the active detail are shown there and only they can be picked.
    bool detailReveal() const { return m_detailReveal; }
    void setDetailReveal(bool on);
    // Whether the model object is hidden in that detail (by itself or by its layer).
    bool hiddenInDetail(const Object& o, ObjectId detail) const;

    // Called after every change, so views can redraw.
    void setChangedCallback(std::function<void()> cb) { m_changed = std::move(cb); }
    // Batch 27B (docs/commands/mcp_ai_modeling.md): how many changes so far (each notify, held or not), so the command
    // runner can tell whether a typed Name=Value did something.
    unsigned long changeCount() const { return m_changeCount; }
    // Batch 23, bricks card: while held, changes are told to the window once, when the last hold ends (Bricks adds
    // hundreds of objects, each with several settings; the window's refresh each time took seconds).
    void holdNotify(bool hold)
    {
        if (hold) {
            ++m_notifyHold;
        } else if (m_notifyHold > 0 && --m_notifyHold == 0 && m_notifyMissed) {
            m_notifyMissed = false;
            notify();
        }
    }

    // Replace the whole content (used when opening a file).
    void reset(std::vector<Layer> layers, int currentLayer);

private:
    struct Change {
        enum class Kind { Added, Removed, Layers, NamedViews, Blocks, DimStyles, Units, Linetypes, Pages, Settings, Points, Callouts, DocText, Checkpoints, BalloonLab } kind;
        Object object;
        // Layers: the table and current layer before and after.
        std::vector<Layer> layersBefore, layersAfter;
        int currentBefore = 0, currentAfter = 0;
        // NamedViews: the list before and after.
        std::vector<NamedView> viewsBefore, viewsAfter;
        // Blocks: the definition table before and after.
        std::shared_ptr<const std::vector<BlockDefinition>> blocksBefore, blocksAfter;
        // DimStyles (docs/commands/annotation_styles.md): the style list before and after.
        std::vector<std::shared_ptr<const ON_DimStyle>> stylesBefore, stylesAfter;
        // Units: the model's units and absolute tolerance before and after.
        ON::LengthUnitSystem unitsBefore = ON::LengthUnitSystem::Millimeters, unitsAfter = ON::LengthUnitSystem::Millimeters;
        double tolBefore = 0.001, tolAfter = 0.001;
        // Linetypes (Purge, docs/commands/tools_files.md): the table before and after.
        std::vector<ON_Linetype> linetypesBefore, linetypesAfter;
        // Pages (docs/commands/layouts_details.md): the page list before and after.
        std::vector<Page> pagesBefore, pagesAfter;
        // Settings (card document_settings): the file's settings before and after.
        std::shared_ptr<const DocSettings> settingsBefore, settingsAfter;
        // Points (batch 18, sculpt card): the object's (object.id) points changed.
        std::shared_ptr<const PointsDelta> points;
        // Callouts (card 39I): the set before and after.
        std::shared_ptr<const CalloutSet> calloutsBefore, calloutsAfter;
        // DocText (card 39X3): one document text's key and its value before and after (empty: not set).
        // BalloonLab (Convert): the lab's balloons before (textBefore); after it the lab is empty.
        std::string textKey;
        std::shared_ptr<const std::string> textBefore, textAfter;
        // Checkpoints (card 39X4): the storyboard's checkpoints before and after.
        std::shared_ptr<const FrameCheckpoints> checkpointsBefore, checkpointsAfter;
    };
    void applyPoints(const Change& c, bool forward);
    bool redoLabChanged() const;  // the next redo converts the balloon lab, and its balloons are not those any more
    // Card PERF-DWG: an object by id. The objects are kept in the order they were added (ids rising) unless undo put
    // some back at the end: found by halving first, else by looking at each.
    Objects::iterator locate(ObjectId id);
    Objects::const_iterator locate(ObjectId id) const;
    void putSettings(const DocSettings& s);  // card document_settings: sets them, no undo record
    // Records a change of the layer table (from `before`, `currentBefore` to what it is now).
    void recordLayers(const std::vector<Layer>& before, int currentBefore);
    struct UndoStep {
        std::string name;
        std::vector<Change> changes;
        bool byAi = false;  // card 77K: who made it (asked when it closed: an AI client's request, or the command it started)
        size_t bytes = 0;  // card UNDO1: what it kept of its own when it was made (geometry not in the model, points)
    };
    size_t stepOwnBytes(const UndoStep& step) const;  // card UNDO1
    void notify() const;
    void record(Change::Kind kind, const Object& o);
    void revert(const UndoStep& step);
    // Selects again those of `ids` (and `points`) that still exist after undo or redo.
    void keepSelection(const std::set<ObjectId>& ids, const std::set<std::pair<ObjectId, int>>& points);
    void reapply(const UndoStep& step);

    std::vector<Layer> m_layers;
    int m_currentLayer = 0;
    Objects m_objects;
    ObjectId m_nextId = 1;
    int m_groupSeq = 0;
    std::vector<std::shared_ptr<const ON_DimStyle>> m_dimStyles;
    bool m_annotationScaling = true;
    ON_UUID m_currentDimStyle = ON_nil_uuid;  // set in the constructor (DNURBS's own style)
    int m_dimensionLayer = -1;
    bool m_hatchByView = false;
    std::vector<ON_HatchPattern> m_hatchPatterns;
    std::vector<ON_Linetype> m_linetypes;
    std::vector<std::pair<std::string, ON_Plane>> m_namedCPlanes;
    std::vector<NamedView> m_namedViews;
    std::vector<BlockDefinition> m_blocks;
    unsigned m_blocksVersion = 1;
    std::optional<BlockEditState> m_blockEdit;
    std::uint64_t m_sketchGroupEdit = 0;
    std::set<ObjectId> m_stepHidden, m_stepFaded;  // batch 23, bricks card: BricksSteps
    std::set<ObjectId> m_labHidden;                // BalloonLab
    std::set<SketchPart> m_sketchParts;
    std::vector<std::pair<ObjectId, int>> m_edgeParts;  // batch 16: edges picked on their own, in the order picked
    std::map<ObjectId, const ON_Geometry*> m_edgePartsOf;
    std::vector<std::pair<ObjectId, int>> m_faceParts;  // batch 25: faces picked on their own, in the order picked
    std::map<ObjectId, const ON_Geometry*> m_facePartsOf;
    std::vector<std::pair<ObjectId, int>> m_meshFaceParts;  // batch 30C: a mesh's faces picked on their own
    std::map<ObjectId, const ON_Geometry*> m_meshFacePartsOf;
    std::map<std::uint64_t, const ON_Geometry*> m_sketchPartsOf;  // the geometry each object's parts were picked on
    void blocksChanged();  // instances' boxes worked out again, version up
    bool m_linetypeDisplay = true;
    std::vector<std::pair<ON_UUID, bool>> m_linetypeDisplayIn;
    void dissolveLoneGroups();  // groups left with fewer than two members
    double m_absTol = 0.001;
    ON::LengthUnitSystem m_units = ON::LengthUnitSystem::Millimeters;
    std::function<void()> m_changed;
    mutable unsigned long m_changeCount = 0;
    int m_notifyHold = 0;               // batch 23, bricks card: holdNotify
    mutable bool m_notifyMissed = false;
    RevisionLog m_revisions;              // card 60C
    std::array<std::uint64_t, 6> m_outsideMark{};  // card 77K: noteOutsideChanges' last look
    std::array<std::uint64_t, 6> outsideState() const;
    std::function<bool()> m_changeByAi;  // card 60C

    std::vector<ObjectId> m_isolated;
    std::vector<ObjectId> m_isolateLocked;
    std::map<std::string, std::vector<ObjectId>> m_hideSets;
    std::vector<LayerState> m_layerStates;
    std::string m_balloonLab;
    bool m_balloonLabReturned = false;
    std::shared_ptr<const BalloonLabSession> m_balloonLabSession;
    std::vector<ON_Line> m_guides;  // batch 19, curve_guides_uv card
    CalloutSet m_callouts;          // card 39I
    unsigned m_calloutsVersion = 1;
    NamedItems m_named;  // card panels_named
    FrameCheckpoints m_frameCheckpoints;  // card 39X4
    DocExtras m_docExtras;  // card document_settings
    std::string m_nodeGraph;  // batch 21, nodes card
    struct PendingText {  // card NODEDRAG: not copied or moved with the document (it writes into this one)
        std::function<void()> flush;
        PendingText() = default;
        PendingText(const PendingText&) {}
        PendingText(PendingText&&) noexcept {}
        PendingText& operator=(const PendingText&)
        {
            flush = nullptr;
            return *this;
        }
        PendingText& operator=(PendingText&&) noexcept
        {
            flush = nullptr;
            return *this;
        }
    };
    mutable PendingText m_nodeGraphPending;
    std::vector<ON_UUID> m_viewportIds;
    std::vector<ON_3dmView> m_viewportViews;
    std::shared_ptr<const FileAssets> m_fileAssets;  // core/FileLook.h
    Reveal m_reveal = Reveal::None;
    std::set<ObjectId> m_selected;
    std::map<ObjectId, std::pair<long, long>> m_order;  // when each was selected: (sequence, batch)
    long m_orderSeq = 0, m_orderBatch = 0;
    std::set<ObjectId> m_pointsOn;
    std::set<ObjectId> m_editPoints;  // card undo_edit_more: EditPtOn
    std::vector<ObjectId> m_prevSelection, m_lastResult;
    unsigned long m_selTouch = 0, m_selTouchAtResult = ~0UL;  // card 37B: selectionLeftByLastCommand
    std::set<ObjectId> m_showDir;
    std::map<ObjectId, int> m_showEdges;
    std::set<ObjectId> m_zebra;
    std::set<ObjectId> m_emap;  // batch 19: the zebra objects shown as EMap
    int m_emapStyle = 0;
    std::set<ObjectId> m_curvatureGraph;
    std::set<ObjectId> m_curvatureAnalysis;
    std::set<ObjectId> m_draftAngle;
    std::set<ObjectId> m_thickness;
    double m_thicknessMin = 1, m_thicknessMax = 5;
    ON_3dVector m_draftDirection = ON_3dVector::ZAxis;
    double m_draftMin = 0, m_draftMax = 3;
    int m_curvatureStyle = 0;
    double m_curvatureMin = -1, m_curvatureMax = 1;
    bool m_curvatureRangeTyped = false;
    CurvatureGraphStyle m_curvatureGraphStyle;
    double m_curvatureGraphFactor = 0;
    bool m_zebraHorizontal = false;
    int m_zebraWidth = 1;
    std::set<std::pair<ObjectId, int>> m_selectedPoints;
    std::set<SubDPart> m_subdParts;
    // Hidden control points per object, with the number of control points it had when they were hidden.
    std::map<ObjectId, std::pair<size_t, std::set<int>>> m_hiddenPoints;
    void forgetStaleHiddenPoints(ObjectId id);
    // Page layouts (docs/commands/layouts_details.md).
    std::vector<Page> m_pages;
    ON_UUID m_currentPage = ON_nil_uuid;
    ObjectId m_activeDetail = 0;
    mutable std::optional<Space> m_drawingSpace;
    mutable std::optional<LayerOverride> m_layerOverride;  // card 51C
    bool m_detailReveal = false;
    struct DetailHideCache;
    mutable std::shared_ptr<DetailHideCache> m_detailHides;
    bool m_recording = false;
    bool m_undoHeld = false;  // holdUndo (batch 23, plugins card)
    int m_heldDepth = 0;
    bool m_replaying = false;
    UndoStep m_current;
    StepDetails m_stepDetails;  // batch 32C
    std::map<ObjectId, PartHint> m_partHints;  // card 60A
    void nameStepParts(const std::vector<ObjectId>& made, const std::vector<ObjectId>& changed, const std::vector<const Object*>& gone,
                       const std::vector<ObjectId>& picked, const std::function<void(ObjectId, const std::function<void(Object&)>&)>& stamp);
    std::set<ObjectId> m_namesGiven;           // card 60A: names set in the open step (read from a file)
    std::set<ObjectId> m_madeByGiven;  // batch 32C: MadeBy set in the open step (read from a file): not stamped over
    // Card 36B: face labels set in the open step, with the geometry they were set for (followed from that one, not from
    // the step's first: a thicken that subdivides first names the new faces itself).
    std::map<ObjectId, std::shared_ptr<const ON_Geometry>> m_labelsGiven;
    mutable unsigned long m_selectionReads = 0;  // batch 32C
    std::vector<ObjectId> selectedIds() const;  // batch 32C: selected() without counting a read
    void stampStep(size_t fromChange = 0);  // batch 32C: endUndo's stamping of MadeBy (card 77J: of the changes from this one on)
    std::vector<UndoStep> m_undo, m_redo;
    size_t m_undoDropped = 0;  // card UNDO1: the oldest steps dropped for the cap
    UndoDrop m_lastDrop;       // card UNDO1
};

}  // namespace dn
