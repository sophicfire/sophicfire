// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37E (docs/commands/batch37_plan.md): the scoring round's remaining sticking points, architecture part: clashes
// (a wall ending in a window, a stair into a wall) in the answers and in check building; windows wwr= widening the
// windows there; window room= with along= / at=; space_windows; keep_head; set's word parameters before -> after;
// find_objects by architecture kind; read_building's door and facade rows with ids; split_room and a room whose point a
// new wall covers; one shape for the sizes (params= or beside op).
#include <algorithm>
#include <cmath>
#include <string>

#include "core/ArchRecognize.h"
#include "core/ArchSemantics.h"
#include "core/Document.h"
#include "core/ModelCheck.h"
#include "core/ObjectDesign.h"
#include "core/ObjectInfo.h"
#include "core/arch/ArchIntent.h"
#include "core/arch/ArchObject.h"
#include "testing.h"

namespace {

using dn::arch::intent::Answer;

dn::json::Value J(const std::string& text)
{
    auto v = dn::json::parse(text);
    CHECK(v.has_value());
    return v ? *v : dn::json::Value::object();
}

Answer run(dn::Document& doc, const std::string& op, const std::string& args)
{
    doc.beginUndo("intent " + op);
    Answer a = dn::arch::intent::run(doc, op, J(args));
    doc.endUndo();
    if (!a.ok()) std::fprintf(stderr, "  intent %s: %s\n", op.c_str(), a.error.c_str());
    return a;
}

bool has(const std::vector<std::string>& lines, const std::string& part)
{
    for (const auto& l : lines)
        if (l.find(part) != std::string::npos) return true;
    return false;
}

void dump(const Answer& a)
{
    for (const auto& l : a.lines) std::fprintf(stderr, "    | %s\n", l.c_str());
    for (const auto& l : a.changes) std::fprintf(stderr, "    ~ %s\n", l.c_str());
    for (const auto& l : a.notes) std::fprintf(stderr, "    ! %s\n", l.c_str());
}

double param(const dn::Document& doc, dn::ObjectId id, const char* k)
{
    const dn::Object* o = doc.find(id);
    const auto d = o ? dn::arch::dataOf(*o) : std::nullopt;
    return d ? d->params.num(k, -1) : -1;
}

std::vector<dn::ObjectId> ofKind(const dn::Document& doc, dn::arch::Kind k)
{
    std::vector<dn::ObjectId> out;
    for (const auto& o : doc.objects())
        if (dn::arch::kindOf(o) == k) out.push_back(o.id);
    return out;
}

double roomArea(const dn::Document& doc, const std::string& name)
{
    for (const auto& o : doc.objects())
        if (dn::arch::kindOf(o) == dn::arch::Kind::Room && o.name == name) {
            const auto d = dn::arch::dataOf(o);
            return d ? d->facts.num("area", 0) * 1e-6 : 0;
        }
    return -1;
}

// 14 x 6 m, one level, two rooms (wall at x 7000), a north window in each room, a door out south.
void house(dn::Document& doc)
{
    CHECK(run(doc, "levels", R"({"count": 1, "storey_height": 3000})").ok());
    CHECK(run(doc, "walls", R"({"corners": [[0, 0], [14000, 6000]], "thickness": 200, "location": "inside"})").ok());
    CHECK(run(doc, "walls", R"({"points": [[7000, 0], [7000, 6000]], "thickness": 200})").ok());
    CHECK(run(doc, "room", R"({"name": "West", "at": [3000, 3000]})").ok());
    CHECK(run(doc, "room", R"({"name": "East", "at": [10000, 3000]})").ok());
    CHECK(run(doc, "door", R"({"room": "West", "side": "S", "width": 1000})").ok());
    CHECK(run(doc, "door", R"({"between": ["West", "East"]})").ok());
}

}  // namespace

TEST(batch37e_find_and_read_ids)
{
    dn::Document doc;
    house(doc);
    CHECK(run(doc, "window", R"({"room": "East", "side": "N", "width": 1500})").ok());
    dn::FindQuery q;
    q.kind = "window";
    CHECK(dn::findObjects(doc, q).size() == 1);
    q.kind = "walls";  // the plural too
    CHECK(dn::findObjects(doc, q).size() == 5);
    q.kind = "Room";
    CHECK(dn::findObjects(doc, q).size() == 2);
    q.kind = "solid";  // geometry kinds as before
    CHECK(!dn::findObjects(doc, q).empty());
    // read_building: the circulation's doors and each facade's openings carry the objects' ids.
    dn::arch::BuildingQuery bq;
    bq.include = {"circulation", "facades"};
    const dn::Info r = dn::arch::readBuilding(doc, bq);
    const dn::Info* c = r.get("circulation");
    CHECK(c && c->get("doors") && !c->get("doors")->list.empty() && c->get("doors")->list[0].get("id"));
    bool northHasId = false;
    if (const dn::Info* fs = r.get("facades"))
        for (const auto& f : fs->list)
            if (f.get("side") && f.get("side")->text == "N" && f.get("openings") && !f.get("openings")->list.empty())
                northHasId = f.get("openings")->list[0].get("id") != nullptr;
    CHECK(northHasId);
}

