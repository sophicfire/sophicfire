// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// BringToFront, SendToBack, BringForward, SendBackward, ClearDrawOrder (docs/commands/draw_order.md, section 5).
#include <filesystem>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/DrawOrder.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// A solid hatch over the square [x, x+10] × [0, 10].
ON_Hatch square(double x)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : {P(x, 0), P(x + 10, 0), P(x + 10, 10), P(x, 10), P(x, 0)}) pl.Append(p);
    ON_PolylineCurve loop(pl);
    ON_Hatch h;
    ON_SimpleArray<const ON_Curve*> loops;
    loops.Append(&loop);
    h.Create(ON_xy_plane, loops, 0, 0, 1);
    return h;
}

struct Setup {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::vector<std::string> said;
    dn::ObjectId a = 0, b = 0, c = 0;
    Setup()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        a = doc.add(square(0));
        b = doc.add(square(3));
        c = doc.add(square(6));
    }
    std::vector<dn::ObjectId> order() const { return dn::drawOrderIds(doc); }
    void command(const std::string& name, std::vector<dn::ObjectId> sel)
    {
        doc.setSelection(sel);
        run.typed(name);
    }
};
}  // namespace

TEST(draw_order_front_back_forward)
{
    Setup s;
    CHECK(s.a && s.b && s.c);
    // 1: as added, C on top (drawn last).
    CHECK((s.order() == std::vector<dn::ObjectId>{s.a, s.b, s.c}));
    // 2: A to the front.
    s.command("BringToFront", {s.a});
    CHECK(!s.run.active());
    CHECK((s.order() == std::vector<dn::ObjectId>{s.b, s.c, s.a}));
    CHECK(s.doc.find(s.a)->drawOrder > 0);
    CHECK(!s.said.empty() && s.said.back() == "1 object brought to the front.");
    // 3: C to the back.
    s.command("SendToBack", {s.c});
    CHECK((s.order() == std::vector<dn::ObjectId>{s.c, s.b, s.a}));
    CHECK(s.doc.find(s.c)->drawOrder < 0);
    // 4: B forward once: over A, the next one above it.
    s.command("BringForward", {s.b});
    CHECK((s.order() == std::vector<dn::ObjectId>{s.c, s.a, s.b}));
    // Already on top: nothing above to pass, said so.
    s.command("BringForward", {s.b});
    CHECK((s.order() == std::vector<dn::ObjectId>{s.c, s.a, s.b}));
    CHECK(s.said.back().find("nothing overlapping above") != std::string::npos);
    // SendBackward: B under A again.
    s.command("SendBackward", {s.b});
    CHECK((s.order() == std::vector<dn::ObjectId>{s.c, s.b, s.a}));
    // 7: each a step of its own.
    CHECK(s.doc.undoName() == "SendBackward");
    s.doc.undo();
    CHECK((s.order() == std::vector<dn::ObjectId>{s.c, s.a, s.b}));
    s.doc.undo();
    CHECK((s.order() == std::vector<dn::ObjectId>{s.c, s.b, s.a}));
}

TEST(draw_order_forward_passes_over_what_does_not_overlap)
{
    // 4 (BringForward only compares with objects that overlap it): A, a far-off D, then B over A. A forward jumps D and
    // lands over B; the unset ones in between get numbers only where needed.
    Setup s;
    dn::Document& d = s.doc;
    const auto far = d.add(square(100));
    s.command("BringForward", {s.a});  // over B, the next overlapping one (C stays on top)
    CHECK((s.order() == std::vector<dn::ObjectId>{s.b, s.a, s.c, far}));
    s.command("BringForward", {s.a});  // over C; the far one does not overlap and is passed over
    CHECK((s.order() == std::vector<dn::ObjectId>{s.b, s.c, s.a, far}));
    s.command("BringForward", {s.a});  // nothing overlapping above
    CHECK((s.order() == std::vector<dn::ObjectId>{s.b, s.c, s.a, far}));
    s.command("SendBackward", {s.a, s.c});  // two together keep their order between them
    CHECK((s.order() == std::vector<dn::ObjectId>{s.c, s.a, s.b, far}));
    CHECK(d.find(far)->drawOrder == 0);
    // Seen in a Front plane the squares (flat in XY) still overlap side to side: the same rules.
    ON_Plane front(P(0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis);
    CHECK(dn::bringForward(d, {s.c}, front) == 1);
    CHECK((s.order() == std::vector<dn::ObjectId>{s.a, s.c, s.b, far}));
}

TEST(draw_order_file_and_clear)
{
    // 5: saved and read back.
    Setup s;
    s.command("BringToFront", {s.a});
    s.command("SendToBack", {s.c});
    const auto want = s.order();
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_draw_order.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == 3);
    std::vector<int> orders;
    for (const dn::Object& o : dn::inDrawOrder(back)) orders.push_back(o.drawOrder);
    CHECK((orders == std::vector<int>{s.doc.find(want[0])->drawOrder, s.doc.find(want[1])->drawOrder, s.doc.find(want[2])->drawOrder}));
    CHECK(orders.front() < 0 && orders[1] == 0 && orders.back() > 0);
    std::filesystem::remove(path);
    // 6: ClearDrawOrder: back to the order added.
    s.command("ClearDrawOrder", {s.a, s.b, s.c});
    CHECK((s.order() == std::vector<dn::ObjectId>{s.a, s.b, s.c}));
    for (const dn::Object& o : s.doc.objects()) CHECK(o.drawOrder == 0);
    // An undone change puts an object at the end of the list, but not out of the order added (ids).
    s.doc.undo();
    s.doc.redo();
    CHECK((s.order() == std::vector<dn::ObjectId>{s.a, s.b, s.c}));
}

TEST(draw_order_escape_and_select)
{
    // 7: Esc changes nothing; with nothing selected the command asks for objects, Enter does it.
    Setup s;
    s.doc.clearUndo();
    s.doc.clearSelection();
    s.run.typed("BringToFront");
    CHECK(s.run.active() && s.run.prompt().selectObjects);
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && !s.doc.canUndo());
    CHECK((s.order() == std::vector<dn::ObjectId>{s.a, s.b, s.c}));
    s.run.typed("SendToBack");
    s.doc.setSelection({s.b, s.c});
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK((s.order() == std::vector<dn::ObjectId>{s.b, s.c, s.a}));
    CHECK(s.said.back() == "2 objects sent to the back.");
}
