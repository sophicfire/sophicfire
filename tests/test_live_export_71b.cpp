// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71B (docs/commands/batch71_blender_unreal.md, "71B"): the live sync folder. 50 boxes followed as USD: one edited,
// only its file is written again (hash and mtime), within a second, the root untouched and still read back right;
// objects deleted and added: the root's references follow and the deleted files go; a reader running beside the writer
// never sees part of a file; off stops the writes; glTF writes one .glb per object; the LiveExport command; 71A's
// read-back check on the folder (our own readers, references followed); timings for 50 and 500 objects. Folders go to
// the temporary folder (TMPDIR).
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "core/Blocks.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Gltf.h"
#include "core/LiveExport.h"
#include "core/SceneExport.h"
#include "core/nodes/Json.h"
#include "testing.h"
#include "timing.h"

namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                       P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

std::string folder(const std::string& name)
{
    const fs::path dir = fs::temp_directory_path() / "sf71b" / name;
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir.parent_path());
    return dir.string();
}

std::string slurp(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

// Each regular file under the folder (relative path) with its content hash and modification time.
struct Seen {
    size_t hash = 0;
    fs::file_time_type time;
};
std::map<std::string, Seen> snapshot(const std::string& dir)
{
    std::map<std::string, Seen> out;
    for (const auto& e : fs::recursive_directory_iterator(dir)) {
        if (!e.is_regular_file()) continue;
        Seen s;
        s.hash = std::hash<std::string>{}(slurp(e.path()));
        s.time = fs::last_write_time(e.path());
        out[fs::relative(e.path(), dir).generic_string()] = s;
    }
    return out;
}

// Files that differ (content or time), appeared or went.
std::vector<std::string> changedFiles(const std::map<std::string, Seen>& a, const std::map<std::string, Seen>& b)
{
    std::vector<std::string> out;
    for (const auto& [k, v] : b) {
        auto it = a.find(k);
        if (it == a.end() || it->second.hash != v.hash || it->second.time != v.time) out.push_back(k);
    }
    for (const auto& [k, v] : a)
        if (!b.count(k)) out.push_back(k + " (gone)");
    return out;
}

// A model of n boxes in a grid on two layers, named and coloured.
struct Scene {
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    int la = 0, lb = 0;
    explicit Scene(int n)
    {
        doc.beginUndo("scene");
        dn::Layer a;
        a.name = "Mass";
        a.color = ON_Color(200, 40, 40);
        la = doc.addLayer(a);
        dn::Layer b;
        b.name = "构件 Parts";
        b.color = ON_Color(40, 40, 200);
        b.parent = la;
        lb = doc.addLayer(b);
        for (int i = 0; i < n; ++i) {
            const double x = (i % 25) * 300, y = (i / 25) * 300;
            const dn::ObjectId id = doc.add(*box(P(x, y, 0), P(x + 200, y + 200, 100 + i)), i % 2 ? lb : la);
            doc.setObjectName(id, "Block " + std::to_string(i));
            ids.push_back(id);
        }
        doc.endUndo();
    }
    void moveUp(dn::ObjectId id, double dz)
    {
        const dn::Object* o = doc.find(id);
        std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
        const ON_Xform xf = ON_Xform::TranslationTransformation(0, 0, dz);
        g->Transform(xf);
        doc.beginUndo("Move");
        doc.replace(id, *g, &xf);
        doc.endUndo();
    }
};

dn::LiveExportSettings usdAll(const std::string& dir)
{
    dn::LiveExportSettings s;
    s.folder = dir;
    s.usd = true;
    s.scope = dn::LiveScope::All;
    return s;
}

// Ticks with the real clock until a round is written (or 3 s); the time from `from` to the end of that round.
double tickUntilWritten(dn::LiveExport& live, const dn::Document& doc, Clock::time_point from)
{
    for (int tries = 0; tries < 300; ++tries) {
        if (live.tick(doc)) return std::chrono::duration<double>(Clock::now() - from).count();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return 99;
}

void printDiffs(const std::vector<std::string>& d)
{
    for (size_t k = 0; k < d.size() && k < 6; ++k) std::printf("    %s\n", d[k].c_str());
}

}  // namespace

// One of 50 edited: only its file written again, within a second; the root untouched and read back right.
TEST(live_71b_1_usd_one_of_50)
{
    Scene s(50);
    const std::string dir = folder("one_of_50");
    dn::LiveExport live;
    std::string why;
    CHECK(live.start(s.doc, usdAll(dir), why));
    CHECK(why.empty());
    CHECK(live.on() && live.objects() == 50);
    CHECK(fs::exists(fs::path(dir) / "sophicfire.usda"));
    CHECK(fs::exists(fs::path(dir) / "sophicfire_live.json"));
    int objectFiles = 0;
    for (const auto& e : fs::directory_iterator(fs::path(dir) / "objects")) objectFiles += e.path().extension() == ".usda" ? 1 : 0;
    CHECK(objectFiles == 50);
    const std::string root = slurp(fs::path(dir) / "sophicfire.usda");
    CHECK(root.find("prepend references = @./objects/obj_" + std::to_string(s.ids[0]) + ".usda@") != std::string::npos);
    CHECK(root.find("upAxis = \"Z\"") != std::string::npos && root.find("metersPerUnit = 1") != std::string::npos);
    CHECK(root.find("def Xform \"Mass\"") != std::string::npos && root.find("userProperties:layer = \"Mass::构件 Parts\"") != std::string::npos);
    const auto d0 = live.check();
    printDiffs(d0);
    CHECK(d0.empty());
    // Our reader follows the references: 50 meshes, 51 files.
    dn::UsdRead u;
    CHECK(dn::readUsd(live.rootFile(), u));
    CHECK(u.layers == 51 && u.missing.empty());
    CHECK(u.gprims.size() == 50);
    const auto before = snapshot(dir);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));  // so a rewrite shows in the modification time
    // Nothing changed: ticking writes nothing.
    const auto t0 = Clock::now();
    for (int k = 0; k < 15; ++k) {
        CHECK(!live.tick(s.doc, t0 + std::chrono::milliseconds(100 * k)));
    }
    CHECK(changedFiles(before, snapshot(dir)).empty());
    // Edit one (the 18th): moved up 500.
    const dn::ObjectId edited = s.ids[17];
    const auto changedAt = Clock::now();
    s.moveUp(edited, 500);
    const double latency = tickUntilWritten(live, s.doc, changedAt);
    std::printf("    50 objects: one edited, written %.0f ms after the change (the round itself %.2f ms)\n", latency * 1000, live.lastRound().seconds * 1000);
    CHECK(latency < 1.0);
    CHECK(live.lastRound().written == 1 && live.lastRound().unchanged == 49 && !live.lastRound().rootWritten);
    CHECK(live.latestRound().files.size() == live.lastRound().files.size());
    // A change that writes no file (only the revision up): the round names no file (the render window used to take
    // the last written round's files then, and loaded every object again at each change)
    {
        const size_t lastFiles = live.lastRound().files.size();
        s.doc.bumpRevision("nothing written");
        bool ticked = false;
        for (int tries = 0; tries < 300 && !ticked; ++tries) {
            ticked = live.tick(s.doc);
            if (!ticked) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(ticked);
        CHECK(live.latestRound().files.empty() && live.latestRound().written == 0);
        CHECK(live.lastRound().files.size() == lastFiles);
    }
    const auto changed = changedFiles(before, snapshot(dir));
    for (const auto& c : changed) std::printf("    changed: %s\n", c.c_str());
    CHECK(changed.size() == 2);  // the object's file and the manifest
    CHECK(std::find(changed.begin(), changed.end(), "objects/obj_" + std::to_string(edited) + ".usda") != changed.end());
    CHECK(std::find(changed.begin(), changed.end(), "sophicfire_live.json") != changed.end());
    // The root still reads right, with the box moved.
    const auto d1 = live.check();
    printDiffs(d1);
    CHECK(d1.empty());
    dn::UsdRead u2;
    CHECK(dn::readUsd(live.rootFile(), u2));
    bool moved = false;
    for (const auto& g : u2.gprims)
        if (g.name == "Block 17") moved = std::abs(g.box.m_min.z - 0.5) < 1e-6 && std::abs(g.box.m_max.z - (0.5 + 0.117)) < 1e-6;
    CHECK(moved);
    // The manifest: sequence up, the changed file named.
    const auto m = dn::json::parse(slurp(fs::path(dir) / "sophicfire_live.json"));
    CHECK(m && m->num("sequence") == 2 && m->str("format") == "usd" && m->get("objects")->items.size() == 50);
    CHECK(m && m->get("changed")->items.size() == 1 && m->get("changed")->items[0].s == "objects/obj_" + std::to_string(edited) + ".usda");
    // A colour change is a change too (no new geometry).
    const auto before2 = snapshot(dir);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    s.doc.beginUndo("Colour");
    s.doc.setObjectColor(s.ids[3], ON_Color(0, 200, 0));
    s.doc.endUndo();
    CHECK(tickUntilWritten(live, s.doc, Clock::now()) < 1.0);
    const auto changed2 = changedFiles(before2, snapshot(dir));
    CHECK(changed2.size() == 2 && changed2[0] == "objects/obj_" + std::to_string(s.ids[3]) + ".usda");
    CHECK(slurp(fs::path(dir) / changed2[0]).find("Colour_00C800") != std::string::npos);
}

