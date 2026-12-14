// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60A (docs/commands/batch60_ai_reliability.md): lasting names for a solid's faces and edges (core/PartNames.h).
// One part made in 10 steps (extrude, push, boss, push, hole, fillet, chamfer, second hole, move, saved and read back);
// after each step every name is looked up and must be the same geometric face (normal, area, where it lies).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/ObjectInfo.h"
#include "core/PartNames.h"
#include "core/PartsByIndex.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    dn::ObjectId newest() const
    {
        dn::ObjectId id = 0;
        for (const dn::Object& o : doc.objects()) id = std::max(id, o.id);
        return id;
    }
    std::string last() const
    {
        std::string s;
        for (const std::string& m : said) s += " | " + m;
        return s;
    }
    // A boolean: `target` selected, the command, then `tools` and Enter.
    bool boolean(const std::string& cmd, dn::ObjectId target, dn::ObjectId tool)
    {
        doc.clearSelection();
        doc.select(target);
        if (cmd == "BooleanUnion") {  // both selected first
            doc.select(tool, true);
            return line(cmd);
        }
        line(cmd);
        if (!run.active()) return false;
        doc.clearSelection();
        doc.select(tool, true);
        run.input(dn::Input::enter());
        return !run.active();
    }
};

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

int faceNamed(const dn::Document& doc, dn::ObjectId id, const std::string& name, std::string* why = nullptr)
{
    std::string w;
    const auto idx = dn::resolveParts(doc, *doc.find(id), true, {dn::PartRef(name)}, w);
    if (why) *why = w;
    return idx.size() == 1 ? idx[0] : -1;
}

int edgeNamed(const dn::Document& doc, dn::ObjectId id, const std::string& name, std::string* why = nullptr)
{
    std::string w;
    const auto idx = dn::resolveParts(doc, *doc.find(id), false, {dn::PartRef(name)}, w);
    if (why) *why = w;
    return idx.size() == 1 ? idx[0] : -1;
}

ON_3dPoint P(const dn::Info* v) { return v && v->list.size() == 3 ? ON_3dPoint(v->list[0].number, v->list[1].number, v->list[2].number) : ON_3dPoint::UnsetPoint; }

// What a name must be: a plane facing `n` at `level` along `axis` with `area`; or a cylinder of `radius` round (x, y).
struct Want {
    std::string name;
    ON_3dVector n = ON_3dVector::ZeroVector;
    int axis = 2;
    double level = 0;
    double area = 0;
    double radius = 0;  // a cylinder (vertical axis) at (cx, cy)
    double cx = 0, cy = 0;
};
Want plane(const std::string& name, ON_3dVector n, int axis, double level, double area) { return {name, n, axis, level, area}; }
Want round(const std::string& name, double r, double cx, double cy, double area = 0)
{
    Want w{name};
    w.radius = r, w.cx = cx, w.cy = cy, w.area = area;
    return w;
}

// Every name found, and on the face it must be. `shift`: the part moved since the wants were written.
std::string checkWants(const dn::Document& doc, dn::ObjectId id, const std::vector<Want>& wants, const ON_3dVector& shift = ON_3dVector::ZeroVector)
{
    const dn::Object* o = doc.find(id);
    if (!o) return "no object " + std::to_string(id);
    const dn::Info all = dn::listFaces(doc, *o);
    const dn::Info* rows = all.get("faces");
    if (!rows) return "no faces listed";
    std::string bad;
    for (const Want& w : wants) {
        std::string why;
        const int f = faceNamed(doc, id, w.name, &why);
        if (f < 0) {
            bad += " [" + w.name + ": " + why + "]";
            continue;
        }
        const dn::Info* row = nullptr;
        for (const dn::Info& r : rows->list)
            if (const dn::Info* i = r.get("index"); i && int(i->number) == f) row = &r;
        if (!row) {
            bad += " [" + w.name + ": face " + std::to_string(f) + " not listed]";
            continue;
        }
        const ON_3dPoint p = P(row->get("point"));
        const dn::Info* a = row->get("area");
        const double area = a ? a->number : -1;
        const dn::Info* type = row->get("type");
        if (w.radius > 0) {
            const dn::Info* r = row->get("radius");
            // Its middle point lies the radius away from the axis (x, y).
            const double off = std::hypot(p.x - (w.cx + shift.x), p.y - (w.cy + shift.y));
            if (!type || type->text != "cylinder" || !r || std::fabs(r->number - w.radius) > 1e-3 || std::fabs(off - w.radius) > 1e-3)
                bad += " [" + w.name + ": face " + std::to_string(f) + " is not the cylinder r" + std::to_string(w.radius) + " (" +
                       (type ? type->text : std::string("?")) + ", " + std::to_string(off) + " off the axis)]";
        } else {
            const ON_3dPoint n = P(row->get("normal"));
            ON_3dVector want = w.n;
            want.Unitize();
            const double level = w.level + shift[w.axis];
            if (!type || type->text != "plane" || ON_3dVector(n.x, n.y, n.z) * want < 0.999 || std::fabs(p[w.axis] - level) > 1e-3)
                bad += " [" + w.name + ": face " + std::to_string(f) + " is not the plane at " + std::to_string(level) + "]";
        }
        if (w.area > 0 && std::fabs(area - w.area) > 1e-3 * w.area + 1e-3)
            bad += " [" + w.name + ": area " + std::to_string(area) + ", want " + std::to_string(w.area) + "]";
    }
    // Every name once in the solid.
    const auto names = dn::partNamesOf(*o, doc.absoluteTolerance());
    std::set<std::string> seen;
    for (const dn::FaceName& n : names->faces)
        if (!seen.insert(n.alias).second) bad += " [name " + n.alias + " twice]";
    return bad;
}

