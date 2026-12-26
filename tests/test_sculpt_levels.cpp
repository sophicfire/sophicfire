// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SculptLevels and SculptLayer (docs/commands/sculpt_ai.md, card SCULPT-AI-F, section 8): the card's acceptance rows
// (a low level's change carries the fine detail along; a layer at strength 0 and 0.5; saved and reopened), what the
// brushes leave on the object, and what is refused.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/Measure.h"
#include "core/Sculpt.h"
#include "core/SculptLevels.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        dn::rememberedSculpt() = dn::SculptSettings{};
    }
    // A whole line as the command line and run_command take it; what it said is returned.
    std::string line(const std::string& text)
    {
        said.clear();
        player.playTyped(text);
        return said;
    }
    const ON_Mesh* mesh(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o && o->geometry ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
    }
    dn::SculptLevelsState state(dn::ObjectId id) const { return dn::sculptLevelsState(*mesh(id)); }
    // The object's points moved as a brush would move them: the same mesh, its faces kept.
    void edit(dn::ObjectId id, const std::function<void(int, ON_3dPoint&)>& f)
    {
        ON_Mesh m(*mesh(id));
        const bool dbl = m.HasDoublePrecisionVertices();
        for (int i = 0; i < m.VertexCount(); ++i) {
            ON_3dPoint p = dbl ? m.m_dV[i] : ON_3dPoint(m.m_V[i]);
            f(i, p);
            if (dbl) m.m_dV[i] = p;
            m.m_V[i] = ON_3fPoint(p);
        }
        m.InvalidateBoundingBoxes();
        m.DestroyTree();
        CHECK(doc.replace(id, m));
    }
};

std::vector<ON_3dPoint> pts(const ON_Mesh& m)
{
    std::vector<ON_3dPoint> out(size_t(m.VertexCount()));
    for (int i = 0; i < m.VertexCount(); ++i) out[size_t(i)] = m.HasDoublePrecisionVertices() ? m.m_dV[i] : ON_3dPoint(m.m_V[i]);
    return out;
}

double farthest(const std::vector<ON_3dPoint>& a, const std::vector<ON_3dPoint>& b)
{
    if (a.size() != b.size()) return 1e300;
    double d = 0;
    for (size_t i = 0; i < a.size(); ++i) d = std::max(d, a[i].DistanceTo(b[i]));
    return d;
}

// Eight triangles, outward.
ON_Mesh octahedron(double r)
{
    ON_Mesh m;
    const ON_3dPoint v[6] = {P(r, 0, 0), P(-r, 0, 0), P(0, r, 0), P(0, -r, 0), P(0, 0, r), P(0, 0, -r)};
    for (int i = 0; i < 6; ++i) m.SetVertex(i, v[i]);
    const int f[8][3] = {{0, 2, 4}, {2, 1, 4}, {1, 3, 4}, {3, 0, 4}, {2, 0, 5}, {1, 2, 5}, {3, 1, 5}, {0, 3, 5}};
    for (int i = 0; i < 8; ++i) m.SetTriangle(i, f[i][0], f[i][1], f[i][2]);
    m.ComputeVertexNormals();
    return m;
}

// Six quads, outward.
ON_Mesh cube(double h)
{
    ON_Mesh m;
    int k = 0;
    for (int z = -1; z <= 1; z += 2)
        for (int y = -1; y <= 1; y += 2)
            for (int x = -1; x <= 1; x += 2) m.SetVertex(k++, P(x * h, y * h, z * h));
    const int f[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (int i = 0; i < 6; ++i) m.SetQuad(i, f[i][0], f[i][1], f[i][2], f[i][3]);
    m.ComputeVertexNormals();
    return m;
}

bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

// The octahedron with `adds` levels added, selected.
dn::ObjectId levelled(Session& s, int adds, double r = 10)
{
    const auto id = s.doc.add(octahedron(r));
    s.doc.setSelection({id});
    for (int k = 0; k < adds; ++k) s.line("SculptLevels Add");
    return id;
}

}  // namespace