// Objects deleted and added: the root's references follow, the deleted files go; a rename or a layer change rewrites the
// root and that object only.
TEST(live_71b_2_add_and_delete)
{
    Scene s(50);
    const std::string dir = folder("add_delete");
    dn::LiveExport live;
    std::string why;
    CHECK(live.start(s.doc, usdAll(dir), why));
    const std::vector<dn::ObjectId> gone = {s.ids[0], s.ids[10], s.ids[49]};
    s.doc.beginUndo("Delete");
    for (dn::ObjectId id : gone) s.doc.remove(id);
    s.doc.endUndo();
    s.doc.beginUndo("Box");
    const dn::ObjectId added1 = s.doc.add(*box(P(0, 9000, 0), P(100, 9100, 100)), s.la);
    const dn::ObjectId added2 = s.doc.add(*box(P(500, 9000, 0), P(600, 9100, 300)), s.lb);
    s.doc.setObjectName(added2, "New tower");
    s.doc.endUndo();
    const dn::LiveSyncRound r = live.sync(s.doc);
    CHECK(r.written == 2 && r.removed == 3 && r.rootWritten);
    const std::string root = slurp(fs::path(dir) / "sophicfire.usda");
    for (dn::ObjectId id : gone) {
        CHECK(root.find("obj_" + std::to_string(id) + ".usda") == std::string::npos);
        CHECK(!fs::exists(fs::path(dir) / "objects" / ("obj_" + std::to_string(id) + ".usda")));
    }
    CHECK(root.find("@./objects/obj_" + std::to_string(added1) + ".usda@") != std::string::npos);
    CHECK(root.find("@./objects/obj_" + std::to_string(added2) + ".usda@") != std::string::npos);
    CHECK(root.find("def Xform \"New_tower\"") != std::string::npos);
    CHECK(live.objects() == 49);
    const auto d = live.check();
    printDiffs(d);
    CHECK(d.empty());
    // Undo twice (the add, then the delete): the deleted come back, the added go.
    s.doc.undo();
    s.doc.undo();
    const dn::LiveSyncRound r2 = live.sync(s.doc);
    CHECK(r2.written == 3 && r2.removed == 2 && r2.rootWritten);
    CHECK(live.objects() == 50 && live.check().empty());
    // A rename: the root (the prim's name) and that object's file only.
    const auto before = snapshot(dir);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    s.doc.beginUndo("Name");
    s.doc.setObjectName(s.ids[5], "Lobby");
    s.doc.endUndo();
    const dn::LiveSyncRound r3 = live.sync(s.doc);
    CHECK(r3.written == 1 && r3.rootWritten && r3.removed == 0);
    const auto c3 = changedFiles(before, snapshot(dir));
    CHECK(c3.size() == 3);  // the object, the root, the manifest
    CHECK(slurp(fs::path(dir) / "sophicfire.usda").find("def Xform \"Lobby\"") != std::string::npos);
    // To another layer (Block 5 is on the sublayer): the root moves its reference.
    s.doc.beginUndo("Layer");
    s.doc.setObjectLayer(s.ids[5], s.la);
    s.doc.endUndo();
    const dn::LiveSyncRound r4 = live.sync(s.doc);
    CHECK(r4.written == 1 && r4.rootWritten);
    CHECK(live.check().empty());
}

