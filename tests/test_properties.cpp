// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Object properties (docs/commands/properties_panel.md): name and display colour in the model and in files.
#include <cstdlib>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
}  // namespace

TEST(properties_name_colour)
{
    dn::Document d;
    dn::CommandRunner run{d};
    const auto a = d.add(ON_LineCurve(P(0, 0), P(10, 0)));
    // 3: a name, one undo takes it back.
    d.beginUndo("Properties");
    d.setObjectName(a, "\xE9\x97\xA8-01");  // 门-01
    d.endUndo();
    CHECK(d.find(a)->name == "\xE9\x97\xA8-01");
    run.typed("Undo");
    CHECK(d.find(a)->name.empty());
    // 5: its own colour wins over the layer's; back to ByLayer.
    CHECK(d.displayColor(*d.find(a)) == d.layers()[0].color);
    d.setObjectColor(a, ON_Color(255, 0, 0));
    CHECK(d.displayColor(*d.find(a)) == ON_Color(255, 0, 0));
    d.setObjectColor(a, ON_Color::UnsetColor);
    CHECK(d.displayColor(*d.find(a)) == d.layers()[0].color);
    // 4: on another layer it takes that layer's colour.
    d.setObjectLayer(a, 2);
    CHECK(d.displayColor(*d.find(a)) == d.layers()[2].color);
    // A copy keeps the name and colour.
    d.setObjectName(a, "door");
    d.setObjectColor(a, ON_Color(0, 128, 255));
    d.setSelection({a});
    for (const char* t : {"Copy", "0,0,0", "0,5,0", ""}) run.typed(t);
    CHECK(d.objects().size() == 2 && d.objects().back().name == "door" && d.objects().back().color == ON_Color(0, 128, 255));
}

TEST(properties_file)
{
    dn::Document d;
    const auto a = d.add(ON_LineCurve(P(0, 0), P(10, 0)));
    d.add(ON_LineCurve(P(0, 5), P(10, 5)));
    d.setObjectName(a, "\xE9\x97\xA8-01");
    d.setObjectColor(a, ON_Color(200, 30, 40));
    d.setObjectLinetype(a, d.linetypeIndex(L"Dashed"));
    // 9: saved and read back.
    const char* keep = std::getenv("DNURBS_PROPS_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_props.3dm").string();
    CHECK(dn::write3dm(d, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file));
    CHECK(back.objects().size() == 2);
    if (back.objects().size() == 2) {
        const auto& o = back.objects()[0];
        CHECK(o.name == "\xE9\x97\xA8-01" && o.color == ON_Color(200, 30, 40) && o.linetype >= 0);
        CHECK(back.objects()[1].name.empty() && back.objects()[1].color == ON_Color::UnsetColor);
    }
    if (!keep) std::filesystem::remove(file);
}
