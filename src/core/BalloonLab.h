// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// BalloonLab (docs/commands/balloon.md, 修正 2026-11-17, the user: keep the standalone tool's feel, convert at the end):
// the balloons of the user's DONG BALLOON LAB worked as that tool works them, inside one command, and made into DNURBS
// objects only when the user confirms (Convert).
//
// While the lab runs, a balloon is light: a tube is its clicked points, its curve kind, closed or not, radius, colour
// and caps; a sphere its centre, radius and colour. They are drawn as quick round meshes (cached until they change), are
// picked by the mouse ray on their exact round shapes, and are edited in place with the lab's own undo and redo (a
// snapshot of the whole scene before each change, as the tool keeps). Break, join, rebuild and tween use the same
// geometry as BalloonBreak, BalloonJoin, BalloonTube's Rebuild and BalloonTween (core/Balloon.h), so what Convert makes
// is what was seen.
//
// Convert makes each balloon what BalloonTube and the import make: a centerline with its SubD (or NURBS) tube as its
// History child, or a SubD sphere, colours kept, hidden ones hidden.
//
// Converted balloons are worked on again (修正 2026-12-27, the user: after Convert they could not be edited as balloons):
// takeIn reads a document's balloon (its centerline's points, radius, caps, colour) into the lab as the balloon it was;
// the object stays as it is until Convert, which then changes it in place (id, layer, name kept) instead of adding one.

// Symmetry (修正 2026-12-29, the user: balloons are drawn and edited mirrored): with setSymmetry every edit below acts on a
// balloon's mirror images too, which are found by where they lie (so balloons mirrored earlier, read from a file or
// drawn by hand on both sides count). One that is its own image (a body in the middle) stays so.

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Balloon.h"
#include "opennurbs.h"

namespace dn {

class Document;
struct DisplayMesh;

struct LabBalloon {
    int id = 0;
    bool sphere = false;
    // tube:
    std::vector<ON_3dPoint> points;
    bool closed = false;
    BalloonCurve kind = BalloonCurve::CatmullRom;
    bool capStart = true, capEnd = true;
    // sphere:
    ON_3dPoint center = ON_3dPoint::Origin;
    double radius = 0.18;
    ON_Color color = ON_Color::UnsetColor;
    std::string material;
    bool hidden = false;
    // The document's balloon this one is (its object ID), when it was taken in; Convert changes that object.
    ON_UUID source = ON_nil_uuid;
    ON_Color shown = ON_Color::UnsetColor;  // how it is drawn while it has no colour of its own (its layer's)
    int layer = -1, curveLayer = -1;        // where a copy or a cut-off piece of it goes (-1: the current layer)
};

// A round mesh for drawing (not for modelling): a tube along `path` (`sides` round), with round caps on the open ends
// asked for; a sphere. Outward normals, faces wound counter-clockwise seen from outside.
std::shared_ptr<DisplayMesh> balloonTubeMesh(const BalloonPath& path, double radius, bool capStart, bool capEnd, int sides = 16);
std::shared_ptr<DisplayMesh> balloonSphereMesh(const ON_3dPoint& center, double radius, int sides = 20);

class BalloonLabScene {
public:
    const std::vector<LabBalloon>& items() const { return m_items; }
    const LabBalloon* find(int id) const;
    int add(LabBalloon b);  // its new id
    bool replace(const LabBalloon& b);
    bool remove(int id);
    size_t visibleCount() const;

    // ---- selection
    const std::vector<int>& selected() const { return m_selected; }
    void select(const std::vector<int>& ids);
    void toggle(int id);
    bool isSelected(int id) const;
    std::vector<int> selectedTubes() const;

    // ---- the lab's undo: record() before a change (it clears redo); undo and redo swap whole scenes.
    void record();
    bool undo();
    bool redo();
    size_t undoCount() const { return m_undo.size(); }
    size_t redoCount() const { return m_redo.size(); }

    // ---- shape
    std::unique_ptr<ON_NurbsCurve> centerline(const LabBalloon& b) const;
    const BalloonPath& path(const LabBalloon& b) const;  // a tube's, cached
    BalloonInfo info(const LabBalloon& b) const;          // as a mark: through points, path, caps ...
    std::shared_ptr<const DisplayMesh> mesh(const LabBalloon& b) const;  // cached until it changes
    // The first visible balloon the ray meets (its id in BalloonHit::id).
    std::optional<BalloonHit> hit(const ON_Line& ray, double offset = 0) const;
    ON_BoundingBox box(const std::vector<int>& ids) const;  // visible ones; all when empty

    // ---- symmetry: the planes on (bits 1 X, 2 Y, 4 Z) through `center`; 0 off.
    void setSymmetry(int axes, const ON_3dPoint& center);
    const std::vector<ON_Xform>& images() const { return m_images; }
    // A balloon's images here: the balloon (itself, when it is its own image), which image, and where each of its points
    // is in the other. Radius and colour may differ; place, curve and loop may not.
    struct Partner {
        int id = 0;
        int image = 0;
        std::vector<int> order;  // empty for a sphere
    };
    std::vector<Partner> partners(int id) const;
    int lonely() const;  // balloons with an image missing here
    // While a drag goes on partners stay who they were at its start (balloons pass over others and over the plane).
    void holdPartners(bool on);
    // A point of a balloon (-1: a sphere's centre) put at p, its images with it.
    void movePoint(int id, int handle, const ON_3dPoint& p);
    // A new balloon with its images (not those it is itself, or that are here already); its id.
    int addWithImages(LabBalloon b);
    // The document's balloons that are images of these, taken in too; how many.
    int takePartners(const Document& doc, const std::vector<int>& ids);

