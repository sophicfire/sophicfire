// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The layer tools (docs/commands/layer_tools.md): copying a layer, one layer on or off, locking all but the selection,
// swapping locks, the layers objects are on, and saved layer states. Each changes the document through its undoable
// calls, so a command running one is one undo step.

#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

// The layer and every layer under it (its sublayers, theirs ...), the layer first, then in table order.
std::vector<int> layerAndSublayers(const Document& doc, int layer);

// A name no layer has: "<name> 副本", then "<name> 副本 2", "<name> 副本 3" ...
std::string layerCopyName(const Document& doc, const std::string& name);

// DupLayer: a copy of the layer (colour, linetype, on and lock the same), next to it under the same parent, named
// layerCopyName; its sublayers copied under the copy. With `objects`, the objects on each copied layer copied onto its
// copy (hidden and locked as they were). Returns the copy's index (-1: no such layer); `copied` gets how many objects.
int duplicateLayer(Document& doc, int layer, bool objects, int* copied = nullptr);

// ---- card B-B (docs/commands/buttons_finish.md): the Layers panel's New Sublayer, Move Up, Move Down and Move To Parent,
// also as commands (NewSublayer, MoveLayerUp, MoveLayerDown, MoveLayerToParent) for the command line and MCP.
// NewSublayer: a new layer ("Layer NN", the next colour) under that layer, made current. Its index (-1: no such layer).
int newSublayer(Document& doc, int parent);
// The layer moved one place up (step -1) or down (step +1) among the layers that sit in the same layer (its sublayers go
// with it). False with `why` when it is first or last there already.
bool moveLayerAmongSiblings(Document& doc, int layer, int step, std::string* why = nullptr);
// The layer moved out of the layer it sits in, one level up, right after that layer (its sublayers go with it). False
// with `why` for a top-level layer.
bool moveLayerToParent(Document& doc, int layer, std::string* why = nullptr);
// Where the layer is among the layers in the same layer: {place from 0, how many there are}.
std::pair<int, int> layerPlaceAmongSiblings(const Document& doc, int layer);

// OneLayerOn: the layer made current (so it and the layers it sits in are on), every other layer turned off except
// those it sits in and its own sublayers (left as they are). False with `why` when there is no such layer.
bool oneLayerOn(Document& doc, int layer, std::string* why = nullptr);
// OneLayerOff: only that layer turned off. Refused (false, `why`) for the current layer or one it sits in.
bool oneLayerOff(Document& doc, int layer, std::string* why = nullptr);

// IsolateLock: every shown object that is not selected and not locked already is locked, and remembered
// (Document::isolateLocked). Returns how many were locked.
int isolateLock(Document& doc);
// UnisolateLock: the objects IsolateLock locked unlocked again (ones locked before it stay locked). Returns how many.
int unisolateLock(Document& doc);
// LockSwap: among the objects that are not hidden, the locked ones unlocked and the others locked. Returns
// {unlocked, locked}.
std::pair<int, int> lockSwap(Document& doc);

// The layers the objects are on, each once, in table order.
std::vector<int> layersOf(const Document& doc, const std::vector<ObjectId>& ids);

// Deleting several layers at once (修正 2026-11-19, user: several selected layers could not be deleted together, nor a
// layer with objects; asking the user is enough). Which layers would go: the chosen ones and their sublayers, less the
// current layer and the layers it sits in (each such one said in `kept`, with why).
std::vector<int> layersToDelete(const Document& doc, const std::vector<int>& chosen, std::vector<std::string>* kept = nullptr);
// How many objects are on those layers.
int objectsOnLayers(const Document& doc, const std::vector<int>& layers);
// Deletes them (sublayers before the layers they sit in); with `withObjects` the objects on them first, else a layer
// still holding objects is kept. What was deleted, and each layer kept with why.
struct DeletedLayers {
    int layers = 0, objects = 0;
    std::vector<std::string> kept;
};
DeletedLayers deleteLayers(Document& doc, const std::vector<int>& chosen, bool withObjects);

// ---- layer states (LayerStateManager)
// The state with that name (case-insensitive), or -1.
int findLayerState(const Document& doc, const std::string& name);
// Saves every layer's on and lock under the name (replacing a state of that name). False with `why` for an empty name.
bool saveLayerState(Document& doc, const std::string& name, std::string* why = nullptr);
// Puts the layers' on and lock back as saved (layers the state does not know stay as they are). When the current layer
// would be off, the first layer the state has on becomes current. False with `why` when there is no such state.
bool restoreLayerState(Document& doc, const std::string& name, std::string* why = nullptr);
bool deleteLayerState(Document& doc, const std::string& name, std::string* why = nullptr);
bool renameLayerState(Document& doc, const std::string& name, const std::string& to, std::string* why = nullptr);

// The states as text for the file (a document user string) and back; text that cannot be read gives none.
std::string encodeLayerStates(const std::vector<LayerState>& states);
std::vector<LayerState> decodeLayerStates(const std::string& text);
// The document user string the states are kept under.
inline constexpr const char* kLayerStatesKey = "DNURBS.LayerStates";

}  // namespace dn