TEST(sculpt_levels_add_counts_and_back)
{
    Session s;
    const auto id = s.doc.add(octahedron(10));
    s.doc.setSelection({id});
    CHECK(!dn::hasSculptLevels(*s.mesh(id)));
    CHECK(has(s.line("SculptLevels List"), "no levels or layers"));
    // Typed alone it asks (its actions to click); the action given then runs it.
    s.line("SculptLevels");
    CHECK(s.run.active() && s.run.prompt().options.size() == 7);
    s.run.input({dn::Input::Kind::Escape});
    CHECK(!s.run.active());

    const std::string first = s.line("SculptLevels Add");
    CHECK(has(first, "18 points, 32 faces (was 6 points, 8 faces)"));
    CHECK(has(first, "volume"));
    s.line("SculptLevels Add");
    auto st = s.state(id);
    CHECK(st.has && st.why.empty() && st.scheme == "Loop" && st.current == 2 && st.pending == 0);
    CHECK(st.levels.size() == 3);
    if (st.levels.size() != 3) {
        std::printf("levels: the first Add said: %s\n", first.c_str());
        return;
    }
    CHECK(st.levels[0].points == 6 && st.levels[0].faces == 8);
    CHECK(st.levels[1].points == 18 && st.levels[1].faces == 32);
    CHECK(st.levels[2].points == 66 && st.levels[2].faces == 128);
    CHECK(s.mesh(id)->VertexCount() == 66 && s.mesh(id)->FaceCount() == 128);
    CHECK(s.mesh(id)->IsClosed() && s.mesh(id)->IsValid());
    CHECK(dn::meshVolume(*s.mesh(id)) > 0);  // faces still outward
    const auto top = pts(*s.mesh(id));

    // Level 0 is the mesh the levels began from, exactly; back up, the same points again.
    const std::string down = s.line("SculptLevels Level=0");
    CHECK(has(down, "6 points, 8 faces"));
    CHECK(farthest(pts(*s.mesh(id)), pts(octahedron(10))) == 0);
    CHECK(s.state(id).current == 0);
    s.line("SculptLevels Level=2");
    CHECK(farthest(pts(*s.mesh(id)), top) < 1e-12);

    // Each command one undo step.
    CHECK(s.doc.undo());
    CHECK(s.state(id).current == 0 && s.mesh(id)->VertexCount() == 6);
    CHECK(s.doc.undo());
    CHECK(s.state(id).current == 2);
    CHECK(s.doc.undo());
    CHECK(s.state(id).levels.size() == 2);
    CHECK(s.doc.undo());
    CHECK(!dn::hasSculptLevels(*s.mesh(id)));

    // A mesh with quads: Catmull and Clark's rule.
    Session q;
    const auto cid = q.doc.add(cube(5));
    q.doc.setSelection({cid});
    q.line("SculptLevels Add");
    q.line("SculptLevels Add");
    st = q.state(cid);
    CHECK(st.scheme == "CatmullClark" && st.levels.size() == 3);
    CHECK(st.levels[1].points == 26 && st.levels[1].faces == 24);
    CHECK(st.levels[2].points == 98 && st.levels[2].faces == 96);
    CHECK(q.mesh(cid)->IsClosed() && dn::meshVolume(*q.mesh(cid)) > 0);
    // Id= in place of a selection, and the listing.
    q.doc.setSelection({});
    const std::string listed = q.line("SculptLevels List Id=" + std::to_string(cid));
    CHECK(has(listed, "levels (CatmullClark)") && has(listed, "2: 98 points, 96 faces (shown)") && has(listed, "layers: none"));
}