    // ---- the lab's edits (each records itself; false or 0 with `why` when nothing was done)
    bool breakAt(int id, const ON_3dPoint& near, std::string* why = nullptr);  // the tube cut there (round ends both sides)
    bool joinSelected(BalloonBridge bridge, std::string* why = nullptr);       // two joined, or one closed
    int rebuildSelected(int count);
    int tweenSelected(int count, std::string* why = nullptr);
    int copySelected(const std::vector<ON_Xform>& moves, std::vector<int>* made = nullptr);  // a copy of each selected balloon through each transform
    int arrayLinear(const ON_3dVector& step, int count);   // count in all
    int arrayPolar(const ON_Line& axis, int count);
    // Mirrored copies, selected. One whose copy is there already (it lies the same on both sides of the plane, or was
    // mirrored before) is not copied; `same` counts those.
    int mirror(const ON_Plane& plane, int* same = nullptr);
    LabBalloon mirrored(const LabBalloon& b, const ON_Plane& plane) const;
    int duplicate(const ON_3dVector& offset);
    // `lead`: the one dragged; with symmetry the others selected that are its images go the mirrored way.
    int moveSelected(const ON_Xform& x, bool record = true, int lead = 0);
    int deleteSelected();
    int hideSelected();
    int showAll();
    int colorSelected(const ON_Color& c);
    int styleSelected(double radius, const ON_Color& c);  // the brush's radius and colour on the selected
    // Their radius alone, or the tubes' curve; `record` false: part of the step before (a spin box's arrows).
    int radiusSelected(double radius, bool record = true);
    int curveSelected(BalloonCurve kind, bool record = true);
    int addSphere(const ON_3dPoint& center, double radius, const ON_Color& c);
    // A DONG BALLOON LAB scene read in (added to what is there).
    int importJson(const std::string& text, std::string* why = nullptr);
    // The scene in the tool's JSON (kept with the document while it is not converted, the export), and back: a scene
    // read so replaces this one, its undo and redo cleared. Empty text: an empty scene. Balloons taken in and not
    // changed are left out: their objects are all there is to keep. Empty when nothing is left.
    std::string toJson() const;
    bool load(const std::string& json, const Document& doc, std::string* why = nullptr);
    void clear();
    // Whether the document's balloons it stands for are still as they were when taken in (none moved or changed since).
    bool upToDate(const Document& doc) const;

    // ---- the document's balloons, worked on again
    // These objects (tubes, their centerlines or spheres) taken into the lab; the lab's ids of those that are balloons
    // still (one squashed or edited by hand since is not: `why`). With `record` it is a step of the lab's undo.
    std::vector<int> takeIn(const Document& doc, const std::vector<std::uint64_t>& objects, bool record, std::string* why = nullptr);
    // The objects the lab stands for now (not drawn while it runs): taken in, changed or deleted here.
    std::vector<std::uint64_t> takenObjects(const Document& doc) const;
    // What Convert would do that is not done yet: balloons new or changed here, and taken ones deleted here.
    int pending() const;
    // Counts every change of the balloons (not of the selection): whether the kept copy is behind.
    int revision() const { return m_revision; }

    // ---- Convert: every balloon made into DNURBS objects (in one undo step of the document's, the caller's), those taken
    // in changed in place, those of them deleted here removed. The ids made or changed (centerlines, tubes and spheres);
    // `report` says how many of each.
    std::vector<std::uint64_t> convert(Document& doc, bool nurbs, std::string* report = nullptr) const;

private:
    using Taken = std::vector<LabBalloon>;  // each document's balloon taken in, as it was then
    struct Snapshot {
        std::vector<LabBalloon> items;
        std::vector<int> selected;
        std::shared_ptr<const Taken> taken;
    };
    bool unchanged(const LabBalloon& b) const;     // as it was taken in
    std::vector<const LabBalloon*> gone() const;  // taken in and no longer here (deleted, or joined to another)
    void changed(int id);
    std::vector<int> addRead(const std::vector<DongBalloon>& in);
    std::vector<LabBalloon> m_items;
    std::vector<int> m_selected;
    std::shared_ptr<const Taken> m_taken = std::make_shared<Taken>();
    std::vector<Snapshot> m_undo, m_redo;
    int m_next = 1;
    int m_revision = 0;
    std::map<int, int> m_version;
    struct Cache {
        int version = -1;
        BalloonPath path;
        std::shared_ptr<const DisplayMesh> mesh;
    };
    mutable std::map<int, Cache> m_cache;
    const Cache& cached(const LabBalloon& b) const;
    std::vector<ON_Xform> m_images;
    bool m_hold = false;
    mutable std::map<int, std::vector<Partner>> m_held;
    // Of the selected, one of each set of images (the first; `lead` before all).
    std::vector<int> primaries(int lead = 0) const;
    std::vector<int> withImages(const std::vector<int>& ids) const;
    bool present(const LabBalloon& b) const;  // one lying just there
    void addImages(const std::vector<int>& ids);
    void toPartners(const LabBalloon& b, const std::vector<Partner>& with);  // its points mirrored to them
};

// 修正 2026-12-29 (the user: balloons could not be undone): the lab as it was left or converted, with its undo and redo,
// kept with the document while it is open (Document::balloonLabSession). The next BalloonLab goes on with it when `json`
// is what the document keeps and its objects are unchanged; else it reads the kept balloons, with no undo.
struct BalloonLabSession {
    BalloonLabScene scene;
    std::string json;           // the scene as kept (toJson)
    size_t documentSteps = 0;   // the document's undo steps when the lab was left: Undo right after goes on in the lab
};
// Undo with no command running takes back the lab's last change: it was left with one, and nothing was done since.
bool balloonLabUndoNext(const Document& doc);

}  // namespace dn