TEST(batch37e_set_shapes_keep_head_and_words)
{
    dn::Document doc;
    house(doc);
    // A window's sizes in params= (as set takes them) ...
    Answer w = run(doc, "window", R"({"room": "East", "side": "N", "params": {"width": 1600, "height": 1500, "sill": 900}})");
    CHECK(w.ok() && w.made.size() == 1);
    const dn::ObjectId win = w.made[0];
    CHECK(std::abs(param(doc, win, "width") - 1600) < 1e-6);
    // ... and set takes them beside id= as window does.
    CHECK(run(doc, "set", R"({"id": )" + std::to_string(win) + R"(, "width": 1400})").ok());
    CHECK(std::abs(param(doc, win, "width") - 1400) < 1e-6);
    // A lower sill keeping the head at 2400: the height follows.
    Answer s = run(doc, "set", R"({"kind": "window", "params": {"sill": 600}, "keep_head": true})");
    dump(s);
    CHECK(s.ok() && std::abs(param(doc, win, "sill") - 600) < 1e-6 && std::abs(param(doc, win, "height") - 1800) < 1e-6);
    CHECK(has(s.lines, "head kept at 2400"));
    // head= sets the top (the sill stays).
    CHECK(run(doc, "set", R"({"kind": "window", "params": {"head": 2500}})").ok());
    CHECK(std::abs(param(doc, win, "height") - 1900) < 1e-6);
    // A roof's type: before -> after in the answer.
    CHECK(run(doc, "roof", R"({"type": "gable", "pitch": 30})").ok());
    Answer t = run(doc, "set", R"({"kind": "roof", "params": {"type": "hip"}})");
    dump(t);
    CHECK(t.ok() && has(t.changes, "type: gable -> hip"));
}

TEST(batch37e_window_room_along_and_space)
{
    dn::Document doc;
    house(doc);
    // Two windows in East's north wall by along= / at=: each where asked, not both in the middle.
    Answer a1 = run(doc, "window", R"({"room": "East", "side": "N", "width": 1200, "at": [9000, 6000]})");
    Answer a2 = run(doc, "window", R"({"room": "East", "side": "N", "width": 1200, "at": [12500, 6000]})");
    CHECK(a1.ok() && a2.ok());
    dn::ObjectId w1 = a1.made.empty() ? 0 : a1.made[0], w2 = a2.made.empty() ? 0 : a2.made[0];
    const auto pt = [&](dn::ObjectId id) {
        const auto d = dn::arch::dataOf(*doc.find(id));
        return d && !d->pts.empty() ? d->pts[0] : ON_3dPoint::UnsetPoint;
    };
    CHECK(std::abs(pt(w1).x - 9000) < 1 && std::abs(pt(w2).x - 12500) < 1);
    // A third on the west room and then the whole north side spaced evenly: equal clear gaps in each wall's run.
    CHECK(run(doc, "window", R"({"room": "West", "side": "N", "width": 1200, "at": [1500, 6000]})").ok());
    Answer sp = run(doc, "space_windows", R"({"side": "N"})");
    dump(sp);
    CHECK(sp.ok());
    std::vector<double> xs;
    for (dn::ObjectId id : ofKind(doc, dn::arch::Kind::Window)) xs.push_back(pt(id).x);
    std::sort(xs.begin(), xs.end());
    CHECK(xs.size() == 3);
    if (xs.size() == 3) {
        // The north wall's inside run is 0..14000 less the corners: gaps (L - 3 x 1200) / 4 between and at the ends.
        const double g1 = xs[1] - xs[0] - 1200, g2 = xs[2] - xs[1] - 1200;
        CHECK(std::abs(g1 - g2) < 1);
    }
    // The clash the evenly spaced windows make with the partition at x 7000 (one window across its end) is reported.
    const auto cl = dn::arch::intent::clashes(doc);
    for (const auto& c : cl) std::fprintf(stderr, "    clash %s\n", c.c_str());
    CHECK(has(sp.notes, "clash: ") == !cl.empty());
}

TEST(batch37e_windows_wwr_widens)
{
    dn::Document doc;
    house(doc);
    // The east room's north wall full of windows, then a higher wwr: no free stretch, the windows are widened instead.
    CHECK(run(doc, "windows", R"({"room": "East", "side": "N", "count": 3, "width": 1200})").ok());
    const auto before = ofKind(doc, dn::arch::Kind::Window);
    CHECK(before.size() == 3);
    const double w0 = param(doc, before[0], "width");
    Answer up = run(doc, "windows", R"({"room": "East", "side": "N", "wwr": 0.45})");
    dump(up);
    CHECK(up.ok() && ofKind(doc, dn::arch::Kind::Window).size() == 3);
    CHECK(param(doc, before[0], "width") > w0 + 1);
    CHECK(has(up.lines, "widened"));
    // widen=true asks for it even with free wall.
    Answer up2 = run(doc, "windows", R"({"room": "East", "side": "N", "wwr": 0.5, "widen": true})");
    CHECK(up2.ok() && ofKind(doc, dn::arch::Kind::Window).size() == 3);
}