// Acceptance: detail sculpted on a fine level stays in place, relative to the surface, when a coarse level changes.
TEST(sculpt_levels_detail_follows_a_low_level_change)
{
    Session s;
    const auto id = levelled(s, 3);
    CHECK(s.mesh(id)->VertexCount() == 258);
    const auto plain = pts(*s.mesh(id));
    // Detail on level 3: the points near the top pushed out by 0.2 along their normals.
    std::vector<int> detail;
    {
        const ON_Mesh& m = *s.mesh(id);
        for (int i = 0; i < m.VertexCount(); ++i)
            if (plain[size_t(i)].z > 3) detail.push_back(i);
        std::vector<ON_3dVector> n(size_t(m.VertexCount()));
        for (int i = 0; i < m.VertexCount(); ++i) n[size_t(i)] = ON_3dVector(m.m_N[i]), n[size_t(i)].Unitize();
        s.edit(id, [&](int i, ON_3dPoint& p) {
            if (plain[size_t(i)].z > 3) p += 0.2 * n[size_t(i)];
        });
    }
    CHECK(detail.size() >= 5 && detail.size() < 120);
    auto st = s.state(id);
    CHECK(st.pending == int(detail.size()) && std::abs(st.pendingMax - 0.2) < 1e-6 && st.pendingTo == "level 3");
    const auto fine = pts(*s.mesh(id));

    // Level 0 turned a quarter about X and moved: level 3 is the same form turned and moved, detail and all.
    const std::string to0 = s.line("SculptLevels Level=0");
    CHECK(has(to0, "kept in level 3"));
    ON_Xform turn;
    turn.Rotation(ON_PI / 2, ON_3dVector::XAxis, ON_3dPoint::Origin);
    const ON_Xform rigid = ON_Xform::TranslationTransformation(ON_3dVector(3, -2, 7)) * turn;
    s.edit(id, [&](int, ON_3dPoint& p) { p = rigid * p; });
    s.line("SculptLevels Level=3");
    {
        auto want = fine;
        for (auto& p : want) p = rigid * p;
        CHECK(farthest(pts(*s.mesh(id)), want) < 1e-9);
    }

    // Level 0 changed in shape (its top point pulled up by 3): against the same change without the detail, the detail
    // points stand 0.2 off along the surface's normal there, and no other point differs.
    auto pull = [&](Session& t, dn::ObjectId o) {
        t.line("SculptLevels Level=0");
        int topPoint = 0;
        const auto base = pts(*t.mesh(o));
        for (size_t i = 0; i < base.size(); ++i)
            if (base[i].z > base[size_t(topPoint)].z) topPoint = int(i);
        t.edit(o, [&](int i, ON_3dPoint& p) {
            if (i == topPoint) p.z += 3;
        });
        t.line("SculptLevels Level=3");
    };
    Session bare;
    const auto bid = levelled(bare, 3);
    bare.line("SculptLevels Level=0");
    bare.edit(bid, [&](int, ON_3dPoint& p) { p = rigid * p; });
    bare.line("SculptLevels Level=3");
    pull(s, id);
    pull(bare, bid);
    const auto with = pts(*s.mesh(id)), without = pts(*bare.mesh(bid));
    CHECK(with.size() == without.size());
    const ON_Mesh& bm = *bare.mesh(bid);
    double offMost = 0, alongLeast = 1e9, alongMost = 0, otherMost = 0;
    for (size_t i = 0; i < with.size(); ++i) {
        const ON_3dVector d = with[i] - without[i];
        if (std::find(detail.begin(), detail.end(), int(i)) != detail.end()) {
            offMost = std::max(offMost, std::abs(d.Length() - 0.2));
            ON_3dVector n(bm.m_N[int(i)]);
            n.Unitize();
            alongLeast = std::min(alongLeast, d * n), alongMost = std::max(alongMost, d * n);
        } else {
            otherMost = std::max(otherMost, d.Length());
        }
    }
    std::printf("levels: detail after a coarse change: |offset| - 0.2 at most %.2e, along the normal %.6f to %.6f, other points differ by %.2e\n", offMost,
                alongLeast, alongMost, otherMost);
    CHECK(offMost < 1e-9);
    CHECK(alongLeast > 0.2 - 1e-5 && alongMost < 0.2 + 1e-5);
    CHECK(otherMost < 1e-9);
    // And the coarse change did reach the fine level (the top rose).
    double rose = 0;
    {
        auto before = fine;
        for (auto& p : before) p = rigid * p;
        rose = farthest(with, before);
    }
    CHECK(rose > 0.5);
}

// What the brushes leave: the levels stay on the object through a stroke (by command and in the mode), and the next
// levels command keeps what was sculpted on the level shown.
TEST(sculpt_levels_strokes_are_taken_up)
{
    Session s;
    const auto id = levelled(s, 3);
    const auto before = pts(*s.mesh(id));
    const std::string said = s.line("SculptStroke Brush=Clay Radius=3 Depth=0.3 Points=0,0,8.5");
    CHECK(dn::hasSculptLevels(*s.mesh(id)));
    auto st = s.state(id);
    CHECK(st.why.empty());
    CHECK(st.pending > 0 && st.pending < 120);
    CHECK(st.pendingMax > 0.05 && st.pendingMax < 0.6);
    CHECK(st.pendingTo == "level 3");
    const auto stroked = pts(*s.mesh(id));
    CHECK(farthest(stroked, before) > 0.05);
    s.line("SculptLevels Level=1");
    CHECK(s.state(id).pending == 0);
    s.line("SculptLevels Level=3");
    CHECK(farthest(pts(*s.mesh(id)), stroked) < 1e-9);

    // In the mode: a drag from above.
    s.doc.setSelection({id});
    for (const char* w : {"Sculpt", "Brush=Clay", "Radius=3", "Strength=50"}) s.run.typed(w);
    const ON_Line rays[2] = {ON_Line(P(1, 1, 50), P(1, 1, -50)), ON_Line(P(1.5, 1, 50), P(1.5, 1, -50))};
    for (int k = 0; k <= 2; ++k) {
        s.run.setCursorRay(rays[std::min(k, 1)], {});
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = k == 0 ? 0 : k == 2 ? 2 : 1;
        s.run.input(in);
    }
    s.run.input({dn::Input::Kind::Enter});
    CHECK(dn::hasSculptLevels(*s.mesh(id)));
    st = s.state(id);
    CHECK(st.why.empty());
    CHECK(st.pending > 0 && st.pending < 150);
    CHECK(st.pendingMax < 3);
    std::printf("levels: after a stroke in the mode: %d points to keep, most %.4f; the stroke by command said: %s", st.pending, st.pendingMax, said.c_str());
}

