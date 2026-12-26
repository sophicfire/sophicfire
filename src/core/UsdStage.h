// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
//
// Card USD-IN (docs/commands/usd_import.md): the prims of a USD text file composed into the scene they describe: what a
// prim refers to (in the file or in another USD text file), inherits, specializes or loads as a payload is merged into
// it, the weaker under the stronger; sublayers are merged under their layer; of a variant set the variant the file
// chooses is used. USD's own order of strength is followed (LIVRPS: the prim, inherits, variants, references, payloads,
// specializes; a choice of variants made outside reaches every place it applies to). Left out: a class inherited in a
// referred file is not looked for in the file that refers to it, and "delete" and "reorder" of lists.
// An instanceable prim that refers to something keeps no children: what it refers to is a prototype, kept once.
#pragma once

#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/UsdText.h"

namespace dn::usd {

// On an instance prim: metadata of this name holds which of Stage::protos it shows.
inline constexpr const char* kPrototypeMeta = "sophicfire:prototype";

struct Prototype {
    std::string key;   // what it was made from
    std::string name;  // the last name of the path referred to
    std::string path;  // the first instance's path: the prototype's children are indexed below it
    std::vector<Prim> kids;
};

struct Stage {
    std::vector<std::shared_ptr<const Prim>> roots;  // the root layer's def prims, composed
    std::deque<Prototype> protos;
    std::vector<std::pair<std::string, Value>> meta;  // the root layer's metadata
    long long prims = 0;  // prims written in the files read
    int layers = 0;       // files read
    int variantsChosen = 0, variantsUnset = 0;
    std::vector<std::string> missing;  // files and prims referred to that are not there
    std::vector<std::string> notes;
    bool needsTool = false;  // a layer could not be read here
    std::string needsWhy;

    const Value* metaValue(const std::string& key) const;
    // The composed prim at a path (also inside a prototype, below its first instance's path); null when there is none.
    const Prim* at(const std::string& path) const;
    std::unordered_map<std::string, const Prim*> index;
};

// Reads a layer: `path` as resolved; false when it is not there.
using Files = std::function<bool(const std::string& path, std::string& bytes)>;

// `text` is the root layer, `file` where it is (for the files it refers to). False with the reason; with
// `out.needsTool` when it could not be read here (the USD tool may know it).
bool composeStage(const std::string& text, const std::string& file, const Files& files, Stage& out, std::string& error);

}  // namespace dn::usd
