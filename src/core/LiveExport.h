// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 71B (docs/commands/batch71_blender_unreal.md, "71B 实时同步到 Blender 和 Unreal"): a folder kept in step with the
// model, for Unreal's USD Stage and Blender's own importers to read again. While it is on, each change to the objects it
// follows (the ones selected when it was turned on, a layer and its sublayers, or every shown object) is written within a
// second, and only the objects that changed are written again.
//
// The folder (all writing through a temporary file in the same folder, then a rename, so a reader never sees half a file):
//   sophicfire.usda          USD: the root layer, Z up, metres; the layers as Xform prims, each object an Xform that
//                            references its own file. Rewritten only when an object is added, removed, renamed or moved
//                            to another layer.
//   objects/obj_<id>.usda    USD: one object (card 71A's writer, core/SceneExport.h exportObjectFile): defaultPrim
//                            "Object" with the object's prim and its materials, block prototypes beside it.
//   objects/obj_<id>.glb     glTF: one object per .glb at its place in the model (glTF has no way to reference another
//                            glTF file, so there is no root: a reader imports the files, or the ones that changed).
//   sophicfire_live.json     both: the manifest, written last in every round: format, a sequence number that goes up by
//                            one each round, and each object's id, name, layer, file and triangles. A reader polls this
//                            one small file and reloads what changed.
// Changes are noticed by the document's revision (60C) and, once a second, by looking at each object (its geometry,
// which edits replace, its name, colour, layer and user text, its block's members). Edits are let settle first: a round is
// written 150 ms after the last change, or 500 ms after the first one if changes keep coming.
//
// No Qt. Answers in English. The window calls tick() every 100 ms (MainWindowExport.cpp); tests call sync().

#include <chrono>
#include <cstdint>
#include <memory>
#include <map>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/SceneExport.h"

namespace dn {

enum class LiveScope { Selected, Layer, All };

struct LiveExportSettings {
    std::string folder;  // a whole path; made when its parent is there
    bool usd = true;     // false: glTF, one .glb per object
    LiveScope scope = LiveScope::Selected;
    std::vector<ObjectId> ids;  // Selected: the objects chosen when it was turned on (those deleted are dropped)
    std::string layer;          // Layer: its name or full path (Mass::Parts); its sublayers too
    SceneExportOptions exportOptions;  // quality, SubD, curves (check is not used: check() reads the folder back)
    int settleMs = 150;   // a round is written this long after the last change ...
    int maxWaitMs = 500;  // ... or this long after the first one, whichever is sooner
};

// One round of writing.
struct LiveSyncRound {
    int written = 0;       // object files written (new or changed)
    int unchanged = 0;     // objects looked at, nothing to write
    int removed = 0;       // object files removed (objects deleted or no longer followed)
    int skipped = 0;       // followed objects with nothing to write (a point; a curve in glTF or without Curves=Yes)
    bool rootWritten = false;
    bool manifestWritten = false;
    double seconds = 0;
    std::vector<std::string> files;  // written, relative to the folder
    std::string problem;   // a file that could not be written
};

class LiveExport {
public:
    // Turns it on (again, with these settings, when it is on): the folder made if needed (its parent must be there), then
    // every followed object written. False with `why` (and off) when it cannot.
    bool start(const Document& doc, const LiveExportSettings& s, std::string& why);
    // Turns it off; the files stay.
    void stop();
    bool on() const { return m_on; }
    const LiveExportSettings& settings() const { return m_settings; }

    // Called often: notices changes and writes a round once they have settled. True when it wrote.
    bool tick(const Document& doc, std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    // Writes a round now: only the objects that changed, the root when its references changed, then the manifest.
    LiveSyncRound sync(const Document& doc);

    // One line for the status bar and the command line.
    std::string status() const;
    int objects() const { return int(m_order.size()); }
    long long rounds() const { return m_rounds; }
    long long filesWritten() const { return m_filesWritten; }
    const LiveSyncRound& lastRound() const { return m_last; }  // the last round that wrote or removed something
    // The round tick() or sync() did last, whatever it wrote: its files are the ones changed now (lastRound() keeps an
    // older round's after a round that wrote nothing: taking those marked every file changed at each document change)
    const LiveSyncRound& latestRound() const { return m_latest; }
    bool waiting() const { return m_dirty; }  // a change is waiting to settle
    std::string rootFile() const;      // sophicfire.usda (USD) or the manifest (glTF), whole path
    std::string manifestFile() const;  // whole path
    // The file an object is written to (whole path), empty when it is not followed or has nothing to write.
    std::string objectFile(ObjectId id) const;

    // Card 71A's read-back check on the folder: USD: the root read with our own .usda reader, following its references,
    // compared with what was written (objects, boxes, triangles, names), upAxis and metersPerUnit; glTF: each object's .glb
    // read with 39N's reader and checked against glTF's rules. Empty when it matches.
    std::vector<std::string> check() const;

private:
    struct Tracked {
        std::shared_ptr<const ON_Geometry> geometry;  // kept: so a new geometry never reuses the old one's address
        size_t attributes = 0;  // a hash of what else is written (name, colour, layer, user text, block members ...)
        bool written = false;   // false: nothing to write for it
        std::string file;       // relative to the folder
        std::string name;       // as written
        int layer = -1;
        std::string layerPath;
        long long triangles = 0;
        size_t bytesHash = 0;
        std::vector<ExportedGprim> expected;
    };
    std::vector<ObjectId> members(const Document& doc) const;
    bool writeRoot(const Document& doc, LiveSyncRound& r);
    bool writeManifest(LiveSyncRound& r);

    bool m_on = false;
    LiveExportSettings m_settings;
    std::map<ObjectId, Tracked> m_tracked;
    std::vector<ObjectId> m_order;          // the written objects in the root's walk order
    std::string m_rootText;                 // as last written
    std::vector<ExportedGprim> m_expected;  // the root's walk, every object's expected meshes
    std::vector<std::string> m_staleFiles;  // listed by an earlier manifest, removed after the first round
    unsigned long m_seenRevision = 0;
    bool m_dirty = false;
    std::chrono::steady_clock::time_point m_firstChange, m_lastChange, m_lastLook;
    long long m_rounds = 0, m_filesWritten = 0, m_sequence = 0;
    LiveSyncRound m_last;
    LiveSyncRound m_latest;
    std::chrono::system_clock::time_point m_lastWrite;
};

// The live export that goes with a document (made when first asked for): the LiveExport command and the window share it.
LiveExport& liveExportOf(const Document& doc);
// Forgets it (the window that owns the document is closing); the files stay. Only the address is used.
void forgetLiveExport(const Document* doc);

// Writes `bytes` to `path` through a temporary file in the same folder and a rename: a reader sees the old file or the
// new one, never part of one. False with `why`.
bool writeFileAtomically(const std::string& path, const std::string& bytes, std::string& why);

}  // namespace dn
