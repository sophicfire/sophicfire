// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Linetypes (docs/commands/linetypes.md, section 5).
#include <cstdlib>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Linetypes.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
std::string name(const ON_Linetype* lt)
{
    if (!lt) return "Continuous";
    const ON_String s(lt->Name());
    return s.Array() ? s.Array() : "";
}
}  // namespace

TEST(linetype_patterns)
{
    // 1: Dashed is 8 on, 4 off on the screen; the standard set is there in a new document.
    dn::Document d;
    CHECK(d.linetypes().size() == 7);
    const int dashed = d.linetypeIndex(L"Dashed");
    CHECK(dashed >= 0);
    const auto p = dn::screenPattern(d.linetypes()[size_t(dashed)]);
    CHECK(p[0] == 8 && p[1] == 4 && p[2] == 0);
    CHECK(dn::isSolid(dn::screenPattern(d.linetypes()[size_t(d.linetypeIndex(L"Continuous"))])));
    const auto c = dn::screenPattern(d.linetypes()[size_t(d.linetypeIndex(L"Center"))]);
    CHECK(c[0] == 16 && c[1] == 4 && c[2] == 4 && c[3] == 4);
    // A file's own linetype: its segments scaled to about 24 pixels.
    ON_Linetype own;
    own.SetName(L"Mine");
    own.AppendSegment(ON_LinetypeSegment(2.0, ON_LinetypeSegment::eSegType::stLine));
    own.AppendSegment(ON_LinetypeSegment(1.0, ON_LinetypeSegment::eSegType::stSpace));
    const auto m = dn::screenPattern(own);
    CHECK(std::abs(m[0] - 16) < 1e-4 && std::abs(m[1] - 8) < 1e-4);
}

TEST(linetype_objects_and_layers)
{
    dn::Document d;
    dn::CommandRunner run{d};
    const auto a = d.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const auto b = d.add(ON_LineCurve(P(0, 5), P(10, 5)));
    // 2: the layer Center, its objects ByLayer: drawn Center.
    dn::Layer l = d.layers()[0];
    l.linetype = d.linetypeIndex(L"Center");
    d.beginUndo("Layer");
    d.setLayer(0, l);
    d.endUndo();
    CHECK(name(d.effectiveLinetype(*d.find(a))) == "Center");
    // 1, 3: SetLinetype Dashed on one, Continuous on the other: their own wins over the layer's.
    d.setSelection({a});
    run.typed("SetLinetype");
    CHECK(run.active() && run.prompt().options.size() == 8 && run.prompt().options[0].name == "ByLayer");
    run.typed("Dashed");
    CHECK(!run.active() && name(d.effectiveLinetype(*d.find(a))) == "Dashed");
    d.setSelection({b});
    run.typed("SetLinetype");
    run.typed("Continuous");
    CHECK(name(d.effectiveLinetype(*d.find(b))) == "Continuous");
    // 7: one undo puts it back.
    run.typed("Undo");
    CHECK(name(d.effectiveLinetype(*d.find(b))) == "Center");
    // ByLayer again.
    d.setSelection({a});
    run.typed("SetLinetype");
    run.typed("ByLayer");
    CHECK(d.find(a)->linetype == -1 && name(d.effectiveLinetype(*d.find(a))) == "Center");
    // 5: the display switch.
    CHECK(d.linetypeDisplay());
    run.typed("Togglelinetypedisplay");
    CHECK(!d.linetypeDisplay());
    run.typed("Togglelinetypedisplay");
    CHECK(d.linetypeDisplay());
    // A copy keeps its linetype.
    d.setSelection({a});
    run.typed("SetLinetype");
    run.typed("Hidden");
    d.setSelection({a});
    for (const char* t : {"Copy", "0,0,0", "0,20,0", ""}) run.typed(t);
    CHECK(d.objects().size() == 3 && name(d.effectiveLinetype(d.objects().back())) == "Hidden");
}

TEST(linetype_file)
{
    dn::Document d;
    const auto a = d.add(ON_LineCurve(P(0, 0), P(10, 0)));
    d.add(ON_LineCurve(P(0, 5), P(10, 5)));
    d.setObjectLinetype(a, d.linetypeIndex(L"DashDot"));
    dn::Layer l = d.layers()[0];
    l.linetype = d.linetypeIndex(L"Hidden");
    d.setLayer(0, l);
    // 8: saved and read back.
    const char* keep = std::getenv("DNURBS_LINETYPE_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_linetype.3dm").string();
    CHECK(dn::write3dm(d, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file));
    CHECK(back.objects().size() == 2);
    if (back.objects().size() == 2) {
        CHECK(name(back.effectiveLinetype(back.objects()[0])) == "DashDot");
        CHECK(back.objects()[1].linetype == -1 && name(back.effectiveLinetype(back.objects()[1])) == "Hidden");
    }
    if (!keep) std::filesystem::remove(file);
}

TEST(linetype_make2d_hidden_layer)
{
    // 11: Make2D's Hidden layer draws in the Hidden linetype.
    dn::Document d;
    dn::CommandRunner run{d};
    run.setViewLookup([](const std::string&) -> std::optional<dn::Make2DView> {
        dn::Make2DView v;
        v.name = "Perspective";
        v.perspective = true;
        v.eye = ON_3dPoint(40, -30, 35);
        v.forward = ON_3dPoint(5, 5, 5) - v.eye;
        v.forward.Unitize();
        v.right = ON_CrossProduct(v.forward, ON_3dVector::ZAxis);
        v.right.Unitize();
        v.up = ON_CrossProduct(v.right, v.forward);
        return v;
    });
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    d.setSelection({d.add(*box)});
    run.typed("Make2D");
    run.typed("HiddenLines");
    run.typed("");
    int hiddenLayer = -1;
    for (size_t i = 0; i < d.layers().size(); ++i)
        if (d.layers()[i].name == "Hidden") hiddenLayer = int(i);
    CHECK(hiddenLayer >= 0);
    if (hiddenLayer >= 0) {
        const int lt = d.layers()[size_t(hiddenLayer)].linetype;
        CHECK(lt >= 0 && name(&d.linetypes()[size_t(lt)]) == "Hidden");
    }
}