void pickEdge(dn::Document& doc, dn::ObjectId id, const std::string& name)
{
    std::string why;
    const int e = edgeNamed(doc, id, name, &why);
    CHECK(e >= 0);
    if (e < 0) std::printf("    edge '%s': %s\n", name.c_str(), why.c_str());
    if (e >= 0) CHECK(dn::selectParts(doc, id, {e}, false, "set").empty());
}

}  // namespace

TEST(names_60a_ten_steps_on_one_part)
{
    dn::initOpenNurbs();
    Session s;
    const double pi = ON_PI;
    // 1. A 60 x 40 rectangle extruded 20: caps and a side for each of the curve's segments.
    CHECK(s.line("Polyline 0,0,0 60,0,0 60,40,0 0,40,0 C"));
    const dn::ObjectId curve = s.newest();
    s.doc.clearSelection();
    s.doc.select(curve);
    CHECK(s.line("ExtrudeCrv Solid=Yes 20"));
    dn::ObjectId part = s.newest();
    CHECK(part != curve);
    const ON_3dVector X(1, 0, 0), Y(0, 1, 0), Z(0, 0, 1);
    std::vector<Want> w = {plane("top", Z, 2, 20, 2400),        plane("bottom", -Z, 2, 0, 2400),     plane("side.south", -Y, 1, 0, 1200),
                           plane("side.east", X, 0, 60, 800), plane("side.north", Y, 1, 40, 1200), plane("side.west", -X, 0, 0, 800)};
    std::string bad = checkWants(s.doc, part, w);
    CHECK(bad.empty());
    if (!bad.empty()) std::printf("    step 1:%s\n", bad.c_str());
    {
        const auto n = dn::partNamesOf(*s.doc.find(part), 0.001);
        const int south = faceNamed(s.doc, part, "side.south");
        CHECK(south >= 0 && has(n->faces[size_t(south)].full, "ExtrudeCrv#") &&
              has(n->faces[size_t(south)].full, "/side:crv" + std::to_string(curve) + ".seg1"));
        const int bottom = faceNamed(s.doc, part, "bottom");
        CHECK(bottom >= 0 && has(n->faces[size_t(bottom)].full, "/cap.start"));
        // The long name is taken too.
        CHECK(faceNamed(s.doc, part, n->faces[size_t(south)].full) == south);
        if (south >= 0) std::printf("    side.south's long name: %s\n", n->faces[size_t(south)].full.c_str());
    }

    // 2. The east side pushed out 10 (push_face, by name).
    {
        const int east = faceNamed(s.doc, part, "side.east");
        CHECK(east >= 0);
        const auto a = dn::pushFaces(s.doc, part, {east}, 10, dn::PushBoolean::None);
        CHECK(a.changed);
        if (!a.changed) std::printf("    push: %s\n", a.why.c_str());
    }
    w = {plane("top", Z, 2, 20, 2800),       plane("bottom", -Z, 2, 0, 2800),     plane("side.south", -Y, 1, 0, 1400),
         plane("side.east", X, 0, 70, 800), plane("side.north", Y, 1, 40, 1400), plane("side.west", -X, 0, 0, 800)};
    bad = checkWants(s.doc, part, w);
    CHECK(bad.empty());
    if (!bad.empty()) std::printf("    step 2:%s\n", bad.c_str());

    // 3. A boss joined on top (BooleanUnion): the block keeps its names, the box's clash and are numbered.
    CHECK(s.line("Box 40,10,20 55,30,20 10"));
    const dn::ObjectId boss = s.newest();
    CHECK(s.boolean("BooleanUnion", part, boss));
    part = s.newest();
    w = {plane("top", Z, 2, 20, 2500),           plane("bottom", -Z, 2, 0, 2800),      plane("side.south", -Y, 1, 0, 1400),
         plane("side.east", X, 0, 70, 800),     plane("side.north", Y, 1, 40, 1400),  plane("side.west", -X, 0, 0, 800),
         plane("top.2", Z, 2, 30, 300),          plane("side.south.2", -Y, 1, 10, 150), plane("side.east.2", X, 0, 55, 200),
         plane("side.north.2", Y, 1, 30, 150),   plane("side.west.2", -X, 0, 40, 200)};
    bad = checkWants(s.doc, part, w);
    CHECK(bad.empty());
    if (!bad.empty()) std::printf("    step 3:%s%s\n", bad.c_str(), s.last().c_str());

    // 4. The boss's top pushed up 5.
    {
        const int t2 = faceNamed(s.doc, part, "top.2");
        CHECK(t2 >= 0);
        const auto a = dn::pushFaces(s.doc, part, {t2}, 5, dn::PushBoolean::None);
        CHECK(a.changed);
        if (!a.changed) std::printf("    push: %s\n", a.why.c_str());
    }
    w[6] = plane("top.2", Z, 2, 35, 300);
    w[7] = plane("side.south.2", -Y, 1, 10, 225), w[8] = plane("side.east.2", X, 0, 55, 300);
    w[9] = plane("side.north.2", Y, 1, 30, 225), w[10] = plane("side.west.2", -X, 0, 40, 300);
    bad = checkWants(s.doc, part, w);
    CHECK(bad.empty());
    if (!bad.empty()) std::printf("    step 4:%s\n", bad.c_str());

    // 5. A hole through the block (BooleanDifference with a cylinder): its wall is hole1.wall.
    CHECK(s.line("Cylinder 20,20,-5 5 30"));
    const dn::ObjectId drill = s.newest();
    CHECK(s.boolean("BooleanDifference", part, drill));
    part = s.newest();
    w[0].area -= 25 * pi, w[1].area -= 25 * pi;
    w.push_back(round("hole1.wall", 5, 20, 20, 2 * pi * 5 * 20));
    bad = checkWants(s.doc, part, w);
    CHECK(bad.empty());
    if (!bad.empty()) std::printf("    step 5:%s%s\n", bad.c_str(), s.last().c_str());

    // 6. The vertical edge between the east and north sides rounded (FilletEdge, the edge by name).
    pickEdge(s.doc, part, "side.east|side.north");
    CHECK(s.line("FilletEdge Radius=3"));
    if (s.doc.find(part) == nullptr) part = s.newest();
    const double corner = 9 - 9 * pi / 4;
    w[0].area -= corner, w[1].area -= corner, w[3].area -= 60, w[4].area -= 60;
    w.push_back(round("fillet1", 3, 67, 37, 2 * pi * 3 / 4 * 20));
    bad = checkWants(s.doc, part, w);
    CHECK(bad.empty());
    if (!bad.empty()) std::printf("    step 6:%s%s\n", bad.c_str(), s.last().c_str());
    {
        // The edge it took is gone: the answer says which face took its place.
        std::string why;
        CHECK(edgeNamed(s.doc, part, "side.east|side.north", &why) < 0 && has(why, "fillet1"));
        const auto n = dn::partNamesOf(*s.doc.find(part), 0.001);
        const int f1 = faceNamed(s.doc, part, "fillet1");
        CHECK(f1 >= 0 && has(n->faces[size_t(f1)].full, "FilletEdge#") && has(n->faces[size_t(f1)].full, "side.east|side.north"));
        // Its new edges are named by it.
        CHECK(edgeNamed(s.doc, part, "fillet1|side.east") >= 0 && edgeNamed(s.doc, part, "side.north|fillet1") >= 0);
    }

    // 7. The edge along the south side's top chamfered 2.
    pickEdge(s.doc, part, "side.south|top");
    CHECK(s.line("ChamferEdge Distance=2"));
    if (s.doc.find(part) == nullptr) part = s.newest();
    w[0].area -= 140, w[2].area -= 140, w[3].area -= 2, w[5].area -= 2;
    w.push_back(plane("chamfer1", ON_3dVector(0, -1, 1), 2, 19, 70 * 2 * std::sqrt(2.0)));
    bad = checkWants(s.doc, part, w);
    CHECK(bad.empty());
    if (!bad.empty()) std::printf("    step 7:%s%s\n", bad.c_str(), s.last().c_str());

    // 8. A second hole down through the boss and the block: hole2.wall.
    CHECK(s.line("Cylinder 47.5,20,-5 3 50"));
    const dn::ObjectId drill2 = s.newest();
    CHECK(s.boolean("BooleanDifference", part, drill2));
    part = s.newest();
    w[6].area -= 9 * pi, w[1].area -= 9 * pi;
    w.push_back(round("hole2.wall", 3, 47.5, 20, 2 * pi * 3 * 35));
    bad = checkWants(s.doc, part, w);
    CHECK(bad.empty());
    if (!bad.empty()) std::printf("    step 8:%s%s\n", bad.c_str(), s.last().c_str());

    // 9. The whole part moved: every name stays on its face.
    s.doc.clearSelection();
    s.doc.select(part);
    CHECK(s.line("Move 0,0,0 100,0,10"));
    const ON_3dVector shift(100, 0, 10);
    bad = checkWants(s.doc, part, w, shift);
    CHECK(bad.empty());
    if (!bad.empty()) std::printf("    step 9:%s%s\n", bad.c_str(), s.last().c_str());

    // 10. Saved and read back: the same names on the same faces.
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_names_60a.3dm").string();
    std::string err;
    CHECK(dn::write3dm(s.doc, path, &err));
    dn::Document back;
    CHECK(dn::read3dm(back, path, &err));
    dn::ObjectId again = 0;
    for (const dn::Object& o : back.objects())
        if (ON_Brep::Cast(o.geometry.get())) again = o.id;
    CHECK(again != 0);
    if (again) {
        const auto a = dn::partNamesOf(*s.doc.find(part), 0.001);
        const auto b = dn::partNamesOf(*back.find(again), 0.001);
        CHECK(back.find(again)->partNames != nullptr);  // read from the file, not named on the spot
        CHECK(a && b && a->faces == b->faces && a->gone.size() == b->gone.size());
        bad = checkWants(back, again, w, shift);
        CHECK(bad.empty());
        if (!bad.empty()) std::printf("    step 10:%s\n", bad.c_str());
    }
    std::remove(path.c_str());

    // Undo takes the names back with the geometry; redo brings them again.
    s.doc.undo();
    CHECK(checkWants(s.doc, part, w).empty());
    s.doc.redo();
    CHECK(checkWants(s.doc, part, w, shift).empty());
}