// Acceptance: a layer at strength 0 is the form without it, at 0.5 exactly half of it.
TEST(sculpt_layer_strength_and_switch)
{
    Session s;
    const auto id = levelled(s, 2);
    const auto p0 = pts(*s.mesh(id));
    const std::string made = s.line("SculptLayer New Name=bump");
    CHECK(has(made, "layer bump made on level 2"));
    CHECK(farthest(pts(*s.mesh(id)), p0) == 0);
    s.edit(id, [&](int i, ON_3dPoint& p) {
        if (i % 3 == 0) p += ON_3dVector(0.3 * std::sin(i), 0.2 * std::cos(2.0 * i), 0.25);
    });
    const auto p1 = pts(*s.mesh(id));
    CHECK(s.state(id).pendingTo == "layer bump");

    const std::string zero = s.line("SculptLayer Strength=0 Name=bump");
    CHECK(has(zero, "kept in layer bump"));
    CHECK(farthest(pts(*s.mesh(id)), p0) < 1e-12);
    const std::string half = s.line("SculptLayer Strength=0.5 Name=bump");
    CHECK(has(half, "moved 22 of 66 points"));
    {
        auto want = p0;
        for (size_t i = 0; i < want.size(); ++i) want[i] = p0[i] + 0.5 * (p1[i] - p0[i]);
        CHECK(farthest(pts(*s.mesh(id)), want) < 1e-12);
    }
    s.line("SculptLayer Strength=1");  // no name: the current layer
    CHECK(farthest(pts(*s.mesh(id)), p1) < 1e-12);
    s.line("SculptLayer Off Name=bump");
    CHECK(farthest(pts(*s.mesh(id)), p0) < 1e-12);
    s.line("SculptLayer On Name=bump");
    CHECK(farthest(pts(*s.mesh(id)), p1) < 1e-12);
    auto st = s.state(id);
    CHECK(st.layers.size() == 1 && st.layers[0].name == "bump" && st.layers[0].level == 2 && st.layers[0].current && st.layers[0].on);
    CHECK(st.layers[0].moved == 22 && st.layers[0].maxMove > 0.25 && st.layers[0].maxMove < 0.5);

    // Sculpted while the layer is at half strength: at full strength the stroke shows twice as strong.
    s.line("SculptLayer Strength=0.5");
    s.edit(id, [&](int i, ON_3dPoint& p) {
        if (i == 1) p += ON_3dVector(0, 0, 0.1);
    });
    s.line("SculptLayer Strength=1");
    {
        auto want = p1;
        want[1] += ON_3dVector(0, 0, 0.2);
        CHECK(farthest(pts(*s.mesh(id)), want) < 1e-12);
    }
    const auto p2 = pts(*s.mesh(id));

    // A second layer on a lower level; both listed; the fine one still there above it.
    s.line("SculptLevels Level=1");
    const auto low0 = pts(*s.mesh(id));
    s.line("SculptLayer New Name=low");
    s.edit(id, [&](int i, ON_3dPoint& p) {
        if (i < 4) p += ON_3dVector(0.5, 0, 0);
    });
    s.line("SculptLevels Level=2");
    st = s.state(id);
    CHECK(st.layers.size() == 2 && st.layers[1].name == "low" && st.layers[1].level == 1 && st.layers[1].moved == 4);
    CHECK(farthest(pts(*s.mesh(id)), p2) > 0.1);
    // Off: the form as it was before the low layer; deleting it leaves it so.
    s.line("SculptLayer Off Name=low");
    CHECK(farthest(pts(*s.mesh(id)), p2) < 1e-9);
    s.line("SculptLayer On Name=low");
    const auto p3 = pts(*s.mesh(id));
    // Merge: the form stays, the layer is gone and cannot be turned down any more.
    const std::string merged = s.line("SculptLayer Merge Name=bump");
    CHECK(has(merged, "no point moved"));
    CHECK(farthest(pts(*s.mesh(id)), p3) < 1e-12);
    CHECK(s.state(id).layers.size() == 1);
    CHECK(has(s.line("SculptLayer Off Name=bump"), "no layer named bump; the layers are: low"));
    s.line("SculptLayer Delete Name=low");
    CHECK(farthest(pts(*s.mesh(id)), p2) < 1e-9);
    CHECK(s.state(id).layers.empty());
    s.line("SculptLevels Level=1");
    CHECK(farthest(pts(*s.mesh(id)), low0) < 1e-9);

    // Current with no name: strokes go to the level itself again.
    s.line("SculptLayer New Name=a");
    CHECK(has(s.line("SculptLayer Current"), "kept in the level itself"));
    s.edit(id, [&](int i, ON_3dPoint& p) {
        if (i == 0) p.z += 0.1;
    });
    CHECK(s.state(id).pendingTo == "level 1");
    s.line("SculptLayer Current Name=a");
    CHECK(s.state(id).layers[0].moved == 0 && s.state(id).layers[0].current);

    // A layer on a mesh without levels: the mesh as it is is level 0.
    Session t;
    const auto tid = t.doc.add(cube(5));
    t.doc.setSelection({tid});
    CHECK(has(t.line("SculptLayer Off Name=x"), "has no layers yet"));
    t.line("SculptLayer New");
    st = t.state(tid);
    CHECK(st.has && st.levels.size() == 1 && st.layers.size() == 1 && st.layers[0].name == "Layer1");
    CHECK(t.mesh(tid)->VertexCount() == 8 && t.mesh(tid)->FaceCount() == 6);
    CHECK(has(t.line("SculptLayer New Name=Layer1"), "already"));
}