// A reader beside the writer never sees part of a file: every .usda it reads parses, every .glb's length is its own,
// the manifest is whole JSON, and the root's references always resolve. No temporary file is left.
TEST(live_71b_3_no_partial_files)
{
    for (const bool usd : {true, false}) {
        Scene s(12);
        // Heavier objects so a write takes a while: fine spheres.
        s.doc.beginUndo("Spheres");
        std::vector<dn::ObjectId> heavy;
        for (int i = 0; i < 4; ++i) {
            ON_Sphere sp(P(i * 1000.0, 5000, 0), 300);
            std::unique_ptr<ON_Brep> b(ON_BrepSphere(sp));
            heavy.push_back(s.doc.add(*b, s.la));
        }
        s.doc.endUndo();
        const std::string dir = folder(usd ? "partial_usd" : "partial_gltf");
        dn::LiveExport live;
        dn::LiveExportSettings st = usdAll(dir);
        st.usd = usd;
        st.exportOptions.quality = 2;
        std::string why;
        CHECK(live.start(s.doc, st, why));
        std::atomic<bool> done{false};
        std::atomic<int> reads{0}, bad{0}, rootReads{0};
        std::string firstBad;
        std::thread reader([&] {
            while (!done) {
                std::error_code ec;
                for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                    const fs::path p = it->path();
                    const std::string name = p.filename().string();
                    if (name.empty() || name[0] == '.') continue;  // a writer's temporary file: not a file a reader takes
                    if (!it->is_regular_file(ec)) continue;
                    std::string text = slurp(p);
                    if (text.empty() && !fs::exists(p)) continue;  // removed meanwhile
                    ++reads;
                    bool ok = true;
                    if (p.extension() == ".usda") {
                        dn::UsdRead u;
                        ok = dn::readUsdaText(text, u);
                    } else if (p.extension() == ".json")
                        ok = dn::json::parse(text).has_value();
                    else if (p.extension() == ".glb")
                        ok = text.size() >= 12 && text.compare(0, 4, "glTF") == 0 &&
                             (std::uint32_t(std::uint8_t(text[8])) | std::uint32_t(std::uint8_t(text[9])) << 8 | std::uint32_t(std::uint8_t(text[10])) << 16 |
                              std::uint32_t(std::uint8_t(text[11])) << 24) == text.size();
                    if (!ok && !bad++) firstBad = p.string();
                }
                if (usd) {
                    dn::UsdRead u;
                    if (dn::readUsd(live.rootFile(), u) && u.missing.empty()) ++rootReads;
                    else if (!bad++) firstBad = "root: " + (u.missing.empty() ? std::string("unreadable") : u.missing[0]);
                }
            }
        });
        for (int round = 0; round < 25; ++round) {
            for (dn::ObjectId id : heavy) s.moveUp(id, 1 + round);
            s.moveUp(s.ids[size_t(round % 12)], 3);
            live.sync(s.doc);
        }
        done = true;
        reader.join();
        std::printf("    %s: %d file reads beside 25 rounds, %d partial; root read whole %d times\n", usd ? "USD" : "glTF", reads.load(), bad.load(), rootReads.load());
        if (bad) std::printf("    first partial: %s\n", firstBad.c_str());
        CHECK(reads > 50);
        CHECK(bad == 0);
        int temporary = 0;
        for (const auto& e : fs::recursive_directory_iterator(dir)) temporary += e.path().filename().string().find(".tmp") != std::string::npos ? 1 : 0;
        CHECK(temporary == 0);
        CHECK(live.check().empty());
    }
}

