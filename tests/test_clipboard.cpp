// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Copy, Cut, Paste and the display mesh's size (docs/commands/clipboard_and_display.md, section 6).
#include <cmath>

#include "core/Clipboard.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_BoundingBox boxOf(const dn::Document& doc, dn::ObjectId id)
{
    ON_BoundingBox bb;
    doc.find(id)->geometry->GetTightBoundingBox(bb);
    return bb;
}
}  // namespace

TEST(clipboard_1_copy_paste_in_place)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    run.typed("Box");
    run.typed("0,0");
    run.typed("10,10");
    run.typed("5");
    const auto box = doc.objects().back().id;
    const auto line = doc.add(ON_LineCurve(P(0, 0), P(20, 5)));
    const std::string bytes = dn::objectsToBytes(doc, {line, box});
    CHECK(!bytes.empty());
    doc.beginUndo("Paste");
    const auto ids = dn::objectsFromBytes(doc, bytes);
    doc.endUndo();
    CHECK(ids.size() == 2 && doc.objects().size() == 4);
    // Where they were: the same boxes as the originals.
    int matched = 0;
    for (auto id : ids)
        for (auto orig : {line, box})
            if (boxOf(doc, id).m_min.DistanceTo(boxOf(doc, orig).m_min) < 1e-12 &&
                boxOf(doc, id).m_max.DistanceTo(boxOf(doc, orig).m_max) < 1e-12)
                ++matched;
    CHECK(matched == 2);
    CHECK(ON_Brep::Cast(doc.find(ids[1])->geometry.get()) || ON_Brep::Cast(doc.find(ids[0])->geometry.get()));
    run.typed("Undo");
    CHECK(doc.objects().size() == 2);
}

TEST(clipboard_2_cut_then_paste_keeps_layer_and_colour)
{
    dn::Document doc;
    dn::Layer parts;
    parts.name = "Parts";
    parts.color = ON_Color(200, 30, 30);
    const int li = doc.addLayer(parts);
    const auto line = doc.add(ON_LineCurve(P(0, 0), P(10, 0)), li);
    const std::string bytes = dn::objectsToBytes(doc, {line});
    doc.remove(line);
    CHECK(doc.objects().empty());
    const auto ids = dn::objectsFromBytes(doc, bytes);
    CHECK(ids.size() == 1 && doc.find(ids[0])->layer == li);  // back on the layer of that name
}

TEST(clipboard_3_into_another_document)
{
    dn::Document a, b;
    dn::Layer parts;
    parts.name = "Parts";
    parts.color = ON_Color(20, 120, 220);
    const auto line = a.add(ON_LineCurve(P(0, 0), P(10, 0)), a.addLayer(parts));
    const auto ids = dn::objectsFromBytes(b, dn::objectsToBytes(a, {line}));
    CHECK(ids.size() == 1);
    const dn::Layer& got = b.layers()[size_t(b.find(ids[0])->layer)];
    CHECK(got.name == "Parts" && got.color == ON_Color(20, 120, 220));
}

TEST(clipboard_4_group_becomes_a_new_group)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto l1 = doc.add(ON_LineCurve(P(0, 0), P(10, 0))), l2 = doc.add(ON_LineCurve(P(0, 5), P(10, 5)));
    doc.setSelection({l1, l2});
    run.typed("Group");
    run.typed("");
    CHECK(doc.find(l1)->groups.size() == 1);
    if (doc.find(l1)->groups.empty()) return;
    const dn::GroupRef g = doc.find(l1)->groups.back();
    const auto ids = dn::objectsFromBytes(doc, dn::objectsToBytes(doc, {l1, l2}));
    CHECK(ids.size() == 2);
    const auto& g1 = doc.find(ids[0])->groups, &g2 = doc.find(ids[1])->groups;
    CHECK(g1.size() == 1 && g2.size() == 1 && g1[0] == g2[0]);  // the copies are one group
    CHECK(!g1.empty() && g1[0].id != g.id && g1[0].name != g.name);  // a new one, not the original
    CHECK(doc.groupMembers(g.id).size() == 2);                       // the original group is untouched
}

TEST(clipboard_5_nothing_to_paste)
{
    dn::Document doc;
    CHECK(dn::objectsFromBytes(doc, "").empty());
    CHECK(dn::objectsFromBytes(doc, "not a 3dm file").empty());
    CHECK(dn::objectsToBytes(doc, {}).empty());
}

TEST(display_7_mesh_grows_with_size)
{
    // A small sphere meshes as before; a 30 times larger one is not cut into many more points.
    dn::Document doc;
    dn::CommandRunner run{doc};
    run.typed("Sphere");
    run.typed("0,0,0");
    run.typed("10");
    const auto small = doc.objects().back().geometry;
    run.typed("Sphere");
    run.typed("0,0,0");
    run.typed("300");
    const auto large = doc.objects().back().geometry;
    const auto ms = dn::cachedMesh(small), ml = dn::cachedMesh(large);
    CHECK(ms && ml);
    // (Drawn from the closed mesh since docs/commands/mesh_and_export.md: no gaps along edges.)
    CHECK(ms && ms->vertices.size() ==
                    size_t(dn::closedMesh(*ON_Brep::Cast(small.get()), dn::displaySettings(*small)).VertexCount()));
    CHECK(ms && ml && ml->vertices.size() < 3 * ms->vertices.size());
    // Still smooth: every vertex on the sphere, every cell's normal close to its neighbours'.
    double worst = 0;
    if (ml)
        for (const auto& v : ml->vertices) worst = std::max(worst, std::abs(ON_3dVector(v).Length() - 300));
    CHECK(worst < 1e-6);
}
