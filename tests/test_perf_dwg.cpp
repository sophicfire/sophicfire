// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card PERF-DWG (docs/commands/dwg_import.md, 大图纸性能): a large drawing opens fast and stays responsive. The paths
// changed for it: a drawing's model taken over as it is (Document::adoptFrom), a new block added without working out
// every instance's box again, linetype uses counted in one pass, picking skipping what is not near the cursor.
#include <cmath>
#include <string>

#include "core/Blocks.h"
#include "core/Document.h"
#include "core/Linetypes.h"
#include "core/NamedItems.h"
#include "core/Picking.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// A block "B" of two lines and `n` instances of it in a row, 10 apart.
ON_UUID rowOfInstances(dn::Document& doc, int n)
{
    dn::BlockDefinition def;
    ON_CreateUuid(def.id);
    def.name = "B";
    for (const auto& [a, b] : {std::pair{P(0, 0), P(4, 0)}, std::pair{P(0, 0), P(0, 4)}}) {
        dn::BlockMember m;
        m.object.geometry = std::make_shared<ON_LineCurve>(a, b);
        def.members.push_back(m);
    }
    doc.setBlock(def);
    for (int i = 0; i < n; ++i) dn::addInstance(doc, def.id, ON_Xform::TranslationTransformation(i * 10.0, 0, 0));
    return def.id;
}
}  // namespace

TEST(perf_dwg_adopt_document)
{
    dn::Document window;
    int told = 0;
    window.setChangedCallback([&] { ++told; });
    window.setViewportIds({ON_CreateId(), ON_CreateId()});
    const auto viewports = window.viewportIds();
    window.add(ON_LineCurve(P(0, 0), P(1, 0)));  // an earlier model's object, with its undo history
    window.beginUndo("Line");
    window.add(ON_LineCurve(P(0, 1), P(1, 1)));
    window.endUndo();
    CHECK(window.canUndo());

    dn::Document drawing;
    drawing.setUnits(ON::LengthUnitSystem::Meters);
    drawing.reset({{"0", ON_Color::Black}, {"Walls", ON_Color(200, 0, 0)}}, 0);
    rowOfInstances(drawing, 3);
    drawing.add(ON_LineCurve(P(0, 0, 0), P(5, 5, 0)), 1);
    const size_t objects = drawing.objects().size();
    told = 0;
    window.adoptFrom(std::move(drawing));
    CHECK(told == 1);  // told once
    CHECK(window.objects().size() == objects && window.units() == ON::LengthUnitSystem::Meters);
    CHECK(window.layers().size() == 2 && window.layers()[1].name == "Walls");
    CHECK(window.blockNamed("B") && dn::blockInstances(window, window.blockNamed("B")->id).size() == 3);
    CHECK(!window.canUndo() && !window.canRedo());  // a different model: no history
    CHECK(window.viewportIds() == viewports);     // the window's viewports keep their ids
    CHECK(window.selected().empty());
    // Changes are told as before, and undo works on the new model.
    told = 0;
    window.beginUndo("Line");
    const dn::ObjectId id = window.add(ON_LineCurve(P(9, 9), P(10, 9)));
    window.endUndo();
    CHECK(told > 0 && window.find(id));
    CHECK(window.undo() && !window.find(id) && window.objects().size() == objects);
}

