// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Text, Leader and Dot (docs/commands/text_leader_dot.md, section 5).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/Annotation.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Picking.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const ON_DimStyle& St() { return dn::defaultDimStyle(); }
const char* kSteel = "\xE4\xB8\x8D\xE9\x94\x88\xE9\x92\xA2 304";  // 不锈钢 304
}  // namespace

TEST(text_core)
{
    // 1: at (0,0), height 2.5, Chinese kept.
    auto t = dn::makeText(kSteel, ON_xy_plane);
    CHECK(t != nullptr);
    if (t) {
        CHECK(dn::annotationText(*t) == kSteel);
        CHECK(t->Plane().origin.DistanceTo(P(0, 0)) < 1e-12);
        CHECK(std::abs(dn::textHeight(*t, St()) - 2.5) < 1e-12);
        const dn::DimDrawing dr = dn::anyDimensionDrawing(*t, St());
        CHECK(dr.text == kSteel && dr.textAlign == -1 && dr.keepAsWritten);
        // Lower left corner on the point: the block's middle half its height above it, its left edge on it.
        CHECK(std::abs(dr.textCenter.y - dr.blockHeight / 2) < 1e-9 && std::abs(dr.textCenter.x) < 1e-12);
    }
    // 2: two lines, the second below the first.
    auto two = dn::makeText("first\nsecond", ON_xy_plane, 5);
    CHECK(two != nullptr);
    if (two) {
        CHECK(dn::annotationText(*two) == "first\nsecond");
        CHECK(std::abs(dn::textHeight(*two, St()) - 5) < 1e-12);
        const dn::DimDrawing dr = dn::anyDimensionDrawing(*two, St());
        CHECK(std::abs(dr.textHeight - 5) < 1e-12 && dr.blockHeight > 2 * 5);
    }
    // 9: empty, none.
    CHECK(!dn::makeText("  \n ", ON_xy_plane));
    CHECK(!dn::makeDot(P(0, 0), ""));
    CHECK(!dn::makeLeader({P(0, 0), P(10, 10)}, ON_xy_plane, ""));
    // Other words, kept in place.
    if (t) {
        auto changed = dn::withText(*t, "B", 4);
        CHECK(changed && dn::annotationText(*changed) == "B");
        if (auto* ct = ON_Text::Cast(changed.get())) {
            CHECK(std::abs(dn::textHeight(*ct, St()) - 4) < 1e-12);
        }
    }
}

TEST(leader_dot_core)
{
    // 4: arrow at (0,0), the text after (10,10).
    const char* kChamfer = "\xE5\x80\x92\xE8\xA7\x92";  // 倒角
    auto l = dn::makeLeader({P(0, 0), P(10, 10)}, ON_xy_plane, kChamfer);
    CHECK(l != nullptr);
    if (l) {
        CHECK(dn::annotationText(*l) == kChamfer);
        const dn::DimDrawing dr = dn::anyDimensionDrawing(*l, St());
        CHECK(dr.arrows.size() == 1 && dr.arrows[0][0].DistanceTo(P(0, 0)) < 1e-9);
        CHECK(dr.textCenter.x > 10 && dr.textAlign == -1);
        CHECK(std::abs(dr.textCenter.y - 10) < 1e-9);  // one line: its middle level with the landing
    }
    // Going left: the text before the end, right aligned.
    auto left = dn::makeLeader({P(0, 0), P(-10, 10)}, ON_xy_plane, "x");
    CHECK(left && dn::anyDimensionDrawing(*left, St()).textCenter.x < -10);
    // 5: a dot.
    auto d = dn::makeDot(P(5, 5), "1");
    CHECK(d && d->CenterPoint().DistanceTo(P(5, 5)) < 1e-12 && dn::annotationText(*d) == "1");
    if (d) {
        const ON_2dVector half = dn::dotHalfSize(*d);
        CHECK(half.x > 0 && half.y > 0);
        auto changed = dn::withText(*d, "2");
        CHECK(changed && dn::annotationText(*changed) == "2");
    }
}

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said = m; }); }
    template <class T> std::vector<const T*> all() const
    {
        std::vector<const T*> out;
        for (const auto& o : doc.objects())
            if (const auto* d = T::Cast(o.geometry.get())) out.push_back(d);
        return out;
    }
};
}  // namespace

