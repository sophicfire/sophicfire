// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39L (docs/commands/batch39_plan.md): the part structure (core/PartStructure.h): read strictly, its changes said,
// objects matched to parts by name, the parts following objects through a step that uses them up (Document::stampStep),
// and the relations checked on boxes (a leg moved 15 off, a slat of an array missing).
#include <memory>
#include <string>

#include "core/Document.h"
#include "core/ObjectDesign.h"
#include "core/PartStructure.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

dn::json::Value J(const std::string& text) { return *dn::json::parse(text); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

const char* kTable = R"({"level": "structure", "what": "a table",
  "parts": [{"name": "top", "count": 1, "seen": true}, {"name": "leg", "count": 4, "seen": true},
            {"name": "slat", "count": 5, "inferred": "only the front shows"}, {"name": "bar", "inferred": true, "basis": "hidden", "ask": true}],
  "relations": [{"type": "symmetric", "parts": ["leg"], "plane": "x", "at": 0}, {"type": "on", "part": "top", "on": "leg"},
                {"type": "same_size", "parts": ["leg"]}, {"type": "array", "part": "slat", "count": 5, "along": "x", "spacing": 100},
                {"type": "attached", "part": "bar", "to": "leg"}, {"type": "aligned", "parts": ["leg"], "by": "bottom"},
                {"type": "inside", "part": "slat", "in": "top"}]})";

dn::PartBox B(long long id, double x0, double y0, double z0, double x1, double y1, double z1)
{
    dn::PartBox b;
    b.id = id;
    b.min[0] = x0, b.min[1] = y0, b.min[2] = z0, b.max[0] = x1, b.max[1] = y1, b.max[2] = z1;
    return b;
}

dn::PartObjects table(double legShift, bool slatMissing)
{
    dn::PartObjects o;
    o["top"] = {B(1, -300, -200, 400, 300, 200, 420)};
    o["leg"] = {B(2, -290 + legShift, -190, 0, -250 + legShift, -150, 400), B(3, 250, -190, 0, 290, -150, 400), B(4, -290, 150, 0, -250, 190, 400),
                B(5, 250, 150, 0, 290, 190, 400)};
    for (int i = 0; i < 5; ++i)
        if (!(slatMissing && i == 2)) o["slat"].push_back(B(10 + i, -230 + 100 * i, -150, 401, -170 + 100 * i, 150, 410));
    o["bar"] = {B(20, -290, -160, 100, -250, 160, 130)};
    return o;
}

}  // namespace

TEST(batch39l_structure_read_strictly)
{
    std::string why;
    const auto s = dn::readPartStructure(J(kTable), &why);
    CHECK(s && why.empty());
    CHECK(s && s->parts.size() == 4 && s->relations.size() == 7);
    CHECK(s && s->part("SLAT") && s->part("slat")->inferred && s->part("slat")->basis == "only the front shows");
    CHECK(s && s->part("bar")->ask);
    CHECK(!dn::readPartStructure(J(R"({"parts": [{"role": "x"}]})"), &why) && has(why, "part 1 has no name"));
    CHECK(!dn::readPartStructure(J(R"({"parts": [{"name": "a", "inferred": true}]})"), &why) && has(why, "inferred without a basis"));
    CHECK(!dn::readPartStructure(J(R"({"parts": [{"name": "a"}, {"name": "A"}]})"), &why) && has(why, "two parts are named"));
    CHECK(!dn::readPartStructure(J(R"({"parts": [{"name": "a"}], "relations": [{"type": "on", "part": "a", "on": "b"}]})"), &why) &&
          has(why, "names part 'b'"));
    CHECK(!dn::readPartStructure(J(R"({"parts": [{"name": "a"}], "relations": [{"type": "near", "parts": ["a"]}]})"), &why) && has(why, "type is one of"));
    CHECK(!dn::readPartStructure(J(R"({"parts": [{"name": "a"}], "relations": [{"type": "symmetric", "parts": ["a"], "plane": "q"}]})"), &why) &&
          has(why, "plane is x, y or z"));
    CHECK(!dn::readPartStructure(J(R"({"parts": [{"name": "a", "colour": "red"}]})"), &why) && has(why, "has 'colour'"));
    CHECK(!dn::readPartStructure(J(R"({"parts": [{"name": "a"}], "relations": [{"type": "array", "part": "a", "gap": 3}]})"), &why) && has(why, "has 'gap'"));
    CHECK(!dn::readPartStructure(J(R"({"parts": []})"), &why) && has(why, "needs parts"));
    // Written and read back the same.
    const auto again = dn::readPartStructure(dn::partStructureJson(*s), &why);
    CHECK(again && dn::partStructureChanges(*s, *again).empty());
}

