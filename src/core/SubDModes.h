// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SubD modelling modes and their single keys (docs/commands/subd_keys_modes.md), worked out without the window so they
// can be tested: which mode a selection filter means, what a key does in a mode, the table of keys shown under Help,
// and the level baked into a control net (SubDApplyLevel, docs/commands/subd_panel_display.md).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;

// Object mode picks objects; the part modes pick one kind of SubD part with a plain click (the selection filter holding
// only that kind, as SelectionFilterVertices / Edges / Faces make it).
enum class SubDMode { Object, Vertex, Edge, Face };
SubDMode subdModeOf(unsigned selectionFilter);
// The filter for a mode: a part mode's one kind; Object: every kind (the filter as it was, when it already picks objects).
unsigned subdModeFilter(SubDMode mode, unsigned current);
const char* subdModeCommand(SubDMode mode);  // "SubDModeVertex"
std::string subdModeText(SubDMode mode);     // what the command line says on entering it

// What a single key does (the command line empty, no command running, focus not in a text field). Digits 0-3 always;
// the letters only in a part mode, and (subdLettersApply, core/PickMode.h) with a SubD or its parts picked; else they are
// typed on the command line.
struct SubDKeyAction {
    enum class Kind { None, Command, Handles, BoxMode, ToOrigin, ZoomSelected };
    Kind kind = Kind::None;
    std::string command, args;  // Kind::Command
    unsigned handles = 0;       // Kind::Handles: GumballHandle bits
    bool world = false;         // Kind::ToOrigin: the gumball goes to World too (Shift+O)
};
// `key`: the key's letter (upper case) or digit.
SubDKeyAction subdKeyAction(char key, bool shift, SubDMode mode);

struct SubDShortcut {
    std::string keys, what;
};
// The table under Help > SubD Shortcuts.
const std::vector<SubDShortcut>& subdShortcuts();

// The SubD subdivided `steps` times with that made its control net (only the finest level kept): the same limit
// surface, about 4^steps times the faces. Null with `why`.
std::unique_ptr<ON_SubD> subdAppliedLevel(const ON_SubD& s, int steps, std::string* why = nullptr);

// O: what is selected (objects, or the objects whose SubD parts or points are picked) moved so the middle of their
// bounding box is at the world origin, as one undo step named "SubDToOrigin". How many moved.
size_t moveSelectionToOrigin(Document& doc);

}  // namespace dn
