// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 53 (docs/commands/batch53_plan.md): the architecture objects of the second step, in card 35A's model
// (core/arch/ArchObject.h): columns and beams (53A), railings (53B), curtain walls (53C). Their parameters, defaults,
// checks, signatures, geometry and details live here; card 35A's code hands the new kinds to these in each of its
// switches. Not for other code: use core/arch/ArchObject.h.
//
// Our own code and words. The ideas (a column on a level up to the next one, a beam between two columns, a railing
// along a path or on a stair or a slab's edge, a curtain wall divided into panels by mullions and transoms with a
// spandrel at each floor) are the ones the public product descriptions of BIM programs give; nothing else of them.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/arch/ArchObjectModel.h"

namespace dn::arch::detail {

using Keys = std::vector<std::pair<std::string, std::string>>;

// The batch 53 kinds (Column and after).
inline bool isKind53(Kind k) { return int(k) > int(Kind::Roof) && int(k) <= int(kLastKind); }

const Keys& keys53(Kind k);
// Defaults (millimetre sizes in the model's units) into `p`.
void defaults53(const Document& doc, Kind k, json::Value& p);
// Checks a new object's parameters and points (d holds the defaults with the given parameters set over them), turns
// references into lasting ids and gives it a name when it has none. False with `why`.
bool prepare53(Document& doc, Kind k, const json::Value& given, Data& d, std::string& name, std::string* why);
// setParams: one key of a batch 53 object's patch. 0: not one of its own (the usual handling goes on); 1: handled (`val`
// the value to set, `d` may get more keys); -1: refused with `why`.
int patch53(Document& doc, Data& d, const std::string& key, const json::Value& v, json::Value& val, std::string& why);
// What it is made from (made again when this changes).
std::string signature53(const Model& m, size_t i);
std::unique_ptr<ON_Geometry> build53(Model& m, size_t i, std::string& why, json::Value& facts);
// get_object's relations for it (into `r`, the "arch" entry).
void details53(const Document& doc, const Model& m, size_t i, Info& r);
// update(): the points kept with a batch 53 object made again (a column on its grid lines, a beam on its columns).
void points53(const Model& m, size_t i, Data& nd);
// update(): what the user should hear (a beam whose column went ...).
void notes53(const Model& m, std::vector<std::string>& notes);

// A stair a railing object stands on (its own simple rails are left off).
bool stairHasRailing(const Model& m, size_t stairItem);

// From ArchObjectBuild.cpp: a slab's outline (counterclockwise) and holes as it is made now, and its top; false when it
// is no slab or has no outline.
bool slabPlan(const Model& m, size_t item, Loop& outline, std::vector<Loop>& holes, double& top);

// From ArchObjectApi.cpp: a level for something at height z (the one given by name or id; else the one at that height;
// a document without levels gets "Level 1"), and an object given by id or lasting id as its lasting id ("" none).
std::string levelKeyFor(Document& doc, const json::Value* given, double z, std::string* why);
std::string objectKeyOf(const Document& doc, const json::Value& v);

}  // namespace dn::arch::detail