// Acceptance: saved and reopened, the levels and layers are there.
TEST(sculpt_levels_saved_and_reopened)
{
    Session s;
    const auto id = levelled(s, 2);
    s.edit(id, [&](int i, ON_3dPoint& p) {
        if (i % 5 == 0) p += ON_3dVector(0.1, 0.05, -0.07);
    });
    s.line("SculptLayer New Name=皱纹");
    s.edit(id, [&](int i, ON_3dPoint& p) {
        if (i % 4 == 1) p += ON_3dVector(0, 0.2, 0.1);
    });
    s.line("SculptLayer Strength=0.6");
    s.line("SculptLevels Level=1");
    s.line("SculptLayer New Name=mass");
    s.edit(id, [&](int i, ON_3dPoint& p) {
        if (i == 2) p += ON_3dVector(1, 0, 0);
    });
    s.line("SculptLayer Off Name=mass");
    const auto shown = pts(*s.mesh(id));
    const auto st = s.state(id);

    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_sculpt_levels.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    Session back;
    CHECK(dn::read3dm(back.doc, path));
    CHECK(back.doc.objects().size() == 1);
    const auto bid = back.doc.objects().front().id;
    CHECK(back.mesh(bid) != nullptr);
    CHECK(farthest(pts(*back.mesh(bid)), shown) < 1e-12);
    const auto bt = back.state(bid);
    CHECK(bt.has && bt.why.empty() && bt.pending == 0);
    CHECK(bt.scheme == st.scheme && bt.current == 1 && bt.levels.size() == 3 && bt.layers.size() == 2);
    for (size_t k = 0; k < bt.layers.size() && k < st.layers.size(); ++k) {
        CHECK(bt.layers[k].name == st.layers[k].name);
        CHECK(bt.layers[k].level == st.layers[k].level && bt.layers[k].on == st.layers[k].on && bt.layers[k].current == st.layers[k].current);
        CHECK(bt.layers[k].strength == st.layers[k].strength && bt.layers[k].moved == st.layers[k].moved && bt.layers[k].maxMove == st.layers[k].maxMove);
    }
    CHECK(bt.layers[0].name == "皱纹" && bt.layers[0].strength == 0.6);
    // The reopened levels work as the ones saved: the same forms at every level and after a layer is switched.
    back.doc.setSelection({bid});
    for (const char* cmd : {"SculptLayer On Name=mass", "SculptLevels Level=2", "SculptLayer Strength=1 Name=皱纹", "SculptLevels Level=0"}) {
        s.line(cmd);
        back.line(cmd);
        CHECK(farthest(pts(*back.mesh(bid)), pts(*s.mesh(id))) < 1e-12);
    }
    std::filesystem::remove(path);
}