TEST(names_60a_split_gone_and_similar)
{
    dn::initOpenNurbs();
    Session s;
    // A channel across the top splits it: top.a and top.b; "top" alone is refused with its pieces.
    CHECK(s.line("Box 0,0,0 30,10,0 10"));
    dn::ObjectId part = s.newest();
    CHECK(s.line("Box 10,-1,5 20,11,5 6"));
    CHECK(s.boolean("BooleanDifference", part, s.newest()));
    part = s.newest();
    std::string why;
    CHECK(faceNamed(s.doc, part, "top", &why) < 0 && has(why, "split") && has(why, "top.a") && has(why, "top.b"));
    const int a = faceNamed(s.doc, part, "top.a"), b = faceNamed(s.doc, part, "top.b");
    CHECK(a >= 0 && b >= 0 && a != b);
    // The channel's floor is the cutter's bottom turned inside out.
    CHECK(faceNamed(s.doc, part, "hole1.bottom") >= 0);
    if (faceNamed(s.doc, part, "hole1.bottom") < 0) std::printf("    %s\n", why.c_str());

    // A cutter taking a whole side away: that side is gone; the answer names the face most like it, not taken.
    Session t;
    CHECK(t.line("Box 0,0,0 10,10,0 10"));
    dn::ObjectId cube = t.newest();
    CHECK(t.line("Box 8,-1,-1 12,11,-1 12"));
    CHECK(t.boolean("BooleanDifference", cube, t.newest()));
    cube = t.newest();
    CHECK(faceNamed(t.doc, cube, "side.east", &why) < 0);
    CHECK(has(why, "no longer exists") && has(why, "most similar") && has(why, "hole1.side.west") && has(why, "Not taken"));
    std::printf("    %s\n", why.c_str());
    // An unknown name lists the names there are.
    CHECK(faceNamed(t.doc, cube, "roof", &why) < 0 && has(why, "no face named 'roof'") && has(why, "top"));
    // Indices still work, given as numbers or digits.
    std::string w2;
    CHECK(dn::resolveParts(t.doc, *t.doc.find(cube), true, {dn::PartRef(2), dn::PartRef(std::string("3"))}, w2) == std::vector<int>({2, 3}));
}

