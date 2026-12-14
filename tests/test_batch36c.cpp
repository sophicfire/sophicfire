// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 36C (docs/commands/batch36_gaps.md): interface items. Here Hide's sets (Hide A, Hide C) kept in the 3dm; the
// Layers panel's choices are checked in the panel tests (tests/test_layers_panel.cpp), FilletEdge's edit of several
// chains in the OCCT tests (tests/occt/test_occt_batch36c.cpp).
#include <cmath>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
}  // namespace

// Hide A and Hide C, saved and opened again: Show A and Show C bring back their own objects; a plain Hide stays out of
// both; an object shown again before saving leaves its set.
TEST(batch36c_hide_sets_in_3dm)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    auto line = [&](double y) { return doc.add(ON_LineCurve(ON_3dPoint(0, y, 0), ON_3dPoint(1, y, 0))); };
    const auto a1 = line(0), a2 = line(1), c1 = line(2), plain = line(3), back = line(4), shown = line(5);
    doc.setSelection({a1, a2, back});
    CHECK(run.start("Hide", "A"));
    doc.setSelection({c1});
    CHECK(run.start("Hide", "C"));
    doc.setSelection({plain});
    CHECK(run.start("Hide", ""));
    // One of set A shown again on its own (ShowSelected's way): no longer hidden, so not saved in the set.
    doc.setState(back, false, false);
    CHECK(doc.hideSets().size() == 2);

    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_b36c_hide_sets.3dm").string();
    std::string error;
    CHECK(dn::write3dm(doc, path, &error));
    dn::Document again;
    CHECK(dn::read3dm(again, path, &error));
    std::filesystem::remove(path);
    CHECK(again.objects().size() == 6);
    // The objects by where they lie (ids are new in the opened model).
    auto at = [&](double y) {
        for (const dn::Object& o : again.objects())
            if (std::abs(o.geometry->BoundingBox().m_min.y - y) < 1e-9) return o.id;
        return dn::ObjectId(0);
    };
    CHECK(again.hideSets().size() == 2);
    CHECK(again.hideSets().count("A") && again.hideSets().at("A").size() == 2);
    CHECK(again.hideSets().count("C") && again.hideSets().at("C").size() == 1);
    for (double y : {0.0, 1.0, 2.0, 3.0}) CHECK(again.find(at(y))->hidden);
    CHECK(!again.find(at(4))->hidden && !again.find(at(5))->hidden);
    (void)shown;

    dn::CommandRunner run2{again};
    std::string said2;
    run2.onMessage([&](const std::string& m) { said2 += m + "\n"; });
    CHECK(run2.start("Show", "A"));
    CHECK(has(said2, "2 objects of set A shown."));
    CHECK(!again.find(at(0))->hidden && !again.find(at(1))->hidden);
    CHECK(again.find(at(2))->hidden && again.find(at(3))->hidden);
    CHECK(run2.start("Show", "C"));
    CHECK(has(said2, "of set C shown."));
    CHECK(!again.find(at(2))->hidden && again.find(at(3))->hidden);

    // Saved again with no sets left: no string written, nothing read back.
    CHECK(dn::write3dm(again, path, &error));
    dn::Document third;
    CHECK(dn::read3dm(third, path, &error));
    std::filesystem::remove(path);
    CHECK(third.hideSets().empty());
}