TEST(sculpt_levels_delete_higher_and_lower)
{
    Session s;
    const auto id = levelled(s, 3);
    s.edit(id, [&](int i, ON_3dPoint& p) {
        if (i % 7 == 0) p += ON_3dVector(0.05, 0.02, 0.03);
    });
    s.line("SculptLayer New Name=fine");
    s.edit(id, [&](int i, ON_3dPoint& p) {
        if (i % 9 == 0) p += ON_3dVector(0, 0.04, 0.02);
    });
    const auto l3 = pts(*s.mesh(id));
    s.line("SculptLevels Level=2");
    s.line("SculptLayer New Name=mid");
    s.edit(id, [&](int i, ON_3dPoint& p) {
        if (i % 5 == 0) p += ON_3dVector(0.1, 0, 0.1);
    });
    s.line("SculptLevels Level=1");
    s.line("SculptLayer New Name=coarse");
    s.edit(id, [&](int i, ON_3dPoint& p) {
        if (i == 3) p += ON_3dVector(0.4, 0, 0);
    });
    s.line("SculptLevels Level=3");
    const auto full3 = pts(*s.mesh(id));
    CHECK(farthest(full3, l3) > 0.05);
    s.line("SculptLevels Level=2");
    const auto full2 = pts(*s.mesh(id));

    // DeleteLower at level 2: it is level 0 now, the form the same, and the level above the same too; the lower layer
    // is part of it, the layers of the kept levels still switch.
    const std::string lower = s.line("SculptLevels DeleteLower");
    CHECK(has(lower, "no point moved") && has(lower, "2 levels below dropped") && has(lower, "1 layer of the lower levels became part of it"));
    auto st = s.state(id);
    CHECK(st.current == 0 && st.levels.size() == 2 && st.levels[0].points == 66 && st.layers.size() == 2);
    CHECK(st.layers[0].name == "fine" && st.layers[0].level == 1 && st.layers[1].name == "mid" && st.layers[1].level == 0);
    CHECK(farthest(pts(*s.mesh(id)), full2) < 1e-12);
    s.line("SculptLevels Level=1");
    CHECK(farthest(pts(*s.mesh(id)), full3) < 1e-9);
    s.line("SculptLayer Off Name=mid");
    CHECK(farthest(pts(*s.mesh(id)), full3) > 0.05);
    s.line("SculptLayer On Name=mid");
    CHECK(farthest(pts(*s.mesh(id)), full3) < 1e-9);
    CHECK(s.doc.undo() && s.doc.undo() && s.doc.undo() && s.doc.undo());
    CHECK(s.state(id).levels.size() == 4 && s.state(id).current == 2);

    // DeleteHigher at level 2: level 3 and its layer gone, the form shown the same.
    const std::string higher = s.line("SculptLevels DeleteHigher");
    CHECK(has(higher, "no point moved") && has(higher, "1 level above level 2 dropped with 1 layer"));
    st = s.state(id);
    CHECK(st.current == 2 && st.levels.size() == 3 && st.layers.size() == 2);
    CHECK(farthest(pts(*s.mesh(id)), full2) < 1e-12);
    // Added again, the new level is the plain subdivision of level 2 (the old detail is gone).
    s.line("SculptLevels Add");
    CHECK(s.mesh(id)->VertexCount() == 258);
    CHECK(farthest(pts(*s.mesh(id)), full3) > 0.01);
}