// Off stops the writes; on again picks up what changed meanwhile.
TEST(live_71b_4_off_stops)
{
    Scene s(20);
    const std::string dir = folder("off");
    dn::LiveExport live;
    std::string why;
    CHECK(live.start(s.doc, usdAll(dir), why));
    live.stop();
    CHECK(!live.on());
    const auto before = snapshot(dir);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    s.moveUp(s.ids[2], 100);
    s.doc.beginUndo("Delete");
    s.doc.remove(s.ids[3]);
    s.doc.endUndo();
    const auto t0 = Clock::now();
    bool wrote = false;
    for (int k = 0; k < 20; ++k) wrote = live.tick(s.doc, t0 + std::chrono::milliseconds(100 * k)) || wrote;
    CHECK(!wrote);
    CHECK(live.sync(s.doc).written == 0);
    CHECK(changedFiles(before, snapshot(dir)).empty());
    CHECK(live.status() == "Live sync is off.");
    // On again into the same folder: the moved one and the deleted one, from the manifest left there.
    CHECK(live.start(s.doc, usdAll(dir), why));
    CHECK(live.lastRound().removed == 1 && live.objects() == 19);
    CHECK(!fs::exists(fs::path(dir) / "objects" / ("obj_" + std::to_string(s.ids[3]) + ".usda")));
    CHECK(live.check().empty());
}

