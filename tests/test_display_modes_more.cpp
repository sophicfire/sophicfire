// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SetObjectDisplayMode and RefreshShade (docs/commands/display_modes_more.md, section 5 row 5; the pictures are in
// dnurbs_viewport_tests).
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/ObjectDisplayMode.h"
#include "core/Picking.h"
#include "testing.h"

namespace {
ON_Brep boxBrep(double x0)
{
    ON_3dPoint c[8] = {ON_3dPoint(x0, 0, 0),      ON_3dPoint(x0 + 10, 0, 0),  ON_3dPoint(x0 + 10, 10, 0), ON_3dPoint(x0, 10, 0),
                       ON_3dPoint(x0, 0, 10),     ON_3dPoint(x0 + 10, 0, 10), ON_3dPoint(x0 + 10, 10, 10), ON_3dPoint(x0, 10, 10)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    return *b;
}

struct Setup {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::vector<std::string> said;
    dn::ObjectId a = 0, b = 0;
    Setup()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        a = doc.add(boxBrep(0));
        b = doc.add(boxBrep(20));
    }
};
}  // namespace

TEST(object_display_mode_names)
{
    CHECK(dn::objectDisplayModeNames().size() == 11);
    CHECK(dn::objectDisplayModeNamed("xray") == "X-Ray");
    CHECK(dn::objectDisplayModeNamed("x_ray") == "X-Ray");
    CHECK(dn::objectDisplayModeNamed("WIREFRAME") == "Wireframe");
    CHECK(dn::objectDisplayModeNamed("Raytraced").empty());  // not made: no ray-traced display mode
    CHECK(dn::objectDisplayModeNamed("UseViewport").empty());
    // The file ids are the standard ones Rhino uses, and come back as the same names.
    CHECK(dn::displayModeFileId("Wireframe") == ON_StandardDisplayModeId::Wireframe);
    CHECK(dn::displayModeFileId("Arctic") == ON_StandardDisplayModeId::AmbientOcclusion);
    for (const std::string& n : dn::objectDisplayModeNames()) CHECK(dn::displayModeFromFileId(dn::displayModeFileId(n)) == n);
    CHECK(dn::displayModeFromFileId(ON_StandardDisplayModeId::RenderedShadows) == "Rendered");
}

TEST(set_object_display_mode_command)
{
    // Row 5: one object in Wireframe while the views are shaded; an undo step; saved and read back.
    Setup s;
    s.doc.setSelection({s.a});
    s.run.typed("SetObjectDisplayMode");
    CHECK(s.run.active());
    s.run.typed("Wireframe");
    CHECK(!s.run.active());
    CHECK(s.doc.find(s.a)->displayMode == "Wireframe");
    CHECK(s.doc.find(s.b)->displayMode.empty());
    CHECK(s.doc.anyObjectDisplayMode());
    CHECK(s.doc.undoName() == "SetObjectDisplayMode");
    s.doc.undo();
    CHECK(s.doc.find(s.a)->displayMode.empty());
    CHECK(!s.doc.anyObjectDisplayMode());
    s.doc.redo();
    CHECK(s.doc.find(s.a)->displayMode == "Wireframe");
    // The option typed with the command, and UseViewport back.
    s.doc.setSelection({s.b});
    s.run.start("SetObjectDisplayMode", "Mode=Technical");
    CHECK(!s.run.active());
    CHECK(s.doc.find(s.b)->displayMode == "Technical");
    s.doc.setSelection({s.b});
    s.run.start("SetObjectDisplayMode", "Mode=UseViewport");
    CHECK(s.doc.find(s.b)->displayMode.empty());
    // Nothing selected: asks for objects, then the mode.
    s.doc.setSelection({});
    s.run.typed("SetObjectDisplayMode");
    CHECK(s.run.active());
    s.doc.setSelection({s.b});
    s.run.input(dn::Input::enter());
    CHECK(s.run.active());
    s.run.typed("Rendered");
    CHECK(!s.run.active() && s.doc.find(s.b)->displayMode == "Rendered");
    s.doc.setSelection({s.b});
    s.run.typed("SetObjectDisplayMode");
    s.run.typed("Raytraced");  // not a mode here: asked again
    CHECK(s.run.active() && s.doc.find(s.b)->displayMode == "Rendered");
    s.run.input(dn::Input::escape());

    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_object_display_mode.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    // In the file: the object's display mode reference for all viewports, with the standard id.
    {
        ONX_Model model;
        CHECK(model.Read(path.c_str()));
        int found = 0;
        ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
        for (const ON_ModelComponent* c = it.FirstComponent(); c; c = it.NextComponent()) {
            const auto* mg = ON_ModelGeometryComponent::Cast(c);
            const ON_3dmObjectAttributes* at = mg ? mg->Attributes(nullptr) : nullptr;
            if (!at) continue;
            for (int i = 0; i < at->m_dmref.Count(); ++i)
                if (ON_UuidIsNil(at->m_dmref[i].m_viewport_id) &&
                    (at->m_dmref[i].m_display_material_id == ON_StandardDisplayModeId::Wireframe ||
                     at->m_dmref[i].m_display_material_id == ON_StandardDisplayModeId::Rendered))
                    ++found;
        }
        CHECK(found == 2);
    }
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == 2);
    // Matched by the object's ID (undo and redo changed the order of the list).
    auto modeOf = [&](dn::ObjectId id) {
        for (const dn::Object& o : back.objects())
            if (o.uuid == s.doc.find(id)->uuid) return o.displayMode;
        return std::string("?");
    };
    CHECK(modeOf(s.a) == "Wireframe");
    CHECK(modeOf(s.b) == "Rendered");
    std::filesystem::remove(path);
}

TEST(refresh_shade_remakes_display_meshes)
{
    auto g = std::make_shared<const ON_Brep>(boxBrep(0));
    const auto first = dn::cachedMesh(g);
    CHECK(first && dn::cachedMesh(g) == first);  // kept
    dn::refreshDisplayMeshes();
    const auto again = dn::cachedMesh(g);
    CHECK(again && again != first);  // made again
    CHECK(again->vertices.size() == first->vertices.size());
}

TEST(technical_edges_are_boundaries_and_creases)
{
    // Row 1: a box's 12 edges; a sphere none (its seam is smooth: its outline comes from the faces).
    auto box = std::make_shared<const ON_Brep>(boxBrep(0));
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 0, 0), 5)));
    auto sphere = std::shared_ptr<const ON_Brep>(ball.release());
    CHECK(dn::cachedCreaseEdges(box)->size() == 12);
    CHECK(dn::cachedCreaseEdges(sphere)->empty());
    CHECK(dn::cachedEdges(sphere)->empty());  // nor in Pen and Arctic (card 77M: a smooth seam is no edge of the form)
}