TEST(sculpt_levels_refusals)
{
    Session s;
    const auto id = levelled(s, 2);
    const auto shown = pts(*s.mesh(id));
    const size_t steps = s.doc.undoCount();
    auto refused = [&](const std::string& said, const char* part) {
        const bool ok = has(said, part) && farthest(pts(*s.mesh(id)), shown) == 0 && s.doc.undoCount() == steps;
        if (!ok) std::printf("levels: expected a refusal with \"%s\", got: %s\n", part, said.c_str());
        return ok;
    };
    CHECK(refused(s.line("SculptLevels Level=7"), "there is no level 7: the levels are 0..2"));
    CHECK(refused(s.line("SculptLevels Level=1.5"), "whole number"));
    CHECK(refused(s.line("SculptLevels DeleteHigher"), "nothing above it"));
    CHECK(refused(s.line("SculptLevels Up"), "not understood: Up"));
    CHECK(refused(s.line("SculptLevels Add Level=1"), "give it without add"));
    CHECK(refused(s.line("SculptLevels List Id=999"), "no object with id 999"));
    CHECK(refused(s.line("SculptLayer Strength=x"), "Strength is a number"));
    CHECK(refused(s.line("SculptLayer On"), "no layer is the current one"));
    CHECK(refused(s.line("SculptLayer Delete Name=none"), "no layer named none; there are no layers"));
    s.line("SculptLevels Level=1");
    const std::string notTop = s.line("SculptLevels Add");
    CHECK(has(notTop, "level 1 of 0..2 is shown: go to the highest first (Level=2), or DeleteHigher"));
    CHECK(s.state(id).levels.size() == 3);
    s.line("SculptLevels Level=0");
    CHECK(has(s.line("SculptLevels DeleteLower"), "nothing below it"));

    // Not a mesh.
    ON_LineCurve lineCurve(P(0, 0, 0), P(5, 0, 0));
    const auto cid = s.doc.add(lineCurve);
    CHECK(has(s.line("SculptLevels Add Id=" + std::to_string(cid)), "is not a mesh"));
    s.doc.setSelection({});
    CHECK(has(s.line("SculptLevels Add"), "select one mesh first, or give Id="));

    // The faces changed since (a face taken away): refused with the way out, and Reset starts again.
    s.doc.setSelection({id});
    s.line("SculptLevels Level=2");
    {
        ON_Mesh m(*s.mesh(id));
        m.m_F.Remove(0);
        m.DestroyTopology();
        CHECK(s.doc.replace(id, m));
    }
    auto st = s.state(id);
    CHECK(st.has && has(st.why, "no longer matches level 2") && has(st.why, "SculptLevels Reset"));
    CHECK(has(s.line("SculptLevels Level=0"), "no longer matches level 2"));
    CHECK(has(s.line("SculptLayer New Name=a"), "no longer matches level 2"));
    CHECK(s.mesh(id)->FaceCount() == 127);
    const std::string reset = s.line("SculptLevels Reset");
    CHECK(has(reset, "levels and layers dropped"));
    CHECK(!dn::hasSculptLevels(*s.mesh(id)) && s.mesh(id)->FaceCount() == 127);
    CHECK(has(s.line("SculptLevels Reset"), "has no levels or layers"));
}

// The object moved, turned or scaled evenly: the levels go along. Scaled unevenly: they cannot, and are dropped.
TEST(sculpt_levels_follow_the_object)
{
    Session s;
    const auto id = levelled(s, 2);
    s.edit(id, [&](int i, ON_3dPoint& p) {
        if (i % 6 == 0) p += ON_3dVector(0.1, -0.1, 0.2);
    });
    s.line("SculptLayer New Name=a");
    s.edit(id, [&](int i, ON_3dPoint& p) {
        if (i % 4 == 0) p += ON_3dVector(0, 0.2, 0.1);
    });
    s.line("SculptLayer Strength=0.5");
    const auto shown = pts(*s.mesh(id));
    ON_Xform turn;
    turn.Rotation(0.7, ON_3dVector(1, 2, 3), P(1, 1, 1));
    const ON_Xform x = ON_Xform::TranslationTransformation(ON_3dVector(20, -5, 3)) * turn * ON_Xform::DiagonalTransformation(2.5);
    {
        ON_Mesh m(*s.mesh(id));
        CHECK(m.Transform(x));
        CHECK(s.doc.replace(id, m));
    }
    auto st = s.state(id);
    CHECK(st.has && st.why.empty());
    CHECK(st.pending == 0);
    s.line("SculptLayer Strength=1");
    s.line("SculptLayer Strength=0.5");
    {
        auto want = shown;
        for (auto& p : want) p = x * p;
        CHECK(farthest(pts(*s.mesh(id)), want) < 1e-9);
    }
    // By a command.
    s.doc.setSelection({id});
    const auto before = pts(*s.mesh(id));
    s.line("Move 0,0,0 5,0,0");
    CHECK(farthest(pts(*s.mesh(id)), before) > 4.9);
    st = s.state(id);
    CHECK(st.has && st.why.empty() && st.pending == 0);
    // Unevenly scaled: no levels any more, the mesh as shown.
    {
        ON_Mesh m(*s.mesh(id));
        CHECK(m.Transform(ON_Xform::DiagonalTransformation(1, 1, 2)));
        CHECK(s.doc.replace(id, m));
    }
    CHECK(!dn::hasSculptLevels(*s.mesh(id)));
}