TEST(text_leader_dot_commands)
{
    Session s;
    // 1, 2: Text with the window: two lines, height 2.5.
    std::string asked;
    s.run.setAnnotationAsker([&](const dn::AnnotationRequest& r) -> std::optional<dn::AnnotationRequest> {
        dn::AnnotationRequest out = r;
        out.text = asked;
        return asked.empty() ? std::nullopt : std::optional(out);
    });
    asked = std::string(kSteel) + "\nline 2";
    s.run.typed("Text");
    s.run.typed("0,0,0");
    CHECK(!s.run.active() && s.all<ON_Text>().size() == 1);
    if (s.all<ON_Text>().size() == 1) {
        CHECK(dn::annotationText(*s.all<ON_Text>()[0]) == asked);
        CHECK(s.doc.isSelected(s.doc.objects().back().id));
    }
    // Cancelled window: nothing.
    asked.clear();
    s.run.typed("Text");
    s.run.typed("5,5,0");
    CHECK(!s.run.active() && s.all<ON_Text>().size() == 1);
    // 3: Single line, typed.
    s.run.start("Text", "Single line");
    s.run.typed("10,0,0");
    s.run.typed("one line");
    CHECK(s.all<ON_Text>().size() == 2 && dn::annotationText(*s.all<ON_Text>()[1]) == "one line");
    // 4: Leader (0,0) -> (10,10), Enter, the words.
    const char* kChamfer = "\xE5\x80\x92\xE8\xA7\x92";
    s.run.typed("Leader");
    s.run.typed("0,0,0");
    s.run.typed("10,10,0");
    s.run.typed("");
    CHECK(s.run.active());
    s.run.typed(kChamfer);
    CHECK(!s.run.active() && s.all<ON_Leader>().size() == 1);
    // A leader needs two points: Enter after one cancels.
    s.run.typed("Leader");
    s.run.typed("0,0,0");
    s.run.typed("");
    CHECK(!s.run.active() && s.all<ON_Leader>().size() == 1);
    // 5: Dot.
    s.run.typed("Dot");
    s.run.typed("5,5,0");
    s.run.typed("1");
    CHECK(s.all<ON_TextDot>().size() == 1 && s.all<ON_TextDot>()[0]->CenterPoint().DistanceTo(P(5, 5)) < 1e-12);
    // 9: empty words: nothing (Enter cancels).
    s.run.typed("Dot");
    s.run.typed("6,6,0");
    s.run.typed("");
    CHECK(s.all<ON_TextDot>().size() == 1);
    // 6: EditText (a double click runs it with the object's id): changed, one undo brings it back.
    const dn::ObjectId textId = s.doc.objects().front().id;
    asked = "changed";
    s.run.start("EditText", std::to_string(textId));
    CHECK(!s.run.active() && dn::annotationText(*s.doc.find(textId)->geometry) == "changed");
    s.run.typed("Undo");
    CHECK(dn::annotationText(*s.doc.find(textId)->geometry) == std::string(kSteel) + "\nline 2");
    // Without the window: typed. On a dot.
    s.run.setAnnotationAsker(nullptr);
    const dn::ObjectId dotId = s.doc.objects().back().id;
    s.doc.setSelection({dotId});
    s.run.typed("EditText");
    s.run.typed("2");
    CHECK(dn::annotationText(*s.doc.find(dotId)->geometry) == "2");
    // 8: move, copy, delete, undo.
    s.doc.setSelection({textId});
    s.run.typed("Move");
    s.run.typed("0,0,0");
    s.run.typed("3,4,0");
    CHECK(ON_Text::Cast(s.doc.find(textId)->geometry.get())->Plane().origin.DistanceTo(P(3, 4)) < 1e-9);
    s.doc.setSelection({textId});
    s.run.typed("Delete");
    CHECK(!s.doc.find(textId));
    s.run.typed("Undo");
    CHECK(s.doc.find(textId) != nullptr);
}

