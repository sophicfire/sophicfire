// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-SHOW (docs/commands/render_window.md): the presentation kept in the document. Stops written and read
// back with every field, one undo step a change, fields changed one at a time with wrong values refused, and the
// layers a layer state hides.
#include <cmath>
#include <string>

#include "core/Document.h"
#include "core/LayerTools.h"
#include "core/RenderShow.h"
#include "core/Shadows.h"
#include "core/ShowSheetLayout.h"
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

// ---- card SHOW-BOARD (docs/commands/presentation_board.md)

namespace {
dn::render::Show showOf(const std::vector<std::pair<const char*, const char*>>& viewsAndSections)
{
    dn::render::Show s;
    for (const auto& [v, sec] : viewsAndSections) {
        dn::render::ShowStop st;
        st.view = v;
        st.section = sec;
        s.stops.push_back(st);
    }
    return s;
}
std::string order(const dn::render::Show& s)
{
    std::string t;
    for (const auto& st : s.stops) t += st.view + (st.section.empty() ? "" : ":" + st.section) + " ";
    return t;
}
}  // namespace

TEST(render_show_sections)
{
    using namespace dn::render;
    Show s = showOf({{"a", "In"}, {"b", "In"}, {"c", "Up"}, {"d", "Up"}, {"e", "In"}});
    CHECK(hasSections(s) && !hasSections(showOf({{"a", ""}})));
    const auto list = showSections(s);
    CHECK(list.size() == 3 && list[0].count == 2 && list[1].first == 2 && list[2].name == "In" && list[2].count == 1);
    CHECK(parseShow(showJson(s)) == s);
    CHECK(showJson(showOf({{"a", ""}})).find("section") == std::string::npos);  // an old show is written as before

    int at = -1;
    CHECK(moveStop(s, 0, 4, "Up", &at) && at == 3 && order(s) == "b:In c:Up d:Up a:Up e:In ");
    CHECK(moveStop(s, 4, 0, "In", &at) && at == 0 && order(s) == "e:In b:In c:Up d:Up a:Up ");
    CHECK(!moveStop(s, 1, 1, "In") && !moveStop(s, 1, 2, "In") && !moveStop(s, 9, 0, ""));
    CHECK(moveStop(s, 1, 2, "Up") && order(s) == "e:In b:Up c:Up d:Up a:Up ");  // same place, the next section

    s = showOf({{"a", "1"}, {"b", "1"}, {"c", "2"}, {"d", "3"}, {"e", "3"}});
    CHECK(moveSection(s, 0, 3) && order(s) == "c:2 d:3 e:3 a:1 b:1 ");
    CHECK(moveSection(s, 2, 0) && order(s) == "a:1 b:1 c:2 d:3 e:3 ");
    CHECK(moveSection(s, 0, 2) && order(s) == "c:2 a:1 b:1 d:3 e:3 ");
    CHECK(!moveSection(s, 1, 1) && !moveSection(s, 1, 2) && !moveSection(s, 7, 0));
    CHECK(renameSection(s, 1, "One") && order(s) == "c:2 a:One b:One d:3 e:3 ");
    CHECK(startSection(s, 2, "New") && order(s) == "c:2 a:One b:New d:3 e:3 ");

    // each one undo step
    dn::Document doc;
    doc.changeDocumentText(kShowKey, showJson(s), "one");
    Show t = s;
    CHECK(moveSection(t, 0, 2));
    doc.changeDocumentText(kShowKey, showJson(t), "two");
    CHECK(doc.undo() && documentShow(doc) == s);
}

TEST(render_show_seconds)
{
    using namespace dn::render;
    Show s = showOf({{"a", ""}, {"b", ""}, {"c", ""}});
    s.stops[0].hold = 4;                                   // the first has no way there
    s.stops[1].hold = 3; s.stops[1].glide = 2;
    s.stops[2].hold = 0; s.stops[2].transition = "cut";    // half a second at least
    CHECK(stopSeconds(s, 0) == 4 && stopSeconds(s, 1) == 5 && stopSeconds(s, 2) == 0.5);
    CHECK(showSeconds(s) == 9.5 && showSeconds({}) == 0);
}

TEST(render_show_picture_key)
{
    using namespace dn::render;
    dn::Document doc;
    dn::NamedView v;
    v.name = "a";
    doc.setNamedViews({v});
    Show s = showOf({{"a", ""}});
    const std::string model = modelStamp(doc), key = stopPictureKey(doc, s, 0, model);
    Show t = s;
    t.stops[0].title = "T"; t.stops[0].caption = "C"; t.stops[0].hold = 9; t.stops[0].section = "S"; t.stops[0].transition = "fade";
    CHECK(stopPictureKey(doc, t, 0, model) == key);  // its texts and times are not in the picture
    t.stops[0].sun = 9;
    CHECK(stopPictureKey(doc, t, 0, model) != key);
    doc.changeDocumentText(kShowKey, showJson(t), "show");
    CHECK(modelStamp(doc) == model && doc.undo() && modelStamp(doc) == model && doc.redo());
    CHECK(modelStamp(doc) == model);                 // nor is the show in the model
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
    CHECK(modelStamp(doc) != model && stopPictureKey(doc, s, 0, modelStamp(doc)) != key);
}