TEST(batch37e_clashes)
{
    dn::Document doc;
    house(doc);
    Answer w = run(doc, "window", R"({"room": "East", "side": "N", "width": 2000, "at": [9000, 6000]})");
    CHECK(w.ok());
    // The partition moved to x 9000: its north end now lands inside the window.
    Answer mv = run(doc, "move", R"({"between": ["West", "East"], "by": [2000, 0]})");
    dump(mv);
    CHECK(mv.ok() && has(mv.notes, "clash: ") && has(mv.notes, "ends inside"));
    dn::CheckRequest q;
    q.checks = {"building"};
    q.building = dn::arch::BuildingRequirements{};
    q.building->clashes = true;
    const dn::Info r = dn::runChecks(doc, q);
    std::fprintf(stderr, "    check: %s %s\n", r.get("summary") ? r.get("summary")->text.c_str() : "?", r.get("error") ? r.get("error")->text.c_str() : "");
    if (const dn::Info* f = r.get("failed"))
        for (const auto& x : f->list) std::fprintf(stderr, "    failed: %s\n", x.text.c_str());
    bool clashRow = false;
    if (const dn::Info* rs = r.get("results"))
        for (const auto& x : rs->list)
            if (x.get("requirement") && x.get("requirement")->text == "no clashes") clashRow = x.get("pass") && !x.get("pass")->flag;
    CHECK(clashRow);
    // A stair running past the south wall.
    dn::Document d2;
    house(d2);
    CHECK(run(d2, "levels", R"({"count": 1, "storey_height": 3000})").ok());
    Answer st = run(d2, "stair", R"({"from": "Level 1", "to": "Level 2", "at": [8000, 3000], "direction": "N", "width": 1000})");
    dump(st);
    CHECK(st.ok() && has(st.notes, "runs into"));
}

TEST(batch37e_split_room_and_seed_follows)
{
    dn::Document doc;
    house(doc);
    const double east = roomArea(doc, "East");
    Answer s = run(doc, "split_room", R"({"room": "East", "x": 10500, "name": "East B", "door_to": "East"})");
    dump(s);
    CHECK(s.ok());
    const double a = roomArea(doc, "East"), b = roomArea(doc, "East B");
    CHECK(a > 0 && b > 0 && std::abs(a + b + 0.2 * 5.8 - east) < 0.1);  // less the new wall (200: the thinnest round it)
    CHECK(std::abs(a - b) < 1);
    // area= with side=: the new part on the north has that area.
    Answer s2 = run(doc, "split_room", R"({"room": "West", "area": 10, "side": "N", "name": "Store", "thickness": 100})");
    dump(s2);
    CHECK(s2.ok() && std::abs(roomArea(doc, "Store") - 10) < 0.05);
    // A plain wall right through a room's point (no split_room): the room keeps the larger part, not a wrapped outline.
    dn::Document d3;
    house(d3);
    const double west = roomArea(d3, "West");
    CHECK(run(d3, "walls", R"({"points": [[3000, 0], [3000, 6000]], "thickness": 200})").ok());
    const double after = roomArea(d3, "West");
    CHECK(after > 0 && after < west * 0.75);
    for (const auto& o : d3.objects())
        if (dn::arch::kindOf(o) == dn::arch::Kind::Room && o.name == "West") {
            const auto d = dn::arch::dataOf(o);
            CHECK(d && d->facts.num("enclosed", 1) > 0.5 && d->pts[0].x > 3000);
        }
}

TEST(batch37e_roof_faces_once)
{
    dn::Document doc;
    house(doc);
    Answer r = run(doc, "roof", R"({"type": "gable", "pitch": 30, "overhang": 500})");
    CHECK(run(doc, "set", R"({"kind": "roof", "params": {"type": "hip"}})").ok());
    CHECK(r.ok() && !r.made.empty());
    const dn::Object* o = doc.find(r.made[0]);
    CHECK(o != nullptr);
    if (!o) return;
    const dn::Info faces = dn::listFaces(doc, *o);
    const dn::Info obj = dn::objectDetails(doc, *o);
    if (const dn::Info* f = obj.get("faces")) std::fprintf(stderr, "    get_object faces %g\n", f->number);
    const dn::Info* fl = faces.get("faces");
    std::fprintf(stderr, "    roof faces listed %zu, total %g\n", fl ? fl->list.size() : 0, faces.get("total") ? faces.get("total")->number : -1);
    const ON_Brep* b = ON_Brep::Cast(o->geometry.get());
    if (b) std::fprintf(stderr, "    brep faces %d\n", b->m_F.Count());
    if (fl)
        for (const auto& f : fl->list) std::fprintf(stderr, "    face %g %s\n", f.get("index") ? f.get("index")->number : -1, f.get("type") ? f.get("type")->text.c_str() : "?");
}
