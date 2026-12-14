// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// More selection commands and the selection filter (docs/commands/select_more.md, section 5).
#include <memory>
#include <string>

#include "core/Annotation.h"
#include "core/Blocks.h"
#include "core/CommandRunner.h"
#include "core/Dimension.h"
#include "core/Document.h"
#include "core/MoreDims.h"
#include "core/SelectionFilter.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(double x = 0)
{
    ON_3dPoint c[8] = {P(x, 0, 0), P(x + 1, 0, 0), P(x + 1, 1, 0), P(x, 1, 0), P(x, 0, 1), P(x + 1, 0, 1), P(x + 1, 1, 1), P(x, 1, 1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

// Three triangles sharing one edge (a fin): non-manifold.
ON_Mesh fin()
{
    ON_Mesh m(3, 5, false, false);
    m.SetVertex(0, P(0, 0, 0)), m.SetVertex(1, P(0, 0, 1));
    m.SetVertex(2, P(1, 0, 0)), m.SetVertex(3, P(-1, 0, 0)), m.SetVertex(4, P(0, 1, 0));
    m.SetTriangle(0, 0, 1, 2), m.SetTriangle(1, 0, 1, 3), m.SetTriangle(2, 0, 1, 4);
    return m;
}

ON_Mesh quad()
{
    ON_Mesh m(1, 4, false, false);
    m.SetVertex(0, P(0, 0, 5)), m.SetVertex(1, P(1, 0, 5)), m.SetVertex(2, P(1, 1, 5)), m.SetVertex(3, P(0, 1, 5));
    m.SetQuad(0, 0, 1, 2, 3);
    return m;
}

struct Scene {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::ObjectId line = 0, finMesh = 0, solid = 0, leader = 0, linear = 0, angular = 0, radial = 0, ordinate = 0, center = 0,
                 dashed = 0, instance = 0;
    Scene()
    {
        line = doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
        dashed = doc.add(ON_LineCurve(P(0, 2), P(5, 2)));
        doc.setObjectLinetype(dashed, doc.linetypeIndex(L"Dashed"));
        finMesh = doc.add(fin());
        doc.add(quad());
        solid = doc.add(*box());
        leader = doc.add(*dn::makeLeader({P(0, 0), P(3, 3)}, ON_xy_plane, "note"));
        linear = doc.add(*dn::makeLinearDimension(dn::DimKind::Aligned, ON_xy_plane, P(0, 0), P(5, 0), P(2, -2)));
        angular = doc.add(*dn::makePointsAngleDimension(P(0, 0), P(5, 0), P(0, 5), P(2, 2)));
        radial = doc.add(*dn::makeRadialDimension(false, ON_Circle(P(20, 0), 2), P(23, 1)));
        ordinate = doc.add(*dn::makeOrdinateDimension(ON_xy_plane, P(0, 0), P(4, 3), P(6, 5)));
        center = doc.add(*dn::makeCentermark(ON_Circle(P(20, 0), 2), false));
        dn::BlockDefinition b;
        b.id = ON_CreateId();
        b.name = "B";
        dn::BlockMember m;
        m.object.geometry = std::make_shared<ON_LineCurve>(P(0, 0), P(1, 0));
        b.members = {m};
        doc.setBlock(b);
        instance = dn::addInstance(doc, b.id, ON_Xform::TranslationTransformation(30, 0, 0));
    }
    std::vector<dn::ObjectId> sel(const char* cmd, const std::string& args = {})
    {
        doc.clearSelection();
        run.start(cmd, args);
        return doc.selected();
    }
};

}  // namespace

TEST(select_more_1_each_kind)
{
    Scene s;
    using V = std::vector<dn::ObjectId>;
    CHECK(s.sel("SelLeader") == V{s.leader});
    CHECK(s.sel("SelDimLinear") == V{s.linear});
    CHECK(s.sel("SelDimAngular") == V{s.angular});
    CHECK(s.sel("SelDimRadial") == V{s.radial});
    CHECK(s.sel("SelDimOrdinate") == V{s.ordinate});
    CHECK(s.sel("SelDimCentermark") == V{s.center});
    CHECK(s.sel("SelNonManifold") == V{s.finMesh});  // 6
    CHECK(s.sel("SelVolumeObject") == V{s.solid});
    CHECK(s.sel("SelExtrusion").empty());
    CHECK(s.sel("SelPicture").empty());
    CHECK(s.sel("SelControls").empty());
    CHECK(s.sel("SelLinetype", "Dashed") == V{s.dashed});
    // By layer counts: the line's layer gets a linetype, then the line (and everything on that layer without its own) is
    // drawn with it.
    CHECK(s.sel("SelLinetype", "Continuous").size() == s.doc.objects().size() - 1);
    CHECK(s.sel("SelLayerNumber", "0").size() == s.doc.objects().size());
    CHECK(s.sel("SelLayerNumber", "1").empty());
    // Hidden ones are passed over.
    s.doc.setState(s.leader, true, false);
    CHECK(s.sel("SelLeader").empty());
    // Text overrides and style overrides.
    CHECK(s.sel("SelDimTextOverride").empty());  // "<>" and "R<>" show the measured value
    {
        std::unique_ptr<ON_DimLinear> d(ON_DimLinear::Cast(s.doc.find(s.linear)->geometry->Duplicate()));
        d->SetUserText(L"About 5");
        s.doc.replace(s.linear, *d);
    }
    CHECK(s.sel("SelDimTextOverride") == V{s.linear});
    CHECK(s.sel("SelDimOverride").empty());
    {
        std::unique_ptr<ON_DimRadial> d(ON_DimRadial::Cast(s.doc.find(s.radial)->geometry->Duplicate()));
        auto* over = new ON_DimStyle(s.doc.effectiveDimStyle(*d).CreateOverrideCandidate());
        over->SetTextHeight(over->TextHeight() * 2);
        CHECK(d->SetOverrideDimensionStyle(over));
        s.doc.replace(s.radial, *d);
    }
    CHECK(s.sel("SelDimOverride") == V{s.radial});
}

TEST(select_more_5_sel_id)
{
    Scene s;
    char id[48];
    ON_UuidToString(s.doc.find(s.solid)->uuid, id);
    CHECK(s.sel("SelID", id) == std::vector<dn::ObjectId>{s.solid});
    CHECK(s.sel("SelID", std::string("{") + id + "}") == std::vector<dn::ObjectId>{s.solid});  // pasted with braces
    CHECK(s.sel("SelID", "#" + std::to_string(s.line)) == std::vector<dn::ObjectId>{s.line});
    std::string said;
    s.run.onMessage([&](const std::string& m) { said += m; });
    CHECK(s.sel("SelID", "1a2b3c4d-0000-0000-0000-000000000000").empty());
    CHECK(said.find("No object has the ID") != std::string::npos);
    // Every object gets its own ID; a copy a new one.
    CHECK(ON_UuidIsNotNil(s.doc.find(s.line)->uuid) && s.doc.find(s.line)->uuid != s.doc.find(s.dashed)->uuid);
}

TEST(select_more_control_points)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const dn::ObjectId c = doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    run.start("SelControlPoint");
    CHECK(!doc.hasSelectedPoints());
    doc.setPointsOn(c, true);
    run.start("SelControlPoint");
    CHECK(doc.selectedPoints()[c].size() == 2);
}

TEST(select_more_2_4_filter)
{
    using dn::filterKinds;
    // 2: only curves: a box over everything takes only curves (what applySelection does with the filter).
    const unsigned onlyCurves = dn::SelectCurves;
    CHECK(dn::filterActive(onlyCurves) && !dn::filterActive(dn::kFilterAll));
    Scene s;
    size_t taken = 0, curves = 0;
    for (const dn::Object& o : s.doc.objects()) {
        taken += dn::selectKindAllows(dn::filteredKinds(dn::SelectAnyKind, onlyCurves), *o.geometry);
        curves += ON_Curve::Cast(o.geometry.get()) != nullptr;
    }
    CHECK(taken == curves && curves == 2);
    // The command's kinds and the filter both apply: a step taking curves with the filter allowing only meshes takes none.
    CHECK(!dn::selectKindAllows(dn::filteredKinds(dn::SelectCurves, dn::SelectMeshes), *s.doc.find(s.line)->geometry));
    // Blocks, SubD and clipping planes are kinds of their own.
    CHECK(dn::selectKindAllows(dn::SelectBlocks, *s.doc.find(s.instance)->geometry));
    CHECK(!dn::selectKindAllows(dn::SelectCurves, *s.doc.find(s.instance)->geometry));
    ON_ClippingPlaneSurface clip;
    CHECK(dn::selectKindAllows(dn::SelectClippingPlanes, clip) && !dn::selectKindAllows(dn::SelectSurfaces, clip));
    // 3: kept as the names of the kinds turned off, read back the same.
    const unsigned f = dn::kFilterAll & ~dn::SelectMeshes & ~dn::SelectBlocks;
    CHECK(dn::filterOffNames(f) == "Meshes,Blocks");
    CHECK(dn::filterFromOffNames("Meshes,Blocks") == f);
    CHECK(dn::filterFromOffNames("") == dn::kFilterAll);
    // The commands (the window's hooks given here as a plain value).
    unsigned filter = dn::kFilterAll;
    bool shown = false;
    s.run.setSelectionFilterHooks([&] { return filter; }, [&](unsigned v) { filter = v; }, [&] { shown = true; });
    s.run.start("SelectionFilter");
    CHECK(shown && s.run.active());  // the panel, and the options on the command line
    s.run.input(dn::Input::enter());
    s.run.start("SelectionFilter", "Curves=Off");
    CHECK(!(filter & dn::SelectCurves) && s.run.active());
    s.run.typed("Meshes");  // clicking an option turns it over
    CHECK(!(filter & dn::SelectMeshes));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(dn::filterText(filter) == "everything but Curves, Meshes");
    CHECK(dn::filterText(dn::SelectCurves) == "Curves");
    // 4: SelectionFilterNone: everything can be picked again.
    s.run.start("SelectionFilterNone");
    CHECK(filter == dn::kFilterAll);
}