// The sun at a stop: its own arc over the sky while it goes round, only while it is up, on the Sun settings' day and place.
TEST(render_show_stop_sun)
{
    using namespace dn::render;
    dn::ShadowSettings day;  // 30 N, 120 E, 15 November
    ShowStop st;
    st.view = "a";
    CHECK(stopSun(st, day).path.empty() && !stopSun(st, day).cut);  // no hour of its own
    // four hours, four suns: from the east (page x) to the west, highest at noon
    double x[4], up[4];
    int k = 0;
    for (double h : {8.0, 10.0, 12.0, 16.0}) {
        st.sun = h;
        const StopSun s = stopSun(st, day);
        CHECK(s.path.size() == 1 && !s.cut);
        x[k] = s.path.at(0)[0];
        up[k++] = s.path.at(0)[1];
    }
    CHECK(x[0] > x[1] && x[1] > x[2] && x[2] > x[3] && x[0] > 0.5 && x[3] < -0.5);
    CHECK(up[2] > up[1] && up[1] > up[0] && up[2] > up[3]);
    // going round from 8 to 16: over noon's height, not straight across; back from 16 to 8 the same way
    st.sun = 8;
    st.sunTo = 16;
    CHECK(stopSun(st, day).path.size() == 1);  // only with animate=sun
    st.animate = "sun";
    const StopSun round = stopSun(st, day);
    double top = 0;
    for (const auto& d : round.path) top = std::max(top, d[1]);
    CHECK(!round.cut && round.path.size() > 40 && round.from == 8 && round.to == 16 && top >= up[2]);
    st.sun = 16;
    st.sunTo = 8;
    CHECK(stopSun(st, day).path.size() == round.path.size() && stopSun(st, day).path.front() == round.path.back());
    // past sunset: as far as the sun is up; at night: nothing, and when it is up
    st.sun = 15;
    st.sunTo = 21;
    const StopSun late = stopSun(st, day);
    CHECK(late.cut && late.from == 15 && late.to > 16 && late.to < 18 && late.up && (*late.up)[0] > 5 && (*late.up)[0] < 8);
    CHECK(late.up && std::abs((*late.up)[1] - late.to) < 0.2);
    st.animate.clear();
    st.sun = 22;
    CHECK(stopSun(st, day).path.empty() && stopSun(st, day).cut && stopSun(st, day).up);
    day.latitude = 85;  // the polar night
    CHECK(stopSun(st, day).path.empty() && !stopSun(st, day).up);

    // the scenes with lights of their own, for the stop's scene and the document's; their pictures do not hang on the day
    dn::Document doc;
    st.sun = 9;
    CHECK(sceneWithoutSun(doc, st) == "Studio");
    Show show;
    show.stops = {st, st};
    show.stops[1].scene = "Daylight";
    CHECK(sceneWithoutSun(doc, show.stops[1]).empty());
    const dn::ShadowSettings before = dn::shadowSettings();
    const std::string studio = stopPictureKey(doc, show, 0, ""), daylight = stopPictureKey(doc, show, 1, "");
    dn::ShadowSettings june = before;
    june.month = 6;
    dn::setShadowSettings(june);
    CHECK(stopPictureKey(doc, show, 0, "") == studio && stopPictureKey(doc, show, 1, "") != daylight);
    dn::setShadowSettings(before);
}

TEST(render_show_sheet_layout)
{
    using namespace dn::render;
    for (const char* paper : {"a4", "a3", "16x9"})
        for (int per : {3, 6, 9})
            for (int n : {0, 1, 3, 7, 10})
                for (bool sections : {false, true}) {
                    Show s;
                    for (int i = 0; i < n; ++i) {
                        ShowStop st;
                        st.view = "v";
                        if (sections) st.section = i < 4 ? "One" : "Two";
                        s.stops.push_back(st);
                    }
                    SheetOptions o;
                    o.paper = paper;
                    o.perPage = per;
                    const SheetLayout l = showSheetLayout(s, o);
                    CHECK(int(l.pages.size()) == (n + per - 1) / per);
                    int next = 0;
                    for (const SheetPage& p : l.pages) {
                        std::vector<SheetRect> all{l.header, l.footer};
                        for (const SheetCell& c : p.cells) {
                            CHECK(c.stop == next++);
                            CHECK(std::abs(c.picture.w / c.picture.h - 16.0 / 9) < 1e-6 && c.picture.h > 20);
                            CHECK(c.text.h > 14 && c.text.w > 60);
                            CHECK((c.heading.h > 0) == sections);
                            if (sections) all.push_back(c.heading);
                            all.push_back(c.picture);
                            all.push_back(c.text);
                        }
                        for (size_t i = 0; i < all.size(); ++i) {
                            const SheetRect& a = all[i];
                            CHECK(a.x > l.margin - 1e-6 && a.y > l.margin - 1e-6 && a.right() < l.width - l.margin + 1e-6 && a.bottom() < l.height - l.margin + 1e-6);
                            for (size_t j = 0; j < i; ++j) {
                                const SheetRect& b = all[j];
                                CHECK(a.x >= b.right() - 1e-6 || b.x >= a.right() - 1e-6 || a.y >= b.bottom() - 1e-6 || b.y >= a.bottom() - 1e-6);
                            }
                        }
                    }
                    CHECK(next == n);
                    if (sections && n == 10) {
                        o.sectionPages = true;
                        const int pages = (4 + per - 1) / per + (6 + per - 1) / per;
                        CHECK(int(showSheetLayout(s, o).pages.size()) == pages);
                    }
                }
}