TEST(perf_dwg_new_block_keeps_boxes)
{
    dn::Document doc;
    const ON_UUID b = rowOfInstances(doc, 4);
    const unsigned version = doc.blocksVersion();
    // A new block nobody uses: the instances of B keep their boxes; the version moves on.
    dn::BlockDefinition c;
    ON_CreateUuid(c.id);
    c.name = "C";
    dn::BlockMember m;
    m.object.geometry = std::make_shared<ON_LineCurve>(P(0, 0), P(1, 1));
    c.members.push_back(m);
    doc.beginUndo("Block");
    doc.setBlock(c);
    doc.endUndo();
    CHECK(doc.blocksVersion() != version && doc.blocks().size() == 2);
    for (dn::ObjectId id : dn::blockInstances(doc, b)) {
        const ON_InstanceRef* r = dn::instanceRef(*doc.find(id));
        CHECK(r && r->m_bbox.IsValid() && std::abs(r->m_bbox.Diagonal().Length() - std::sqrt(32.0)) < 1e-9);
    }
    // Undone: gone again; redone: back.
    CHECK(doc.undo() && doc.blocks().size() == 1 && !doc.blockNamed("C"));
    CHECK(doc.redo() && doc.blocks().size() == 2 && doc.blockNamed("C"));
    // A change to a block in use still moves its instances' boxes.
    dn::BlockDefinition bigger = *doc.block(b);
    bigger.members[0].object.geometry = std::make_shared<ON_LineCurve>(P(0, 0), P(8, 0));
    doc.setBlock(bigger);
    const ON_InstanceRef* r = dn::instanceRef(*doc.find(dn::blockInstances(doc, b).front()));
    CHECK(r && std::abs(r->m_bbox.m_max.x - 8) < 1e-9);
    // An instance added after the block: its box is there.
    const dn::ObjectId late = dn::addInstance(doc, c.id, ON_Xform::TranslationTransformation(0, 20, 0));
    const ON_InstanceRef* lr = dn::instanceRef(*doc.find(late));
    CHECK(lr && lr->m_bbox.IsValid() && std::abs(lr->m_bbox.m_max.y - 21) < 1e-9);
}

TEST(perf_dwg_linetype_use_counts)
{
    dn::Document doc;
    doc.setLinetypes(dn::standardLinetypes());
    const int n = int(doc.linetypes().size());
    CHECK(n >= 3);
    const dn::ObjectId a = doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
    doc.add(ON_LineCurve(P(0, 1), P(1, 1)));
    doc.setObjectLinetype(a, 1);
    dn::Layer l = doc.layers()[0];
    l.linetype = 2;
    doc.setLayer(0, l);
    const auto counts = dn::linetypeUseCounts(doc);
    CHECK(int(counts.size()) == n);
    for (int i = 0; i < n; ++i) CHECK(counts[size_t(i)] == dn::linetypeUses(doc, i));
    CHECK(counts[1] == 1 && counts[2] == 1);
}

TEST(perf_dwg_picking_skips_far_instances)
{
    dn::Document doc;
    rowOfInstances(doc, 200);
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(p.x * 10, -p.y * 10); };
    // A click on the 51st instance's horizontal line picks that instance, and only it.
    const auto under = dn::pickAll(doc, top, ON_2dPoint(5020, 0), 3);
    CHECK(under.size() == 1);
    if (!under.empty()) {
        const ON_InstanceRef* r = dn::instanceRef(*doc.find(under[0]));
        CHECK(r && std::abs(r->m_xform.m_xform[0][3] - 500) < 1e-9);
    }
    // Nothing near: nothing picked.
    CHECK(dn::pickAll(doc, top, ON_2dPoint(505 * 10, -300), 3).empty());
    // A window round instances 3 to 5 takes those three; a crossing box touching the 8th's line takes it.
    const auto in = dn::pickInRect(doc, top, ON_2dPoint(295, -50), ON_2dPoint(555, 5), false);
    CHECK(in.size() == 3);
    const auto crossing = dn::pickInRect(doc, top, ON_2dPoint(815, -10), ON_2dPoint(825, 10), true);
    CHECK(crossing.size() == 1);
    // A plain curve far from the cursor is skipped; one under it is found.
    const dn::ObjectId line = doc.add(ON_LineCurve(P(0, -50), P(10, -50)));
    const auto onLine = dn::pickAll(doc, top, ON_2dPoint(50, 500), 3);
    CHECK(onLine.size() == 1 && onLine[0] == line);
}
