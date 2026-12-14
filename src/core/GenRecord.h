// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// What the Generative tab's re-editable commands (EqualDistance ...) leave on each object they make, so a double click
// opens it again with its settings (docs/commands/equal_distance.md): the command, the objects it was made from, its
// settings and points. It rides on the geometry as user data: undo keeps it, the file saves it, and it knows how the
// object was moved since. A command that builds new geometry from the object leaves it behind: then it is plain geometry.

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "opennurbs.h"

namespace dn {

struct GenRecord {
    std::string command;
    ON_UUID run = ON_nil_uuid;         // one run's objects share it
    std::vector<ON_UUID> sources;      // the objects it was made from, by their lasting ids
    std::map<std::string, double> values;
    std::vector<std::vector<ON_3dPoint>> points;
    std::vector<std::vector<double>> numbers;  // lists (a membrane's faces, where its anchors are ...)
    ON_Xform moved = ON_Xform::IdentityTransformation;  // read: how the object was moved since it was made

    double value(const std::string& key, double fallback = 0) const
    {
        const auto it = values.find(key);
        return it == values.end() ? fallback : it->second;
    }
};

// Puts the record on the geometry (in place of one it has).
void setGenRecord(ON_Geometry& g, const GenRecord& r);
std::optional<GenRecord> genRecordOf(const ON_Geometry& g);
// Whether it has one (quick: asked for each object drawn).
bool hasGenRecord(const ON_Geometry& g);
// The record taken off: plain geometry from then on.
void removeGenRecord(ON_Geometry& g);
// Document::replace: an edit that is not a move (control points, a cut) leaves the settings no longer true, so they go.
void genRecordAfterEdit(const ON_Geometry& before, ON_Geometry& after);
// How many lost their settings so since last asked.
int takeGenRecordsLost();
// Whether command `name` would reshape the objects it is given, and one of those selected is a membrane: it is asked
// first whether to make that plain geometry (CommandRunner::start).
bool asksBeforeEdit(const Document& doc, const std::string& name);
std::unique_ptr<class Command> editAskCommand(const std::string& name);
// The objects of the same run as `id` that were moved as it was (a copy of the lot is a lot of its own), `id` among them.
std::vector<ObjectId> genRunOf(const Document& doc, ObjectId id);

}  // namespace dn