// glTF: one .glb per object at its place; one edited, only its .glb written; each read back with 39N's reader and checked.
TEST(live_71b_5_gltf)
{
    Scene s(50);
    s.doc.beginUndo("Line");
    ON_LineCurve line(P(0, -100, 0), P(300, -100, 0));
    const dn::ObjectId curve = s.doc.add(line, s.la);
    s.doc.endUndo();
    const std::string dir = folder("gltf");
    dn::LiveExport live;
    dn::LiveExportSettings st = usdAll(dir);
    st.usd = false;
    std::string why;
    CHECK(live.start(s.doc, st, why));
    CHECK(live.objects() == 50 && live.lastRound().skipped == 1);  // the line: glTF takes no curves
    CHECK(live.objectFile(curve).empty());
    CHECK(!fs::exists(fs::path(dir) / "sophicfire.usda"));
    int glbs = 0;
    for (const auto& e : fs::directory_iterator(fs::path(dir) / "objects")) glbs += e.path().extension() == ".glb" ? 1 : 0;
    CHECK(glbs == 50);
    const auto d0 = live.check();
    printDiffs(d0);
    CHECK(d0.empty());
    // A .glb holds just its object (no layer nodes), at its place, Y up.
    std::vector<dn::GltfMesh> back;
    CHECK(dn::readGltf(live.objectFile(s.ids[26]), back));
    CHECK(back.size() == 1 && back[0].name == "Block 26");
    if (back.size() == 1) {
        const ON_BoundingBox b = back[0].mesh.BoundingBox();
        CHECK(std::abs(b.m_min.x - 0.3) < 1e-5 && std::abs(b.m_min.y - 0.3) < 1e-5 && std::abs(b.m_max.z - 0.126) < 1e-5);
    }
    const dn::GltfCheck c = dn::checkGltf(live.objectFile(s.ids[26]));
    CHECK(c.ok && c.up == "Y" && c.nodes == 1);
    const auto before = snapshot(dir);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    const auto at = Clock::now();
    s.moveUp(s.ids[30], 250);
    const double latency = tickUntilWritten(live, s.doc, at);
    CHECK(latency < 1.0);
    const auto changed = changedFiles(before, snapshot(dir));
    CHECK(changed.size() == 2);
    CHECK(std::find(changed.begin(), changed.end(), "objects/obj_" + std::to_string(s.ids[30]) + ".glb") != changed.end());
    CHECK(live.check().empty());
    const auto m = dn::json::parse(slurp(fs::path(dir) / "sophicfire_live.json"));
    CHECK(m && m->str("format") == "gltf" && m->str("up") == "Y" && m->get("root")->isNull());
}

