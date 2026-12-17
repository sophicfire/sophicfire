// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-SHOW (docs/commands/render_window.md): the presentation kept in the document. Stops written and read
// back with every field, one undo step a change, fields changed one at a time with wrong values refused, and the
// layers a layer state hides.
#include <string>

#include "core/Document.h"
#include "core/LayerTools.h"
#include "core/RenderShow.h"
#include "testing.h"

TEST(render_show_round_trip_and_undo)
{
    using namespace dn::render;
    dn::Document doc;
    CHECK(documentShow(doc).stops.empty());
    Show s;
    ShowStop a;
    a.view = "Aerial";
    a.title = "从空中看";
    a.caption = "The whole block\nfrom the south west";
    a.hold = 5;
    a.transition = "fade";
    a.glide = 1.5;
    a.scene = "Daylight";
    a.sun = 9.5;
    a.sunTo = 17;
    a.animate = "sun";
    a.layerState = "Massing";
    a.materials = {{"glass", "frosted glass"}, {"Facade", "corten"}};
    ShowStop b;
    b.view = "Street";
    b.walk = true;
    s.stops = {a, b};
    s.autoplay = false;
    s.loop = true;
    const std::string text = showJson(s);
    const auto back = parseShow(text);
    CHECK(back.has_value());
    CHECK(back && *back == s);

    doc.changeDocumentText(kShowKey, text, "Presentation: add a stop");
    CHECK(documentShow(doc) == s);
    Show two = s;
    two.stops.erase(two.stops.begin());
    doc.changeDocumentText(kShowKey, showJson(two), "Presentation: remove a stop");
    CHECK(documentShow(doc).stops.size() == 1);
    CHECK(doc.undo());
    CHECK(documentShow(doc) == s);
    CHECK(doc.undo());
    CHECK(documentShow(doc).stops.empty());

    // not a show: nothing, with a reason
    std::string why;
    CHECK(!parseShow("{ not json", &why) && !why.empty());
    CHECK(parseShow("")->stops.empty());
}

TEST(render_show_stop_fields)
{
    using namespace dn::render;
    ShowStop st;
    std::string why;
    CHECK(applyStopFields(st, R"({"view":"Night view","title":"夜","hold":3,"transition":"cut","sun":20.25,"animate":"spin",
                                  "materials":{"glass":"tinted glass"}})", &why));
    CHECK(st.view == "Night view" && st.title == "夜" && st.hold == 3 && st.transition == "cut" && st.sun && *st.sun == 20.25);
    CHECK(st.animate == "spin" && st.materials.size() == 1 && st.materials[0].second == "tinted glass");
    // fields not given stay; null clears the sun; "none" clears the animation
    CHECK(applyStopFields(st, R"({"sun":null,"animate":"none","materials":[["Roof","zinc"]]})", &why));
    CHECK(!st.sun && st.animate.empty() && st.view == "Night view" && st.materials[0].first == "Roof");
    // wrong values are refused and change nothing
    const ShowStop keep = st;
    CHECK(!applyStopFields(st, R"({"transition":"wipe"})", &why) && why.find("glide") != std::string::npos);
    CHECK(!applyStopFields(st, R"({"sun":25})", &why));
    CHECK(!applyStopFields(st, R"({"hold":"long"})", &why));
    CHECK(!applyStopFields(st, R"({"walk":"yes"})", &why));
    CHECK(st == keep);
    // a stop's time is kept within reason
    CHECK(applyStopFields(st, R"({"hold":-3,"glide":500})", &why));
    CHECK(st.hold == 0 && st.glide == 60);
}

TEST(render_show_layer_state_hides)
{
    dn::Document doc;
    std::string why;
    CHECK(dn::saveLayerState(doc, "All on", &why));
    bool found = false;
    CHECK(dn::render::layersHiddenBy(doc, "All on", &found).empty() && found);
    CHECK(dn::render::layersHiddenBy(doc, "Nope", &found).empty() && !found);
}
