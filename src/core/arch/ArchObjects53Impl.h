// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 53: what the files of the new kinds share (ArchObjects53.cpp: columns and beams; ArchObjects53More.cpp: railings
// and curtain walls). Internal.

#include <string>
#include <vector>

#include "core/ObjectInfo.h"
#include "core/arch/ArchObjects53.h"

namespace dn::arch::detail {

namespace k53 {

std::string lower(std::string s);
std::string number(double v);
bool fail(std::string* why, const std::string& w);
// The next free "<prefix> n" among the objects of a kind.
std::string nextName(const Document& doc, Kind k, const std::string& prefix);
// {"id", "name"} of an item; a room's name or "outside".
Info ref(const Model& m, size_t item);
Info roomInfo(const Model& m, int item);
const LevelR* levelBelow(const Model& m, const std::string& key);
std::string levelName(const Model& m, const std::string& key);

// What an object is made from, as text.
struct Sig {
    std::string s;
    void n(double v);
    void t(const std::string& x)
    {
        s += x;
        s += '|';
    }
    void p(const ON_2dPoint& q)
    {
        n(q.x);
        n(q.y);
    }
    void p(const ON_3dPoint& q)
    {
        n(q.x);
        n(q.y);
        n(q.z);
    }
};

}  // namespace k53

// The kinds after columns and beams (railings, curtain walls): ArchObjects53More.cpp.
const Keys& keysMore53(Kind k);
void defaultsMore53(const Document& doc, Kind k, json::Value& p);
bool prepareMore53(Document& doc, Kind k, const json::Value& given, Data& d, std::string& name, std::string* why);
int patchMore53(Document& doc, Data& d, const std::string& key, const json::Value& v, json::Value& val, std::string& why);
std::string signatureMore53(const Model& m, size_t i);
std::unique_ptr<ON_Geometry> buildMore53(Model& m, size_t i, std::string& why, json::Value& facts);
void detailsMore53(const Document& doc, const Model& m, size_t i, Info& r);
void pointsMore53(const Model& m, size_t i, Data& nd);
void notesMore53(const Model& m, std::vector<std::string>& notes);

// 53C's curtain walls (ArchObjects53Curtain.cpp), handed on by the More53 functions.
const Keys& keysCurtain();
void defaultsCurtain(const Document& doc, json::Value& p);
bool prepareCurtain(Document& doc, const json::Value& given, Data& d, std::string& name, std::string* why);
int patchCurtain(Document& doc, Data& d, const std::string& key, const json::Value& v, json::Value& val, std::string& why);
std::string signatureCurtain(const Model& m, size_t i);
std::unique_ptr<ON_Geometry> buildCurtain(Model& m, size_t i, std::string& why, json::Value& facts);
void detailsCurtain(const Document& doc, const Model& m, size_t i, Info& r);

}  // namespace dn::arch::detail