TEST(names_60a_merged_and_copied)
{
    dn::initOpenNurbs();
    Session s;
    // Two boxes side by side joined: where their tops become one face, it keeps the first's name and lists both.
    CHECK(s.line("Box 0,0,0 10,10,0 5"));
    const dn::ObjectId a = s.newest();
    CHECK(s.line("Box 10,0,0 20,10,0 5"));
    const dn::ObjectId b = s.newest();
    CHECK(s.boolean("BooleanUnion", a, b));
    const dn::ObjectId u = s.newest();
    const auto n = dn::partNamesOf(*s.doc.find(u), 0.001);
    const int top = faceNamed(s.doc, u, "top");
    CHECK(top >= 0);
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* br = dn::polysurfaceOf(*s.doc.find(u), holder);
    if (br && top >= 0 && br->m_F.Count() == 6) {  // the tops merged into one face
        CHECK(n->faces[size_t(top)].mergedFrom.size() == 2);
        CHECK(faceNamed(s.doc, u, "top.2") == top || faceNamed(s.doc, u, n->faces[size_t(top)].mergedFrom[1]) == top);
    } else {
        std::printf("    the union kept %d faces (tops not merged)\n", br ? br->m_F.Count() : -1);
    }
    // A copy keeps its original's names.
    s.doc.clearSelection();
    s.doc.select(u);
    CHECK(s.line("Copy 0,0,0 0,30,0 Enter"));
    const dn::ObjectId c = s.newest();
    CHECK(c != u);
    const auto nc = dn::partNamesOf(*s.doc.find(c), 0.001);
    CHECK(nc && n && nc->faces == n->faces);
}

