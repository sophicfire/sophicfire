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

    // ---- the lab's edits (each records itself; false or 0 with `why` when nothing was done)
    bool breakAt(int id, const ON_3dPoint& near, std::string* why = nullptr);  // the tube cut there (round ends both sides)
    bool joinSelected(BalloonBridge bridge, std::string* why = nullptr);       // two joined, or one closed
    int rebuildSelected(int count);
    int tweenSelected(int count, std::string* why = nullptr);
    int copySelected(const std::vector<ON_Xform>& moves);  // a copy of each selected balloon through each transform
    int arrayLinear(const ON_3dVector& step, int count);   // count in all
    int arrayPolar(const ON_Line& axis, int count);
    int mirror(const ON_Plane& plane);
    int duplicate(const ON_3dVector& offset);
    int moveSelected(const ON_Xform& x, bool record = true);
    int deleteSelected();
    int hideSelected();
    int showAll();
    int colorSelected(const ON_Color& c);
    int styleSelected(double radius, const ON_Color& c);  // the brush's radius and colour on the selected
    int addSphere(const ON_3dPoint& center, double radius, const ON_Color& c);
    // A DONG BALLOON LAB scene read in (added to what is there).
    int importJson(const std::string& text, std::string* why = nullptr);
    // The whole scene in the tool's JSON (kept with the document while it is not converted, the export), and back: a
    // scene read so replaces this one, its undo and redo cleared. Empty text: an empty scene.
    std::string toJson() const;
    bool load(const std::string& json, std::string* why = nullptr);
    void clear();
    // Counts every change of the balloons (not of the selection): whether the kept copy is behind.
    int revision() const { return m_revision; }

    // ---- Convert: every balloon made into DNURBS objects (in one undo step of the document's, the caller's). The ids
    // made (centerlines, tubes and spheres); `report` says how many of each.
    std::vector<std::uint64_t> convert(Document& doc, bool nurbs, std::string* report = nullptr) const;

private:
    struct Snapshot {
        std::vector<LabBalloon> items;
        std::vector<int> selected;
    };
    void changed(int id);
    std::vector<LabBalloon> m_items;
    std::vector<int> m_selected;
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
};

}  // namespace dn