TEST(batch39l_structure_changes_and_names)
{
    const auto four = dn::readPartStructure(J(kTable), nullptr);
    auto threeJ = J(kTable);
    for (auto& [k, v] : threeJ.fields)
        if (k == "parts") v.items[1].set("count", dn::json::Value::number(3));
    const auto three = dn::readPartStructure(threeJ, nullptr);
    CHECK(four && three);
    const auto ch = dn::partStructureChanges(*four, *three);
    CHECK(ch.size() == 1 && ch[0] == "part 'leg': count 4 -> 3");
    CHECK(dn::partForName(*four, "leg") == "leg");
    CHECK(dn::partForName(*four, "Leg 2") == "leg");
    CHECK(dn::partForName(*four, "leg_fl") == "leg");
    CHECK(dn::partForName(*four, "legend").empty());
    CHECK(dn::partForName(*four, "tabletop").empty());
}

TEST(batch39l_relations_checked)
{
    const auto s = dn::readPartStructure(J(kTable), nullptr);
    CHECK(s);
    if (!s) return;
    const dn::StructureCheck ok = dn::checkPartStructure(*s, table(0, false), 1.0);
    CHECK(ok.relations == 7 && ok.failing == 0 && ok.countsOff == 0);
    CHECK(has(ok.summary(), "7 relations, all hold"));
    const dn::StructureCheck off = dn::checkPartStructure(*s, table(-15, true), 1.0);
    std::string all;
    for (const auto& f : off.fails) all += f + "\n";
    CHECK(off.failing == 2);
    CHECK(has(all, "symmetric 'leg' across x at 0: off by 15") && has(all, "#2"));
    CHECK(has(all, "array of 'slat', 5 along x every 100: 4 of 5 (1 missing: 1 missing between #11 and #13)"));
    CHECK(off.countsOff == 1 && has(off.counts[0], "part 'slat': 4 objects"));
    // on / attached / inside / aligned / same_size off.
    dn::PartObjects o = table(0, false);
    o["top"][0].min[2] += 7, o["top"][0].max[2] += 7;     // the top floats 7 above the legs
    o["leg"][3].max[2] = 380, o["leg"][3].min[2] = 0;     // one leg 20 short (same_size, and on)
    o["bar"][0].min[0] = 200, o["bar"][0].max[0] = 220;   // the bar away from every leg
    o["slat"][0].min[1] = -260;                           // a slat out of the top
    const dn::StructureCheck c = dn::checkPartStructure(*s, o, 1.0);
    all.clear();
    for (const auto& f : c.fails) all += f + "\n";
    CHECK(has(all, "'top' on 'leg': off by 27"));
    CHECK(has(all, "same size 'leg': off by 20"));
    CHECK(has(all, "'bar' attached to 'leg': off by 30"));
    CHECK(has(all, "'slat' inside 'top': off by 60"));
}

TEST(batch39l_parts_follow_objects)
{
    dn::Document doc;
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0),
                       ON_3dPoint(0, 0, 10), ON_3dPoint(10, 0, 10), ON_3dPoint(10, 10, 10), ON_3dPoint(0, 10, 10)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    const dn::ObjectId a = doc.add(*b), d = doc.add(*b);
    doc.setObjectUserStrings(a, dn::withObjectParts({}, {"leg"}));
    doc.setObjectUserStrings(d, dn::withObjectParts({{"maker", "me"}}, {"bar"}));
    CHECK(dn::partsOfObject(*doc.find(d)).size() == 1 && dn::partsOfObject(*doc.find(d))[0] == "bar");
    // A step that uses both up and makes one (as a boolean does): the result carries both parts.
    doc.beginUndo("BooleanUnion");
    doc.remove(a);
    doc.remove(d);
    const dn::ObjectId u = doc.add(*b);
    doc.endUndo();
    const auto parts = dn::partsOfObject(*doc.find(u));
    CHECK(parts.size() == 2 && parts[0] == "leg" && parts[1] == "bar");
    // Removed with nothing made from it: lost, and said.
    const size_t before = dn::lostFaceNames(doc).size();
    doc.beginUndo("Delete");
    doc.remove(u);
    doc.endUndo();
    const auto lost = dn::lostFaceNames(doc);
    CHECK(lost.size() == before + 2 && lost.back().id == u && lost.back().step == "Delete" && has(lost.back().what, "part '"));
    // Undo brings the object back with its parts.
    doc.undo();
    CHECK(doc.find(u) && dn::partsOfObject(*doc.find(u)).size() == 2);
}