TEST(text_leader_dot_front_and_file)
{
    Session s;
    // 7: a text in the Front plane lies in it.
    s.run.setCPlane(ON_Plane(ON_3dPoint::Origin, ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1)));
    s.run.start("Text", "Single line");
    s.run.typed("0,0,0");
    s.run.typed("front");
    const auto t = s.all<ON_Text>();
    CHECK(t.size() == 1 && std::abs(std::abs(t[0]->Plane().zaxis.y) - 1) < 1e-9);
    s.run.setCPlane(ON_xy_plane);
    s.run.typed("Leader");
    for (const char* p : {"0,0,0", "10,10,0", "20,10,0"}) s.run.typed(p);
    s.run.typed("");
    s.run.typed("\xE5\x80\x92\xE8\xA7\x92");
    s.run.typed("Dot");
    s.run.typed("5,5,0");
    s.run.typed("1");
    // A bigger text.
    if (auto big = dn::makeText("big", ON_xy_plane, 7)) s.doc.add(*big);
    // 10: saved and read back.
    const char* keep = std::getenv("DNURBS_TEXT_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_text.3dm").string();
    CHECK(dn::write3dm(s.doc, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file));
    std::vector<std::string> words;
    int texts = 0, leaders = 0, dots = 0;
    double bigHeight = 0;
    for (const auto& o : back.objects()) {
        const ON_Geometry& g = *o.geometry;
        words.push_back(dn::annotationText(g));
        if (const auto* x = ON_Text::Cast(&g)) {
            ++texts;
            if (dn::annotationText(g) == "big") bigHeight = dn::textHeight(*x, back.effectiveDimStyle(*x));
        }
        leaders += ON_Leader::Cast(&g) != nullptr;
        dots += ON_TextDot::Cast(&g) != nullptr;
        CHECK(dn::canShow(g));
    }
    CHECK(texts == 2 && leaders == 1 && dots == 1);
    CHECK(words.size() == 4 && words[0] == "front" && words[1] == "\xE5\x80\x92\xE8\xA7\x92" && words[2] == "1" && words[3] == "big");
    CHECK(std::abs(bigHeight - 7) < 1e-9);
    if (const auto* l = back.objects().size() > 1 ? ON_Leader::Cast(back.objects()[1].geometry.get()) : nullptr) {
        const dn::DimDrawing dr = dn::anyDimensionDrawing(*l, back.effectiveDimStyle(*l));
        CHECK(dr.arrows.size() == 1 && dr.arrows[0][0].DistanceTo(P(0, 0)) < 1e-9 && dr.textCenter.x > 20);
    }
    if (!keep) std::filesystem::remove(file);
}

TEST(text_picked_on_its_words)
{
    // testfiles/标注/20261110-220705: a click on the letters picks the text, not only one near the box round them.
    dn::Document doc;
    const auto small = doc.add(*dn::makeText("HAHA", ON_xy_plane));
    ON_Plane far = ON_xy_plane;
    far.SetOrigin(P(0, 20));
    const auto big = doc.add(*dn::makeText("big text", far, 7));
    const dn::Projector top = [](const ON_3dPoint& q) { return ON_2dPoint(q.x * 20, -q.y * 20); };
    auto at = [&](double x, double y) { return dn::pickNearest(doc, top, ON_2dPoint(x * 20, -y * 20), 6); };
    CHECK(at(3, 1.2) == small);       // in the middle of "HAHA" (2.5 high, about 9.5 wide)
    CHECK(at(8.5, 1.5) == small);     // its last letter
    CHECK(at(20, 1.2) == 0);          // well past it
    CHECK(at(30, 23.5) == big);       // the 7 high text, far along: its own height, not the style's 2.5
    CHECK(at(2, 26) == big);
    // A window round the whole of the words takes the text; one round half of it does not.
    auto in = [&](double x0, double y0, double x1, double y1) {
        return dn::pickInRect(doc, top, ON_2dPoint(x0 * 20, -y0 * 20), ON_2dPoint(x1 * 20, -y1 * 20), false);
    };
    CHECK(in(-2, -2, 12, 4).size() == 1);
    CHECK(in(-2, -2, 5, 4).empty());
}
