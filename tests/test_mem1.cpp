// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card MEM1 (docs/commands/batch59_curved_architecture.md, MEM1 内存不释放): the caches kept beside objects let go of a
// deleted object's meshes and wires once nothing holds its geometry (ClearUndo), and, asked to, while only its undo step
// does. Before, they stayed until that cache next made something new.
#include <map>
#include <string>

#include "core/CacheRegistry.h"
#include "core/CommandRunner.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
};

// Card 75D: every entry let go first, also those for geometry still alive elsewhere (tests before this one keep some:
// in the whole run the counts below started above 0). The caches make them again when asked.
void emptyCaches()
{
    dn::sweepCaches([](const ON_Geometry*) { return false; });
}

// Entries and entries of geometry gone, by cache, for the caches named.
std::map<std::string, dn::CacheUse> report()
{
    std::map<std::string, dn::CacheUse> out;
    for (const dn::CacheUse& u : dn::cacheReport()) {
        auto& e = out[u.name];
        e.entries += u.entries, e.gone += u.gone, e.bytes += u.bytes, e.goneBytes += u.goneBytes;
    }
    return out;
}
}  // namespace

TEST(mem1_caches_let_go_on_clear_undo)
{
    emptyCaches();
    Session s;
    s.type({"Sphere", "0,0,0", "10"});
    CHECK(s.doc.objects().size() == 1);
    if (s.doc.objects().empty()) return;
    std::weak_ptr<const ON_Geometry> g = s.doc.objects()[0].geometry;
    {
        const auto mesh = dn::cachedMesh(g.lock());
        const auto wire = dn::cachedWire(g.lock());
        const auto faces = dn::cachedFaceMeshes(g.lock());
        CHECK(mesh && !mesh->faces.empty() && wire && !wire->empty() && faces);
    }
    auto r = report();
    CHECK(r["display meshes"].entries >= 1 && r["display meshes"].bytes > 0);
    CHECK(r["cachedWire"].entries >= 1);
    CHECK(r["face meshes (picking)"].entries >= 1);
    // Deleted: the undo step keeps the geometry, so the caches keep it too (Undo shows it at once).
    s.type({"SelAll", "Delete"});
    CHECK(s.doc.objects().empty());
    CHECK(!g.expired());
    size_t held = 0;
    CHECK(s.doc.undoBytes(&held) > 0 && held == 1);
    r = report();
    CHECK(r["display meshes"].gone == 0);
    // ClearUndo: the geometry goes, and the caches let go of it then (not when they next make something).
    s.doc.clearUndo();
    CHECK(g.expired());
    CHECK(s.doc.undoBytes() == 0);
    r = report();
    CHECK(r["display meshes"].entries == 0);
    CHECK(r["cachedWire"].entries == 0);
    CHECK(r["face meshes (picking)"].entries == 0);
}

TEST(mem1_sweep_keeps_only_what_the_filter_keeps)
{
    emptyCaches();
    Session s;
    s.type({"Box", "0,0,0", "10,10,0", "5", "Sphere", "30,0,0", "4"});
    CHECK(s.doc.objects().size() == 2);
    if (s.doc.objects().size() != 2) return;
    const auto box = s.doc.objects()[0].geometry, ball = s.doc.objects()[1].geometry;
    CHECK(dn::cachedMesh(box) && dn::cachedMesh(ball) && !dn::cachedWire(box)->empty() && !dn::cachedWire(ball)->empty());
    // The ball deleted (its undo step holds it): a sweep keeping only the model's geometry lets its meshes go, the box's stay.
    s.doc.setSelection({s.doc.objects()[1].id});
    s.type({"Delete"});
    CHECK(s.doc.objects().size() == 1);
    const ON_Geometry* kept = box.get();
    const dn::CacheUse u = dn::sweepCaches([kept](const ON_Geometry* x) { return x == kept; });
    CHECK(u.gone >= 2 && u.goneBytes > 0);  // the ball's display mesh and wire at least
    auto r = report();
    CHECK(r["display meshes"].entries == 1 && r["cachedWire"].entries == 1);
    // Undo brings the ball back; its mesh is simply made again.
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 2);
    const auto again = dn::cachedMesh(s.doc.objects()[1].geometry);
    CHECK(again && !again->faces.empty());
    r = report();
    CHECK(r["display meshes"].entries == 2);
}