// Blocks: an instance's file carries its prototype; the root's reference, then the prototype's internal reference,
// both followed by our reader. Editing the block's definition rewrites the instances that use it.
TEST(live_71b_6_blocks)
{
    Scene s(3);
    s.doc.beginUndo("Block");
    const dn::ObjectId member = s.doc.add(*box(P(0, 0, 0), P(10, 10, 10)), s.lb);
    const dn::ObjectId first = dn::makeBlock(s.doc, {member}, P(0, 0, 0), "Chair");
    const auto* def = s.doc.blockNamed("Chair");
    const dn::ObjectId second = dn::addInstance(s.doc, def->id, ON_Xform::TranslationTransformation(0, 1000, 0), s.lb);
    s.doc.endUndo();
    const std::string dir = folder("blocks");
    dn::LiveExport live;
    std::string why;
    CHECK(live.start(s.doc, usdAll(dir), why));
    CHECK(live.objects() == 5);
    const std::string f = slurp(live.objectFile(second));
    CHECK(f.find("instanceable = true") != std::string::npos && f.find("class Scope \"SophicfireBlocks\"") != std::string::npos);
    const auto d = live.check();
    printDiffs(d);
    CHECK(d.empty());
    dn::UsdRead u;
    CHECK(dn::readUsd(live.rootFile(), u));
    int underInstance = 0;
    for (const auto& g : u.gprims) underInstance += g.underInstance ? 1 : 0;
    CHECK(underInstance == 2);
    (void)first;
}

// The LiveExport command: on with options on one line, the status, off; what it refuses.
TEST(live_71b_7_command)
{
    Scene s(10);
    std::string said;
    dn::CommandRunner run{s.doc};
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const std::string dir = folder("command");
    run.start("LiveExport", "Folder=" + dir + " Format=Usd Scope=All");
    CHECK(!run.active());
    dn::LiveExport& live = dn::liveExportOf(s.doc);
    CHECK(live.on() && live.objects() == 10);
    CHECK(said.find("Live sync on: USD to " + dir) != std::string::npos);
    CHECK(said.find("USD Stage") != std::string::npos);
    said.clear();
    run.start("LiveExport", "Status");
    CHECK(said.find("10 objects") != std::string::npos);
    // Asked step by step: typed alone while on, it says so and offers Off.
    said.clear();
    run.start("LiveExport", "");
    CHECK(run.active());
    run.input(dn::Input::typed("Off"));
    CHECK(!run.active() && !live.on());
    CHECK(said.find("Live sync off") != std::string::npos);
    // Refused: a relative folder, Scope=Layer with no layer there, a parent that is not there, nothing selected.
    said.clear();
    run.start("LiveExport", "Folder=relative/sync Scope=All");
    CHECK(!live.on() && said.find("whole path") != std::string::npos);
    said.clear();
    run.start("LiveExport", "Folder=" + dir + " Layer=Nope");
    CHECK(!live.on() && said.find("no layer") != std::string::npos);
    said.clear();
    run.start("LiveExport", "Folder=" + dir + "/no/such/place Scope=All");
    CHECK(!live.on() && said.find("There is no folder") != std::string::npos);
    s.doc.setSelection({});
    said.clear();
    run.start("LiveExport", "Folder=" + dir + " Scope=Selected");
    CHECK(!live.on() && said.find("Nothing selected") != std::string::npos);
    // A layer and its sublayers, quoted names; a new object on it is followed.
    said.clear();
    run.start("LiveExport", "Folder=\"" + dir + "\" Layer=\"构件 Parts\"");
    CHECK(live.on() && live.objects() == 5);
    s.doc.beginUndo("Box");
    s.doc.add(*box(P(0, 0, 500), P(10, 10, 510)), s.lb);
    s.doc.add(*box(P(0, 0, 600), P(10, 10, 610)), s.la);  // not on the layer
    s.doc.endUndo();
    live.sync(s.doc);
    CHECK(live.objects() == 6 && live.check().empty());
    // Selected: the ones selected when it was turned on.
    s.doc.setSelection({s.ids[0], s.ids[1]});
    run.start("LiveExport", "Folder=" + dir + " Scope=Selected Format=Gltf");
    CHECK(live.on() && live.objects() == 2 && !live.settings().usd);
    CHECK(!fs::exists(fs::path(dir) / "sophicfire.usda"));  // USD before, glTF now: the old root goes
    run.start("LiveExport", "Off Format=Usd");  // the remembered format back to Usd for later runs
    CHECK(!live.on());
    dn::forgetLiveExport(&s.doc);
}