TEST(names_60a_timing_and_size)
{
    dn::initOpenNurbs();
    using clock = std::chrono::steady_clock;
    auto ms = [](clock::time_point a) { return std::chrono::duration<double, std::milli>(clock::now() - a).count(); };
    // A plate drilled six times: each step's time, and how much of it naming the result took (the same naming again,
    // on the same inputs, timed alone).
    Session s;
    CHECK(s.line("Box 0,0,0 100,100,0 20"));
    dn::ObjectId part = s.newest();
    double stepMs = 0, nameMs = 0;
    for (int k = 0; k < 6; ++k) {
        CHECK(s.line("Cylinder " + std::to_string(15 + 14 * k) + ",50,-5 4 30"));
        const dn::ObjectId drill = s.newest();
        const dn::Object before = *s.doc.find(part), cutter = *s.doc.find(drill);
        const auto t0 = clock::now();
        CHECK(s.boolean("BooleanDifference", part, drill));
        stepMs += ms(t0);
        part = s.newest();
        std::vector<dn::NameSource> src(2);
        src[0].id = before.id, src[0].geometry = before.geometry, src[0].names = before.partNames;
        src[1].id = cutter.id, src[1].geometry = cutter.geometry, src[1].names = cutter.partNames;
        const auto t1 = clock::now();
        (void)dn::nameParts(*s.doc.find(part)->geometry, {"BooleanDifference", 9, {}}, src, 0.001);
        nameMs += ms(t1);
    }
    std::unique_ptr<ON_Brep> holder;
    const int faces = dn::polysurfaceOf(*s.doc.find(part), holder)->m_F.Count();
    std::printf("    6 BooleanDifference steps (up to %d faces): %.1f ms a step, naming %.2f ms of it\n", faces, stepMs / 6, nameMs / 6);
    CHECK(faceNamed(s.doc, part, "hole6.wall") >= 0);  // each hole numbered in turn
    // A push: the step and its naming.
    {
        const dn::Object before = *s.doc.find(part);
        const int top = faceNamed(s.doc, part, "top");
        const auto t0 = clock::now();
        const auto a = dn::pushFaces(s.doc, part, {top}, 5, dn::PushBoolean::None);
        const double push = ms(t0);
        dn::NameSource src;
        src.id = part, src.geometry = before.geometry, src.names = before.partNames, src.sameObject = true;
        src.hint.offset[top] = 5;
        const auto t1 = clock::now();
        (void)dn::nameParts(*s.doc.find(part)->geometry, {"DragFaces", 9, {}}, {src}, 0.001);
        std::printf("    push_face top: %.1f ms the step, naming %.2f ms of it (%s)\n", push, ms(t1), a.changed ? "pushed" : a.why.c_str());
    }
    // The names' share of a saved file.
    const std::string with = (std::filesystem::temp_directory_path() / "dnurbs_names_60a_with.3dm").string();
    const std::string without = (std::filesystem::temp_directory_path() / "dnurbs_names_60a_without.3dm").string();
    CHECK(dn::write3dm(s.doc, with));
    std::vector<dn::ObjectId> all;
    for (const dn::Object& o : s.doc.objects()) all.push_back(o.id);
    s.doc.beginUndo("x");
    for (dn::ObjectId id : all) s.doc.setObjectPartNames(id, nullptr);
    s.doc.endUndo();
    CHECK(dn::write3dm(s.doc, without));
    const auto a = std::filesystem::file_size(with), b = std::filesystem::file_size(without);
    std::printf("    the file: %llu bytes with names, %llu without (+%.1f%%)\n", (unsigned long long)a, (unsigned long long)b,
                100.0 * (double(a) - double(b)) / double(b));
    CHECK(a < b + 20000);
    std::remove(with.c_str());
    std::remove(without.c_str());
}

