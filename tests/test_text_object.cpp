// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// TextObject (docs/commands/text_object.md): the geometry made from outlines (fonts are read by the window).
#include <cmath>
#include <cstdio>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/SurfaceTools.h"
#include "core/TextObject.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
std::shared_ptr<const ON_Curve> rect(double x0, double y0, double x1, double y1)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0), P(x1, y0), P(x1, y1), P(x0, y1), P(x0, y0)}) pl.Append(p);
    return std::make_shared<ON_PolylineCurve>(pl);
}
// An "O"-like letter (a square ring) and a bar beside it.
dn::TextRequest letters(dn::TextOutput out, double thickness = 2)
{
    dn::TextRequest r;
    r.loops = {rect(0, 0, 6, 10), rect(2, 2, 4, 8), rect(8, 0, 10, 10)};
    r.output = out;
    r.thickness = thickness;
    return r;
}
}  // namespace

TEST(text_object_geometry)
{
    std::string why;
    auto curves = dn::textGeometry(letters(dn::TextOutput::Curves), 0.001, why);
    CHECK(curves.size() == 3 && why.empty());
    auto srfs = dn::textGeometry(letters(dn::TextOutput::Surfaces), 0.001, why);
    CHECK(srfs.size() == 2);  // the ring (one face with a hole) and the bar
    if (srfs.size() == 2) {
        const auto* ring = ON_Brep::Cast(srfs[0].get());
        CHECK(ring && ring->m_F.Count() == 1 && ring->m_L.Count() == 2);
    }
    auto solids = dn::textGeometry(letters(dn::TextOutput::Solids, 2), 0.001, why);
    CHECK(solids.size() == 2);
    double vol = 0;
    for (const auto& g : solids) {
        const auto* b = ON_Brep::Cast(g.get());
        CHECK(b && b->IsValid() && b->IsSolid());
        if (b) vol += dn::meshVolume(*b);
        if (b) CHECK(std::abs(b->BoundingBox().m_max.z - 2) < 1e-9 && std::abs(b->BoundingBox().m_min.z) < 1e-9);
    }
    CHECK(std::abs(vol - 2 * (60 - 12 + 20)) < 1e-6);
}

TEST(text_object_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said = m; });
    // No window to ask: refused.
    run.typed("TextObject");
    CHECK(!run.active() && doc.objects().empty());
    // Cancelled window: nothing.
    run.setTextAsker([] { return std::optional<dn::TextRequest>(); });
    run.typed("TextObject");
    CHECK(!run.active() && doc.objects().empty());
    // Placed at (100, 50, 0) in Top: grouped, selected, one undo.
    run.setTextAsker([] { return std::optional<dn::TextRequest>(letters(dn::TextOutput::Solids, 2)); });
    run.typed("TextObject");
    CHECK(run.active());
    CHECK(!run.preview(P(1, 1)).curves.empty());
    run.typed("100,50,0");
    CHECK(!run.active() && doc.objects().size() == 2 && doc.selected().size() == 2 && said == "2 objects made.");
    const ON_BoundingBox bb = doc.objects().front().geometry->BoundingBox();
    CHECK(std::abs(bb.m_min.x - 100) < 1e-9 && std::abs(bb.m_min.y - 50) < 1e-9);
    CHECK(doc.groups().size() == 1 && doc.groupMembers(doc.groups()[0].id).size() == 2);
    run.typed("Undo");
    CHECK(doc.objects().empty());
    // Empty text: nothing, and it says so.
    run.setTextAsker([] { return std::optional<dn::TextRequest>(dn::TextRequest{}); });
    run.typed("TextObject");
    CHECK(!run.active() && doc.objects().empty() && said.find("No letters") != std::string::npos);
}

TEST(text_object_explode_grouped_surfaces)
{
    // Text made as surfaces: each piece one face, all in a group. Explode takes them out of the group (one undo).
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said = m; });
    run.setTextAsker([] { return std::optional<dn::TextRequest>(letters(dn::TextOutput::Surfaces)); });
    run.typed("TextObject");
    run.typed("0,0,0");
    CHECK(doc.objects().size() == 2 && doc.selected().size() == 2);
    run.typed("Explode");
    CHECK(doc.objects().size() == 2 && said == "2 objects taken out of their group.");
    CHECK(doc.groups().empty() && doc.selected().size() == 2);
    run.typed("Undo");
    CHECK(doc.groups().size() == 1);
}

TEST(text_object_options_without_window)
{
    // Card 39M2c: an AI client or a script drives it: no window; the settings are options, then the point.
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said, given;
    bool asked = false;
    run.onMessage([&](const std::string& m) { said = m; });
    run.setScriptedCheck([] { return true; });
    run.setTextAsker([&] {
        asked = true;  // the window is never asked
        return std::optional<dn::TextRequest>();
    });
    bool settingsOk = false;
    run.setTextMaker([&](const dn::TextGiven& g) {
        given = g.text;
        settingsOk = g.height && *g.height == 5 && g.output && *g.output == dn::TextOutput::Solids && g.thickness && *g.thickness == 2;
        return std::optional<dn::TextRequest>(letters(dn::TextOutput::Solids, 2));
    });
    run.typed("TextObject");
    CHECK(run.active() && run.prompt().text.find("Text to make") != std::string::npos);
    CHECK(said.find("Text=") != std::string::npos);  // says how to give it
    run.typed("Height=5");
    run.typed("Output=Solids");
    run.typed("Thickness=2");
    run.typed("Text=AB C");
    CHECK(run.active() && run.prompt().text == "Point to place the text" && given == "AB C" && settingsOk);
    run.typed("10,0,0");
    CHECK(!run.active() && doc.objects().size() == 2 && said == "2 objects made." && !asked);
    run.typed("Undo");
    CHECK(doc.objects().empty());
    // A point before any text: asked for the text; Enter then ends it saying why.
    run.typed("TextObject");
    run.typed("0,0,0");
    CHECK(run.active() && said.find("Give the text first") != std::string::npos);
    std::string all;
    run.onMessage([&](const std::string& m) { said = m, all += m + "\n"; });
    run.typed("");
    CHECK(!run.active() && doc.objects().empty() && all.find("no text given") != std::string::npos);
    // A wrong value is said, and the command goes on.
    run.typed("TextObject");
    run.typed("Output=Wood");
    CHECK(run.active() && said.find("Curves, Surfaces or Solids") != std::string::npos);
    run.input(dn::Input::escape());
    CHECK(!run.active() && !asked);
}
