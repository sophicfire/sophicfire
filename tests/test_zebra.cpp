// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Zebra and ZebraOff (docs/commands/zebra.md, section 5).
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
};
}  // namespace

TEST(zebra_1_turn_on_and_off)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto a = s.last();
    s.type({"Box", "20,0", "30,10", "10"});
    const auto b = s.last();
    s.doc.setSelection({a});
    s.type({"Zebra"});
    CHECK(!s.run.active() && s.doc.zebra(a) && !s.doc.zebra(b) && s.doc.selected().empty());
    s.doc.setSelection({b});
    s.type({"Zebra"});
    CHECK(s.doc.zebra(a) && s.doc.zebra(b) && s.doc.objectsWithZebra().size() == 2);
    s.type({"ZebraOff"});
    CHECK(!s.doc.zebra(a) && !s.doc.anyZebra());
}

TEST(zebra_5_options_stay)
{
    Session s;
    s.doc.clearSelection();
    s.type({"Sphere", "0,0,0", "5"});
    s.doc.clearSelection();
    s.type({"Zebra"});
    CHECK(s.run.active() && s.run.prompt().selectObjects && s.run.prompt().options.size() == 2);
    CHECK(!s.doc.zebraHorizontal() && s.doc.zebraWidth() == 1);
    s.type({"Direction", "Stripes"});
    CHECK(s.doc.zebraHorizontal() && s.doc.zebraWidth() == 2);
    CHECK(s.run.prompt().options[0].value == "Horizontal" && s.run.prompt().options[1].value == "Thick");
    s.doc.setSelection({s.last()});
    s.type({""});
    CHECK(s.doc.zebra(s.last()));
    s.type({"ZebraOff"});
    CHECK(s.doc.zebraHorizontal() && s.doc.zebraWidth() == 2);  // kept for next time
}

TEST(zebra_6_finer_mesh)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto* o = s.doc.find(s.last());
    const auto normal = dn::cachedMesh(o->geometry), fine = dn::cachedZebraMesh(o->geometry);
    CHECK(normal && fine && fine->faces.size() > normal->faces.size());
    CHECK(dn::cachedZebraMesh(o->geometry) == fine);  // made once
}

TEST(zebra_8_9_objects_coming_and_going)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto a = s.last();
    s.doc.setSelection({a});
    s.type({"Zebra"});
    CHECK(s.doc.objectsWithZebra().size() == 1);
    // Moved: the same object, still striped.
    s.doc.setSelection({a});
    s.type({"Move", "0,0", "5,0"});
    CHECK(s.doc.zebra(a));
    s.type({"Undo"});
    CHECK(s.doc.zebra(a));
    s.doc.setSelection({a});
    s.type({"Delete"});
    CHECK(s.doc.objectsWithZebra().empty());
}

TEST(zebra_10_skips_curves_and_points)
{
    Session s;
    const auto l = s.doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
    const auto p = s.doc.add(ON_Point(P(2, 0)));
    s.doc.setSelection({l, p});
    s.type({"Zebra"});
    CHECK(!s.run.active() && !s.doc.anyZebra() && s.saidText("2 objects skipped"));
    s.said.clear();
    s.type({"Sphere", "0,0,0", "5"});
    const auto a = s.last();
    s.doc.setSelection({a, l});
    s.type({"Zebra"});
    CHECK(s.doc.zebra(a) && s.saidText("1 object skipped"));
}

TEST(zebra_12_changes_nothing)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto a = s.last();
    s.doc.setSelection({a});
    s.type({"Zebra", "ZebraOff", "Undo"});  // the undo takes back the sphere: the zebra left no step of its own
    CHECK(s.doc.objects().empty());
}