// How long the levels take on a heavy mesh (printed; a loose limit only).
TEST(sculpt_levels_timing)
{
    Session s;
    const auto id = s.doc.add(octahedron(10));
    s.doc.setSelection({id});
    using Clock = std::chrono::steady_clock;
    auto ms = [](Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); };
    double last = 0;
    for (int k = 0; k < 8; ++k) {
        const auto t = Clock::now();
        s.line("SculptLevels Add");
        last = ms(t);
    }
    CHECK(s.mesh(id)->FaceCount() == 8 * 65536);
    auto t = Clock::now();
    const auto st = s.state(id);
    const double read = ms(t);
    t = Clock::now();
    s.line("SculptLevels Level=0");
    const double down = ms(t);
    t = Clock::now();
    s.line("SculptLevels Level=8");
    const double up = ms(t);
    t = Clock::now();
    s.line("SculptLayer New Name=a");
    const double layer = ms(t);
    std::printf("levels on %d faces: the last Add %.0f ms, the state read %.0f ms, Level=0 %.0f ms, back to Level=8 %.0f ms, a new layer %.0f ms\n",
                s.mesh(id)->FaceCount(), last, read, down, up, layer);
    CHECK(st.levels.size() == 9);
    CHECK(last < 20000 && up < 20000);
    // Two million faces: one more level, a stroke's worth of points moved there, down and up again.
    t = Clock::now();
    s.line("SculptLevels Add");
    const double add2m = ms(t);
    CHECK(s.mesh(id)->FaceCount() == 8 * 262144);
    s.edit(id, [&](int i, ON_3dPoint& p) {
        if (i % 1000 == 0) p.z += 0.01;
    });
    t = Clock::now();
    s.line("SculptLevels Level=0");
    const double down2m = ms(t);
    t = Clock::now();
    s.line("SculptLevels Level=9");
    const double up2m = ms(t);
    t = Clock::now();
    s.line("SculptLayer Strength=0.5");
    const double strength2m = ms(t);
    std::printf("levels on %d faces: Add %.0f ms, Level=0 (the points moved kept) %.0f ms, back to Level=9 %.0f ms, a layer's strength %.0f ms\n",
                s.mesh(id)->FaceCount(), add2m, down2m, up2m, strength2m);
    CHECK(add2m < 60000 && up2m < 60000);
    // One more level would pass the most faces allowed: refused with the numbers, nothing changed.
    const std::string tooMany = s.line("SculptLevels Add");
    CHECK(has(tooMany, "one more level would have 8388608 faces") && has(tooMany, "the most is 8000000"));
    CHECK(s.mesh(id)->FaceCount() == 8 * 262144 && s.state(id).levels.size() == 10);
}

// A stroke or a Remesh that changes the mesh's faces: the levels are not lost without a word; reading them says that
// the mesh no longer matches, and Reset starts again.
TEST(sculpt_levels_say_when_the_faces_changed)
{
    Session s;
    const auto id = levelled(s, 3);
    s.line("SculptLayer New Name=a");
    // Remesh inside Sculpt.
    s.doc.setSelection({id});
    for (const char* w : {"Sculpt", "RemeshResolution=16", "Remesh"}) s.run.typed(w);
    s.run.input({dn::Input::Kind::Enter});
    CHECK(!s.run.active());
    CHECK(s.mesh(id) != nullptr && s.mesh(id)->FaceCount() != 512);
    CHECK(dn::hasSculptLevels(*s.mesh(id)));
    auto st = s.state(id);
    CHECK(st.has && has(st.why, "no longer matches level 3") && has(st.why, "SculptLevels Reset"));
    CHECK(st.levels.size() == 4 && st.layers.size() == 1);
    const int faces = s.mesh(id)->FaceCount();
    CHECK(has(s.line("SculptLevels Add"), "no longer matches level 3"));
    CHECK(has(s.line("SculptLayer Strength=0.5"), "no longer matches level 3"));
    CHECK(s.mesh(id)->FaceCount() == faces);
    s.line("SculptLevels Reset");
    CHECK(!dn::hasSculptLevels(*s.mesh(id)) && s.mesh(id)->FaceCount() == faces);
    // And levels begin again on the remeshed mesh.
    s.line("SculptLevels Add");
    st = s.state(id);
    CHECK(st.has && st.why.empty() && st.levels.size() == 2 && st.levels[0].faces == faces && st.levels[1].faces == 4 * faces);

    // A stroke that adds faces as it pulls (SnakeHook on a mesh).
    Session t;
    const auto tid = levelled(t, 3);
    const std::string said = t.line("SculptStroke Brush=SnakeHook Radius=1.5 By=0,0,6 Points=0,0,4.4");
    const bool grew = t.mesh(tid)->FaceCount() != 512;
    std::printf("levels: a SnakeHook stroke on 512 faces left %d faces\n", t.mesh(tid)->FaceCount());
    CHECK(dn::hasSculptLevels(*t.mesh(tid)));
    st = t.state(tid);
    if (grew) CHECK(has(st.why, "no longer matches level 3"));
    else CHECK(st.why.empty() && st.pending > 0);
    (void)said;
}
