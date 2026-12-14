// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDModes.h"

#include "core/Command.h"
#include "core/ControlPoints.h"
#include "core/Document.h"
#include "core/Gumball.h"
#include "core/SelectionFilter.h"
#include "core/Tr.h"

namespace dn {

SubDMode subdModeOf(unsigned f)
{
    if (f & kObjectKinds) return SubDMode::Object;
    const unsigned parts = f & (SelectSubDVertices | SelectSubDEdges | SelectSubDFaces);
    if (parts == SelectSubDVertices) return SubDMode::Vertex;
    if (parts == SelectSubDEdges) return SubDMode::Edge;
    if (parts == SelectSubDFaces) return SubDMode::Face;
    return SubDMode::Object;
}

unsigned subdModeFilter(SubDMode mode, unsigned current)
{
    switch (mode) {
    case SubDMode::Vertex: return SelectSubDVertices;
    case SubDMode::Edge: return SelectSubDEdges;
    case SubDMode::Face: return SelectSubDFaces;
    default: return (current & kObjectKinds) ? current : kFilterAll;
    }
}

const char* subdModeCommand(SubDMode mode)
{
    switch (mode) {
    case SubDMode::Vertex: return "SubDModeVertex";
    case SubDMode::Edge: return "SubDModeEdge";
    case SubDMode::Face: return "SubDModeFace";
    default: return "SubDModeObject";
    }
}

std::string subdModeText(SubDMode mode)
{
    // Card 77R: one switch for SubDs and solids; the letters work once a SubD's parts are picked (core/PickMode.h).
    switch (mode) {
    case SubDMode::Vertex:
        return tr("Point mode: a click or box picks SubD points. Then: G move, R rotate, S scale, J relax, X delete. 0 picks objects.");
    case SubDMode::Edge:
        return tr("Edge mode: a click or box picks edges of SubDs (a double click the loop) and solids. On a SubD's: E extrude, "
                  "C split, P cap, J relax, X delete. 0 picks objects.");
    case SubDMode::Face:
        return tr("Face mode: a click or box picks faces of SubDs and solids. On a SubD's: E extrude, C split, L loop cut, K knife, I inset, "
                  "G/R/S gumball, X delete. 0 picks objects.");
    default: return tr("Object mode: clicks pick objects.");
    }
}

SubDKeyAction subdKeyAction(char key, bool shift, SubDMode mode)
{
    SubDKeyAction a;
    auto command = [&](const char* name, const char* args = "") {
        a.kind = SubDKeyAction::Kind::Command;
        a.command = name;
        a.args = args;
        return a;
    };
    if (!shift) {
        if (key == '0') return command("SubDModeObject");
        if (key == '1') return command("SubDModeVertex");
        if (key == '2') return command("SubDModeEdge");
        if (key == '3') return command("SubDModeFace");
    }
    if (mode == SubDMode::Object) return a;  // letters type on the command line
    switch (key) {
    case 'G':
    case 'R':
    case 'S':
        if (shift) return a;
        a.kind = SubDKeyAction::Kind::Handles;
        a.handles = key == 'G' ? GumballMoveHandles : key == 'R' ? GumballRotateHandles : GumballScaleHandles;
        return a;
    case 'E': return command("ExtrudeSubD");  // faces or (Shift+E, edge mode) edges: ExtrudeSubD takes both
    case 'I': return shift ? a : command("Inset");  // card 77P, docs/commands/inset.md: the width follows the mouse
    case 'C': return shift ? a : command("SubDSplit");
    case 'L': return shift ? a : command("SubDLoopCut");
    case 'K': return shift ? a : command("Knife");  // docs/commands/knife.md
    case 'P': return shift ? a : command("SubDCap");
    case 'J': return command("SubDRelax", shift ? "Whole" : "");
    case 'B':
        if (shift) return a;
        a.kind = SubDKeyAction::Kind::BoxMode;
        return a;
    case 'O':
        a.kind = SubDKeyAction::Kind::ToOrigin;
        a.world = shift;
        return a;
    case 'F':
        if (shift) return a;
        a.kind = SubDKeyAction::Kind::ZoomSelected;
        return a;
    case 'X': return shift ? a : command("Delete");
    default: return a;
    }
}

const std::vector<SubDShortcut>& subdShortcuts()
{
    // Card 77S: English here, in the interface's language through tr (it is set before the window opens).
    static const std::vector<SubDShortcut> table = {
        {"0 / 1 / 2 / 3", tr("What a click picks: Object / Point / Edge / Face, as the four buttons at the left of the status bar (SubDModeObject / Vertex / Edge / Face)")},
        {"Tab", tr("SubD display: boxy or smooth (SubDDisplayToggle)")},
        {"G / R / S", tr("Gumball: only the move / rotate / scale handles (the same key again: all of them)")},
        {"E / Shift+E", tr("Extrude faces / edges (ExtrudeSubD)")},
        {"I", tr("Inset the picked faces (Inset): the width follows the mouse, a click sets it, or type a number")},
        {"K", tr("Knife (Knife): click points across the faces to cut along them")},
        {"C", tr("Cut (SubDSplit)")},
        {"L", tr("Loop cut (SubDLoopCut)")},
        {"P", tr("Cap (SubDCap)")},
        {"J / Shift+J", tr("Relax what is picked / the whole object (SubDRelax)")},
        {"B", tr("Box select on or off: a drag always draws a box, also from a control point")},
        {"O / Shift+O", tr("Move the selection to the origin (the middle of its bounding box) / and align the gumball to World")},
        {"F", tr("Zoom to the selection (nothing selected: everything)")},
        {"X / Delete", tr("Delete the picked parts or objects")},
        {tr("Note"), tr("The keys work while the command line is empty, no command runs and no text box has the keyboard. The digits always work; the letters only in Point, Edge or Face mode with a SubD (or its points, edges or faces) selected. With nothing selected, or only solids, letters are typed on the command line as usual.")},
    };
    return table;
}

std::unique_ptr<ON_SubD> subdAppliedLevel(const ON_SubD& s, int steps, std::string* why)
{
    if (steps <= 0) {
        if (why) *why = "Nothing to apply at level 0.";
        return nullptr;
    }
    auto out = std::make_unique<ON_SubD>(s);
    if (!out->GlobalSubdivide(unsigned(steps))) {
        if (why) *why = "The SubD could not be subdivided.";
        return nullptr;
    }
    out->ClearLowerSubdivisionLevels(out->ActiveLevelIndex());
    return out;
}

size_t moveSelectionToOrigin(Document& doc)
{
    std::vector<ObjectId> ids = doc.selected();
    if (ids.empty()) ids = transformTargets(doc);  // the objects whose parts or points are picked
    ON_BoundingBox box;
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id)) box.Union(o->geometry->BoundingBox());
    if (!box.IsValid()) return 0;
    const ON_Xform xf = ON_Xform::TranslationTransformation(ON_3dPoint::Origin - box.Center());
    if (xf.IsIdentity()) return 0;
    doc.beginUndo("SubDToOrigin");
    size_t moved = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o) continue;
        std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
        if (!g || !g->Transform(xf)) continue;
        if (doc.replace(id, *g, &xf)) ++moved;
    }
    doc.endUndo();
    return moved;
}

}  // namespace dn