// The line as the command line and an AI client give it (every Name=Value held, Folder too): the options after Folder=
// are used, in any order; a wrong one leaves it off.
TEST(live_71b_7b_options_after_folder)
{
    Scene s(10);
    std::string said;
    dn::CommandRunner run{s.doc};
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const std::string dir = folder("held");
    dn::LiveExport& live = dn::liveExportOf(s.doc);
    s.doc.setSelection({s.ids[0]});
    using Held = std::vector<std::pair<std::string, std::string>>;
    for (const Held& held : {Held{{"Folder", dir}, {"Format", "Gltf"}, {"Scope", "All"}}, Held{{"Scope", "All"}, {"Folder", dir}, {"Format", "Gltf"}},
                             Held{{"Format", "Gltf"}, {"Scope", "All"}, {"Folder", dir}}}) {
        run.start("LiveExport", "Off Format=Usd");
        run.start("LiveExport", "Folder=" + dir + " Format=Usd Scope=Selected");  // what is remembered: the opposite
        run.start("LiveExport", "Off");
        said.clear();
        run.holdOptions(held);
        run.start("LiveExport");
        CHECK(!run.active() && live.on() && !live.settings().usd && live.objects() == 10);
        CHECK(said.find("not used") == std::string::npos);
        run.start("LiveExport", "Off");
    }
    run.holdOptions({{"Folder", dir}, {"Format", "Obj"}, {"Scope", "All"}});
    run.start("LiveExport");
    CHECK(!live.on());
    run.input(dn::Input::escape());
    run.start("LiveExport", "Folder=" + dir + " Format=Usd Scope=Selected");
    run.start("LiveExport", "Off");
    dn::forgetLiveExport(&s.doc);
}

// Timings (RelWithDebInfo): turning on, and one edit's round, for 50 and 500 objects.
TEST(live_71b_8_timings)
{
    for (const int n : {50, 500}) {
        Scene s(n);
        const std::string dir = folder("timing_" + std::to_string(n));
        dn::LiveExport live;
        std::string why;
        auto t0 = Clock::now();
        CHECK(live.start(s.doc, usdAll(dir), why));
        const double on = std::chrono::duration<double>(Clock::now() - t0).count();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        double worst = 0, sumRound = 0;
        for (int k = 0; k < 5; ++k) {
            const auto at = Clock::now();
            s.moveUp(s.ids[size_t(k * 7 % n)], 10);
            const double l = tickUntilWritten(live, s.doc, at);
            worst = std::max(worst, l);
            sumRound += live.lastRound().seconds;
            CHECK(live.lastRound().written == 1 && !live.lastRound().rootWritten);
        }
        const auto tc = Clock::now();
        const auto d = live.check();
        const double checkS = std::chrono::duration<double>(Clock::now() - tc).count();
        CHECK(d.empty());
        long long bytes = 0;
        for (const auto& e : fs::recursive_directory_iterator(dir))
            if (e.is_regular_file()) bytes += (long long)e.file_size();
        std::printf("    %d objects: on (all written) %.0f ms, %.1f KB; one edit: round %.2f ms, change to written at most %.0f ms; read-back check %.0f ms\n", n,
                    on * 1000, bytes / 1024.0, sumRound / 5 * 1000, worst * 1000, checkS * 1000);
        CHECK(worst < 1.0);
        // An added object at 500: the root is written too.
        s.doc.beginUndo("Box");
        s.doc.add(*box(P(0, -900, 0), P(10, -890, 10)), s.la);
        s.doc.endUndo();
        const auto ta = Clock::now();
        CHECK(tickUntilWritten(live, s.doc, ta) < testing::loadScaled(1.0));
        CHECK(live.lastRound().rootWritten && live.lastRound().written == 1);
        std::printf("    %d objects: one added (root rewritten) round %.2f ms\n", n, live.lastRound().seconds * 1000);
    }
}