// Card 58H (batch46 line 249): two coplanar faces touching along an edge (a top split in two): an edit on one half
// keeps that half's name; the other half, which only touches it, is not taken for where it came from.
TEST(names_58h_coplanar_halves_keep_names)
{
    dn::initOpenNurbs();
    Session s;
    CHECK(s.line("Box 0,0,0 20,10,0 5"));
    dn::ObjectId part = s.newest();
    const int top = faceNamed(s.doc, part, "top");
    CHECK(top >= 0);
    s.doc.clearSelection();
    s.line("SplitFace");
    CHECK(s.run.active());
    s.run.input(dn::Input::pickedFace(part, top, ON_3dPoint(5, 5, 5)));
    s.run.input(dn::Input::typed("10,0,5"));
    s.run.input(dn::Input::typed("10,10,5"));
    CHECK(!s.run.active());
    part = s.newest();
    std::unique_ptr<ON_Brep> holder;
    auto centreX = [&](dn::ObjectId id, int f) {
        const ON_Brep* b = dn::polysurfaceOf(*s.doc.find(id), holder);
        return b && f >= 0 && f < b->m_F.Count() ? b->m_F[f].BoundingBox().Center().x : -1.0;
    };
    const auto names = dn::partNamesOf(*s.doc.find(part), 0.001);
    CHECK(names != nullptr);
    std::string left, right;
    if (names)
        for (size_t f = 0; f < names->faces.size(); ++f) {
            const double x = centreX(part, int(f));
            const std::string& n = names->faces[f].alias;
            if (n.rfind("top", 0) != 0) continue;
            (x < 10 ? left : right) = n;
        }
    std::printf("    halves: left %s, right %s\n", left.c_str(), right.c_str());
    CHECK(!left.empty() && !right.empty() && left != right);
    // A hole in the left half.
    CHECK(s.line("Cylinder 4,5,-1 1.5 7"));
    CHECK(s.boolean("BooleanDifference", part, s.newest()));
    part = s.newest();
    const int l = faceNamed(s.doc, part, left), r = faceNamed(s.doc, part, right);
    std::printf("    after the hole: %s at x %.1f, %s at x %.1f\n", left.c_str(), centreX(part, l), right.c_str(), centreX(part, r));
    CHECK(l >= 0 && centreX(part, l) < 10);
    CHECK(r >= 0 && centreX(part, r) > 10);
}
