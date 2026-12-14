// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card UNDO1 (docs/commands/batch59_curved_architecture.md, UNDO1 撤销内存上限): the undo history's memory cap. Steps
// that take what undo alone keeps over the cap drop the oldest steps (never the newest); the steps kept still undo and
// redo; 0 is no limit.
#include <memory>
#include <string>

#include "core/CacheRegistry.h"
#include "core/CommandRunner.h"
#include "core/Meshing.h"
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

// The cap put back as it was when the test ends.
struct CapScope {
    size_t was = dn::Document::undoMemoryCap();
    explicit CapScope(size_t bytes) { dn::Document::setUndoMemoryCap(bytes); }
    ~CapScope() { dn::Document::setUndoMemoryCap(was); }
};

// A sphere made and deleted: two steps; its geometry then held only by the delete step.
std::weak_ptr<const ON_Geometry> makeAndDelete(Session& s, const char* at)
{
    s.type({"Sphere", at, "10"});
    std::weak_ptr<const ON_Geometry> g = s.doc.objects().empty() ? nullptr : s.doc.objects().back().geometry;
    s.type({"SelAll", "Delete"});
    return g;
}
}  // namespace

TEST(undo1_cap_drops_oldest_steps)
{
    Session probe;
    probe.type({"Sphere", "0,0,0", "10"});
    CHECK(probe.doc.objects().size() == 1);
    if (probe.doc.objects().empty()) return;
    const size_t one = dn::geometryBytes(probe.doc.objects()[0].geometry.get());
    CHECK(one > 0);

    CapScope cap(one * 5 / 2);  // room for two deleted spheres, not three
    Session s;
    const auto a = makeAndDelete(s, "0,0,0");
    const auto b = makeAndDelete(s, "30,0,0");
    CHECK(s.doc.undoStepsDropped() == 0);
    CHECK(s.doc.undoCount() == 4);
    CHECK(s.doc.undoBytes() == 2 * one);
    const unsigned long seqBefore = s.doc.lastUndoDrop().seq;
    // The third delete takes it over: the first sphere's two steps go (its make step frees nothing on its own).
    const auto c = makeAndDelete(s, "60,0,0");
    CHECK(s.doc.undoStepsDropped() == 2);
    CHECK(s.doc.undoCount() == 6);  // counted from the start: marks taken before stay on their steps
    CHECK(s.doc.undoNames().size() == 4);
    CHECK(s.doc.lastUndoDrop().steps == 2 && s.doc.lastUndoDrop().seq > seqBefore);
    CHECK(s.doc.lastUndoDrop().bytesBefore == 3 * one && s.doc.lastUndoDrop().bytesAfter == 2 * one);
    CHECK(a.expired());  // the first sphere's geometry let go
    CHECK(!b.expired() && !c.expired());
    CHECK(s.doc.undoBytes() <= dn::Document::undoMemoryCap());
    // The kept steps undo: the third sphere back, gone, the second back, gone; then nothing more.
    CHECK(s.doc.undo() && s.doc.objects().size() == 1);
    CHECK(s.doc.undo() && s.doc.objects().empty());
    CHECK(s.doc.undo() && s.doc.objects().size() == 1);
    CHECK(s.doc.undo() && s.doc.objects().empty());
    CHECK(!s.doc.undo());
    // And redo brings them all again (redo steps are never dropped by the cap).
    for (int i = 0; i < 4; ++i) CHECK(s.doc.redo());
    CHECK(!s.doc.redo());
    CHECK(s.doc.objects().empty());
    CHECK(s.doc.undoNames().size() == 4);
    // Undo two, then a new step: the redo steps go as always; the cap still holds.
    CHECK(s.doc.undo() && s.doc.undo());
    s.type({"Box", "0,0,0", "10,10,0", "5"});
    CHECK(!s.doc.canRedo());
    CHECK(s.doc.undoBytes() <= dn::Document::undoMemoryCap());
}

TEST(undo1_newest_step_always_stays)
{
    CapScope cap(1);  // one byte: nothing fits
    Session s;
    makeAndDelete(s, "0,0,0");
    const auto g = makeAndDelete(s, "30,0,0");
    CHECK(s.doc.undoNames().size() == 1);  // only the latest delete
    CHECK(s.doc.undoName() == "Delete");
    CHECK(!g.expired());
    CHECK(s.doc.undo() && s.doc.objects().size() == 1);
    CHECK(s.doc.redo() && s.doc.objects().empty());
}

TEST(undo1_zero_is_no_limit)
{
    CapScope cap(0);
    Session s;
    for (const char* at : {"0,0,0", "30,0,0", "60,0,0", "90,0,0"}) makeAndDelete(s, at);
    CHECK(s.doc.undoStepsDropped() == 0);
    CHECK(s.doc.undoNames().size() == 8);
    for (int i = 0; i < 8; ++i) CHECK(s.doc.undo());
    CHECK(!s.doc.undo());
}

TEST(undo1_caches_let_go_after_dropping)
{
    Session probe;
    probe.type({"Sphere", "0,0,0", "10"});
    if (probe.doc.objects().empty()) return;
    const size_t one = dn::geometryBytes(probe.doc.objects()[0].geometry.get());
    CapScope cap(one * 3 / 2);
    dn::sweepCaches();
    Session s;
    s.type({"Sphere", "0,0,0", "10"});
    std::weak_ptr<const ON_Geometry> g = s.doc.objects().back().geometry;
    CHECK(dn::cachedMesh(g.lock()) != nullptr);
    s.type({"SelAll", "Delete"});
    CHECK(!g.expired());
    makeAndDelete(s, "30,0,0");
    // The first sphere's steps dropped: its geometry and its display mesh go.
    CHECK(g.expired());
    bool gone = true;
    for (const dn::CacheUse& u : dn::cacheReport())
        if (u.name == "display meshes") gone = gone && u.gone == 0;
    CHECK(gone);
}
